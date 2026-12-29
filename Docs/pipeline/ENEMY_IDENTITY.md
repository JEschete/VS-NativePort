# Asset Pipeline: enemy identity policy

[Enemy source composition](ENEMY_SOURCE.md) | [Enemy catalogs](ENEMY_CATALOGS.md)

This is the semantic identity policy
[#586](https://github.com/JEschete/VS-NativePort/issues/586) required before
[#199](https://github.com/JEschete/VS-NativePort/issues/199) adopts native enemy
definitions. The owner delegated the choice (2026-12-08); the decision is recorded
on #586. It names each original `(source,template_index)` record's enemy, species
and body plan from the record's own data. It invents no meanings and never merges
distinct definitions.

## Identifiers

`Extract::AssignEnemyGraphIdentities` classes the records and
`Extract::NameEnemyGraphIdentities` names the classes, in source/slot order.

- **Species.** One per original kind (`sub_type`), the number the game stores
  for kills and the bestiary. The ID is `species.<slug>`: `Content::EnemyNameSlug`
  of the kind's first record's name, which is also the name the composer gives
  the species. Kind zero has no name; `player-body-placeholder` identifies its
  zero-vitality records with a player body and a local common bank. It also
  names the shared body plan as its first owner, not every actor using it.
  Many original kinds share a
  name, so a slug an earlier species holds takes the next free `-2`, `-3` suffix.
  These suffixes count first appearances; they are not kind numbers. The species'
  `legacy_kind` keeps the kind.
- **Enemies.** Within a kind, records whose complete definitions are equal share
  one enemy. `CanonicalEnemyGraphIdentities` compares every emitted row and text
  except provenance. The definition with the most originals (the earliest on a
  tie) is `enemy.<species slug>`. Each other is
  `enemy.<species slug>.variant-<n>`, numbered from 2 in first-appearance order.
  Distinct definitions never share an ID, so zone-specific variants stay
  distinct. `enemy.<species slug>` is also the base the composer's
  [inheritance](ENEMY_SOURCE.md#inherited-variants-and-ordered-sharing) selects.
- **Body plans.** Records with equal complete imported body plans share
  `bodyplan.<slug of the first species using it>`. A kind whose records have
  differing body plans is refused, not split.

Source and slot never appear in an ID. They remain provenance, in each binding
and in the published `enemy-imports.csv` rows.

## Generating the bindings

`VS.Extract enemy-bindings <datadir> <bindings.csv> [--force]` reads the same
sources as `VS.Extract enemies` and assigns the identities. It checks that
`ImportEnemyGraph` composes them, then writes the CSV and its `.schema.json` beside
it. An identical file is left untouched, and a differing one is replaced only
with `--force`. The mapping holds disc-derived names, so keep it local and
uncommitted (for example at the extracted data root), outside runtime
catalog-layer directories. Pass
it to `VS.Extract enemies` ([source binding intake](ENEMY_SOURCE.md#source-binding-intake)).
Edited IDs are an explicit mapping like any other and pass the same intake
validation.

## Placements

An enemy placement in `rooms\<room>\room.json` (`gameplay.placements[]`, kind
`enemy`) names the definition it spawns as `enemy`. A placement imported from a
room file keeps its zone template slot as `template`: the `enemy-imports.csv` row
(`enemy-import.map.<zone>.<slot>`) recording that `(source,template_index)`. The
room converter resolves `enemy` once from that row (`Content::BindRoomEnemies`);
`template` is traceability only, and nothing looks it up in reverse. An
authored placement names its `enemy` without a `template`; an MPD cannot hold
it. A null `enemy` is the plain actor (`kUntemplatedEnemyId`) with no
definition and no template. Saved room actors name their placement by list index
(`spawn_slot`), so adoption keeps placement order. Loading refuses a room that
places an enemy the catalog does not define. Spawning still builds the actor
from the zone template until #199 moves it to the definition.

## Persistence and migration

Saves record kills as kind numbers (`defeated_enemies`, `enemy/<kind>`) and
counts per enemy class (`class_kills`). Bestiary entries unlock on kind ranges.
Each species is exactly one kind and keeps it as `legacy_kind`, along with its
class. Adopting these IDs therefore changes no persisted value and needs no save
migration. A native
species without `legacy_kind` has no original kill bit. #199's kill and bestiary
adoption must give it its own record rather than borrow a kind.

Published IDs are authored identity. Renaming or regrouping them is a migration
of authored references and saves: `VS.Extract enemies` refuses a changed binding
topology even with `--force`
([publication](ENEMY_SOURCE.md#publication-and-repeat-ownership)).

`VS.Extract enemy-role-authoring <datadir>` is the explicit upgrade for earlier
generated `enemy.untitled`, `species.untitled`, `bodyplan.untitled` and
`enemy-kind.untitled-0` references. It checks the old generator snapshot and
requires the new binding set to match the current generation before writing.
For older resource names, run `enemies` with the existing bindings first.
Custom source mappings are not automatically renamed. The scoped command
moves the default bindings, graph references, kind table, placement references
and owned text IDs together, retaining authored values and the original kind.
