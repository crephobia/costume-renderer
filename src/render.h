#pragma once

typedef enum { GAME_SIZE, LARGE, HD } PictureSize;

// strengths are multiplied so 1 is how it normally looks
typedef struct {
    PictureSize size;
    int tuned;
    float front_light, side_light, soft_light, rim_light, bounce_light;
    float shine, glow, shadows, folds;
    float brightness, contrast, colour, sharpness;
    float outline;
    unsigned outline_colour;
} Settings;

// makes <out>_csp.png <out>_bp.png and <out>_stc.png and gives back what went wrong or null
typedef const char *RenderSkin(const char *skin, const char *poses, const char *fighter, const char *out,
                               const Settings *settings);

RenderSkin render_skin_sse2, render_skin_avx2;
void prepare_sse2(void), prepare_avx2(void);
