#pragma once
#include "mesh.h"

// the consoles colour mixing done eight pixels at a time

INLINE float8 mix_step(int op, float8 a, float8 b, float8 c, float8 d)
{
    int bias = op >> 16 & 3, subtract = op >> 18 & 1, clamps = op >> 19 & 1, gain = op >> 20 & 3;
    float8 r;
    if (bias == 3) {
        r = d + select8(subtract ? abs8(a - b) < splat(0.002f) : a > b, c, splat(0));
    } else {
        r = a + (b - a) * c;
        r = (subtract ? d - r : d + r) + (bias == 1 ? 0.5f : bias == 2 ? -0.5f : 0);
        r *= gain == 1 ? 2.f : gain == 2 ? 4.f : gain == 3 ? 0.5f : 1.f;
    }
    return clamps ? clamp8(r) : min8(max8(r, splat(-4)), splat(4));
}

static float get_constant(const Material *m, int which, int channel)
{
    if (which < 8) return 1 - which / 8.f;
    if (which < 12) return 0;
    if (which < 16) return m->constants[(which - 12) * 4 + channel];
    return m->constants[(which & 3) * 4 + (which - 16) / 4];
}

static void run_stages(const Material *m, float8 textures[MAX_LAYERS][4], const float8 *light, float8 *out)
{
    float8 registers[4][4];
    for (int i = 0; i < 16; i++) registers[i / 4][i % 4] = splat(m->registers[i]);
    for (int n = 0; n < m->stage_count; n++) {
        const Stage *s = &m->stages[n];
        const int *swizzle = m->swizzle + (s->alpha >> 2 & 3) * 4;
        int has_texture = s->layer >= 0 && s->layer < m->layer_count;
        int has_light = s->light_channel < 2 && !m->highlight_only[s->light_channel];
        float8 texture[4], in[4], colour[3], light_alpha = splat(s->light_channel < 2);
        for (int i = 0; i < 4; i++) texture[i] = has_texture ? textures[s->layer][swizzle[i]] : splat(1);

        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 4; j++) {
                int from = s->colour >> (12 - 4 * j) & 15;
                switch (from) {
                case 8: in[j] = texture[i]; break;
                case 9: in[j] = texture[3]; break;
                case 10: in[j] = has_light ? light[i] : splat(0); break;
                case 11: in[j] = light_alpha; break;
                case 12: in[j] = splat(1); break;
                case 13: in[j] = splat(0.5f); break;
                case 14: in[j] = splat(get_constant(m, s->colour_constant, i)); break;
                case 15: in[j] = splat(0); break;
                default: in[j] = registers[from / 2][from % 2 ? 3 : i];
                }
            }
            colour[i] = mix_step(s->colour, in[0], in[1], in[2], in[3]);
        }
        for (int j = 0; j < 4; j++) {
            int from = s->alpha >> (13 - 3 * j) & 7;
            switch (from) {
            case 4: in[j] = texture[3]; break;
            case 5: in[j] = light_alpha; break;
            case 6: in[j] = splat(get_constant(m, s->alpha_constant, 3)); break;
            case 7: in[j] = splat(0); break;
            default: in[j] = registers[from][3];
            }
        }
        float8 alpha = mix_step(s->alpha, in[0], in[1], in[2], in[3]);
        memcpy(registers[s->colour >> 22 & 3], colour, sizeof colour);
        registers[s->alpha >> 22 & 3][3] = alpha;
    }
    for (int i = 0; i < 4; i++) out[i] = clamp8(registers[0][i]);
}

static void sample_layers(const Material *m, int count, const float (*uv)[UV_SLOTS], const Vec3x8 *normal,
                          float8 out[MAX_LAYERS][4])
{
    for (int i = 0; i < m->layer_count; i++) {
        const Layer *l = &m->layers[i];
        float8 u, v;
        if (l->projection == 0 || l->projection == 2) {
            int slot = l->uv_row >= 5 ? (l->uv_row - 5) * 2 & 15 : 0;
            for (int k = 0; k < 8; k++) {
                u[k] = uv[k < count ? k : 0][slot];
                v[k] = uv[k < count ? k : 0][slot + 1];
            }
        } else {
            u = dot8v(*normal, l->axis_x) * 0.5f + 0.5f;
            v = 0.5f - dot8v(*normal, l->axis_y) * 0.5f;
        }
        float8 du = u - 0.5f, dv = v - 0.5f;
        u = (du * l->turn_cos + dv * l->turn_sin + 0.5f - l->move[0]) * l->scale[0];
        v = (dv * l->turn_cos - du * l->turn_sin - 0.5f + l->move[1]) * l->scale[1] + 1;
        memset(out[i], 0, sizeof out[i]);
        for (int k = 0; k < count; k++) {
            float got[4];
            sample(l->texture, l->wrap_u, l->wrap_v, u[k], v[k], stored, stored, got);
            for (int j = 0; j < 4; j++) out[i][j][k] = got[j];
        }
    }
}

INLINE int wrap_texel(int at, int size, int how)
{
    if (how == CLAMP) return min_int(max_int(at, 0), size - 1);
    int around = how == REPEAT ? size : size * 2;
    at = (at % around + around) % around;
    return at < size ? at : around - 1 - at;
}

// texels that are only grazed do not count since they often belong to what is next to it
static void mark_used(const Mesh *mesh, const int *t, const Layer *l, int slot, uint8_t *used)
{
    int width = l->texture->width, height = l->texture->height, found = 0;
    float x[3], y[3];
    for (int k = 0; k < 3; k++) {
        float du = mesh->uvs[t[k]][slot] - 0.5f, dv = mesh->uvs[t[k]][slot + 1] - 0.5f;
        x[k] = (du * l->turn_cos + dv * l->turn_sin + 0.5f - l->move[0]) * l->scale[0] * width - 0.5f;
        y[k] = ((dv * l->turn_cos - du * l->turn_sin - 0.5f + l->move[1]) * l->scale[1] + 1) * height - 0.5f;
    }
    float left = fminf(x[0], fminf(x[1], x[2])), right = fmaxf(x[0], fmaxf(x[1], x[2]));
    float top = fminf(y[0], fminf(y[1], y[2])), bottom = fmaxf(y[0], fmaxf(y[1], y[2]));
    if (!(right - left < width * 4 && bottom - top < height * 4 && fabsf(left) < 1e6f && fabsf(top) < 1e6f)) {
        memset(used, 1, width * height);
        return;
    }
    float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]), side = area < 0 ? -1 : 1;
    const float margin = 0.25f;
    float reach[3];
    for (int k = 0; k < 3; k++) {
        int n = (k + 1) % 3;
        reach[k] = -margin * sqrtf((x[n] - x[k]) * (x[n] - x[k]) + (y[n] - y[k]) * (y[n] - y[k])) - 1e-3f;
    }
    for (int v = (int)ceilf(top - margin); v <= bottom + margin; v++) {
        uint8_t *row = used + wrap_texel(v, height, l->wrap_v) * width;
        const float8 steps = {0, 1, 2, 3, 4, 5, 6, 7};
        for (int u = (int)ceilf(left - margin); u <= right + margin; u += 8) {
            float8 at = (float)u + steps;
            mask8 inside = at <= splat(right + margin);
            for (int k = 0; k < 3; k++) {
                int n = (k + 1) % 3;
                inside &= ((x[n] - x[k]) * (v - y[k]) - (y[n] - y[k]) * (at - x[k])) * side >= splat(reach[k]);
            }
            for (int left_over = lane_bits(inside); left_over; left_over &= left_over - 1) {
                row[wrap_texel(u + __builtin_ctz(left_over), width, l->wrap_u)] = 1;
                found = 1;
            }
        }
    }
    if (found) return;
    int u = lrintf((x[0] + x[1] + x[2]) / 3), v = lrintf((y[0] + y[1] + y[2]) / 3);
    used[wrap_texel(v, height, l->wrap_v) * width + wrap_texel(u, width, l->wrap_u)] = 1;
}

// colours next to the used parts of a texture would show as lines where two edges of a skin meet
static void extend_texture_edges(Pool *pool, Mesh *mesh)
{
    enum { MOST = 256, STEPS = 16 };
    const Texture *textures[MOST];
    uint8_t *used[MOST];
    int count = 0;
    for (int i = 0; i < mesh->material_count; i++) {
        Material *m = &mesh->materials[i];
        for (int k = 0; k < m->layer_count; k++) {
            Layer *l = &m->layers[k];
            int id = 0;
            while (id < count && textures[id] != l->texture) id++;
            if (!l->texture || id == MOST) continue;
            if (id == count) {
                textures[count++] = l->texture;
                used[id] = NEW(pool, uint8_t, l->texture->width * l->texture->height);
            }
            if (l->projection != FROM_UV) memset(used[id], 1, l->texture->width * l->texture->height);
        }
    }
    for (int i = 0; i < mesh->triangle_count; i++) {
        const Material *m = &mesh->materials[mesh->materials_of[i]];
        for (int k = 0; k < m->layer_count; k++) {
            const Layer *l = &m->layers[k];
            int id = 0;
            while (id < count && textures[id] != l->texture) id++;
            if (id == count || l->projection != FROM_UV) continue;
            mark_used(mesh, mesh->triangles + i * 3, l, m->simple || l->uv_row < 5 ? 0 : (l->uv_row - 5) * 2 & 15,
                      used[id]);
        }
    }
    for (int id = 0; id < count; id++) {
        int width = textures[id]->width, height = textures[id]->height, end = 0;
        uint32_t *pixels = (uint32_t *)textures[id]->pixels;
        int *queue = NEW_RAW(pool, int, width *height);
        for (int i = 0; i < width * height; i++) {
            // the ones in the middle have nothing to give
            if (!used[id][i]) continue;
            int is_inside = i >= width && i < width * (height - 1) && used[id][i - width] && used[id][i + width] &&
                            used[id][i - 1] && used[id][i + 1];
            if (!is_inside) queue[end++] = i;
        }
        for (int step = 0, next = 0; step < STEPS; step++) {
            for (int stop = end; next < stop; next++) {
                int at = queue[next], x = at % width, y = at / width;
                const int beside[4] = {x ? at - 1 : at, x < width - 1 ? at + 1 : at, y ? at - width : at,
                                       y < height - 1 ? at + width : at};
                for (int k = 0; k < 4; k++) {
                    if (used[id][beside[k]]) continue;
                    used[id][beside[k]] = 1;
                    pixels[beside[k]] = pixels[at];
                    queue[end++] = beside[k];
                }
            }
        }
    }
}

static void drop_reflections(const Material *m, float8 textures[MAX_LAYERS][4])
{
    for (int i = 0; i < m->layer_count; i++) {
        if (m->layers[i].projection != FROM_UV) memset(textures[i], 0, 3 * sizeof(float8));
    }
}

static void get_full_light(const Material *m, float8 *light)
{
    for (int i = 0; i < 3; i++) light[i] = splat(m->full_light * m->tint[i]);
}

INLINE Vec3x8 spread(Vec3 v) { return (Vec3x8){splat(v.x), splat(v.y), splat(v.z)}; }

INLINE int passes(int how, float value, float limit)
{
    switch (how) {
    case 0: return 0;
    case 1: return value < limit;
    case 2: return value == limit;
    case 3: return value <= limit;
    case 4: return value > limit;
    case 5: return value != limit;
    case 6: return value >= limit;
    default: return 1;
    }
}

// how much of a pixel a cutout material covers
static float get_coverage(const Material *m, const Mesh *mesh, const int *t, float b, float c)
{
    float a = 1 - b - c, uv[1][UV_SLOTS], alpha;
    for (int k = 0; k < (m->simple ? 2 : UV_SLOTS); k++)
        uv[0][k] = mesh->uvs[t[0]][k] * a + mesh->uvs[t[1]][k] * b + mesh->uvs[t[2]][k] * c;
    if (m->simple) {
        const Layer *l = &m->layers[0];
        float got[4];
        sample(l->texture, l->wrap_u, l->wrap_v, uv[0][0], uv[0][1], stored, stored, got);
        alpha = got[3];
    } else {
        Vec3 normal =
            unit(add(add(scale(mesh->normals[t[0]], a), scale(mesh->normals[t[1]], b)), scale(mesh->normals[t[2]], c)));
        Vec3x8 normals = spread(normal);
        float8 textures[MAX_LAYERS][4], light[3], got[4];
        get_full_light(m, light);
        sample_layers(m, 1, uv, &normals, textures);
        run_stages(m, textures, light, got);
        alpha = got[3][0];
    }
    // compared in whole steps as the console does
    int test = m->alpha_test;
    float whole = (int)(alpha * 255 + 0.5f);
    int first = passes(test >> 16 & 7, whole, test & 255), second = passes(test >> 19 & 7, whole, test >> 8 & 255),
        kept;
    switch (test >> 22 & 3) {
    case 0: kept = first && second; break;
    case 1: kept = first || second; break;
    case 2: kept = first != second; break;
    default: kept = first == second;
    }
    return !kept ? 0 : m->blend ? alpha : 1;
}

enum { MAX_MEASURED = 256 };

static int is_set_up_like(const Material *a, const Material *b)
{
    if (a->layer_count != b->layer_count || a->stage_count != b->stage_count || a->blend != b->blend) return 0;
    for (int i = 0; i < a->layer_count; i++) {
        const Layer *of_a = &a->layers[i], *of_b = &b->layers[i];
        if (of_a->texture != of_b->texture || of_a->projection != of_b->projection) return 0;
    }
    return !memcmp(a->stages, b->stages, a->stage_count * sizeof *a->stages) &&
           !memcmp(a->registers, b->registers, sizeof a->registers) &&
           !memcmp(a->constants, b->constants, sizeof a->constants);
}

// share of each materials brightness that comes from reflections
static void measure_reflections(Mesh *mesh, Vec3 towards_camera)
{
    float total[MAX_MEASURED] = {0}, reflected[MAX_MEASURED] = {0};
    int passed[MAX_MEASURED] = {0}, count[MAX_MEASURED] = {0}, group[MAX_MEASURED];
    for (int i = 0; i < mesh->triangle_count; i++) {
        if (mesh->materials_of[i] < MAX_MEASURED) count[mesh->materials_of[i]]++;
    }
    // one surface split in two has to come out the same
    for (int i = 0; i < MAX_MEASURED; i++) {
        group[i] = i;
        for (int k = 0; k < i && count[i] && group[i] == i; k++) {
            if (count[k] && is_set_up_like(&mesh->materials[i], &mesh->materials[k])) group[i] = k;
        }
    }
    for (int i = 0; i < mesh->triangle_count; i++) {
        int id = mesh->materials_of[i], point = mesh->triangles[i * 3];
        // spread over the whole part
        if (id >= MAX_MEASURED || passed[id]++ % (count[id] / 800 + 1)) continue;
        const Material *m = &mesh->materials[id];
        if (!m->reflects || dot(mesh->normals[point], towards_camera) <= 0) continue;
        float8 textures[MAX_LAYERS][4], with[4], without[4], light[3];
        for (int k = 0; k < 3; k++) light[k] = splat(m->full_light);
        Vec3x8 normal = spread(mesh->normals[point]);
        sample_layers(m, 1, (const float(*)[UV_SLOTS])mesh->uvs[point], &normal, textures);
        run_stages(m, textures, light, with);
        drop_reflections(m, textures);
        run_stages(m, textures, light, without);
        float full = with[0][0] + with[1][0] + with[2][0];
        total[group[id]] += full;
        reflected[group[id]] += fmaxf(0, full - without[0][0] - without[1][0] - without[2][0]);
    }
    for (int i = 0; i < MAX_MEASURED; i++) {
        if (!count[i]) continue;
        float share = clamp01((reflected[group[i]] / fmaxf(total[group[i]], 1e-4f) - 0.12f) / 0.25f);
        mesh->materials[i].mirror = share * share * (3 - 2 * share);
    }
}

#define LINING_GAP 0.006f

static void find_see_through(Mesh *mesh)
{
    float sum[MAX_MEASURED] = {0};
    int seen[MAX_MEASURED] = {0}, empty[MAX_MEASURED] = {0}, tinted[MAX_MEASURED] = {0},
        step = max_int(1, mesh->triangle_count / 6000);
    for (int i = 0; i < mesh->triangle_count; i += step) {
        int id = mesh->materials_of[i];
        if (id >= MAX_MEASURED || !mesh->materials[id].cutout || seen[id] >= 200) continue;
        float alpha = get_coverage(&mesh->materials[id], mesh, mesh->triangles + i * 3, 0.33f, 0.33f);
        sum[id] += alpha;
        empty[id] += alpha <= 0.1f;
        tinted[id] += alpha > 0.1f && alpha < 0.9f;
        seen[id]++;
    }
    for (int i = 0; i < MAX_MEASURED; i++) {
        if (!seen[i]) continue;
        mesh->materials[i].see_through = mesh->materials[i].additive || sum[i] < 0.5f * seen[i];
        // hair is empty between its strands but glass never is
        mesh->materials[i].glassy = tinted[i] > 0.05f * seen[i] && empty[i] < 0.01f * seen[i];
    }
}

// the game hides the inside of hair which leaves gaps next to faces but capes have a lining there
static void find_open_sheets(Mesh *mesh)
{
    enum { SPOTS = 40 };
    for (int id = 0; id < mesh->material_count; id++) {
        Material *m = &mesh->materials[id];
        if (!m->cutout || !m->shaded || m->additive || m->see_through || m->glassy || (m->cull != 1 && m->cull != 2))
            continue;
        int own = 0, tried = 0, lined = 0;
        for (int i = 0; i < mesh->triangle_count; i++) own += mesh->materials_of[i] == id;
        for (int i = 0, nth = 0; i < mesh->triangle_count; i++) {
            if (mesh->materials_of[i] != id || nth++ % (own / SPOTS + 1)) continue;
            const int *t = mesh->triangles + i * 3;
            Vec3 middle = scale(add(add(mesh->positions[t[0]], mesh->positions[t[1]]), mesh->positions[t[2]]), 1 / 3.f);
            Vec3 normal = cross(sub(mesh->positions[t[1]], mesh->positions[t[0]]),
                                sub(mesh->positions[t[2]], mesh->positions[t[0]]));
            tried++;
            for (int k = 0; k < mesh->triangle_count; k++) {
                const int *o = mesh->triangles + k * 3;
                Vec3 gap =
                    sub(scale(add(add(mesh->positions[o[0]], mesh->positions[o[1]]), mesh->positions[o[2]]), 1 / 3.f),
                        middle);
                if (dot(gap, gap) > LINING_GAP * LINING_GAP) continue;
                Vec3 other = cross(sub(mesh->positions[o[1]], mesh->positions[o[0]]),
                                   sub(mesh->positions[o[2]], mesh->positions[o[0]]));
                if (dot(other, normal) >= 0) continue;
                lined++;
                break;
            }
        }
        if (lined * 7 < tried) m->cull = 0, m->opened = 1;
    }
}
