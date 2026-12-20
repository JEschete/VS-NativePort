# Current Handoff

## Code checkpoint

`ab45ceb3ad89319fd6003bcff5e5ab02830b71a3` on `main`.

- **#592 (closed):** Debug Desktop now uses optimized Release Engine/Content/Game and vcpkg libraries while retaining Debug symbols, detailed/frame logging and GPU validation. Per-open enemy-graph validation remains enabled. Fix and exact-revision CI evidence: [#592](https://github.com/JEschete/VS-NativePort/issues/592#issuecomment-7893000683).
- **#646 (open):** Part A (stock unlock persistence, reload and Continue) is complete; evidence is [on #646](https://github.com/JEschete/VS-NativePort/issues/646#issuecomment-7892996721). Part B remains: learn and use the authored action, save/reload it, then confirm legacy-card export refuses the native-only action.
- **#649 (closed):** fixed the save refusal caused by a leftover vertical landing step after jumping in place.

## Next step

The owner completes #646 Part B through normal controller gameplay. Use the existing authored layer `build\player\authored-action-data` and save directory `build\Debug\replay-saves\action646-playtest`. Record the run ID; then inspect its manifest, logs and saved slot and post the evidence on #646. Do not edit progression, flags, HP, inventory, loadout or outcomes.

`Native\Player\README.md` documents a separate external combat player that controls the game through keyboard messages; it is not in-game AI and does not establish Part B's learning, save or card-refusal criteria.
