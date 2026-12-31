# Current Handoff

## Current state

`main` includes the [preset and exit controls](https://github.com/JEschete/VS-NativePort/issues/753#issuecomment-8239609322)
and the [scaled dialogue correction](https://github.com/JEschete/VS-NativePort/issues/755#issuecomment-8245852809). The published
[0.1.0 Public Playtest](https://github.com/JEschete/VS-NativePort/releases/tag/0.1.0) is unchanged.
Vanilla remains the default. Enhanced exposes Config, Mods and confirmed Exit.

`786aa3745` adds [interface safe areas](https://github.com/JEschete/VS-NativePort/issues/114#issuecomment-8246218772)
to [timing isolation](https://github.com/JEschete/VS-NativePort/issues/95#issuecomment-8240427590),
[frame delivery](https://github.com/JEschete/VS-NativePort/issues/94#issuecomment-8241412535),
[room prefetch](https://github.com/JEschete/VS-NativePort/issues/96#issuecomment-8242362667),
[physical chain input](https://github.com/JEschete/VS-NativePort/issues/106#issuecomment-8243034273),
[in-game transfers](https://github.com/JEschete/VS-NativePort/issues/113#issuecomment-8243555671),
[internal rendering scale](https://github.com/JEschete/VS-NativePort/issues/91#issuecomment-8244056840)
and [display filtering](https://github.com/JEschete/VS-NativePort/issues/93#issuecomment-8244376395).
Enhanced Config includes UI size, filtering, resolution, card transfers, prefetch,
VSync and frame limits. The VRR cap does not detect physical VRR.
[Interpolation](https://github.com/JEschete/VS-NativePort/issues/89) is a separate, default-Off Config setting.
It moves matching room and model vertices between compatible snapshots, not movies, text or effects.
Logical captures and framebuffer feedback still use the original field.

## Next step

The [owner's ordered batch](https://github.com/JEschete/VS-NativePort/issues/95#issuecomment-8239586938)
ends with interpolation. Await the next playthrough report or authorized scope. Keep presentation controls
under Config and preserve the [availability gate](https://github.com/JEschete/VS-NativePort/issues/605).
Do not enable widescreen or increase gameplay speed.

## Open limits

The independent [Debug installation fixture](https://github.com/JEschete/VS-NativePort/issues/754)
is not a preset change. Dullahan and reflected-kill checks used assisted room entry.

The transfer tool supports raw USA `.srm` and `.mcd` cards, not save states
or every regional or modded edition. Imported saves use natural door spawn.
The [in-game picker](TESTER_RELEASE.md#in-the-game) cannot overwrite existing
saves; use the launcher for explicit replacement.

The [roadmap](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8207524626)
waivers still apply: an independent clean Windows package trial and uninterrupted progression
through the ending, credits and clear save for roadmap closure. Neither was demonstrated.
The [MAP135 to MAP136 transition](https://github.com/JEschete/VS-NativePort/issues/726#issuecomment-8206453004)
ran its real script after assisted entry into MAP135.

Default `validate` checks [source accounting](pipeline/MANIFEST_AND_TRACKING.md), not the
absence of binary dependencies. `--strict-no-binary-deps` still rejects [module data](ledgers/MODULE_DATA.csv),
queued program images and intro save snapshots. Ported code is not a whole-file asset conversion.
Workshop room previews are static. [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
has uncovered source material references.
