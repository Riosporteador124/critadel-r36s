#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* GLES 3.0 constants (avoid header coupling) */
#define GL_FALSE 0
#define GL_TRUE  1
#define GL_RENDERER 0x1F01
#define GL_VERSION  0x1F02
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS    0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_PROGRAM_BINARY_RETRIEVABLE_HINT 0x8257
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#define GL_FRAMEBUFFER 0x8D40
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30

#define CP_SH_MAGIC 0x33504350u /* 'PCP3' */
#define CP_SH_VER   1u
#define MAX_SHADERS 1024
#define MAX_PROGS   512
#define MAX_ATTACH  4

typedef struct {
    unsigned id;
    int used;
    int type;
    int deferred;
    int deleted;
    int attached_count;
    char *src;
    size_t len;
    uint64_t hash;
} ShSlot;

typedef struct {
    unsigned id;
    int used;
    unsigned shaders[MAX_ATTACH];
    int n_shaders;
    uint64_t attrib_hash;
    int from_cache;
} ProgSlot;

typedef struct {
    uint32_t magic;
    uint32_t ver;
    uint32_t fmt;
    uint32_t len;
    uint64_t key;
} PbHeader;

static ShSlot g_shaders[MAX_SHADERS];
static ProgSlot g_progs[MAX_PROGS];
static int g_inited;
static int g_cache_on = 1;
static int g_tbdr_on = 1;
static int g_log_on = 0;
static int g_hits, g_misses, g_fails, g_invalidates;
static uint64_t g_drv_hash;
static char g_cache_dir[512];
static unsigned g_cur_draw_fbo;

static void (*r_glShaderSource)(unsigned, int, const char *const *, const int *);
static void (*r_glCompileShader)(unsigned);
static void (*r_glAttachShader)(unsigned, unsigned);
static void (*r_glDetachShader)(unsigned, unsigned);
static void (*r_glDeleteShader)(unsigned);
static unsigned (*r_glCreateShader)(unsigned);
static unsigned (*r_glCreateProgram)(void);
static void (*r_glLinkProgram)(unsigned);
static void (*r_glDeleteProgram)(unsigned);
static void (*r_glBindAttribLocation)(unsigned, unsigned, const char *);
static void (*r_glGetShaderiv)(unsigned, unsigned, int *);
static void (*r_glGetProgramiv)(unsigned, unsigned, int *);
static void (*r_glGetShaderInfoLog)(unsigned, int, int *, char *);
static void (*r_glGetProgramInfoLog)(unsigned, int, int *, char *);
static void (*r_glProgramParameteri)(unsigned, unsigned, int);
static void (*r_glGetProgramBinary)(unsigned, int, int *, unsigned *, void *);
static void (*r_glProgramBinary)(unsigned, unsigned, const void *, int);
static void (*r_glBindFramebuffer)(unsigned, unsigned);
static void (*r_glInvalidateFramebuffer)(unsigned, int, const unsigned *);
static const unsigned char *(*r_glGetString)(unsigned);
static unsigned (*r_glGetError)(void);

static void *cp_raw_resolve(const char *name) {
    static void *gl_drv = NULL;
    static void *(*p_egl_gpa)(const char *) = NULL;
    static int inited = 0;
    if (!inited) {
        inited = 1;
        const char *g = getenv("SDL_VIDEO_GL_DRIVER");
        gl_drv = dlopen((g && *g) ? g : "libGLESv2.so.2", RTLD_LAZY | RTLD_LOCAL);
        const char *e = getenv("SDL_VIDEO_EGL_DRIVER");
        void *ed = dlopen((e && *e) ? e : "libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (ed) *(void **)&p_egl_gpa = dlsym(ed, "eglGetProcAddress");
    }
    void *p = gl_drv ? dlsym(gl_drv, name) : NULL;
    if (!p) p = dlsym(RTLD_NEXT, name);
    if (!p && p_egl_gpa) p = p_egl_gpa(name);
    return p;
}

void *cp_raw_resolve_pub(const char *name) { return cp_raw_resolve(name); }

static uint64_t fnv64_bytes(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = (const unsigned char *)data;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t mix64(uint64_t x) {
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27; x *= 0x94d049bb133111ebULL;
    x ^= x >> 31; return x;
}

static void mkdir_p(const char *path) {
    char buf[512];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(buf)) return;
    memcpy(buf, path, n + 1);
    for (char *p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    mkdir(buf, 0755);
}

static void ensure_init(void) {
    if (g_inited) return;
    g_inited = 1;
    const char *ec = getenv("CRITADEL_SHADER_CACHE");
    if (ec && !strcmp(ec, "0")) g_cache_on = 0;
    const char *et = getenv("CRITADEL_TBDR_DISCARD");
    if (et && !strcmp(et, "0")) g_tbdr_on = 0;
    const char *el = getenv("CRITADEL_SHADER_LOG");
    if (el && !strcmp(el, "1")) g_log_on = 1;

    const char *dir = getenv("CRITADEL_SHADER_CACHE_DIR");
    if (dir && dir[0]) {
        snprintf(g_cache_dir, sizeof(g_cache_dir), "%s", dir);
    } else {
        const char *home = getenv("HOME");
        if (home && home[0])
            snprintf(g_cache_dir, sizeof(g_cache_dir), "%s/shader_cache", home);
        else
            snprintf(g_cache_dir, sizeof(g_cache_dir), "userdata/shader_cache");
    }
    if (g_cache_on) mkdir_p(g_cache_dir);

#define RES(fn, sym) if (!fn) *(void **)&fn = cp_raw_resolve(sym)
    RES(r_glShaderSource, "glShaderSource");
    RES(r_glCompileShader, "glCompileShader");
    RES(r_glAttachShader, "glAttachShader");
    RES(r_glDetachShader, "glDetachShader");
    RES(r_glDeleteShader, "glDeleteShader");
    RES(r_glCreateShader, "glCreateShader");
    RES(r_glCreateProgram, "glCreateProgram");
    RES(r_glLinkProgram, "glLinkProgram");
    RES(r_glDeleteProgram, "glDeleteProgram");
    RES(r_glBindAttribLocation, "glBindAttribLocation");
    RES(r_glGetShaderiv, "glGetShaderiv");
    RES(r_glGetProgramiv, "glGetProgramiv");
    RES(r_glGetShaderInfoLog, "glGetShaderInfoLog");
    RES(r_glGetProgramInfoLog, "glGetProgramInfoLog");
    RES(r_glProgramParameteri, "glProgramParameteri");
    RES(r_glGetProgramBinary, "glGetProgramBinary");
    if (!r_glGetProgramBinary) RES(r_glGetProgramBinary, "glGetProgramBinaryOES");
    RES(r_glProgramBinary, "glProgramBinary");
    if (!r_glProgramBinary) RES(r_glProgramBinary, "glProgramBinaryOES");
    RES(r_glBindFramebuffer, "glBindFramebuffer");
    RES(r_glInvalidateFramebuffer, "glInvalidateFramebuffer");
    RES(r_glGetString, "glGetString");
    RES(r_glGetError, "glGetError");
#undef RES
}

static uint64_t get_drv_hash(void) {
    if (g_drv_hash) return g_drv_hash;
    uint64_t h = 14695981039346656037ULL;
    if (r_glGetString) {
        const char *rn = (const char *)r_glGetString(GL_RENDERER);
        const char *vr = (const char *)r_glGetString(GL_VERSION);
        if (rn) h = fnv64_bytes(h, rn, strlen(rn));
        h = fnv64_bytes(h, "|", 1);
        if (vr) h = fnv64_bytes(h, vr, strlen(vr));
    }
    if (!h) h = 1;
    g_drv_hash = h;
    return h;
}

static ShSlot *find_sh(unsigned id, int create) {
    if (!id) return NULL;
    ShSlot *empty = NULL;
    for (int i = 0; i < MAX_SHADERS; ++i) {
        if (g_shaders[i].used && g_shaders[i].id == id) return &g_shaders[i];
        if (!empty && !g_shaders[i].used) empty = &g_shaders[i];
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->id = id;
        empty->used = 1;
        return empty;
    }
    return NULL;
}

static void maybe_free_sh(ShSlot *s) {
    if (!s || !s->used) return;
    if (s->deleted && s->attached_count <= 0) {
        free(s->src);
        memset(s, 0, sizeof(*s));
    }
}

static ProgSlot *find_prog(unsigned id, int create) {
    if (!id) return NULL;
    ProgSlot *empty = NULL;
    for (int i = 0; i < MAX_PROGS; ++i) {
        if (g_progs[i].used && g_progs[i].id == id) return &g_progs[i];
        if (!empty && !g_progs[i].used) empty = &g_progs[i];
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->id = id;
        empty->used = 1;
        empty->attrib_hash = 14695981039346656037ULL;
        return empty;
    }
    return NULL;
}

static void flush_shader(ShSlot *s) {
    if (!s || !s->deferred) return;
    s->deferred = 0;
    if (r_glShaderSource && s->src) {
        const char *ptr = s->src;
        int l = (int)s->len;
        r_glShaderSource(s->id, 1, &ptr, &l);
    }
    if (r_glCompileShader) r_glCompileShader(s->id);
}

static unsigned wrap_glCreateShader(unsigned type) {
    ensure_init();
    if (!r_glCreateShader) return 0;
    unsigned id = r_glCreateShader(type);
    if (id && g_cache_on) {
        ShSlot *s = find_sh(id, 1);
        if (s) s->type = (int)type;
    }
    return id;
}

static void wrap_glShaderSource(unsigned shader, int count, const char *const *strings, const int *lengths) {
    ensure_init();
    if (!r_glShaderSource) return;
    if (!g_cache_on || count <= 0 || !strings) {
        r_glShaderSource(shader, count, strings, lengths);
        return;
    }
    size_t total = 0;
    for (int i = 0; i < count; ++i) {
        if (!strings[i]) continue;
        size_t l = (lengths && lengths[i] >= 0) ? (size_t)lengths[i] : strlen(strings[i]);
        total += l;
    }
    ShSlot *s = find_sh(shader, 1);
    if (!s || total == 0 || total > 1024u * 1024u) {
        r_glShaderSource(shader, count, strings, lengths);
        return;
    }
    char *buf = (char *)malloc(total + 1);
    if (!buf) {
        r_glShaderSource(shader, count, strings, lengths);
        return;
    }
    size_t pos = 0;
    for (int i = 0; i < count; ++i) {
        if (!strings[i]) continue;
        size_t l = (lengths && lengths[i] >= 0) ? (size_t)lengths[i] : strlen(strings[i]);
        memcpy(buf + pos, strings[i], l);
        pos += l;
    }
    buf[total] = '\0';
    free(s->src);
    s->src = buf;
    s->len = total;
    s->hash = fnv64_bytes(14695981039346656037ULL, buf, total);
    s->deferred = 0;
    /* Defer driver upload until real compile is actually needed (cache miss). */
}

static void wrap_glCompileShader(unsigned shader) {
    ensure_init();
    if (!r_glCompileShader) return;
    if (g_cache_on && r_glProgramBinary && r_glGetProgramBinary) {
        ShSlot *s = find_sh(shader, 0);
        if (s && s->src) {
            s->deferred = 1;
            return;
        }
    }
    r_glCompileShader(shader);
}

static unsigned wrap_glCreateProgram(void) {
    ensure_init();
    if (!r_glCreateProgram) return 0;
    unsigned id = r_glCreateProgram();
    if (id && g_cache_on) find_prog(id, 1);
    return id;
}

static void wrap_glAttachShader(unsigned prog, unsigned shader) {
    ensure_init();
    if (g_cache_on) {
        ProgSlot *p = find_prog(prog, 1);
        ShSlot *s = find_sh(shader, 0);
        if (p && p->n_shaders < MAX_ATTACH) {
            int dup = 0;
            for (int i = 0; i < p->n_shaders; ++i)
                if (p->shaders[i] == shader) { dup = 1; break; }
            if (!dup) {
                p->shaders[p->n_shaders++] = shader;
                if (s) s->attached_count++;
            }
        }
    }
    if (r_glAttachShader) r_glAttachShader(prog, shader);
}

static void wrap_glDetachShader(unsigned prog, unsigned shader) {
    ensure_init();
    if (g_cache_on) {
        ProgSlot *p = find_prog(prog, 0);
        if (p) {
            for (int i = 0; i < p->n_shaders; ++i) {
                if (p->shaders[i] == shader) {
                    p->shaders[i] = p->shaders[--p->n_shaders];
                    ShSlot *s = find_sh(shader, 0);
                    if (s) { s->attached_count--; maybe_free_sh(s); }
                    break;
                }
            }
        }
    }
    if (r_glDetachShader) r_glDetachShader(prog, shader);
}

static void wrap_glDeleteShader(unsigned shader) {
    ensure_init();
    if (g_cache_on) {
        ShSlot *s = find_sh(shader, 0);
        if (s) { s->deleted = 1; maybe_free_sh(s); }
    }
    if (r_glDeleteShader) r_glDeleteShader(shader);
}

static void wrap_glDeleteProgram(unsigned prog) {
    ensure_init();
    if (g_cache_on) {
        ProgSlot *p = find_prog(prog, 0);
        if (p) {
            for (int i = 0; i < p->n_shaders; ++i) {
                ShSlot *s = find_sh(p->shaders[i], 0);
                if (s) { s->attached_count--; maybe_free_sh(s); }
            }
            memset(p, 0, sizeof(*p));
        }
    }
    if (r_glDeleteProgram) r_glDeleteProgram(prog);
}

static void wrap_glBindAttribLocation(unsigned prog, unsigned index, const char *name) {
    ensure_init();
    if (g_cache_on && name) {
        ProgSlot *p = find_prog(prog, 1);
        if (p) {
            p->attrib_hash = fnv64_bytes(p->attrib_hash, &index, sizeof(index));
            p->attrib_hash = fnv64_bytes(p->attrib_hash, name, strlen(name) + 1);
        }
    }
    if (r_glBindAttribLocation) r_glBindAttribLocation(prog, index, name);
}

static int try_load_binary(unsigned prog, uint64_t key) {
    char path[600];
    snprintf(path, sizeof(path), "%s/cp3_%016llx.pb", g_cache_dir, (unsigned long long)key);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    PbHeader hdr;
    if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        hdr.magic != CP_SH_MAGIC || hdr.ver != CP_SH_VER || hdr.key != key ||
        hdr.len == 0 || hdr.len > 4u * 1024u * 1024u) {
        fclose(f);
        unlink(path);
        return 0;
    }
    void *blob = malloc(hdr.len);
    if (!blob) { fclose(f); return 0; }
    size_t got = fread(blob, 1, hdr.len, f);
    fclose(f);
    if (got != hdr.len) {
        free(blob);
        unlink(path);
        return 0;
    }
    if (r_glGetError) while (r_glGetError() != 0) {}
    r_glProgramBinary(prog, hdr.fmt, blob, (int)hdr.len);
    free(blob);
    int linked = 0;
    if (r_glGetProgramiv) r_glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    unsigned err = r_glGetError ? r_glGetError() : 0;
    if (linked == GL_TRUE && err == 0) return 1;
    unlink(path);
    g_fails++;
    return 0;
}

static void save_binary(unsigned prog, uint64_t key) {
    if (!r_glGetProgramBinary || !r_glGetProgramiv) return;
    int blen = 0;
    r_glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &blen);
    if (blen <= 0 || blen > 4 * 1024 * 1024) return;
    void *blob = malloc((size_t)blen);
    if (!blob) return;
    int actual = 0;
    unsigned fmt = 0;
    r_glGetProgramBinary(prog, blen, &actual, &fmt, blob);
    if (actual <= 0 || actual > blen) { free(blob); return; }
    char tmp[640], dst[600];
    snprintf(dst, sizeof(dst), "%s/cp3_%016llx.pb", g_cache_dir, (unsigned long long)key);
    snprintf(tmp, sizeof(tmp), "%s/.tmp_%d_%016llx.pb", g_cache_dir, (int)getpid(), (unsigned long long)key);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        PbHeader hdr;
        hdr.magic = CP_SH_MAGIC;
        hdr.ver = CP_SH_VER;
        hdr.fmt = fmt;
        hdr.len = (uint32_t)actual;
        hdr.key = key;
        int ok = (fwrite(&hdr, 1, sizeof(hdr), f) == sizeof(hdr) &&
                  fwrite(blob, 1, (size_t)actual, f) == (size_t)actual);
        if (fclose(f) == 0 && ok) rename(tmp, dst);
        else unlink(tmp);
    }
    free(blob);
}

static void wrap_glLinkProgram(unsigned prog) {
    ensure_init();
    if (!r_glLinkProgram) return;
    ProgSlot *p = g_cache_on ? find_prog(prog, 0) : NULL;
    if (p && r_glProgramBinary && r_glGetProgramBinary && p->n_shaders >= 2) {
        uint64_t h_vs = 0, h_fs = 0, h_other = 0;
        int have_all_src = 1;
        for (int i = 0; i < p->n_shaders; ++i) {
            ShSlot *s = find_sh(p->shaders[i], 0);
            if (!s || !s->src) { have_all_src = 0; break; }
            if (s->type == GL_VERTEX_SHADER) h_vs ^= mix64(s->hash);
            else if (s->type == GL_FRAGMENT_SHADER) h_fs ^= mix64(s->hash ^ 0x9e3779b97f4a7c15ULL);
            else h_other ^= mix64(s->hash ^ (uint64_t)s->type);
        }
        if (have_all_src && h_vs && h_fs) {
            uint64_t key = mix64(h_vs ^ mix64(h_fs) ^ h_other ^ mix64(p->attrib_hash) ^ get_drv_hash());
            if (try_load_binary(prog, key)) {
                p->from_cache = 1;
                g_hits++;
                return;
            }
            for (int i = 0; i < p->n_shaders; ++i)
                flush_shader(find_sh(p->shaders[i], 0));
            if (r_glProgramParameteri)
                r_glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
            r_glLinkProgram(prog);
            int linked = 0;
            if (r_glGetProgramiv) r_glGetProgramiv(prog, GL_LINK_STATUS, &linked);
            if (linked == GL_TRUE) save_binary(prog, key);
            p->from_cache = 0;
            g_misses++;
            return;
        }
    }
    if (p) {
        for (int i = 0; i < p->n_shaders; ++i)
            flush_shader(find_sh(p->shaders[i], 0));
    }
    r_glLinkProgram(prog);
}

static void wrap_glGetShaderiv(unsigned shader, unsigned pname, int *params) {
    ensure_init();
    if (!params) return;
    if (g_cache_on) {
        ShSlot *s = find_sh(shader, 0);
        if (s && s->deferred) {
            if (pname == GL_COMPILE_STATUS) { *params = GL_TRUE; return; }
            if (pname == GL_INFO_LOG_LENGTH) { *params = 0; return; }
        }
    }
    if (r_glGetShaderiv) r_glGetShaderiv(shader, pname, params);
}

static void wrap_glGetShaderInfoLog(unsigned shader, int maxLen, int *length, char *infoLog) {
    ensure_init();
    if (g_cache_on) {
        ShSlot *s = find_sh(shader, 0);
        if (s && s->deferred) {
            if (length) *length = 0;
            if (infoLog && maxLen > 0) infoLog[0] = '\0';
            return;
        }
    }
    if (r_glGetShaderInfoLog) r_glGetShaderInfoLog(shader, maxLen, length, infoLog);
}

static void wrap_glBindFramebuffer(unsigned target, unsigned fbo) {
    ensure_init();
    if (g_tbdr_on && (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)) {
        if (g_cur_draw_fbo != 0 && g_cur_draw_fbo != fbo && r_glInvalidateFramebuffer) {
            static const unsigned ds[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
            r_glInvalidateFramebuffer(target, 2, ds);
            g_invalidates++;
        }
        g_cur_draw_fbo = fbo;
    }
    if (r_glBindFramebuffer) r_glBindFramebuffer(target, fbo);
}

void cp_shader_report_once(void) {
    static int reported;
    if (reported) return;
    reported = 1;
    if (g_log_on || g_hits || g_misses) {
        fprintf(stderr, "[critadel/shader_cache] enabled=%d hits=%d misses=%d fails=%d tbdr=%d inv=%d\n",
                g_cache_on, g_hits, g_misses, g_fails, g_tbdr_on, g_invalidates);
        fflush(stderr);
    }
}

void *cp_shader_wrap_sym(const char *name, void *real_ptr) {
    if (!name || !real_ptr) return real_ptr;
    if (name[0] != 'g' || name[1] != 'l') return real_ptr;
#define HOOK(sym, field, fn) \
    if (!strcmp(name, sym)) { if (!field && real_ptr != (void *)fn) *(void **)&field = real_ptr; return (void *)fn; }
    HOOK("glCreateShader", r_glCreateShader, wrap_glCreateShader)
    HOOK("glShaderSource", r_glShaderSource, wrap_glShaderSource)
    HOOK("glCompileShader", r_glCompileShader, wrap_glCompileShader)
    HOOK("glCreateProgram", r_glCreateProgram, wrap_glCreateProgram)
    HOOK("glAttachShader", r_glAttachShader, wrap_glAttachShader)
    HOOK("glDetachShader", r_glDetachShader, wrap_glDetachShader)
    HOOK("glDeleteShader", r_glDeleteShader, wrap_glDeleteShader)
    HOOK("glLinkProgram", r_glLinkProgram, wrap_glLinkProgram)
    HOOK("glDeleteProgram", r_glDeleteProgram, wrap_glDeleteProgram)
    HOOK("glBindAttribLocation", r_glBindAttribLocation, wrap_glBindAttribLocation)
    HOOK("glGetShaderiv", r_glGetShaderiv, wrap_glGetShaderiv)
    HOOK("glGetShaderInfoLog", r_glGetShaderInfoLog, wrap_glGetShaderInfoLog)
    HOOK("glBindFramebuffer", r_glBindFramebuffer, wrap_glBindFramebuffer)
#undef HOOK
    return real_ptr;
}

/* Also export direct symbols in case of direct PLT calls */
unsigned glCreateShader(unsigned t) { return wrap_glCreateShader(t); }
void glShaderSource(unsigned s, int c, const char *const *st, const int *l) { wrap_glShaderSource(s, c, st, l); }
void glCompileShader(unsigned s) { wrap_glCompileShader(s); }
unsigned glCreateProgram(void) { return wrap_glCreateProgram(); }
void glAttachShader(unsigned p, unsigned s) { wrap_glAttachShader(p, s); }
void glDetachShader(unsigned p, unsigned s) { wrap_glDetachShader(p, s); }
void glDeleteShader(unsigned s) { wrap_glDeleteShader(s); }
void glLinkProgram(unsigned p) { wrap_glLinkProgram(p); }
void glDeleteProgram(unsigned p) { wrap_glDeleteProgram(p); }
void glBindAttribLocation(unsigned p, unsigned i, const char *n) { wrap_glBindAttribLocation(p, i, n); }
void glGetShaderiv(unsigned s, unsigned pn, int *pa) { wrap_glGetShaderiv(s, pn, pa); }
void glGetShaderInfoLog(unsigned s, int m, int *l, char *b) { wrap_glGetShaderInfoLog(s, m, l, b); }
void glBindFramebuffer(unsigned t, unsigned f) { wrap_glBindFramebuffer(t, f); }
