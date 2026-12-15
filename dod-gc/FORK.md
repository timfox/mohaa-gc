# DoD-GC fork for MOHAA

This folder is a full copy of the timfox/dod-gc game tree, forked at dod-gc `1a31fd6`
(main `cd8a4fb` plus the grunt spawn build fix from dod-gc #195). From here on, MOHAA work,
including changes to DoD code that MOHAA needs, lands in this folder and not in dod-gc (Tim's
call, 2026-11-21). Left out of the copy: `promo/`, `.github/` and the built `.iso`/`.dol`.

- The script VM in `src/mohaa/` is a copy of `../script/`. Refresh it with
  `scripts/sync-mohaa-vm.sh ..` after a VM change.
- Builds and tests work the same way as in dod-gc: run `scripts/integrate-dod-gameplay.py` against
  hlsdk-portable and `python3 -m pytest tests` from this folder.
- To take a dod-gc fix, copy the changed files over and note the dod-gc commit here.

MOHAA changes since the fork:
- `src/dod_mohaa_paths.h`: path nodes from `maps/<map>.nodes`, used by `dod_mohaa.c`. A
  `runto`/`walkto` order walks node to node, and the grunts only ever get straight-line orders.
- `dod_mohaa_ents.cpp`:
  - `mohaa_actor` map soldiers.
  - A waiting list for soldiers that find the 48-slot pool full. They spawn near players as slots
    free up, and a corpse gives its slot back after 20 s.
  - Music sent to every player.
  - The walk test, `getcvar` and screen fades.
- `dod_mohaa.c`:
  - Music: `soundtrack`, `forcemusic`, and `stufftext` with the tm* commands.
  - `isalive`, `getcvar`, `fadeout`, `fadein`.
  - Path nodes named like entities.
- MOHAA is its own game: `DODGC_GAME=mohaa` (default, `scripts/env.sh`) links `mohaagc.dol` with
  `XASH_GAMEDIR=mohaa` from the same DoD game archives, and `build-lean-iso.sh` makes `mohaa/` the
  disc's game folder (our own gameinfo.txt/liblist.gam with `fallback_dir "dod"`, gamecube.cfg and
  the intro playlist), with the lean DoD and valve trees as `dod/` and `valve/`. Everything converted
  from the player's MOHAA lives on `sd:/xash3d/mohaa/` (tools/mohaa_sd.py). `DODGC_GAME=dod` builds
  plain DoD-GC. `DODGC_MOHAA_TEST_DIR` puts converted content on a Dolphin test disc, since Dolphin
  cannot emulate the SD adapter.
- Boot movies, in retail order: the disc only names `media/mohaa_ealogo.avi`, `media/mohaa_2015.avi`
  and `media/mohaa_intro.avi` in `StartupVids.txt` (no movie, no valve.avi). The converter's movie
  stage writes the player's EAlogo.RoQ, 2015intro.RoQ and intro.RoQ to
  `sd:/xash3d/mohaa/media/mohaa_ealogo`, `mohaa_2015` and `mohaa_intro` (`.gcvid` + `.gcpcm`). A, B
  or Start skips the movie that is playing and goes to the next; a movie that is not on the card is
  skipped, and with none the menu opens straight away.
- MOHAA lean HUD without an SDK hook: `integrate-dod-gameplay.py` adds the whole MOHAA block to
  hlsdk-portable's lean `CHud::Redraw` (retail health/ammo/crosshair in `CHudDod::DrawMohaaVitals`,
  compass and tips in `DrawMohaa`) and makes `gc_quality` read 0 for the mohaa game, so a fresh
  checkout builds against the pinned SDK. Codex's local SDK had a `GC_DrawMohaaHud` hook that was
  never published.
