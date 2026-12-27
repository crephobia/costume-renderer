#pragma once
#include "draw.h"

typedef struct {
    float left, top, right, bottom;
} Rect;

#define BLOOM_TIGHT 0.7f
#define BLOOM_WIDE 0.4f
#define BLOOM_LANDS 1.1f
#define SHARPNESS 0.25f // matches the games own pictures
#define SHARPEN_WIDTH 2.4f
#define SPREAD_STEPS 4

static Rect get_bounds(const Mesh *mesh, const Pose *pose, int head_only)
{
    const int *triangles = head_only ? mesh->head_triangles : mesh->triangles;
    int count = head_only ? mesh->head_count : mesh->triangle_count;
    View view = get_view(pose);
    Rect r = {1e9f, 1e9f, -1e9f, -1e9f};
    for (int i = 0; i < count * 3; i++) {
        if (head_only && mesh->head_weight[triangles[i]] < 0.5f) continue;
        Vec3 d = sub(mesh->positions[triangles[i]], view.eye);
        float zoom = pose->focal * pose->width / -dot(d, view.back);
        float x = pose->width / 2.f + dot(d, view.right) * zoom, y = pose->height / 2.f - dot(d, view.up) * zoom;
        r.left = fminf(r.left, x);
        r.right = fmaxf(r.right, x);
        r.top = fminf(r.top, y);
        r.bottom = fmaxf(r.bottom, y);
    }
    return r;
}

// a head where the usual one is means the body fits too however far its cape or sword reaches
static int is_in_place(const float *usual, Rect head)
{
    float width = usual[2] - usual[0], height = usual[3] - usual[1];
    float shared_width = fminf(head.right, usual[2]) - fmaxf(head.left, usual[0]),
          shared_height = fminf(head.bottom, usual[3]) - fmaxf(head.top, usual[1]);
    // a hat or antenna sticks out one way but a bigger head grows both ways
    int is_big = head.right - head.left > 1.6f * width && head.bottom - head.top > 1.6f * height;
    // the face is not where it should be on a head that reaches far down
    int is_long = head.bottom - usual[3] > 0.65f * height;
    return shared_width > 0.8f * width && shared_height > 0.8f * height && !is_big && !is_long;
}

static Box get_crop(const float *crop) { return (Box){crop[0], crop[1], crop[2] - crop[0], crop[3] - crop[1]}; }

// the poses own crop moved and zoomed to fit skins of another size
static Box fit_crop(const float *crop, const float *usual, Rect now)
{
    float width = crop[2] - crop[0], height = crop[3] - crop[1];
    float zoom = fmaxf((now.right - now.left) / (usual[2] - usual[0]), (now.bottom - now.top) / (usual[3] - usual[1]));
    int fits = now.left >= crop[0] - 2 && now.right <= crop[2] + 2 && now.top >= crop[1] - 2;
    if (zoom > 0.93f && zoom < 1.04f && fits) return get_crop(crop);
    float middle = (crop[0] + crop[2]) / 2 - (usual[0] + usual[2]) / 2, top = crop[1] - usual[1];
    width *= zoom;
    height *= zoom;
    return (Box){(int)((now.left + now.right) / 2 + middle * zoom - width / 2), (int)(now.top + top * zoom), (int)width,
                 (int)height};
}

// wide skins may run past the sides a little since fitting all of an ear or a hammer makes the rest tiny
static Box fit_body(const float *crop, const float *usual, Rect now)
{
    float width = crop[2] - crop[0], height = crop[3] - crop[1], usual_height = usual[3] - usual[1];
    float now_width = now.right - now.left, now_height = now.bottom - now.top;
    Box all = fit_crop(crop, usual, now);
    float zoom = fmaxf(now_height / usual_height, 0.75f * now_width / width);
    if (zoom * width >= all.width) return all;
    float middle = (crop[0] + crop[2]) / 2 - (usual[0] + usual[2]) / 2, spare = usual_height * zoom - now_height;
    return (Box){(int)((now.left + now.right) / 2 + (middle - width / 2) * zoom),
                 (int)(now.top + (crop[1] - usual[1]) * zoom - spare / 2), (int)(width * zoom), (int)(height * zoom)};
}

// an icon goes by the longest side so wide hair does not shrink the whole head
static Box fit_icon(const float *crop, const float *usual, Rect now)
{
    float longest = fmaxf(now.right - now.left, now.bottom - now.top), width = crop[2] - crop[0];
    float by_length = width * longest / fmaxf(usual[2] - usual[0], usual[3] - usual[1]), whole = longest * 1.08f;
    Box all = fit_crop(crop, usual, now);
    // some usual icons cut off a long hat on purpose so only closer ones have to hold the whole head
    float side = fmaxf(by_length, fminf(whole, fmaxf(width, all.width)));
    if (fabsf(side - all.width) < 2) return all;
    if (side >= whole) {
        return (Box){(int)((now.left + now.right - side) / 2), (int)((now.top + now.bottom - side) / 2), (int)side,
                     (int)side};
    }
    float zoom = side / width, x = (crop[0] + crop[2] - usual[0] - usual[2]) * zoom;
    return (Box){(int)((now.left + now.right + x - side) / 2), (int)(now.top + (crop[1] - usual[1]) * zoom), (int)side,
                 (int)side};
}

// averages rows down to a new width and swaps rows with columns so running it twice resizes both ways
static float *shrink_rows(Pool *pool, const float *in, int width, int height, int channels, float from, float length,
                          int new_width)
{
    enum { MOST = 256, ROWS = 32 };
    float *out = NEW_RAW(pool, float, new_width *height *channels), step = length / new_width;
    float *weights = NEW_RAW(pool, float, new_width *MOST);
    int *starts = NEW_RAW(pool, int, new_width * 2);
    for (int x = 0; x < new_width; x++) {
        float start = from + x * step, end = start + step;
        int first = (int)floorf(start), count = min_int(MOST, (int)ceilf(end) - first), skip = max_int(0, -first);
        for (int i = skip; i < count; i++)
            weights[x * MOST + i - skip] = fmaxf(0, fminf(end, first + i + 1) - fmaxf(start, first + i)) / step;
        starts[x * 2] = first + skip;
        starts[x * 2 + 1] = min_int(count, width - first) - skip;
    }
    // a few rows at a time so what is read and written stays close by
    for (int top = 0; top < height; top += ROWS) {
        for (int x = 0; x < new_width; x++) {
            const float *share = weights + x * MOST;
            for (int y = top; y < min_int(height, top + ROWS); y++) {
                const float *p = in + (y * width + starts[x * 2]) * channels;
                float *to = out + (x * height + y) * channels, sum = 0;
                if (channels == 4) {
                    __m128 all = _mm_setzero_ps();
                    for (int i = 0; i < starts[x * 2 + 1]; i++) all += _mm_loadu_ps(p + i * 4) * _mm_set1_ps(share[i]);
                    _mm_storeu_ps(to, all);
                    continue;
                }
                for (int i = 0; i < starts[x * 2 + 1]; i++) sum += p[i] * share[i];
                *to = sum;
            }
        }
    }
    return out;
}

static float *resize(Pool *pool, const float *in, const Picture *picture, int channels, Rect from, int width,
                     int height)
{
    float *turned =
        shrink_rows(pool, in, picture->width, picture->height, channels, from.left, from.right - from.left, width);
    return shrink_rows(pool, turned, picture->height, width, channels, from.top, from.bottom - from.top, height);
}

static void blur(Pool *pool, float *pixels, int width, int height, float sigma)
{
    enum { MOST = 31 };
    float weights[64], sum = 0, *row_sums = NEW_RAW(pool, float, width *height);
    float *row = NEW(pool, float, max_int(width, height) + 2 * MOST + 8);
    int radius = min_int(MOST, (int)ceilf(sigma * 2.7f));
    for (int i = -radius; i <= radius; i++) sum += weights[i + radius] = expf(-i * i / (2 * sigma * sigma));
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < height; y++) {
            memcpy(row + MOST, pixels + y * width, width * sizeof *row);
            memset(row + MOST + width, 0, MOST * sizeof *row);
            for (int x = 0; x < width; x += 8) {
                float8 total = splat(0);
                for (int i = -radius; i <= radius; i++)
                    total += load8(row + MOST + x + i) * (weights[i + radius] / sum);
                memcpy(row_sums + y * width + x, &total, min_int(8, width - x) * sizeof(float));
            }
        }
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) pixels[x * height + y] = row_sums[y * width + x];
        }
        int swap = width;
        width = height;
        height = swap;
    }
}

// compares each pixel with its surroundings inside the costume so the outline gets no halo
static void sharpen(Pool *pool, float *pixels, int width, int height, float unit_size, float strength)
{
    int size = width * height;
    float *soft[4];
    for (int k = 0; k < 4; k++) {
        soft[k] = NEW(pool, float, size);
        for (int i = 0; i < size; i++) soft[k][i] = fminf(pixels[i * 4 + k], pixels[i * 4 + 3]);
        blur(pool, soft[k], width, height, SHARPEN_WIDTH * unit_size);
    }
    for (int i = 0; i < size; i++) {
        float *p = pixels + i * 4;
        if (p[3] <= 0) continue;
        for (int k = 0; k < 3; k++) {
            float value = fminf(p[k], p[3]);
            p[k] = fmaxf(0, value + SHARPNESS * strength * (value - soft[k][i] / soft[3][i] * p[3]));
        }
    }
}

// light from glowing parts spills over what is around them and turns their middle white
// most of what goes far takes the colour of what it lands on so black things stay black
static void add_bloom(Pool *pool, const Picture *picture, Rect from, float *pixels, int width, int height,
                      float unit_size, float strength)
{
    int size = width * height, area = picture->width * picture->height;
    float *tight[3], *wide[3], covered = 0, lit = 0;
    for (int k = 0; k < 3; k++) {
        tight[k] = resize(pool, picture->glow + area * k, picture, 1, from, width, height);
        wide[k] = NEW(pool, float, size);
        memcpy(wide[k], tight[k], sizeof(float) * size);
    }
    for (int i = 0; i < size; i++) {
        covered += pixels[i * 4 + 3];
        lit += fmaxf(tight[0][i], fmaxf(tight[1][i], tight[2][i]));
    }
    // flat costumes ignore lights all over and are not meant to glow
    if (!lit || lit > covered * BLOOM_LARGEST) return;
    for (int k = 0; k < 3; k++) {
        blur(pool, tight[k], width, height, 1.2f * unit_size);
        blur(pool, wide[k], width, height, 5 * unit_size);
    }
    for (int i = 0; i < size; i++) {
        float *p = pixels + i * 4, most = 0, air = 1 - clamp01(p[3]);
        for (int k = 0; k < 3; k++) {
            float reach = BLOOM_WIDE + BLOOM_LANDS * (clamp01(p[k]) + air);
            float light = fminf(1, (tight[k][i] * BLOOM_TIGHT + wide[k][i] * reach) * strength);
            p[k] += light * (1 - clamp01(p[k]));
            most = fmaxf(most, light);
        }
        p[3] += most * (1 - clamp01(p[3]));
    }
}

// games blend in the colour of invisible pixels when they stretch a picture so black ones leave a dark line
static void spread_colour(Pool *pool, uint8_t *out, int width, int height)
{
    uint8_t *step = NEW(pool, uint8_t, width * height);
    for (int i = 0; i < width * height; i++) step[i] = out[i * 4 + 3] > 0;
    for (int pass = 1; pass <= SPREAD_STEPS; pass++) {
        for (int i = 0; i < width * height; i++) {
            if (step[i]) continue;
            int x = i % width, y = i / width, sum[3] = {0}, count = 0;
            for (int v = max_int(0, y - 1); v <= min_int(height - 1, y + 1); v++) {
                for (int u = max_int(0, x - 1); u <= min_int(width - 1, x + 1); u++) {
                    int from = v * width + u;
                    if (!step[from] || step[from] > pass) continue;
                    for (int k = 0; k < 3; k++) sum[k] += out[from * 4 + k];
                    count++;
                }
            }
            if (!count) continue;
            for (int k = 0; k < 3; k++) out[i * 4 + k] = sum[k] / count;
            step[i] = pass + 1;
        }
    }
}

static uint8_t *cut_out(Pool *pool, const Picture *picture, const Settings *settings, Box part, Box box, float zoom,
                        int width, int height)
{
    Rect from = {(part.x - box.x) * zoom, (part.y - box.y) * zoom};
    from.right = from.left + part.width * zoom;
    from.bottom = from.top + part.height * zoom;
    float *pixels = resize(pool, picture->pixels, picture, 4, from, width, height), *inner = 0, *outer = 0;
    if (picture->halo) {
        float unit_size = (float)width / part.width;
        inner = resize(pool, picture->halo, picture, 1, from, width, height);
        outer = NEW(pool, float, width *height);
        memcpy(outer, inner, sizeof(float) * width * height);
        blur(pool, inner, width, height, 1.55f * unit_size);
        blur(pool, outer, width, height, 6.2f * unit_size);
    }
    sharpen(pool, pixels, width, height, (float)width / part.width, settings->sharpness);
    if (picture->glow) add_bloom(pool, picture, from, pixels, width, height, (float)width / part.width, settings->glow);
    uint8_t *out = NEW(pool, uint8_t, width * height * 4);
    for (int i = 0; i < width * height; i++) {
        const float *p = pixels + i * 4;
        float alpha = clamp01(p[3]),
              glow = inner ? fminf(1, (inner[i] * 1.1f + outer[i] * 0.3f) * settings->glow) * (1 - alpha) : 0,
              full = alpha + glow;
        if (full < 0.002f) continue;
        for (int k = 0; k < 3; k++) out[i * 4 + k] = (fmaxf(0, fminf(alpha, p[k])) + glow) / full * 255 + 0.5f;
        out[i * 4 + 3] = full * 255 + 0.5f;
    }
    spread_colour(pool, out, width, height);
    return out;
}

#define PLUS_GREEN 0.981f // the original icons are all a little pinker

static uint8_t *adjust(uint8_t *pixels, int count, const Tuning *tuning)
{
    const float middle = 0.45f, start = 0.8f;
    if (tuning->colour == 1 && tuning->brightness == 1 && tuning->contrast == 1 && tuning->green == 1) return pixels;
    for (int i = 0; i < count; i++) {
        uint8_t *p = pixels + i * 4;
        float grey = fmaxf(1e-4f, (p[0] * 0.299f + p[1] * 0.587f + p[2] * 0.114f) / 255);
        float wanted = middle * powf(grey / middle, tuning->contrast) * tuning->brightness;
        float v[3], before = fmaxf(p[0], fmaxf(p[1], p[2])) / 255;
        for (int k = 0; k < 3; k++) {
            v[k] = p[k] / 255.f * wanted / grey * (k == 1 ? tuning->green : 1);
            v[k] = fmaxf(0, wanted + (v[k] - wanted) * tuning->colour);
        }
        // strong colours ease off so their shading does not go flat
        float top = fmaxf(v[0], fmaxf(v[1], v[2])), low = fminf(v[0], fminf(v[1], v[2])), kept = 1;
        if (top > start) {
            float eased = start + (1 - start) * (1 - expf((start - top) / (1 - start)));
            kept += (fmaxf(eased, fminf(before, top)) / top - 1) * clamp01(((top - low) / top - 0.55f) / 0.3f);
        }
        for (int k = 0; k < 3; k++) p[k] = clamp01(v[k] * kept) * 255 + 0.5f;
    }
    return pixels;
}

// one pixel wide at the games size
static uint8_t *add_outline(Pool *pool, uint8_t *in, int width, int height, const Settings *settings)
{
    const float thickness = settings->outline * width / 32, reach = thickness + 0.5f;
    const int edge = (int)ceilf(thickness), radius = edge + 1;
    const int line_colour[3] = {settings->outline_colour >> 16, settings->outline_colour >> 8 & 255,
                                settings->outline_colour & 255};
    if (!edge) return in;
    uint8_t *out = NEW(pool, uint8_t, width * height * 4);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (x < edge || y < edge || x >= width - edge || y >= height - edge) in[(y * width + x) * 4 + 3] = 0;
        }
    }
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            float line = 0;
            for (int v = max_int(0, y - radius); v <= min_int(height - 1, y + radius); v++) {
                for (int u = max_int(0, x - radius); u <= min_int(width - 1, x + radius); u++) {
                    float distance = sqrtf((u - x) * (u - x) + (v - y) * (v - y));
                    line = fmaxf(line, clamp01(reach + 0.5f - distance) * in[(v * width + u) * 4 + 3] / 255.f);
                }
            }
            int at = (y * width + x) * 4;
            float alpha = in[at + 3] / 255.f, full = alpha + line * (1 - alpha);
            if (full <= 0) continue;
            for (int k = 0; k < 3; k++) out[at + k] = (in[at + k] * alpha + line_colour[k] * line * (1 - alpha)) / full;
            out[at + 3] = full * 255 + 0.5f;
        }
    }
    return out;
}

static void write_chunk(FILE *file, const char *tag, const uint8_t *data, uint32_t size)
{
    uint32_t crc = crc32(0, (const uint8_t *)tag, 4);
    if (size) crc = crc32(crc, data, size);
    uint8_t head[4] = {size >> 24, size >> 16, size >> 8, size}, tail[4] = {crc >> 24, crc >> 16, crc >> 8, crc};
    fwrite(head, 1, 4, file);
    fwrite(tag, 1, 4, file);
    fwrite(data, 1, size, file);
    fwrite(tail, 1, 4, file);
}

static int write_png(Pool *pool, const char *out, const char *kind, const uint8_t *pixels, int width, int height)
{
    enum { SAME_AS_LEFT = 1, SAME_AS_ABOVE = 2 };
    int stride = width * 4;
    uint8_t *rows = NEW(pool, uint8_t, (stride + 1) * height), *to = rows;
    for (int y = 0; y < height; y++) {
        const uint8_t *row = pixels + y * stride;
        *to++ = y ? SAME_AS_ABOVE : SAME_AS_LEFT;
        for (int i = 0; i < stride; i++) *to++ = row[i] - (y ? row[i - stride] : i > 3 ? row[i - 4] : 0);
    }
    uLongf size = compressBound((stride + 1) * height);
    uint8_t *packed = NEW(pool, uint8_t, size);
    compress2(packed, &size, rows, (stride + 1) * height, 4);

    char path[1100];
    snprintf(path, sizeof path, "%s_%s.png", out, kind);
    FILE *file = open_file(path, "wb");
    if (!file) return 0;
    uint8_t header[13] = {0, 0, width >> 8, width, 0, 0, height >> 8, height, 8, 6};
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, file);
    write_chunk(file, "IHDR", header, sizeof header);
    write_chunk(file, "IDAT", packed, size);
    write_chunk(file, "IEND", header, 0);
    return !fclose(file);
}
