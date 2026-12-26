#pragma once

typedef enum { GAME_SIZE, LARGE, HD } PictureSize;

// makes <out>_csp.png <out>_bp.png and <out>_stc.png and gives back what went wrong or null
typedef const char *RenderSkin(const char *skin, const char *poses, const char *fighter, const char *out,
                               PictureSize size, int tuned, int rim_light);

RenderSkin render_skin_sse2, render_skin_avx2;
void prepare_sse2(void), prepare_avx2(void);
