# Current Handoff

## Current state

`main` through `9d858c11a` includes [smooth fast camera turns](https://github.com/JEschete/VS-NativePort/issues/775#issuecomment-8278173120)
without changing the original simulation cadence.
Vanilla remains the default;
`--enhanced` opts in on direct launch.
[Enhanced preferences stay dormant in Vanilla](https://github.com/JEschete/VS-NativePort/issues/110#issuecomment-8269670781).
The [0.2.0 public playtest](https://github.com/JEschete/VS-NativePort/issues/774)
includes both modes and the controls guide. [Clean installation](TESTER_RELEASE.md#upgrading-to-020)
is required for versions earlier than 0.1.0. The 0.1.0 launcher can update in place.

- [Launcher Display settings and Config](TESTER_RELEASE.md#game-mode) share
  geometry, texture and display options. [Widescreen](https://github.com/JEschete/VS-NativePort/issues/767#issuecomment-8272799973)
  stays active through field transitions, menu exits, inventory and defeats.
  Authored framing sweeps in and out on the same target. Wide scenes expands
  scripted 3D cameras, not movies or fixed artwork.
- [Geometry Stability and close zoom](https://github.com/JEschete/VS-NativePort/issues/768#issuecomment-8272799987)
  are independent. Geometry Stability uses subpixel positions for both drawing
  and model visibility. Modern R3 zooms in toward the shoulder, L3 out;
  Select restores presets. [Chests and traps](https://github.com/JEschete/VS-NativePort/issues/772#issuecomment-8276320296)
  control their own aim while keeping the player's zoom.
  [Modern targeting](https://github.com/JEschete/VS-NativePort/issues/776)
  accepts stick rotation and zoom until the player commits the action.
- [Gear pins and Armor sets](CONTROLS.md#gear-shortcuts-enhanced) are separate
  opt-ins. Select numbers carried weapons and shields in Items > Equip.
  [Hold R2](https://github.com/JEschete/VS-NativePort/issues/771#issuecomment-8274892260) for
  [eight shortcuts](https://github.com/JEschete/VS-NativePort/issues/769#issuecomment-8270939061);
  L1 stores and R1 renames. Edit controls can restore hold-to-walk.
  The profile migrates on save, not through memory-card bytes.
- [Transfers](https://github.com/JEschete/VS-NativePort/issues/763#issuecomment-8267488869)
  are [launcher only](TESTER_RELEASE.md#transfer-saves). Old on/off preferences
  retire on the next settings save. Data and Continue use native slots.

## Next step

- [Category menu review](https://github.com/JEschete/VS-NativePort/issues/764#issuecomment-8273547744)
  is on `experiment/764-category-menus` only. Do not merge without owner
  approval. Main retains its existing Config and Mods lists.
- The [D'tok investigation](https://github.com/JEschete/VS-NativePort/issues/770#issuecomment-8272951307)
  closed without an AI change. [Battle menu responsiveness](https://github.com/JEschete/VS-NativePort/issues/109),
  [container access](https://github.com/JEschete/VS-NativePort/issues/111) and
  [equipment comparison](https://github.com/JEschete/VS-NativePort/issues/112)
  are not planned.
- Keep [individual gates](https://github.com/JEschete/VS-NativePort/issues/605).
  No simulation speed change is authorized.

## Open limits

Gear profiles match carried slots and part identities, not a unique persistent
item ID. Shield memory lasts for the session. Controller legends depend on
SDL's mapping. Menu clicks confirm the selected
command rather than hit-testing rows. The VRR cap does not detect physical
VRR. [Smooth](https://github.com/JEschete/VS-NativePort/issues/89#issuecomment-8248197213)
interpolates compatible room and actor geometry, not movies, text or effects.
Logical captures and framebuffer feedback use the original field.

Display and camera changes have selected-scene coverage, not a whole-game
playthrough. Wide scenes can expose off-camera actors. Fine patterns can
shimmer at low scales. Close zoom does not add wall collision.
Dullahan and reflected-kill checks used assisted room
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
