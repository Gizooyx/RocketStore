/* RocketStore for PS4 - drawing straight into the window's pixel buffer (SDL's software renderer was too slow),
 * FreeType text, PNG icons. GPL-3.0-or-later. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "third_party/stb_image.h"
#include <proto-include.h>
#include <orbis/Sysmodule.h>

static SDL_Window* win;
static SDL_Surface* screen;
static uint32_t* fb;   /* the window surface's pixels */
static int fpitch;     /* in pixels */
static int rs, gs, bs; /* channel shifts of the surface format */
static FT_Library ft;
#define F_PIXEL F_COUNT
static FT_Face faces[F_COUNT + 1];
static const char* FONT_FILES[F_COUNT + 1] = {"Inter-Regular.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf", "SpaceGrotesk-Bold.ttf", "JetBrainsMono-Regular.ttf", "PixelifySans.ttf"};
static bool retro;
void gfx_set_retro(bool on) { retro = on; }
static inline int fmap(int f) { return retro ? F_PIXEL : f; }

bool gfx_init(void) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK) != 0) { plat_log("SDL_Init: %s", SDL_GetError()); return false; }
    win = SDL_CreateWindow("RocketStore", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!win) { plat_log("window: %s", SDL_GetError()); return false; }
    screen = SDL_GetWindowSurface(win);
    if (!screen || screen->format->BytesPerPixel != 4) { plat_log("window surface: %s", SDL_GetError()); return false; }
    rs = screen->format->Rshift; gs = screen->format->Gshift; bs = screen->format->Bshift;
    plat_log("surface %dx%d %s, shifts r%d g%d b%d", screen->w, screen->h, SDL_GetPixelFormatName(screen->format->format), rs, gs, bs);
    if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_FREETYPE_OL) < 0) plat_log("freetype module failed");
    if (FT_Init_FreeType(&ft)) { plat_log("FT_Init_FreeType failed"); return false; }
    for (int i = 0; i <= F_COUNT; i++) {
        char p[128];
        uint8_t* data;
        snprintf(p, sizeof p, "/app0/assets/fonts/%s", FONT_FILES[i]);
        size_t n = plat_read_file(p, &data); /* kept in memory: /app0 is gone after the jailbreak */
        if (!n || FT_New_Memory_Face(ft, data, (FT_Long)n, 0, &faces[i])) { plat_log("font %s failed", p); return false; }
    }
    return true;
}

static inline uint32_t pack(int r, int g, int b) { return 0xFF000000u | ((uint32_t)r << rs) | ((uint32_t)g << gs) | ((uint32_t)b << bs); }

static inline uint32_t blend(uint32_t d, int r, int g, int b, int a) {
    int dr = (d >> rs) & 255, dg = (d >> gs) & 255, db = (d >> bs) & 255;
    return pack(dr + (((r - dr) * a + 128) >> 8), dg + (((g - dg) * a + 128) >> 8), db + (((b - db) * a + 128) >> 8));
}

void gfx_begin(Col bg) {
    if (SDL_MUSTLOCK(screen)) SDL_LockSurface(screen);
    fb = (uint32_t*)screen->pixels;
    fpitch = screen->pitch / 4;
    uint32_t c = pack(bg.r, bg.g, bg.b);
    for (int y = 0; y < SCREEN_H; y++) {
        uint32_t* row = fb + (size_t)y * fpitch;
        for (int x = 0; x < SCREEN_W; x++) row[x] = c;
    }
}
void gfx_end(void) {
    if (SDL_MUSTLOCK(screen)) SDL_UnlockSurface(screen);
    SDL_UpdateWindowSurface(win);
}

/* one horizontal run of pixels, clipped */
static inline void span(int x0, int x1, int y, Col c) {
    if (y < 0 || y >= SCREEN_H || c.a == 0) return;
    if (x0 < 0) x0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (x1 <= x0) return;
    uint32_t* row = fb + (size_t)y * fpitch;
    if (c.a == 255) { uint32_t v = pack(c.r, c.g, c.b); for (int x = x0; x < x1; x++) row[x] = v; }
    else for (int x = x0; x < x1; x++) row[x] = blend(row[x], c.r, c.g, c.b, c.a);
}

void gfx_rect(int x, int y, int w, int h, Col c) {
    if (w <= 0 || h <= 0) return;
    int y0 = y < 0 ? 0 : y, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int yy = y0; yy < y1; yy++) span(x, x + w, yy, c);
}

/* Scanline rounded rectangle with an anti-aliased edge pixel per row */
void gfx_round(int x, int y, int w, int h, int r, Col c) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    gfx_rect(x, y + r, w, h - 2 * r, c);
    for (int i = 0; i < r; i++) {
        double dy = r - i - 0.5;
        double dx = sqrt((double)r * r - dy * dy);
        int inset = (int)floor(r - dx);
        double frac = (r - dx) - inset;
        int len = w - 2 * inset;
        Col e = c;
        e.a = (uint8_t)(c.a * (1.0 - frac));
        for (int k = 0; k < 2; k++) {
            int yy = k ? y + h - 1 - i : y + i;
            gfx_rect(x + inset + 1, yy, len - 2, 1, c);
            gfx_rect(x + inset, yy, 1, 1, e);
            gfx_rect(x + w - inset - 1, yy, 1, 1, e);
        }
    }
}

void gfx_round_outline(int x, int y, int w, int h, int r, int t, Col c) {
    gfx_rect(x + r, y, w - 2 * r, t, c);
    gfx_rect(x + r, y + h - t, w - 2 * r, t, c);
    gfx_rect(x, y + r, t, h - 2 * r, c);
    gfx_rect(x + w - t, y + r, t, h - 2 * r, c);
    for (int i = 0; i < r; i++) { /* corner arcs, a ring between r and r - t */
        double dy = r - i - 0.5;
        double xo = sqrt(fmax(0, (double)r * r - dy * dy));
        double ri = r - t;
        double xi = dy < ri ? sqrt(ri * ri - dy * dy) : 0;
        int a = (int)(r - xo), b = (int)ceil(r - xi);
        if (b <= a) b = a + 1;
        for (int k = 0; k < 2; k++) {
            int yy = k ? y + h - 1 - i : y + i;
            gfx_rect(x + a, yy, b - a, 1, c);
            gfx_rect(x + w - b, yy, b - a, 1, c);
        }
    }
}

void gfx_circle(int cx, int cy, int r, Col c) { gfx_round(cx - r, cy - r, 2 * r, 2 * r, r, c); }

/* Even-odd scanline polygon fill (for stars, checks, the logo) */
static void poly(const float* xy, int n, Col c) {
    float miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < n; i++) { miny = fminf(miny, xy[2 * i + 1]); maxy = fmaxf(maxy, xy[2 * i + 1]); }
    for (int y = (int)floorf(miny); y <= (int)ceilf(maxy); y++) {
        float sy = y + 0.5f, xs[32];
        int k = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            float y0 = xy[2 * j + 1], y1 = xy[2 * i + 1];
            if ((y0 <= sy && y1 > sy) || (y1 <= sy && y0 > sy)) {
                float t = (sy - y0) / (y1 - y0);
                if (k < 32) xs[k++] = xy[2 * j] + t * (xy[2 * i] - xy[2 * j]);
            }
        }
        for (int a = 1; a < k; a++) for (int b = a; b > 0 && xs[b - 1] > xs[b]; b--) { float tmp = xs[b]; xs[b] = xs[b - 1]; xs[b - 1] = tmp; }
        for (int a = 0; a + 1 < k; a += 2) span((int)lroundf(xs[a]), (int)lroundf(xs[a + 1]), y, c);
    }
}

void gfx_star(int x, int y, int s, Col c) {
    float p[20];
    for (int i = 0; i < 10; i++) {
        float a = (float)M_PI * (-0.5f + i * 0.2f), r = (i & 1) ? s * 0.21f : s * 0.5f;
        p[2 * i] = x + s * 0.5f + r * cosf(a);
        p[2 * i + 1] = y + s * 0.53f + r * sinf(a);
    }
    poly(p, 10, c);
}

void gfx_check(int x, int y, int s, Col c) {
    float k = s / 20.0f;
    float p[] = {x + 3 * k, y + 10 * k, x + 6 * k, y + 7 * k, x + 8.5f * k, y + 9.5f * k, x + 14 * k, y + 4 * k,
                 x + 17 * k, y + 7 * k, x + 8.5f * k, y + 15.5f * k};
    poly(p, 6, c);
}

/* the Rocket Store logo: pixel rocket on a 100 x 100 grid, cx/cy is the grid centre (50, 46) */
void gfx_rocket(int cx, int cy, int size, float flame) {
    static const int body[][4] = {{45, 10, 10, 6}, {40, 16, 20, 6}, {35, 22, 30, 30}, {40, 52, 20, 6}};
    static const int fins[][4] = {{30, 46, 5, 18}, {65, 46, 5, 18}, {25, 58, 5, 6}, {70, 58, 5, 6}};
    float k = size / 100.0f;
    int ox = cx - (int)(50 * k), oy = cy - (int)(46 * k);
#define PX(r, col) gfx_rect(ox + (int)((r)[0] * k), oy + (int)((r)[1] * k), (int)(((r)[0] + (r)[2]) * k) - (int)((r)[0] * k), (int)(((r)[1] + (r)[3]) * k) - (int)((r)[1] * k), col)
    for (int i = 0; i < 4; i++) PX(body[i], rgb(0xF6F3FF));
    static const int win[4] = {45, 28, 10, 10};
    PX(win, rgb(0x3CE1A6));
    for (int i = 0; i < 4; i++) PX(fins[i], rgb(0x3CE1A6));
    if (flame > 0) {
        int f1[4] = {40, 64, 20, 6}, f2[4] = {45, 70, 10, 6}, f3[4] = {47, 76, 6, 6};
        int flick = (int)(flame * 10) % 3;
        f2[3] += flick; f3[1] += flick; f3[3] += flick * 2;
        PX(f1, rgb(0xFFCC33)); PX(f2, rgb(0xFF8A3D)); PX(f3, rgb(0xFF6B8B));
    }
#undef PX
}

/* retro theme: a dark line every 4 rows */
void gfx_scanlines(void) {
    for (int y = 3; y < SCREEN_H; y += 4)
        for (int x = 0; x < SCREEN_W; x++) { uint32_t* p = fb + (size_t)y * fpitch + x; *p = blend(*p, 0, 0, 0, 46); }
}

/* ---------------------------------------------------------------- text */
typedef struct { int font, px; char* s; uint8_t* mask; int w, h; uint32_t used; } TextEntry;
#define TCACHE 1024
static TextEntry tcache[TCACHE];
static uint32_t frame_no;

static uint32_t utf8_next(const char** p) {
    const unsigned char* s = (const unsigned char*)*p;
    uint32_t c = *s++;
    if (c >= 0xF0 && s[0] && s[1] && s[2]) { c = ((c & 7) << 18) | ((s[0] & 63) << 12) | ((s[1] & 63) << 6) | (s[2] & 63); s += 3; }
    else if (c >= 0xE0 && s[0] && s[1]) { c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63); s += 2; }
    else if (c >= 0xC0 && s[0]) { c = ((c & 31) << 6) | (s[0] & 63); s += 1; }
    *p = (const char*)s;
    return c;
}

static int measure(int font, int px, const char* s) {
    FT_Face f = faces[font];
    FT_Set_Char_Size(f, 0, px * 64, 72, 72);
    int w = 0;
    while (*s) {
        uint32_t c = utf8_next(&s);
        FT_UInt gi = FT_Get_Char_Index(f, c);
        if (!gi || FT_Load_Glyph(f, gi, FT_LOAD_DEFAULT)) continue;
        w += (int)(f->glyph->advance.x >> 6);
    }
    return w;
}

static TextEntry* text_get(int font, int px, const char* s) {
    uint32_t h = 2166136261u ^ (uint32_t)(font * 131 + px);
    for (const char* p = s; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    for (int probe = 0; probe < 8; probe++) {
        TextEntry* e = &tcache[(h + probe) % TCACHE];
        if (e->s && e->font == font && e->px == px && strcmp(e->s, s) == 0) { e->used = frame_no; return e; }
    }
    /* render: pick an empty slot or the least recently used of the probe window */
    TextEntry* slot = NULL;
    for (int probe = 0; probe < 8; probe++) {
        TextEntry* e = &tcache[(h + probe) % TCACHE];
        if (!e->s) { slot = e; break; }
        if (!slot || e->used < slot->used) slot = e;
    }
    if (slot->s) { free(slot->s); free(slot->mask); memset(slot, 0, sizeof *slot); }
    FT_Face f = faces[font];
    FT_Set_Char_Size(f, 0, px * 64, 72, 72);
    int asc = (int)(f->size->metrics.ascender >> 6), desc = (int)(-f->size->metrics.descender >> 6);
    int w = measure(font, px, s) + 4, hh = asc + desc + 2;
    uint8_t* mask = calloc((size_t)w * hh, 1);
    if (!mask) return NULL;
    int pen = 0;
    for (const char* p = s; *p;) {
        uint32_t c = utf8_next(&p);
        FT_UInt gi = FT_Get_Char_Index(f, c);
        if (!gi || FT_Load_Glyph(f, gi, FT_LOAD_DEFAULT) || FT_Render_Glyph(f->glyph, FT_RENDER_MODE_NORMAL)) continue;
        FT_GlyphSlot g = f->glyph;
        for (unsigned yy = 0; yy < g->bitmap.rows; yy++)
            for (unsigned xx = 0; xx < g->bitmap.width; xx++) {
                int X = pen + g->bitmap_left + (int)xx, Y = asc - g->bitmap_top + (int)yy;
                if (X < 0 || Y < 0 || X >= w || Y >= hh) continue;
                uint8_t a = g->bitmap.buffer[yy * g->bitmap.pitch + xx];
                uint8_t* m = mask + (size_t)Y * w + X;
                if (a > *m) *m = a;
            }
        pen += (int)(g->advance.x >> 6);
    }
    slot->mask = mask;
    slot->font = font; slot->px = px; slot->s = strdup(s); slot->w = w; slot->h = hh; slot->used = frame_no;
    return slot;
}

/* width cache: measuring runs FreeType for every glyph, and the UI asks every frame */
typedef struct { int font, px; char* s; int w; } WEntry;
#define WCACHE 4096
static WEntry wcache[WCACHE];
static int measure_cached(int font, int px, const char* s) {
    uint32_t h = 2166136261u ^ (uint32_t)(font * 131 + px);
    for (const char* p = s; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    WEntry* e = &wcache[h % WCACHE];
    if (e->s && e->font == font && e->px == px && strcmp(e->s, s) == 0) return e->w;
    free(e->s);
    e->s = strdup(s); e->font = font; e->px = px; e->w = measure(font, px, s);
    return e->w;
}
/* ellipsis cache: (font, px, max_w, text) -> shortened text */
typedef struct { int font, px, max_w; char* s; char* out; } EEntry;
static EEntry ecache[1024];

int gfx_text_w(int font, int px, const char* s) { return measure_cached(fmap(font), px, s); }

int gfx_text(int font, int px, const char* s, int x, int y, Col c, int align, int max_w) {
    if (!s || !*s || c.a == 0) return 0;
    font = fmap(font);
    char buf[512];
    snprintf(buf, sizeof buf, "%s", s);
    if (max_w > 0 && measure_cached(font, px, buf) > max_w) {
        uint32_t h = 2166136261u ^ (uint32_t)(font * 131 + px * 7 + max_w);
        for (const char* p = s; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
        EEntry* e = &ecache[h % 1024];
        if (e->s && e->font == font && e->px == px && e->max_w == max_w && strcmp(e->s, s) == 0) snprintf(buf, sizeof buf, "%s", e->out);
        else {
            int ell = measure(font, px, "…");
            size_t n = strlen(buf);
            while (n > 0) {
                do n--; while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80);
                buf[n] = 0;
                if (measure(font, px, buf) + ell <= max_w) break;
            }
            strcat(buf, "…");
            free(e->s); free(e->out);
            e->s = strdup(s); e->out = strdup(buf); e->font = font; e->px = px; e->max_w = max_w;
        }
    }
    frame_no++;
    TextEntry* e = text_get(font, px, buf);
    if (!e) return 0;
    int w = e->w - 4;
    int dx = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
    uint32_t full = pack(c.r, c.g, c.b);
    for (int yy = 0; yy < e->h; yy++) {
        int Y = y + yy;
        if (Y < 0 || Y >= SCREEN_H) continue;
        const uint8_t* m = e->mask + (size_t)yy * e->w;
        uint32_t* row = fb + (size_t)Y * fpitch;
        int x0 = dx < 0 ? -dx : 0, x1 = dx + e->w > SCREEN_W ? SCREEN_W - dx : e->w;
        for (int xx = x0; xx < x1; xx++) {
            int a = m[xx];
            if (!a) continue;
            if (c.a != 255) a = (a * c.a + 127) / 255;
            row[dx + xx] = a == 255 ? full : blend(row[dx + xx], c.r, c.g, c.b, a);
        }
    }
    return w;
}

/* ---------------------------------------------------------------- images */
struct Img { int w, h; bool opaque; uint32_t* px; struct Img* small; }; /* px: 0xAARRGGBB */

static Img* img_new(int w, int h) {
    Img* m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->w = w; m->h = h;
    m->px = malloc((size_t)w * h * 4);
    if (!m->px) { free(m); return NULL; }
    return m;
}

static Img* img_resize(const uint32_t* src, int sw, int sh, int size) { /* area average */
    Img* d = img_new(size, size);
    if (!d) return NULL;
    for (int y = 0; y < size; y++) {
        int y0 = y * sh / size, y1 = (y + 1) * sh / size;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < size; x++) {
            int x0 = x * sw / size, x1 = (x + 1) * sw / size;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    uint32_t p = src[(size_t)yy * sw + xx];
                    sa += p >> 24; sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255; n++;
                }
            d->px[(size_t)y * size + x] = ((sa / n) << 24) | ((sr / n) << 16) | ((sg / n) << 8) | (sb / n);
        }
    }
    return d;
}

static void img_opaque(Img* m) {
    m->opaque = true;
    for (size_t i = 0, n = (size_t)m->w * m->h; i < n; i++) if ((m->px[i] >> 24) != 255) { m->opaque = false; break; }
}

Img* gfx_decode(const uint8_t* data, size_t len, int size) {
    /* SDL2_image in the toolchain has no PNG support, so PNGs are decoded with stb_image. Thread-safe. */
    int w, h, n;
    uint8_t* rgba = stbi_load_from_memory(data, (int)len, &w, &h, &n, 4);
    if (!rgba) { plat_log("png decode failed: %s", stbi_failure_reason()); return NULL; }
    uint32_t* argb = malloc((size_t)w * h * 4);
    if (!argb) { stbi_image_free(rgba); return NULL; }
    for (size_t i = 0, k = (size_t)w * h; i < k; i++) {
        const uint8_t* q = rgba + i * 4;
        argb[i] = ((uint32_t)q[3] << 24) | ((uint32_t)q[0] << 16) | ((uint32_t)q[1] << 8) | q[2];
    }
    stbi_image_free(rgba);
    Img* m;
    if (w == size && h == size) {
        m = calloc(1, sizeof *m);
        if (!m) { free(argb); return NULL; }
        m->w = w; m->h = h; m->px = argb;
    } else {
        m = img_resize(argb, w, h, size);
        free(argb);
        if (!m) return NULL;
    }
    img_opaque(m);
    return m;
}

Img* gfx_texture(Img* m) { return m; }
Img* gfx_png(const uint8_t* data, size_t len, int size) { return gfx_decode(data, len, size); }

void gfx_image(Img* m, int x, int y, int w, int h, uint8_t alpha) {
    if (!m || w <= 0 || h <= 0) return;
    if (w != m->w || h != m->h) { /* keep one scaled copy for smaller draws (library rows) */
        if (w == h && w < m->w) {
            if (!m->small || m->small->w != w) {
                if (m->small) { free(m->small->px); free(m->small); }
                m->small = img_resize(m->px, m->w, m->h, w);
                if (m->small) img_opaque(m->small);
            }
            if (m->small) { gfx_image(m->small, x, y, w, h, alpha); return; }
        }
    }
    for (int yy = 0; yy < h; yy++) {
        int Y = y + yy;
        if (Y < 0 || Y >= SCREEN_H) continue;
        const uint32_t* src = m->px + (size_t)(yy * m->h / h) * m->w;
        uint32_t* row = fb + (size_t)Y * fpitch;
        int x0 = x < 0 ? -x : 0, x1 = x + w > SCREEN_W ? SCREEN_W - x : w;
        bool same = w == m->w;
        for (int xx = x0; xx < x1; xx++) {
            uint32_t p = src[same ? xx : xx * m->w / w];
            int a = p >> 24;
            if (alpha != 255) a = (a * alpha + 127) / 255;
            if (a == 255) row[x + xx] = pack((p >> 16) & 255, (p >> 8) & 255, p & 255);
            else if (a) row[x + xx] = blend(row[x + xx], (p >> 16) & 255, (p >> 8) & 255, p & 255, a);
        }
    }
}

static void thick_line(float x0, float y0, float x1, float y1, float t, Col c) {
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l <= 0) return;
    float nx = -dy / l * t / 2, ny = dx / l * t / 2;
    float p[] = {x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny};
    poly(p, 4, c);
}

void gfx_button(int sym, int cx, int cy, int r, Col bg) {
    static const uint32_t cols[4] = {0x8FB4FF, 0x5EE6A8, 0xF28BC6, 0xF2777A};
    gfx_circle(cx, cy, r, bg);
    Col c = rgb(cols[sym & 3]);
    float s = r * 0.5f, t = r * 0.16f;
    if (t < 2) t = 2;
    switch (sym) {
    case 0: thick_line(cx - s * 0.75f, cy - s * 0.75f, cx + s * 0.75f, cy + s * 0.75f, t, c); thick_line(cx - s * 0.75f, cy + s * 0.75f, cx + s * 0.75f, cy - s * 0.75f, t, c); break;
    case 1: {
        float ax = cx, ay = cy - s * 0.9f, bx = cx + s * 0.9f, by = cy + s * 0.65f, qx = cx - s * 0.9f, qy = by;
        thick_line(ax, ay, bx, by, t, c); thick_line(bx, by, qx, qy, t, c); thick_line(qx, qy, ax, ay, t, c); break;
    }
    case 2: gfx_round_outline(cx - (int)(s * 0.75f), cy - (int)(s * 0.75f), (int)(s * 1.5f), (int)(s * 1.5f), 2, (int)t, c); break;
    case 3: gfx_round_outline(cx - (int)(s * 0.85f), cy - (int)(s * 0.85f), (int)(s * 1.7f), (int)(s * 1.7f), (int)(s * 0.85f), (int)t, c); break;
    }
}
