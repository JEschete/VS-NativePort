# Architectural audit

Recorded: 2026-12-08.

Audited source revision: `71321a2f654ea657ec24f954531f8b2bf108204c`.

This records the completed codebase audit. Findings, issue states, and verification results describe that audit, not a fresh assessment of subsequent commits or working-tree changes. The audit itself made no code, documentation, or issue-state changes; the audited worktree was clean.

## Overall verdict

**The architecture is considerably stronger inside individual subsystems than between them.** There are real, well-tested improvements in ownership, validation, persistence, and deterministic computation. However, much of the production integration still operates as a process-wide legacy runtime behind typed interfaces.

Continue the incremental migration rather than undertake a rewrite. The most important work is completing ownership and consumer adoption, and making the asset-authoring workflow safe end to end.

## Scope

The audit included whole-tree source inventory and dependency scans, followed by implementation traces across startup/reset, content loading and publication, actors, combat/AI, field navigation, events, effects, menus, saves, rendering, audio, input, movies, extraction, launcher updates, and Player automation.

The inventory covered **2,299 production C/C++ source/header files, 568 native test/helper files, and 99 Python files**. Findings were compared against the **39 issues open at the time of the audit**, with relevant implementation history inspected. This is a broad architectural audit, not a claim that every line or gameplay sequence has been proven correct.

## Significant gaps beyond the narrowly tracked migration work

### 1. High: launcher regeneration can discard authored native content

The launcher still treats its entire prepared asset tree as disposable extraction output:

1. Preparation records file sizes for the prepared files.
2. A size-changing edit to an inventoried file makes [CheckAssets](../Native/Tools/Launcher/src/Setup.cpp#L565) reject the prepared set.
3. [Prepare](../Native/Tools/Launcher/src/Setup.cpp#L601) responds by regenerating assets from the disc.
4. [ActivateAssets](../Native/Tools/Launcher/src/Setup.cpp#L388) replaces the existing tree and deletes the previous tree through cleanup.

**Consequently, editing native content inside the launcher-managed asset tree can lead to those edits being discarded on a later successful preparation.** This also affects untracked additions inside that tree when another condition triggers replacement.

The individual mechanisms are exercised by the existing [launcher tests](../Native/Tests/src/LauncherTests.cpp#L836), which passed. The audit did not modify or regenerate the owner's actual assets.

**Architectural correction:** distinguish disposable imported data, derived caches, and user-owned authoring. Preserve or explicitly refuse replacement of authored content. Simply retaining every old extraction indefinitely would reintroduce the problem fixed by [#436].

**Tracking:** [#520] and [#217] establish the broader authoring direction; no focused open issue covering this launcher/authoring conflict was found.

### 2. High: converter publication has two different transactional guarantees

The prepared-output path correctly includes payload files and the manifest in one rollback batch. The older callback path still does this:

- Commit the payload files.
- Separately attempt to publish the manifest.

That ordering is explicit in [PublishBatch](../Native/Tools/Extract/src/ConverterBatch.cpp#L483). It remains used by producers such as [action conversion](../Native/Tools/Extract/src/ActionConversion.cpp#L449) and [background conversion](../Native/Tools/Extract/src/FarConversion.cpp#L212). [Image publication](../Native/Tools/Extract/src/ImageConversion.cpp#L603) also writes individual outputs before the manifest.

A manifest replacement failure can therefore leave new files under old registration metadata. An ordinary filesystem failure is sufficient; this does not depend on a crash or concurrent readers.

**Architectural correction:** make the complete logical conversion - payloads, dependencies, and registration - the publication unit. Reuse the existing prepared-batch mechanism rather than introducing another transaction implementation.

**Tracking:** [#576] and [#577] fixed bounded file batches and selected shared-text producers. Their stated scopes do not cover migration of every older producer. This is a remaining broader gap, not evidence that those scoped fixes failed.

### 3. High: automated assurance is weaker than the implementation deserves

The current [CI workflow](../.github/workflows/quality.yml#L1) checks Python tooling, source quality, schemas, and ledgers, but **does not build the native application or execute Catch2**. Compilation-based analysis is also optional in [the quality runner](../tools/lint/quality.py#L911), rather than part of the normal source-quality command.

The exact audited revision has successful CI, but that result is not native integration evidence. The audit's local native build and focused tests passed; those checks are currently dependent on development workflow rather than the pushed-revision gate.

There is a related provenance weakness: [TraceSourceProvenance](../Native/Game/src/Diagnostics/GameplayTrace.cpp#L451) records the checkout's current Git revision and dirty state at runtime, not the revision compiled into the executable. [Verification code](../tools/test/verify_first_lever.py#L136) then compares that recorded revision with the requested one. A stale executable can therefore accompany apparently current checkout provenance.

**Architectural correction:** add a bounded native build and disc-independent regression selection to CI, and bind verification evidence to build-time binary provenance. Keep runtime checkout provenance as a separate field.

**Tracking:** no focused open tracker for these assurance gaps was found.

### 4. Medium: presentation failures do not reach the application's outcome

[PresentImage](../Native/Engine/src/Render/Device.cpp#L233) and [PresentClear](../Native/Engine/src/Render/Device.cpp#L293) return failure for several SDL operations, but ignore command-submission failure. Their callers in the [desktop loop](../Native/Desktop/src/main.cpp#L710) and [CombatLab](../Native/Tools/CombatLab/src/main.cpp#L1176) ignore the returned status.

This allows simulation to continue without successful presentation or an explicit host failure.

A missing swapchain texture can legitimately mean "nothing to present," so the solution is not to terminate on every false result. The API needs to distinguish **presented, temporarily unavailable, and failed**, with an explicit host policy for the last case.

**Confidence:** confirmed error-propagation gap in source; no GPU/device-loss failure was injected. No focused open tracker was found.

## Important architectural debt that is already tracked

### 5. Runtime ownership is still mostly global composition

[GameApp](../Native/Game/src/Boot/GameApp.cpp#L19) owns the execution fiber, but not an encompassing game-session object. Its [services contract](../Native/Game/include/Boot/GameApp.hpp#L13) contains only a save-directory option.

Actual ownership is distributed across global stores and manually ordered teardown. [ResetLiveSessionHeap](../Native/Game/src/Boot/SessionLive.cpp#L435) must coordinate effects, combat actions, actor handles, rendering, asset resources, gimmicks, and the heap. Menu owners have another [central destruction list](../Native/Game/src/Menu/Framework/FrameworkLive.cpp#L325).

The teardown code is careful and tested. The weakness is that adding a resource still requires knowing several distant lifecycle contracts; the type system does not connect those lifetimes automatically.

**Tracked through:** [#488], [#540], [#557] and related consumer migrations. The useful destination is an explicitly owned session/scene composition, not merely more accessors around globals.

### 6. Combat has two state-management models

The owned intent/result resolver is a good design, but the [live routing](../Native/Game/src/Battle/CombatActionLive.cpp#L387) adopts it only for action 1 under its supported physical-rule conditions.

The compatibility preview/resolution path still binds live actor statistics and writes shared prerequisite, previous-hit, and last-value scratch in [ActionPreviewLive](../Native/Game/src/Battle/ActionPreviewLive.cpp#L237). The planner's [capture/restore scope](../Native/Game/src/Battle/Ai/PlanningWorkspace.cpp#L38) mitigates this, but restoration is not equivalent to an isolated simulation context.

**Impact:** resolution behavior remains sensitive to call order and ambient action state. This is a significant obstacle to trustworthy independent previews and reusable combat simulation.

**Tracked:** [#541] is the principal correction; [#540] covers the underlying AI storage. These remain high-value architectural work, not cosmetic cleanup.

### 7. Semantic models are ahead of their live consumers

Two clear examples:

- [InventoryModel](../Native/Game/include/Items/InventoryModel.hpp#L224) provides catalog-backed instances and owner/generation-checked handles, but [live inventory operations](../Native/Game/src/Items/InventoryLive.cpp#L23) still operate on the fixed legacy records. [#542] correctly tracks this distinction.
- [Room spawning](../Native/Game/src/Field/RoomLoadingLive.cpp#L618) still selects and copies zone-local character templates. Preserving an enemy identity string in the actor does not itself establish semantic enemy-definition adoption. [#199], with [#586] and [#573], correctly keeps that boundary open.

These are not reasons to discard the new models. They are reasons to judge completion by the final consumer path, not by the existence of a schema, loader, or round-trip test.

### 8. Library boundaries and rendering abstractions remain transitional

The repository's source-boundary scanner found **23 prohibited-by-target-matrix include crossings in 11 files**. These are existing controlled exceptions, not newly introduced violations.

For example, [content loading initializes the game menu](../Native/Content/src/SystemResourcesLive.cpp#L73), while [engine input depends on game boot/session state](../Native/Engine/src/Input/ControllerLive.cpp#L19). That leaves lower-level libraries coupled to application orchestration.

Rendering shows the same transitional shape. [FrameDrawList](../Native/Engine/include/Render/DrawList.hpp#L24) accepts typed polygons, but their ordering still depends on legacy ordering-table links and shared draw state. It is a useful bridge, not yet an independent scene-rendering contract.

**Tracked across:** [#488], [#489], [#495], [#253], [#502] and [#556]. Moving the remaining live bindings upward into game composition is more valuable than adding further cross-layer exceptions.

### 9. Some authored rules still have competing authorities

The ending builds rank definitions from [the content catalog](../Native/Game/src/Ending/ClearResultsCore.cpp#L477), while menu ranking retains [compiled threshold arrays](../Native/Game/src/Menu/Score/ScoreRank.cpp#L217).

[#554] already identifies the resulting authoring inconsistency. It illustrates a broader migration hazard: data-driven behavior is not complete while another consumer recomputes it from a private copy.

The wider table, text, animation, event, effect, and presentation adoption issues remain legitimate planned work. They should not all be relabeled as newly discovered defects.

## What is working well

| Area | Assessment |
| --- | --- |
| **Content validation** | Strong separation between authoritative authored inputs and disposable compiled caches. [Catalog compilation](../Native/Content/src/CatalogDatabase.cpp#L1084) snapshots inputs, checks references, detects changes during compilation, and freezes the resulting database. [Store publication](../Native/Content/src/DataStore.cpp#L963) occurs after validation. |
| **Save reliability** | One of the strongest subsystems. [SaveStore](../Native/Engine/src/Save/SaveStore.cpp#L97) separates storage from schema validation, locks writes, flushes temporary files, performs write-through replacement, retains validated backups, and requires appropriate replacement consent. [Resume staging](../Native/Game/src/Save/RuntimeSnapshot.cpp#L1132) performs fallible work before mutation and retains cancellation inputs. |
| **Actor and event lifetimes** | [Actor identities](../Native/Game/include/Actors/ActorInstances.hpp#L130) survive slot reuse safely through generations and immutable allocation definitions. [Script sources](../Native/Game/include/Event/ScriptSources.hpp#L29) retain immutable bytes across callbacks and replacement. [VM dispatch](../Native/Game/src/Event/ScriptControl.cpp#L1500) has explicit bounds and deterministic work limits. |
| **Behavior-preserving computation** | [Projection](../Native/Engine/include/Core/Math/Projection.hpp#L20) exposes transforms and results explicitly while preserving fixed-point semantics. [Collision sampling](../Native/Game/include/Field/CollisionSampling.hpp#L39) owns decoded samples instead of borrowing arbitrary source memory. These are good migration patterns. |
| **Audio execution boundary** | [VoiceEngine](../Native/Engine/src/Audio/VoiceEngine.cpp#L246) has a genuine producer/consumer contract: complete control ticks, reset epochs, and producer-side retirement of replaced synthesizers. This is more substantial than a naming or interface conversion. |
| **Regression discipline** | Tests cover stale handles, foreign owners, cancellation, failed publication, restoration, and re-entry, not just happy paths. The [test listener](../Native/Tests/src/main.cpp#L26) isolates content stores and detects context-free menu bridge calls. The [boundary checker](../tools/ledger/boundaries.py#L191) prevents resolved dependency violations from returning. |

### The tagged weapon-model implementation

[WepModelFiles.cpp](../Native/Content/src/WepModelFiles.cpp#L109) is generally well designed for its responsibility. It reuses shared model/image machinery, validates rotation and palette structure, reports contextual failures, and validates the assembled model before returning it.

The associated tests exercise round trips, edited definitions, retained snapshots, material variants, and live resource lifetimes. No high-confidence architectural defect was identified in that file itself. The larger concerns lie in publication and end-to-end adoption around it; [#204] remains the relevant completion tracker.

### Tooling maintainability

Player automation has useful separation between process ownership, observations, input decisions, and persisted outcomes. However, [the main play coordinator](../Native/Player/vs_player/runner.py#L574) is a **712-line function** combining many state machines and cleanup responsibilities. That is a concentrated maintenance risk, though not evidence of incorrect behavior by itself. Extracting coherent orchestration responsibilities would be worthwhile when that area next changes.

## Verification and limits

- **The audited Debug native test target built successfully**, with compilation parallelism capped at four processes.
- Three shuffled focused test selections, seed `20481208`, passed:

| Selection | Test-case executions | Assertions |
| --- | ---: | ---: |
| Session, fiber, saves, inventory, catalog and weapon-model contracts | 140 | 4,677 |
| Actor, VM, effects, room, menu, combat, planning, input and draw-list lifecycles | 842 | 851,113 |
| Audio, movie, launcher and converter-publication contracts | 255 | 2,531 |
| **Total** | **1,237** | **858,321** |

- [Exact-revision CI](https://github.com/JEschete/VS-NativePort/actions/runs/48159374550) was successful, subject to the scope limitation above.
- No full Release suite, complete asset-corpus pass, controller-driven playthrough, or GPU fault injection was performed. Existing issues such as [#552], [#558], [#566] and [#562] are not resolved by these results.

**Bottom line:** preserve the strong validated cores and lifecycle tests. The biggest architectural payoff comes from protecting authored data, making publication and verification consistent, and completing the already-planned ownership migrations. More typed wrappers alone will not close those gaps.

[#199]: https://github.com/JEschete/VS-NativePort/issues/199
[#204]: https://github.com/JEschete/VS-NativePort/issues/204
[#217]: https://github.com/JEschete/VS-NativePort/issues/217
[#253]: https://github.com/JEschete/VS-NativePort/issues/253
[#436]: https://github.com/JEschete/VS-NativePort/issues/436
[#488]: https://github.com/JEschete/VS-NativePort/issues/488
[#489]: https://github.com/JEschete/VS-NativePort/issues/489
[#495]: https://github.com/JEschete/VS-NativePort/issues/495
[#502]: https://github.com/JEschete/VS-NativePort/issues/502
[#520]: https://github.com/JEschete/VS-NativePort/issues/520
[#540]: https://github.com/JEschete/VS-NativePort/issues/540
[#541]: https://github.com/JEschete/VS-NativePort/issues/541
[#542]: https://github.com/JEschete/VS-NativePort/issues/542
[#552]: https://github.com/JEschete/VS-NativePort/issues/552
[#554]: https://github.com/JEschete/VS-NativePort/issues/554
[#556]: https://github.com/JEschete/VS-NativePort/issues/556
[#557]: https://github.com/JEschete/VS-NativePort/issues/557
[#558]: https://github.com/JEschete/VS-NativePort/issues/558
[#562]: https://github.com/JEschete/VS-NativePort/issues/562
[#566]: https://github.com/JEschete/VS-NativePort/issues/566
[#573]: https://github.com/JEschete/VS-NativePort/issues/573
[#576]: https://github.com/JEschete/VS-NativePort/issues/576
[#577]: https://github.com/JEschete/VS-NativePort/issues/577
[#586]: https://github.com/JEschete/VS-NativePort/issues/586