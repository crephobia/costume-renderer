#pragma once
#include "render.h"
#include "file.h"
#include "vec3.h"

enum { CSP, BP, STC };
enum { MAX_ACTORS = 6, MAX_LIGHTS = 4, MAX_FACES = 4, MAX_OTHERS = 4 };
typedef char Name[48];

typedef struct {
    Vec3 to, colour;
    float angle, shine;
    int casts_shadow;
} Light;

typedef struct {
    Name name;
    float turn[9], move[3];
} PoseBone;

typedef struct {
    Name material;
    float colour[3], move[3];
} Paint;

typedef struct {
    Name material;
    int layer;
    float scale[2], move[2];
} Look;

typedef struct {
    Name normal, posed;
} Face;

typedef struct {
    float placement[12];
    Name head_bone;
    int bone_count, hide_count, omit_count, know_count, paint_count, look_count, face_count, loose_count, swap_count, nth;
    PoseBone bones[256];
    Name hide[64], omit[32], know[4], loose[8];
    Paint paints[8];
    Look looks[16];
    Face faces[MAX_FACES];
    Face swaps[MAX_FACES]; // textures
} Actor;

// the first eight are multiplied so 1 changes nothing
typedef struct {
    float front, side, ambient, shine, colour, brightness, contrast, green;
    float fill;                    // extra light on pale surfaces
    float headroom;                // how much pale surfaces dim so highlights show on them
    float pale_dim;                // and how much very pale parts do
    float ease_start, ease_colour; // where bright colours begin to ease off and how much colour they keep
    float folds;
} Tuning;

// lines to use on top when a skin has this material
typedef struct {
    char file[1024];
    Name material;
} Other;

typedef struct {
    Settings settings;
    int width, height, light_count, actor_count;
    float camera[12], focal, ambient;
    float crop[3][4], usual_body[4], usual_head[4];
    char prop[1024];
    Tuning tuning;
    float front_turn, front_rise; // in degrees
    float soft_colour[3];
    // more of that for poses that were matched closely
    int has_mood;
    float bounce, shadow_softness, underside, shine_size, tints[3][3], sky_shine, darken; // tints for front side soft
    int real_shape;               // light the actual shape instead of the softer one stored in the skin
    int fully_tuned;              // has its own values for all of the tuning
    Light lights[MAX_LIGHTS];
    Actor actors[MAX_ACTORS];
    int other_count;
    Other others[MAX_OTHERS];
} Pose;

static int parse_floats(const char *text, float *out, int count)
{
    int i = 0;
    for (char *end; i < count; i++, text = end) {
        out[i] = strtof(text, &end);
        if (end == text) break;
    }
    return i;
}

static void read_actor_line(Actor *actor, const char *key, const char *name, const char *rest)
{
    float v[12] = {0};
    if (!strcmp(key, "head")) {
        strcpy(actor->head_bone, name);
    } else if (!strcmp(key, "nth")) {
        actor->nth = atoi(name);
    } else if (!strcmp(key, "know") && actor->know_count < 4) {
        strcpy(actor->know[actor->know_count++], name);
    } else if (!strcmp(key, "hide") && actor->hide_count < 64) {
        strcpy(actor->hide[actor->hide_count++], name);
    } else if (!strcmp(key, "loose") && actor->loose_count < 8) {
        strcpy(actor->loose[actor->loose_count++], name);
    } else if (!strcmp(key, "omit") && actor->omit_count < 32) {
        strcpy(actor->omit[actor->omit_count++], name);
    } else if (!strcmp(key, "paint") && actor->paint_count < 8) {
        Paint *paint = &actor->paints[actor->paint_count++];
        strcpy(paint->material, name);
        if (parse_floats(rest, v, 6) == 6) {
            memcpy(paint->colour, v, 12);
            memcpy(paint->move, v + 3, 12);
        }
    } else if (!strcmp(key, "look") && actor->look_count < 16) {
        if (parse_floats(rest, v, 5) < 5) return;
        Look *look = &actor->looks[actor->look_count++];
        strcpy(look->material, name);
        look->layer = v[0];
        memcpy(look->scale, v + 1, 8);
        memcpy(look->move, v + 3, 8);
    } else if (!strcmp(key, "swap") && actor->swap_count < MAX_FACES) {
        Face *swap = &actor->swaps[actor->swap_count];
        if (sscanf(rest, "%47s", swap->posed) < 1) return;
        strcpy(swap->normal, name);
        actor->swap_count++;
    } else if (!strcmp(key, "face") && actor->face_count < MAX_FACES) {
        Face *face = &actor->faces[actor->face_count];
        if (sscanf(rest, "%47s", face->posed) < 1) return;
        strcpy(face->normal, name);
        actor->face_count++;
    } else if (!strcmp(key, "bone")) {
        int at = 0;
        parse_floats(rest, v, 12);
        while (at < actor->bone_count && strcmp(actor->bones[at].name, name)) at++;
        if (at == 256) return;
        if (at == actor->bone_count) actor->bone_count++;
        PoseBone *bone = &actor->bones[at];
        strcpy(bone->name, name);
        memcpy(bone->turn, v, 36);
        memcpy(bone->move, v + 9, 12);
    }
}

static void get_neighbour(const char *path, const char *name, char *out, int size)
{
    const char *folder_end = strrchr(path, '/');
    snprintf(out, size, "%.*s%s", folder_end ? (int)(folder_end + 1 - path) : 0, path, name);
}

static int read_pose(const char *path, Pose *pose)
{
    FILE *file = open_file(path, "rb");
    if (!file) return 0;
    Actor *actor = pose->actors;
    if (!pose->actor_count) pose->actor_count = 1;
    char line[1024], key[32];
    while (fgets(line, sizeof line, file)) {
        int key_end = 0, name_end = 0;
        Name name;
        float v[16] = {0};
        if (sscanf(line, "%31s%n", key, &key_end) != 1) continue;
        const char *values = line + key_end;
        if (sscanf(values, "%47s%n", name, &name_end) != 1) continue;
        const char *rest = values + name_end;
        if (!strcmp(key, "size")) {
            parse_floats(values, v, 2);
            pose->width = v[0];
            pose->height = v[1];
        } else if (!strcmp(key, "camera")) {
            parse_floats(values, v, 13);
            memcpy(pose->camera, v, 48);
            pose->focal = v[12];
        } else if (!strcmp(key, "ambient")) {
            parse_floats(values, &pose->ambient, 1);
        } else if (!strcmp(key, "tune")) {
            // the rest is for turning the light in front and comes with the real shape unless it ends with 0
            int count = parse_floats(values, v, 16);
            if (count >= 7) memcpy(&pose->tuning, v, 7 * sizeof(float));
            if (count >= 14) {
                pose->front_turn = v[7], pose->front_rise = v[8], pose->real_shape = count < 16 || v[15];
                pose->fully_tuned = 1;
                memcpy(&pose->tuning.fill, v + 9, 5 * sizeof(float));
                pose->tuning.folds = count >= 15 ? v[14] : 1;
            }
        } else if (!strcmp(key, "mood")) {
            if (parse_floats(values, v, 15) != 15) continue;
            pose->has_mood = 1;
            pose->bounce = v[0], pose->shadow_softness = v[1], pose->underside = v[2], pose->shine_size = v[3];
            memcpy(pose->tints, v + 4, sizeof pose->tints);
            pose->sky_shine = v[13], pose->darken = v[14];
        } else if (!strcmp(key, "light") && pose->light_count < MAX_LIGHTS) {
            parse_floats(values, v, 9);
            pose->lights[pose->light_count++] = (Light){{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, v[6], v[7], v[8] > 0};
        } else if (!strcmp(key, "crop")) {
            parse_floats(rest, pose->crop[!strcmp(name, "csp") ? CSP : !strcmp(name, "bp") ? BP : STC], 4);
        } else if (!strcmp(key, "usual")) {
            parse_floats(rest, !strcmp(name, "head") ? pose->usual_head : pose->usual_body, 4);
        } else if (!strcmp(key, "prop")) {
            get_neighbour(path, name, pose->prop, sizeof pose->prop);
        } else if (!strcmp(key, "other") && pose->other_count < MAX_OTHERS) {
            Other *other = &pose->others[pose->other_count];
            if (sscanf(rest, "%47s", other->material) < 1) continue;
            get_neighbour(path, name, other->file, sizeof other->file);
            pose->other_count++;
        } else if (!strcmp(key, "actor")) {
            if (pose->actor_count == MAX_ACTORS) break;
            actor = &pose->actors[pose->actor_count++];
        } else if (!strcmp(key, "model")) {
            parse_floats(values, actor->placement, 12);
        } else {
            read_actor_line(actor, key, name, rest);
        }
    }
    fclose(file);
    return pose->width > 0 && pose->light_count > 0;
}
