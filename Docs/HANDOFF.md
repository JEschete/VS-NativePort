# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately.

CI-verified baseline: `44297d8e59bb057410c75c331f8d8ce217c87c13`.
The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

[#595](https://github.com/JEschete/VS-NativePort/issues/595) is closed: room
action identities compare captured contents instead of timestamps and sizes.
New readers reject stale trap references; existing readers retain immutable
snapshots. See its
[fixing evidence](https://github.com/JEschete/VS-NativePort/issues/595#issuecomment-7572573792).

## Work in progress

[#562](https://github.com/JEschete/VS-NativePort/issues/562)'s input-capture
foundation pins room JSON/collision bytes and fingerprints the effective
reference domains and source registrations. Captured loads parse the same bytes,
not reopened files. This does not yet install a persistent encounter catalog
cache or establish the startup thresholds.

## Next step

Integrate the captured inputs with a versioned encounter projection cache,
including the actually consumed ZND source contents and runtime secondary-body
policy. Verify cold and warm startup, refusal behavior and all catalog/door/scene
outputs against #562's thresholds. Do not introduce timestamp keys or MPD byte
reads. Scene run manifests contain changing revision/worktree provenance; report
that byte-equality limit explicitly rather than hiding it.
Then continue the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) adoption handoffs,
starting with [#204](https://github.com/JEschete/VS-NativePort/issues/204)'s actual
equipment/preview consumers. The roadmap orders implementation, not mandatory
whole-issue closure; keep the shared SHP/animation/texture gates open.

## Open limits

- #203 remains open for semantic authoring, native edits beyond legacy limits,
  reference poses/attachments/targeting/shading, remaining compatibility callers
  and the shared #205-#207 inspector/playback checkpoint.
- Borrowed textures still name an original numeric source in metadata.
  Secondary geometry is catalog-selected, but the secondary actor's compatibility
  model number is still `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- Opening data still validates the complete enemy graph per process. Unique
  model parsing remains costly; #592 did not remove that contract.
- The CombatLab encounter catalog still reads original ZND records as an import
  source. Isolated secondary-body fixtures do not prove original event gates.
- Event music still resolves through `music_id` and the original wave-bank map;
  the special-slot resolver still requires loaded module data.
