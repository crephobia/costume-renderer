#pragma once
#include "simd.h"
#include <math.h>

#define ROUGHNESS 0.553f
enum { SKY_DIRECTIONS = 36 };

static float stored[256], linear[256], srgb[4097], contrast[1025], grazing[1025], directions[SKY_DIRECTIONS][2];

static void fill_tables(void)
{
    for (int i = 0; i < 256; i++) {
        double c = i / 255.0;
        stored[i] = c;
        linear[i] = c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
    }
    for (int i = 0; i <= 4096; i++) {
        double c = i / 4096.0;
        srgb[i] = c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055;
    }
    for (int i = 0; i <= 1024; i++) {
        double c = i / 1024.0;
        float smooth = 1 - ROUGHNESS;
        contrast[i] = i ? 2 * pow(c, -0.1) : 0;
        grazing[i] = fmin(smooth * smooth, exp(-6.43 * c)) * smooth + 0.0425 - 0.0275 * ROUGHNESS;
    }
    for (int i = 0; i < SKY_DIRECTIONS; i++) {
        double angle = i / 9.0 * 2 * 3.14159265358979 / 4;
        directions[i][0] = cos(angle);
        directions[i][1] = sin(angle);
    }
}

INLINE float to_linear(float c) { return linear[(int)(c * 255 + 0.5f)]; }
