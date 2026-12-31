#pragma once
#include "shade.h"

typedef struct {
    int x, y, width, height;
} Box;
typedef struct {
    int width, height;
    float *pixels, *halo, *glow; // glow is one plane per colour
} Picture;

// see through pixels wait here until everything solid is drawn
enum { MAX_VEILS = 3 };
typedef struct {
    float inverse_depth, b, c, alpha;
    int triangle;
} Veil;

typedef struct {
    float *x, *y, *inverse_depth;
} Projected;

INLINE int clip(float at, float step, float *from, float *to)
{
    if (step > 0) {
        *from = fmaxf(*from, -at / step);
    } else if (step < 0) {
        *to = fminf(*to, -at / step);
    } else if (at < 0) {
        return 0;
    }
    return *from <= *to;
}

static View get_view(const Pose *pose)
{
    const float *c = pose->camera;
    return (View){{c[0], c[4], c[8]}, {c[1], c[5], c[9]}, {c[2], c[6], c[10]}, {c[3], c[7], c[11]}};
}

static Projected project(Pool *pool, const Scene *scene, Box box, float zoom)
{
    const Mesh *mesh = scene->mesh;
    const View *view = &scene->view;
    int count = mesh->point_count;
    Projected p = {NEW(pool, float, count), NEW(pool, float, count), NEW(pool, float, count)};
    for (int i = 0; i < count; i++) {
        Vec3 d = sub(mesh->positions[i], view->eye);
        float z = -dot(d, view->back), flat = -dot(sub(mesh->flat[i], view->eye), view->back);
        p.inverse_depth[i] = fminf(z, flat) < 0.1f ? -1 : 1 / flat;
        p.x[i] = scene->pose->width * zoom / 2 + dot(d, view->right) * scene->focal / z - box.x * zoom;
        p.y[i] = scene->pose->height * zoom / 2 - dot(d, view->up) * scene->focal / z - box.y * zoom;
    }
    return p;
}

// something further away still ends up on top when it is drawn later and nothing blocks it
static int is_drawn_over(const Material *behind, const Material *front)
{
    return behind->draw_order > front->draw_order && !behind->hides_later && !front->hides_later;
}

static int is_on_top(const Mesh *mesh, const short *materials, const Veil *a, const Veil *b)
{
    if (!b->inverse_depth) return 1;
    const Material *of_a = &mesh->materials[materials[a->triangle]], *of_b = &mesh->materials[materials[b->triangle]];
    if (a->inverse_depth <= b->inverse_depth) return is_drawn_over(of_a, of_b);
    return !is_drawn_over(of_b, of_a);
}

static void keep_veil(const Mesh *mesh, const short *materials, Veil *veils, Veil veil)
{
    for (int i = 0; i < MAX_VEILS; i++) {
        if (!veil.inverse_depth || !is_on_top(mesh, materials, &veil, &veils[i])) continue;
        Veil old = veils[i];
        veils[i] = veil;
        veil = old;
    }
}

#define INSIDE_YIELD 0.03f

// finds the nearest surface of every pixel
static Veil *find_surfaces(Pool *pool, const Scene *scene, const Projected *p, const short *materials, int count,
                           int head_only, float *depth, Hit *hits)
{
    const Mesh *mesh = scene->mesh;
    int width = scene->width, height = scene->height;
    Veil *veils = 0;
    short *inside = 0;
    for (int i = 0; i < mesh->material_count && !inside; i++) {
        if (mesh->materials[i].opened) inside = NEW(pool, short, width *height);
    }
    // the front of a torn edge wins over its own inside so those fronts get a second go
    for (int n = 0, again = 0; n < count || (!again && inside); n++) {
        if (n == count) n = 0, again = 1;
        const int *t = scene->triangles + n * 3;
        const Material *m = &mesh->materials[materials[n]];
        if (again && !m->opened) continue;
        const float inverse[3] = {p->inverse_depth[t[0]], p->inverse_depth[t[1]], p->inverse_depth[t[2]]};
        if (inverse[0] < 0 || inverse[1] < 0 || inverse[2] < 0) continue;
        float x0 = p->x[t[0]], y0 = p->y[t[0]], x1 = p->x[t[1]] - x0, y1 = p->y[t[1]] - y0, x2 = p->x[t[2]] - x0,
              y2 = p->y[t[2]] - y0;
        float area = x1 * y2 - x2 * y1, z1 = inverse[1] - inverse[0], z2 = inverse[2] - inverse[0];
        int one_sided = m->cull == 1 || m->cull == 2;
        if (fabsf(area) < 1e-6f || (one_sided && area < 0)) continue;

        int is_back = m->opened && area < 0;
        if (again && is_back) continue;
        const float head[3] = {mesh->head_weight[t[0]], mesh->head_weight[t[1]], mesh->head_weight[t[2]]};
        int crosses_neck = head_only && fminf(head[0], fminf(head[1], head[2])) < 0.5f;
        int left = max_int(0, (int)ceilf(x0 + fminf(0, fminf(x1, x2)) - 0.5f)),
            right = min_int(width - 1, (int)(x0 + fmaxf(0, fmaxf(x1, x2))));
        int top = max_int(0, (int)ceilf(y0 + fminf(0, fminf(y1, y2)) - 0.5f)),
            bottom = min_int(height - 1, (int)(y0 + fmaxf(0, fmaxf(y1, y2))));
        float b_dx = y2 * (1 / area), c_dx = -y1 * (1 / area);
        for (int y = top; y <= bottom && left <= right; y++) {
            float fx = left + 0.5f - x0, fy = y + 0.5f - y0, from = 0, to = right - left;
            float b_row = (fx * y2 - x2 * fy) * (1 / area), c_row = (x1 * fy - fx * y1) * (1 / area);
            if (!clip(b_row, b_dx, &from, &to) || !clip(c_row, c_dx, &from, &to) ||
                !clip(1 - b_row - c_row, -b_dx - c_dx, &from, &to))
                continue;
            for (int k = (int)ceilf(from); k <= (int)to; k++) {
                float b = b_row + b_dx * k, c = c_row + c_dx * k, full = inverse[0] + b * z1 + c * z2;
                int at = y * width + left + k;
                if (again && inside[at] != materials[n] + 1) continue;
                float q = again ? full + INSIDE_YIELD * full * full : full;
                if (q <= depth[at]) continue;
                b *= inverse[1] / full;
                c *= inverse[2] / full;
                if (crosses_neck && head[0] * (1 - b - c) + head[1] * b + head[2] * c < 0.5f) continue;
                if (m->cutout) {
                    float alpha = get_coverage(m, mesh, t, b, c);
                    if (alpha < 0.02f) continue;
                    if (alpha < 0.97f || m->additive) {
                        if (is_back) inside[at] = materials[n] + 1;
                        if (!veils) veils = NEW(pool, Veil, width * height * MAX_VEILS);
                        for (int i = 0; i < MAX_VEILS && again; i++) {
                            Veil *old = &veils[at * MAX_VEILS + i];
                            if (old->triangle == n) old->inverse_depth = 0;
                        }
                        keep_veil(mesh, materials, veils + at * MAX_VEILS, (Veil){q, b, c, alpha, n});
                        continue;
                    }
                }
                if (inside && !again) inside[at] = is_back ? materials[n] + 1 : 0;
                depth[at] = q;
                hits[at] = (Hit){n, b, c};
            }
        }
    }
    return veils;
}

INLINE float reach(const float *depth, const float *distance, int at, float step, float best)
{
    return depth[at] > 0 ? fminf(best, distance[at] + step) : best;
}

// pixels from the nearest outline where something further away shows
static float *measure_outline_distance(Pool *pool, const float *depth, int width, int height)
{
    const float diagonal = 1.414f;
    float *distance = NEW_RAW(pool, float, width *height);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int at = y * width + x, has_left = x > 0, has_right = x < width - 1, has_up = y > 0,
                has_down = y < height - 1;
            float z = depth[at], gap = z - 0.1f * z * z;
            distance[at] = 0;
            if (z <= 0) continue;
            int at_edge = (has_left && depth[at - 1] < gap) || (has_right && depth[at + 1] < gap) ||
                          (has_up && depth[at - width] < gap) || (has_down && depth[at + width] < gap);
            float best = at_edge ? 0.5f : 1e3f;
            if (has_left) best = reach(depth, distance, at - 1, 1, best);
            if (has_up) best = reach(depth, distance, at - width, 1, best);
            if (has_up && has_left) best = reach(depth, distance, at - width - 1, diagonal, best);
            if (has_up && has_right) best = reach(depth, distance, at - width + 1, diagonal, best);
            distance[at] = best;
        }
    }
    for (int y = height - 1; y >= 0; y--) {
        for (int x = width - 1; x >= 0; x--) {
            int at = y * width + x, has_left = x > 0, has_right = x < width - 1, has_down = y < height - 1;
            float best = distance[at];
            if (depth[at] <= 0) continue;
            if (has_right) best = reach(depth, distance, at + 1, 1, best);
            if (has_down) best = reach(depth, distance, at + width, 1, best);
            if (has_down && has_left) best = reach(depth, distance, at + width - 1, diagonal, best);
            if (has_down && has_right) best = reach(depth, distance, at + width + 1, diagonal, best);
            distance[at] = best;
        }
    }
    return distance;
}

// shades a row in runs of up to eight pixels that share a material
static void shade_row(const Scene *scene, const short *materials, const Hit *hits, const float *shown, int y)
{
    int count = 0, xs[8], ys[8], current = -1;
    const Hit *run[8];
    for (int x = 0; x < scene->width; x++) {
        int at = y * scene->width + x;
        if (shown[at] <= 0) continue;
        int material = materials[hits[at].triangle];
        if (count && (material != current || count == 8)) {
            shade(scene, &scene->mesh->materials[current], count, xs, ys, run);
            count = 0;
        }
        current = material;
        xs[count] = x;
        ys[count] = y;
        run[count++] = &hits[at];
    }
    if (count) shade(scene, &scene->mesh->materials[current], count, xs, ys, run);
}

static void drop_covered_veils(const Scene *scene, const short *materials, Veil *veils, const Hit *hits)
{
    const Material *all = scene->mesh->materials;
    for (int at = 0; at < scene->width * scene->height; at++) {
        if (scene->depth[at] <= 0) continue;
        const Material *solid = &all[materials[hits[at].triangle]];
        for (int i = 0; i < MAX_VEILS; i++) {
            Veil *veil = &veils[at * MAX_VEILS + i];
            if (veil->inverse_depth && is_drawn_over(solid, &all[materials[veil->triangle]])) veil->inverse_depth = 0;
        }
    }
}

// clear parts that write depth hide clear parts drawn after them like in the game
static void drop_hidden_veils(const Mesh *mesh, const short *materials, Veil *veils, float *depth, const Hit *hits,
                              int pixels)
{
    for (int at = 0; at < pixels; at++) {
        Veil *here = veils + at * MAX_VEILS;
        for (int i = 0; i < MAX_VEILS; i++) {
            const Veil front = here[i];
            int id = materials[front.triangle];
            if (!front.inverse_depth || !mesh->materials[id].blend || !mesh->materials[id].hides_later) continue;
            float limit = front.inverse_depth * 0.999f;
            for (int k = 0; k < MAX_VEILS; k++) {
                int other = materials[here[k].triangle];
                if (here[k].inverse_depth < limit && here[k].triangle > front.triangle && other != id &&
                    mesh->materials[other].blend)
                    here[k].inverse_depth = 0;
            }
            if (depth[at] <= 0 || depth[at] >= limit) continue;
            int solid = materials[hits[at].triangle];
            if (hits[at].triangle > front.triangle && solid != id && mesh->materials[solid].blend) depth[at] = 0;
        }
    }
}

static void draw_veils(Pool *pool, Scene *scene, const short *materials, Veil *veils, Hit *hits)
{
    drop_covered_veils(scene, materials, veils, hits);
    int width = scene->width, height = scene->height;
    float *out = scene->out, *sheet = NEW_RAW(pool, float, width *height * 4),
          *shown = NEW_RAW(pool, float, width *height);
    scene->out = sheet;
    scene->veil_depth = shown;
    scene->halo = 0;
    for (int layer = MAX_VEILS - 1; layer >= 0; layer--) {
        for (int at = 0; at < width * height; at++) {
            const Veil *veil = &veils[at * MAX_VEILS + layer];
            shown[at] = veil->inverse_depth > scene->depth[at] ? veil->inverse_depth : 0;
            if (shown[at]) hits[at] = (Hit){veil->triangle, veil->b, veil->c};
        }
        for (int y = 0; y < height; y++) shade_row(scene, materials, hits, shown, y);
        for (int at = 0; at < width * height; at++) {
            const Veil *veil = &veils[at * MAX_VEILS + layer];
            if (!shown[at]) continue;
            float *to = out + at * 4, *colour = sheet + at * 4, hides = veil->alpha;
            int additive = scene->mesh->materials[materials[veil->triangle]].additive;
            for (int j = 0; j < 3; j++) to[j] = fminf(1, to[j] * (additive ? 1 : 1 - hides) + colour[j] * veil->alpha);
            // added light only shows as much as it is bright
            if (additive) hides *= fmaxf(colour[0], fmaxf(colour[1], colour[2]));
            to[3] = to[3] * (1 - hides) + hides;
        }
    }
}

// hair and fur only block light where their texture does so how solid each sheet is gets looked up beforehand
static Casters find_shadow_casters(Pool *pool, const Mesh *mesh, const int *triangles, const short *materials,
                                   int count)
{
    int solid = 0, sheets = 0;
    for (int i = 0; i < count; i++) {
        const Material *m = &mesh->materials[materials[i]];
        if (m->see_through || m->floats) continue;
        m->cutout ? sheets++ : solid++;
    }
    int *kept = NEW(pool, int, (solid + sheets) * 3 + 1);
    Cover *cover = NEW_RAW(pool, Cover, sheets + 1);
    Casters casters = {kept, solid, sheets, cover};
    int next = 0, next_sheet = 0;
    for (int i = 0; i < count; i++) {
        const Material *m = &mesh->materials[materials[i]];
        const int *triangle = triangles + i * 3;
        if (m->see_through || m->floats) continue;
        if (!m->cutout) {
            memcpy(kept + next++ * 3, triangle, 12);
            continue;
        }
        memcpy(kept + (solid + next_sheet) * 3, triangle, 12);
        Cover *of = &cover[next_sheet];
        of->least = 255;
        of->most = 0;
        for (int y = 0; y < COVER_SIDE; y++) {
            for (int x = 0; x < COVER_SIDE; x++) {
                float b = (x + 0.5f) / COVER_SIDE, c = (y + 0.5f) / COVER_SIDE;
                if (b + c > 1) b = 1 - b, c = 1 - c;
                uint8_t here = clamp01(get_coverage(m, mesh, triangle, b, c)) * 255;
                of->of[y][x] = here;
                if (here < of->least) of->least = here;
                if (here > of->most) of->most = here;
            }
        }
        next_sheet++;
    }
    return casters;
}

static Picture draw(Pool *pool, const Mesh *mesh, const Pose *pose, int head_only, Box box, float zoom, int shadow_size)
{
    const int *triangles = head_only ? mesh->head_triangles : mesh->triangles;
    const short *materials = head_only ? mesh->head_materials : mesh->materials_of;
    int count = head_only ? mesh->head_count : mesh->triangle_count;
    int width = (int)lrintf(box.width * zoom), height = (int)lrintf(box.height * zoom);
    Picture picture = {width, height, NEW(pool, float, width *height * 4)};
    for (int i = 0; i < count && !head_only; i++) {
        const Material *m = &mesh->materials[materials[i]];
        if (m->halo && !picture.halo) picture.halo = NEW(pool, float, width *height);
        if (((!m->shaded && !m->painted) || m->lit) && !picture.glow) picture.glow = NEW(pool, float, width *height * 3);
    }

    Casters casters = find_shadow_casters(pool, mesh, triangles, materials, count);
    float *depth = NEW(pool, float, width *height);
    Hit *hits = NEW_RAW(pool, Hit, width * height);
    Scene scene = {
        .pose = pose,
        .mesh = mesh,
        .triangles = triangles,
        .view = get_view(pose),
        .areas = make_area_lights(pool, pose, mesh, &casters, shadow_size),
        .width = width,
        .height = height,
        .focal = pose->focal * pose->width * zoom,
        .depth = depth,
        .out = picture.pixels,
        .halo = picture.halo,
        .glow = picture.glow,
        .sent_on = NEW(pool, float, width *height * 3),
        .normals = NEW(pool, float, width *height * 3),
        .open_sky = NEW(pool, float, width *height * 8),
        .reached = NEW_RAW(pool, Reached, width * height * pose->light_count),
    };
    for (int i = 0; i < pose->light_count; i++) {
        const Light *light = &pose->lights[i], *key = &pose->lights[scene.key_light];
        int stronger =
            dot(light->to, scene.view.back) * light->colour.x > dot(key->to, scene.view.back) * key->colour.x;
        if (light->casts_shadow && stronger) scene.key_light = i;
    }

    Projected projected = project(pool, &scene, box, zoom);
    Veil *veils = find_surfaces(pool, &scene, &projected, materials, count, head_only, depth, hits);
    if (veils) drop_hidden_veils(mesh, materials, veils, depth, hits, width * height);
    scene.outline_distance = measure_outline_distance(pool, depth, width, height);
    for (int pass = 1; pass <= 2; pass++) {
        scene.is_first_pass = pass == 1;
        if (pass == 2) measure_open_sky(&scene);
        for (int y = 0; y < height; y++) shade_row(&scene, materials, hits, depth, y);
    }
    if (veils) draw_veils(pool, &scene, materials, veils, hits);
    return picture;
}
