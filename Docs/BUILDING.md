# Building Vagrant Story Native

This file is the single source of truth for getting from a fresh clone to a playable build.
**Keep it current:** any change to prerequisites, scripts, dependencies, output layout or the extraction
step must update this file in the same commit (plan D19).

> **Recorded checkpoint, not a fresh build claim.** See [HANDOFF.md](HANDOFF.md)
> for the source revision, uncommitted work, validation scope and current priority.
> Native save/load prompts now require `VS.Extract.exe text <datadir>` once
> for an existing extracted tree (full extraction includes it). This creates
> editable `text\strings.en.json`, font metrics and a PNG atlas without
> changing the original disc files. See ASSET_PIPELINE §5.1 for layered edits
> and the deliberately partial font/string coverage.
> Debug/Release results and exact replay procedures are retained in the
> [archived handoff history](https://github.com/JEschete/VS-NativePort/blob/8db4f46e292aa19c382807757786d6f07f65c71c/Docs/HANDOFF_HISTORY.md).
> Run the commands in sections 4 and 7 for your revision.
> After the extraction step (§5), `VS.Desktop`
> runs the original boot and title code: NOW LOADING, the publisher and developer logos, the intro movie with the
> opening music, the title screen and its menu (New Game / Continue / Vibration / Sound), driven by gamepad or
> keyboard. Shared room/actor geometry, dialogue, and facial texture animation render in attract and early
> New Game scenes. The manor splash and the reported room-AI/condition-snapshot crashes have focused fixes;
> rendering parity, full cutscene motion, and interactive combat remain incomplete. Audio control timing
> advances. Native audio plays title-menu sounds, prologue music and SFX through sfizz and SDL,
> including the game's stereo/mono setting. Device-demand rendering keeps active voices playing during
> gameplay-thread stalls. All 83 nonempty wave banks import; noise/FM and original reverb presets are
> implemented. Supported effect/dialogue streams and ending XA use native assets and output.
> Full-content listening parity and memory-card support are not established.
> See [HANDOFF.md](HANDOFF.md) for the verified captures, tests, and remaining limits.
> Planned items are marked ⏭ and turn into normal instructions when they land.

---

## 1. Requirements

### 1.1 To build and play

| Requirement | Version | Notes |
|---|---|---|
| Windows | 10 version 1903+ or 11, x64 | x64 only (plan D4); embedded UTF-8 process manifests support non-ASCII asset paths |
| Visual Studio | **2026 (18.x)**, any edition | The VS 2022 Clang toolset is not tested. |
| VS workload | **Desktop development with C++** | |
| VS components | **C++ Clang Compiler for Windows**, **MSBuild support for LLVM (clang-cl) toolset**, **vcpkg package manager** | All projects use the `ClangCL` toolset. vcpkg is the copy bundled with VS (`$(VCInstallDir)vcpkg`); you do not need a separate vcpkg install or `vcpkg integrate`. |
| Git | any recent | |
| Internet on the first build | | vcpkg builds and caches SDL3, SDL_shadercross/DXC, Catch2, nlohmann-json, dav1d, libwebm, dr_libs, sfizz, libchdr, lodepng and SQLite. Allow several minutes initially. |
| **Your own copy of the game** | Vagrant Story (USA), **SLUS-01040** | See §3. No game data is in this repository. |
| FFmpeg | 6.0+ with the `psxstr` demuxer and `libsvtav1` (preferred) or `libaom-av1` | Needed only by the extractor, to convert the intro movie (ASSET_PIPELINE §6.7); found on `PATH` or given with `--ffmpeg`. `winget install Gyan.FFmpeg` gives a suitable build. Gyan's "essentials" build has no `libsvtav1`, so it uses the slower `libaom-av1`. It is never linked or shipped. |

Tested configuration: VS 2026 Community 18.10, MSVC 14.51, Windows SDK 10.0.28000, ffmpeg 8.1.1.

An MSBuild-only installation is insufficient: the selected VS instance must also
contain the C++ MSBuild targets, Windows SDK and ClangCL components above.
The build wrapper selects the latest instance advertising MSBuild; it does not
currently verify that instance's C++ components before invoking it.

### 1.2 Only for working on the port itself (not needed to play)

| Requirement | Used by |
|---|---|
| Python 3.10+ with the `.venv-3` environment and `python -m pip install -r tools\requirements.txt` | Port tools and pinned Google-style/static-analysis checks; see [QUALITY.md](QUALITY.md) |
| Node.js 22+ and `npm ci --prefix tools/lint --ignore-scripts` | Pinned first-party clone detection |
| Optional: `git submodule update --init` | Fetches the Ghidra PSX loader. It is not needed to build. The decomp submodule `resources\rood-reverse` was removed (plan D2); tools that still name it or `rood-reverseWin` are retired. |
| Optional: external reference tools | See [TOOLS_INVENTORY.md](TOOLS_INVENTORY.md) |

The retained environment on this development machine is `.venv-3` (Python
3.14.3). Reuse it rather than creating `.venv`, `.venv-1` or `.venv-2`:

```powershell
.\.venv-3\Scripts\Activate.ps1
python --version
```

Activation affects only that shell. Without activation, invoke
`.\.venv-3\Scripts\python.exe` explicitly for Python tooling. On a fresh clone
only, create it with `python -m venv .venv-3`, then install the documented
requirements. Select the same interpreter in VS Code; do not recreate it if
it already exists.

`resources\rood-reverse-noprompt` is an optional, ignored local-only reference
checkout. It is not a submodule and is not fetched by the command above; its
own Git history and local edits are retained. Neither it nor the registered
references are runtime dependencies.

---

## 2. Get the source

```cmd
git clone https://github.com/JEschete/VS-NativePort.git
cd VS-NativePort
```

### Tester ZIP (no build tools required)

The Windows tester package includes `VS.Launcher.exe`, the Release game and
extractor, app-local MSVC/runtime DLLs, dependency checks and license notices.
See [TESTER_RELEASE.md](TESTER_RELEASE.md) for the complete first-run flow.
The launcher has disc (`.cue`, `.bin` or `.chd`), save-folder and FFmpeg pickers,
a Play button, a download link and an optional winget installation action. The
disc is checked before setup. Unsupported editions/layouts fail explicitly.
First-launch saves default beside the executable; disc/FFmpeg fields are blank.
Only that user's own local settings are restored on later launches.

Play prepares assets in `assets` beside the executable (or in an explicit
`--state-dir`). It runs the existing C++ `extract` (including movie/streams) and
`audio` bank stages, then checks the manifest/output files and writes a
versioned completion inventory. Later plays check source identity and all
inventoried file sizes before reuse. This is the current extraction pipeline,
not the deferred all-format native conversion described in section 5.
Replaced asset sets are deleted after successful activation; staging leftovers
are cleaned at the next launch. Saves default to the local `saves` directory;
selected external folders remain supported through `--save-dir`. The launcher
migrates legacy AppData state once; see [TESTER_RELEASE.md](TESTER_RELEASE.md).

Build Release, then create the local ZIP:

```powershell
.\tools\release\package-release.ps1 -Version '0.0.9'
```

The packager refuses existing output names, uses an explicit binary whitelist
and includes no disc images, extracted assets, captures or BIOS. Its
`release.json` records source revision, dirty state and packaged-file hashes.
Use the release's numeric Git tag as `-Version` and upload the ZIP unrenamed.
The launcher compares its `release.json` version with GitHub's latest release
tag, and only installs the exact asset `VS-NativePort-<tag>-win-x64.zip`. Any
other release shows a link to its page instead. Builds without a numeric
`release.json` version, including `build\<Config>`, are never replaced.

Opt-in update checks: `VS.Tests.exe "[.network]"` downloads the published 0.0.8
package from GitHub, and `VS.Tests.exe "[.package]"` stages the ZIP named by the
`VS_UPDATE_TEST_ZIP` environment variable.
FFmpeg remains external; the package does not require Visual Studio, Python,
Node.js or developer-specific paths. Setup checks that the selected FFmpeg has an
AV1 encoder before extracting. Movie conversion is limited to two encoder threads
to avoid unbounded first-run encoder parallelism.

---

## 3. Provide the game disc

You need a 1:1 dump of **Vagrant Story (USA), SLUS-01040**: one `.bin` (MODE2/2352, raw sectors) plus its `.cue`.
A single-track CHD of that dump also works with the launcher and with `VS.Extract`.
Put both files here (the folder is git-ignored):

```
disks\SLUS-01040.bin
disks\SLUS-01040.cue
```

The `.cue` must name the `.bin` by file name, e.g. `FILE "SLUS-01040.bin" BINARY` / `TRACK 01 MODE2/2352`.
The dump this project is developed against has `SLUS-01040.bin` **SHA-1 `38C63DB6C49A06B91D87CD5A4E31B1EC68FE212C`**
(750,643,152 bytes). Check yours in PowerShell:

```powershell
Get-FileHash disks\SLUS-01040.bin -Algorithm SHA1
```

The tester launcher requires that exact dump, additionally checking SHA-256
`25221D7F8FDB2C4490AF12D9E82F0E58BDD6ACB43387F9082B3C5E79DFE090C0`.
It verifies every BIN byte before extraction or Play, even for an existing cache,
and denies concurrent writes/deletion while setup uses the image. File names may
vary, and a BIN can be selected without a CUE. A CUE's single-track layout must be
correct; if the BIN it names is missing, the BIN with the CUE's own name is used,
or else the only BIN in that folder. A CHD is decompressed and its sectors must
match the same size and checksums. Wrong size, checksum, region or layout is a
blocking error, not a warning.
The developer extractor remains a general offline tool; using it directly does
not certify compatibility with this tester build.
A `.bin` containing only cooked 2048-byte sectors, or an extracted file folder, is **not** enough: the intro movie and
the ending audio live in raw form-2 sectors.

---

## 4. Build

### 4.1 Command line

```cmd
build-native.cmd
build-native.cmd Release
```

`build-native.cmd` finds MSBuild with `vswhere`, restores the vcpkg packages (into `vcpkg_installed\`), and builds
`VagrantStory.Native.sln` for x64. The default configuration is Debug. Up to four
additional arguments after the configuration are passed to MSBuild.

Compilation runs at most `VS_JOBS` clang-cl processes at once across all projects (default 8, set in
`Directory.Build.props`); without that limit each project would start one per logical processor and `/m` would build
several projects at once, which exhausts memory on many-core machines. Raise or lower it with the environment variable
(`set VS_JOBS=4`) or `/p:VS_JOBS=4`. The quality tools use the same variable.
In PowerShell, prefix repository scripts with `.\`: use `.\build-native.cmd`
and `.\test-native.cmd`.

If the wrapper selects an MSBuild-only instance while a complete C++ instance is
also installed, invoke the latter directly. For example, for the documented
Community installation (adjust the path to your actual complete instance):

```powershell
& 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe' .\VagrantStory.Native.sln /m /restore /p:Configuration=Debug /p:Platform=x64
```

This does not bypass missing prerequisites; the selected instance must have the
C++ targets, ClangCL, Windows SDK and bundled vcpkg components from section 1.

### 4.2 Visual Studio

1. Open `VagrantStory.Native.sln`.
2. Pick **Debug | x64** or **Release | x64**.
3. Set **VS.Desktop** as the startup project (it is the default).
4. Press F5. The first build restores the vcpkg packages automatically.

### 4.3 Output

Everything goes to `build\<Config>\` (git-ignored):

| File | What it is |
|---|---|
| `VS.Desktop.exe` + runtime DLLs | the game; native GPU drawing also requires `SDL3_shadercross.dll` and `dxcompiler.dll` |
| `VS.Extract.exe` | the asset extractor (§5) |
| `VS.Launcher.exe` | native Windows tester setup, asset verification and Play |
| `VS.Tests.exe` | unit tests |
| `VS.CombatLab.exe` | standalone live encounter editor and production combat host |
| `vs-native.log` | the log written by `VS.Desktop` at run time |

Every source compiles as C++ with warnings as errors (`/W4 /WX`), conformance mode and signed plain `char`; no
file has relaxed per-file settings (#483). Compatibility options are in
[Directory.Build.props](../Directory.Build.props). A warning-free build is not proof of correctness: pointer/ABI,
bounds, and uninitialized-value behavior still need source and runtime review.

### 4.4 Source quality

Native sources use Google C++ conventions. Run `quality-native.cmd` for the fast
no-new-debt gate and `quality-native.cmd --changed --tidy` for compilation-based
analysis of changed owned code. Reports go to `build/quality`; reference sources
are excluded from the default style scope. See
[QUALITY.md](QUALITY.md) for setup, precise scope, baseline policy, and controls.

### 4.5 Standalone Combat Lab

After extracting the data, run `build\Debug\VS.CombatLab.exe` (or Release) for a
live room/enemy/quantity/placement editor without launching `VS.Desktop` or its
title/prologue. Combat uses the shared production code. See
[COMBAT_LAB.md](COMBAT_LAB.md) for controls, presets, extensive per-run logs,
verified scenarios and current same-zone/loadout/coverage limits. This is not a
claim that all enemies, items, spells or abilities are complete.

### 4.6 Local state and evidence retention

The `build\` tree contains both reproducible outputs and retained evidence. It is
not a disposable directory as a whole. Keep its root limited to build outputs and
tool state; evidence lives under `build\evidence\`.

| Local contents | Retention rule |
| --- | --- |
| `build\Debug\obj`, `build\Release\obj`, compiler intermediates | Rebuildable when no build/debug/run is using them; never clean an active configuration. |
| Executables, DLLs and PDBs under `build\<Config>` | Rebuildable, but retain the matching binary/symbol set for unresolved crashes or evidence that cannot be reproduced from its recorded revision and dirty state. |
| `build\port` and module-data/index outputs | Regenerable tooling state, not an excuse to regenerate over conflicting edits; preserve inputs and finish active generator work first. |
| `build\quality`, named replay/capture directories and reference captures | Retain cited logs, manifests, metrics, PCM/images and before/after failure evidence with revision, configuration and inputs. A passing run does not make earlier failure evidence disposable. |
| `build\<Config>\combat-lab` | Retain per-run logs and user presets, including `last-scenario.json`; these are not compiler intermediates. |
| `build\duckstation` | Local portable reference setup, settings and possible captures/state; do not confuse it with a throwaway compiler cache or modify the installed emulator. |
| `Native\data`, `disks`, `SLUS-01040`, local reference checkouts and mods | User-owned/imported data or references; not part of build-output cleanup. |
| `vcpkg_installed` and package caches | Restorable dependency outputs, but leave them intact during active audio/build work. |

Use a dedicated `build\scratch\<experiment>` path for future explicitly
disposable runs, separate from named evidence runs. Before removing an older
run, check its citations in the
[archived handoff history](https://github.com/JEschete/VS-NativePort/blob/8db4f46e292aa19c382807757786d6f07f65c71c/Docs/HANDOFF_HISTORY.md),
[COMBAT_LAB.md](COMBAT_LAB.md) and the relevant issue. Preserve or deliberately
archive referenced evidence first; unknown provenance means retain it.
Do not commit or attach disc-derived captures, audio, dumps or BIOS files.

Layout of the `build\` root:

| Entry | Contents |
| --- | --- |
| `Debug\`, `Release\`, `Coverage\` | MSBuild outputs and intermediates. |
| `player\`, `duckstation\`, `disc\`, `port\`, `naming\`, `quality\`, `releases\` | Tool and runtime state that scripts or sources reference by path. |
| `ghidra\`, `ghidra-loot-*\`, `loot-reference-data\` | Retained reference data. |
| `runtime-snapshot-tests\`, `test-*\` | Scratch roots the test executable creates and recreates. |
| `scratch\<experiment>\` | Disposable output of one-off runs; delete freely. |
| `evidence\<group>\` | Evidence runs and logs that docs or issues cite, one `issue-<N>\` folder per issue, plus `captures\`, `startup-baseline\`, `portability-migration\` and `misc\`. |
| `evidence-archive\` | Older evidence that nothing cites, by cleanup date. |

Write new evidence straight into `build\evidence\issue-<N>\` and put disposable
output under `build\scratch\<experiment>`; do not add loose files to the root.

**Never move or delete an evidence directory with PowerShell `Move-Item` or
`Remove-Item`, or with `shutil`, without first checking it for junctions.** Proof
runs sometimes link their data root to the live `Native\data\<name>` folders. A
move that falls back to copy-and-delete follows those links and deletes the
extracted data (this happened during the 2026-11-24 cleanup and needed a full
re-extraction). Check with
`Get-ChildItem <dir> -Recurse -Force -Attributes ReparsePoint`, remove links
with `cmd /c rmdir <link>` (it removes the link, not the target), and prefer a
plain copy of the needed data to a junction in new proof runs. The 49 links under
`build\evidence*` were removed, so older proof directories no longer carry their
data view; recreate it from `Native\data` if a run has to be repeated.

The 2026-11-24 cleanups made this layout. The first moved 80 uncited
capture/reference directories and 268 loose logs (about 673 MB) into
`build\evidence-archive\20261124-build-cleanup\`; the second moved the remaining
359 loose issue logs, captures and run directories from the root to
`build\evidence\<group>\<same name>` and rewrote the paths cited by the handoff,
the asset-pipeline document and the verification ledger. A cited name such as
`build\issue-210-lifecycle` is now `build\evidence\issue-210\issue-210-lifecycle`;
issue comments written before the move keep the old path. Both `MOVES.json`
manifests (`build\evidence-archive\20261124-build-cleanup\` and `build\evidence\`)
map every entry to its old path, so moving an entry back restores it.

---

## 5. Convert the game data (asset extraction)

**Planned ⏭ (Docs\ASSET_PIPELINE.md):**

```cmd
extract-native-assets.cmd
extract-native-assets.cmd --disc D:\path\to\SLUS-01040.cue --ffmpeg C:\path\to\ffmpeg.exe
```

- This converts **every** file on the disc into modern formats under `Native\data\` (git-ignored): JSON, glTF,
  PNG, WAV, FLAC and AV1 MKV. It writes `Native\data\manifest.json`.
- Run it once after cloning, and again whenever the extractor changes. The game tells you when that is needed.
- Runs are incremental. `--force` rebuilds everything.

**Today (required before running):**

```cmd
build\Debug\VS.Extract.exe extract disks\SLUS-01040.cue Native\data
build\Debug\VS.Extract.exe extract disks\SLUS-01040.cue Native\data --ffmpeg C:\path\to\ffmpeg.exe
rem Diagnostic: list the disc's files.
build\Debug\VS.Extract.exe list    disks\SLUS-01040.cue
build\Debug\VS.Extract.exe banks   Native\data
build\Debug\VS.Extract.exe streams disks\SLUS-01040.cue Native\data
rem Rewrite catalogs\ for an existing data directory without re-extracting.
build\Debug\VS.Extract.exe catalogs Native\data
rem Convert paired background images first, then their typed FAR layouts.
build\Debug\VS.Extract.exe images Native\data
build\Debug\VS.Extract.exe backgrounds Native\data
rem Convert rooms (MPD) after the zones.
build\Debug\VS.Extract.exe rooms Native\data
rem Add readable names without reconverting or replacing gameplay edits.
build\Debug\VS.Extract.exe labels Native\data
rem Upgrade recipe IDs, zone fields, animations, archetypes and banks in place.
build\Debug\VS.Extract.exe authoring Native\data
rem Import only encyclopedia definitions and their shared native text.
build\Debug\VS.Extract.exe bestiary Native\data
```

- `images <datadir>` upgrades GIM identities while preserving valid native edits;
  `events <datadir>` migrates compatible event references. Invalid or source-stale
  GIM data requires explicit `images <datadir> --force` reimport.
  See [image authoring](pipeline/IMAGES.md).
- `backgrounds <datadir> [--force]` converts the four supported `BG\*.FAR`
  layouts into `backgrounds\<stem>.background.json`, recorded as
  `far-layout-json` version 1 in `manifest.json`. Full `extract` runs it after
  image conversion. On an existing tree, run `images` first when the paired
  TIM/FAR sources changed; the layout converter requires current PNG/sidecar
  outputs. Unchanged inputs retain and validate authored JSON edits; `--force`
  explicitly reimports and replaces them. Missing/stale images, invalid
  rectangles, malformed grids and unsupported depth codes are errors.
  Edit `image_id` to select another registered native image.
  Its version/schema checks run when a background is loaded,
  so older data trees need this command even if they reach the title screen.
  See [ASSET_PIPELINE.md §6.4.1](pipeline/BACKGROUNDS.md#641-far-background-layouts)
  for the format, proven room bindings and remaining authoring gates.
- `rooms <datadir> [--force]` (also run by `extract`) converts every `MAP\*.MPD`
  into `rooms\<slug>\` JSON and glTF (`mpd-room` version 15), which the game
  loads, after the zones, enemies and actions; unchanged sources keep edits.
  See [ASSET_PIPELINE.md §6.3](pipeline/ROOMS.md).
- Other successful conversion commands also add optional, informational `display_name`
  labels to native CSV/JSON/glTF metadata. For an existing tree, use `labels`:
  it preserves the original fields and existing custom labels. Only
  `labels Native\data --force` refreshes those labels; unlike conversion
  `--force`, it does not regenerate gameplay data. Rebuild consumers before
  annotating data used by an older build. See [ASSET_PIPELINE.md](ASSET_PIPELINE.md)
  section 1.2 for sources, binary companions and remaining name work.
- `authoring` (also run by `tables` and `extract`) gives recipes semantic IDs
  (keeping explicit legacy aliases) and named domains, and moves unread record
  bytes and placeholder tails to import-only provenance. Trees with `raw.byte*`
  recipe columns refuse to load until it runs. Keep listed import files: exact
  offline reconstruction needs them. See [ASSET_PIPELINE.md](ASSET_PIPELINE.md)
  section 6.8 for the rules and remaining §4 work.
- `authoring`, `tables` and `extract` also import the native material catalog
  from the executable's G01905 table. Existing trees need
  `VS.Extract tables Native\data` (or `authoring Native\data`) before the
  workshop can combine materials. `catalogs\items\materials.csv` uses semantic
  `material.*` IDs and primary-stat modifiers; its schema is beside it. Unread
  class, affinity, DP and reserved values stay in
  `catalogs\items\import\materials.json`; `authoring` moves old columns there.
  Normal reruns preserve edits; `tables --force` reimports.
- `bestiary <datadir> [--force]` imports the native encyclopedia definitions
  and text without reconverting neighboring tables. `tables`, `authoring`,
  and full `extract` also include it. Existing trees need this import before
  opening the encyclopedia; there is no raw MON.BIN fallback.
  Edit `catalogs\enemies\bestiary.csv` and `text\strings.en.json`, or supply
  ordered CSV/text layers. Keep `catalogs\enemies\import\bestiary.json` for
  exact offline reconstruction. The shared text producer preserves the save
  contributor; forcing bestiary does not replace save prompts. See
  [ASSET_PIPELINE.md §4.3](pipeline/GAMEPLAY_CATALOGS.md#43-native-encyclopedia-definitions-499500).
- `enemy-bindings <datadir> <bindings.csv> [--force]` writes the
  [enemy identity](pipeline/ENEMY_IDENTITY.md) mapping, and
  `enemies <datadir> <bindings.csv> [--force]` publishes the enemy graph from
  it; `extract` runs both, keeping an existing
  `<datadir>\enemy-source-bindings.csv`. Reruns retain edits; force cannot
  regroup identities. See
  [source binding intake](pipeline/ENEMY_SOURCE.md#source-binding-intake).
- `authoring` upgrades supported ZND table versions without changing decoded
  records; `tables` upgrades first. Do not use `--force` just to rename columns:
  it replaces native edits. [Zones](pipeline/ZONES.md) defines supported versions,
  aliases, named domains, reserved bytes and exact-preservation gates.
- Writes `Native\data\disc\<disc path>` for every file and `Native\data\files.tsv` (sector, size, form, path).
  Files not converted yet are copied as they are (form `raw`); the intro movie becomes `MOV\TITLE.STR.mkv` (AV1 +
  FLAC, form `mkv`). Effect and ending audio are imported separately under `audio\streams`;
  the ending's legacy sector-data row remains `stream`, not a raw readable disc file.
- `extract` finishes by writing `Native\data\catalogs\assets.json` and `audio.json` (#47). `assets.json`
  names every `raw` file with a stable asset id (`asset.` + the lowercase disc path, `/` → `.`,
  e.g. `asset.music.music000.dat`), its size and its original path/sector as provenance. `audio.json`
  maps the executable's music, sound-effect and wave-bank tables and the menu sound files to those ids.
  The importer reads the tables from `SLUS_010.40` and refuses an entry whose sector, directory or
  whole-sector size does not match an extracted file. A failed import leaves the previous catalogs.
  `catalogs` rewrites them for an existing data directory; the output is identical on a second run.
- The game, Combat Lab and launcher refuse to start without valid catalogs and say which command to run.
  An invalid catalog names the file, JSON pointer and rule it broke. They also refuse a data directory
  whose `manifest.json` lacks a current output for a required startup converter, including each sound bank
  (`wave-bank`), the ending XA (`xa-flac`) and the movie (`str-mkv`), and say to run `extract` again.
  Pipeline version 10 invalidates version-9 workshop caches; increment it when prepared output schemas change.
- Run it again after an extractor change; the converters replace one `raw` form at a time.
- With FFmpeg available, it stops with an error if FFmpeg has no AV1 encoder or the movie conversion fails.
  Without FFmpeg, it lists the movie unconverted and warns.
- `extract` converts all 83 wave banks into named-envelope JSON (`authoring` upgrades v1), mono PCM16 WAV and SFZ under
  `Native\data\audio\banks` and records each in `manifest.json` (converter `wave-bank`); the 18 one-byte
  zero bank files are placeholders. The `banks` command reconverts them for an existing data directory:
  only changed banks, or all of them with `--force`. WAVE0069 supplies MUSIC016, WAVE0091 supplies
  MUSIC110, and WAVE0011 supplies MUSIC054 on entry to the dungeon; menu banks alone do not supply
  these music tracks. Missing banks are reported, not replaced with fabricated audio. The older WAVE0032 articulation layout,
  exact-end records and erased final DMA padding are supported; unavailable slots are logged.
  Reimport after the fidelity update so SFZ pitch-bend range/smoothing matches native FM rendering.
  Successful import is not evidence that every music track has been listened to.
- The `streams` command updates existing installations without reconverting the movie. It imports
  113 effect streams as WAV/SFZ plus metadata, and the ending XA as FLAC. It requires the original
  raw-sector disc for XA and FFmpeg on PATH (or `--ffmpeg <path>`). Full `extract` also runs this step.
  The XA importer preserves the original 443.52-second cadence rather than concatenating duplicate
  sectors. Missing or invalid native stream assets are reported at playback.
- sfizz 1.2.3 is pinned in `tools\vcpkg\ports\sfizz`. vcpkg builds its DLL with MSVC; native projects retain
  ClangCL and consume the C API. The overlay statically includes its bundled WavPack dependency.
  No separate sfizz checkout or standalone dependency-build experiment is required.
- libchdr is pinned to a commit in `tools\vcpkg\ports\libchdr` and built as a DLL, so its bundled dr_flac and
  zstd stay out of the game's own symbols. After changing a port's files, touch `vcpkg.json`; MSBuild otherwise
  skips the vcpkg restore.

### 5.1 Recipe patch and mod layers

Workshop tables compile into SQLite when the data store opens. CSV remains
authoritative; validated results are saved as `.cache\catalog.sqlite` under the
data root, which can be inspected with a SQLite browser. Edit the CSVs, not this
disposable cache. The production workshop reads the compiled records.

Unchanged inputs load the cache read-only into an immutable snapshot, avoiding
CSV parsing and compilation. The snapshot releases the disk handle so Windows
can atomically replace the cache while an older data-store generation remains
alive. Cache keys hash CSV/schema contents, the compiled schema contract,
`catalog-layers.json`, every selected layer file and its ordered root, and the
compiler version. Timestamp-preserving CSV edits, schema edits and layer
addition/removal/reordering invalidate it. Malformed caches rebuild from source.
Only a successfully typed/validated catalog may publish its cache; failed
compilation leaves the old cache untouched. Cache-write failures use the normal
warning logger and retain the usable in-memory catalog.

To enable layers, create `catalog-layers.json` beside the data root's
`manifest.json`, using the schema in
[`Native\Content\schemas\catalog-layers.schema.json`](../Native/Content/schemas/catalog-layers.schema.json).
For the repository's normal `Native\data` layout:

```json
{
  "schema": "vs.catalog-layers",
  "schema_version": 1,
  "layers": ["../Content/patches", "../../mods/my-mod"]
}
```

Create the listed directories first. Paths resolve relative to this file, not
the process's working directory. Absolute paths are also supported. An absent
configuration means base-only loading; a missing, repeated or invalid configured
root is an error. List patches first and mods in increasing precedence.

Each layer mirrors the base catalog paths. For example,
`mods\my-mod\catalogs\menu\combination-blade-results.csv` can contain:

```csv
id,strength
blade.battle-knife,12
```

Existing keys merge supplied columns; new rows require every semantic column.
Optional `_op` supports `add`, `replace`, `merge` (default), and `remove`.
See [workshop catalog rules](pipeline/WORKSHOP_RECIPES.md#layered-compiled-workshop-catalogs-499)
for directed keys, required fields, aliases and validation.

The last listed layer wins. Multiple layers touching one key are reported in the
content log, with both source files. Duplicate keys within one layer, unknown
columns, invalid values and unresolved references are errors, not defaults.
Failed loads leave the previously published store intact. No base files are
modified. Restart the game to load edits; this is not hot reload.

For example, a layer's `catalogs\items\materials.csv` can contain:

```csv
id,strength
material.bronze,12
```

Workshop formulas use signed 32-bit recipe attributes and material modifiers,
refusing overflow before changing inventory. Native-only materials require an
authored name, explicit appearance reuse and a directed recipe at an active
workshop. Original material restrictions are unchanged.
The class/affinity/DP definitions do not replace the workshop's ingredient
fusion/averaged-DP rules. See [material definitions](pipeline/OUTPUT_AND_TABLES.md)
and [native recipe rules](pipeline/WORKSHOP_RECIPES.md).

**Current scope:** every published catalog family (workshop recipes, materials,
items, bestiary, learning, status, action categories, actions, ending results,
credits font, field locations, puzzle challenges and enemies). Native-only
actions and items keep the gameplay limits tracked in #646, #647 and #648.
Asset-path overrides are not layered (#520). A CSV under a layer's `catalogs`
directory that is not registered in this scope is rejected, not silently ignored.

### 5.2 Native audio assets

`extract` converts the banks and streams. For an existing data directory, the bank and
stream commands update them without reconverting the movie:

```cmd
build\Debug\VS.Extract.exe banks   Native\data
build\Debug\VS.Extract.exe streams disks\SLUS-01040.cue Native\data
```

- `banks` converts all 83 wave banks into versioned JSON, mono PCM16 WAV
  and SFZ under `Native\data\audio\banks` and records them in `manifest.json`.
  WAVE0069 supplies MUSIC016, WAVE0091 supplies MUSIC110, and WAVE0011 supplies
  MUSIC054 on dungeon entry; menu banks alone do not supply these tracks. Missing
  banks are reported, not fabricated. It keeps unchanged banks; `--force` reconverts
  all of them. Successful import is not full-content listening evidence.
- `streams` imports 113 effect streams as WAV/SFZ plus metadata and the ending XA
  as FLAC. Full `extract` also runs this stream step. XA requires the original
  raw-sector disc and FFmpeg on PATH (or `--ffmpeg <path>`); an extracted folder
  cannot supply the ending's raw form-2 audio sectors. The importer preserves
  the original 443.52-second cadence. Missing/invalid assets are reported.
- sfizz 1.2.3 is pinned in `tools\vcpkg\ports\sfizz`. vcpkg builds its DLL with
  MSVC; native projects retain ClangCL and consume the C API. The overlay
  statically includes bundled WavPack. No separate sfizz checkout is needed.

**Planned ⏭:** `extract-native-assets.cmd` wrapping this, with every file in its modern format (JSON, glTF, PNG,
WAV, FLAC) and `--force` / incremental runs.

---

## 6. Run

```cmd
build\Release\VS.Desktop.exe
```

| Option | Meaning |
|---|---|
| `--disc <path>` | Use this disc (`.cue`, `.chd` or extracted folder). By default the exe looks for the `VS_DISC` environment variable, then for `disks\SLUS-01040.cue` (or `SLUS-01040\`) in its own folder or any parent folder, which finds the repo copy in a dev build. |
| `--data <dir>` | The extracted data (§5). By default `Native\data` in the exe's folder or any parent folder. |
| `--verify-all` | Desktop and Combat Lab: hash every required original source/dependency, ignoring cached size/time stamps. Use after tools that preserve file timestamps, or when checking source integrity. |
| `--save-dir <dir>` | Override the native save directory. Use a dedicated ignored directory for tests; the default is `saves` beside the executable. |
| `--input-config <file>` | Read key and gamepad bindings from this file instead of `config\input.json` beside the executable. See [Controls](#controls). |
| `--enhancement-config <file>` | Phase 2 settings; default `config\enhancements.json`, none with `--scripted`. Debug: `--dev-enhancement <t:feature:mode,...>`. |
| `--frames <n>` | Stop after `n` logical ticks (NTSC fields: 60000/1001, approximately 59.94 per second). |
| `--capture <dir> --at <t1,first:last,...>` | Write `frame_<t>.bmp` at individual ticks or every tick in positive inclusive ranges, e.g. `--at 100,200:500`. Ranges are stored without expanding the command line or allocating one entry per tick. A selected tick with no display image records the host's black presentation instead of silently omitting the frame. For continuous comparisons use `--speed 1`; large selections produce one BMP per selected tick, so bound the run and preserve verified lossless video before removing redundant frames. |
| `--press <t:Buttons,...>` | Scripted presses, each held 3 ticks, e.g. `3400:Down,3500:Circle` (names: Up Down Left Right Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Start Select, joined with `+`). |
| `--scripted` | Ignore keyboard and gamepad (only `--press` input). |
| `--fixed-frame-ticks <n>` | Desktop/Combat Lab: advance each AI-budget counter read by `n` (1-262); omit for the clock. Logical ticks and async loading are unchanged. |
| `--speed <n>` | Run `n` logical ticks per real tick (e.g. 8 to reach the title attract scenes, about tick 5300, quickly). |
| `--debug-zone-jump <t:zone:room:x:z>` | Repeatable verification aid: after 30 stable free-control ticks, run the destination's original entry events. Each jump keeps gameplay state unchanged; reports are `debug-zone-jump.json`, then `debug-zone-jump-2.json`, etc. |
| `--log-level <level>` | Engine severity: `trace` (Debug default), `debug`, `info`, `warn`, `error`, `off`. Invalid/missing values fail startup. Structured frames are independent. |
| `--log-channels <names>` | Case-sensitive comma-separated channels, no spaces; default `*`. Filters trace/debug/info, not warnings/errors. Severity still applies. |
| `--trace-frames` | Per-tick snapshots and Trace-level frame markers; off by default. Helper: `-TraceFrames`. Screenshots and `--frames` do not enable it. |
| `--verification-log` | Lighter Debug-level profile, including all frames and VM records. See [Logging](COMBAT_LAB.md#logging). |
| `--player-observations` | Read-only player snapshots; implies frames. Off by default; the [player runner](../Native/Player/README.md) supplies it. No game-side inference. |
| `--trace-effect-paths <first:last>` | Effect paths and frame context for a tick range. Requires `--speed 1`; incompatible with `--verification-log`. |
| `--gpu-validation` / `--no-gpu-validation` | Request or refuse SDL GPU debug mode (driver validation layers); the last one given wins. Debug builds request it by default and Release builds do not, so Release timings and captures measure the shipping configuration. The state SDL actually reported (`off`, `on`, `partial`, `unavailable` or `unreported`) is logged in Debug, recorded as a `render.gpu` trace event and written to `capture.json` beside `--capture` frames. Combat Lab accepts the same flags and records the state in its run `manifest.json`. `tools\test\run_native.ps1` passes them with `-GpuValidation` / `-NoGpuValidation`. |

Release Desktop creates neither gameplay logs nor detailed traces. Logging options
are validated but cannot enable them; frame/player/verification tracing needs Debug.
Extractor/launcher setup failures still report actionable errors.

Startup source checks keep a disposable `.cache\source-verification.json` under
the selected data directory. Only original extracted sources use size/time/hash
stamps; native CSV/schema authoring is not trusted by timestamp. A changed stamp
or expected manifest hash triggers rehashing. Missing, truncated and overlong
sources still fail; a missing native output cannot be concealed by a cache hit.

The cache is replaced atomically only after the complete verification pass
succeeds. Missing/corrupt caches cause full checks; cache-write failures use the
normal warning logger and do not reject otherwise verified read-only assets.
Launcher preparation always performs full verification. Size and modification
time are an optimization, not tamper-proof identity: same-size edits that retain
timestamps require `--verify-all`. Delete the cache to force rebuilding it.
This does not retire the original-source validation or asset T-shims.

### Controls

Key and gamepad bindings live in `config\input.json` beside the executable (`--input-config <file>` picks another
file). The game and the Combat Lab share the default file. A missing file is created with the original layout:

```json
{
  "version": 1,
  "keyboard": { "Up": ["Up"], "Cross": ["X"], "Start": ["Return"], "...": [] },
  "gamepad": { "Cross": ["South"], "L2": ["LeftTrigger"], "...": [] },
  "trigger_threshold": 16384
}
```

Each action (`Up Down Left Right Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Start Select`) lists any number of
keys or gamepad controls; `[]` unbinds it, and an action left out keeps its default. Keys use the names in
`Native\Engine\src\Input\Bindings.cpp` (letters, digits, `F1`-`F12`, arrows, `Keypad8`, `LeftShift`, ...). Gamepad
controls are positional: `South East West North DpadUp DpadDown DpadLeft DpadRight LeftShoulder RightShoulder LeftStick
RightStick Start Back LeftTrigger RightTrigger`. A trigger counts as pressed above `trigger_threshold` (1-32767).
The analog sticks are not bindable; the left stick still drives the d-pad in analog mode.

The file is checked as a whole. Invalid JSON, a repeated JSON key, an unknown name, one key or control bound to two
actions, or (in the Combat Lab only) one of its reserved keys F1-F8, F10 or F11 rejects it: the defaults apply, the
file is left unchanged, and each problem is logged with the `input` channel and recorded as an `input.bindings`
trace event.
Release builds show the problems in a warning box. `--scripted` runs never read the file. The launcher does not
forward `--input-config` yet.

The native file menu's initial milestone is on #18. Native slots
are `slot00.vssave` through `slot99.vssave`, with recoverable `.bak` files;
these are versioned semantic JSON, not PS1 memory-card images. Import and old
schema migration are not implemented. Recovery/replacement requires explicit
confirmation, and invalid files without a valid backup are not overwritten.
A validated clear leaves a one-shot offer in `Boot::SessionState`; the title
file menu writes it as a distinct clear save, refused unless staged with a
matching clear count.
Do not use owner saves for replay tests or treat an empty-picker test as a
successful gameplay round trip.

Debug keeps `session.log` and `events.jsonl` in `build\Debug\game-logs\<run>\`, mirroring the current text log to
`vs-native.log`. Console output is Warn/Error only. Tick and lifecycle/warning/error boundaries flush buffered
logs even without frames. See [Logging](COMBAT_LAB.md#logging).
`[tick=N]` is the logical tick (0 at startup), not wall time.
For a local native-mix recording, set `VS_AUDIO_CAPTURE` to an absolute file path before launching.
The file is raw **48,000 Hz, two-channel f32le** PCM submitted to SDL; it excludes the independently bound
movie and XA sources. For example, `ffmpeg -f f32le -ar 48000 -ac 2 -i capture.f32 capture.wav` converts it for listening.
Remove the environment variable afterward. Captures and disc-derived assets must remain uncommitted.
The current output is stereo or dual-mono, not 5.1. Native noise, preceding-voice FM and the original
reverb presets are implemented; bit-exact console output and full-content listening parity remain unverified.
For AI diagnosis use `--log-level debug --log-channels ai,actors,boot,input,content`.
For frame markers use `--trace-frames --log-level trace --log-channels frame,trace`.
For VM diagnostics use Debug/Trace and include `event-command,event-result,state-flag`.
Disabled messages skip formatting, not argument evaluation. Ports can use `VS::Core::Debugf(channel, format, ...)`;
`VS::Core::Tracef(channel, format, ...)` writes at trace level. `off` suppresses engine crash messages.
The capture helper defaults to Info; `-LogLevel`/`-LogChannels` override it. Build/run errors, timeouts,
logged crashes and missing requested captures fail the run.

**Today:** the original boot and title run (see Current state); the game reads `Native\data\` for its files, and
the disc only to report its label. The title screen appears about 55 s after start; **Start (or Circle) skips the
intro movie**, so test runs press it: `--press 1000:Start` puts the menu up by tick ~1100.
`tools\test\run_native.ps1` wraps build and a captured run (`-NoCopy -SkipIntro`).
For reference emulation, use **RetroArch** at
`F:\Emulators\LaunchBox\Emulators\RetroArch`, not DuckStation (owner decision).
Keep test configuration and saves separate; BIOS files stay outside the repository.
Match scene/event state, not elapsed time. Use native-resolution software rendering
and console colour precision; enhanced blending changes translucent effects (#507).

The game reads only `Native\data\` (⏭ plus `Native\Content\patches\` and `mods\`). The disc is optional at run
time; if it is found, its label is logged. If `Native\data\` is missing, the game stops with a message that says to
run the extractor.

### 6.1 Audio diagnostics

For a local native-mix recording, set `VS_AUDIO_CAPTURE` to an absolute file path
before launching. The file is raw **48,000 Hz, two-channel f32le** PCM submitted
to SDL; it excludes independently bound movie and XA sources. For example,
`ffmpeg -f f32le -ar 48000 -ac 2 -i capture.f32 capture.wav` converts it for
listening. Remove the environment variable afterward. Captures and disc-derived
assets must remain uncommitted.

Output is stereo or dual-mono, not 5.1. Native noise, preceding-voice FM and
original reverb presets are implemented; bit-exact output and full-content
listening parity remain unverified.

### 6.2 Controls (today)

| Input | Notes |
|---|---|
| Any SDL3-supported gamepad | Mapped to the PlayStation pad layout (Cross/Circle/…). The first pad is active; another connected pad takes over if it disconnects. |
| Keyboard | Arrows = D-pad · X = Cross · C = Circle · Z = Square · S = Triangle · Q/E = L1/R1 · 1/3 = L2/R2 · Enter = Start · Backspace = Select (`Native\Input`). The remapping UI is a Phase 2 item. |

---

## 7. Test

```cmd
test-native.cmd
test-native.cmd Release
test-native.cmd Debug "[core]"
test-native.cmd Release "[audio],[clock]"
```

The default configuration is Debug. The wrapper builds before running tests;
up to four Catch2 arguments follow the configuration. Inspect available cases
with `build\Debug\VS.Tests.exe --list-tests` after a successful build. Skipped
disc-dependent cases are not release acceptance evidence.

Run time (Debug, one developer machine, with the disc data extracted): the
whole suite takes about 19 minutes, of which about 13 are the 38 `[extract]`
corpus cases that decode and rebuild every converted disc file; those take about
a minute in Release. For Debug iteration run `test-native.cmd Debug "~[extract]"`
(about 7 minutes) and run `test-native.cmd Release "[extract]"` when a converter,
loader or the converted data changed. Tests that read the extracted `Native\data`
without modifying it open it through `Content::DataStore::OpenShared`, which
keeps one store per process; opening it with `DataStore::Open` costs about two
seconds in Debug each time. Tests that build a scratch root, or that rely on a
fresh store generation, keep using `Open`.

Audio tests include actual SDL postmix, stream/XA lifecycle and native music-state
regressions. The `[audio][xa-playback][disc]` case also exercises the installed
`Native\data\audio\streams\xa\ENDING\ENDING.XA.flac` through production SDL output:
initial playback, a 30-second sector seek, stop/re-entry and natural EOF/drain.
It skips explicitly if the converted asset is absent; synthetic XA tests still
run. This is audio-path coverage, not a complete ending-credit navigation replay.

`Native\Tests\data\audio` contains original synthetic FLAC fixtures, not disc
audio. Tests locate them relative to the standard `build\<Config>` executable
directory. To reproduce them with FFmpeg, use fresh destination files (`-n`
refuses to overwrite existing fixtures):

```powershell
ffmpeg -hide_banner -loglevel error -n -f lavfi -i 'sine=frequency=400:sample_rate=37800:duration=3' -af 'volume=3,pan=stereo|c0=c0|c1=-0.5*c0' -sample_fmt s16 -c:a flac -compression_level 12 -fflags +bitexact -flags:a +bitexact -map_metadata -1 Native\Tests\data\audio\stereo-tone.flac
ffmpeg -hide_banner -loglevel error -n -f lavfi -i 'sine=frequency=400:sample_rate=37800:duration=0.2' -af 'volume=3' -sample_fmt s16 -c:a flac -compression_level 12 -fflags +bitexact -flags:a +bitexact -map_metadata -1 Native\Tests\data\audio\mono-tone.flac
```

⏭ The round-trip tests for the extractor are tagged `[extract]` and need the disc (ASSET_PIPELINE §7).

---

## 8. Port tooling (developers)

These scripts regenerate committed files. They are not part of the build.

| Command | What it does |
|---|---|
| `python tools\ledger\build_ledgers.py` | Rebuild `Docs\ledgers\` from the decomp (it keeps the status columns you filled in) |
| `python tools\port\decomp_index.py` | libclang index of the decomp → `build\port\index.json` |
| `python tools\port\data_inventory.py` | Global data inventory → `build\port\data.json` |
| `python tools\port\gen_decomp_headers.py [--data Native\data]` | Generated headers that `decomp_index.py` and the copy need (disc layout; string-table offsets read from the extracted data) |
| `python tools\port\copy_to_native.py` | **Retired** (plan D24): its decomp input was removed in `6b20016f0`. It produced the copied code in `Native\`, which is now edited in place |
| `python tools\port\understood.py vs_title_exec@TITLE.PRG [--mark]` | Check (and mark) `understood` for every function reachable from a root |
| `python tools\naming\merge_names.py --check-all` | Validate the function catalog naming |
| `python tools\scaffold\gen_solution.py` | Regenerate the `.sln` / `.vcxproj` files, including the `Tools` solution folder that shows `tools\`, `C:\Tools` and `D:\Dev\Modding\VS-Workshop` (source, docs, scripts; set `VS_EXTERNAL_TOOLS` / `VS_WORKSHOP` for other locations; both are optional: on a machine without them the projects list nothing and regenerating leaves them alone) and `Solution Items`, discovered from the repository (root files, all of `Docs\` with its subfolders, `.github\`; new files appear on the next run). **Run it after any project change**; do not hand-edit the project files. |

Historical (the copier is retired): the copier also needed the extracted `Native\data\disc\EFFECT\PLG*.BIN` files to
resolve identical plugin overlays, and the pinned reference's `splat_symbols.csv`
analysis for `BATTLE\BATTLE.PRG` and `SLUS_010.40` to relocate module pointer tables.
Missing inputs fail before generated files are written. The symbol maps default
to `resources\rood-reverseWin\build\splat-artifacts`; an isolated worktree can read
the same analysis without modifying the reference:

```powershell
python tools\port\copy_to_native.py --splat-artifacts D:\Dev\NativePort\VS-NativePort\resources\rood-reverseWin\build\splat-artifacts
```

Generate declaration, reference and hazard indexes inside each worktree from its
own source bytes. Do not copy those indexes between LF/CRLF checkouts. Sharing
read-only extracted data and the matching symbol-map analysis does not replace
worktree-local indexing.

**Legacy, do not use:** `tools\Setup-Windows.ps1`, `tools\Probe-Native.ps1` and `tools\windows.py` belong to the
earlier, abandoned emulator-style port (VS 2022/CMake, `vagrant-native.exe`). They are not part of this build.

---

## 9. Troubleshooting

| Symptom | Fix |
|---|---|
| `MSBuild not found` | Install VS 2026 with the **Desktop development with C++** workload. |
| `MSB4019`, `Microsoft.Cpp.Default.props` not found | The selected VS/Build Tools instance lacks C++ targets, or an environment override points to the wrong targets. Add the C++ workload, ClangCL components and Windows SDK to that instance through Visual Studio Installer; check `VCTargetsPath` if explicitly set. With multiple instances, invoke MSBuild from a fully provisioned instance directly. Do not hand-edit generated project imports. Restore warnings such as `NU1503` may accompany this prerequisite failure; they do not establish a source-code compile defect. |
| `The build tools for ClangCL cannot be found` | Add the two Clang components from §1.1 in the Visual Studio Installer. |
| `SDL3/SDL.h` not found, or vcpkg errors | Add the **vcpkg package manager** component, check the internet connection, delete `vcpkg_installed\`, and build again. |
| `no disc found` in `vs-native.log` | Put the files at `disks\SLUS-01040.cue/.bin`, or pass `--disc`. |
| `no extracted data` in `vs-native.log` | Run the extractor (§5) into `Native\data`, or pass `--data`. |
| The intro is black, `no converted movie` in the log | FFmpeg was not found during extraction; install it (§1.1) and extract again. |
| `Asset conversion did not complete: MOV/TITLE.STR` (launcher up to 0.0.10) | That FFmpeg has no `libsvtav1`, usually Gyan's "essentials" build. The disc is fine. Use a full or BtbN build (#254). |
| `This FFmpeg cannot convert the game's intro movie` | That FFmpeg has neither `libsvtav1` nor `libaom-av1`. Use a full or BtbN build. |
| `cue sheet has no FILE entry` / the bin cannot be opened | The `.cue` must reference the `.bin` by a name that exists next to it. |
| The window opens and closes | Read `build\<Config>\vs-native.log`. |

---

## 10. Clean

```cmd
rem Binaries, intermediates and port-tool output:
rmdir /s /q build
rem Dependency cache; the next build must restore it:
rmdir /s /q vcpkg_installed
rem Extracted game data; extraction must be repeated:
rmdir /s /q Native\data
```

These are optional destructive cleanup commands, not build or test prerequisites.
Do not remove local captures, extracted assets or dependency caches merely to
run verification. Rebuild and re-extract the corresponding outputs after cleaning.
