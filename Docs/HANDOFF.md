# Current Handoff

## Verified code revision

`a02e0419e` on `main` completes
[#211](https://github.com/JEschete/VS-NativePort/issues/211) (closed): DIS
images are named by screen and purpose, and the native puzzle-challenge table
is tested past IQ.DIS's 64 records. The issue holds the play-through, edit
demonstration, test, quality and CI evidence.

## Current state

The game-clear, time-attack and cube-puzzle hosts load the converted
`textures\dis\*.png` images by semantic id (`image.time-attack.*`,
`image.cube-puzzle.*`, `image.game-clear.*`, `image.results.*`) and
`catalogs\world\puzzle-challenges.csv`; no DIS file is read at runtime and
EC-04-T-DIS is retired. Editing the challenge CSV or a DIS image changes the
start card without repacking.

Scripted route to the Bloody Hallway start card (zone 13 room 10): from the
first save, `--debug-zone-jump 4000:13:11:2:3` enters Faith Overcame Fear (its
entry sets flag 242), then Left to room 10's west door, Cross, Left into
room 8, Right, Cross, Right back into room 10. The card needs flags 284 = 1,
285 = 0, 286 = 1 (room 8's door script) and 242 = 1.

Reference emulation uses RetroArch, not DuckStation.

## Next ordered work

Continue with [#213](https://github.com/JEschete/VS-NativePort/issues/213)
(production help-atlas adoption), then
[#212](https://github.com/JEschete/VS-NativePort/issues/212) (typed HF0 page
conversion and production help presentation), following #217. The
`HelpAtlas.cpp` clang-tidy findings listed in
[#630](https://github.com/JEschete/VS-NativePort/issues/630) belong to the
#213 work.

## Open limits

- The page-space renderer remains EC-01 compatibility debt, separate from DIS
  and GIM format retirement.
- DIS files cannot be repacked; converted images are the authoring format.
- `quality.py --tidy` reports 96 committed findings missing from the baseline
  (#630); CI runs without tidy.
- Debug shared-catalog startup cost remains; production capture evidence uses
  optimized builds alongside focused Debug validation.
