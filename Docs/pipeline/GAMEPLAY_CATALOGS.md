# Asset Pipeline: gameplay catalogs

[Asset pipeline index](../ASSET_PIPELINE.md)

The shared catalog conventions (commands, `display_name`, schemas, import provenance, layered SQLite/cache,
refusal) are in §4 ([OUTPUT_AND_TABLES.md](OUTPUT_AND_TABLES.md)); each section below states only its own rules.

### 4.3 Native encyclopedia definitions (#499/#500)

`VS.Extract bestiary <datadir>` imports `SMALL\MON.BIN` into `catalogs\enemies\bestiary.csv`
([schema](../../Native/Content/schemas/catalogs/enemies/bestiary.schema.json)). `bestiary.*` IDs identify
encyclopedia entries, **not spawned enemies**. `name` and `description` are IDs in the shared native text
catalog (§5.2). The layered SQLite compiler owns validation and immutable runtime records.

- **Records:** the file holds 150 44-byte records and a 150-entry description offset table. Only records
  **0..77** enter the original list, selection and previous/next navigation; the detail viewer can only select
  those. The other **72 records are out-of-list provenance**, not enemy definitions: their zero fields,
  Japanese-name bytes and empty descriptions are kept without assigned meaning. `catalogs\enemies\import\bestiary.json`
  retains all 150 records and description extents, including initial UI values, reserved/name-suffix bytes and padding.
- **Rules beyond the schema:** `legacy_id` is the visible record 0..77, or -1 for native-only entries.
  `display_order` is dense in the resulting list; the three-digit view admits at most 999 entries.
  `preview_archetype` names the archetype whose model the Gazette previews, one of the 79 MENU9's preview table
  loads (`Content\EnemyPreviews.hpp`); it is not an actor/species identity, and #200/#55 own previewing any
  archetype. Its legacy numeric alias (old trees' `preview_table_index`, which `VS.Extract authoring` renames) is that
  table's index, which also selects the entry's palette flag. Indices the table gives no archetype of their own
  would only repeat the default (code 0's), so the catalog refuses them. The
  `defeated-kind-range` unlock tests any saved defeat bit in `[first_defeated_kind, first + count)`; those are
  **enemy kinds**, numbered as enemy-kinds `legacy_id` (a spawn copies its zone template's kind into the actor, and a
  defeat sets that kind's bit when it is below 256), not MON record numbers or preview indices. A range may cover kinds
  no zone template uses. `VS.Extract authoring` renames the earlier `first_defeated_subtype`,
  `defeated_subtype_count` and `defeated-subtype-range` spellings.
  `always` exposes a native information entry with both range fields zero. Neither policy writes progress or
  implies a spawn.
- **Sources:** upstream MENU9 `238.c` (definitions 372, unlock 1921, list 1977, detail 2074), preview `592C.c`
  (table 28) and BATTLE `146C.c` (kind copy `func_80076F24`, defeat-bit producer 1437). Extending actor identities or the persistent defeat
  model remains #199/#200/#203, not an inferred field meaning.
- **Ownership:** the Gazette owns its snapshot, selection/highlight/link state and native layouts separately from
  the definitions; cancel, re-entry, MENU9 replacement, cold-session and pre-heap boundaries release them. Native
  cursor/link indices are not bytes; the old BATTLE byte cursor is a limited compatibility bookmark. Native text has
  no 28-byte name limit. List text uses a 220-pixel content box and a wider background; the viewer gives the name its
  own lower-left position. These view bounds and the eight-row/999-entry policy are deliberate, not container limits.
- **Reruns and refusals:** normal imports preserve authored CSV/text and foreign text contributors;
  `bestiary --force` reimports only this family, not save prompts or neighboring tables. Missing definitions, bad
  references, invalid ranges or layouts refuse entry rather than falling back to a legacy read.

Open work: #500 (model preview, actor assets, progress storage and the GPU page/packet backend are tracked dependencies).

### 4.4 Native learning requirements (#499)

`VS.Extract learning <datadir>` imports two immutable tables. `learning-csv` v1 owns `catalog.battle.learning`:
`catalogs\battle\break-art-learning.csv`, `battle-ability-learning.csv`
([schema](../../Native/Content/schemas/catalogs/battle/break-art-learning.schema.json),
[schema](../../Native/Content/schemas/catalogs/battle/battle-ability-learning.schema.json)) and
`catalogs\battle\import\learning.json`. Layers publish checked `Content::LearningCatalog` definitions; the battle
and both menu readers use them directly, with no reconstructed halfword table, module copy or address binding.

| Table | Identity and meaningful order | Editable quantity |
|---|---|---|
| `break-art-learning.csv` | `learning.whistle-sting`, etc.; named weapon category, `first`..`fourth` tier, semantic `action.*` identity | `required_weapon_kills`: cumulative qualifying kills in that category, **not** an incremental price |
| `battle-ability-learning.csv` | `learning.first-battle-ability-choice`, etc.; `choice_order` 1..22 is the next opportunity to choose an unlearned chain/defense ability, **not** an action ID | `required_ability_points`: cumulative successful offensive/defensive timing credit, despite the retained save name `total_kills` |

- **Categories:** bare hands, dagger, sword, great sword, axe/mace, great axe, staff, heavy mace, polearm and
  crossbow, reusing `GameplayDomains.hpp`'s blade-category domain with only category zero renamed. The schema's
  enum codes adapt the retained equipment/progress indices. Equipment category 10 maps modulo 10 to **bare hands**,
  not material `none`; the zero equipment alias normalizes to category 10 for the action and notification name
  while reading progress category zero. Action codes 184..219 belong to weapon categories 1..9; 220..223 are the
  four bare-hands arts. Action references, category/tier and identities must agree.
- **Refusals:** unsupported identities, missing definitions, duplicate keys/orders, bad values and mismatched
  references refuse publication with file/row/column diagnostics. Break Art action references resolve through
  `ActionCatalog`; the action identity is not a learning-row number or original action number. Remaining fixed
  action/category compatibility consumers are #647 work; no numeric action slots are invented.
- **Thresholds:** nonnegative signed 32-bit native quantities, including values above 65535. No monotonic rule:
  production checks the next tier, so a lower later threshold can become eligible immediately. Both next-points
  displays use safe decimal arithmetic and `max(0, requirement-progress)`; more than five remaining digits use one
  right-aligned `NEXT <value>PT` run instead of the original label/value slots (stock positioning unchanged).
- **Progress stays separate:** mutable kills, learned counts, chosen actions, notification phases and saves. Action
  unlock state is a native set of semantic identities, separate from both `LearningCatalog` and immutable
  `ActionRule` definitions. Native snapshots persist identities and upgrade legacy numeric lists through the action
  catalog. The PS1 memory-card bitmap is encoded/decoded by an explicit codec: original numbers map to identities,
  and export refuses a learned action without an original number. The old action-bit array/table remains a
  compatibility projection, not the native state source. #183's owner policy still banks successful ability timing,
  including lethal hits and pending rewards, saturating at 65535; only a qualifying death starts learning. A
  weapon-kill award the uint16 counter cannot hold is refused and rolls back its kill-counted mark; it does not
  truncate the threshold or add a clamp. Changing persistent progress width is separate work. Threshold edits are
  authored content, not earned progress.
- **Original extent:** `src/SLUS_010.40/main.c:722,735,751,755` and the executable agree on 80 requirement bytes at
  `0x405E4`, 40 unused `artsActionIds` bytes at `0x40634`, 44 requirement bytes at `0x4065C`, then 256
  `actorExtraShp` bytes at `0x40688` (the old G01916/G01917 extents wrongly included the gaps). Only **40 plus 22
  requirements** become definitions. Original CSV snapshots and the two neighboring byte arrays reload independently
  of edits and reconstruct all 420 bytes **offline**. G01918's actor-shape consumer is unmigrated; the placeholder
  actor's name no longer reads a fake threshold tail (native padding is zero, original bytes stay offline).
- **Reruns:** edited files and timestamps survive; missing owned schemas are repaired without replacing owned CSVs.
  Foreign output files are refused even with `--force`; a changed source requires explicit force before replacing
  owned content. Material, bestiary, text/font, FAR and save assets keep their ownership.

### 4.5 Native status rules and shared timing (#499)

`VS.Extract status <datadir>` imports **only G01906**, the 32 sixteen-byte records at SLUS offset `0x3F6CC`, as
bundle `status-csv` (`catalog.battle.status`):

- `catalogs\battle\status-rules.csv` ([schema](../../Native/Content/schemas/catalogs/battle/status-rules.schema.json)):
  semantic rule IDs and named `effect_channels`, `replaces`, `blocked_by` sets.
- `catalogs\battle\status-timings.csv` ([schema](../../Native/Content/schemas/catalogs/battle/status-timings.schema.json)):
  six named shared duration/pulse roles.
- The schemas define named flag members with explicit original bit mappings and must equal the generated schemas
  (a test compares them). Sets use `|`, or `none`; numeric masks, unnamed bits, duplicate members and unknown names
  are not native authoring syntax.
- `catalogs\battle\import\status.json` keeps **every word of every original record**, including unused/duplicate durations.

Timing is measured in **eligible status updates**, not seconds: the vitals loop calls the status updater at counter
multiples of 60, only for an eligible living actor. AI estimates the same poison/regeneration intervals when planning.

| Authored role | Actual state affected | Original source |
|---|---|---|
| `timing.attribute-modifiers` | Strength, Intelligence and Agility up/down share timer 0 | Row 5 duration low byte |
| `timing.movement-modifiers` | Quicken and impaired legs share timer 1; recovered legs can clear earlier | Row 11 duration low byte |
| `timing.equipment-and-elements` | Equipment up/down and all eight elemental enchantments share timer 2 | Row 19 duration low byte |
| `timing.paralysis-and-numbness` | Separate timers 3/4, both initialized from this one definition | Row 13 duration low byte |
| `timing.poison-pulse` | HP pulse timer 5; poison wins if both effects are present | Row 14 interval |
| `timing.regeneration-pulse` | Same HP pulse timer 5, not a separate regeneration timer | Row 17 interval |

The other row durations are **not independently effective**: equipment-up/element durations and numbness's own
row duration are preserved offline, not offered as per-rule controls. The retained actor/save timers are bytes:
definitions above 255 refuse; zero duration means no expiry countdown; HP pulse intervals must be positive.
Original AI reads the full interval halfword but lifecycle uses its low byte; non-stock originals where these
disagree reconstruct offline but refuse native adoption (no silent narrowing or new actor sidecar).

The last three bits were resolved by **consumers and producers**, not position:

- 29 is **Analyze**. Original `func_80083D7C` queues it and independently marks the target analyzed on execution,
  even if the rule has no effect.
- 30 is the **instant-defeat channel** checked by the undead/living prerequisites and removed by the effect that
  requests all current HP. It is not a timed “Spirit Drain” ailment.
- 31 is **spell immunity**, not a reserved flag. Enemy initialization copies this resistance bit into active
  statuses; `doesAttackHit` zeroes a spell's threshold and `func_80085390` suppresses spell dispatch. No fixed
  original `applyStatus(31)` caller exists. The retained rule record does not author enemy spawn resistance.

Sources: pinned decomp `c9a869b8919efc561894fb6a851b300791553bd3` `main.c:524`, `BATTLE/BATTLE.PRG/146C.c:6085`,
`:10072`, `:10429`, `:11129`, `:12287`, `:12432`, `:12858`, `:13697`, `:14243`, `:14565` and `74088.c:591`,
checked against the original binary. Legacy callback names containing “Banish” remain call-boundary names; they
do not define the catalog's meaning.

Definitions are independent of mutable actor statuses/timers and module resets. G01906's module copy/address/storage
is removed; neighboring globals are unchanged. This is **not** action, enemy-resistance, actor/save-width or
whole-executable adoption.

### 4.6 Native action categories (#499)

`VS.Extract action-categories <datadir>` imports the sixteen category records BATTLE.PRG stores as five parallel
byte tables (needs-selection `0x7F984`, area `0x7F994`, includes-user `0x7F9B4`, body-part `0x7F9C4`, target-kind
masks `0x7F9D4`; the sixteen bytes at `0x7F9A4` are zero padding). Bundle `action-category-csv`
(`catalog.battle.action-categories`) writes `catalogs\battle\action-categories.csv` with `action-category.<slug>`
rows. Columns, enums and flag bits are in
[action-categories.schema.json](../../Native/Content/schemas/catalogs/battle/action-categories.schema.json); the
committed schema must equal the generated one. `target_kinds` is a `|` set (or `none`) matched against each candidate
actor's kind (`Battle/Targeting.cpp` `IsTargetCandidate`). `leader` is Ashley. `neutral` is actor 1 and a room spawn
whose placement flags & 3 is 0. `hostile` is a spawn placed with its weapon drawn (1), and `peaceful` is a follower
(2 or 3). A non-player actor moves between those two when it draws or sheathes its weapon (`SetActorBattleMode`) or an
event sets it hostile (`SetActorHostile`). No shipped category targets `peaceful`. `object` is an auxiliary (gimmick)
actor (`CreateAuxiliaryActor`). No native code gives an actor the `cloudstone` kind. `chest` adds the room's treasure
chests.

`catalogs\battle\import\action-categories.json` holds the five original bytes of every record. The importer refuses
a source whose padding bytes are not zero or whose mask uses the unnamed `0x40` bit, and authoring cannot spell either.

Targeting, camera and results use `RequireLiveActionCategory`, which logs and aborts on missing data.
G00019..G00023 and their bindings are removed.

Keep the sixteen imported IDs. Edits change their targeting rules, not their AI, preview, damage or equipment
policies. Add `action-category.<slug>` rows for new categories and reference them by ID (§4.7). Chosen targets
use the corresponding actor, limb or ground-area policy; `single,no,limb` with `object` also permits objects.
Automatic targets support area limbs or `single,no,actor` with `none` or `cloudstone`. New IDs retain their
own masks and cannot be exported as original slots (#647).

### 4.7 Native actions (#499)

`VS.Extract actions <datadir>` imports G01904 (256 x 52 bytes at SLUS offset `0x3C1DC`).
Bundle `action-csv` (`catalog.battle.actions`) requires published action categories. See
[actions.schema.json](../../Native/Content/schemas/catalogs/battle/actions.schema.json) and
[action-hits.schema.json](../../Native/Content/schemas/catalogs/battle/action-hits.schema.json); the committed copies
must equal the generated ones. Numeric spellings of an enum are accepted as legacy aliases and read back as the name.
A renamed value's earlier spelling, listed under the column's `legacy_values`, is accepted the same way.
Rules beyond the schemas:

- `catalogs\battle\actions.csv`: one row per action. `id` is `action.<slug>` from the in-game name, with `-2`, `-3`
  after a repeated name and `untitled-NNN` for placeholder records. `name` allows only the `{level}` markup.
  `legacy_id`, when present, is an original-number import/export mapping, not the runtime identity. Legacy numeric
  event references resolve through the action catalog; native event scripts may name the action identity directly.
  `category` references an `action-category.<slug>`. `cost` accepts 0..2147483647 independently of
  affordability. `recovery_delay` accepts 0..65535; 255 selects weapon delay. Both export only as bytes.
  Recovery uses a 32-bit timer; card export refuses values above 65535.
  `behavior` is a `|` set of the twelve named AI bits plus `menu-action`, `hits-first-obstruction` and
  `starts-unlocked` (or `none`); [§4.7.2](ACTION_HITS.md#472-action-behavior-flags-520) defines each. The `range_*`
  and `area_*` columns describe the range and area volumes; [§4.7.3](ACTION_HITS.md#473-action-volumes-520) gives
  their shapes and placement. `effect_package` names the effect a `menu-action` action plays by effect id
  (`effect.rend` is `effects\rend.json`, [§6.11](EFFECTS.md)) or `none`; an id the effect packages do not publish is
  refused, naming it. Effects are shared freely, and a trap panel plays the package numbered like its action whatever
  the column says.
- `catalogs\battle\action-hits.csv`: one row per hit, keyed by `action` and zero-based `slot` (`first`, `second`,
  2, 3, ...). `stat_factor` is a multiplier, not an index: the native hit and its calculators
  accept 0-255. Only the packed import word restricts it to five bits (0-31); larger values cannot be exported
  to that layout. Export also refuses extra hits. An all-zero row is refused. `effect`
  names a native `HitEffect`: `apply-*` and `cure-*` add or remove that status,
  `recover-hp-on-*` heal only when the answered hit matches, the `mark-success-N` slots behave alike, and the
  `unused-N` slots, empty in the original, are refused at run time. What every value does, with the formulas, is in
  [§4.7.1](ACTION_HITS.md#471-action-hit-values-520). `VS.Extract authoring` spells numeric codes and earlier names
  in an existing tree by their current name, renames the earlier `effect_id` header to `effect_package`, respells an
  `effect_package` package number or asset id (`asset.effect.e060.p`) as its effect id and refreshes both schemas.
- `catalogs\battle\import\actions.json` holds the bits the catalog does not keep: the four unread AI bits, the
  reserved flag nibble, the reserved word and the bytes after each name's terminator. The importer refuses a source
  whose hit codes have no name (effects 70-127, prerequisite codes 40-63, stat calculators 27-63).
  Offline reconstruction rejects extra native actions, fields that would be truncated and explicit hits that
  would encode as the absent-hit word. It never silently drops an authored row.

**Runtime:** battle reads immutable `ActionRule` rows and refuses missing rules. `DataStore` checks effects
on open. Presentation resolves IDs beyond package 255; only `none` yields zero. Legacy export refuses them
above 255.
`LoadCatalogBackedGlobals` refuses a store without a published action catalog. Mutable unlocks and
learning references use semantic action identities; the original unlock bits exist only in the memory-card codec.

Spell cost text, physical damage and presentation use the full runtime action index. Native spells use the
cast sequence; native player Break Arts select the weapon model by their equipped family's learning tier.
Native-only actions do not inherit critical rolls or shield-gem bonuses by wrapping to a stock action number.
AI planning keeps full indices in actor selections and target/action exclusions. Physical base attacks use
the normal hit scripts by impact kind, not the action's runtime index or primary package. Other original
attacks keep their secondary script mapping. `MediatorFor` binds hit effects without G00032 or module
relocation. Equivalent effects and prerequisites retain distinct names. Pending equipment changes use signed
32-bit stat values; drain reads unsigned PP, and recovery caps before storing the item's 16-bit value (#647).
