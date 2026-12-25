#pragma once
#include "pool.h"
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#endif

typedef struct {
    const uint8_t *data;
    int size;
} Bytes;

static FILE *open_file(const char *path, const char *mode)
{
#ifdef _WIN32
    wchar_t wide_path[1024], wide_mode[8];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide_path, 1024);
    MultiByteToWideChar(CP_UTF8, 0, mode, -1, wide_mode, 8);
    return _wfopen(wide_path, wide_mode);
#else
    return fopen(path, mode);
#endif
}

static Bytes read_file(Pool *pool, const char *path)
{
    FILE *file = open_file(path, "rb");
    if (!file) return (Bytes){0};
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    uint8_t *data = NEW(pool, uint8_t, size + 8);
    size = (long)fread(data, 1, size, file);
    fclose(file);
    return (Bytes){data, (int)size};
}

// game files are big endian and reads past the end give zero
static inline int read_u8(Bytes b, int at) { return at >= 0 && at < b.size ? b.data[at] : 0; }
static inline int read_u16(Bytes b, int at) { return read_u8(b, at) << 8 | read_u8(b, at + 1); }
static inline int read_s16(Bytes b, int at) { return (int16_t)read_u16(b, at); }
static inline int read_s32(Bytes b, int at) { return (int)((uint32_t)read_u16(b, at) << 16 | read_u16(b, at + 2)); }

static inline float read_f32(Bytes b, int at)
{
    union {
        int bits;
        float value;
    } word = {read_s32(b, at)};
    int broken = (word.bits >> 23 & 255) >= 158;
    return broken ? 0 : word.value;
}

static const char *read_text(Bytes b, int at)
{
    if (at < 0 || at >= b.size || !memchr(b.data + at, 0, b.size - at)) return "";
    return (const char *)b.data + at;
}

static int has_tag(Bytes b, int at, const char *tag)
{
    return at >= 0 && at + 4 <= b.size && !memcmp(b.data + at, tag, 4);
}

// name lists used all over the model format
static int group_count(Bytes b, int group)
{
    int count = read_s32(b, group + 4);
    return count < 0 || count > 4096 ? 0 : count;
}

static const char *group_entry(Bytes b, int group, int index, int *at)
{
    int entry = group + 24 + 16 * index, name = read_s32(b, entry + 8);
    *at = group + read_s32(b, entry + 12);
    return name ? read_text(b, group + name) : "";
}

// nintendos lz10 and lz11
static Bytes unpack(Pool *pool, Bytes in)
{
    const uint8_t *data = in.data;
    int type = data[0], size = data[1] | data[2] << 8 | data[3] << 16, at = 4, done = 0;
    uint8_t *out = NEW(pool, uint8_t, size + 1);
    while (done < size && at < in.size) {
        int flags = data[at++];
        for (int bit = 128; bit && done < size; bit >>= 1) {
            if (at >= in.size || (at + 4 > in.size && flags & bit)) return (Bytes){out, done};
            if (!(flags & bit)) {
                out[done++] = data[at++];
                continue;
            }
            int a = data[at], b = data[at + 1], high = a >> 4, length, back;
            if (type == 0x10) {
                length = high + 3;
                back = (a & 15) << 8 | b;
                at += 2;
            } else if (high == 0) {
                length = ((a & 15) << 4 | b >> 4) + 17;
                back = (b & 15) << 8 | data[at + 2];
                at += 3;
            } else if (high == 1) {
                length = ((a & 15) << 12 | b << 4 | data[at + 2] >> 4) + 273;
                back = (data[at + 2] & 15) << 8 | data[at + 3];
                at += 4;
            } else {
                length = high + 1;
                back = (a & 15) << 8 | b;
                at += 2;
            }
            int from = done - back - 1;
            if (from < 0) return (Bytes){0};
            for (int i = 0; i < length && done < size; i++) out[done++] = out[from++];
        }
    }
    return (Bytes){out, done};
}

static int is_packed(Bytes b)
{
    return b.size > 4 && (b.data[0] == 0x10 || b.data[0] == 0x11) && (b.data[1] | b.data[2] | b.data[3]);
}
