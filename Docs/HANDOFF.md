# Current Handoff

## Current revision and work

Branch: `main`. The SHP, WEP, SEQ and ZUD byte load paths are retired
([#203](https://github.com/JEschete/VS-NativePort/issues/203),
[#204](https://github.com/JEschete/VS-NativePort/issues/204),
[#205](https://github.com/JEschete/VS-NativePort/issues/205),
[#200](https://github.com/JEschete/VS-NativePort/issues/200)). Actor bodies,
weapons, sequence banks, room enemies and encyclopedia previews bind only their
converted native definitions, and a request without one is refused. The disc
reads, byte parses, fixed-buffer copies (F00786, F00797), the shared-sequence
search (F00794/F00795), the module buffers and the zone's ZUD cache are gone.
`LoadConverted*` reconstruction is offline-only (extractor and tests). Fixing
revisions, commands and exact-revision CI are on the issues, not in this
document.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the unrelated solution/tool-project edits. Recovery of the removed
worktrees is under `D:\Dev\NativePort\worktree-recovery-20261211`, with
unmerged heads under `refs/archive/worktrees/20261211/`.

## Next step

Finish the open acceptance boxes of #203 (native content past the original
limits, malformed and lifecycle tests, glTF validator, Blender and viewer
evidence, D26 readability and cold reads, matched-state comparisons, lighting
trace, inspection PNGs), close it, then #204, #205, #207 and #200 in that
order (the [#217](https://github.com/JEschete/VS-NativePort/issues/217) table).
#205's enums box needs a versioned authoring migration that names the
`gimmick-interaction` command (2 push, 1 drop, else pick up); the finding is on
#205.

## Open limits

- The packed-bank playback readers (`FindLiveAnimationHeader`, the actor
  record's bank pointers) remain but receive no bank; retiring them is #205
  work.
- Archetypes are still addressed by source ZUD ids and weapon appearances by
  item indices (#200, #204).
- Clip identities remain source positions; untitled sets keep request-number
  names.
- Previews play in place, show live-only bones in their keyed pose, and differ
  from production by its Q12 truncation (4.43 units on model 83's deepest
  chain).
- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved.
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.
