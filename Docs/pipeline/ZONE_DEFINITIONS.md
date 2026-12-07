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
- `music` and `wave_bank` are independently resolved asset IDs, each nullable for absence.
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

Concrete store/resource loading, original-source publication and room/spawn/audio/render adoption
remain open. The resolver contract is not evidence that these production paths have migrated.
