// Android port: touch zones, the touch gamepad's areas that are not a drawn control: a camera swipe, gesture areas, a floating stick with a double-tap, and the file that
// describes them (touch.tsv, docs/TOUCH_GAMEPAD.md). The runtime is a C port of the touch workspace of the Eden Android fork (eden-android-touch, TouchRuntime.kt and the
// store's sanitizer, Copyright 2026 Eden Emulator Project, GPL-3.0-or-later); it has no Android in it: front_android.c feeds it pointers and ticks and reads buttons and
// sticks back (tests/test_overlay_touch.py compiles it on the host).
//
//   * a finger that goes down inside a zone (and on no drawn control) belongs to that zone until it lifts: it never reaches the game's touch screen
//   * zone kinds: stick (a stick that starts where the thumb lands, optionally floating after the thumb and giving buttons on a double-tap), swipe (the movement of the finger
//     turns a stick, ov_swipe.h), gesture (a tap and up to eight directions, each mapped to buttons, a stick direction or a pad action) and button (buttons held while the
//     finger is down, optionally auto-repeating); a button or gesture zone with show=1 is drawn, with an optional label: the player's own controls, in any place, any size
//   * everything goes through ov_input.h's sources, so zones, held buttons and turbo all merge the one way
//   * a bad row of the file is skipped and counted (one bad row never costs the others); nothing in the file can crash the runtime
#pragma once
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dm_input.h"
#include "ov_input.h"
#include "ov_swipe.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum { OVT_ZONE_STICK, OVT_ZONE_SWIPE, OVT_ZONE_GESTURE, OVT_ZONE_BUTTON };
enum { OVT_G_TAP, OVT_G_UP, OVT_G_UP_RIGHT, OVT_G_RIGHT, OVT_G_DOWN_RIGHT, OVT_G_DOWN, OVT_G_DOWN_LEFT, OVT_G_LEFT, OVT_G_UP_LEFT, OVT_G_N };
enum { OVT_ACT_NONE, OVT_ACT_OPACITY_NEXT, OVT_ACT_OPACITY_PREV, OVT_ACT_PROFILE_NEXT, OVT_ACT_PROFILE_PREV, OVT_ACT_N };   // pad actions a gesture can ask for

#define OVT_MAX_PROFILES 6
#define OVT_MAX_ZONES 24
#define OVT_MAX_REMAP 24
#define OVT_MAX_MOVES 24
#define OVT_MAX_PRESETS 8
#define OVT_NAME 24

typedef struct { uint64_t btn; int stick, sdir, action; } ovt_bind;   // buttons held / stick (-1 none) pushed toward direction sdir (OVT_G_UP..) / action (OVT_ACT_*); all zero buttons, -1 stick, 0 action: unbound
typedef struct {
    char name[OVT_NAME]; int kind;
    float x, y, w, h;               // the zone, as fractions of the gamepad's window
    int stick;                      // the stick it drives (0 left, 1 right)
    char preset_name[OVT_NAME]; int preset;   // swipe: the preset (-1 = the built-in default)
    int free_follow;                // stick: the centre follows a thumb that goes past the rim
    uint64_t dbl_btn; int tap_ms; float tap_slop_dp;   // stick: buttons held while a double-tap's second touch is down (tap_ms, tap_slop_dp: also a gesture's tap)
    int immediate, hold; float dist_dp; int pulse_ms;   // gesture: fire when the distance is reached (else on release); hold the output while the finger stays (else a pulse of pulse_ms)
    ovt_bind g[OVT_G_N];
    uint64_t btn; float turbo_hz;   // button: the buttons held while the finger is down, and their auto-repeat rate (0 = none)
    int show; char label[8];        // drawn over the picture (button and gesture zones), with a short label
} ovt_zone;
typedef struct { char ctl[OVT_NAME]; uint64_t btn; float turbo_hz; } ovt_remap;   // a drawn button sends other buttons (a combination), and may auto-repeat
typedef struct { char ctl[OVT_NAME]; int hide; int has_pos; float x, y, scale; } ovt_move;   // a drawn control hidden, or placed (x, y: fractions of the window, scale: size factor, 0 = unchanged)
typedef struct {
    char name[OVT_NAME];
    ovt_zone z[OVT_MAX_ZONES]; int nz;
    ovt_remap r[OVT_MAX_REMAP]; int nr;
    ovt_move m[OVT_MAX_MOVES]; int nm;
    int opacity;                    // percent, 0 = unchanged
} ovt_profile;
typedef struct {
    ovs_preset presets[OVT_MAX_PRESETS]; char preset_name[OVT_MAX_PRESETS][OVT_NAME]; int np;
    ovt_profile p[OVT_MAX_PROFILES]; int n;
    int rejected;                   // rows skipped
} ovt_file;

// ---------------------------------------------------------------- the file
static const struct { const char *name; uint64_t bit; } OVT_BUTTONS[] = {
    {"a", DM_BTN_A}, {"b", DM_BTN_B}, {"x", DM_BTN_X}, {"y", DM_BTN_Y}, {"ls", DM_BTN_LS}, {"l3", DM_BTN_LS}, {"rs", DM_BTN_RS}, {"r3", DM_BTN_RS},
    {"l", DM_BTN_L}, {"r", DM_BTN_R}, {"zl", DM_BTN_ZL}, {"zr", DM_BTN_ZR}, {"plus", DM_BTN_PLUS}, {"minus", DM_BTN_MINUS},
    {"dleft", DM_BTN_LEFT}, {"dup", DM_BTN_UP}, {"dright", DM_BTN_RIGHT}, {"ddown", DM_BTN_DOWN}};
static const char *const OVT_DIR_NAMES[OVT_G_N] = {"tap", "up", "up_right", "right", "down_right", "down", "down_left", "left", "up_left"};
static const char *const OVT_ACT_NAMES[OVT_ACT_N] = {"", "opacity_next", "opacity_prev", "profile_next", "profile_prev"};

static inline int ovt_ieq(const char *a, const char *b) { for (; *a && *b; a++, b++) if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0; return !*a && !*b; }
static inline int ovt_num(const char *s, float *out) { char *e; float v = strtof(s, &e); if (e == s || *e || !isfinite(v)) return 0; *out = v; return 1; }
static inline int ovt_name(const char *s, char *out) {   // a name: letters, digits, - _ . ; at most OVT_NAME - 1 of them
    size_t n = strlen(s); if (!n || n >= OVT_NAME) return 0;
    for (size_t i = 0; i < n; i++) if (!isalnum((unsigned char)s[i]) && s[i] != '-' && s[i] != '_' && s[i] != '.') return 0;
    memcpy(out, s, n + 1); return 1;
}
static inline int ovt_dir_index(const char *s) {
    char t[16]; size_t n = strlen(s); if (n >= sizeof t) return -1;
    for (size_t i = 0; i <= n; i++) t[i] = s[i] == '-' ? '_' : (char)tolower((unsigned char)s[i]);
    if (!strcmp(t, "upright")) strcpy(t, "up_right"); else if (!strcmp(t, "downright")) strcpy(t, "down_right");
    else if (!strcmp(t, "downleft")) strcpy(t, "down_left"); else if (!strcmp(t, "upleft")) strcpy(t, "up_left");
    for (int i = 0; i < OVT_G_N; i++) if (!strcmp(t, OVT_DIR_NAMES[i])) return i;
    return -1;
}
static inline int ovt_button1(const char *name, uint64_t *bit) {   // one button by name
    for (size_t i = 0; i < sizeof OVT_BUTTONS / sizeof *OVT_BUTTONS; i++) if (ovt_ieq(name, OVT_BUTTONS[i].name)) { *bit = OVT_BUTTONS[i].bit; return 1; }
    return 0;
}
// The tokens of a `+`-joined value, one at a time: copies the next one into tok (at most n - 1 bytes) and returns the rest, NULL when there is none. No hidden state: a
// value may be parsed inside another parse
static inline const char *ovt_plus(const char *s, char *tok, size_t n) {   // copies the token at s into tok; returns the text after its `+`, NULL when it was the last
    size_t len = strcspn(s, "+"), keep = len >= n ? n - 1 : len;
    memcpy(tok, s, keep); tok[keep] = 0;
    return s[len] == '+' ? s + len + 1 : NULL;
}
static inline int ovt_buttons(const char *s, uint64_t *mask) {   // "A+B", "zl+a": 1 when every name is a button and there is at least one
    if (strlen(s) >= 96) return 0;
    uint64_t m = 0, bit; char tok[24];
    for (const char *p = s; p; ) { p = ovt_plus(p, tok, sizeof tok); if (!ovt_button1(tok, &bit)) return 0; m |= bit; }
    *mask = m; return 1;
}
static inline int ovt_stick_word(const char *s) { static const char w[] = "stick."; for (int i = 0; w[i]; i++) if (tolower((unsigned char)s[i]) != w[i]) return 0; return 1; }
static inline ovt_bind ovt_unbound(void) { ovt_bind b; memset(&b, 0, sizeof b); b.stick = -1; return b; }
static inline int ovt_bound(const ovt_bind *b) { return b->btn || b->stick >= 0 || b->action; }
// A binding: "A", "ZL+A", "lstick.up", "rstick.down_left", "@opacity_next", joined by +. Returns 1 when it is whole and meaningful
static inline int ovt_binding(const char *s, ovt_bind *out) {
    if (strlen(s) >= 96) return 0;
    ovt_bind b = ovt_unbound(); char tok[32]; uint64_t m;
    for (const char *p = s; p; ) {
        p = ovt_plus(p, tok, sizeof tok);
        if (tok[0] == '@') {
            int a = 0; for (int i = 1; i < OVT_ACT_N; i++) if (ovt_ieq(tok + 1, OVT_ACT_NAMES[i])) a = i;
            if (!a || b.action) return 0; b.action = a;
        } else if ((tolower((unsigned char)tok[0]) == 'l' || tolower((unsigned char)tok[0]) == 'r') && ovt_stick_word(tok + 1)) {
            int d = ovt_dir_index(tok + 7); if (d <= 0 || b.stick >= 0) return 0;
            b.stick = tolower((unsigned char)tok[0]) == 'r'; b.sdir = d;
        } else if (ovt_button1(tok, &m)) b.btn |= m;
        else return 0;
    }
    *out = b; return 1;
}

static inline int ovt_presets_find(const ovt_file *f, const char *name) { for (int i = 0; i < f->np; i++) if (!strcmp(f->preset_name[i], name)) return i; return -1; }

static inline int ovt_curve(const char *s, ovs_preset *p) {   // "0:0,0.5:0.7,1:1"
    int n = 0; char pair[40], a[20], c[20];
    for (const char *q = s; *q; ) {
        size_t len = strcspn(q, ","); if (len >= sizeof pair || n >= OVS_CURVE_MAX) return 0;
        memcpy(pair, q, len); pair[len] = 0; q += len; if (*q == ',') q++; else if (*q) return 0;
        const char *col = strchr(pair, ':'); if (!col || (size_t)(col - pair) >= sizeof a || strlen(col + 1) >= sizeof c) return 0;
        memcpy(a, pair, (size_t)(col - pair)); a[col - pair] = 0; strcpy(c, col + 1);
        if (!ovt_num(a, &p->curve_in[n]) || !ovt_num(c, &p->curve_out[n])) return 0; n++;
    }
    if (!n) return 0; p->curve_n = n; return 1;
}
static inline int ovt_split_kv(char *tok, const char **k, const char **v) { char *e = strchr(tok, '='); if (!e || e == tok) return 0; *e = 0; *k = tok; *v = e + 1; return 1; }

static inline int ovt_parse_swipe(ovt_file *f, char **tok, int n, const char **why) {
    if (n < 2 || f->np >= OVT_MAX_PRESETS) { *why = "swipe: a name is needed (or too many presets)"; return 0; }
    ovs_preset p = ovs_default(); char name[OVT_NAME];
    if (!ovt_name(tok[1], name)) { *why = "swipe: bad name"; return 0; }
    if (ovt_presets_find(f, name) >= 0) { *why = "swipe: the name is already used"; return 0; }
    for (int i = 2; i < n; i++) {
        const char *k, *v; float x; if (!ovt_split_kv(tok[i], &k, &v)) { *why = "swipe: expected key=value"; return 0; }
        if (!strcmp(k, "curve")) { if (!ovt_curve(v, &p)) { *why = "swipe: bad curve"; return 0; } continue; }
        if (!strcmp(k, "scale")) { if (!strcmp(v, "dp")) p.scale_dp = 1; else if (!strcmp(v, "edge")) p.scale_dp = 0; else { *why = "swipe: scale is dp or edge"; return 0; } continue; }
        if (!ovt_num(v, &x)) { *why = "swipe: bad number"; return 0; }
        if (!strcmp(k, "sens")) p.sens_x = p.sens_y = x; else if (!strcmp(k, "sens_x")) p.sens_x = x; else if (!strcmp(k, "sens_y")) p.sens_y = x;
        else if (!strcmp(k, "invert_x")) p.invert_x = x != 0; else if (!strcmp(k, "invert_y")) p.invert_y = x != 0; else if (!strcmp(k, "swap")) p.swap_axes = x != 0;
        else if (!strcmp(k, "dead")) p.deadzone = x; else if (!strcmp(k, "exp")) p.exponent = x; else if (!strcmp(k, "max")) p.max_speed = x;
        else if (!strcmp(k, "smooth")) p.smoothing_ms = x; else if (!strcmp(k, "turn")) p.turn_smoothing_ms = x; else if (!strcmp(k, "stop")) p.stop_ms = (int64_t)x;
        else { *why = "swipe: unknown key"; return 0; }
    }
    if (!ovs_valid(&p)) { *why = "swipe: a value is out of range"; return 0; }
    f->presets[f->np] = p; strcpy(f->preset_name[f->np], name); f->np++; return 1;
}

static inline int ovt_parse_zone(ovt_profile *pr, char **tok, int n, const char **why) {
    if (n < 3 || pr->nz >= OVT_MAX_ZONES) { *why = "zone: expected `zone <name> <kind> ...` (or too many zones)"; return 0; }
    ovt_zone z; memset(&z, 0, sizeof z);
    if (!ovt_name(tok[1], z.name)) { *why = "zone: bad name"; return 0; }
    for (int i = 0; i < pr->nz; i++) if (!strcmp(pr->z[i].name, z.name)) { *why = "zone: the name is already used"; return 0; }
    z.kind = !strcmp(tok[2], "stick") ? OVT_ZONE_STICK : !strcmp(tok[2], "swipe") ? OVT_ZONE_SWIPE : !strcmp(tok[2], "gesture") ? OVT_ZONE_GESTURE : !strcmp(tok[2], "button") ? OVT_ZONE_BUTTON : -1;
    if (z.kind < 0) { *why = "zone: the kind is stick, swipe, gesture or button"; return 0; }
    z.stick = z.kind == OVT_ZONE_SWIPE; z.preset = -1; z.tap_ms = 250; z.tap_slop_dp = 12; z.dist_dp = 32; z.pulse_ms = 100; z.hold = 1;
    for (int i = 0; i < OVT_G_N; i++) z.g[i] = ovt_unbound();
    int have_rect = 0;
    for (int i = 3; i < n; i++) {
        const char *k, *v; float x; if (!ovt_split_kv(tok[i], &k, &v)) { *why = "zone: expected key=value"; return 0; }
        if (!strcmp(k, "x") || !strcmp(k, "y") || !strcmp(k, "w") || !strcmp(k, "h")) {
            if (!ovt_num(v, &x) || x < 0 || x > 1) { *why = "zone: x, y, w, h are fractions 0..1"; return 0; }
            *(k[0] == 'x' ? &z.x : k[0] == 'y' ? &z.y : k[0] == 'w' ? &z.w : &z.h) = x; have_rect |= 1 << (k[0] == 'x' ? 0 : k[0] == 'y' ? 1 : k[0] == 'w' ? 2 : 3);
        } else if (!strcmp(k, "stick")) {
            if (ovt_ieq(v, "l")) z.stick = 0; else if (ovt_ieq(v, "r")) z.stick = 1; else { *why = "zone: stick is l or r"; return 0; }
        } else if (!strcmp(k, "preset")) {
            if (z.kind != OVT_ZONE_SWIPE || !ovt_name(v, z.preset_name)) { *why = "zone: preset is for swipe zones"; return 0; }
        } else if (!strcmp(k, "free")) {
            if (z.kind != OVT_ZONE_STICK || !ovt_num(v, &x)) { *why = "zone: free is for stick zones"; return 0; } z.free_follow = x != 0;
        } else if (!strcmp(k, "dbl")) {
            if (z.kind != OVT_ZONE_STICK || !ovt_buttons(v, &z.dbl_btn)) { *why = "zone: dbl is buttons for a stick zone"; return 0; }
        } else if (!strcmp(k, "timing")) {
            if (z.kind != OVT_ZONE_GESTURE) { *why = "zone: timing is for gesture zones"; return 0; }
            if (!strcmp(v, "immediate")) z.immediate = 1; else if (!strcmp(v, "release")) z.immediate = 0; else { *why = "zone: timing is immediate or release"; return 0; }
        } else if (!strcmp(k, "hold")) {
            if (z.kind != OVT_ZONE_GESTURE || !ovt_num(v, &x)) { *why = "zone: hold is for gesture zones"; return 0; } z.hold = x != 0;
        } else if (!strcmp(k, "btn")) {
            if (z.kind != OVT_ZONE_BUTTON || !ovt_buttons(v, &z.btn)) { *why = "zone: btn is buttons joined by +, for a button zone"; return 0; }
        } else if (!strcmp(k, "turbo")) {
            if (z.kind != OVT_ZONE_BUTTON || !ovt_num(v, &x) || x < 1 || x > 60) { *why = "zone: turbo is 1..60 Hz, for a button zone"; return 0; } z.turbo_hz = x;
        } else if (!strcmp(k, "show")) {
            if ((z.kind != OVT_ZONE_BUTTON && z.kind != OVT_ZONE_GESTURE) || !ovt_num(v, &x)) { *why = "zone: show is for button and gesture zones"; return 0; } z.show = x != 0;
        } else if (!strcmp(k, "label")) {
            size_t n = strlen(v); if (!n || n > 6) { *why = "zone: a label is 1 to 6 characters"; return 0; }
            for (size_t i = 0; i < n; i++) if ((unsigned char)v[i] <= ' ' || (unsigned char)v[i] >= 127) { *why = "zone: a label is printable ASCII"; return 0; }
            memcpy(z.label, v, n + 1);
        } else if (!strcmp(k, "dist") || !strcmp(k, "slop") || !strcmp(k, "tap_ms") || !strcmp(k, "pulse")) {
            if (!ovt_num(v, &x) || x <= 0 || x > 60000) { *why = "zone: dist, slop, tap_ms, pulse are positive numbers"; return 0; }
            if (!strcmp(k, "dist")) z.dist_dp = x; else if (!strcmp(k, "slop")) z.tap_slop_dp = x; else if (!strcmp(k, "tap_ms")) z.tap_ms = (int)x; else z.pulse_ms = (int)x;
        } else {
            int d = ovt_dir_index(k);
            if (d < 0 || z.kind != OVT_ZONE_GESTURE || !ovt_binding(v, &z.g[d])) { *why = "zone: unknown key, or a binding that is not buttons, lstick.<dir>, rstick.<dir> or @action"; return 0; }
        }
    }
    if (have_rect != 15 || z.w <= 0 || z.h <= 0 || z.x + z.w > 1.0001f || z.y + z.h > 1.0001f) { *why = "zone: x, y, w, h must all be given and inside the window"; return 0; }
    if (z.kind == OVT_ZONE_BUTTON && !z.btn) { *why = "zone: a button zone needs btn="; return 0; }
    if (z.kind == OVT_ZONE_GESTURE) { int any = 0; for (int i = 0; i < OVT_G_N; i++) any |= ovt_bound(&z.g[i]); if (!any) { *why = "zone: a gesture zone needs at least one binding"; return 0; } }
    pr->z[pr->nz++] = z; return 1;
}

static inline int ovt_parse_remap(ovt_profile *pr, char **tok, int n, const char **why) {
    if (n < 3 || pr->nr >= OVT_MAX_REMAP) { *why = "remap: expected `remap <control> btn=...` (or too many)"; return 0; }
    ovt_remap r; memset(&r, 0, sizeof r); if (!ovt_name(tok[1], r.ctl)) { *why = "remap: bad control name"; return 0; }
    int got = 0;
    for (int i = 2; i < n; i++) {
        const char *k, *v; float x; if (!ovt_split_kv(tok[i], &k, &v)) { *why = "remap: expected key=value"; return 0; }
        if (!strcmp(k, "btn")) { if (!ovt_buttons(v, &r.btn)) { *why = "remap: btn is buttons joined by +"; return 0; } got = 1; }
        else if (!strcmp(k, "turbo")) { if (!ovt_num(v, &x) || x < 1 || x > 60) { *why = "remap: turbo is 1..60 Hz"; return 0; } r.turbo_hz = x; }
        else { *why = "remap: unknown key"; return 0; }
    }
    if (!got) { *why = "remap: btn is needed"; return 0; }
    for (int i = 0; i < pr->nr; i++) if (!strcmp(pr->r[i].ctl, r.ctl)) { *why = "remap: the control is already remapped"; return 0; }
    pr->r[pr->nr++] = r; return 1;
}
static inline ovt_move *ovt_move_for(ovt_profile *pr, const char *ctl) {
    for (int i = 0; i < pr->nm; i++) if (!strcmp(pr->m[i].ctl, ctl)) return &pr->m[i];
    if (pr->nm >= OVT_MAX_MOVES) return NULL;
    ovt_move *m = &pr->m[pr->nm++]; memset(m, 0, sizeof *m); snprintf(m->ctl, sizeof m->ctl, "%s", ctl); return m;
}

// Parse a touch.tsv. Rows are split on spaces and tabs; `#` starts a comment. Rows before the first `profile` row belong to a profile called "default". A row that is not
// understood is skipped and counted in f->rejected; the first reason is written to err (with its line number). Returns the number of rows skipped.
static inline int ovt_parse(const char *text, ovt_file *f, char *err, size_t errn) {
    memset(f, 0, sizeof *f); if (errn) err[0] = 0;
    ovt_profile *pr = NULL; int line_no = 0;
    for (const char *p = text; *p;) {
        const char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[512]; line_no++;
        if (len >= sizeof line) { len = 0; f->rejected++; if (errn && !err[0]) snprintf(err, errn, "line %d: too long", line_no); }
        else { memcpy(line, p, len); line[len] = 0; }
        p += (e ? (size_t)(e - p) + 1 : strlen(p));
        if (!len) continue;
        char *hash = strchr(line, '#'); if (hash) *hash = 0;
        char *tok[24]; int n = 0;
        for (char *t = strtok(line, " \t\r"); t; t = strtok(NULL, " \t\r")) { if (n == 24) { n = 25; break; } tok[n++] = t; }
        if (!n) continue;
        const char *why = NULL; int ok = 1;
        if (n == 25) { ok = 0; why = "too many fields"; }
        else if (!strcmp(tok[0], "profile")) {
            if (n != 2 || f->n >= OVT_MAX_PROFILES) { ok = 0; why = "profile: expected `profile <name>` (or too many profiles)"; }
            else {
                ovt_profile *np = &f->p[f->n]; memset(np, 0, sizeof *np);
                if (!ovt_name(tok[1], np->name)) { ok = 0; why = "profile: bad name"; }
                else { int dup = 0; for (int i = 0; i < f->n; i++) dup |= !strcmp(f->p[i].name, np->name); if (dup) { ok = 0; why = "profile: the name is already used"; } else pr = &f->p[f->n++]; }
            }
        } else {
            if (!pr && f->n < OVT_MAX_PROFILES && strcmp(tok[0], "swipe")) { pr = &f->p[f->n++]; memset(pr, 0, sizeof *pr); strcpy(pr->name, "default"); }
            if (!strcmp(tok[0], "swipe")) ok = ovt_parse_swipe(f, tok, n, &why);
            else if (!pr) { ok = 0; why = "no profile to put this row in"; }
            else if (!strcmp(tok[0], "zone")) ok = ovt_parse_zone(pr, tok, n, &why);
            else if (!strcmp(tok[0], "remap")) ok = ovt_parse_remap(pr, tok, n, &why);
            else if (!strcmp(tok[0], "hide")) {
                ovt_move *m = n == 2 ? ovt_move_for(pr, tok[1]) : NULL;
                if (!m || !ovt_name(tok[1], m->ctl)) { ok = 0; why = "hide: expected `hide <control>`"; } else m->hide = 1;
            } else if (!strcmp(tok[0], "move")) {
                ovt_move tmp; memset(&tmp, 0, sizeof tmp); int got = 0;
                if (n < 3 || !ovt_name(tok[1], tmp.ctl)) { ok = 0; why = "move: expected `move <control> x=.. y=.. [scale=..]`"; }
                for (int i = 2; ok && i < n; i++) {
                    const char *k, *v; float x;
                    if (!ovt_split_kv(tok[i], &k, &v) || !ovt_num(v, &x)) { ok = 0; why = "move: expected key=number"; }
                    else if (!strcmp(k, "x") && x >= 0 && x <= 1) { tmp.x = x; got |= 1; } else if (!strcmp(k, "y") && x >= 0 && x <= 1) { tmp.y = x; got |= 2; }
                    else if (!strcmp(k, "scale") && x >= 0.5f && x <= 2) tmp.scale = x; else { ok = 0; why = "move: x, y are 0..1 and scale 0.5..2"; }
                }
                if (ok && (got == 3 || got == 0) && (got == 3 || tmp.scale > 0)) {
                    ovt_move *m = ovt_move_for(pr, tmp.ctl);
                    if (!m) { ok = 0; why = "move: too many moved controls"; } else { if (got == 3) { m->has_pos = 1; m->x = tmp.x; m->y = tmp.y; } if (tmp.scale > 0) m->scale = tmp.scale; }
                } else if (ok) { ok = 0; why = "move: x and y go together; give them or a scale"; }
            } else if (!strcmp(tok[0], "opacity")) {
                float x; if (n != 2 || !ovt_num(tok[1], &x) || x < 20 || x > 80) { ok = 0; why = "opacity: 20..80"; } else pr->opacity = (int)x;
            } else { ok = 0; why = "unknown row"; }
        }
        if (!ok) { f->rejected++; if (errn && !err[0]) snprintf(err, errn, "line %d: %s", line_no, why ? why : "bad row"); }
    }
    // the swipe zones' presets, by name (a zone that names none that exists is dropped, not guessed)
    for (int i = 0; i < f->n; i++) {
        ovt_profile *q = &f->p[i]; int w = 0;
        for (int j = 0; j < q->nz; j++) {
            ovt_zone *z = &q->z[j];
            if (z->kind == OVT_ZONE_SWIPE && z->preset_name[0]) {
                z->preset = ovt_presets_find(f, z->preset_name);
                if (z->preset < 0) { f->rejected++; if (errn && !err[0]) snprintf(err, errn, "zone %s: unknown swipe preset %s", z->name, z->preset_name); continue; }
            }
            q->z[w++] = *z;
        }
        q->nz = w;
    }
    return f->rejected;
}

// The built-in "mobile" profile: the left half is a floating stick (a double tap holds L3), the right half turns the view by swiping.
static const char OVT_MOBILE[] =
    "profile\tmobile\n"
    "swipe\tcamera\n"
    "zone\tmove\tstick\tx=0\ty=0\tw=0.5\th=1\tstick=l\tfree=1\tdbl=ls\n"
    "zone\tlook\tswipe\tx=0.5\ty=0\tw=0.5\th=1\tstick=r\tpreset=camera\n";

// ---------------------------------------------------------------- the runtime
#define OVT_PTRS 32
#define OVT_MAX_CATCH_UP_MS 256
#define OVT_ACTQ 8
#define OVT_TICK_US 8000   // the tick thread's period (front_android.c); ov_swipe.h does not depend on it: it smooths in real time
typedef struct {
    int used, zone, gesture, dbl, has_mo; float sx, sy, x, y, cx, cy, maxd, kdx, kdy; int64_t t0; ovs_motion mo;
} ovt_cap;
typedef struct {
    const ovt_file *file; const ovt_profile *prof;
    float W, H, y0, bh, density, short_edge, radius[2];
    ov_input in; ovt_cap cap[OVT_PTRS]; ovi_tap taps[OVT_MAX_ZONES];
    int64_t now, tick_t; int has_tick, pulse_serial;
    int actq[OVT_ACTQ], na, haptic;
} ovt;

static inline void ovt_cancel_all(ovt *r) {
    memset(r->cap, 0, sizeof r->cap); memset(r->taps, 0, sizeof r->taps); ovi_reset(&r->in); r->has_tick = 0; r->na = 0;
}
// Window w x h pixels; the gamepad's window is the band y0..y0+bh (the whole window when no picture sits above it); density: pixels per dp; radius[]: the full deflection of a
// left / right stick zone in pixels. Any input in progress ends.
static inline void ovt_configure(ovt *r, const ovt_file *f, int profile, float w, float h, float y0, float bh, float density, float rl, float rr) {
    ovt_cancel_all(r); r->now = 0; r->file = f; r->prof = f && profile >= 0 && profile < f->n ? &f->p[profile] : NULL;
    r->W = w; r->H = h; r->y0 = y0; r->bh = bh > 0 ? bh : h; r->density = density > 0 ? density : 1; r->short_edge = fminf(w, r->bh); r->radius[0] = rl; r->radius[1] = rr;
}
static inline int ovt_zone_at(const ovt *r, float x, float y) {   // the newest zone under the point, -1 none
    if (!r->prof) return -1;
    for (int i = r->prof->nz - 1; i >= 0; i--) {
        const ovt_zone *z = &r->prof->z[i];
        float rx = z->x * r->W, ry = r->y0 + z->y * r->bh, rw = z->w * r->W, rh = z->h * r->bh;
        if (x >= rx && x < rx + rw && y >= ry && y < ry + rh) return i;
    }
    return -1;
}
static inline int64_t ovt_time(ovt *r, int64_t t) { if (t > r->now) r->now = t; return r->now; }
static inline float ovt_clamp(float v, float lo, float hi) { return lo > hi ? (lo + hi) / 2 : v < lo ? lo : v > hi ? hi : v; }
static inline void ovt_act(ovt *r, int a) { if (a && r->na < OVT_ACTQ) r->actq[r->na++] = a; }
static inline int ovt_next_action(ovt *r) { if (!r->na) return 0; int a = r->actq[0]; memmove(r->actq, r->actq + 1, (size_t)(--r->na) * sizeof *r->actq); return a; }
static inline int ovt_take_haptic(ovt *r) { int h = r->haptic; r->haptic = 0; return h; }

static inline const ovs_preset *ovt_preset(const ovt *r, const ovt_zone *z) {
    static ovs_preset def; def = ovs_default();
    return z->preset >= 0 && r->file && z->preset < r->file->np ? &r->file->presets[z->preset] : &def;
}
static inline ov_vec ovt_dir_vec(int d) {   // a stick direction's vector (y up)
    static const float s = 0.70710677f;
    switch (d) { case OVT_G_UP: return (ov_vec){0, 1}; case OVT_G_UP_RIGHT: return (ov_vec){s, s}; case OVT_G_RIGHT: return (ov_vec){1, 0}; case OVT_G_DOWN_RIGHT: return (ov_vec){s, -s};
                 case OVT_G_DOWN: return (ov_vec){0, -1}; case OVT_G_DOWN_LEFT: return (ov_vec){-s, -s}; case OVT_G_LEFT: return (ov_vec){-1, 0}; case OVT_G_UP_LEFT: return (ov_vec){-s, s}; default: return (ov_vec){0, 0}; }
}
static inline float ovt_dir_angle(int d) {   // screen angle (y down)
    switch (d) { case OVT_G_UP: return -(float)M_PI / 2; case OVT_G_UP_RIGHT: return -(float)M_PI / 4; case OVT_G_RIGHT: return 0; case OVT_G_DOWN_RIGHT: return (float)M_PI / 4;
                 case OVT_G_DOWN: return (float)M_PI / 2; case OVT_G_DOWN_LEFT: return 3 * (float)M_PI / 4; case OVT_G_LEFT: return (float)M_PI; case OVT_G_UP_LEFT: return -3 * (float)M_PI / 4; default: return 0; }
}
// The mapped direction nearest the movement: a swipe toward a direction nobody mapped resolves to the closest one that is mapped.
static inline int ovt_direction(float dx, float dy, const ovt_zone *z) {
    float a = atan2f(dy, dx), best = 99; int pick = -1;
    for (int d = OVT_G_UP; d < OVT_G_N; d++) {
        if (!ovt_bound(&z->g[d])) continue;
        float delta = fabsf(a - ovt_dir_angle(d)); if (delta > (float)M_PI) delta = 2 * (float)M_PI - delta;
        if (delta < best) { best = delta; pick = d; }
    }
    return pick;
}

static inline void ovt_apply(ovt *r, int src, const ovt_bind *b, int64_t now) {   // hold a binding on a source
    if (b->btn) ovi_buttons(&r->in, src, b->btn, 0, now);
    if (b->stick >= 0) ovi_stick(&r->in, src, b->stick, ovt_dir_vec(b->sdir));
}
static inline void ovt_pulse(ovt *r, const ovt_zone *z, const ovt_bind *b, int64_t now) {
    if (!ovt_bound(b)) return;
    ovt_act(r, b->action);
    if (b->btn || b->stick >= 0) ovi_pulse(&r->in, 100 + (++r->pulse_serial % 1000), b->btn, b->stick, b->stick >= 0 ? ovt_dir_vec(b->sdir) : (ov_vec){0, 0}, now, z->pulse_ms);
    r->haptic = 1;
}

static inline void ovt_update_stick(ovt *r, ovt_cap *c, const ovt_zone *z) {
    float rad = r->radius[z->stick]; if (rad <= 0) return;
    if (z->free_follow) {   // the centre follows a thumb that goes past the rim, so the thumb stays on the edge and the way back is felt at once
        float dx = c->x - c->cx, dy = c->y - c->cy, d = hypotf(dx, dy);
        if (d > rad) { float s = rad / d; c->cx = c->x - dx * s; c->cy = c->y - dy * s; }
    }
    float dx, dy; ovi_stick_curve(c->x - c->cx, c->y - c->cy, rad, z->stick, &dx, &dy);
    c->kdx = dx; c->kdy = dy;
    ovi_stick(&r->in, 1 + (int)(c - r->cap), z->stick, (ov_vec){dx, -dy});
}

static inline int ovt_needs_tick(const ovt *r);
static inline int ovt_down(ovt *r, int id, float x, float y, int64_t t) {   // 1: a zone took the finger
    if (id < 0 || id >= OVT_PTRS || !isfinite(x) || !isfinite(y) || !r->prof) return 0;
    int64_t now = ovt_time(r, t);
    if (!r->has_tick || !ovt_needs_tick(r)) { r->tick_t = now; r->has_tick = 1; }   // nothing was being ticked: the clock starts now, so the idle time is not the first tick's "the app was away"
    if (r->cap[id].used) return 1;
    int zi = ovt_zone_at(r, x, y); if (zi < 0) return 0;
    for (int i = 0; i < OVT_PTRS; i++) if (r->cap[i].used && r->cap[i].zone == zi) return 0;   // a zone has one finger: a second one is the game's
    const ovt_zone *z = &r->prof->z[zi]; ovt_cap *c = &r->cap[id]; int src = 1 + id;
    memset(c, 0, sizeof *c); c->used = 1; c->zone = zi; c->gesture = -1; c->sx = c->x = c->cx = x; c->sy = c->y = c->cy = y; c->t0 = now;
    if (z->kind == OVT_ZONE_STICK) {
        float rad = r->radius[z->stick];
        c->cx = ovt_clamp(x, rad, r->W - rad); c->cy = ovt_clamp(y, r->y0 + rad, r->y0 + r->bh - rad);
        c->dbl = z->dbl_btn && ovi_tap_double(&r->taps[zi], x, y, now, z->tap_ms, z->tap_slop_dp * r->density);
        r->haptic = 1;
        ovi_stick(&r->in, src, z->stick, (ov_vec){0, 0});
        if (c->dbl) ovi_buttons(&r->in, src, z->dbl_btn, 0, now);
        ovt_update_stick(r, c, z);
    } else if (z->kind == OVT_ZONE_SWIPE) {
        ovs_init(&c->mo, ovt_preset(r, z), r->density, r->short_edge, now); c->has_mo = 1;
        ovi_stick(&r->in, src, z->stick, (ov_vec){0, 0});
    } else if (z->kind == OVT_ZONE_BUTTON) {
        ovi_buttons(&r->in, src, z->btn, z->turbo_hz, now); r->haptic = 1;
    }
    return 1;
}

static inline void ovt_recognize(ovt *r, ovt_cap *c, const ovt_zone *z, int64_t now) {
    if (c->gesture >= 0 || c->maxd < z->dist_dp * r->density) return;
    int d = ovt_direction(c->x - c->sx, c->y - c->sy, z); if (d < 0) return;
    c->gesture = d;
    if (z->immediate) {
        const ovt_bind *b = &z->g[d];
        if (z->hold) { ovt_act(r, b->action); ovt_apply(r, 1 + (int)(c - r->cap), b, now); r->haptic = 1; } else ovt_pulse(r, z, b, now);
    }
}

static inline void ovt_move_to(ovt *r, int id, float x, float y, int64_t t) {
    if (id < 0 || id >= OVT_PTRS || !isfinite(x) || !isfinite(y) || !r->cap[id].used) return;
    ovt_cap *c = &r->cap[id]; const ovt_zone *z = &r->prof->z[c->zone]; int64_t now = ovt_time(r, t);
    float dx = x - c->x, dy = y - c->y; c->x = x; c->y = y; c->maxd = fmaxf(c->maxd, hypotf(x - c->sx, y - c->sy));
    if (z->kind == OVT_ZONE_STICK) ovt_update_stick(r, c, z);
    else if (z->kind == OVT_ZONE_SWIPE) ovs_move(&c->mo, dx, dy, now);
    else if (z->kind == OVT_ZONE_GESTURE) ovt_recognize(r, c, z, now);
}

static inline void ovt_release_cap(ovt *r, int id) { r->cap[id].used = 0; ovi_release(&r->in, 1 + id); }

static inline void ovt_up(ovt *r, int id, float x, float y, int64_t t) {
    if (id < 0 || id >= OVT_PTRS || !r->cap[id].used) return;
    int64_t now = ovt_time(r, t);
    if (isfinite(x) && isfinite(y)) ovt_move_to(r, id, x, y, now);
    ovt_cap *c = &r->cap[id]; const ovt_zone *z = &r->prof->z[c->zone];
    int shortp = now - c->t0 <= z->tap_ms && c->maxd <= z->tap_slop_dp * r->density;
    if (z->kind == OVT_ZONE_GESTURE) {
        if (c->gesture >= 0 && !z->immediate) ovt_pulse(r, z, &z->g[c->gesture], now);
        else if (c->gesture < 0 && shortp) ovt_pulse(r, z, &z->g[OVT_G_TAP], now);
    } else if (z->kind == OVT_ZONE_STICK && z->dbl_btn && !c->dbl && shortp) ovi_tap_note(&r->taps[c->zone], c->sx, c->sy, now);
    ovt_release_cap(r, id);
}
static inline void ovt_cancel(ovt *r, int id) {
    if (id < 0 || id >= OVT_PTRS || !r->cap[id].used) return;
    r->taps[r->cap[id].zone].valid = 0; ovt_release_cap(r, id);
}

static inline void ovt_tick(ovt *r, int64_t t) {
    int64_t now = ovt_time(r, t); if (!r->has_tick) { r->tick_t = now; r->has_tick = 1; }
    int64_t elapsed = now - r->tick_t;
    if (elapsed > OVT_MAX_CATCH_UP_MS) {   // the app was away: a camera must not jump by what it missed
        for (int i = 0; i < OVT_PTRS; i++) if (r->cap[i].used && r->cap[i].has_mo) { ovs_reset(&r->cap[i].mo, now); ovi_stick(&r->in, 1 + i, r->prof->z[r->cap[i].zone].stick, (ov_vec){0, 0}); }
        r->tick_t = now;
    } else if (elapsed > 0) {
        for (int i = 0; i < OVT_PTRS; i++) if (r->cap[i].used && r->cap[i].has_mo) ovi_stick(&r->in, 1 + i, r->prof->z[r->cap[i].zone].stick, ovs_tick(&r->cap[i].mo, now, elapsed));
        r->tick_t = now;
    }
    ovi_tick(&r->in, now);
}
static inline int ovt_needs_tick(const ovt *r) { for (int i = 0; i < OVT_PTRS; i++) if (r->cap[i].used && r->cap[i].has_mo) return 1; return ovi_needs_tick(&r->in); }
static inline int ovt_active(const ovt *r) { for (int i = 0; i < OVT_PTRS; i++) if (r->cap[i].used) return 1; return ovi_any(&r->in); }
static inline int ovt_held_by_zone(const ovt *r, int id) { return id >= 0 && id < OVT_PTRS && r->cap[id].used; }

// A drawn button held (key: the caller's; mask 0 or ovt_unhold ends it) with a remapped combination, and a turbo rate.
static inline void ovt_hold(ovt *r, int key, uint64_t mask, float hz, int64_t t) { ovi_buttons(&r->in, 200 + key, mask, hz, ovt_time(r, t)); }
static inline void ovt_unhold(ovt *r, int key) { ovi_release(&r->in, 200 + key); }
static inline void ovt_output(const ovt *r, uint64_t *btn, ov_vec st[2]) { ovi_resolve(&r->in, btn, st); }
// The zones to draw: the i-th zone of the profile with show=1 (rect: x, y, w, h as fractions of the gamepad's window), 0 when there are no more
static inline int ovt_shown(const ovt_profile *p, int i, float rect[4], const char **label) {
    if (!p) return 0;
    for (int k = 0, n = 0; k < p->nz; k++) if (p->z[k].show && n++ == i) { rect[0] = p->z[k].x; rect[1] = p->z[k].y; rect[2] = p->z[k].w; rect[3] = p->z[k].h; *label = p->z[k].label; return 1; }
    return 0;
}
// What a stick's drawing shows: whether a zone holds it, where its centre is (ox, oy < 0: at the stick's own place) and the knob's offset (-1..1, y down)
static inline int ovt_view(const ovt *r, int side, float *ox, float *oy, float *kx, float *ky) {
    for (int i = 0; i < OVT_PTRS; i++) {
        const ovt_cap *c = &r->cap[i]; if (!c->used) continue;
        const ovt_zone *z = &r->prof->z[c->zone]; if (z->kind == OVT_ZONE_GESTURE || z->stick != side) continue;
        if (z->kind == OVT_ZONE_STICK) { *ox = c->cx; *oy = c->cy; *kx = c->kdx; *ky = c->kdy; }
        else { *ox = *oy = -1; *kx = c->mo.out.x; *ky = -c->mo.out.y; }
        return 1;
    }
    return 0;
}
