# Current Handoff

## Code checkpoint

`89f96834a` on `main` contains the in-progress #646 migration of mutable
action unlocks and learning progress to semantic identities, plus the
ownership/promotion corrections needed to keep the legacy compatibility
projection tracked as migration debt. It separates mutable unlock state from
immutable action rules, updates producers and consumers, persists identities
in native snapshots, maps legacy memory-card records through an explicit
codec, and adds authored-action support to the Player. #646 remains open; this
checkpoint is not gameplay acceptance.

The implementation passed scoped source quality, focused Debug and Release
native tests, and the Player unit suite:

- `python tools\lint\quality.py --since HEAD` with `VS_JOBS=4`: 0 findings,
  0 new.
- `test-native.cmd Debug "[action-unlock],[action-unlock-codec],[learning-catalog],[native-snapshot],[save-memory-card],[event-script]"`:
  116 cases, 14,023 assertions passed.
- The same focused selection in Release: 116 cases, 14,023 assertions passed.
- `[action-outcomes][F01851]` in Debug and Release: 2 cases, 1,045 assertions
  passed in each configuration.
- `python -m unittest discover -s Native\Player\tests -v`: 216 tests passed.
- `python tools\test\regression.py static`: 0 regressions.

## Current blocker and limits

The authored gameplay criteria and stock controller/replay criteria are not
verified. AI Player run `67147cdfcf274fbca5291448551632e1` used an unchanged
save and the documented debug-zone-jump route, but ended with
`Game produced no supported player observations`; its native log contains no
first frame. A separate physical-door run, `24533b25153a4a56af34dbf4afeb8d57`,
reached the doorway but the attempted Cross input was not sampled. A direct
Desktop smoke attempt also stalled before its first frame/window. The exact
startup/input cause remains unconfirmed; do not infer a cause or bypass
ordinary controller gameplay.

Still required for #646: stock unlock through controller input; Debug and
Release replay fingerprint comparison; authored native-only action learning,
use, native save/reload and clean memory-card refusal through controller
gameplay; exact-revision CI. CI first found stale G02095 ownership and an
inaccurate F01851 no-bridge claim, then found F01851 still marked `done` while
its promotion was `wip`. The latest run also found a missing baseline test
name; a focused identity-to-legacy projection regression now retains that
behavior and clears stale flags. The ledgers map G02095 to catalog-backed
new-game defaults and track F01851 as in progress with its legacy projection
still explicit; local ledger checks pass. Do not close #646 before all gates
pass.

## Next step

Resolve the bounded Desktop startup/first-frame blocker before another long
Player run. Then complete the missing controller and save/reload acceptance
without editing progress, flags, HP, inventory, loadout or outcomes. Record
the exact commands and evidence on #646, run the required final gates, and
close the issue only after exact-revision CI succeeds.
