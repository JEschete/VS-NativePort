# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. CI-verified baseline:
`7a0a713f287d7727d85776e537ff7353bb1871a1`.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

The encounter projection cache is published and CI-verified; see the
[#562 checkpoint](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949).
Warm startup meets the requested stage budgets. First use or changed inputs
still require full decoding. Static exports are preserved; manifests retain
truthful revision/worktree provenance.

Failed weapon attachments now remain absent typed indices, with one refusal
at load completion and the existing valid-root behavior preserved. See the
[#566 checkpoint](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7574971775).

## Work in progress

[#557](https://github.com/JEschete/VS-NativePort/issues/557) moves boot/title flags
into the session owner and gives clear-save offers immutable committed inputs.
The obsolete SLUS bindings and saved stack-pointer storage are removed.
Persistent state, score and entry records remain bridged for other consumers.
The local controller replay matrix is verified; publication/CI gates remain
before closure.

The full quality scope exposed duplicated room/zone text reads
([#597](https://github.com/JEschete/VS-NativePort/issues/597)); the ending helper
still expected retired MPD reads
([#598](https://github.com/JEschete/VS-NativePort/issues/598)).
Their narrow repairs accompany this verification, without weakening checks.

The separate `easy/closures` branch contains #558 and is not an ancestor here.
This branch's Continue picker still opens on slot 1, so its ending route still
needs Down. Reconcile that route when the owner authorizes integration; do not
silently merge the branches.

## Next step

Publish the scoped fixes after their remaining checks and confirm exact-head
CI. Continue maintained-code work, assessing
[#556](https://github.com/JEschete/VS-NativePort/issues/556)'s typed ending/title
rendering before the broader equipment adoption handoff
[#204](https://github.com/JEschete/VS-NativePort/issues/204).

## Open limits

- #566 still needs matched-state MAP172 visibility/transform evidence. The
  attachment-state repair does not establish the correct cutscene shot.
- #562 stays open for cold rebuild cost and literal whole-manifest equality.
- #203 remains open for semantic authoring, native edits beyond legacy limits,
  reference poses/attachments/targeting/shading, remaining compatibility callers
  and the shared #205-#207 inspector/playback checkpoint.
- Borrowed textures still name an original numeric source. Secondary geometry
  is catalog-selected, but its compatibility model number is still
  `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- Opening data validates the complete enemy graph per process. The CombatLab
  catalog still reads original ZND records as an import source.
- Event music still resolves through `music_id` and the original wave-bank map;
  the special-slot resolver still requires loaded module data.
