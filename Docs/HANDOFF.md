# Current Handoff

## Current state

Source revision: `1396126bb` on `main` (CI Source Quality run 46968895937, success). [#61](https://github.com/JEschete/VS-NativePort/issues/61) is complete. The evidence for its six acceptance criteria and the adoption report are in [the #61 evidence comment](https://github.com/JEschete/VS-NativePort/issues/61#issuecomment-7360367918).

- Effect renderer slots run through the typed behavior catalog (`Effects/BehaviorId.hpp`, `Effects/Behaviors.hpp`). Each slot owns a `BehaviorId` and a typed `RendererState`.
- The action-effect session (`Effects/EffectRuntime.cpp`) owns its loads, package, texture pages, particle pool, token, overlays, audio bindings and camera motion. `FailLoad`, `AbandonActionEffect` and `ReleaseEffect` release them once.
- SCREFF2 (feedback tiles, vignette, radial warp) draws through the Engine contracts `Render/FrameCapture`, `Render/PolygonPackets` and `Render/FrameWarp`. `Effects/ScreenDistortion` builds no GPU packet and walks no ordering table.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`. Without it, the wall-clock `ElapsedFrameCounterTicks` feeds the AI budget, so combat diverges from about tick 12348. This is by design.

## Next

- Follow #217's order: [#216](https://github.com/JEschete/VS-NativePort/issues/216) (effect packages: typed definitions, behaviors and resource budgets) is the step after #61. [#209](https://github.com/JEschete/VS-NativePort/issues/209) (step 35) follows #60. Steps 16-22 and 27-30A are also still open.
- [#552](https://github.com/JEschete/VS-NativePort/issues/552): cancelling the Setup list passes the -2 sentinel to `UpdateInformationVisibility` (pre-existing, open).

## Open limits

- `LiveFrameCaptureTarget` reads the frame's drawing area from `legacyDrawEnvironments` and binds the frame primitive buffer. This is Engine render-submission debt in the EC register, not an effect-side packet assumption.
- A menu reload that ends in `DiscRequestState::kError` is never treated as finished, as in the original. Whether hit resolution needs the effect's scripts on the failed-load path is unverified.
- `HAZARD_LEDGER.csv` routes 17 open `DIV-ZERO` candidates in effect code to #61. [#502](https://github.com/JEschete/VS-NativePort/issues/502) (module data blobs as typed tables) remains open as its own sub-issue.
- The registered context-free menu entries (F02636, F02682, F04149, F02689 and others) remain original-address bindings in `ModulePointers.cpp` (EC-04). Container, Loot, ContainerSave, Setup and GameOver have unit tests but no replay.
