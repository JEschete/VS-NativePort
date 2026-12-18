# Current Handoff

## Code checkpoint

`3efac9c87` on `main` implements the native renderer foundation and complete
publisher/developer-logo adoption for
[#604](https://github.com/JEschete/VS-NativePort/issues/604).
`f407cd3c4` fixes the coupled clear-save fixture cleanup under
[#634](https://github.com/JEschete/VS-NativePort/issues/634).
The issue checkpoints hold the commands, output comparisons, CI revision
and acceptance/closure state; this file does not duplicate that evidence.

## Current state

The SDL3 GPU path has typed targets, textures/materials, ordered draws,
owned captures and transactional no-restart reconfiguration. Desktop
presents and captures the logo targets directly. Compatibility comparisons
for the adopted slice are test-only, not a player-selectable backend.
The renderer contract is in [plan §6.2](plan/SYSTEMS.md#62-graphics-enginerender).

## Next step

The current request is #604, not implementation of its remaining migration
families. Follow the owner's next work selection and #4's overall order.
[#556](https://github.com/JEschete/VS-NativePort/issues/556) can use the new
API for the remaining title/ending work. The complete owner map is in
[EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer):
world #635, actors/shadows #638, effects/captures #639, shared UI #636,
and final frame/host integration and retirement #637.

## Open limits

EC-01 remains active: the other production families still depend on
compatibility. Do not remove bridge entries or claim retirement until its
consumer report has no shipping-path dependency and all family gates pass.
Native base presentation is independent of enhancements; widescreen,
aspect changes and other unapproved Phase 2 features remain hidden/off.
Reconfiguration fixtures do not authorize player availability.
