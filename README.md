# Vagrant Story Native

A native x86-64 source port of *Vagrant Story* (PS1, SLUS-01040), written in modern C++. It does not emulate the
PlayStation; the game's logic lives in the C++ systems under `Native\`. You must supply your own copy of the game.

- **Build and play:** [Windows](Docs/BUILDING.md) or [Linux](#linux-x86-64)
- **Plan and status:** [Docs/NATIVE_SOURCE_PORT_PLAN.md](Docs/NATIVE_SOURCE_PORT_PLAN.md)
- **Game data conversion:** [Docs/ASSET_PIPELINE.md](Docs/ASSET_PIPELINE.md)

Windows quick start (details and prerequisites are in BUILDING.md):

```cmd
git clone https://github.com/JEschete/VS-NativePort.git
cd VS-NativePort
:: copy your SLUS-01040.bin / .cue into disks\
build-native.cmd Release
build\Release\VS.Desktop.exe
```

## Linux x86-64

The experimental native build targets Ubuntu 26.04 LTS, Clang 21 with
libstdc++ 15, and SDL 3.4 with a Vulkan driver. Use a case-sensitive local
filesystem. Desktop, the command-line converter and the GTK launcher run
directly on Linux. The Windows updater and raw memory-card transfer UI are
not included. No Wine, WSL or Windows tools are needed.

Install the development packages and FFmpeg (with `libsvtav1` or `libaom-av1`):

```sh
sudo apt install build-essential clang cmake ninja-build pkg-config libssl-dev \
  libsdl3-dev libwebm-dev libspirv-cross-c-shared-dev liblodepng-dev \
  libdav1d-dev libsqlite3-dev libchdr-dev nlohmann-json3-dev libcatch2-dev \
  libvulkan1 libgtk-4-dev ffmpeg
```

Use a private dependency prefix such as `prefix="$HOME/vs-deps"`. In a
separate working directory, download the following upstream files and
check their SHA-256 before unpacking. No dependency download runs during
the game build.

| File | SHA-256 |
| --- | --- |
| [Linux DXC](https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/linux_dxc_2026_11_25.x86_x64.tar.gz) | `71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005` |
| [dr_flac.h](https://raw.githubusercontent.com/mackron/dr_libs/fa931f3285ced10ace628f7f1ac951e1951e7ea6/dr_flac.h) | `a35468f278f17cf9538ce189debf76a5854a77e139980f7b5185d67566a0c837` |
| [SDL_shadercross](https://codeload.github.com/libsdl-org/SDL_shadercross/tar.gz/1ca46e0ef7a9e50c706e7be6ef73ce467bac3b2e) | `7c74b5b6aeea40fc0e8ce2b2347aaed2ed87a3f54cc27b45528f2eb0cafa56f2` |
| [sfizz](https://github.com/sfztools/sfizz/releases/download/1.2.3/sfizz-1.2.3.tar.gz) | `a9339eac7620d7f0f6b44bdfe860680fab73e66efad4b5f15b21198dd9436822` |

Unpack DXC into the prefix (`lib/libdxcompiler.so`), put `dr_flac.h` in
its `include` directory and unpack the two source trees as `shader` and
`sfizz`, each with its own top-level `CMakeLists.txt`. Build in order:

```sh
cmake -S shader -B shader-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_PREFIX="$prefix" \
  -DSDLSHADERCROSS_INSTALL=ON -DSDLSHADERCROSS_INSTALL_RUNTIME=OFF \
  -DSDLSHADERCROSS_CLI=OFF -DBUILD_SHARED_LIBS=ON
cmake --build shader-build -j 4
cmake --install shader-build
cmake -S sfizz -B sfizz-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DSFIZZ_SHARED=ON -DSFIZZ_JACK=OFF -DSFIZZ_RENDER=OFF -DSFIZZ_TESTS=OFF \
  -DSFIZZ_BENCHMARKS=OFF -DSFIZZ_DEMOS=OFF -DSFIZZ_DEVTOOLS=OFF \
  -DSFIZZ_GIT_SUBMODULE_CHECK=OFF -DENABLE_LTO=OFF
cmake --build sfizz-build -j 4 --target sfizz_shared
cmake --install sfizz-build
```

From the repository root, with the same `prefix`, build and test. Set
the library path in each new terminal that runs the binaries.

```sh
export LD_LIBRARY_PATH="$prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
CXX=clang++ cmake -S Native -B build/linux -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$prefix"
cmake --build build/linux -j 4
ctest --test-dir build/linux --output-on-failure
```

`cmake --install build/linux --prefix "$prefix"` puts the executables
under `$prefix/bin` and installs an application menu entry. Keep the shared
libraries in `$prefix/lib`. For the menu entry, put `$prefix/bin` on PATH
and `$prefix/share` on XDG_DATA_DIRS. For a CLI-only build without GTK,
configure with `-DVS_BUILD_LAUNCHER=OFF`.

**Play with the launcher:** run `"$prefix/bin/VS.Launcher"`. Select
**Vanilla** (default) or **Enhanced** and press **Play**. Enhanced exposes
the same display settings as in-game Config. On first use, choose an existing
game data folder containing `files.tsv`, or select **Prepare from CUE and
play** and choose your matching USA CUE and BIN. The launcher uses the
verified `pipeline` conversion, never replaces an existing data tree, and
stores its paths, settings and default saves under
`$XDG_DATA_HOME/VS-NativePort` (normally `~/.local/share/VS-NativePort`).
Keep this directory when upgrading.

To add just the launcher to a previous Linux build, use the same prefix as
the installed `bin/VS.Desktop` and `bin/VS.Extract`:

```sh
CXX=clang++ cmake -S Native/Tools/Launcher/linux -B build/launcher -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/launcher -j 4
cmake --install build/launcher --prefix "$prefix"
```

**Command-line alternative:** use your own unmodified USA `SLUS-01040` CUE and BIN
with matching filename case. Choose **new**, separate directories for
staging, data and saves. On Linux the verifier uses cooperative file locks;
do not modify the image or data while they are in use. Keep them private.

```sh
build/linux/VS.Extract pipeline disks/SLUS-01040.cue build/disc-stage build/data
build/linux/VS.Extract validate build/data
build/linux/VS.Desktop --data build/data --save-dir build/saves
```

Only the last command is needed on later launches. Add `--enhanced` to
enable Config; see [controls](Docs/CONTROLS.md).

## Credits

This project builds on the work of:

1. **[ser-pounce/rood-reverse](https://github.com/ser-pounce/rood-reverse)** - the foundational
   *Vagrant Story* decompilation project. Special thanks to its top three contributors,
   [ser-pounce](https://github.com/ser-pounce), [lil-sassy](https://github.com/lil-sassy) and
   [noprompt](https://github.com/noprompt), by
   [GitHub contributor commit count](https://github.com/ser-pounce/rood-reverse/graphs/contributors)
   as of 2026-10-24, and to everyone who has contributed to the decompilation.
2. **[noprompt/rood-reverse](https://github.com/noprompt/rood-reverse)** - additional decompilation
   and verified-function work incorporated into our source reference.
3. **[noprompt/rood-boi](https://github.com/noprompt/rood-boi)** - native-port implementation
   references, including the CC0 counterparts adapted by our native systems.

See [THIRD_PARTY.md](THIRD_PARTY.md) for implementation-specific provenance and licensing.

## License

Except where otherwise noted, the project's original contributions are dedicated to the public domain
under **CC0 1.0 Universal** (`CC0-1.0`), to the extent the project contributors hold the relevant rights
and applicable law permits. Where the waiver is ineffective, CC0's public license fallback applies.
See [LICENSE](LICENSE) for the full legal text.

You may copy, modify, distribute and use those contributions for any purpose, including commercial
and closed-source uses, without attribution or source-disclosure requirements under CC0. Credit is
appreciated but is not a condition of using those contributions.

The work is provided as-is, without warranties, to the fullest extent permitted by law.

Third-party code, dependencies and reference repositories retain their respective licenses, notices
and requirements. This dedication does not replace or revoke those upstream terms.
See [THIRD_PARTY.md](THIRD_PARTY.md) and [Docs/TOOLS_INVENTORY.md](Docs/TOOLS_INVENTORY.md).

This dedication covers only rights held by the project contributors. CC0 does not waive or grant
patent or trademark rights, or grant rights held by the original game's rights holders in its code,
assets, names or trademarks. Game data is not included; you must supply your own copy of the game.

Copies previously distributed under GPL-3.0-or-later retain the permissions already granted under that license.
