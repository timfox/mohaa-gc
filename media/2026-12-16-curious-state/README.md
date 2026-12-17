# Curious state in Dolphin — 2026-12-16

Disc: this branch at 2f6928e (mohaa-gc main aec6e69 + the curious state) linked against xash3d-gc master d6106a3d4, hlsdk-portable 0e324da. Data: a fresh `tools/mohaa_sd.py` stage. Dolphin 2603a, headless; the clips are Dolphin's frame dump with its DSP audio.

- `pr160-m3l2`: probe aid `maps/m3l2.goto` "scene1_german_defender1". Thirteen Germans hear a shot from a player at -2764 1765 ("hears a shot ... turns to it"). Three seconds later all thirteen log "goes to look where the shot came from, -2764 1765" (`pr160-m3l2-log-excerpt.txt`).
- `pr160-m1l2a`: probe aid `maps/m1l2a.goto` "walk_guy". Shots at 5376 -3924 / 5382 -3983 and at 1147 2992. Ten or more soldiers log "hears a shot", then a second later "goes to look where the shot came from" toward the shot they heard.

The shots come from player entities 1, 4 and 5: the probe's own gameplay input and the listen server's bots, not from where the goto aid placed the player. The camera faces the goto target, so the walk itself is not in frame; the log lines are the evidence. On engine master, m1l2a's level script does not compile ("no gap of 32 KiB", script compile out of memory), so its soldiers run without the mission script.
