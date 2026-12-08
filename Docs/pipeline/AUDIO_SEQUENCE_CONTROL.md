# Asset Pipeline: native audio sequence controls

[Audio and movies, section 6.5](AUDIO_VIDEO.md)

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

Resource refusals retain the existing note core's partial-state behavior, not
a new rollback guarantee. The host still exposes existing scalar lookup tables
and source-shaped music keymaps/instrument slots. Owned native sample binding,
semantic keymap adoption and native program lookahead are separate remaining
work; a source-free note operation does not establish those contracts.

## Adoption boundary

These are [#199](https://github.com/JEschete/VS-NativePort/issues/199) /
[#501](https://github.com/JEschete/VS-NativePort/issues/501) execution
prerequisites, not a native event schema, sequence importer or owned sound-program
binding. Other command families still decode source operands. Program ownership,
typed playback identity, named events/targets and stop/reset integration remain
open. Native body loads still refuse model-local sound bytes.
