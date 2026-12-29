# Asset Pipeline: event scripts

[Asset pipeline index](../ASSET_PIPELINE.md) · [Cold read](EVENTS_COLD_READ.md) · [Rooms](ROOMS.md)

### 6.10 Event scripts (#202)

Event scripts are typed JSON programs ([#202](https://github.com/JEschete/VS-NativePort/issues/202)). The event VM
runs them from typed arguments; production never reads `EVENT\NNNN.EVT`, the MPD script sections or BATTLE.PRG's
script bytes, and never rebuilds them.

#### Files

- `events\event-NNNN.json` (`vs.event-script` 1, [schema](../../Native/Content/schemas/events/event-script.schema.json),
  `$id` `https://vs-nativeport/schemas/events/event-script.schema.json`, copied to `events\event-script.schema.json`):
  one converted `EVENT\NNNN.EVT`. It holds `schema`, `schema_version`, `id`, `source` with `source_sha256` (the disc
  file), an optional `display_name` and `script`.
- `events\subroutine.json`: BATTLE.PRG's built-in subroutine (132 bytes at file offset 0x8135C), which special
  operation 16 calls. The live VM loads it with the first event.
- `events\import\<id>.json` (`vs.event-import` 1): the original's size, byte patches (reserved bits, ignored
  text bits, gaps, padding) and `dialog` operand mappings. `markup_byte` is a UTF-8 byte position in the imported
  value; `original` replaces `native` only during offline reconstruction. The game does not open this file.
- `room.json` `gameplay.entry_script` and `gameplay.door_scripts`: the MPD room scripts, in the same `script` form
  ([ROOMS](ROOMS.md)).

`VS.Extract events <datadir> [--force]` converts the disc's events (`evt-json` 7, `Extract/EventScriptConversion.hpp`);
`VS.Extract authoring` runs it too. Each output is published only after its JSON and import rebuild the original byte
for byte. It records as dependencies the disc files its zone, room, item, animation set, music, sound bank, splash
image and effect ids come from (`Extract/NamedSources.hpp`, shared with rooms). A rerun reuses unchanged outputs. When a source
or dependency changes, the game refuses the event until a rerun converts it again; the rerun records the new hashes
when the files already hold the text it writes, and otherwise refuses to replace them without `--force`, so authored
edits are kept. Of the 512 event files, 101 are scripts and 411 are all-zero placeholders, which stay unconverted
(`skipped` in the content ledger).

Rerun `events` without `--force` to move the previous inline EVT values to
`text\strings.en.json`. The importer keeps edited wording and the event's display name,
checks the original table order, and refuses conflicting script or provenance changes.
It publishes event documents and text owners in the same transaction. Each scene
owns its roles; translation does not change the IDs or script references.
Events with `unlock_action` require the [base action tables](GAMEPLAY_CATALOGS.md)
for the same original-number checks as the runtime. A script with no action
references can still be converted independently.

#### Script form

`script` holds:

- `instructions`: each `{"op": <name>, <argument>: <value>, ...}`, optionally with `"label"`. The opcode catalog
  (`Content/EventOpcodeCatalog.hpp`) defines 215 operations and 522 typed arguments, each with its unit, role and
  the native handler that gives it meaning; the schema has one branch per executable operation (214). An unknown
  operation, a missing or extra argument and a value outside its field are refused.
- `text`: imported dialogue is an ordered list of references, for example
  `{"id":"text.event.manor-raiders.time-running-out"}`. The `text` argument of
  `show_dialog_text` names that same ID. Edit the wording in the [shared catalog](TEXT.md).
  Room-local and authored scripts may instead use a local ID with inline `markup`.
  Do not put a second copy of a shared value in a script.
- `frame_styles` `"9"` to `"15"`: text box frame shapes. Vertices are in 256ths of the box's width and height from its
  corner; the first `base_vertices` form the outline; `faces` list four vertices (a triangle ends with 255); a part
  replaces the outline from `start_edge` to `resume_edge`. Styles below 9 are built in.
- `vibrations` `"0"` to `"7"`: per motor (`small_motor`, `large_motor`) the `steps` (`[frames, level]`, frames 1 to
  255) and `end_level`. A motor may have any number of steps; only the original byte form holds at most 126
  small-motor steps, so a longer envelope is refused when a script is encoded back to EVT or MPD bytes (#621).

Argument kinds (`EventArgumentKind`, `Content/EventScript.hpp`):

| Kind | JSON value |
|---|---|
| unsigned, signed, boolean | a number or `true`/`false` in the field's range |
| enum | a name of the argument's domain (`ease_out`, `load_model_with_textures`, ...) |
| branch, branch back | the target instruction's `label` (`"label-3"`); the original's byte distance is derived |
| text | a line id of the same script |
| frame style, vibration | a style (9 to 15, or a built-in) or pattern (0 to 7) |
| event file | another scene's id (`event.family-farewell`) |
| script flag, actor, loop counter, thread | a flag (0 to 255 unless wider), an actor reference, a counter (16), a thread (4) |
| zone, destination zone, room | a zone or room id; `"current"` for destination zone 0; a room id must belong to the instruction's zone, and a room of the current zone stays a slot |
| item, animation set request, music, sound bank, splash image, effect | the catalog id the number binds |

An actor reference names a model when its top nibble is 0, a slot when it is 1 and passes other values through
(`ResolveScriptActorReference`). Catalog ids come from the converted catalogs (`Content/EventReferences.hpp`): zones and
rooms (§6.9, §6.3), items, animation-set requests, music, sound banks, splash images and effects (§6.11). A number no catalog binds
stays a number; a catalog listing one file under several numbers binds its id to the lowest. Loading refuses an id
no catalog binds, naming it. The converted corpus names zones 202 times, rooms 198, animation sets 81, sound banks 77,
music 72, effects 50 and splash images 36.

Corpus: 102 documents (101 events and the subroutine), 33,592 instructions of 180 operations, 761 dialog lines, 10
frame styles, 57 vibration patterns and 2,048 labelled instructions.

#### Runtime

`Content::LoadEventScript(store, id)` reads a published or authored event. A converted event's manifest output must
name it and be current; an event no output publishes is authored and must name no disc source (#624). Its
ids must resolve and `ValidateEventScript` must accept it (branch targets, line and style references, opcode ranges,
pattern selectors). `Event::MakeScriptProgram` builds the `ScriptProgram`: the typed commands, addressed by instruction
index, owned `Core::String::DialogText` runs, the frame styles as `Menu::FrameDefinition` and the vibration
patterns. Room scripts mount through `ScriptSource::FromRoomEntry` and `FromRoomDoor`. Thread cursors, return points
and the CombatLab trace ([COMBAT_LAB](../COMBAT_LAB.md), trace schema 3) are instruction indices; nothing keeps the original byte
layout or its 65,535-byte limit, so an event larger than the original form runs.

A box retains its selected line and token position, including when choices exchange
boxes. VM replacement cannot invalidate a displayed line. Reinitialization, closing,
replacement and session reset release it. The live program never encodes an EVT string.

Behaviour: the first-lever and silver-wolves replays match their baselines once byte cursors map to instruction
indices, and Debug and Release agree; the scene evidence is on [#202](https://github.com/JEschete/VS-NativePort/issues/202).

#### Authoring

`VS.Extract event-authoring <datadir>` updates existing event IDs, chains and
[room trigger arguments](ROOMS.md#trigger-conditions) together.
It also runs in `authoring`. This migration stages the owned documents before writing, retaining
edits, labels, file names, import records and the original VM numbers. A conflicting ID, schema
or owner stops publication. A second run on the migrated tree writes nothing.

Use the role in `id`, `load_next_event.event` and a room trigger's `run.event`.
For example `event.gallows-soul` lives at `events\event-0080.json`. The manifest key
`events.event-0080` and import record identify the storage slot, not the scene's meaning.
The [event schema](../../Native/Content/schemas/events/event-script.schema.json) lists the
roles under `$defs.event_id`. `Content::EventIdentities` maps them to the original numbers.
Dialogue scenes share the text catalog's scene names. Silent scenes identify a verified
trigger room, transition, camera operation or artwork. Renaming a label never changes a role.
Older `event-NNNN` references and integer room triggers still read; door script indexes
are local to their room and do not name external events.

Edit `events\event-NNNN.json` and start the game; no repack or reconversion is needed. The tests "An edited event file
plays its new value through production" and "An event file past the original byte form plays through production"
(`Native\Tests\src\EventScriptVmLiveTests.cpp`) publish an edited event and run it through the live VM. The
[cold read](EVENTS_COLD_READ.md) records ten seeded edits with their meanings.

To add an event in an unassigned VM slot, write `events\event-NNNN.json` with the unused number,
its `event-NNNN` ID and no `source` or `source_sha256`:
the file alone registers it, and `load_next_event` or a room trigger starts it by id. No conversion output lists it,
so reconverting the disc keeps it. A document naming a disc source is a converted event and loads only while the
manifest publishes it and the source still has its recorded hash. "An authored event without a disc source plays
through production" runs one through the live VM.

#### Limits

- No event starts an XA stream. The ending starts its music by track id ([ENDING_MUSIC](ENDING_MUSIC.md)).
