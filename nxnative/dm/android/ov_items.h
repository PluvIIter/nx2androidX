// Android port: what the touch gamepad's own controls (an Eden layout, ov_eden.h) look like, as plain data. front_android.c fills it from the layout and the fingers; the
// presenter (gfx_vk_present.c) reads it to draw them. No Android or Vulkan in it, so both sides and the host tests include it.
//
// Positions are fractions of the gamepad's window (the whole window, or the band under the picture), so the drawing agrees with the touch handler at any raster size.
#pragma once
#include <stdint.h>

#define OVI_ITEMS 64
enum { OVK_BUTTON, OVK_GROUP, OVK_STICK, OVK_AREA };   // what is drawn: a button, a group of four keys (face keys or a d-pad), a stick, a touch area's frame
typedef struct {
    uint8_t kind, circle, dpad, show_text, show_fill, show_border, trigger_only, nkeys;
    float x, y, w, h;           // the control's box: left, top, width, height
    float radius;               // a stick's circle, as a fraction of the window's short edge
    float opacity;              // 0..1: the control's own times the layout's (or the appearance's)
    uint8_t has_color, rgb[3];  // the control's colour (or the appearance's), when it has one
    char text[24];              // UTF-8
    char keys[4][12];           // a group's key labels: face keys X A B Y (top, right, bottom, left) or the d-pad's up, right, down, left
    uint8_t pressed;            // live: bit k = key (or d-pad direction) k held, bit 7 = the control is held
    float cx, cy;               // live, a held stick: where its circle is, as fractions
    float kx, ky;               // live, a held stick: the knob's offset from the centre, as a fraction of the radius, y down
} dm_ov_item;
typedef struct { int n; float dp; dm_ov_item it[OVI_ITEMS]; } dm_ov_items;   // dp: one dp as a fraction of the window's short edge
