# Asset Pipeline: flow, output layout and Tier 1 tables

[Asset pipeline index](../ASSET_PIPELINE.md)

## 2. Flow

```
disks\SLUS-01040.cue/.bin
        │  VS.Content::Disc (raw 2352-byte sectors + ISO9660; mode-2 form-2 for XA/STR)
        ▼
VS.Extract  ──► decoders (VS.Content, typed C++ objects; same code the round-trip tests use)
        │       └─► converters (one per format, versioned) ──► Native\data\...
        │       └─► ffmpeg (extract-time tool only; AV1 encode) for movies
        ▼
Native\data\manifest.json   (disc hash, extractor version, every output + converter version)
        │
        ▼  runtime
VS.Content loaders: Native\data\  →  Native\Content\patches\  →  mods\<name>\
        │   validate (schemas) → freeze → typed registries / GPU resources / audio banks
        ▼
Game systems
```

- Run it with `extract-native-assets.cmd [--disc disks\SLUS-01040.cue] [--out Native\data] [--only <kind>] [--force]`.
- The runs are **incremental**. An output is rebuilt only when its source file hash or its converter version changes. `--force` rebuilds everything.
- Conversion is **offline**. `VS.Extract extract` converts the supported source files during extraction; `VS.Extract images <datadir>` reruns the image converters, `VS.Extract backgrounds <datadir>` the FAR layouts (§6.4.1), and `VS.Extract tables <datadir>` the table converters (the workshop recipes, §6.8). The field-background runtime reads the converted PNG/sidecar and typed layout JSON. It does not parse or reconstruct TIM/FAR payloads; the remaining room/image binding and renderer compatibility limits are separate gates.
- **Startup check:** `VS.Desktop`, Combat Lab and Launcher validate `manifest.json` and the required converter versions. They reject missing/stale converted sources (TIM, FBC, FBT and SYD), dependencies or outputs, and workshop tables that fail their checks, with an instruction to rerun extraction. They never fall back to reading the source file.

Original-source validation is accelerated by a disposable `.cache/source-verification.json`: matching physical size,
file-clock stamp and expected SHA-256 may reuse a previously validated digest. Native authoring files are not covered
by this timestamp optimization. Full verification (`--verify-all` in Desktop/Combat Lab, always during launcher
preparation) rehashes everything. A full read/hash checks the source stamp again before it can be cached; physical
lengths must equal `files.tsv`, not merely contain a matching prefix. All required outputs are still checked on every
run. Cache publication happens only after success and does not make a read-only data tree unusable. See
[BUILDING.md](../BUILDING.md#6-run) and #524/#525. Neither this cache nor the temporary source-tree dependency is
native adoption.

## 3. Output layout (`Native\data\`, git-ignored)

```
Native\data\
  manifest.json
  catalogs\          Tier 1: executable / PRG tables (§4); flat tables as <table>.csv + <table>.schema.json
    items\  materials.csv + .schema.json (G01905, §4.2)
            blades.csv grips.csv gems.csv armor.csv shields.csv accessories.csv consumables.csv misc.csv ...
    battle\ break-arts.csv abilities.csv spells.csv status-effects.csv
    enemies\ species.csv enemies.csv modelsets.csv loot.csv bestiary.csv      (ENEMY_DATA_SCHEME.md)
             enemy-kinds.csv                                               (ZND kinds, §6.9)
    world\  zones.csv rooms.csv doors.csv keys.csv chests.csv save-points.csv puzzle-challenges.csv
             zone-rooms.csv zone-textures.csv                              (ZND, §6.9)
    menu\   combination-<kind>-results.csv -pairs.csv -materials.csv   (SYD workshop recipes, §6.8)
    title\  title.json             (layout, timings, menu items: structured, so JSON)
    effects\ effects.json          (template instantiations → parameters)
    music.json sfx.json            (index: id → sequence/bank files)
    engine\ <table>.csv            (other exe tables; one file per DATA_LEDGER `catalog` row group)
  text\              Tier 2
    strings.en.json                (every game string: id → UTF-8 text with markup)
    fonts\ main.png main.font.json (glyph atlas + metrics)
  models\            Tier 3: glTF 2.0 as .gltf + .bin, textures as shared image files (§6.4)
    characters\<SHP>.gltf          (skinned mesh + applicable SEQ/ESQ clips, texture frames and VS metadata)
    animation-sets\<ESQ>.json      (shared animation sets: the bank each model number or kind plays, §6.2.1)
    weapons\<WEP>.gltf             (+ .bin, texture image files; material variants = blade materials, §6.2.4)
    armor\ shields\ ...            (as discovered per CONTENT_LEDGER)
    zud\<ZUD>.json                 (enemy archetype: names SHP/WEP/SEQ outputs; a part no OBJ file holds stays beside it, §6.2.5)
  rooms\<MAPxxx>\room.json         (navigation, effects, gameplay by id) + geometry.gltf (room geometry), §6.3
  areas\<slug>.json                (area maps by area id: rooms by id, plan geometry, markers, NEXT order, names; #201)
  textures\<dir>\<name>.png        (TIM/GIM/FBT/standalone images, §6.4) + <name>.image.json
                                   (+ <name>.palettes.png when an image has several palettes)
    actors\<ETM>\<MODEL>.png       (actor-bound texture regions + .image.json, §6.2.1, §6.2.2)
    zone\<ZONE>\<nn>.png           (a zone's texture table TIMs + .image.json, §6.9)
  ui\                              (menu art, title art, illustrations as PNG + layout JSON)
  events\<id>.json                 (EVT event scripts as typed instruction lists; dialog lines as markup)
  effects\<id>.json + textures     (EFFECT .P/.FBT/.FBC data)
  audio\
    banks\<bank>\bank.json         (versioned instrument metadata and original provenance)
    banks\<bank>\<n>.wav + <n>.sfz  (16-bit PCM and an explicit sfizz loop region)
    music\<id>.seq.json            (decoded AKAO event list per track)
    sfx\<id>.seq.json              (sound-effect sequences)
    streams\index.json             (effect/XA source locations and native assets)
    streams\akao\<id>\stream.json  (named effect-stream header check record, vs.audio-stream 2)
    streams\akao\<id>\<n>.wav + <n>.sfz
    streams\xa\<disc path>.flac    (lossless decoded XA, e.g. ENDING\ENDING.XA.flac)
  movies\<name>.mkv                (planned; today disc\MOV\TITLE.STR.mkv: AV1 video + FLAC audio, §6.7)
```

The exact file list is generated: `CONTENT_LEDGER.csv` (§9) gives every disc file its output path(s).
`ENEMY_DATA_SCHEME.md`, cited for the enemy catalogs, was removed from the repository; read the
[archived copy](https://github.com/JEschete/VS-NativePort/blob/0e3ae7d8df169bc684c8155fa44b90e731bb4e69/Docs/ENEMY_DATA_SCHEME.md).

---

## 4. Tier 1: executable and overlay tables → CSV tables and JSON catalogs

**Source:** initialized data in `SLUS_010.40` and the `*.PRG` overlays. `build\port\data.json` (`tools\port\data_inventory.py`) lists them, and `DATA_LEDGER.csv` gives each one a disposition. Only `catalog` rows go through this tier. `constexpr` rows are computed in code, `state` rows become zeroed module state and `drop` rows disappear.

Flat, row-shaped tables (items, actions, spells, status, recipes, enemies, loot, spawns, challenges) are written as CSV (§1.1). Data with nested structure (title layout, effect template parameters) is written as JSON.

**Target: schema-driven generated decoders, not hand-written authoring layouts.**
`tools\port\gen_table_decoders.py` is a proposed tool, **not an implemented command**. The current SYD/ZND
and model codecs are hand-written preservation/import implementations; their byte-exactness does not
satisfy this authoring contract. #499 and the per-format issues must establish shared, enforceable
schema/domain rules rather than copying the opaque dump layouts.

1. The planned generator reads the decomp struct definitions (libclang, PS1 layout: 32-bit pointers, 4-byte alignment, GCC bitfield order) and reviewed semantic schemas. For each catalog table it must emit:
   - a C++ reader (`VS.Extract`, `src\tables\Generated*.cpp`) that pulls fields from the file image at the symbol's offset;
   - a CSV writer (flat tables) or JSON writer (structured catalogs);
   - a schema (committed under `Native\Content\schemas\` at the table's path under `Native\data\`, e.g. `catalogs\menu\combination-blade-results.schema.json`); for a CSV table it lists the columns, types, ranges and references;
   - the runtime C++ record type plus its loader (`VS.Content`, committed). The runtime type uses **modern widths** (D3: no layout matching).
2. Field names come from `TYPE_LEDGER.csv` (the final names), never `unk_0x10`. A field that is still unnamed fails generation.
3. **Pointers become references:**

   | Original field | Becomes |
   |---|---|
   | function pointer | the function's **final name** (`"Battle::Abilities::ApplyHeal"`), resolved through `BehaviorRegistry` at load |
   | pointer to a string | a string ID in `strings.en.json` |
   | pointer to another table row | that row's catalog ID (`"blade.scramasax"`) |
   | pointer to an asset | an asset ID (`assets.json`, #47), never a disc location |

4. Every record keeps its `legacyId` (CSV column `legacy_id`; the original index) so copied logic and `.mcd` save import keep working (plan §9.2).
5. Primary definition IDs carry meaning (`blade.battle-knife`, `blade.scramasax`), not just row positions.
   Shared definitions and distinct variants must be modeled deliberately. Initial migration must update every
   reference and retain an explicit old-ID mapping; changing a name later must not silently change a persisted identity.
6. Where meaning is known, schemas provide machine-readable domains and files store names: `bronze`, `piercing`,
   named status flags, and named instruction arguments. Numeric quantities and topology indices remain numbers with
   documented units/roles. Packed words are split only by proven semantics; an AI settings word is not assumed to be only flags.
7. Name column families by their mapped meaning, not ordinal position (`affinity_fire`, `class_undead`, `type_edged`).
   Reserved/unused elements require explicit classification; do not guess a name from an array index.
8. Combination data uses semantic ingredient/result references or an editable grid view of the same source. Keep
   directed pairs directed: reversing ingredients need not give the same result. Deduplicate or derive records only
   after proving the source relationship and preserving instance state.

**Native catalog conventions (§4.2–§4.7).** `VS.Extract tables`, `authoring` and full `extract` import every
family; most also have their own `VS.Extract <family> <datadir>` command. Rows lead with a semantic `id` and the informational
`display_name` (§1.2); `legacy_id`, where present, is the explicit compatibility map to the original index.
Each table's columns, enums and flag bits are described by its committed schema under `Native\Content\schemas\`.
`catalogs\<group>\import\<family>.json` holds the original bytes the catalog does not keep: it serves offline
reconstruction only, which never consults edited CSVs; runtime never reads it or repacks a record. Base, patch and
mod layers compile through the layered SQLite/cache (§6.8) into immutable typed definitions, separate from mutable
instance state. A missing or invalid catalog refuses as each section states; it never yields an all-zero rule or
falls back to a legacy read.

**Optional overrides.** A schema column with `optional: true` accepts an empty cell as absent; IDs remain
required. An absent integer, enum or flag set is distinct from an explicit `0` or `none`, so inherited enemy
definitions can distinguish "inherit" from "replace with zero". Present cells still undergo all domain/range
checks. The table header must still name every column. Layer merges replace fields listed in the patch header:
a listed empty optional cell clears that override, while an omitted column retains it. Normalization and compiled
SQLite preserve the distinction; absent integers and references are SQL `NULL`, while named values retain
empty text. An absent optional reference names no target; present references must resolve. Typed consumers must
check cell presence before using numeric values.

**Explicitly empty references.** Optional reference columns may opt in to `allow_none: true`.
For these columns, an empty cell is still an absent override, `none` explicitly removes an inherited
reference, and any other value is an ordinary reference that must resolve. The bare spelling `none`
is reserved only in opted-in columns; other reference columns keep their existing ID semantics.
Typed consumers use `IsExplicitNoneReference` rather than interpreting every nonempty cell as a
target. This option is invalid on required references or other column types.

Both absence and explicit removal use SQL `NULL`, retaining normal foreign keys on the reference
column. Private, checked `__none_<column>` metadata preserves the distinction on read/cache reload;
it is not another authored field. A listed empty patch cell resets an explicit removal to inheritance.
An opted-in `extends` column may likewise use `none` to remove its parent. Existing columns do not
opt in implicitly, and their emitted schemas are unchanged.

For joined maps, `ResolveTableInheritance` also exposes validated parents and traversal order;
see [loadout composition](ENEMY_CATALOGS.md#loadout-composition).

**Inherited definitions.** After layers merge, `ExpandTableInheritance` resolves a table's optional `extends`
self-reference by its `id` key. Empty optional cells inherit; present values replace, including zero/`none`
and references to complete list definitions. IDs and parent links never inherit. Expansion preserves row order
and child source locations, leaves authoritative rows unchanged, and refuses duplicate IDs, unknown parents,
cycles and invalid merged values. Traversal does not consume the call stack with inheritance depth. Typed
loaders still enforce required final fields, other references and join-table/map relationships before cache
publication. These are shared catalog primitives for [#199](https://github.com/JEschete/VS-NativePort/issues/199),
not production enemy adoption.

**External identities.** `CatalogDatabase::Load` accepts optional `CatalogIdentitySource` snapshots
from separately validated producers, such as archetype or room JSON. A reference column names the snapshot's
table; the compiler creates a read-only identity table and retains normal SQL foreign keys. This is not a
second authored CSV catalog, and patch layers cannot edit those identity tables. The original producer remains
responsible for validating its payloads, versions, dependencies and identity aliases before supplying canonical IDs.

Snapshots are copied, sorted and included in the compiled-cache contract. Producer enumeration order does not
invalidate the cache; adding/removing IDs or changing a table name does. Invalid/duplicate IDs, duplicate
producers, collisions with CSV tables and reserved table names are refused before cache reuse. Changing the
caller's containers after loading cannot change the frozen database or its publication fingerprint.
Native text retains its existing separate typed validation path, rather than being duplicated in these tables.
Enemy-catalog integration must still resolve each reference to the expected typed resource before publication.

### 4.1 Lossless "extras"
If a value has no clean meaning yet, it is **kept**, not dropped. In a CSV table it is a `raw.<field>` column; in JSON it goes under `"_raw": { "<field>": value }`. Either way it is listed in `TYPE_LEDGER` as unnamed. Unnamed fields block the 1a gate, so no raw field may remain at the end of Phase 1.

These are temporary preservation representations, not final author-facing columns. Quarantine imported unknown
bytes/unused padding in one documented provenance representation rather than mixing `raw.byte7`-style fields
into editable definitions. Zone templates' reserved bytes have no column; the converter verifies them (§6.9).
Unknown **consumed** semantics block authoring-format completion; moving them
to a sidecar or adding `unknown_` names does not satisfy the gate.

### 4.2 Native material definitions (#499)

`VS.Extract tables <datadir>`, `authoring <datadir>` and full `extract` import G01905 from **only** `SLUS_010.40`
offset `0x3F5DC`, eight 30-byte records (`kMaterialSourceOffset` and `DecodeMaterials` in
[MaterialConversion.hpp](../../Native/Tools/Extract/include/Extract/MaterialConversion.hpp) define the table and
fields). Converter `material-csv` version 3 registers `catalog.items.materials`, writing
`catalogs\items\materials.csv`; its columns are described in
[materials.schema.json](../../Native/Content/schemas/catalogs/items/materials.schema.json). The executable remains
unconverted in the file-level content ledger; the note records this partial extent.

- **Identities:** the eight imported `material.*` identities retain their optional `legacy_id` mappings.
  Native additions have no import number and are not limited to eight identities. Missing original mappings,
  duplicate IDs and mismatched import numbers remain errors.
- **Presentation:** `appearance` explicitly reuses an existing material palette independently of identity and bonuses.
  `name` is authored display text, required for native-only definitions; an empty imported name keeps its localized
  item text. Unsupported glyphs and unknown appearances are errors. `display_name` remains informational.
  New palette assets are not fabricated from material names.
- **Columns and widths:** strength, intelligence and agility are signed 32-bit workshop bonuses, not import-width
  halfwords. Unread class, affinity, base-DP and padding fields stay in
  `catalogs\items\import\materials.json`'s `original_records` (version 2), with source identity and layout.
  Offline encoding separately checks legacy representability. `authoring`
  and unforced conversion move a version 1 table's class, affinity and `max_dp` columns there, edits included.
  Version 1/2 upgrades add explicit original appearances without overriding localized names, modifiers, labels or
  provenance; a cell that cannot be preserved is refused before publication. Repeated upgrades change nothing.
- **Loading:** the layered SQLite compiler/cache loads this table with any listed workshop tables, validates typed
  records before publication and recompiles a cache whose material records fail validation. Raw/synthetic stores and
  initial extractor bootstrap need no material outputs; production conversion checks require them when the
  executable is present. A missing live catalog refuses workshop combination; it never supplies zero bonuses.
  Unchanged conversion preserves authored values and labels, including quantities the legacy format cannot hold;
  `tables --force` explicitly reimports; layer loading never changes base/import files.
- **Consumers:** the workshop reads typed primary-stat bonuses from the catalog; G01905's `ModuleData` copy,
  `ModulePointers` entry and raw storage are removed. Palette data stays separate. Combination keeps its ingredient
  affinity and averaged-DP rules; the archived class, affinity and base-DP values feed nothing.
- **Arithmetic:** original MENUC sums byte recipe stats with material fields and stores a byte (its compiler uses
  low-byte loads of the signed halfword fields). The native sum is signed 64-bit and must fit the signed 32-bit
  instance attribute before an atomic combination commit; it is no longer limited by byte inventory storage.
  Legacy export separately refuses values it cannot encode. The original class/affinity fusion clamp at -100..100
  is unchanged.

Native material/instance integration and semantic workshop rules remain tracked by #542 and #499.
