# Asset Pipeline: workshop recipes

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.8 Workshop recipes (SYD → CSV tables, #499)

`MENU\BLADE.SYD`, `SHIELD.SYD` and `ARMOR.SYD` are the workshop's combination recipes. Each one starts with a
12-byte header of three offsets: the pair matrix (the result record by both ingredients' record indices), the
material matrix (the material two ingredients' materials give; blades and armor also index it by category) and the
result records (16 bytes for a blade, 8 for a shield or armor piece). `VS.Extract tables <datadir>` (and `extract`)
converts each file to three CSV tables under `catalogs\menu\` (`Extract/WorkshopRecipeConversion.hpp`,
`Content/WorkshopRecipes.hpp`). Columns are described by the committed schemas in
[`catalogs/menu/`](../../Native/Content/schemas/catalogs/menu/) (e.g.
[combination-blade-results.schema.json](../../Native/Content/schemas/catalogs/menu/combination-blade-results.schema.json)):

- `combination-<kind>-results.csv`: stats and recipe properties keyed by the shared [item definition](ITEM_DEFINITIONS.md)
  `id` (`blade.battle-knife`). The optional `legacy_id` maps an imported matrix record; zero identifies the
  original empty record, not a missing mapping.
- `combination-<kind>-pairs.csv`: result ids, one row per ingredient pair that makes something.
- `combination-<kind>-materials.csv`: directed registered material IDs, plus ingredient categories for blades
  and armor, and the resulting registered material ID.

Empty matrix entries have no row. Each table's schema is written beside it and must equal the committed copy (a
test checks this). The manifest lists each kind as one output (`catalog.menu.combination-<kind>`, converter
`syd-recipe-csv`, version 3) holding its six files and the source hash.

Conversion keeps edits. A rerun leaves the tables of an unchanged SYD alone, reconverts those whose SYD changed and
with `--force` rewrites them all. The converter only writes tables that parse back to the decoded recipes and
rebuild the original file byte for byte, so a disc that does not convert exactly is an error rather than a lossy
output. At startup the data store checks native types and ranges, directed keys, result references and registered
material identities, and refuses to open on the first error,
naming the file, line and column and telling the user to rerun `VS.Extract tables`. `RequireConversions` refuses to
start when a SYD has no tables or its source hash is stale. The workshop builds its recipe book from the loaded
tables (`Menu::Setup::BuildRecipeBook`) as semantic lookups and never reads the SYD or reconstructs matrices.

Native material and directed combination adoption is complete under #542.
Native-only result bindings use the same item definitions as equipment and inventory (#648).

#### Native lookup and material eligibility (#542)

Ingredient and result identities are the native `ItemCatalog` IDs, not import numbers. Item pairs and material
pairs are directed: reversing either need not give the same result. Result attributes are signed 32-bit values;
blade recovery delay uses the native unsigned 16-bit range. Material bonuses resolve by semantic ID, and an
overflowing attribute addition is refused before inventory ownership changes. The existing class/affinity and
physical-type formulas, clamps and DP/PP averaging are unchanged.

For a new item, add its definition to `items.csv` and the same `id` to the appropriate results table. Leave
both `legacy_id` and `model` empty in the results table; in a layer they can be omitted entirely. Name the
result in the directed pair. Unnumbered rows retain authored order after imported records and do not receive
aliases. With both catalogs present the merged graph, including a cached reload, must bind every nonempty
result to the correct item kind. The armor book can retain shared shield metadata, but neither its ingredients
nor its pair results can be shields.

The original eight material identities retain their existing per-workshop restrictions. A **native-only material
is eligible at any active workshop for which the authored directed recipe exists**. Its appearance reuse does not
grant or restrict crafting behavior. There is no additional workshop configuration. An absent item pair or material
rule is normal unavailability: the preview stays empty, confirmation remains disabled, and cancellation/re-entry
work normally. Unknown references and malformed rules are errors, not fallback results. A successful commit still
uses the atomic `InventoryModel` operation.

Primary-stat comparisons retain the stock layout for ordinary values. Wider
native values use the existing small numeric font, separate columns and short
STR/INT/AGI labels; the values and comparison colors are unchanged.

`legacy_id` remains provenance and an unambiguous old-ID alias; it is not a runtime lookup or size constraint.
Only explicit offline `DenseWorkshopTables`/`EncodeWorkshopAuthoring` reconstruction requires contiguous
byte-sized import records, original matrix slots, original material IDs, signed-byte attributes and byte-sized
delay. Export refuses native data it cannot represent rather than truncating it or deriving materials from palettes.

#### Semantic recipe identities and import-only records

`VS.Extract workshop-authoring <datadir>` upgrades just the workshop tables. It updates generated `<kind>-NNN` result keys and every directed pair reference in
place, without reconverting source data. `authoring`, `tables` and full `extract` also run this step. Existing custom identities,
labels and value edits are preserved. The importer uses the source item names; ambiguous or unencodable names
require an explicit identity, not a numeric suffix or an invented meaning.

The two Footman's Maces use their verified categories: `blade.footmans-mace.axe-mace` and
`blade.footmans-mace.heavy-mace`. The same rule disambiguates duplicate names only when a known category
distinguishes them. Remaining collisions fail explicitly.

The five stock `untitled` tail records have no recipe references. They move to
`catalogs/menu/import/combination-blade.json` as original record bytes keyed by `legacy_id`, described by
[workshop-import.schema.json](../../Native/Content/schemas/workshop-import.schema.json). This is **import
provenance**, not another item catalog. The game does not read these records; the offline
`EncodeWorkshopAuthoring` export restores them for exact legacy reconstruction. An edited/referenced record or
custom caption is not discarded: it needs an explicit authoring identity. Explicitly authoring a former unused slot
takes precedence over its archived original.

Result records also have reserved bytes: blade bytes 7 and 11 and shield/armor byte 7. `combineBlades`,
`combineShields` and `combineArmor` (`MENUC.PRG/168.c`) never read them, and they are zero on the US disc, so they
are not table columns. A non-zero value is kept in the same import file's `reserved_bytes` list (schema version 2) by `legacy_id`
and offset. Only the offline export writes it back. `authoring` moves the former `raw.byte7`/`raw.byte11` columns
there, dropping zeros, and upgrades version 1 import files. A tree that still has those columns refuses to load
until `authoring` runs.

Result schemas describe their old-ID alias pattern. Readers resolve aliases through `legacy_id`, normalize pairs to
current IDs and reject ambiguous aliases or duplicate resolved directed pairs. Old numeric identifiers do not remain
the primary authoring keys, and renaming a display label does not rename an ID.

Recipe converter version 3 upgrades versions 1 and 2 in place, retaining identities, labels, values, source hashes and
import provenance. The three material columns now reference `materials`, e.g. `material.bronze`; `authoring` also
performs this upgrade. Old enum names (`bronze`) and numeric aliases (`3`) in base tables and selected recipe
layers are explicitly rewritten to those IDs without reconverting unchanged SYD files. Custom IDs are retained,
not assigned an import number. Repeating the upgrade leaves canonical files unchanged.

The same pass writes verified enum domains as names: blade categories
(`dagger`, `axe-mace`, `heavy-mace`, etc.), damage (`blunt`, `edged`, `piercing`), resource cost (`mp`, `risk`,
`hp`, `weapon-pp`, or `none` with zero cost), attack shapes (`ellipsoid`, `cone`, `rectangle`, etc., the targeting
volumes that actions' `range_shape` also uses) and armor categories (`shield`, `helm`, `breast-armor`, `leggings`,
`glove`; armor material rules accept only the last four). Each CSV schema carries its code-to-name `enum` map.
Generated material-rule captions name the categories (`Bronze + Iron -> Hagane (helm + glove)`); `labels` replaces
the old `(categories N + M)` captions it generated but keeps edited ones.

The imported result's `model` is the original WEP mapping for reconstruction, not the item's named model.
The item definition selects the model and the instance material selects its palette. Enum numeric aliases
remain explicitly accepted for legacy imports; the authoring pass emits canonical names. Material aliases require
the versioned identity upgrade; duplicate resolved keys are refused.

`cost_type` is the weapon resource selector, not `ActionRule::kind`: `EquipmentStats` passes it through
`WeaponLoadout.action_type` to `ActionCostsLive` and the resource mapping in `ActionCosts`. Unsupported selectors
remain byte-preservable by the legacy codec but are refused as native authoring values. Numeric quantities remain
numeric. Other enum/flag families still require their own verified mappings.

The shield/armor overlap is not byte-identical: some shield records have gem slots where the corresponding armor
import byte is zero. Original and native `combineArmor` do not read the imported model or gem-slot bytes, whereas
`combineShields` does. Those context-specific values remain exact. Shared IDs must agree on the category and stats
both paths consume; import aliases remain local to each source. Divergent authored variants require distinct IDs.
Separating the remaining original model and unused armor fields from the authoring tables is tracked in #648.

#### Layered compiled workshop catalogs (#499)

The data store loads the nine workshop CSV tables and the material definitions (§4.2) when their outputs are listed,
applies the ordered roots in optional `catalog-layers.json`
([schema](../../Native/Content/schemas/catalog-layers.schema.json)), validates their values/references and compiles
them into a private SQLite database. Production recipe books are built from queries of that database, not a separate
unpatched CSV path. The importer keeps its base-only path so offline preservation/reconversion does not bake mods
into the source catalog.
Recipe-only import/synthetic stores may use the explicit original material identity set for reference validation.
That set supplies no gameplay bonuses: a live workshop still requires the published material catalog.

Layers implement plan section 9.6: partial-field merge by schema key, complete add/replace, and explicit remove.
Directed pair keys preserve order. Enum codes and legacy result aliases normalize before matching; ambiguous
identities and duplicate resolved keys fail. Later roots win with a deterministic conflict report. Numeric values,
readable enum names and row source locations survive SQLite compilation. Foreign keys are enabled; compilation is
transactional and the published database is read-only.

Validated catalogs persist as `.cache/catalog.sqlite`. The input fingerprint includes actual CSV and schema contents,
the serialized compiler schema contract, compiler version, layer configuration and every selected layer file in
deterministic root/file order. CSV timestamps are never an authority. Unchanged input opens the cache read-only and
snapshots it into the owned immutable catalog; releasing its file handle permits atomic replacement on Windows while
a previous store remains alive. Conflict provenance is preserved.

Converter preflight uses `CatalogDatabase::Preview` to replace declared base tables
with pending CSV text and their canonical schemas in memory. Unchanged tables,
external identities, aliases and ordered layers use the same compiler as runtime
loads. A preview neither requires the previous replaced files nor reads or publishes
the cache. Typed consumers must still validate the resulting graph before the
converter publishes its files; the preview is not a gameplay fallback.

Compilation reads an immutable snapshot of the same input bytes that were fingerprinted, then checks the current
fingerprint again. Only successfully typed consumer records may publish the serialized SQLite file. Failed
validation or changed inputs leave the old cache intact; missing/corrupt/stale caches rebuild. An unavailable cache
does not make a read-only asset tree unusable. Neither loading layers nor rebuilding the cache changes base
files or import provenance. See
[BUILDING.md section 5.1](../BUILDING.md#51-recipe-patch-and-mod-layers) for the configuration and patch syntax.
The same layers and compiler serve every registered catalog family
([BUILDING.md section 5.1](../BUILDING.md#51-recipe-patch-and-mod-layers)); asset-path overrides are not layered (#520).
