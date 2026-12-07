# Asset Pipeline: typed character resource readers

[Character models and animation, section 6.2](CHARACTER_MODELS.md)

`Content::LoadCharacterModelDefinition` and `LoadCharacterAnimationDefinition`
resolve stable IDs to immutable owned documents for the
[#199](https://github.com/JEschete/VS-NativePort/issues/199) producer handoff.
They take a `DataStore`, output ID and event strides, not a sector address or
legacy read size. The model result owns its geometry, image payload and banks;
an animation result shares ownership of its containing model snapshot.

## Validation and lifetime

`DataStore::RequireConversion` checks the requested converter version, fully
rehashes its original source/dependencies (including an alias's physical owner),
and requires its output files. It neither reads nor publishes the startup stamp
cache and does not require unrelated conversion families to be complete.

The readers then decode current authored inputs and check manifest identity.
Animation reads also validate the owning model and the bank's registered ID.
The shared model decoder checks every owned bank against its actual bone count.
This is not a general retargeting or cross-archetype skeleton-compatibility rule.

The model cache compares captured inputs and event strides and parses that same
snapshot. Returned models/banks survive cache eviction, edited files and store
teardown without changing earlier immutable results. Failed reads return errors,
not stale resources.

## Open adoption limits

These readers do not reconstruct a container and parse it again. The shared
SHP/SEQ decoders still use legacy encoders for internal validation and embedded-bank
storage, however. Removing those constraints, complete archetype assembly,
species/enemy resolver integration and production playback adoption remain open.
The new APIs do not retire the SHP, SEQ or ZUD compatibility bridges or complete
[#200](https://github.com/JEschete/VS-NativePort/issues/200),
[#203](https://github.com/JEschete/VS-NativePort/issues/203) or
[#205](https://github.com/JEschete/VS-NativePort/issues/205).
