#pragma once
#include <immintrin.h>
#include <stdint.h>

// eight pixels are worked on at once and gcc splits them in two without avx2
typedef float float8 __attribute__((vector_size(32)));
typedef int32_t mask8 __attribute__((vector_size(32)));

#define INLINE static inline __attribute__((always_inline))

#ifdef __AVX2__
INLINE float8 sqrt8(float8 a) { return (float8)_mm256_sqrt_ps((__m256)a); }
INLINE float8 max8(float8 a, float8 b) { return (float8)_mm256_max_ps((__m256)a, (__m256)b); }
INLINE float8 min8(float8 a, float8 b) { return (float8)_mm256_min_ps((__m256)a, (__m256)b); }
INLINE int lane_bits(mask8 m) { return _mm256_movemask_ps((__m256)m); }
INLINE mask8 whole8(float8 a) { return (mask8)_mm256_cvttps_epi32((__m256)a); }
// one by one because many processors are slow at the instruction for it
INLINE float8 pick8(const float *from, mask8 at, mask8 wanted)
{
    int where[8];
    at &= wanted;
    __builtin_memcpy(where, &at, sizeof at);
    float8 out = {from[where[0]], from[where[1]], from[where[2]], from[where[3]],
                  from[where[4]], from[where[5]], from[where[6]], from[where[7]]};
    return (float8)((mask8)out & wanted);
}

// as many floats as fit in one register
enum { WIDE = 8 };
typedef __m256 wide;
INLINE wide min_wide(wide a, wide b) { return _mm256_min_ps(a, b); }
INLINE wide max_wide(wide a, wide b) { return _mm256_max_ps(a, b); }
INLINE wide load_wide(const float *from) { return _mm256_loadu_ps(from); }
INLINE void store_wide(float *to, wide v) { _mm256_storeu_ps(to, v); }
#else
enum { WIDE = 4 };
typedef __m128 wide;
INLINE wide min_wide(wide a, wide b) { return _mm_min_ps(a, b); }
INLINE wide max_wide(wide a, wide b) { return _mm_max_ps(a, b); }
INLINE wide load_wide(const float *from) { return _mm_loadu_ps(from); }
INLINE void store_wide(float *to, wide v) { _mm_storeu_ps(to, v); }

typedef union {
    float8 whole;
    __m128 half[2];
} Halves;

INLINE float8 sqrt8(float8 a)
{
    Halves x = {a};
    x.half[0] = _mm_sqrt_ps(x.half[0]);
    x.half[1] = _mm_sqrt_ps(x.half[1]);
    return x.whole;
}

INLINE float8 max8(float8 a, float8 b)
{
    Halves x = {a}, y = {b};
    x.half[0] = _mm_max_ps(x.half[0], y.half[0]);
    x.half[1] = _mm_max_ps(x.half[1], y.half[1]);
    return x.whole;
}

INLINE float8 min8(float8 a, float8 b)
{
    Halves x = {a}, y = {b};
    x.half[0] = _mm_min_ps(x.half[0], y.half[0]);
    x.half[1] = _mm_min_ps(x.half[1], y.half[1]);
    return x.whole;
}

INLINE int lane_bits(mask8 m)
{
    Halves x = {(float8)m};
    return _mm_movemask_ps(x.half[0]) | _mm_movemask_ps(x.half[1]) << 4;
}

INLINE mask8 whole8(float8 a) { return __builtin_convertvector(a, mask8); }

INLINE float8 pick8(const float *from, mask8 at, mask8 wanted)
{
    float8 out = {0};
    for (int k = 0; k < 8; k++) {
        if (wanted[k]) out[k] = from[at[k]];
    }
    return out;
}
#endif

typedef int32_t mask_wide __attribute__((vector_size(sizeof(wide))));

#ifdef __AVX2__
INLINE int wide_bits(mask_wide m) { return _mm256_movemask_ps((wide)m); }
#else
INLINE int wide_bits(mask_wide m) { return _mm_movemask_ps((wide)m); }
#endif
INLINE mask8 mask_of(int lanes)
{
    const mask8 bits = {1, 2, 4, 8, 16, 32, 64, 128};
    return (bits & lanes) != 0;
}
INLINE float8 splat(float a) { return (float8){a, a, a, a, a, a, a, a}; }
INLINE float8 select8(mask8 m, float8 a, float8 b) { return (float8)((m & (mask8)a) | (~m & (mask8)b)); }
INLINE wide select_wide(mask_wide m, wide a, wide b) { return (wide)((m & (mask_wide)a) | (~m & (mask_wide)b)); }
INLINE float8 abs8(float8 a) { return max8(a, -a); }
INLINE float8 clamp8(float8 a) { return min8(max8(a, splat(0)), splat(1)); }
INLINE float8 load8(const float *from)
{
    float8 v;
    __builtin_memcpy(&v, from, sizeof v);
    return v;
}
INLINE void store8(float *to, float8 v) { __builtin_memcpy(to, &v, sizeof v); }
