# Current Handoff

## Current state

Verified code revision: `main` at `572468d9b`. The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199), including its blockers.
The issue remains open; conversion or quality checkpoints are not native enemy adoption.

- The zone/catalog quality prerequisites [#559](https://github.com/JEschete/VS-NativePort/issues/559)
  and [#531](https://github.com/JEschete/VS-NativePort/issues/531) are closed.
- [#567](https://github.com/JEschete/VS-NativePort/issues/567) is closed: zone conversion now validates
  composite source dependencies before reuse or publication, preserving authored files during metadata
  adoption and requiring explicit forced reimport for changed inputs. See [ZONES.md](pipeline/ZONES.md)
  for the contract and the issue for fixing revisions, tests and CI.
- [#568](https://github.com/JEschete/VS-NativePort/issues/568) is closed: runtime table reuse compares
  captured authoring content rather than timestamps or sizes, and failed reloads return errors.
- #199's movement fields now have named capability domains and lossless authoring migration. Their
  exact-class placement/script comparisons and masked AI behavior are documented in the pipeline.
  The [verified checkpoint](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7464490345)
  includes production room-load compatibility, not edited-enemy combat or relational adoption.
- [#198](https://github.com/JEschete/VS-NativePort/issues/198) is closed: rooms use semantic IDs,
  schema-backed editable records and glTF geometry. The production room loader owns a typed
  `RoomInstance`; EC-04-T-MPD is retired. Its acceptance evidence and limits remain on the issue.
- [#565](https://github.com/JEschete/VS-NativePort/issues/565) is closed: the container screen's
  first-entry deadlock found in the owner's playthrough is fixed.

## Work in progress and next step

Continue #199, following its verified #200/#58/#47 handoffs and the
[data contracts](plan/DATA_CONTRACTS.md). Do not substitute full neighboring-issue closure for a
bounded handoff, or silently weaken #199's own gates.

The current zone tables still build `ZndTemplate` bytes. `ConvertedZones` rebuilds a ZND container
for `RoomLoadingLive`, and enemy spawning copies it into `CharacterInit`. This is EC-04-T-ZND,
not the destination. Replace that production path with immutable native zone/enemy definitions
and owned mutable instances, leaving exact legacy encoding offline.

The remaining package includes relational species/variant/loadout/loot definitions, inheritance and
reference validation, semantic definition and persisted spawn identities, SQLite/layer integration,
complete reset/unload/reentry behavior, and actual edited-enemy combat/equipment/drop/bestiary
evidence. Preserve all distinct source variants and exact rational drop probabilities.

The next bounded change is typed scalar overrides for inherited CSV definitions: distinguish an
absent override from an explicit zero or `none` through schema validation, patch layers and SQLite.
Use the existing catalog compiler, not a parallel loader. Then introduce the relational enemy
definitions and replace the production byte path. The approved archived enemy design remains linked
from plan section 9; its illustrative values are not source facts.

The CombatLab encounter catalog still reads raw zone templates and must follow native adoption.
Do not report a rebuilt-byte wrapper as retirement.

## Open limits

- Room references to zones/enemies remain positional; room saves retain zone/slot and spawn-index
  identity. Their migration belongs with #199, not a separate identity framework.
- #200's verified archetype handoff still rebuilds ZUD archives; #58's semantic inventory save slice
  does not retire all live equipment consumers (#542).
- Existing schema/codec preservation is not inherited-variant, native-runtime or gameplay evidence.
  The seed-based cold read and a real consumer exceeding an old file limit remain #199 gates.
- Room scripts and the event VM still run bytecode (#202). Persistent-state migration, PS1 save import
  and full-story/NG+ round trips remain EC-09 work.
- Matched DuckStation room states and the lighting trace rest on owner playtesting; the owner ruled
  them out as a #198 closing prerequisite. That does not waive #199's gameplay evidence.
- Other tracked follow-ups remain #556, #557, #558, #552, #554, #562 (Debug encounter-catalog startup)
  and #566 (MAP172 weapon attach-bone lookup/log flooding). Do not revive the now-closed #559.
- Run one heavy job at a time. Use focused Debug selections and Release for disc-backed `[extract]`
  coverage; no promotion-check tooling. Deterministic replays use `--fixed-frame-ticks 7`.
