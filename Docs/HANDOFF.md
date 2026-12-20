# Current Handoff

## Code checkpoint

`b7b6d4529` on `main` contains the #646 semantic-identity action-unlock
migration. Mutable unlocks are separate from immutable rules and are persisted in
native snapshots. Legacy memory-card records use an explicit codec that refuses
native-only actions. The old action projection remains tracked migration debt
(#647). The regression runner maps learned-action identities back to original
action numbers, so the stock replay baselines stay unchanged. The seeded cold
read is [LEARNING_COLD_READ.md](pipeline/LEARNING_COLD_READ.md).

Run evidence is recorded once on
[#646](https://github.com/JEschete/VS-NativePort/issues/646).

## Next step

The remaining #646 criteria need real controller gameplay, which the owner is
playing: a stock unlock earned normally, and authored native-only learning, use,
native save/reload and card refusal. The authored layer is
`build\player\authored-action-data` (git-ignored), and the isolated saves are in
`build\Debug\replay-saves\action646-playtest`. After the run, read
`build\Debug\game-logs\<run>\` and the saved slot, then post the evidence. Close
#646 only after every criterion and exact-revision CI pass. Do not edit progress,
flags, HP, inventory, loadout or outcomes.
