#pragma once
#include "file.h"
#include "simd.h"
#include <math.h>

enum { I4, I8, IA4, IA8, RGB565, RGB5A3, RGBA8, C4 = 8, C8, C14, CMPR = 14 };

typedef struct {
    const char *name;
    int width, height, has_alpha;
    uint8_t *pixels;
    Bytes file;
    int at;
} Texture;

typedef struct {
    const char *name;
    uint8_t *colours;
    int count;
} Palette;

static inline uint8_t widen(int value, int bits) { return value * 255 / ((1 << bits) - 1); }

static void decode_colour(int value, int format, uint8_t *out)
{
    if (format == IA8) {
        out[0] = out[1] = out[2] = value;
        out[3] = value >> 8;
    } else if (format == RGB565) {
        out[0] = widen(value >> 11, 5);
        out[1] = widen(value >> 5 & 63, 6);
        out[2] = widen(value & 31, 5);
        out[3] = 255;
    } else if (value & 0x8000) {
        out[0] = widen(value >> 10 & 31, 5);
        out[1] = widen(value >> 5 & 31, 5);
        out[2] = widen(value & 31, 5);
        out[3] = 255;
    } else {
        out[0] = widen(value >> 8 & 15, 4);
        out[1] = widen(value >> 4 & 15, 4);
        out[2] = widen(value & 15, 4);
        out[3] = widen(value >> 12 & 7, 3);
    }
}

static Palette read_palette(Pool *pool, Bytes b, int at, const char *name)
{
    int from = at + read_s32(b, at + 16), format = read_s32(b, at + 24), count = read_u16(b, at + 28);
    Palette palette = {name, NEW(pool, uint8_t, count * 4 + 4), count};
    for (int i = 0; i < count; i++) {
        decode_colour(read_u16(b, from + 2 * i),
                      format == 0   ? IA8
                      : format == 1 ? RGB565
                                    : RGB5A3,
                      palette.colours + i * 4);
    }
    return palette;
}

static void put_pixel(Texture *t, int x, int y, const uint8_t *colour)
{
    if (x < t->width && y < t->height) memcpy(t->pixels + (y * t->width + x) * 4, colour, 4);
}

static int decode_cmpr_block(Texture *t, int at, int block_x, int block_y)
{
    for (int part = 0; part < 4; part++, at += 8) {
        int first = read_u16(t->file, at), second = read_u16(t->file, at + 2), blended = first > second;
        uint32_t picks = read_s32(t->file, at + 4);
        uint8_t c[4][4];
        decode_colour(first, RGB565, c[0]);
        decode_colour(second, RGB565, c[1]);
        for (int k = 0; k < 3; k++) {
            c[2][k] = blended ? (5 * c[0][k] + 3 * c[1][k]) >> 3 : (c[0][k] + c[1][k]) / 2;
            c[3][k] = blended ? (3 * c[0][k] + 5 * c[1][k]) >> 3 : c[2][k];
        }
        c[2][3] = 255;
        c[3][3] = blended ? 255 : 0;
        for (int i = 0; i < 16; i++) {
            put_pixel(t, block_x + part % 2 * 4 + i % 4, block_y + part / 2 * 4 + i / 4, c[picks >> (30 - 2 * i) & 3]);
        }
    }
    return at;
}

static int decode_rgba8_block(Texture *t, int at, int block_x, int block_y)
{
    for (int i = 0; i < 16; i++) {
        int ar = at + 2 * i, gb = ar + 32;
        uint8_t c[4] = {read_u8(t->file, ar + 1), read_u8(t->file, gb), read_u8(t->file, gb + 1), read_u8(t->file, ar)};
        put_pixel(t, block_x + i % 4, block_y + i / 4, c);
    }
    return at + 64;
}

static void decode_texture(Pool *pool, Texture *t, const Palette *palette)
{
    int at = t->at + read_s32(t->file, t->at + 16), format = read_s32(t->file, t->at + 32);
    int four_bits = format == I4 || format == C4, one_byte = format == I8 || format == IA4 || format == C8;
    int block_width = four_bits || one_byte || format == CMPR ? 8 : 4;
    int block_height = four_bits || format == CMPR ? 8 : 4;
    t->pixels = NEW(pool, uint8_t, t->width * t->height * 4 + 4);

    for (int by = 0; by < t->height; by += block_height) {
        for (int bx = 0; bx < t->width; bx += block_width) {
            if (format == CMPR) {
                at = decode_cmpr_block(t, at, bx, by);
                continue;
            }
            if (format == RGBA8) {
                at = decode_rgba8_block(t, at, bx, by);
                continue;
            }
            for (int i = 0; i < block_width * block_height; i++) {
                int value;
                uint8_t c[4] = {0};
                if (four_bits) {
                    value = read_u8(t->file, at) >> (i % 2 ? 0 : 4) & 15;
                    at += i % 2;
                } else if (one_byte) {
                    value = read_u8(t->file, at++);
                } else {
                    value = read_u16(t->file, at);
                    at += 2;
                }
                if (format == I4) {
                    memset(c, value * 17, 4);
                } else if (format == I8) {
                    memset(c, value, 4);
                } else if (format == IA4) {
                    memset(c, (value & 15) * 17, 3);
                    c[3] = (value >> 4) * 17;
                } else if (format >= C4 && format <= C14) {
                    value &= 0x3fff;
                    if (palette && value < palette->count) memcpy(c, palette->colours + value * 4, 4);
                } else {
                    decode_colour(value, format, c);
                }
                put_pixel(t, bx + i % block_width, by + i / block_width, c);
            }
        }
    }
    for (int i = 0; i < t->width * t->height && !t->has_alpha; i++) t->has_alpha = t->pixels[i * 4 + 3] < 128;
}

enum { CLAMP, REPEAT, MIRROR };

INLINE float wrap(float v, int mode)
{
    if (mode == CLAMP) return v < 0 ? 0 : v > 0.99999f ? 0.99999f : v;
    float whole = floorf(v), rest = v - whole;
    return mode == MIRROR && ((int)whole & 1) ? 1 - rest : rest;
}

// smooth lookup where to_colour turns bytes into the wanted brightness and alpha stays as stored
INLINE void sample(const Texture *t, int wrap_u, int wrap_v, float u, float v, const float *to_colour,
                   const float *to_alpha, float *out)
{
    if (!t) {
        out[0] = out[1] = out[2] = 0.5f;
        out[3] = 1;
        return;
    }
    float x = wrap(u, wrap_u) * t->width + 0.5f, y = wrap(v, wrap_v) * t->height + 0.5f;
    int left = (int)x - 1, top = (int)y - 1, right = left + 1, bottom = top + 1;
    float fx = x - 1 - left, fy = y - 1 - top;
    if (left < 0) left = wrap_u == REPEAT ? t->width - 1 : 0;
    if (top < 0) top = wrap_v == REPEAT ? t->height - 1 : 0;
    if (right >= t->width) right = wrap_u == REPEAT ? 0 : t->width - 1;
    if (bottom >= t->height) bottom = wrap_v == REPEAT ? 0 : t->height - 1;

    const uint8_t *a = t->pixels + (top * t->width + left) * 4, *b = t->pixels + (top * t->width + right) * 4;
    const uint8_t *c = t->pixels + (bottom * t->width + left) * 4, *d = t->pixels + (bottom * t->width + right) * 4;
    float wa = (1 - fx) * (1 - fy), wb = fx * (1 - fy), wc = (1 - fx) * fy, wd = fx * fy;
    for (int k = 0; k < 3; k++)
        out[k] = to_colour[a[k]] * wa + to_colour[b[k]] * wb + to_colour[c[k]] * wc + to_colour[d[k]] * wd;
    out[3] = to_alpha[a[3]] * wa + to_alpha[b[3]] * wb + to_alpha[c[3]] * wc + to_alpha[d[3]] * wd;
}
