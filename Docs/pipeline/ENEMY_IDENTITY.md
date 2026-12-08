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
  the species. An unnamed kind's slug is `untitled`. Many original kinds share a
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
`enemy`) names its zone template slot as `template`: `enemy.map.<zone>.<slot>`
(`Content::ZoneEnemyId`), the `(source,template_index)` a binding maps. That ID is
source provenance, not a runtime identity. A placement references its semantic
enemy by `enemy` ID. Import resolves that ID once from the template's binding,
and the placement keeps `template` as its traceability. The published
definition's `imports` rows keep the same pair. Spawning reads the enemy ID and
does no inverse provenance lookup, so an authored placement needs no template. A
[zone definition](ZONE_DEFINITIONS.md) lists the same IDs as its available
enemies. Saved room actors name their placement by list index (`spawn_slot`), so
adoption keeps placement order. A placement with no template (`template: null`)
spawns a plain actor (`kUntemplatedEnemyId`) without an enemy definition and
names none. #199 adds the field and adopts it.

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
