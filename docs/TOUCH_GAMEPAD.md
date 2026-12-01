# Touch mode: zones, camera swipe, gestures

The on-screen gamepad has two modes. **Classic** is the drawn circles and buttons and nothing else. **Zones** (pause menu, Gamepad tab, *Touch mode*; `settings.txt` `touch_mode=1`) adds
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
the camera jump.

## Not in this version

A zone editor (touch.tsv is written by hand), importing and exporting profiles, a live test overlay for tuning the camera. Nothing in the format blocks them.
