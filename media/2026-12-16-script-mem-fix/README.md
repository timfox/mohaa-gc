# Script VM memory counter fix: Dolphin check (2026-12-16)

Build: mohaa-gc `claude/fix-script-mem-counter` (a85f1e0, on main f1213ed), xash3d-gc master ce86616f7,
hlsdk-portable 0e324da. Dolphin 2603a, headless, 200 s per map. Discs use the instrumented test scripts
(println markers; m6l3d forces german_geek_freaks after 12 s).

Before the fix (same scripts, main DOL): m2l3 stopped after "signal spawn" with
"script: out of memory starting a thread" and "script memory 2075422 KB in use, peak 119 KB", then
watchdog stalls; m6l3d stopped at "maps/m6l3d.scr:282: out of memory".

After the fix:

| map | out of memory | watchdog stalls | got to |
|-----|---------------|-----------------|--------|
| m2l3 | 0 | 0 | past signal spawn and chainspawner, dialogue to m2l3:386 |
| m6l3d | 0 | 0 | past pipeleaks (line 282), german_geek_freaks scene to m6l3d:345 |

Remaining script errors are unrelated: m2l3 global/alarmlight.scr NIL fields (seen before), m6l3d one
global/moveto.scr argument error. The m2l3 view is dark at the spawn spot; the log shows the scene running.

Files: fix-<map>.mp4 (frame dump with game audio), stills at 30/100/190 s, fix-<map>-log.txt (script lines).
