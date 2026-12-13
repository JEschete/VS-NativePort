# Current Handoff

## Current revision and work

Branch: `main`. The SHP, WEP, SEQ, ETM and ZUD byte load paths are retired
([#203](https://github.com/JEschete/VS-NativePort/issues/203),
[#204](https://github.com/JEschete/VS-NativePort/issues/204),
[#205](https://github.com/JEschete/VS-NativePort/issues/205) and
[#207](https://github.com/JEschete/VS-NativePort/issues/207) are closed).
Actor bodies, weapons, sequence banks, actor textures, room enemies and
encyclopedia previews bind only their converted native definitions, and a
request without one is refused. `LoadConverted*` reconstruction is
offline-only (extractor and tests).

[#200](https://github.com/JEschete/VS-NativePort/issues/200) is in progress.
Archetypes are named after the first zone template that loads them
(`archetype.guildenstern`, files in `models\archetypes\`); the disc-path id
`archetype.map.<zud>` is a fileless alias the loaders refuse. Headers name
their blade and shield by item id and the movement class by flag names
(`zud-json` version 9, archetype schema version 6); `VS.Extract authoring`
upgrades version 8 data in place and rewrites zone and enemy catalog
references. Fixing revisions, commands and exact-revision CI are on the
issues, not in this document.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the unrelated solution/tool-project edits.

## Next step

Finish #200's open acceptance boxes: archetype inspection and exports
(`VS.CombatLab --inspect-actor`/`--export-character`), the seeded cold read,
lifecycle evidence (shared archetypes, equipment swap, unload and re-entry,
partial-load rollback), a production binding edit with capture, refusals,
corpus reconciliation, beyond-limit content and the EC-04-T-ZUD retirement
check. Then continue with the next open step of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) table.

## Open limits

- Item weapon appearances are selected by the byte `weapon_model_id`
  ([#542](https://github.com/JEschete/VS-NativePort/issues/542)).
- The bestiary's legacy mapping keeps disc-path archetype ids by design.
- Clip identities remain source positions; untitled sets keep request-number
  names.
- Previews play in place, show live-only bones in their keyed pose, and differ
  from production by its Q12 truncation (4.43 units on model 83's deepest
  chain).
- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved.
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.
