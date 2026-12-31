/* SPDX-License-Identifier: AGPL-3.0-or-later
 * A data rate for people. In the programs all rates are bytes per second; on the screen all are kbps, as for the video. */
#ifndef KBPS_H
#define KBPS_H
#include <stdio.h>
static inline void kbps(char *o, size_t cap, long long bytes_per_s) {
    long long k = (bytes_per_s * 8 + 500) / 1000;
    if (bytes_per_s > 0 && !k) snprintf(o, cap, "<1 kbps"); else if (k < 10000) snprintf(o, cap, "%lld kbps", k); else snprintf(o, cap, "%lld.%lld Mbps", k / 1000, k % 1000 / 100);
}
/* what is used of what is allowed, in one unit: "116 / 288 kbps" */
static inline void kbps_of(char *o, size_t cap, long long used, long long allowed) {
    long long u = (used * 8 + 500) / 1000, a = (allowed * 8 + 500) / 1000;
    if (a >= 10000 || u >= 10000) snprintf(o, cap, "%lld.%lld / %lld.%lld Mbps", u / 1000, u % 1000 / 100, a / 1000, a % 1000 / 100); else if (used > 0 && !u) snprintf(o, cap, "<1 / %lld kbps", a); else snprintf(o, cap, "%lld / %lld kbps", u, a);
}
#endif
