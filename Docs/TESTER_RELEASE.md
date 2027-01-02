# Vagrant Story Native - Windows tester build

This is an experimental port, not a finished replacement for the original game.
Requires Windows 10 version 1903 or later, or Windows 11 (64-bit).
Expect gameplay, cutscene and presentation defects. No game data or BIOS is
included. You must provide your own **USA SLUS-01040 single-track MODE2/2352
dump**, as a BIN, a CUE/BIN or a CHD.
No BIOS is required. This unsigned experimental build may trigger a Windows
publisher warning; only run packages you trust. Do not disable antivirus.

## Upgrading to 0.2.0

**Earlier than 0.1.0: a clean install is required.** Skip the old launcher's
update prompt. If you already accepted it, follow these same steps.

1. Note your game save folder. Close the game and launcher. Back up the
   entire save folder, including `.vssave` and `.vssave.bak` files, outside
   the installation and old game data folders. Verify the backup. Keep your
   disc dump, mods and personal files somewhere safe too.
2. Move the old installation out of the way. If present, move
   `%APPDATA%\VS-NativePort\VagrantStory` aside so the launcher cannot
   migrate obsolete assets. Leave AppData itself and external saves alone.
   If you used `--state-dir`, use a fresh state folder.
3. Extract the new Windows ZIP to an empty, writable folder. Restore **only
   your saves** or select your existing external save folder. Do not reuse
   old assets, settings or executables. Follow [Start here](#start-here)
   to prepare the game from your disc. Check **Continue** and try saving
   and reloading an unused slot before removing your backup.

**Already on 0.1.0?** No clean install is needed. Back up your saves, close
the game and use **Check for updates** in the launcher. See [Updates](#updates).

## Required disc identity

The launcher rejects a different region, modified image or incomplete dump. A
matching filename or `SLUS-01040` label is not enough. The approved BIN is exactly
**750,643,152 bytes**:

- SHA-256: `25221D7F8FDB2C4490AF12D9E82F0E58BDD6ACB43387F9082B3C5E79DFE090C0`
- SHA-1 (for comparison with your dump records): `38C63DB6C49A06B91D87CD5A4E31B1EC68FE212C`

File names do not matter. You can select any of these:

- **`.bin`**: no CUE is needed.
- **`.cue`**: it must declare one `BINARY` file, `TRACK 01 MODE2/2352` and
  `INDEX 01 00:00:00`. Metadata/comments and UTF-8 BOMs are supported; multi-track,
  gapped, UTF-16 or malformed descriptors are rejected. If the BIN named inside it
  is missing, for example after renaming, the launcher uses the BIN with the CUE's
  own name, or else the only BIN in that folder.
- **`.chd`**: one data track, with no parent CHD. It must decompress to exactly the
  BIN above, so the checksums above apply to its contents, not to the `.chd` file.

There is no checksum-bypass option. The complete image is verified again before
every Play, including when prepared assets already exist; a CHD takes a few seconds
longer because it is decompressed to check it. The image is held read-only during
setup.

## Start here

1. Extract the **entire ZIP** into a folder. Do not run programs inside the ZIP.
2. Double-click **Start-Game.cmd**. It checks the bundled runtime files and opens
   the launcher. No Visual Studio, Python or Node.js installation is needed.
   Keep the bundled `sqlite3.dll` beside the executables; it compiles native
   gameplay catalogs and requires no separate database installation.
   `SDL3_shadercross.dll` and `dxcompiler.dll` are also required: the native
   renderer compiles its embedded shaders locally, without a developer SDK.
   On first launch saves default to the local `saves` folder; disc and FFmpeg
   fields are blank. No developer configuration or personal paths are included.
3. Use **Choose disc...** beside the disc field to select your `.cue`, `.bin` or
   `.chd`. The launcher verifies it in the background. **Play stays disabled** until
   the full checksum matches. Use **Verify disc** after editing the path;
   **Disc details / View error** shows the expected and detected identity.
4. Keep the local **game save folder**, or choose another writable folder. Existing saves are not moved or deleted
   when you change this setting.
5. On first play, provide **FFmpeg**. Click **Detect** to search your own machine,
   browse to `ffmpeg.exe`, use the official download link, or choose the
   optional **winget** installation of `Gyan.FFmpeg`. Installing software is
   optional and may require Windows approval. After installing, click **Detect**.
   Not every FFmpeg build can be used; see [Which FFmpeg to use](#which-ffmpeg-to-use).
6. Choose **Vanilla** (default) or **Enhanced** under **Game mode**, then
   press **Play**. First-time setup extracts disc files, converts the intro and
   streamed audio, imports music/sound banks, and checks the outputs before
   launching the game. This can take several minutes. The launcher and the
   conversion console show the current step. Leave the console open; closing
   it interrupts conversion. Check `setup.log` for details. After conversion,
   the launcher records file checksums and activates the verified assets.
7. Later plays check and reuse prepared assets; they do not extract again unless
   the source disc, pipeline version or required asset files have changed.
   Selecting a different image file, such as moving from a BIN to a CHD, prepares
   the assets once more.
   Assets from the earlier unverified-checksum launcher require one preparation
   update; previous assets are removed only after the replacement is activated.

## Game mode

Both modes use the same game, assets and saves. The launcher remembers your
choice. **Vanilla** keeps the original command menu and leaves your Enhanced
preferences untouched. Running `VS.Desktop.exe` directly defaults to Vanilla.

Select **Enhanced > Display settings...** in the launcher to set the window
mode, aspect ratio, in-engine scenes, Resolution Scaling, room detail,
Geometry Stability, filter, UI size, VSync, frame limit and frame rate
before the first **Play**. Save and in-game Config use the same preferences.
Cancel leaves them unchanged. Selecting Vanilla hides this button without
resetting the profile. The game window remains responsive while it prepares
the data. Closing it during preparation skips the game and lets the current
read finish before the launcher becomes available again.

**Enhanced** adds **Config**, **Mods** and **Exit** below **Quick Manual**.
**Config** and **Mods** use the Items menu layout. L1/R1 cycles through
categories. Use Up/Down to choose a row and Left/Right or Circle to
change it. Changes apply immediately and the launcher profile remembers
them. Cross goes back to commands and Triangle closes the menu.
The Information panel explains the highlighted setting.

- **Config:** Display, Graphics, Performance, Interface and Prompts.
- **Mods:** Controls, Camera and Equipment.

**Mods > Background pad** lets the game continue with a controller when
the window is unfocused. Keyboard and mouse remain foreground-only. The
default is Off. Unplugging the last pad while unfocused pauses the game.
**Mods > WASD + mouse** enables desktop movement, jumping with Space and
mouse gestures. See the [keyboard and mouse table](CONTROLS.md#keyboard-and-mouse-enhanced).
**Mods > Gear pins** adds numbered weapon and shield rotations. **Mods >
Armor sets** adds a separate picker while you hold R2. Both default to Off. See
[gear shortcuts](CONTROLS.md#gear-shortcuts-enhanced) for pinning and walking.

- **VSync** starts On. Off requests immediate presentation; some displays
  do not support it and tearing is possible without variable refresh.
- **Frame limit** starts at Display (no software cap). Turn VSync Off for
  Unlocked, or choose 60, 90, 120, 144, 165 or 240 FPS. For variable refresh,
  enable VRR in the OS, graphics driver and display. With VSync Off, choose
  **VRR cap** to stay 3 FPS below the monitor's nominal refresh rate, or
  leave it unlocked. The cap follows the window between displays. It does not turn VRR on
  for you, accelerate gameplay or add interpolated frames.
- **Room prefetch** starts Off. On prepares the destination's room and
  zone data during the normal exit animation. Changing it affects the next
  transition, not a load already in progress.
- **Aspect ratio** starts at **4:3**. Choose **16:9**, **16:10** or **21:9**
  to see more of the room on both sides without changing the camera distance.
  The field, HUD, command list and inventory use the wider space. Room
  changes, chests and combat keep the selected aspect.
- **Wide scenes** also opens up in-engine story cameras. It can reveal
  actors and unfinished scenery outside the intended shot. Off uses a
  softened 4:3 frame with a short sweep between views. Movies and painted
  backgrounds keep their original framing. Smooth can interpolate matched
  scene geometry; it does not change event timing or movie frame rates.
- **Resolution Scaling** starts at 1x. Try 2x, 3x, 4x or 6x to render geometry at
  higher internal resolution. At 6x the 4:3 field is 1920 by 1440 and uses
  36 times as many pixels. Reduce the scale if performance drops. The
  original textures and movie frames are unchanged.
- **Room detail** starts at **Original**. **High** keeps the full room textures
  at a distance instead of switching to smaller copies. It does not add new
  artwork or change which walls are visible. If fine patterns shimmer in
  motion, try higher Resolution Scaling or switch back to **Original**.
- **Geometry Stability** uses subpixel placement
  and perspective correction on rooms and models. It checks model visibility
  at the same precision so small faces stay visible as the camera moves.
  It starts off and does not change sprites, text or original artwork.
- **Filter** controls the final image. **Nearest** keeps hard pixel edges.
  **Auto** uses Nearest at whole-number enlargement and smooths fractional
  resizing or downscaling. **Linear** always smooths resizing. These options
  do not change the original art or internal resolution.
- **UI size** starts at **Original**. **Safe** gives menus, text and the HUD
  extra space at the edges. **Compact** leaves a larger margin. Use 2x
  resolution or higher for finer text at reduced sizes. Neither mode zooms
  or crops the room or changes the script.
- **Prompts** starts at **Original**. Choose **Active** to follow the
  [current keyboard or controller bindings](CONTROLS.md#button-prompts-enhanced).
- **Button guide** adds an optional reference in Config. Press Square to
  read the [original combinations](CONTROLS.md) and Left/Right to turn pages.
- **Pad notices** briefly shows changes to the active controller. Reconnect
  and automatic handover keep your bindings even with notices Off. Scroll
  through Config with Up/Down to reach the last settings and Back.
- **Edit HUD** previews a [custom field layout](CONTROLS.md#hud-editor-enhanced).
  **HUD layout** switches between Original and Custom without deleting edits.
- **Window** starts **Windowed**. **Fullscreen** requests an exclusive mode
  at desktop resolution. **Borderless** fills the desktop without an exclusive
  mode. Both preserve the game's aspect ratio.
- **Frame rate** starts at **Original**: the game's own variable cadence
  (often 30 or 20 FPS), not a fixed cap. **Smooth** interpolates movement
  for matching room geometry, actors, weapons and shadows. Fast camera turns
  keep stationary scenery moving between game frames. Menus, text,
  movies and effects retain their original timing. Scene changes can still
  step. It does not change game speed or widen chain input windows.

**Exit** lets you choose
**Title Screen** or **Desktop**, then asks for confirmation with **No**
selected. **Yes** discards unsaved progress; it does not create a save.
Press Cross to go back.

## Which FFmpeg to use

FFmpeg is not part of this game and cannot be distributed with it, so you supply your
own. Setup uses it once, to convert the intro movie to AV1, which needs a build with
an AV1 encoder. **Not all Windows builds have the fast one, `libsvtav1`**:

| Build | Has `libsvtav1` | Use it? |
| --- | --- | --- |
| **Install with winget** (`Gyan.FFmpeg`) | Yes | Yes, this is the easiest |
| gyan.dev `ffmpeg-release-full` | Yes | Yes |
| BtbN `win64-gpl` or `win64-lgpl` | Yes | Yes |
| gyan.dev `ffmpeg-release-essentials` | **No** | See below |

The **essentials** build has only `libaom-av1`. Setup uses that instead, which takes
a little longer. **Launcher versions up to 0.0.10 cannot use it** and stop with
`Asset conversion did not complete: MOV/TITLE.STR`. If you see that message, install a
build from the table and press **Play** again; your disc is not the problem.

To check a copy of FFmpeg, run this in Command Prompt in its folder. It should list
`libsvtav1` or `libaom-av1`:

```
ffmpeg -hide_banner -encoders | findstr av1
```

A build with neither is refused before setup starts, and the error names it.

## Updates

Each time the launcher opens, it asks GitHub for the latest release. **Check for
updates** at the top of the launcher does the same on demand. No account or
personal data is sent. If the check fails, for example when you are offline, the
launcher opens normally and does not interrupt you.

If a newer version exists, the launcher asks before downloading anything. If you
choose **Yes**, it downloads the update, replaces the program files in this
folder and restarts itself. It cannot run while a disc check or game session is
active, and asks once that has finished.

Before changing anything, it checks the download against the SHA-256 checksum
GitHub publishes, checks every unpacked file, and confirms the new launcher can
start. If replacing the files fails, the previous version is restored. If your PC
loses power partway through, the next launch restores it. If the launcher itself
will not start after an interruption, extract the release ZIP over this folder.

Only program files listed in the release are replaced. Saves, settings and
prepared assets are not touched, and anything else you keep in this folder is
left alone. The folder must be writable, so install the game somewhere other
than `Program Files`. Updates come from this project's GitHub releases. These
builds are not code-signed.

## Transfer saves

Transfers are **launcher only**. **Data > Load** and **Continue** use local
saves. Older transfer settings are ignored; existing cards and saves stay
where they are. Use **raw 128 KiB USA SLUS-01040 cards** (`.srm` or `.mcd`),
not emulator save states.

### In the launcher

Close the game and emulator first. Keep a separate copy of your card.
In the launcher, select the **game save folder** used by the native game,
then click **Transfer saves...**. Use the prepared `assets` folder, or
choose `Native\data` in a development checkout. Transfers read the current
save-related definitions, including item and action patches, and check the
rooms and equipment in the save. They do not re-extract the game, start a
gameplay session, or replace the gameplay catalog cache.

- **Import:** open a local `.srm` or `.mcd`, choose an occupied card file
  (1–5) and a native Load menu slot (1–99). Confirm, then use **Continue**.
- **Export:** choose an occupied native slot, choose an existing card or
  name a new one, and select the destination card file. A new file needs
  three free blocks. Card file numbers are not emulator controller ports.

After you confirm the transfer, an occupied destination requires
a separate **Overwrite existing save?** confirmation. **No** is the default
and returns to slot selection without writing. A changed card keeps a unique
`.bak` sibling; the previous native slot becomes its `.vssave.bak`. Unrelated
card files are retained. Close any app holding the card open before retrying.
Damaged, linked, deleted-block or remapped cards are refused; recover or
copy the save to a clean card in the emulator first.

Card saves resume at a tile with the game's normal camera and random state,
not at a native sub-tile position. Native-only items, actions or out-of-range
stats cannot be exported. Use matching game data; modified editions may be
incompatible.

From a checkout, these commands use explicit folders without running setup.
Native slot 1 is `slot00.vssave`; slot 99 is `slot98.vssave`. Add `--overwrite`
only to replace an occupied destination.

```powershell
.\build\Release\VS.Launcher.exe --import-card 'D:\Cards\game.srm' --card-file 2 --slot 99 --save-dir 'D:\Game\saves' --data Native\data
.\build\Release\VS.Launcher.exe --export-card 'D:\Cards\copy.mcd' --card-file 1 --slot 99 --save-dir 'D:\Game\saves' --data Native\data
```

## Data, saves and failures

- Settings (`launcher.json`), prepared assets (`assets`), default saves (`saves`)
  and setup logs live beside `VS.Launcher.exe`. Use a writable game folder.
  `--state-dir` and the save-folder picker remain explicit overrides.
- First default launch moves the old `%APPDATA%\VS-NativePort\VagrantStory`
  state into this folder. Save conflicts are reported, never overwritten; saves
  already selected outside the old state folder stay where they are. Unknown
  files are retained and reported instead of deleted. Explicit `--state-dir`
  launches do not access or create the old AppData state.
- The launcher remembers all three paths. Keep your disc image available for
  source validation. The game itself launches against the prepared assets.
- Remembered paths are in your local configuration, never the tester ZIP.
  Disc and converter detection remain explicit actions.
- The interface scales with monitor DPI. Resize or scroll the window on smaller
  displays; all setup fields and the Play button remain reachable.
- A failed setup does **not** start the game or mark incomplete assets ready.
  Correct the displayed error and retry. **Open setup log** opens `setup.log`
  beside the launcher. It keeps the output of every setup step, including
  FFmpeg's own errors. This is installation output, not gameplay logging.
- Preparation refuses to replace edited or unregistered files, including mod
  layers, or a tree without import hashes. Move the entire `assets` folder
  somewhere safe and retry, then reapply your edits. Only the generated
  `.cache\catalog.sqlite` and `.cache\source-verification.json` are disposable.
  A failed swap restores the previous set. Startup keeps a sole backup, removes
  clean leftovers and moves unverified ones to `preserved-assets-*`, outside
  automatic cleanup ([#737](https://github.com/JEschete/VS-NativePort/issues/737)).
- Release game builds disable normal gameplay logging and detailed trace files.
  Startup errors are still displayed. Use a developer Debug build when detailed
  diagnostic evidence is specifically needed.
- Do not upload disc images, extracted assets, saves containing game data,
  screenshots or audio as public issue attachments. Describe the problem,
  room/action, build version and reproduction steps.

## Controls

Keyboard defaults: arrows move, **X = Cross**, **C = Circle**, **Z = Square**,
**Return = Start**. See the included [controls guide](CONTROLS.md) for the
full layout, Enhanced controls and shortcuts.
Gamepads use SDL3, not libpad: Xbox 360/One/Series/Elite, DualShock/DualSense/Edge,
Switch Pro/Joy-Con and other SDL-mapped controllers are supported by that backend.
This is not a claim that every model/connection mode has been physically tested.
Generic controllers need an SDL gamepad mapping. Buttons map by position
(south = Cross, east = Circle); only one active pad is used. If it disconnects,
the next available connected gamepad takes over automatically.

FFmpeg is external and is not included in this ZIP; see
[Which FFmpeg to use](#which-ffmpeg-to-use):
https://ffmpeg.org/download.html#build-windows

Project: https://github.com/JEschete/VS-NativePort
