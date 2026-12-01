// Android port: draws the idle look of the touch gamepad's own controls (ov_items.h) into a straight-alpha RGBA raster: the presenter puts it in the static layer
// (gfx_vk_present.c ov_raster), and tests/test_overlay_eden.py renders it on the host. The look follows the fork's canvas (eden-android-touch, TouchCanvas.kt, Copyright 2026
// Eden Emulator Project, GPL-3.0-or-later): a dark button with an outline in the control's colour, an inner hairline, its label; a stick's ring, hairlines and knob; the
// d-pad's cross; an area's frame. What changes with a finger (held keys, the knob) is drawn over it by the presenter, as sprites.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "ov_items.h"
#include "pixel_font.h"

typedef struct { uint8_t *px; uint32_t w, h; const uint8_t *font; } ovd;
typedef struct { const ovd *d; uint8_t c[3]; float a; } ovd_ink;
static inline void ovd_blend(const ovd *d, int x, int y, const uint8_t c[3], float a) {
    if (x < 0 || y < 0 || (uint32_t)x >= d->w || (uint32_t)y >= d->h || a <= 0) return;
    if (a > 1) a = 1;
    uint8_t *p = d->px + 4 * ((size_t)y * d->w + (size_t)x); float da = p[3] / 255.0f, oa = a + da * (1 - a); if (oa <= 0) return;
    for (int k = 0; k < 3; k++) p[k] = (uint8_t)((c[k] * a + p[k] * da * (1 - a)) / oa + 0.5f);
    p[3] = (uint8_t)(oa * 255 + 0.5f);
}
static inline float ovd_sdf(float dx, float dy, float hw, float hh, float rad) {   // a rounded box's signed distance (negative inside)
    float qx = fabsf(dx) - hw + rad, qy = fabsf(dy) - hh + rad, px = qx > 0 ? qx : 0, py = qy > 0 ? qy : 0;
    return sqrtf(px * px + py * py) + fminf(fmaxf(qx, qy), 0) - rad;
}
// fill (thick <= 0) or outline (thick > 0, drawn inside the edge) of a rounded box centred (cx, cy), half size (hw, hh)
static inline void ovd_box(const ovd *d, float cx, float cy, float hw, float hh, float rad, float thick, const uint8_t c[3], float a) {
    if (rad > fminf(hw, hh)) rad = fminf(hw, hh);
    for (int y = (int)floorf(cy - hh) - 1; y <= (int)ceilf(cy + hh) + 1; y++) for (int x = (int)floorf(cx - hw) - 1; x <= (int)ceilf(cx + hw) + 1; x++) {
        float s = ovd_sdf(x + 0.5f - cx, y + 0.5f - cy, hw, hh, rad), cov = thick <= 0 ? 0.5f - s : 0.5f - (fabsf(s + thick / 2) - thick / 2);
        if (cov > 0) ovd_blend(d, x, y, c, a * (cov > 1 ? 1 : cov));
    }
}
static inline void ovd_line(const ovd *d, float x0, float y0, float x1, float y1, float thick, const uint8_t c[3], float a) {   // an axis-aligned line (the hairlines)
    ovd_box(d, (x0 + x1) / 2, (y0 + y1) / 2, fabsf(x1 - x0) / 2 + thick / 2, fabsf(y1 - y0) / 2 + thick / 2, 0, 0, c, a);
}
static void ovd_plot(void *u, int x, int y) { const ovd_ink *k = u; ovd_blend(k->d, x, y, k->c, k->a); }
static inline void ovd_text(const ovd *d, float cx, float cy, const char *s0, float em, float max_w, const uint8_t c[3], float a) {
    if (!s0[0] || !d->font) return;
    char buf[40]; size_t n = 0;   // the pixel font has no U+2212 (the fork's Minus key) nor the other dashes: they are drawn as a hyphen
    for (const char *q = s0; *q && n + 1 < sizeof buf; ) {
        if ((unsigned char)q[0] == 0xE2 && (unsigned char)q[1] == 0x88 && (unsigned char)q[2] == 0x92) { buf[n++] = '-'; q += 3; } else buf[n++] = *q++;
    }
    buf[n] = 0; const char *s = buf;
    int scale = (int)floorf(0.72f * em / PF_CAP + 0.5f); if (scale < 1) scale = 1;
    while (scale > 1 && pf_width(d->font, s) * scale > max_w) scale--;
    ovd_ink k = {d, {c[0], c[1], c[2]}, a};
    pf_draw(d->font, s, (int)(cx - pf_width(d->font, s) * scale / 2.0f), (int)(cy + PF_CAP * scale / 2.0f), scale, ovd_plot, &k);
}
static const uint8_t OVD_FILL[3] = {46, 46, 56}, OVD_VARIANT[3] = {58, 58, 70}, OVD_OUTLINE[3] = {168, 168, 178}, OVD_INK[3] = {236, 236, 242}, OVD_SURFACE[3] = {30, 30, 38};
static inline void ovd_key(const ovd *d, float cx, float cy, float hw, float hh, int circle, const char *label, float dp, float op, const dm_ov_item *it) {   // the fork's drawButton
    const uint8_t *tint = it->has_color ? it->rgb : NULL;
    float rad = circle ? fminf(hw, hh) : 8 * dp;
    ovd_box(d, cx, cy, hw, hh, rad, 0, OVD_FILL, op * 0.94f);
    ovd_box(d, cx, cy, hw, hh, rad, 1.4f * dp, tint ? tint : OVD_OUTLINE, op);
    if (fminf(hw, hh) * 2 > 28 * dp) ovd_box(d, cx, cy, hw - 3 * dp, hh - 3 * dp, rad > 3 * dp ? rad - 3 * dp : 0, 0.6f * dp, tint ? tint : OVD_INK, op * 0.2f);
    ovd_text(d, cx, cy, label, fminf(20 * dp, hh * 2 * 0.36f), hw * 2 - 12 * dp, tint ? tint : OVD_INK, op);
}
// o->it[i] for a raster of w x h whose gamepad window is the band y0..y0 + bh
static inline void ovd_items(const ovd *d, float y0, float bh, const dm_ov_items *o) {
    float W = (float)d->w, short_edge = fminf(W, bh), dp = o->dp * short_edge;
    for (int i = 0; i < o->n; i++) {
        const dm_ov_item *it = &o->it[i]; float op = it->opacity, x = it->x * W, y = y0 + it->y * bh, w = it->w * W, h = it->h * bh, cx = x + w / 2, cy = y + h / 2;
        const uint8_t *tint = it->has_color ? it->rgb : NULL;
        if (op <= 0) continue;
        switch (it->kind) {
        case OVK_BUTTON: ovd_key(d, cx, cy, w / 2, h / 2, it->circle, it->text, dp, op, it); break;
        case OVK_GROUP: {
            float size = fminf(w, h) / 3;
            if (it->dpad) { ovd_box(d, cx, cy, size / 2, h / 2, 5 * dp, 0, OVD_FILL, op * 0.94f); ovd_box(d, cx, cy, w / 2, size / 2, 5 * dp, 0, OVD_FILL, op * 0.94f); }
            for (int k = 0; k < 4; k++) {
                float kx = k == 0 || k == 2 ? cx : k == 1 ? x + w - size / 2 : x + size / 2, ky = k == 1 || k == 3 ? cy : k == 0 ? y + size / 2 : y + h - size / 2;
                ovd_key(d, kx, ky, size / 2, size / 2, !it->dpad, it->keys[k], dp, op, it);
            }
            break; }
        case OVK_STICK: {
            if (it->trigger_only) break;   // an invisible stick shows only while a finger holds it (the presenter)
            float r = it->radius * short_edge, sx = it->cx * W, sy = y0 + it->cy * bh;
            uint8_t fill[3]; for (int k = 0; k < 3; k++) fill[k] = tint ? (uint8_t)(OVD_VARIANT[k] * 0.6f + tint[k] * 0.4f) : OVD_VARIANT[k];
            ovd_box(d, sx, sy, r, r, r, 0, fill, op * 0.7f); ovd_box(d, sx, sy, r, r, r, 1.5f * dp, tint ? tint : OVD_OUTLINE, op);
            ovd_box(d, sx, sy, r * 0.72f, r * 0.72f, r * 0.72f, 0.8f * dp, tint ? tint : OVD_INK, op * 0.17f);
            ovd_line(d, sx - r * 0.3f, sy, sx + r * 0.3f, sy, 0.8f * dp, tint ? tint : OVD_INK, op * 0.17f); ovd_line(d, sx, sy - r * 0.3f, sx, sy + r * 0.3f, 0.8f * dp, tint ? tint : OVD_INK, op * 0.17f);
            ovd_box(d, sx, sy, r * 0.34f, r * 0.34f, r * 0.34f, 0, tint ? tint : OVD_SURFACE, op); ovd_box(d, sx, sy, r * 0.34f, r * 0.34f, r * 0.34f, 1.4f * dp, tint ? tint : OVD_OUTLINE, op);
            break; }
        case OVK_AREA: {
            if (it->show_fill) ovd_box(d, cx, cy, w / 2, h / 2, 8 * dp, 0, tint ? tint : OVD_INK, op * 0.1f);
            ovd_box(d, cx, cy, w / 2, h / 2, 8 * dp, 1.5f * dp, tint ? tint : OVD_INK, op);
            if (it->show_text) ovd_text(d, cx, cy, it->text, 14 * dp, w - 16 * dp, tint ? tint : OVD_INK, op * 0.5f);
            break; }
        default: break;
        }
    }
}
