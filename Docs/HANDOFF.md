# Current Handoff

## Current work

`main` after `8a4ff4902`: the [#647 reader migration](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8089957108)
removed the rebuilt G01904 table. [Presentation](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8090010806)
uses full action indices and learning tiers. Legacy reconstruction rejects lossy fields and extra actions.
The native hit multiplier uses the full byte. Enemy bindings, AI candidates and exclusions now accept
native-only actions. Physical base attacks select ticketed resolution and normal impact scripts by rule.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Category policies in AI,
previews, equipment and damage still use the original sixteen indices. Migrate the hit mediators and
classify the narrow hit, equipment, range, delay and cost fields.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.