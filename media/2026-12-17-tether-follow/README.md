# PR 163: `tether $ent` follows the entity (Dolphin, m3l2)

- mohaa-gc `claude/tether-follow` 829fb84 (merged with main)
- xash3d-gc master baa448503, hlsdk-portable 0e324da
- Dolphin 2603a, headless, m3l2 test disc

## Why a probe script

Retail m3l2 does not tether anyone on this build: `global/friendly.scr` says the friendlies
have no `#fnum`, so `level.ramsey` is NIL and the map's own `$ramsey tether $player`
hits NIL (`m3l2.scr:234: command 'tether' applied to NIL`). That is a separate,
older bug.

So the test disc adds a thread to m3l2 (`m3l2-probe.diff`):

- 8 s after spawn, `$friendly[1]` gets `leash 128` and `tether $tetherpost`.
- `$tetherpost` is a script_origin that starts at the soldier.
- The post then moves along path nodes: leg 1 to (-3309 2304), leg 2 to (-3064 2304), leg 3 to (-3608 2304).
- Every second the soldier and post positions go to the log, and the camera turns to the soldier.

## Result (run 4, `tether-follow-m3l2-verify.txt`)

| leg | post moved to | soldier settles at | distance to post |
|---|---|---|---|
| 1 | -3309 2304 | -3377 2332 | ~74 |
| 2 | -3064 2304 | -3137 2310 | ~73 |
| 3 | -3608 2304 | -3531 2304 | ~77 |

On every leg the soldier walks or runs back inside its leash of the moved post and stops
there. In run 3 (`tether-follow-m3l2-run3-verify.txt`) it followed on legs 1 and 2. Leg 3
started in a firefight, and the soldier took a cover move the other way: a cover, grenade or
script move runs before the tether walk-back. In run 4 the same cover move came at the end,
after the soldier had already reached leg 3's post.

## Seen, not from this PR

- Over the run, the soldier's logged origin z keeps falling (-150 down to -1200). That looks
  like the existing grunt z/ground handling, not the tether code (which only sets x/y).
- The camera turn is pitched for the shots. The dump mp4 stops at about 70 s (legs 1 and part
  of 2); the stills at 85, 125 and 180 s are from the 5-second shot timer.
