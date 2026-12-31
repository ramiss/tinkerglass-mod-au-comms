/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The camera's gyro on the goggles, for any mod there. Header only, beside f4link.h:
 *   static int fd = -1; static f4link_msg m; static au_gyro g;           keep all three from message to message
 *   for (;;) if (au_gyro_next(&fd, "my_mod", &m, &g, 100)) { g.s[g.n - 1].q ... }
 * It runs as long as somebody listens; nothing has to be asked for again.
 * Every 5 ms comes a message with 5 orientations, 1 ms apart, oldest first (with little bandwidth: only the newest one, or fewer
 * messages: look at n and t_us). Orientation as the motion chip gives it: the unit quaternion w, x, y, z of the camera.
 * Some never arrive: read too late on the O4, no room, or lost on the radio. g.gap says how many are missing, in front of which one.
 * On the radio: 2:u8 n:u8 step:u16 | frame:u32 | frame started, us before the newest one:i32 | number:u16 | n times 8 bytes
 * step: us between two orientations. number: of the chip's messages, one every 5 ms, also those we did not get or did not send */
#ifndef AU_GYRO_H
#define AU_GYRO_H
#include "f4link.h"
#include <math.h>
#include <unistd.h>
#define AU_GYRO_MAX 16
#define AU_GYRO_HDR 14
#define AU_GYRO_BEAT 5000        /* us between two messages of the chip */
#define AU_GYRO_NONE INT32_MIN
typedef struct { int64_t t_us; float q[4]; } au_gyro_step;      /* t_us: CLOCK_BOOTTIME of the goggles; 0 = not known yet */
typedef struct {
    f4live live;                         /* how long it took, and how sure the times are */
    uint32_t frame; int64_t frame_us;    /* the camera's video frame, and when its picture began; 0 = no picture */
    int n; au_gyro_step s[AU_GYRO_MAX];
    int step_us;                         /* the time between two orientations: 1000, with little room 5000 or 20000 */
    int gap;                             /* orientations missing right before s[0], step_us apart; -1 = this message is older than the last one */
    uint32_t missed;                     /* all of them so far, since this program listens */
    uint16_t number; uint8_t begun;      /* for au_gyro_read() */
} au_gyro;

/* The biggest of the four is left out: it follows from the others. 20 bits each, finer than 0.0002 degrees */
static inline uint64_t au_gyro_pack(const float q[4]) {
    int b = 0; for (int i = 1; i < 4; i++) if (fabsf(q[i]) > fabsf(q[b])) b = i;
    uint64_t v = (uint64_t)b; int at = 2; for (int i = 0; i < 4; i++) if (i != b) { double x = (q[b] < 0 ? -(double)q[i] : (double)q[i]) * 1.4142135623730951; if (!(x > -1)) x = -1; if (x > 1) x = 1; v |= (uint64_t)((int64_t)lrint(x * 524287) & 0xfffff) << at; at += 20; }
    return v;
}
static inline void au_gyro_unpack(uint64_t v, float q[4]) {
    int b = (int)(v & 3), at = 2; double r = 1; for (int i = 0; i < 4; i++) if (i != b) { int32_t k = (int32_t)(v >> at & 0xfffff); if (k & 0x80000) k -= 0x100000; double x = k / 524287.0 / 1.4142135623730951; q[i] = (float)x; r -= x * x; at += 20; }
    q[b] = (float)sqrt(r > 0 ? r : 0);
}
/* 1 = it was one */
static inline int au_gyro_read(const f4link_msg *m, au_gyro *g) {
    int n; const uint8_t *d = f4link_is(m, "au_gyro") ? f4link_live(m, &g->live, &n) : NULL; uint16_t step; int32_t ago; if (!d || n < AU_GYRO_HDR || d[0] != 2 || d[1] < 1 || d[1] > AU_GYRO_MAX || n != AU_GYRO_HDR + 8 * d[1]) return 0;
    uint16_t num; memcpy(&num, d + 12, 2); if (g->begun && num == g->number) return 0;      /* the same one twice */
    g->n = d[1]; memcpy(&step, d + 2, 2); memcpy(&g->frame, d + 4, 4); memcpy(&ago, d + 8, 4); g->frame_us = ago == AU_GYRO_NONE || !g->live.t_us ? 0 : g->live.t_us - ago;
    g->step_us = step; int each = g->n > 1 || step < AU_GYRO_BEAT ? 1 : step / AU_GYRO_BEAT; uint16_t on = (uint16_t)(num - g->number); g->gap = 0;
    if (!g->begun) g->begun = 1; else if (on > 65535 - 100) { g->gap = -1; g->missed -= g->missed < (uint32_t)g->n ? g->missed : (uint32_t)g->n; } else if (on > each) { g->gap = (on / each - 1) * g->n; g->missed += (uint32_t)g->gap; }
    if (g->gap >= 0) g->number = num;
    for (int i = 0; i < g->n; i++) {
        uint64_t v; memcpy(&v, d + AU_GYRO_HDR + 8 * i, 8); au_gyro_step *s = &g->s[i]; au_gyro_unpack(v, s->q); s->t_us = g->live.t_us ? g->live.t_us - (int64_t)step * (g->n - 1 - i) : 0;
        if (i) { float dot = 0; for (int k = 0; k < 4; k++) dot += s->q[k] * s[-1].q[k]; if (dot < 0) for (int k = 0; k < 4; k++) s->q[k] = -s->q[k]; }      /* q and -q are the same: no jumps */
    }
    return 1;
}
/* All in one, for a program or thread in the background: opens the way in, listens, and does so again by itself when AU Comms was
 * restarted. Start with fd = -1. 1 = there is a new message in g; 0 = none within wait_ms: just call it again. Whatever is on the screen,
 * menu, page or card, does not matter. Closing fd ends it; the O4 stops sending when nobody listens any more */
static inline int au_gyro_next(int *fd, const char *my_mod, f4link_msg *m, au_gyro *g, int wait_ms) {
    if (*fd < 0) { if ((*fd = f4link_open(my_mod)) < 0) { usleep((useconds_t)(wait_ms > 200 ? 200 : wait_ms) * 1000); return 0; } f4link_listen(*fd, "au_gyro"); }
    int r = f4link_recv(*fd, m, wait_ms); if (r < 0) { close(*fd); *fd = -1; return 0; }
    return r == 1 && au_gyro_read(m, g);
}
/* turning speed between two orientations dt_us apart, about the camera's own axes, in radians per second */
static inline void au_gyro_rate(const float a[4], const float b[4], int64_t dt_us, float r[3]) {
    float w = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], k = (w < 0 ? -2e6f : 2e6f) / (float)(dt_us > 0 ? dt_us : 1);
    r[0] = k * (a[0] * b[1] - a[1] * b[0] - a[2] * b[3] + a[3] * b[2]); r[1] = k * (a[0] * b[2] + a[1] * b[3] - a[2] * b[0] - a[3] * b[1]); r[2] = k * (a[0] * b[3] - a[1] * b[2] + a[2] * b[1] - a[3] * b[0]);
}
/* A delay that never changes. Keep one au_gyro_track, give it every message, and ask for the orientation AU_GYRO_DELAY ago:
 *   static au_gyro_track k;   au_gyro_add(&k, &g);   ...   au_gyro_at(&k, now - AU_GYRO_DELAY, q, &ahead)
 * Full power mode only: low power mode is not low latency, take 25 ms or more there.
 * 7 ms is a little more than a message usually takes (4 to 6 ms in full power mode). A message brings 5 ms of data, so just before the
 * next one the newest is about 10 ms old: the few ms missing are predicted, as if the camera went on turning as it did in the last
 * 4 ms. On a hand-held recording that was wrong by 0.02 degrees when 6 ms ahead (99 of 100 when turning fast: 0.2). */
#define AU_GYRO_DELAY 7000       /* us */
#define AU_GYRO_AHEAD 20000      /* us: further ahead nothing is predicted */
#define AU_GYRO_KEEP 64
typedef struct { au_gyro_step r[AU_GYRO_KEEP]; unsigned n; } au_gyro_track;
static inline void au_gyro_add(au_gyro_track *k, const au_gyro *g) {
    for (int i = 0; i < g->n; i++) { if (!g->s[i].t_us) continue; if (k->n && g->s[i].t_us <= k->r[(k->n - 1) % AU_GYRO_KEEP].t_us) { if (k->r[(k->n - 1) % AU_GYRO_KEEP].t_us - g->s[i].t_us < 1000000) continue; k->n = 0; } k->r[k->n++ % AU_GYRO_KEEP] = g->s[i]; }
}
/* from a to b, f = 0 to 1; beyond 1: on in the same way */
static inline void au_gyro_mix(const float a[4], const float b[4], double f, float q[4]) {
    double w = 0, l = 0, s, x, y; for (int i = 0; i < 4; i++) w += (double)a[i] * b[i];
    s = w < 0 ? -1 : 1; w *= s; if (w > .9999999) { x = 1 - f; y = f; } else { double o = acos(w); x = sin((1 - f) * o) / sin(o); y = sin(f * o) / sin(o); }
    for (int i = 0; i < 4; i++) { q[i] = (float)(x * a[i] + y * s * b[i]); l += (double)q[i] * q[i]; }
    l = sqrt(l); for (int i = 0; i < 4; i++) q[i] = (float)(q[i] / l);
}
/* the orientation at the time t (us, CLOCK_BOOTTIME). 1 = measured; 2 = predicted, *ahead us beyond the newest reading; 0 = not known: too
 * long ago, or nothing came for AU_GYRO_AHEAD. ahead may be NULL */
static inline int au_gyro_at(const au_gyro_track *k, int64_t t, float q[4], int *ahead) {
    unsigned have = k->n < AU_GYRO_KEEP ? k->n : AU_GYRO_KEEP; if (ahead) *ahead = 0; if (have < 2) return 0;
    const au_gyro_step *z = &k->r[(k->n - 1) % AU_GYRO_KEEP], *a = z, *b = z;
    if (t > z->t_us) {
        if (t - z->t_us > AU_GYRO_AHEAD) return 0;
        for (unsigned i = 2; i <= have && z->t_us - a->t_us < 4000; i++) a = &k->r[(k->n - i) % AU_GYRO_KEEP];
        if (z->t_us - a->t_us > 50000) return 0;
        au_gyro_mix(a->q, z->q, (double)(t - a->t_us) / (double)(z->t_us - a->t_us), q); if (ahead) *ahead = (int)(t - z->t_us); return 2;
    }
    for (unsigned i = 2; i <= have; i++) { a = &k->r[(k->n - i) % AU_GYRO_KEEP]; if (a->t_us <= t) { au_gyro_mix(a->q, b->q, (double)(t - a->t_us) / (double)(b->t_us - a->t_us), q); return 1; } b = a; }
    return 0;
}
#endif
