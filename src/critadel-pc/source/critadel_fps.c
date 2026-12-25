#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Shader-free GLES FPS badge (glScissor + glClear only).
 * Starts HIDDEN on every launch regardless of prior session.
 * Saves/restores FBO, scissor box, scissor enable, clear color, and color writemask (int[4]). */

static int g_visible = 0;
static int g_api_ready = 0;
static int g_fps_valid = 0;
static double g_win_start = 0.0;
static double g_shown_fps = 0.0;
static unsigned g_win_frames = 0;
static unsigned g_draw_target = 0x8D40;

static void (*fn_get_i)(unsigned, int *);
static void (*fn_get_f)(unsigned, float *);
static unsigned char (*fn_is_en)(unsigned);
static const unsigned char *(*fn_get_str)(unsigned);
static void (*fn_en)(unsigned), (*fn_dis)(unsigned), (*fn_clear)(unsigned);
static void (*fn_scissor)(int, int, int, int);
static void (*fn_ccolor)(float, float, float, float);
static void (*fn_cmask)(unsigned char, unsigned char, unsigned char, unsigned char);
static void (*fn_bind_fbo)(unsigned, unsigned);

static double mono_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int critadel_fps_toggle(void)
{
    g_visible = !g_visible;
    return g_visible;
}

static int load_gl(void)
{
    if (g_api_ready) return g_api_ready > 0;
    const char *p = getenv("SDL_VIDEO_GL_DRIVER");
    void *drv = dlopen(p ? p : "libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!drv) drv = RTLD_DEFAULT;
#define LOAD(f, n) do { f = dlsym(drv, n); if (!f) f = dlsym(RTLD_DEFAULT, n); if (!f) return 0; } while (0)
    LOAD(fn_get_i, "glGetIntegerv");
    LOAD(fn_get_f, "glGetFloatv");
    LOAD(fn_is_en, "glIsEnabled");
    LOAD(fn_get_str, "glGetString");
    LOAD(fn_en, "glEnable");
    LOAD(fn_dis, "glDisable");
    LOAD(fn_clear, "glClear");
    LOAD(fn_scissor, "glScissor");
    LOAD(fn_ccolor, "glClearColor");
    LOAD(fn_cmask, "glColorMask");
    LOAD(fn_bind_fbo, "glBindFramebuffer");
#undef LOAD
    const char *ver = (const char *)fn_get_str(0x1F02);
    if (ver && strstr(ver, "OpenGL ES 3")) g_draw_target = 0x8CA9;
    g_api_ready = 1;
    return 1;
}

static const unsigned char k_digits[10][7] = {
    {14,17,19,21,25,17,14}, { 4,12, 4, 4, 4, 4,14}, {14,17, 1, 2, 4, 8,31},
    {30, 1, 1,14, 1, 1,30}, { 2, 6,10,18,31, 2, 2}, {31,16,16,30, 1, 1,30},
    {14,16,16,30,17,17,14}, {31, 1, 2, 4, 8, 8, 8}, {14,17,17,14,17,17,14},
    {14,17,17,15, 1, 1,14}
};
static const unsigned char k_F[7] = {31,16,16,30,16,16,16};
static const unsigned char k_P[7] = {30,17,17,30,16,16,16};
static const unsigned char k_S[7] = {15,16,16,14, 1, 1,30};
static const unsigned char k_dot[7] = {0,0,0,0,0,6,6};
static const unsigned char k_slash[7] = {1,2,2,4,8,8,16};
static const unsigned char k_empty[7] = {0,0,0,0,0,0,0};

static const unsigned char *glyph_for(char c)
{
    if (c >= '0' && c <= '9') return k_digits[c - '0'];
    if (c == 'F') return k_F;
    if (c == 'P') return k_P;
    if (c == 'S') return k_S;
    if (c == '.') return k_dot;
    if (c == '/') return k_slash;
    return k_empty;
}

void critadel_fps_present_begin(int width, int height)
{
    if (!g_visible || width < 120 || height < 40) return;
    if (!load_gl()) return;

    int old_fbo = 0, old_scissor[4] = {0}, old_mask[4] = {1, 1, 1, 1};
    float old_color[4] = {0};
    unsigned char had_scissor = fn_is_en(0x0C11);
    fn_get_i(0x8CA6, &old_fbo);
    fn_get_i(0x0C10, old_scissor);
    fn_get_f(0x0C22, old_color);
    fn_get_i(0x0C23, old_mask);

    fn_bind_fbo(g_draw_target, 0);
    fn_en(0x0C11);
    fn_cmask(1, 1, 1, 1);

    char text[24];
    if (g_fps_valid) snprintf(text, sizeof(text), "FPS %.1f/60", g_shown_fps);
    else snprintf(text, sizeof(text), "FPS .../60");
    size_t count = strlen(text);
    if (count > 16) count = 16;

    int scale = width >= 700 ? 2 : 2;
    int box_w = (int)count * 6 * scale + 10;
    int box_h = 7 * scale + 8;
    int x = width - box_w - 8;
    int y = height - box_h - 8; /* OpenGL bottom-left origin -> top-right corner */

    fn_ccolor(0.02f, 0.02f, 0.03f, 1.0f);
    fn_scissor(x, y, box_w, box_h);
    fn_clear(0x4000);

    fn_ccolor(0.45f, 1.0f, 0.50f, 1.0f);
    for (size_t c = 0; c < count; ++c) {
        const unsigned char *g = glyph_for(text[c]);
        for (int row = 0; row < 7; ++row) {
            int col = 0;
            while (col < 5) {
                if (!(g[row] & (1 << (4 - col)))) { ++col; continue; }
                int first = col;
                while (col < 5 && (g[row] & (1 << (4 - col)))) ++col;
                fn_scissor(x + 5 + (int)c * 6 * scale + first * scale,
                           y + 4 + (6 - row) * scale,
                           (col - first) * scale, scale);
                fn_clear(0x4000);
            }
        }
    }

    fn_ccolor(old_color[0], old_color[1], old_color[2], old_color[3]);
    fn_cmask((unsigned char)old_mask[0], (unsigned char)old_mask[1],
             (unsigned char)old_mask[2], (unsigned char)old_mask[3]);
    fn_scissor(old_scissor[0], old_scissor[1], old_scissor[2], old_scissor[3]);
    if (!had_scissor) fn_dis(0x0C11);
    fn_bind_fbo(g_draw_target, (unsigned)old_fbo);
}

void critadel_fps_present_end(int ok)
{
    if (!ok) return;
    double now = mono_now();
    if (!g_win_start) g_win_start = now;
    ++g_win_frames;
    double dt = now - g_win_start;
    if (dt >= 1.0) {
        g_shown_fps = g_win_frames / dt;
        g_win_start = now;
        g_win_frames = 0;
        g_fps_valid = 1;
        static int fl_init = 0, fl_on = 0;
        if (!fl_init) { fl_init = 1; const char *fe = getenv("CRITADEL_FPS_LOG"); fl_on = (fe && fe[0] == '1'); }
        if (fl_on) fprintf(stderr, "[critadel/fps] measured=%.2f cap=60 interval=%.3f\n", g_shown_fps, dt);
    }
}
