/* SPDX-License-Identifier: AGPL-3.0-or-later
 * For mods on the O4 and on the goggles: messages to and from the other end. Header only.
 *   int fd = f4link_open("my_mod");            your mod's id, the same at both ends. -1 while the link is not running: try later
 *   f4link_send(fd, topic, id, data, len);     to "my_mod" at the other end. The answer comes as F4L_RESULT with the same id
 *   f4link_send_urgent(...)                    goes first, and also while the link is weak. For small things that matter
 *   f4link_recv(fd, &m, timeout_ms);           1 = got one, 0 = nothing, -1 = closed: open again
 * The name is the address: nobody hands out numbers. A topic (0-255) is a number of your own, for your kinds of messages.
 * Other mods' data, for example the readings of "au_stats" (docs/data.md lists what there is):
 *   f4link_listen(fd, "au_stats");  f4link_send_to(fd, "au_stats", 0, id, ask, n);  if (f4link_is(&m, "au_stats")) ...
 * The video comes first: the link limits what all mods send together. After f4link_listen(fd, "link") a mod is told
 * "lim=<bytes per second>,mode=<0 normal, 1 careful, 2 only urgent messages go, 3 off, 4 no room>,share=<%>,why=<reason>" at once
 * and after changes; f4link_state() reads it. The user puts the mods in an order on the goggles. Each says what it needs with f4link_need(); the first
 * ones that fit the user's limit may send, the others are told mode=4 and in lim what is left for them.
 * Live data, from the O4 to the goggles only: f4link_send_live() goes out at once, is never repeated and overtakes everything.
 * It arrives as F4L_LIVE; f4link_live() gives its time on the goggles' own clock and how long it took. Newer replaces older.
 * One packet: op, topic, id:u32, mod:u32, data. */
#ifndef F4LINK_H
#define F4LINK_H
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

enum { F4L_SUB = 1, F4L_PUB, F4L_MSG, F4L_RESULT, F4L_URGENT, F4L_NEED, F4L_NAME, F4L_LIVE };          /* URGENT: PUB that goes first; RESULT: data[0] = 1 arrived, 0 gave up or refused */
#define F4L_MAX (32768 - 5)     /* the radio message carries mod and topic too */
#define F4L_HDR 10
typedef struct { uint8_t op, topic, id[4], mod[4], data[F4L_MAX]; int len; } f4link_msg;

/* a name as a number (FNV-1a) */
static inline uint32_t f4link_hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static inline int f4link_is(const f4link_msg *m, const char *mod) { uint32_t h; memcpy(&h, m->mod, 4); return h == f4link_hash(mod); }
/* An abstract socket: SELinux lets DJI's domains connect to themselves, but not create socket files. */
static inline socklen_t f4link_addr(struct sockaddr_un *a) {
    const char *n = getenv("F4_LINK"); memset(a, 0, sizeof *a); a->sun_family = AF_UNIX;
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + (size_t)snprintf(a->sun_path + 1, sizeof a->sun_path - 1, "%.90s", n ? n : "free04.link"));
}
/* mod 0: the sender's own */
static inline int f4link_put(int fd, int op, int topic, uint32_t id, uint32_t mod, const void *d, int n) {
    uint8_t h[F4L_HDR] = { (uint8_t)op, (uint8_t)topic }; memcpy(h + 2, &id, 4); memcpy(h + 6, &mod, 4);
    struct iovec v[2] = { { h, F4L_HDR }, { (void *)d, (size_t)n } }; struct msghdr m = { .msg_iov = v, .msg_iovlen = n ? 2 : 1 };
    return n >= 0 && n <= F4L_MAX && sendmsg(fd, &m, MSG_NOSIGNAL) == F4L_HDR + n ? 0 : -1;
}
static inline int f4link_send(int fd, int topic, uint32_t id, const void *d, int n) { return f4link_put(fd, F4L_PUB, topic, id, 0, d, n); }
static inline int f4link_send_urgent(int fd, int topic, uint32_t id, const void *d, int n) { return f4link_put(fd, F4L_URGENT, topic, id, 0, d, n); }
static inline int f4link_send_to(int fd, const char *mod, int topic, uint32_t id, const void *d, int n) { return f4link_put(fd, F4L_PUB, topic, id, f4link_hash(mod), d, n); }
static inline int f4link_listen(int fd, const char *mod) { return f4link_put(fd, F4L_SUB, 0, 0, f4link_hash(mod), NULL, 0); }      /* up to 8 */
/* what the mod sends from the O4, bytes per second, all its messages together; 0 = nothing to speak of. It is held to that */
static inline int f4link_need(int fd, int bytes_per_s) { char t[16]; return f4link_put(fd, F4L_NEED, 0, 0, 0, t, snprintf(t, sizeof t, "%d", bytes_per_s)); }
/* t_us: when it was measured, CLOCK_BOOTTIME of the sender, in us. No F4L_RESULT comes back; without room it is dropped. Needs f4link_need() */
#define F4LIVE_MAX 900
static inline int f4link_send_live(int fd, int topic, int64_t t_us, const void *d, int n) {
    uint8_t b[8 + F4LIVE_MAX]; if (n < 0 || n > F4LIVE_MAX) return -1;
    memcpy(b, &t_us, 8); memcpy(b + 8, d, (size_t)n); return f4link_put(fd, F4L_LIVE, topic, 0, 0, b, n + 8);
}
/* What the goggles know about a live message. Times in us. "Took": from the measurement until AU Comms had it.
 * To show data with a delay that never changes, use it at t_us + D, with one D that is a little more than worst_us */
typedef struct {
    int64_t t_us;                        /* when it was measured, CLOCK_BOOTTIME of the goggles; 0 = the clocks are not matched yet */
    uint32_t took_us, typical_us, worst_us;      /* this one; the average; the worst of the last 2 to 4 s */
    uint32_t clock_us;                   /* the two clocks may differ by this much: t_us and the delays are as uncertain */
    uint32_t seq, lost;                  /* counts up by one; messages that never came, since the link is up */
} f4live;
static inline const uint8_t *f4link_live(const f4link_msg *m, f4live *h, int *n) { if (m->op != F4L_LIVE || m->len < (int)sizeof *h) return NULL; memcpy(h, m->data, sizeof *h); *n = m->len - (int)sizeof *h; return m->data + sizeof *h; }
/* What the link says about itself (listen to "link"). 1 = it was that message. up: on the goggles, 1 = the air unit answers; -1 on the O4.
 * why there are no messages: "race" switched off on purpose in Race Mode, the user can allow them on the goggles; "user" the user's
 * limit is 0 % or your mod is switched off; "wait" the user just allowed messages in Race Mode, the air unit has not begun
 * yet; "silent" the air unit is connected, but free04 does not answer; "none" no air unit; "ok" */
typedef struct { int lim, mode, share, up; char why[8]; } f4link_status;
static inline int f4link_state(const f4link_msg *m, f4link_status *s) {
    char t[160]; const char *p; if (m->op != F4L_MSG || !f4link_is(m, "link") || m->len >= (int)sizeof t) return 0;
    memcpy(t, m->data, (size_t)m->len); t[m->len] = 0; *s = (f4link_status){ .up = -1, .why = "" }; if (sscanf(t, "lim=%d,mode=%d,share=%d", &s->lim, &s->mode, &s->share) < 2) return 0;
    if ((p = strstr(t, ",up="))) s->up = atoi(p + 4);
    if ((p = strstr(t, ",why="))) sscanf(p + 5, "%7[a-z]", s->why);
    return 1;
}
static inline int f4link_open(const char *mod) {
    struct sockaddr_un a; socklen_t al = f4link_addr(&a); int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0); if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&a, al) || f4link_put(fd, F4L_NAME, 0, 0, 0, mod, (int)strlen(mod))) { close(fd); return -1; }
    return fd;
}
static inline int f4link_recv(int fd, f4link_msg *m, int ms) {
    struct pollfd p = { fd, POLLIN, 0 }; if (poll(&p, 1, ms) <= 0) return 0;
    ssize_t n = recv(fd, m, F4L_HDR + F4L_MAX, 0); if (n < F4L_HDR) return -1;
    m->len = (int)n - F4L_HDR; return 1;
}
#endif
