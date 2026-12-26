#pragma once
#include "material.h"

enum { MAX_NODES = 65536, MAX_ARRAYS = 512, MAX_PARTS = 1024 };

// the last uv slots carry the colour painted on the point and how pale it is around there
enum { UV_SLOTS = 17, DYE_SLOT = 13, PALE_SLOT = 16 };

typedef struct {
    const char *name;
    int index, parent, visible;
    float bind[12];
    // where the game hangs it on its parent and how it turns it from bind when no pose does
    Vec3 joint;
    float turn[9];
} Bone;

typedef struct {
    Vec3 position, normal;
    float uv[UV_SLOTS];
    int node;
} Point;

typedef struct {
    const char *name;
    int material, bone, point_count, point_capacity, triangle_count, index_capacity;
    Point *points;
    int *triangles;
} Part;

typedef struct {
    int bone;
    float weight;
} Weight;
typedef struct {
    int count;
    Weight *weights;
} Blend;

typedef struct {
    int bone_count, material_count, part_count, node_count, triangle_count;
    Bone *bones;
    Material *materials;
    Part *parts;
    // a node is one bone or a blend of several
    int *node_bone;
    Blend *node_blend;
} Model;

typedef struct {
    float *values;
    int count;
} Array;
typedef struct {
    Array *positions, *normals, *uvs, *colours;
    int position_count, normal_count, uv_count, colour_count;
} Arrays;

static Array *read_arrays(Pool *pool, Bytes b, int group, int width, int *count)
{
    enum { U8, S8, U16, S16, F32 };
    *count = group ? min_int(group_count(b, group), MAX_ARRAYS) : 0;
    Array *arrays = NEW(pool, Array, *count + 1);
    for (int i = 0; i < *count; i++) {
        int at;
        group_entry(b, group, i, &at);
        int data = at + read_s32(b, at + 8), format = read_s32(b, at + 0x18), stride = read_u8(b, at + 0x1d);
        int size = format < U16 ? 1 : format < F32 ? 2 : 4, have = min_int(width, stride / size);
        float unit_size = format == F32 ? 1 : 1.f / (1u << (read_u8(b, at + 0x1c) & 31));
        Array *array = &arrays[i];
        array->count = read_u16(b, at + 0x1e);
        array->values = NEW(pool, float, array->count *width + 4);
        for (int row = 0; row < array->count; row++) {
            for (int k = 0; k < have; k++) {
                int p = data + row * stride + k * size;
                float value = format == U8    ? read_u8(b, p)
                              : format == S8  ? (int8_t)read_u8(b, p)
                              : format == U16 ? read_u16(b, p)
                              : format == S16 ? read_s16(b, p)
                                              : read_f32(b, p);
                array->values[row * width + k] = unit_size * value;
            }
        }
    }
    return arrays;
}

static Array *read_colours(Pool *pool, Bytes b, int group, int *count)
{
    *count = group ? min_int(group_count(b, group), MAX_ARRAYS) : 0;
    Array *arrays = NEW(pool, Array, *count + 1);
    for (int i = 0; i < *count; i++) {
        int at;
        group_entry(b, group, i, &at);
        int data = at + read_s32(b, at + 8), format = read_s32(b, at + 0x18), stride = read_u8(b, at + 0x1c);
        Array *array = &arrays[i];
        array->count = read_u16(b, at + 0x1e);
        array->values = NEW(pool, float, array->count * 3 + 4);
        for (int row = 0; row < array->count; row++) {
            int p = data + row * stride, v = read_u16(b, p),
                c[3] = {read_u8(b, p), read_u8(b, p + 1), read_u8(b, p + 2)};
            if (format == 0) {
                c[0] = widen(v >> 11, 5);
                c[1] = widen(v >> 5 & 63, 6);
                c[2] = widen(v & 31, 5);
            } else if (format == 3) {
                for (int k = 0; k < 3; k++) c[k] = widen(v >> (12 - 4 * k) & 15, 4);
            } else if (format == 4) {
                v = v << 8 | c[2];
                for (int k = 0; k < 3; k++) c[k] = widen(v >> (18 - 6 * k) & 63, 6);
            }
            for (int k = 0; k < 3; k++) array->values[row * 3 + k] = c[k] / 255.f;
        }
    }
    return arrays;
}

static void add_triangle(Pool *pool, Part *part, int a, int b, int c)
{
    if (a == b || b == c || a == c) return;
    part->triangles =
        pool_grow(pool, part->triangles, &part->index_capacity, part->triangle_count * 3 + 3, sizeof(int));
    int *t = part->triangles + part->triangle_count++ * 3;
    t[0] = a;
    t[1] = b;
    t[2] = c;
}

static void add_primitive(Pool *pool, Part *part, int kind, const int *id, int count)
{
    enum { QUADS = 0x80, TRIANGLES = 0x90, STRIP = 0x98, FAN = 0xa0 };
    for (int i = 2; i < count; i++) {
        if (kind == TRIANGLES && i % 3 == 2) add_triangle(pool, part, id[i - 2], id[i - 1], id[i]);
        if (kind == STRIP) add_triangle(pool, part, id[i - 2 + i % 2], id[i - 1 - i % 2], id[i]);
        if (kind == FAN) add_triangle(pool, part, id[0], id[i - 1], id[i]);
        if (kind == QUADS && i % 4 == 3) {
            add_triangle(pool, part, id[i - 3], id[i - 2], id[i - 1]);
            add_triangle(pool, part, id[i - 3], id[i - 1], id[i]);
        }
    }
}

enum { INDEX_BYTE = 2, INDEX_SHORT = 3 };

static inline int read_index(Bytes b, int *at, int kind)
{
    if (kind == INDEX_BYTE) return read_u8(b, (*at)++);
    if (kind != INDEX_SHORT) return -1;
    *at += 2;
    return read_u16(b, *at - 2);
}

// remembers which points were already made
typedef struct {
    int key[5], point;
    uint32_t hash;
} Seen;
typedef struct {
    Seen *seen;
    uint32_t size;
} SeenTable;

static Seen *find_seen(const SeenTable *table, const Seen *made)
{
    uint32_t at = made->hash;
    while (table->seen[at % table->size].point &&
           memcmp(table->seen[at % table->size].key, made->key, sizeof made->key))
        at++;
    return &table->seen[at % table->size];
}

static void make_seen_larger(Pool *pool, SeenTable *table)
{
    SeenTable larger = {NEW(pool, Seen, table->size * 2), table->size * 2};
    for (uint32_t i = 0; i < table->size; i++) {
        if (table->seen[i].point) *find_seen(&larger, &table->seen[i]) = table->seen[i];
    }
    *table = larger;
}

static void read_part(Pool *pool, Bytes b, int at, Part *part, const Arrays *arrays)
{
    int only_node = read_s32(b, at + 8), layout = read_s32(b, at + 12), uv_layout = read_s32(b, at + 16);
    int p = (int)(at + 0x24u + read_s32(b, at + 0x2c)),
        end = min_int(b.size, (int)((unsigned)p + read_s32(b, at + 0x28)));
    if (p < 0) return;
    int positions = read_s16(b, at + 0x48), normals = read_s16(b, at + 0x4a), colours = read_s16(b, at + 0x4c);
    int uv_sets = 0, slots[16] = {0}, *ids = 0, id_capacity = 0;
    SeenTable table = {NEW(pool, Seen, 1024), 1024};
    while (uv_sets < 8 && (uv_layout >> 2 * uv_sets & 3) && read_s16(b, at + 0x50 + 2 * uv_sets) >= 0) uv_sets++;
    if (colours >= arrays->colour_count || uv_sets > 6) colours = -1;

    while (p < end) {
        int command = read_u8(b, p);
        if (!command) {
            p++;
            continue;
        }
        if (command == 0x20) slots[(read_u16(b, p + 3) & 0xfff) / 12 % 16] = read_u16(b, p + 1);
        if (command == 0x20 || command == 0x28 || command == 0x30 || command == 0x38 || command == 0x61) {
            p += 5;
            continue;
        }
        if (command == 0x08) {
            p += 6;
            continue;
        }
        if (command == 0x10) {
            p += 5 + 4 * (read_u16(b, p + 1) + 1);
            continue;
        }
        if (command < 0x80) break;

        int count = read_u16(b, p + 1);
        p += 3;
        ids = pool_grow(pool, ids, &id_capacity, count, sizeof *ids);
        for (int i = 0; i < count; i++) {
            Point point = {.node = only_node};
            int uv[8];
            if (layout & 1) point.node = slots[read_u8(b, p++) / 3 % 16];
            for (int k = 1; k <= 8; k++) p += layout >> k & 1;
            int position = read_index(b, &p, layout >> 9 & 3), normal = read_index(b, &p, layout >> 11 & 3);
            int colour = read_index(b, &p, layout >> 13 & 3);
            read_index(b, &p, layout >> 15 & 3);
            if (colours < 0) colour = -1;
            for (int k = 0; k < 8; k++) uv[k] = read_index(b, &p, uv_layout >> 2 * k & 3);
            if (p > end) return;

            Seen made = {{position, normal, point.node | (colour + 1) << 16}};
            uint32_t hash = position * 73856093u ^ normal * 19349663u ^ point.node * 83492791u ^ colour * 2654435761u;
            for (int k = 0; k < uv_sets; k++) {
                hash = hash * 31 + uv[k];
                int *half = &made.key[3 + k / 4];
                *half = *half * 65599u + uv[k];
            }
            hash ^= hash >> 15;
            made.hash = hash;
            Seen *seen = find_seen(&table, &made);
            int id = seen->point - 1;
            if (id < 0) {
                if (positions >= 0 && positions < arrays->position_count && position >= 0 &&
                    position < arrays->positions[positions].count)
                    memcpy(&point.position, arrays->positions[positions].values + position * 3, 12);
                if (normals >= 0 && normals < arrays->normal_count && normal >= 0 &&
                    normal < arrays->normals[normals].count)
                    memcpy(&point.normal, arrays->normals[normals].values + normal * 3, 12);
                for (int k = 0; k < uv_sets; k++) {
                    int set = read_s16(b, at + 0x50 + 2 * k);
                    if (set < arrays->uv_count && uv[k] >= 0 && uv[k] < arrays->uvs[set].count)
                        memcpy(point.uv + 2 * k, arrays->uvs[set].values + uv[k] * 2, 8);
                }
                int dyed = colour >= 0 && colour < arrays->colours[colours].count;
                for (int k = 0; k < 3; k++)
                    point.uv[DYE_SLOT + k] = dyed ? arrays->colours[colours].values[colour * 3 + k] : 0.5f;
                id = part->point_count++;
                part->points = pool_grow(pool, part->points, &part->point_capacity, id + 1, sizeof(Point));
                part->points[id] = point;
                made.point = id + 1;
                *seen = made;
                if (part->point_count * 2u > table.size) make_seen_larger(pool, &table);
            }
            ids[i] = id;
        }
        add_primitive(pool, part, command & 0xf8, ids, count);
    }
}

// the bone has its own angles next to the bind matrix and the game goes by the angles
static void read_own_turn(Bytes b, int at, const Bone *parent, Bone *bone)
{
    float angle[3], size[3], *out = bone->turn;
    for (int k = 0; k < 3; k++) {
        size[k] = read_f32(b, at + 0x20 + 4 * k);
        angle[k] = read_f32(b, at + 0x2c + 4 * k) * 0.0174532925f;
        out[k * 4] = 1;
    }
    float sx = sinf(angle[0]), cx = cosf(angle[0]), sy = sinf(angle[1]), cy = cosf(angle[1]);
    float sz = sinf(angle[2]), cz = cosf(angle[2]);
    Vec3 own[3] = {vec3(cy * cz, cy * sz, -sy), vec3(sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy),
                   vec3(cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy)};
    Vec3 bind[3];
    for (int k = 0; k < 3; k++) {
        bind[k] = vec3(bone->bind[k], bone->bind[4 + k], bone->bind[8 + k]);
        own[k] = turn(parent->bind, scale(own[k], size[k]));
    }
    Vec3 back[3] = {cross(bind[1], bind[2]), cross(bind[2], bind[0]), cross(bind[0], bind[1])};
    float volume = dot(bind[0], back[0]);
    if (!(fabsf(volume) > 1e-9f)) return;
    for (int k = 0; k < 9; k++) out[k] = 0;
    for (int k = 0; k < 3; k++) {
        const float to[3] = {own[k].x, own[k].y, own[k].z}, from[3] = {back[k].x, back[k].y, back[k].z};
        for (int i = 0; i < 9; i++) out[i] += to[i / 3] * from[i % 3] / volume;
    }
}

static void read_bones(Pool *pool, Bytes b, int group, Model *m)
{
    m->bone_count = group_count(b, group);
    m->bones = NEW(pool, Bone, m->bone_count + 1);
    int *at = NEW(pool, int, m->bone_count + 1);
    for (int i = 0; i < m->bone_count; i++) {
        Bone *bone = &m->bones[i];
        bone->name = group_entry(b, group, i, &at[i]);
        bone->index = read_s32(b, at[i] + 12);
        bone->visible = read_s32(b, at[i] + 20) >> 8 & 1;
        for (int k = 0; k < 12; k++) bone->bind[k] = read_f32(b, at[i] + 0x70 + 4 * k);
        int parent = read_s32(b, at[i] + 0x5c);
        bone->parent = -1;
        for (int k = 0; parent && k < i; k++) {
            if (at[k] == at[i] + parent) bone->parent = k;
        }
        Vec3 offset = vec3(read_f32(b, at[i] + 0x38), read_f32(b, at[i] + 0x3c), read_f32(b, at[i] + 0x40));
        bone->joint = bone->parent < 0 ? offset : transform(m->bones[bone->parent].bind, offset);
        if (bone->parent >= 0) read_own_turn(b, at[i], &m->bones[bone->parent], bone);
    }
}

// exporters sometimes leave a unit change on the first bone and the game sets that bone itself
static void drop_root_scale(Model *m)
{
    if (!m->bone_count) return;
    const float *root = m->bones[0].bind;
    float size = sqrtf(root[0] * root[0] + root[4] * root[4] + root[8] * root[8]);
    if (!(size > 1e-3f) || fabsf(size - 1) < 0.01f) return;
    for (int i = 0; i < m->bone_count; i++) {
        for (int k = 0; k < 12; k++) m->bones[i].bind[k] /= size;
        m->bones[i].joint = scale(m->bones[i].joint, 1 / size);
    }
    for (int i = 0; i < m->part_count; i++) {
        Part *part = &m->parts[i];
        for (int k = 0; k < part->point_count; k++) {
            Point *point = &part->points[k];
            int is_blended = point->node < 0 || point->node >= m->node_count || m->node_bone[point->node] < 0;
            if (is_blended) point->position = scale(point->position, 1 / size);
        }
    }
}

// the lists that say which parts are drawn with which material and how bones mix
static void read_draw_lists(Pool *pool, Bytes b, int lists, int objects, Model *m, const Arrays *arrays)
{
    enum { END = 1, MIX = 3, DRAW = 4 };
    int object_count = objects ? group_count(b, objects) : 0;
    m->parts = NEW(pool, Part, MAX_PARTS);
    for (int list = 0; list < group_count(b, lists); list++) {
        int p;
        group_entry(b, lists, list, &p);
        for (int guard = 0; guard < 20000 && read_u8(b, p) != END; guard++) {
            int command = read_u8(b, p);
            if (command == 2 || command == 5 || command == 6) {
                p += 5;
            } else if (command == MIX) {
                int count = read_u8(b, p + 3);
                Blend blend = {count, NEW(pool, Weight, count + 1)};
                for (int i = 0; i < count; i++) {
                    int node = read_u16(b, p + 4 + 6 * i);
                    blend.weights[i] =
                        (Weight){node < m->node_count ? m->node_bone[node] : -1, read_f32(b, p + 6 + 6 * i)};
                }
                m->node_blend[read_u16(b, p + 1)] = blend;
                p += 4 + 6 * count;
            } else if (command == DRAW) {
                int material = read_u16(b, p + 1), object = read_u16(b, p + 3), at;
                if (object < object_count && material < m->material_count && m->part_count < MAX_PARTS) {
                    Part *part = &m->parts[m->part_count++];
                    part->name = group_entry(b, objects, object, &at);
                    part->material = material;
                    part->bone = read_u16(b, p + 5);
                    m->materials[material].draw_order = read_u8(b, p + 7);
                    read_part(pool, b, at, part, arrays);
                    m->triangle_count += part->triangle_count;
                }
                p += 8;
            } else {
                p++;
            }
        }
    }
}

static Model read_model(Pool *pool, Bytes b, int at)
{
    enum { LISTS, BONES, POSITIONS, NORMALS, COLOURS, UVS, MATERIALS, OBJECTS = 8 };
    Model m = {0};
    int version = read_s32(b, at + 8), newer = version >= 10, sections[14], section_count = newer ? 14 : 11;
    for (int i = 0; i < 14; i++) {
        int offset = i < section_count ? read_s32(b, at + 16 + 4 * i) : 0;
        sections[i] = offset ? at + offset : 0;
    }
    int header = at + 16 + 4 * section_count + 4, links = header + read_s32(b, header + 0x24);
    m.node_count = read_s32(b, links);
    if (m.node_count < 0 || m.node_count > MAX_NODES || !sections[BONES] || !sections[LISTS]) return (Model){0};

    read_bones(pool, b, sections[BONES], &m);
    m.node_bone = NEW(pool, int, m.node_count + 1);
    m.node_blend = NEW(pool, Blend, MAX_NODES);
    for (int i = 0; i < m.node_count; i++) {
        int bone = read_s32(b, links + 4 + 4 * i);
        m.node_bone[i] = bone < m.bone_count ? bone : -1;
    }

    // newer files have two more sections in the middle
    int materials = sections[MATERIALS + 2 * newer], objects = sections[OBJECTS + 2 * newer];
    m.material_count = materials ? group_count(b, materials) : 0;
    m.materials = NEW(pool, Material, m.material_count + 1);
    for (int i = 0; i < m.material_count; i++) {
        int p;
        const char *name = group_entry(b, materials, i, &p);
        read_material(b, p, version, name, &m.materials[i]);
    }

    Arrays arrays;
    arrays.positions = read_arrays(pool, b, sections[POSITIONS], 3, &arrays.position_count);
    arrays.normals = read_arrays(pool, b, sections[NORMALS], 3, &arrays.normal_count);
    arrays.uvs = read_arrays(pool, b, sections[UVS], 2, &arrays.uv_count);
    arrays.colours = read_colours(pool, b, sections[COLOURS], &arrays.colour_count);
    read_draw_lists(pool, b, sections[LISTS], objects, &m, &arrays);
    drop_root_scale(&m);
    return m;
}
