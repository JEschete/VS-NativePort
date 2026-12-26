# Current Handoff

## Current work

`main` after `f30851f7d`: the [#647 reader migration](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8089957108)
removed the rebuilt G01904 table. The presentation follow-up preserves full action indices, routes native
spells as casts and uses the equipped weapon's learning tier for native Break Art sequences.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Trace AI candidate storage,
exclusions and slot lookups through selection and execution. Category policies in planning, previews and
damage still use the original sixteen indices. Separate secondary impact scripts from primary effect
packages; migrate the hit mediators and classify the narrow hit, equipment, range, delay and cost fields.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- [#650](https://github.com/JEschete/VS-NativePort/issues/650) still requires the owner to use Authored Gale
  from slot 3 with Information on, see its banner and confirm no scene-notification refusal.
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.