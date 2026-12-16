# Current Handoff

## Verified code revision

`a81db63a4` on `main` completes
[#212](https://github.com/JEschete/VS-NativePort/issues/212) (closed,
[CI 49906748295](https://github.com/JEschete/VS-NativePort/actions/runs/49906748295)):
the manual loads its help pages from native page JSON. The issue holds the
capture comparison, in-game edit, cold read, prompt test, quality and CI
evidence. #209, #211 and #213 closed before it, so every step of
[#217](https://github.com/JEschete/VS-NativePort/issues/217) is closed.

## Current state

Choosing a manual topic calls `Content::LoadHelpArt` (`help-atlas-png` 3) and
`Content::LoadHelpPage` (`help-page-json` 1). The page file
`ui\help\<topic>.json` names its lines by text id in `text\strings.en.json`,
its illustrations by atlas sprite and palette id with page coordinates, and
its diagram lines by points and `#rrggbb` colour, each with an optional blink
(`visible_frames`, `frame_ticks`, `repeat`). No HF0 or HF1 file is read at run
time; EC-04-T-HF0 and EC-04-T-HF1 are retired. Pages past the old 1024-byte
text buffer and blinks past sixteen frames draw. The HF0 rebuild is an offline
`[extract]` test. `VS.Extract help-pages <dir>` keeps authored page and text
edits unless forced.

Help prompts name logical pad buttons (`{btn:triangle|square|circle|cross}`),
which the #52 bindings drive; device-specific prompt glyphs are Phase 2.

Manual captures: from the first save, `--press
1000:Start,1300:Circle,1600:Circle,1800:Up,1900:Circle,2100:Triangle`, six
Downs at 2200-2500, Circle at 2600 opens the topic list; Circle at 3000 opens
Basic Controls, nine Downs from 2900 then Circle at 3250 opens Puzzle Cubes,
eleven Downs then Circle at 3300 opens Simple Map (blinking illustrations).
`T:Square,T+1:Square+Down` turns a page. Use `--fixed-frame-ticks 7`. Release
builds disable the game log; use Debug for `menu.manual` refusals.

Reference emulation uses RetroArch, not DuckStation.

## Next ordered work

#217 stays open until its linked acceptance and integration checkpoints are
audited as complete (its "Explicit overlap and integration checkpoints"
section). After that audit, continue in
[#4](https://github.com/JEschete/VS-NativePort/issues/4) order.

## Open limits

- Help page lines still reach the text box as encoded game text; the
  page-space renderer and the manual's VRAM grids remain EC-01 debt.
- `quality.py --tidy` still reports committed findings missing from the
  baseline ([#630](https://github.com/JEschete/VS-NativePort/issues/630)); CI
  runs without tidy.
- The real-data help tests cost about 160 s in Debug; production capture
  evidence uses Release alongside focused Debug validation.
- `Native\Player\tests` need Python 3.12 or newer; the local 3.10 fails them
  on `Path.is_junction`.
