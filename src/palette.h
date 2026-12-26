#pragma once
#include "picture.h"

// the game stores a picture as 256 colours so picking them here keeps it from picking worse ones
#define PALETTE_SIZE 255 // the last one is for empty pixels
#define PALETTE_ROUNDS 12
#define ALPHA_WEIGHT 3.0f // keeps soft edges from sharing colours with solid parts
#define EDGE_WEIGHT 0.15f
#define HIDDEN_WEIGHT 0.02f
#define DITHER 0.5f

typedef struct {
    float v[4];
} Tone; // colour in oklab where equal steps look equal

typedef struct {
    float v[4][PALETTE_SIZE + 9];
    uint8_t stored[PALETTE_SIZE][4];
} Picks;

// solid colours have 5 bits each and the rest 4 with 3 for alpha
static void round_like_game(uint8_t *c)
{
    int alpha = (c[3] * 7 + 127) / 255;
    for (int k = 0; k < 3; k++) {
        int five = (c[k] * 31 + 127) / 255;
        c[k] = alpha == 7 ? five << 3 | five >> 2 : (c[k] * 15 + 127) / 255 * 17;
    }
    c[3] = alpha << 5 | alpha << 2 | alpha >> 1;
}

static Tone to_tone(const uint8_t *c)
{
    float r = linear[c[0]], g = linear[c[1]], b = linear[c[2]];
    float l = cbrtf(0.4122215f * r + 0.5363325f * g + 0.0514460f * b),
          m = cbrtf(0.2119035f * r + 0.6806996f * g + 0.1073970f * b),
          s = cbrtf(0.0883025f * r + 0.2817188f * g + 0.6299787f * b);
    return (Tone){{0.2104543f * l + 0.7936178f * m - 0.0040721f * s, 1.9779985f * l - 2.4285922f * m + 0.4505937f * s,
                   0.0259040f * l + 0.7827718f * m - 0.8086758f * s, c[3] / 255.f * ALPHA_WEIGHT}};
}

static void to_stored(const float *v, uint8_t *c)
{
    float l = v[0] + 0.3963378f * v[1] + 0.2158038f * v[2], m = v[0] - 0.1055613f * v[1] - 0.0638542f * v[2],
          s = v[0] - 0.0894842f * v[1] - 1.2914855f * v[2];
    l *= l * l, m *= m * m, s *= s * s;
    float colour[3] = {4.0767417f * l - 3.3077116f * m + 0.2309699f * s,
                       -1.2684380f * l + 2.6097574f * m - 0.3413194f * s,
                       -0.0041961f * l - 0.7034186f * m + 1.7076147f * s};
    for (int k = 0; k < 3; k++) c[k] = srgb[(int)(clamp01(colour[k]) * 4096 + 0.5f)] * 255 + 0.5f;
    c[3] = clamp01(v[3] / ALPHA_WEIGHT) * 255 + 0.5f;
    round_like_game(c);
}

static int find_nearest(const Picks *picks, int count, const float *v)
{
    float best = 1e9f, found[8];
    int nearest = 0;
    for (int i = 0; i < count; i += 8) {
        float8 distance = splat(0), theirs;
        for (int k = 0; k < 4; k++) {
            memcpy(&theirs, picks->v[k] + i, sizeof theirs);
            theirs -= v[k];
            distance += theirs * theirs;
        }
        memcpy(found, &distance, sizeof found);
        for (int k = 0; k < 8 && i + k < count; k++) {
            if (found[k] < best) best = found[k], nearest = i + k;
        }
    }
    return nearest;
}

static void add_colour(Picks *picks, int at, const float *v)
{
    for (int k = 0; k < 4; k++) picks->v[k][at] = v[k];
}

static int pick_colours(Pool *pool, Picks *picks, const Tone *tones, const float *weights, int size)
{
    // each starting colour is one the others do not cover yet
    float *missed = NEW(pool, float, size);
    int count = 0;
    uint32_t random = 1;
    for (int i = 0; i < size; i++) missed[i] = weights[i];
    for (; count < PALETTE_SIZE; count++) {
        double total = 0;
        for (int i = 0; i < size; i++) total += missed[i];
        if (total < 1e-7) break;
        random = random * 1664525u + 1013904223u;
        double left = total * (random / 4294967296.0);
        int pick = 0;
        while (pick < size - 1 && (left -= missed[pick]) > 0) pick++;
        while (pick > 0 && !missed[pick]) pick--;
        add_colour(picks, count, tones[pick].v);
        for (int i = 0; i < size; i++) {
            float distance = 0;
            for (int k = 0; k < 4; k++) {
                float apart = tones[i].v[k] - tones[pick].v[k];
                distance += apart * apart;
            }
            missed[i] = fminf(missed[i], distance * weights[i]);
        }
    }
    // then every colour moves to the middle of the pixels that use it
    for (int round = 0; round < PALETTE_ROUNDS; round++) {
        float sums[PALETTE_SIZE][5] = {0};
        for (int i = 0; i < size; i++) {
            if (!weights[i]) continue;
            float *sum = sums[find_nearest(picks, count, tones[i].v)];
            for (int k = 0; k < 4; k++) sum[k] += tones[i].v[k] * weights[i];
            sum[4] += weights[i];
        }
        for (int i = 0; i < count; i++) {
            for (int k = 0; k < 4 && sums[i][4] > 0; k++) picks->v[k][i] = sums[i][k] / sums[i][4];
        }
    }
    for (int i = 0; i < count; i++) {
        float v[4] = {picks->v[0][i], picks->v[1][i], picks->v[2][i], picks->v[3][i]};
        to_stored(v, picks->stored[i]);
        add_colour(picks, i, to_tone(picks->stored[i]).v);
    }
    return count;
}

static uint8_t *limit_colours(Pool *pool, uint8_t *pixels, int width, int height)
{
    int size = width * height;
    Tone *tones = NEW(pool, Tone, size);
    float *weights = NEW(pool, float, size), *errors = NEW(pool, float, (width + 2) * (height + 1) * 3);
    for (int i = 0; i < size; i++) {
        uint8_t *c = pixels + i * 4, rounded[4];
        memcpy(rounded, c, 4);
        round_like_game(rounded);
        c[3] = rounded[3];
        tones[i] = to_tone(c);
        weights[i] = c[3] == 255 ? 1 : c[3] ? EDGE_WEIGHT : c[0] || c[1] || c[2] ? HIDDEN_WEIGHT : 0;
    }
    Picks *picks = NEW(pool, Picks, 1);
    int count = pick_colours(pool, picks, tones, weights, size);
    for (int i = 0; i < size; i++) {
        if (!weights[i]) continue;
        // what one pixel gets wrong is made up for by the ones after it
        float v[4], *error = errors + (i / width * (width + 2) + i % width + 1) * 3;
        int solid = pixels[i * 4 + 3] == 255;
        for (int k = 0; k < 4; k++) v[k] = tones[i].v[k] + (k < 3 && solid ? error[k] * DITHER : 0);
        int nearest = find_nearest(picks, count, v);
        memcpy(pixels + i * 4, picks->stored[nearest], 4);
        for (int k = 0; k < 3 && solid; k++) {
            float wrong = (v[k] - picks->v[k][nearest]) / 16;
            error[3 + k] += wrong * 7;
            error[(width + 1) * 3 + k] += wrong * 3;
            error[(width + 2) * 3 + k] += wrong * 5;
            error[(width + 3) * 3 + k] += wrong;
        }
    }
    return pixels;
}
