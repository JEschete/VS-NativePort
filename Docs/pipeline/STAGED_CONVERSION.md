# VS.Extract: staged conversion on Windows x64

Use a complete converter ZIP on Windows 10 (1903+) or Windows 11. Extract it
to a writable folder. Leave the bundled DLLs beside `VS.Extract.exe`. The ZIP
contains schemas and license notices, not game data, FFmpeg or a BIOS. You
do not need Visual Studio, Python, Git or the game executable to run it.

Supply your own unmodified USA SLUS-01040 raw dump. The CUE must name the
actual BIN (`FILE "name.bin" BINARY`, `TRACK 01 MODE2/2352`, `INDEX 01
00:00:00`), relative to the CUE or by absolute path. Save the CUE as UTF-8.
The converter requires exactly 750,643,152 bytes with SHA-256
`25221D7F8FDB2C4490AF12D9E82F0E58BDD6ACB43387F9082B3C5E79DFE090C0`.
It does not substitute a neighbouring BIN, modify the source, accept gaps
or combine tracks.

For a new conversion supply FFmpeg 6+ with `psxstr`, FLAC, Matroska and
`libsvtav1` or `libaom-av1` (for example the Gyan full Windows build).
Use a trusted local installation. `--ffmpeg` is optional if `ffmpeg.exe` is
on PATH. The tool runs `-version`, probes encoders and checks the actual
movie and XA conversions. Use the same FFmpeg build when comparing outputs.

## One command

In PowerShell, from the extracted ZIP folder, choose two **new**, separate,
non-nested directories. Allow several GB free. Keep the original dump,
staging files and runtime data private.

```powershell
.\VS.Extract.exe pipeline 'D:\My discs\SLUS-01040.cue' 'D:\Work\Original files' 'D:\Games\Native\data' --ffmpeg 'D:\Media tools\ffmpeg.exe'
```

In a checkout, substitute `.\build\Release\VS.Extract.exe` and use
`.\build\disc-stage` and `.\Native\data` for the two destinations. Both
Debug and Release Desktop find the shared `Native\data` above their executable.
Use `--data 'D:\Games\Native\data'` for a different location. Do not point a
new conversion at an existing modded installation.

## Independent stages

```powershell
.\VS.Extract.exe stage 'D:\My discs\SLUS-01040.cue' 'D:\Work\Original files'
.\VS.Extract.exe verify-stage 'D:\Work\Original files'
.\VS.Extract.exe convert 'D:\Work\Original files' 'D:\Games\Native\data' --ffmpeg 'D:\Media tools\ffmpeg.exe'
.\VS.Extract.exe validate 'D:\Games\Native\data'
```

Check `$LASTEXITCODE` after each command; zero means that check succeeded.

- `stage` verifies and locks the named image, then publishes an inspectable
  `disc` tree and `files.tsv` (original LBA, logical length, form and path).
  The two `stream` files contain complete 2,352-byte sectors including XA
  subheaders, not cooked audio or video. `stage.sha256` version 1 binds the
  stock image identity and every file hash. The expected inventory is pinned
  independently of the receipt. `verify-stage` needs no source image.
- `convert` checks that inventory, runs the same C++ importers as `extract`
  and verifies the runtime catalogs, source/dependency hashes and required
  outputs before publication. It needs no BIN or CUE. The runtime directory
  includes its own `disc` source files for validation and remaining compatibility
  readers; it does not refer back to the staging directory. The source image
  and stage can be taken offline for play.
- `validate` (also accepted as `validate --runtime-only`) exits **0** when
  the generated inventory, schemas, catalogs, manifest and source dependencies
  validate and every disc file is accounted for. A missing, changed or
  unsupported asset fails validation. `runtime.sha256` version 1 covers the
  generated files including `manifest.json` and `coverage.tsv`, excluding
  disposable `.cache` files. The raw originals and `files.tsv` also have an
  independent edition check. Inventories detect changes; they are not signatures.
  The game uses its normal typed validation for authored data.

`coverage.tsv` reports each path, status and binary use. `converted` means
whole-file conversion; `skipped` covers known placeholders, filler and boot
configuration. `ported-code` means code replaced by C++ with no runtime
payload read. `tracked-compat-binary` distinguishes module data, queued
overlay reads and the two intro save snapshots. The snapshots' icons are
converted, not their game-state payloads. An older two-column report is
accepted only when it exactly matches the previous classification; validation
still recomputes and prints the current counts without rewriting the tree.

For a separate **developer audit**, run
`.\VS.Extract.exe validate 'D:\Games\Native\data' --strict-no-binary-deps`.
It performs the same checks, lists every tracked runtime binary and returns
**1** while any remain. Ported code alone does not fail this audit.

Repeat the same commands to check and reuse a completed stage or runtime tree.
Changes, missing files, stale versions and unrecognized destinations are refused
without replacing them. Keep edits separately and reconcile them before moving
to a new version. Work is built in a private `.pending-...` sibling; on failure
fix the reported cause and rerun with the completed stage. Incomplete attempts
are not reused or published. Inspect them before deleting any leftovers.
Do not edit the input or run competing publishers during conversion.

## Workshop static room preview

Keep the native data's shared textures in place. For a static glTF importer
that requires every resource inside one folder, export a separate copy:

```powershell
.\VS.Extract.exe room-preview 'D:\Games\Native\data' room.natures-womb 'D:\Work\Room preview'
```

Open the exported `geometry.gltf` in Workshop's extended scene importer.
Only registered bound PNGs and the geometry buffer are copied. Material and
group metadata remain in the glTF; a static preview does not play event or
skeletal animation and is not a replacement for the native room.

Maintainers can package the Release extractor and app-local dependencies with
`tools\release\package-release.ps1 -ConverterOnly -Version <version>`. Build
the extractor first and follow the applicable runtime redistribution terms.
