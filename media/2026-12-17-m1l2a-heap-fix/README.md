# m1l2a level script back on xash3d-gc (2026-12-17)

Engine branch `claude/fix-m1l2a-script-heap` (a35b02d13 + 43ff52288 on master ce86616f7), mohaa-gc a85f1e0
(script VM fix), hlsdk 0e324da. Dolphin 2603a, headless, instrumented m1l2a.scr (forces the ossdoor scene).

Bisect 240e5f3..d6106a3d4 (first-parent merges): a018474e5 good, ba9ee34f4 bad. ba9ee34f4 (Pearl Harbor
air raid) added a 4096-triangle vertex array in BSS: 120 KiB in every map's image. m1l2a's 78 KiB script
compiles on the heap (no 32 KiB map-arena gap), and failed on every retry from then on.

- a35b02d13: horizon vertices from the heap, only on the map that has the pack.
- 43ff52288: with the script running again the heap is tighter; a libc fallback palette was freed with
  Mem_Free and stopped the game ("Mem_FreeBlockBig: trashed header sentinel", before-palette-fix-fatal-log.txt).

Result (m1l2a-heap-fix.mp4, stills, log): "maps/m1l2a.scr compiled after the map loaded (try 1)", the
ossdoor scene runs (m1l2a:721-725), 0 watchdog stalls, 0 fatals. global/friendly.scr still fails to
compile (out of memory, line 574): open.
