#pragma once
#include "combiner.h"
#include "shadow.h"

#define ROUGH4 (ROUGHNESS * ROUGHNESS * ROUGHNESS * ROUGHNESS)
#define PI 3.14159265f

#define EDGE_SHINE 1.5f        // extra shine at grazing angles
#define EDGE_SHINE_DARK 0.5f   // how much of that black surfaces keep
#define EDGE_SHINE_LIGHTS 0.7f // how much of it comes from the lights
#define CREASE_DEPTH 0.35f     // how much folds dim the lights in front
#define SHALLOW_FOLD 0.2f      // bends flatter than this are only the triangles of a round surface
#define RIM_BOOST 5.0f         // lifts weak light from behind at the outline
#define RIM_LIMIT 0.5f         // and stops strong light there from turning white
#define RIM_WIDTH 1.8f
#define RIM_ANGLE 0.15f
#define SHADOW_LIFT 0.012f     // keeps surfaces from shading themselves
#define GAME_SHADING 0.6f      // how far mirrors go towards the games own shading
#define GAME_HAZE (11 / 255.f) // black never gets darker than this in game
#define SHADOWED_REFLECTION 0.5f
#define SHINE_TINT 0.9f  // how much shine picks up the colour of the surface
#define FRONT_SHINE 1.5f // highlights from the lights in front
#define PALE_START 0.55f // surfaces lighter than normal skin get less light
#define PALE_RANGE 0.3f
#define GLOW_START 0.7f       // unlit parts darker than this do not glow
#define BLOOM_LARGEST 0.12f    // a skin where more than this glows is just flat
#define FAINT_REFLECTION 0.4f // how much is kept on parts that are not mirrors

typedef struct {
    Vec3 right, up, back, eye;
} View;
typedef struct {
    int triangle;
    float b, c;
} Hit;

// what reaches a pixel from one light before folds dim it
typedef struct {
    float diffuse, shine, unblocked;
} Reached;

typedef struct {
    const Pose *pose;
    const Mesh *mesh;
    const AreaLight *areas;
    const int *triangles;
    View view;
    int width, height, key_light;
    float focal;
    const float *depth, *veil_depth, *outline_distance;
    float *out, *halo, *glow;
    Reached *reached; // kept from the first pass for the second
    float *sent_on;   // light that each pixel throws at the ones around it
    float *normals;   // as seen by the camera
    float *open_sky;  // how much sky each pixel sees and what light it gets instead
    int is_first_pass;
} Scene;

// up to eight pixels of one material
typedef struct {
    int count, lanes, x[8], y[8];
    float uv[8][UV_SLOTS];
    Vec3x8 shadow_point, normal, view_normal, to_eye;
    float8 inverse_depth, facing, pale;
} Surface;

typedef struct {
    float8 diffuse[3], shine[3], front;
} Lighting;

INLINE Vec3 blend3(const Vec3 *v, const float *w)
{
    return vec3(v[0].x * w[0] + v[1].x * w[1] + v[2].x * w[2], v[0].y * w[0] + v[1].y * w[1] + v[2].y * w[2],
                v[0].z * w[0] + v[1].z * w[1] + v[2].z * w[2]);
}

INLINE Vec3x8 unit8(Vec3x8 a)
{
    float8 s = 1 / sqrt8(dot8(a, a));
    return (Vec3x8){a.x * s, a.y * s, a.z * s};
}

INLINE void gather(const Scene *scene, int uv_slots, int count, const int *x, const int *y, const Hit *const *hits,
                   Surface *s)
{
    const Mesh *mesh = scene->mesh;
    const float *depth = scene->veil_depth ? scene->veil_depth : scene->depth;
    s->count = count;
    s->lanes = (1 << count) - 1;
    for (int k = 0; k < 8; k++) {
        int from = k < count ? k : 0;
        const Hit *hit = hits[from];
        const int *t = scene->triangles + hit->triangle * 3;
        const float w[3] = {1 - hit->b - hit->c, hit->b, hit->c};
        const Vec3 corners[3] = {mesh->positions[t[0]], mesh->positions[t[1]], mesh->positions[t[2]]};
        const Vec3 normals[3] = {mesh->normals[t[0]], mesh->normals[t[1]], mesh->normals[t[2]]};
        Vec3 at = blend3(corners, w), normal = unit(blend3(normals, w)), to_eye = sub(scene->view.eye, at);
        if (dot(normal, to_eye) < 0) {
            Vec3 flat = cross(sub(corners[1], corners[0]), sub(corners[2], corners[0]));
            if (dot(flat, to_eye) < 0) flat = scale(flat, -1);
            if (dot(normal, flat) < 0) normal = scale(normal, -1);
        }
        // shadows are read from a rounded surface so flat triangles leave no teeth
        Vec3 lift = {0};
        for (int j = 0; j < 3; j++) {
            float dip = dot(sub(at, corners[j]), normals[j]);
            if (dip < 0) lift = add(lift, scale(normals[j], -dip * w[j]));
        }
        set_lane(&s->shadow_point, k, add(at, lift));
        set_lane(&s->normal, k, normal);
        set_lane(&s->to_eye, k, to_eye);
        s->x[k] = x[from];
        s->y[k] = y[from];
        s->inverse_depth[k] = depth[y[from] * scene->width + x[from]];
        s->pale[k] =
            mesh->uvs[t[0]][PALE_SLOT] * w[0] + mesh->uvs[t[1]][PALE_SLOT] * w[1] + mesh->uvs[t[2]][PALE_SLOT] * w[2];
        for (int j = 0; k < count && j < uv_slots; j++) {
            s->uv[k][j] = mesh->uvs[t[0]][j] * w[0] + mesh->uvs[t[1]][j] * w[1] + mesh->uvs[t[2]][j] * w[2];
        }
    }
    s->to_eye = unit8(s->to_eye);
    s->facing = dot8(s->normal, s->to_eye);
    s->view_normal = (Vec3x8){dot8v(s->normal, scene->view.right), dot8v(s->normal, scene->view.up),
                              dot8v(s->normal, scene->view.back)};
}

INLINE float8 arccos8(float8 x)
{
    float8 a = min8(abs8(x), splat(1));
    float8 r = sqrt8(1 - a) * (1.5707288f + a * (-0.2121144f + a * (0.0742610f - a * 0.0187293f)));
    return select8(x < splat(0), PI - r, r);
}

INLINE float8 visible_sky(float8 towards, float8 slope, float8 horizon)
{
    float8 c = sqrt8(max8(1 - horizon * horizon, splat(0)));
    return towards * (1 - horizon * horizon) + slope * (arccos8(horizon) - horizon * c);
}

// how much sky a point sees past its neighbours in the picture and what light they send instead
static float8 get_open_sky(const Scene *scene, const Surface *s, float8 *bounced)
{
    for (int j = 0; j < 3; j++) bounced[j] = splat(0);
    const Vec3x8 n = s->view_normal;
    float8 z = 1 / s->inverse_depth, radius = scene->focal * s->inverse_depth, seen = splat(0), from_x, from_y;
    mask8 spot;
    for (int k = 0; k < 8; k++) {
        from_x[k] = s->x[k];
        from_y[k] = s->y[k];
        spot[k] = (s->x[k] * 5 + s->y[k] * 3) % 9;
    }
    const mask8 own = mask_of(s->lanes);
    for (int turn = 0; turn < 4; turn++) {
        float8 cosine = pick8(directions[turn * 9], spot * 2, own),
               sine = pick8(directions[turn * 9] + 1, spot * 2, own);
        float8 slope = n.x * cosine + n.y * sine;
        float8 low = select8(n.z > splat(1e-3f), -slope / max8(n.z, splat(1e-3f)), splat(1e3f));
        float8 start = low / sqrt8(1 + low * low), top = start, full = visible_sky(n.z, slope, start), left = full;
        for (int step = 1; step <= 6; step++) {
            float8 r = radius * ((step - 0.5f) * (step - 0.5f) / 36) + 1, x = from_x + cosine * r,
                   y = from_y - sine * r;
            mask8 px = whole8(x), py = whole8(y), place = py * scene->width + px,
                  inside = own & px >= 0 & py >= 0 & px < scene->width & py < scene->height;
            float8 found = pick8(scene->depth, place, inside);
            float8 rise = z - 1 / max8(found, splat(1e-6f)), run = r * z / scene->focal,
                   length = sqrt8(rise * rise + run * run);
            mask8 blocks = found > splat(0) & rise <= splat(0.8f);
            float8 before = top;
            top = select8(blocks, max8(top, rise / length - SHALLOW_FOLD), top);
            if (!lane_bits(top > before)) continue;
            float8 was_left = left;
            left = visible_sky(n.z, slope, top);
            float8 covered = (was_left - left) / max8(full, splat(1e-4f));
            mask8 sends = top > before & full > splat(1e-4f);
            for (int j = 0; j < 3; j++)
                bounced[j] += pick8(scene->sent_on + j, place * 3, sends) * select8(sends, covered, splat(0)) * 0.25f;
        }
        seen += select8((top > start) & (full > splat(1e-4f)), clamp8(left / max8(full, splat(1e-4f))), splat(1));
    }
    return seen * 0.25f;
}

// the few directions each pixel looks in differ from its neighbours so nine of them together see all around
static void measure_open_sky(const Scene *scene)
{
    const int width = scene->width, height = scene->height;
    float *all = scene->open_sky, *rough = all + width * height * 4;
    for (int at = 0, end = width * height; at < end;) {
        Surface s = {0};
        int from[8];
        for (; at < end && s.count < 8; at++) {
            const float *n = scene->normals + at * 3;
            if (!n[0] && !n[1] && !n[2]) continue;
            int k = s.count++;
            from[k] = at;
            s.x[k] = at % width, s.y[k] = at / width;
            s.view_normal.x[k] = n[0], s.view_normal.y[k] = n[1], s.view_normal.z[k] = n[2];
        }
        for (int k = 0; k < 8; k++) s.inverse_depth[k] = k < s.count ? scene->depth[from[k]] : 1;
        s.lanes = (1 << s.count) - 1;
        float8 bounced[3], sky = get_open_sky(scene, &s, bounced);
        for (int k = 0; k < s.count; k++) {
            float *to = rough + from[k] * 4;
            to[0] = sky[k], to[1] = bounced[0][k], to[2] = bounced[1][k], to[3] = bounced[2][k];
        }
    }
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const int at = y * width + x;
            const float *n = scene->normals + at * 3;
            if (!n[0] && !n[1] && !n[2]) continue;
            float sum[4] = {0}, whole = 0;
            for (int j = y > 0 ? y - 1 : 0; j <= y + 1 && j < height; j++) {
                for (int i = x > 0 ? x - 1 : 0; i <= x + 1 && i < width; i++) {
                    const int near_by = j * width + i;
                    const float *m = scene->normals + near_by * 3;
                    if (fabsf(scene->depth[at] / fmaxf(scene->depth[near_by], 1e-6f) - 1) > 0.005f) continue;
                    if (m[0] * n[0] + m[1] * n[1] + m[2] * n[2] < 0.5f) continue;
                    for (int k = 0; k < 4; k++) sum[k] += rough[near_by * 4 + k];
                    whole++;
                }
            }
            for (int k = 0; k < 4; k++) all[at * 4 + k] = sum[k] / fmaxf(whole, 1);
        }
    }
}

// lit colour without reflections and the part that glows by itself
static void get_colour(const Material *m, const Surface *s, float8 *colour, float8 *glow)
{
    if (m->simple) {
        const Layer *l = &m->layers[0];
        for (int k = 0; k < 8; k++) {
            float got[4];
            const float *uv = s->uv[k < s->count ? k : 0];
            sample(l->texture, l->wrap_u, l->wrap_v, uv[0], uv[1], linear, stored, got);
            for (int j = 0; j < 3; j++) colour[j][k] = got[j];
        }
        return;
    }
    float8 textures[MAX_LAYERS][4], light[3], lit[4], unlit[4];
    const float8 dark[3] = {splat(0), splat(0), splat(0)};
    get_full_light(m, light);
    for (int j = 0; j < 3 && m->dyed == DYED; j++) {
        float8 dye = splat(1);
        for (int k = 0; k < s->count; k++) dye[k] = fminf(1, m->strength * s->uv[k][DYE_SLOT + j] / m->full_light);
        light[j] *= dye;
    }
    sample_layers(m, s->count, s->uv, &s->normal, textures);
    drop_reflections(m, textures);
    run_stages(m, textures, light, lit);
    if (m->uses_light) run_stages(m, textures, dark, unlit);
    for (int j = 0; j < 3; j++) {
        if (m->uses_light) glow[j] = min8(lit[j], unlit[j]);
        colour[j] = lit[j] - glow[j];
        for (int k = 0; k < s->count; k++) colour[j][k] = to_linear(colour[j][k]);
    }
}

typedef struct {
    float light, weight;
} Paleness;

// pale parts need less light to keep their detail and it is evened out so lines drawn on them get the same
static void find_pale_parts(Pool *pool, Mesh *mesh)
{
    enum { SPOTS = 7, PASSES = 12 };
    static const float spots[SPOTS][2] = {{0.33f, 0.33f}, {0.1f, 0.1f},  {0.8f, 0.1f}, {0.1f, 0.8f},
                                          {0.45f, 0.45f}, {0.45f, 0.1f}, {0.1f, 0.45f}};
    int points = mesh->point_count, triangles = mesh->triangle_count, size = 1;
    while (size < points * 2) size *= 2;
    int *taken = NEW(pool, int, size), *same = NEW(pool, int, points + 1);
    for (int i = 0; i < points; i++) {
        uint32_t at = hash_position(mesh->positions[i]);
        at ^= at >> 15;
        while (taken[at &= size - 1] && !is_same_place(mesh->positions[taken[at] - 1], mesh->positions[i])) at++;
        if (!taken[at]) taken[at] = i + 1;
        same[i] = taken[at] - 1;
    }

    Paleness *of = NEW(pool, Paleness, triangles + 1), *at_point = NEW(pool, Paleness, points + 1);
    float *areas = NEW(pool, float, triangles + 1), *around = NEW(pool, float, points + 1);
    float whole = 0, lit = 0;
    for (int i = 0; i < triangles; i++) {
        Material *m = &mesh->materials[mesh->materials_of[i]];
        const int *t = mesh->triangles + i * 3;
        Vec3 a = mesh->positions[t[0]];
        Vec3 across = cross(sub(mesh->positions[t[1]], a), sub(mesh->positions[t[2]], a));
        float area = sqrtf(dot(across, across));
        whole += area;
        if (!m->shaded || m->additive) continue;
        Surface s = {.count = SPOTS, .normal = spread(mesh->normals[t[0]])};
        for (int k = 0; k < SPOTS; k++) {
            float b = spots[k][0], c = spots[k][1];
            for (int j = 0; j < UV_SLOTS; j++)
                s.uv[k][j] = mesh->uvs[t[0]][j] * (1 - b - c) + mesh->uvs[t[1]][j] * b + mesh->uvs[t[2]][j] * c;
        }
        float8 colour[3], glow[3];
        get_colour(m, &s, colour, glow);
        float light = 0;
        for (int k = 0; k < SPOTS; k++)
            light += (colour[0][k] * 0.2126f + colour[1][k] * 0.7152f + colour[2][k] * 0.0722f) / SPOTS;
        for (int k = 0; k < SPOTS && m->uses_light && !m->simple; k++) {
            if (fmaxf(glow[0][k], fmaxf(glow[1][k], glow[2][k])) <= GLOW_START) continue;
            m->lit_area += area / SPOTS;
            lit += area / SPOTS;
        }
        // pale spots between dark ones still count as pale
        of[i].weight = light * light + 1e-4f;
        of[i].light = light * of[i].weight;
        areas[i] = area;
        for (int k = 0; k < 3; k++) around[same[t[k]]] += areas[i];
    }
    // the bright spots of an eye are too small to be a lamp
    for (int i = 0; i < mesh->material_count; i++) {
        mesh->materials[i].lit = mesh->materials[i].lit_area > 0 && lit > whole * 0.001f && lit < whole * BLOOM_LARGEST;
    }
    for (int pass = 0; pass < PASSES; pass++) {
        for (int i = 0; pass && i < triangles; i++) {
            of[i] = (Paleness){0};
            for (int k = 0; k < 3; k++) {
                const Paleness *corner = &at_point[same[mesh->triangles[i * 3 + k]]];
                of[i].light += corner->light / 3;
                of[i].weight += corner->weight / 3;
            }
        }
        memset(at_point, 0, sizeof *at_point * points);
        for (int i = 0; i < triangles * 3; i++) {
            int point = same[mesh->triangles[i]];
            float share = areas[i / 3] / (around[point] + 1e-12f);
            at_point[point].light += of[i / 3].light * share;
            at_point[point].weight += of[i / 3].weight * share;
        }
    }
    for (int i = 0; i < points; i++) {
        const Paleness *here = &at_point[same[i]];
        mesh->uvs[i][PALE_SLOT] = clamp01((here->light / (here->weight + 1e-12f) - PALE_START) / PALE_RANGE);
    }
}

// thin parts like hair have another edge close by and would turn white all over
static float get_thickness(const Scene *scene, const Surface *s, int k, float step)
{
    float x = s->view_normal.x[k], y = s->view_normal.y[k], scale = step / (sqrtf(x * x + y * y) + 1e-6f);
    int px = s->x[k] - (int)(x * scale), py = s->y[k] + (int)(y * scale);
    if (px < 0 || py < 0 || px >= scene->width || py >= scene->height) return 0;
    return clamp01((scene->outline_distance[py * scene->width + px] / step - 0.35f) / 0.4f);
}

// every small light of an area that a pixel can see
static void add_up_light(const Scene *scene, const Surface *s, const Light *light, const AreaLight *area, int lanes,
                         int from_behind, Vec3x8 at, Vec3x8 bent, float8 lean, float8 towards, float8 flattened,
                         float8 spread_out, float8 base_shine, float8 edge_shine, float8 *diffuse_out,
                         float8 *shine_out, float8 *unblocked_out)
{
    const Pose *pose = scene->pose;
    const Vec3x8 n = s->normal, eye = s->to_eye;
    // a few samples settle it unless the pixel is on a shadow edge
    float8 least = splat(1), most = splat(light->casts_shadow ? 0 : 1);
    for (int k = 0; light->casts_shadow && k < PROBES; k++) {
        const ShadowMap *map = &area->maps[area->probes[k]];
        float8 angle = dot8v(n, area->to[area->probes[k]]);
        mask8 faces = angle > splat(0);
        float8 reaches = look_up(map, at, 0.008f - 0.006f * angle, lane_bits(faces) & lanes);
        least = select8(faces, min8(least, reaches), least);
        most = select8(faces, max8(most, reaches), most);
    }
    int undecided = 0;
    if (light->casts_shadow) undecided = lane_bits(most - least >= splat(0.01f)) & lanes;

    const float rough4 = fminf(1, ROUGH4 * pose->settings.shine_size * pose->settings.shine_size);
    float8 diffuse = splat(0), shine = splat(0), unblocked = splat(0);
    for (int k = 0; k < area->count; k++) {
        const Vec3 to = area->to[k];
        float8 angle = max8(dot8v(n, to), splat(0)), reaches = most;
        if (undecided) {
            float8 exact = look_up(&area->maps[k], at, 0.008f - 0.006f * angle, undecided);
            for (int lane = 0; lane < 8; lane++) {
                if (undecided >> lane & 1) reaches[lane] = exact[lane];
            }
        }
        if (!from_behind) reaches = 1 - pose->settings.shadows * (1 - reaches);
        float8 part = angle * reaches, seen_from = towards;
        diffuse += part;
        unblocked += angle;
        if (light->shine <= 0) continue;
        if (from_behind) {
            angle = max8(dot8v(bent, to), splat(0));
            seen_from = max8(lean, splat(0.001f));
            part = angle * reaches;
        }
        Vec3x8 half = {eye.x + to.x, eye.y + to.y, eye.z + to.z};
        float8 inverse = 1 / sqrt8(dot8(half, half) + 1e-12f), peak = (angle + seen_from) * inverse,
               tilt = max8(splat(0), dot8(eye, half) * inverse);
        float8 spot = peak * peak * (rough4 - 1) + 1,
               hidden = angle * spread_out + flattened * sqrt8(angle * angle * (1 - rough4) + rough4);
        float8 away = min8(splat(0.75f), 1 - tilt), away2 = away * away, away5 = away2 * away2 * away;
        shine += (rough4 / PI * 0.5f) / (spot * spot * max8(hidden, splat(1e-4f))) *
                 (base_shine * (1 - away5) + edge_shine * EDGE_SHINE_LIGHTS * away5) * part;
    }
    *diffuse_out = diffuse;
    *shine_out = shine;
    *unblocked_out = unblocked;
}

static Lighting light_surface(const Scene *scene, const Surface *s, const float8 *colour, float8 sky, float8 white)
{
    const Pose *pose = scene->pose;
    const Vec3x8 n = s->normal, eye = s->to_eye;
    float8 brightest = max8(colour[0], max8(colour[1], colour[2]));
    float8 base_shine = 0.08f * brightest, towards = max8(s->facing, splat(0.001f)),
           flattened = max8(splat(0.3f), towards), graze;
    float8 edge_shine = (EDGE_SHINE_DARK + (1 - EDGE_SHINE_DARK) * min8(splat(1), base_shine * 50)) * EDGE_SHINE;
    for (int k = 0; k < 8; k++) graze[k] = grazing[(int)(towards[k] < 1 ? towards[k] * 1024 : 1024)];
    // edges shine from the sky so not where they face the ground
    float8 upwards = clamp8(0.6f + n.z);
    float8 sky_shine = base_shine * (1.04f - 0.572f * ROUGHNESS - 1.04f * graze) +
                       edge_shine * upwards * max8(splat(0), 1.04f * graze + 0.022f * ROUGHNESS - 0.04f);

    // a round surface turns side on at its outline so flat triangles are bent to do the same for light from behind
    float8 rim, thick = splat(1);
    float rim_width = RIM_WIDTH * pose->settings.rim_width * scene->focal / (pose->focal * pose->width);
    for (int k = 0; k < 8; k++) {
        rim[k] = expf(-scene->outline_distance[s->y[k] * scene->width + s->x[k]] / rim_width);
        if (rim[k] > 0.02f) thick[k] = get_thickness(scene, s, k, rim_width * 5);
    }
    float8 lean = max8(s->facing, splat(RIM_ANGLE)) * (1 - rim);
    float8 stretch = sqrt8(max8(splat(0), 1 - lean * lean) / max8(splat(1e-4f), 1 - s->facing * s->facing)),
           along = lean - s->facing * stretch;
    Vec3x8 bent = {n.x * stretch + eye.x * along, n.y * stretch + eye.y * along, n.z * stretch + eye.z * along};
    float8 boost = (1 + RIM_BOOST * rim * thick * (1 - towards) * (1 - towards)) * (1 - rim * (1 - thick));

    const float rough4 = fminf(1, ROUGH4 * pose->settings.shine_size * pose->settings.shine_size);
    float8 crease = 1 - CREASE_DEPTH * (1 - sky), spread_out = sqrt8(flattened * flattened * (1 - rough4) + rough4);
    Vec3x8 at = {s->shadow_point.x + n.x * SHADOW_LIFT, s->shadow_point.y + n.y * SHADOW_LIFT,
                 s->shadow_point.z + n.z * SHADOW_LIFT};
    Lighting result = {.front = splat(1)};
    float8 tint[3], above = 1 - pose->settings.underside * 0.5f * (1 - n.z);
    for (int j = 0; j < 3; j++) {
        tint[j] = 1 - SHINE_TINT + SHINE_TINT * colour[j] / (brightest + 0.002f);
        result.diffuse[j] = pose->ambient * pose->tuning.ambient * pose->soft_colour[j] * sky * above;
        result.shine[j] = result.diffuse[j] * sky_shine * tint[j] * pose->settings.shine * pose->sky_shine;
        result.diffuse[j] *= 1 + pose->tuning.fill * (min8(brightest, splat(1)) - 0.3f) * (1 - white);
    }

    for (int i = 0; i < pose->light_count; i++) {
        const Light *light = &pose->lights[i];
        const AreaLight *area = &scene->areas[i];
        mask8 reached = dot8v(n, light->to) >= splat(-sinf(light->angle / 2) - 0.02f);
        int lanes = lane_bits(reached) & s->lanes,
            from_behind = light->casts_shadow && dot(light->to, scene->view.back) < 0;
        if (!lanes) continue;

        float8 diffuse = splat(0), shine = splat(0), unblocked = splat(0);
        Reached *kept = scene->veil_depth ? 0 : scene->reached + i * scene->width * scene->height;
        if (kept && !scene->is_first_pass) {
            for (int k = 0; k < s->count; k++) {
                const Reached *here = &kept[s->y[k] * scene->width + s->x[k]];
                diffuse[k] = here->diffuse;
                shine[k] = here->shine;
                unblocked[k] = here->unblocked;
            }
        } else {
            add_up_light(scene, s, light, area, lanes, from_behind, at, bent, lean, towards, flattened, spread_out,
                         base_shine, edge_shine, &diffuse, &shine, &unblocked);
            for (int k = 0; k < s->count && kept; k++)
                kept[s->y[k] * scene->width + s->x[k]] = (Reached){diffuse[k], shine[k], unblocked[k]};
        }
        if (from_behind) {
            // light that only squeezes through a gap should stay faint
            float8 share = clamp8(diffuse / max8(unblocked, splat(1e-3f)));
            share *= share;
            diffuse *= share;
            shine *= share;
        } else {
            diffuse *= crease;
            shine *= crease;
        }
        if (i == scene->key_light) {
            result.front =
                1 - SHADOWED_REFLECTION * clamp8((unblocked - diffuse) / max8(unblocked, splat(0.4f * area->count)));
        }
        diffuse = select8(reached, diffuse * (1 / (PI * area->count)), splat(0));
        shine = select8(reached, shine * (light->shine / area->count), splat(0));

        // shine from behind rolls off instead of clipping to white and sooner on dark surfaces
        float8 limit = 0.05f + 0.7f * brightest + RIM_LIMIT * rim;
        const float power = from_behind ? 1 : light->casts_shadow ? pose->tuning.front : pose->tuning.side;
        const float strength[3] = {light->colour.x * power, light->colour.y * power, light->colour.z * power};
        for (int j = 0; j < 3; j++) {
            float8 added = strength[j] * shine;
            if (from_behind) {
                added *= boost;
                added *= (tint[j] + (1 - tint[j]) * rim) / (1 + added / limit);
            } else {
                added *= FRONT_SHINE * pose->tuning.shine;
            }
            result.diffuse[j] += strength[j] * diffuse;
            result.shine[j] += added;
        }
    }
    return result;
}

// the games own shading with and without reflections
static void shade_like_game(const Scene *scene, const Material *m, const Surface *s, float8 sky, float8 front,
                            float8 *with, float8 *without)
{
    static const struct {
        Vec3 to;
        float colour[3];
    } lights[2] = {
        {{-0.16f, -23.3f, 19.8f}, {76, 44, 21}},
        {{9.92f, 16.23f, 21.3f}, {166, 166, 144}},
    };
    static const float ambient[3] = {67 / 255.f, 75 / 255.f, 110 / 255.f};
    float8 light[3], textures[MAX_LAYERS][4];
    for (int j = 0; j < 3; j++) light[j] = ambient[j] * sky;
    for (int i = 0; i < 2; i++) {
        float8 angle = max8(splat(0), dot8v(s->view_normal, unit(lights[i].to))) * front;
        for (int j = 0; j < 3; j++) light[j] += angle * (lights[i].colour[j] / 255);
    }
    for (int j = 0; j < 3; j++) light[j] = m->shaded ? clamp8(light[j]) * m->base_colour[j] : splat(m->base_colour[j]);
    // parts that ignore lights are as bright as they are painted
    for (int j = 0; j < 3 && !m->shaded && m->dyed != NOT_DYED; j++) {
        for (int k = 0; k < s->count; k++) light[j][k] = s->uv[k][DYE_SLOT + j];
    }
    sample_layers(m, s->count, s->uv, &s->normal, textures);
    run_stages(m, textures, light, with);
    drop_reflections(m, textures);
    run_stages(m, textures, light, without);
}

// linear light to the pictures final brightness
static void tone_map(const Tuning *tuning, float darken, const float *surface, const float *shine, float *out)
{
    float in[3] = {surface[0] + shine[0], surface[1] + shine[1], surface[2] + shine[2]};
    float top = fmaxf(in[0], fmaxf(in[1], in[2])), gain = 0;
    if (top >= 0.06f && top < 1) {
        float at = top * 1024;
        int i = (int)at;
        gain = contrast[i] + (contrast[i + 1] - contrast[i]) * (at - i);
    } else if (top > 0) {
        gain = 2 * powf(top, -0.1f);
    }
    // dark colours come out too bright without it
    if (darken > 0) gain *= top * (1 + darken) / (top + darken);
    // only the surface eases off so highlights stay as bright as they are
    float peak = fmaxf(surface[0], fmaxf(surface[1], surface[2])) * gain, room = 1 - tuning->ease_start, eased = 1;
    if (peak > tuning->ease_start)
        eased = (tuning->ease_start + room * (1 - expf((tuning->ease_start - peak) / room))) / peak;
    for (int j = 0; j < 3; j++) {
        float burnt = fminf(1, in[j] * gain), kept = fminf(1, (surface[j] * eased + shine[j]) * gain);
        out[j] = srgb[(int)((burnt + (kept - burnt) * tuning->ease_colour) * 4096 + 0.5f)];
    }
}

static void shade(const Scene *scene, const Material *m, int count, const int *x, const int *y, const Hit *const *hits)
{
    if (m->painted) {
        for (int k = 0; k < count; k++) {
            float *out = scene->out + (y[k] * scene->width + x[k]) * 4;
            for (int j = 0; j < 3; j++) out[j] = show_paint(m->base_colour[j]);
            out[3] = 1;
        }
        return;
    }
    Surface s;
    gather(scene, m->simple ? 2 : UV_SLOTS, count, x, y, hits, &s);
    float8 colour[3], glow[3] = {splat(0), splat(0), splat(0)}, total[3], with[4], without[4];
    get_colour(m, &s, colour, glow);
    float8 bounced[3] = {splat(0)}, sky = splat(1);
    if (scene->veil_depth) sky = get_open_sky(scene, &s, bounced);
    for (int k = 0; k < count && !scene->veil_depth; k++) {
        const int at = y[k] * scene->width + x[k];
        const float *from = scene->open_sky + at * 4;
        if (scene->is_first_pass) {
            scene->normals[at * 3] = s.view_normal.x[k];
            scene->normals[at * 3 + 1] = s.view_normal.y[k];
            scene->normals[at * 3 + 2] = s.view_normal.z[k];
            continue;
        }
        sky[k] = from[0];
        for (int j = 0; j < 3; j++) bounced[j][k] = from[1 + j];
    }
    const Settings *settings = &scene->pose->settings;
    const Tuning *tuning = &scene->pose->tuning;
    sky = max8(splat(0), 1 - settings->folds * tuning->folds * (1 - sky));
    float8 pale = min8(colour[0], min8(colour[1], colour[2])), white = splat(0);
    if (settings->tuned && m->shaded) white = s.pale * s.pale * (3 - 2 * s.pale);
    Lighting light = light_surface(scene, &s, colour, sky, white);
    if (scene->is_first_pass) {
        for (int k = 0; k < count && m->shaded; k++) {
            float *to = scene->sent_on + (y[k] * scene->width + x[k]) * 3;
            for (int j = 0; j < 3; j++) to[j] = colour[j][k] * light.diffuse[j][k];
        }
        return;
    }
    for (int j = 0; j < 3; j++) light.diffuse[j] += bounced[j] * settings->bounce_light;
    for (int j = 0; j < 3; j++)
        total[j] =
            colour[j] * (1 - tuning->headroom * pale * (1 - white)) * (1 - tuning->pale_dim * white) * light.diffuse[j];
    if (m->reflects || (!m->shaded && !m->simple)) shade_like_game(scene, m, &s, sky, light.front, with, without);

    for (int k = 0; k < count; k++) {
        int at = y[k] * scene->width + x[k];
        float *out = scene->out + at * 4, surface[3] = {total[0][k], total[1][k], total[2][k]};
        const float shine[3] = {light.shine[0][k], light.shine[1][k], light.shine[2][k]};
        tone_map(tuning, scene->pose->darken, surface, shine, out);
        out[3] = 1;
        for (int j = 0; j < 3; j++) {
            if (m->shaded) {
                out[j] = fminf(1, out[j] + glow[j][k]);
            } else if (m->simple) {
                out[j] = fminf(1, srgb[(int)(fminf(1, colour[j][k]) * 4096 + 0.5f)] *
                                      fminf(1, m->base_colour[j] / m->full_light));
            } else {
                out[j] = fminf(1, without[j][k]);
            }
        }
        if (!m->shaded && scene->glow) {
            float t = clamp01((fmaxf(out[0], fmaxf(out[1], out[2])) - GLOW_START) / (1 - GLOW_START));
            for (int j = 0; j < 3; j++) scene->glow[scene->width * scene->height * j + at] = out[j] * t * t;
        }
        if (m->lit && scene->glow) {
            float t = clamp01((fmaxf(glow[0][k], fmaxf(glow[1][k], glow[2][k])) - GLOW_START) / (1 - GLOW_START));
            for (int j = 0; j < 3; j++) scene->glow[scene->width * scene->height * j + at] = glow[j][k] * t * t * 0.7f;
        }
        if (m->reflects) {
            // the scene already has a rim light so faint shine should not stack on it
            float rim = (shine[0] + shine[1] + shine[2]) /
                        fmaxf(1e-4f, surface[0] + surface[1] + surface[2] + shine[0] + shine[1] + shine[2]);
            float room = 1 - (1 - m->mirror) * fminf(1, rim * 1.5f), added = 0, full = 0;
            float shown = m->halo ? 1 : FAINT_REFLECTION + (1 - FAINT_REFLECTION) * m->mirror;
            shown *= settings->reflections;
            for (int j = 0; j < 3; j++) {
                float extra = (with[j][k] - without[j][k]) * shown, v = out[j];
                v += (without[j][k] - v) * GAME_SHADING * m->mirror;
                v = clamp01(v + extra * room * (1 - v * (1 - m->mirror)));
                v += GAME_HAZE * m->mirror * (1 - v);
                out[j] = v;
                added += extra;
                full += v;
            }
            if (m->halo && scene->halo) scene->halo[at] = full > 0 ? clamp01(added / full * 3) : 0;
        }
    }
}
