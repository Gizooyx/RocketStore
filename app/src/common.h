/* RocketStore for PS4 - shared declarations. GPL-3.0-or-later. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <SDL2/SDL.h>

#define OS_DATA_DIR  "/data/rocketstore"
#define OS_BIN_DIR   OS_DATA_DIR "/bin"   /* the self-updated program, started instead of the one in the package */
#define OS_TMP_DIR   "/data/rocketstore/tmp"
#define SCREEN_W 1920
#define SCREEN_H 1080

/* ---------------------------------------------------------------- platform (ps4.c) */
void   plat_log(const char* fmt, ...);
bool   plat_init(void);               /* modules, jailbreak, folders */
enum { SAY_INFO, SAY_OK, SAY_ERR, SAY_WARN };
void job_say(int kind, const char* fmt, ...); /* a line for the install log in the details window */
const char* plat_user_name(void);   /* profile name, empty if unknown */
double plat_now(void);                /* seconds since start */
int    plat_user_id(void);
/* system keyboard: begin returns false if it cannot open; poll returns 0 while open, 1 accepted (text in out), -1 closed otherwise */
int    plat_uninstall(const char* title_id); /* 0 = removed */
bool   plat_text_begin(const char* title, const char* initial);
int    plat_text_poll(char* out, size_t cap);
const char* plat_source(void);        /* where the catalog comes from: GitHub, or the dev server named in source.txt */
bool plat_source_is_dev(void);
void plat_start_newer_program(void);  /* starts the self-updated program when it is newer than this one */
int  plat_restart(void);               /* starts RocketStore again, after its own update */
size_t plat_read_file(const char* path, uint8_t** out);

typedef struct {
    char title_id[16];
    char title[128];
    char app_ver[16];
    uint64_t pkg_size;                /* size of /user/app/<id>/app.pkg */
} Installed;
int  plat_scan_installed(Installed* out, int max);
typedef void (*progress_fn)(void* user, uint64_t done, uint64_t total);
int  plat_install_pkg(const char* path, const char* name, progress_fn cb, void* user);
void plat_relaunch(void);

/* ---------------------------------------------------------------- network (net.c) */
bool net_init(void);
/* GET into memory; returns HTTP status or <0; *out is malloc'ed and NUL terminated */
int  net_get(const char* url, uint8_t** out, size_t* len);
/* GET into a file with progress; returns HTTP status or <0 */
int  net_download(const char* url, const char* path, progress_fn cb, void* user);
void net_log(const char* line);
int  https_download(const char* url, const char* path, progress_fn cb, void* user); /* tls.c */

/* ---------------------------------------------------------------- graphics (gfx.c) */
enum { F_REG, F_SEMI, F_BOLD, F_DISPLAY, F_MONO, F_COUNT };
typedef struct { uint8_t r, g, b, a; } Col;
static inline Col rgb(uint32_t hex) { Col c = {(uint8_t)(hex >> 16), (uint8_t)(hex >> 8), (uint8_t)hex, 255}; return c; }
static inline Col rgba(uint32_t hex, uint8_t a) { Col c = rgb(hex); c.a = a; return c; }

bool gfx_init(void);                  /* before jailbreak: loads fonts from /app0 */
void gfx_begin(Col bg);
void gfx_end(void);
void gfx_rect(int x, int y, int w, int h, Col c);
void gfx_round(int x, int y, int w, int h, int r, Col c);
void gfx_round_outline(int x, int y, int w, int h, int r, int t, Col c);
void gfx_circle(int cx, int cy, int r, Col c);
/* align: 0 left, 1 center, 2 right; returns drawn width. max_w > 0 cuts with "…" */
int  gfx_text(int font, int px, const char* s, int x, int y, Col c, int align, int max_w);
int  gfx_text_w(int font, int px, const char* s);
typedef struct Img Img;
Img* gfx_png(const uint8_t* data, size_t len, int size);    /* scaled to size x size */
Img* gfx_decode(const uint8_t* data, size_t len, int size); /* thread-safe; NULL on error */
Img* gfx_texture(Img* m);                                   /* kept for the main-thread hand-over */
void gfx_image(Img* m, int x, int y, int w, int h, uint8_t alpha);
void gfx_button(int sym, int cx, int cy, int r, Col bg); /* 0 cross, 1 triangle, 2 square, 3 circle */
void gfx_star(int x, int y, int s, Col c);
void gfx_check(int x, int y, int s, Col c);
void gfx_logo(int cx, int cy, int size, float draw);   /* draw 0..1 for the outline */
void gfx_rocket(int cx, int cy, int size, float flame); /* the app logo; flame 0 = off, else animation time */
void gfx_scanlines(void);
void gfx_set_retro(bool on);                            /* pixel font everywhere */

/* ---------------------------------------------------------------- audio (audio.c) */
bool audio_load(void);               /* before the jailbreak: reads the track from /app0 */
void audio_start(void);
void audio_set_volume(int percent);
void audio_set_enabled(bool on);
bool audio_enabled(void);
