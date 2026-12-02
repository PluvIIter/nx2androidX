# Touch mode: zones, camera swipe, gestures

The on-screen gamepad has two modes. **Classic** is the drawn circles and buttons and nothing else. **Custom** (pause menu, Gamepad tab, *Touch mode*; `settings.txt` `touch_mode=1`) adds
touch zones on top of it: areas of the screen that are not a drawn control but still do something. A finger that goes down on a drawn control belongs to that control; a finger that goes
down in a zone belongs to the zone until it lifts, and never reaches the game's touch screen; every other finger is the game's, as before.

The runtime is `nxnative/dm/android/ov_touch.h` (zones and the file), `ov_swipe.h` (the camera) and `ov_input.h` (how everything merges). They have no Android in them and are tested on
the host: `python3 -m unittest tests.test_overlay_touch tests.test_overlay_visibility`. `front_android.c` is the glue ("Touch mode" section).

## Zone kinds

| Kind | What it does |
|---|---|
| `stick` | a stick that starts where the thumb lands; `free=1` makes its centre follow a thumb that goes past the rim; `dbl=<buttons>` holds those buttons while a second touch, soon after a short tap, is down (a double tap) |
| `swipe` | the finger's *movement* turns a stick (the camera of phone games), see below |
| `gesture` | a tap and up to eight directions, each mapped to buttons, a stick direction or a pad action |
| `button` | buttons held while the finger is down; `turbo=<Hz>` auto-repeats them |

A zone that is later in the file wins where zones overlap, so a button zone placed after a camera zone sits on top of it. A zone has one finger: a second finger on it is the game's.
`show=1` draws a `button` or `gesture` zone (with `label=`, up to six printable ASCII characters), so a zone can be a control of the player's own, in any place and size.

## touch.tsv

The file is `touch.tsv` in the game's data pack folder (beside `settings.txt`). Rows are separated by spaces or tabs, `#` starts a comment, at most 64 KB. Without the file the built-in
`mobile` profile is used: the left half a floating stick whose double tap holds L3, the right half a camera swipe.

```
swipe camera sens=1.0 dead=0.15 exp=1.0 max=2.0 smooth=0 turn=24 stop=40   # a hand-feel preset, by name
profile mobile                                                              # rows below belong to this profile (rows before any `profile` go to "default")
opacity 60                                                                  # 20..80, taken when the profile is chosen
zone move  stick   x=0   y=0 w=0.5 h=1 stick=l free=1 dbl=ls
zone look  swipe   x=0.5 y=0 w=0.5 h=1 stick=r preset=camera
zone skill gesture x=0.8 y=0.1 w=0.15 h=0.3 tap=a up=x right=b+y down=lstick.down left=@opacity_next timing=release dist=32 pulse=100 show=1 label=SK
zone run   button  x=0.4 y=0.7 w=0.08 h=0.2 btn=zl+a show=1 label=RUN
remap a btn=b+x turbo=10        # a drawn button sends other buttons (a combination), optionally auto-repeating
hide minus                      # a drawn control hidden in this profile
move  zr x=0.9 y=0.3 scale=1.2  # a drawn control placed (fractions of the window) and/or scaled (0.5..2); the player's own layout wins
profile quiet
zone ...
```

* `x y w h` are fractions of the gamepad's window (the band under the picture, on a folded phone). Buttons are `a b x y ls rs l r zl zr plus minus dleft dup dright ddown` (`l3`/`r3` too),
  joined by `+`.
* A gesture binding is buttons, `lstick.<dir>` / `rstick.<dir>` (a stick pushed in a direction while the gesture lasts), or `@opacity_next`, `@opacity_prev`, `@profile_next`,
  `@profile_prev`, joined by `+`. Directions: `up up_right right down_right down down_left left up_left`, and `tap`.
* `timing=release` (default) fires when the finger lifts, `immediate` when it has moved `dist` dp. With `immediate`, `hold=1` (default) keeps the output while the finger stays and
  `hold=0` sends a pulse of `pulse` ms. A swipe toward a direction nobody mapped resolves to the nearest one that is mapped. A short, small press is a tap (`tap_ms`, `slop` dp).
* **Quick opacity and layout switching** are gesture actions: a `show=1` gesture zone with `tap=@opacity_next` is a button on the screen that steps the opacity through 80 / 60 / 40 / 20
  percent, and `tap=@profile_next` steps through the profiles of the file (each profile is a whole layout: zones, hidden controls, moved controls). The choice is kept in `settings.txt`.
* A row that is not understood is **skipped and counted**; one bad row never costs the others. The first reason, with its line number, is logged (`[touch] touch.tsv: ...`).

## Camera swipe

`swipe` presets are ported from the touch workspace of the Eden Android fork. The finger's movement sets a target velocity; the ticks (8 ms) smooth it in real time, so the result does
not depend on the touch sampling rate. A finger that stops sends the stick back to the middle after `stop` ms (the camera stick is open loop: nothing else would end the turn). It is an
approximation of a view angle, not a 1:1 one: tune `sens`, `dead` (the game's own dead zone, jumped over), `exp` or `curve=0:0,0.5:0.7,1:1` (stick:speed), `max` (short edges per second
for a full stick), `smooth` and `turn` (ms) per game. `scale=dp` measures the movement in dp instead of the window's short edge; `invert_x`, `invert_y`, `swap` flip the axes.

## How inputs merge (ov_input.h)

Every finger, held remapped button and timed pulse is a *source* holding buttons and/or a stick vector. The game sees the union of the sources' buttons and, per stick, the vector of the
newest source that claimed it. So two fingers on one stick do not fight, a finger lifting never releases a button another source holds, and a turbo or a pulse has a place to live.
Turbo is never faster than the ticks that drive it. The menu, the text entry and the layout editor end every zone finger; an app that was away for more than 256 ms does not make
the camera jump. Whenever the zones let go for a reason other than the finger lifting (the menu opens, the app goes to the background, the window loses the input focus), the fingers that
were down stay ignored, neither a zone's nor the game's touch, until a new first finger comes down; that finger and the ones after it are heard as usual.

## Layouts of the Eden touch app (touch_layout.json)

A layout made with the touch editor of the Eden Android fork ([eden-android-touch](https://github.com/PluvIIter/eden-android-touch)) runs as it is. Export a template there
(the file is an `eden-touch-bundle`, `{"format": "eden-touch-bundle", "version": 1, ...}`), copy it into the game's data pack folder as `touch_layout.json`, and turn on *Touch mode*:
the layout is what the screen shows and does, and `touch.tsv` is not read for the zones. Without Touch mode, or without the file, nothing changes.

What carries over (`nxnative/dm/android/ov_eden.h`, a rewrite in C of the fork's model, sanitizer, geometry and runtime):

| Element | What it does here |
|---|---|
| Button | any combination of buttons; `turbo` at 1..60 Hz; a button that **switches template** (at once, or when it lifts if it also holds buttons) or **cycles an appearance preset** |
| Button group, face style | four keys (X A B Y by default, any text and mapping each), one finger per key, a second finger on a held key is ignored |
| Button group, d-pad style | up / right / down / left, the diagonals press two, the middle none; the finger may slide |
| Stick | a visible circle of `stickDiameter` dp, or an invisible touch area (`triggerOnly`); `freeStick`, dead zone, `maximumDeflection`; an auxiliary button on push or on a double tap |
| Swipe | the camera: a swipe preset (sensitivity, invert, swap, dp or short-edge scale, dead zone, exponent or curve, top speed, smoothing, turn smoothing, stop timeout) |
| Gesture | a tap and eight directions, each buttons and/or a stick direction; on release or immediately, held or as a pulse; distance, pulse time, tap time and slop |
| Look | per control colour and opacity, the template's own opacity, appearance presets (colour and opacity groups a button cycles), area borders with fill and name |
| Screens | a layout is placed for the screen it was saved on; any other window gets the base screen scaled to fit and centred, as the fork does |
| Touch screen | a finger on no control is the game's, as in the fork |

*Touch mode* in the pause menu is on or off for the whole thing: with a layout, the classic gamepad is hidden (the menu button stays) and the layout is drawn instead. The template in use is
kept in `settings.txt` (`touch_layout=<id>`); the opacity slider of the menu dims the layout as a whole (from 60% up it is drawn as made, below that it fades).

What is checked, as the fork's own import does: a control the fork would refuse (an empty or unknown button, a bad range, a duplicate id, a place outside a saved screen, a camera without its
preset) is left out with its reason, the first of which is logged (`[touch] touch_layout.json: ...`); a file that is not a bundle of version 1 is refused whole, and the game goes on with the classic
gamepad. Files over 2 MB are not read.

Where it differs from the fork, on purpose:

* a cosmetic flag that the fork refuses (a border on a control that has no area, `hideSelf`) is ignored, not a reason to drop the control; a circular button that is not square is the circle of its smaller side;
* a visible stick is the circle of its diameter, centred in its box;
* the Visibility control, which the fork retired, is disabled, as the fork's own sanitizer does;
* a button that switches to a template that is not in the file stays on the screen and does nothing (an export carries one template);
* Home and Capture are accepted and send nothing (the pad has no bit for them);
* `gameTemplates` (a template per title id) is not read: the file in a game's folder is that game's, `defaultTemplateId` (or the first template) is the one that starts;
* a double tap on a stick gives the same haptic tick as any other press (the fork gives it a stronger one);
* the layout is placed in the whole window: the display cutout and the system bars are not subtracted, so a control placed under one stays there;
* touch times are taken when the app handles the event, not from the event's own time stamp;
* a held control lights up white where the fork recolours it; nothing is drawn for the fork's editor or its test overlay.

## Not in this version

An editor (touch.tsv is written by hand, an Eden layout is made in the Eden touch app), importing and exporting from the pause menu (the files are copied in by hand), a live test overlay for tuning the camera, locking a control. Nothing in the formats blocks them.
