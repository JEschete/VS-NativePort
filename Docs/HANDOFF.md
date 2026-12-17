# Current Handoff

## Verified code revision

`e92b342acfad16a13e41dae232f2fe8db9e570d0` on `main` contains the #593 enemy
speed slice. Runtime `ActorStats` retain 32-bit speeds; movement consumers avoid
the prior byte and arithmetic overflows by using bounded steps and wide range
calculations.

## Current state

The speed replay reaches combat, defeats Mandel and opens the reward UI. The
exact reward item claim is not yet verified, so #593 remains open. See
[#593](https://github.com/JEschete/VS-NativePort/issues/593) for evidence.

## Next ordered work

Continue #593 with the drop-chance scale, names longer than 24 bytes, dynamic
actions per part, then dynamic body-plan parts. After #593, continue with #604,
then #520.

## Open limits

- #593 still requires a verified reward-item claim and the remaining lifted
  limits with their controller replays.
- Do not close #593 until its acceptance criteria are demonstrated.
