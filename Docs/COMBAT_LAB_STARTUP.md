# Combat Lab startup

Part of the [Combat Lab guide](COMBAT_LAB.md).

## Feedback and timing

The Lab shows a readable loading screen before it reads the encounter catalog, opens audio and controllers, and
records the run configuration. Startup orchestration stays on the main thread; catalog input capture uses bounded
workers and Release cache misses decode zones on workers. `--scripted` runs do not open gamepads.
`startup.stage`, `startup.first_present` and `startup.interactive_present` records carry `elapsed_us` timestamps.
They separate the first loading frame from the first editor or encounter frame and show slow device, catalog or
renderer startup. A failed required step logs its error and stops startup.

## Encounter projection cache

The encounter projection is cached at `<data>\.cache\encounter-catalog.bin`
([#562](https://github.com/JEschete/VS-NativePort/issues/562)). Every read captures and hashes the native room JSON
and collision images, effective reference domains, source registrations, original ZND bytes and secondary-body
policy. Neither timestamps nor MPD payloads are cache inputs. A miss decodes those same captured bytes; deleting the
cache is safe but requires a full rebuild. Cold/rebuilt and warm startup timings must be reported separately.

The versioned, checksummed cache retains floors, doors, arrivals, music, availability and enemy spawn provenance,
not just `catalog.json`'s display fields. Damaged caches and publication failures are logged; partial zone reads
never replace a complete cache. Bump the cache version when projection or validation semantics change.
