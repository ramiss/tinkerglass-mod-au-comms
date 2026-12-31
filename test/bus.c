/* SPDX-License-Identifier: AGPL-3.0-or-later
 * What the goggles mod uses of DJI's bus library, for whole.c. F4_NOPOOL: a library without threads of their own. */
#include <stdint.h>
#include <stdlib.h>
static int me, pool; int bus_flags = -1;
int duss_event_create_client(void *rt, uint16_t host, void *a, void *b, void *x, void **client) { (void)rt; (void)host; (void)a; (void)b; (void)x; *client = &me; return 0; }
int duss_event_start_client(void *c) { return c == &me ? 0 : -1; }
int duss_event_start_threadpool(void *c, uint32_t n) { if (c != &me || n - 1 > 3) return -1003; if (getenv("F4_NOPOOL")) return -1; if (pool) return -1005; pool = 1; return 0; }
int duss_event_register_dynamic_command_with_user_data(void *c, int set, uint32_t id, const void *d) { (void)c; (void)set; (void)id; bus_flags = *(const int *)((const char *)d + 16); return 0; }      /* 16: as in libduml_frwk.so of the goggles' .1600 */
