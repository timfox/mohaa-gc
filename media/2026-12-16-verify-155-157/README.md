# Dolphin verification of mohaa-gc #155, #156, #157 and PR 160 — 2026-12-16

Built from scratch in clean worktrees under `/mnt/datasets/mohaa-verify/` (Codex's ~/Desktop/mohaa-gc checkout untouched):

- mohaa-gc main `aec6e698bc` (#155 a3192a1, #156 113b440, #157 861ec32, #159 on top)
- mohaa-gc PR 160 `claude/project-thread-fi16ta` `2f6928ea89`
- xash3d-gc master `d6106a3d4c` (bisect runs: older engine `240e5f3880`, the Dec 14 soldiers-alert engine)
- hlsdk-portable `0e324dac6e` (sources.lock pin); bisect DOL: mohaa-gc `b420d51` (#154, before #155–157)
- SD data: fresh `tools/mohaa_sd.py` stage (all stages) of m1l2a, m2l3, m6l3d, m3l2 + EA logo, 2015 logo and intro movies
- Dolphin 2603a (flatpak), private Xvfb, private null audio sink; videos are Dolphin's own frame dump + DSP audio dump

Host tests: `pytest tests/` 167 passed, 1 skipped; `pytest dod-gc/tests/test_dod_game.py -k mohaa` 1 passed (9/9 for the whole file, including dod_grunts_test.c on PR 160). Full `dod-gc/tests`: 150 passed, 4 failed (test_networking, missing `lean/delta.lst` in a temp tree; same on main and PR 160).

| Folder | Run | Result |
|---|---|---|
| pr155 | t155-menu-full | EA logo 46/46 frames (3.07 s) → 2015 logo 61/61 (4.08 s) → intro 2503/2503 (166.87 s) → menu. Picture and sound (2015 logo is silent in retail too). About 0.4–0.8 s extra black between movies on top of the movies' own black lead-in/out. |
| pr155 | t155-skipA | A during each movie skips to the next; A in the intro opens the menu. |
| pr156 | t156-m2l3-main / t156-m2l3-pre / oldeng-m2l3 / t155-noskip | m2l3 hangs after `signal spawn`: "script: out of memory starting a thread", in-use counter reads ~2 GB, then watchdog stalls; loading bar stays up. Same on the #154 DOL and on engine 240e5f3: pre-existing, not #155–157. |
| pr156 | t156-m6l3d / pre-m6l3d | m6l3d hangs: "script error: maps/m6l3d.scr:282: out of memory" (pipeleaks loop), then watchdog stalls. Same on the #154 DOL. |
| pr156 | t156-m1l2a | On engine master m1l2a.scr fails to compile ("no gap of 32 KiB ... using the heap", "script compile error: maps/m1l2a.scr:0: out of memory"), so no level script runs. |
| pr156 | oldeng-m1l2a | Engine 240e5f3, same main DOL: m1l2a runs; the Oss door scene (forced by a test-disc thread) logs turnto → turndone → say → saydone → turnto NULL without stalling. The friendly seems to have died just before (bodysplat), so this shows no stall, not the line being spoken. |
| pr157 | t157-m1l2a / t157-m3l2 / pre-m1l2a | No unbound-command errors for immune, removeimmune, turnspeed or noticescale. m3l2's one noticescale error is "cannot set field 'noticescale' on NIL" (entity missing, with the lines around it). m1l2a's script compile OOM above applies here too. |
| pr160 | pr160-m3l2 / pr160-m1l2a | PR 160 DOL builds (dod_grunt.cpp compiles). 13 soldiers on m3l2 and 10+ on m1l2a log "goes to look where the shot came from" 3 s after "hears a shot". Walking is not visible in the frames (camera does not face them). |

Test-disc only changes (not in the repo): `println "VERIFY ..."` markers and a forced `thread ossdoor` / `thread german_geek_freaks` in copies of m1l2a.scr / m6l3d.scr; `maps/<map>.goto` probe aids.
