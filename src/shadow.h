#pragma once
#include "mesh.h"

enum { MAX_SAMPLES = 24, PROBES = 6, COVER_SIDE = 6 };

typedef struct {
    Vec3 x, y, to;
    float scale, offset_x, offset_y;
    int size;
    float *depth;
} ShadowMap;

typedef struct {
    uint8_t of[COVER_SIDE][COVER_SIDE], least, most;
} Cover;

// solid ones first and then the sheets
typedef struct {
    const int *triangles;
    int solid, sheets;
    const Cover *cover;
} Casters;

// each light is an area made of many small ones
typedef struct {
    int count, probes[PROBES];
    Vec3 to[MAX_SAMPLES];
    ShadowMap maps[MAX_SAMPLES];
} AreaLight;

static void draw_shadow_map(ShadowMap *map, const Mesh *mesh, const Casters *casters, Vec3 to, int least_cover,
                            float *scratch)
{
    const int *triangles = casters->triangles, count = casters->solid + casters->sheets;
    int size = map->size, points = mesh->point_count;
    float *u = scratch, *v = scratch + points, *d = scratch + points * 2;
    map->to = to;
    map->x = sideways(to);
    map->y = cross(to, map->x);
    for (int i = 0; i < points; i++) {
        Vec3 p = mesh->positions[i];
        u[i] = dot(p, map->x);
        v[i] = dot(p, map->y);
        d[i] = dot(mesh->flat[i], to);
    }
    float left = 1e9f, right = -1e9f, top = 1e9f, bottom = -1e9f;
    for (int i = 0; i < count * 3; i++) {
        float a = u[triangles[i]], b = v[triangles[i]];
        left = fminf(left, a);
        right = fmaxf(right, a);
        top = fminf(top, b);
        bottom = fmaxf(bottom, b);
    }
    map->scale = (size - 4) / fmaxf(right - left, bottom - top);
    map->offset_x = 2 - left * map->scale;
    map->offset_y = 2 - top * map->scale;
    for (int i = 0; i < points; i++) {
        u[i] = u[i] * map->scale + map->offset_x;
        v[i] = v[i] * map->scale + map->offset_y;
    }
    for (int i = 0; i < size * size; i++) map->depth[i] = -1e9f;

    static const float steps[] = {0, 1, 2, 3, 4, 5, 6, 7};
    const wide ramp = load_wide(steps);
    for (int i = 0; i < count; i++) {
        int a = triangles[i * 3], b = triangles[i * 3 + 1], c = triangles[i * 3 + 2];
        float x0 = u[a], y0 = v[a], z0 = d[a];
        float x1 = u[b] - x0, y1 = v[b] - y0, z1 = d[b] - z0;
        float x2 = u[c] - x0, y2 = v[c] - y0, z2 = d[c] - z0;
        float area = x1 * y2 - x2 * y1;
        if (fabsf(area) < 1e-9f) continue;
        const Cover *cover = i < casters->solid ? 0 : &casters->cover[i - casters->solid];
        if (cover && cover->most <= least_cover) continue;
        if (cover && cover->least > least_cover) cover = 0;
        int from_x = max_int(0, (int)(x0 + fminf(0, fminf(x1, x2)))),
            to_x = min_int(size - 1, (int)(x0 + fmaxf(0, fmaxf(x1, x2))) + 1);
        int from_y = max_int(0, (int)(y0 + fminf(0, fminf(y1, y2)))),
            to_y = min_int(size - 1, (int)(y0 + fmaxf(0, fmaxf(y1, y2))) + 1);

        // weights of the second and third corner and how they change per pixel
        float inverse = 1 / area, fx = from_x - x0, fy = from_y - y0;
        float b_dx = y2 * inverse, b_dy = -x2 * inverse, c_dx = -y1 * inverse, c_dy = x1 * inverse;
        float z_dx = b_dx * z1 + c_dx * z2, z_dy = b_dy * z1 + c_dy * z2;
        float b_row = fx * b_dx + fy * b_dy, c_row = fx * c_dx + fy * c_dy, z_row = z0 + fx * z_dx + fy * z_dy;
        for (int y = from_y; y <= to_y; y++, b_row += b_dy, c_row += c_dy, z_row += z_dy) {
            float *row = map->depth + y * size;
            wide wb = b_row + b_dx * ramp, wc = c_row + c_dx * ramp, z = z_row + z_dx * ramp;
            for (int x = from_x; x <= to_x; x += WIDE, wb += b_dx * WIDE, wc += c_dx * WIDE, z += z_dx * WIDE) {
                wide old = load_wide(row + x), inside = min_wide(min_wide(wb, wc), 1 - wb - wc);
                if (!cover) {
                    store_wide(row + x, select_wide(inside >= 0, max_wide(old, z), old));
                    continue;
                }
                int left = wide_bits(inside >= 0 & z > old);
                for (; left; left &= left - 1) {
                    int k = __builtin_ctz(left);
                    int cb = min_int(COVER_SIDE - 1, wb[k] * COVER_SIDE),
                        cc = min_int(COVER_SIDE - 1, wc[k] * COVER_SIDE);
                    if (cover->of[cc][cb] > least_cover) row[x + k] = z[k];
                }
            }
        }
    }
}

// one where the light reaches and zero in shadow
INLINE float8 look_up(const ShadowMap *map, Vec3x8 at, float8 bias, int lanes)
{
    float8 u = dot8v(at, map->x) * map->scale + map->offset_x, v = dot8v(at, map->y) * map->scale + map->offset_y;
    float8 d = dot8v(at, map->to) + bias;
    int size = map->size;
    mask8 x = whole8(u), y = whole8(v), start = y * size + x,
          wanted = mask_of(lanes) & x >= 0 & y >= 0 & x < size - 1 & y < size - 1;
    if (!lane_bits(wanted)) return splat(1);
    float8 fx = u - __builtin_convertvector(x, float8), fy = v - __builtin_convertvector(y, float8);
    float8 left_x = 1 - fx, left_y = 1 - fy, none = splat(0);
    float8 out = select8(d >= pick8(map->depth, start, wanted), left_x * left_y, none) +
                 select8(d >= pick8(map->depth, start + 1, wanted), fx * left_y, none) +
                 select8(d >= pick8(map->depth, start + size, wanted), left_x * fy, none) +
                 select8(d >= pick8(map->depth, start + size + 1, wanted), fx * fy, none);
    return select8(wanted, out, splat(1));
}

static AreaLight *make_area_lights(Pool *pool, const Pose *pose, const Mesh *mesh, const Casters *casters, int map_size)
{
    AreaLight *areas = NEW(pool, AreaLight, pose->light_count);
    float *scratch = NEW(pool, float, mesh->point_count * 3 + 8);
    int maps = 0;
    for (int i = 0; i < pose->light_count; i++) {
        const Light *light = &pose->lights[i];
        AreaLight *area = &areas[i];
        int broad = light->angle > 0.3f;
        Vec3 x = sideways(light->to), y = cross(light->to, x);
        area->count = !light->casts_shadow ? 4 : broad ? 24 : 16;
        for (int k = 0; k < area->count; k++) {
            double r = tan(light->angle / 2) * sqrt((k + 0.5) / area->count), angle = k * 2.399963;
            area->to[k] = unit(add(light->to, add(scale(x, r * cos(angle)), scale(y, r * sin(angle)))));
        }
        for (int k = 1; k < PROBES; k++) area->probes[k] = area->count - k;
        for (int k = 0; light->casts_shadow && k < area->count; k++, maps++) {
            if (!pool->shadow_maps[maps]) pool->shadow_maps[maps] = NEW_RAW(pool, float, map_size *map_size + 8);
            area->maps[k].size = map_size;
            area->maps[k].depth = pool->shadow_maps[maps];
            // blender spreads shadow edges of small lights wider than the light itself
            Vec3 to = area->to[k], off_centre = sub(scale(to, 1 / dot(to, light->to)), light->to);
            // half clear hair stops half of the samples
            int least_cover = 255 * ((k * 13 % area->count) + 0.5f) / area->count;
            draw_shadow_map(&area->maps[k], mesh, casters, unit(add(light->to, scale(off_centre, broad ? 1 : 2))),
                            least_cover, scratch);
        }
    }
    return areas;
}
