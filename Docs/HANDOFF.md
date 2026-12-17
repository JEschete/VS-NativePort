# Current Handoff

## Verified code revision

`ef4873e61` on `main` completes
[#616](https://github.com/JEschete/VS-NativePort/issues/616) (closed,
[CI 49975393087](https://github.com/JEschete/VS-NativePort/actions/runs/49975393087)):
each BATTLE.PRG load restores or resets every image global the module symbol
map does not name, and `DATA_LEDGER.csv` records the owner of each row
(`#616 load:` notes). The same batch closed #621, #622, #623, #624, #625 (not
planned), #630, #631, #632 and #633. Each issue holds its commit, CI and test
evidence.

## Current state

The #217 steps are closed. Manual help pages load from native page JSON
(#212). The `quality.py --tidy` findings match the baseline (#630).

Manual captures: from the first save, `--press
1000:Start,1300:Circle,1600:Circle,1800:Up,1900:Circle,2100:Triangle`, six
Downs at 2200-2500, Circle at 2600 opens the topic list; Circle at 3000 opens
Basic Controls. Use `--fixed-frame-ticks 7`. Release builds disable the game
log; use Debug for refusals and `--debug-zone-jump` reports.

Reference emulation uses RetroArch through `tools\test\retroarch_capture.ps1`
(`-Record` writes video), not DuckStation.

## Next ordered work

#217 stays open until its "Explicit overlap and integration checkpoints"
section is audited as complete. #4 is closed; ordering continues from #217.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566): native now
  reports the failed MAP172 weapon attachment once per load and draws no
  weapon. What the original shows needs an owner playtest or a controller
  route through the full prologue without skipping the MAP062 flashback.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593),
  [#520](https://github.com/JEschete/VS-NativePort/issues/520),
  [#604](https://github.com/JEschete/VS-NativePort/issues/604) and
  [#605](https://github.com/JEschete/VS-NativePort/issues/605) remain open as
  scheduled feature, migration, EC-01 renderer and Phase 2 planning work; none
  authorizes reordering #217.
- Help page lines still reach the text box as encoded game text; the
  page-space renderer and the manual's VRAM grids remain EC-01 debt.
- Opening the real data store costs about 200 s in Debug against about 9 s in
  Release; run `[extract]` selections in Release.
- `Native\Player\tests` need Python 3.12 or newer; the local 3.10 fails them
  on `Path.is_junction`.
