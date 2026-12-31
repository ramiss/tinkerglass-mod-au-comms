/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "f4peer.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define RING 32
struct f4peer { pthread_mutex_t mu; f4p *p; struct { uint8_t d[F4P_MAX_DGRAM]; int n; } q[RING]; int head, count; };

static int enqueue(void *u, const uint8_t *d, int n) {
    f4peer *e = u; if (e->count == RING || (d[3] == F4P_DATA && e->count >= 4)) return -1;   /* data waits in f4proto, not here */
    int i = (e->head + e->count++) % RING; memcpy(e->q[i].d, d, n); e->q[i].n = n; return 0;
}
f4peer *f4peer_new(const f4p_config *cfg) {
    f4peer *e = calloc(1, sizeof *e); if (!e) return NULL;
    /* deliver() and result() may call f4peer_send() */
    pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&e->mu, &a);
    f4p_config c = *cfg;
    if (c.rto_ms <= 0) c.rto_ms = 1000;
    if (c.tries <= 0) c.tries = 20;
    c.send_user = e; c.send = enqueue;
    if (!(e->p = f4p_new(&c))) { free(e); return NULL; }
    return e;
}
void f4peer_free(f4peer *e) { if (e) { f4p_free(e->p); pthread_mutex_destroy(&e->mu); free(e); } }
int f4peer_answer(f4peer *e, const uint8_t *req, int len, uint8_t *out, int cap, int64_t now) {
    if (cap > F4PEER_ANSWER) cap = F4PEER_ANSWER;
    pthread_mutex_lock(&e->mu);
    if (len > 0) f4p_input(e->p, req, len, now);
    f4p_tick(e->p, now);
    int o = 2; out[0] = 'F'; out[1] = '4';
    while (e->count && o + 2 + e->q[e->head].n <= cap) {
        int n = e->q[e->head].n; out[o] = n; out[o + 1] = n >> 8; memcpy(out + o + 2, e->q[e->head].d, n); o += 2 + n;
        e->head = (e->head + 1) % RING; e->count--;
    }
    pthread_mutex_unlock(&e->mu); return o;
}
uint32_t f4peer_send(f4peer *e, int ch, const uint8_t *m, int len, int64_t now) { pthread_mutex_lock(&e->mu); uint32_t id = f4p_send(e->p, ch, m, len, now); pthread_mutex_unlock(&e->mu); return id; }
uint32_t f4peer_send_urgent(f4peer *e, int ch, const uint8_t *m, int len, int64_t now) { pthread_mutex_lock(&e->mu); uint32_t id = f4p_send_urgent(e->p, ch, m, len, now); pthread_mutex_unlock(&e->mu); return id; }
void f4peer_limit(f4peer *e, int rate, int dgram, int urgent_only) { pthread_mutex_lock(&e->mu); f4p_limit(e->p, rate, dgram, urgent_only); pthread_mutex_unlock(&e->mu); }
f4p_stats f4peer_stats(f4peer *e) { pthread_mutex_lock(&e->mu); f4p_stats s = *f4p_get_stats(e->p); pthread_mutex_unlock(&e->mu); return s; }
int f4peer_split(const uint8_t *a, int len, void (*input)(void *, const uint8_t *, int), void *user) {
    if (len < 2 || a[0] != 'F' || a[1] != '4') return -1;
    for (int o = 2; o + 2 <= len; ) { int n = a[o] | a[o + 1] << 8; if (n < 1 || o + 2 + n > len) return -1; input(user, a + o + 2, n); o += 2 + n; }
    return 0;
}
