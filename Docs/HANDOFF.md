# Current Handoff

## Current work

`main` code revision `1fe67f20c`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
uses the shared catalog for indexed menu and battle text, equipment, card screens,
manual pages and event dialogue. See [item ownership](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8122024888),
[event adoption](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8123049967)
and [action bindings](https://github.com/JEschete/VS-NativePort/issues/670#issuecomment-8123050244).
No other workstream is active.

## Next step

Use the [text contract](pipeline/TEXT.md), [menu roles](pipeline/MENU_TEXT.md)
and [event format](pipeline/EVENTS.md). For an otherwise current extraction with
inline EVT text, run `VS.Extract events <datadir>` without `--force`. Keep edits
and resolve any reported conflict before retrying. Older roots need current
action tables and the previous `help-pages`, `battle-notices`, `menu-text`,
`ending-results`, `authoring`, `save-screen` and `items` upgrades.
Resume the [ordered tracker](https://github.com/JEschete/VS-NativePort/issues/4)
only when another work item is requested.

## Open limits

- The EVT role map covers imported events. Room-local scripts can retain inline
  markup and their own integer slots. Both use native dialogue tokens. Keep
  nonprinting reveal steps and centering measurements distinct.
- Stored weapon names are instance data. The two-frame MAINMENU entrance is
  presentation timing, not a simulated disc read. Migrating the indexed tables
  does not retire whole program overlays or the remaining EC-04 adapters.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
