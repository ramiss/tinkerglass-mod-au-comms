/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The way in for other mods on the goggles: the same local socket as on the O4 (f4/f4link.h), on a thread of its own.
 * The bus thread of dji_glasses only leaves a copy of a message in a list and never waits. */
#ifndef SERVE_H
#define SERVE_H
#include "f4/f4link.h"
#include "f4/f4mods.h"
#include "f4/f4peer.h"
#include "f4/f4live.h"
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>

#define SV_CLIENTS F4M_CLIENTS
#define SV_UNREAD 16384          /* a mod that has this much unread (about 0.1 s of gyro) gets no live data until it has read some: nobody waits for it, and it never works through old data */
#define SV_KEEP (256 << 10)      /* bytes waiting for the thread at most; more is dropped */
typedef struct sv_msg { struct sv_msg *next; int op, topic, n; uint32_t id, mod; uint8_t d[]; } sv_msg;
typedef struct { int up, lim, mode, share; const char *why; } sv_state;      /* why: a constant, see f4link_state() */
static int64_t sv_late_at; static int sv_late, sv_lates;      /* live messages that took over 100 ms: the worst, us, and how many; the status thread writes them into the log */
static int sv_n, sv_old, sv_pause;      /* of the mod sv_watch, for the log: messages, the oldest and the longest pause between two, us */
static int64_t sv_live_us; static uint32_t sv_watch; static int sv_watched;      /* sv_watched: somebody listens to the mod with the number sv_watch */
static struct {
    pthread_mutex_t mu; sv_msg *head, **tail; int bytes, ev; uint32_t want[8];      /* want: mods anybody listens to, by the lowest 8 bits */
    struct { int fd, nl; uint32_t hash, lis[F4M_LISTEN]; int off, wait, bytes; long long sent; char name[F4M_NAME]; } c[SV_CLIENTS];      /* fd, sent and name: written under mu, the list reads them */
    char offs[F4M_LIST]; int judge;                                                  /* a,b,c: switched off by the user; under mu */
    char mine[F4M_LIST];                                                             /* the same, for the thread alone */
    struct { uint32_t id, cid; int client, n; } w[2 * F4P_QUEUE];                       /* who waits for which message */
    f4peer *p; int64_t (*now)(void); void (*state)(sv_state *);
} V = { .mu = PTHREAD_MUTEX_INITIALIZER, .ev = -1 };

static void sv_leave(int op, int topic, uint32_t id, uint32_t mod, const uint8_t *d, int n) {      /* any thread */
    if (V.ev < 0) return;
    sv_msg *m = malloc(sizeof *m + (size_t)n); if (!m) return;
    *m = (sv_msg){ .op = op, .topic = topic, .n = n, .id = id, .mod = mod }; if (n) memcpy(m->d, d, (size_t)n);
    pthread_mutex_lock(&V.mu); int ok = V.bytes + n <= SV_KEEP; if (ok) { *V.tail = m; V.tail = &m->next; V.bytes += n + (int)sizeof *m; } pthread_mutex_unlock(&V.mu);
    if (!ok) { free(m); return; }
    uint64_t one = 1; if (write(V.ev, &one, 8) < 0) return;
}
#define SV_LINK f4link_hash("link")
static void sv_deliver(uint32_t mod, int topic, const uint8_t *m, int n) { if (__atomic_load_n(&V.want[mod >> 5 & 7], __ATOMIC_RELAXED) >> (mod & 31) & 1) sv_leave(F4L_MSG, topic, 0, mod, m, n); }
/* a live packet from the radio (f4/f4live.h); on the bus thread of dji_glasses */
static void sv_live(const uint8_t *d, int n, int64_t now_us) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static f4v_seen seen[F4M_LISTEN]; uint32_t mod; uint8_t b[sizeof(f4live) + F4LIVE_MAX]; f4live h; if (n < F4V_HDR || n > F4V_HDR + F4LIVE_MAX) return;
    memcpy(&mod, d + 8, 4); if (mod == sv_watch) { int64_t was = __atomic_exchange_n(&sv_live_us, now_us, __ATOMIC_RELAXED); int p = was && now_us - was < 100000000 ? (int)(now_us - was) : 0; if (p > sv_pause) sv_pause = p; sv_n++; }
    pthread_mutex_lock(&mu); int k = 0, old = 0; while (k < F4M_LISTEN && seen[k].mod != mod) { if (seen[k].last < seen[old].last) old = k; k++; }
    if (k == F4M_LISTEN) { k = old; seen[k] = (f4v_seen){ .mod = mod }; }
    f4v_take(&seen[k], d, now_us, &h); if (mod == sv_watch && (int)h.took_us > sv_old) sv_old = (int)h.took_us; if (h.took_us > 100000) { if (!sv_lates++) __atomic_store_n(&sv_late_at, now_us, __ATOMIC_RELAXED); if ((int)h.took_us > sv_late) sv_late = (int)h.took_us; } pthread_mutex_unlock(&mu);
    memcpy(b, &h, sizeof h); memcpy(b + sizeof h, d + F4V_HDR, (size_t)(n - F4V_HDR)); if (__atomic_load_n(&V.want[mod >> 5 & 7], __ATOMIC_RELAXED) >> (mod & 31) & 1) sv_leave(F4L_LIVE, d[4], 0, mod, b, (int)sizeof h + n - F4V_HDR);
}
static void sv_result(void *u, uint32_t id, int ok) { (void)u; uint8_t v = (uint8_t)ok; sv_leave(F4L_RESULT, 0, id, 0, &v, 1); }

static int sv_hears(int i, uint32_t h) { if (V.c[i].hash == h) return 1; for (int k = 0; k < V.c[i].nl; k++) if (V.c[i].lis[k] == h) return 1; return 0; }
static void sv_wants(void) {
    uint32_t s[8] = { 0 }; int w = 0;
    for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0 && !V.c[i].off) for (int k = -1; k < V.c[i].nl; k++) { uint32_t h = k < 0 ? V.c[i].hash : V.c[i].lis[k]; w |= h == sv_watch; s[h >> 5 & 7] |= 1u << (h & 31); }
    for (int k = 0; k < 8; k++) __atomic_store_n(&V.want[k], s[k], __ATOMIC_RELAXED);
    __atomic_store_n(&sv_watched, w, __ATOMIC_RELAXED);
}
static void sv_drop(int i) { pthread_mutex_lock(&V.mu); close(V.c[i].fd); V.c[i].fd = -1; pthread_mutex_unlock(&V.mu); for (int k = 0; k < 2 * F4P_QUEUE; k++) if (V.w[k].client == i) V.w[k].id = 0; sv_wants(); }
static void sv_put(int i, int op, int topic, uint32_t id, uint32_t mod, const void *d, int n) { if (V.c[i].fd >= 0 && f4link_put(V.c[i].fd, op, topic, id, mod, d, n)) sv_drop(i); }
static int sv_behind(int i) { int n = 0; return !ioctl(V.c[i].fd, SIOCOUTQ, &n) && n > SV_UNREAD; }
static void sv_done(int k) { int i = V.w[k].client; V.w[k].id = 0; V.c[i].wait--; V.c[i].bytes -= V.w[k].n; }
static void sv_no(int i, uint32_t cid) { uint8_t no = 0; sv_put(i, F4L_RESULT, 0, cid, 0, &no, 1); }
static void sv_tell(int i, const sv_state *s) { char t[100]; int n = snprintf(t, sizeof t, "lim=%d,mode=%d,share=%d,up=%d,why=%s", V.c[i].off ? 0 : s->lim, V.c[i].off ? 3 : s->mode, s->share, s->up, V.c[i].off ? "user" : s->why); sv_put(i, F4L_MSG, 0, 0, SV_LINK, t, n); }
static void sv_judge(int i, const sv_state *s) { int was = V.c[i].off; V.c[i].off = !*V.c[i].name || f4m_in(V.mine, V.c[i].name); if (V.c[i].off != was && sv_hears(i, SV_LINK)) sv_tell(i, s); }
static void sv_from(int i, const sv_state *s) {
    static f4link_msg m; int r = f4link_recv(V.c[i].fd, &m, 0); if (!r) return;
    if (r < 0) { sv_drop(i); return; }
    uint32_t id, mod; memcpy(&id, m.id, 4); memcpy(&mod, m.mod, 4); if (!mod) mod = V.c[i].hash;
    if (m.op == F4L_SUB) { if (V.c[i].nl < F4M_LISTEN && !sv_hears(i, mod)) V.c[i].lis[V.c[i].nl++] = mod; sv_wants(); if (mod == SV_LINK) sv_tell(i, s); return; }
    if (m.op == F4L_NAME && !*V.c[i].name) { pthread_mutex_lock(&V.mu); int ok = f4m_name(V.c[i].name, (char *)m.data, m.len); if (ok) { V.c[i].hash = f4link_hash(V.c[i].name); V.judge = 1; } pthread_mutex_unlock(&V.mu); return; }
    if (m.op != F4L_PUB && m.op != F4L_URGENT) return;
    int k = 0; while (k < 2 * F4P_QUEUE && V.w[k].id) k++;
    int echo = mod == f4link_hash("echo"), p = echo ? 0 : F4M_PRE; static uint8_t b[F4P_MAX_MSG];
    if (k == 2 * F4P_QUEUE || V.c[i].off || V.c[i].wait >= F4M_WAIT || (V.c[i].wait && V.c[i].bytes + m.len > F4M_WAIT_BYTES) || !s->up || s->mode == 3 || mod == SV_LINK) { sv_no(i, id); return; }
    memcpy(b, &mod, 4); b[4] = m.topic; memcpy(b + p, m.data, (size_t)m.len);
    uint32_t mid = (m.op == F4L_URGENT ? f4peer_send_urgent : f4peer_send)(V.p, echo ? F4CH_ECHO : F4CH_MOD, b, m.len + p, V.now());
    if (!mid) { sv_no(i, id); return; }
    V.w[k].id = mid; V.w[k].cid = id; V.w[k].client = i; V.w[k].n = m.len; V.c[i].wait++; V.c[i].bytes += m.len;
    pthread_mutex_lock(&V.mu); V.c[i].sent += m.len; pthread_mutex_unlock(&V.mu);
}
static void *sv_run(void *arg) {
    int l = (int)(intptr_t)arg; sv_state was = { -1, -1, -1, -1, NULL };
    for (;;) {
        struct pollfd p[SV_CLIENTS + 2] = { { l, POLLIN, 0 }, { V.ev, POLLIN, 0 } }; int ix[SV_CLIENTS + 2], n = 2;
        for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0) { ix[n] = i; p[n++] = (struct pollfd){ V.c[i].fd, POLLIN, 0 }; }
        poll(p, (nfds_t)n, n > 2 ? 200 : -1);
        sv_state s; V.state(&s);
        if (p[0].revents) {
            int fd = accept4(l, NULL, NULL, SOCK_CLOEXEC), i = 0; while (i < SV_CLIENTS && V.c[i].fd >= 0) i++;
            if (fd >= 0 && i == SV_CLIENTS) close(fd);
            else if (fd >= 0) { struct timeval tv = { 0, 200000 }; setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); pthread_mutex_lock(&V.mu); memset(&V.c[i], 0, sizeof V.c[i]); V.c[i].fd = fd; V.c[i].off = 1; pthread_mutex_unlock(&V.mu); }
            else usleep(100000);
        }
        for (int i = 2; i < n; i++) if (p[i].revents && V.c[ix[i]].fd == p[i].fd) sv_from(ix[i], &s);
        /* before anything a mod asks for after its name: sv_from takes one message per turn */
        pthread_mutex_lock(&V.mu); int j = V.judge; V.judge = 0; char offs[F4M_LIST]; if (j) memcpy(offs, V.offs, sizeof offs); pthread_mutex_unlock(&V.mu);
        if (j) { memcpy(V.mine, offs, sizeof offs); for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0) sv_judge(i, &s); sv_wants(); }
        uint64_t x; if (p[1].revents && read(V.ev, &x, 8) < 0) continue;
        pthread_mutex_lock(&V.mu); sv_msg *m = V.head; V.head = NULL; V.tail = &V.head; V.bytes = 0; pthread_mutex_unlock(&V.mu);
        for (sv_msg *next; m; m = next) {
            next = m->next;
            if (m->op != F4L_RESULT) { for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0 && !V.c[i].off && sv_hears(i, m->mod) && !(m->op == F4L_LIVE && sv_behind(i))) sv_put(i, m->op, m->topic, 0, m->mod, m->d, m->n); }
            else for (int k = 0; k < 2 * F4P_QUEUE; k++) if (V.w[k].id == m->id) { sv_done(k); sv_put(V.w[k].client, F4L_RESULT, 0, V.w[k].cid, 0, m->d, 1); }
            free(m);
        }
        if (memcmp(&s, &was, sizeof s)) {
            /* the air unit is gone, or silent for Race Mode: nobody is left waiting */
            if (!s.up) for (int k = 0; k < 2 * F4P_QUEUE; k++) if (V.w[k].id) { sv_done(k); sv_no(V.w[k].client, V.w[k].cid); }
            was = s; for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0 && sv_hears(i, SV_LINK)) sv_tell(i, &s);
        }
    }
    return NULL;
}
/* the user's choice; any thread */
static void sv_offs(const char *list) {
    if (V.ev < 0) return;
    pthread_mutex_lock(&V.mu); snprintf(V.offs, sizeof V.offs, "%s", list); V.judge = 1; pthread_mutex_unlock(&V.mu); uint64_t one = 1; if (write(V.ev, &one, 8) < 0) return;
}
/* calls each(name, bytes since the last call) for every mod connected; any thread */
static void sv_each(void (*each)(void *u, const char *name, long long bytes), void *u) {
    if (V.ev < 0) return;
    pthread_mutex_lock(&V.mu); for (int i = 0; i < SV_CLIENTS; i++) if (V.c[i].fd >= 0 && *V.c[i].name) { each(u, V.c[i].name, V.c[i].sent); V.c[i].sent = 0; } pthread_mutex_unlock(&V.mu);
}
/* 0, or -1: other mods can't use the link */
static int sv_start(f4peer *p, int64_t (*now)(void), void (*state)(sv_state *)) {
    struct sockaddr_un a; socklen_t al = f4link_addr(&a); int l = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0); if (l < 0) return -1;
    int ev = bind(l, (struct sockaddr *)&a, al) || listen(l, 4) ? -1 : eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK); if (ev < 0) { close(l); return -1; }
    V.p = p; V.now = now; V.state = state; V.tail = &V.head; for (int i = 0; i < SV_CLIENTS; i++) V.c[i].fd = -1;
    pthread_t t; V.ev = ev; if (pthread_create(&t, NULL, sv_run, (void *)(intptr_t)l)) { V.ev = -1; close(ev); close(l); return -1; }
    pthread_detach(t); return 0;
}
#endif
