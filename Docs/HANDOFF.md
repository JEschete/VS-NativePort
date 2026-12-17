# Current Handoff

## Verified code revision

`9ed5365c8` on `main` completes
[#605](https://github.com/JEschete/VS-NativePort/issues/605) (closed,
[CI 50044056413](https://github.com/JEschete/VS-NativePort/actions/runs/50044056413)):
Phase 2 features share `Platform::EnhancementSettings`. Every feature starts at
its base mode; planned features cannot switch, and widescreen stays planned
behind a `static_assert`. Switches apply at the start of a logical tick without
a restart. #89-#114 each carry a "Toggle plan (#605)" comment and stay open.
Each issue holds its commit, CI and test evidence.

## Current state

The #217 steps are closed. Manual help pages load from native page JSON
(#212). The `quality.py --tidy` findings match the baseline (#630).

Debug builds accept `--dev-enhancement <tick:feature:mode,...>`; its
`dev-probe` fixture marks the top-left 16x16 of the presented image while on,
and its mode `broken` always fails. `--enhancement-config <file>` sets the
preferences file; `--scripted` runs read none unless one is given.

Manual captures: from the first save, `--press
1000:Start,1300:Circle,1600:Circle,1800:Up,1900:Circle,2100:Triangle`, six
Downs at 2200-2500, Circle at 2600 opens the topic list; Circle at 3000 opens
Basic Controls. Use `--fixed-frame-ticks 7`. Release builds disable the game
log; use Debug for refusals and `--debug-zone-jump` reports.

Reference emulation uses RetroArch through `tools\test\retroarch_capture.ps1`
(`-Record` writes video), not DuckStation.

## Next ordered work

The owner directed working
[#593](https://github.com/JEschete/VS-NativePort/issues/593),
[#604](https://github.com/JEschete/VS-NativePort/issues/604) and
[#520](https://github.com/JEschete/VS-NativePort/issues/520) to closure, in
that order. #593 goes slice by slice, each with tests and CombatLab replays:
HP/MP widths, STR/INT/AGL widths, speeds, drop-chance scale, names longer than
24 bytes, then dynamic actions per part and parts per body plan.

## Open limits

- Help page lines still reach the text box as encoded game text; the
  page-space renderer and the manual's VRAM grids remain EC-01 debt.
- Opening the real data store costs about 200 s in Debug against about 9 s in
  Release; run `[extract]` selections in Release.
- `Native\Player\tests` need Python 3.12 or newer; the local 3.10 fails them
  on `Path.is_junction`.
