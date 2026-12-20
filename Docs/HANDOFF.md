# Current Handoff

## Code checkpoint

`de5239309` on `main` contains the published #646 semantic-identity migration,
its ledger corrections, and the F01851 compatibility regression guard. Mutable
action unlocks are separate from immutable rules and are persisted in native
snapshots; legacy memory-card records use an explicit codec. The old action
projection remains tracked migration debt. #646 is open and gameplay acceptance
is incomplete.

Published verification and run evidence is recorded once in
[the #646 checkpoint comment](https://github.com/JEschete/VS-NativePort/issues/646#issuecomment-7889193852).

## Blocker and next step

AI Player run `67147cdfcf274fbca5291448551632e1` produced no supported player
observations or first frame. Physical-door run
`24533b25153a4a56af34dbf4afeb8d57` reached the doorway but did not sample Cross.
A separate Desktop smoke attempt also stopped before the first frame/window.
The exact startup/input cause is unconfirmed; do not infer a cause or bypass
ordinary controller gameplay.

Resolve the bounded first-frame blocker before another long Player run. Then
verify stock unlock behavior and replay fingerprints, plus authored native-only
action learning, use, native save/reload and memory-card refusal through real
controller gameplay, without editing progress, flags, HP, inventory, loadout or
outcomes. Close #646 only after all acceptance criteria and exact-revision CI
pass.
