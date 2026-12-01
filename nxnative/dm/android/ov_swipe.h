// Android port: swipe-to-camera, the touch counterpart of a stick for turning a game's view by dragging a finger (the "swipe the screen to look" of phone games).
// Ported from SwipeMotion.kt of the Eden Android fork (eden-android-touch, Copyright 2026 Eden Emulator Project, GPL-3.0-or-later); no Android in it, tests/test_overlay_touch.py compiles it.
//
// The finger's movement sets a *target velocity* (the displacement over the time between two touch samples); ticks smooth it in real time. The result does not depend
// on the touch sampling rate (60, 90, 120 Hz or batched events) the way "one stick value per touch event" does, and a finger that stops sends the stick back to the
// middle after stop_ms: a camera stick is open loop, so nothing else would end the turn. It is an approximation of a view angle, not a 1:1 one: the dead zone, the response
// curve and the top speed are for tuning per game (touch.tsv `swipe` rows, docs/TOUCH_GAMEPAD.md).
#pragma once
#include <math.h>
#include <stdint.h>
#include "ov_input.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define OVS_CURVE_MAX 16

typedef struct {
    float sens_x, sens_y;       // 1 = a short edge per second reaches full speed at max_speed 1
    int invert_x, invert_y, swap_axes;
    int scale_dp;               // 1: displacement in dp; 0: in the window's short edge (the same sensitivity on any device)
    float deadzone;             // the stick value a slow movement starts from: the game's own dead zone is jumped over (0..1)
    float exponent;             // response: speed ^ (1 / exponent)
    int curve_n; float curve_in[OVS_CURVE_MAX], curve_out[OVS_CURVE_MAX];   // or a polyline, (0,0)..(1,1), in = the stick, out = the speed that gives it
    float max_speed;            // short edges per second that give a full stick
    float smoothing_ms, turn_smoothing_ms;
    int64_t stop_ms;
} ovs_preset;

static inline ovs_preset ovs_default(void) {
    ovs_preset p; memset(&p, 0, sizeof p);
    p.sens_x = p.sens_y = 1; p.deadzone = 0.15f; p.exponent = 1; p.max_speed = 2; p.turn_smoothing_ms = 24; p.stop_ms = 40;
    return p;
}
static inline int ovs_valid(const ovs_preset *p) {
    if (!(isfinite(p->sens_x) && isfinite(p->sens_y) && p->sens_x > 0 && p->sens_y > 0)) return 0;
    if (!(isfinite(p->deadzone) && p->deadzone >= 0 && p->deadzone < 1)) return 0;
    if (!(isfinite(p->exponent) && p->exponent > 0 && isfinite(p->max_speed) && p->max_speed > 0)) return 0;
    if (!(isfinite(p->smoothing_ms) && p->smoothing_ms >= 0 && p->smoothing_ms <= 10000)) return 0;
    if (!(isfinite(p->turn_smoothing_ms) && p->turn_smoothing_ms >= 0 && p->turn_smoothing_ms <= 10000)) return 0;
    if (p->stop_ms < 1 || p->stop_ms > 10000) return 0;
    if (p->curve_n == 0) return 1;
    if (p->curve_n < 2 || p->curve_n > OVS_CURVE_MAX) return 0;
    for (int i = 0; i < p->curve_n; i++) {
        float in = p->curve_in[i], out = p->curve_out[i];
        if (!(isfinite(in) && isfinite(out) && in >= 0 && in <= 1 && out >= 0 && out <= 1)) return 0;
        if (i && !(in > p->curve_in[i - 1] && out >= p->curve_out[i - 1])) return 0;
    }
    return p->curve_in[0] == 0 && p->curve_out[0] == 0 && p->curve_in[p->curve_n - 1] == 1 && p->curve_out[p->curve_n - 1] == 1;
}

typedef struct {
    ovs_preset p;
    float density, short_edge;
    double tx, ty, mag, angle; int has_angle;
    int64_t last_event, last_motion;
    ov_vec out; int saturated;
} ovs_motion;

#define OVS_EPS 1e-9
#define OVS_TWO_PI 6.283185307179586

static inline void ovs_reset(ovs_motion *m, int64_t now) {
    m->tx = m->ty = m->mag = m->angle = 0; m->has_angle = 0; m->last_event = m->last_motion = now; m->out = (ov_vec){0, 0}; m->saturated = 0;
}
static inline void ovs_init(ovs_motion *m, const ovs_preset *p, float density, float short_edge, int64_t now) {
    memset(m, 0, sizeof *m); m->p = *p; m->density = density > 0 ? density : 1; m->short_edge = short_edge > 0 ? short_edge : 1; ovs_reset(m, now);
}
static inline double ovs_wrap(double v) { v = fmod(v, OVS_TWO_PI); if (v > M_PI) v -= OVS_TWO_PI; if (v < -M_PI) v += OVS_TWO_PI; return v; }

// A touch sample: the finger moved by (dx, dy) pixels (y down) and the sample is at now (ms).
static inline void ovs_move(ovs_motion *m, float dx, float dy, int64_t now) {
    double dur = (double)(now - m->last_event); if (dur < 1) dur = 1;
    m->last_event = now;
    if (dx == 0 && dy == 0) return;
    m->last_motion = now;
    double scale = m->p.scale_dp ? m->density : m->short_edge;
    double x = dx / scale * m->p.sens_x * (m->p.invert_x ? -1 : 1), y = -dy / scale * m->p.sens_y * (m->p.invert_y ? -1 : 1);
    if (m->p.swap_axes) { double t = x; x = y; y = t; }
    double vx = x * 1000.0 / dur / m->p.max_speed, vy = y * 1000.0 / dur / m->p.max_speed, sp = hypot(vx, vy);
    m->saturated = sp > 1.0;
    if (sp > 1.0) { vx /= sp; vy /= sp; }
    m->tx = vx; m->ty = vy;
}

static inline float ovs_compensate(float speed, const ovs_preset *p) {   // the response curve, then the game's dead zone jumped over
    if (speed <= 0) return 0;
    float response;
    if (p->curve_n == 0) response = powf(speed, 1.0f / p->exponent);
    else {
        int up = -1; for (int i = 0; i < p->curve_n; i++) if (p->curve_out[i] >= speed) { up = i; break; }
        if (up < 0) response = 1;
        else if (up == 0) response = p->curve_in[0];
        else {
            float ao = p->curve_out[up - 1], ai = p->curve_in[up - 1], bo = p->curve_out[up], bi = p->curve_in[up];
            float t = bo == ao ? 0 : (speed - ao) / (bo - ao); response = ai + t * (bi - ai);
        }
    }
    return p->deadzone + (1 - p->deadzone) * response;
}

// elapsed ms since the last tick (> 0). Returns the stick value.
static inline ov_vec ovs_tick(ovs_motion *m, int64_t now, int64_t elapsed) {
    if (now - m->last_motion >= m->p.stop_ms) {
        m->tx = m->ty = m->mag = m->angle = 0; m->has_angle = 0; m->saturated = 0; m->out = (ov_vec){0, 0}; return m->out;
    }
    double tm = hypot(m->tx, m->ty), ta = tm > OVS_EPS ? atan2(m->ty, m->tx) : m->angle;
    double ma = m->p.smoothing_ms <= 0 ? 1.0 : 1.0 - exp(-(double)elapsed / m->p.smoothing_ms);
    double aa = m->p.turn_smoothing_ms <= 0 ? 1.0 : 1.0 - exp(-(double)elapsed / m->p.turn_smoothing_ms);
    if (tm > OVS_EPS) {
        if (!m->has_angle) { m->angle = ta; m->has_angle = 1; }
        else m->angle = ovs_wrap(m->angle + ovs_wrap(ta - m->angle) * aa);
    }
    m->mag += (tm - m->mag) * ma;
    if (!m->has_angle || m->mag <= OVS_EPS) { m->out = (ov_vec){0, 0}; return m->out; }
    float c = ovs_compensate((float)fmin(m->mag, 1.0), &m->p);
    m->out = (ov_vec){(float)(cos(m->angle) * c), (float)(sin(m->angle) * c)};
    return m->out;
}
// A new preset for a running motion: a change of units or axes starts it over.
static inline int ovs_update(ovs_motion *m, const ovs_preset *p, int64_t now) {
    int incompatible = m->p.scale_dp != p->scale_dp || m->p.invert_x != p->invert_x || m->p.invert_y != p->invert_y || m->p.swap_axes != p->swap_axes;
    m->p = *p;
    int reset = incompatible || now - m->last_motion >= p->stop_ms;
    if (reset) ovs_reset(m, now);
    return reset;
}
