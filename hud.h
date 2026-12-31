/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The live card of the air unit's readings: pixels only, so test/hud_draw.c can draw it on a PC.
 * Font format and text drawing are those of ramiss_bookmark_recording's card.h (same author). */
#ifndef F4_HUD_H
#define F4_HUD_H
#include "kbps.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HUD_W 500
#define HUD_H 571
#define HUD_HIST 60

typedef struct { int h, n, adv[96]; const uint8_t *cell[96]; } hud_font;      /* BMF1, from ' ' */
typedef struct {
    int cpu, temp, mem[2], data[2], rec[2];     /* %, C, {free, total} MB; -1 / total 0 = unknown */
    int rtt, lost, rate10;                      /* ms, % of questions unanswered, readings per 10 s */
    int rmin, rmax, out, back;                  /* fastest and slowest round trip, ms; bytes/s from and to the air unit; -1 = unknown */
    int cap;                                    /* what the radio offers the video, kbit/s */
    int lim, mode;                              /* bytes/s our messages may use now (0 = unknown); the O4's budget.h: 0 normal, 1 careful, 2 only urgent */
    int used;                                   /* % of the limit used over the last 10 s, -1 = unknown */
    int share, need, need_bps, used_bps, room_bps; char by[25];                /* what the user allows, %; what a mod needs, 0 = enough */
    char limits[64]; int testing;               /* the speed test's last line; it runs */
    int model, gyro;                            /* DJI's numbers: 5305 = O4 Air Unit Pro, 530 = O4 Air Unit, 0 = unknown; kind of gyro chip, 0 = unknown */
    char gyro_chip[20];                         /* its name, empty = unknown */
    int low;                                    /* 1 = low power mode, as DJI says on the air unit (AU Stats 0.4.0 or newer) */
    int recording; char file[128];
    int n; uint8_t h_cpu[HUD_HIST]; uint16_t h_rtt[HUD_HIST]; int h_out[HUD_HIST], h_cap[HUD_HIST];     /* oldest first */
} hud_in;
typedef struct { uint32_t card, edge, text, muted, accent, warn, bad; } hud_colors;

static inline int hud_font_load(hud_font *f, const uint8_t *b, size_t len) {
    if (len < 12 || memcmp(b, "BMF1", 4)) return -1;
    f->h = b[4] | b[5] << 8; f->n = b[10] | b[11] << 8; if ((b[8] | b[9] << 8) != 32 || f->n < 1 || f->n > 96 || f->h < 1 || f->h > 200) return -1;
    size_t at = 12 + 2 * (size_t)f->n; if (at > len) return -1;
    for (int i = 0; i < f->n; i++) { f->adv[i] = b[12 + 2 * i] | b[13 + 2 * i] << 8; f->cell[i] = b + at; at += (size_t)f->adv[i] * f->h; if (at > len) return -1; }
    return 0;
}
static inline uint32_t hud_pre(uint32_t c, unsigned cov) { uint32_t a = ((c >> 24) * cov + 127) / 255; return a << 24 | (((c >> 16) & 255) * a + 127) / 255 << 16 | (((c >> 8) & 255) * a + 127) / 255 << 8 | ((c & 255) * a + 127) / 255; }
static inline uint32_t hud_over(uint32_t d, uint32_t s) { uint32_t ia = 255 - (s >> 24), o = 0; for (int k = 0; k < 32; k += 8) { uint32_t c = ((s >> k) & 255) + (((d >> k) & 255) * ia + 127) / 255; o |= (c > 255 ? 255 : c) << k; } return o; }
static inline void hud_px(uint32_t *p, int x, int y, uint32_t c, unsigned cov) { if (x >= 0 && y >= 0 && x < HUD_W && y < HUD_H) p[y * HUD_W + x] = hud_over(p[y * HUD_W + x], hud_pre(c, cov)); }
static inline void hud_rect(uint32_t *p, int x, int y, int w, int h, uint32_t c) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) hud_px(p, x + i, y + j, c, 255); }
static inline int hud_glyph(const hud_font *f, char c) { int i = (unsigned char)c - 32; return i >= 0 && i < f->n ? i : '?' - 32; }
static inline int hud_width(const hud_font *f, const char *s) { int w = 0; for (; *s; s++) w += f->adv[hud_glyph(f, *s)]; return w; }
static inline void hud_text(uint32_t *p, const hud_font *f, int x, int y, const char *s, uint32_t c) {
    for (; *s; s++) { int g = hud_glyph(f, *s), a = f->adv[g]; for (int r = 0; r < f->h; r++) for (int i = 0; i < a; i++) { uint8_t v = f->cell[g][r * a + i]; if (v) hud_px(p, x + i, y + r, c, v); } x += a; }
}
static inline unsigned hud_round(int x, int y, int in) {    /* coverage of the card's rounded shape */
    float r = 18.f - in, qx = fabsf(x + .5f - HUD_W / 2.f) - (HUD_W / 2.f - in - r), qy = fabsf(y + .5f - HUD_H / 2.f) - (HUD_H / 2.f - in - r), ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    float c = .5f - (sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r); return c <= 0 ? 0 : c >= 1 ? 255 : (unsigned)(c * 255 + .5f);
}
static inline void hud_size(char *o, size_t n, int mb) { if (mb >= 1000) snprintf(o, n, "%d.%d GB", mb / 1024, mb % 1024 * 10 / 1024); else snprintf(o, n, "%d MB", mb); }

/* AU Stats' text, "up=1,cpu=5,mem=168/532,...": -1, or how many of the values were there */
static inline int hud_pair(const char *t, const char *key, int v[2]) {
    size_t k = strlen(key); for (const char *q = t; q; q = (q = strchr(q, ',')) ? q + 1 : NULL) if (!strncmp(q, key, k) && q[k] == '=') { v[1] = 0; return sscanf(q + k + 1, "%d/%d", &v[0], &v[1]); }
    return 0;
}
static inline void hud_parse(hud_in *in, const char *t) {
    int v[2];
    if (hud_pair(t, "cpu", v) > 0) in->cpu = v[0];
    in->temp = hud_pair(t, "temp", v) > 0 || hud_pair(t, "chip", v) > 0 ? v[0] : -99;
    if (hud_pair(t, "mem", v) == 2) memcpy(in->mem, v, sizeof v);
    if (hud_pair(t, "data", v) == 2) memcpy(in->data, v, sizeof v);
    if (hud_pair(t, "rec", v) == 2 || hud_pair(t, "reclast", v) == 2) memcpy(in->rec, v, sizeof v);
    in->low = hud_pair(t, "lowpower", v) > 0 && v[0] == 1;
    if (hud_pair(t, "model", v) > 0) in->model = v[0];
    if (hud_pair(t, "gyro", v) > 0) in->gyro = v[0];
    const char *g = strstr(t, "gyro_chip="); if (g) { char w[20]; if (sscanf(g + 10, "%19[A-Za-z0-9-]", w) == 1) strcpy(in->gyro_chip, w); }
}
static inline const char *hud_model(int m) { return m == 5305 ? "O4 Air Unit Pro" : m == 530 ? "O4 Air Unit" : NULL; }
static inline void hud_push(hud_in *in) {      /* the newest values into the graphs */
    if (in->n == HUD_HIST) { memmove(in->h_cpu, in->h_cpu + 1, HUD_HIST - 1); memmove(in->h_rtt, in->h_rtt + 1, (HUD_HIST - 1) * sizeof *in->h_rtt); memmove(in->h_out, in->h_out + 1, (HUD_HIST - 1) * sizeof *in->h_out); memmove(in->h_cap, in->h_cap + 1, (HUD_HIST - 1) * sizeof *in->h_cap); in->n--; }
    in->h_cap[in->n] = in->cap < 0 ? 0 : in->cap;
    in->h_out[in->n] = in->out < 0 ? 0 : in->out;
    in->h_cpu[in->n] = in->cpu < 0 ? 0 : in->cpu > 100 ? 100 : in->cpu; in->h_rtt[in->n++] = in->rtt < 0 ? 0 : in->rtt > 999 ? 999 : in->rtt;
}

#define HUD_GX 292       /* graphs and bars: left edge, width */
#define HUD_GW 184
static inline void hud_graph(uint32_t *p, int y, int h, const hud_colors *c, uint32_t line, int n, int max, int (*at)(const hud_in *, int), const hud_in *in) {
    hud_rect(p, HUD_GX, y + h, HUD_GW, 1, c->edge); int last = -1;
    for (int x = 0; n > 1 && x < HUD_GW; x++) {        /* right end = now */
        float t = (float)x / (HUD_GW - 1) * (HUD_HIST - 1) - (HUD_HIST - n); if (t < 0) continue;
        int i = (int)t, k = i + 1 < n ? i + 1 : i; float v = at(in, i) + (at(in, k) - at(in, i)) * (t - i); int top = (int)(h - 1 - fminf(v / max, 1.f) * (h - 1) + .5f);
        for (int j = top; j < h; j++) hud_px(p, HUD_GX + x, y + j, line, 50);
        int a = last < 0 ? top : last < top ? last : top, b = last < 0 ? top : last > top ? last : top;
        for (int j = a; j <= b + 1; j++) hud_px(p, HUD_GX + x, y + j, line, 255);
        last = top;
    }
}
static inline void hud_bar(uint32_t *p, int y, const hud_colors *c, const int v[2]) {
    int used = v[1] > 0 ? (int)((long long)(v[1] - v[0]) * HUD_GW / v[1]) : 0; uint32_t col = used > HUD_GW * 9 / 10 ? c->bad : used > HUD_GW * 3 / 4 ? c->warn : c->accent;
    hud_rect(p, HUD_GX, y, HUD_GW, 10, c->edge); hud_rect(p, HUD_GX, y, used, 10, col);
}
static inline int hud_at_cpu(const hud_in *i, int k) { return i->h_cpu[k]; }
static inline int hud_at_cap(const hud_in *i, int k) { return i->h_cap[k]; }
static inline int hud_at_out(const hud_in *i, int k) { return i->h_out[k]; }
#define hud_rate kbps
/* A line of the speed test (the O4's mods/link/src/speed.h) as text for the card: 1 = runs, 0 = over, -1 = not one */
static inline int hud_speed(char *o, size_t n, const char *t) {
    int i, of, size, aim, sent, kbs, rtt, out, top, back, many, quick, stop; char g;
    if (!strncmp(t, "refused=", 8)) { snprintf(o, n, "No speed test: %.40s", t + 8); return 0; }
    if (sscanf(t, "step=%d/%d,g=%c,size=%d,aim=%d,sent=%d,kbs=%d,rtt=%d", &i, &of, &g, &size, &aim, &sent, &kbs, &rtt) == 8) { if (g == 'v') snprintf(o, n, "Test %d/%d: no load, %d ms", i, of, rtt < 0 ? 0 : (rtt + 5) / 10); else snprintf(o, n, "Test %d/%d: %d kbps %s, %d ms", i, of, kbs * 8, g == 'b' ? "back" : "out", rtt < 0 ? 0 : (rtt + 5) / 10); return 1; }
    if (sscanf(t, "done=1,out=%d,top=%d,back=%d,many=%d,quick=%d,stopped=%d", &out, &top, &back, &many, &quick, &stop) != 6) return -1;
    snprintf(o, n, stop ? "Speed test stopped: link too weak" : "Fastest: %d%s kbps out, %d back", out * 8, top ? "+" : "", back * 8); return 0;
}
static inline int hud_at_rtt(const hud_in *i, int k) { return i->h_rtt[k]; }

/* The small card: what the air unit really sends, of what it may send now. Drawn into the corner of the same buffer, HUD_W pixels a line */
#define HUD_MW 200
#define HUD_MH 36
static inline int hud_mini_x(int at, int screen) { return (screen - HUD_MW) * (at < 0 ? 0 : at > 100 ? 100 : at) / 100; }      /* at: the slider, 0 to 100 */
static inline void hud_mini(uint32_t *p, const hud_in *in, const hud_colors *c, const hud_font *small) {
    char s[32]; const float r = 10;
    for (int y = 0; y < HUD_MH; y++) for (int x = 0; x < HUD_MW; x++) {
        float ox = fmaxf(fabsf(x + .5f - HUD_MW / 2.f) - (HUD_MW / 2.f - r), 0), oy = fmaxf(fabsf(y + .5f - HUD_MH / 2.f) - (HUD_MH / 2.f - r), 0), v = .5f - (sqrtf(ox * ox + oy * oy) - r);
        p[y * HUD_W + x] = hud_pre(c->card, v <= 0 ? 0 : v >= 1 ? 255 : (unsigned)(v * 255 + .5f));
    }
    if (in->out >= 0 && in->lim > 0) kbps_of(s, sizeof s, in->out, in->lim); else if (in->out >= 0) hud_rate(s, sizeof s, in->out); else strcpy(s, "-");
    hud_text(p, small, (HUD_MW - hud_width(small, s)) / 2, (HUD_MH - small->h) / 2, s, in->mode || in->need ? c->warn : c->text);
}
static inline void hud_draw(uint32_t *p, const hud_in *in, const hud_colors *c, const hud_font *big, const hud_font *small) {
    char s[80]; int y;
    for (y = 0; y < HUD_H; y++) for (int x = 0; x < HUD_W; x++) {
        unsigned o = hud_round(x, y, 0), i = o ? hud_round(x, y, 2) : 0;
        p[y * HUD_W + x] = o ? hud_over(hud_pre(c->edge, o * (255 - i) / 255), hud_pre(c->card, i)) : 0;
    }
#define ROW(n) (50 + (n) * 45)
#define CAP(n, t) hud_text(p, small, 24, ROW(n) + 9, t, c->muted)
#define VAL(n, col) hud_text(p, big, 124, ROW(n), s, col)
    hud_text(p, small, 24, 15, "Air Unit Comms", c->accent);
    if (in->lim > 0) { char r[24]; kbps(r, sizeof r, in->lim); snprintf(s, sizeof s, "allowed %s (%d%%)", r, in->share); } else snprintf(s, sizeof s, "live, %d.%d/s", in->rate10 / 10, in->rate10 % 10);
    hud_text(p, small, HUD_W - 24 - hud_width(small, s), 15, s, in->lim > 0 && in->mode ? c->warn : c->muted);

    CAP(0, "CPU"); if (in->cpu >= 0) snprintf(s, sizeof s, in->temp > -50 ? "%d%%  %dC" : "%d%%", in->cpu, in->temp); else strcpy(s, "-");
    VAL(0, c->text); hud_graph(p, ROW(0) + 5, 32, c, in->cpu > 85 ? c->warn : c->accent, in->n, 100, hud_at_cpu, in);
    CAP(1, "Delay"); if (in->rtt >= 0) snprintf(s, sizeof s, "%d ms", in->rtt); else strcpy(s, "-");
    { int max = 50; for (int i = 0; i < in->n; i++) if (in->h_rtt[i] > max) max = in->h_rtt[i];
      VAL(1, in->lost > 5 ? c->warn : c->text); hud_graph(p, ROW(1) + 5, 32, c, in->lost > 5 ? c->warn : c->accent, in->n, max, hud_at_rtt, in); }
    if (in->rtt >= 0 && in->rmax >= 0) { int w = 124 + hud_width(big, s) + 8; snprintf(s, sizeof s, "%d-%d", in->rmin, in->rmax); if (w + hud_width(small, s) < HUD_GX - 4) hud_text(p, small, w, ROW(1) + 9, s, c->muted); }
    CAP(2, "Data"); if (in->out >= 0) hud_rate(s, sizeof s, in->out); else strcpy(s, "-");
    { int max = 4096; for (int i = 0; i < in->n; i++) if (in->h_out[i] > max) max = in->h_out[i];
      VAL(2, c->text); hud_graph(p, ROW(2) + 5, 32, c, c->accent, in->n, max, hud_at_out, in); }
    CAP(3, "Radio"); if (in->cap >= 0) snprintf(s, sizeof s, "%d.%d Mbps", in->cap / 1000, in->cap % 1000 / 100); else strcpy(s, "-");
    { int max = 10000; for (int i = 0; i < in->n; i++) if (in->h_cap[i] > max) max = in->h_cap[i];
      uint32_t k = in->cap >= 0 && in->cap < 3000 ? c->warn : c->accent; VAL(3, c->text); hud_graph(p, ROW(3) + 5, 32, c, k, in->n, max, hud_at_cap, in); }
    static const char *const cap[3] = { "Memory", "Apps", "Video" }; const int *v[3] = { in->mem, in->data, in->rec };
    for (int i = 0; i < 3; i++) {
        CAP(4 + i, cap[i]); if (v[i][1] > 0) { char f[24]; hud_size(f, sizeof f, v[i][0]); snprintf(s, sizeof s, "%s", f); hud_bar(p, ROW(4 + i) + 17, c, v[i]); } else strcpy(s, "-");
        VAL(4 + i, c->text); if (v[i][1] > 0) hud_text(p, small, 124 + hud_width(big, s) + 8, ROW(4 + i) + 9, "free", c->muted);
    }
#define LINE_(dy, t) hud_text(p, small, 24, ROW(7) + (dy), t, c->muted); hud_text(p, small, 124, ROW(7) + (dy), s, c->text)
    if (hud_model(in->model)) strcpy(s, hud_model(in->model)); else if (in->model > 0) snprintf(s, sizeof s, "za%d", in->model); else strcpy(s, "-");
    LINE_(8, "Unit");
    if (*in->gyro_chip) strcpy(s, in->gyro_chip); else if (in->gyro > 0) snprintf(s, sizeof s, "Type %d", in->gyro); else strcpy(s, "-");
    LINE_(37, "Gyro");
    y = ROW(7) + 66; if (in->mode == 2 && !in->testing) hud_text(p, small, 24, y + 29, "Weak link: video first, urgent only", c->warn);
    else if (in->need && !in->testing) { char r[24]; kbps(r, sizeof r, in->need_bps); if (in->need_bps > 0) snprintf(s, sizeof s, "%s needs %s: set %d%%", in->by, r, in->need); else snprintf(s, sizeof s, "%s needs more: set %d%%", in->by, in->need); hud_text(p, small, 24, y + 29, s, c->warn); }
    else if (*in->limits) hud_text(p, small, 24, y + 29, in->limits, in->testing ? c->warn : c->text);
    else { if (in->used >= 0) { char r[24], q[24]; kbps(r, sizeof r, in->used_bps); kbps(q, sizeof q, in->room_bps); snprintf(s, sizeof s, "Using %s of %s allowable", r, q); } else strcpy(s, "Using: -"); hud_text(p, small, 24, y + 29, s, in->used > 90 ? c->warn : c->muted); }
    if (in->low) hud_text(p, small, 24, y + 62, "Bandwidth allotment will increase", c->muted), hud_text(p, small, 24, y + 90, "greatly once at full power.", c->muted);
    if (in->recording && *in->file) {
        for (int j = -8; j <= 8; j++) for (int i = -8; i <= 8; i++) { float d = 7.5f - sqrtf((float)(i * i + j * j)); if (d > 0) hud_px(p, 32 + i, y + 14 + j, c->bad, d >= 1 ? 255 : (unsigned)(d * 255)); }
        const char *f = strrchr(in->file, '/'); f = f ? f + 1 : in->file; hud_text(p, small, 50, y, f, c->text);
    } else hud_text(p, small, 24, y, "Not recording", c->muted);
#undef ROW
#undef CAP
#undef VAL
#undef LINE_
}
#endif
