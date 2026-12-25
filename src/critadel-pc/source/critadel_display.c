#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

extern void critadel_fps_present_begin(int width, int height);
extern void critadel_fps_present_end(int ok);
extern int critadel_fps_toggle(void);
extern void *cp_shader_wrap_sym(const char *name, void *real_ptr);
extern void cp_shader_report_once(void);

static int g_panel_w = 0, g_panel_h = 0;
static void *g_pad = NULL;
static unsigned char (*g_get_button)(void *, int) = NULL;
static int16_t (*g_get_axis)(void *, int) = NULL;

static void init_pad(void)
{
    if (!g_get_button) g_get_button = dlsym(RTLD_NEXT, "SDL_GameControllerGetButton");
    if (!g_get_axis) g_get_axis = dlsym(RTLD_NEXT, "SDL_GameControllerGetAxis");
    if (!g_pad) {
        void *(*open_fn)(int) = dlsym(RTLD_NEXT, "SDL_GameControllerOpen");
        int (*num_joys)(void) = dlsym(RTLD_NEXT, "SDL_NumJoysticks");
        int (*is_gc)(int) = dlsym(RTLD_NEXT, "SDL_IsGameController");
        if (open_fn && num_joys) {
            int n = num_joys();
            for (int i = 0; i < n; ++i) {
                if (!is_gc || is_gc(i)) {
                    g_pad = open_fn(i);
                    if (g_pad) break;
                }
            }
        }
    }
}

static void leave_clean(void)
{
    fprintf(stderr, "[critadel/exit] requested; status=0\n");
    fflush(NULL);
    _exit(0);
}

static void crash_trace(int sig, siginfo_t *info, void *ctx)
{
    ucontext_t *u = (ucontext_t *)ctx;
    fprintf(stderr, "[critadel/crash] sig=%d fault=%p pc=%#llx lr=%#llx fp=%#llx sp=%#llx\n",
            sig, info ? info->si_addr : NULL,
            (unsigned long long)u->uc_mcontext.pc,
            (unsigned long long)u->uc_mcontext.regs[30],
            (unsigned long long)u->uc_mcontext.regs[29],
            (unsigned long long)u->uc_mcontext.sp);
    fflush(stderr);
    _exit(128 + sig);
}

static void install_crash_handler(void)
{
    static int installed = 0;
    if (installed) return;
    installed = 1;
    struct sigaction a;
    memset(&a, 0, sizeof(a));
    a.sa_flags = SA_SIGINFO;
    a.sa_sigaction = crash_trace;
    sigaction(SIGSEGV, &a, NULL);
    sigaction(SIGABRT, &a, NULL);
}

/* Optional scripted input for automated console testing:
 * CRITADEL_INPUT_SCRIPT="10:a 12:a 15:start 20:right~3.0 22:r1~2.0 25:fps"
 */
typedef struct {
    double start_s;
    double end_s;
    int btn;     /* SDL_GameControllerButton or -1 for axis / -2 for fps toggle */
    int axis;    /* SDL_GameControllerAxis */
    int16_t val; /* axis value */
    int fired_fps;
} ScriptEv;

static ScriptEv g_script[256];
static int g_nscript = 0;
static int g_script_parsed = 0;
static double g_t0 = 0.0;

static double mono_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static double cpu_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void parse_script(void)
{
    if (g_script_parsed) return;
    g_script_parsed = 1;
    g_t0 = mono_now();
    const char *env = getenv("CRITADEL_INPUT_SCRIPT");
    if (!env || !*env) return;
    char *copy = strdup(env);
    if (!copy) return;
    char *tok = strtok(copy, " ");
    while (tok && g_nscript < 256) {
        char *col = strchr(tok, ':');
        if (col) {
            *col = 0;
            double t = atof(tok);
            char *spec = col + 1;
            double dur = 0.18;
            char *til = strchr(spec, '~');
            if (til) { *til = 0; dur = atof(til + 1); }
            ScriptEv ev;
            memset(&ev, 0, sizeof(ev));
            ev.start_s = t;
            ev.end_s = t + dur;
            ev.btn = -1;
            ev.axis = -1;
            if (!strcmp(spec, "a")) ev.btn = 0;
            else if (!strcmp(spec, "b")) ev.btn = 1;
            else if (!strcmp(spec, "x")) ev.btn = 2;
            else if (!strcmp(spec, "y")) ev.btn = 3;
            else if (!strcmp(spec, "select")) ev.btn = 4;
            else if (!strcmp(spec, "start")) ev.btn = 6;
            else if (!strcmp(spec, "l3")) ev.btn = 7;
            else if (!strcmp(spec, "r3")) ev.btn = 8;
            else if (!strcmp(spec, "l1")) ev.btn = 9;
            else if (!strcmp(spec, "r1")) ev.btn = 10;
            else if (!strcmp(spec, "up")) ev.btn = 11;
            else if (!strcmp(spec, "down")) ev.btn = 12;
            else if (!strcmp(spec, "left")) ev.btn = 13;
            else if (!strcmp(spec, "right")) ev.btn = 14;
            else if (!strcmp(spec, "lleft")) { ev.axis = 0; ev.val = -32000; }
            else if (!strcmp(spec, "lright")) { ev.axis = 0; ev.val = 32000; }
            else if (!strcmp(spec, "lup")) { ev.axis = 1; ev.val = -32000; }
            else if (!strcmp(spec, "ldown")) { ev.axis = 1; ev.val = 32000; }
            else if (!strcmp(spec, "rright")) { ev.axis = 2; ev.val = 32000; }
            else if (!strcmp(spec, "rleft")) { ev.axis = 2; ev.val = -32000; }
            else if (!strcmp(spec, "l2")) { ev.axis = 4; ev.val = 32000; }
            else if (!strcmp(spec, "r2")) { ev.axis = 5; ev.val = 32000; }
            else if (!strcmp(spec, "fps")) ev.btn = -2;
            if (ev.btn != -1 || ev.axis != -1) g_script[g_nscript++] = ev;
        }
        tok = strtok(NULL, " ");
    }
    free(copy);
    if (g_nscript > 0)
        fprintf(stderr, "[critadel/input] loaded %d scripted events\n", g_nscript);
}

static int g_sel_prev = 0;
static int g_sel_combo_used = 0;
static double g_sel_pulse_until = 0.0;

static void update_select_chord(void)
{
    if (!g_pad || !g_get_button) return;
    int sel = g_get_button(g_pad, 4) ? 1 : 0;
    int start = g_get_button(g_pad, 6) ? 1 : 0;
    int r3 = g_get_button(g_pad, 8) ? 1 : 0;
    if (sel && (start || r3)) {
        g_sel_combo_used = 1;
    }
    if (!sel && g_sel_prev) {
        /* Clean solo SELECT tap -> pulse button 4 briefly so the Tower Map toggles
         * without firing during SELECT+R3 (FPS HUD) or SELECT+START (exit). */
        if (!g_sel_combo_used) {
            g_sel_pulse_until = mono_now() + 0.055;
        }
        g_sel_combo_used = 0;
    }
    if (!sel) {
        g_sel_combo_used = 0;
    }
    g_sel_prev = sel;
}

unsigned char SDL_GameControllerGetButton(void *gc, int button)
{
    if (!g_get_button) g_get_button = dlsym(RTLD_NEXT, "SDL_GameControllerGetButton");
    unsigned char v = g_get_button ? g_get_button(gc, button) : 0;
    if (g_nscript > 0) {
        double el = mono_now() - g_t0;
        for (int i = 0; i < g_nscript; ++i) {
            if (g_script[i].btn == button && el >= g_script[i].start_s && el <= g_script[i].end_s)
                return 1;
        }
    }
    if (gc && g_get_button) {
        int sel_held = g_get_button(gc, 4) ? 1 : 0;
        if (button == 4) {
            /* Hide raw SELECT while held so combos never open the map; emit clean pulse on release */
            return (mono_now() < g_sel_pulse_until) ? 1 : 0;
        }
        if (sel_held && (button == 6 || button == 8)) {
            /* Swallow START / R3 while SELECT is held (reserved for exit & FPS HUD toggle) */
            g_sel_combo_used = 1;
            return 0;
        }
    }
    return v;
}

int16_t SDL_GameControllerGetAxis(void *gc, int axis)
{
    if (!g_get_axis) g_get_axis = dlsym(RTLD_NEXT, "SDL_GameControllerGetAxis");
    int16_t v = g_get_axis ? g_get_axis(gc, axis) : 0;
    if (g_nscript > 0) {
        double el = mono_now() - g_t0;
        for (int i = 0; i < g_nscript; ++i) {
            if (g_script[i].axis == axis && el >= g_script[i].start_s && el <= g_script[i].end_s)
                return g_script[i].val;
        }
    }
    /* 8-way D-pad movement/aiming is merged in GML gameplay scripts (obj_User_Draw_0 /
     * obj_Home_User_Draw_0) so menus never double-step between D-pad and left stick. */
    return v;
}

int SDL_PollEvent(void *e)
{
    static int (*poll_fn)(void *) = NULL;
    if (!poll_fn) poll_fn = dlsym(RTLD_NEXT, "SDL_PollEvent");
    parse_script();
    init_pad();
    update_select_chord();
    /* SELECT (4) + START (6) exits cleanly anywhere */
    if (g_pad && g_get_button && g_get_button(g_pad, 4) && g_get_button(g_pad, 6))
        leave_clean();

    int r = poll_fn ? poll_fn(e) : 0;
    if (r && e && *(unsigned *)e == 0x100) /* SDL_QUIT */
        leave_clean();
    return r;
}

void *SDL_GL_GetProcAddress(const char *proc)
{
    static void *(*real_gpa)(const char *) = NULL;
    if (!real_gpa) real_gpa = dlsym(RTLD_NEXT, "SDL_GL_GetProcAddress");
    void *p = real_gpa ? real_gpa(proc) : NULL;
    return cp_shader_wrap_sym(proc, p);
}

int SDL_GL_SetAttribute(int attr, int val)
{
    static int (*fn)(int, int) = NULL;
    if (!fn) fn = dlsym(RTLD_NEXT, "SDL_GL_SetAttribute");
    /* Promote GLES 2.0 request to 3.0 for glBlitFramebuffer support on Mali-G31 */
    if (attr == 17 && val == 2) val = 3;
    return fn ? fn(attr, val) : -1;
}

int SDL_GL_SetSwapInterval(int interval)
{
    static int (*fn)(int) = NULL;
    if (!fn) fn = dlsym(RTLD_NEXT, "SDL_GL_SetSwapInterval");
    (void)interval;
    return fn ? fn(0) : 0;
}

void *SDL_CreateWindow(const char *title, int x, int y, int w, int h, unsigned flags)
{
    static void *(*fn)(const char *, int, int, int, int, unsigned) = NULL;
    static void (*get_draw)(void *, int *, int *) = NULL;
    static void (*get_win)(void *, int *, int *) = NULL;
    if (!fn) {
        fn = dlsym(RTLD_NEXT, "SDL_CreateWindow");
        get_draw = dlsym(RTLD_NEXT, "SDL_GL_GetDrawableSize");
        get_win = dlsym(RTLD_NEXT, "SDL_GetWindowSize");
    }
    install_crash_handler();
    parse_script();
    /* Fullscreen desktop follows the active display mode without switching it. */
    void *win = fn ? fn(title, x, y, w, h, flags | 0x1001u) : NULL;
    if (!win && fn) win = fn(title, x, y, w, h, flags);
    int pw = w, ph = h;
    if (win) {
        if (get_draw) get_draw(win, &pw, &ph);
        if ((pw <= 0 || ph <= 0) && get_win) get_win(win, &pw, &ph);
    }
    g_panel_w = pw;
    g_panel_h = ph;
    fprintf(stderr, "[critadel/display] fullscreen=%dx%d adaptive camera; movement=stick+dpad\n", pw, ph);
    return win;
}

void SDL_GetWindowSize(void *win, int *w, int *h)
{
    if (g_panel_w > 0 && g_panel_h > 0) {
        if (w) *w = g_panel_w;
        if (h) *h = g_panel_h;
        return;
    }
    static void (*fn)(void *, int *, int *) = NULL;
    if (!fn) fn = dlsym(RTLD_NEXT, "SDL_GetWindowSize");
    if (fn) fn(win, w, h);
}

static void capture_shot(int w, int h)
{
    static int cap_init = 0, cap_allow = 0;
    if (!cap_init) { cap_init = 1; const char *ce = getenv("CRITADEL_ALLOW_CAPTURE"); cap_allow = (ce && ce[0] == '1'); }
    if (!cap_allow || access("capture.req", F_OK)) return;
    unlink("capture.req");
    void *(*proc)(const char *) = dlsym(RTLD_NEXT, "SDL_GL_GetProcAddress");
    if (!proc) return;
    void (*read_px)(int, int, int, int, unsigned, unsigned, void *) = proc("glReadPixels");
    if (!read_px) return;
    size_t n = (size_t)w * (size_t)h;
    unsigned char *rgba = malloc(n * 4);
    unsigned char *rgb = malloc(n * 3);
    if (!rgba || !rgb) { free(rgba); free(rgb); return; }
    read_px(0, 0, w, h, 0x1908, 0x1401, rgba);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t src = ((size_t)(h - y - 1) * (size_t)w + (size_t)x) * 4;
            size_t dst = ((size_t)y * (size_t)w + (size_t)x) * 3;
            rgb[dst] = rgba[src];
            rgb[dst + 1] = rgba[src + 1];
            rgb[dst + 2] = rgba[src + 2];
        }
    }
    FILE *f = fopen("capture.ppm.part", "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        if (fwrite(rgb, 3, n, f) == n && fclose(f) == 0)
            rename("capture.ppm.part", "capture.ppm");
        else
            fclose(f);
    }
    free(rgba);
    free(rgb);
}

void SDL_GL_SwapWindow(void *win)
{
    static void (*swap_fn)(void *) = NULL;
    static void (*draw_sz)(void *, int *, int *) = NULL;
    static int (*set_swap)(int) = NULL;
    static int swap_init = 0;
    static int combo_held = 0;
    if (!swap_fn) {
        swap_fn = dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        draw_sz = dlsym(RTLD_NEXT, "SDL_GL_GetDrawableSize");
        set_swap = dlsym(RTLD_NEXT, "SDL_GL_SetSwapInterval");
    }
    if (!swap_init && set_swap) {
        swap_init = 1;
        set_swap(0);
    }
    static time_t q_checked = 0;
    time_t q_now = time(NULL);
    if (q_now != q_checked) {
        q_checked = q_now;
        if (!access("quit.req", F_OK)) { unlink("quit.req"); leave_clean(); }
    }
    init_pad();
    update_select_chord();
    /* Toggle FPS HUD with SELECT (4) + R3 (8) so it never conflicts with in-game R3 */
    int down = (g_pad && g_get_button && g_get_button(g_pad, 4) && g_get_button(g_pad, 8));
    if (down) g_sel_combo_used = 1;
    if (down && !combo_held) {
        int vis = critadel_fps_toggle();
        fprintf(stderr, "[critadel/fps] overlay %s\n", vis ? "visible" : "hidden");
    }
    combo_held = down;
    /* Scripted FPS toggle support */
    if (g_nscript > 0) {
        double el = mono_now() - g_t0;
        for (int i = 0; i < g_nscript; ++i) {
            if (g_script[i].btn == -2 && !g_script[i].fired_fps && el >= g_script[i].start_s) {
                g_script[i].fired_fps = 1;
                int vis = critadel_fps_toggle();
                fprintf(stderr, "[critadel/fps] overlay %s (script)\n", vis ? "visible" : "hidden");
            }
        }
    }

    static int prof_init = 0, prof_on = 0, prof_n = 0;
    static double prof_last_end = 0.0, prof_last_cpu = 0.0;
    static double prof_sum_game = 0.0, prof_sum_pres = 0.0, prof_sum_swap = 0.0, prof_sum_cpu = 0.0;
    if (!prof_init) {
        prof_init = 1;
        const char *pe = getenv("CRITADEL_PROFILE");
        prof_on = (pe && *pe == '1');
    }
    double t_begin = prof_on ? mono_now() : 0.0;

    int pw = g_panel_w, ph = g_panel_h;
    if (draw_sz) draw_sz(win, &pw, &ph);
    if (pw > 0 && ph > 0) {
        g_panel_w = pw;
        g_panel_h = ph;
        critadel_fps_present_begin(pw, ph);
        capture_shot(pw, ph);
    }
    double t_mid = prof_on ? mono_now() : 0.0;
    cp_shader_report_once();
    if (swap_fn) swap_fn(win);
    double t_end = prof_on ? mono_now() : 0.0;
    if (prof_on) {
        double c_end = cpu_now();
        if (prof_last_end > 0.0) {
            prof_sum_game += (t_begin - prof_last_end) * 1000.0;
            prof_sum_pres += (t_mid - t_begin) * 1000.0;
            prof_sum_swap += (t_end - t_mid) * 1000.0;
            prof_sum_cpu += (c_end - prof_last_cpu) * 1000.0;
            prof_n++;
            if (prof_n >= 60) {
                fprintf(stderr, "[critadel/prof] avg(ms): cpu=%.2f game=%.2f present=%.2f swap=%.2f total=%.2f\n",
                        prof_sum_cpu / prof_n, prof_sum_game / prof_n, prof_sum_pres / prof_n,
                        prof_sum_swap / prof_n, (prof_sum_game + prof_sum_pres + prof_sum_swap) / prof_n);
                prof_sum_game = prof_sum_pres = prof_sum_swap = prof_sum_cpu = 0.0;
                prof_n = 0;
            }
        }
        prof_last_end = t_end;
        prof_last_cpu = c_end;
    }
    critadel_fps_present_end(1);
}
