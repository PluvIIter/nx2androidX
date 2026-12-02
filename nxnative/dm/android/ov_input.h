// Android port: the touch gamepad's input core, with no Android, JNI or Vulkan in it (tests/test_overlay_touch.py compiles it on the host).
// The design follows the touch workspace of the Eden Android fork (eden-android-touch, InputAggregator in overlay/touch/runtime/InputSink.kt, GPL-3.0-or-later).
//
// Every finger, every held on-screen button and every timed pulse is a *source*. A source holds some buttons and/or one stick vector. What the game sees is the
// union of the sources' buttons and, per stick, the vector of the newest source that claimed that stick: two fingers on one stick no longer fight over it, a
// finger lifting never releases a button another source still holds, and a source that belongs to no finger (a turbo button, a gesture's pulse) has a place to live.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define OVI_MAX_SRC 64

typedef struct { float x, y; } ov_vec;   // a stick's value: -1..1, y up (the Switch's convention)

typedef struct {
    int id;                       // the caller's source id, 0 = the slot is free
    uint64_t btn;                 // DM_BTN_* bits this source holds (0 = none)
    float turbo_hz;               // > 0: the buttons toggle at this rate
    int turbo_on;                 // the buttons' current phase
    int64_t turbo_next, turbo_last;
    float turbo_eff_hz;           // what the toggling achieves: never faster than the ticks that drive it
    int stick;                    // -1 none, 0 left, 1 right
    int64_t order;                // when the stick was claimed: the newest claim on a stick wins
    ov_vec vec;
    int64_t expire;               // a pulse's end (ms), 0 = no end
} ovi_src;

typedef struct { ovi_src s[OVI_MAX_SRC]; int64_t order; } ov_input;

static inline void ovi_reset(ov_input *a) { memset(a, 0, sizeof *a); }

static inline ovi_src *ovi_find(ov_input *a, int id) {
    for (int i = 0; i < OVI_MAX_SRC; i++) if (a->s[i].id == id) return &a->s[i];
    return NULL;
}
static inline ovi_src *ovi_slot(ov_input *a, int id) {   // the source with this id, made empty and new when there is none (NULL: the table is full)
    ovi_src *f = ovi_find(a, id); if (f) return f;
    for (int i = 0; i < OVI_MAX_SRC; i++) if (!a->s[i].id) { memset(&a->s[i], 0, sizeof a->s[i]); a->s[i].id = id; a->s[i].stick = -1; return &a->s[i]; }
    return NULL;
}
static inline void ovi_drop_if_empty(ovi_src *s) { if (s && !s->btn && s->stick < 0) memset(s, 0, sizeof *s); }

// Buttons of a source (mask 0 releases them). With hz > 0 they toggle, starting pressed. The same mask and rate again changes nothing (the turbo keeps its phase).
static inline void ovi_buttons(ov_input *a, int id, uint64_t mask, float hz, int64_t now) {
    if (!id) return;
    if (!mask) { ovi_src *s = ovi_find(a, id); if (s) { s->btn = 0; s->turbo_hz = 0; ovi_drop_if_empty(s); } return; }
    ovi_src *s = ovi_slot(a, id); if (!s) return;
    if (s->btn == mask && s->turbo_hz == hz) return;
    s->btn = mask; s->turbo_hz = hz > 0 && hz <= 60 ? hz : 0; s->turbo_on = 1;
    s->turbo_last = now; s->turbo_next = now + (int64_t)(500.0 / (s->turbo_hz > 0 ? s->turbo_hz : 1)); s->turbo_eff_hz = s->turbo_hz;
}
// A source claims a stick (the newest claim wins) and moves it. Claiming again, the same stick: only the vector changes and the claim keeps its age.
static inline void ovi_stick(ov_input *a, int id, int stick, ov_vec v) {
    if (!id || stick < 0 || stick > 1 || !isfinite(v.x) || !isfinite(v.y)) return;
    ovi_src *s = ovi_slot(a, id); if (!s) return;
    if (s->stick != stick) { s->stick = stick; s->order = ++a->order; }
    s->vec = v;
}
static inline void ovi_release_stick(ov_input *a, int id) { ovi_src *s = ovi_find(a, id); if (s) { s->stick = -1; s->vec = (ov_vec){0, 0}; ovi_drop_if_empty(s); } }
static inline void ovi_release(ov_input *a, int id) { ovi_src *s = ovi_find(a, id); if (s) memset(s, 0, sizeof *s); }
// A pulse: buttons and/or a stick held for dur ms by a source of its own (ovi_tick ends it).
static inline void ovi_pulse(ov_input *a, int id, uint64_t mask, int stick, ov_vec v, int64_t now, int64_t dur) {
    ovi_buttons(a, id, mask, 0, now); if (stick >= 0) ovi_stick(a, id, stick, v);
    ovi_src *s = ovi_find(a, id); if (s) s->expire = now + (dur > 0 ? dur : 1);
}
static inline int ovi_any(const ov_input *a) { for (int i = 0; i < OVI_MAX_SRC; i++) if (a->s[i].id) return 1; return 0; }
static inline int ovi_needs_tick(const ov_input *a) { for (int i = 0; i < OVI_MAX_SRC; i++) if (a->s[i].id && (a->s[i].turbo_hz > 0 || a->s[i].expire)) return 1; return 0; }

// Advance the turbo phases and end the pulses. Returns 1 when something the game sees may have changed.
static inline int ovi_tick(ov_input *a, int64_t now) {
    int changed = 0;
    for (int i = 0; i < OVI_MAX_SRC; i++) {
        ovi_src *s = &a->s[i]; if (!s->id) continue;
        if (s->expire && now >= s->expire) { memset(s, 0, sizeof *s); changed = 1; continue; }
        if (s->turbo_hz > 0 && s->btn && now >= s->turbo_next) {
            double half = 500.0 / s->turbo_hz, gap = (double)(now - s->turbo_last); if (gap < 1) gap = 1;
            s->turbo_on = !s->turbo_on;
            s->turbo_eff_hz = (float)fmin(s->turbo_hz, 500.0 / gap);
            s->turbo_last = now; s->turbo_next = now + (int64_t)half; changed = 1;
        }
    }
    return changed;
}
// What the game sees: the buttons' union (a turbo source only in its pressed phase) and each stick's newest claim.
static inline void ovi_resolve(const ov_input *a, uint64_t *btn, ov_vec st[2]) {
    uint64_t b = 0; int64_t best[2] = {-1, -1}; st[0] = st[1] = (ov_vec){0, 0};
    for (int i = 0; i < OVI_MAX_SRC; i++) {
        const ovi_src *s = &a->s[i]; if (!s->id) continue;
        if (s->btn && (s->turbo_hz <= 0 || s->turbo_on)) b |= s->btn;
        if (s->stick >= 0 && s->order > best[s->stick]) { best[s->stick] = s->order; st[s->stick] = s->vec; }
    }
    *btn = b;
}
static inline float ovi_slowest_turbo(const ov_input *a) {   // the lowest effective turbo rate now running, 0 when none (the test HUD's number)
    float m = 0; for (int i = 0; i < OVI_MAX_SRC; i++) if (a->s[i].id && a->s[i].turbo_hz > 0 && (m == 0 || a->s[i].turbo_eff_hz < m)) m = a->s[i].turbo_eff_hz; return m;
}

// A touch stick's response, shared by the circles (overlay_layout.h ov_touch_stick) and the touch zones (ov_touch.h): (x, y) is the finger's offset from the stick's
// centre in pixels (y down), radius the full deflection; a small dead zone, then a linear ramp, and the right stick is finer at low speed. dx, dy: -1..1, y down
static inline void ovi_stick_curve(float x, float y, float radius, int right, float *dx, float *dy) {
    if (radius <= 0) { *dx = *dy = 0; return; }
    float m = hypotf(x, y) / radius;
    if (m <= 0.05f) { *dx = *dy = 0; return; }
    float v = fminf((m - 0.05f) / 0.95f, 1.0f);
    if (right) v *= 0.7f + 0.3f * v;
    *dx = x / (m * radius) * v; *dy = y / (m * radius) * v;
}

// A double tap: the last short tap's place and time, and whether a press now continues it.
typedef struct { float x, y; int64_t t; int valid; } ovi_tap;
static inline void ovi_tap_note(ovi_tap *t, float x, float y, int64_t now) { *t = (ovi_tap){x, y, now, 1}; }
static inline int ovi_tap_double(ovi_tap *t, float x, float y, int64_t now, int64_t window_ms, float slop_px) {   // consumes the tap when it matches
    int ok = t->valid && now - t->t >= 0 && now - t->t <= window_ms && hypotf(x - t->x, y - t->y) <= slop_px;
    t->valid = 0; return ok;
}
