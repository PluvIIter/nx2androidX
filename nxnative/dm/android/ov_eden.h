// Android port: reads the touch layouts of the Eden Android fork (eden-android-touch: its "eden-touch-bundle" files, or a whole touch library) and runs them. The format, the
// sanitizer, the geometry and the runtime follow the Kotlin sources of that fork (overlay/touch: model/TouchModels.kt, store/TouchValidator.kt, store/TouchSanitizer.kt,
// runtime/TouchRuntime.kt, runtime/TouchHitGeometry.kt), Copyright 2026 Eden Emulator Project, GPL-3.0-or-later; this is a rewrite in C with no Android in it
// (tests/test_overlay_eden.py compiles it on the host).
//
//   * every control type: button (with turbo, and the actions switch template and cycle appearance), button group (four face keys or a d-pad), stick (a visible circle, or an
//     invisible touch area; free-follow, dead zone, a button on push or on a double tap), swipe (the camera, ov_swipe.h), gesture (a tap and eight directions, buttons and/or a stick)
//   * saved screens: a layout is placed for the screen it was made on; any other screen gets the base screen scaled to fit and centred, as the fork does
//   * appearance presets (colour and opacity groups that a button cycles), the layout's own opacity and colour
//   * a control or file the fork would refuse is dropped with its reason, never the whole file (the fork's own import does the same); the rest of the layout runs
//
// Differences from the fork, on purpose: a bad cosmetic flag (borders on a control that has no area, hide-self) is normalised, not a reason to drop the control; a visible stick is the
// circle of its diameter (dp) centred in its box; the Visibility control, which the fork retired, is disabled as the fork's sanitizer does; and the buttons Home and Capture are accepted
// but send nothing (the pad has no bit for them).
#pragma once
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dm_input.h"
#include "ov_input.h"
#include "ov_items.h"
#include "ov_swipe.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------------------------------------------------------------- JSON (small, bounded: a file is data, never code)
typedef struct { uint8_t t; int next, child, key, str; double num; } ej_node;   // t: 'z' null, 'b' bool (num 0/1), '#' number, 's' string, 'a' array, 'o' object
typedef struct { ej_node *n; int nn, cap; char *a; int an, acap; const char *err; } ej_doc;
#define EJ_MAX_NODES 200000
#define EJ_MAX_DEPTH 24
static inline int ej_new(ej_doc *d, uint8_t t) {
    if (d->nn >= EJ_MAX_NODES) { d->err = "too many values"; return -1; }
    if (d->nn == d->cap) { int c = d->cap ? d->cap * 2 : 1024; ej_node *p = (ej_node *)realloc(d->n, (size_t)c * sizeof *p); if (!p) { d->err = "out of memory"; return -1; } d->n = p; d->cap = c; }
    ej_node *n = &d->n[d->nn]; memset(n, 0, sizeof *n); n->t = t; n->next = n->child = n->key = n->str = -1; return d->nn++;
}
static inline int ej_put(ej_doc *d, const char *s, int len) {   // an arena string, NUL-terminated; its offset
    if (d->an + len + 1 > d->acap) { int c = d->acap ? d->acap * 2 : 4096; while (c < d->an + len + 1) c *= 2; char *p = (char *)realloc(d->a, (size_t)c); if (!p) { d->err = "out of memory"; return -1; } d->a = p; d->acap = c; }
    memcpy(d->a + d->an, s, (size_t)len); d->a[d->an + len] = 0; int off = d->an; d->an += len + 1; return off;
}
static inline const char *ej_s(const ej_doc *d, int off) { return off < 0 ? "" : d->a + off; }
static inline void ej_ws(const char **p) { while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r') (*p)++; }
static inline int ej_hex4(const char *p) { int v = 0; for (int i = 0; i < 4; i++) { int c = (unsigned char)p[i]; v <<= 4; if (c >= '0' && c <= '9') v |= c - '0'; else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10; else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10; else return -1; } return v; }
static inline int ej_utf8(char *o, uint32_t c) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63)); return 4;
}
static inline int ej_string(ej_doc *d, const char **pp) {   // after the opening quote; the arena offset, -1 on error
    const char *p = *pp; char *buf = NULL; int n = 0, cap = 0, bad = 0;
    for (;;) {
        unsigned char c = (unsigned char)*p;
        if (!c) { bad = 1; d->err = "a string is not closed"; break; }
        if (c == '"') { p++; break; }
        if (c < 0x20) { bad = 1; d->err = "a control character in a string"; break; }
        char tmp[4]; int k = 1;
        if (c == '\\') {
            p++; c = (unsigned char)*p; k = 1;
            switch (c) {
            case '"': case '\\': case '/': tmp[0] = (char)c; p++; break;
            case 'b': tmp[0] = '\b'; p++; break; case 'f': tmp[0] = '\f'; p++; break; case 'n': tmp[0] = '\n'; p++; break;
            case 'r': tmp[0] = '\r'; p++; break; case 't': tmp[0] = '\t'; p++; break;
            case 'u': {
                int u = ej_hex4(p + 1); if (u < 0) { bad = 1; d->err = "a bad \\u escape"; break; } p += 5;
                if (u >= 0xD800 && u < 0xDC00) { int lo = p[0] == '\\' && p[1] == 'u' ? ej_hex4(p + 2) : -1; if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); p += 6; } else u = 0xFFFD; }
                else if (u >= 0xDC00 && u < 0xE000) u = 0xFFFD;
                k = ej_utf8(tmp, (uint32_t)u); break; }
            default: bad = 1; d->err = "a bad escape"; break;
            }
            if (bad) break;
        } else { tmp[0] = (char)c; p++; }
        if (n + k + 1 > cap) { int nc = cap ? cap * 2 : 64; char *q = (char *)realloc(buf, (size_t)nc); if (!q) { bad = 1; d->err = "out of memory"; break; } buf = q; cap = nc; }
        memcpy(buf + n, tmp, (size_t)k); n += k;
    }
    int off = -1; if (!bad) off = ej_put(d, buf ? buf : "", n);
    free(buf); *pp = p; return bad ? -1 : off;
}
static inline int ej_value(ej_doc *d, const char **pp, int depth);
static inline int ej_container(ej_doc *d, const char **pp, int depth, int obj) {
    const char *p = *pp; int me = ej_new(d, obj ? 'o' : 'a'); if (me < 0) return -1;
    char close = obj ? '}' : ']'; ej_ws(&p);
    if (*p == close) { *pp = p + 1; return me; }
    int last = -1;
    for (;;) {
        int key = -1; ej_ws(&p);
        if (obj) { if (*p != '"') { d->err = "an object key is not a string"; return -1; } p++; key = ej_string(d, &p); if (key < 0) return -1; ej_ws(&p); if (*p != ':') { d->err = "a ':' is missing"; return -1; } p++; }
        int v = ej_value(d, &p, depth + 1); if (v < 0) return -1;
        d->n[v].key = key; if (last < 0) d->n[me].child = v; else d->n[last].next = v; last = v;
        ej_ws(&p);
        if (*p == ',') { p++; continue; }
        if (*p == close) { p++; break; }
        d->err = "a ',' or a closing bracket is missing"; return -1;
    }
    *pp = p; return me;
}
static inline int ej_value(ej_doc *d, const char **pp, int depth) {
    if (depth > EJ_MAX_DEPTH) { d->err = "nested too deep"; return -1; }
    const char *p = *pp; ej_ws(&p); int v;
    if (*p == '{') { p++; v = ej_container(d, &p, depth, 1); }
    else if (*p == '[') { p++; v = ej_container(d, &p, depth, 0); }
    else if (*p == '"') { p++; int s = ej_string(d, &p); if (s < 0) return -1; v = ej_new(d, 's'); if (v >= 0) d->n[v].str = s; }
    else if (!strncmp(p, "true", 4)) { p += 4; v = ej_new(d, 'b'); if (v >= 0) d->n[v].num = 1; }
    else if (!strncmp(p, "false", 5)) { p += 5; v = ej_new(d, 'b'); }
    else if (!strncmp(p, "null", 4)) { p += 4; v = ej_new(d, 'z'); }
    else if (*p == '-' || (*p >= '0' && *p <= '9')) {
        char tmp[48]; int n = 0; while (n < 47 && (isdigit((unsigned char)p[n]) || p[n] == '-' || p[n] == '+' || p[n] == '.' || p[n] == 'e' || p[n] == 'E')) { tmp[n] = p[n]; n++; }
        tmp[n] = 0; char *e; double x = strtod(tmp, &e); if (e == tmp || *e) { d->err = "a bad number"; return -1; }
        p += n; v = ej_new(d, '#'); if (v >= 0) d->n[v].num = x;
    } else { d->err = "an unexpected character"; return -1; }
    if (v < 0) return -1; *pp = p; return v;
}
static inline int ej_parse(ej_doc *d, const char *text) {   // the root node, -1 on error (d->err says why); free with ej_free
    memset(d, 0, sizeof *d);
    if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text += 3;
    const char *p = text; int root = ej_value(d, &p, 0); if (root < 0) { if (!d->err) d->err = "bad JSON"; return -1; }
    ej_ws(&p); if (*p) { d->err = "text after the value"; return -1; }
    return root;
}
static inline void ej_free(ej_doc *d) { free(d->n); free(d->a); memset(d, 0, sizeof *d); }
static inline int ej_get(const ej_doc *d, int obj, const char *key) {   // the member's node, -1 when absent (or obj is not an object)
    if (obj < 0 || d->n[obj].t != 'o') return -1;
    for (int c = d->n[obj].child; c >= 0; c = d->n[c].next) if (!strcmp(ej_s(d, d->n[c].key), key)) return c;
    return -1;
}
static inline int ej_count(const ej_doc *d, int arr) { int n = 0; if (arr >= 0 && d->n[arr].t == 'a') for (int c = d->n[arr].child; c >= 0; c = d->n[c].next) n++; return n; }

// A field read: 1 present and right, 0 absent (the default stays in *out), -1 present and wrong
static inline int ejf_num(const ej_doc *d, int obj, const char *key, float *out) { int v = ej_get(d, obj, key); if (v < 0 || d->n[v].t == 'z') return 0; if (d->n[v].t != '#' || !isfinite(d->n[v].num)) return -1; *out = (float)d->n[v].num; return 1; }
static inline int ejf_int(const ej_doc *d, int obj, const char *key, int64_t *out) { int v = ej_get(d, obj, key); if (v < 0 || d->n[v].t == 'z') return 0; if (d->n[v].t != '#' || !isfinite(d->n[v].num) || fabs(d->n[v].num) > 9e15) return -1; *out = (int64_t)d->n[v].num; return 1; }
static inline int ejf_bool(const ej_doc *d, int obj, const char *key, int *out) { int v = ej_get(d, obj, key); if (v < 0 || d->n[v].t == 'z') return 0; if (d->n[v].t != 'b') return -1; *out = (int)d->n[v].num; return 1; }
static inline int ejf_str(const ej_doc *d, int obj, const char *key, char *out, size_t n) {   // a longer string is cut at a character
    int v = ej_get(d, obj, key); if (v < 0 || d->n[v].t == 'z') return 0; if (d->n[v].t != 's') return -1;
    const char *s = ej_s(d, d->n[v].str); size_t len = strlen(s); if (len >= n) { len = n - 1; while (len && ((unsigned char)s[len] & 0xC0) == 0x80) len--; }
    memcpy(out, s, len); out[len] = 0; return 1;
}

// ---------------------------------------------------------------- the model (defaults as the fork's data classes)
#define OVE_ID 40
#define OVE_MAX_TPL 8
#define OVE_MAX_CTL 64
#define OVE_MAX_SCR 8
#define OVE_MAX_PRESETS 16
#define OVE_MAX_APP 8
#define OVE_MAX_GROUPS 8
#define OVE_MAX_REMOVED 32
enum { OVE_BUTTON, OVE_GROUP, OVE_STICK, OVE_SWIPE, OVE_GESTURE, OVE_VISIBILITY };
enum { OVE_ACT_NONE, OVE_ACT_TOGGLE, OVE_ACT_SWITCH, OVE_ACT_APPEARANCE };
enum { OVE_G_TAP, OVE_G_UP, OVE_G_UP_RIGHT, OVE_G_RIGHT, OVE_G_DOWN_RIGHT, OVE_G_DOWN, OVE_G_DOWN_LEFT, OVE_G_LEFT, OVE_G_UP_LEFT, OVE_G_N };
typedef struct { float x, y, w, h; } ove_rect;
typedef struct { uint64_t mask; int ok, turbo; float hz; } ove_bind;   // ok: the fork would take it (at least one button, all valid, a rate 1..60)
typedef struct { char text[16]; ove_bind b; } ove_key;
typedef struct { int used; uint64_t mask; int stick, dir; } ove_gest;   // stick -1 none
typedef struct {
    char id[OVE_ID], name[32], text[24]; int type; ove_rect bounds; int enabled, locked; float opacity; int has_color; uint32_t color; int haptics, hide_self;
    int show_border, show_text, show_fill, circle; ove_bind bind; int action; char target[OVE_ID], app_id[OVE_ID];
    int dpad; ove_key key[4];
    int stick_right, free_stick, trigger_only, max_defl; float deadzone, diameter; int aux, aux_double;
    char swipe_id[OVE_ID]; int preset;
    int diag, release, hold; float dist; int pulse_ms, tap_ms; float slop; ove_gest g[OVE_G_N];
    int bad_field;                  // a field of the wrong type: the control is dropped
} ove_ctl;
typedef struct { char id[OVE_ID]; ove_rect r; } ove_place;
typedef struct { char id[OVE_ID], name[32]; float w, h; ove_place p[OVE_MAX_CTL + 8]; int np; } ove_screen;
typedef struct { int has_color; uint32_t color; int has_ov; float ov; } ove_agroup;
typedef struct { char id[OVE_ID], name[32]; ove_agroup g[OVE_MAX_GROUPS]; int n; } ove_appearance;
typedef struct {
    char id[OVE_ID], name[32]; ove_ctl c[OVE_MAX_CTL]; int nc; ove_screen s[OVE_MAX_SCR]; int ns; char base[OVE_ID]; int base_i;
    float global_opacity; int has_gcolor; uint32_t gcolor; int has_defop; float defop, ctlop; int has_ctlop;
    ove_agroup legacy[OVE_MAX_GROUPS]; int nlegacy;
} ove_tpl;
typedef struct { char id[OVE_ID], name[32]; ovs_preset p; } ove_preset;
typedef struct {
    ove_tpl *t; int nt; ove_preset pr[OVE_MAX_PRESETS]; int np; ove_appearance ap[OVE_MAX_APP]; int na; char default_id[OVE_ID];
    int removed;                    // controls and presets left out, with the first reasons
    char why[OVE_MAX_REMOVED][96];
} ove_lib;

static inline void ove_note(ove_lib *l, const char *what, const char *name, const char *why) {
    if (l->removed < OVE_MAX_REMOVED) snprintf(l->why[l->removed], sizeof l->why[0], "%s \"%.30s\": %.40s", what, name, why);
    l->removed++;
}
// the fork's button numbers: 0..15 are the pad's bits in order (A B X Y L3 R3 L R ZL ZR + - left up right down), 18 Home and 19 Capture are valid and send nothing
static inline int ove_button_ok(int id) { return (id >= 0 && id <= 15) || id == 18 || id == 19; }
static inline uint64_t ove_button_bit(int id) { return id >= 0 && id <= 15 ? 1ull << id : 0; }
static inline int ove_read_buttons(const ej_doc *d, int arr, ove_bind *b) {   // 1 fine, 0 absent, -1 wrong
    if (arr < 0 || d->n[arr].t == 'z') return 0; if (d->n[arr].t != 'a') return -1;
    int ok = 1, n = 0; b->mask = 0;
    for (int c = d->n[arr].child; c >= 0; c = d->n[c].next) { if (d->n[c].t != '#' || !isfinite(d->n[c].num)) return -1; int id = (int)d->n[c].num; if (!ove_button_ok(id)) ok = 0; else b->mask |= ove_button_bit(id); n++; }
    b->ok = ok && n > 0; return 1;
}
static inline int ove_bind_of(const ej_doc *d, int o, ove_bind *b) {   // o: the ButtonBinding object itself; the defaults when a member is absent
    int bad = 0; float hz = b->hz; int turbo = b->turbo;
    int r = ove_read_buttons(d, ej_get(d, o, "buttons"), b); if (r < 0) bad = 1;
    if (ejf_bool(d, o, "turbo", &turbo) < 0) bad = 1;
    if (ejf_num(d, o, "frequencyHz", &hz) < 0) bad = 1;
    b->turbo = turbo; b->hz = hz; if (!(isfinite(hz) && hz >= 1 && hz <= 60)) b->ok = 0;
    return !bad;
}
static inline ove_bind ove_bind_default(uint64_t mask, int ok) { ove_bind b; memset(&b, 0, sizeof b); b.mask = mask; b.ok = ok; b.hz = 8; return b; }
static inline int ove_enum(const char *s, const char *const *names, int n) { for (int i = 0; i < n; i++) if (!strcmp(s, names[i])) return i; return -1; }
static const char *const OVE_DIRS[OVE_G_N] = {"TAP", "UP", "UP_RIGHT", "RIGHT", "DOWN_RIGHT", "DOWN", "DOWN_LEFT", "LEFT", "UP_LEFT"};
static inline int ove_is_area(const ove_ctl *c) { return c->type == OVE_SWIPE || c->type == OVE_GESTURE || (c->type == OVE_STICK && c->trigger_only); }
static inline int ove_visible_stick(const ove_ctl *c) { return c->type == OVE_STICK && !c->trigger_only; }

// ---------------------------------------------------------------- reading
static inline void ove_ctl_defaults(ove_ctl *c) {
    memset(c, 0, sizeof *c);
    c->type = OVE_BUTTON; c->bounds = (ove_rect){0, 0, 64, 64}; c->enabled = 1; c->opacity = 0.7f; c->haptics = 1; snprintf(c->text, sizeof c->text, "A"); c->circle = 1;
    c->bind = ove_bind_default(1ull << 0, 1); c->action = OVE_ACT_NONE;
    static const char *const face[4] = {"X", "A", "B", "Y"}; static const int fb[4] = {2, 0, 1, 3};
    for (int k = 0; k < 4; k++) { snprintf(c->key[k].text, sizeof c->key[k].text, "%s", face[k]); c->key[k].b = ove_bind_default(1ull << fb[k], 1); }
    c->stick_right = 1; c->deadzone = 0.1f; c->diameter = 96; c->aux = -1; c->preset = -1; c->release = 1; c->hold = 1; c->dist = 32; c->pulse_ms = 100; c->tap_ms = 250; c->slop = 12;
    for (int g = 0; g < OVE_G_N; g++) c->g[g].stick = -1;
}
static inline int ove_read_rect(const ej_doc *d, int o, ove_rect *r) {   // 1 fine, 0 absent, -1 wrong; a missing member is the fork's default
    if (o < 0 || d->n[o].t == 'z') return 0; if (d->n[o].t != 'o') return -1;
    int bad = 0; if (ejf_num(d, o, "x", &r->x) < 0) bad = 1; if (ejf_num(d, o, "y", &r->y) < 0) bad = 1; if (ejf_num(d, o, "width", &r->w) < 0) bad = 1; if (ejf_num(d, o, "height", &r->h) < 0) bad = 1;
    return bad ? -1 : 1;
}
static inline int ove_read_gest(const ej_doc *d, int o, ove_gest *g) {
    int bad = 0; ove_bind b = ove_bind_default(0, 0);
    int r = ove_read_buttons(d, ej_get(d, o, "buttons"), &b); if (r < 0) bad = 1;
    g->used = 1; g->mask = b.mask; g->stick = -1; g->dir = OVE_G_UP;
    int sv = ej_get(d, o, "stick");
    if (sv >= 0 && d->n[sv].t == 's') { const char *s = ej_s(d, d->n[sv].str); if (!strcmp(s, "LEFT")) g->stick = 0; else if (!strcmp(s, "RIGHT")) g->stick = 1; else bad = 1; } else if (sv >= 0 && d->n[sv].t != 'z') bad = 1;
    char dir[24] = ""; if (ejf_str(d, o, "direction", dir, sizeof dir) < 0) bad = 1; else if (dir[0]) { int di = ove_enum(dir, OVE_DIRS, OVE_G_N); if (di < 0) bad = 1; else g->dir = di; }
    if (!(g->mask || b.ok) && g->stick < 0) g->used = 2;   // empty: invalid (the fork: "Choose buttons and/or a stick direction")
    if (r > 0 && !b.ok && g->stick < 0) g->used = 2;       // a button the fork does not know
    if (g->stick >= 0 && g->dir == OVE_G_TAP) g->used = 2;
    if (g->used == 1) g->used = 1;
    return !bad;
}
static inline void ove_parse_control(const ej_doc *d, int o, ove_ctl *c) {
    ove_ctl_defaults(c); char tmp[24]; int ib = 0; float f; int64_t n;
#define OVE_BAD(r) do { if ((r) < 0) c->bad_field = 1; } while (0)
    OVE_BAD(ejf_str(d, o, "id", c->id, sizeof c->id)); OVE_BAD(ejf_str(d, o, "name", c->name, sizeof c->name));
    if (ejf_str(d, o, "type", tmp, sizeof tmp) != 0) { static const char *const T[6] = {"BUTTON", "BUTTON_GROUP", "STICK", "SWIPE", "GESTURE", "VISIBILITY"}; int t = ove_enum(tmp, T, 6); if (t < 0) c->bad_field = 1; else c->type = t; }
    { int r = ove_read_rect(d, ej_get(d, o, "bounds"), &c->bounds); OVE_BAD(r); }
    OVE_BAD(ejf_bool(d, o, "enabled", &c->enabled)); OVE_BAD(ejf_bool(d, o, "locked", &c->locked)); OVE_BAD(ejf_num(d, o, "opacity", &c->opacity));
    { int r = ejf_int(d, o, "color", &n); OVE_BAD(r); if (r > 0) { c->has_color = 1; c->color = (uint32_t)n; } }
    OVE_BAD(ejf_bool(d, o, "haptics", &c->haptics)); OVE_BAD(ejf_bool(d, o, "hideSelf", &c->hide_self));
    OVE_BAD(ejf_bool(d, o, "showBorder", &c->show_border)); OVE_BAD(ejf_bool(d, o, "showText", &c->show_text)); OVE_BAD(ejf_bool(d, o, "showFill", &c->show_fill));
    OVE_BAD(ejf_str(d, o, "text", c->text, sizeof c->text));
    if (ejf_str(d, o, "shape", tmp, sizeof tmp) != 0) { if (!strcmp(tmp, "CIRCLE")) c->circle = 1; else if (!strcmp(tmp, "RECTANGLE")) c->circle = 0; else c->bad_field = 1; }
    { int bo = ej_get(d, o, "binding"); if (bo >= 0 && d->n[bo].t == 'o') { c->bind.mask = 0; c->bind.ok = 0; if (!ove_bind_of(d, bo, &c->bind)) c->bad_field = 1; } else if (bo >= 0 && d->n[bo].t != 'z') c->bad_field = 1; }
    if (ejf_str(d, o, "buttonAction", tmp, sizeof tmp) != 0) { static const char *const A[4] = {"NONE", "TOGGLE_VISIBILITY", "SWITCH_TEMPLATE", "APPEARANCE"}; int a = ove_enum(tmp, A, 4); if (a < 0) c->bad_field = 1; else c->action = a; }
    OVE_BAD(ejf_str(d, o, "targetTemplateId", c->target, sizeof c->target)); OVE_BAD(ejf_str(d, o, "appearancePresetId", c->app_id, sizeof c->app_id));
    if (ejf_str(d, o, "groupStyle", tmp, sizeof tmp) != 0) { if (!strcmp(tmp, "FACE")) c->dpad = 0; else if (!strcmp(tmp, "DPAD")) c->dpad = 1; else c->bad_field = 1; }
    { int ko = ej_get(d, o, "groupKeys");
      if (ko >= 0 && d->n[ko].t == 'a') {
          if (ej_count(d, ko) != 4) c->bad_field = 1;   // "A button group requires four keys"
          else { int k = 0; for (int e = d->n[ko].child; e >= 0; e = d->n[e].next, k++) {
              if (d->n[e].t != 'o') { c->bad_field = 1; continue; }
              c->key[k].text[0] = 0; OVE_BAD(ejf_str(d, e, "text", c->key[k].text, sizeof c->key[k].text));
              c->key[k].b = ove_bind_default(0, 0); int bo = ej_get(d, e, "binding"); if (bo >= 0 && d->n[bo].t == 'o') { if (!ove_bind_of(d, bo, &c->key[k].b)) c->bad_field = 1; } else if (bo < 0) c->key[k].b.ok = 0; else c->bad_field = 1; } }
      } else if (ko >= 0 && d->n[ko].t != 'z') c->bad_field = 1; }
    if (ejf_str(d, o, "stickTarget", tmp, sizeof tmp) != 0) { if (!strcmp(tmp, "LEFT")) c->stick_right = 0; else if (!strcmp(tmp, "RIGHT")) c->stick_right = 1; else c->bad_field = 1; }
    OVE_BAD(ejf_bool(d, o, "freeStick", &c->free_stick)); OVE_BAD(ejf_bool(d, o, "triggerOnly", &c->trigger_only)); OVE_BAD(ejf_bool(d, o, "maximumDeflection", &c->max_defl));
    OVE_BAD(ejf_num(d, o, "stickDeadzone", &c->deadzone)); OVE_BAD(ejf_num(d, o, "stickDiameter", &c->diameter));
    { int r = ejf_int(d, o, "auxiliaryButton", &n); OVE_BAD(r); if (r > 0) c->aux = n >= -1 && n < 64 ? (int)n : 99; }
    if (ejf_str(d, o, "auxiliaryMode", tmp, sizeof tmp) != 0) { if (!strcmp(tmp, "PUSH")) c->aux_double = 0; else if (!strcmp(tmp, "DOUBLE_TAP")) c->aux_double = 1; else c->bad_field = 1; }
    OVE_BAD(ejf_str(d, o, "swipePresetId", c->swipe_id, sizeof c->swipe_id)); OVE_BAD(ejf_bool(d, o, "diagonalGestures", &c->diag));
    if (ejf_str(d, o, "gestureTiming", tmp, sizeof tmp) != 0) { if (!strcmp(tmp, "RELEASE")) c->release = 1; else if (!strcmp(tmp, "IMMEDIATE")) c->release = 0; else c->bad_field = 1; }
    OVE_BAD(ejf_bool(d, o, "gestureHold", &c->hold)); OVE_BAD(ejf_num(d, o, "gestureDistance", &c->dist));
    { int r = ejf_int(d, o, "gesturePulseMs", &n); OVE_BAD(r); if (r > 0) c->pulse_ms = n < 0 ? 0 : n > 100000 ? 100000 : (int)n; }
    { int r = ejf_int(d, o, "tapTimeoutMs", &n); OVE_BAD(r); if (r > 0) c->tap_ms = n < 0 ? 0 : n > 100000 ? 100000 : (int)n; }
    OVE_BAD(ejf_num(d, o, "tapSlop", &c->slop));
    { int go = ej_get(d, o, "gestures");
      if (go >= 0 && d->n[go].t == 'o') for (int e = d->n[go].child; e >= 0; e = d->n[e].next) {
          int di = ove_enum(ej_s(d, d->n[e].key), OVE_DIRS, OVE_G_N); if (di < 0 || d->n[e].t != 'o') { c->bad_field = 1; continue; }
          if (!ove_read_gest(d, e, &c->g[di])) c->bad_field = 1;
      } else if (go >= 0 && d->n[go].t != 'z') c->bad_field = 1; }
    (void)ib; (void)f;
#undef OVE_BAD
}
static inline int ove_read_agroup(const ej_doc *d, int o, ove_agroup *g) {
    int64_t n; float f; memset(g, 0, sizeof *g); int bad = 0;
    int r = ejf_int(d, o, "color", &n); if (r < 0) bad = 1; else if (r > 0) { g->has_color = 1; g->color = (uint32_t)n; }
    r = ejf_num(d, o, "overlayOpacity", &f); if (r < 0) bad = 1; else if (r > 0) { g->has_ov = 1; g->ov = f; }
    return !bad;
}
static inline int ove_read_agroups(const ej_doc *d, int arr, ove_agroup *g, int *n) {   // up to OVE_MAX_GROUPS; 0 when wrong
    *n = 0; if (arr < 0 || d->n[arr].t != 'a') return arr < 0;
    for (int e = d->n[arr].child; e >= 0; e = d->n[e].next) { if (*n >= OVE_MAX_GROUPS) break; if (d->n[e].t != 'o' || !ove_read_agroup(d, e, &g[*n])) return 0; (*n)++; }
    return 1;
}
static inline int ove_screen_valid(const ove_screen *s) { return isfinite(s->w) && isfinite(s->h) && s->w > 0 && s->h > 0; }
static inline void ove_parse_screen(const ej_doc *d, int o, ove_screen *s) {
    memset(s, 0, sizeof *s); s->w = 960; s->h = 432; snprintf(s->name, sizeof s->name, "Landscape");
    int bad = ejf_str(d, o, "id", s->id, sizeof s->id) < 0; bad |= ejf_str(d, o, "name", s->name, sizeof s->name) < 0; bad |= ejf_num(d, o, "width", &s->w) < 0; bad |= ejf_num(d, o, "height", &s->h) < 0;
    if (bad) s->w = 0;   // a wrong member: the screen's size is no size, and its layout is refused
    int po = ej_get(d, o, "placements");
    if (po >= 0 && d->n[po].t == 'o') for (int e = d->n[po].child; e >= 0; e = d->n[e].next) {
        if (s->np >= OVE_MAX_CTL + 8) break; ove_rect r = {0, 0, 64, 64};
        if (ove_read_rect(d, e, &r) < 0) r = (ove_rect){0, 0, 0, 0};   // a wrong placement is never inside the screen: its control is dropped
        snprintf(s->p[s->np].id, OVE_ID, "%s", ej_s(d, d->n[e].key)); s->p[s->np].r = r; s->np++;
    }
}
static inline const ove_rect *ove_place_of(const ove_screen *s, const char *id) { for (int i = 0; i < s->np; i++) if (!strcmp(s->p[i].id, id)) return &s->p[i].r; return NULL; }
// where a control sits on a saved screen: its own placement there, else the base screen's (or its box) scaled to fit and centred (TouchGeometry.savedBounds)
static inline ove_rect ove_saved(const ove_tpl *t, const ove_screen *scr, const ove_ctl *c) {
    const ove_rect *own = ove_place_of(scr, c->id); if (own) return *own;
    const ove_screen *base = &t->s[t->base_i]; const ove_rect *bp = ove_place_of(base, c->id); ove_rect r = bp ? *bp : c->bounds;
    if (scr == base) return r;
    float k = fminf(scr->w / base->w, scr->h / base->h);
    return (ove_rect){(scr->w - base->w * k) / 2 + r.x * k, (scr->h - base->h * k) / 2 + r.y * k, r.w * k, r.h * k};
}
static inline int ove_rect_ok(ove_rect r, float w, float h) {
    return isfinite(r.x) && isfinite(r.y) && isfinite(r.w) && isfinite(r.h) && r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= w + 0.01f && r.y + r.h <= h + 0.01f;
}

static inline int ove_find_preset(const ove_lib *l, const char *id) { for (int i = 0; i < l->np; i++) if (!strcmp(l->pr[i].id, id)) return i; return -1; }
static inline int ove_find_appearance(const ove_lib *l, const char *id) { for (int i = 0; i < l->na; i++) if (!strcmp(l->ap[i].id, id)) return i; return -1; }
static inline int ove_find_tpl(const ove_lib *l, const char *id) { for (int i = 0; i < l->nt; i++) if (!strcmp(l->t[i].id, id)) return i; return -1; }

static inline int ove_read_preset(const ej_doc *d, int o, ove_preset *pr) {   // 0: not an object or a wrong member
    memset(pr, 0, sizeof *pr); pr->p = ovs_default(); snprintf(pr->name, sizeof pr->name, "Default camera"); int bad = 0, v; int64_t n; ovs_preset *p = &pr->p;
    if (d->n[o].t != 'o') return 0;
    if (ejf_str(d, o, "id", pr->id, sizeof pr->id) < 0) bad = 1; if (ejf_str(d, o, "name", pr->name, sizeof pr->name) < 0) bad = 1;
    if (ejf_num(d, o, "sensitivityX", &p->sens_x) < 0) bad = 1; if (ejf_num(d, o, "sensitivityY", &p->sens_y) < 0) bad = 1;
    if (ejf_bool(d, o, "invertX", &p->invert_x) < 0) bad = 1; if (ejf_bool(d, o, "invertY", &p->invert_y) < 0) bad = 1; if (ejf_bool(d, o, "swapAxes", &p->swap_axes) < 0) bad = 1;
    char sc[16]; v = ejf_str(d, o, "scale", sc, sizeof sc); if (v < 0) bad = 1; else if (v > 0) { if (!strcmp(sc, "DP")) p->scale_dp = 1; else if (!strcmp(sc, "SHORT_EDGE")) p->scale_dp = 0; else bad = 1; }
    if (ejf_num(d, o, "deadzone", &p->deadzone) < 0) bad = 1; if (ejf_num(d, o, "exponent", &p->exponent) < 0) bad = 1; if (ejf_num(d, o, "maximumSpeed", &p->max_speed) < 0) bad = 1;
    if (ejf_num(d, o, "smoothingMs", &p->smoothing_ms) < 0) bad = 1; if (ejf_num(d, o, "turnSmoothingMs", &p->turn_smoothing_ms) < 0) bad = 1;
    v = ejf_int(d, o, "stopTimeoutMs", &n); if (v < 0) bad = 1; else if (v > 0) p->stop_ms = n < -1 ? -1 : n > 1000000 ? 1000000 : n;
    int co = ej_get(d, o, "curve");
    if (co >= 0 && d->n[co].t == 'a') { for (int e = d->n[co].child; e >= 0; e = d->n[e].next) {
        float in = 0, out = 0; if (d->n[e].t != 'o' || ejf_num(d, e, "input", &in) < 0 || ejf_num(d, e, "output", &out) < 0) { bad = 1; break; }
        if (p->curve_n >= OVS_CURVE_MAX) { bad = 1; break; } p->curve_in[p->curve_n] = in; p->curve_out[p->curve_n] = out; p->curve_n++; } }
    else if (co >= 0 && d->n[co].t != 'z') bad = 1;
    return !bad;
}
static inline const char *ove_check_ctl(const ove_lib *l, const ove_tpl *t, const ove_ctl *c) {   // NULL: fine; else why the fork would refuse it
    if (c->bad_field) return "a field has the wrong type";
    if (!c->id[0]) return "no id";
    if (!(isfinite(c->opacity) && c->opacity >= 0 && c->opacity <= 1)) return "opacity is not 0..1";
    switch (c->type) {
    case OVE_BUTTON:
        if (c->action == OVE_ACT_NONE && !c->bind.ok) return "invalid or empty button mapping";
        if (c->action == OVE_ACT_APPEARANCE && ove_find_appearance(l, c->app_id) < 0) return "missing appearance preset";
        if (c->action == OVE_ACT_SWITCH) { int ti = ove_find_tpl(l, c->target); if (ti >= 0 && &l->t[ti] == t) return "cannot switch to itself"; }   // (a target that is not in the file stays: an export carries one template, the button still belongs on the screen and does nothing)
        break;
    case OVE_GROUP: for (int k = 0; k < 4; k++) if (!c->key[k].b.ok) return "a key has an invalid or empty button mapping"; break;
    case OVE_STICK:
        if (!(isfinite(c->deadzone) && c->deadzone >= 0 && c->deadzone < 1)) return "dead zone is not 0..1";
        if (!(isfinite(c->diameter) && c->diameter > 0)) return "diameter is not positive";
        if (c->aux != -1 && !ove_button_ok(c->aux)) return "invalid auxiliary button";
        if (c->tap_ms < 1 || c->tap_ms > 10000 || !(isfinite(c->slop) && c->slop >= 0)) return "bad tap time or slop";
        break;
    case OVE_SWIPE: if (c->preset < 0) return "missing swipe preset"; break;
    case OVE_GESTURE:
        if (!(isfinite(c->dist) && c->dist > 0)) return "gesture distance is not positive";
        if (c->pulse_ms < 1 || c->pulse_ms > 10000 || c->tap_ms < 1 || c->tap_ms > 10000 || !(isfinite(c->slop) && c->slop >= 0)) return "bad pulse, tap time or slop";
        for (int g = 0; g < OVE_G_N; g++) if (c->g[g].used == 2) return "a gesture has no buttons or stick, or a bad one";
        break;
    default: break;
    }
    for (int s = 0; s < t->ns; s++) if (!ove_rect_ok(ove_saved(t, &t->s[s], c), t->s[s].w, t->s[s].h)) return "outside a saved screen";
    return NULL;
}
static inline void ove_sanitize_tpl(ove_lib *l, ove_tpl *t) {   // TouchSanitizer: the controls the fork would refuse go, the retired ones are disabled
    int kept = 0; ove_ctl *c = t->c;
    for (int i = 0; i < t->nc; i++) {
        int dup = !c[i].id[0]; for (int j = 0; j < kept && !dup; j++) if (!strcmp(c[j].id, c[i].id)) dup = 1;
        if (dup) { ove_note(l, "control", c[i].name[0] ? c[i].name : c[i].text, c[i].id[0] ? "duplicate id" : "no id"); continue; }
        if (kept != i) c[kept] = c[i];
        kept++;
    }
    t->nc = kept; int legacy_made = -1;
    for (int i = 0; i < t->nc; i++) {
        ove_ctl *k = &c[i];
        if (k->type == OVE_VISIBILITY || k->action == OVE_ACT_TOGGLE) {   // retired in the fork: a disabled button
            k->type = OVE_BUTTON; k->action = OVE_ACT_NONE; k->bind = ove_bind_default(1, 1); k->target[0] = k->app_id[0] = 0; k->enabled = 0; k->hide_self = 0;
        } else if (k->action == OVE_ACT_APPEARANCE && ove_find_appearance(l, k->app_id) < 0) {
            if (t->nlegacy > 0 && l->na < OVE_MAX_APP) {
                if (legacy_made < 0) { ove_appearance *a = &l->ap[l->na]; memset(a, 0, sizeof *a); snprintf(a->id, OVE_ID, "legacy-%.20s", t->id); snprintf(a->name, sizeof a->name, "%.20s appearance", t->name);
                    for (int g = 0; g < t->nlegacy; g++) a->g[g] = t->legacy[g]; a->n = t->nlegacy; legacy_made = l->na++; }
                snprintf(k->app_id, OVE_ID, "%s", l->ap[legacy_made].id);
            } else { k->action = OVE_ACT_NONE; k->bind = ove_bind_default(1, 1); k->app_id[0] = 0; k->enabled = 0; }
        }
        if (k->type == OVE_SWIPE) k->preset = ove_find_preset(l, k->swipe_id);
        if (!ove_is_area(k)) { k->show_border = k->show_text = k->show_fill = 0; }   // borders are for areas (the fork refuses them elsewhere; here: ignored)
        if (k->show_text || k->show_fill) k->show_border = 1;
        if (k->type != OVE_STICK) k->trigger_only = 0;
        k->hide_self = 0;
    }
}
static inline void ove_finish(ove_lib *l) {
    for (int ti = 0; ti < l->nt; ti++) ove_sanitize_tpl(l, &l->t[ti]);
    for (int ti = 0; ti < l->nt; ti++) {   // refuse what the fork would: one control at a time, the rest of the layout stays
        ove_tpl *t = &l->t[ti]; int out = 0;
        for (int i = 0; i < t->nc; i++) {
            const char *why = ove_check_ctl(l, t, &t->c[i]);
            if (why) { ove_note(l, "control", t->c[i].name[0] ? t->c[i].name : t->c[i].text, why); continue; }
            if (out != i) t->c[out] = t->c[i]; out++;
        }
        t->nc = out;
    }
}
static inline void ove_free(ove_lib *l) { if (!l) return; free(l->t); free(l); }
// Reads a layout file: an "eden-touch-bundle" (what the fork exports) or a whole library (what it keeps). NULL with *err on a file that is not one; otherwise a library
// with every control the fork would take (ove_lib.removed counts the ones left out, ove_lib.why the first reasons).
static inline ove_lib *ove_load(const char *text, char *err, size_t errn) {
    ej_doc d; int root = ej_parse(&d, text); ove_lib *l = NULL; const char *e = NULL;
    if (root < 0) { snprintf(err, errn, "not JSON: %s", d.err ? d.err : "?"); ej_free(&d); return NULL; }
    if (d.n[root].t != 'o') { e = "the top level is not an object"; goto fail; }
    { char fmt[32] = ""; int v = ejf_str(&d, root, "format", fmt, sizeof fmt); if (v < 0 || (v > 0 && strcmp(fmt, "eden-touch-bundle"))) { e = "not an eden-touch-bundle"; goto fail; } }
    { int64_t ver = 1; if (ejf_int(&d, root, "version", &ver) < 0 || ver != 1) { e = "unsupported version"; goto fail; } }
    l = (ove_lib *)calloc(1, sizeof *l); if (!l) { e = "out of memory"; goto fail; }
    l->t = (ove_tpl *)calloc(OVE_MAX_TPL, sizeof *l->t); if (!l->t) { e = "out of memory"; goto fail; }
    ejf_str(&d, root, "defaultTemplateId", l->default_id, sizeof l->default_id);
    { int po = ej_get(&d, root, "presets");   // swipe presets first: a camera control needs its preset
      if (po >= 0 && d.n[po].t == 'a') for (int e2 = d.n[po].child; e2 >= 0; e2 = d.n[e2].next) {
          ove_preset pr; int ok = ove_read_preset(&d, e2, &pr); const char *why = !ok ? "a member has the wrong type" : !pr.id[0] ? "no id" : !pr.name[0] ? "no name" : !ovs_valid(&pr.p) ? "the values are out of range" : ove_find_preset(l, pr.id) >= 0 ? "duplicate id" : l->np >= OVE_MAX_PRESETS ? "too many presets" : NULL;
          if (why) { ove_note(l, "swipe preset", pr.name, why); continue; }
          l->pr[l->np++] = pr; } }
    { int ao = ej_get(&d, root, "appearancePresets");
      if (ao >= 0 && d.n[ao].t == 'a') for (int e2 = d.n[ao].child; e2 >= 0; e2 = d.n[e2].next) {
          ove_appearance a; memset(&a, 0, sizeof a); int ok = d.n[e2].t == 'o'; snprintf(a.name, sizeof a.name, "Default appearance");
          if (ok) { ejf_str(&d, e2, "id", a.id, sizeof a.id); ejf_str(&d, e2, "name", a.name, sizeof a.name); ok = ove_read_agroups(&d, ej_get(&d, e2, "groups"), a.g, &a.n); }
          if (ok && ej_get(&d, e2, "groups") < 0) { a.n = 1; }
          int bad = 0; for (int g = 0; g < a.n; g++) if (a.g[g].has_ov && !(isfinite(a.g[g].ov) && a.g[g].ov >= 0 && a.g[g].ov <= 3)) bad = 1;
          const char *why = !ok ? "a member has the wrong type" : !a.id[0] ? "no id" : !a.name[0] ? "no name" : a.n < 1 ? "no group" : bad ? "overlay opacity is not 0..3" : ove_find_appearance(l, a.id) >= 0 ? "duplicate id" : l->na >= OVE_MAX_APP ? "too many presets" : NULL;
          if (why) { ove_note(l, "appearance preset", a.name, why); continue; }
          l->ap[l->na++] = a; } }
    { int to = ej_get(&d, root, "templates");
      if (to >= 0 && d.n[to].t == 'a') for (int e2 = d.n[to].child; e2 >= 0; e2 = d.n[e2].next) {
          if (d.n[e2].t != 'o') { ove_note(l, "template", "?", "not an object"); continue; }
          if (l->nt >= OVE_MAX_TPL) { ove_note(l, "template", "?", "too many templates"); continue; }
          ove_tpl *t = &l->t[l->nt]; memset(t, 0, sizeof *t); snprintf(t->name, sizeof t->name, "Default layout"); t->global_opacity = 1;
          int bad = 0; if (ejf_str(&d, e2, "id", t->id, sizeof t->id) < 0 || ejf_str(&d, e2, "name", t->name, sizeof t->name) < 0 || ejf_num(&d, e2, "globalOpacity", &t->global_opacity) < 0) bad = 1;
          { int64_t n; int r = ejf_int(&d, e2, "globalColor", &n); if (r < 0) bad = 1; else if (r > 0) { t->has_gcolor = 1; t->gcolor = (uint32_t)n; } }
          { float f; int r = ejf_num(&d, e2, "defaultOpacity", &f); if (r < 0) bad = 1; else if (r > 0) { t->has_defop = 1; t->defop = f; } r = ejf_num(&d, e2, "controlOpacity", &f); if (r < 0) bad = 1; else if (r > 0) { t->has_ctlop = 1; t->ctlop = f; } }
          if (!ove_read_agroups(&d, ej_get(&d, e2, "appearanceGroups"), t->legacy, &t->nlegacy)) bad = 1;
          ejf_str(&d, e2, "baseScreenId", t->base, sizeof t->base);
          int so = ej_get(&d, e2, "screens");
          if (so >= 0 && d.n[so].t == 'a') for (int e3 = d.n[so].child; e3 >= 0 && t->ns < OVE_MAX_SCR; e3 = d.n[e3].next) { if (d.n[e3].t != 'o') { bad = 1; break; } ove_parse_screen(&d, e3, &t->s[t->ns]); t->ns++; }
          else if (so < 0) { ove_screen *s = &t->s[0]; memset(s, 0, sizeof *s); s->w = 960; s->h = 432; t->ns = 1; }
          else bad = 1;
          const char *why = bad ? "a member has the wrong type" : !t->id[0] ? "no id" : !t->name[0] ? "no name" : ove_find_tpl(l, t->id) >= 0 ? "duplicate id" : t->ns < 1 ? "no saved screen" : !(t->global_opacity >= 0 && t->global_opacity <= 3) ? "global opacity is not 0..3" :
                            (t->has_defop && !(t->defop >= 0 && t->defop <= 1)) || (t->has_ctlop && !(t->ctlop >= 0 && t->ctlop <= 1)) ? "default opacity is not 0..1" : NULL;
          for (int s = 0; s < t->ns && !why; s++) if (!ove_screen_valid(&t->s[s]) || !t->s[s].id[0]) why = "a saved screen has no id or a bad size";
          if (!why) { t->base_i = 0; if (!t->base[0]) snprintf(t->base, OVE_ID, "%s", t->s[0].id); int found = 0; for (int s = 0; s < t->ns; s++) if (!strcmp(t->s[s].id, t->base)) { t->base_i = s; found = 1; } if (!found) { t->base_i = 0; snprintf(t->base, OVE_ID, "%s", t->s[0].id); } }
          if (why) { ove_note(l, "template", t->name, why); continue; }
          int co = ej_get(&d, e2, "controls");
          if (co >= 0 && d.n[co].t == 'a') for (int e3 = d.n[co].child; e3 >= 0; e3 = d.n[e3].next) {
              if (d.n[e3].t != 'o') { ove_note(l, "control", "?", "not an object"); continue; }
              if (t->nc >= OVE_MAX_CTL) { ove_note(l, "control", "?", "too many controls"); continue; }
              ove_parse_control(&d, e3, &t->c[t->nc++]); }
          l->nt++; } }
    if (l->nt == 0) { e = "the file has no usable layout"; goto fail; }
    for (int ti = 0; ti < l->nt; ti++) for (int i = 0; i < l->t[ti].nc; i++) if (l->t[ti].c[i].type == OVE_SWIPE) l->t[ti].c[i].preset = ove_find_preset(l, l->t[ti].c[i].swipe_id);
    ove_finish(l);
    ej_free(&d); return l;
fail:
    snprintf(err, errn, "%s", e); ej_free(&d); ove_free(l); return NULL;
}

// ---------------------------------------------------------------- the runtime (TouchRuntime.kt, TouchHitGeometry.kt)
#define OVE_PTRS 32
#define OVE_MAX_CATCH_UP_MS 256
#define OVE_ACTQ 8
enum { OVE_Q_NONE, OVE_Q_TEMPLATE, OVE_Q_APPEARANCE };
typedef struct {
    int used, ctl, key, dbl, has_mo, gesture; uint32_t active; int pend; float x, y, sx, sy, cx, cy, maxd, vx, vy; int64_t t0; ovs_motion mo;
} ove_cap;
typedef struct { int kind, idx; } ove_act;
typedef struct {
    const ove_lib *lib; int ti; const ove_tpl *t;
    ove_rect pl[OVE_MAX_CTL]; uint8_t hit[OVE_MAX_CTL]; int nhit;
    float W, H, density, short_edge;
    ov_input in; ove_cap cap[OVE_PTRS]; ovi_tap taps[OVE_MAX_CTL];
    int64_t now, tick_t; int has_tick, serial, haptic;
    ove_act q[OVE_ACTQ]; int nq;
    int app_idx[OVE_MAX_APP], app_active, app_has_color, app_has_ov; uint32_t app_color; float app_ov;
} ove;

static inline void ove_cancel_all(ove *r) { memset(r->cap, 0, sizeof r->cap); memset(r->taps, 0, sizeof r->taps); ovi_reset(&r->in); r->has_tick = 0; r->nq = 0; }
static inline ove_rect ove_circle(ove_rect b, float diameter) { return (ove_rect){b.x + b.w / 2 - diameter / 2, b.y + b.h / 2 - diameter / 2, diameter, diameter}; }
// The layout of template ti for a W x H gamepad window (the whole window, or the band under the picture), density pixels per dp. Any input in progress ends.
static inline void ove_configure(ove *r, const ove_lib *l, int ti, float W, float H, float density) {
    ove_cancel_all(r); r->now = 0; r->lib = l; r->ti = ti >= 0 && ti < l->nt ? ti : 0; r->t = &l->t[r->ti];
    r->W = W > 1 ? W : 1; r->H = H > 1 ? H : 1; r->density = density > 0 ? density : 1; r->short_edge = fminf(r->W, r->H);
    const ove_tpl *t = r->t; const ove_screen *s = &t->s[t->base_i];
    for (int i = 0; i < t->ns; i++) if (fabsf(t->s[i].w - r->W) < 0.5f && fabsf(t->s[i].h - r->H) < 0.5f) { s = &t->s[i]; break; }
    float k = fminf(r->W / s->w, r->H / s->h), ox = (r->W - s->w * k) / 2, oy = (r->H - s->h * k) / 2;
    for (int i = 0; i < t->nc; i++) {
        ove_rect b = ove_saved(t, s, &t->c[i]); r->pl[i] = (ove_rect){ox + b.x * k, oy + b.y * k, b.w * k, b.h * k};
        if (ove_visible_stick(&t->c[i])) r->pl[i] = ove_circle(r->pl[i], t->c[i].diameter * r->density);
    }
    r->nhit = 0;   // areas may overlap each other; the later one wins; the controls that are not areas come first
    for (int i = t->nc - 1; i >= 0; i--) if (t->c[i].enabled && !ove_is_area(&t->c[i])) r->hit[r->nhit++] = (uint8_t)i;
    for (int i = t->nc - 1; i >= 0; i--) if (t->c[i].enabled && ove_is_area(&t->c[i])) r->hit[r->nhit++] = (uint8_t)i;
}
static inline void ove_reset_appearance(ove *r) { memset(r->app_idx, 0, sizeof r->app_idx); r->app_active = r->app_has_color = r->app_has_ov = 0; }
static inline int ove_rect_has(ove_rect b, float x, float y) { return x >= b.x && x <= b.x + b.w && y >= b.y && y <= b.y + b.h; }
static inline int ove_circle_has(ove_rect b, float x, float y) { float rad = fminf(b.w, b.h) / 2, dx = x - b.x - b.w / 2, dy = y - b.y - b.h / 2; return dx * dx + dy * dy <= rad * rad; }
static inline void ove_face_key(ove_rect b, int k, ove_rect *o) {   // the four keys: top, right, bottom, left
    float size = fminf(b.w, b.h) / 3, cx = b.x + b.w / 2, cy = b.y + b.h / 2;
    switch (k) { case 0: *o = (ove_rect){cx - size / 2, b.y, size, size}; break; case 1: *o = (ove_rect){b.x + b.w - size, cy - size / 2, size, size}; break;
                 case 2: *o = (ove_rect){cx - size / 2, b.y + b.h - size, size, size}; break; default: *o = (ove_rect){b.x, cy - size / 2, size, size}; break; }
}
static inline int ove_key_at(ove_rect b, float x, float y) { for (int k = 0; k < 4; k++) { ove_rect o; ove_face_key(b, k, &o); if (ove_circle_has(o, x, y)) return k; } return -1; }
static inline int ove_dpad_has(ove_rect b, float x, float y) {
    if (!ove_rect_has(b, x, y)) return 0; float size = fminf(b.w, b.h) / 3;
    return fabsf(x - b.x - b.w / 2) <= size / 2 || fabsf(y - b.y - b.h / 2) <= size / 2;
}
static inline uint32_t ove_dpad_keys(ove_rect b, float x, float y) {   // up right down left as bits 0..3
    float dx = (x - b.x - b.w / 2) / (b.w / 2), dy = (y - b.y - b.h / 2) / (b.h / 2); uint32_t m = 0;
    if (dx * dx + dy * dy <= 0.04f) return 0;
    if (fabsf(dy) >= fabsf(dx) * 0.41421357f) m |= dy < 0 ? 1u : 4u;
    if (fabsf(dx) >= fabsf(dy) * 0.41421357f) m |= dx > 0 ? 2u : 8u;
    return m;
}
static inline int ove_contains(const ove *r, int ci, float x, float y) {
    const ove_ctl *c = &r->t->c[ci]; ove_rect b = r->pl[ci];
    if (ove_is_area(c)) return ove_rect_has(b, x, y);
    if (c->type == OVE_GROUP && !c->dpad) return ove_key_at(b, x, y) >= 0;
    if (c->type == OVE_GROUP) return ove_dpad_has(b, x, y);
    if (c->type == OVE_STICK || c->circle) return ove_circle_has(b, x, y);
    return ove_rect_has(b, x, y);
}
static inline int64_t ove_time(ove *r, int64_t t) { if (t > r->now) r->now = t; return r->now; }
static inline void ove_queue(ove *r, int kind, int idx) { if (r->nq < OVE_ACTQ) { r->q[r->nq].kind = kind; r->q[r->nq].idx = idx; r->nq++; } }
static inline int ove_next_action(ove *r, int *idx) { if (!r->nq) return OVE_Q_NONE; int k = r->q[0].kind; *idx = r->q[0].idx; memmove(r->q, r->q + 1, (size_t)(--r->nq) * sizeof *r->q); return k; }
static inline int ove_take_haptic(ove *r) { int h = r->haptic; r->haptic = 0; return h; }
static inline ov_vec ove_dir_vec(int d) {
    static const float s = 0.70710677f;
    switch (d) { case OVE_G_UP: return (ov_vec){0, 1}; case OVE_G_UP_RIGHT: return (ov_vec){s, s}; case OVE_G_RIGHT: return (ov_vec){1, 0}; case OVE_G_DOWN_RIGHT: return (ov_vec){s, -s};
                 case OVE_G_DOWN: return (ov_vec){0, -1}; case OVE_G_DOWN_LEFT: return (ov_vec){-s, -s}; case OVE_G_LEFT: return (ov_vec){-1, 0}; case OVE_G_UP_LEFT: return (ov_vec){-s, s}; default: return (ov_vec){0, 0}; }
}
static inline float ove_dir_angle(int d) {
    switch (d) { case OVE_G_UP: return -(float)M_PI / 2; case OVE_G_UP_RIGHT: return -(float)M_PI / 4; case OVE_G_RIGHT: return 0; case OVE_G_DOWN_RIGHT: return (float)M_PI / 4;
                 case OVE_G_DOWN: return (float)M_PI / 2; case OVE_G_DOWN_LEFT: return 3 * (float)M_PI / 4; case OVE_G_LEFT: return (float)M_PI; case OVE_G_UP_LEFT: return -3 * (float)M_PI / 4; default: return 0; }
}
static inline int ove_direction(float dx, float dy, const ove_ctl *c) {   // the mapped direction nearest the movement
    float a = atan2f(dy, dx), best = 99; int pick = -1;
    for (int d = OVE_G_UP; d < OVE_G_N; d++) {
        if (!c->g[d].used) continue; float delta = fabsf(a - ove_dir_angle(d)); if (delta > (float)M_PI) delta = 2 * (float)M_PI - delta;
        if (delta < best) { best = delta; pick = d; }
    }
    return pick;
}
static inline void ove_activate(ove *r, int src, const ove_bind *b, int64_t now) { if (b->mask) ovi_buttons(&r->in, src, b->mask, b->turbo ? b->hz : 0, now); }
static inline void ove_apply_gest(ove *r, int src, const ove_gest *g, int64_t now) {
    if (!g->used) return; if (g->mask) ovi_buttons(&r->in, src, g->mask, 0, now); if (g->stick >= 0) ovi_stick(&r->in, src, g->stick, ove_dir_vec(g->dir));
}
static inline void ove_pulse(ove *r, const ove_ctl *c, const ove_gest *g, int64_t now) {
    if (!g->used) return;
    ovi_pulse(&r->in, 1000 + (++r->serial % 5000), g->mask, g->stick, g->stick >= 0 ? ove_dir_vec(g->dir) : (ov_vec){0, 0}, now, c->pulse_ms);
}
static inline void ove_update_group(ove *r, ove_cap *cp, int64_t now) {
    const ove_ctl *c = &r->t->c[cp->ctl]; int ptr = (int)(cp - r->cap); uint32_t keys = c->dpad ? ove_dpad_keys(r->pl[cp->ctl], cp->x, cp->y) : (cp->key >= 0 ? 1u << cp->key : 0);
    for (int k = 0; k < 4; k++) {
        uint32_t bit = 1u << k, was = cp->active & bit, is = keys & bit;
        if (was && !is) ovi_release(&r->in, 100 + ptr * 8 + k);
        if (is && !was) { if (c->haptics) r->haptic = 1; ove_activate(r, 100 + ptr * 8 + k, &c->key[k].b, now); }
    }
    cp->active = keys;
}
static inline void ove_update_stick(ove *r, ove_cap *cp) {
    const ove_ctl *c = &r->t->c[cp->ctl]; float radius = c->diameter * r->density / 2; int src = 1 + (int)(cp - r->cap);
    if (c->free_stick) {   // the centre moves with the finger, so it stays on the edge
        float dx = cp->x - cp->cx, dy = cp->y - cp->cy, dist = hypotf(dx, dy);
        if (dist > radius) { float k = radius / dist; cp->cx = cp->x - dx * k; cp->cy = cp->y - dy * k; }
    }
    double dx = ((double)cp->x - cp->cx) / radius, dy = ((double)cp->cy - cp->y) / radius, len = hypot(dx, dy), mag;
    if (len <= c->deadzone) mag = 0; else if (c->max_defl) mag = 1; else { mag = (len - c->deadzone) / (1.0 - c->deadzone); if (mag > 1) mag = 1; }
    ov_vec v = {0, 0}; if (mag != 0) { v.x = (float)(dx / len * mag); v.y = (float)(dy / len * mag); }
    cp->vx = v.x; cp->vy = v.y; ovi_stick(&r->in, src, c->stick_right, v);
    if (c->aux >= 0) { int pressed = !c->aux_double ? mag > 0 : cp->dbl; ovi_buttons(&r->in, src, pressed ? ove_button_bit(c->aux) : 0, 0, r->now); }
}
static inline int ove_needs_tick(const ove *r);
// 1: the finger is the layout's (a control took it, or its control is already held: the finger is then ignored), 0: no control: the game's touch screen
static inline int ove_down(ove *r, int id, float x, float y, int64_t t) {
    if (id < 0 || id >= OVE_PTRS || !isfinite(x) || !isfinite(y) || !r->t) return 0;
    int64_t now = ove_time(r, t);
    if (!r->has_tick || !ove_needs_tick(r)) { r->tick_t = now; r->has_tick = 1; }
    if (r->cap[id].used) return 1;
    int ci = -1; for (int i = 0; i < r->nhit; i++) if (ove_contains(r, r->hit[i], x, y)) { ci = r->hit[i]; break; }
    if (ci < 0) return 0;
    const ove_ctl *c = &r->t->c[ci]; int key = c->type == OVE_GROUP && !c->dpad ? ove_key_at(r->pl[ci], x, y) : -1;
    int occupied = 0; for (int i = 0; i < OVE_PTRS; i++) if (r->cap[i].used && r->cap[i].ctl == ci && (key < 0 || r->cap[i].key == key)) occupied = 1;
    ove_cap *cp = &r->cap[id]; memset(cp, 0, sizeof *cp); cp->used = 1; cp->key = key; cp->gesture = -1; cp->pend = -1; cp->sx = cp->x = x; cp->sy = cp->y = y; cp->t0 = now;
    cp->cx = x; cp->cy = y; cp->ctl = -1;
    if (occupied) return 1;
    cp->ctl = ci; if (c->type != OVE_STICK) { cp->cx = r->pl[ci].x + r->pl[ci].w / 2; cp->cy = r->pl[ci].y + r->pl[ci].h / 2; }
    int src = 1 + id;
    switch (c->type) {
    case OVE_BUTTON:
        if (c->haptics) r->haptic = 1;
        if (c->action == OVE_ACT_APPEARANCE) { int ai = ove_find_appearance(r->lib, c->app_id); if (ai >= 0) ove_queue(r, OVE_Q_APPEARANCE, ai); }
        else if (c->action == OVE_ACT_SWITCH) { int ti = ove_find_tpl(r->lib, c->target);
            if (!c->bind.mask) { if (ti >= 0) ove_queue(r, OVE_Q_TEMPLATE, ti); } else { ove_activate(r, src, &c->bind, now); cp->pend = ti; } }
        else ove_activate(r, src, &c->bind, now);
        break;
    case OVE_GROUP: ove_update_group(r, cp, now); break;
    case OVE_STICK: {
        ovi_tap *tp = &r->taps[ci]; cp->dbl = c->aux_double && ovi_tap_double(tp, x, y, now, c->tap_ms, c->slop * r->density);
        if (c->haptics) r->haptic = 1;
        ovi_stick(&r->in, src, c->stick_right, (ov_vec){0, 0}); ove_update_stick(r, cp); break; }
    case OVE_SWIPE: ovs_init(&cp->mo, &r->lib->pr[c->preset].p, r->density, r->short_edge, now); cp->has_mo = 1; ovi_stick(&r->in, src, c->stick_right, (ov_vec){0, 0}); break;
    default: break;
    }
    return 1;
}
static inline void ove_recognize(ove *r, ove_cap *cp, int64_t now) {
    const ove_ctl *c = &r->t->c[cp->ctl];
    if (cp->gesture >= 0 || cp->maxd < c->dist * r->density) return;
    int d = ove_direction(cp->x - cp->sx, cp->y - cp->sy, c); if (d < 0) return;
    cp->gesture = d;
    if (!c->release) {
        if (c->haptics) r->haptic = 1;
        if (c->hold) ove_apply_gest(r, 1 + (int)(cp - r->cap), &c->g[d], now); else ove_pulse(r, c, &c->g[d], now);
    }
}
static inline void ove_move_to(ove *r, int id, float x, float y, int64_t t) {
    if (id < 0 || id >= OVE_PTRS || !isfinite(x) || !isfinite(y) || !r->cap[id].used) return;
    ove_cap *cp = &r->cap[id]; int64_t now = ove_time(r, t); float dx = x - cp->x, dy = y - cp->y;
    cp->x = x; cp->y = y; cp->maxd = fmaxf(cp->maxd, hypotf(x - cp->sx, y - cp->sy));
    if (cp->ctl < 0) return; const ove_ctl *c = &r->t->c[cp->ctl];
    switch (c->type) {
    case OVE_GROUP: if (c->dpad) ove_update_group(r, cp, now); break;
    case OVE_STICK: ove_update_stick(r, cp); break;
    case OVE_SWIPE: ovs_move(&cp->mo, dx, dy, now); break;
    case OVE_GESTURE: ove_recognize(r, cp, now); break;
    default: break;
    }
}
static inline void ove_release_cap(ove *r, int id) {
    ove_cap *cp = &r->cap[id]; for (int k = 0; k < 4; k++) if (cp->active >> k & 1) ovi_release(&r->in, 100 + id * 8 + k);
    ovi_release(&r->in, 1 + id); cp->used = 0;
}
static inline void ove_up(ove *r, int id, float x, float y, int64_t t) {
    if (id < 0 || id >= OVE_PTRS || !r->cap[id].used) return;
    int64_t now = ove_time(r, t); if (isfinite(x) && isfinite(y)) ove_move_to(r, id, x, y, now);
    ove_cap *cp = &r->cap[id]; int pend = cp->pend;
    if (cp->ctl >= 0) {
        const ove_ctl *c = &r->t->c[cp->ctl]; int shortp = now - cp->t0 <= c->tap_ms && cp->maxd <= c->slop * r->density;
        if (c->type == OVE_GESTURE) {
            if (cp->gesture >= 0 && c->release) { if (c->haptics) r->haptic = 1; ove_pulse(r, c, &c->g[cp->gesture], now); }
            else if (cp->gesture < 0 && shortp) { if (c->haptics) r->haptic = 1; ove_pulse(r, c, &c->g[OVE_G_TAP], now); }
        }
        if (c->type == OVE_STICK && !cp->dbl && shortp) ovi_tap_note(&r->taps[cp->ctl], cp->sx, cp->sy, now);
    }
    ove_release_cap(r, id);
    if (pend >= 0) ove_queue(r, OVE_Q_TEMPLATE, pend);
}
static inline void ove_cancel(ove *r, int id) {
    if (id < 0 || id >= OVE_PTRS || !r->cap[id].used) return;
    if (r->cap[id].ctl >= 0) r->taps[r->cap[id].ctl].valid = 0; ove_release_cap(r, id);
}
static inline void ove_tick(ove *r, int64_t t) {
    int64_t now = ove_time(r, t); if (!r->has_tick) { r->tick_t = now; r->has_tick = 1; }
    int64_t el = now - r->tick_t;
    for (int i = 0; i < OVE_PTRS; i++) { ove_cap *cp = &r->cap[i]; if (!cp->used || !cp->has_mo) continue; int st = r->t->c[cp->ctl].stick_right;
        if (el > OVE_MAX_CATCH_UP_MS) { ovs_reset(&cp->mo, now); ovi_stick(&r->in, 1 + i, st, (ov_vec){0, 0}); } else if (el > 0) ovi_stick(&r->in, 1 + i, st, ovs_tick(&cp->mo, now, el)); }
    if (el > 0) r->tick_t = now;
    ovi_tick(&r->in, now);
}
static inline int ove_needs_tick(const ove *r) { for (int i = 0; i < OVE_PTRS; i++) if (r->cap[i].used && r->cap[i].has_mo) return 1; return ovi_needs_tick(&r->in); }
static inline int ove_active(const ove *r) { for (int i = 0; i < OVE_PTRS; i++) if (r->cap[i].used) return 1; return ovi_any(&r->in); }
static inline int ove_held(const ove *r, int id) { return id >= 0 && id < OVE_PTRS && r->cap[id].used; }
static inline void ove_output(const ove *r, uint64_t *btn, ov_vec st[2]) { ovi_resolve(&r->in, btn, st); }
static inline void ove_cycle_appearance(ove *r, int ai) {   // a button cycles an appearance preset's groups (group 0 is the layout's own look)
    if (ai < 0 || ai >= r->lib->na) return; const ove_appearance *a = &r->lib->ap[ai]; if (a->n <= 1) return;
    int i = (r->app_idx[ai] + 1) % a->n; r->app_idx[ai] = i; const ove_agroup *g = &a->g[i];
    r->app_active = i != 0; r->app_has_color = r->app_active && g->has_color; r->app_color = g->color;
    r->app_has_ov = r->app_active && g->has_ov; r->app_ov = g->has_ov ? fminf(fmaxf(g->ov, 0), 3) : 0;
}
static inline float ove_opacity(const ove *r, const ove_ctl *c) { float g = r->app_has_ov ? r->app_ov : r->t->global_opacity, o = c->opacity * g; return o < 0 ? 0 : o > 1 ? 1 : o; }

// ---------------------------------------------------------------- what to draw (ov_items.h): the controls in the fork's order (areas first), with the live state of the fingers
static inline void ove_item_color(const ove *r, const ove_ctl *c, dm_ov_item *it) {
    int has = r->app_has_color || c->has_color; uint32_t col = r->app_has_color ? r->app_color : c->color;
    it->has_color = (uint8_t)has; it->rgb[0] = (uint8_t)(col >> 16); it->rgb[1] = (uint8_t)(col >> 8); it->rgb[2] = (uint8_t)col;
}
static inline void ove_items(const ove *r, dm_ov_items *o) {
    memset(o, 0, sizeof *o); if (!r->t) return;
    o->dp = r->density / r->short_edge;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < r->t->nc && o->n < OVI_ITEMS - 1; i++) {
        const ove_ctl *c = &r->t->c[i]; if (!c->enabled || ove_is_area(c) != (pass == 0)) continue;
        ove_rect b = r->pl[i]; uint32_t held = 0; float hx = 0, hy = 0, vx = 0, vy = 0, hcx = b.x + b.w / 2, hcy = b.y + b.h / 2;
        for (int p = 0; p < OVE_PTRS; p++) if (r->cap[p].used && r->cap[p].ctl == i) { held |= 0x80u | r->cap[p].active; hcx = r->cap[p].cx; hcy = r->cap[p].cy; vx = r->cap[p].vx; vy = r->cap[p].vy; }
        (void)hx; (void)hy;
        dm_ov_item *it = &o->it[o->n]; memset(it, 0, sizeof *it);
        it->x = b.x / r->W; it->y = b.y / r->H; it->w = b.w / r->W; it->h = b.h / r->H; it->opacity = ove_opacity(r, c); ove_item_color(r, c, it); it->pressed = (uint8_t)held;
        if (c->type == OVE_BUTTON) { it->kind = OVK_BUTTON; it->circle = (uint8_t)c->circle; snprintf(it->text, sizeof it->text, "%s", c->text); o->n++; }
        else if (c->type == OVE_GROUP) { it->kind = OVK_GROUP; it->dpad = (uint8_t)c->dpad; it->nkeys = 4; for (int k = 0; k < 4; k++) snprintf(it->keys[k], sizeof it->keys[k], "%s", c->key[k].text); o->n++; }
        else if (c->type == OVE_STICK) {
            if (c->show_border) { it->kind = OVK_AREA; it->show_border = 1; it->show_fill = (uint8_t)c->show_fill; it->show_text = (uint8_t)c->show_text; snprintf(it->text, sizeof it->text, "%s", c->name); o->n++; if (o->n >= OVI_ITEMS - 1) break; it = &o->it[o->n]; memset(it, 0, sizeof *it); ove_item_color(r, c, it); it->opacity = ove_opacity(r, c); it->pressed = (uint8_t)held; }
            it->kind = OVK_STICK; it->trigger_only = (uint8_t)c->trigger_only; it->radius = c->diameter * r->density / 2 / r->short_edge;
            it->x = b.x / r->W; it->y = b.y / r->H; it->w = b.w / r->W; it->h = b.h / r->H;
            it->cx = fminf(fmaxf(hcx, c->diameter * r->density / 2), r->W - c->diameter * r->density / 2) / r->W; it->cy = fminf(fmaxf(hcy, c->diameter * r->density / 2), r->H - c->diameter * r->density / 2) / r->H;
            it->kx = vx * 0.55f; it->ky = -vy * 0.55f; o->n++;
        } else if (c->show_border) { it->kind = OVK_AREA; it->show_border = 1; it->show_fill = (uint8_t)c->show_fill; it->show_text = (uint8_t)c->show_text; snprintf(it->text, sizeof it->text, "%s", c->name); o->n++; }
    }
}
