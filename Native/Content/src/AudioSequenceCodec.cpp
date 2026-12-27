#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/AudioSequenceImport.hpp"
#include "Content/JsonText.hpp"
#include "Content/SourceBytes.hpp"

namespace VS::Content {
namespace {
using Kind = SequenceSource;
using Json = JsonDocument;
constexpr std::string_view kImportSchema = "vs.sequence-import";
struct SourceName {
  Kind kind;
  std::string_view name;
};
constexpr auto kKinds = std::to_array<SourceName>({
    {Kind::kMusic, "music"},
    {Kind::kShared, "shared"},
    {Kind::kShortShared, "short_shared"},
    {Kind::kBank, "bank"},
    {Kind::kEffect, "effect"},
});

using Op = Core::SequenceOp;
using Event = Core::SequenceEvent;
using Bytes = std::span<const std::byte>;
template <class T>
using Result = std::expected<T, std::string>;

// Sequencer.cpp dispatch and SequencerCore.cpp::RunNextCommand. The
// lookahead skip lengths are NOT an instruction length table (e.g. C9).
enum class Form {
  kNone,
  kValue,
  kNextLength,
  kSigned,
  kPair,
  kWord,
  kSignedWord,
  kWordSlide,
  kSignedWordSlide,
  kSlide,
  kSignedSlide,
  kClock,
  kPass,
  kOscillator,
  kVibrato,
  kVibratoSlide,
  kTremolo,
  kTremoloSlide,
  kJump,
  kBranch,
  kPassBranch,
  kNote,
  kTimed
};
struct Command {
  std::uint16_t code;
  Op op;
  Form form = Form::kNone;
};

constexpr auto kCommands = std::to_array<Command>({
    {0xA0, Op::kFinish},
    {0xA1, Op::kInstrument, Form::kValue},
    {0xA2, Op::kNextLength, Form::kNextLength},
    {0xA3, Op::kBalance, Form::kValue},
    {0xA4, Op::kBend, Form::kSignedSlide},
    {0xA5, Op::kOctave, Form::kValue},
    {0xA6, Op::kOctaveUp},
    {0xA7, Op::kOctaveDown},
    {0xA8, Op::kVolume, Form::kSigned},
    {0xA9, Op::kSlideVolume, Form::kSignedSlide},
    {0xAA, Op::kPan, Form::kSigned},
    {0xAB, Op::kSlidePan, Form::kSignedSlide},
    {0xAC, Op::kNoiseClock, Form::kClock},
    {0xAD, Op::kAttackRate, Form::kValue},
    {0xAE, Op::kDecayRate, Form::kValue},
    {0xAF, Op::kSustainLevel, Form::kValue},
    {0xB0, Op::kDecayAndSustain, Form::kPair},
    {0xB1, Op::kSustainRate, Form::kValue},
    {0xB2, Op::kReleaseRate, Form::kValue},
    {0xB3, Op::kResetEnvelope},
    {0xB4, Op::kVibrato, Form::kOscillator},
    {0xB5, Op::kVibratoDepth, Form::kVibrato},
    {0xB6, Op::kDisableVibrato},
    {0xB8, Op::kTremolo, Form::kOscillator},
    {0xB9, Op::kTremoloDepth, Form::kTremolo},
    {0xBA, Op::kDisableTremolo},
    {0xBB, Op::kSustainCurve, Form::kValue},
    {0xBC, Op::kAutoPan, Form::kSlide},
    {0xBD, Op::kAutoPanDepth, Form::kValue},
    {0xBE, Op::kDisableAutoPan},
    {0xC0, Op::kTranspose, Form::kSigned},
    {0xC1, Op::kAddTranspose, Form::kSigned},
    {0xC2, Op::kReverbOn},
    {0xC3, Op::kReverbOff},
    {0xC4, Op::kNoiseOn},
    {0xC5, Op::kNoiseOff},
    {0xC6, Op::kFmOn},
    {0xC7, Op::kFmOff},
    {0xC8, Op::kBeginLoop},
    {0xC9, Op::kRepeat, Form::kPass},
    {0xCA, Op::kRepeatForever},
    {0xCB, Op::kResetEffects},
    {0xCC, Op::kLegato},
    {0xCD, Op::kEndHeldLookahead},
    {0xD8, Op::kFineTune, Form::kSigned},
    {0xD9, Op::kAddFineTune, Form::kSigned},
    {0xDC, Op::kFixedLengthOffset, Form::kSigned},
    {0xDD, Op::kSlideVibrato, Form::kVibratoSlide},
    {0xDE, Op::kSlideTremolo, Form::kTremoloSlide},
    {0xDF, Op::kSlideAutoPan, Form::kSlide},
    {0xE1, Op::kRandomPitch, Form::kValue},
    {0xE2, Op::kResetRandomPitch},
    {0xFE00, Op::kTempo, Form::kWord},
    {0xFE01, Op::kSlideTempo, Form::kWordSlide},
    {0xFE02, Op::kReverbDepth, Form::kSignedWord},
    {0xFE03, Op::kSlideReverb, Form::kSignedWordSlide},
    {0xFE04, Op::kDrums},
    {0xFE06, Op::kJump, Form::kJump},
    {0xFE07, Op::kJumpAtThreshold, Form::kBranch},
    {0xFE08, Op::kJumpOnPass, Form::kPassBranch},
    {0xFE09, Op::kExitOnPass, Form::kPassBranch},
    {0xFE0E, Op::kCall, Form::kJump},
    {0xFE0F, Op::kReturn},
    {0xFE14, Op::kPatch, Form::kValue},
    {0xFE15, Op::kTimerDivisors, Form::kPair},
    {0xFE16, Op::kTimerCount, Form::kWord},
    {0xFE1F, Op::kFinishOnReplacement},
});

// G01833 at SLUS_010.40:0x1FE20. The twelfth (zero) cell is not a
// duration: there are eleven spellings per semitone, tie and rest.
constexpr auto kDurations =
    std::to_array<std::uint16_t>({192, 96, 48, 24, 12, 6, 3, 32, 16, 8, 4});
constexpr auto kNotes = std::to_array<Op>({Op::kNote, Op::kTie, Op::kRest});
constexpr auto kTimed =
    std::to_array<Op>({Op::kTimedNote, Op::kTimedTie, Op::kTimedRest});
constexpr unsigned kSemitones = 12;
constexpr unsigned kTimedStart = 0xF0;
constexpr unsigned kExtended = 0xFE;
constexpr unsigned kStop = 0xFF;
constexpr unsigned kClockMask = 0x3F;
constexpr unsigned kRelative = 0x40;
constexpr unsigned kHighBit = 0x80;
constexpr unsigned kDepthMask = 0x7F;
constexpr unsigned kFullCount = 256;
constexpr unsigned kShift = 8;
constexpr std::size_t kLongOperands = 3;

std::size_t OperandCount(Form form) {
  switch (form) {
    case Form::kNone:
    case Form::kNote:
      return 0;
    case Form::kOscillator:
    case Form::kWordSlide:
    case Form::kSignedWordSlide:
    case Form::kBranch:
    case Form::kPassBranch:
      return kLongOperands;
    case Form::kPair:
    case Form::kSlide:
    case Form::kSignedSlide:
    case Form::kTremoloSlide:
    case Form::kVibratoSlide:
    case Form::kWord:
    case Form::kSignedWord:
    case Form::kJump:
      return 2;
    default:
      return 1;
  }
}

std::size_t SizeOf(Command cmd) {
  return (cmd.code < kFullCount ? 1U : 2U) + OperandCount(cmd.form);
}

std::optional<Command> CommandOf(std::uint16_t code) {
  const bool timed = code >= kTimedStart && code < kExtended;
  if (timed || code < (kSemitones + 2) * kDurations.size()) {
    const auto key = timed ? code - kTimedStart : code / kDurations.size();
    const auto& ops = timed ? kTimed : kNotes;
    return Command{code, ops.at(key < kSemitones ? 0 : key - kSemitones + 1),
                   timed ? Form::kTimed : Form::kNote};
  }
  if (code == kStop) return Command{code, Op::kFinish};
  const auto found = std::ranges::find(kCommands, code, &Command::code);
  if (found == kCommands.end()) return std::nullopt;
  return *found;
}

std::optional<Command> CommandFor(const Event& event) {
  for (std::size_t i = 0; i < kNotes.size(); ++i) {
    if (event.op != kNotes.at(i) && event.op != kTimed.at(i)) continue;
    const auto key =
        i == 0 ? static_cast<std::size_t>(event.value) : kSemitones + i - 1;
    if (i == 0 && key >= kSemitones) return std::nullopt;
    if (event.op == kTimed.at(i)) {
      return CommandOf(static_cast<std::uint16_t>(kTimedStart + key));
    }
    const auto duration = std::ranges::find(kDurations, event.ticks);
    if (duration == kDurations.end()) return std::nullopt;
    const auto slot = static_cast<std::size_t>(duration - kDurations.begin());
    return CommandOf(
        static_cast<std::uint16_t>(key * kDurations.size() + slot));
  }
  const Op op = event.op == Op::kOffsetNoiseClock ? Op::kNoiseClock : event.op;
  const auto found = std::ranges::find(kCommands, op, &Command::op);
  if (found == kCommands.end()) return std::nullopt;
  return *found;
}

unsigned Byte(std::byte byte) { return std::to_integer<unsigned>(byte); }
std::uint16_t Count(unsigned value) {
  return static_cast<std::uint16_t>(value == 0 ? kFullCount : value);
}

void ReadModulation(Event& event, Form form, Bytes args, bool music) {
  const auto last = Byte(args.back());
  if (form == Form::kOscillator) {
    const auto first = Byte(args[0]);
    event.waveform = static_cast<std::uint8_t>(last);
    event.ticks = Count(Byte(args[1]));
    event.secondary =
        static_cast<std::uint16_t>(music ? first : first & kDepthMask);
    event.absolute = !music && (first & kHighBit) &&
                     (event.op == Op::kVibrato || !event.secondary);
    return;
  }
  if (args.size() == 2) event.ticks = Count(Byte(args[0]));
  event.value = static_cast<int>(last & kDepthMask);
  event.absolute = (form == Form::kVibrato || form == Form::kVibratoSlide) &&
                   (last & kHighBit);
}

int SignedByte(unsigned value) {
  return static_cast<int>(value ^ kHighBit) - static_cast<int>(kHighBit);
}

Result<Event> Decode(Command cmd, Bytes args, std::size_t after, bool music) {
  Event event{.op = cmd.op};
  if (cmd.form == Form::kNone) return event;
  if (cmd.form == Form::kNote || cmd.form == Form::kTimed) {
    const bool timed = cmd.form == Form::kTimed;
    const auto key =
        timed ? cmd.code - kTimedStart : cmd.code / kDurations.size();
    if (key < kSemitones) event.value = static_cast<int>(key);
    event.ticks = timed ? Byte(args.front())
                        : kDurations.at(cmd.code % kDurations.size());
    if (!event.ticks) return std::unexpected("zero explicit duration");
    return event;
  }
  const auto first = Byte(args.front());
  const auto last = Byte(args.back());
  switch (cmd.form) {
    case Form::kJump:
    case Form::kBranch:
    case Form::kPassBranch: {
      if (cmd.form == Form::kBranch) event.value = static_cast<int>(first);
      if (cmd.form == Form::kPassBranch) event.value = Count(first);
      const auto displacement = static_cast<std::int16_t>(
          source_bytes::Read(args, args.size() - 2, 2));
      const auto position = static_cast<std::int64_t>(after - 2) + displacement;
      if (position < 0) return std::unexpected("target before the start");
      event.target = static_cast<std::size_t>(position);
      break;
    }
    case Form::kWordSlide:
    case Form::kSignedWordSlide:
      event.ticks = Count(first);
      args = args.subspan(1);
      [[fallthrough]];
    case Form::kWord:
    case Form::kSignedWord: {
      const int word = static_cast<int>(source_bytes::Read(args, 0, 2));
      event.value =
          cmd.form == Form::kSignedWord || cmd.form == Form::kSignedWordSlide
              ? static_cast<std::int16_t>(word)
              : word;
      break;
    }
    case Form::kClock:
      if (first > kClockMask) event.op = Op::kOffsetNoiseClock;
      event.value = static_cast<int>(first & kClockMask);
      break;
    case Form::kPass:
      event.value = Count(first);
      break;
    case Form::kPair:
      event.secondary = static_cast<std::uint16_t>(last);
      event.value = static_cast<int>(first);
      break;
    case Form::kNextLength:
      event.ticks = static_cast<std::uint16_t>(first);
      break;
    case Form::kValue:
      event.value = static_cast<int>(first);
      break;
    case Form::kSigned:
      event.value = SignedByte(first);
      break;
    case Form::kSignedSlide:
    case Form::kSlide:
      event.ticks = Count(first);
      if (cmd.op == Op::kAutoPan) {
        event.waveform = static_cast<std::uint8_t>(last);
      } else {
        event.value = cmd.form == Form::kSlide ? static_cast<int>(last)
                                               : SignedByte(last);
      }
      break;
    default:
      ReadModulation(event, cmd.form, args, music);
      break;
  }
  return event;
}

// The table adapter alone encodes byte durations, relative offsets and
// alternate spellings. Verify by decoding rather than silently narrowing.
Result<void> WriteEvent(const Event& event, Command cmd,
                        std::span<std::byte> out, std::size_t after,
                        bool music) {
  if (cmd.code >= kFullCount) {
    out.front() = static_cast<std::byte>(kExtended);
    out = out.subspan(1);
  }
  if (event.op != Op::kFinish || Byte(out.front()) != kStop) {
    out.front() = static_cast<std::byte>(cmd.code);
  }
  out = out.subspan(1);
  const auto value = static_cast<std::byte>(event.value);
  switch (cmd.form) {
    case Form::kNote:
    case Form::kNone:
      break;
    case Form::kNextLength:
    case Form::kTimed:
      out.front() = static_cast<std::byte>(event.ticks);
      break;
    case Form::kValue:
    case Form::kSigned:
    case Form::kPass:
      out.front() = value;
      break;
    case Form::kClock:
      out.front() =
          value | (event.op == Op::kOffsetNoiseClock
                       ? static_cast<std::byte>(std::max(
                             kRelative, Byte(out.front()) & ~kClockMask))
                       : std::byte{});
      break;
    case Form::kPair:
      out[0] = value;
      out[1] = static_cast<std::byte>(event.secondary);
      break;
    case Form::kWordSlide:
    case Form::kSignedWordSlide:
      out.front() = static_cast<std::byte>(event.ticks);
      [[fallthrough]];
    case Form::kWord:
    case Form::kSignedWord:
      out[out.size() - 2] = value;
      out.back() = static_cast<std::byte>(event.value >> kShift);
      break;
    case Form::kJump:
    case Form::kBranch:
    case Form::kPassBranch: {
      if (out.size() > 2) out.front() = value;
      const auto relative = static_cast<std::int64_t>(event.target) -
                            static_cast<std::int64_t>(after - 2);
      if (!std::in_range<std::int16_t>(relative)) {
        return std::unexpected("branch exceeds signed source field");
      }
      out[out.size() - 2] = static_cast<std::byte>(relative);
      out.back() = static_cast<std::byte>(relative >> kShift);
      break;
    }
    case Form::kOscillator:
      out[0] = static_cast<std::byte>(event.secondary |
                                      (event.absolute ? kHighBit : 0)) |
               out[0];
      out[1] = static_cast<std::byte>(event.ticks);
      out[2] = static_cast<std::byte>(event.waveform);
      break;
    default:
      if (out.size() == 2) out.front() = static_cast<std::byte>(event.ticks);
      out.back() |=
          event.op == Op::kAutoPan
              ? static_cast<std::byte>(event.waveform)
              : value | static_cast<std::byte>(event.absolute ? kHighBit : 0);
      break;
  }
  if (Decode(cmd, out, after, music) != event) {
    return std::unexpected("event exceeds original representation");
  }
  return {};
}

bool EndsRun(Op op) {
  return op == Op::kFinish || op == Op::kRepeatForever || op == Op::kReturn ||
         op == Op::kJump;
}

template <class Visitor>
bool ForRoots(Core::SequenceProgram& program, Visitor visit) {
  const auto root = [&](std::size_t& at) {
    return at == Core::kNoSequenceTarget || visit(at);
  };
  for (auto& channel : program.channels) {
    if (!root(channel)) return false;
  }
  for (auto& sound : program.sounds) {
    if (!sound) continue;
    for (auto& pair : sound->pairs) {
      if (!root(pair.first) || !root(pair.second)) return false;
    }
  }
  return true;
}

struct Instruction {
  Event event;
  std::size_t position;
  std::size_t bytes;
};

Result<Instruction> ReadEvent(Bytes bytes, std::size_t at, bool music) {
  unsigned code = Byte(bytes[at]);
  if (code == kExtended) {
    if (at + 1 == bytes.size()) {
      return std::unexpected("truncated extended command");
    }
    code = (code << kShift) | Byte(bytes[at + 1]);
  }
  const auto cmd = CommandOf(static_cast<std::uint16_t>(code));
  if (!cmd) {
    return std::unexpected(
        std::format("unsupported command {:#x}; source retained", code));
  }
  const auto size = SizeOf(*cmd);
  if (bytes.size() - at < size) return std::unexpected("truncated operands");
  const auto args = bytes.subspan(at, size).last(OperandCount(cmd->form));
  auto event = Decode(*cmd, args, at + size, music);
  if (!event) return std::unexpected(event.error());
  return Instruction{*event, at, size};
}

// Retain only the bits the player ignores, and the alternative finish code.
void ClearInstruction(std::span<std::byte> bytes, const Event& event,
                      bool music) {
  if (event.op == Op::kFinish && Byte(bytes.front()) == kStop) return;
  const auto original = bytes.back();
  const auto depth = bytes.size() > 1 ? bytes[1] : std::byte{};
  std::ranges::fill(bytes, std::byte{});
  if (event.op == Op::kOffsetNoiseClock) {
    bytes.back() = original & static_cast<std::byte>(~kClockMask);
  }
  if (event.op == Op::kSlideTremolo || event.op == Op::kTremoloDepth) {
    bytes.back() = original & static_cast<std::byte>(kHighBit);
  }
  if (!music && event.op == Op::kTremolo && event.secondary) {
    bytes[1] = depth & static_cast<std::byte>(kHighBit);
  }
}

Result<void> ReadGraph(Bytes bytes, Core::SequenceProgram& program,
                       SequenceImport& original) {
  std::vector<std::size_t> work;
  ForRoots(program, [&](std::size_t at) {
    work.push_back(at);
    return true;
  });
  std::vector<bool> seen(bytes.size());
  std::vector<Instruction> code;
  while (!work.empty()) {
    auto at = work.back();
    work.pop_back();
    for (;;) {
      if (at >= bytes.size()) {
        return std::unexpected(
            std::format("program outside source at {:#x}", at));
      }
      if (seen[at]) break;
      auto item = ReadEvent(bytes, at, program.music.has_value());
      if (!item) {
        return std::unexpected(std::format("at {:#x}: {}", at, item.error()));
      }
      seen[at] = true;
      code.push_back(*item);
      if (item->event.target != Core::kNoSequenceTarget) {
        work.push_back(item->event.target);
      }
      if (EndsRun(item->event.op)) break;
      at += item->bytes;
    }
  }
  std::ranges::sort(code, {}, &Instruction::position);
  std::vector<std::size_t> indices(bytes.size(), Core::kNoSequenceTarget);
  std::size_t end = 0;
  for (const auto& item : code) {
    if (item.position < end) {
      return std::unexpected(
          std::format("overlapping instruction at {:#x}", item.position));
    }
    if (item.position != end || original.ranges.empty()) {
      original.ranges.push_back({.offset = item.position});
    }
    auto& range = original.ranges.back();
    ++range.count;
    range.bytes += item.bytes;
    indices[item.position] = program.events.size();
    program.events.push_back(item.event);
    ClearInstruction(
        std::span(original.layout).subspan(item.position, item.bytes),
        item.event, program.music.has_value());
    end = item.position + item.bytes;
  }
  const auto resolve = [&](std::size_t& at) {
    if (at >= indices.size() || indices[at] == Core::kNoSequenceTarget) {
      return false;
    }
    at = indices[at];
    return true;
  };
  if (!ForRoots(program, resolve)) {
    return std::unexpected("invalid track start");
  }
  for (auto& event : program.events) {
    if (event.target != Core::kNoSequenceTarget && !resolve(event.target)) {
      return std::unexpected("invalid target");
    }
  }
  return {};
}

Result<std::vector<std::size_t>> Positions(const Core::SequenceProgram& program,
                                           const SequenceImport& original) {
  std::vector<std::size_t> offsets;
  std::size_t end = 0;
  for (const auto& range : original.ranges) {
    if (range.offset < end || range.offset > original.layout.size() ||
        !range.count || range.bytes > original.layout.size() - range.offset ||
        range.count > program.events.size() - offsets.size()) {
      return std::unexpected("invalid source range");
    }
    end = range.offset;
    for (std::size_t i = 0; i < range.count; ++i) {
      const auto cmd = CommandFor(program.events.at(offsets.size()));
      if (!cmd) return std::unexpected("event has no source spelling");
      offsets.push_back(end);
      end += SizeOf(*cmd);
    }
    if (end != range.offset + range.bytes) {
      return std::unexpected("original range size changed");
    }
  }
  if (offsets.size() != program.events.size()) {
    return std::unexpected("original event count changed");
  }
  return offsets;
}
}  // namespace

Result<ImportedSequence> ImportAudioSequence(Bytes bytes, SequenceSource source,
                                             std::string_view id) {
  auto directory = DecodeSequenceDirectory(bytes, source);
  if (!directory) {
    return std::unexpected(std::format("{}: {}", id, directory.error()));
  }
  ImportedSequence result{{std::string(id), std::move(*directory)},
                          {source, {bytes.begin(), bytes.end()}, {}}};
  if (auto graph = ReadGraph(bytes, result.sequence.program, result.original);
      !graph) {
    return std::unexpected(std::format("{}: {}", id, graph.error()));
  }
  return result;
}

Result<std::vector<std::byte>> RebuildAudioSequence(
    const AudioSequence& sequence, const SequenceImport& original) {
  const auto& program = sequence.program;
  auto offsets = Positions(program, original);
  if (!offsets) return std::unexpected(sequence.id + ": " + offsets.error());
  const auto resolve = [&](std::size_t& pos) {
    if (pos >= offsets->size()) return false;
    pos = offsets->at(pos);
    return true;
  };
  Core::SequenceProgram directory{.music = program.music,
                                  .channels = program.channels,
                                  .sounds = program.sounds,
                                  .events = {}};
  if (!ForRoots(directory, resolve)) {
    return std::unexpected(sequence.id + ": track outside program");
  }
  auto bytes = original.layout;
  if (auto written = WriteSequenceDirectory(bytes, original.source, directory);
      !written) {
    return std::unexpected(sequence.id + ": " + written.error());
  }
  for (std::size_t i = 0; i < program.events.size(); ++i) {
    auto event = program.events[i];
    if (event.target != Core::kNoSequenceTarget && !resolve(event.target)) {
      return std::unexpected(sequence.id + ": jump outside program");
    }
    const auto cmd = CommandFor(event);
    if (!cmd) return std::unexpected(sequence.id + ": no source command");
    const auto start = offsets->at(i);
    const auto count = SizeOf(*cmd);
    auto written =
        WriteEvent(event, *cmd, std::span(bytes).subspan(start, count),
                   start + count, program.music.has_value());
    if (!written) {
      return std::unexpected(
          std::format("{} event {}: {}", sequence.id, i, written.error()));
    }
  }
  return bytes;
}
std::string FormatSequenceImport(const SequenceImport& original,
                                 std::string_view id) {
  auto ranges = Json::array();
  for (const auto& range : original.ranges) {
    ranges.push_back({{"offset", range.offset},
                      {"events", range.count},
                      {"bytes", range.bytes}});
  }
  const auto kind =
      std::ranges::find(kKinds, original.source, &SourceName::kind);
  return FormatJsonText(
             {{"schema", kImportSchema},
              {"schema_version", 1},
              {"id", id},
              {"kind", kind == kKinds.end() ? std::string_view{} : kind->name},
              {"layout", source_bytes::Hex(original.layout)},
              {"ranges", std::move(ranges)}}) +
         "\n";
}

Result<SequenceImport> ParseSequenceImport(std::span<const std::byte> bytes,
                                           std::string_view id) {
  auto json = ParseJsonText(bytes, id);
  if (!json) return std::unexpected(json.error());
  JsonMembers fields(*json, std::string(id));
  if (auto checked = CheckJsonSchema(fields, id, kImportSchema, 1); !checked) {
    return std::unexpected(checked.error());
  }
  if (auto only = fields.Only(
          {"schema", "schema_version", "id", "kind", "layout", "ranges"});
      !only) {
    return std::unexpected(only.error());
  }
  auto name = fields.String("kind");
  if (!name) return std::unexpected(name.error());
  const auto kind = std::ranges::find(kKinds, *name, &SourceName::name);
  auto layout = fields.String("layout");
  auto ranges = fields.Find("ranges");
  if (fields.String("id") != id || kind == kKinds.end() || !layout || !ranges ||
      !ranges->is_array()) {
    return std::unexpected(std::string(id) + ": invalid sequence provenance");
  }
  auto decoded = source_bytes::Unhex(*layout);
  if (!decoded) {
    return std::unexpected(fields.Where("layout") + ": invalid hex");
  }
  SequenceImport result{kind->kind, std::move(*decoded), {}};
  for (const auto& entry : *ranges) {
    JsonMembers range(entry, fields.Where("ranges"));
    auto offset = range.Unsigned("offset", result.layout.size());
    auto count = range.Unsigned("events", result.layout.size());
    auto length = range.Unsigned("bytes", result.layout.size());
    if (!range.Only({"offset", "events", "bytes"}) || !offset || !count ||
        !length || *length > result.layout.size() - *offset) {
      return std::unexpected(fields.Where("ranges") + ": invalid extent");
    }
    result.ranges.push_back({*offset, *count, *length});
  }
  return result;
}

}  // namespace VS::Content
