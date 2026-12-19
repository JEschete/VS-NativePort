# Native Source Port Plan: Emulation-compatibility register (EC-04)

[Plan index](../NATIVE_SOURCE_PORT_PLAN.md) · §15 policy and EC-01–EC-03: [EC_REGISTER.md](EC_REGISTER.md) ·
EC-05–EC-09 and §15.4: [EC_REGISTER_3.md](EC_REGISTER_3.md)

#### EC-04: Original resource addresses and module relocation

**Evidence:** `Native/Content/src/DataStore.cpp` (`FindBySector`, `Content_ReadDiscBytes`), `ModuleLoader.cpp`
(`LoadData`, `SymbolMap::ResolveIn`, `RelocatePointers`), `Native/Game/src/Boot/ModuleData.cpp`, `ModulePointers.cpp`,
`Native/Tools/Extract/src/main.cpp`, and `Native/Desktop/src/main.cpp`.

Regular disc files are extracted into a file tree and indexed by original LBA/size. The game still requests sectors;
module data is copied into globals and original addresses are resolved into native symbols. Desktop startup still opens
a disc image when one is located, but runtime sector reads use extracted files through `DataStore`. LibDs keeps two
compatibility stubs and three consumed layouts; that is not retirement of the sector-addressed loading state machine.
STR converts to Matroska (AV1/FLAC); effect streams convert to WAV/SFZ and ending XA to FLAC under `audio/streams`.
The original XA `files.tsv` row remains `stream` for sector-addressed lookup, separately from the native asset index.

**Issue:** extraction is not yet conversion to the typed/versioned assets in plan D18. Interior-pointer resolution adds
an original byte offset to a native object; that is valid only where layout identity is established. Pointer-table extents,
aliases and function signatures require evidence. Unresolved pointers currently become null and boot logs a warning.

**Retain:** source provenance, stable original IDs for import/comparison, and source addresses inside extraction metadata
where needed to decode the original format. These are not runtime guest addresses after conversion.
**Replace:** sector-facing runtime APIs with asset IDs/handles; decode fields explicitly; map behavior tables to typed
registrations rather than serialized function addresses. Separate disk layout from native object layout.

**Retirement gate:** required tables resolve with validated bounds before their consumers run; malformed inputs produce
precise errors. Ultimately the shipping game runs from versioned converted assets with the original disc unavailable and
has no module-image copying, sector arithmetic or original-address relocation dependency.

Boot entry mode, title visits, soft-reset availability and gameplay-active state
are session-owned, with no SLUS bindings; unused saved stack-pointer bindings are
removed ([#557](https://github.com/JEschete/VS-NativePort/issues/557)). Clear saves
use the committed offer's owned snapshot. Persistent state/score/entry records
remain bridged for their other consumers.

**#47 status (first migrated slice):** `VS.Extract catalogs` imports `catalogs/assets.json` (a stable `asset.*` ID per
raw extracted file, with LBA/path kept only as provenance) and `catalogs/audio.json` (music, SFX-bank, wave-bank and
menu-sound tables read from the user's `SLUS_010.40`). `DataStore` validates both with precise `file: pointer: rule`
errors, and the hosts refuse to start without them. The audio slice requests catalog handles through
`DiscFileExtent::asset`; an extent naming both a sector and an asset, or a handle from an earlier catalog generation,
is rejected. `LegacyFiles` is deleted, and the sound command and AKAO opcode tables are constinit typed
registrations. Actor/model, room/zone, menu, screen-effect overlay and movie consumers still request sectors (effect packages, palettes and pages do not, EC-04-T-P); `MOV/TITLE.STR` has
no asset ID, while the ending requests `ENDING.XA` as `audio.xa.ending` (#62, ASSET_PIPELINE §6.6.1); other
module-image copies and relocated tables remain. Open work: #48, #502.

##### EC-04 asset T-shim ledger

These are **active migration debt**, not completed native adoption. This register uses the existing EC-04 owner and
issue structure rather than a second status ledger. Preservation, production behavior and retirement remain separate
claims.

| T-shim ID | Existing runtime bridge / constraint | Retirement issue(s) | Required typed destination |
|---|---|---|---|
| EC-04-T-ZND | Retired (#199). `RoomLoadingLive.cpp::BeginZoneRead` loads the zone's typed records (`Content::ReadLiveConvertedZone`: music, room file extents and texture blocks) and room spawns build each enemy from the catalog (`Actors::BuildLiveEnemyTemplate`), resolving native archetype resources (#203); no ZND bytes are rebuilt, held or parsed by room loading. The enemy templates are import-only: the converter checks each zone's byte-exact rebuild before publishing its tables (#199); the CombatLab listing (`EncounterCatalog.cpp`) still reads the original ZND as its import source. | #199, #542 | Zone membership and environment definitions; relational species/enemy/loadout/loot definitions and native spawn instances. Room loading must not rebuild or parse a ZND. |
| EC-04-T-MPD | Retired (#198). `RoomLoadingLive.cpp::BeginRoomRead` loads the room's converted records (`Content::ReadLiveConvertedRoom`) and the section loader installs them as the current room's instance; no MPD bytes are encoded, decoded or held at runtime, and a room past the original tables loads. Gameplay, rendering, placements and save validation read the instance's or the converted room's typed records. | #198 | Room consumers read `Field::CurrentRoomDefinition()`'s typed records; no MPD bytes or section offsets between `room.json` and gameplay, rendering or saves. |
| EC-04-T-ZUD | Load path retired (#200). Room spawning and encyclopedia previews resolve native archetype parts by semantic id (#203); the zone's ZUD cache, the spawn and preview ZUD reads and the preview's ZUD disc-location table (`_zudLbas`/`_zudSizes`) are gone, and an archetype without native definitions is refused. `LoadConvertedArchetype` / `EncodeZudFile` are offline-only (extractor and tests). Archetypes are named after their enemies (`archetype.guildenstern`); the disc-path id `archetype.map.<zud>` is an alias the loaders refuse. | #200, #55, #48 | Archetype references resolve directly to owned/shared model, equipment and animation definitions. No synthetic ZUD container or section-offset dispatch. |
| EC-04-T-SHP | Load path retired (#203). Bodies and companions load only from their `ShpModelDocument`s with owned texture leases, and menu clones retain native snapshots. The SHP read, parse and geometry copy (F00786) are gone; a request without a native definition is refused. `LoadConvertedModel` / `EncodeShpFile` are offline-only. | #203, #55, #48 | Typed mesh/skeleton/attachment definitions consumed directly. Any D21 renderer adapter is isolated; glTF authoring is not bounded by SHP exportability. |
| EC-04-T-WEP | Load path retired (#204). Equipment binds built native geometry from its `WepModelDocument`; the WEP read, parse and model buffers are gone, and a weapon without a native definition is refused. `LoadConvertedWeapon` is offline-only. Item indices still select the appearance. | #204, #542 | Typed equipment appearances/material variants, independent of WEP records and narrow item indices. |
| EC-04-T-SEQ | Load and playback paths retired (#205). Body, weapon, work/category-special, room and encyclopedia banks bind converted `SeqBank`s through `ActorSequenceResources`; the SEQ read, the shared-sequence search (F00794/F00795), the weapon copy (F00797) and the primary buffer are gone. `LoadConvertedSequence` is offline-only. Playback reads only native clips: the packed-bank readers, the initial-vector decoder (F00990/F00991), the bank registry, the event length table and the work buffer are removed, and the actor's bank pointer slots stay reserved for the layout. Source-table identities and narrow playback domains remain. | #205, #55 | Native clip/track definitions with explicit timing, interpolation and event semantics. No SEQ byte stream between the native loader and playback. |
| EC-04-T-ESQ | Retired (#206). Production uses immutable typed sets and actor-local playback; `LoadConvertedAnimationSet` is offline reconstruction only. Entries are keyed by their actor models, each with its texture region; `source_selector`/`source_texture_row` are offline provenance, null for an entry authored natively. Native requests resolve through the registered request catalog; the packed bank parse, its file tables and the page globals are retired, and a request without a native definition is refused. The explicit mappings left are `legacy_model_id` (actor identity) and `legacy_request` (event-script set numbers). | #206, #48, #200 | Actor identity (#48, #200) and event-script references replace the remaining numeric mappings. No ESQ bytes, selector or kind table between the native loader and playback. |
| EC-04-T-ETM | Retired (#207). Production uses retained native regions and actor-local image copies; actor drawing consumes owned textures. `LoadConvertedActorTexture` / `EncodeEtmFile` are offline-only. Sheets and regions have semantic ids (`actor-texture.<set>`, `image.actor-texture.<set>.<model>`); the disc-path id is an offline alias the runtime refuses. Requests name textures through the request catalog; the packed ETM read and upload are retired. Actor loads publish initial palettes by actor slot and role (`ActorAssetHost::PublishActorPalette`), not CLUT rows; the palette owner's row-shaped animation state is EC-01 (#50). | #207, #55, #48 | Complete semantic texture-region/frame/palette bindings and retire remaining identity/palette adapters. PNG pixels are not repacked into ETM for playback. |
| EC-04-T-EVT | Retired (#202). Event files, room entry and door scripts and BATTLE.PRG's built-in subroutine load as typed `Event::ScriptProgram`s (`Content::LoadEventScript`, the room's `instructions` and `text`): named instructions with labelled branches, dialog markup, frame styles and vibration patterns. The VM runs typed commands by instruction index; no EVT container, opcode byte stream or byte cursor reaches it, and a program past the original 16-bit offsets and 255-line text tables runs. `EncodeEventScriptBytes` / `DecodeEventScriptBytes` are conversion-only. | #202 | Typed instructions with named arguments and stable text and asset references; no EVT bytes, offsets or byte cursors between the loader and the VM. |
| EC-04-T-FAR | Retired (#210). Rooms name their layout by id (#198) and the field loads `background.*` documents into an owned `Field::OwnedBackgroundLayout` (`LiveBackgroundHost::LoadBackgroundLayout`), with the paired image's pixels and palette resolved through the manifest; no FAR or TIM bytes are read, queued or rebuilt, and the layout's disc request and high-heap pointer (`D_800F1DB0`, `D_800F1DCC`) and their module entries are gone. A layout with 16-unit cells, which FAR cannot encode, draws in the room. `EncodeFar` is offline-only. The image's texture-page placement is renderer allocation under EC-01. | #210, #198 | Background layouts and image bindings by semantic id; no FAR container, sector or module address between the loader and the field draw. |
| EC-04-T-DIS | Retired (#211). The game-clear, time-attack and cube-puzzle screens load their `image.game-clear.*`, `image.time-attack.*` and `image.cube-puzzle.*` images (`dis-png`) through `LoadOwnedImages` (`ResultsScreenLive.hpp`) within the frame, and the cube puzzle rates its room from `catalogs/world/puzzle-challenges.csv` (`Content::PuzzleChallengeCatalog`, rooms by zone and room id); no DIS bytes are read, queued, held on the game heap or parsed, and `_disFiles` and `TimeAttack.cpp` are gone. A challenge table past IQ.DIS's 64 records rates its rooms. `ReconstructPuzzleChallengeRecords` and the DIS rebuild are offline-only. Image upload placement is EC-01. | #211 | Results artwork by image id and challenges by room id; no DIS container, sector or heap buffer between the loader and the screens. |
| EC-04-T-HF1 | Retired (#213). A chosen topic loads its art from its help atlases (`Content::LoadHelpArt`, `help-atlas-png` 3): tile words and CLUT colours by grid slot, which `UploadHelpArt` copies to VRAM. No HF1 file is read or held on the game heap; `_helpAssets`, its disc request and `_copySprites`/`_copyCluts` are gone, and art that fails to load or lies past the grids abandons the topic. A topic with more tiles than any HF1 file uploads. The HF1 comparison is an offline `[extract]` test; grid placement is EC-01. | #213 | Help art by topic from editable atlases; no HF1 bytes between the loader and the manual. |
| EC-04-T-HF0 | Retired (#212). A topic loads its page from `ui\help\<topic>.json` (`Content::LoadHelpPage`, `help-page-json` 1): text IDs, encoded for the text box on load, illustrations by atlas sprite and palette ID and diagram lines, with optional blinks. No HF0 file is read or held on the game heap; `_helpText`, its disc queue, file table and the HF0 offset arithmetic are gone, and a page that fails to load abandons the topic. Pages past 1024 bytes and blinks past sixteen frames draw. The HF0 rebuild is an offline `[extract]` test; placement is EC-01. | #212 | Help pages by topic from editable JSON and text IDs; no HF0 bytes between the loader and the manual. |
| EC-04-T-ARM | Retired (#201). The map terminal opens areas from `Content::LoadAreaMaps` (`areas\<slug>.json`, `area.<slug>` ids) and builds an owned `Menu::map::AreaScene` (F00774): rooms by id with zone and map number, plan geometry, markers with kinds, exit destinations and lock states, NEXT/BACK links and game-text names. The save summary names the saved room from the same catalog. The SCEN/DUMMY ARM disc table (`_sceneArmFiles`), the scene buffer, its disc request and the in-place record resolution are gone; a room past 256 vertices or with a name past 32 bytes reaches the map and the save screen. `EncodeAreaMapBytes` / `DecodeAreaMapBytes` are conversion-only. The field minimap reads the room's typed minimap records (#198). | #201 | Area maps by semantic id; no ARM records, offsets or byte buffers between the loader and the map terminal or save summary. |
| EC-04-T-P | Load path retired (#216). Effects play from typed `effects\<slug>.json` packages (`Content::EffectPackage`, `p-json` 3): sprites, programs, timelines, curves, particles, scripts, parameters, transforms, vibrations and sounds, the palette and pages by image id, and the native behavior each renderer slot runs, by name. The P-file binders, the EFFPURGE purge tables (`PurgeTables.cpp`, F01612) and the EFFPURGE, PLG, FBT and FBC disc reads are gone; the purge-overlay and plugin phases take the overlay workspace and load without a read. `DecodeEffectPackage` / `EncodeEffectPackage` are conversion-only, and the extractor reads EFFPURGE.BIN to bind each package. Runtime effect keys are still package numbers 1-255 (D26 names them by effect id in actions and scripts). | #216 | Effects by id with typed definitions and named native behaviors; no P bytes, purge tables, plugin addresses or sectors between the loader and playback, and no package-number limit on native effects. |
| EC-04-T-SYD | Not a whole SYD-file rebuild: `BuildRecipeBook` calls `DenseWorkshopTables` and retains byte-valued results/material matrices and legacy-indexed equipment records. SQLite compilation does not retire this layout bridge. | #499, #542 | Semantic-ID recipe rules/lookups and item definitions/instances. Results are not limited to byte IDs; directed behavior remains exact without the SYD matrix layout. |
| EC-04-T-ACTION | `Battle::BuildActionTable` (called by `LoadCatalogBackedGlobals` from `LoadModuleData`) rebuilds the 256 fifty-two-byte `ActionDefinition` bitfield records that about 110 references in 62 files still read; names, ids and categories stay within the original field widths. | #499, #542 | Battle code reads `Content::ActionRule` directly: named kinds, categories by identity, hits as rules, no 256-entry or four-bit-category limit. Mediator and top-level effect ids become named effect definitions. |

Partial typed adoptions that do **not** retire any row above:

- **Bestiary (#499/#500):** the Gazette builds an owned encyclopedia session from immutable SQLite definitions and the
  shared native text catalog instead of parsing `SMALL/MON.BIN`; original reconstruction stays offline. The 72
  out-of-list records are provenance, not invented enemies; native-only entries have explicit identity, preview and
  unlock policies. The preview-table index, BATTLE defeat/cursor storage and model/actor loading remain
  #199/#200/#203/#55 dependencies, and native glyphs still use the isolated page/packet backend (ASSET_PIPELINE §4.3/§5.2).
- **Native text (#54/#500):** the file-picker status/notice and Yes/No consent slice consumes semantic IDs, owned
  Unicode/control tokens, font metrics and layout, with no runtime encoded footer or choice offsets. Only MCMAN entries
  36/37 and the TITLE G02022 base English font image/metrics are imported; room summaries and other encoded menus are
  unchanged, and scaled glyph quads still use the isolated page/palette/packet backend. Not EC-01/EC-04, #54, #500,
  #498 or whole-module/font-source retirement (ASSET_PIPELINE §5.1).
- **G01905 materials (#499):** raw module-data storage and address mapping are removed; the workshop reads
  `MaterialCatalog` definitions from the layered SQLite cache with no runtime material encoder. Native modifiers are
  signed 32-bit and sums signed 64-bit; native inventory instances retain the checked signed-width result.
  The eight-kind compatibility map remains an explicit #542 constraint (unsupported kinds refuse, not truncate).
  Reserved bytes and exact reconstruction
  exist only in the offline importer. Does not retire EC-04-T-SYD (ASSET_PIPELINE section 4.2).
- **G01916/G01917 learning thresholds (#499):** semantic Break Art and battle-ability thresholds feed the battle/menu
  readers through the layered SQLite `LearningCatalog`; raw arrays, module copies and address bindings are removed.
  Native int32 thresholds may exceed uint16 progress storage; missing definitions refuse, and unrepresentable weapon
  credit refuses without marking or wrapping. #183 timing banking is unchanged; action/category adapters, mutable
  progress/saves and general definitions remain #499/#542 scope (ASSET_PIPELINE §4.4).
- **G01904 actions (#499):** the 256 action records are authored as a named `Content::ActionCatalog` (name, kind,
  category identity, behavior flags, one row per hit) and the raw module-data entry is gone, but
  `LoadCatalogBackedGlobals` still fills `Battle::actionDefinitions` through `BuildActionTable` (EC-04-T-ACTION), so
  G01904's readers, their byte-width limits and #542 remain. Hits name their battle effect slot and actions their
  effect by effect id (ASSET_PIPELINE §4.7), but the rebuilt records still carry the package number in a byte.

For every row, retirement requires:
1. Trace and migrate producers, consumers, callbacks, persistence and cleanup to
   the typed destination; remove the runtime encoder/layout adapter and its
   source-format validation requirement.
2. Keep exact reconstruction of **imported originals** in offline converter
   tests. Those tests remain mandatory and are not weakened by native adoption.
3. Exercise a native authoring case beyond the old format's representational
   limit through the actual consumer. Keep separately documented gameplay
   policies, not accidental byte/count limits.
4. Verify behavior/lifecycle with the format issue's real gameplay and
   reference requirements; publish exact-revision CI and mark the row retired
   only when the migrated path has no remaining bridge consumers.

Caching these adapters, their validation or their derived tables is a launch
optimization only. It cannot satisfy a retirement gate or make legacy source
files a permanent requirement of the shipping native-data tree.
