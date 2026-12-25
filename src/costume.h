#pragma once
#include "model.h"
#include "pose.h"
#include <zlib.h>

enum { MAX_TEXTURES = 256, MAX_MODELS = 64, MAX_TRACKS = 8 };

typedef struct {
    Pool *pool;
    int texture_count, palette_count, model_count, track_count;
    Texture textures[MAX_TEXTURES];
    Palette palettes[MAX_TEXTURES];
    Model models[MAX_MODELS];
    // colour animations whose frames are costume numbers
    struct {
        Bytes file;
        int at;
    } tracks[MAX_TRACKS];
} Costume;

static const Texture *find_texture(Costume *c, const char *name)
{
    for (int i = c->texture_count - 1; i >= 0; i--) {
        Texture *texture = &c->textures[i];
        if (strcmp(texture->name, name)) continue;
        if (!texture->pixels) {
            const Palette *palette = 0;
            for (int k = 0; k < c->palette_count; k++) {
                if (!strcmp(c->palettes[k].name, name)) palette = &c->palettes[k];
            }
            decode_texture(c->pool, texture, palette);
        }
        return texture;
    }
    return 0;
}

static void read_resource(Costume *c, Bytes b, int at, const char *name)
{
    if (has_tag(b, at, "MDL0") && c->model_count < MAX_MODELS) {
        Model model = read_model(c->pool, b, at);
        if (model.triangle_count) c->models[c->model_count++] = model;
    } else if (has_tag(b, at, "TEX0") && c->texture_count < MAX_TEXTURES) {
        Texture texture = {
            .name = name, .width = read_u16(b, at + 28), .height = read_u16(b, at + 30), .file = b, .at = at};
        int fits = texture.width && texture.height && texture.width <= 2048 && texture.height <= 2048;
        if (fits) c->textures[c->texture_count++] = texture;
    } else if (has_tag(b, at, "PLT0") && c->palette_count < MAX_TEXTURES) {
        c->palettes[c->palette_count++] = read_palette(c->pool, b, at, name);
    } else if (has_tag(b, at, "CLR0") && c->track_count < MAX_TRACKS) {
        c->tracks[c->track_count].file = b;
        c->tracks[c->track_count++].at = at;
    }
}

static void read_costume(Costume *c, Bytes b, int depth)
{
    if (depth > 4 || b.size < 32) return;
    if (is_packed(b)) {
        read_costume(c, unpack(c->pool, b), depth + 1);
    } else if (has_tag(b, 0, "bres")) {
        int root = read_u16(b, 12) + 8;
        for (int folder = 0; folder < group_count(b, root); folder++) {
            int group, at;
            const char *kind = group_entry(b, root, folder, &group);
            int wanted = !*kind || !strncmp(kind, "3DModels", 8) || !strncmp(kind, "Textures", 8) ||
                         !strncmp(kind, "Palettes", 8) || !strncmp(kind, "AnmClr", 6);
            for (int i = 0; wanted && i < group_count(b, group); i++) {
                const char *name = group_entry(b, group, i, &at);
                read_resource(c, b, at, name);
            }
        }
    } else if (has_tag(b, 0, "ARC")) {
        int files = read_u16(b, 6);
        for (int i = 0, at = 0x40; i < files && at + 32 < b.size; i++) {
            int size = read_s32(b, at + 4), data = at + 32;
            if (size < 0) break;
            // the last one can end a few bytes early
            size = min_int(size, b.size - data);
            read_costume(c, (Bytes){b.data + data, size}, depth + 1);
            at = data + ((size + 31) & ~31);
        }
    }
}

// the biggest model unless the pose names bones to look for
static Model *find_model(Costume *c, const Actor *actor)
{
    Model *best = 0;
    int skip = actor->nth;
    for (int i = 0; i < c->model_count; i++) {
        Model *model = &c->models[i];
        int known = 0;
        for (int k = 0; k < actor->know_count; k++) {
            for (int b = 0; b < model->bone_count; b++) {
                if (strcmp(actor->know[k], model->bones[b].name)) continue;
                known++;
                break;
            }
        }
        if (known < actor->know_count) continue;
        if (actor->know_count && skip-- == 0) return model;
        if (!actor->know_count && (!best || model->triangle_count > best->triangle_count)) best = model;
    }
    return best;
}

// a small mesh that comes with the pose and already stands in the scene
static Model *read_prop(Pool *pool, const char *path)
{
    Bytes packed = path[0] ? read_file(pool, path) : (Bytes){0};
    uint32_t size;
    if (packed.size < 9 || memcmp(packed.data, "PRPZ", 4)) return 0;
    memcpy(&size, packed.data + 4, 4);
    if (size < 16 || size > 1 << 26) return 0;
    uint8_t *data = NEW(pool, uint8_t, size + 8);
    uLongf got = size;
    if (uncompress(data, &got, packed.data + 8, packed.size - 8) != Z_OK || got != size || memcmp(data, "PROP", 4))
        return 0;

    struct {
        uint32_t materials, points, triangles;
    } counts;
    memcpy(&counts, data + 4, 12);
    if (counts.materials > 64 || counts.points > 60000 || counts.triangles > 60000) return 0;
    Model *m = NEW(pool, Model, 1);
    m->bone_count = m->node_count = 1;
    m->material_count = m->part_count = counts.materials;
    m->triangle_count = counts.triangles;
    m->bones = NEW(pool, Bone, 1);
    m->bones[0] = (Bone){.name = "prop", .parent = -1, .visible = 1, .bind = {[0] = 1, [5] = 1, [10] = 1}};
    m->materials = NEW(pool, Material, counts.materials);
    m->parts = NEW(pool, Part, counts.materials);
    m->node_bone = NEW(pool, int, 1);

    size_t at = 16;
    for (int i = 0; i < m->material_count; i++) {
        uint32_t dimensions[2];
        if (at + 8 > size) return 0;
        memcpy(dimensions, data + at, 8);
        at += 8;
        uint32_t width = dimensions[0], height = dimensions[1];
        if (!width || !height || width > 2048 || height > 2048 || at + width * height * 4 > size) return 0;
        Texture *texture = NEW(pool, Texture, 1);
        *texture = (Texture){.name = "prop", .width = width, .height = height, .pixels = data + at};
        at += width * height * 4;
        m->materials[i] = (Material){
            .name = "prop",
            .simple = 1,
            .uses_light = 1,
            .shaded = 1,
            .hides_later = 1,
            .full_light = 1,
            .alpha_test = 0x3f0000,
            .base_colour = {1, 1, 1},
            .tint = {1, 1, 1},
            .layer_count = 1,
            .layers = {{.texture = texture, .wrap_u = REPEAT, .wrap_v = REPEAT}},
        };
        m->parts[i] = (Part){.name = "prop", .material = i};
    }
    if (at + counts.points * 32ul + counts.triangles * 8ul > size) return 0;

    const uint8_t *points = data + at, *triangles = points + counts.points * 32ul;
    for (int i = 0; i < m->part_count; i++) {
        Part *part = &m->parts[i];
        int *made = NEW(pool, int, counts.points);
        part->points = NEW(pool, Point, counts.points);
        part->triangles = NEW(pool, int, counts.triangles * 3 + 1);
        for (uint32_t t = 0; t < counts.triangles; t++) {
            uint16_t triangle[4];
            memcpy(triangle, triangles + t * 8, 8);
            if (triangle[0] != i) continue;
            for (int k = 0; k < 3; k++) {
                int id = triangle[1 + k];
                if (id >= (int)counts.points) return 0;
                if (!made[id]) {
                    memcpy(&part->points[part->point_count], points + id * 32, 32);
                    made[id] = ++part->point_count;
                }
                part->triangles[part->triangle_count * 3 + k] = made[id] - 1;
            }
            part->triangle_count++;
        }
    }
    return m;
}
