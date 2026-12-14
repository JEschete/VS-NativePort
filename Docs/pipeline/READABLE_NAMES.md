# Asset Pipeline: readable names

[Asset pipeline index](../ASSET_PIPELINE.md)

### 1.2 Readable names (owner, 2026-11-23, plan D26, #520)

**The owner chose §4's semantic authoring contract.** This annotation pass is preparatory compatibility work, not
the destination or a format-completion gate. Positional/filename IDs and encoded fields in the current outputs still
need the explicit schema/consumer migrations below. A readable label does not make a packed numeric field or unnamed
command stream an authoring format.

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

The `labels` command does not rename existing keys or replace encoded values. The §4 migrations must introduce
semantic IDs and named values, update their references/consumers together, and preserve legacy ID mappings and
source bytes explicitly. IDs remain stable after that migration; editing a display name must not rename an identity.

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
  Localized string IDs remain #500.
- Equipment parts and workshop results use `MENU/ITEMNAME.BIN` where a name is available. Ingredient pairs and
  material rules describe their inputs/results.
- ZUD references carry enemy names to their shared/owned model files. Shared models keep the applicable names in
  sorted order rather than choosing an arbitrary enemy and collapsing variants.
- Assets without a known canonical name use an explicit source/role or ID label. Such labels are descriptions, not
  invented names or verified room, animation, sound or effect semantics.

**Required for later converters and adoption work:**

| Work | Name requirement still to apply/refine |
|---|---|
| #199 relational species, variants, loadouts and loot | Early names on definitions and useful join rows; keep distinct variants and encoded/string-ID authority. |
| #201 ARM | Resolve actual area names and introduce semantic area IDs with an explicit mapping from old keys; update their references together. Rooms already carry the area maps' names: `room.<slug>` ids with `room.map.mapNNN` aliases ([§6.3](ROOMS.md), #198). |
| #499 items, actions, status, bestiary and other tables | Early labels from source names/string IDs; recipes keep their ingredient/result descriptions. |
| #500 text | Readable string labels alongside stable IDs and lossless markup/provenance, not a competing authoritative text field. Event scripts have stable ids, named operations, labels and line ids ([§6.10](EVENTS.md), #202). |
| #209 GIM, #210 FAR, #211 DIS, #498 embedded/UI art | Label artwork, layers/layouts and challenge/result rows by source purpose and verified associations. |
| #212 HF0 and #213 HF1 | Label pages, topics and diagrams with decoded titles and page associations. |
| #216 effects and #502 module data | Label effect definitions/resources and tables by verified behavior/purpose; keep unknown meanings explicit. |
| #501 music/SFX sequences | Label sequences and tracks through verified music/SFX associations; do not invent track titles. |
| #203/#205/#206/#207 character inspection | Refine source-only model/clip/set/texture labels as verified character and animation associations become available. |
