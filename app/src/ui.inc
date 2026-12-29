/* RocketStore for PS4 - the interface: top tabs, app grid with a details panel, library, settings, start animation.
 * Included by main.c after the data and install code. GPL-3.0-or-later. */

/* ---------------------------------------------------------------- settings */
typedef struct { int theme, anim, welcome, music, volume, filter; } Settings;
static Settings cfg = {0, 1, 1, 1, 60, 2}; /* apps shown: everything until the user picks less */
#define SETTINGS_FILE OS_DATA_DIR "/settings.txt"

static void apply_theme(void) {
    if (cfg.theme == 0) { /* Modern: indigo and yellow */
        C_BG = 0x120E33; C_SIDE = 0x1A1446; C_LINE = 0x382D86; C_CARD = 0x221B58; C_CARD2 = 0x2C2373;
        C_TEXT = 0xF6F3FF; C_DIM = 0xD2CAFF; C_MUTED = 0xA99FE8; C_ACCENT = 0xFFCC33; C_OK = 0x3CE1A6; C_UP = 0xFF8A5C;
        C_WARN = 0xFF8FA3; C_STAR = 0xFFCC33;
    } else {              /* Retro arcade */
        C_BG = 0x100C2C; C_SIDE = 0x17113D; C_LINE = 0x3A2F8A; C_CARD = 0x1D1650; C_CARD2 = 0x2A2170;
        C_TEXT = 0xF4F0FF; C_DIM = 0xCFC6FF; C_MUTED = 0xA79DE6; C_ACCENT = 0xFFCC33; C_OK = 0x3CE1A6; C_UP = 0xFF6B8B;
        C_WARN = 0xFF8FA3; C_STAR = 0xFFCC33;
    }
    gfx_set_retro(cfg.theme == 1);
}
static int R(int r) { return cfg.theme == 1 ? 0 : r; } /* corner radius: square in the retro theme */

static const char* welcome_name(void) { return cfg.welcome ? plat_user_name() : ""; }

static void save_settings(void) {
    FILE* f = fopen(SETTINGS_FILE, "w");
    if (!f) return;
    fprintf(f, "theme=%d\nanim=%d\nwelcome=%d\nmusic=%d\nvolume=%d\nshown=%d\n", cfg.theme, cfg.anim, cfg.welcome, cfg.music, cfg.volume, cfg.filter);
    fclose(f);
}
static void load_settings(void) {
    uint8_t* b;
    size_t n = plat_read_file(SETTINGS_FILE, &b);
    if (n) {
        char* s = (char*)b;
        int v;
        char* p;
        if ((p = strstr(s, "theme=")) && sscanf(p, "theme=%d", &v) == 1) cfg.theme = v & 1;
        if ((p = strstr(s, "anim=")) && sscanf(p, "anim=%d", &v) == 1) cfg.anim = v & 1;
        if ((p = strstr(s, "welcome=")) && sscanf(p, "welcome=%d", &v) == 1) cfg.welcome = v & 1;
        if ((p = strstr(s, "music=")) && sscanf(p, "music=%d", &v) == 1) cfg.music = v & 1;
        if ((p = strstr(s, "volume=")) && sscanf(p, "volume=%d", &v) == 1 && v >= 0 && v <= 100) cfg.volume = v;
        if ((p = strstr(s, "shown=")) && sscanf(p, "shown=%d", &v) == 1 && v >= 0 && v <= 2) cfg.filter = v;
        free(b);
    }
    filter = cfg.filter;
    apply_theme();
    audio_set_enabled(cfg.music);
    audio_set_volume(cfg.volume);
}

/* ---------------------------------------------------------------- lists shown in the views */
static int apps_list[1024], napps_list;      /* Apps tab: all_list, or the search results */
static int lib_list[512], nlib_list;         /* Library tab: rows of lib[], filtered by the search */
#define NCATS 10
static const char* CATS[NCATS] = {"All", "Stores", "Installers", "Games", "Emulators", "Media", "Social", "Plugins", "Themes", "Tools"};
static int cat_sel;          /* Apps tab: category filter, 0 = all */
static bool chips_focus;     /* Apps tab: the category row has the focus */
#define NROWS (3 + NCATS - 1)
static int rows_d[NROWS][16], nrow_d[NROWS]; /* Discover: updates for you, recently updated, most starred, then one row per category */
static int hero_app = -1;

static bool contains(const char* hay, const char* needle) {
    size_t n = strlen(needle);
    if (!n) return true;
    for (const char* p = hay; *p; p++) if (strncasecmp(p, needle, n) == 0) return true;
    return false;
}
static int search_rank(int i) { /* name hits first, then the developer, then the description */
    App* a = &apps[i];
    return contains(a->name, query) ? 3 : contains(a->repo, query) ? 2 : contains(a->desc, query) ? 1 : 0;
}
static int by_rank(const void* x, const void* y) {
    int a = *(const int*)x, b = *(const int*)y, ra = search_rank(a), rb = search_rank(b);
    return ra != rb ? rb - ra : apps[b].stars - apps[a].stars;
}
static int by_date(const void* x, const void* y) { return strcmp(apps[*(const int*)y].published, apps[*(const int*)x].published); }

static void build_views(void) {
    napps_list = 0;
    const char* cat = cat_sel ? CATS[cat_sel] : NULL;
    if (query[0]) {
        for (int i = 0; i < napps && napps_list < 1024; i++)
            if ((!cat || !strcmp(apps[i].category, cat)) && search_rank(i)) apps_list[napps_list++] = i;
        qsort(apps_list, napps_list, sizeof(int), by_rank);
    } else
        for (int i = 0; i < nall; i++) if (!cat || !strcmp(apps[all_list[i]].category, cat)) apps_list[napps_list++] = all_list[i];
    nlib_list = 0;
    for (int i = 0; i < nlib; i++) {
        LibRow* r = &lib[i];
        if (query[0] && !contains(r->title, query) && !contains(r->id, query)) continue;
        lib_list[nlib_list++] = i;
    }
    /* discover rows */
    nrow_d[0] = 0;
    for (int i = 0; i < napps && nrow_d[0] < 16; i++) if (apps[i].state == ST_UPDATE && is_verified(&apps[i])) rows_d[0][nrow_d[0]++] = i;
    static int tmp[1024];
    int n = 0;
    for (int i = 0; i < napps; i++) if (is_verified(&apps[i]) && apps[i].published[0]) tmp[n++] = i;
    qsort(tmp, n, sizeof(int), by_date);
    nrow_d[1] = n < 16 ? n : 16;
    memcpy(rows_d[1], tmp, nrow_d[1] * sizeof(int));
    nrow_d[2] = ndiscover < 16 ? ndiscover : 16;
    memcpy(rows_d[2], discover, nrow_d[2] * sizeof(int));
    for (int c = 1; c < NCATS; c++) { /* all_list is sorted by stars */
        int k = 3 + c - 1;
        nrow_d[k] = 0;
        for (int i = 0; i < nall && nrow_d[k] < 16; i++) if (!strcmp(apps[all_list[i]].category, CATS[c])) rows_d[k][nrow_d[k]++] = all_list[i];
    }
    hero_app = nrow_d[1] ? rows_d[1][0] : ndiscover ? discover[0] : -1;
}

static void rebuild_views(void) { pthread_mutex_lock(&mu); build_views(); pthread_mutex_unlock(&mu); }
static void rebuild_lists(void) { pthread_mutex_lock(&mu); build_lists(); build_views(); pthread_mutex_unlock(&mu); }

static int update_count(void) {
    int n = 0;
    for (int i = 0; i < napps; i++) if (apps[i].state == ST_UPDATE && is_verified(&apps[i])) n++;
    return n;
}

/* ---------------------------------------------------------------- drawing pieces */
static void draw_icon(App* a, int x, int y, int size, uint8_t alpha) {
    int slot = size > 180;
    a->want[slot] = 1;
    if (a->icon[slot]) { gfx_image(a->icon[slot], x, y, size, size, alpha); return; }
    if (slot && a->icon[0]) { gfx_image(a->icon[0], x, y, size, size, alpha); return; }
    uint32_t c = TILE_COLS[(unsigned)(a->id[0] + a->id[3] + a->id[8]) % 8];
    gfx_round(x, y, size, size, R(size / 8), rgba(c, alpha));
    char m[8] = {a->name[0] ? a->name[0] : '?', 0};
    gfx_text(F_DISPLAY, size * 2 / 5, m, x + size / 2, y + size / 2 - size * 2 / 7, rgba(0xFFFFFF, alpha), 1, 0);
}

static void badge(App* a, int x, int y) { /* x, y: top right corner of the icon */
    if (a->state == ST_GET) return;
    int r = 19, cx = x - 8 - r + 4, cy = y + 8 + r - 4;
    uint32_t c = a->state == ST_UPDATE ? C_UP : C_OK;
    if (cfg.theme == 1) { gfx_rect(cx - r - 3, cy - r - 3, 2 * r + 6, 2 * r + 6, rgb(C_BG)); gfx_rect(cx - r, cy - r, 2 * r, 2 * r, rgb(c)); }
    else { gfx_circle(cx, cy, r + 3, rgb(C_BG)); gfx_circle(cx, cy, r, rgb(c)); }
    if (a->state == ST_INSTALLED) gfx_check(cx - 12, cy - 12, 24, rgb(0x03261A));
    else { gfx_rect(cx - 3, cy - 4, 6, 14, rgb(0x2B1400)); for (int i = 0; i < 9; i++) gfx_rect(cx - i, cy - 12 + i, 2 * i + 1, 1, rgb(0x2B1400)); }
}

static void draw_tile(App* a, int x, int y, bool selected) {
    if (selected) gfx_round_outline(x - 9, y - 9, 194, 194, R(30), 4, rgb(C_ACCENT));
    draw_icon(a, x, y, 176, 255);
    badge(a, x + 176, y);
    if (job.running && job.app == a - apps) {
        float p = job.total ? (float)job.done / job.total : 0;
        gfx_rect(x, y + 176 - 10, 176, 10, rgba(0x000000, 160));
        gfx_rect(x, y + 176 - 10, (int)(176 * clamp01(p)), 10, rgb(C_ACCENT));
    }
    if (a->stars > 0) { /* star count in the icon's corner */
        char st[16]; snprintf(st, sizeof st, "%d", a->stars);
        int sw = gfx_text_w(F_BOLD, 18, st) + 46;
        gfx_round(x + 8, y + 176 - 40, sw, 32, R(16), rgba(0x0B0822, 200));
        gfx_star(x + 18, y + 176 - 33, 18, rgb(C_STAR));
        gfx_text(F_BOLD, 18, st, x + 42, y + 176 - 36, rgb(C_STAR), 0, 0);
    }
    gfx_text(F_SEMI, 21, a->name, x + 88, y + 190, rgb(selected ? C_TEXT : C_DIM), 1, 196);
}

static void draw_top(void) {
    gfx_rocket(108, 62, 64, 0);
    gfx_text(F_DISPLAY, 40, "RocketStore", 148, 36, rgb(C_TEXT), 0, 0);
    static const char* tabs[] = {"Discover", "Apps", "Library", "Settings"};
    int w[4], total = 0;
    for (int i = 0; i < 4; i++) { w[i] = gfx_text_w(F_SEMI, 28, tabs[i]) + 52; total += w[i] + 8; }
    int x = 960 - total / 2;
    int lw = gfx_text_w(F_SEMI, 18, "L1") + 22;
    gfx_round(x - lw - 20, 48, lw, 32, R(8), rgb(C_CARD2));
    gfx_text(F_SEMI, 18, "L1", x - 20 - lw / 2, 53, rgb(C_MUTED), 1, 0);
    for (int i = 0; i < 4; i++) {
        bool on = view == V_DISCOVER + i;
        if (on) gfx_round(x, 38, w[i], 52, R(26), rgb(C_ACCENT));
        gfx_text(F_SEMI, 28, tabs[i], x + w[i] / 2, 46, rgb(on ? C_BG : C_DIM), 1, 0);
        if (i == 2 && update_count()) {
            char b[8]; snprintf(b, sizeof b, "%d", update_count());
            int bw = gfx_text_w(F_BOLD, 17, b) + 16; if (bw < 30) bw = 30;
            gfx_round(x + w[i] - bw + 6, 28, bw, 30, R(15), rgb(C_UP));
            gfx_text(F_BOLD, 17, b, x + w[i] - bw / 2 + 6, 33, rgb(0x1A0D00), 1, 0);
        }
        x += w[i] + 8;
    }
    gfx_round(x + 12, 48, lw, 32, R(8), rgb(C_CARD2));
    gfx_text(F_SEMI, 18, "R1", x + 12 + lw / 2, 53, rgb(C_MUTED), 1, 0);
    TimeTable tt;
    if (sceRtcGetCurrentClockLocalTime(&tt) == 0) {
        char c[8]; snprintf(c, sizeof c, "%02d:%02d", tt.hour, tt.minute);
        gfx_text(F_SEMI, 30, c, SCREEN_W - 72, 44, rgb(C_DIM), 2, 0);
    }
}

static void draw_footer(const char* x, const char* t, const char* s, const char* o) {
    const char* txt[4] = {x, o, s, t}; /* gfx_button order: 0 cross, 1 triangle, 2 square, 3 circle */
    const int sym[4] = {0, 3, 2, 1};
    int pos = SCREEN_W - 72; /* right aligned: circle, square, triangle, cross */
    const int order[4] = {1, 2, 3, 0};
    for (int k = 0; k < 4; k++) {
        int i = order[k];
        if (!txt[i]) continue;
        int tw = gfx_text_w(F_SEMI, 24, txt[i]);
        pos -= tw;
        gfx_text(F_SEMI, 24, txt[i], pos, SCREEN_H - 66, rgb(C_DIM), 0, 0);
        pos -= 32;
        gfx_button(sym[i], pos, SCREEN_H - 52, 20, rgb(C_CARD2));
        pos -= 64;
    }
    if (plat_now() < toast_until) {
        int w = gfx_text_w(F_SEMI, 22, toast) + 64;
        gfx_round(72, SCREEN_H - 88, w, 60, R(30), rgb(C_CARD2));
        gfx_text(F_SEMI, 22, toast, 72 + w / 2, SCREEN_H - 72, rgb(C_TEXT), 1, 0);
    }
}

static void wrap_text(int font, int px, const char* s, int x, int y, int w, int lines, int lh, Col c) {
    char buf[440], out[440];
    snprintf(buf, sizeof buf, "%s", s);
    char* p = buf;
    for (int l = 0; l < lines && *p; l++) {
        out[0] = 0;
        int n = 0;
        while (*p) {
            char* sp = strchr(p, ' ');
            size_t len = sp ? (size_t)(sp - p) : strlen(p);
            char tryb[440];
            snprintf(tryb, sizeof tryb, "%s%s%.*s", out, n ? " " : "", (int)len, p);
            if (n && gfx_text_w(font, px, tryb) > w) break;
            snprintf(out, sizeof out, "%s", tryb); n++;
            p = sp ? sp + 1 : p + len;
        }
        gfx_text(font, px, out, x, y + l * lh, c, 0, l == lines - 1 ? w : 0);
    }
}

static int chip(const char* s, int x, int y) {
    int w = gfx_text_w(F_SEMI, 20, s) + 28;
    gfx_round(x, y, w, 38, R(10), rgb(C_CARD2));
    gfx_text(F_SEMI, 20, s, x + 14, y + 7, rgb(C_DIM), 0, 0);
    return w + 10;
}

static void state_line(App* a, char* out, size_t n, uint32_t* col) {
    if (job.running && job.app == a - apps) {
        static const char* steps[] = {"Connecting to GitHub", "Downloading", "Checking the package", "Installing", "Cleaning up", "Done"};
        float p = job.total ? (float)job.done / job.total : 0;
        if (job.step == 1 || job.step == 3) snprintf(out, n, "%s %d %%", steps[job.step], (int)(p * 100));
        else snprintf(out, n, "%s", steps[job.step]);
        *col = C_ACCENT; return;
    }
    for (int i = 0; i < nqueue; i++) if (queue[i] == a - apps) { snprintf(out, n, "Waiting in the queue"); *col = C_MUTED; return; }
    if (a->state == ST_UPDATE) { snprintf(out, n, "Update %s -> %s", installed[a->inst].app_ver, a->app_ver); *col = C_UP; }
    else if (a->state == ST_INSTALLED) { snprintf(out, n, "Installed"); *col = C_OK; }
    else { snprintf(out, n, "Not installed"); *col = C_ACCENT; }
}

static void draw_panel(App* a, int x, int y, int w, int h) {
    gfx_round(x, y, w, h, R(26), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(26), 2, rgb(C_LINE));
    draw_icon(a, x + (w - 256) / 2, y + 36, 256, 255);
    int ty = y + 316;
    gfx_text(F_DISPLAY, 36, a->name, x + 36, ty, rgb(C_TEXT), 0, w - 72);
    ty += 58;
    char s[64];
    int cx = x + 36;
    cx += chip(a->app_ver[0] ? a->app_ver : a->release, cx, ty);
    fmt_size(a->size, s, sizeof s); cx += chip(s, cx, ty);
    if (a->fw[0]) { snprintf(s, sizeof s, "FW %s+", a->fw); cx += chip(s, cx, ty); }
    if (a->langs[0] && cx < x + w - 120) chip(a->langs, cx, ty);
    ty += 56;
    char dev[96];
    snprintf(dev, sizeof dev, "%.*s  ·  %s", (int)strcspn(a->repo, "/"), a->repo, a->id);
    int dw = gfx_text(F_REG, 20, dev, x + 36, ty, rgb(C_MUTED), 0, w - 160);
    gfx_star(x + 52 + dw, ty + 2, 20, rgb(C_STAR));
    snprintf(s, sizeof s, "%d", a->stars);
    gfx_text(F_SEMI, 20, s, x + 78 + dw, ty, rgb(C_STAR), 0, 0);
    ty += 40;
    char st[96]; uint32_t col;
    state_line(a, st, sizeof st, &col);
    gfx_text(F_SEMI, 23, st, x + 36, ty, rgb(col), 0, w - 72);
    if (!is_verified(a)) gfx_text(F_SEMI, 19, "Unverified source", x + w - 36, ty + 3, rgb(C_WARN), 2, 0);
    ty += 46;
    wrap_text(F_REG, 21, a->desc[0] ? a->desc : "No description yet.", x + 36, ty, w - 72, (y + h - ty - 20) / 31, 31, rgb(C_DIM));
}

static void draw_head(const char* title, const char* sub, bool search) {
    int tw = gfx_text(F_DISPLAY, 48, title, 72, 140, rgb(C_TEXT), 0, 0);
    if (sub) gfx_text(F_REG, 24, sub, 72 + tw + 20, 160, rgb(C_MUTED), 0, 0);
    if (!search) return;
    int x = 1328 - 560, y = 148, w = 560, h = 60;
    gfx_round(x, y, w, h, R(30), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(30), 2, rgb(query[0] ? C_ACCENT : C_LINE));
    gfx_circle(x + 34, y + 27, 10, rgb(C_MUTED)); gfx_circle(x + 34, y + 27, 7, rgb(C_SIDE));
    for (int i = 0; i < 8; i++) gfx_rect(x + 40 + i, y + 34 + i, 3, 3, rgb(C_MUTED));
    if (query[0]) gfx_text(F_SEMI, 22, query, x + 64, y + 16, rgb(C_TEXT), 0, w - 160);
    else gfx_text(F_REG, 22, "Search: press square", x + 64, y + 16, rgb(C_MUTED), 0, w - 90);
}

/* ---------------------------------------------------------------- views */
#define GX 72
#define GY 300
#define CW 209    /* grid column step */
#define RH 248    /* grid row step */
#define GBOTTOM (SCREEN_H - 100)

static void keep_row_visible(int v, int row, int top, int bottom, int rh) {
    int y = top + row * rh;
    if (y - scroll_target[v] < top) scroll_target[v] = y - top;
    if (y + rh - scroll_target[v] > bottom) scroll_target[v] = y + rh - bottom;
    if (scroll_target[v] < 0) scroll_target[v] = 0;
}

static void draw_apps(void) {
    int n = napps_list, s = sel[V_APPS];
    if (s >= n) s = sel[V_APPS] = n ? n - 1 : 0;
    keep_row_visible(V_APPS, s / 6, GY, GBOTTOM, RH);
    scroll[V_APPS] += (scroll_target[V_APPS] - scroll[V_APPS]) * 0.4f;
    for (int i = 0; i < n; i++) {
        int y = GY + (i / 6) * RH - (int)scroll[V_APPS];
        if (y + RH < GY - 30 || y > GBOTTOM) continue;
        draw_tile(&apps[apps_list[i]], GX + 16 + (i % 6) * CW, y, i == s && detail < 0 && !chips_focus);
    }
    gfx_rect(0, 0, SCREEN_W, GY - 20, rgb(C_BG));
    gfx_rect(0, GBOTTOM, 1340, SCREEN_H - GBOTTOM, rgb(C_BG));
    draw_top();
    char sub[96];
    static const char* f[] = {"popular and verified", "verified only", "everything"};
    if (query[0]) snprintf(sub, sizeof sub, "%d result%s", n, n == 1 ? "" : "s");
    else snprintf(sub, sizeof sub, "%d apps, %s", n, f[filter]);
    draw_head("Apps", sub, true);
    for (int c = 0, x = GX; c < NCATS; c++) { /* category chips */
        bool cur = c == cat_sel;
        int w = gfx_text_w(F_SEMI, 22, CATS[c]) + 40;
        gfx_round(x, 224, w, 46, R(23), rgb(cur ? C_ACCENT : C_CARD));
        if (cur && chips_focus) gfx_round_outline(x - 5, 219, w + 10, 56, R(28), 3, rgb(C_TEXT));
        gfx_text(F_SEMI, 22, CATS[c], x + w / 2, 233, rgb(cur ? C_BG : C_DIM), 1, 0);
        x += w + 12;
    }
    if (n) draw_panel(&apps[apps_list[s]], 1368, 150, 480, GBOTTOM - 150 - 10);
    else gfx_text(F_REG, 26, query[0] ? "Nothing found. Square searches again, circle clears it." : "No apps in this category.", GX, GY + 20, rgb(C_DIM), 0, 0);
    if (chips_focus) draw_footer("Show apps", NULL, "Search", NULL);
    else draw_footer("Details", "Install", "Search", query[0] ? "Clear search" : NULL);
}

static void draw_discover(void) {
    int drow = sel[V_DISCOVER] >> 8, dcol = sel[V_DISCOVER] & 255;
    /* scroll so the selected row (title + tiles + names) sits fully above the footer */
    int row_bottom = 510 + drow * 300 + 52 + 176 + 50;
    scroll_target[V_DISCOVER] = row_bottom > GBOTTOM ? row_bottom - GBOTTOM : 0;
    scroll[V_DISCOVER] += (scroll_target[V_DISCOVER] - scroll[V_DISCOVER]) * 0.4f;
    int off = (int)scroll[V_DISCOVER];
    if (hero_app >= 0) {
        App* a = &apps[hero_app];
        int y = 140 - off;
        gfx_round(72, y, 1776, 330, R(32), rgb(C_SIDE));
        gfx_round_outline(72, y, 1776, 330, R(32), 2, rgb(C_LINE));
        gfx_text(F_SEMI, 24, "Latest release", 140, y + 46, rgb(C_ACCENT), 0, 0);
        char t[160]; snprintf(t, sizeof t, "%s %s", a->name, a->release);
        gfx_text(F_DISPLAY, 64, t, 140, y + 84, rgb(C_TEXT), 0, 1260);
        wrap_text(F_REG, 24, a->desc, 140, y + 172, 1260, 2, 34, rgb(C_DIM));
        int cx = 140;
        char s[48];
        fmt_size(a->size, s, sizeof s); cx += chip(s, cx, y + 256);
        snprintf(s, sizeof s, "%d stars", a->stars); cx += chip(s, cx, y + 256);
        if (a->published[0]) { snprintf(s, sizeof s, "Released %s", a->published); chip(s, cx, y + 256); }
        draw_icon(a, 1848 - 60 - 256, y + 37, 256, 255);
    }
    static const char* titles[3] = {"Updates for you", "Recently updated", "Most starred"};
    int y = 510 - off, r = 0;
    for (int k = 0; k < NROWS; k++) {
        if (!nrow_d[k]) continue;
        if (y > -RH && y < SCREEN_H) {
            gfx_text(F_DISPLAY, 30, k < 3 ? titles[k] : CATS[k - 2], 72, y, rgb(C_TEXT), 0, 0);
            int first = (r == drow && dcol > 7) ? dcol - 7 : 0;
            for (int i = first; i < nrow_d[k] && i < first + 8; i++)
                draw_tile(&apps[rows_d[k][i]], 88 + (i - first) * 222, y + 52, r == drow && i == dcol && detail < 0);
        }
        y += 300; r++;
    }
    gfx_rect(0, 0, SCREEN_W, 120, rgb(C_BG));
    gfx_rect(0, GBOTTOM, SCREEN_W, SCREEN_H - GBOTTOM, rgb(C_BG));
    draw_top();
    draw_footer("Details", "Install", "Search", NULL);
}

static void draw_library(void) {
    int n = nlib_list, s = sel[V_LIBRARY];
    if (s >= n) s = sel[V_LIBRARY] = n ? n - 1 : 0;
    int top = GY, rh = 104;
    keep_row_visible(V_LIBRARY, s, top, GBOTTOM, rh);
    scroll[V_LIBRARY] += (scroll_target[V_LIBRARY] - scroll[V_LIBRARY]) * 0.4f;
    for (int i = 0; i < n; i++) {
        LibRow* r = &lib[lib_list[i]];
        int y = top + i * rh - (int)scroll[V_LIBRARY];
        if (y + rh < top - 30 || y > GBOTTOM) continue;
        bool on = i == s && detail < 0;
        gfx_round(72, y, 1776, rh - 14, R(18), rgb(C_CARD));
        if (on) gfx_round_outline(72, y, 1776, rh - 14, R(18), 3, rgb(C_ACCENT));
        App* a = r->app >= 0 ? &apps[r->app] : NULL;
        if (a) draw_icon(a, 84, y + 9, 72, 255);
        else { r->want = 1; if (r->icon) gfx_image(r->icon, 84, y + 9, 72, 72, 255); else gfx_round(84, y + 9, 72, 72, R(14), rgb(C_CARD2)); }
        gfx_text(F_SEMI, 26, r->title, 184, y + 14, rgb(C_TEXT), 0, 760);
        char l[160];
        if (a) snprintf(l, sizeof l, "%.*s  ·  %s", (int)strcspn(a->repo, "/"), a->repo, r->id);
        else snprintf(l, sizeof l, "%s  ·  not in the catalog", r->id);
        gfx_text(F_REG, 19, l, 184, y + 52, rgb(C_MUTED), 0, 760);
        gfx_text(F_REG, 24, r->ver, 1100, y + 30, rgb(C_DIM), 0, 0);
        const char* st = "Not in catalog"; uint32_t col = C_MUTED;
        char up[64];
        if (a) {
            uint32_t c2; state_line(a, up, sizeof up, &c2);
            if (a->state == ST_UPDATE && !(job.running && job.app == r->app)) { snprintf(up, sizeof up, "Update to %s", a->app_ver); }
            else if (a->state == ST_INSTALLED && !(job.running && job.app == r->app)) snprintf(up, sizeof up, "Up to date");
            st = up; col = a->state == ST_UPDATE ? C_UP : C_OK;
            if (job.running && job.app == r->app) col = C_ACCENT;
        }
        gfx_text(F_SEMI, 24, st, 1820, y + 30, rgb(col), 2, 0);
    }
    if (!n) gfx_text(F_REG, 26, query[0] ? "Nothing found. Circle clears the search." : "No homebrew apps found on this PS4.", 72, top + 20, rgb(C_DIM), 0, 0);
    gfx_rect(0, 0, SCREEN_W, GY - 20, rgb(C_BG));
    gfx_rect(0, GBOTTOM, SCREEN_W, SCREEN_H - GBOTTOM, rgb(C_BG));
    draw_top();
    char sub[80]; int u = update_count();
    if (u) snprintf(sub, sizeof sub, "%d apps  ·  %d update%s", nlib, u, u == 1 ? "" : "s");
    else snprintf(sub, sizeof sub, "%d apps  ·  all up to date", nlib);
    draw_head("Library", sub, true);
    draw_footer("Details", u ? "Update all" : NULL, "Search", query[0] ? "Clear search" : NULL);
    if (n && plat_now() >= toast_until) { /* OPTIONS: uninstall, bottom left */
        int ow = gfx_text_w(F_SEMI, 18, "OPTIONS") + 24;
        gfx_round(72, SCREEN_H - 70, ow, 36, R(10), rgb(C_CARD2));
        gfx_text(F_SEMI, 18, "OPTIONS", 72 + ow / 2, SCREEN_H - 63, rgb(C_MUTED), 1, 0);
        gfx_text(F_SEMI, 24, "Uninstall", 72 + ow + 16, SCREEN_H - 66, rgb(C_DIM), 0, 0);
    }
}

/* settings rows */
enum { S_THEME, S_ANIM, S_WELCOME, S_FILTER, S_MUSIC, S_VOLUME, S_ABOUT, S_COUNT };
static void setting_value(int i, char* out, size_t n) {
    static const char* fl[] = {"Popular and verified", "Verified only", "Everything"};
    switch (i) {
    case S_THEME: snprintf(out, n, "%s", cfg.theme ? "Retro arcade" : "Modern"); break;
    case S_ANIM: snprintf(out, n, "%s", cfg.anim ? "On" : "Off"); break;
    case S_WELCOME: snprintf(out, n, "%s", cfg.welcome ? "On" : "Off"); break;
    case S_FILTER: snprintf(out, n, "%s", fl[cfg.filter]); break;
    case S_MUSIC: snprintf(out, n, "%s", cfg.music ? "On" : "Off"); break;
    case S_VOLUME: snprintf(out, n, "%d %%", cfg.volume); break;
    default:
        if (self_app >= 0) snprintf(out, n, "%s  ·  update %s available", OS_VERSION, apps[self_app].release);
        else snprintf(out, n, "%s  ·  %s", OS_VERSION, catalog_offline ? "offline" : "up to date");
    }
}
static void change_setting(int i, int d) {
    switch (i) {
    case S_THEME: cfg.theme ^= 1; apply_theme(); break;
    case S_ANIM: cfg.anim ^= 1; break;
    case S_WELCOME: cfg.welcome ^= 1; break;
    case S_FILTER: cfg.filter = (cfg.filter + (d < 0 ? 2 : 1)) % 3; filter = cfg.filter;
        rebuild_lists(); break;
    case S_MUSIC: cfg.music ^= 1; audio_set_enabled(cfg.music); break;
    case S_VOLUME: cfg.volume += d * 10; if (cfg.volume < 0) cfg.volume = 0; if (cfg.volume > 100) cfg.volume = 100; audio_set_volume(cfg.volume); break;
    default: return;
    }
    save_settings();
}

static void draw_settings(void) {
    draw_top();
    draw_head("Settings", NULL, false);
    static const char* sec[] = {"Look", NULL, NULL, "Store", "Music", NULL, "RocketStore"};
    static const char* name[] = {"Theme", "Start animation", "Welcome message", "Apps shown", "Music", "Music volume", "Version"};
    static const char* help[] = {"Modern, or Retro arcade with a pixel font and scanlines", "The rocket launch when the store opens",
                                 "",
                                 "Which catalog apps the Apps tab lists", "Background music in the store",
                                 "Left and right change it in steps of 10 %", "by Gizooyx"};
    int y = 214;
    for (int i = 0; i < S_COUNT; i++) {
        if (sec[i]) { gfx_text(F_SEMI, 22, sec[i], 88, y + 4, rgb(C_ACCENT), 0, 0); y += 38; }
        bool on = sel[V_SETTINGS] == i;
        gfx_round(72, y, 1100, 80, R(16), rgb(C_CARD));
        if (on) gfx_round_outline(72, y, 1100, 80, R(16), 3, rgb(C_ACCENT));
        gfx_text(F_SEMI, 26, name[i], 104, help[i][0] ? y + 9 : y + 23, rgb(C_TEXT), 0, 0);
        if (help[i][0]) gfx_text(F_REG, 19, help[i], 104, y + 46, rgb(C_MUTED), 0, 700);
        char v[48]; setting_value(i, v, sizeof v);
        if (i == S_ABOUT) gfx_text(F_SEMI, 24, v, 1140, y + 24, rgb(C_DIM), 2, 0);
        else {
            int vw = gfx_text_w(F_SEMI, 24, v);
            gfx_text(F_SEMI, 24, "<", 1140 - vw - 30, y + 24, rgb(on ? C_ACCENT : C_MUTED), 2, 0);
            gfx_text(F_SEMI, 24, v, 1140 - 22, y + 24, rgb(C_DIM), 2, 0);
            gfx_text(F_SEMI, 24, ">", 1140, y + 24, rgb(on ? C_ACCENT : C_MUTED), 2, 0);
        }
        y += 90;
    }
    /* preview card */
    gfx_round(1232, 240, 616, 690, R(26), rgb(C_SIDE));
    gfx_round_outline(1232, 240, 616, 690, R(26), 2, rgb(C_LINE));
    gfx_rocket(1540, 470, 300, plat_now());
    gfx_text(F_DISPLAY, 44, "RocketStore", 1540, 660, rgb(C_TEXT), 1, 0);
    char l[96]; snprintf(l, sizeof l, "Version %s  ·  %d apps", OS_VERSION, napps);
    gfx_text(F_REG, 22, l, 1540, 726, rgb(C_MUTED), 1, 560);
    gfx_text(F_REG, 20, "Open-source homebrew for your PS4", 1540, 766, rgb(C_DIM), 1, 560);
    gfx_text(F_SEMI, 22, "by Gizooyx", 1540, 806, rgb(C_ACCENT), 1, 560);
    draw_footer("Change", NULL, NULL, NULL);
}

static void draw_detail(void) {
    App* a = &apps[detail];
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, rgba(0x05030F, 210));
    int x = 300, y = 130, w = 1320, h = 820;
    gfx_round(x, y, w, h, R(32), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(32), 2, rgb(C_LINE));
    draw_icon(a, x + 64, y + 64, 256, 255);
    gfx_text(F_DISPLAY, 52, a->name, x + 360, y + 64, rgb(C_TEXT), 0, w - 420);
    char l[200];
    snprintf(l, sizeof l, "%s  ·  %s  ·  %s", a->repo, a->id, a->release);
    int lw = gfx_text(F_REG, 21, l, x + 360, y + 140, rgb(C_MUTED), 0, w - 600);
    char st[16]; snprintf(st, sizeof st, "%d", a->stars);
    gfx_star(x + 360 + lw + 40, y + 138, 26, rgb(C_STAR));
    gfx_text(F_BOLD, 24, st, x + 360 + lw + 72, y + 137, rgb(C_STAR), 0, 0);
    int cx = x + 360;
    char s[64];
    cx += chip(a->app_ver[0] ? a->app_ver : a->release, cx, y + 186);
    fmt_size(a->size, s, sizeof s); cx += chip(s, cx, y + 186);
    if (a->fw[0]) { snprintf(s, sizeof s, "FW %s+", a->fw); cx += chip(s, cx, y + 186); }
    if (a->langs[0]) cx += chip(a->langs, cx, y + 186);
    if (a->published[0]) { snprintf(s, sizeof s, "Released %s", a->published); chip(s, cx, y + 186); }
    bool ver = is_verified(a);
    gfx_text(F_SEMI, 22, ver ? "Verified source: the package comes from the app's official GitHub project" : "Unverified source: not checked against the official project",
             x + 360, y + 250, rgb(ver ? C_OK : C_WARN), 0, w - 420);
    load_changelog(detail);
    bool notes = cl_state == 1 || (cl_state == 2 && cl_text[0]);
    wrap_text(F_REG, 23, a->desc[0] ? a->desc : "No description yet.", x + 64, y + 340, w - 128, notes ? 3 : 5, 34, rgb(C_DIM));
    if (notes) { /* release notes of the current release */
        char h[80]; snprintf(h, sizeof h, "What's new in %s", a->release);
        gfx_text(F_SEMI, 22, h, x + 64, y + 456, rgb(C_ACCENT), 0, 0);
        if (cl_state == 1) gfx_text(F_REG, 21, "Loading …", x + 64, y + 494, rgb(C_MUTED), 0, 0);
        else wrap_text(F_REG, 21, cl_text, x + 64, y + 494, w - 128, 4, 30, rgb(C_DIM));
    }
    int by = notes ? y + 630 : y + 560;
    bool active = job.app == detail && (job.running || (job.finished && say_count));
    if (active) { /* steps, progress and the install log take the place of the description */
        gfx_rect(x + 40, y + 340, w - 80, h - 400, rgb(C_SIDE));
        int sy = y + 310;
        static const char* steps[] = {"Connect to GitHub", "Download", "Check package", "Install", "Delete the .pkg"};
        bool failed = !job.running && job.error[0];
        for (int i = 0; i < 5; i++) {
            int sx = x + 64 + i * 240;
            bool bad = failed && i == (job.step < 5 ? job.step : 4);
            uint32_t c = bad ? C_UP : job.step > i ? C_OK : job.step == i ? C_ACCENT : C_LINE;
            gfx_round(sx, sy, 224, 64, R(16), rgb(job.step == i && !bad ? C_CARD2 : C_CARD));
            gfx_round_outline(sx + 16, sy + 18, 28, 28, R(14), 2, rgb(c));
            if (job.step > i && !bad) gfx_check(sx + 20, sy + 22, 20, rgb(C_OK));
            gfx_text(job.step == i ? F_SEMI : F_REG, 18, steps[i], sx + 54, sy + 21, rgb(job.step >= i ? C_TEXT : C_MUTED), 0, 160);
        }
        float p = job.total ? (float)job.done / job.total : 0;
        if (!job.running) p = failed ? p : 1;
        gfx_round(x + 64, sy + 92, w - 128, 12, R(6), rgb(C_CARD2));
        gfx_round(x + 64, sy + 92, (int)((w - 128) * clamp01(p)), 12, R(6), rgb(failed ? C_UP : C_ACCENT));
        char pl[48];
        if (failed) snprintf(pl, sizeof pl, "Install failed");
        else if (!job.running) snprintf(pl, sizeof pl, "Installed");
        else snprintf(pl, sizeof pl, "%s %d %%", job.step == 3 ? "Install" : "Download", (int)(p * 100));
        gfx_text(F_REG, 20, pl, x + 64, sy + 114, rgb(failed ? C_UP : C_DIM), 0, 0);
        /* the log */
        int ly = sy + 158, lh = 34, lx = x + 64, lw = w - 128, lines_h = 7 * lh + 70;
        gfx_round(lx, ly, lw, lines_h, R(18), rgb(0x07051A));
        gfx_round_outline(lx, ly, lw, lines_h, R(18), 2, rgb(C_LINE));
        gfx_text(F_SEMI, 16, "INSTALL LOG", lx + 26, ly + 14, rgb(C_MUTED), 0, 0);
        static const uint32_t kc[] = {0xCFC6FF, 0x3CE1A6, 0xFF6B8B, 0xFFCC33};
        pthread_mutex_lock(&say_mu);
        int n = say_count, live = job.running && (job.step == 1 || job.step == 3) && job.total;
        int first = n + live > 7 ? n + live - 7 : 0, row = 0;
        for (int i = first; i < n; i++, row++) {
            char tl[16]; snprintf(tl, sizeof tl, "[%s]", say_buf[i].time);
            int tw = gfx_text(F_MONO, 20, tl, lx + 26, ly + 50 + row * lh, rgb(0x6F64B8), 0, 0);
            gfx_text(F_MONO, 20, say_buf[i].text, lx + 40 + tw, ly + 50 + row * lh, rgb(kc[say_buf[i].kind & 3]), 0, lw - tw - 70);
        }
        pthread_mutex_unlock(&say_mu);
        int cy = ly + 50 + row * lh;
        if (live) { /* the live line: amount and speed */
            static double t_prev; static uint64_t d_prev; static float rate;
            double now = plat_now();
            if (now - t_prev > 1.0) { if (t_prev && job.done >= d_prev) rate = (float)((job.done - d_prev) / (now - t_prev) / 1e6); t_prev = now; d_prev = job.done; }
            char l[96];
            if (job.step == 1) snprintf(l, sizeof l, "%.1f / %.1f MB   %.1f MB/s", job.done / 1e6, job.total / 1e6, rate);
            else snprintf(l, sizeof l, "installing %d %%", (int)(p * 100));
            int tw = gfx_text_w(F_MONO, 20, "[00:00:00]");
            gfx_text(F_MONO, 20, l, lx + 40 + tw, cy, rgb(0xCFC6FF), 0, 0);
            cy += lh;
        }
        if (job.running && fmodf((float)plat_now(), 1.0f) < 0.5f) gfx_rect(lx + 26, cy + 2, 12, 24, rgb(C_ACCENT));
        if (job.running) { /* running: Cancel below the log */
            const char* cl = job_cancel ? "Cancelling …" : "Cancel";
            int cw = gfx_text_w(F_BOLD, 22, cl) + 80;
            gfx_round_outline(x + 64, ly + lines_h + 22, cw, 60, R(16), 2, rgb(C_WARN));
            gfx_text(F_BOLD, 22, cl, x + 64 + cw / 2, ly + lines_h + 39, rgb(C_WARN), 1, 0);
            if (!job_cancel) gfx_button(2, x + 64 + cw + 40, ly + lines_h + 52, 18, rgb(C_CARD2));
        }
        if (!job.running) { /* finished: offer the install again below the log */
            const char* lbl = failed ? "Try again" : NULL;
            if (lbl) {
                int bw = gfx_text_w(F_BOLD, 22, lbl) + 80;
                gfx_round(x + 64, ly + lines_h + 22, bw, 60, R(16), rgb(C_ACCENT));
                gfx_text(F_BOLD, 22, lbl, x + 64 + bw / 2, ly + lines_h + 39, rgb(0x120E33), 1, 0);
                gfx_button(0, x + 64 + bw + 40, ly + lines_h + 52, 18, rgb(C_CARD2));
            }
        }
    } else {
        const char* lbl = a->state == ST_UPDATE ? "Update" : a->state == ST_INSTALLED ? "Reinstall" : "Install";
        int bw = gfx_text_w(F_BOLD, 24, lbl) + 96;
        gfx_round(x + 64, by, bw, 72, R(18), rgb(a->state == ST_UPDATE ? C_UP : C_ACCENT));
        gfx_text(F_BOLD, 24, lbl, x + 64 + bw / 2, by + 22, rgb(0x120E33), 1, 0);
        gfx_button(0, x + 64 + bw + 44, by + 36, 20, rgb(C_CARD2));
        if (a->state != ST_GET && strcmp(a->id, OS_TITLE_ID)) {
            int ux = x + 64 + bw + 100, uw = gfx_text_w(F_BOLD, 24, "Uninstall") + 96;
            gfx_round_outline(ux, by, uw, 72, R(18), 2, rgb(C_WARN));
            gfx_text(F_BOLD, 24, "Uninstall", ux + uw / 2, by + 22, rgb(C_WARN), 1, 0);
            gfx_button(2, ux + uw + 44, by + 36, 20, rgb(C_CARD2));
        }
        if (!ver && confirm_unverified)
            gfx_text(F_SEMI, 21, "This source is not verified. Press cross again to install anyway.", x + 64, by + 104, rgb(C_WARN), 0, w - 128);
        else if (job.running)
            gfx_text(F_REG, 21, "Another install is running. This one is added to the queue.", x + 64, by + 104, rgb(C_MUTED), 0, w - 128);
    }
    gfx_button(3, x + w - 160, y + h - 52, 20, rgb(C_CARD2));
    gfx_text(F_SEMI, 22, "Back", x + w - 64, y + h - 66, rgb(C_DIM), 2, 0);
}

/* ---------------------------------------------------------------- start animation:
 * the rocket shakes on the pad, launches, and bursts into the store's app icons; then the title lands */
static double boot_t0, boot_ready_at;
#define BURST_T 1.85f

static int burst_icons_ready(void) {
    int k = 0;
    for (int i = 0; i < ndiscover && k < 14; i++) if (apps[discover[i]].icon[0]) k++;
    return k;
}

static void draw_boot(void) {
    static double started;
    if (!started) started = plat_now();
    float t = (float)(plat_now() - boot_t0);
    /* the rocket keeps shaking on the pad until the icons for the burst are decoded (at most 5 s) */
    if (t > 0.75f && t < 0.8f + 0.1f && burst_icons_ready() < (ndiscover < 14 ? ndiscover : 14) && plat_now() - started < 5.75) {
        boot_t0 = plat_now() - 0.75; t = 0.75f;
    }
    float skip = welcome_name()[0] ? 5.0f : 3.6f; /* animation off: start at the finished screen */
    if (!cfg.anim && t < skip) { boot_t0 -= skip - t; t = skip; }
    gfx_begin(rgb(C_BG));
    float climb = ease_out((t - 0.8f) / 1.2f);
    for (int i = 0; i < 90; i++) { /* stars, streaking while the rocket climbs */
        uint32_t h = (uint32_t)i * 2654435761u;
        int sx = (int)(h % SCREEN_W), base = (int)((h >> 11) % SCREEN_H), sz = 2 + (int)((h >> 23) % 3);
        float speed = 0.4f + ((h >> 5) % 100) / 100.0f;
        int sy = (int)(base + t * 40 * speed + climb * 900 * speed) % SCREEN_H;
        float a = clamp01(t / 0.6f) * (0.35f + 0.5f * ((h >> 17) % 100) / 100.0f);
        int len = (int)(sz + climb * (1 - climb) * 4 * 60 * speed);
        gfx_rect(sx, sy - len, sz, len + sz, fade(i % 7 == 0 ? C_ACCENT : C_TEXT, a));
    }
    int bx = 960, by = 300; /* where the rocket bursts */
    if (t < BURST_T) {
        float lift = powf(clamp01((t - 0.8f) / (BURST_T - 0.8f)), 2.2f);
        int ry = (int)(820 - (820 - by) * lift);
        int shake = t > 0.25f && t < 0.9f ? (int)(sinf(t * 90) * 4) : 0;
        float appear = ease_back(t / 0.45f);
        if (appear > 0) gfx_rocket(bx + shake, ry, (int)(240 * appear), t > 0.3f ? t : 0);
        if (t > 0.5f) { /* exhaust puffs on the pad */
            float p = clamp01((t - 0.5f) / 1.1f);
            for (int i = 0; i < 6; i++) {
                int dx = (i - 3) * (int)(40 + 120 * p), sz = (int)(30 + 50 * p);
                gfx_round(960 + dx - sz / 2, 930 + (i % 2) * 14 - sz / 2, sz, sz, R(sz / 2), fade(C_MUTED, 0.35f * (1 - p)));
            }
        }
    } else {
        float e = t - BURST_T;
        if (e < 0.18f) { int f = (int)(380 * e / 0.18f); gfx_round(bx - f / 2, by - f / 2, f, f, R(f / 2), fade(C_ACCENT, 1 - e / 0.18f)); }
        /* pixel debris in the rocket's colours */
        static const uint32_t deb[] = {0xF6F3FF, 0x3CE1A6, 0xFFCC33, 0xFF8A3D, 0xFF6B8B};
        for (int i = 0; i < 48; i++) {
            uint32_t h = (uint32_t)(i + 7) * 2246822519u;
            float ang = (h % 6283) / 1000.0f, sp = 300 + (h >> 13) % 700;
            float d = sp * (1 - expf(-e * 2.2f)) / 2.2f * 2.2f;
            int x = bx + (int)(cosf(ang) * d), y = by + (int)(sinf(ang) * d + 260 * e * e);
            int sz = 8 + (h >> 7) % 10;
            gfx_rect(x, y, sz, sz, fade(deb[i % 5], 1 - e / 1.4f));
        }
        /* the store's apps fly out of the burst and fade away behind the title */
        int k = 0;
        for (int i = 0; i < ndiscover && k < 14; i++) {
            App* a = &apps[discover[i]];
            if (!a->icon[0]) continue;
            float ang = k * 6.2832f / 14 + 0.3f, p = ease_out(e / 1.1f);
            float dist = 260 + (k % 3) * 120;
            int sz = (int)(60 + 70 * p);
            int x = bx + (int)(cosf(ang) * dist * p * 1.6f) - sz / 2, y = by + (int)(sinf(ang) * dist * p * 0.9f) - sz / 2;
            float al = e < 1.6f ? 1 : 1 - (e - 1.6f) / 0.8f;
            if (al > 0) gfx_image(a->icon[0], x, y, sz, sz, (uint8_t)(255 * clamp01(al) * (0.55f + 0.45f * (1 - p))));
            k++;
        }
        if (k == 0) /* icons not decoded yet: coloured tiles instead */
            for (int i = 0; i < 14; i++) {
                float ang = i * 6.2832f / 14 + 0.3f, p = ease_out(e / 1.1f);
                int sz = (int)(50 + 60 * p);
                int x = bx + (int)(cosf(ang) * 420 * p * 1.6f) - sz / 2, y = by + (int)(sinf(ang) * 420 * p * 0.9f) - sz / 2;
                gfx_round(x, y, sz, sz, R(sz / 5), fade(TILE_COLS[i % 8], 0.8f * (1 - clamp01((e - 1.4f) / 0.8f))));
            }
    }
    /* the title lands; with a profile name it then moves up for the welcome */
    const char* name = welcome_name();
    float up = name[0] ? ease_out((t - 3.3f) / 0.6f) : 0;
    int tpx = 112 - ((int)(30 * up) & ~3), ty = 520 - (int)(150 * up);
    const char* word = "RocketStore";
    int total = gfx_text_w(F_DISPLAY, tpx, word), x = 960 - total / 2;
    for (int i = 0; word[i]; i++) {
        char ch[2] = {word[i], 0};
        float p = ease_out((t - 2.3f - i * 0.05f) / 0.6f);
        int cw = gfx_text_w(F_DISPLAY, tpx, ch);
        if (p > 0) gfx_text(F_DISPLAY, tpx, ch, x, ty + (int)(50 * (1 - p)), fade(i < 6 ? C_TEXT : C_ACCENT, p), 0, 0);
        x += cw;
    }
    float bar_start = 3.0f;
    if (name[0]) {
        float wa = ease_out((t - 3.4f) / 0.5f);
        gfx_text(F_SEMI, 46, "Welcome,", 960, 500 + (int)(30 * (1 - wa)), fade(C_DIM, wa), 1, 0);
        int nw = gfx_text_w(F_DISPLAY, 128, name), nx = 960 - nw / 2, n = 0;
        for (const char* q = name; *q; q++, n++) {
            char ch[2] = {*q, 0};
            int cw = gfx_text_w(F_DISPLAY, 128, ch);
            float p = ease_back((t - 3.6f - n * 0.06f) / 0.45f);
            int px = ((int)(128 * p) + 4) & ~7; /* sizes in steps of 8 keep the text cache small */
            if (px >= 8) gfx_text(F_DISPLAY, px, ch, nx + cw / 2, 640 - px / 2, fade(C_ACCENT, clamp01(p)), 1, 0);
            nx += cw;
        }
        float ce = t - (3.8f + n * 0.06f); /* pixel confetti once the name has landed */
        static const uint32_t cols[] = {0xFFCC33, 0x3CE1A6, 0xFF6B8B, 0xF6F3FF, 0xFF8A3D};
        if (ce > 0 && ce < 1.6f)
            for (int i = 0; i < 40; i++) {
                uint32_t h = (uint32_t)(i + 101) * 2654435761u;
                float ang = 3.1416f + (h % 3142) / 1000.0f, d = (250 + (h >> 9) % 500) * (1 - expf(-ce * 3));
                int side = i % 2 ? 1 : -1;
                int cx = 960 + side * (nw / 2 + 30) - (int)(cosf(ang) * d) * side, cy = 660 + (int)(sinf(ang) * d + 300 * ce * ce);
                gfx_rect(cx, cy, 10, 10, fade(cols[i % 5], 1 - ce / 1.6f));
            }
        bar_start = 4.2f;
    } else gfx_text(F_REG, 30, "Open-source homebrew for your PS4", 960, 670, fade(C_MUTED, (t - 2.9f) / 0.8f), 1, 0);
    float bar_a = clamp01((t - bar_start) / 0.5f);
    if (bar_a > 0) {
        float goal = load_stage == 3 ? 1 : load_stage >= 1 ? 0.7f : 0.25f;
        static float shown;
        shown += (goal * ease_out((t - bar_start - 0.1f) / 1.0f) - shown) * 0.1f;
        gfx_round(660, 850, 600, 8, R(4), fade(C_CARD2, bar_a));
        gfx_round(660, 850, (int)(600 * clamp01(shown)), 8, R(4), fade(C_ACCENT, bar_a));
        char l[160];
        if (load_stage < 0) snprintf(l, sizeof l, "%s", load_error);
        else if (load_stage == 3) snprintf(l, sizeof l, "%s · %d apps · %d update%s", catalog_offline ? "Saved catalog (server not reachable)" : "Catalog synced",
                                           napps, update_count(), update_count() == 1 ? "" : "s");
        else snprintf(l, sizeof l, "Syncing catalog …");
        gfx_text(F_REG, 20, l, 960, 876, fade(load_stage < 0 ? C_WARN : C_MUTED, bar_a), 1, 1400);
    }
    if ((load_stage == 3 || load_stage < 0) && t > bar_start + 0.8f) {
        if (!boot_ready_at) boot_ready_at = t;
        float pulse = 0.7f + 0.3f * cosf((t - (float)boot_ready_at) * 3.9f);
        const char* msg = load_stage < 0 ? "to retry" : "to start";
        gfx_text(F_SEMI, 24, "Press", 960 - 80, 960, fade(C_TEXT, pulse), 2, 0);
        gfx_button(0, 960 - 50, 976, 18, rgb(C_CARD2));
        gfx_text(F_SEMI, 24, msg, 960 - 20, 960, fade(C_TEXT, pulse), 0, 0);
    }
    if (cfg.theme == 1) gfx_scanlines();
    gfx_end();
}

/* ---------------------------------------------------------------- input */
/* on-screen keyboard for the search: our own, so cross types like everywhere else in the store
 * (the system keyboard confirms with circle for homebrew apps) */
static bool kb_open;
static int kb_r = 1, kb_c;
static char kb_before[64];
static const char* KB_ROWS[4] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm.'+"};
enum { KB_SPACE, KB_DELETE, KB_SEARCH };

static void kb_changed(void) {
    rebuild_views();
    sel[V_APPS] = sel[V_LIBRARY] = 0; scroll_target[V_APPS] = scroll_target[V_LIBRARY] = 0;
}
static void kb_type(char ch) {
    size_t n = strlen(query);
    if (n + 1 < sizeof query && n < 40) { query[n] = ch; query[n + 1] = 0; kb_changed(); }
}
static void kb_delete(void) {
    size_t n = strlen(query);
    if (n) { query[n - 1] = 0; kb_changed(); }
}
static bool sys_typing; /* the system keyboard is open */
static void open_keyboard(void) {
    if (plat_text_begin("Search RocketStore", query)) { sys_typing = true; return; }
    snprintf(kb_before, sizeof kb_before, "%s", query); /* fallback: our own keyboard */
    kb_open = true; kb_r = 1; kb_c = 0;
}
static void poll_keyboard(void) {
    if (!sys_typing) return;
    char text[200];
    int r = plat_text_poll(text, sizeof text);
    if (r == 0) return;
    sys_typing = false; dirty = true;
    if (r == 1) { snprintf(query, sizeof query, "%s", text); kb_changed(); }
}
static void kb_button(int b) {
    switch (b) {
    case PAD_UP: if (kb_r > 0) { kb_r--; if (kb_r < 4 && kb_c > 9) kb_c = 9; } break;
    case PAD_DOWN: if (kb_r < 4) { kb_r++; if (kb_r == 4) kb_c = kb_c < 3 ? KB_SPACE : kb_c < 7 ? KB_DELETE : KB_SEARCH; } break;
    case PAD_LEFT: if (kb_c > 0) kb_c--; break;
    case PAD_RIGHT: if (kb_c < (kb_r == 4 ? 2 : 9)) kb_c++; break;
    case PAD_CROSS:
        if (kb_r < 4) kb_type(KB_ROWS[kb_r][kb_c]);
        else if (kb_c == KB_SPACE) kb_type(' ');
        else if (kb_c == KB_DELETE) kb_delete();
        else kb_open = false;
        break;
    case PAD_SQUARE: kb_delete(); break;
    case PAD_TRIANGLE: kb_type(' '); break;
    case PAD_OPTIONS: kb_open = false; break;
    case PAD_CIRCLE: snprintf(query, sizeof query, "%s", kb_before); kb_changed(); kb_open = false; break;
    }
}
static void draw_keyboard(void) {
    int kw = 112, kh = 84, gap = 12, pw = 10 * kw + 9 * gap + 96, ph = 5 * (kh + gap) + 230;
    int px = (SCREEN_W - pw) / 2, py = SCREEN_H - ph - 40;
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, rgba(0x05030F, 150));
    gfx_round(px, py, pw, ph, R(28), rgb(C_SIDE));
    gfx_round_outline(px, py, pw, ph, R(28), 2, rgb(C_LINE));
    /* the text field */
    int fx = px + 48, fy = py + 36, fw = pw - 96;
    gfx_round(fx, fy, fw, 76, R(18), rgb(0x07051A));
    gfx_round_outline(fx, fy, fw, 76, R(18), 2, rgb(C_ACCENT));
    int tw = query[0] ? gfx_text(F_SEMI, 32, query, fx + 28, fy + 18, rgb(C_TEXT), 0, fw - 260) : 0;
    if (!query[0]) gfx_text(F_REG, 28, "Search apps …", fx + 28, fy + 21, rgb(C_MUTED), 0, 0);
    if (fmodf((float)plat_now(), 1.0f) < 0.55f) gfx_rect(fx + 30 + tw, fy + 18, 4, 40, rgb(C_ACCENT));
    char res[32]; snprintf(res, sizeof res, "%d result%s", napps_list, napps_list == 1 ? "" : "s");
    if (view == V_APPS) gfx_text(F_REG, 22, res, fx + fw - 24, fy + 25, rgb(C_MUTED), 2, 0);
    /* the keys */
    int ky = fy + 112;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) {
            int x = px + 48 + c * (kw + gap), y = ky + r * (kh + gap);
            bool on = kb_r == r && kb_c == c;
            gfx_round(x, y, kw, kh, R(16), rgb(on ? C_ACCENT : C_CARD));
            char ch[2] = {KB_ROWS[r][c], 0};
            gfx_text(F_SEMI, 34, ch, x + kw / 2, y + 20, rgb(on ? C_BG : C_TEXT), 1, 0);
        }
    static const char* wide[3] = {"Space", "Delete", "Search"};
    int ww = (10 * kw + 9 * gap - 2 * gap) / 3;
    for (int i = 0; i < 3; i++) {
        int x = px + 48 + i * (ww + gap), y = ky + 4 * (kh + gap);
        bool on = kb_r == 4 && kb_c == i;
        gfx_round(x, y, ww, kh, R(16), rgb(on ? C_ACCENT : i == 2 ? C_CARD2 : C_CARD));
        gfx_text(F_SEMI, 28, wide[i], x + ww / 2, y + 24, rgb(on ? C_BG : i == 2 ? C_ACCENT : C_TEXT), 1, 0);
    }
    /* hints */
    static const char* hint[] = {"Type", "Delete", "Space", "Search", "Cancel"};
    static const int sym[] = {0, 2, 1, -1, 3};
    int hx = px + 48, hy = py + ph - 52;
    for (int i = 0; i < 5; i++) {
        if (sym[i] >= 0) { gfx_button(sym[i], hx + 16, hy + 14, 16, rgb(C_CARD2)); hx += 44; }
        else { int ow = gfx_text_w(F_SEMI, 18, "OPTIONS") + 20; gfx_round(hx, hy, ow, 30, R(8), rgb(C_CARD2)); gfx_text(F_SEMI, 18, "OPTIONS", hx + ow / 2, hy + 4, rgb(C_MUTED), 1, 0); hx += ow + 12; }
        hx += gfx_text(F_SEMI, 21, hint[i], hx, hy + 2, rgb(C_DIM), 0, 0) + 40;
    }
}

/* uninstall: the Library row waiting for confirmation, or -1 */
static int un_ask = -1;
static void ask_uninstall(int row) {
    if (row < 0 || row >= nlib) return;
    if (!strcmp(lib[row].id, OS_TITLE_ID)) { show_toast("RocketStore cannot uninstall itself"); return; }
    if (un_running || (job.running && job.app == lib[row].app)) { show_toast("Busy, try again in a moment"); return; }
    un_ask = row;
}
static int lib_row_of(int app) {
    for (int i = 0; i < nlib; i++) if (lib[i].app == app) return i;
    return -1;
}
static void start_self_update(void) {
    plat_log("self-update to %s started", self_app >= 0 ? apps[self_app].release : "?");
    if (self_app < 0) return;
    enqueue(self_app);
    detail = self_app;
    show_toast("Updating RocketStore …");
}

static void draw_update(void) {
    App* a = &apps[self_app];
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, rgba(0x05030F, 190));
    load_changelog(self_app);
    bool notes = cl_state == 2 && cl_text[0] && !strcmp(cl_id, a->id);
    int w = 900, h = notes ? 430 : 330, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfx_round(x, y, w, h, R(28), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(28), 2, rgb(C_ACCENT));
    char t[200]; snprintf(t, sizeof t, "RocketStore %s is available", a->release);
    gfx_text(F_DISPLAY, 38, t, x + 56, y + 48, rgb(C_TEXT), 0, w - 112);
    if (notes) wrap_text(F_REG, 22, cl_text, x + 56, y + 120, w - 112, 4, 32, rgb(C_DIM));
    int bw = gfx_text_w(F_BOLD, 24, "Update") + 96;
    gfx_round(x + 56, y + h - 108, bw, 68, R(18), rgb(C_ACCENT));
    gfx_text(F_BOLD, 24, "Update", x + 56 + bw / 2, y + h - 88, rgb(0x120E33), 1, 0);
    gfx_button(0, x + 56 + bw + 44, y + h - 74, 20, rgb(C_CARD2));
    gfx_button(3, x + w - 160, y + h - 74, 20, rgb(C_CARD2));
    gfx_text(F_SEMI, 22, "Later", x + w - 56, y + h - 88, rgb(C_DIM), 2, 0);
}

static void draw_self_saved(void) {
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, rgba(0x05030F, 190));
    int w = 1000, h = 470, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfx_round(x, y, w, h, R(28), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(28), 2, rgb(C_ACCENT));
    gfx_text(F_DISPLAY, 38, "Update downloaded", x + 56, y + 48, rgb(C_TEXT), 0, w - 112);
    gfx_text(F_REG, 22, "Saved and checked:", x + 56, y + 116, rgb(C_DIM), 0, w - 112);
    gfx_text(F_BOLD, 24, self_saved, x + 56, y + 150, rgb(C_ACCENT), 0, w - 112);
    gfx_text(F_REG, 22, "To install it, close RocketStore and open:", x + 56, y + 208, rgb(C_DIM), 0, w - 112);
    gfx_text(F_BOLD, 24, "GoldHEN menu  >  Debug Settings  >  Package Installer", x + 56, y + 242, rgb(C_TEXT), 0, w - 112);
    gfx_text(F_REG, 22, "Then pick the package above and start RocketStore again.", x + 56, y + 290, rgb(C_DIM), 0, w - 112);
    int bw = gfx_text_w(F_BOLD, 24, "OK") + 120;
    gfx_round(x + 56, y + h - 108, bw, 68, R(18), rgb(C_ACCENT));
    gfx_text(F_BOLD, 24, "OK", x + 56 + bw / 2, y + h - 88, rgb(0x120E33), 1, 0);
    gfx_button(0, x + 56 + bw + 44, y + h - 74, 20, rgb(C_CARD2));
}

static void draw_uninstall(void) {
    LibRow* r = &lib[un_ask];
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, rgba(0x05030F, 190));
    int w = 900, h = 330, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfx_round(x, y, w, h, R(28), rgb(C_SIDE));
    gfx_round_outline(x, y, w, h, R(28), 2, rgb(C_WARN));
    char t[200]; snprintf(t, sizeof t, "Uninstall %s?", r->title);
    gfx_text(F_DISPLAY, 38, t, x + 56, y + 48, rgb(C_TEXT), 0, w - 112);
    snprintf(t, sizeof t, "%s  ·  version %s", r->id, r->ver);
    gfx_text(F_REG, 22, t, x + 56, y + 112, rgb(C_MUTED), 0, w - 112);
    gfx_text(F_REG, 22, "The app is removed from your PS4. You can install it again from the store.", x + 56, y + 156, rgb(C_DIM), 0, w - 112);
    int bw = gfx_text_w(F_BOLD, 24, "Uninstall") + 96;
    gfx_round(x + 56, y + h - 108, bw, 68, R(18), rgb(C_WARN));
    gfx_text(F_BOLD, 24, "Uninstall", x + 56 + bw / 2, y + h - 88, rgb(0x120E33), 1, 0);
    gfx_button(0, x + 56 + bw + 44, y + h - 74, 20, rgb(C_CARD2));
    gfx_button(3, x + w - 160, y + h - 74, 20, rgb(C_CARD2));
    gfx_text(F_SEMI, 22, "Cancel", x + w - 56, y + h - 88, rgb(C_DIM), 2, 0);
}

static int selected_app(void) {
    if (view == V_APPS && !chips_focus && sel[V_APPS] < napps_list) return apps_list[sel[V_APPS]];
    if (view == V_LIBRARY && sel[V_LIBRARY] < nlib_list) return lib[lib_list[sel[V_LIBRARY]]].app;
    if (view == V_DISCOVER) {
        int r = sel[V_DISCOVER] >> 8, c = sel[V_DISCOVER] & 255, k = 0;
        for (int i = 0; i < NROWS; i++) { if (!nrow_d[i]) continue; if (k == r) return c < nrow_d[i] ? rows_d[i][c] : -1; k++; }
    }
    return -1;
}

static void install_pressed(int app) {
    if (app < 0) return;
    App* a = &apps[app];
    if (!is_verified(a) && !confirm_unverified) { confirm_unverified = 1; if (detail < 0) detail = app; return; }
    confirm_unverified = 0;
    if (job.running) { enqueue(app); show_toast("Added to the queue"); }
    else start_job(app);
}

static void move(int dx, int dy) {
    if (view == V_SETTINGS) {
        if (dy) { sel[V_SETTINGS] += dy; if (sel[V_SETTINGS] < 0) sel[V_SETTINGS] = 0; if (sel[V_SETTINGS] >= S_COUNT) sel[V_SETTINGS] = S_COUNT - 1; }
        else change_setting(sel[V_SETTINGS], dx);
        return;
    }
    if (view == V_DISCOVER) {
        int rows = 0, len[NROWS];
        for (int i = 0; i < NROWS; i++) if (nrow_d[i]) len[rows++] = nrow_d[i];
        if (!rows) return;
        int r = sel[V_DISCOVER] >> 8, c = sel[V_DISCOVER] & 255;
        r += dy; if (r < 0) r = 0; if (r >= rows) r = rows - 1;
        c += dx; if (c < 0) c = 0; if (c >= len[r]) c = len[r] - 1;
        sel[V_DISCOVER] = (r << 8) | c;
        return;
    }
    if (view == V_APPS && (chips_focus || (dy < 0 && sel[V_APPS] < 6))) {
        if (!chips_focus) { chips_focus = true; return; }
        if (dy > 0) { if (napps_list) chips_focus = false; return; }
        if (dx) {
            cat_sel = (cat_sel + dx + NCATS) % NCATS;
            rebuild_views();
            sel[V_APPS] = 0; scroll_target[V_APPS] = 0;
        }
        return;
    }
    int n = view == V_APPS ? napps_list : nlib_list;
    if (!n) return;
    int s = sel[view] + (view == V_LIBRARY ? dy : dx + dy * 6);
    if (s < 0) s = 0;
    if (s >= n) s = n - 1;
    sel[view] = s;
}

static void button(int b) {
    if (sys_typing) return; /* the system keyboard has the controller */
    if (un_ask >= 0) {
        if (b == PAD_CROSS) {
            snprintf(un_id, sizeof un_id, "%s", lib[un_ask].id);
            snprintf(un_title, sizeof un_title, "%s", lib[un_ask].title);
            un_running = 1; detail = -1;
            pthread_t th; pthread_create(&th, NULL, uninstall_run, NULL); pthread_detach(th);
            show_toast("Uninstalling …");
            un_ask = -1;
        } else if (b == PAD_CIRCLE) un_ask = -1;
        return;
    }
    if (self_saved[0]) {
        if (b == PAD_CROSS || b == PAD_CIRCLE) self_saved[0] = 0;
        return;
    }
    if (update_ask) {
        if (b == PAD_CROSS) { update_ask = false; start_self_update(); }
        else if (b == PAD_CIRCLE) update_ask = false;
        return;
    }
    if (kb_open) { kb_button(b); return; }
    if (view == V_BOOT) {
        if (b == PAD_CROSS && load_stage == 3) { view = V_DISCOVER; rebuild_views(); update_ask = self_app >= 0; }
        else if (b == PAD_CROSS && load_stage < 0) { load_stage = 0; pthread_t th; pthread_create(&th, NULL, loader, NULL); }
        return;
    }
    if (detail >= 0) {
        if (b == PAD_CIRCLE) { detail = -1; confirm_unverified = 0; if (!job.running) say_count = 0; }
        else if (b == PAD_CROSS || b == PAD_TRIANGLE) install_pressed(detail);
        else if (b == PAD_SQUARE && job.running && job.app == detail) { job_cancel = 1; plat_log("cancel pressed"); }
        else if (b == PAD_SQUARE && apps[detail].state != ST_GET) ask_uninstall(lib_row_of(detail));
        return;
    }
    switch (b) {
    case PAD_L1: view = view == V_DISCOVER ? V_SETTINGS : view - 1; break;
    case PAD_R1: view = view == V_SETTINGS ? V_DISCOVER : view + 1; break;
    case PAD_UP: move(0, -1); break;
    case PAD_DOWN: move(0, 1); break;
    case PAD_LEFT: move(-1, 0); break;
    case PAD_RIGHT: move(1, 0); break;
    case PAD_CROSS:
        if (view == V_SETTINGS) { if (sel[V_SETTINGS] == S_ABOUT) start_self_update(); else change_setting(sel[V_SETTINGS], 1); break; }
        if (view == V_APPS && chips_focus) { if (napps_list) chips_focus = false; break; }
        { int a = selected_app(); if (a >= 0) { detail = a; confirm_unverified = 0; } }
        break;
    case PAD_TRIANGLE:
        if (view == V_LIBRARY) {
            int n = 0;
            for (int i = 0; i < napps; i++) if (apps[i].state == ST_UPDATE && is_verified(&apps[i])) { enqueue(i); n++; }
            char m[64]; snprintf(m, sizeof m, n ? "%d update%s queued" : "Everything is up to date", n, n == 1 ? "" : "s");
            show_toast(m);
        } else if (view != V_SETTINGS) install_pressed(selected_app());
        break;
    case PAD_OPTIONS:
        if (view == V_LIBRARY && sel[V_LIBRARY] < nlib_list) ask_uninstall(lib_list[sel[V_LIBRARY]]);
        break;
    case PAD_SQUARE:
        if (view == V_DISCOVER) view = V_APPS;
        if (view == V_APPS || view == V_LIBRARY) open_keyboard();
        break;
    case PAD_CIRCLE:
        if (query[0] && (view == V_APPS || view == V_LIBRARY)) {
            query[0] = 0;
            rebuild_views();
            sel[V_APPS] = sel[V_LIBRARY] = 0; scroll_target[V_APPS] = scroll_target[V_LIBRARY] = 0;
        }
        break;
    }
}
