# Asset Pipeline: native zone definitions

[Zone pipeline, section 6.9](ZONES.md)

`Content::ZoneDefinition` and [`zones/zone.schema.json`](../../Native/Content/schemas/zones/zone.schema.json)
define `vs.zone` version 1. This is a partial [#199](https://github.com/JEschete/VS-NativePort/issues/199)
contract, not production adoption or a replacement for the source converter.

- `id` is the zone identity. `rooms` and `enemies` name room membership and available immutable
  enemy definitions; placements and conditions remain room-owned.
- `textures` and `palettes` explicitly name image resources by their usage. Their list positions
  are not upload addresses or resource identities. Exact image/colour data belongs to the image
  producer, not duplicated zone fields.
- `music` and `wave_bank` are independently resolved identities, each nullable for absence.
  Music names an `asset.*` resource; wave banks name a registered `audio.bank.*` output or
  an explicitly registered `asset.*` alias of one. No raw asset-to-bank inference is performed.
  The original music selector is **not** a wave-bank file number: the native audio implementation
  maps it through `kWaveBankFileMap`. Import must resolve that distinction before authoring.
- All fields are required; unknown fields, wrong reference domains, malformed asset IDs and
  duplicate entries within a membership list fail. Empty membership is explicit. Counts and
  identity strings have no original byte/slot/name-length limit.

`ZoneJson` validates structure and emits stable JSON. `ZoneOf` validates the complete structure
before invoking its required resource producer for every typed reference, with file/member/index
context on refusal. A resource name alone does not establish a valid room, enemy, image or audio
payload. The definition owns its values; neither parsing nor writing uses a legacy encoder,
source files or an inverse provenance lookup.

## Wave-bank resource producer

`LoadAudioBankResource` resolves the existing `wave-bank` conversion output by ID, including
its physical alias owner, and checks current converter/source/dependency/file registration
through `DataStore::RequireConversion`. It parses the registered `bank.json` with `AudioBankOf`
and binds each available instrument to its registered SFZ and WAV files. Missing or multiple
metadata files, unregistered samples, malformed metadata and stale/deleted inputs fail.

The returned `AudioBankResource` owns metadata and the resolved SFZ paths. A missing instrument
path explicitly means an unavailable instrument. The producer uses the output's declared
directory, not the original music selector, source filename, bank number or a reconstructed
WAVE container. Authored metadata reloads independently of earlier returned values.

This validates metadata and sample-file registration/existence, not SFZ/WAV playback or complete
audio adoption. Playback remains responsible for loading the sample payloads. Zone runtime
integration must finish that stage before publishing playable resources.

The other concrete resource producers, aggregate store loading, original-source publication and
room/spawn/audio/render adoption remain open. The resolver contract is not evidence that these
production paths have migrated.
