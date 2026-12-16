# Current Handoff

## Verified revision

Last verified code revision: `08ccced2168b2a914e409b85d6bd9c9319021e31` on
`main`. Exact-revision CI passed for the HF1 converter checkpoint:
[run 49714580833](https://github.com/JEschete/VS-NativePort/actions/runs/49714580833).
The shared catalog registration blocker is resolved; #211 remains open for
production challenge/result verification.

## Work in progress

The native text palette checkpoint is locally verified and awaits
exact-revision CI. It covers current-bank markup, per-glyph layout selection,
CLUT binding/restoration and preservation of all eight Save-font palette rows.
Debug and Release `[help-text]` each pass 1 case/10,615 assertions; Debug and
Release `[native-text]` each pass 44 cases/4,886 assertions. The extracted HF0
corpus test round-trips 1,650 lines, checks every imported palette word
against `TITLE.PRG`, and parses each line as native text. A second text
conversion preserved the manifest and Save text/font outputs byte-for-byte.
This does not yet select the manual's source palette rows 4-7 in production,
convert HF0 pages, or adopt the native help renderer.

## Next step

Confirm exact-revision CI for this palette checkpoint and post its limited
evidence on #212. Then return to the ordered #217 list at #209, followed by
#211, #213 and #212. Investigate a usable reference-capture route for #209; do
not claim visual parity without matched frames. Keep each issue open until its
production/runtime acceptance and exact-revision CI pass.

## Open limits

- #209 lacks matched story/credits/background reference frames; the recent
  DuckStation capture attempt timed out.
- #211's production challenge/result flow and remaining acceptance are open.
- #213 has HF1 conversion evidence, but production atlas adoption, page
  lifetimes and runtime/reference parity remain open.
- #212 has no typed HF0 page schema/converter or production help-page
  adoption. Palette parser/layout/backend groundwork is not runtime parity.
