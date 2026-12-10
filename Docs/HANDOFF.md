# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately.

Latest CI-verified implementation: `1b26beed9cee91e2d2e46113111cec054acc5d3e`.
The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

[#594](https://github.com/JEschete/VS-NativePort/issues/594) is closed: native
SHP sound bytes are registered for their owning resource lifetime. See its
[fixing evidence](https://github.com/JEschete/VS-NativePort/issues/594#issuecomment-7571146069).

Maintained-code quality follow-up
[#591](https://github.com/JEschete/VS-NativePort/issues/591) is in progress:
stabilize Catch2 function-size finding keys without accepting additional debt.

## Next step

Finish #591's exact-revision verification and publication. Then continue the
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
- [#592](https://github.com/JEschete/VS-NativePort/issues/592): opening data
  revalidates the whole enemy graph per process.
- The CombatLab encounter catalog still reads original ZND records as an import
  source. Isolated secondary-body fixtures do not prove original event gates.
- Event music still resolves through `music_id` and the original wave-bank map;
  the special-slot resolver still requires loaded module data.
