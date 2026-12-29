# Asset Pipeline: readable names

[Asset pipeline index](../ASSET_PIPELINE.md)

### 1.2 Readable names (owner, 2026-11-23, plan D26, #520)

**The owner chose [§4's semantic authoring contract](OUTPUT_AND_TABLES.md).** The annotation pass is separate
from definition identity. A label does not make a packed numeric field or an unnamed command stream readable.

`display_name` is an optional **informational** plain-text label. It is not an ID, a reference, or a replacement for
an encoded gameplay name:

- CSV tables put it immediately after their first identity/key column. Schemas describe it as optional text.
  `ReadTable` excludes it from semantic cells, so existing numeric column positions and key/reference checks do not
  change. Unlabeled tables remain supported.
- Native JSON puts it early in the object. Strict readers accept this one reserved annotation as a string; other
  unknown fields are still errors. Native glTF puts it at the start of `asset.extras.vs`, not in an invalid custom
  root property. Joint names, geometry and animation values do not change.
- Image sidecars identify PNGs; bank/stream metadata identifies WAV/SFZ and streamed audio. Binary payloads (`.bin`,
  PNG, WAV, SFZ, FLAC, MKV) are not rewritten just to attach text. Conversion manifests and schemas remain
  operational descriptions, not additional copies of author-facing names.

The `labels` command does not rename existing keys or replace encoded values. For existing roots use
`VS.Extract authoring <datadir>` or the scoped upgrades below. References move with their registered owners.
Use manifest alias targets or the catalog's explicit mapping for separately maintained layers. Changing a
display name never renames a definition.

`VS.Extract labels <datadir>` annotates an existing native tree **without reconverting it**; successful `extract`,
`catalogs`, `images`, `models`, `tables`, `banks` and `streams` commands also run it. It uses the current native
table values, the extracted item-name table when available, and the manifest's verified model/archetype references;
it does not need or modify the disc image. Later passes preserve existing labels and gameplay edits.
`labels <datadir> --force` recomputes **only labels**, never HP, equipment, placements, encoded names, geometry,
palettes or other gameplay data. Each file is replaced through the existing staged writer; unchanged files are not
rewritten. Errors identify the file and return failure; completed files remain valid and the command can resume.
Labeling is not a claim that a format has been converted. Explicit reconversion commands keep their overwrite rules;
the labeling pass does not protect an asset from a requested converter `--force` or a catalog rebuild. The generic
label pass leaves native text/font and import-only schemas to their semantic owners, including refresh runs (#526),
and does not label a shared native text catalog with the name of one contributing executable.

Current name sources:
- Enemy and weapon display names decode the ZND name fields, which the zone templates' `name` and `weapon_name`
  import as exact game-glyph text since converter version 12 ([§6.9](ZONES.md)). Accents and
  punctuation are preserved. The label omits layout controls; unknown glyphs/controls remain visible markers.
  These are import labels. Live names use the [enemy graph's text references](ENEMY_CATALOGS.md).
- Equipment parts and workshop results use `MENU/ITEMNAME.BIN` where a name is available. Ingredient pairs and
  material rules describe their inputs/results.
- ZUD references carry enemy names to their shared/owned model files. Shared models keep the applicable names in
  sorted order rather than choosing an arbitrary enemy and collapsing variants.
- Assets without a known canonical name use an explicit source/role or ID label. Such labels are descriptions, not
  invented names or verified room, animation, sound or effect semantics.

**Identity owners and scoped upgrades** ([#520](https://github.com/JEschete/VS-NativePort/issues/520)):

| Work | Definition contract |
|---|---|
| #199 [enemy graph](ENEMY_IDENTITY.md) | Species, variant, body plan, loadout and loot references preserve independent definitions. Source/template pairs are import provenance. |
| [#500 text](https://github.com/JEschete/VS-NativePort/issues/500) | The [shared catalog](TEXT.md) stores wording once by semantic role. [Event scripts](EVENTS.md) and their instructions reference the same scene roles; original control spellings are import provenance. |
| #209 GIM, #210 FAR, #211 DIS, #498 embedded/UI art | [Image](IMAGES.md), layer, layout and challenge/result IDs follow source purpose and verified associations. `ui-authoring` upgrades embedded artwork. |
| #212 HF0 | Done: pages are `ui.help.<topic>` with their topic's menu title as display name, lines are `text.ui.help.<topic>.line-NNN`, and illustrations name their atlas sprite and palette by ID. The HF1 atlases carry the same topic slugs (#213). |
| #216 effects and #502 module data | [Packages](EFFECTS.md) follow actions, scenes or timeline behavior. `effect-authoring` migrates sound, renderer and script bindings; `effect-image-authoring` names pages and palettes. |
| #647 [actions](ACTION_HITS_COLD_READ.md#placeholder-actions) | `action-role-authoring` updates placeholder rows and their references without changing literal game text or original card selectors. |
| #198/#199 [rooms and zones](ROOMS.md) | `world-authoring` migrates placements, scripts, rooms, sounds and field-location IDs. `zone-image-authoring` binds texel and palette roles. Empty placeholders and script-only rooms are distinct. |
| #501 music/SFX sequences | `audio-role-authoring` uses [cue and sample roles](AUDIO_SEQUENCE_CONTROL.md) across zone, room and event selections. Embedded sounds name their model, effect or room and the sound slot that selects them. |
| #203/#205/#206/#207 [actors](CHARACTER_MODELS.md) | `scene-set-authoring` and `actor-role-authoring` retain set, bank, texture-lender and companion ownership. Clip, mapping and motion-pool indices are local topology, not interchangeable action identities. |
| #200/#204 [equipment and archetypes](WEAPONS_AND_ARCHETYPES.md) | `weapon-shape-authoring` and `archetype-authoring` name distinct appearances and loadouts without merging identical sources. |
