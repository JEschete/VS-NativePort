# Current Handoff

## Current work

`main` after `b59aa0979`: the [#647 reader migration](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8089957108)
removed G01904. [AI and physical impacts](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8095552574)
support native-only actions. Category references now retain their identity and select named policies for
AI, previews, equipment and damage. Item recovery reads hits directly instead of copying two factors.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Migrate the hit mediators and
classify the narrow hit, equipment, range, delay and cost fields.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.