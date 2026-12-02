"""Exercise the real Android input dispatch, visibility and hit testing."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from porter.upstream import android_profile
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import csrc  # noqa: E402


ROOT = Path(__file__).resolve().parents[1]


class OverlayVisibility(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('cc') or shutil.which('clang')
        if not cc:
            raise unittest.SkipTest('a C compiler is needed for the overlay check')
        front = (ROOT / 'nxnative/dm/android/front_android.c').read_text(encoding='utf-8')
        pad = csrc.between(front, 'static int32_t axis(', '// ---- the on-screen gamepad')
        visible = csrc.between(front, 'int dm_overlay_visible(void)', 'int dm_overlay_layout(void)')
        hidden = csrc.between(front, 'int dm_overlay_hidden(', 'float dm_overlay_opacity(')
        hit = csrc.between(front, 'static int ctl_at(', '// dragging the menu button:')
        struct_in = csrc.between(front, 'struct dm_front_input {', '};') + '};\n'   # front_input.h's plain-data input (the pause menu's own dispatch is the shared ImGui UI's, not under test here)
        tzone = csrc.between(front, '// ---- Touch mode (ov_touch.h', '// Stick area half screen (issue #589)')   # Touch mode: the touch zones' glue (ov_touch.h)
        zone = csrc.between(front, 'static int zone_stick(', 'static void touch_event(const struct dm_front_input *in) {')   # Stick area half screen (issue #589)
        events = csrc.function(front, 'static void touch_event(const struct dm_front_input *in) {') + csrc.function(front, 'static void pad_mark_used(') + csrc.between(front, 'static int key_data(', 'static int on_input(')   # the touch handler, then the plain-data entries with their helpers and the NativeActivity dispatcher (the lifecycle shells between them are not under test here)
        menu = (csrc.function(front, 'int dm_framegen_enabled(void)') + csrc.function(front, 'static void menu_set_fg_choice(')
                + csrc.between(front, 'static void menu_do(int item) {', '// ---- 裸数据输入面'))   # the real menu actions: Exit game, the frame-rate limit, GPU turbo and frame generation
        harness = r'''
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "front.h"
#include "overlay_layout.h"
#include "ov_eden.h"
#include "ov_touch.h"
#include "pad_slots.h"
#include "stick_axis.h"
typedef struct { int32_t id; float x, y; } dm_front_pointer;   // front_input.h's pointer (jni.h is not on the host include path)
static _Atomic int g_set_overlay, g_overlay, g_pads, g_edit, g_menu_btn = 1;
static _Atomic int g_cust[2][2][OV_N][4], g_tz_cust[OV_N][4];
static _Atomic int g_set_rumble, g_set_fps, g_set_framegen, g_set_sr, g_fps_ver, g_set_labels, g_menu_tab, g_sv_st, g_set_zone, g_stick_at[2][2];
static _Atomic int g_set_fg_target = 60;
static int dm_framegen_target(void) { return atomic_load(&g_set_fg_target); }
static int layout, saves, lossless_available;
static int vk_lsfg_available(void) { return lossless_available; }
int dm_menu_audio_available(void) { return 0; }
int dm_menu_lossless_import_available(void) { return 1; }
int dm_overlay_layout(void) { return layout; }
float dm_overlay_scale(void) { return 1; }
int dm_external_active(void) { return 0; }
int dm_overlay_dpi(void) { return 0; }
int dm_menu_setting_get(const char *key, int def) {   // the shared menu's settings store (dm/menu): the switches these tests drive
    if (!strcmp(key, "overlay")) return atomic_load(&g_set_overlay);
    if (!strcmp(key, "stick_zone")) return atomic_load(&g_set_zone);
    return def;
}
int dm_overlay_custom(int l, int c, float *x, float *y, float *s) {
    (void)l; (void)c; (void)x; (void)y; *s = 1; return 0;
}
static void dm_haptics_android_tap(void) {}
static int dll_imports;
static void menu_lossless_import(void) { ++dll_imports; }
''' + struct_in + visible + hidden + hit + r'''
// Synthetic Android events. The production dispatch and touch handlers below consume them.
enum { AINPUT_SOURCE_TOUCHSCREEN = 1, AINPUT_SOURCE_GAMEPAD = 2, AINPUT_SOURCE_JOYSTICK = 4, AINPUT_SOURCE_KEYBOARD = 8 };
enum { AINPUT_EVENT_TYPE_KEY = 1, AINPUT_EVENT_TYPE_MOTION };
enum { AKEYCODE_BACK = 1, AKEYCODE_BUTTON_MODE, AKEYCODE_MENU, TEST_PAD_KEY };
enum { AKEY_EVENT_ACTION_DOWN, AKEY_EVENT_ACTION_UP };
enum { AMOTION_EVENT_ACTION_DOWN, AMOTION_EVENT_ACTION_UP, AMOTION_EVENT_ACTION_CANCEL,
       AMOTION_EVENT_ACTION_POINTER_DOWN, AMOTION_EVENT_ACTION_POINTER_UP, AMOTION_EVENT_ACTION_MOVE };
enum { DMUI_KEY_UP, DMUI_KEY_DOWN, DMUI_KEY_LEFT, DMUI_KEY_RIGHT };   // dmui.h's pad keys the extracted dispatch names (the menu itself is not under test)
enum { AMOTION_EVENT_ACTION_MASK = 255, AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT = 8 };
enum { AMOTION_EVENT_AXIS_X, AMOTION_EVENT_AXIS_Y, AMOTION_EVENT_AXIS_Z, AMOTION_EVENT_AXIS_RZ,
       AMOTION_EVENT_AXIS_LTRIGGER, AMOTION_EVENT_AXIS_RTRIGGER, AMOTION_EVENT_AXIS_HAT_X,
       AMOTION_EVENT_AXIS_HAT_Y, AMOTION_EVENT_AXIS_BRAKE, AMOTION_EVENT_AXIS_GAS };
typedef struct { int source, type, action, key, device; float x, y, axis[10]; } AInputEvent;
typedef int ANativeWindow;
static int width, height, window, vibration = -1, touches, menu_opens, pad_publications, g_pad_used;
static uint64_t g_btn[DM_PLAYERS], touch_buttons;
static _Atomic uint64_t g_touch_btn;   // as in front_android.c: the touch handler swaps it with atomic_exchange
static float g_ax[DM_PLAYERS][8];
static int32_t pad_sticks[DM_PLAYERS][4];
static uint64_t pad_buttons[DM_PLAYERS];
static uint32_t players_mask;
// The players (each controller its own): the slots, and the Java side stubbed. Devices 7 (a keyboard) and -1 (`adb shell input`'s virtual one) are not
// controllers; every other id is one, until the test marks it gone. Device 45 is device 44 back under a new id, 46 another controller with 42's name
static pad_slots g_slots;
static int g_pad_merge = -1, g_slot_mu, g_ndev_key, key_reads, log_taken, dev_gone[256];
static struct { int id; char key[64]; } g_dev_key[16];
static int pad_dev_kind(int id) { return id == 7 || id == -1 ? 0 : id >= 0 && id < 256 && dev_gone[id] ? -1 : 1; }
static void pad_key_now(int id, char *out, size_t n) { key_reads++; snprintf(out, n, "pad-%d", id == 45 ? 44 : id == 46 ? 42 : id); }
static void log_line(const char *f, ...) { if (strstr(f, "are taken")) log_taken++; }
static int32_t touch_sticks[4];
static int g_ptr_ctl[32];
static float g_ptr_origin[32][2];
static struct { int id, moved; } g_drag = {-1, 0};
static _Atomic int g_menu, g_tx_on, g_pad_in, g_knob[2][2];
static _Atomic int64_t g_menu_t, g_press_t[16], g_stick_t[2];
static struct { int sel; } g_tx;
static int g_tx_mu;
#define pthread_mutex_lock(m) ((void)(m))
#define pthread_mutex_unlock(m) ((void)(m))
#define pthread_cond_signal(c) ((void)(c))
#define pthread_cond_wait(c, m) ((void)(c), (void)(m))
#define pthread_create(t, a, f, x) ((void)(t), (void)(a), (void)(f), (void)(x), 1)   // the tick thread is not started: the test ticks by hand (tz_tick)
#define pthread_detach(t) ((void)(t))
#define LOG(...) log_line(__VA_ARGS__)
#define AInputEvent_getSource(e) ((e)->source)
#define AInputEvent_getType(e) ((e)->type)
#define AInputEvent_getDeviceId(e) ((e)->device)
#define AKeyEvent_getKeyCode(e) ((e)->key)
#define AKeyEvent_getAction(e) ((e)->action)
#define AKeyEvent_getRepeatCount(e) (0)
#define AKeyEvent_getMetaState(e) (0)
#define AMotionEvent_getAction(e) ((e)->action)
#define AMotionEvent_getPointerCount(e) (1u)
#define AMotionEvent_getPointerId(e, i) ((void)(i), 0)
#define AMotionEvent_getX(e, i) ((void)(i), (e)->x)
#define AMotionEvent_getY(e, i) ((void)(i), (e)->y)
#define AMotionEvent_getAxisValue(e, a, i) ((void)(i), (e)->axis[a])
#define ANativeWindow_getWidth(w) ((void)(w), width)
#define ANativeWindow_getHeight(w) ((void)(w), height)
#define menu_grab(ptr, ctl, x, y, W, H) ((void)(ctl), (void)(x), (void)(y), (void)(W), (void)(H), g_drag.id = (ptr))
#define menu_drag(ctl, x, y, W, H) ((void)(ctl), (void)(x), (void)(y), (void)(W), (void)(H))
#define ed_touch(e, W, H) ((void)(e), (void)(W), (void)(H))
#define tx_touch(e, W, H) ((void)(e), (void)(W), (void)(H))
static _Atomic int g_sp_on;   // the save picker (the old menu's; the dispatch references it)
static void sp_touch(const struct dm_front_input *in, float W, float H) { (void)in; (void)W; (void)H; }
static void menu_touch(const struct dm_front_input *in, float W, float H) { (void)in; (void)W; (void)H; }
static void menu_key(uint64_t bit) { (void)bit; }
static void settings_save(void) {}
static ANativeWindow *phone_window(void) { return &window; }
static int64_t g_now_ns = 1;   // the clock the touch zones read (their double-tap and swipe times): the test moves it
static int64_t mono_ns(void) { return g_now_ns; }
static void dm_haptics_android_device(int id) { vibration = id; }
static void menu_open(int tab) { (void)tab; menu_opens++; }
static void menu_close(void) {}
static _Atomic int g_set_rumble, g_set_fps, g_set_sr, g_set_labels, g_fps_ver, g_menu_tab, g_sv_st;
static _Atomic int g_set_fps_tgt, g_set_gpu_turbo;   // front_android.c: the menu's frame-rate limit (0/60/30) and GPU turbo
static _Atomic int g_set_stretch;   // front_android.c: the Fill screen switch (DM_VK_STRETCH / settings.txt stretch=)
static _Atomic int g_set_touch, g_tz_cancel, g_tz_fresh, g_cust_ver, g_set_opacity = 60;   // front_android.c: Touch mode, the zones' cancel request, the layout version, the gamepad's opacity
static char g_tz_pname[OVT_NAME], g_ev_tid[OVE_ID], g_root[512];
static int g_dpi = 420;
static void tz_load(void); static void tz_apply(void); static void tz_apply_locked(void);
static int ctl_named(const char *n) { for (int i = 0; i < OV_N; i++) if (!strcmp(OV_LAYOUTS[0][i].name, n)) return i; return -1; }
static _Atomic int g_menu_exit_armed;   // front_android.c: Exit game armed (one press; the next press on it ends the game)
static int exits;
void dm_overlay_redraw(void) {}
void dm_haptics_android_set(int on) { (void)on; }
int dm_opmode(void) { return 0; }
void dm_set_opmode(int m) { (void)m; }
static int pad_labels(void) { return atomic_load(&g_set_labels); }
static int fps_opt_press(int item) { (void)item; return 0; }
static void menu_tab(int t) { (void)t; }
static void ed_open(void) {}
static void sp_open(void) {}
static void save_export(void) {}
static void menu_audio(void) {}
static void menu_exit(void) { exits++; }   // front_android.c: the armed Exit game's second press ends the game
static uint64_t key_bit(int code) { return code == TEST_PAD_KEY ? DM_BTN_A : 0; }
static int tx_key(int32_t source, int32_t device, int32_t code, int32_t action, int32_t meta) { (void)source; (void)device; (void)code; (void)action; (void)meta; return 1; }
static void tx_changed(void) {}
void dm_pad_players(uint32_t n) { assert(n & 1); players_mask = n; }
uint32_t dm_player_npad(int p) { return (uint32_t)p; }
static int one_player_game;   // hle_hid.c: a one-player game merges every player into player 1
int dm_player_seen_as(int p) { return p < 0 ? -1 : one_player_game ? 0 : p; }
void dm_pad_set_player(int p, uint64_t b, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    assert(p >= 0 && p < DM_PLAYERS);
    pad_buttons[p] = b;
    pad_sticks[p][0] = lx; pad_sticks[p][1] = ly; pad_sticks[p][2] = rx; pad_sticks[p][3] = ry;
    pad_publications++;
}
void dm_input_set(uint64_t b, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    touch_buttons = b; touch_sticks[0] = lx; touch_sticks[1] = ly; touch_sticks[2] = rx; touch_sticks[3] = ry;
}
void dm_touch_set(const dm_touch *points, int n) { (void)points; touches = n; }
static void (*dm_picture_rect)(float r[4]);
''' + pad + tzone + zone + events + menu + r'''
static void controls(int shown);
static void input_handoff(int test) {
    width = layout ? 2400 : 1920; height = 1080;
    atomic_store(&g_set_overlay, test != 6);
    atomic_store(&g_overlay, 1);
    atomic_store(&g_pads, test == 5 ? 0 : 1);
    AInputEvent pad = {.source = AINPUT_SOURCE_GAMEPAD, .type = AINPUT_EVENT_TYPE_KEY,
                       .key = TEST_PAD_KEY, .action = AKEY_EVENT_ACTION_DOWN, .device = 42};
    int before = pad_publications;
    assert(handle_event(&pad) == 1);
    assert(g_btn[0] & DM_BTN_A);
    assert(pad_publications == before + 1 && vibration == 42);
    assert(dm_overlay_visible() == 2); controls(0);
    AInputEvent tap = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION,
                       .action = AMOTION_EVENT_ACTION_DOWN, .x = width * 0.5f, .y = height * 0.5f};
    assert(handle_event(&tap) == 1);
    assert(touches == 1 && touch_buttons == 0);
    assert(vibration == (test == 5 ? -1 : 42));
    assert(dm_overlay_visible() == (test == 6 ? 2 : 1)); controls(test != 6);
    pad = (AInputEvent){.source = AINPUT_SOURCE_JOYSTICK, .type = AINPUT_EVENT_TYPE_MOTION, .device = 42};
    pad.axis[AMOTION_EVENT_AXIS_X] = 0.7f;
    assert(handle_event(&pad) == 1);
    assert(g_ax[0][0] == 0.7f && pad_publications == before + 2 && vibration == 42);
    assert(dm_overlay_visible() == 2); controls(0);
    for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].kind == OV_MENU) {
        float b[4]; ov_box(&OV_CTLS[i], width, height, b);
        tap.x = b[0]; tap.y = b[1];
        before = menu_opens;
        assert(handle_event(&tap) == 1 && touches == 0);
        tap.action = AMOTION_EVENT_ACTION_UP;
        assert(handle_event(&tap) == 1 && menu_opens == before + 1);
    }
}

static void motion_handoff(void) {
    width = layout ? 2400 : 1920; height = 1080;
    atomic_store(&g_set_overlay, 1);
    atomic_store(&g_overlay, 1);
    atomic_store(&g_pads, 0);
    atomic_store(&g_pad_in, -1);
    g_pad_used = 0; memset(g_btn, 0, sizeof g_btn); vibration = -1;
    AInputEvent idle = {.source = AINPUT_SOURCE_JOYSTICK, .type = AINPUT_EVENT_TYPE_MOTION, .device = 43};
    assert(handle_event(&idle) == 1);
    assert(dm_overlay_visible() == 1 && !g_pad_used && atomic_load(&g_pad_in) == -1 && vibration == -1);
    const struct { int code; float active, idle; int stick; uint64_t button; } cases[] = {
        {AMOTION_EVENT_AXIS_X,         0.12f,  0.119f,  0, 0},
        {AMOTION_EVENT_AXIS_Y,        -0.12f, -0.119f,  1, 0},
        {AMOTION_EVENT_AXIS_Z,         0.12f,  0.119f,  2, 0},
        {AMOTION_EVENT_AXIS_RZ,       -0.12f, -0.119f,  3, 0},
        {AMOTION_EVENT_AXIS_LTRIGGER,  0.51f,  0.5f,   -1, DM_BTN_ZL},
        {AMOTION_EVENT_AXIS_RTRIGGER,  0.51f,  0.5f,   -1, DM_BTN_ZR},
        {AMOTION_EVENT_AXIS_HAT_X,    -0.51f, -0.5f,   -1, DM_BTN_LEFT},
        {AMOTION_EVENT_AXIS_HAT_Y,     0.51f,  0.5f,   -1, DM_BTN_DOWN},
        {AMOTION_EVENT_AXIS_BRAKE,     0.51f,  0.5f,   -1, DM_BTN_ZL},
        {AMOTION_EVENT_AXIS_GAS,       0.51f,  0.5f,   -1, DM_BTN_ZR},
    };
    float a[4] = {0};
    for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].btn == DM_BTN_A) ov_box(&OV_CTLS[i], width, height, a);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int code = cases[i].code, stick = cases[i].stick;
        AInputEvent pad = {.source = AINPUT_SOURCE_JOYSTICK, .type = AINPUT_EVENT_TYPE_MOTION, .device = 42};
        pad.axis[code] = cases[i].active;
        assert(handle_event(&pad) == 1);
        assert(dm_overlay_visible() == 2 && g_pad_used && atomic_load(&g_pad_in) == 42 && vibration == 42);
        assert(pad_buttons[0] == cases[i].button);
        if (stick >= 0) assert(pad_sticks[0][stick] == (int32_t)(0.12f * DM_STICK_MAX));

        atomic_store(&g_pads, 1);
        AInputEvent tap = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION,
                           .action = AMOTION_EVENT_ACTION_DOWN, .x = width * 0.5f, .y = height * 0.5f};
        assert(handle_event(&tap) == 1 && dm_overlay_visible() == 1);
        tap.action = AMOTION_EVENT_ACTION_UP;
        assert(handle_event(&tap) == 1);

        int before = pad_publications;
        pad.axis[code] = cases[i].idle;
        assert(handle_event(&pad) == 1);
        assert(handle_event(&idle) == 1);   // (device 43 holds no player: nothing of its idle report is published)
        assert(pad_publications == before + 1 && !pad_buttons[0]);
        for (int j = 0; j < 4; j++) assert(pad_sticks[0][j] == 0);
        assert(dm_overlay_visible() == 1 && atomic_load(&g_pad_in) == 42 && vibration == 42);

        tap.x = a[0]; tap.y = a[1]; tap.action = AMOTION_EVENT_ACTION_DOWN;
        assert(handle_event(&tap) == 1 && touch_buttons == DM_BTN_A && touches == 0);
        tap.action = AMOTION_EVENT_ACTION_UP;
        assert(handle_event(&tap) == 1 && !touch_buttons);
    }
}

// Each controller a player of its own (PR #238 review): only controllers take players, and only on input that counts; a refused one is logged once
static void players(void) {
    width = 1920; height = 1080; layout = 0;
    atomic_store(&g_set_overlay, 1); atomic_store(&g_overlay, 1);
    AInputEvent idle = {.source = AINPUT_SOURCE_JOYSTICK, .type = AINPUT_EVENT_TYPE_MOTION, .device = 43};
    assert(handle_event(&idle) == 1 && pad_slot_mask(&g_slots) == 0 && pad_publications == 0);   // an idle report takes no player (issue #210)
    AInputEvent key = {.source = AINPUT_SOURCE_KEYBOARD, .type = AINPUT_EVENT_TYPE_KEY, .key = TEST_PAD_KEY, .action = AKEY_EVENT_ACTION_DOWN, .device = 7};
    assert(handle_event(&key) == 1 && (g_btn[0] & DM_BTN_A) && pad_buttons[0] == DM_BTN_A && pad_slot_mask(&g_slots) == 0 && players_mask == 1);   // a keyboard: player 1's
    key.action = AKEY_EVENT_ACTION_UP; assert(handle_event(&key) == 1 && !pad_buttons[0]);
    key.device = -1; key.action = AKEY_EVENT_ACTION_DOWN;
    assert(handle_event(&key) == 1 && pad_buttons[0] == DM_BTN_A && pad_slot_mask(&g_slots) == 0);   // `adb shell input keyevent`: player 1's
    key.action = AKEY_EVENT_ACTION_UP; assert(handle_event(&key) == 1 && !pad_buttons[0]);
    AInputEvent pad = {.source = AINPUT_SOURCE_GAMEPAD, .type = AINPUT_EVENT_TYPE_KEY, .key = TEST_PAD_KEY, .action = AKEY_EVENT_ACTION_DOWN, .device = 42};
    pad.action = AKEY_EVENT_ACTION_UP; int pubs = pad_publications;
    assert(handle_event(&pad) == 1 && pad_slot_mask(&g_slots) == 0 && pad_publications == pubs && vibration != 42);   // a release takes no player (and, as #296, is no new input)
    pad.action = AKEY_EVENT_ACTION_DOWN;
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(42)) == 0 && vibration == 42);
    pad.device = 44;
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(44)) == 1 && pad_buttons[1] == DM_BTN_A && players_mask == 3 && vibration == 42);
    AInputEvent stick = {.source = AINPUT_SOURCE_JOYSTICK, .type = AINPUT_EVENT_TYPE_MOTION, .device = 42};
    stick.axis[AMOTION_EVENT_AXIS_X] = 0.7f;
    assert(handle_event(&stick) == 1 && pad_sticks[0][0] > 0);
    assert(handle_event(&idle) == 1 && pad_sticks[0][0] > 0 && pad_slot_of(&g_slots, pad_owner(43)) < 0);   // it does not let go of player 1's stick either
    for (int d = 0; d < DM_PLAYERS - 2; d++) { pad.device = 100 + d; assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(100 + d)) == 2 + d); }
    assert(pad_slot_mask(&g_slots) == (1u << DM_PLAYERS) - 1);
    int reads = key_reads; pad.device = 200;
    for (int i = 0; i < 3; i++) assert(handle_event(&pad) == 1);
    assert(log_taken == 1 && key_reads == reads + 1 && pad_slot_of(&g_slots, pad_owner(200)) < 0);   // refused: logged once, its descriptor read once
    pad_gone(101);
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(200)) == 3);   // a player went: the refused controller takes it at its next input
    dev_gone[44] = 1; pad.device = 45;   // player 2's controller back as device 45 before pad_watch saw 44 go
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(45)) == 1 && pad_slot_of(&g_slots, pad_owner(44)) < 0);
    pad_gone(44); assert(pad_slot_of(&g_slots, pad_owner(45)) == 1);   // pad_watch's later word on 44 changes nothing
    pad_gone(102); pad.device = 46;   // a controller with 42's name while 42 is still there: a player of its own
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(46)) == 4 && pad_slot_of(&g_slots, pad_owner(42)) == 0);
    pad_gone(103); pad_learn(47, "learned"); reads = key_reads; pad.device = 47;   // a descriptor pad_watch learned is not read again
    assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(47)) == 5 && key_reads == reads && !strcmp(g_slots.last[5], "learned"));
    assert(vibration == 42);   // the players that went were not player 1: its controller keeps the rumble
    pad_gone(42); assert(vibration == -1 && pad_slot_of(&g_slots, pad_owner(45)) == 1);   // player 1's went while player 2's is in use: the rumble back to the phone
    AInputEvent tap = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION, .action = AMOTION_EVENT_ACTION_DOWN, .x = width * 0.5f, .y = height * 0.5f};
    assert(handle_event(&tap) == 1 && dm_overlay_visible() == 1);   // player 1 plays on touch now
    tap.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&tap) == 1);
    pad.device = 45; assert(handle_event(&pad) == 1 && pad_buttons[1] == DM_BTN_A && dm_overlay_visible() == 1 && vibration == -1);   // player 2's press leaves player 1's controls up
    stick.device = 45; assert(handle_event(&stick) == 1 && pad_sticks[1][0] > 0 && dm_overlay_visible() == 1);   // and so does player 2's stick
    one_player_game = 1;   // in a one-player game player 2's slot plays as player 1 (hle_hid.c merged_players): its press hides the controls and takes the rumble, as on main
    pad.device = 45; assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(45)) == 1 && dm_overlay_visible() == 2 && vibration == 45);
    one_player_game = 0; tap.action = AMOTION_EVENT_ACTION_DOWN;
    assert(handle_event(&tap) == 1 && dm_overlay_visible() == 1); tap.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&tap) == 1);
    pad.device = 48; assert(handle_event(&pad) == 1 && pad_slot_of(&g_slots, pad_owner(48)) == 0 && vibration == 48 && dm_overlay_visible() == 2);   // the next player 1 takes it (and the rumble) at its input
}

static void controls(int shown) {
    float W = layout ? 2400 : 1920, H = 1080;
    int button = -1, menu = -1;
    for (int i = 0; i < OV_N; i++) {
        if (OV_CTLS[i].btn == DM_BTN_A) button = i;
        if (OV_CTLS[i].kind == OV_MENU) menu = i;
    }
    assert(button >= 0 && menu >= 0);
    float b[4], m[4];
    ov_box(&OV_CTLS[button], W, H, b); ov_box(&OV_CTLS[menu], W, H, m);
    assert(ctl_at(b[0], b[1], W, H) == (shown ? button : -1));
    assert(ctl_at(m[0], m[1], W, H) == menu);
    assert(ctl_at(W * 0.5f, H * 0.5f, W, H) == -1);
}
static void hidden_controls(void) {
    atomic_store(&g_set_overlay, 1); atomic_store(&g_overlay, 1);
    int button = -1;
    for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].btn == DM_BTN_A) button = i;
    assert(button >= 0);
    controls(1);
    atomic_store(&g_cust[0][layout][button][3], 1);
    assert(dm_overlay_hidden(layout, button) && dm_overlay_off(layout, button));
    assert(!dm_overlay_hidden(1 - layout, button));
    assert(!dm_overlay_hidden(-1, button) && !dm_overlay_hidden(layout, OV_N));
    controls(0);
    // Hidden controls remain selectable while editing either stored layout.
    atomic_store(&g_cust[1][layout][button][3], 1); atomic_store(&g_edit, 1);
    assert(dm_overlay_hidden(layout, button) && !dm_overlay_off(layout, button));
    controls(1);
    atomic_store(&g_edit, 0); atomic_store(&g_cust[0][layout][button][3], 0);
    controls(1);
}
// DM_MENU_BUTTON=0 (issue #397): the menu button is hidden in play with the gamepad shown or not, a touch on its place goes to the game,
// Back still opens and closes the menu, and the layout editor can still choose it (shown darkened there)
static void no_menu_button(void) {
    width = layout ? 2400 : 1920; height = 1080;
    int menu = -1;
    for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].kind == OV_MENU) menu = i;
    assert(menu >= 0);
    atomic_store(&g_menu_btn, 0); atomic_store(&g_edit, 0); atomic_store(&g_menu, 0);
    assert(dm_overlay_hidden(layout, menu) && dm_overlay_off(layout, menu));
    float m[4]; ov_box(&OV_CTLS[menu], width, height, m);
    for (int shown = 0; shown < 2; shown++) {
        atomic_store(&g_set_overlay, shown); atomic_store(&g_overlay, 1); atomic_store(&g_pads, 0);
        assert(dm_overlay_visible() == (shown ? 1 : 2));
        assert(ctl_at(m[0], m[1], width, height) != menu);
        if (!shown) assert(ctl_at(m[0], m[1], width, height) == -1);
        int before = menu_opens;
        AInputEvent tap = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION,
                           .action = AMOTION_EVENT_ACTION_DOWN, .x = m[0], .y = m[1]};
        assert(handle_event(&tap) == 1);
        if (!shown) assert(touches == 1);   // the game's touch
        tap.action = AMOTION_EVENT_ACTION_UP;
        assert(handle_event(&tap) == 1 && menu_opens == before);
        AInputEvent back = {.source = 0, .type = AINPUT_EVENT_TYPE_KEY, .key = AKEYCODE_BACK, .action = AKEY_EVENT_ACTION_DOWN};
        assert(handle_event(&back) == 1 && menu_opens == before + 1);
        back.action = AKEY_EVENT_ACTION_UP;
        assert(handle_event(&back) == 1 && menu_opens == before + 1);
    }
    atomic_store(&g_edit, 1);
    assert(dm_overlay_hidden(layout, menu) && !dm_overlay_off(layout, menu));
    assert(ctl_at(m[0], m[1], width, height) == menu);
    atomic_store(&g_edit, 0); atomic_store(&g_menu_btn, 1);
    assert(!dm_overlay_hidden(layout, menu) && !dm_overlay_off(layout, menu));
    atomic_store(&g_set_overlay, 0); controls(0);   // the default again: the menu button answers
}
// Touch mode (ov_touch.h through front_android.c's glue): the right half turns the camera by swiping, the left half is a floating stick whose double tap holds L3, a remapped
// button sends its combination, the profile hides a control, and what a zone holds ends with its finger. One finger at a time (the harness's events carry one pointer)
static const char *g_test_dir;   // a folder the test made (the harness is run with it as its second argument: MinGW has no mkdtemp)
static void touch_mode(void) {
    layout = 1; width = 2400; height = 1080; window = 1;
    atomic_store(&g_set_overlay, 1); atomic_store(&g_overlay, 1); atomic_store(&g_pads, 0); atomic_store(&g_edit, 0); atomic_store(&g_menu, 0);
    const char *dir = g_test_dir;
    snprintf(g_root, sizeof g_root, "%s", dir); char path[600]; snprintf(path, sizeof path, "%s/touch.tsv", dir);
    FILE *f = fopen(path, "w"); assert(f);
    fputs("swipe cam sens=1 dead=0.15 max=2 turn=24 stop=40\n"
          "profile play\nzone move stick x=0 y=0 w=0.5 h=1 stick=l free=1 dbl=ls\nzone look swipe x=0.5 y=0 w=0.5 h=1 stick=r preset=cam\n"
          "zone sprint button x=0.47 y=0.7 w=0.06 h=0.2 btn=zl+a show=1 label=SP\nremap a btn=b+x\nhide minus\n"
          "profile quiet\nopacity 40\nzone move stick x=0 y=0 w=0.5 h=1 stick=l\n", f);
    fclose(f);
    int minus = ctl_named("minus"), abtn = ctl_named("a"); assert(minus >= 0 && abtn >= 0);
    // off: a free touch is the game's, and nothing is hidden
    atomic_store(&g_set_touch, 0); tz_load(); touches = 0; touch_buttons = 0;
    AInputEvent e = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION, .action = AMOTION_EVENT_ACTION_DOWN, .x = 1500, .y = 200};
    assert(ctl_at(e.x, e.y, width, height) == -1 && ctl_at(900, 250, width, height) == -1);
    assert(handle_event(&e) == 1 && touches == 1); e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1);
    assert(!dm_overlay_hidden(layout, minus));
    // on: the right half is the camera
    menu_do(OVM_TOUCH); assert(atomic_load(&g_set_touch) == 1 && g_tzf.n == 2 && !strcmp(g_tzf.p[g_tz_prof].name, "play"));
    assert(dm_overlay_hidden(layout, minus));
    g_now_ns = 1000 * 1000000LL; touches = 99;
    e.action = AMOTION_EVENT_ACTION_DOWN; e.x = 1500; e.y = 200; assert(handle_event(&e) == 1 && touches == 0);   // the zone's finger never reaches the game's touch screen
    e.action = AMOTION_EVENT_ACTION_MOVE;
    for (int i = 1; i <= 25; i++) { g_now_ns += 8 * 1000000LL; e.x += 4; assert(handle_event(&e) == 1); tz_tick(); }
    assert(touch_sticks[2] > DM_STICK_MAX / 8 && touch_sticks[0] == 0 && touches == 0);   // the camera stick turns right, the left one rests
    for (int i = 0; i < 8; i++) { g_now_ns += 8 * 1000000LL; tz_tick(); }
    assert(touch_sticks[2] == 0 && touch_sticks[3] == 0);   // the finger rests: the camera stops
    e.action = AMOTION_EVENT_ACTION_UP; g_now_ns += 8 * 1000000LL; assert(handle_event(&e) == 1); assert(touch_sticks[2] == 0);
    // the left half: a short tap, then a second touch soon after holds L3 while it steers
    e.x = 900; e.y = 250; e.action = AMOTION_EVENT_ACTION_DOWN; g_now_ns += 100 * 1000000LL; assert(handle_event(&e) == 1 && touch_buttons == 0);
    e.action = AMOTION_EVENT_ACTION_UP; g_now_ns += 60 * 1000000LL; assert(handle_event(&e) == 1);
    e.action = AMOTION_EVENT_ACTION_DOWN; g_now_ns += 120 * 1000000LL; assert(handle_event(&e) == 1 && (touch_buttons & DM_BTN_LS));
    e.action = AMOTION_EVENT_ACTION_MOVE; e.x += 200; assert(handle_event(&e) == 1 && touch_sticks[0] > 0 && (touch_buttons & DM_BTN_LS));
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0 && touch_sticks[0] == 0);
    // a button zone the player placed: drawn (dm_overlay_zone), holds its combination while the finger is down, ends with it
    { float rc[4]; char lab[8]; assert(dm_overlay_zone(0, rc, lab) && !strcmp(lab, "SP") && fabsf(rc[0] - 0.47f) < 1e-3f && fabsf(rc[3] - 0.2f) < 1e-3f && !dm_overlay_zone(1, rc, lab)); }
    assert(ctl_at(1200, 860, width, height) == -1);
    e.x = 1200; e.y = 860; e.action = AMOTION_EVENT_ACTION_DOWN; touches = 99; assert(handle_event(&e) == 1 && touch_buttons == (DM_BTN_ZL | DM_BTN_A) && touches == 0);
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0);
    // a remapped button sends its combination instead of its own button, and lifts cleanly
    float b[4]; ov_box(&OV_CTLS[abtn], width, height, b);
    e.x = b[0]; e.y = b[1]; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1 && touch_buttons == (DM_BTN_B | DM_BTN_X));
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0);
    // a cancelled touch leaves nothing held
    e.x = 1500; e.y = 200; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1);
    e.action = AMOTION_EVENT_ACTION_MOVE; for (int i = 0; i < 5; i++) { g_now_ns += 8 * 1000000LL; e.x += 6; assert(handle_event(&e) == 1); tz_tick(); }
    e.action = AMOTION_EVENT_ACTION_CANCEL; assert(handle_event(&e) == 1 && touch_sticks[2] == 0 && !ovt_active(&g_tz));
    // the menu takes the fingers: a zone's output ends at the next tick (and the zone lets go)
    e.action = AMOTION_EVENT_ACTION_DOWN; e.x = 1500; e.y = 200; assert(handle_event(&e) == 1);
    e.action = AMOTION_EVENT_ACTION_MOVE; for (int i = 0; i < 5; i++) { g_now_ns += 8 * 1000000LL; e.x += 6; assert(handle_event(&e) == 1); tz_tick(); }
    assert(touch_sticks[2] != 0); atomic_store(&g_menu, 1); atomic_store(&g_tz_cancel, 1); atomic_store(&g_tz_fresh, 1); tz_tick(); assert(!ovt_active(&g_tz)); atomic_store(&g_menu, 0);
    e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e);
    // a gesture's action switches the profile (and takes its opacity); the hide row goes with the old one
    tz_action(OVT_ACT_PROFILE_NEXT); assert(!strcmp(g_tzf.p[g_tz_prof].name, "quiet") && atomic_load(&g_set_opacity) == 40 && !dm_overlay_hidden(layout, minus) && !strcmp(g_tz_pname, "quiet"));
    { float rc[4]; char lab[8]; assert(!dm_overlay_zone(0, rc, lab)); }   // (the other profile draws no zone)
    tz_action(OVT_ACT_PROFILE_NEXT); assert(!strcmp(g_tzf.p[g_tz_prof].name, "play") && dm_overlay_hidden(layout, minus));
    tz_action(OVT_ACT_OPACITY_NEXT); assert(atomic_load(&g_set_opacity) == 20); tz_action(OVT_ACT_OPACITY_PREV); assert(atomic_load(&g_set_opacity) == 40);
    // a finger that was the game's when the zones let go (the menu, the app in the background): it is ignored, not the game's touch any more, until a first finger comes down anew
    tz_action(OVT_ACT_PROFILE_NEXT); assert(!strcmp(g_tzf.p[g_tz_prof].name, "quiet"));   // (the right half is no zone here)
    e.action = AMOTION_EVENT_ACTION_DOWN; e.x = 1800; e.y = 200; touches = 0; assert(handle_event(&e) == 1 && touches == 1);
    atomic_store(&g_tz_cancel, 1); atomic_store(&g_tz_fresh, 1);
    e.action = AMOTION_EVENT_ACTION_MOVE; e.x += 30; handle_event(&e); assert(touches == 0);
    e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e); assert(touches == 0);
    e.action = AMOTION_EVENT_ACTION_DOWN; e.x = 1800; handle_event(&e); assert(touches == 1);
    e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e); assert(touches == 0);
    tz_action(OVT_ACT_PROFILE_NEXT); assert(!strcmp(g_tzf.p[g_tz_prof].name, "play"));
    // off again: the zones end, a free touch is the game's, the hide row is gone
    menu_do(OVM_TOUCH); assert(!atomic_load(&g_set_touch) && !dm_overlay_hidden(layout, minus));
    { float rc[4]; char lab[8]; assert(!dm_overlay_zone(0, rc, lab)); }   // (and with touch mode off nothing of the zones is drawn)
    e.x = 1500; e.y = 200; e.action = AMOTION_EVENT_ACTION_DOWN; touches = 0; assert(handle_event(&e) == 1 && touches == 1); e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e);
    // a broken file never stops the game: its bad rows are skipped, and with no zone left a free touch is still the game's
    f = fopen(path, "w"); fputs("zone x gesture\n\xff\xfe\n", f); fclose(f);
    g_tz_pname[0] = 0; tz_load(); assert(g_tz_loaded && g_tzf.n == 1 && g_tzf.p[0].nz == 0 && g_tzf.rejected == 2);
    atomic_store(&g_set_touch, 1); tz_apply(); touches = 0; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1 && touches == 1); e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e);
    // a file with no usable row at all: the built-in mobile profile stands in
    f = fopen(path, "w"); fputs("profile\n", f); fclose(f);
    tz_load(); assert(g_tz_loaded && g_tzf.n == 1 && !strcmp(g_tzf.p[0].name, "mobile") && g_tzf.p[0].nz == 2);
    remove(path);
}
// An Eden layout (touch_layout.json) in Touch mode: the layout's controls take the touches, the classic gamepad is hidden, a template button switches the whole layout
static char *dq2(const char *s) { char *o = strdup(s); for (char *p = o; *p; p++) if (*p == '\'') *p = '"'; return o; }
static void touch_layout(void) {
    layout = 1; width = 2400; height = 1080; window = 1;
    atomic_store(&g_set_overlay, 1); atomic_store(&g_overlay, 1); atomic_store(&g_pads, 0); atomic_store(&g_edit, 0); atomic_store(&g_menu, 0);
    const char *dir = g_test_dir; snprintf(g_root, sizeof g_root, "%s", dir); char path[600]; snprintf(path, sizeof path, "%s/touch_layout.json", dir);
    const char *json =
    "{'format':'eden-touch-bundle','version':1,'presets':[{'id':'p','name':'cam','stopTimeoutMs':40}],"
    "'appearancePresets':[{'id':'ap','name':'look','groups':[{},{'color':-65536,'overlayOpacity':1.0}]}],'templates':["
    "{'id':'t1','name':'one','baseScreenId':'s','screens':[{'id':'s','name':'s','width':2400,'height':1080,'placements':{}}],'controls':["
      "{'id':'a','name':'A','type':'BUTTON','bounds':{'x':100,'y':100,'width':200,'height':200},'opacity':1,'text':'Go','binding':{'buttons':[0],'turbo':false,'frequencyHz':8}},"
      "{'id':'g','name':'keys','type':'BUTTON_GROUP','bounds':{'x':100,'y':400,'width':300,'height':300},'opacity':1,'groupStyle':'FACE'},"
      "{'id':'c','name':'cam','type':'SWIPE','bounds':{'x':1200,'y':0,'width':1200,'height':500},'swipePresetId':'p','stickTarget':'RIGHT'},"
      "{'id':'m','name':'move','type':'STICK','bounds':{'x':0,'y':700,'width':1000,'height':380},'triggerOnly':true,'stickTarget':'LEFT','stickDiameter':100,'stickDeadzone':0.0},"
      "{'id':'sw','name':'next','type':'BUTTON','bounds':{'x':500,'y':100,'width':200,'height':120},'opacity':1,'shape':'RECTANGLE','buttonAction':'SWITCH_TEMPLATE','targetTemplateId':'t2','binding':{'buttons':[]}},"
      "{'id':'ap','name':'look','type':'BUTTON','bounds':{'x':800,'y':100,'width':200,'height':120},'opacity':1,'shape':'RECTANGLE','buttonAction':'APPEARANCE','appearancePresetId':'ap','binding':{'buttons':[]}}]},"
    "{'id':'t2','name':'two','baseScreenId':'s','screens':[{'id':'s','name':'s','width':2400,'height':1080,'placements':{}}],'controls':["
      "{'id':'b','name':'B','type':'BUTTON','bounds':{'x':100,'y':100,'width':200,'height':200},'opacity':1,'binding':{'buttons':[1]}}]}]}";
    char *t = dq2(json); FILE *f = fopen(path, "w"); assert(f); fputs(t, f); fclose(f); free(t);
    int minus = ctl_named("minus"), abtn = ctl_named("a"); assert(minus >= 0 && abtn >= 0);
    atomic_store(&g_set_touch, 0); g_ev_tid[0] = 0; tz_load(); assert(g_ev_lib && g_ev_lib->nt == 2 && !ev_on());   // the file reads; Touch mode is still off
    dm_ov_items it; assert(dm_overlay_items(&it, 2400, 1080) == 0);
    menu_do(OVM_TOUCH); assert(ev_on() && !strcmp(g_ev_tid, "t1") && dm_overlay_hidden(layout, minus) && dm_overlay_hidden(layout, abtn));   // the classic controls are hidden
    for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].kind == OV_MENU) assert(!dm_overlay_hidden(layout, i));   // and the menu button stays
    assert(dm_overlay_items(&it, 2400, 1080) == 5 && it.dp > 0);
    g_now_ns = 1000 * 1000000LL; touches = 99; touch_buttons = 0;
    AInputEvent e = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION, .action = AMOTION_EVENT_ACTION_DOWN, .x = 200, .y = 200};
    assert(handle_event(&e) == 1 && touch_buttons == DM_BTN_A && touches == 0);   // the layout's button, and the game's touch screen never sees the finger
    assert(dm_overlay_items(&it, 2400, 1080) == 5); int lit = 0; for (int i = 0; i < it.n; i++) if (it.it[i].kind == OVK_BUTTON && (it.it[i].pressed & 0x80)) lit++; assert(lit == 1);
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0);
    e.action = AMOTION_EVENT_ACTION_DOWN; e.x = 250; e.y = 450; assert(handle_event(&e) == 1 && touch_buttons == DM_BTN_X);   // the top key of the group (X)
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0);
    float b[4]; ov_box(&OV_CTLS[abtn], width, height, b);   // where the classic A button was: nobody's now, so it is the game's
    e.x = 2000; e.y = 900; e.action = AMOTION_EVENT_ACTION_DOWN; touches = 0; assert(handle_event(&e) == 1 && touches == 1 && touch_buttons == 0);
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1);
    // the camera: a swipe on the right turns the right stick, and it ends with the finger
    e.x = 1500; e.y = 200; e.action = AMOTION_EVENT_ACTION_DOWN; touches = 99; assert(handle_event(&e) == 1 && touches == 0);
    e.action = AMOTION_EVENT_ACTION_MOVE; for (int i = 1; i <= 25; i++) { g_now_ns += 8 * 1000000LL; e.x += 4; assert(handle_event(&e) == 1); tz_tick(); }
    assert(touch_sticks[2] > DM_STICK_MAX / 8 && touch_sticks[0] == 0);
    e.action = AMOTION_EVENT_ACTION_UP; g_now_ns += 8 * 1000000LL; assert(handle_event(&e) == 1); assert(touch_sticks[2] == 0);
    // the invisible stick: a thumb on the left bottom steers the left stick
    e.x = 400; e.y = 900; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1);
    e.action = AMOTION_EVENT_ACTION_MOVE; e.x += 120; assert(handle_event(&e) == 1 && touch_sticks[0] > DM_STICK_MAX / 2);
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_sticks[0] == 0);
    // the appearance button recolours (the drawing is made again), and the template button switches the layout
    int ver = atomic_load(&g_cust_ver); e.x = 900; e.y = 160; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1);
    e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && atomic_load(&g_cust_ver) != ver);
    assert(dm_overlay_items(&it, 2400, 1080) == 5 && it.it[0].has_color && it.it[0].rgb[0] == 255 && it.it[0].rgb[1] == 0);
    e.x = 600; e.y = 160; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1); e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1);
    assert(g_ev_ti == 1 && !strcmp(g_ev_tid, "t2") && dm_overlay_items(&it, 2400, 1080) == 1);
    e.x = 200; e.y = 200; e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1 && touch_buttons == DM_BTN_B); e.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&e) == 1 && touch_buttons == 0);
    // the menu takes the fingers: what the layout holds ends
    e.action = AMOTION_EVENT_ACTION_DOWN; assert(handle_event(&e) == 1 && touch_buttons == DM_BTN_B);
    atomic_store(&g_menu, 1); atomic_store(&g_tz_cancel, 1); atomic_store(&g_tz_fresh, 1); tz_tick(); assert(!rt_active()); atomic_store(&g_menu, 0);   // (menu_open zeroes the game's input itself)
    e.action = AMOTION_EVENT_ACTION_UP; handle_event(&e);
    // off again: the classic controls are back, the layout draws nothing
    menu_do(OVM_TOUCH); assert(!ev_on() && !dm_overlay_hidden(layout, minus) && dm_overlay_items(&it, 2400, 1080) == 0);
    // a broken file leaves the game as it was
    f = fopen(path, "w"); fputs("{'format'", f); fclose(f); tz_load(); assert(!g_ev_lib);
    remove(path);
}
static void edge_stick(void) {
    width = layout ? 2400 : 1920; height = 1080;
    atomic_store(&g_set_overlay, 1); atomic_store(&g_overlay, 1); atomic_store(&g_pads, 0);
    int stick = -1; for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].kind == OV_STICK_L) stick = i;
    assert(stick >= 0); float b[4]; ov_box(&OV_CTLS[stick], width, height, b);
    AInputEvent touch = {.source = AINPUT_SOURCE_TOUCHSCREEN, .type = AINPUT_EVENT_TYPE_MOTION,
                         .action = AMOTION_EVENT_ACTION_DOWN, .x = b[2] * .9f, .y = b[1]};
    assert(ctl_at(touch.x, touch.y, width, height) == stick);
    assert(handle_event(&touch) == 1 && touch_sticks[0] < 0 && touch_sticks[0] > -DM_STICK_MAX / 4);
    touch.action = 5; touch.x = 0; assert(handle_event(&touch) == 1 && touch_sticks[0] <= -DM_STICK_MAX + 1);
    touch.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&touch) == 1 && touch_sticks[0] == 0);
    touch.action = AMOTION_EVENT_ACTION_DOWN; touch.x = b[2]; assert(ctl_at(touch.x, touch.y, width, height) == stick);
    assert(handle_event(&touch) == 1 && touch_sticks[0] == 0);
    touch.action = 5; touch.x = b[2] * 1.5f; assert(handle_event(&touch) == 1); int32_t half = touch_sticks[0];
    touch.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&touch) == 1);
    touch.action = AMOTION_EVENT_ACTION_DOWN; touch.x = b[2] * 1.2f; assert(ctl_at(touch.x, touch.y, width, height) == stick);
    assert(handle_event(&touch) == 1 && touch_sticks[0] == 0);
    touch.action = 5; touch.x += b[2] * .5f; assert(handle_event(&touch) == 1 && abs(touch_sticks[0] - half) <= 1);
    touch.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&touch) == 1 && touch_sticks[0] == 0);
    if (!layout) {   // the phone right stick reaches close to the bottom of the window
        stick = -1; for (int i = 0; i < OV_N; i++) if (OV_CTLS[i].kind == OV_STICK_R) stick = i;
        assert(stick >= 0); ov_box(&OV_CTLS[stick], width, height, b);
        touch.action = AMOTION_EVENT_ACTION_DOWN; touch.x = b[0]; touch.y = height - b[2] * .9f;
        assert(ctl_at(touch.x, touch.y, width, height) == stick);
        assert(handle_event(&touch) == 1 && touch_sticks[3] < 0 && touch_sticks[3] > -DM_STICK_MAX / 4);
        touch.action = 5; touch.y = height; assert(handle_event(&touch) == 1 && touch_sticks[3] <= -DM_STICK_MAX + 1);
        touch.action = AMOTION_EVENT_ACTION_UP; assert(handle_event(&touch) == 1 && touch_sticks[3] == 0);
    }
}

int main(int argc, char **argv) {
    assert(argc >= 2); int test = atoi(argv[1]); g_test_dir = argc > 2 ? argv[2] : ".";
    if (test == 12) {   // Exit game: the first press arms ("Exit game?"), the second ends the game; any other row's press takes it back to plain
        menu_do(OVM_EXIT);
        assert(exits == 0 && atomic_load(&g_menu_exit_armed) == 1);
        menu_do(OVM_EXIT);
        assert(exits == 1);
        menu_do(OVM_SHARP);   // (the slider's row does nothing: here it only stands for "another row")
        assert(atomic_load(&g_menu_exit_armed) == 0);
        return 0;
    }
    if (test == 13) {   // the frame-rate limit cycles the game's own -> 60 -> 30 and reaches the environment; the GPU turbo toggles the same way
        assert(atomic_load(&g_set_fps_tgt) == 0 && !getenv("DM_FPS_TARGET"));
        menu_do(OVM_FPS_TGT);
        assert(atomic_load(&g_set_fps_tgt) == 60 && getenv("DM_FPS_TARGET") && !strcmp(getenv("DM_FPS_TARGET"), "60"));
        menu_do(OVM_FPS_TGT);
        assert(atomic_load(&g_set_fps_tgt) == 30 && !strcmp(getenv("DM_FPS_TARGET"), "30"));
        menu_do(OVM_FPS_TGT);
        assert(atomic_load(&g_set_fps_tgt) == 0 && !getenv("DM_FPS_TARGET"));
        assert(atomic_load(&g_set_gpu_turbo) == 0 && !getenv("DM_GPU_TURBO"));
        menu_do(OVM_OC);
        assert(atomic_load(&g_set_gpu_turbo) == 1 && getenv("DM_GPU_TURBO") && !strcmp(getenv("DM_GPU_TURBO"), "1"));
        menu_do(OVM_OC);
        assert(atomic_load(&g_set_gpu_turbo) == 0 && !getenv("DM_GPU_TURBO"));
        return 0;
    }
    if (test == 10) { players(); return 0; }
    if (test == 11) { for (layout = 0; layout < 2; layout++) edge_stick(); return 0; }
    if (test == 9) { for (layout = 0; layout < 2; layout++) no_menu_button(); return 0; }
    if (test == 8) { for (layout = 0; layout < 2; layout++) hidden_controls(); return 0; }
    if (test == 14) { touch_mode(); return 0; }
    if (test == 15) { touch_layout(); return 0; }
    if (test == 7) { for (layout = 0; layout < 2; layout++) motion_handoff(); return 0; }
    if (test >= 4) { for (layout = 0; layout < 2; layout++) input_handoff(test); return 0; }
    for (layout = 0; layout < 2; layout++) for (int pads = 0; pads < 3; pads++) for (int touch = 0; touch < 2; touch++) {
        atomic_store(&g_pads, pads); atomic_store(&g_overlay, touch);
        atomic_store(&g_edit, 0);
        if (test == 1) {
            // A connected or used pad does not override the current input mode.
            atomic_store(&g_set_overlay, 1);
            assert(dm_overlay_visible() == (touch ? 1 : 2)); controls(touch);
        } else if (test == 2) {
            // Off leaves a reachable menu and sends touches elsewhere to the game.
            atomic_store(&g_set_overlay, 0);
            assert(dm_overlay_visible() == 2); controls(0);
            atomic_store(&g_edit, 1); controls(1);
        } else {
            // The actual menu action enables controls even with a used pad present,
            // and persists both choices through the existing settings-save path.
            atomic_store(&g_set_overlay, 0); saves = 0;
            menu_do(OVM_OVERLAY);
            assert(saves == 1 && dm_overlay_visible() == 1); controls(1);
            menu_do(OVM_OVERLAY);
            assert(saves == 2 && dm_overlay_visible() == 2); controls(0);
            menu_do(OVM_FRAMEGEN);
            assert(!dm_framegen_enabled() && saves == 2);
            lossless_available = 1;
            assert(!dm_framegen_enabled());  // Import does not turn on the switch.
            menu_do(OVM_FRAMEGEN);
            assert(dm_framegen_enabled() && saves == 3);
            lossless_available = 0;
            assert(!dm_framegen_enabled());
            menu_do(OVM_FRAMEGEN);
            assert(!dm_framegen_enabled() && saves == 3);
            lossless_available = 1;
            assert(dm_framegen_enabled());   // A replacement DLL restores the saved choice.
            menu_do(OVM_FRAMEGEN);
            assert(!dm_framegen_enabled() && saves == 4);
            lossless_available = 0;
            int before = dll_imports;
            menu_do(OVM_FG_IMPORT);
            assert(dll_imports == before + 1 && saves == 4);
        }
    }
    return 0;
}
'''
        cls.tmp = tempfile.TemporaryDirectory(prefix='nx2a_visibility_')
        cls.addClassCleanup(cls.tmp.cleanup)
        tmp = Path(cls.tmp.name)
        (tmp / 'android_profile.h').write_text(android_profile.header(None), encoding='utf-8')
        c, cls.exe = tmp / 'visibility.c', tmp / 'visibility'
        c.write_text(harness, encoding='utf-8')
        result = subprocess.run([cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                 f'-I{tmp}', f'-I{ROOT / "nxnative/dm/android"}',
                                 f'-I{ROOT / "nxnative/dm/host"}', str(c), '-lm', '-o', str(cls.exe)],
                                capture_output=True, text=True, timeout=60)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def run_case(self, case):
        with tempfile.TemporaryDirectory(prefix='nx2a_touch_') as folder:   # (a scratch folder for the cases that read files)
            result = subprocess.run([str(self.exe), str(case), folder], capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_stick_edges_reach_full_output_with_fixed_sensitivity(self):
        self.run_case(11)

    def test_hidden_controls_are_omitted_in_play_and_selectable_in_editor(self):
        self.run_case(8)

    def test_no_menu_button_gives_its_place_to_the_game_and_back_opens_the_menu(self):
        self.run_case(9)

    def test_visibility_follows_last_input_when_enabled(self):
        self.run_case(1)

    def test_hidden_controls_keep_menu_accessible(self):
        self.run_case(2)

    def test_touch_restores_controls_with_controller_in_use(self):
        self.run_case(4)

    def test_touch_restores_phone_vibration_without_used_controller(self):
        self.run_case(5)

    def test_show_gamepad_off_keeps_menu_accessible_through_input_handoff(self):
        self.run_case(6)

    def test_idle_controller_motion_leaves_touch_controls_usable(self):
        self.run_case(7)

    def test_each_controller_is_a_player_of_its_own(self):
        self.run_case(10)

    def test_exit_game_arms_then_exits_on_the_second_press(self):
        self.run_case(12)

    def test_frame_rate_limit_and_gpu_turbo_cycle_and_reach_the_environment(self):
        self.run_case(13)

    def test_touch_mode_zones_turn_the_camera_hold_l3_on_a_double_tap_and_end_with_their_finger(self):
        self.run_case(14)

    def test_an_eden_layout_takes_the_touches_hides_the_classic_gamepad_and_switches_templates(self):
        self.run_case(15)


if __name__ == '__main__':
    unittest.main()
