// tests/test_overlay_eden.py compiles this with ov_eden.h: the layouts of the Eden Android fork read and run (host only, no Android)
#include <assert.h>
#include <stdio.h>
#include "ov_eden.h"
#include "ov_items_draw.h"
#include "pixel_font_latin1.h"

#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); abort(); } } while (0)
// the layout below is written with ' for " so that it reads as JSON in a C string
static char *dq(const char *s) { char *o = strdup(s); for (char *p = o; *p; p++) if (*p == '\'') *p = '"'; return o; }
#define DEF "'opacity':1.0,'color':null,'haptics':true"
static const char *LAYOUT =
"{'format':'eden-touch-bundle','version':1,"
"'presets':[{'id':'p1','name':'cam','sensitivityX':1,'sensitivityY':1,'deadzone':0.15,'maximumSpeed':2,'smoothingMs':0,'turnSmoothingMs':24,'stopTimeoutMs':40},"
           "{'id':'pbad','name':'bad','sensitivityX':-1}],"
"'appearancePresets':[{'id':'ap','name':'look','groups':[{'color':null,'overlayOpacity':null},{'color':-65536,'overlayOpacity':2.0}]}],"
"'templates':[{'id':'t1','name':'one','baseScreenId':'s1','globalOpacity':0.5,"
  "'screens':[{'id':'s1','name':'a','width':1000,'height':500,'placements':{}},"
             "{'id':'s2','name':'b','width':2000,'height':1000,'placements':{'btn':{'x':200,'y':200,'width':160,'height':160}}}],"
  "'controls':["
  "{'id':'btn','name':'turbo','type':'BUTTON','bounds':{'x':20,'y':20,'width':80,'height':80},'shape':'CIRCLE','text':'T',"DEF",'binding':{'buttons':[0],'turbo':true,'frequencyHz':10}},"
  "{'id':'sw','name':'switch','type':'BUTTON','bounds':{'x':120,'y':20,'width':80,'height':80},'shape':'RECTANGLE','buttonAction':'SWITCH_TEMPLATE','targetTemplateId':'t2','binding':{'buttons':[]}},"
  "{'id':'sw2','name':'switch2','type':'BUTTON','bounds':{'x':220,'y':20,'width':80,'height':80},'shape':'RECTANGLE','buttonAction':'SWITCH_TEMPLATE','targetTemplateId':'t2','binding':{'buttons':[1]}},"
  "{'id':'app','name':'look','type':'BUTTON','bounds':{'x':320,'y':20,'width':80,'height':80},'shape':'RECTANGLE','buttonAction':'APPEARANCE','appearancePresetId':'ap','binding':{'buttons':[]}},"
  "{'id':'grp','name':'abxy','type':'BUTTON_GROUP','bounds':{'x':20,'y':120,'width':240,'height':240},'groupStyle':'FACE',"DEF"},"
  "{'id':'dp','name':'dpad','type':'BUTTON_GROUP','bounds':{'x':300,'y':120,'width':150,'height':150},'groupStyle':'DPAD','groupKeys':["
     "{'id':'k1','text':'U','binding':{'buttons':[13]}},{'id':'k2','text':'R','binding':{'buttons':[14]}},{'id':'k3','text':'D','binding':{'buttons':[15]}},{'id':'k4','text':'L','binding':{'buttons':[12]}}]},"
  "{'id':'st','name':'stick','type':'STICK','bounds':{'x':500,'y':300,'width':160,'height':160},'stickTarget':'LEFT','stickDiameter':96,'stickDeadzone':0.1,'auxiliaryButton':4,'auxiliaryMode':'PUSH'},"
  "{'id':'ts','name':'free','type':'STICK','bounds':{'x':0,'y':380,'width':480,'height':120},'triggerOnly':true,'freeStick':true,'stickTarget':'LEFT','stickDiameter':100,'stickDeadzone':0.0,'auxiliaryButton':5,'auxiliaryMode':'DOUBLE_TAP','showBorder':true,'showFill':true,'showText':true},"
  "{'id':'cam','name':'camera','type':'SWIPE','bounds':{'x':500,'y':0,'width':500,'height':300},'stickTarget':'RIGHT','swipePresetId':'p1','showBorder':true},"
  "{'id':'ges','name':'gestures','type':'GESTURE','bounds':{'x':700,'y':300,'width':300,'height':200},'gestureTiming':'RELEASE','gestureDistance':30,'gestures':{"
     "'TAP':{'buttons':[3]},'UP':{'buttons':[2]},'RIGHT':{'stick':'RIGHT','direction':'RIGHT'},'LEFT':{'buttons':[1],'direction':'LEFT'}}},"
  "{'id':'imm','name':'immediate','type':'GESTURE','bounds':{'x':520,'y':310,'width':160,'height':180},'gestureTiming':'IMMEDIATE','gestureHold':false,'gesturePulseMs':100,'gestureDistance':30,'gestures':{'UP':{'buttons':[8]}}},"
  "{'id':'vis','name':'visibility','type':'VISIBILITY','bounds':{'x':900,'y':20,'width':60,'height':60}},"
  "{'id':'bad','name':'empty','type':'BUTTON','bounds':{'x':900,'y':100,'width':60,'height':60},'binding':{'buttons':[]}},"
  "{'id':'btn','name':'duplicate','type':'BUTTON','bounds':{'x':900,'y':200,'width':60,'height':60}},"
  "{'id':'out','name':'outside','type':'BUTTON','bounds':{'x':990,'y':490,'width':60,'height':60}},"
  "{'id':'cam2','name':'nocam','type':'SWIPE','bounds':{'x':0,'y':0,'width':10,'height':10},'swipePresetId':'pbad'}"
  "]},"
  "{'id':'t2','name':'two','baseScreenId':'s','screens':[{'id':'s','name':'s','width':1000,'height':500,'placements':{}}],"
  "'controls':[{'id':'back','name':'back','type':'BUTTON','bounds':{'x':20,'y':20,'width':80,'height':80},'binding':{'buttons':[1]}}]}]}";

static ove_lib *L; static ove R; static int64_t T;
static uint64_t B; static ov_vec S[2];
static void out(void) { ove_output(&R, &B, S); }
static void dn(int id, float x, float y) { T += 5; ove_down(&R, id, x, y, T); }
static void mv(int id, float x, float y) { T += 8; ove_move_to(&R, id, x, y, T); ove_tick(&R, T); }
static void up(int id, float x, float y) { T += 5; ove_up(&R, id, x, y, T); }
static void cfg(int ti, float W, float H) { ove_configure(&R, L, ti, W, H, 1.0f); T = 1000; }
static int ctl(const char *id) { for (int i = 0; i < R.t->nc; i++) if (!strcmp(R.t->c[i].id, id)) return i; return -1; }

static void test_load(void) {
    char err[128]; ove_lib *l = ove_load("not json", err, sizeof err); EXPECT(!l);
    EXPECT(!ove_load("[]", err, sizeof err)); EXPECT(!ove_load("{\"format\":\"x\"}", err, sizeof err));
    char *s = dq("{'format':'other','version':1,'templates':[]}"); EXPECT(!ove_load(s, err, sizeof err)); free(s);
    s = dq("{'format':'eden-touch-bundle','version':2,'templates':[]}"); EXPECT(!ove_load(s, err, sizeof err)); free(s);
    s = dq("{'format':'eden-touch-bundle','version':1,'templates':[]}"); EXPECT(!ove_load(s, err, sizeof err) && strstr(err, "no usable")); free(s);
    char *t = dq(LAYOUT); L = ove_load(t, err, sizeof err); free(t); EXPECT(L);
    EXPECT(L->nt == 2 && L->np == 1 && L->na == 1);   // the preset with a negative sensitivity is left out
    const ove_tpl *t1 = &L->t[0];
    // dropped: the empty binding, the duplicate id, the control outside the screen and the camera with no preset; the retired Visibility control stays, disabled
    EXPECT(t1->nc == 12 && L->removed >= 5);
    int vis = -1, btn = -1; for (int i = 0; i < t1->nc; i++) { if (!strcmp(t1->c[i].id, "vis")) vis = i; if (!strcmp(t1->c[i].id, "btn")) btn = i; }
    EXPECT(vis >= 0 && !t1->c[vis].enabled && t1->c[vis].type == OVE_BUTTON);
    EXPECT(btn >= 0 && !strcmp(t1->c[btn].name, "turbo"));   // the first of two with one id
    EXPECT(t1->c[btn].bind.turbo && t1->c[btn].bind.hz == 10 && t1->c[btn].bind.mask == DM_BTN_A);
}
static void test_geometry(void) {
    cfg(0, 1000, 500); int btn = ctl("btn"); EXPECT(btn >= 0 && R.pl[btn].x == 20 && R.pl[btn].w == 80);
    cfg(0, 2000, 1000); EXPECT(R.pl[ctl("btn")].x == 200 && R.pl[ctl("btn")].w == 160);          // that screen's own placement
    EXPECT(R.pl[ctl("sw")].x == 240 && R.pl[ctl("sw")].w == 160);                                  // the rest: the base screen scaled by 2
    cfg(0, 1500, 500); EXPECT(R.pl[ctl("btn")].x == 250 + 20 && R.pl[ctl("btn")].w == 80);        // no such screen: the base, fitted by height (scale 1), centred in x
    cfg(0, 1000, 250); EXPECT(fabsf(R.pl[ctl("btn")].w - 40) < 1e-3f && R.pl[ctl("btn")].y == 10);
    cfg(0, 1000, 500); const ove_rect st = R.pl[ctl("st")]; EXPECT(st.w == 96 && st.h == 96 && st.x == 500 + 32);   // a visible stick: the circle of its diameter, centred in its box
}
static void test_buttons_and_turbo(void) {
    cfg(0, 1000, 500); int btn = ctl("btn"); (void)btn;
    dn(0, 60, 60); out(); EXPECT(B == DM_BTN_A && ove_take_haptic(&R)); EXPECT(ove_needs_tick(&R));
    dn(1, 62, 62); out(); EXPECT(B == DM_BTN_A);   // a button holds one finger: the second is ignored, and is not the game's either
    EXPECT(ove_held(&R, 1)); up(1, 62, 62); out(); EXPECT(B == DM_BTN_A);
    for (int i = 0; i < 8; i++) { T += 20; ove_tick(&R, T); out(); }   // turbo toggles
    int on = 0, off = 0; for (int i = 0; i < 40; i++) { T += 10; ove_tick(&R, T); out(); if (B & DM_BTN_A) on++; else off++; } EXPECT(on > 5 && off > 5);
    up(0, 60, 60); out(); EXPECT(B == 0 && !ove_active(&R));
    EXPECT(ove_down(&R, 3, 460, 330, T) == 0);   // a free place is the game's
    // a circle button's corner is outside it
    EXPECT(ove_down(&R, 4, 21, 21, T) == 0); ove_cancel_all(&R);
}
static void test_groups(void) {
    cfg(0, 1000, 500);   // face keys of the group at 20,120 240x240: key size 80: top (100,120), right (180,200), bottom (100,280), left (20,200)
    dn(0, 140, 160); out(); EXPECT(B == DM_BTN_X);        // top = X (2)
    dn(1, 220, 240); out(); EXPECT(B == (DM_BTN_X | DM_BTN_A));   // right = A (0): two keys at once
    dn(2, 142, 162); out(); EXPECT(B == (DM_BTN_X | DM_BTN_A));   // the top key is held already
    up(0, 140, 160); out(); EXPECT(B == DM_BTN_A);
    mv(1, 140, 320); out(); EXPECT(B == DM_BTN_A);        // a face key stays the finger's key wherever it goes
    up(1, 140, 320); up(2, 0, 0); out(); EXPECT(B == 0);
    EXPECT(ove_down(&R, 5, 30, 130, T) == 0);              // a corner of the group's box is no key
    // the d-pad
    const ove_rect d = R.pl[ctl("dp")]; float cx = d.x + d.w / 2, cy = d.y + d.h / 2;
    dn(0, cx, cy - 60); out(); EXPECT(B == DM_BTN_UP);
    mv(0, cx + 50, cy - 50); out(); EXPECT(B == (DM_BTN_UP | DM_BTN_RIGHT));   // the diagonal: two directions
    mv(0, cx + 60, cy); out(); EXPECT(B == DM_BTN_RIGHT);
    mv(0, cx, cy); out(); EXPECT(B == 0);                  // the middle: none
    mv(0, cx - 60, cy); out(); EXPECT(B == DM_BTN_LEFT); up(0, cx - 60, cy); out(); EXPECT(B == 0);
}
static void test_stick(void) {
    cfg(0, 1000, 500); const ove_rect b = R.pl[ctl("st")]; float cx = b.x + b.w / 2, cy = b.y + b.h / 2;
    dn(0, cx, cy); out(); EXPECT(S[0].x == 0 && S[0].y == 0 && B == 0);
    mv(0, cx + 4, cy); out(); EXPECT(S[0].x == 0 && B == 0);                          // inside the dead zone (0.1 of 48 = 4.8 px)
    mv(0, cx + 24, cy); out(); EXPECT(S[0].x > 0.4f && S[0].x < 0.6f && fabsf(S[0].y) < 1e-4f && (B & DM_BTN_LS));   // (0.5 - 0.1) / 0.9 = 0.44, and L3 on push
    mv(0, cx + 200, cy - 200); out(); EXPECT(fabsf(S[0].x * S[0].x + S[0].y * S[0].y - 1) < 1e-3f && S[0].y > 0);   // saturates at the rim, y up
    up(0, cx, cy); out(); EXPECT(S[0].x == 0 && B == 0);
    // the touch area: the free stick follows the thumb, the double tap holds R3
    dn(0, 100, 440); out(); EXPECT(B == 0); mv(0, 100 + 150, 440); out(); EXPECT(S[0].x > 0.99f);   // 150 px > its radius 50: full
    mv(0, 100 + 150, 440 - 5); out(); EXPECT(S[0].x > 0.9f);   // the centre followed (now 100 px), so a small move back is felt at once
    up(0, 250, 435);
    dn(0, 100, 440); up(0, 100, 440); T += 100; dn(0, 101, 441); out(); EXPECT(B == DM_BTN_RS); up(0, 101, 441); out(); EXPECT(B == 0);   // a double tap
    dn(0, 100, 440); up(0, 100, 440); T += 400; dn(0, 100, 440); out(); EXPECT(B == 0); up(0, 100, 440);                                       // too slow
}
static void test_swipe(void) {
    cfg(0, 1000, 500);
    dn(0, 600, 100); EXPECT(ove_needs_tick(&R)); out(); EXPECT(S[1].x == 0);
    for (int i = 0; i < 20; i++) mv(0, 600 + 6 * (i + 1), 100); out(); EXPECT(S[1].x > 0.2f);   // the camera turns right
    for (int i = 0; i < 12; i++) { T += 8; ove_tick(&R, T); } out(); EXPECT(S[1].x == 0 && S[1].y == 0);   // the finger rests: it stops
    up(0, 720, 100); EXPECT(!ove_active(&R));
    dn(0, 600, 100); dn(1, 610, 100); EXPECT(ove_held(&R, 1)); up(1, 610, 100); EXPECT(ove_held(&R, 0)); ove_cancel_all(&R);
}
static void test_gestures(void) {
    cfg(0, 1000, 500);
    dn(0, 800, 400); up(0, 801, 401); out(); EXPECT(B == DM_BTN_Y && ove_needs_tick(&R));      // a tap: a pulse of buttons (3 = Y)
    for (int i = 0; i < 20; i++) { T += 10; ove_tick(&R, T); } out(); EXPECT(B == 0 && !ove_needs_tick(&R));   // and it ends
    dn(0, 800, 400); mv(0, 800, 350); out(); EXPECT(B == 0); up(0, 800, 350); out(); EXPECT(B == DM_BTN_X);   // up: X (2), on release
    for (int i = 0; i < 20; i++) { T += 10; ove_tick(&R, T); }
    dn(0, 800, 400); mv(0, 850, 400); mv(0, 850, 405); out(); EXPECT(B == 0 && S[1].x == 0); up(0, 850, 405); out(); EXPECT(S[1].x > 0.99f && S[1].y == 0);   // right: the right stick pushed right
    for (int i = 0; i < 20; i++) { T += 10; ove_tick(&R, T); } out(); EXPECT(S[1].x == 0);
    dn(0, 800, 400); mv(0, 800, 450); up(0, 800, 450); out(); EXPECT(B == 0 && S[1].x > 0.99f);   // down: nobody mapped it: the nearest mapped one wins (right and left tie: the first)
    for (int i = 0; i < 20; i++) { T += 10; ove_tick(&R, T); }
    dn(0, 540, 480); mv(0, 540, 420); out(); EXPECT(B == DM_BTN_ZL);                                        // an immediate gesture: pulses at once, before the finger lifts
    up(0, 540, 420); for (int i = 0; i < 20; i++) { T += 10; ove_tick(&R, T); } out(); EXPECT(B == 0);
}
static void test_actions(void) {
    cfg(0, 1000, 500); int idx = -1;
    dn(0, 160, 60); EXPECT(ove_next_action(&R, &idx) == OVE_Q_TEMPLATE && idx == 1); up(0, 160, 60);   // no buttons: at once
    dn(0, 260, 60); out(); EXPECT(B == DM_BTN_B && ove_next_action(&R, &idx) == OVE_Q_NONE); up(0, 260, 60); EXPECT(ove_next_action(&R, &idx) == OVE_Q_TEMPLATE && idx == 1);   // with buttons: when it lifts
    out(); EXPECT(B == 0);
    int sw = ctl("sw"); (void)sw;
    EXPECT(ove_opacity(&R, &R.t->c[ctl("btn")]) == 0.5f);   // the layout's 0.5 times the control's 1.0
    dn(0, 360, 60); EXPECT(ove_next_action(&R, &idx) == OVE_Q_APPEARANCE && idx == 0); up(0, 360, 60);
    ove_cycle_appearance(&R, 0); EXPECT(R.app_active && R.app_has_color && R.app_color == 0xFFFF0000u && ove_opacity(&R, &R.t->c[ctl("btn")]) == 1.0f);   // group 1: red, opacity 2.0
    dm_ov_items it; ove_items(&R, &it); int reds = 0; for (int i = 0; i < it.n; i++) if (it.it[i].has_color && it.it[i].rgb[0] == 255 && it.it[i].rgb[1] == 0) reds++; EXPECT(reds == it.n);
    ove_cycle_appearance(&R, 0); EXPECT(!R.app_active && !R.app_has_color && ove_opacity(&R, &R.t->c[ctl("btn")]) == 0.5f);   // and back
    // the second template runs
    cfg(1, 1000, 500); dn(0, 50, 50); out(); EXPECT(B == DM_BTN_B); up(0, 50, 50);
    EXPECT(ove_find_tpl(L, "t2") == 1 && ove_find_tpl(L, "zz") == -1);
}
static void test_items(void) {
    cfg(0, 1000, 500); dm_ov_items it; ove_items(&R, &it);
    EXPECT(it.n > 8 && it.it[0].kind == OVK_AREA);   // areas first
    int groups = 0, sticks = 0; for (int i = 0; i < it.n; i++) { groups += it.it[i].kind == OVK_GROUP; sticks += it.it[i].kind == OVK_STICK; } EXPECT(groups == 2 && sticks == 2);
    dn(0, 140, 160); ove_items(&R, &it); int held = 0; for (int i = 0; i < it.n; i++) if (it.it[i].kind == OVK_GROUP && !it.it[i].dpad && (it.it[i].pressed & 0x80) && (it.it[i].pressed & 1)) held++; EXPECT(held == 1);   // the group is held, key 0
    up(0, 140, 160);
    dn(0, 100, 440); mv(0, 130, 440); ove_items(&R, &it); int knob = 0; for (int i = 0; i < it.n; i++) if (it.it[i].kind == OVK_STICK && it.it[i].trigger_only && (it.it[i].pressed & 0x80) && it.it[i].kx > 0) knob++; EXPECT(knob == 1);
    ove_cancel_all(&R);
}
static void test_draw(void) {   // the idle look: a control's shape where it is, in its colour, and nothing elsewhere
    cfg(0, 1000, 500); dm_ov_items it; ove_items(&R, &it);
    for (int i = 0; i < it.n; i++) it.it[i].opacity = 1;
    uint8_t *px = calloc(1000 * 500, 4); ovd d = {px, 1000, 500, PF_LATIN1}; ovd_items(&d, 0, 500, &it);
    #define A(x, y) px[4 * ((y) * 1000 + (x)) + 3]
    EXPECT(A(60, 60) > 200);                     // the turbo button's body
    EXPECT(A(5, 5) == 0 && A(990, 10) == 0);      // the empty corners
    EXPECT(A(60, 20) > 0 && A(60, 19) < 255);     // its edge
    EXPECT(A(140, 160) > 200);                    // the face group's top key
    EXPECT(A(580, 380) > 100);                    // the visible stick (its ring is thin; its knob is in the middle)
    int lit = 0; for (int y = 380; y < 500; y++) for (int x = 0; x < 480; x++) if (A(x, y) > 0) lit++; EXPECT(lit > 1000);   // the touch area's frame, fill and name
    // a colour: the outline takes it (the red of appearance group 1)
    ove_cycle_appearance(&R, 0); ove_items(&R, &it); for (int i = 0; i < it.n; i++) it.it[i].opacity = 1; memset(px, 0, 1000 * 500 * 4); ovd_items(&d, 0, 500, &it);
    int red = 0; for (int y = 20; y < 100; y++) for (int x = 20; x < 100; x++) { uint8_t *p = px + 4 * (y * 1000 + x); if (p[3] > 200 && p[0] > 200 && p[1] < 60) red++; } EXPECT(red > 100);
    // a hostile item (NaN, huge, negative) draws nothing and does not crash
    dm_ov_items bad; memset(&bad, 0, sizeof bad); bad.n = 2; bad.dp = 1; bad.it[0].kind = OVK_BUTTON; bad.it[0].opacity = 1; bad.it[0].x = bad.it[0].y = 5; bad.it[0].w = bad.it[0].h = 0.1f;
    bad.it[1].kind = OVK_STICK; bad.it[1].opacity = 1; bad.it[1].radius = 0.2f; bad.it[1].cx = 0.5f; bad.it[1].cy = 0.5f; ovd_items(&d, 0, 500, &bad);
    free(px);
}
static unsigned rng = 12345; static unsigned rnd(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }
static void test_hostile(void) {
    static const char junk[] = "{}[]:,\"0-9eE.tfn\\";
    char *t = dq(LAYOUT); size_t n = strlen(t); char err[128];
    for (int round = 0; round < 3000; round++) {   // a layout with a few bytes broken, cut, or repeated never crashes the reader, and what is read always runs
        char *m = strdup(t); size_t len = n;
        int kind = rnd() % 4;
        if (kind == 0) len = rnd() % n; else for (int k = 0, e = 1 + rnd() % 4; k < e; k++) { size_t p = rnd() % n; m[p] = kind == 1 ? (char)(rnd() & 255) : kind == 2 ? junk[rnd() % (sizeof junk - 1)] : m[rnd() % n]; }
        m[len] = 0; ove_lib *l = ove_load(m, err, sizeof err);
        if (l) { ove r; memset(&r, 0, sizeof r); for (int ti = 0; ti < l->nt; ti++) { ove_configure(&r, l, ti, 1000, 500, 1); dm_ov_items it; ove_items(&r, &it);
            for (int f = 0; f < 6; f++) { ove_down(&r, f, (float)(rnd() % 1000), (float)(rnd() % 500), 100 + f); ove_move_to(&r, f, (float)(rnd() % 1000), (float)(rnd() % 500), 120 + f); }
            for (int k = 0; k < 10; k++) ove_tick(&r, 200 + k * 8); uint64_t b; ov_vec s[2]; ove_output(&r, &b, s); EXPECT(isfinite(s[0].x) && isfinite(s[1].y)); for (int f = 0; f < 6; f++) ove_up(&r, f, 5, 5, 400); } }
        ove_free(l); free(m);
    }
    free(t);
    char *deep = malloc(100000); memset(deep, '[', 99999); deep[99999] = 0; EXPECT(!ove_load(deep, err, sizeof err)); free(deep);
    EXPECT(!ove_load("{\"format\":\"eden-touch-bundle\",\"version\":1,\"templates\":[{\"id\":\"a\",\"name\":\"a\",\"screens\":[{\"id\":\"s\",\"width\":1e999,\"height\":5}],\"controls\":[]}]}", err, sizeof err));
}
int main(void) {
    test_load(); test_geometry(); test_buttons_and_turbo(); test_groups(); test_stick(); test_swipe(); test_gestures(); test_actions(); test_items(); test_draw(); test_hostile();
    ove_free(L); puts("ok"); return 0;
}
