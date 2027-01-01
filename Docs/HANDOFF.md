# Current Handoff

## Current state

`main` through `a4081e72e` includes [gear shortcuts and Vanilla isolation checks](https://github.com/JEschete/VS-NativePort/issues/110#issuecomment-8269670781).
Vanilla remains the default; `--enhanced` opts in on direct launch.
Enhanced preferences stay dormant in Vanilla.
The published [0.1.0 playtest](https://github.com/JEschete/VS-NativePort/releases/tag/0.1.0)
is unchanged.

- [Launcher Display settings and Config](TESTER_RELEASE.md#game-mode) share
  [Aspect ratio](https://github.com/JEschete/VS-NativePort/issues/92#issuecomment-8265893542)
  and [Room detail](https://github.com/JEschete/VS-NativePort/issues/761#issuecomment-8266573908).
  The [wider field](https://github.com/JEschete/VS-NativePort/issues/90#issuecomment-8265893247)
  extends the scene and HUD bounds, not the projection. High keeps the full
  room textures without changing clipping or Texture Scaling.
- [Mods > Edit controls](https://github.com/JEschete/VS-NativePort/issues/762#issuecomment-8267034828)
  lists active assignments. Edits target Custom; the first keyboard edit
  starts from the effective layout. [Gear pins and Armor sets](CONTROLS.md#gear-shortcuts-enhanced)
  are separate opt-ins. Select numbers pins in Items > Equip. Armor sets
  uses an R2 tap; Edit controls can restore hold-to-walk.
- [Transfers](https://github.com/JEschete/VS-NativePort/issues/763#issuecomment-8267488869)
  are [launcher only](TESTER_RELEASE.md#transfer-saves). Old on/off preferences
  retire on the next settings save. Data and Continue use native slots.

## Next step

No implementation remains on #110. Await the next owner priority;
[#760](https://github.com/JEschete/VS-NativePort/issues/760) was closed as
not planned. Keep [individual gates](https://github.com/JEschete/VS-NativePort/issues/605).
No simulation speed change or new release is authorized.

## Open limits

Gear profiles match carried slots and part identities, not a unique persistent
item ID. Shield memory lasts for the session. Controller legends depend on
SDL's mapping. Menu clicks confirm the selected
command rather than hit-testing rows. The VRR cap does not detect physical
VRR. [Smooth](https://github.com/JEschete/VS-NativePort/issues/89#issuecomment-8248197213)
interpolates compatible room and actor geometry, not movies, text or effects.
Logical captures and framebuffer feedback use the original field.

Widescreen and High detail have selected-scene coverage, not a whole-game
playthrough. Authored scenes retain original framing. Fine patterns can
shimmer at low scales. Dullahan and reflected-kill checks used assisted room
entry. Transfers support raw USA `.srm` and `.mcd` cards, not save states
or every regional or modded edition. Imports use natural door spawn.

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
