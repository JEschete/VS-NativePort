# Native Source Port Plan: Emulation-compatibility register (EC-01–EC-03)

[Plan index](../NATIVE_SOURCE_PORT_PLAN.md) · EC-04 and its T-shim ledger: [EC_REGISTER_2.md](EC_REGISTER_2.md) ·
EC-05–EC-09 and §15.4: [EC_REGISTER_3.md](EC_REGISTER_3.md)

## 15. Emulation-compatibility register

Stable `EC-*` IDs for the remaining hardware-shaped behavior. The [§14](WORK_PACKAGES.md#14-implementation-work-packages)
packages and #18 reference these IDs. Each entry identifies the behavior its package must address, the native
foundation already in place, the replacement target and the retirement gate. This section was previously
`Docs/EMULATION_COMPATIBILITY_AUDIT.md`.

**Baseline:** entries record source inspection, not a fresh build, playthrough, performance measurement or
certification of parity. Recheck the cited functions when updating an issue; runtime logs from older builds do not
establish current status.

### 15.1 Classification and policy

The project currently combines **native game execution, modern desktop services, PS1 compatibility behavior,
partial device-state emulation, and unfinished subsystems**. These categories are not interchangeable:

| Category | Meaning |
|---|---|
| Native execution | Game logic is compiled for x64; the inspected boot path calls native functions, not a MIPS interpreter. |
| Modern native system | Inputs, ownership and outputs are expressed as game/platform concepts rather than PS1 registers, packets or addresses. |
| Compatibility adapter | An original interface is translated into a native service, such as controller input or scheduling. |
| Behavioral emulation | Hardware-visible state or operations are reproduced so original hardware-shaped code can keep working. This need not be cycle-accurate or a full console emulator. |
| Stub | Required behavior is absent, even if a placeholder returns success or lets boot continue. |

A `.cpp` extension, a renamed function, a native allocation, or an SDL/D3D12 backend does not by itself establish
modernization. Conversely, fixed-point arithmetic, an original RNG sequence, event-script interpretation and AKAO
sequencing can be legitimate native game behavior.

**Planning assumption:** preserve the source-port plan's existing final goal of retiring hardware-shaped runtime
bridges. Existing implementations are recorded here, not retroactively declared compliant with that goal.
The migration policy in [#604](https://github.com/JEschete/VS-NativePort/issues/604) resolves ROADMAP Q4:
compatibility stays for unmigrated consumers and isolated development/test comparisons, then leaves shipping
after the family and consumer-report gates pass. Native base presentation is independent of it, even with
enhancements Off. No optional player-selectable compatibility backend is approved.

**Asset adoption clarification (owner, 2026-11-23):** reconstructing a legacy asset in memory is still a T-shim.
Native JSON/CSV/glTF input, native allocation, or a passing byte comparison does not retire the original-layout
consumer. Byte equality is an **offline import-preservation test**, not a runtime architecture or a completion gate.
Production consumes typed definitions and owned instances. New native content need not be exportable to the original
format; deliberate gameplay limits must be distinguished from format limits.

### 15.2 What is already native

- `Native/Desktop/src/main.cpp`: native initialization, event loop, presentation and capture orchestration.
  `--press` and `--scripted` support tick-indexed menu-driving input; `--frames`, `--capture` and `--at` support
  bounded capture runs. These are foundations for verification, not yet proof of deterministic replay parity.
- `Native/Engine/src/Platform/App.cpp`, `GameFiber.cpp`, and `CrashHandler.cpp`: native window/platform services,
  cooperative execution and crash diagnostics. A Windows fiber is not CPU emulation.
- `Native/Engine/src/Input/Pad.cpp`: SDL device input and native pad-state processing.
- `Native/Engine/src/Core/FrameClock.cpp` and `Random.cpp`: native timing/RNG implementations. Preserving original
  sequences and logical rates is intentional fidelity, not a reason to replace their algorithms.
- `Native/Engine/src/Render/NativeRenderer.cpp` and `Device.cpp`: owned SDL3 GPU targets, textures/materials,
  ordered triangle/quad rendering, capture, reconfiguration and direct GPU presentation; adopted by the complete
  publisher/developer-logo sequence in #604. Other families still use compatibility.
- `Native/Engine/src/Audio/AudioDevice.cpp`: SDL output and source-stream infrastructure. Output availability and
  actual sequenced music/SFX playback are separate gates.
- `Native/Content/src/DataStore.cpp`: native filesystem access. Its callers still depend on legacy resource addressing.

### 15.3 Issue register

| ID | Area | Current classification | Owning systems | Plan packages |
|---|---|---|---|---|
| EC-01 | GPU packets, ordering tables and page image | Active: native GPU foundation/logo slice (#604); remaining compatibility families below | Engine/Render | M3, M4, M7, M10 |
| EC-02 | SPU registers, sample memory and transfers | Retired (#253): typed voice operations, decoded banks, typed driver arguments and a device-loss contract; parity limits in M5 | Engine/Audio | M5, M10 |
| EC-03 | Stateful GTE-style math interface | Retired (#495): explicit transforms, projections and results; the register bridge is deleted | Engine/Core, Render, Game/Actors | M4, M7, M10 |
| EC-04 | Sector requests and module-address relocation | Storage adapter plus original data-layout coupling | Content, Game/Boot | M1, M4-M9, M10 |
| EC-05 | Scratchpad and overlapping overlay storage | Memory-layout compatibility | Engine/Core, Game/Boot and resource owners | M1, M3, M7, M9, M10 |
| EC-06 | VSync, callbacks and root-counter behavior | Retired (#44): logical-tick waits, sound timer, fiber cancellation, error transport and explicit session modes | Engine/Core, Platform, Game/Boot | M2, M3, M5, M10 |
| EC-07 | Controller protocol and legacy gameplay view | Retired (#52, #489): owned controller state, native input/settings APIs and explicit saved-layout codecs | Engine/Input, Game | M3, M9, M10 |
| EC-08 | Movie backend and MDEC-shaped presentation | Native AV1/FLAC decoding connected; page-space presentation and lifecycle retirement remain | Engine/Movie, Content | M6, M10 |
| EC-09 | Memory-card API and native persistence | Initial schema3 save/load milestone delivered; clear saves written natively (#62); imports, campaign and final adapter retirement remain | Engine/Save, Game/State | M9, M10 |

EC-01–EC-03 follow; [EC-04](EC_REGISTER_2.md#ec-04-original-resource-addresses-and-module-relocation) is in
EC_REGISTER_2.md and [EC-05–EC-09](EC_REGISTER_3.md) in EC_REGISTER_3.md.

#### EC-01: GPU packet interpreter and page-image renderer

**Evidence:** `Native/Engine/Legacy/Render/LibGpu.cpp` (`SubmitPacket`, `VS::Legacy::GpuWalkList`),
`Native/Engine/include/Render/PageSpace.hpp`, `Native/Engine/src/Render/PageSpace.cpp`, and
`Native/Engine/src/Render/Device.cpp` (`PresentImage`).

Unmigrated game callers build PS1 command packets. The shim follows ordering-table links and executes command words against a
1024x512 space of 16-bit pixels, preserving texture-page, palette, mask, blend, upload/readback and display behavior.
The desktop uploads the resulting RGBA image and presents it through SDL GPU. It is a functional compatibility
renderer, not just a texture lookup table and not a complete cycle-accurate GPU emulator.

**Issue:** native geometry submission is still packet-shaped; x64-safe ordering-table handles fix pointer truncation
but do not replace ordering tables. Host GPU presentation alone does not satisfy the target rendering architecture.

**Rooms and sky ([#635](https://github.com/JEschete/VS-NativePort/issues/635)):** the typed polygons from
#50, solid and tiled backgrounds, trigger markers and rain splashes use native field targets, owned zone
or FAR images and explicit scene depth. The mixed scheduler still interleaves the other families' software
draws until #637. Links into the remaining frame buffers' primitive and
ordering-table memory are frame-relative and generation-checked, so `GpuWalkList` refuses a
stale link instead of following it. Static and heap packets outside those regions keep run-lifetime handles until
their callers migrate.

**Native foundation (#604):** `NativeRenderer` and `Device::PresentNative` implement the independent GPU path
described in [§6.2](SYSTEMS.md#62-graphics-enginerender). `TitleLogos` owns the complete publisher/developer
sequence's targets, decoded images and materials; its draw, display and cleanup path emits no GP0 or OT links
and never draws into PageSpace. Its comparison renderer lives only in test fixtures.

**Title and ending ([#556](https://github.com/JEschete/VS-NativePort/issues/556)):** `MenuScene` and
`EndingScene` own native targets, image-local materials and ordered draws through the title fade,
credits and clear results. `TitleMenuLive` and `EndingLive` no longer consume the EC-01 bridges.
The shared file picker belongs to #636 and the gameplay display handoff to #637.

**Field item text ([#648](https://github.com/JEschete/VS-NativePort/issues/648)):** catalog rows, inline
item names and information layouts use ordered GPU text in both hosts. `FieldText` still consumes
the remaining software layers at their existing draw boundaries; #636 and #637 own their replacement.

**Models ([#638](https://github.com/JEschete/VS-NativePort/issues/638)):** room actors, attached and
secondary bodies, per-hand equipment, gimmicks, shadows and menu previews use native field draws.
Model passes carry their own depth bias. [Resource bindings](../pipeline/MODEL_GEOMETRY.md)
retain image-local texels and animated palettes. Shared UI around the previews belongs to #636.

**Effects and transitions ([#639](https://github.com/JEschete/VS-NativePort/issues/639)):**
weather, particles, rings, surfaces, grids, trails and distortion use native field draws.
The field owns framebuffer snapshots, isolated feedback, vignette and transition geometry.
Radial warp maps field polygons at scene depths 1-2046. The mixed scheduler still applies
the same map to unmigrated UI until #636 and #637.

**Interface ([#636](https://github.com/JEschete/VS-NativePort/issues/636)):**
native layers draw HUD, markers, captions, targeting, both maps, Status,
Warlock ranks, common menu controls, equipment pages, Rename and Score.
Minimap clipping excludes markers and frame. Menu and map backgrounds are
retained; Darkening and Paling average displayed and active pictures, while
Status fades sample the active picture. Category strips, grip counts and
Setup, transfer, loot and Break Arts labels use retained interface art.
The encyclopedia owns its text atlas; the field retains its foreground glyphs
until composition or reset. Manual uses retained topic images, local clips and
native fades. Text boxes stage backdrops, frames and glyphs by box and submit
at depth -6. Text fades use the waiting target. MENUF draws retained sheets at
depth -7 with local reel clipping and per-screen palette animation. File screens remain.

**Remaining production ownership:**

| Family | Remaining boundary | Owner |
|---|---|---|
| Menus, text/fonts, save/file UI | `UiPacketsLive`, `FrameworkLive` and other screen adapters | [#636](https://github.com/JEschete/VS-NativePort/issues/636); reuse converted fonts/layouts/images |
| Shared frame/display and host presentation; incidental legacy-header dependencies | `DrawList`, `Frame`, `Display`, `LegacyPackets`, `GameplayLoopLive`, Desktop and CombatLab | [#637](https://github.com/JEschete/VS-NativePort/issues/637) |

The existing `gates.py` EC-01 report is the complete direct/transitive file inventory. It includes test oracles
and broad legacy-header dependencies, so file counts are not producer counts. #637 must classify and detach
incidental non-rendering dependencies rather than exclude them to make the gate pass. Evidence belongs on
the linked issues; the register records ownership/status, not a frozen report.

**Retain:** draw order, palette animation, blending, clipping, required readbacks and selectable original visual rules.
**Replace:** packet construction/traversal with typed draw items and explicit sort keys; use texture/material handles
and a defined render-target capture API. Preserve an isolated comparison path until replacement outputs are verified.

**Retirement gate:** migrated callers emit no GP0 packets or ordering-table links. Captures cover title/UI, room and
actor geometry, all blend modes in use, palette updates, clipping and framebuffer-dependent effects. The EC-01
consumer report must show no shipping-path dependency before bridge removal; comparison code stays isolated
from shipping linkage. A later optional-backend decision must not make the native base path depend on it.

#### EC-02: SPU register and sample-memory model

**Native owners:** `Audio/VoiceOutput.hpp` (typed attack, sustain and release operations), `Audio/VoiceEngine.hpp`,
`Audio/SampleBanks.hpp` (decoded banks and `Samples::BankTransfer`), `Audio/Driver/SoundDriver.hpp`
(`DriverArguments`) and `Audio/AudioDevice.hpp`.

**Retired ([#253](https://github.com/JEschete/VS-NativePort/issues/253)).** The LibSpu register, transfer and
sample-memory shim, `Audio/Legacy.hpp`, the unread SPU flush, allocator and transfer-busy globals and the chunked
bank-stream state are deleted, and `gates.py` refuses their names and headers. Voices take typed operations through
`VoiceOutput`, banks load decoded instruments, streams play converted assets on their voice pair, mixer commands
receive typed `DriverArguments`, and the driver's timer event is `Driver::tickEvent`. The output, device-loss,
session, threading and fidelity contracts and the unsupported-feature and parity list are stated once in
[M5](WORK_PACKAGES_2.md#m5--sequenced-musicsfx-and-native-audio-output).

What stays is sequencer fidelity, not device state: 24-voice masks (bits above voice 23 are reported and ignored),
AKAO envelope words decoded into typed `EnvelopeRate`s, and an instrument's `sample_start` only as the silent-sample
marker plus alternate-bank bookkeeping; output selects instruments by index.

**Retain:** AKAO sequencing, priorities, cancellation, tempo changes, pitch/volume slides, loops and transition rules.
D23 selects sfizz/SFZ+WAV; do not build a competing SPU synthesizer or a second event sequencer.

**Retirement gate (met):** supported music/SFX paths make no SPU register or sample-RAM accesses, enforced by the
`gates.py` retirement check. Debug event traces and captured output cover simultaneous effects and music, voice
release and stealing, loops, fades and reverb decisions. Unsupported features are reported explicitly (M5).

#### EC-03: GTE-style implicit state

**Native owners:** `Core/Math/Projection.hpp` (`RotateTranslateVertex`, `ProjectVertex`), `Core/Math/Records.hpp`
and `Render/FrameProjection.hpp`.

**Retired ([#495](https://github.com/JEschete/VS-NativePort/issues/495)).** The register bridge (`Core/Gte.hpp`,
`Core/Gte.cpp`: its `GteState`, load/execute/store operations, MAC/IR values, screen/depth FIFOs and flags) is deleted.
Every caller passes its transform and projection and receives the results as values.

**Status (#51, explicit transform slice):** `Core/Math/Projection.hpp` gives RTV0TR and RTPS as functions
(`RotateTranslateVertex`, `ProjectVertex`) of a `Transform3`, a `PerspectiveProjection` and a vertex, returning MAC,
IR, the screen point, depth, depth cue and FLAG with the 44-bit wrap and saturation flags. Room, sky, model,
shadow, transition and effect transformers project through them
with their own view and a per-draw projection snapshot and load no register. The frame projection (screen offset,
distance, depth cue) is one typed `PerspectiveProjection` that Render owns (`Render/FrameProjection.hpp`); the display,
camera, fog, title, ending and gameplay-loop producers set it and every frame-space reader captures it.

World SFX, target-point anchors and talk markers also use explicit frame transforms
and projection snapshots; floating-label passes capture those values at entry.
Effect spline controls and camera attachments rotate through their supplied
transforms without changing shared registers. Field tracking, dialog anchors and
moving-platform shadows project through explicit frame or tagged-bone transforms
without register writes; shadows retain the average of all four clamped depths.
The minimap receives a transform and per-draw projection rather than inheriting
rotation and temporarily replacing the frame screen offset. Weather draws
capture their view and projection and preserve the fourth corner's quarter-depth
for splashes without changing shared registers. Particle centres and velocity
leads share a captured per-particle view/projection, with explicit world transforms
for ground culling. Analyze grids capture their frame or effect view and projection.
Ring/surface services and particle-set renderers own independent projection snapshots;
their actor transforms preserve scratch outputs without shared-register writes.
Five- and nine-sample trail hosts capture their selected view and projection independently;
their origin services capture world rotation and preserve saturated halfword results.
Trail tick-event world positions use explicit raw-MAC transforms. Particle emitters
leave their spawn rotation as owned state for the spawn entry, which saturates
halfwords as before, instead of loading the rotation and clearing the translation
registers. Target-label canvases
capture frame transforms and projections for selected-label anchors. Bone-trail
ticks also capture their view and projection. The registered segment entry captures
the current frame explicitly; segments retain the average of all four full clamped depths.
Target-volume wire canvases capture frame views and projections while retaining
quarter-depth fading and ordering. Spell-elevation terrain canvases capture the
frame view and projection on entry and keep quarter-depth ordering. Sphere
volume center depths and the position cursor project through captured frame
views. The staff roll's
ripple captures an unrotated view at its depth and the frame projection, and
projects its cells without the rotation and translation registers. The map
terminal's camera step keeps the view it builds in the area map and the owned
screen's view, and its rooms project through that view and the frame projection
instead of the loaded registers. The gameplay loop, room and minimap draws and
the camera plugin load no view into shared state, and the frame-view load
(F04193) is retired. The far colour is typed Render state (`LiveFarColor` in
`Render/DepthCueLive.hpp`) that map loading and the map terminal set and
depth-cue colouring reads. The event camera turns its shake offsets with
`Core::Math::ApplyMatrixLong`. The vector and matrix records live in
`Core/Math/Records.hpp` (`VS::Core::Math`). The draw and camera tests compute
their expected values through explicit transforms and projections
(`TestSupport/LiveProjection.hpp`) and check that draws leave the frame view and
projection alone.

**Retain:** fixed-point rounding, saturation, clipping and projection rules proven necessary for gameplay/visual parity.
**Replace:** implicit register transactions with explicit transform inputs and result values, or an explicitly owned
math context where state is genuinely required. Do not substitute floating point indiscriminately.

**Retirement gate:** migrated callers use typed math rather than load/execute/store sequences. Boundary-value vectors
exercise saturation, near-plane behavior, winding, negative coordinates and overflow-sensitive cases; independent
contexts do not interfere with one another.
