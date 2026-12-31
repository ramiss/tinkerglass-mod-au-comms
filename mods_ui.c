/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The mods that use the link, in the user's order, each with a switch. Started from AU Comms's page. The limit is
 * shared out from the top (f4m_rank, the same rule as on the O4), so a move shows its effect at once. */
#include "tgc.h"
#include "tg_ui.h"
#include "list.h"
#include <time.h>
#define FRESH_S 8
static mod_list L; static f4m_place R[LIST_MAX], E[LIST_MAX];      /* R: as it is now. E: if all of them ran at once */
static char use_path[256]; static char offs[F4M_LIST], tops[F4M_LIST], off_path[256], top_path[256]; static int live;
static void rank(void) {
    for (int i = 0; i < L.n; i++) R[i] = (f4m_place){ .name = L.m[i].name, .need = L.m[i].o < 0 ? 0 : L.m[i].need, .off = f4m_in(offs, L.m[i].name), .tag = i };
    for (int i = 0; i < L.n; i++) { E[i] = R[i]; if (L.m[i].g < 0 || L.m[i].o >= 0) E[i].need = list_uses(&L.m[i]); }      /* what only the goggles send takes nothing from the video */
    f4m_rank(R, L.n, tops, L.lim > 0 ? L.lim : 1 << 30); f4m_rank(E, L.n, tops, L.lim > 0 ? L.lim : 1 << 30);
}
static void load(void) {
    static char t[LIST_MAX * 64]; struct stat s; char *save = NULL; static mod_list n; memset(&n, 0, sizeof n);
    live = !stat(LIST_FILE, &s) && time(NULL) - s.st_mtime < FRESH_S && list_load(LIST_FILE, t, sizeof t) > 0; if (!live) *t = 0;
    char *l = strtok_r(t, "\n", &save); if (l) n.lim = atoi(l);
    while (l && (l = strtok_r(NULL, "\n", &save))) {
        list_mod m; char *tab = strchr(l, '\t'); if (!tab || !f4m_name(m.name, l, (int)(tab - l)) || sscanf(tab, "%d %d %d", &m.g, &m.o, &m.need) != 3) continue;
        list_mod *x = list_get(&n, m.name); if (x) { x->g = m.g; x->o = m.o; x->need = m.need; }
    }
    char c[F4M_LIST], *p; snprintf(c, sizeof c, "%s", offs); save = NULL;      /* those that are off are listed even when they are not here */
    for (p = strtok_r(c, ",", &save); p; p = strtok_r(NULL, ",", &save)) list_get(&n, p);
    list_last(&n, use_path, n.lim <= 0);      /* without the air unit its mods are listed from memory */
    L = n; rank();
}
static int add(char *o, size_t *k, const char *name) { if (*k + strlen(name) + 2 >= F4M_LIST) return -1; *k += (size_t)snprintf(o + *k, F4M_LIST - *k, "%s%s", *k ? "," : "", name); return 0; }
/* both: 0 stored */
static int flip(const char *name) {
    char o[F4M_LIST] = "", c[F4M_LIST], *save = NULL; size_t k = 0; int was = f4m_in(offs, name); snprintf(c, sizeof c, "%s", offs);
    for (char *p = strtok_r(c, ",", &save); p; p = strtok_r(NULL, ",", &save)) if (strcmp(p, name) && add(o, &k, p)) return -1;
    if ((!was && add(o, &k, name)) || list_store(off_path, o)) return -1;
    strcpy(offs, o); rank(); return 0;
}
/* the whole order as shown, and behind it those of the old order that are not here now */
static int move(int at, int by) {
    char o[F4M_LIST] = "", c[F4M_LIST], *save = NULL; size_t k = 0; if (at + by < 0 || at + by >= L.n) return 0;
    f4m_place x = R[at]; R[at] = R[at + by]; R[at + by] = x; int bad = 0; for (int i = 0; i < L.n; i++) bad |= add(o, &k, R[i].name);
    snprintf(c, sizeof c, "%s", tops); for (char *p = strtok_r(c, ",", &save); p; p = strtok_r(NULL, ",", &save)) if (!f4m_in(o, p)) bad |= add(o, &k, p);
    if (bad || list_store(top_path, o)) { rank(); return -1; }
    strcpy(tops, o); rank(); return 0;
}
#define rate kbps
static const f4m_place *all_run(int tag) { for (int i = 0; i < L.n; i++) if (E[i].tag == tag) return &E[i]; return &E[0]; }
static void draw(tg_ui *ui, int sel, const char *note) {
    static tg_ui_item it[LIST_MAX + 2]; static char d[LIST_MAX][160], name[LIST_MAX][40]; int n = 0, at = -1, cut = 0, short_now = 0; long long need = 0; char status[80] = "", line[100], a[24], b[24];
    for (int i = 0; i < L.n; i++) short_now |= R[i].state == F4M_WAITS || R[i].state == F4M_TOO_BIG;
    for (int i = 0; i < L.n; i++) {
        const f4m_place *p = &R[i], *e = all_run(p->tag); const list_mod *m = &L.m[p->tag]; int no = p->state == F4M_WAITS || p->state == F4M_TOO_BIG, later = !no && (e->state == F4M_WAITS || e->state == F4M_TOO_BIG); if (!p->off) need += e->need;
        if (later && !short_now && !cut && L.lim > 0) { cut = 1; it[n++] = (tg_ui_item){ .kind = TG_ITEM_HEADER, .label = "If all run at once, these have to wait" }; }
        if (no && !cut && L.lim > 0) { cut = 1; rate(a, sizeof a, p->left); snprintf(line, sizeof line, "No bandwidth left from here, %s free", a); it[n++] = (tg_ui_item){ .kind = TG_ITEM_HEADER, .label = line }; }
        const char *where = list_core(p->name) >= 0 ? "Built in" : m->g < 0 ? "Air unit" : m->o < 0 ? "Goggles" : "Both ends"; rate(a, sizeof a, (m->g > 0 ? m->g : 0) + (m->o > 0 ? m->o : 0)); int uses = list_uses(m), sends = m->g > 0 || m->o > 0; rate(b, sizeof b, uses);
        char about[60]; if (uses) snprintf(about, sizeof about, "uses about %s", b); else strcpy(about, "usage not known until it has run");
        if (m->g < 0 && m->o < 0) snprintf(d[i], sizeof d[i], "Not running, %s", about);
        else if (p->off) snprintf(d[i], sizeof d[i], "%s, off, %s", where, about);
        else if (p->state == F4M_TOO_BIG) snprintf(d[i], sizeof d[i], "Waits: %s is more than all allowable bandwidth", b);
        else if (no) snprintf(d[i], sizeof d[i], "%s, waits: needs %s", where, b);
        else if (!sends) snprintf(d[i], sizeof d[i], "%s, idle, %s", where, about);
        else snprintf(d[i], sizeof d[i], "%s, sends %s now, %s", where, a, about);
        snprintf(name[i], sizeof name[i], "%d. %s", i + 1, list_label(p->name)); if (i == sel) at = n;
        it[n++] = (tg_ui_item){ .kind = TG_ITEM_TOGGLE, .label = name[i], .detail = d[i], .value = p->off ? "0" : "1" };
    }
    if (!n) it[n++] = (tg_ui_item){ .kind = TG_ITEM_NOTE, .label = live ? "No mod uses the link at the moment." : "AU Comms is not running." };
    if (live && L.lim > 0) { rate(a, sizeof a, need); rate(b, sizeof b, L.lim); snprintf(status, sizeof status, "All together %s, allowable %s", a, b); } else if (live) snprintf(status, sizeof status, "Air unit not connected");
    static const tg_ui_tab tab = { .label = "Mods" };
    tg_ui_screen s = { .tabs = &tab, .ntabs = 1, .focus = 1, .dim_rail = 1, .head = { .title = "Priority", .status = status, .note = note, .note_failed = note != NULL }, .items = it, .n = n, .sel = at, .hint = "LEFT  higher   ·   RIGHT  lower   ·   BACK  close" };
    tg_ui_pane(ui, &s); tg_ui_present(ui);
}
int main(void) {
    const char *dir = getenv("TG_DATA_DIR"); if (!dir) return 2;
    mkdir(dir, 0755); snprintf(off_path, sizeof off_path, "%.200s/%s", dir, LIST_OFF); snprintf(top_path, sizeof top_path, "%.200s/%s", dir, LIST_TOP); snprintf(use_path, sizeof use_path, "%.200s/%s", dir, LIST_USE);
    list_load(off_path, offs, sizeof offs); list_clean(offs); list_load(top_path, tops, sizeof tops); list_clean(tops); load();
    tg_ui *ui = tg_ui_open_popup("ramiss_au_comms"); if (!ui) return 1;
    tg_ui_load_palette(ui); tg_ui_key_sounds(ui); char on[F4M_NAME] = ""; const char *note = NULL;
    for (int sel = 0;;) {
        for (int i = 0; i < L.n; i++) if (!strcmp(R[i].name, on)) sel = i;      /* stays on its mod when others come and go */
        if (sel >= L.n) sel = L.n ? L.n - 1 : 0;
        if (L.n) snprintf(on, sizeof on, "%s", R[sel].name); else *on = 0;
        draw(ui, sel, note); int k = tg_ui_key(ui, 1000), bad = 0; if (k) note = NULL;
        if (k == TG_UI_BACK || k == TG_UI_EXIT) break;
        if (k == TG_UI_UP && sel > 0) snprintf(on, sizeof on, "%s", R[sel - 1].name);
        else if (k == TG_UI_DOWN && sel + 1 < L.n) snprintf(on, sizeof on, "%s", R[sel + 1].name);
        else if (k == TG_UI_OK && L.n) bad = flip(on);
        else if ((k == TG_UI_LEFT || k == TG_UI_RIGHT) && L.n) bad = move(sel, k == TG_UI_LEFT ? -1 : 1);
        if (bad) note = "Not saved";
        if (!k) { load(); tg_ui_load_palette(ui); }
    }
    tg_ui_close(ui); return 0;
}
