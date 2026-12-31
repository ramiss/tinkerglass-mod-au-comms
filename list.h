/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The mods that use the link, for the screen where the user switches them (mods_ui.c). link.c writes the list to RAM,
 * one line per mod: name, bytes per second sent from the goggles, from the O4 (-1: not there), what it needs there.
 * The first line: bytes per second that the O4's mods can plan with. The choice is two files in the mod's data folder,
 * a,b,c: those that are off, and the order. */
#ifndef LIST_H
#define LIST_H
#include "f4/f4mods.h"
#include "kbps.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef LIST_FILE
#define LIST_FILE TG_PATH_RAM_TMP "/free04-mods"
#endif
#define LIST_OFF "mods_off"
#define LIST_TOP "mods_top"
#define LIST_USE "mods_use"      /* what each mod took when it last ran: name, tab, bytes per second. Kept, so that the user can choose while a mod is idle */
#define LIST_MAX 192            /* both ends and those that are off */
typedef struct { char name[F4M_NAME]; int g, o, need, last; } list_mod;
typedef struct { int n, lim; list_mod m[LIST_MAX]; } mod_list;

/* Part of AU Comms: these have no TinkerGlass mod of their own, only a switch in our list. Any other name is shown as it is */
static const char *const LIST_CORE[][2] = { { "au_stats", "AU Stats" }, { "recname", "Recording name" }, { "au_gyro", "Camera gyro" }, { "gyro_test", "Cam Gyro Diag" } };
static const int LIST_USES[] = { 340, 20, 14000 };      /* bytes per second, until it was measured here */
static inline int list_core(const char *name) { for (int i = 0; i < (int)(sizeof LIST_CORE / sizeof *LIST_CORE); i++) if (!strcmp(LIST_CORE[i][0], name)) return i; return -1; }
static inline const char *list_label(const char *name) { int i = list_core(name); return i < 0 ? name : LIST_CORE[i][1]; }

static inline list_mod *list_get(mod_list *l, const char *name) {
    int i = 0; while (i < l->n && strcmp(l->m[i].name, name)) i++;
    if (i == l->n) { if (l->n == LIST_MAX) return NULL; l->m[i] = (list_mod){ .g = -1, .o = -1 }; snprintf(l->m[i].name, F4M_NAME, "%s", name); l->n++; }
    return &l->m[i];
}
/* whole or not at all */
static inline int list_store(const char *path, const char *text) {
    char t[300]; snprintf(t, sizeof t, "%s.new", path); unlink(t); int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644); if (fd < 0) return -1;
    size_t n = strlen(text); int ok = write(fd, text, n) == (ssize_t)n; ok &= !close(fd); if (ok && !rename(t, path)) return 0; unlink(t); return -1;
}
static inline int list_load(const char *path, char *o, int cap) { int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC); if (fd < 0) { *o = 0; return -1; } int n = (int)read(fd, o, (size_t)cap - 1); close(fd); o[n < 0 ? 0 : n] = 0; return n; }
/* what it takes when it runs: what it asks for now, else what it took last, else what we know of our own. 0 = not known */
static inline int list_uses(const list_mod *m) { int i = list_core(m->name); return m->need > 0 ? m->need : m->last > 0 ? m->last : i >= 0 ? LIST_USES[i] : 0; }
/* all: also those that are not in the list yet */
static inline void list_last(mod_list *l, const char *path, int all) {
    static char t[LIST_MAX * 64]; char *save = NULL; if (list_load(path, t, sizeof t) <= 0) return;
    for (char *p = strtok_r(t, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
        char name[F4M_NAME], *tab = strchr(p, '\t'); int v; if (!tab || !f4m_name(name, p, (int)(tab - p)) || (v = atoi(tab)) <= 0 || v > 100000000) continue;
        int i = 0; while (i < l->n && strcmp(l->m[i].name, name)) i++;
        list_mod *m = i < l->n || all ? list_get(l, name) : NULL; if (m) m->last = v;
    }
}
/* only proper names: the file is the user's, but anybody may have written it */
static inline void list_clean(char *s) {
    char o[F4M_LIST] = "", name[F4M_NAME]; size_t k = 0; s[strcspn(s, "\r\n")] = 0;
    for (char *p = s; *p; ) { int n = (int)strcspn(p, ","); if (f4m_name(name, p, n) && !f4m_in(o, name) && k + (size_t)n + 2 < sizeof o) k += (size_t)snprintf(o + k, sizeof o - k, "%s%s", k ? "," : "", name); p += n + (p[n] == ','); }
    strcpy(s, o);
}
#endif
