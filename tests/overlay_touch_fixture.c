// Host test of the touch gamepad's input core (tests/test_overlay_touch.py compiles and runs it): ov_input.h, ov_swipe.h and ov_touch.h.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_touch.h"

static int near(float a, float b, float e) { return fabsf(a - b) <= e; }
static ovt_file F; static ovt R;

static void setup(const char *text, int profile) {
    char err[128]; ovt_parse(text, &F, err, sizeof err);
    // a 2400 x 1080 window, 2.5 px per dp, stick radii 150 / 130 px
    ovt_configure(&R, &F, profile, 2400, 1080, 0, 1080, 2.5f, 150, 130);
}
static void out(uint64_t *b, ov_vec st[2]) { ovt_output(&R, b, st); }

// ---- ov_input.h
static void test_aggregator(void) {
    ov_input a; ovi_reset(&a); uint64_t b; ov_vec st[2];
    ovi_buttons(&a, 1, DM_BTN_A, 0, 0); ovi_buttons(&a, 2, DM_BTN_A | DM_BTN_B, 0, 0);
    ovi_resolve(&a, &b, st); assert(b == (DM_BTN_A | DM_BTN_B));
    ovi_release(&a, 2); ovi_resolve(&a, &b, st); assert(b == DM_BTN_A);   // a finger lifting never releases a button another source holds
    ovi_stick(&a, 1, 0, (ov_vec){0.5f, 0}); ovi_stick(&a, 3, 0, (ov_vec){-1, 0});   // the newest claim wins ...
    ovi_resolve(&a, &b, st); assert(st[0].x == -1 && st[1].x == 0);
    ovi_stick(&a, 1, 0, (ov_vec){0.7f, 0}); ovi_resolve(&a, &b, st); assert(st[0].x == -1);   // ... and moving an older claim does not make it newer
    ovi_release_stick(&a, 3); ovi_resolve(&a, &b, st); assert(near(st[0].x, 0.7f, 1e-6f));   // the older claim comes back
    ovi_stick(&a, 4, 1, (ov_vec){NAN, 0}); ovi_resolve(&a, &b, st); assert(st[1].x == 0);   // a NaN vector is refused
    ovi_stick(&a, 5, 7, (ov_vec){1, 1}); assert(!ovi_find(&a, 5));   // so is a stick that does not exist
    for (int i = 0; i < OVI_MAX_SRC + 10; i++) ovi_buttons(&a, 100 + i, DM_BTN_X, 0, 0);   // a full table drops new sources instead of crashing
    ovi_reset(&a); assert(!ovi_any(&a));
}
static void test_turbo_and_pulse(void) {
    ov_input a; ovi_reset(&a); uint64_t b; ov_vec st[2];
    ovi_buttons(&a, 1, DM_BTN_A, 10, 1000);   // 10 Hz: 50 ms halves
    ovi_resolve(&a, &b, st); assert(b == DM_BTN_A);
    assert(!ovi_tick(&a, 1049)); ovi_resolve(&a, &b, st); assert(b == DM_BTN_A);
    assert(ovi_tick(&a, 1050)); ovi_resolve(&a, &b, st); assert(b == 0);
    assert(ovi_tick(&a, 1100)); ovi_resolve(&a, &b, st); assert(b == DM_BTN_A);
    ovi_buttons(&a, 1, DM_BTN_A, 10, 1111); assert(a.s[0].turbo_next == 1150 + 0 || ovi_find(&a, 1)->turbo_next == 1150);   // the same mask and rate keeps the phase
    // a slow tick cannot claim a fast rate: 10 Hz asked, ticks 200 ms apart give 2.5 Hz
    ovi_buttons(&a, 2, DM_BTN_B, 10, 2000); ovi_tick(&a, 2200); assert(near(ovi_find(&a, 2)->turbo_eff_hz, 2.5f, 0.01f));
    ovi_buttons(&a, 2, 0, 0, 0); assert(!ovi_find(&a, 2));
    ovi_buttons(&a, 3, DM_BTN_X, 99, 0); assert(ovi_find(&a, 3)->turbo_hz == 0);   // a rate over 60 Hz is no turbo
    ovi_reset(&a);
    ovi_pulse(&a, 9, DM_BTN_Y, 1, (ov_vec){0, 1}, 5000, 100);
    ovi_resolve(&a, &b, st); assert(b == DM_BTN_Y && st[1].y == 1);
    assert(!ovi_tick(&a, 5099)); assert(ovi_tick(&a, 5100));
    ovi_resolve(&a, &b, st); assert(b == 0 && st[1].y == 0 && !ovi_any(&a));
}
static void test_tap(void) {
    ovi_tap t = {0}; ovi_tap_note(&t, 100, 100, 1000);
    assert(!ovi_tap_double(&t, 100, 100, 1300, 250, 30));   // too late (and the tap is spent)
    ovi_tap_note(&t, 100, 100, 1000); assert(!ovi_tap_double(&t, 300, 100, 1100, 250, 30));
    ovi_tap_note(&t, 100, 100, 1000); assert(ovi_tap_double(&t, 110, 105, 1200, 250, 30)); assert(!ovi_tap_double(&t, 110, 105, 1210, 250, 30));
}

// ---- ov_swipe.h
static ov_vec swipe_run(ovs_preset p, float rate_hz, float px_per_s, int ms) {   // a finger moving right at px_per_s, sampled at rate_hz, ticked every 8 ms
    ovs_motion m; ovs_init(&m, &p, 2.5f, 1080, 0); ov_vec v = {0, 0};
    int64_t last_tick = 0; double next = 0, x = 0;
    for (int64_t t = 1; t <= ms; t++) {
        if (t >= next) { next += 1000.0 / rate_hz; double nx = px_per_s * t / 1000.0; ovs_move(&m, (float)(nx - x), 0, t); x = nx; }
        if (t % 8 == 0) { v = ovs_tick(&m, t, t - last_tick); last_tick = t; }
    }
    return v;
}
static void test_swipe(void) {
    ovs_preset p = ovs_default(); assert(ovs_valid(&p));
    ov_vec a = swipe_run(p, 60, 540, 400), b = swipe_run(p, 120, 540, 400), c = swipe_run(p, 240, 540, 400);
    assert(a.x > 0.3f && a.x < 1.0f && near(a.y, 0, 0.02f));   // moving right turns the stick right
    assert(near(a.x, b.x, 0.03f) && near(a.x, c.x, 0.03f));   // the sampling rate does not change the result
    ov_vec fast = swipe_run(p, 120, 5400, 400); assert(near(hypotf(fast.x, fast.y), 1.0f, 0.001f));   // saturates at the stick's rim, never beyond
    ov_vec slow = swipe_run(p, 120, 100, 400); assert(slow.x >= p.deadzone - 1e-6f && slow.x < a.x);   // a slow movement starts at the dead zone
    ovs_motion m; ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, 20, 0, 10); ov_vec v = ovs_tick(&m, 16, 16); assert(v.x > 0);
    v = ovs_tick(&m, 60, 44); assert(v.x == 0 && v.y == 0);   // the finger stopped: the stick goes back after stop_ms
    // up is up: the finger moving up the screen (negative dy) pushes the stick up
    ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, 0, -20, 10); v = ovs_tick(&m, 16, 16); assert(v.y > 0 && near(v.x, 0, 1e-4f));
    p.invert_y = 1; ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, 0, -20, 10); v = ovs_tick(&m, 16, 16); assert(v.y < 0);
    p = ovs_default(); p.swap_axes = 1; ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, 20, 0, 10); v = ovs_tick(&m, 16, 16); assert(v.y > 0 && near(v.x, 0, 1e-4f));
    // the validator
    p = ovs_default(); p.deadzone = 1; assert(!ovs_valid(&p)); p = ovs_default(); p.max_speed = 0; assert(!ovs_valid(&p));
    p = ovs_default(); p.sens_x = NAN; assert(!ovs_valid(&p)); p = ovs_default(); p.stop_ms = 0; assert(!ovs_valid(&p));
    p = ovs_default(); p.curve_n = 3; p.curve_in[0] = 0; p.curve_out[0] = 0; p.curve_in[1] = 0.5f; p.curve_out[1] = 0.8f; p.curve_in[2] = 1; p.curve_out[2] = 1; assert(ovs_valid(&p));
    p.curve_out[1] = 1.2f; assert(!ovs_valid(&p));
    p.curve_out[1] = 0.8f; p.curve_in[1] = 0; assert(!ovs_valid(&p));   // not increasing
    // a curve bends the response: input 0.5 reached by a speed of 0.8
    p = ovs_default(); p.deadzone = 0; p.curve_n = 3; p.curve_in[1] = 0.5f; p.curve_out[1] = 0.8f; p.curve_in[2] = 1; p.curve_out[2] = 1;
    assert(near(ovs_compensate(0.8f, &p), 0.5f, 1e-5f) && near(ovs_compensate(0.4f, &p), 0.25f, 1e-5f));
    // a turn goes the short way round: from just under +pi to just over -pi is a small turn, not a spin
    p = ovs_default(); p.turn_smoothing_ms = 50; ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, -20, -1, 10); ovs_tick(&m, 16, 16);
    ovs_move(&m, -20, 1, 20); v = ovs_tick(&m, 24, 8); assert(v.x < 0);
    // a preset change that flips an axis starts the motion over
    p = ovs_default(); ovs_init(&m, &p, 2.5f, 1080, 0); ovs_move(&m, 20, 0, 5); ovs_tick(&m, 8, 8); ovs_preset q = p; q.invert_x = 1; assert(ovs_update(&m, &q, 9)); assert(m.out.x == 0);
}

// ---- the file
static void test_parse(void) {
    char err[128]; ovt_file f;
    int bad = ovt_parse(
        "# a profile\n"
        "swipe cam sens=1.2 dead=0.1 curve=0:0,0.5:0.7,1:1 scale=dp\n"
        "profile play\n"
        "opacity 40\n"
        "zone jump gesture x=0 y=0 w=0.2 h=0.5 up=a tap=zl+a down=lstick.down timing=immediate pulse=80   # trailing comment\n"
        "zone look swipe x=0.5 y=0 w=0.5 h=1 preset=cam\n"
        "remap l3 btn=ls+a turbo=12\n"
        "hide minus\n"
        "move a x=0.7 y=0.5 scale=1.2\n"
        "profile two\n"
        "zone m stick x=0 y=0 w=0.5 h=1 stick=l free=1 dbl=ls\n", &f, err, sizeof err);
    assert(bad == 0 && !err[0] && f.n == 2 && f.np == 1);
    assert(!strcmp(f.p[0].name, "play") && f.p[0].nz == 2 && f.p[0].opacity == 40 && f.p[0].nr == 1 && f.p[0].nm == 2);
    const ovt_zone *z = &f.p[0].z[0];
    assert(z->kind == OVT_ZONE_GESTURE && z->immediate && z->pulse_ms == 80 && z->g[OVT_G_UP].btn == DM_BTN_A && z->g[OVT_G_TAP].btn == (DM_BTN_ZL | DM_BTN_A));
    assert(z->g[OVT_G_DOWN].stick == 0 && z->g[OVT_G_DOWN].sdir == OVT_G_DOWN && z->g[OVT_G_LEFT].stick == -1);
    assert(f.p[0].z[1].preset == 0 && f.presets[0].scale_dp == 1 && f.presets[0].curve_n == 3);
    assert(f.p[0].r[0].btn == (DM_BTN_LS | DM_BTN_A) && f.p[0].r[0].turbo_hz == 12);
    assert(f.p[0].m[0].hide && f.p[0].m[1].has_pos && f.p[0].m[1].scale == 1.2f);
    assert(f.p[1].z[0].free_follow && f.p[1].z[0].dbl_btn == DM_BTN_LS && f.p[1].z[0].stick == 0);
    // rows before any `profile` go to "default"
    ovt_parse("zone m stick x=0 y=0 w=0.5 h=1\n", &f, err, sizeof err); assert(f.n == 1 && !strcmp(f.p[0].name, "default") && f.p[0].nz == 1);
    // one bad row costs only itself, and the reason names the line
    bad = ovt_parse(
        "profile p\n"
        "zone ok stick x=0 y=0 w=0.5 h=1\n"
        "zone bad1 stick x=0.8 y=0 w=0.5 h=1\n"            // outside the window
        "zone bad2 gesture x=0 y=0 w=1 h=1\n"              // no binding
        "zone bad3 gesture x=0 y=0 w=1 h=1 up=nope\n"      // not a button
        "zone bad4 swipe x=0 y=0 w=1 h=1 preset=missing\n" // no such preset
        "zone ok2 swipe x=0.5 y=0 w=0.5 h=1\n"
        "remap a btn=\n" "remap a btn=a+b turbo=99\n" "hide\n" "move a x=2 y=0\n" "opacity 5\n" "bogus row\n" "zone ok stick x=0 y=0 w=1 h=1\n", &f, err, sizeof err);
    assert(bad == 11 && f.p[0].nz == 2 && !strncmp(err, "line 3:", 7));
    // button zones, and what is drawn
    bad = ovt_parse(
        "profile p\n"
        "zone sprint button x=0.8 y=0.5 w=0.1 h=0.2 btn=zl+a show=1 label=SP\n"
        "zone auto button x=0.8 y=0.7 w=0.1 h=0.2 btn=b turbo=12\n"
        "zone op gesture x=0.1 y=0.1 w=0.1 h=0.1 tap=@opacity_next show=1 label=OP\n"
        "zone b1 button x=0 y=0 w=0.1 h=0.1\n"              // no buttons
        "zone b2 button x=0 y=0 w=0.1 h=0.1 btn=a turbo=0\n"   // a rate of zero
        "zone b3 button x=0 y=0 w=0.1 h=0.1 btn=a label=toolong7\n"
        "zone b4 button x=0 y=0 w=0.1 h=0.1 btn=a label=a\x01" "b\n"   // (a control character is out)
        "zone b5 stick x=0 y=0 w=0.1 h=0.1 btn=a\n"            // btn is for button zones
        "zone b6 swipe x=0 y=0 w=0.1 h=0.1 show=1\n", &f, err, sizeof err);
    assert(f.p[0].nz == 3 && bad == 6);
    assert(f.p[0].z[0].kind == OVT_ZONE_BUTTON && f.p[0].z[0].btn == (DM_BTN_ZL | DM_BTN_A) && f.p[0].z[0].show && !strcmp(f.p[0].z[0].label, "SP"));
    assert(f.p[0].z[1].turbo_hz == 12 && !f.p[0].z[1].show);
    { float rc[4]; const char *lab; assert(ovt_shown(&f.p[0], 0, rc, &lab) && !strcmp(lab, "SP") && rc[0] == 0.8f && rc[3] == 0.2f);
      assert(ovt_shown(&f.p[0], 1, rc, &lab) && !strcmp(lab, "OP") && !ovt_shown(&f.p[0], 2, rc, &lab) && !ovt_shown(NULL, 0, rc, &lab)); }
    // hostile input: a huge line, many fields, binary junk and an empty file never crash
    char big[2000]; memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0; ovt_parse(big, &f, err, sizeof err);
    ovt_parse("zone a b c d e f g h i j k l m n o p q r s t u v w x y z\n", &f, err, sizeof err); assert(f.rejected == 1);
    ovt_parse("\xff\xfe\x01\x02=\t=\n", &f, err, sizeof err); ovt_parse("", &f, err, sizeof err); assert(f.n == 0);
    char many[4000] = ""; for (int i = 0; i < 40; i++) { char l[64]; snprintf(l, sizeof l, "profile p%d\n", i); strcat(many, l); } ovt_parse(many, &f, err, sizeof err); assert(f.n == OVT_MAX_PROFILES && f.rejected == 40 - OVT_MAX_PROFILES);
    // the built-in profile parses cleanly
    assert(ovt_parse(OVT_MOBILE, &f, err, sizeof err) == 0 && f.n == 1 && f.p[0].nz == 2);
    // bindings
    ovt_bind b; assert(ovt_binding("zl+a+rstick.up_left", &b) && b.btn == (DM_BTN_ZL | DM_BTN_A) && b.stick == 1 && b.sdir == OVT_G_UP_LEFT);
    assert(ovt_binding("@profile_next", &b) && b.action == OVT_ACT_PROFILE_NEXT);
    assert(!ovt_binding("lstick.tap", &b) && !ovt_binding("a+", &b) && !ovt_binding("", &b) && !ovt_binding("@nothing", &b) && !ovt_binding("lstick.up+rstick.up", &b));
}

// ---- the runtime
static void test_stick_zone(void) {
    setup("profile p\nzone move stick x=0 y=0 w=0.5 h=1 stick=l free=1 dbl=ls\n", 0);
    uint64_t b; ov_vec st[2];
    assert(ovt_down(&R, 0, 400, 500, 1000)); out(&b, st); assert(st[0].x == 0 && st[0].y == 0);
    ovt_move_to(&R, 0, 400 + 150, 500, 1010); out(&b, st); assert(near(st[0].x, 1, 1e-5f) && near(st[0].y, 0, 1e-5f));   // the rim: full right
    ovt_move_to(&R, 0, 400 + 300, 500, 1020);   // far past the rim: the centre follows, the stick stays at the rim
    out(&b, st); assert(near(st[0].x, 1, 1e-5f)); float ox, oy, kx, ky; assert(ovt_view(&R, 0, &ox, &oy, &kx, &ky) && near(ox, 550, 0.01f));
    ovt_move_to(&R, 0, 400 + 300 - 150, 500, 1030); out(&b, st); assert(near(st[0].x, 0, 1e-5f));   // back by one radius from the thumb's farthest point: the stick is centred at once
    ovt_move_to(&R, 0, 550, 350, 1040); out(&b, st); assert(st[0].y > 0.99f);   // up the screen is up for the game
    ovt_up(&R, 0, 550, 350, 1050); out(&b, st); assert(st[0].x == 0 && st[0].y == 0 && !ovt_active(&R));
    // no following: the thumb past the rim stays put, the way back passes the centre
    setup("profile p\nzone move stick x=0 y=0 w=0.5 h=1 stick=l\n", 0);
    ovt_down(&R, 0, 400, 500, 0); ovt_move_to(&R, 0, 700, 500, 10); ovt_move_to(&R, 0, 550, 500, 20); out(&b, st); assert(st[0].x > 0.9f);
    ovt_up(&R, 0, 550, 500, 30);
    // the circle stays whole on the screen: a touch at the very edge starts from a centre one radius in
    ovt_down(&R, 0, 5, 5, 100); assert(ovt_view(&R, 0, &ox, &oy, &kx, &ky) && ox == 150 && oy == 150);
    ovt_cancel(&R, 0); out(&b, st); assert(st[0].x == 0 && !ovt_active(&R));
    // a second finger on the same zone is the game's
    ovt_down(&R, 0, 400, 500, 200); assert(!ovt_down(&R, 1, 450, 520, 210) && ovt_held_by_zone(&R, 0) && !ovt_held_by_zone(&R, 1));
    ovt_cancel_all(&R); assert(!ovt_active(&R));
}
static void test_double_tap(void) {
    setup("profile p\nzone move stick x=0 y=0 w=0.5 h=1 stick=l dbl=ls\n", 0);
    uint64_t b; ov_vec st[2];
    ovt_down(&R, 0, 400, 500, 1000); ovt_up(&R, 0, 401, 500, 1080);   // a short tap ...
    ovt_down(&R, 0, 405, 502, 1200); out(&b, st); assert(b == DM_BTN_LS);   // ... and a second touch soon after: L3 while it is down
    ovt_move_to(&R, 0, 500, 500, 1300); out(&b, st); assert(b == DM_BTN_LS && st[0].x > 0);   // it still steers
    ovt_up(&R, 0, 500, 500, 1400); out(&b, st); assert(b == 0 && st[0].x == 0);
    ovt_down(&R, 0, 400, 500, 1500); out(&b, st); assert(b == 0);   // the double tap was spent: the next touch is a plain one
    ovt_up(&R, 0, 400, 500, 1550);
    ovt_down(&R, 0, 400, 500, 1900); out(&b, st); assert(b == 0);   // 350 ms after a tap: too slow
    ovt_up(&R, 0, 400, 500, 1950);   // a tap that held 400 ms, or moved far, is not a tap
    ovt_down(&R, 0, 400, 500, 3000); ovt_up(&R, 0, 400, 500, 3400); ovt_down(&R, 0, 400, 500, 3450); out(&b, st); assert(b == 0); ovt_up(&R, 0, 400, 500, 3460);
    ovt_down(&R, 0, 400, 500, 4000); ovt_move_to(&R, 0, 500, 500, 4040); ovt_up(&R, 0, 500, 500, 4080); ovt_down(&R, 0, 400, 500, 4120); out(&b, st); assert(b == 0);
    // a cancelled touch is no tap
    ovt_cancel_all(&R); ovt_down(&R, 0, 400, 500, 5000); ovt_cancel(&R, 0); ovt_down(&R, 0, 400, 500, 5050); out(&b, st); assert(b == 0);
}
static void test_swipe_zone(void) {
    setup("profile p\nswipe cam sens=1 dead=0.15 max=2 turn=24 stop=40\nzone look swipe x=0.5 y=0 w=0.5 h=1 stick=r preset=cam\n", 0);
    uint64_t b; ov_vec st[2]; float ox, oy, kx, ky;
    assert(ovt_down(&R, 3, 1800, 500, 1000) && ovt_needs_tick(&R));
    for (int t = 1008; t <= 1200; t += 8) { ovt_move_to(&R, 3, 1800 + (t - 1000) * 0.5f, 500, t); ovt_tick(&R, t); }
    out(&b, st); assert(st[1].x > 0.15f && st[0].x == 0);   // the camera stick turns, the left one is not touched
    assert(ovt_view(&R, 1, &ox, &oy, &kx, &ky) && oy < 0 && kx > 0);
    for (int t = 1208; t <= 1300; t += 8) ovt_tick(&R, t);   // the finger rests: the stick returns to the middle
    out(&b, st); assert(st[1].x == 0 && st[1].y == 0);
    ovt_tick(&R, 1300 + 1000);   // a long stall (the app was away): no jump, the stick stays centred
    ovt_move_to(&R, 3, 1905, 500, 2310); ovt_tick(&R, 2312); out(&b, st); assert(st[1].x > 0 && st[1].x < 1.0f);   // the stall's time is not paid for by a jump
    ovt_up(&R, 3, 1905, 500, 2400); out(&b, st); assert(st[1].x == 0 && !ovt_needs_tick(&R));
    // a finger that goes down on the other half is not the camera's
    assert(!ovt_down(&R, 4, 300, 500, 3000));
}
static void test_idle_then_swipe(void) {   // the tick clock restarts with the first finger: a swipe after a long idle keeps its first movement
    setup("profile p\nzone camera swipe x=0.5 y=0 w=0.5 h=1\n", 0);
    uint64_t b; ov_vec st[2];
    ovt_down(&R, 0, 1500, 300, 1000); ovt_move_to(&R, 0, 1520, 300, 1008); ovt_tick(&R, 1016); ovt_up(&R, 0, 1520, 300, 1020);
    ovt_down(&R, 0, 1500, 300, 60000); ovt_move_to(&R, 0, 1520, 300, 60008); ovt_tick(&R, 60016); out(&b, st); assert(st[1].x > 0);
    ovt_cancel_all(&R);
}
static void test_gesture_zone(void) {
    const char *prof = "profile p\nzone g gesture x=0 y=0 w=0.5 h=1 tap=a up=x right=b+y down=lstick.down left=@opacity_next timing=release dist=20\n";
    setup(prof, 0); uint64_t b; ov_vec st[2];
    // a tap
    ovt_down(&R, 0, 300, 300, 1000); ovt_up(&R, 0, 301, 300, 1100); out(&b, st); assert(b == DM_BTN_A);   // a pulse starts ...
    ovt_tick(&R, 1150); out(&b, st); assert(b == DM_BTN_A); ovt_tick(&R, 1200); out(&b, st); assert(b == 0);   // ... and ends after 100 ms
    assert(ovt_take_haptic(&R) && !ovt_take_haptic(&R));
    // a slow press is not a tap
    ovt_down(&R, 0, 300, 300, 2000); ovt_up(&R, 0, 300, 300, 2400); out(&b, st); assert(b == 0);
    // a swipe: nothing until the finger lifts (release timing), then the mapped direction
    ovt_down(&R, 0, 300, 500, 3000); ovt_move_to(&R, 0, 300, 400, 3050); out(&b, st); assert(b == 0);
    ovt_up(&R, 0, 300, 400, 3100); out(&b, st); assert(b == DM_BTN_X);
    ovt_cancel_all(&R);
    // a diagonal swipe resolves to the nearest MAPPED direction (up-right: up and right are both 45 degrees away, so the first mapped one wins)
    ovt_down(&R, 0, 300, 500, 4000); ovt_move_to(&R, 0, 360, 440, 4040); ovt_up(&R, 0, 360, 440, 4060); out(&b, st); assert(b == DM_BTN_X || b == (DM_BTN_B | DM_BTN_Y));
    ovt_cancel_all(&R);
    // down-left: left is mapped (an action, not buttons) and nearer than down? both 45: still resolves to one of them, never to an unmapped direction
    ovt_down(&R, 0, 300, 500, 4500); ovt_move_to(&R, 0, 240, 560, 4540); ovt_up(&R, 0, 240, 560, 4560); out(&b, st); assert(b == 0 && st[0].y <= 0);
    ovt_cancel_all(&R);
    // a stick direction as a pulse
    ovt_down(&R, 0, 300, 400, 5000); ovt_move_to(&R, 0, 300, 480, 5040); ovt_up(&R, 0, 300, 480, 5060); out(&b, st); assert(st[0].y == -1 && b == 0);
    ovt_tick(&R, 5200); out(&b, st); assert(st[0].y == 0);
    ovt_cancel_all(&R);
    // an action
    ovt_down(&R, 0, 300, 400, 6000); ovt_move_to(&R, 0, 200, 400, 6040); ovt_up(&R, 0, 200, 400, 6060); assert(ovt_next_action(&R) == OVT_ACT_OPACITY_NEXT && ovt_next_action(&R) == 0);
    // immediate timing, held: the output stays while the finger stays, and ends with it
    setup("profile p\nzone g gesture x=0 y=0 w=0.5 h=1 up=a timing=immediate hold=1 dist=20\n", 0);
    ovt_down(&R, 0, 300, 500, 1000); out(&b, st); assert(b == 0); ovt_move_to(&R, 0, 300, 440, 1040); out(&b, st); assert(b == DM_BTN_A);
    ovt_move_to(&R, 0, 300, 300, 1080); out(&b, st); assert(b == DM_BTN_A); ovt_up(&R, 0, 300, 300, 1100); out(&b, st); assert(b == 0);
    // immediate, not held: a pulse
    setup("profile p\nzone g gesture x=0 y=0 w=0.5 h=1 up=a timing=immediate hold=0 dist=20 pulse=60\n", 0);
    ovt_down(&R, 0, 300, 500, 1000); ovt_move_to(&R, 0, 300, 440, 1040); out(&b, st); assert(b == DM_BTN_A); ovt_tick(&R, 1100); out(&b, st); assert(b == 0);
    ovt_up(&R, 0, 300, 440, 1120);
    // pulses that are asked faster than they end do not pile up forever
    for (int i = 0; i < 200; i++) { ovt_down(&R, 0, 300, 500, 2000 + i * 3); ovt_up(&R, 0, 300, 500, 2001 + i * 3); }
    ovt_tick(&R, 100000); out(&b, st); assert(b == 0 && !ovt_active(&R));
}
static void test_button_zone(void) {
    setup("profile p\nzone camera swipe x=0.5 y=0 w=0.5 h=1\nzone sprint button x=0.8 y=0.5 w=0.1 h=0.2 btn=zl+a\nzone auto button x=0.8 y=0.75 w=0.1 h=0.2 btn=b turbo=10\n", 0);   // (a later zone wins where they overlap: the buttons go over the camera)
    uint64_t b; ov_vec st[2];
    assert(ovt_down(&R, 0, 2000, 650, 1000)); out(&b, st); assert(b == (DM_BTN_ZL | DM_BTN_A) && ovt_take_haptic(&R));   // held while the finger is down ...
    ovt_move_to(&R, 0, 2100, 300, 1100); out(&b, st); assert(b == (DM_BTN_ZL | DM_BTN_A) && st[1].x == 0 && st[1].y == 0);   // ... and sliding off turns nothing: the finger stays the button's
    ovt_up(&R, 0, 2100, 300, 1200); out(&b, st); assert(b == 0 && !ovt_active(&R));
    // a turbo button toggles on the ticks, and a second finger on the camera works at the same time
    ovt_down(&R, 1, 2000, 850, 2000); assert(ovt_needs_tick(&R)); out(&b, st); assert(b == DM_BTN_B);
    ovt_down(&R, 2, 1500, 300, 2010); ovt_move_to(&R, 2, 1540, 300, 2020); ovt_tick(&R, 2050); out(&b, st); assert(b == 0 && st[1].x > 0);   // (the turbo's off phase at 50 ms)
    ovt_tick(&R, 2100); out(&b, st); assert(b == DM_BTN_B);
    ovt_up(&R, 1, 2000, 850, 2110); out(&b, st); assert(b == 0 && st[1].x == 0 && ovt_held_by_zone(&R, 2));   // (the camera finger rested for 80 ms: the camera is still, the finger still its)
    ovt_cancel(&R, 2); out(&b, st); assert(st[1].x == 0 && !ovt_active(&R));
    // a second finger on a held button zone is the game's
    ovt_down(&R, 0, 2000, 650, 3000); assert(!ovt_down(&R, 1, 2010, 660, 3001)); ovt_cancel_all(&R);
}
static void test_hold_remap_and_merge(void) {
    setup("profile p\nzone move stick x=0 y=0 w=0.5 h=1 stick=l\nzone look swipe x=0.5 y=0 w=0.5 h=1\n", 0);
    uint64_t b; ov_vec st[2];
    ovt_hold(&R, 5, DM_BTN_A | DM_BTN_B, 0, 100); ovt_hold(&R, 6, DM_BTN_A, 10, 100); out(&b, st); assert(b == (DM_BTN_A | DM_BTN_B));
    ovt_tick(&R, 150); out(&b, st); assert(b == (DM_BTN_A | DM_BTN_B));   // the turbo one went up, the other still holds A
    ovt_unhold(&R, 5); out(&b, st); assert(b == 0);   // the plain combination is gone, the turbo one is in its off phase
    ovt_tick(&R, 200); out(&b, st); assert(b == DM_BTN_A);
    ovt_unhold(&R, 6); out(&b, st); assert(b == 0);
    // a zone's buttons and a held button together
    ovt_hold(&R, 5, DM_BTN_X, 0, 300); ovt_down(&R, 0, 400, 500, 300); ovt_down(&R, 1, 1800, 500, 300); ovt_move_to(&R, 0, 500, 500, 310); out(&b, st); assert(b == DM_BTN_X && st[0].x > 0);
    ovt_cancel(&R, 0); ovt_cancel(&R, 1);
}
static void test_robustness(void) {
    setup("profile p\nzone move stick x=0 y=0 w=0.5 h=1 stick=l\n", 0);
    uint64_t b; ov_vec st[2];
    assert(!ovt_down(&R, -1, 1, 1, 0) && !ovt_down(&R, 99, 1, 1, 0) && !ovt_down(&R, 0, NAN, 1, 0) && !ovt_down(&R, 0, 1, INFINITY, 0));
    ovt_move_to(&R, 0, 1, 1, 0); ovt_up(&R, 0, 1, 1, 0); ovt_cancel(&R, 7); ovt_move_to(&R, 99, 1, 1, 0);   // events for fingers that are not held: ignored
    ovt_down(&R, 0, 400, 500, 1000); assert(ovt_down(&R, 0, 700, 700, 1001));   // the same pointer going down twice is ignored
    ovt_move_to(&R, 0, NAN, 5, 1002); ovt_move_to(&R, 0, 1e30f, 1e30f, 1003); out(&b, st); assert(isfinite(st[0].x) && isfinite(st[0].y) && hypotf(st[0].x, st[0].y) <= 1.0001f);
    ovt_up(&R, 0, NAN, NAN, 1004); assert(!ovt_active(&R));
    // time never goes backwards: a stale event time does not rewind a turbo or a tap
    ovt_down(&R, 0, 400, 500, 5000); ovt_up(&R, 0, 400, 500, 4000); assert(R.now == 5000);
    // no profile: nothing is a zone
    ovt_configure(&R, &F, 5, 2400, 1080, 0, 1080, 2.5f, 150, 130); assert(!ovt_down(&R, 0, 400, 500, 0));
    ovt_configure(&R, NULL, 0, 2400, 1080, 0, 1080, 2.5f, 150, 130); assert(!ovt_down(&R, 0, 400, 500, 0));
    // a band under the picture (a folded phone): the zones live in it and the picture keeps the touches above
    setup("profile p\nzone move stick x=0 y=0 w=1 h=1 stick=l\n", 0); ovt_configure(&R, &F, 0, 2000, 1900, 1125, 775, 2.5f, 150, 130);
    assert(!ovt_down(&R, 0, 500, 1000, 0) && ovt_down(&R, 1, 500, 1500, 0));
}

int main(void) {
    test_aggregator(); test_turbo_and_pulse(); test_tap(); test_swipe(); test_parse();
    test_stick_zone(); test_double_tap(); test_swipe_zone(); test_idle_then_swipe(); test_gesture_zone(); test_button_zone(); test_hold_remap_and_merge(); test_robustness();
    puts("ok"); return 0;
}
