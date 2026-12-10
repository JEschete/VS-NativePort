# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately.

CI-verified baseline: `814ceabeb5cece432415f81fe192d8dafcb79c92`.
The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

[#595](https://github.com/JEschete/VS-NativePort/issues/595) and
[#596](https://github.com/JEschete/VS-NativePort/issues/596) are closed. Room action
identities use captured contents; native definition scanning retains braced
defaults inside signatures without hiding their function bodies.

## Work in progress

[#562](https://github.com/JEschete/VS-NativePort/issues/562) now has a complete,
versioned encounter projection cache on top of the verified input snapshots.
Native room JSON/collision contents, effective references, source registrations,
captured ZND bytes and secondary-body policy determine reuse. Invalid caches
rebuild with explicit diagnostics; partial zone reads cannot replace them.
Immutable metadata serialization overlaps the bounded file capture.

Warm startup meets the requested stage budgets locally. A first use or changed
input still requires full decoding. Static catalog, door and scene inventory
outputs are preserved. Run manifests retain truthful `revision` and `worktree`
provenance, so literal whole-manifest equality is not established. Keep #562 open
until those acceptance limits have an explicit disposition; do not falsify
provenance or represent warm timings as cold timings. Its issue holds evidence.

## Next step

Publish the cache milestone and verify its exact-revision CI, then record the
remaining #562 acceptance limits. Continue maintained-code work without claiming
unverified closures. [#566](https://github.com/JEschete/VS-NativePort/issues/566)
still needs a matched-state attachment comparison, a typed failed lookup and
bounded refusal reporting.

The next adoption handoff in
[#217](https://github.com/JEschete/VS-NativePort/issues/217) is
[#204](https://github.com/JEschete/VS-NativePort/issues/204)'s actual
equipment/preview consumers. The roadmap orders implementation, not mandatory
whole-issue closure; keep shared SHP/animation/texture gates open.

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
- The CombatLab catalog still reads original ZND records as an import source.
  Isolated secondary-body fixtures do not prove original event gates.
- Event music still resolves through `music_id` and the original wave-bank map;
  the special-slot resolver still requires loaded module data.
