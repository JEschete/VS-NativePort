# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately.

Latest CI-verified implementation: `52287f7b0a95e60666409e94319831c2812e1ea2`.
The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

[#594](https://github.com/JEschete/VS-NativePort/issues/594) is closed: native
SHP sound bytes are registered for their owning resource lifetime. See its
[fixing evidence](https://github.com/JEschete/VS-NativePort/issues/594#issuecomment-7571146069).

Maintained-code quality follow-up
[#591](https://github.com/JEschete/VS-NativePort/issues/591) is closed:
Catch2 function-size finding keys survive counter renumbering without accepting
additional debt. See the
[fixing evidence](https://github.com/JEschete/VS-NativePort/issues/591#issuecomment-7571359470).

[#592](https://github.com/JEschete/VS-NativePort/issues/592) is closed.
Nested component snapshots are shared within one graph read, without reusing
validation decisions across graph loads. See the
[fixing evidence](https://github.com/JEschete/VS-NativePort/issues/592#issuecomment-7572047847).

## Next step

Continue the remaining startup-quality follow-up,
[#562](https://github.com/JEschete/VS-NativePort/issues/562): measure the current
encounter catalog stage, preserve catalog/door/scene outputs, and meet its
Debug/Release thresholds without timestamp-based caches or MPD byte reads.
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
