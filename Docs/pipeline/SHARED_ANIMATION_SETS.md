# Asset Pipeline: shared animation sets

Part of [character models, section 6.2.1](CHARACTER_MODELS.md#621-container-schema-and-optional-extension).
Implementation: [#206](https://github.com/JEschete/VS-NativePort/issues/206).

## Imported representation

Converter `esq-json` version 4 writes each `OBJ\E*.ESQ` as
`models\animation-sets\<ESQ>.json`, registered as `animation-set.obj.<stem>`,
in schema `vs.animation-set` version 4
([AnimationSet.hpp](../../Native/Content/include/Content/AnimationSet.hpp),
[animation-set.schema.json](../../Native/Content/schemas/animation-set.schema.json)).
These source-derived identities/selectors remain compatibility debt, not
completed semantic authoring.

A set contains ordered entries: a selector (model number or model kind),
a texture row or `null`, a bone count and a bank in the `vs.actor-animation`
form. It lives separately because multiple models play it. Native definitions
have no 15-entry ceiling; only offline ESQ encoding retains that original limit.

Associations come from `BATTLE.PRG` tables, not filenames (`EsqConversion.cpp`).
A model plays the first entry whose selector matches its number or kind.
Texture selection independently uses the first exact-model match. The set
tables identify source extents. Conversion rejects:

- An entry no listed model plays, or a model with a different bone count.
- A texture row whose selector is not a listed model number.
- Duplicate selectors, an unlisted set or a table entry with no listed set.

Each output depends on `BATTLE.PRG` and every bound model; changing a dependency
invalidates conversion. Banks preserve their word-alignment padding.
Source quirks stay explicit:

- A final track command may be cut off by its bank/next element. The original
  clips end before that cut. Preserve the cut bytes as unread data, but reject
  an authored clip that would play into them.
- Unused mappings beyond the declared clip headers are
  `{"unavailable_source_clip": n}`, distinct from a valid clip or intentional
  `null` slot. The number is provenance for exact offline reconstruction, not
  a native clip identity. Native selection reports an error without inventing
  a clip, silently selecting nothing or falling back to packed bytes.
  Import still rejects headers extending beyond their bank
  ([#602](https://github.com/JEschete/VS-NativePort/issues/602)).

## Shared-set definitions and publication

`Content::LoadAnimationSetDefinition` resolves a registered set ID, rechecks
source/dependencies and parses a fresh immutable authored snapshot. Missing
outputs, changed dependencies, provenance mismatches, duplicate selectors and
invalid bank references fail explicitly. Earlier owners survive edits and
store teardown. `ValidateAnimationSetDefinition` never invokes an encoder.

Production stages and validates the set before binding any actor. The ordered
animation search and independent texture-row search above remain unchanged.
Every matching actor must have the declared bone count, including actors
initialized after publication. Aliasing immutable bank owners retain the set;
pose/event cursors stay actor-local. This count check is not a semantic
skeleton identity or retargeting contract.

The three ordinary shared slots are separate from the actor-local special slot
and require retirement before replacement. Paired effect reads stage without
acquiring a texture page until dimensions/pixels and every actor binding are
valid. Cancellation releases the read and buffer; invalid input never publishes
the set. Retirement prechecks displaced-vertex unwind and texture ownership
before changing actors. Busy/refused retirement preserves bindings and selected
poses for retry ([#603](https://github.com/JEschete/VS-NativePort/issues/603)).

Production shared loading does not reconstruct ESQ or require its encoder.
`LoadConvertedAnimationSet` remains explicit offline reconstruction.
`RequireConversions` requires current `esq-json` outputs at startup.
The request boundary still translates original set tables into registered IDs;
ETM reconstruction remains a separate
[#207](https://github.com/JEschete/VS-NativePort/issues/207) bridge.

## Shared-set source mapping upgrade

`VS.Extract authoring <datadir>` and non-forced `models` runs upgrade version 2
sets without replacing other edits. Before marking a mapping unavailable, the
upgrade verifies its original source hash and matches selector, animation index
and source clip. An authored broken reference that is not an original alias is
refused, not repaired. Files replace atomically; the converter version publishes
last so interruption is retryable. A second run leaves current files unchanged.

If an authored bank grows until an unavailable source number overlaps a real
clip, the native unavailable state remains valid, but offline encoding refuses
that lossy representation instead of turning provenance into a playable clip.

The final authoring stage upgrades version 3 sets to named commands and scale
flags without changing their values or bindings. Commands declare `frames`
and `delta_per_frame` with explicit x/y/z axes; null retains that axis's previous
delta. Flags name `initial_scales` and `scale_tracks`. The shared bank contract,
units and cross-format upgrade stages are in
[section 6.2.1](CHARACTER_MODELS.md#621-container-schema-and-optional-extension)
([#607](https://github.com/JEschete/VS-NativePort/issues/607)).

## Original scene prerequisites

An external event does not necessarily create every actor it uses. The E087
component in MAP101 (zone 27, room 0) requires the original room's actor 2 for
its initial ground-point camera queries. Keep `room_events: "production"`:
the room's entry events and placements run before the external request at the
first free-control frame. An isolated empty-placement fixture removes that
actor; starting E087 alone only restores original placements in later rooms.

Use the original E087 -> MAP415 -> E089 chain, including its sound-bank setup,
not direct MAP415 or a substituted actor/bank. A component request does not
establish earned combat/campaign progression
([#608](https://github.com/JEschete/VS-NativePort/issues/608)).

## Remaining adoption

Semantic set/actor/skeleton/clip identities, remaining authoring meanings and
compatibility retirement, and the shared skeletal/facial inspector,
exports and interchange gates remain open in #206. Conversion, typed loading
or a passing preservation test does not establish those gates or retire all
identity adapters.
