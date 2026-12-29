# Asset Pipeline: native audio sequence controls

[Audio and movies, section 6.5](AUDIO_VIDEO.md)

## Authoring tracks

Run `VS.Extract audio-sequences <datadir>` without `--force`. Look up a cue
in `audio\sequences.json` and edit its `.seq.json` file, not the index.
The [source aliases](../../Native/Content/include/Content/SequenceNames.hpp)
pin scene and zone bindings. Where there is no verified title, the imported
name describes the ensemble, bank or sound set. Changing its contents does
not rename it. The index also identifies one-byte zero placeholders.

`VS.Extract audio-role-authoring <datadir>` migrates the asset and audio catalogs, zone
selections, event and room scripts and bank registrations together. Select a cue with `asset.` plus
its sequence ID. A bank takes a verified cue or menu role, otherwise its instrument profile. The
role does not imply exclusive use. Former source IDs remain direct aliases. Empty selector slots
still map to their source placeholders. The driver uses `bank_id` and instrument index for sample
paths; these selectors are not filenames to author in scripts.

### Sample and stream cold read

The `[audio-cold-read]` cases use `random.Random("520:audio-banks")` and
`random.Random("520:audio-streams")`, sampling five sorted directory names under `audio/banks` and
`audio/streams/akao` respectively. Sort as strings. The original control for a stream is its block 13
content ID; shared samples are not a separate stream for each package.

For each bank, raise instrument 0's `root_note` one semitone. The same note now plays lower. Keep
the pitch scale `fine_tune`, envelope, SFZ sample and byte offsets unchanged. `first_instrument`
is 64 in these banks; the sample's directory index is zero, not 64.

| Bank | Cue role | Original root note | Fine tune | ADPCM loop offset |
|---|---|---:|---:|---:|
| 95 | Undercity West 2 | 36 | -28265 | 4688 |
| 52 | 18-channel ensemble | 72 | -15804 | 4704 |
| 41 | Forest pursuit | 72 | -15804 | 6352 |
| 80 | 27-channel boss | 90 | -448 | 16 |
| 77 | 32-channel boss | 48 | 25856 | 9984 |

The sampled stream prefixes `86a95aa0`, `f9b2f830`, `82807622`, `404868d0`, `b1e264fa`
belong to Meteor 1, Clearance, Snake Venom, Judgment and Demonscale respectively.
Each is mono, 28,588 PCM frames at pitch 2048 (22,050 Hz), non-repeating, with unread
`start_page` 2048. Append one zero frame and loop from frame 14: set `repeat`, `frames` and
`loop_frame` on the stream and matching channel, then export the WAV, SFZ and metadata together.
Neither that length nor that loop can be exported as an original header.

### Track format

`vs.audio-sequence` version 1 uses the [operation schema](../../Native/Content/schemas/audio/sequence.schema.json).
Each track lists events in playback order. An event can have a `label`; branches
and calls name that label, never a byte position. Labels are unique across the
whole score so channels can share phrases. `begin_loop` saves the next event;
`repeat` counts total passes, `repeat_forever` returns to that saved position,
and `finish` ends playback. Example:

```json
{"events":[
  {"op":"octave","octave":4,"label":"opening"},
  {"op":"begin_loop"},
  {"op":"note","pitch":"C#","ticks":48},
  {"op":"slide_volume","level":40,"ticks":320},
  {"op":"timed_rest","ticks":360},
  {"op":"repeat","passes":2},
  {"op":"finish"}
]}
```

Durations count sequencer ticks, not wall time. `note`, `rest` and `tie`
supply fallback durations. `timed_note`, `timed_rest` and `timed_tie` write
the duration before gate processing. Fixed timing can override both.
`tempo_increment` is the whole part of the accumulator increment, not BPM.
Pitch names index the current octave before transpose. Channel levels use
whole units before applying the existing fractional shifts; `pan_from_center`
is the signed adjustment to the driver's centre bias. The vibrato scaling
flag is independent of magnitude. Music oscillator setup delays the start;
sound effects instead specify an initial depth, or zero to retain it.

Music `channels` indexes the driver's channel slots and names each entry
label or `null`. Voice sets are lists of active bit positions. `patches`
is indexed by the `select_patch` argument; an empty zone list mutes that
patch. No patch table means patch selection does nothing. Drum keys index
`drums`, with `null` for empty records. A sound's `pairs` start first and
second tracks together. A missing half is `null`, not another track's start.
`sample_bank` selects the instrument bank; `uses_tags` is independent.

The source dispatch and timing definitions are in `Audio/Seq/Sequencer.cpp`,
`SequencerCore.cpp`, `Control.cpp`, `ChannelCommands.cpp`, `Envelope.cpp`
and `Modulation.cpp`. The importer follows reachable code from every entry,
including calls and conditional branches. It refuses unsupported reachable
instructions with the source offset before publishing. Unvisited data,
padding, ignored bits and original region placements remain in
`audio\import\<id>.json`. Offline reconstruction checks the published form
against the original; authoring and native execution do not invoke the encoder.

## Upgrading embedded banks

On an existing extraction, run these commands without `--force` after
`audio-sequences`. Keep backups of edits; a conflict is not permission to
overwrite other versions of a model, room or effect.

```
VS.Extract model-sounds Native\data
VS.Extract effects Native\data
VS.Extract rooms Native\data
```

`model-sounds` moves named SHP and ZUD models from an exclusive trailing
sound buffer view to a `sound` ID. The model owns its bank. An effect
package's `sound_programs` references one score per assigned sound, preserving
the unset slot at zero. Model and effect references resolve under `audio\sfx`.
A room's `gameplay.sound_effects` lists one score per one-based sound slot
in the room's own file set. The source's entry offsets, ignored bits and
padding are offline data; they are not track arguments.

## Resolved control flow

The shared sequencer operations accept native-sized instruction positions for
jumps, calls, returns and loops without decoding operands or rebuilding a
program. Legacy byte commands resolve their offsets into the same operations.
Selected targets are bounded before mutation; an untaken branch does not require
a valid unused target. Fallthrough and saved return positions may name the end,
but execution/return to the end refuses.

Loop counts are positive 16-bit values; the source adapter expands zero to 256.
The existing four-entry wrapping loop stack and 16-bit step/iteration behavior
remain unchanged. Refused operations preserve the cursor and loop state.

## Resolved channel mix

Channel volume, volume balance, pan and key-on volume ramps have source-free
operations shared with the byte commands. Inputs use the existing channel
state's exact units: signed volume with 23 fractional bits, and unsigned balance
and pan with eight fractional bits. They are not byte operands or normalized
floating-point gains. Native callers retain fractional values unavailable in
the source commands.

Ramp durations are positive 16-bit control-tick counts, not encoded bytes;
source zero is expanded to 256 only by the source adapter. A zero native duration
returns an explicit refusal without changing any channel field. The mixer
consumes the resulting ramp state directly.

The existing rounding and state transitions remain authoritative. Volume ramps
clear the initial low 16 bits; balance ramps retain the initial `0x7F00` bits,
and pan ramps retain `0xFF00`. Slide differences retain wrapping 32-bit
subtraction and truncating division. Setting volume cancels both the current
volume ramp and the key-on ramp; setting pan cancels its ramp. Setting balance
does not cancel an existing balance ramp. Key-on ramps arm per-note music volume
ramps without immediately replacing the current volume. Dirty flags follow the
existing immediate-change and mixer rules.

## Resolved pitch and note timing

Octave, signed semitone transpose, fine tune, pitch-bend setup, portamento and
next/fixed note lengths also accept channel values directly. Transpose and
fine-tune additions retain signed 16-bit wrapping. Fine tune keeps the existing
low-byte, unsigned wrapping multiply and asymmetric sharp/flat shifts; these
values are not cents. Octave step commands retain their four-bit wrap.

Bend and portamento durations are positive 16-bit control-tick counts. Zero
refuses before mutation; only source adapters expand zero to 256. Portamento
still clears its prior key/transpose and replaces the play mode with legato.

Next/fixed note lengths accept 0-32767 ticks, bounded by the existing signed
stored/fixed-length fields rather than a byte. Larger values explicitly refuse
without mutation. Zero next length requests the note's table duration; zero
fixed length disables its override. Applying next length clears fixed timing
and sets note, gate and stored lengths. The source fixed-length command alone
adds its signed byte offset and clamps nonzero results to 1-255. Existing gate
release, note setup and countdown consumers remain unchanged.

## Resolved note execution

The note core also accepts a resolved note, tie or rest, an absolute semitone key
before channel transpose, a fallback duration and the next event's kind.
Its `NoteHost` has no program-read or opcode-dispatch interface. Byte sequencing
and resolved execution share gate setup, key-on/off, pitch, modulation, ties,
rests and pitch-bend setup; neither path reconstructs a program for the other.

The caller owns program advancement and lookahead, including lookahead's
held-play changes. Fallback duration applies only without a fixed/next override.
Native fallback durations are 1-32767 ticks; invalid durations or note kinds
refuse before state mutation. Track end is a lookahead kind, not a note event:
the program owner must perform its own stop/release operation.

Resource refusals retain the existing note core's partial-state behavior.
The program supplies typed pitch ranges and drums. The host supplies scalar
lookup tables and instrument records. Pitch and envelope arithmetic still
uses the sequencer's existing units.

## Resolved modulation

Vibrato, tremolo and auto-pan setup, depths and slides accept resolved channel
values. Oscillator rates and slide lengths are positive 16-bit tick counts, not
SFZ LFO frequencies in hertz. Vibrato/tremolo delays are independent nonnegative
signed 16-bit tick counts, and waveform selectors retain the existing host
table's byte-sized domain. Sound-effect setup requires zero delay because effect
mixing bypasses oscillator delays; this existing playback policy is unchanged.
Missing waveforms, zero rates/slide lengths, negative delays and nonzero effect
delays refuse before channel mutation.

Depths retain their exact channel representation: vibrato has a bit-15 scaling
mode and a Q8 magnitude, tremolo uses Q8, and auto-pan uses seven fractional bits.
Start-vibrato scaling still uses the low half of base pitch; immediate depth
changes use the full pitch. Slide subtraction, division and signed/unsigned step
storage remain unchanged. These internal values are not a finalized authoring
schema or a new waveform resource format.

Source adapters alone interpret the first vibrato/tremolo operand as music
delay or optional sound-effect depth, mask tremolo's source depth, and expand
zero rates/slide lengths to 256. Native setup supplies delay and depth separately.

Resolved noise clocks are 0-63; signed relative steps wrap within those six bits.
Out-of-range clocks issue no host writes. Noise/FM toggle durations are positive
16-bit tick counts; zero refuses before any channel or mode change. Source
adapters alone add one tick and expand zero to 257. Existing voice-mode
permissions, update flags, timer consumers and disable/reset behavior remain.
Random-pitch depth also accepts the current 16-bit channel value directly.

## Resolved envelopes

Envelope controls accept separate rate/level values and explicit exponential
curve/decreasing-direction booleans, not source mode numbers. Their current
channel-field domains are attack/sustain rate 0-127, decay rate/sustain level
0-15, and release rate 0-31. Invalid values refuse without changing the channel;
combined decay/level changes validate both fields before applying either.
Dirty and override flags retain the existing command behavior.

These are the current envelope engine's discrete rate values, not SFZ seconds:
attack/sustain split into shift `rate / 4` and step `rate % 4`; decay/release
use the rate as shift. Sustain level maps to
`min((level + 1) * 2048, 32767)`. Attack/sustain rate 127 and release rate 31
hold their phase. Source adapters alone retain unmasked operand spill into
neighboring fields and translate source mode numbers into curve/direction.

The channel still stores packed envelope words for the existing voice-output
adapter. These resolved controls do not retire that compatibility state or
define the native event authoring schema.

## Resolved instrument selection

The instrument command accepts an already resolved record and 16-bit channel
index, without a source operand or bank-mask resolver. It shares normal/silent
selection, volume-scale reset, keymap/override clearing and output dirtiness
with the byte adapters. The simpler existing note-time instrument copy retains
its different policy and does not clear those flags.

The caller owns resource resolution and keeps the record available for later
note pitch lookup. This does not bind SFZ paths or expand the live global sample
table. Sample-start and silent-sample representation still belong to the current
output adapter, independently of the program's keymap definitions.

## Adoption boundary

`Content::ReadModelSoundBankSource` is the import-only model-bank directory
reader for SHP and ZUD bodies. It preserves sparse source slots, aliases to the
same effect header, selectors, multiple program pairs and absent programs.
Signed entry offsets and program roots are bounded against the complete model
sound section; the next effect's header is not a program boundary. Malformed
directories return an offset-bearing error without publishing a partial result.
The original bytes remain model provenance. This reader does not decode events,
resolve sample resources or create a native playback bank.

[#501](https://github.com/JEschete/VS-NativePort/issues/501) publishes music
and sound-bank documents. Music slots resolve the current catalog binding
before replacing a cue and retain immutable programs independently of the
game heap. Music and selected effects take two game-clock updates, not
polls. The shared menu bank publishes on the next loading update after
the samples and before BATTLE starts. Pending, playing and saved layers keep their own references;
copies and swaps carry the event position, loop stack and selected patch.
`ExecuteSequenceStep` consumes the typed events and keymaps. The source
adapter is the control-tick comparison oracle. Menu, selected and embedded
sound banks retain their program identities across voice allocation.
Started voices retain their own leases until stopped, replaced or reset.
