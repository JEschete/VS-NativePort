# Current Handoff

## Current state

`main` at `a33479a29` includes [active prompts](https://github.com/JEschete/VS-NativePort/issues/100#issuecomment-8263556297)
and the [camera, loading and HUD playtest fixes](https://github.com/JEschete/VS-NativePort/issues/758#issuecomment-8264467655).
The [launcher and help update](https://github.com/JEschete/VS-NativePort/issues/759)
shares display preferences with Config, explains Enhanced commands and keeps
the main thread pumping events during asset checks.
Vanilla remains the direct-launch default. Enhanced preferences stay dormant
in Vanilla. The published [0.1.0 playtest](https://github.com/JEschete/VS-NativePort/releases/tag/0.1.0)
is unchanged.

See [tester settings](TESTER_RELEASE.md#game-mode) and [controls](CONTROLS.md).
Config owns [window and cadence](https://github.com/JEschete/VS-NativePort/issues/757#issuecomment-8257152023),
the [button guide](https://github.com/JEschete/VS-NativePort/issues/99#issuecomment-8257521270),
[pad notices](https://github.com/JEschete/VS-NativePort/issues/104#issuecomment-8258773701),
prompts and the [field-only HUD editor](https://github.com/JEschete/VS-NativePort/issues/756#issuecomment-8261214694).
Mods owns [remapping](https://github.com/JEschete/VS-NativePort/issues/98#issuecomment-8257988031),
[background input](https://github.com/JEschete/VS-NativePort/issues/105#issuecomment-8259228961),
[stick response](https://github.com/JEschete/VS-NativePort/issues/101#issuecomment-8259693795),
[Modern camera](https://github.com/JEschete/VS-NativePort/issues/102#issuecomment-8260278870)
and [WASD + mouse](https://github.com/JEschete/VS-NativePort/issues/103#issuecomment-8262389863).
An edited custom keyboard takes priority over WASD. Zoom between presets
is a view adjustment, not a new save value.

## Next step

Owner playtest: check right drag to orbit, both buttons to move, faster
camera response, Modern L3 out / R3 in, and zoom during actions. For
[door clipping](https://github.com/JEschete/VS-NativePort/issues/760), the
missing evidence is the specific room, door, angle and zoom or a screenshot
showing which opaque surface is crossed. The explicit loading strip at room
handoff is intentional; it is not a background for gameplay.
Keep [individual gates](https://github.com/JEschete/VS-NativePort/issues/605).
No widescreen, simulation speed change or new public release is authorized.

## Open limits

Controller legends depend on SDL's mapping. Menu clicks confirm the selected
command rather than hit-testing rows. The VRR cap does not detect physical
VRR. [Smooth](https://github.com/JEschete/VS-NativePort/issues/89#issuecomment-8248197213)
interpolates compatible room and actor geometry, not movies, text or effects.
Logical captures and framebuffer feedback use the original field.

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
