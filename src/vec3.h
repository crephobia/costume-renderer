#pragma once
#include "simd.h"
#include <math.h>

typedef struct {
    float x, y, z;
} Vec3;

INLINE Vec3 vec3(float x, float y, float z) { return (Vec3){x, y, z}; }
INLINE Vec3 add(Vec3 a, Vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
INLINE Vec3 sub(Vec3 a, Vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
INLINE Vec3 scale(Vec3 a, float s) { return vec3(a.x * s, a.y * s, a.z * s); }
INLINE float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

INLINE Vec3 cross(Vec3 a, Vec3 b) { return vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

INLINE Vec3 unit(Vec3 a)
{
    float length = sqrtf(dot(a, a));
    return length > 1e-12f ? scale(a, 1 / length) : vec3(0, 0, 1);
}

// any direction square to this one
INLINE Vec3 sideways(Vec3 a) { return unit(cross(fabsf(a.z) < 0.9f ? vec3(0, 0, 1) : vec3(1, 0, 0), a)); }

// matrices are three rows of four with the move in the last column
INLINE Vec3 turn(const float *m, Vec3 v)
{
    return vec3(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[4] * v.x + m[5] * v.y + m[6] * v.z,
                m[8] * v.x + m[9] * v.y + m[10] * v.z);
}

INLINE Vec3 transform(const float *m, Vec3 v) { return add(turn(m, v), vec3(m[3], m[7], m[11])); }

typedef struct {
    float8 x, y, z;
} Vec3x8;

INLINE float8 dot8(Vec3x8 a, Vec3x8 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
INLINE float8 dot8v(Vec3x8 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

INLINE void set_lane(Vec3x8 *to, int lane, Vec3 v)
{
    to->x[lane] = v.x;
    to->y[lane] = v.y;
    to->z[lane] = v.z;
}

INLINE int min_int(int a, int b) { return a < b ? a : b; }
INLINE int max_int(int a, int b) { return a > b ? a : b; }
INLINE float clamp01(float a) { return fmaxf(0, fminf(1, a)); }
