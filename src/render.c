// built twice so older processors still work
#include "render.h"
#include "picture.h"
#include <ctype.h>

#ifdef __AVX2__
#define render_skin render_skin_avx2
#define prepare prepare_avx2
#else
#define render_skin render_skin_sse2
#define prepare prepare_sse2
#endif

void prepare(void) { fill_tables(); }

// the longest pose name that a name like fitmario05 starts with
static int find_pose(const char *folder, const char *name, Pose *pose)
{
    char start[32] = "", path[1024];
    if (!strncasecmp(name, "fit", 3)) name += 3;
    for (int i = 0; i < 31 && isalpha((unsigned char)name[i]); i++) start[i] = tolower((unsigned char)name[i]);
    for (int length = strlen(start); length > 2; length--) {
        snprintf(path, sizeof path, "%s/%.*s.pose", folder, length, start);
        FILE *file = open_file(path, "rb");
        if (!file) continue;
        fclose(file);
        return read_pose(path, pose);
    }
    return 0;
}

static const char *get_file_name(const char *path)
{
    const char *slash = strrchr(path, '/'), *backslash = strrchr(path, '\\');
    const char *last = slash > backslash ? slash : backslash;
    return last ? last + 1 : path;
}

// skins are named after their fighter on disk or at least inside
static int find_skin_pose(Pool *pool, Bytes skin, const char *path, const char *poses, const char *fighter, Pose *pose)
{
    if (fighter) return find_pose(poses, fighter, pose);
    const char *file_name = get_file_name(path);
    if (!strncasecmp(file_name, "fit", 3) && find_pose(poses, file_name, pose)) return 1;
    Bytes archive = is_packed(skin) ? unpack(pool, skin) : skin;
    return has_tag(archive, 0, "ARC") && find_pose(poses, read_text(archive, 0x10), pose);
}

static int get_costume_number(const char *path)
{
    for (const char *c = get_file_name(path); *c; c++) {
        if (isdigit((unsigned char)c[0]) && isdigit((unsigned char)c[1])) return (c[0] - '0') * 10 + c[1] - '0';
    }
    return 0;
}

// reflections are looked up around the camera or halfway to a light above it
static void aim_reflections(Mesh *mesh, const View *view)
{
    Vec3 light = unit(add(add(view->right, view->up), view->back)), half = unit(add(light, view->back));
    for (int i = 0; i < mesh->material_count; i++) {
        for (int k = 0; k < mesh->materials[i].layer_count; k++) {
            Layer *layer = &mesh->materials[i].layers[k];
            Vec3 z = layer->projection == FROM_CAMERA || layer->light < 0 ? view->back : half;
            layer->axis_x = unit(cross(view->up, z));
            layer->axis_y = cross(z, layer->axis_x);
        }
    }
}

typedef struct {
    int csp_width, csp_height, bp_width, bp_height, stc_side;
    float detail;
} Sizes;

static const Sizes picture_sizes[] = {
    [GAME_SIZE] = {128, 160, 48, 56, 32, 1},
    [LARGE] = {256, 320, 192, 224, 64, 1},
    [HD] = {512, 640, 384, 448, 128, 2},
};

static const char *make_pictures(Pool *pool, Mesh *mesh, const Pose *pose, Rect body, Rect head, const char *out)
{
    enum { MAX_SIDE = 8000 };
    const Settings *settings = &pose->settings;
    const Sizes size = picture_sizes[settings->size];
    int in_place = mesh->head_count && is_in_place(pose->usual_head, head);
    Box csp = in_place ? get_crop(pose->crop[CSP]) : fit_body(pose->crop[CSP], pose->usual_body, body);
    Box bp = in_place ? get_crop(pose->crop[BP]) : fit_crop(pose->crop[BP], pose->usual_head, head);
    Box stc = fit_icon(pose->crop[STC], pose->usual_head, head);
    // thick outlines need room around the head
    int room = (int)(stc.width * fmaxf(0, settings->outline - 1) / (34 - 2 * settings->outline));
    stc = (Box){stc.x - room, stc.y - room, stc.width + 2 * room, stc.height + 2 * room};
    // the two big pictures are cut from one drawing
    if (settings->only_csp) bp = csp;
    Box both = {min_int(csp.x, bp.x), min_int(csp.y, bp.y)};
    both.width = max_int(csp.x + csp.width, bp.x + bp.width) - both.x;
    both.height = max_int(csp.y + csp.height, bp.y + bp.height) - both.y;
    float zoom = size.detail * fminf(3, fmaxf(256 * 2.25f / csp.width, settings->only_csp ? 0 : 192 * 2.25f * 0.82f / bp.width));
    if (both.width <= 0 || both.height <= 0 || both.width * zoom >= MAX_SIDE || both.height * zoom >= MAX_SIDE)
        return "its size makes no sense";

    int w = size.csp_width, h = size.csp_height;
    const Tuning *tuning = &pose->tuning;
    Picture big = draw(pool, mesh, pose, 0, both, zoom, 450 * size.detail);
    int written =
        write_png(pool, out, "csp", adjust(cut_out(pool, &big, settings, csp, both, zoom, w, h), w * h, tuning), w, h);
    if (settings->only_csp) return written ? 0 : "could not write the picture";
    w = size.bp_width, h = size.bp_height;
    written &=
        write_png(pool, out, "bp", adjust(cut_out(pool, &big, settings, bp, both, zoom, w, h), w * h, tuning), w, h);
    if (mesh->head_count) {
        w = h = size.stc_side;
        zoom = size.detail * fminf(3, 224.f / stc.width);
        close_loose_ends(mesh);
        Picture icon = draw(pool, mesh, pose, 1, stc, zoom, 220 * size.detail);
        uint8_t *cut = adjust(cut_out(pool, &icon, settings, stc, stc, zoom, w, h), w * h, tuning);
        written &= write_png(pool, out, "stc", add_outline(pool, cut, w, h, settings), w, h);
    }
    return written ? 0 : "could not write the pictures";
}

static void use_other_pose(const Costume *costume, Pose *pose)
{
    for (int i = 0; i < pose->other_count; i++) {
        for (int k = 0; k < costume->model_count; k++) {
            const Model *model = &costume->models[k];
            for (int j = 0; j < model->part_count; j++) {
                const Part *part = &model->parts[j];
                if (!part->triangle_count || strcmp(model->materials[part->material].name, pose->others[i].material))
                    continue;
                read_pose(pose->others[i].file, pose);
                return;
            }
        }
    }
}

// normals from the triangles themselves and only smooth where the skin is
static void find_real_shape(Pool *pool, Mesh *mesh)
{
    int points = mesh->point_count, size = 1;
    while (size < points * 2) size *= 2;
    int *taken = NEW(pool, int, size), *next = NEW(pool, int, points + 1), *first = NEW(pool, int, points + 1);
    for (int i = 0; i < points; i++) {
        uint32_t at = hash_position(mesh->positions[i]);
        at ^= at >> 15;
        while (taken[at &= size - 1] && !is_same_place(mesh->positions[taken[at] - 1], mesh->positions[i])) at++;
        first[i] = taken[at] ? taken[at] - 1 : i;
        if (!taken[at]) {
            taken[at] = i + 1;
            continue;
        }
        next[i] = next[first[i]];
        next[first[i]] = i + 1;
    }
    Vec3 *sums = NEW(pool, Vec3, points + 1), *out = NEW(pool, Vec3, points + 1);
    for (int i = 0; i < mesh->triangle_count; i++) {
        const int *t = mesh->triangles + i * 3;
        Vec3 p[3] = {mesh->positions[t[0]], mesh->positions[t[1]], mesh->positions[t[2]]};
        Vec3 flat = cross(sub(p[1], p[0]), sub(p[2], p[0]));
        float length = sqrtf(dot(flat, flat));
        if (length < 1e-12f) continue;
        for (int k = 0; k < 3; k++) {
            Vec3 a = unit(sub(p[(k + 1) % 3], p[k])), b = unit(sub(p[(k + 2) % 3], p[k]));
            float corner = acosf(fmaxf(-1, fminf(1, dot(a, b)))), side = dot(flat, mesh->normals[t[k]]) < 0 ? -1 : 1;
            sums[t[k]] = add(sums[t[k]], scale(flat, side * corner / length));
        }
    }
    for (int i = 0; i < points; i++) {
        Vec3 sum = {0};
        for (int k = first[i] + 1; k; k = next[k - 1]) {
            if (dot(mesh->normals[k - 1], mesh->normals[i]) > 0.5f) sum = add(sum, sums[k - 1]);
        }
        out[i] = dot(sum, sum) > 1e-12f ? unit(sum) : mesh->normals[i];
    }
    memcpy(mesh->normals, out, points * sizeof *out);
}

static Vec3 turn_light(Vec3 to, float turn, float rise)
{
    const float degree = PI / 180;
    float around = atan2f(to.y, to.x) + turn * degree, up = asinf(fmaxf(-1, fminf(1, to.z))) + rise * degree;
    return vec3(cosf(around) * cosf(up), sinf(around) * cosf(up), sinf(up));
}

// fighters without their own values get what the others have in common
static void choose_tuning(Pose *pose, int tuned)
{
    static const Tuning usual = {0.689f,     0.457f, 2.49f, 0.8f,  1.04f, 0.979f, 1.11f,
                                 PLUS_GREEN, 1.5f,   0.3f,  0.45f, 0.8f,  0.85f,  1},
                        none = {1, 1, 1, 1, 1, 1, 1, 1, 0, 0.3f, 0, 0.8f, 0.85f, 1};
    Tuning *tuning = &pose->tuning;
    if (!tuned || !tuning->contrast) *tuning = tuned ? usual : none;
    if (!pose->fully_tuned) memcpy(&tuning->fill, tuned ? &usual.fill : &none.fill, 6 * sizeof(float));
    tuning->green = tuned ? PLUS_GREEN : 1;
}

static Vec3 tint(Vec3 light, unsigned colour)
{
    return vec3(light.x * linear[colour >> 16], light.y * linear[colour >> 8 & 255], light.z * linear[colour & 255]);
}

static void apply_mood(Pose *pose, const View *view)
{
    Settings *settings = &pose->settings;
    settings->bounce_light *= pose->bounce;
    settings->shadow_softness *= pose->shadow_softness;
    settings->shine_size *= pose->shine_size;
    settings->underside = 1 - (1 - settings->underside) * (1 - pose->underside);
    for (int i = 0; i < pose->light_count; i++) {
        Light *light = &pose->lights[i];
        const float *tint = pose->tints[!light->casts_shadow];
        if (dot(light->to, view->back) >= 0)
            light->colour = vec3(light->colour.x * tint[0], light->colour.y * tint[1], light->colour.z * tint[2]);
    }
    for (int k = 0; k < 3; k++) pose->soft_colour[k] *= pose->tints[2][k];
}

static void apply_settings(Pose *pose, const Settings *settings, const View *view)
{
    Tuning *tuning = &pose->tuning;
    pose->settings = *settings;
    tuning->front *= settings->front_light;
    tuning->side *= settings->side_light;
    tuning->ambient *= settings->soft_light;
    tuning->shine *= settings->shine;
    tuning->colour *= settings->colour;
    tuning->brightness *= settings->brightness;
    tuning->contrast *= settings->contrast;
    Vec3 soft = tint(vec3(1, 1, 1), settings->soft_colour);
    memcpy(pose->soft_colour, &soft, sizeof soft);
    if (!pose->has_mood || !settings->tuned) pose->sky_shine = 1, pose->darken = 0;
    if (pose->has_mood && settings->tuned) apply_mood(pose, view);
    int kept = 0;
    for (int i = 0; i < pose->light_count; i++) {
        Light light = pose->lights[i];
        if (dot(light.to, view->back) < 0) {
            light.colour = tint(scale(light.colour, settings->rim_light), settings->rim_colour);
        } else if (light.casts_shadow) {
            float turn = settings->front_turn, rise = settings->front_rise;
            if (settings->tuned) turn += pose->front_turn, rise += pose->front_rise;
            if (turn || rise) light.to = turn_light(light.to, turn, rise);
            light.angle *= pose->settings.shadow_softness;
            light.colour = tint(light.colour, settings->front_colour);
        } else {
            light.colour = tint(light.colour, settings->side_colour);
        }
        if (light.colour.x + light.colour.y + light.colour.z > 0) pose->lights[kept++] = light;
    }
    pose->light_count = kept;
}

static const char *render(Pool *pool, const char *path, const char *poses, const char *fighter, const char *out,
                          const Settings *settings)
{
    Bytes skin = read_file(pool, path);
    if (skin.size < 32) return "could not read the file";
    Pose *pose = NEW(pool, Pose, 1);
    if (!find_skin_pose(pool, skin, path, poses, fighter, pose)) return "no pose for this fighter";
    Costume *costume = NEW(pool, Costume, 1);
    costume->pool = pool;
    read_costume(costume, skin, 0);

    use_other_pose(costume, pose);
    choose_tuning(pose, settings->tuned);

    Model *models[MAX_ACTORS] = {0}, *prop = read_prop(pool, pose->prop);
    int triangles = prop ? prop->triangle_count : 0, materials = prop ? prop->material_count : 0;
    for (int i = 0; i < pose->actor_count; i++) {
        Model *model = find_model(costume, &pose->actors[i]);
        for (int k = 0; k < i; k++) {
            if (models[k] == model) model = 0;
        }
        models[i] = model;
        if (!model) continue;
        triangles += model->triangle_count;
        materials += model->material_count;
    }
    if (!models[0]) return "no model in it";

    Mesh mesh = new_mesh(pool, settings->size == HD ? triangles * 4 : triangles, materials);
    int number = get_costume_number(path);
    for (int i = 0; i < pose->actor_count; i++) {
        if (models[i]) add_model(&mesh, costume, &pose->actors[i], models[i], number);
    }
    if (!mesh.triangle_count) return "nothing to draw in it";
    close_seams(pool, &mesh);
    extend_texture_edges(pool, &mesh);
    find_pale_parts(pool, &mesh);
    if (settings->tuned && pose->real_shape) find_real_shape(pool, &mesh);
    if (settings->size == HD) split_again(pool, &mesh);
    Rect body = get_bounds(&mesh, pose, 0), head = mesh.head_count ? get_bounds(&mesh, pose, 1) : body;
    if (prop) {
        Actor *still = NEW(pool, Actor, 1);
        still->placement[0] = still->placement[5] = still->placement[10] = 1;
        add_model(&mesh, costume, still, prop, 0);
    }
    View view = get_view(pose);
    apply_settings(pose, settings, &view);
    aim_reflections(&mesh, &view);
    measure_reflections(&mesh, view.back);
    find_see_through(&mesh);
    find_open_sheets(&mesh);
    return make_pictures(pool, &mesh, pose, body, head, out);
}

const char *render_skin(const char *skin, const char *poses, const char *fighter, const char *out,
                        const Settings *settings)
{
    Pool pool = {0};
    const char *problem = render(&pool, skin, poses, fighter, out, settings);
    pool_free(&pool);
    return problem;
}
