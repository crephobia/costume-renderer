#pragma once
#include "costume.h"
#include "tables.h"

typedef struct {
    int low, high, middle;
} Edge;

typedef struct {
    int material_count, point_count, point_capacity, triangle_count, head_count, edge_count, edge_capacity;
    Edge *edges;
    Vec3 *positions, *normals, *starts;
    Vec3 *flat; // where the game has them and what decides which one is in front
    float *head_weight, *loose_weight;
    float (*uvs)[UV_SLOTS];
    int *triangles, *head_triangles;
    short *materials_of, *head_materials;
    Material *materials;
} Mesh;

static Mesh new_mesh(Pool *pool, int triangles, int materials)
{
    // room for every triangle split in four
    return (Mesh){
        .materials = NEW(pool, Material, materials + 1),
        .triangles = NEW(pool, int, triangles * 12 + 3),
        .materials_of = NEW(pool, short, triangles * 4 + 1),
        .head_triangles = NEW(pool, int, triangles * 12 + 3),
        .head_materials = NEW(pool, short, triangles * 4 + 1),
    };
}

static void make_room(Pool *pool, Mesh *mesh, int extra)
{
    int needed = mesh->point_count + extra, before = mesh->point_capacity, capacity;
#define GROW(array) (capacity = before, array = pool_grow(pool, array, &capacity, needed, sizeof *array))
    GROW(mesh->positions);
    GROW(mesh->flat);
    GROW(mesh->normals);
    GROW(mesh->head_weight);
    GROW(mesh->starts);
    GROW(mesh->loose_weight);
    GROW(mesh->uvs);
#undef GROW
    mesh->point_capacity = capacity;
}

typedef float Matrix[12];

typedef struct {
    Matrix *bones;
    uint8_t *in_head, *hidden, *loose;
} Posed;

// parts are hidden by bone number or name
static int is_hidden(const Actor *actor, const Bone *bone)
{
    // stand ins that only cast the games shadow
    if (!strncmp(bone->name, "Shd", 3)) return 1;
    for (int i = 0; i < actor->hide_count; i++) {
        const char *hide = actor->hide[i];
        int is_number = *hide >= '0' && *hide <= '9';
        if (is_number ? atoi(hide) == bone->index : !strcmp(hide, bone->name)) return 1;
    }
    return 0;
}

static int is_loose(const Actor *actor, const char *bone)
{
    for (int i = 0; i < actor->loose_count; i++) {
        if (!strcmp(actor->loose[i], bone)) return 1;
    }
    return 0;
}

static Posed pose_bones(Pool *pool, const Actor *actor, const Model *model)
{
    int count = model->bone_count + 1;
    Posed posed = {NEW(pool, Matrix, count), NEW(pool, uint8_t, count), NEW(pool, uint8_t, count),
                   NEW(pool, uint8_t, count)};
    for (int i = 0; i < model->bone_count; i++) {
        const Bone *bone = &model->bones[i];
        const float *parent = bone->parent >= 0 ? posed.bones[bone->parent] : 0;
        const PoseBone *change = 0;
        for (int k = 0; k < actor->bone_count; k++) {
            if (!strcmp(actor->bones[k].name, bone->name)) change = &actor->bones[k];
        }
        float *m = posed.bones[i];
        for (int row = 0; row < 3; row++) {
            for (int k = 0; k < 3; k++) {
                m[row * 4 + k] = change ? change->turn[row * 3 + k] : row == k;
                if (change || !parent) continue;
                const float *by = bone->turn + k, *from = parent + row * 4;
                m[row * 4 + k] = from[0] * by[0] + from[1] * by[3] + from[2] * by[6];
            }
        }
        Vec3 rest = vec3(bone->bind[3], bone->bind[7], bone->bind[11]);
        Vec3 at = parent ? transform(parent, bone->joint) : rest;
        if (change) at = add(at, vec3(change->move[0], change->move[1], change->move[2]));
        Vec3 origin = sub(at, turn(m, rest));
        m[3] = origin.x;
        m[7] = origin.y;
        m[11] = origin.z;
        posed.hidden[i] = is_hidden(actor, bone) || (parent && posed.hidden[bone->parent]);
        posed.loose[i] = is_loose(actor, bone->name) || (parent && posed.loose[bone->parent]);
    }
    return posed;
}

static int find_bone(const Model *model, const char *name)
{
    for (int i = model->bone_count - 1; i >= 0; i--) {
        if (!strcmp(model->bones[i].name, name)) return i;
    }
    return -1;
}

static int face_uses(const Model *model, int bone, int material)
{
    for (int i = 0; i < model->part_count; i++) {
        const Part *part = &model->parts[i];
        if (part->triangle_count && part->bone == bone && part->material == material) return 1;
    }
    return 0;
}

// a skin keeps its normal face unless its posed one is made of the same materials
static void pick_faces(const Actor *actor, const Model *model, uint8_t *hidden)
{
    int normal[MAX_FACES], posed[MAX_FACES];
    for (int i = 0; i < actor->face_count; i++) {
        normal[i] = find_bone(model, actor->faces[i].normal);
        posed[i] = find_bone(model, actor->faces[i].posed);
        if (normal[i] < 0 || posed[i] < 0 || !model->bones[posed[i]].visible) return;
        int found = 0;
        for (int k = 0; k < model->part_count; k++) {
            const Part *part = &model->parts[k];
            if (!part->triangle_count || part->bone != posed[i]) continue;
            if (!face_uses(model, normal[i], part->material)) return;
            found = 1;
        }
        if (!found) return;
    }
    for (int i = 0; i < actor->face_count; i++) {
        hidden[normal[i]] = 1;
        hidden[posed[i]] = 0;
    }
}

static int is_shown(const Model *model, const Part *part, const uint8_t *hidden)
{
    if (!part->triangle_count) return 0;
    return part->bone >= model->bone_count || (model->bones[part->bone].visible && !hidden[part->bone]);
}

// some models hang the head on a bone further down so it climbs until it has something
static void find_head(Pool *pool, const Actor *actor, const Model *model, Posed *posed)
{
    int head = find_bone(model, actor->head_bone);
    uint8_t *used = NEW(pool, uint8_t, model->bone_count);
    for (int i = 0; i < model->part_count; i++) {
        const Part *part = &model->parts[i];
        if (!is_shown(model, part, posed->hidden)) continue;
        for (int k = 0; k < part->point_count; k++) {
            int node = part->points[k].node, bone = node >= 0 && node < model->node_count ? model->node_bone[node] : -1;
            if (bone >= 0) {
                used[bone] = 1;
            } else if (model->node_blend && node >= 0 && node < MAX_NODES) {
                const Blend *blend = &model->node_blend[node];
                for (int j = 0; j < blend->count; j++) {
                    if (blend->weights[j].bone >= 0 && blend->weights[j].weight > 0.5f)
                        used[blend->weights[j].bone] = 1;
                }
            }
        }
    }
    for (int climbs = 0; head >= 0 && climbs < 4; climbs++, head = model->bones[head].parent) {
        int found = 0;
        for (int i = 0; i < model->bone_count; i++) {
            int parent = model->bones[i].parent;
            posed->in_head[i] = i == head || (parent >= 0 && parent < i && posed->in_head[parent]);
            if (posed->loose[i]) posed->in_head[i] = 0;
            found |= posed->in_head[i] && used[i];
        }
        if (found) return;
    }
}

static void aim_eyes(const Actor *actor, Material *materials, int count)
{
    for (int i = 0; i < actor->look_count; i++) {
        const Look *look = &actor->looks[i];
        for (int k = 0; k < count; k++) {
            Material *m = &materials[k];
            if (strcmp(look->material, m->name) || look->layer < 0 || look->layer >= m->layer_count) continue;
            Layer *layer = &m->layers[look->layer];
            if (layer->projection != FROM_UV) continue;
            memcpy(layer->scale, look->scale, sizeof layer->scale);
            memcpy(layer->move, look->move, sizeof layer->move);
            layer->turn_cos = 1;
            layer->turn_sin = 0;
            if (m->stage_count && look->layer == 0) m->simple = 0;
        }
    }
}

// some skins keep a colour for every costume in an animation and the first of these is the main one
enum { FIRST_REGISTER = 4, REGISTERS = 3 };

static int find_costume_colour(const Costume *c, const char *material, int which, int number, uint8_t *colour)
{
    for (int i = 0; i < c->track_count; i++) {
        Bytes b = c->tracks[i].file;
        int at = c->tracks[i].at, group = at + read_s32(b, at + 16), last = read_u16(b, at + 0x1c), entry;
        for (int k = 0; k < group_count(b, group); k++) {
            if (strcmp(group_entry(b, group, k, &entry), material)) continue;
            // two bits for each colour say if it is there and if it stays the same
            int flags = read_s32(b, entry + 4), target = FIRST_REGISTER + which, from = entry + 12;
            if (!(flags >> 2 * target & 1)) continue;
            for (int n = 0; n < target; n++) from += (flags >> 2 * n & 1) * 8;
            if (!(flags >> 2 * target & 2)) from += read_s32(b, from) + 4 * (number > last ? 0 : number);
            for (int n = 0; n < 3; n++) colour[n] = read_u8(b, from + n);
            return 1;
        }
    }
    return 0;
}

// flat paint skips the lights but not the final brightness
static float show_paint(float v) { return srgb[(int)(v > 0 ? fminf(1, v * 2 * powf(v, -0.1f)) * 4096 : 0)]; }

static void use_costume_colours(const Costume *c, Material *materials, int count, int number)
{
    uint8_t colour[3];
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < REGISTERS; k++) {
            if (!find_costume_colour(c, materials[i].name, k, number, colour)) continue;
            for (int n = 0; n < 3; n++) materials[i].registers[(k + 1) * 4 + n] = show_paint(linear[colour[n]]);
        }
    }
}

// a reflection that turns white at the very edge is meant to look like it glows
static int has_bright_edge(const Texture *t)
{
    float sum = 0;
    for (int i = 0; i < 256; i++) {
        float angle = i * 0.0245437f;
        int x = (0.5f + 0.488f * cosf(angle)) * t->width, y = (0.5f + 0.488f * sinf(angle)) * t->height;
        const uint8_t *p = t->pixels + (y * t->width + x) * 4;
        sum += p[0] + p[1] + p[2];
    }
    return sum > 200 * 256 * 3;
}

static int is_painted_on(const Part *part, float full_light)
{
    for (int i = 0; i < part->point_count; i++) {
        for (int k = 0; k < 3; k++) {
            if (part->points[i].uv[DYE_SLOT + k] < 0.96f * full_light) return 1;
        }
    }
    return 0;
}

static void prepare_material(Costume *c, Material *m, const Part *part)
{
    int tests_alpha = (m->alpha_test & 0xff0000) != 0x3f0000,
        used = m->simple ? min_int(m->layer_count, 1) : m->layer_count, has_alpha = 0;
    for (int i = 0; i < used; i++) {
        Layer *layer = &m->layers[i];
        if (!layer->texture) layer->texture = find_texture(c, layer->texture_name);
        if (!layer->texture) continue;
        has_alpha |= layer->texture->has_alpha;
        if (layer->projection != FROM_UV && has_bright_edge(layer->texture)) m->halo = 1;
    }
    m->cutout = (m->blend && (!m->simple || has_alpha)) || (tests_alpha && has_alpha);
    if (m->dyed == MAYBE_DYED && m->uses_light && is_painted_on(part, m->full_light)) {
        m->dyed = DYED;
        m->simple = 0;
    }
}

// stickers share their points with what they are stuck to and have to curve the same way or they sink in
static const Vec3 *find_sticker_normals(Pool *pool, const Model *model, const Part *sticker, const uint8_t *hidden)
{
    int differs = 0;
    Vec3 *normals = NEW(pool, Vec3, sticker->point_count + 1);
    for (int i = 0; i < sticker->point_count; i++) {
        const Point *a = &sticker->points[i];
        float best = 0.7f;
        for (int k = 0; k < model->part_count; k++) {
            const Part *part = &model->parts[k];
            if (part->material == sticker->material || !is_shown(model, part, hidden)) continue;
            for (int j = 0; j < part->point_count; j++) {
                const Point *b = &part->points[j];
                Vec3 gap = sub(a->position, b->position);
                if (a->node != b->node || fabsf(gap.x) >= 0.02f || fabsf(gap.y) >= 0.02f || fabsf(gap.z) >= 0.02f)
                    continue;
                float match = dot(unit(a->normal), unit(b->normal));
                if (match <= best) continue;
                best = match;
                normals[i] = b->normal;
            }
        }
        if (best == 0.7f) return 0;
        differs |= best < 0.995f;
    }
    return differs ? normals : 0;
}

static Vec3 get_start(const Model *model, const Posed *posed, int bone)
{
    const float *bind = model->bones[bone].bind;
    return transform(posed->bones[bone], vec3(bind[3], bind[7], bind[11]));
}

static void place_points(Mesh *mesh, const Actor *actor, const Model *model, const Posed *posed, const Part *part,
                         const Vec3 *sticker, Vec3 move)
{
    for (int i = 0; i < part->point_count; i++) {
        const Point *point = &part->points[i];
        Vec3 position = point->position, normal = sticker ? sticker[i] : point->normal;
        float in_head = 0, loose = 0, most = 0;
        int strand = -1;
        int node = point->node, bone = node >= 0 && node < model->node_count ? model->node_bone[node] : -1;
        if (bone >= 0) {
            const float *bind = model->bones[bone].bind;
            position = transform(posed->bones[bone], transform(bind, position));
            normal = turn(posed->bones[bone], turn(bind, normal));
            in_head = posed->in_head[bone];
            loose = posed->loose[bone];
            if (loose) strand = bone;
        } else if (model->node_blend && node >= 0 && node < MAX_NODES && model->node_blend[node].count) {
            const Blend *blend = &model->node_blend[node];
            Vec3 sum = {0}, normal_sum = {0};
            for (int k = 0; k < blend->count; k++) {
                Weight w = blend->weights[k];
                if (w.bone < 0) continue;
                sum = add(sum, scale(transform(posed->bones[w.bone], position), w.weight));
                normal_sum = add(normal_sum, scale(turn(posed->bones[w.bone], normal), w.weight));
                if (posed->in_head[w.bone]) in_head += w.weight;
                if (!posed->loose[w.bone]) continue;
                loose += w.weight;
                if (w.weight > most) most = w.weight, strand = w.bone;
            }
            position = sum;
            normal = normal_sum;
        }
        int at = mesh->point_count++;
        mesh->normals[at] = unit(turn(actor->placement, normal));
        mesh->positions[at] = mesh->flat[at] =
            add(transform(actor->placement, position), sticker ? scale(mesh->normals[at], 0.004f) : move);
        mesh->head_weight[at] = in_head;
        mesh->loose_weight[at] = loose;
        mesh->starts[at] =
            strand < 0 ? mesh->positions[at] : transform(actor->placement, get_start(model, posed, strand));
        memcpy(mesh->uvs[at], point->uv, sizeof point->uv);
    }
}

static int add_midpoint(Mesh *mesh, int a, int b)
{
    int at = mesh->point_count++;
    Vec3 pa = mesh->positions[a], pb = mesh->positions[b], na = mesh->normals[a], nb = mesh->normals[b];
    Vec3 middle = scale(add(pa, pb), 0.5f);
    // a real curve leans gently and as much at both ends while straight sides lean where they meet a corner
    float rise_a = dot(sub(middle, pa), na), rise_b = dot(sub(middle, pb), nb), rise = 0;
    if (rise_a * rise_b > 0) rise = fabsf(rise_a) < fabsf(rise_b) ? rise_a : rise_b;
    Vec3 half = sub(middle, pa);
    float lean = fabsf(rise) / fmaxf(sqrtf(dot(half, half)), 1e-6f);
    rise *= 0.25f * clamp01((0.5f - lean) / 0.12f);
    mesh->positions[at] = sub(middle, scale(add(na, nb), rise));
    mesh->flat[at] = scale(add(mesh->flat[a], mesh->flat[b]), 0.5f);
    mesh->normals[at] = unit(add(na, nb));
    mesh->head_weight[at] = (mesh->head_weight[a] + mesh->head_weight[b]) / 2;
    mesh->loose_weight[at] = (mesh->loose_weight[a] + mesh->loose_weight[b]) / 2;
    mesh->starts[at] = scale(add(mesh->starts[a], mesh->starts[b]), 0.5f);
    for (int i = 0; i < UV_SLOTS; i++) mesh->uvs[at][i] = (mesh->uvs[a][i] + mesh->uvs[b][i]) / 2;
    return at;
}

typedef struct {
    Edge *edges;
    int size;
} EdgeTable;

static EdgeTable new_edge_table(Pool *pool, int triangles)
{
    int size = 1;
    while (size < triangles * 4) size *= 2;
    return (EdgeTable){NEW(pool, Edge, size), size};
}

static void split_triangle(Pool *pool, Mesh *mesh, EdgeTable *table, const int *corners, int material, int in_head)
{
    static const int pieces[4][3] = {{0, 3, 5}, {3, 1, 4}, {5, 4, 2}, {3, 4, 5}};
    int id[6] = {corners[0], corners[1], corners[2]}, last = table->size - 1;
    for (int k = 0; k < 3; k++) {
        int a = id[k], b = id[(k + 1) % 3], low = min_int(a, b), high = max_int(a, b);
        uint32_t hash = low * 73856093u ^ high * 19349663u;
        hash ^= hash >> 13;
        Edge *edge = &table->edges[hash & last];
        while (edge->middle && (edge->low != low || edge->high != high)) edge = &table->edges[++hash & last];
        if (!edge->middle) {
            *edge = (Edge){low, high, add_midpoint(mesh, a, b)};
            mesh->edges = pool_grow(pool, mesh->edges, &mesh->edge_capacity, mesh->edge_count + 1, sizeof(Edge));
            mesh->edges[mesh->edge_count++] = *edge;
        }
        id[3 + k] = edge->middle;
    }
    for (int piece = 0; piece < 4; piece++) {
        for (int k = 0; k < 3; k++) mesh->triangles[mesh->triangle_count * 3 + k] = id[pieces[piece][k]];
        mesh->materials_of[mesh->triangle_count++] = material;
        if (!in_head) continue;
        for (int k = 0; k < 3; k++) mesh->head_triangles[mesh->head_count * 3 + k] = id[pieces[piece][k]];
        mesh->head_materials[mesh->head_count++] = material;
    }
}

static void split_triangles(Pool *pool, Mesh *mesh, const Part *part, int first_point, int material, int flip)
{
    EdgeTable table = new_edge_table(pool, part->triangle_count);
    for (int i = 0; i < part->triangle_count; i++) {
        const int *t = part->triangles + i * 3;
        int id[3] = {first_point + t[0], first_point + t[flip ? 2 : 1], first_point + t[flip ? 1 : 2]};
        const float *head = mesh->head_weight;
        int in_head = fmaxf(head[id[0]], fmaxf(head[id[1]], head[id[2]])) > 0.5f;
        split_triangle(pool, mesh, &table, id, material, in_head);
    }
}

static uint32_t hash_position(Vec3 p)
{
    return (int)lrintf(p.x * 500) * 73856093u ^ (int)lrintf(p.y * 500) * 19349663u ^ (int)lrintf(p.z * 500) * 83492791u;
}

static int is_same_place(Vec3 a, Vec3 b)
{
    return fabsf(a.x - b.x) < 1e-3f && fabsf(a.y - b.y) < 1e-3f && fabsf(a.z - b.z) < 1e-3f;
}

// where two halves of a model meet each side curves its own way so the new points are brought back together
static void close_seams(Pool *pool, Mesh *mesh)
{
    typedef struct {
        Vec3 a, b, sum;
        int count;
    } Seam;
    int size = 1;
    while (size < mesh->edge_count * 2) size *= 2;
    Seam *seams = NEW(pool, Seam, size);
    int *seam_of = NEW(pool, int, mesh->edge_count + 1);
    for (int i = 0; i < mesh->edge_count; i++) {
        Vec3 a = mesh->positions[mesh->edges[i].low], b = mesh->positions[mesh->edges[i].high];
        uint32_t at = hash_position(a) + hash_position(b);
        at ^= at >> 15;
        for (;; at++) {
            Seam *seam = &seams[at &= size - 1];
            int same = (is_same_place(seam->a, a) && is_same_place(seam->b, b)) ||
                       (is_same_place(seam->a, b) && is_same_place(seam->b, a));
            if (seam->count && !same) continue;
            if (!seam->count) *seam = (Seam){.a = a, .b = b};
            seam->sum = add(seam->sum, mesh->positions[mesh->edges[i].middle]);
            seam->count++;
            break;
        }
        seam_of[i] = at;
    }
    for (int i = 0; i < mesh->edge_count; i++) {
        const Seam *seam = &seams[seam_of[i]];
        mesh->positions[mesh->edges[i].middle] = scale(seam->sum, 1.f / seam->count);
    }
}

// big pictures show the corners that are left after one split
static void split_again(Pool *pool, Mesh *mesh)
{
    int count = mesh->triangle_count, head_count = mesh->head_count;
    int *triangles = NEW_RAW(pool, int, count * 3), *head = NEW_RAW(pool, int, head_count * 3 + 1);
    short *materials = NEW_RAW(pool, short, count);
    memcpy(triangles, mesh->triangles, count * 3 * sizeof *triangles);
    memcpy(head, mesh->head_triangles, head_count * 3 * sizeof *head);
    memcpy(materials, mesh->materials_of, count * sizeof *materials);
    make_room(pool, mesh, count * 3);
    EdgeTable table = new_edge_table(pool, count);
    mesh->triangle_count = mesh->head_count = mesh->edge_count = 0;
    for (int i = 0, next = 0; i < count; i++) {
        // the head has the same triangles in the same order
        int in_head = next < head_count && !memcmp(head + next * 3, triangles + i * 3, 3 * sizeof *head);
        next += in_head;
        split_triangle(pool, mesh, &table, triangles + i * 3, materials[i], in_head);
    }
    close_seams(pool, mesh);
}

// hair left out of the icon closes up where it starts instead of being sliced
static void close_loose_ends(Mesh *mesh)
{
    for (int i = 0; i < mesh->point_count; i++) {
        float loose = mesh->loose_weight[i];
        if (loose <= 0) continue;
        mesh->positions[i] = add(scale(mesh->positions[i], 1 - loose), scale(mesh->starts[i], loose));
        mesh->flat[i] = add(scale(mesh->flat[i], 1 - loose), scale(mesh->starts[i], loose));
        mesh->head_weight[i] += loose;
    }
}

static int is_omitted(const Actor *actor, const char *material)
{
    for (int i = 0; i < actor->omit_count; i++) {
        if (!strcmp(actor->omit[i], material)) return 1;
    }
    return 0;
}

static int is_blank(const Texture *t)
{
    for (int i = 4; i < t->width * t->height * 4; i++) {
        if (abs(t->pixels[i] - t->pixels[i & 3]) > 40) return 0;
    }
    return 1;
}

static int has_same_edge(const Texture *a, const Texture *b)
{
    if (a->width != b->width || a->height != b->height) return 0;
    int total = 0, count = 0;
    for (int y = 0; y < a->height; y++) {
        int step = y == 0 || y == a->height - 1 ? 1 : max_int(1, a->width - 1);
        for (int x = 0; x < a->width; x += step, count++) {
            const uint8_t *p = a->pixels + (y * a->width + x) * 4, *q = b->pixels + (y * a->width + x) * 4;
            if (!p[3] && !q[3]) continue;
            for (int k = 0; k < 4; k++) total += abs(p[k] - q[k]);
        }
    }
    return total <= count * 24;
}

// a skin keeps its own face when the other mouth or brows would not match it
static void swap_faces(Costume *c, const Actor *actor, Material *materials, int count)
{
    for (int i = 0; i < actor->swap_count; i++) {
        const Texture *normal = find_texture(c, actor->swaps[i].normal), *posed = find_texture(c, actor->swaps[i].posed);
        if (!normal || !posed || is_blank(normal) || !has_same_edge(normal, posed)) return;
    }
    for (int i = 0; i < actor->swap_count; i++) {
        for (int k = 0; k < count; k++) {
            for (int n = 0; n < materials[k].layer_count; n++) {
                Layer *layer = &materials[k].layers[n];
                if (!strcmp(layer->texture_name, actor->swaps[i].normal)) layer->texture_name = actor->swaps[i].posed;
            }
        }
    }
}

static void add_model(Mesh *mesh, Costume *c, const Actor *actor, const Model *model, int number)
{
    Pool *pool = c->pool;
    int first_material = mesh->material_count;
    Material *materials = mesh->materials + first_material;
    memcpy(materials, model->materials, model->material_count * sizeof(Material));
    mesh->material_count += model->material_count;
    aim_eyes(actor, materials, model->material_count);
    swap_faces(c, actor, materials, model->material_count);
    if (actor->paint_count) use_costume_colours(c, materials, model->material_count, number);

    const float *p = actor->placement;
    int mirrored = dot(cross(vec3(p[0], p[4], p[8]), vec3(p[1], p[5], p[9])), vec3(p[2], p[6], p[10])) < 0;
    Posed posed = pose_bones(pool, actor, model);
    pick_faces(actor, model, posed.hidden);
    find_head(pool, actor, model, &posed);

    for (int i = 0; i < model->part_count; i++) {
        const Part *part = &model->parts[i];
        Material *m = &materials[part->material];
        enum { NEVER_DRAWN = 3 };
        if (!is_shown(model, part, posed.hidden) || is_omitted(actor, m->name) || m->cull == NEVER_DRAWN) continue;
        Vec3 move = {0};
        for (int k = 0; k < actor->paint_count; k++) {
            const Paint *paint = &actor->paints[k];
            if (strcmp(paint->material, m->name)) continue;
            m->painted = 1;
            memcpy(m->base_colour, paint->colour, sizeof m->base_colour);
            uint8_t colour[3];
            if (find_costume_colour(c, m->name, 0, number, colour)) {
                for (int n = 0; n < 3; n++) m->base_colour[n] = linear[colour[n]];
            }
            move = vec3(paint->move[0], paint->move[1], paint->move[2]);
        }
        prepare_material(c, m, part);
        const Vec3 *sticker = m->cutout && !m->painted ? find_sticker_normals(pool, model, part, posed.hidden) : 0;
        int first_point = mesh->point_count;
        make_room(pool, mesh, part->point_count + part->triangle_count * 3);
        place_points(mesh, actor, model, &posed, part, sticker, move);
        split_triangles(pool, mesh, part, first_point, first_material + part->material, (m->cull == 1) != mirrored);
        // small eyes that float over the skin would leave a shadow in the shape of the sheet they are on
        if (part->triangle_count <= 8 && m->cutout && !m->blend) m->floats = 1;
    }
}
