# Current handoff

## Current state

Windows [public playtest 0.2.1](https://github.com/JEschete/VS-NativePort/releases/tag/0.2.1)
is tagged at `44d552c88`. It includes the unified Config menu and bounded
[translucent draws](https://github.com/JEschete/VS-NativePort/issues/813).
Versions earlier than 0.1.0 need a [clean installation](TESTER_RELEASE.md#upgrading-to-021).
The 0.1.0 and 0.2.0 launchers can update in place. Vanilla is the default.
Enhanced settings remain dormant in Vanilla.

- [Display settings](TESTER_RELEASE.md#game-mode) use Resolution Scaling and
  Geometry Stability. Enhanced includes [9x](https://github.com/JEschete/VS-NativePort/issues/796),
  [frame stats](https://github.com/JEschete/VS-NativePort/issues/801),
  [scene edges](https://github.com/JEschete/VS-NativePort/issues/795),
  [room loading](https://github.com/JEschete/VS-NativePort/issues/803)
  and [16:9 field fit](https://github.com/JEschete/VS-NativePort/issues/797).
  [Wide scenes](https://github.com/JEschete/VS-NativePort/issues/787)
  distinguishes preloaded artwork from active layers. Fixed artwork stays
  protected from its first picture. Movies retain their own framing.
- [Movable boxes](https://github.com/JEschete/VS-NativePort/issues/783),
  the [minimap](https://github.com/JEschete/VS-NativePort/issues/785)
  and [sphere wires](https://github.com/JEschete/VS-NativePort/issues/786)
  use the existing relevant display settings. [Smooth targeting](https://github.com/JEschete/VS-NativePort/issues/812)
  moves matching wires between frames and checks stationary actors and
  shadows against camera motion without changing the simulation clock.
  [Modern targeting](https://github.com/JEschete/VS-NativePort/issues/776)
  permits camera rotation and zoom before commitment.
- The [HUD editor](CONTROLS.md#hud-editor-enhanced) previews Weapon Status.
  Commands and Options retain field placement. Fixed submenus use stock
  positions without changing the saved layout. [Menu transitions](https://github.com/JEschete/VS-NativePort/issues/789),
  [Data](https://github.com/JEschete/VS-NativePort/issues/791),
  [Status](https://github.com/JEschete/VS-NativePort/issues/794) and
  [Map](https://github.com/JEschete/VS-NativePort/issues/788)
  no longer expose the field outside the backdrop.
- Enhanced adds [Exit at the title](https://github.com/JEschete/VS-NativePort/issues/781).
  Triangle closes Config to the field. Cross returns to commands.
  [Gear shortcuts](CONTROLS.md#gear-shortcuts-enhanced) still require a hold.
  [Card transfers](TESTER_RELEASE.md#transfer-saves) remain launcher-only.
- Shared fixes cover [save directions](https://github.com/JEschete/VS-NativePort/issues/778)
  and [effect cleanup](https://github.com/JEschete/VS-NativePort/issues/777).
  The conditional leak was not established as the cause of long-session slowdown.

- [Config](https://github.com/JEschete/VS-NativePort/issues/764)
  includes Controls, Camera and Equipment on the same Items-style strip.
  Exit stays on the main command list. L1/R1 switches categories. Display
  includes field fit and scene edges; Performance includes frame stats
  and room loading. The HUD editor is under Interface.

## Next steps and limits

- [Frame pacing](https://github.com/JEschete/VS-NativePort/issues/784)
  now limits completed pictures. Animated palettes reuse unchanged index
  textures during room entry. The longer slow interval spanning menus and Heal
  was not reproduced. The local 120 Hz display is not the reported 60 Hz TV.
- Config > Graphics has independent, default-Off
  [antialiasing](https://github.com/JEschete/VS-NativePort/issues/798),
  [room filtering](https://github.com/JEschete/VS-NativePort/issues/799) and
  [CRT](https://github.com/JEschete/VS-NativePort/issues/802) controls.
- [Boss intro skip](https://github.com/JEschete/VS-NativePort/issues/804)
  runs verified noninteractive introductions without pacing after a Start hold.
  It does not bypass event logic or replace authored skips.
- [Data shortcut](https://github.com/JEschete/VS-NativePort/issues/805) and
  [Quick files](https://github.com/JEschete/VS-NativePort/issues/806) require an
  enabled save point. [HD text](https://github.com/JEschete/VS-NativePort/issues/810)
  reconstructs the imported glyphs, not an external font pack.
- The [Linux source build](../README.md#linux-x86-64) targets Ubuntu x86-64
  Desktop, command-line extraction and a [GTK launcher](https://github.com/JEschete/VS-NativePort/issues/834).
  Updates and raw card transfer remain Windows-only.
  [#807](https://github.com/JEschete/VS-NativePort/issues/807) used
  software Vulkan and dummy audio. Physical GPU, sound and controller checks
  remain open; no Linux package was added to the Windows release.
- Wide scenes may expose unfinished scenery. Close zoom has no wall collision.
  Gear matching uses carried slots and part identities, not persistent unique
  IDs. Shield memory lasts one session. Raw card transfers support USA
  `.srm` and `.mcd`, not emulator save states.
- The [roadmap limits](https://github.com/JEschete/VS-NativePort/issues/217#issuecomment-8207524626)
  remain: independent clean Windows installation and uninterrupted progression
  through the ending, credits and clear save. Dullahan, reflected-kill and
  [MAP135 to MAP136](https://github.com/JEschete/VS-NativePort/issues/726#issuecomment-8206453004)
  used assisted entry.
- Default `validate` checks [source accounting](pipeline/MANIFEST_AND_TRACKING.md),
  not the absence of binary dependencies. `--strict-no-binary-deps` still rejects
  [module data](ledgers/MODULE_DATA.csv), queued programs and intro snapshots.
  Workshop previews are static.
  [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
  has uncovered source material references.
