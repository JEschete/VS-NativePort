# Native Source Port Plan: Per-system designs (engine)

[Plan index](../NATIVE_SOURCE_PORT_PLAN.md) · §6.6–§6.8.2 continue in [SYSTEMS_2.md](SYSTEMS_2.md)

## 6. Per-system designs

Each system lists: responsibility, API sketch, ledger rows it absorbs, Phase 1 work, Phase 2+ work and tests.
These are target designs, not an implemented-feature inventory. See §0.2 and §15 for current behavior;
§14 specifies the migration steps, dependencies and evidence needed to claim implementation.

### 6.1 Core (`Engine\Core`)
- **Responsibility:** fixed-point math, random, timing, logging, assertions, memory arenas, typed handles.
- **API:**
  - `Fixed12` (4.12) and `Fixed16`;
  - `Vec3s`, `Vec3i`, `Mat3x3s`, `Transform`;
  - `RotTrans`, `RotTransPers`, `NormalClip`, `AverageZ`, `Project`, with explicit rounding that matches the original where gameplay depends on it;
  - `Random` (reproduces the original `rand` LCG sequence for replay parity);
  - `FrameClock` (logical ticks; the original's field-based 60/30/20 fps steps).
- **Absorbs:** libgte (41 symbols, 1,489 uses), libc/crt, libetc VSync, `Core.Math` (41 rows), `Core` (44 rows).
- **Tests:** a math oracle against the PsyCross GTE and ps1-tests GTE vectors; LCG sequence; transform round-trips.

### 6.2 Graphics (`Engine\Render`)
- **Responsibility:** everything visible. The game submits *what* to draw, and the backend decides *how*.
- **Model:**
  - `NativeRenderer` owns SDL3 GPU targets, textures and materials. A frame copies submitted triangle/quad
    vertices and sorts `NativeSortKey` by ascending layer, descending depth, then ascending sequence; exact ties
    retain submission order. Sprites and tiles use quads. No ordering-table slots or links enter this API.
  - `LayoutNativeTextRow` fits whole cells on one line, preserving palette changes across scroll steps.
    `SubmitText` submits a laid-out glyph run with an explicit sort key and atlas materials by palette.
    It retains no borrowed text and rejects invalid runs without keeping earlier glyphs. Glyphs can
    interpolate brightness vertically; clipping a feathered row preserves the original scanlines.
  - **Field frames ([#648](https://github.com/JEschete/VS-NativePort/issues/648),
    [#635](https://github.com/JEschete/VS-NativePort/issues/635),
    [#638](https://github.com/JEschete/VS-NativePort/issues/638),
    [#639](https://github.com/JEschete/VS-NativePort/issues/639),
    [#636](https://github.com/JEschete/VS-NativePort/issues/636),
    [#637](https://github.com/JEschete/VS-NativePort/issues/637)):** Desktop and Combat Lab own
    `FieldText` inside the renderer lifetime. `FrameDrawList` keeps submission indices stable for
    post-passes. Texture copies execute in order before material binding. Geometry draws in descending
    depth, newest first on ties. The scene starts at layer 18, with lower layers for foreground UI.
    Rows and capture boundaries follow geometry at the same layer in reverse submission order.
    An optional draw-local scissor intersects the active clip in either buffer without
    changing subsequent draws. Menu dimming samples the current native target;
    framebuffer strips sample the displayed target unless the unrolled previous-frame flag
    selects the active draw target after the swap. Each pass samples one owned snapshot.
    Isolated feedback
    passes clear to transparent so drawn black remains distinct from empty pixels. Status gradients
    and information-box rows shade the composed scene. Each buffer has its own target;
    presentation follows the opposite buffer. The buffer retains its font and records immediate
    picker draws until the next swap ([#667](https://github.com/JEschete/VS-NativePort/issues/667)).
    At a closed frame, field target replacement preserves the displayed picture and pending
    logical draws, updating clips and sampled UVs together. Invalid replacement retains both
    targets. A display reset instead cancels pending runs; until a new picture is displayed,
    only samples requiring that history are refused. Ordinary room entry restores the owned loading
    picture; ready event art can continue across a matching layout without losing either buffer.
  - Materials select flat/Gouraud shading, point-sampled owned images, modulation/raw colour, dithering,
    blend mode and explicit blend coverage. The base path keeps affine mapping and five-bit colour rules.
    At unit scale, integral base polygons use integer triangle weights for half-up texel and tint rounding
    ([#677](https://github.com/JEschete/VS-NativePort/issues/677)). Scaled or fractional draws retain
    floating-point interpolation. Untextured lines cover both integer endpoints. The fragment
    shader selects major-axis samples with signed rounding and interpolates channel differences
    toward zero, so adjacent ribbon segments shorten the second endpoint before submission.
  - **Images:** decoded native images, with an explicit palette row, or RGBA plus a coverage mask become
    texture handles. Handles are never recycled, including after reset or across renderer instances.
    Texture updates replace GPU storage transactionally. The historical page-image renderer is
    isolated in the comparison suite.
  - **Targets/capture:** targets have independent physical and logical extents; viewport and clip are physical
    rectangles. `Capture(target, rect)` owns a GPU texture independent of subsequent target draws/reconfiguration;
    `Readback` returns owned pixels. Neither API addresses PageSpace.
  - **Lifetime:** the device and renderer share an owning thread. Resource changes and capture require a closed
    frame; `AbortFrame` drops pending draws, and reset releases all handles and presentation state. Failed
    submissions report errors rather than falling back to compatibility. SDL retains in-flight GPU resources
    until submitted work no longer needs them.
  - **Live reconfiguration:** at a closed-frame safe point, `Reconfigure` allocates and fills a replacement target
    before swapping its handle and selected presentation. Failure retains the old target, output and history
    epoch. Success nearest-scales the prior image, retires the old target and advances the epoch; consumers
    must discard interpolation history and derive their next viewport from the new description. Owned captures
    remain independent. No restart or game reload is required.
  - **Presentation:** `Device::PresentNative` blits the selected native target to the swapchain with letterboxing.
    Both hosts capture the selected target. CPU-image presentation remains for decoded movies and
    Combat Lab's own tools. A successful acquisition with no texture skips presentation only after successful
    submission. Other presentation errors fail the host operation ([#736](https://github.com/JEschete/VS-NativePort/issues/736)).
    There is no compatibility fallback.
- **Adoption:** [#604](https://github.com/JEschete/VS-NativePort/issues/604) adopts the complete publisher/developer
  logo sequence through `TitleLogos`, including fades, skip timing, double buffering and cancellation cleanup.
  [#556](https://github.com/JEschete/VS-NativePort/issues/556) uses the same renderer for the title menu,
  staff roll and clear results. Both ending stages share the same pair of targets. The title releases its
  target before opening the shared file picker. These are base presentation paths, not enhancement toggles.
  See [EC-01](EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer) for the regression gate.
- **Comparison boundary:** `LibGpu` and the page renderer belong only to `VS.Tests` (#637).
- **Phase 1:** native resolution 320×240 (and the 512/640 modes the game uses), point sampling, affine mapping, dithering optional. Parity first.
- **Phase 2:** resolution scale, widescreen, perspective-correct mapping, sub-pixel vertices, 60 fps interpolation (the queue stores previous transforms).
- **Tests:** native GPU output and lifetime fixtures, isolated compatibility comparisons, and matched native
  captures; original-game reference captures use RetroArch. Native reconfiguration fixtures exercise the
  preparation-only enhancement path; players and preferences cannot enable those fixtures.
- **Field aspect** ([#90](https://github.com/JEschete/VS-NativePort/issues/90),
  [#92](https://github.com/JEschete/VS-NativePort/issues/92)): one Enhanced `aspect-ratio` control.
  A field plan owns its width through the displayed swap. Scene coordinates retain the original
  projection; horizontal margins expand clipping and capture with no change to the simulation.
  Explicit story cameras, painted backdrops, standalone screens and movies retain authored framing.

### 6.3 Audio (`Engine\Audio`, `Audio::Seq`)
- **Responsibility:** music, SFX, voice/XA streams.
- **Model:**
  - sfizz (D23) renders instruments from SFZ regions and decoded 16-bit PCM WAV samples produced by `VS.Extract`.
  - `Audio::Seq` retains AKAO timing, ordering, channel state, priorities and transitions; it submits ordered note/control operations to sfizz instead of driving SPU registers.
  - SDL3 output receives the native float mix at 48 kHz. Audio-thread ownership, buffering and the simulation-to-sample clock are part of M5's acceptance.
  - Reverb presets and unsupported noise/FM behavior must be explicitly mapped or listed; no success-shaped hardware-register shim.
  - `StreamPlayer` plays the FLAC streams converted from XA.
- **Sequencer:** the decomp's AKAO sequence interpreter (in `Audio`, 254 rows) is copied and becomes `Audio::Seq`. It
  retains its bytecode and ordering while binding native sample assets and voice controls. Decoded `*.seq.json` event
  lists remain planned; no second event sequencer is introduced.
- **Absorbs:** libspu (36), libsnd (2) via typed native sample, voice, mixer and stream APIs; SPU register and RAM compatibility surfaces are retired as their callers migrate.
- **Phase 2:** better resampling, optional interpolation modes, volume channels, replacement music hooks.
- **Backend:** D23 selects SFZ + WAV instruments played by sfizz through the ported AKAO sequencer. M5 defines the supported fidelity and explicitly lists unsupported behaviors.
- **Tests:** sequence-event traces versus a reference capture; ADPCM decoder versus known vectors; rendered samples and lifecycle/transition checks.

### 6.4 Video (`Engine\Movie`)
- **Responsibility:** FMV playback (the movies in `TITLE.STR`, converted to `Native\data\movies\*.mkv`).
- **Model:** libwebm incrementally demuxes Matroska, dav1d decodes AV1, and dr_flac decodes the audio track. A move-only `PlaybackSession` exposes an RGBA frame view and audio-clock status; the audio source queue is bounded to 100 ms. Consumed audio samples drive presentation, with logical-tick and monotonic fallbacks. VS.Extract does the STR → AV1 conversion up front with ffmpeg (extract time only; [ASSET_PIPELINE.md](../ASSET_PIPELINE.md) §6.7).
- **As built:** the title intro owns a `PlaybackSession`; Desktop copies its RGBA frame into the presentation buffer and uses the GPU image path, not page-space movie pixels. Skipping or finishing the picture stops video decoding, while the title host pumps audio through the 4401-tick soundtrack tail. Pause and seek are unsupported; explicit close releases the session and a new session starts from the beginning. The file is `Native\data\disc\MOV\TITLE.STR.mkv` (AV1 CRF 18, full range; FLAC). The adopted title slice is verified in #53; broader EC-08 compatibility retirement remains separate.
- **Absorbs:** libpress (13 symbols) via shim → migrated; `Video` (15 rows); the title movie functions (`_initIntroMovie`, `_playIntroMovie`).
- **Reuse:** none at runtime. jpsxdec decodes are the reference used to validate the conversion.
- **Tests:** PSNR ≥ 45 dB of decoded MKV frames against a jpsxdec decode; frame count and duration equal.

### 6.5 Input (`Engine\Input`)
- **Responsibility:** devices → actions.
- **Model:**
  - `Action` enum (the sixteen PS1 controls, `Input/Actions.hpp`) and `ActionSet`/`ActionState`, kept separate from physical keys and gamepad controls.
  - A `PadState` with the original PS button bitmask for Phase 1 parity (the game logic reads it).
  - SDL3 gamepad and keyboard bindings (`Input/Bindings.hpp`, #52): a versioned JSON file, `config\input.json` beside
    the executable by default (`--input-config` overrides it), shared by `VS.Desktop` and the Combat Lab. A missing
    file is created with the original default layout. Any problem (invalid JSON, a duplicate key, an unknown action,
    key or control, a key or control bound to two actions, a host-reserved key, or a bad version or trigger
    threshold) rejects the whole file: the defaults apply, the file is never overwritten, and every problem is logged
    and recorded as an `input.bindings` trace event; Release Desktop also shows them in a warning box. Bindings load
    only while the devices are enabled, so `--scripted` runs never read the file. Limits: the analog sticks are not
    bindable, and the launcher does not forward `--input-config`.
  - Rumble (the title's Vibration option) maps to SDL rumble.
  - Typed device settings (`Input/Settings.hpp`, #52): `DeviceSettings` holds a `SoundOutput` and a `Vibration`,
    decoded from the native settings' preserved byte values the way the devices applied them. `Sound_SetSpeakerMode` selects mono only
    for 1 (25AC.c:451), and the motors run for any nonzero vibration byte (main.c:1653). `LiveDeviceSettings` reports
    a byte other than 0 or 1 once per distinct pair, and writes store 0 or 1. A soft reset restores
    `DeviceSettings{}`, stereo with vibration on (main.c:1764-1765). Divergence: a corrupt mono byte of 2 stays stereo,
    as `Sound_SetSpeakerMode` applied it; the original title's `initEnvironment` normalized it to mono (22C.c:1487),
    and the Options menu opened on an out-of-range row (88.c:454).
  - Consumers are split. **Immediate device consumers** apply a change at once: the audio output
    (`Audio::LiveSetSoundOutput`, from the title Sound menu, the Options menu and a loaded save) and the pad motors
    (`LiveRumble`, gated by vibration and applied through `InputSystem::RequestRumble`). **Session/gameplay consumers**
    read the Options flags (`Menu::Options::Settings`: puzzle mode, ability timing, weapon and armour status, cursor
    memory, information, simple map) through the owned `Input::LiveSettings()` value when they act (#489).
    Its flags are native fields, its ability bindings are arrays, and menu backups copy the value rather than bytes.
    Explicit memory-card codecs preserve the original 32-byte settings layout; native JSON retains its existing schema.
  - The title menu reads `LiveActions()` (player 1's held and newly pressed `ActionState`) and turns it into
    `Title::MenuCommands` through `MenuCommandsFor`, so it reads no legacy controller globals. Other readers use typed
    buttons/sticks/ports. Poll/reset writers share the owned `ControllerState`; the legacy globals and layout headers
    are retired under [#489](https://github.com/JEschete/VS-NativePort/issues/489).
- **Absorbs:** libpad (25 symbols, 544 uses), rewritten at copy time (R); `Input` (17 rows).
- **Phase 2:** remapping UI, per-device prompts.
- **Tests:** binding resolution and file validation (`[input-bindings]`); pad edge detection (pressed/held/repeat) matching the original repeat timings.
