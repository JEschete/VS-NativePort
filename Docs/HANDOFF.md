# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. CI-verified base of the current module-image checkpoint:
`c9d7c2362b97d1a290bc4431722e3e48f55fbef1`.

[#541](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
is verified and closed. Hit resolution owns scratch and captured action inputs;
lazy preview copies preserve aliases across callbacks, while execution keeps live
owners. Explicit historical snapshot/copy policies remain separate.

[AI runtime ownership (#540)](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7589130629)
is verified and closed. Identity-keyed actor AI, room storage, arena orbit and
navigation overrides have explicit owners. All three storage globals and module
exports are retired. Room exit retains Ashley's AI but releases its override;
actor removal retires AI too. Captures retain owner and generation checks.
Explicit unbound frame records remain caller-managed, never fallbacks for
retired native bindings.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, textures, equipment and animation banks without rebuilding a
ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).
The encounter projection cache and absent weapon-attachment state are published;
their remaining acceptance limits are below.

## Work in progress

[Overlay storage retirement (#488)](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7590452215)
is the active migration. Its pending-read prerequisite,
[#599](https://github.com/JEschete/VS-NativePort/issues/599#issuecomment-7590915654),
is published, CI-verified and closed.

The [screen-image checkpoint](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7591570846)
is published and CI-verified.
`Content::DiscImage` owns file-sized bytes and the read generation; completion
retains bytes, while replacement/reset cancel writes before releasing storage.
Destination cancellation also stops a deferred write whose original queue slot
was externally released and reused, without releasing that newer allocation.
Empty module reads retain their completion semantics.

The [menu checkpoint](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7592471511)
is published and CI-verified. It separates the main and submenu images. The compound
MAINMENU/MENUBG read exposes only its bounded background span; loading a submenu
cannot overwrite it. Workspace cleanup and replacement cancel pending reads, and
stale requests cannot poll or release reused slots. Controlled-completion fixtures
now start owned reads rather than lending foreign queue records.

The current module checkpoint gives BATTLE and INITBTL reads scope-owned images,
including cancellation through fiber unwind. Program selection no longer carries
an original slot number. Missing/stale requests and terminal read failures
propagate as errors rather than becoming completion or a stranded wait.
See the [module investigation](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7592589000).

[Remaining explicit transforms (#495)](https://github.com/JEschete/VS-NativePort/issues/495)
remain open. The
[world-SFX checkpoint](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7589934149)
and [feedback checkpoint](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7590446828)
are published and CI-verified. Target-point anchors, talk markers and floating-label
placement use the explicit projection kernel; label passes capture the frame
transform and projection at entry.
Gameplay-loop register loads remain for downstream consumers, and projection
producers still publish through the shared bridge. This is not EC-03 retirement.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy ending/title retirement; a native
render-target/material submission path is prerequisite work.

## Next step

Publish the module-image checkpoint and confirm its exact-revision CI, then
continue #488 with effect and sequence consumers. EFFPURGE/plugins need explicit
file-sized storage and generation-checked pending-read cleanup; their resource
state still carries a raw request bridge. Preserve workspace tags, in-flight
cancellation and audio program bounds.
The legacy slot array and arena remain until those consumers migrate; renaming
them is not retirement. Full regression and effect/room capture comparisons
remain acceptance gates for the complete migration.
Evidence and closure state belong on the owning issues.

The separate `easy/closures` branch contains #558 and is not an ancestor here.
This branch's Continue picker starts on slot 1, so its ending route retains
Down. Reconcile the route only when integration is authorized.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7589602345)
  still needs matched-state MAP172 visibility/transform evidence. Its typed
  attachment-state repair does not establish the correct shot. The extended
  controller route yielded D'tok shots, not the target shot. The isolated
  DuckStation file dialog could not be observed through the UI engine; that
  process was stopped, with no reference game started. Installed settings and
  the external BIOS were not changed.
- [#562](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949)
  stays open for cold rebuild cost and literal whole-manifest equality.
- #203 remains open for semantic authoring, native edits beyond legacy limits,
  reference poses/attachments/targeting/shading, remaining compatibility callers
  and the shared #205-#207 inspector/playback checkpoint. #204 remains the next
  broad equipment adoption handoff.
- Borrowed textures still name an original numeric source. Secondary geometry
  is catalog-selected, but its compatibility model number is still
  `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- Opening data validates the complete enemy graph per process. The CombatLab
  catalog still reads original ZND records as an import source.
- Persistent state, score and entry records remain bridged for other consumers;
  #557 does not complete the unified `GameState` migration.
