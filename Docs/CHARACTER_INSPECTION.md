# Production character inspection

[CombatLab](COMBAT_LAB.md) shows the actual production scene beside the selected actor's owned texture atlas,
model/texture sources, bones, skeletal clip/pose frame, shared-set association and facial-channel frames. Pause and
step use the same logical game clock; there is no separate viewer player or parser. Selection, palette preview
and export do not alter animation, stats, event flags or live texture pixels.

An unloaded actor or missing palette binding is reported, not replaced by a guessed model or palette. A retained
bank whose original association cannot be resolved against the published set is labeled `UNRESOLVED`; its capture
has a null source/entry/selector and `association_verified: false`. A resolved bank records its set `entry` index;
its `source_selector` is the imported ESQ selector, null for an entry authored natively.

Shared-bank inspection also identifies other live actors bound to the exact same
entry bank, including bindings in different shared slots. Sharing a set or
identical bank values does not establish this relationship. The display counts
these peers and reports shared or unresolved mutable texture ownership; the
export records each peer's slots and current clip/frame when playing that bank.
`shares_texture_instance: false` means distinct mutable texture instances, not
different immutable image resources. A null value means the peer has no resolved
native texture owner and does not establish isolation. Peer observations are
frozen with the selected actor's snapshot.

## Controls

| Key | Action |
|---|---|
| F9 | Show or hide the inspector. |
| PageUp / PageDown | Select the previous / next loaded native actor. |
| F6 / F7 | Pause or resume the production simulation / advance one logical tick while paused. |
| Shift-F12 | Switch the preview/export palette between normal and pulsed. |
| F12 | Export the current snapshot to a new actor/tick/palette directory under the run's trace folder. |

## Command-line options

| Option | Description |
|---|---|
| `--inspect-actor <0..16>` | Open read-only inspection for this live actor slot. |
| `--inspect-palette normal\|pulsed` | Choose the inspector/export palette. Default: `normal`. |
| `--export-character <new-dir>` | Export the selected actor at exit. Requires `--inspect-actor` and `--frames`, without `--sequence`. Refuses an existing directory. |

For a bounded capture using a production-scene preset:

```powershell
build\Release\VS.CombatLab.exe --scenario my-scene.json --start --frames 1800 --fixed-frame-ticks 7 --inspect-actor 3 --inspect-palette normal --export-character build\my-character-capture
```

## Capture contract

Each capture contains `atlas.png`, exact `atlas.indices.u8`, and individual PNG/index files for the currently active
expression channels. `capture.json`, written last, records the logical tick, actor, skeletal clip, shared bank,
expression frame/source region, chosen palette and exact palette words. Export frame numbers are zero-based; the
live channel's `current_frame` counter is one-based, with zero meaning inactive.

RGBA PNGs are convenience derivatives: STP material blending is not baked in, and only used indices have verified
palette bindings. Existing destinations are never overwritten. A failed write is reported and has no completed
`capture.json` marker; partial files are not a completed capture.

This is live-state inspection, not an arbitrary-character/clip authoring player. For any model with one of its
own SEQ banks or its bound shared set, `--export-animation-preview <glb>` and `--check-animation-preview <glb>`
(with `--preview-model <id> --preview-animation <id>`) write and check a
[glTF animation preview](pipeline/ANIMATION_PREVIEWS.md) for standard tools. Native semantic identities remain
tracked by [#206](https://github.com/JEschete/VS-NativePort/issues/206) and
[#207](https://github.com/JEschete/VS-NativePort/issues/207).
