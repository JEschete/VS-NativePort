# Asset Pipeline: weapons and enemy archetypes

[Asset pipeline index](../ASSET_PIPELINE.md)

Weapons and ZUD bundles share the character model authoring and reader rules of §6.2
([CHARACTER_MODELS.md](CHARACTER_MODELS.md)). The owned runtime adoption status is
in [MODEL_READERS.md](MODEL_READERS.md).

#### 6.2.4 Weapon models (WEP → glTF, #204)

A WEP is the SHP magic and counts, a model section laid out as an SHP's (flat polygons, no sound), a texture with one palette per blade material, and one rest rotation per bone (`Content/WepFile.hpp`). `VS.Extract models <datadir>` (and `extract`) converts every `OBJ\*.WEP` with converter `wep-gltf` version 5 (`Extract/WepModelConversion.hpp`, `Content/WepModelFiles.hpp`):

- Each weapon writes `models\weapons\<name>.gltf` + `<name>.bin`, its texture `<name>.png` + `.image.json` + `.palettes.png` (§6.4), and six previews `<name>.<material>.preview.png`. Its ids are `model.weapon.<name>` and `image.weapon.<name>`: the name is the first Workshop entry, then enemy template, that shows the weapon, and `untitled-<decimal number>` when nothing does (`Extract/ModelNaming.hpp`). The disc-number ids `model.obj.<nn>.wep` and `image.obj.<nn>.wep` stay compatibility aliases.
- The texture is 8-bit and 32 rows tall. `.palettes.png` has seven rows in the order iron, bronze, hagane, silver, damascus, wood, leather; BATTLE.PRG's `weaponMaterialPaletteMap` gives each item material its row. Each row is the handle's colours then the material's. The PNG's own palette is row 0 (iron), and edits to any row are validated as §6.4 requires.
- The glTF has the character model layout, with each bone after the first turned by its rest rotation, so it shows the weapon as the game draws it. `asset.extras.vs` holds the payload (schema `vs.wep-model` version 4, [wep-model.schema.json](../../Native/Content/schemas/wep-model.schema.json)), including the stored rotations (4096 to a turn) and the texture's `palette_row_colors` (§6.2.6). A rotation's pad, 7 on every original weapon and never read, appears under `unread.reserved6` only when it differs; authoring moves `wep-gltf` 4 pads there. Polygon entries, counts, body parts and material names follow §6.2. The seeded cold read of five skeleton and five surface records is [WEP_COLD_READ.md](WEP_COLD_READ.md).
- **Material variants:** the glTF declares `KHR_materials_variants` with one variant per material row. Each primitive maps `iron` to its own material, and each other variant to a copy that shows that material's preview (the texture with that row's palette). Blender and other variant-aware viewers can switch blade materials.
- The previews are import-time derivatives for viewers: the game and the reader never read them. Editing `.palettes.png` changes native material appearance directly. Do not use `--force` to refresh authored previews: it reimports the original WEP and can overwrite native edits. Regenerating previews from authored palettes remains open.
- Standalone runtime requests, catalog-backed room enemies and encyclopedia previews bind owned Game geometry/instances from typed weapon definitions without rebuilding WEP bytes. Pose, projection, drawing and skeleton queries use caller-sized state; immutable resource sharing does not share mutable poses. The queue preserves load staging, material palettes and texture-lease ownership. `LoadConvertedWeapon` serves only the offline ZUD reconstruction (`LoadConvertedArchetype`) and tests. `RequireConversions` still requires the `wep-gltf` batch. Items still select an appearance by their byte `weapon_model_id` (`OBJ/<nn>.WEP`); that narrow index is #542's (hazard rows `NARROW-ID`, step 15).

Standalone capacity/lifecycle progress is recorded under [#199](https://github.com/JEschete/VS-NativePort/issues/199).
Actual equipment replacement, two-handed/shield transitions, material selection,
field/menu attachments and repeat entry now use these definitions; a native
palette edit changes appearance without changing item statistics or repacking WEP
([#204](https://github.com/JEschete/VS-NativePort/issues/204#issuecomment-7628487872)).
Blender re-export with extras/custom attributes enabled still strips the required
`asset.extras.vs`; the native validator refuses it. Standard glTF validity and
preview import do not establish a lossless editing roundtrip. Editor metadata
(asset copyright and generator, an owner's `display_name`, and `extras` on scenes,
nodes, skins and materials) survives reconversion, authoring upgrades, labelling and
loading. ZUD bundles name their weapons and shields (both WEP
files) by these outputs (§6.2.5).

Weapon instances retain a failed owner/tag lookup as an empty optional attachment,
not a narrowed bone index. Loading reports the failure once with the weapon,
owner, tag and lookup status; room rendering and menu previews skip it without
inventing a transform. A valid root-bone index remains distinct: the room and
fade paths retain their existing root suppression, while previews may draw it.
The matched-shot visual gate remains open in
[#566](https://github.com/JEschete/VS-NativePort/issues/566).

#### 6.2.5 Enemy archetypes (ZUD → JSON, #200, #516)

A ZUD is the enemy bundle a room spawn reads (`Content/ZudFile.hpp`). It has a 0x30-byte header and then five sections packed in order with no gaps: body (an SHP), weapon (a WEP), shield (a WEP), common animation and battle animation (SEQ banks). The header holds 8 identity bytes (model id, blade item id, weapon category, blade material, shield item id less 31, shield material, movement class, and a zero pad) and then one offset and size per section. `VS.Extract models <datadir>` (and `extract`) converts every `MAP\*.ZUD` with converter `zud-json` version 9 (`Extract/ZudConversion.hpp`), using named polygon, sequence-bank and motion-command forms and the §6.2.6 payload for own bodies:

- Each bundle writes `models\archetypes\<name>.json` (id `archetype.<name>`) in schema `vs.actor-archetype` version 6 (`Content/ActorArchetype.hpp`, [actor-archetype.schema.json](../../Native/Content/schemas/actor-archetype.schema.json)). It holds the source, its hash, the header, and one entry per section (`null` when the section is empty).
- **An archetype is named after the first zone template that loads it** (`Extract::NameArchetypes`): zones in path order, templates in slot order, the name as a slug (`archetype.guildenstern`), a repeat taking `-2`, `-3` in ZUD path order (`archetype.zombie-2`). A placeholder name (`[control …]`) names nothing; a ZUD no template loads is `archetype.untitled-<zud>` (12 of 455). The disc-path id `archetype.map.<zud>` stays in the manifest as a fileless alias, which the native loaders refuse.
- **The header is written as values, not bytes** (MENU9.PRG `vs_menu9_parseZudFile` shares each byte with the enemy's data slot): `model_id` (the SHP model id, 79 for `OBJ/4F.SHP`), `blade` and `shield` (item ids in `catalogs/items/items.csv`, such as `blade.rapier` and `shield.buckler`, or `null`; the header bytes are their `legacy_id`, less 31 for a shield), `weapon_category` (`dagger` … `crossbow` from the blade categories, or `bare-hands` when there is no blade, as `func_80077240` sets 10), `weapon_material` and `shield_material` (material names) and `movement_class` (the room placement flags, named as the enemies catalog names them: `none` or names joined by `|`, such as `walk`). The reader refuses a name outside its domain and lists the valid ones; an item id the item catalog does not hold, or one of the wrong kind, is refused by name.
- `VS.Extract authoring <datadir>` (and a non-forced `models` run) upgrades older archetypes in place after checking identical header bytes. Version 2's numbered header is named; version 3's inline commands/flags are named and own bodies upgraded, preserving other members and labels (§6.2.1); the readable stage moves own bodies to the §6.2.6 form; version 8's item numbers and movement number become item ids and flag names as the files move to their template names, and zone and enemy catalog references follow.
- **A section is named, not copied, when it already has an output.** The converter matches each section's SHA-256 against the `OBJ` files (the identity byte that numbers the part breaks a tie). A match names that file's output: `{"model": "model.character.<name>"}` for a body, `{"model": "model.weapon.<name>"}` for a weapon or shield, `{"animation": "animation.<model name>.<role>"}` for a bank. An edit to that model, weapon or bank reaches every archetype that names it.
- **A section no `OBJ` file holds stays with the archetype.** A body becomes `models\archetypes\<name>.gltf` + `.bin` in the §6.2 layout (model id `model.archetype.<name>`; a texture of its own writes `<name>.png`, `.image.json` and `.palettes.png` with image id `image.archetype.<name>`, and a borrowed texture's image is `../characters/<name>.png`), named as `{"file": "<name>.gltf"}`. A bank is written inline as `{"bones": N, "bank": {...}}` in the `vs.actor-animation` bank form (§6.2.1). A weapon or shield must match a WEP. Four bundles have their own body (`Z049U06`, `Z060U01`, `Z063U00`, `Z063U01`).
- The output depends on each `OBJ` file it names, at the hash that file's output records, and on `BATTLE\BATTLE.PRG` when it writes its own body or bank (the event lengths). A change to any of them reconverts the archetype. A rerun leaves unchanged archetypes and their edits alone; `--force` rewrites them.
- The extractor refuses a bundle with no body, a non-zero pad byte, a section that does not start where the one before ends or runs past the file, bytes after the last section, a weapon or shield that matches no listed WEP, a named part that has no current output ("convert the models first"), and an own part when `files.tsv` does not list `BATTLE\BATTLE.PRG`.
- Catalog-backed room spawns and encyclopedia previews use `Content::LoadActorArchetypeDefinition`: an owned body, equipment and animation snapshot, with no reconstructed ZUD or legacy allocation-size requirement. The preview resolves its existing file-table identity to the registered archetype, retains the original palette/companion policy, and queues owned native requests. Its companion and shared textures also use validated typed definitions. A missing or invalid component refuses the preview explicitly; it does not fall back to the disc. The preview retains resources until its own tickets complete or are cancelled, including menu reload and cold-session cleanup ([#203](https://github.com/JEschete/VS-NativePort/issues/203)).
- `Content::LoadConvertedArchetype` remains an explicit compatibility adapter for non-catalog room templates and reconstruction tests. It rebuilds the sections from converted definitions, preserving encoder limits and refusing a bundle larger than its caller's allocation. `RequireConversions` still refuses startup without the `zud-json` batch.

Open work: #200 (archetype inspection, production authoring edits, lifecycle evidence and remaining compatibility retirement). Preview adoption does not complete the shared #203/#204/#205 reference, editor and inspection gates.
