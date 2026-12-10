# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately.

CI-verified baseline: `b065b203a51f89587609393a52ee79f5641082b1`.
The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

[#595](https://github.com/JEschete/VS-NativePort/issues/595) and
[#596](https://github.com/JEschete/VS-NativePort/issues/596) are closed. Room action
identities use captured contents; native definition scanning retains braced
defaults inside signatures without hiding their function bodies.

The complete encounter projection cache is published and CI-verified; see the
[#562 checkpoint](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949).
It keys captured room/ZND inputs, effective references, registrations and runtime
policy. Warm startup meets the requested stage budgets. First use or changed
inputs still require full decoding. Static exports are preserved; manifests
retain truthful revision/worktree provenance. #562 stays open pending explicit
disposition of cold rebuild cost and literal whole-manifest equality.

## Work in progress

[#566](https://github.com/JEschete/VS-NativePort/issues/566): failed weapon
attachment lookups now remain empty optional indices through content, live
instances, rendering, appearance and menu previews. Failure reporting occurs
at load completion, not every draw. Valid root-bone behavior is retained, and
raw live weapon storage explicitly constructs its native record.

This is a typed-state repair, not proof of the MAP172 shot. No attachment
fallback was invented. Keep the issue open until a matched-state reference or
owner playtest establishes the expected visibility and transform.

## Next step

Publish the attachment milestone after its targeted checks and exact-revision
CI. Continue the remaining maintained-code ownership work without claiming
unverified visual closures; the bounded boot/session follow-up is
[#557](https://github.com/JEschete/VS-NativePort/issues/557).

The next asset adoption handoff in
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
