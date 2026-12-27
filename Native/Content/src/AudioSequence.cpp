#include "Content/AudioSequence.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
using Op = Core::SequenceOp;
using Event = Core::SequenceEvent;
using Program = Core::SequenceProgram;
using Names = std::map<std::string, std::size_t, std::less<>>;
template <class T>
using Result = std::expected<T, std::string>;

constexpr auto kAbsent = Core::kNoSequenceTarget;
constexpr std::string_view kSchema = "vs.audio-sequence";
constexpr int kMaxChannels = 32;
constexpr int kMaxTicks = 32767;
constexpr int kMaxSlide = 65535;
constexpr int kByte = 255;
constexpr int kHalf = 65535;
constexpr int kMagnitude = 127;
constexpr int kMinSigned = -128;
constexpr int kMaxClock = 63;
constexpr int kMaxNibble = 15;
constexpr int kMaxRelease = 31;
constexpr int kMaxEvents = 1 << 20;
constexpr int kMaxBank = 32767;
constexpr auto kPitches = std::to_array<std::string_view>(
    {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"});
constexpr auto kCurves = std::to_array<std::string_view>({
    "linear_increase",
    "linear_decrease",
    "exponential_increase",
    "exponential_decrease",
});

// A single vocabulary drives parsing, writing and schema generation. Timing is
// in sequencer ticks, not milliseconds; waits and tempo changes remain events.
enum class Field {
  kValue,
  kTicks,
  kSecondary,
  kWaveform,
  kAbsolute,
  kPitch,
  kCurve,
  kTarget
};
struct Argument {
  std::string_view name;
  Field field = Field::kValue;
  int low = 0;
  int high = kByte;
};
constexpr std::size_t kMaxArguments = 4;
struct Operation {
  Op op;
  std::string_view name;
  std::array<Argument, kMaxArguments> fields{};
};
constexpr Argument kPitch{"pitch", Field::kPitch};
constexpr Argument kLength{"ticks", Field::kTicks, 1, kMaxTicks};
constexpr Argument kTicks{"ticks", Field::kTicks, 1, kMaxSlide};
constexpr Argument kRate{"period_ticks", Field::kTicks, 1, kMaxSlide};
constexpr Argument kShape{"waveform", Field::kWaveform};
constexpr Argument SignedLevel(std::string_view name) {
  return {name, Field::kValue, kMinSigned, kMagnitude};
}
constexpr auto kVolume = SignedLevel("level");
constexpr auto kPan = SignedLevel("pan_from_center");
constexpr auto kSemitones = SignedLevel("semitones");
constexpr auto kTune = SignedLevel("fine_units");
constexpr Argument kMagnitudeField{"depth", Field::kValue, 0, kMagnitude};
constexpr Argument kAbsolute{"absolute_pitch_scale", Field::kAbsolute};
constexpr Argument kTarget{"target", Field::kTarget};
constexpr Argument kPass{"pass", Field::kValue, 1, kHalf};
constexpr Argument kTempo{"tempo_increment", Field::kValue, 0, kHalf};
constexpr Argument kReverb{"depth", Field::kValue, -32768, 32767};
constexpr Argument kDelay{"delay_ticks", Field::kSecondary, 0, kMaxTicks};
constexpr Argument kDepth{"initial_depth", Field::kSecondary, 0, kMagnitude};
constexpr Argument kCurve{"sustain_curve", Field::kCurve};
constexpr Argument kDecay{"decay_rate", Field::kValue, 0, kMaxNibble};
constexpr auto kOperations = std::to_array<Operation>({
    {Op::kNote, "note", {kPitch, kLength}},
    {Op::kRest, "rest", {kLength}},
    {Op::kTie, "tie", {kLength}},
    {Op::kTimedNote, "timed_note", {kPitch, kLength}},
    {Op::kTimedTie, "timed_tie", {kLength}},
    {Op::kTimedRest, "timed_rest", {kLength}},
    {Op::kFinish, "finish"},
    {Op::kInstrument, "select_instrument", {Argument{"instrument"}}},
    {Op::kNextLength,
     "next_length",
     {Argument{"ticks", Field::kTicks, 0, kMaxTicks}}},
    {Op::kBalance, "balance", {Argument{"level"}}},
    {Op::kBend, "pitch_bend", {kTicks, kSemitones}},
    {Op::kOctave, "octave", {Argument{"octave"}}},
    {Op::kOctaveUp, "octave_up"},
    {Op::kOctaveDown, "octave_down"},
    {Op::kVolume, "volume", {kVolume}},
    {Op::kSlideVolume, "slide_volume", {kTicks, kVolume}},
    {Op::kPan, "pan", {kPan}},
    {Op::kSlidePan, "slide_pan", {kTicks, kPan}},
    {Op::kNoiseClock,
     "noise_clock",
     {Argument{"clock", Field::kValue, 0, kMaxClock}}},
    {Op::kOffsetNoiseClock,
     "shift_noise_clock",
     {Argument{"steps", Field::kValue, 0, kMaxClock}}},
    {Op::kAttackRate,
     "attack",
     {Argument{"rate", Field::kValue, 0, kMagnitude}}},
    {Op::kDecayRate, "decay", {kDecay}},
    {Op::kSustainLevel,
     "sustain_level",
     {Argument{"level", Field::kValue, 0, kMaxNibble}}},
    {Op::kDecayAndSustain,
     "decay_and_sustain",
     {kDecay, Argument{"sustain_level", Field::kSecondary, 0, kMaxNibble}}},
    {Op::kSustainRate,
     "sustain_rate",
     {Argument{"rate", Field::kValue, 0, kMagnitude}}},
    {Op::kReleaseRate,
     "release",
     {Argument{"rate", Field::kValue, 0, kMaxRelease}}},
    {Op::kResetEnvelope, "reset_envelope"},
    {Op::kVibrato, "vibrato", {kRate, kShape, kDelay}},
    {Op::kVibratoDepth, "vibrato_depth", {kMagnitudeField, kAbsolute}},
    {Op::kDisableVibrato, "stop_vibrato"},
    {Op::kTremolo, "tremolo", {kRate, kShape, kDelay}},
    {Op::kTremoloDepth, "tremolo_depth", {kMagnitudeField}},
    {Op::kDisableTremolo, "stop_tremolo"},
    {Op::kSustainCurve, "sustain_curve", {kCurve}},
    {Op::kAutoPan, "auto_pan", {kRate, kShape}},
    {Op::kAutoPanDepth, "auto_pan_depth", {Argument{"depth"}}},
    {Op::kDisableAutoPan, "stop_auto_pan"},
    {Op::kTranspose, "transpose", {kSemitones}},
    {Op::kAddTranspose, "add_transpose", {kSemitones}},
    {Op::kReverbOn, "enable_reverb"},
    {Op::kReverbOff, "disable_reverb"},
    {Op::kNoiseOn, "enable_noise"},
    {Op::kNoiseOff, "disable_noise"},
    {Op::kFmOn, "enable_fm"},
    {Op::kFmOff, "disable_fm"},
    {Op::kBeginLoop, "begin_loop"},
    {Op::kRepeat, "repeat", {Argument{"passes", Field::kValue, 1, kHalf}}},
    {Op::kRepeatForever, "repeat_forever"},
    {Op::kResetEffects, "reset_voice_effects"},
    {Op::kLegato, "legato"},
    {Op::kEndHeldLookahead, "end_held_lookahead"},
    {Op::kFineTune, "fine_tune", {kTune}},
    {Op::kAddFineTune, "add_fine_tune", {kTune}},
    {Op::kFixedLengthOffset,
     "fixed_length_offset",
     {Argument{"offset_ticks", Field::kValue, kMinSigned, kMagnitude}}},
    {Op::kSlideVibrato, "slide_vibrato", {kTicks, kMagnitudeField, kAbsolute}},
    {Op::kSlideTremolo, "slide_tremolo", {kTicks, kMagnitudeField}},
    {Op::kSlideAutoPan, "slide_auto_pan", {kTicks, Argument{"depth"}}},
    {Op::kRandomPitch,
     "random_pitch",
     {Argument{"depth", Field::kValue, 0, kHalf}}},
    {Op::kResetRandomPitch, "reset_random_pitch"},
    {Op::kTempo, "tempo", {kTempo}},
    {Op::kSlideTempo, "slide_tempo", {kTicks, kTempo}},
    {Op::kReverbDepth, "reverb_depth", {kReverb}},
    {Op::kSlideReverb, "slide_reverb", {kLength, kReverb}},
    {Op::kDrums, "use_drum_map"},
    {Op::kJump, "jump", {kTarget}},
    {Op::kJumpAtThreshold,
     "jump_at_threshold",
     {Argument{"threshold", Field::kValue, 0, kHalf}, kTarget}},
    {Op::kJumpOnPass, "jump_on_pass", {kPass, kTarget}},
    {Op::kExitOnPass, "exit_on_pass", {kPass, kTarget}},
    {Op::kCall, "call", {kTarget}},
    {Op::kReturn, "return"},
    {Op::kPatch, "select_patch", {Argument{"patch", Field::kValue, 0, kHalf}}},
    {Op::kTimerDivisors,
     "timer_divisors",
     {Argument{"lower", Field::kValue, 0, kHalf},
      Argument{"upper", Field::kSecondary, 0, kHalf}}},
    {Op::kTimerCount,
     "timer_count",
     {Argument{"count", Field::kValue, 0, kHalf}}},
    {Op::kFinishOnReplacement, "finish_on_replacement"},
});

Operation ForKind(Operation spec, bool music) {
  if (!music && (spec.op == Op::kVibrato || spec.op == Op::kTremolo)) {
    spec.fields[2] = kDepth;
    spec.fields.back() = spec.op == Op::kVibrato
                             ? kAbsolute
                             : Argument{"reset_depth", Field::kAbsolute};
  }
  return spec;
}

template <std::size_t N>
Result<int> Choice(const Json& value,
                   const std::array<std::string_view, N>& names,
                   std::string_view where) {
  if (value.is_string()) {
    const auto it =
        std::ranges::find(names, value.get_ref<const std::string&>());
    if (it != names.end()) return static_cast<int>(it - names.begin());
  }
  return std::unexpected(
      std::format("{}: invalid choice {}", where, value.dump()));
}

Result<std::size_t> Reference(const Json& value, const Names& labels,
                              std::string_view where) {
  if (value.is_string()) {
    const auto it = labels.find(value.get_ref<const std::string&>());
    if (it != labels.end()) return it->second;
  }
  return std::unexpected(
      std::format("{}: unresolved sequence label {}", where, value.dump()));
}

Result<void> ReadField(Event& event, const Argument& arg, const Json& data,
                       const Names& labels, std::string_view where) {
  if (arg.field == Field::kTarget) {
    auto pos = Reference(data, labels, where);
    if (!pos) return std::unexpected(pos.error());
    event.target = *pos;
  } else if (arg.field == Field::kAbsolute) {
    if (!data.is_boolean()) {
      return std::unexpected(std::format("{}: expected a flag", where));
    }
    event.absolute = data.get<bool>();
  } else if (arg.field == Field::kPitch || arg.field == Field::kCurve) {
    const auto choice = arg.field == Field::kPitch
                            ? Choice(data, kPitches, where)
                            : Choice(data, kCurves, where);
    if (!choice) return std::unexpected(choice.error());
    event.value = arg.field == Field::kPitch ? *choice : 2 * (*choice) + 1;
  } else {
    const auto n = JsonWholeNumber(data);
    if (!n || *n < arg.low || *n > arg.high) {
      return std::unexpected(
          std::format("{}: expected integer {}..{}", where, arg.low, arg.high));
    }
    if (arg.field == Field::kValue) event.value = static_cast<int>(*n);
    if (arg.field == Field::kTicks) {
      event.ticks = static_cast<std::uint16_t>(*n);
    }
    if (arg.field == Field::kSecondary) {
      event.secondary = static_cast<std::uint16_t>(*n);
    }
    if (arg.field == Field::kWaveform) {
      event.waveform = static_cast<std::uint8_t>(*n);
    }
  }
  return {};
}

Result<Event> ReadEvent(const Json& item, const Names& labels, bool music,
                        const std::string& where) {
  JsonMembers fields(item, where);
  const auto name = fields.String("op");
  if (!name) return std::unexpected(name.error());
  const auto found = std::ranges::find(kOperations, *name, &Operation::name);
  if (found == kOperations.end()) {
    return std::unexpected(where + ": unknown operation " + *name);
  }
  const auto spec = ForKind(*found, music);
  Event event{.op = spec.op};
  std::array<std::string_view, kMaxArguments + 2> keys{"label", "op"};
  std::size_t count = 2;
  for (const auto& arg : spec.fields) {
    if (arg.name.empty()) break;
    keys.at(count++) = arg.name;
    const auto value = fields.Get(arg.name);
    if (!value) return std::unexpected(value.error());
    if (auto read =
            ReadField(event, arg, **value, labels, fields.Where(arg.name));
        !read) {
      return std::unexpected(read.error());
    }
  }
  if (auto only = fields.Only(std::span(keys).first(count)); !only) {
    return std::unexpected(only.error());
  }
  if (spec.op == Op::kTremolo && event.absolute && event.secondary) {
    return std::unexpected(where + ": reset_depth requires zero initial_depth");
  }
  return event;
}

// Within a track the caller chooses labels; source offsets are never names.
Result<Names> ReadTracks(const Json& tracks, Program& program, bool music,
                         const std::string& where) {
  if (!tracks.is_array()) return std::unexpected(where + ": expected a list");
  Names labels;
  std::size_t count = 0;
  for (const auto& track : tracks) {
    JsonMembers members(track, where);
    if (auto only = members.Only({"events"}); !only) {
      return std::unexpected(only.error());
    }
    const auto* events = members.Find("events");
    if (!events || !events->is_array() || events->empty() ||
        events->size() > kMaxEvents - count) {
      return std::unexpected(where + ": missing, empty or oversized track");
    }
    for (const auto& item : *events) {
      if (auto it = item.find("label"); it != item.end()) {
        if (!it->is_string() ||
            !IsContentId(it->get_ref<const std::string&>()) ||
            !labels.emplace(it->get<std::string>(), count).second) {
          return std::unexpected(
              std::format("{} event {}: invalid or duplicate label {}", where,
                          count, it->dump()));
        }
      }
      ++count;
    }
  }
  program.events.reserve(count);
  for (const auto& track : tracks) {
    for (const auto& item : track.at("events")) {
      auto event =
          ReadEvent(item, labels, music,
                    std::format("{} event {}", where, program.events.size()));
      if (!event) return std::unexpected(event.error());
      program.events.push_back(*event);
    }
    const auto end = program.events.back().op;
    if (end != Op::kFinish && end != Op::kJump && end != Op::kReturn &&
        end != Op::kRepeatForever) {
      return std::unexpected(std::format("{} event {}: track can fall through",
                                         where, program.events.size() - 1));
    }
  }
  return labels;
}

Result<void> ReadSound(const Json& item, const Names& labels,
                       Core::SequenceSound& sound, const std::string& where) {
  const JsonMembers fields(item, where);
  if (auto only = fields.Only({"sample_bank", "uses_tags", "pairs"}); !only) {
    return std::unexpected(only.error());
  }
  auto bank = fields.Unsigned("sample_bank", kMaxBank);
  auto tags = fields.Boolean("uses_tags");
  if (!bank) return std::unexpected(bank.error());
  if (!tags) return std::unexpected(tags.error());
  sound.sample_bank = static_cast<std::uint16_t>(*bank);
  sound.uses_tags = *tags;
  auto pairs = fields.Find("pairs");
  if (!pairs || !pairs->is_array() || pairs->empty()) {
    return std::unexpected(where + ": missing program pairs");
  }
  for (const auto& pair : *pairs) {
    JsonMembers entries(pair,
                        std::format("{}.pairs[{}]", where, sound.pairs.size()));
    if (auto only = entries.Only({"first", "second"}); !only) {
      return std::unexpected(only.error());
    }
    auto& result = sound.pairs.emplace_back();
    for (auto key : {"first", "second"}) {
      auto label = entries.Get(key);
      if (!label) return std::unexpected(label.error());
      if ((*label)->is_null()) continue;
      auto at = Reference(**label, labels, entries.Where(key));
      if (!at) return std::unexpected(at.error());
      (std::string_view(key) == "first" ? result.first : result.second) = *at;
    }
  }
  return {};
}

// Header masks are authored as sets of channel numbers, including channels
// which do not start a track but have reserved voices.
Result<std::uint32_t> ChannelSet(const JsonMembers& members,
                                 std::string_view key) {
  const auto* channels = members.Find(key);
  if (!channels || !channels->is_array()) {
    return std::unexpected(members.Where(key) + ": expected channels");
  }
  std::uint32_t mask = 0;
  for (const auto& channel : *channels) {
    auto index = JsonWholeNumber(channel);
    if (!index || *index < 0 || *index >= kMaxChannels ||
        (mask & (1U << *index))) {
      return std::unexpected(members.Where(key) +
                             ": invalid or repeated channel");
    }
    mask |= 1U << *index;
  }
  return mask;
}
Json ChannelList(std::uint32_t mask) {
  Json result = Json::array();
  for (int i = 0; i < kMaxChannels; ++i) {
    if (mask & (1U << i)) result.push_back(i);
  }
  return result;
}

template <class T>
Result<void> ReadZone(const Json& item, T& zone, const std::string& where) {
  const JsonMembers fields(item, where);
  if constexpr (std::is_same_v<T, Core::SequenceZone>) {
    if (auto only = fields.Only({"instrument", "low_key", "high_key",
                                 "attack_rate", "sustain_rate", "sustain_curve",
                                 "release_rate", "volume_scale"});
        !only) {
      return std::unexpected(only.error());
    }
    const auto low = fields.Unsigned("low_key", kByte);
    const auto high = fields.Unsigned("high_key", kByte);
    if (!low || !high || *low > *high) {
      return std::unexpected(where + ": invalid key range");
    }
    zone.low_key = static_cast<std::uint8_t>(*low);
    zone.high_key = static_cast<std::uint8_t>(*high);
  } else {
    if (auto only = fields.Only({"instrument", "note", "pan", "reverb",
                                 "attack_rate", "sustain_rate", "sustain_curve",
                                 "release_rate", "volume_scale"});
        !only) {
      return std::unexpected(only.error());
    }
    const auto note = fields.Unsigned("note", kByte);
    const auto pan = fields.Unsigned("pan", kMagnitude);
    const auto reverb = fields.Boolean("reverb");
    if (!note || !pan || !reverb) {
      return std::unexpected(where + ": invalid drum");
    }
    zone.note = static_cast<std::uint8_t>(*note);
    zone.pan = static_cast<std::uint8_t>(*pan);
    zone.reverb = *reverb;
  }
  auto instrument = fields.Unsigned("instrument", kByte);
  auto volume = fields.Unsigned("volume_scale", kByte);
  auto attack = fields.Unsigned("attack_rate", kByte);
  auto sustain = fields.Unsigned("sustain_rate", kByte);
  auto release = fields.Unsigned("release_rate", kByte);
  auto mode = fields.Get("sustain_curve");
  if (!instrument || !volume || !attack || !sustain || !release || !mode) {
    return std::unexpected(where + ": invalid instrument, level or envelope");
  }
  auto curve = Choice(**mode, kCurves, fields.Where("sustain_curve"));
  if (!curve) return std::unexpected(curve.error());
  zone.instrument = static_cast<std::uint8_t>(*instrument);
  zone.volume_scale = static_cast<std::uint8_t>(*volume);
  zone.envelope = {static_cast<std::uint8_t>(*attack),
                   static_cast<std::uint8_t>(*sustain),
                   static_cast<std::uint8_t>(2 * (*curve) + 1),
                   static_cast<std::uint8_t>(*release)};
  return {};
}

Result<void> ReadMusic(const Json& item, Core::SequenceMusic& music,
                       const std::string& where) {
  JsonMembers fields(item, where);
  if (auto only = fields.Only({"sequence_id", "sample_bank", "reverb_mode",
                               "keyed", "allocated", "resume_key_on",
                               "push_release", "patches", "drums"});
      !only) {
    return std::unexpected(only.error());
  }
  auto id = fields.Unsigned("sequence_id", kHalf);
  auto bank =
      fields.Unsigned("sample_bank", std::numeric_limits<std::uint32_t>::max());
  auto reverb = fields.Unsigned("reverb_mode", kHalf);
  auto keyed = ChannelSet(fields, "keyed");
  auto allocated = ChannelSet(fields, "allocated");
  auto resume = ChannelSet(fields, "resume_key_on");
  auto release = ChannelSet(fields, "push_release");
  if (!id || !bank || !reverb) {
    return std::unexpected(where + ": invalid sequence, reverb or bank");
  }
  if (!keyed || !allocated || !resume || !release) {
    return std::unexpected(where + ": invalid voice set");
  }
  music.sequence_id = static_cast<std::uint16_t>(*id);
  music.sample_bank = static_cast<std::uint32_t>(*bank);
  music.reverb_mode = static_cast<std::uint16_t>(*reverb);
  music.keyed = *keyed;
  music.allocated = *allocated;
  music.resume_key_on = *resume;
  music.push_release = *release;
  auto patches = fields.Find("patches");
  auto drums = fields.Find("drums");
  if (!patches || !drums || !patches->is_array() || !drums->is_array()) {
    return std::unexpected(where + ": missing keymaps");
  }
  for (const auto& zones : *patches) {
    if (!zones.is_array()) {
      return std::unexpected(where + ": expected patch zones");
    }
    auto& patch = music.patches.emplace_back();
    for (const auto& zone : zones) {
      const auto path = std::format("{}.patches[{}][{}]", where,
                                    music.patches.size() - 1, patch.size());
      if (auto read = ReadZone(zone, patch.emplace_back(), path); !read) {
        return read;
      }
    }
  }
  for (const auto& drum : *drums) {
    if (drum.is_null()) {
      music.drums.emplace_back();
      continue;
    }
    auto path = std::format("{}.drums[{}]", where, music.drums.size());
    if (auto read = ReadZone(drum, music.drums.emplace_back(), path); !read) {
      return read;
    }
  }
  return {};
}
}  // namespace

Result<AudioSequence> ParseAudioSequence(std::span<const std::byte> bytes,
                                         std::string_view where) {
  auto document = ParseJsonText(bytes, where);
  if (!document) return std::unexpected(document.error());
  JsonMembers fields(*document, std::string(where));
  if (auto schema = CheckJsonSchema(fields, where, kSchema, 1); !schema) {
    return std::unexpected(schema.error());
  }
  auto id = fields.String("id");
  if (!id || !IsContentId(*id)) {
    return std::unexpected(fields.Where("id") + ": invalid sequence id");
  }
  AudioSequence result{*id, {}};
  auto& program = result.program;
  const auto* music = fields.Find("music");
  const auto* tracks = fields.Find("tracks");
  if (!tracks) return std::unexpected(fields.Where("tracks") + ": missing");
  auto labels =
      ReadTracks(*tracks, program, music != nullptr, fields.Where("tracks"));
  if (!labels) return std::unexpected(labels.error());
  if (music) {
    if (auto only = fields.Only(
            {"schema", "schema_version", "id", "music", "channels", "tracks"});
        !only) {
      return std::unexpected(only.error());
    }
    if (auto read =
            ReadMusic(*music, program.music.emplace(), fields.Where("music"));
        !read) {
      return std::unexpected(read.error());
    }
    const auto* channels = fields.Find("channels");
    if (!channels || !channels->is_array() || channels->size() > kMaxChannels) {
      return std::unexpected(fields.Where("channels") +
                             ": expected at most 32 channels");
    }
    for (const auto& label : *channels) {
      if (label.is_null()) {
        program.channels.push_back(kAbsent);
        continue;
      }
      auto pos = Reference(label, *labels, fields.Where("channels"));
      if (!pos) return std::unexpected(pos.error());
      program.channels.push_back(*pos);
    }
    for (const auto& e : program.events) {
      // Without a patch table SelectPatch is a no-op (including MUSIC024).
      if (e.op == Op::kPatch && !program.music->patches.empty() &&
          static_cast<std::size_t>(e.value) >= program.music->patches.size()) {
        return std::unexpected(std::format("{}: no patch {}", where, e.value));
      }
    }
  } else {
    if (auto only =
            fields.Only({"schema", "schema_version", "id", "sounds", "tracks"});
        !only) {
      return std::unexpected(only.error());
    }
    const auto* sounds = fields.Find("sounds");
    if (!sounds || !sounds->is_array()) {
      return std::unexpected(fields.Where("sounds") + ": missing sounds");
    }
    for (const auto& sound : *sounds) {
      const auto path =
          std::format("{}.sounds[{}]", where, program.sounds.size());
      auto& entry = program.sounds.emplace_back();
      if (sound.is_null()) continue;
      if (auto read = ReadSound(sound, *labels, entry.emplace(), path); !read) {
        return std::unexpected(read.error());
      }
    }
  }
  return result;
}

namespace {
using Labels = std::map<std::size_t, std::string>;

Result<Labels> LabelTracks(const Program& program) {
  Labels labels;
  for (std::size_t i = 0; i < program.channels.size(); ++i) {
    const auto pos = program.channels[i];
    if (pos != kAbsent) labels.try_emplace(pos, std::format("channel-{}", i));
  }
  for (std::size_t slot = 0; slot < program.sounds.size(); ++slot) {
    const auto& sound = program.sounds[slot];
    if (!sound) continue;
    for (std::size_t i = 0; i < sound->pairs.size(); ++i) {
      const auto& pair = sound->pairs[i];
      const auto prefix = std::format("sound-{}.pair-{}", slot, i);
      if (pair.first != kAbsent) {
        labels.try_emplace(pair.first, prefix + ".first");
      }
      if (pair.second != kAbsent) {
        labels.try_emplace(pair.second, prefix + ".second");
      }
    }
  }
  std::map<std::string_view, std::size_t> names;
  for (const auto& event : program.events) {
    if (event.target == kAbsent || labels.contains(event.target)) continue;
    std::string_view role = "alternate";
    if (event.op == Op::kCall) role = "phrase";
    if (event.op == Op::kJump) role = "refrain";
    labels.emplace(event.target, std::format("{}-{}", role, ++names[role]));
  }
  if (!labels.empty() && labels.rbegin()->first >= program.events.size()) {
    return std::unexpected("sequence label outside program");
  }
  return labels;
}

std::optional<std::string_view> CurveName(int mode) {
  if (mode > 0 && (mode & 1) != 0 &&
      static_cast<std::size_t>(mode / 2) < kCurves.size()) {
    return kCurves.at(static_cast<std::size_t>(mode / 2));
  }
  return std::nullopt;
}

template <class T>
Result<Json> ZoneJson(const T& zone) {
  if constexpr (std::is_same_v<T, Core::SequenceDrum>) {
    if (zone == Core::SequenceDrum{}) return Json(nullptr);
  }
  auto curve = CurveName(zone.envelope.sustain_mode);
  if (!curve) return std::unexpected("invalid keymap sustain curve");
  Json result = {{"instrument", zone.instrument},
                 {"attack_rate", zone.envelope.attack_rate},
                 {"sustain_rate", zone.envelope.sustain_rate},
                 {"sustain_curve", *curve},
                 {"release_rate", zone.envelope.release_rate},
                 {"volume_scale", zone.volume_scale}};
  if constexpr (std::is_same_v<T, Core::SequenceZone>) {
    result["low_key"] = zone.low_key;
    result["high_key"] = zone.high_key;
  } else {
    result["note"] = zone.note;
    result["pan"] = zone.pan;
    result["reverb"] = zone.reverb;
  }
  return result;
}

Result<Json> MusicJson(const Core::SequenceMusic& music) {
  Json result = {{"sequence_id", music.sequence_id},
                 {"sample_bank", music.sample_bank},
                 {"reverb_mode", music.reverb_mode},
                 {"keyed", ChannelList(music.keyed)},
                 {"allocated", ChannelList(music.allocated)},
                 {"resume_key_on", ChannelList(music.resume_key_on)},
                 {"push_release", ChannelList(music.push_release)}};
  auto& patches = result["patches"] = Json::array();
  for (const auto& patch : music.patches) {
    Json zones = Json::array();
    for (const auto& zone : patch) {
      auto entry = ZoneJson(zone);
      if (!entry) return std::unexpected(entry.error());
      zones.push_back(std::move(*entry));
    }
    patches.push_back(std::move(zones));
  }
  auto& drums = result["drums"] = Json::array();
  for (const auto& drum : music.drums) {
    auto entry = ZoneJson(drum);
    if (!entry) return std::unexpected(entry.error());
    drums.push_back(std::move(*entry));
  }
  return result;
}

Json Label(const Labels& labels, std::size_t pos) {
  return pos == kAbsent ? Json(nullptr) : Json(labels.at(pos));
}

Json SoundsJson(const Program& program, const Labels& labels) {
  Json sounds = Json::array();
  for (const auto& sound : program.sounds) {
    if (!sound) {
      sounds.push_back(nullptr);
      continue;
    }
    Json pairs = Json::array();
    const auto& entry = *sound;
    for (const auto& pair : entry.pairs) {
      pairs.push_back({{"first", Label(labels, pair.first)},
                       {"second", Label(labels, pair.second)}});
    }
    sounds.push_back({{"sample_bank", entry.sample_bank},
                      {"uses_tags", entry.uses_tags},
                      {"pairs", std::move(pairs)}});
  }
  return sounds;
}

Result<Json> EventJson(const Event& event, const Labels& labels, bool music) {
  const auto found = std::ranges::find(kOperations, event.op, &Operation::op);
  if (found == kOperations.end()) {
    return std::unexpected("unknown native operation");
  }
  const auto spec = ForKind(*found, music);
  Json result = {{"op", spec.name}};
  for (const auto& arg : spec.fields) {
    if (arg.name.empty()) break;
    auto& field = result[std::string(arg.name)];
    switch (arg.field) {
      case Field::kValue:
        field = event.value;
        break;
      case Field::kTicks:
        field = event.ticks;
        break;
      case Field::kSecondary:
        field = event.secondary;
        break;
      case Field::kWaveform:
        field = event.waveform;
        break;
      case Field::kAbsolute:
        field = event.absolute;
        break;
      case Field::kTarget:
        field = Label(labels, event.target);
        break;
      case Field::kPitch:
        if (static_cast<std::size_t>(event.value) >= kPitches.size()) {
          return std::unexpected("invalid pitch");
        }
        field = kPitches.at(static_cast<std::size_t>(event.value));
        break;
      case Field::kCurve: {
        const auto name = CurveName(event.value);
        if (!name) return std::unexpected("invalid sustain curve");
        field = *name;
        break;
      }
    }
  }
  return result;
}

Json Integer(std::int64_t low, std::int64_t high) {
  return {{"type", "integer"}, {"minimum", low}, {"maximum", high}};
}
Json ArrayOf(Json entry) {
  return {{"type", "array"}, {"items", std::move(entry)}};
}
Json Nullable(Json value) {
  return {{"anyOf", Json::array({Json{{"type", "null"}}, std::move(value)})}};
}
Json ObjectOf(Json properties) {
  auto required = Json::array();
  for (const auto& [key, field] : properties.items()) required.push_back(key);
  properties["display_name"] = {{"type", "string"}};
  return {{"type", "object"},
          {"properties", std::move(properties)},
          {"required", std::move(required)},
          {"additionalProperties", false}};
}
Json NameSchema() {
  return {{"type", "string"}, {"pattern", "^[a-z0-9_.-]+$"}};
}
Json Domain(const Argument& arg) {
  switch (arg.field) {
    case Field::kAbsolute:
      return {{"type", "boolean"}};
    case Field::kTarget:
      return NameSchema();
    case Field::kCurve:
      return {{"enum", kCurves}};
    case Field::kPitch:
      return {{"enum", kPitches}};
    default:
      return Integer(arg.low, arg.high);
  }
}

Json OperationSchema(const Operation& spec) {
  Json properties = {{"op", {{"const", spec.name}}}};
  for (const auto& field : spec.fields) {
    if (!field.name.empty()) {
      properties[std::string(field.name)] = Domain(field);
    }
  }
  auto schema = ObjectOf(std::move(properties));
  schema["properties"]["label"] = NameSchema();
  return schema;
}

Json MusicSchema() {
  auto mask = ArrayOf(Integer(0, kMaxChannels - 1));
  mask["uniqueItems"] = true;
  const auto scalar = Integer(0, kByte);
  Json zone = {{"instrument", scalar},   {"attack_rate", scalar},
               {"sustain_rate", scalar}, {"sustain_curve", Domain(kCurve)},
               {"release_rate", scalar}, {"volume_scale", scalar}};
  Json drum = zone;
  drum["note"] = scalar;
  drum["pan"] = Integer(0, kMagnitude);
  drum["reverb"] = {{"type", "boolean"}};
  zone["low_key"] = scalar;
  zone["high_key"] = scalar;
  return ObjectOf(
      {{"sequence_id", Integer(0, kHalf)},
       {"sample_bank", Integer(0, std::numeric_limits<std::uint32_t>::max())},
       {"reverb_mode", Integer(0, kHalf)},
       {"keyed", mask},
       {"allocated", mask},
       {"resume_key_on", mask},
       {"push_release", mask},
       {"patches", ArrayOf(ArrayOf(ObjectOf(zone)))},
       {"drums", ArrayOf(Nullable(ObjectOf(drum)))}});
}

Json SequenceSchema(bool music) {
  auto operations = Json::array();
  for (const auto& spec : kOperations) {
    operations.push_back(OperationSchema(ForKind(spec, music)));
  }
  auto events = ArrayOf({{"oneOf", std::move(operations)}});
  events["minItems"] = 1;
  Json result = {
      {"schema", {{"const", kSchema}}},
      {"schema_version", {{"const", 1}}},
      {"id", NameSchema()},
      {"tracks", ArrayOf(ObjectOf({{"events", std::move(events)}}))}};
  const auto label = Nullable(NameSchema());
  if (music) {
    result["music"] = MusicSchema();
    result["channels"] = ArrayOf(label);
    result["channels"]["maxItems"] = kMaxChannels;
  } else {
    auto pairs = ArrayOf(ObjectOf({{"first", label}, {"second", label}}));
    pairs["minItems"] = 1;
    result["sounds"] =
        ArrayOf(Nullable(ObjectOf({{"sample_bank", Integer(0, kMaxBank)},
                                   {"uses_tags", {{"type", "boolean"}}},
                                   {"pairs", std::move(pairs)}})));
  }
  return ObjectOf(std::move(result));
}
}  // namespace

Result<std::string> FormatAudioSequence(const AudioSequence& sequence) {
  const auto& program = sequence.program;
  auto labels = LabelTracks(program);
  if (!labels) return std::unexpected(sequence.id + ": " + labels.error());
  Json json = {{"schema", kSchema}, {"schema_version", 1}, {"id", sequence.id}};
  if (program.music) {
    auto music = MusicJson(*program.music);
    if (!music) return std::unexpected(sequence.id + ": " + music.error());
    json["music"] = std::move(*music);
    auto& channels = json["channels"] = Json::array();
    for (auto index : program.channels) {
      channels.push_back(Label(*labels, index));
    }
  } else {
    json["sounds"] = SoundsJson(program, *labels);
  }
  auto& tracks = json["tracks"] = Json::array();
  Json events = Json::array();
  for (std::size_t i = 0; i < program.events.size(); ++i) {
    const auto& e = program.events[i];
    auto event = EventJson(e, *labels, program.music.has_value());
    if (!event) {
      return std::unexpected(
          std::format("{} event {}: {}", sequence.id, i, event.error()));
    }
    if (auto it = labels->find(i); it != labels->end()) {
      (*event)["label"] = it->second;
    }
    events.push_back(std::move(*event));
    if (e.op == Op::kJump || e.op == Op::kReturn || e.op == Op::kFinish ||
        e.op == Op::kRepeatForever) {
      tracks.push_back({{"events", std::move(events)}});
      events = Json::array();
    }
  }
  if (!events.empty()) {
    return std::unexpected(sequence.id + ": missing track end");
  }
  return FormatJsonText(json) + "\n";
}

std::string FormatAudioSequenceSchema() {
  return FormatJsonText(
             {{"$schema", "https://json-schema.org/draft/2020-12/schema"},
              {"$id",
               "https://vs-nativeport/schemas/audio/sequence.schema.json"},
              {"oneOf",
               Json::array({SequenceSchema(true), SequenceSchema(false)})}}) +
         "\n";
}
Result<AudioSequenceOwner> LoadAudioSequence(const DataStore& store,
                                             std::string_view id) {
  const auto* manifest = store.Conversions();
  const auto* output = manifest ? manifest->Find(id) : nullptr;
  if (!output || output->converter != kAudioSequenceConverter.name ||
      output->files.empty() || !output->files.front().ends_with(".seq.json")) {
    return std::unexpected(std::format(
        "{}: missing audio sequence (run VS.Extract audio-sequences <dir>)",
        id));
  }
  if (const auto current = store.RequireConversion(id, kAudioSequenceConverter);
      !current) {
    return std::unexpected(current.error());
  }
  const auto& path = output->files.front();
  const auto file = DirectoryFileReader(store.Root())(path);
  if (!file) return std::unexpected("cannot read " + path);
  auto loaded = ParseAudioSequence(*file, path);
  if (!loaded) return std::unexpected(loaded.error());
  if (loaded->id != id ||
      loaded->program.music.has_value() != path.starts_with("audio/music/")) {
    return std::unexpected(std::format(
        "{}: expected sequence {} of the registered kind", path, id));
  }
  return std::make_shared<const AudioSequence>(std::move(*loaded));
}

Result<AudioSequenceOwner> LoadAudioSequenceForSource(const DataStore& store,
                                                      std::string_view source) {
  const auto* manifest = store.Conversions();
  const ConversionOutput* match = nullptr;
  if (manifest) {
    for (const auto& output : manifest->outputs) {
      if (output.source != source ||
          output.converter != kAudioSequenceConverter.name ||
          output.files.empty() ||
          !output.files.front().ends_with(".seq.json")) {
        continue;
      }
      if (match) {
        return std::unexpected(std::string(source) +
                               ": ambiguous audio sequence");
      }
      match = &output;
    }
  }
  if (!match) {
    return std::unexpected(std::format(
        "{}: no audio sequence binding (run VS.Extract audio-sequences <dir>)",
        source));
  }
  return LoadAudioSequence(store, match->id);
}
}  // namespace VS::Content
