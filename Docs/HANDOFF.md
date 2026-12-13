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
SEQ playback reads only native clips: the packed-bank readers, the initial
vector decoder, the bank registry, the event length table and the work buffer
are removed, and the actor's bank pointer slots stay reserved for the layout.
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

#203 and #204 are closed. Finish the open acceptance boxes of #205
(`ValidateSeqBank` refusals, exact-tick timing and combat trigger traces, cold
reads, inspection exports, `[extract]` bank preservation), close it, then #207
and #200 in that order (the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) table). The
`gimmick-interaction` command is named (`lift`, `drop`, `push`); its migration
evidence is on #205.

## Open limits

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
