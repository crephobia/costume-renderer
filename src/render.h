#pragma once

typedef enum { GAME_SIZE, LARGE, HD } PictureSize;

// strengths are multiplied so 1 is how it normally looks
typedef struct {
    PictureSize size;
    int tuned, only_csp;
    float front_light, side_light, soft_light, rim_light, bounce_light;
    float front_turn, front_rise; // in degrees
    float shine, shine_size, reflections, rim_width, glow;
    float shadows, shadow_softness, folds, underside;
    float brightness, contrast, colour, sharpness;
    float outline;
    unsigned outline_colour, front_colour, side_colour, soft_colour, rim_colour;
} Settings;

// makes <out>_csp.png and unless it is the only one <out>_bp.png and <out>_stc.png and gives back what went wrong or null
typedef const char *RenderSkin(const char *skin, const char *poses, const char *fighter, const char *out,
                               const Settings *settings);

RenderSkin render_skin_sse2, render_skin_avx2;
void prepare_sse2(void), prepare_avx2(void);
