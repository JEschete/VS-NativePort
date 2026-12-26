# Current Handoff

## Current work

`main` from `98325c892`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
Items own name, help, action and model references. Workshop results share those item identities, and
original model numbers and unused armor slots are import provenance. The current work is single-line
native menu text and ordered GPU submission.

## Next step

Use the [authored chest reproduction](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100202038)
to bring native text into the live loot list and information box. Preserve the foreground cursor and icon
layers, then follow the same bindings through inventory, container, workshop, status and rename. Keep
the stock comparisons and use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). The authored tonic row
  and help are missing. Do not substitute the topmost compatibility queue for ordered row text.
- An open chest is not proof of ownership. Authored use, equipment combat, save/reload, original card
  refusal and both-configuration parity still require integrated verification.
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.