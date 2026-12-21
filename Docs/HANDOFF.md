# Current Handoff

## Code checkpoint

The #647 presentation/cost slice on `main` (follows `4d255dbcc`): action names, kinds, costs and recovery delays are read from the action catalog (`DataStore::ActionName`, `LiveActionRule`) by scene notifications, magic menus and costs, action costs, Break Arts, ability unlock/terminal, the menu framework and player observation. Test fixtures that edited the legacy table now author and publish catalog rules (#651).

- **#650 (open, owner check):** Native-only action banners were refused at runtime index 256 or above; fixed in `592f8da03`. Remaining: an owner controller check that using Authored Gale shows its name banner. Run `build\Debug\Desktop\VS.Desktop.exe --data build\player\authored-action-data --save-dir build\Debug\replay-saves\action646-playtest --trace-frames`, continue from slot 3 and use Authored Gale in battle with Information on. `session.log` must show no `Scene notification refused` line.
- **Legacy card writer:** `Menu::Files` `UpdateSaveCard`/`UpdateSaveFiles` have no live caller; native saves are the only in-game save path.

## Next step

#647 continues: hit dispatch and damage (`ActionPreviewLive` hits, `CombatActionLive`, `HitCalculations`, `StatFactors`, `BasicActionEffectsLive`, `AttackPrerequisitesLive`, `StatusQueueLive`, `SecondaryEffectRequestsLive`), AI planning (`DecisionPrimitivesLive`, `PlanningPrimitivesLive`, `ScoreRankLive`, `RelationsLive`), then `SnapshotLive`, `ActionPresentationLive`, `EndingLive`, `Encounter`, `ModulePointers`, `CatalogBackedGlobals`, the unlock projection and `ActionTable` itself; then the 256-action/four-bit category limits. #648 holds the matching item limits.

## Open limits

- #647: the consumers listed above still read the rebuilt compatibility table.
- Catch2 is not run in CI; run the broad Debug suite (`VS.Tests.exe ~[extract] ~[corpus]`) before pushing fixture-affecting changes.
- `Native\Player\README.md` describes an external keyboard-message combat player; it is not in-game AI and cannot provide learning, save or card evidence.