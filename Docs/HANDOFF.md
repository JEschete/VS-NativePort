# Current Handoff

## Code checkpoint

`fe8393454` on `main`:

- **#646 (open):** `b7b6d4529` migrates action unlocks to semantic identities.
  - Mutable unlocks are separate from immutable rules and are persisted in native snapshots.
  - Legacy memory-card records use an explicit codec that refuses native-only actions.
  - The old action projection remains tracked migration debt (#647).
  - The regression runner maps learned-action identities back to original action numbers, so the stock replay baselines stay unchanged.
  - The seeded cold read is [LEARNING_COLD_READ.md](pipeline/LEARNING_COLD_READ.md).
- **#649 (closed):** fixed a save refusal that the #646 playtest exposed. A save right after jumping in place was refused because of the leftover vertical landing step.

Run evidence is recorded once on each issue.

## Next step

The remaining #646 criteria need real controller gameplay, which the owner is
playing. Use the Debug build at `fe8393454` or later.

- **Stock unlock:** the unlock is already earned (run `1797787040010294-0` in `build\Debug\game-logs`). Its native save, reload and Continue still need to be checked. The saves are in `build\Debug\replay-saves\action646-stock`.
- **Authored action:** learning, use, native save/reload and card refusal of a native-only action. The authored layer is `build\player\authored-action-data` (git-ignored), and the saves are in `build\Debug\replay-saves\action646-playtest`.

After each run:

1. Find it in `build\Debug\game-logs` by the arguments in its `manifest.json`.
2. Check the saved slot, then post the evidence on #646.
3. Close #646 only after every criterion and the exact-revision CI pass.

Do not edit progress, flags, HP, inventory, loadout or outcomes.
