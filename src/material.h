#pragma once
#include "texture.h"
#include "vec3.h"

enum { MAX_LAYERS = 8, MAX_STAGES = 16 };
enum { FROM_UV = 0, FROM_CAMERA = 1 };
enum { NOT_DYED, MAYBE_DYED, DYED };

typedef struct {
    const char *texture_name;
    const Texture *texture;
    // projection is zero for painted on textures and anything else is a reflection
    int wrap_u, wrap_v, projection, light, uv_row;
    float scale[2], move[2], turn_cos, turn_sin;
    Vec3 axis_x, axis_y;
} Layer;

// one colour mixing step of the consoles graphics chip
typedef struct {
    int colour, alpha, layer, light_channel, colour_constant, alpha_constant;
} Stage;

typedef struct {
    const char *name;
    int cull, alpha_test, blend, additive, opened;
    int draw_order, hides_later; // see through materials are drawn in order and only some block what comes after
    int layer_count, stage_count;
    int simple;         // just one lit texture
    int uses_light;     // the stages mix in light
    int shaded;         // lights change it and otherwise it glows
    int reflects, halo; // halo when the reflection turns white at its edge
    int cutout, see_through, glassy, floats, dyed, painted;
    int highlight_only[2], swizzle[16];
    float registers[16], constants[16];
    float full_light, base_colour[3], tint[3];
    float strength; // of colours that are not from a texture
    float lit_area; // that shines without any light like a lamp painted on armor
    int lit;
    float mirror;   // share of its brightness that is reflections
    Layer layers[MAX_LAYERS];
    Stage stages[MAX_STAGES];
} Material;

static void read_layers(Bytes b, int at, Material *m)
{
    int refs = at + read_s32(b, at + 0x30);
    m->layer_count = min_int(max_int(read_s32(b, at + 0x2c), 0), MAX_LAYERS);
    for (int i = 0; i < m->layer_count; i++) {
        int ref = refs + 0x34 * i, placing = at + 0x1ac + 20 * i, mapping = at + 0x24c + 0x34 * i;
        float angle = read_f32(b, placing + 8) * 0.017453293f;
        m->layers[i] = (Layer){
            .texture_name = read_text(b, ref + read_s32(b, ref)),
            .wrap_u = read_s32(b, ref + 0x18),
            .wrap_v = read_s32(b, ref + 0x1c),
            .projection = read_u8(b, mapping + 2),
            .light = (int8_t)read_u8(b, mapping + 1),
            .uv_row = 5 + i,
            .scale = {read_f32(b, placing), read_f32(b, placing + 4)},
            .move = {read_f32(b, placing + 12), read_f32(b, placing + 16)},
            .turn_cos = cosf(angle),
            .turn_sin = sinf(angle),
        };
    }
}

static void read_register(Material *m, int id, int value)
{
    int constant = value >> 23 & 1, at = (id - 0xe0) / 2 * 4, low = value & 0x7ff, high = value >> 12 & 0x7ff;
    float *into = constant ? m->constants : m->registers;
    if (!constant) {
        low = (low ^ 0x400) - 0x400;
        high = (high ^ 0x400) - 0x400;
    }
    into[at + (id % 2 ? 2 : 0)] = low / 255.f;
    into[at + (id % 2 ? 1 : 3)] = high / 255.f;
}

static void read_display_list(Bytes b, int at, Material *m)
{
    for (int end = at + 0x180; at < end;) {
        int command = read_u8(b, at);
        if (!command) {
            at++;
        } else if (command == 0x10) {
            int count = read_u16(b, at + 1) + 1, first = read_u16(b, at + 3) - 0x1040;
            for (int i = 0; i < count; i++) {
                int layer = first + i;
                if (layer >= 0 && layer < m->layer_count)
                    m->layers[layer].uv_row = read_s32(b, at + 5 + 4 * i) >> 7 & 31;
            }
            at += 5 + 4 * count;
        } else if (command == 0x61) {
            int id = read_u8(b, at + 1), value = read_s32(b, at + 1) & 0xffffff;
            if (id == 0xf3) m->alpha_test = value;
            if (id == 0x40) m->hides_later = value >> 4 & 1;
            if (id >= 0xe0 && id < 0xe8) read_register(m, id, value);
            if (id == 0x41) {
                m->blend = value & 1;
                m->additive = (value >> 5 & 7) == 1;
            }
            at += 5;
        } else {
            break;
        }
    }
}

static void read_stages(Bytes b, int at, Material *m)
{
    int registers[256] = {0}, mask = 0xffffff;
    m->stage_count = min_int(read_u8(b, at + 12), MAX_STAGES);
    for (int p = at + 32, end = p + 0x60 + 0x30 * 8; p < end;) {
        if (read_u8(b, p) != 0x61) {
            p++;
            continue;
        }
        int id = read_u8(b, p + 1), value = read_s32(b, p + 1) & 0xffffff;
        p += 5;
        if (id == 0xfe) {
            mask = value;
        } else {
            registers[id] = (registers[id] & ~mask) | (value & mask);
            mask = 0xffffff;
        }
    }
    for (int i = 0; i < 16; i++) m->swizzle[i] = registers[0xf6 + i / 2] >> i % 2 * 2 & 3;
    for (int i = 0; i < m->stage_count; i++) {
        int order = registers[0x28 + i / 2] >> i % 2 * 12, constant = registers[0xf6 + i / 2] >> (4 + i % 2 * 10);
        m->stages[i] = (Stage){registers[0xc0 + 2 * i], registers[0xc1 + 2 * i], order & 64 ? order & 7 : -1,
                               order >> 7 & 7,          constant & 31,           constant >> 5 & 31};
    }
    // the game fills these in while playing
    memset(m->constants, 0, 8 * sizeof(float));
}

// how much light it takes to reach full brightness since stages can multiply it
static float find_full_light(Material *m)
{
    static const float gains[] = {1, 2, 4, 0.5f};
    float light[4] = {0};
    for (int i = 0; i < m->stage_count; i++) {
        const Stage *s = &m->stages[i];
        float most = 0;
        for (int k = 0; k < 4; k++) {
            int input = s->colour >> 4 * k & 15;
            if (input == 10 && s->light_channel < 2 && !m->highlight_only[s->light_channel]) {
                m->uses_light = 1;
                most = fmaxf(most, 1);
            } else if (input < 8 && input % 2 == 0) {
                most = fmaxf(most, light[input / 2]);
            }
        }
        light[s->colour >> 22 & 3] = most * gains[s->colour >> 20 & 3];
    }
    return light[0] > 0 ? 1 / light[0] : 1;
}

static int is_simple(const Material *m)
{
    const Layer *l = &m->layers[0];
    if (!m->stage_count) return 1;
    return m->layer_count == 1 && !l->projection && l->uv_row == 5 && l->scale[0] == 1 && l->scale[1] == 1 &&
           l->turn_cos == 1 && !l->move[0] && !l->move[1] && m->uses_light &&
           m->tint[0] + m->tint[1] + m->tint[2] > 2.99f;
}

static void read_material(Bytes b, int at, int version, const char *name, Material *m)
{
    int channel = at + 0x3ec, source = read_s32(b, channel + 12), shader = read_s32(b, at + 0x28);
    m->name = name;
    m->cull = read_s32(b, at + 0x18);
    m->alpha_test = 0x3f0000;
    m->full_light = 1;
    m->hides_later = 1;
    m->shaded = source >> 1 & 1;
    m->dyed = source & 1 ? MAYBE_DYED : NOT_DYED;
    for (int i = 0; i < 2; i++) m->highlight_only[i] = (read_s32(b, channel + 20 * i + 12) & 0x600) == 0x200;
    read_layers(b, at, m);
    read_display_list(b, at + read_s32(b, at + (version >= 10 ? 0x3c : 0x38)), m);
    if (shader) {
        read_stages(b, at + shader, m);
        m->full_light = find_full_light(m);
    }
    if (m->stage_count && !m->uses_light) m->shaded = 0;
    // parts without textures are painted for half the light
    m->strength = m->layer_count ? 1 : 0.5f;
    for (int i = 0; i < 3; i++) {
        m->base_colour[i] = m->dyed ? 128 / 255.f : read_u8(b, channel + 4 + i) / 255.f;
        m->tint[i] = m->dyed || !m->uses_light ? 1 : fminf(1, m->strength * m->base_colour[i] / m->full_light);
    }
    m->simple = is_simple(m);
    for (int i = 0; i < m->layer_count; i++) m->reflects |= m->layers[i].projection != FROM_UV;
}
