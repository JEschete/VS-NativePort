# Asset Pipeline: text and fonts

[Asset pipeline index](../ASSET_PIPELINE.md)

## 5. Tier 2: text and fonts

- **Strings:** every string the game shows (exe, MENU `ITEMNAME/ITEMHELP`, `SMALL\HELP*.HF0/HF1`, `MCDATA`, event text in `EVT`, menu labels) is decoded from the VS character table to UTF-8 and stored once in `text\strings.en.json` as `{ "id": "text", ... }`.
- **IDs** follow the owner prefix: `text.item.blade.scramasax.name`, `text.event.forest-witnesses.question-the-stench`, `text.setup.repair.complete`. Wording changes do not rename a role.
- **Inline controls** include `{confirm}`, `{btn:circle}`, newline and named values. Different consumers accept different operations; see the [strings schema](../../Native/Content/schemas/strings.schema.json).
- **Fonts:** `GameGlyphIdentity` supplies the Unicode and named-symbol map shared by the offline codec and `VariableFontCell`. Glyph images and metrics are independent of line storage.
- **Localization (target):** Phase 2 adds `strings.<lang>.json` overlays. The complete string catalog/schema/codec must exist before claiming this structure is ready.

**Offline text codec (#500):** `Content/GameTextCodec.hpp` provides strict reversible English glyphs, escaped
literal braces (`{{`, `}}`), named symbol/button glyphs, newline, `{page}`, `{confirm}` and `{spacing:N}`.
Spacing uses the renderer's nominal units: -16..-1 encode F0..FF, while 0..239 keep their positive values.
E6 waits for controller confirmation; it is not a fixed-duration `{wait:30}`. The parameterized import vocabulary is:

| Markup | Original meaning |
| --- | --- |
| `{glyph-cost:N}` | F8: cost subtracted from the progressive reveal budget for each glyph (0 disables chunking), not a literal frame duration. |
| `{sound-selector:N}` | F9: selector in the text sound bank, played when the rendered chunk count changes; 0 is silent. |
| `{speaker-pause:N}` | FC: negate the speaker pause counter only when it was positive; the drawer subsequently advances it. This is not a whole-dialogue wait. |
| `{font:base}`, `{font:alternate}` | FB 6/5: select the base or alternate bank of `font.ui.variable`. These describe bank identity, not an invented typeface/style. |
| `{justify:toggle}` | FB 4: toggle line centering. |
| `{down:N}` | FB high five bits: move down by N nominal font units. Its ignored low three bits live in `DecodedGameText::ignored_font_bits`, not authoring text. |
| `{palette:slot=N,bank=current}` | FB 0..3: select a slot while retaining the current palette bank. |
| `{palette:slot=3,bank=upper}` | FB 7: select upper-bank slot 3. Other forced-bank combinations have no such legacy encoding. |
| `{decimal:arg=N,digits=auto}`, `{hex:arg=N,digits=D}` | FE/FD: explicit integer argument slot and significant/fixed digit count. Both formats accept either digit mode. Original large-count arithmetic remains the import consumer's behavior, not a promise of arbitrary-width numeric formatting. |
| `{string:arg=N}` | FF: insert one of the ten bound string arguments. Argument roles must be named by each future catalog's call-site bindings, not inferred here. |

The mapping follows upstream `src/BATTLE/BATTLE.PRG/5BF94.c`: `vs_battle_printf` (991), `printVariableWidthFont`
(1253) and `printFixedWidthFont` (1644). The byte-sized limits apply only to offline legacy reconstruction; this
codec must not become a runtime string-table repacker or constrain native string/layout definitions.
Unimplemented controls and unmapped glyphs fail with the string identity and byte position.

The decoder reports the exact consumed prefix through E7. Callers keep the remaining bytes as import provenance,
not text; an all-zero fixed slot is an empty import record, not a fabricated terminated string. Informational
labels reuse the same glyph map while keeping visible unknown-code markers. `EncodeGameText(decoded, id)` preserves
the ignored font bits; the markup-only overload emits canonical zero bits. Invalid, duplicate, stale or unused
provenance offsets fail explicitly instead of changing unrelated text.

The English codec does not assign a glyph to `F6 EF`. The MCMAN and teleport importers
restore those ignored pairs only in their numbered placeholders; they are not authoring controls.

#### Progressive dialogue

`text.event.*` values use `ParseDialogText`, not the instant label parser.
The [event role map](../../Native/Tools/Extract/include/Extract/EventTextRoles.hpp)
binds the original source order to scene and utterance or menu-destination IDs.
`show_dialog_text` selects the role. Use `{spacing:N}` for horizontal pixels
(-4096..4096), `{down:N}` for vertical pixels (0..4096), `{justify:toggle}`,
`{page}`, `{confirm}`, the two font selections, current-bank palette slots
and the glyph, speaker and sound controls above. The renderer measures the
unbanked cell widths for centering, even when drawing the alternate bank.

Event 59's `set_dialog_integer` instructions bind flags 162, 161 and 160 to
minutes, seconds and frames respectively (`SceneTimer.hpp` and `SceneTimer.cpp`).
Use `{decimal:minutes,digits=2}` and the corresponding `seconds` and `frames`
roles. These values are movable; the original argument numbers are not authoring keys.

Some debug labels contain no translatable glyph. A `{reveal-gap:advance=N,measure=M}`
spends one reveal step, advances N pixels and contributes M pixels to centering.
The alternate cell is transparent or outside the drawn bank. No Japanese reading is
assumed. The three drawers skip ED-F7 pairs; the original width reader skips just
the leading byte below F8. A glyph-valued operand affecting a centered line is
therefore `{measure:N}` (width only). Other ignored pairs stay in import provenance.

### 5.1 Native file-picker prompt adoption (#54/#500)

`VS.Extract text <datadir>` (also full extraction) publishes the save import, font and image outputs
(`text.ui.save`, `font.ui.save`, `image.ui.save-font`) and contributes to the shared `text.catalog.en` output.
Unchanged sources keep authored files; `--force` replaces only this contributor's strings.

- `text\strings.en.json` includes native-owned status/notice/operation messages and two imported MCMAN choices,
  `text.save.choice.yes/no`. These are MCMAN entries **36 and 37** (halfword offsets **779 and 782**); their
  exact decoded markup/consumed extent stays in `text\save-text.import.json`, and leading spacing is a view-layout
  concern. The [save-screen contributor](SAVE_SCREEN_ASSETS.md) imports all 137 original roles separately.
- `text\save.font.json` names `font.ui.save` and the shared `image.ui.save-font` image. Its glyph keys are Unicode
  scalars or named symbols, with atlas-pixel rectangles, advances and line height. The offline importer reuses
  `GameTextCodec`'s glyph facts, not a second runtime byte map.
- `textures\ui\save-font.png` plus `.image.json` preserve the 4-bit first English bank of TITLE's G02022 font:
  **13,824 bytes at 0x46B68**, plus eight 16-word palette rows starting at **0x54A68**. Save prompts continue
  using the first row. The importer preserves all eight rows, while the current native text drawer exposes slots
  0-3. The manual uses the battle variable font and the information palette bank.
  The [system images](IMAGES.md) own the battle interface's independent pages. The HUD has
  [its own compact font](FORMAT_MAP.md#compact-hud-font).

Schemas are [strings.schema.json](../../Native/Content/schemas/strings.schema.json) and
[font.schema.json](../../Native/Content/schemas/font.schema.json). Runtime `NativeText` parses Unicode and typed
newline, named-button/symbol, `{spacing:N}`, `{palette:slot=N,bank=current}` and `{value:role}` tokens; instant
labels do **not** implement progressive dialogue controls. Unknown controls, duplicate JSON members/IDs, invalid
Unicode, absent references/glyphs/palettes and overflow fail explicitly. Literal braces are `{{` and `}}`. Typed
argument values are strings or signed 64-bit integers, not
byte-sized import slots. String arguments are never parsed as markup; external CR/LF/tab become spaces.
Explicit spacing is an unsigned 32-bit advance in unscaled pixels, independent of font space-glyph metrics.
It contributes to measured width, separates words and scales with the text; layout refuses overflow.
This preserves trailing spacing in imported unarmed-equipment labels without inventing glyphs or items.

#### Menu and dialogue advances (#498)

`VS.Extract variable-font <datadir>` after `system-images` imports `font.ui.variable` at
`text\fonts\variable.font.json` ([schema](../../Native/Content/schemas/variable-font.schema.json)).
Full extraction runs both. An ordinary rerun validates and keeps edits. Back up authored files
before forcing a new import. Edit `glyphs` by literal character or symbol, for example
`glyphs["1"].alternate`. Each value is the pen advance in pixels (1-4096), not the width
of the ink. Both banks use 12x12 cells in `image.system.primary-font`; space advances
six pixels without drawing. `continuation` lists the three wait indicator frames in animation
order. A zero alternate advance is valid for a blank indicator cell.

The two grids have 189 cells each. Blank slots 107-133 within each bank keep their original
six- and twelve-pixel steps for raw event codes. They have no English character identities.
The last alternate indicator has zero advance; the next two bytes are padding. The framebuffer
blend ramp is not a third bank. The game and Combat Lab own immutable advances for the session;
the original byte projection is an offline check only. The [title and Data file lists](SAVE_SCREEN_ASSETS.md)
use independent definitions, not these battle advances.

The `catalog-layers.json` ordered roots can supply partial `text\strings.en.json` overlays (same font, explicit
scale and string map). The data store validates into owned typed content before publication. Each native
file-picker entry owns its content/layout snapshot; cancel, completion, reset, reconfiguration and shutdown release
it. The file-picker policy emits semantic status IDs, never an encoded footer. Default No, backup/invalid-data
cautions and the existing frame-delayed operations remain. The Yes/No choices and status share the native
rendering path. Legacy room summaries, breadcrumb labels, button legend and artwork are outside this slice.

Layout is independent of Game font globals: authored scale 0.5–4, measured Latin/symbol word wrapping and explicit
newlines, scalar emergency wrapping, and explicit pixel-box overflow refusal (no truncation or silent shrink). The
file view admits only content that fits its 304×30 status box and 100×16 choice boxes; these are view constraints,
not 24/48-byte string limits. The unchanged button legend moves to the top margin, leaving two full status lines
inside the file screen's 224-pixel drawing area. The existing Caution bitmap is redrawn after the third card, which
formerly covered its top three rows; this preserves the heading and is not an image-conversion claim. This is not
full Unicode shaping/UAX #14 conformance or a WCAG claim. Design references:
[Unicode line breaking](https://www.unicode.org/reports/tr14/) and
[text resizing without loss](https://www.w3.org/TR/WCAG22/#resize-text).

The checked backend renders native glyph rectangles as scaled textured quads. It temporarily binds the owned PNG
to the existing page/palette and restores both immediately after drawing. GPU packet/page-image rendering is
explicit EC-01/EC-04 debt, **not** full font or compatibility retirement. Migrated prompts use no runtime
UTF-8-to-legacy string/container reconstruction.

The [Save picker](https://github.com/JEschete/VS-NativePort/issues/54#issuecomment-7227396323) and
[indexed tables, equipment, manual pages and dialogue](https://github.com/JEschete/VS-NativePort/issues/500)
share one catalog.

### 5.2 Shared catalog ownership and encyclopedia text

Item names also contribute to the shared catalog through
[the native item definition contract](ITEM_DEFINITIONS.md#412-native-item-identities-499)
(#499). [Catalog labels and help](ITEM_DEFINITIONS.md) use the ordered native field target (#648).

#### Battle and menu text (#500)

Run `VS.Extract battle-notices <datadir>` after `text`. The `battle-notices` contributor owns
`text.battle.notice.*` in the shared catalog. The [role definitions](../../Native/Content/include/Content/BattleNotices.hpp)
follow the targeting, chest and locked-room branches. Equal wording does not alias chest and door
or key and sigil messages. Each page is instant and centered. `no-targets` starts seven pixels lower.
`door.sigil-unlocked` waits for confirmation before `door.sigil-consumed`.

Move `{value:item}` anywhere on a page that takes a name, exactly once. The typed binder inserts
the original name tokens, including spacing, without parsing their text as markup. The
`text.battle.notices` output owns only `text\battle-notices.import.json`: original offsets and
post-terminator trailers for offline reconstruction. It does not own a second item-name table.
The lock's imported item number resolves a key or sigil definition. The box grows for wrapped
lines (up to 14 rows); timeout starts after the last page. Targeting closes under player input.

`text.battle.menu.*` titles follow command order; reasons follow `RestrictionFlagsOf`
bit priority, with two reserved blanks. The disabled caution takes `{value:reason}`.
Its instant prefix and overlapping first gradient color are independent of edits.
Action and mastery templates take `{value:action}` including level symbols. None,
weapon PP and base attack are empty but retain their timing. Layouts survive catalog
reload; the old module pointer is accepted only for checked cleanup.

Re-run `battle-notices` and then `VS.Extract menu-text <datadir>` without `--force`.
The [target summary](../../Native/Content/include/Content/TargetText.hpp) takes `name`,
`detail`, `policy`, `damage`, `affinity`, `class` once each as `{value:role}`. HP/MP
details take `amount` and `chance` (percent); status takes `status` and `chance`.
`DescribeTarget` selects the policy and `FirstTargetStatusText` the removed effect.
Both rows center by pen advance. The English blocker field draws nothing; the exact
ignored pairs stay offline. [Status](../../Native/Content/include/Content/StatusText.hpp)
uses `text.menu.status.*` for stat, defense, equipment and effect text. Its limb
template takes `limb` and `condition`, selected by `LiveLimbCondition`. Both views
own layouts, not pointers into the original programs.

See [menu text roles](MENU_TEXT.md) for the indexed menu families.

#### Shared publication

`PrepareTextContributions` merges owners into `text.catalog.en` (`text-catalog-json`),
the only writer of `text\strings.en.json`. The offline `text\strings.import.json`
records hashes and owned IDs, not another string store. Unchanged values preserve
the file's formatting and timestamp. Force applies only to the contributing family.
Duplicate owners, ID collisions, unsupported controls and conflicting hashes fail
before publication. Sorted dependencies are unique and retain the primary source
([#578](https://github.com/JEschete/VS-NativePort/issues/578)).
An owner supplies a primary source and a sorted `TextContribution::dependencies`
list covering its other consumed sources. Ownership metadata
`vs.text-contributions` version 2 stores their paths/hashes alongside its IDs;
an omitted dependency list means empty. The reader accepts version-1 primary-only
owners and upgrades metadata without replacing unchanged authored strings.
Native `vs.strings` and `text-catalog-json` registration remain version 1: neither
the runtime string format nor the manifest dependency format changed.

Changed, added or removed dependencies refresh that owner's generated strings
under the existing changed-source policy. Unchanged complete source sets retain
authored bytes/timestamps. Empty paths, malformed hashes, repeated/unsorted
dependencies and a repeated primary source fail; a source shared by owners is
registered once and must have the same hash everywhere. Updating a shared source
requires preparing all affected owners together, not silently changing a retained
owner's claim. Registration includes dependencies of retained owners. The runtime
source-verification gate rejects changed or missing physical dependencies.

The prepared result exposes the complete base catalog, including retained
authored text even when no file changes.
`PreviewNativeTextAssets` validates that pending catalog against the registered
font/image and current text layers without loading or publishing the old text
catalog. The converter must publish text and its dependent tables transactionally.
Save-text and bestiary conversion use `PublishPreparedBatches` to include their
prepared files, shared catalog/ownership files and manifest in one bounded
rollback batch ([#577](https://github.com/JEschete/VS-NativePort/issues/577)).
An invalid or unreplaceable manifest leaves previous files intact. This does not
provide crash recovery or atomic visibility to concurrent readers.

The encyclopedia contributes the 78 names, 78 descriptions and two native-owned locked-entry labels. Its names'
proven leading `{spacing:14}` is view indentation (the original detail view skips those two bytes). Only observed
inter-word `{spacing:6}` becomes a space, whose default native advance is six units; other spacing fails instead of
being guessed. Exact original markup and suffix bytes remain in the bestiary import provenance. The descriptions use
plain English glyphs and newline; no progressive control or runtime re-encoding is needed.

`VS.Extract help-pages <datadir>` also imports the Quick Manual list from MENUE.PRG when present.
Run it once to upgrade a root that already has the pages. `text.menu.manual.<topic>.name`
and `.description` use the same topic slugs as the page documents. Names must fit a single
logical row (long labels scroll); descriptions may use a second line. Neither accepts unbound
roles. The `manual-topics` contributor owns these IDs independently of the page lines. The
source hash and IDs live in `strings.import.json`; the halfword index and EB alignment are
reconstructed only by the offline importer ([#500](https://github.com/JEschete/VS-NativePort/issues/500)).

The manual's 14 help pages ([#212](https://github.com/JEschete/VS-NativePort/issues/212)) contribute one ID per
non-empty HF0 line, `text.ui.help.<topic>.line-NNN`, decoded by `DecodeGameText`. `NNN` is the zero-based
layout row within the named topic, including blank rows reserved for illustrations. Move a line by moving
its reference, not by renaming the string. An empty row is `null` in the page JSON, and a move-down
control with ignored bits fails the import. `VS.Extract help-pages` converts the save text first
and publishes the pages with the shared catalog, ownership and manifest in one batch. `Content::LoadHelpPage`
retains the resolved tokens. The manual lays out up to ten lines on the ordered field target
([#500](https://github.com/JEschete/VS-NativePort/issues/500)). Preserve indentation around illustrations;
each entry must fit one 13-pixel row starting at x=13. Use separate entries for new lines. Blank rows count
and palette changes continue across rows within the visible page. Replacing text, leaving the topic or
resetting the session drops the displayed layout. Only the offline HF0 reconstruction encodes glyph bytes.

The native font and ordered text layers are shared. Gazette glyph layouts are copied into a frame-owned overlay and
submitted **after** the menu ordering table so queued backgrounds cannot cover them; reset drops that overlay. This
reuses the explicit page/packet backend debt; it is not variable-font palette/pixel parity or full font retirement.
