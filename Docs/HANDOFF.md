# Current Handoff

## Current revision and work

Native implementation revision: `a80aba795c2248b1da1c2991a7a9347915a832f3`.
The owner authorized work through closure of [#199](https://github.com/JEschete/VS-NativePort/issues/199).
It remains open; this verified identity handoff is not completion.

Room JSON's stable enemy-template ID now passes through `RoomSpawn` into the
live actor-instance table. The table owns the string for the actor handle's
lifetime and clears it on retirement. Production still spawns from the legacy
zone `CharacterInit`; native catalog definitions are not yet the spawn source.
Legacy subtype-based kill/bestiary behavior is unchanged.

Checkpoint evidence is recorded once on
[the #199 issue comment](https://github.com/JEschete/VS-NativePort/issues/199#issuecomment-7522532137).

## Next step

At the production room-spawn boundary, resolve the placement's stable ID against
native zone membership and load the typed enemy definition instead of copying a
legacy zone template. Keep the enemy's semantic identity separate from template
`model_id` and the ZUD visual model; do not infer identity from appearance or
import provenance. Trace the full construction, asset-load, cancellation,
retirement and room-reset paths before changing the producer.

## Open #199 limits

- `RoomLoadingLive` still indexes zone-local `CharacterInit` records, and
  production enemy archetypes still rebuild ZUD data. Native catalog loading
  and construction are not adopted by room spawning.
- Equipment/loadout, actions, loot/drop and kill/bestiary consumers do not yet
  use the stable semantic enemy identity. Persisted enemy-state restoration and
  zone/room transitions remain unverified.
- Full source-to-catalog reconciliation, distinct similar variants, schema and
  lifecycle failures, native authoring without legacy repacking, and actual
  controller-driven combat/drop behavior remain required. Do not close #199
  until every original acceptance gate and exact-revision CI is verified.
- Keep adjacent issue work out of scope unless its contract blocks these gates.
  Follow the enemy catalog, behavior-binding and zone-definition contracts in
  [ENEMY_CATALOGS.md](pipeline/ENEMY_CATALOGS.md),
  [ENEMY_BINDINGS.md](pipeline/ENEMY_BINDINGS.md) and
  [ZONE_DEFINITIONS.md](pipeline/ZONE_DEFINITIONS.md).
