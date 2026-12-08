# Current Handoff

## Current state

The latest verified implementation is `a80aba795c2248b1da1c2991a7a9347915a832f3`;
the tracking update is based on `72a33d8a64118f2dba9186ca198379422ede6cfc`.
The owner authorized work through closure of
[#199](https://github.com/JEschete/VS-NativePort/issues/199). It remains open.

Room JSON's stable enemy-template ID passes through `RoomSpawn` into the live
actor-instance table, which owns it for the handle's lifetime and clears it on
retirement. Production still spawns from legacy zone `CharacterInit` records;
native catalog definitions are not the spawn source. Legacy subtype-based
kill/bestiary behavior is unchanged.

## Blocker and next step

Production catalog adoption requires an explicit semantic binding for every
original source/template to `enemy`, `species` and `body_plan` IDs. The enemy
graph contract forbids inventing IDs or inferring species from display names.
The current local `Native\data` has no published native enemy graph or native
zone definitions, and the room's zone/slot ID is not a native semantic enemy
ID. The authored binding, placement mapping and persisted/bestiary identity
migration policy are therefore unresolved. This prerequisite is tracked by
blocking child issue
[#586](https://github.com/JEschete/VS-NativePort/issues/586); the evidence is
recorded on
[the #199 blocker comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7522694213).

After approved bindings and native data are available, wire the typed catalog
into production room spawning and verify the full construction, asset-load,
cancellation, retirement and room-reset paths. Then continue the original
equipment/action/drop, kill/bestiary, save restoration, transition, source
reconciliation, native authoring and controller-driven gameplay gates.

## Open limits

- Production enemy archetypes still rebuild ZUD data; native catalog loading
  and construction are not adopted by room spawning.
- Equipment/loadout, actions, loot/drop and kill/bestiary consumers do not yet
  use semantic enemy identity. Persisted enemy-state restoration and
  zone/room transitions remain unverified.
- Distinct similar variants, schema and lifecycle failures, native authoring
  without legacy repacking, and actual controller-driven combat/drop behavior
  remain required. Do not close #199 until every original acceptance gate and
  exact-revision CI is verified.
- Keep adjacent issue work out of scope unless its contract blocks these gates.
  Follow [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONE_DEFINITIONS.md](pipeline/ZONE_DEFINITIONS.md).
