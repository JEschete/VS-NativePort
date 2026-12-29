#include "Content/EventScript.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DialogText.hpp"
#include "Content/GameTextCodec.hpp"

namespace VS::Content {
namespace {

// The original layout (ASSET_PIPELINE.md 6.10): a header of eight halfwords
// (the bytes used, then the offsets of the dialog strings, the frame style
// table and the vibration table; the rest zero), the code, the dialog string
// table, the frame style table and the vibration table, each 4-aligned.
constexpr std::size_t kHeaderBytes = 16;
constexpr std::size_t kTotalField = 0;
constexpr std::size_t kDialogField = 2;
constexpr std::size_t kFrameTableField = 4;
constexpr std::size_t kVibrationTableField = 6;
constexpr std::size_t kHalfBytes = 2;
constexpr std::size_t kTableEntries = 8;
constexpr std::size_t kTableBytes = kTableEntries * kHalfBytes;
constexpr std::size_t kAlignment = 4;
constexpr std::size_t kMaximumOriginalBytes{
    std::numeric_limits<std::uint16_t>::max(),
};
// Frame style 9 is the frame style table's entry 1.
constexpr std::size_t kFrameStyleEntryBias = 8;
constexpr std::size_t kFrameRecordBytes = 4;
constexpr std::size_t kFrameBaseFacesField = 3;
constexpr std::size_t kVertexBytes = 2;
// A vibration pattern: a header the player skips, the large motor's start,
// then the small motor's steps from byte 1.
constexpr std::size_t kVibrationHeaderBytes = 8;
constexpr std::array<std::uint8_t, kVibrationHeaderBytes> kVibrationHeader{
    1, 0, 0, 0, 8, 0, 0, 0,
};
constexpr std::size_t kVibrationStepBytes = 2;
constexpr std::size_t kSmallMotorStart = 1;
constexpr std::uint8_t kEndOpcode = 0xFF;
constexpr std::uint8_t kFinishOpcode = 0xFE;
constexpr std::uint32_t kByteBits = 8;
constexpr std::uint32_t kWordBits = 32;
constexpr std::uint8_t kAllBits = 0xFF;

std::uint8_t At(std::span<const std::byte> bytes, std::size_t offset) {
  return std::to_integer<std::uint8_t>(bytes[offset]);
}

std::uint32_t Little(std::span<const std::byte> bytes, std::size_t offset,
                     std::size_t width) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < width; ++index) {
    value |= std::uint32_t{At(bytes, offset + index)} << (index * kByteBits);
  }
  return value;
}

void PutLittle(std::span<std::byte> bytes, std::size_t offset,
               std::size_t width, std::uint32_t value) {
  for (std::size_t index = 0; index < width; ++index) {
    bytes[offset + index] = static_cast<std::byte>(
        (value >> (index * kByteBits)) & std::uint32_t{kAllBits});
  }
}

std::size_t Half(std::span<const std::byte> bytes, std::size_t offset) {
  return Little(bytes, offset, kHalfBytes);
}

void PutHalf(std::vector<std::byte>& bytes, std::size_t offset,
             std::size_t value) {
  PutLittle(bytes, offset, kHalfBytes, static_cast<std::uint32_t>(value));
}

std::uint32_t Mask(std::uint32_t bits) {
  return bits >= kWordBits ? ~0U : (1U << bits) - 1U;
}

template <std::size_t kTo>
void Align(std::vector<std::byte>& bytes) {
  static_assert(kTo > 0);
  bytes.resize((bytes.size() + kTo - 1) / kTo * kTo);
}

void Append(std::vector<std::byte>& bytes, std::uint8_t value) {
  bytes.push_back(static_cast<std::byte>(value));
}

bool AllZero(std::span<const std::byte> bytes) {
  return std::ranges::all_of(
      bytes, [](std::byte value) { return value == std::byte{0}; });
}

bool EndsEvent(std::uint8_t opcode) {
  return opcode == kEndOpcode || opcode == kFinishOpcode;
}

bool IsBranch(EventArgumentKind kind) {
  return kind == EventArgumentKind::kBranch ||
         kind == EventArgumentKind::kBranchBack;
}

struct ValueRange {
  std::int64_t min = 0;
  std::int64_t max = 0;
};

ValueRange FieldRange(const EventArgumentSpec& argument) {
  return {.min = argument.Minimum(), .max = argument.Maximum()};
}

void WriteArgument(const EventArgumentSpec& argument, std::int64_t value,
                   std::span<std::byte> bytes) {
  const auto bits = static_cast<std::uint32_t>(value);
  for (const EventArgumentBits& segment : argument.Segments()) {
    const std::uint32_t part =
        (bits >> segment.value_shift) & Mask(segment.bits);
    std::uint32_t field = Little(bytes, segment.offset, segment.width);
    field &= ~(Mask(segment.bits) << segment.shift);
    field |= part << segment.shift;
    PutLittle(bytes, segment.offset, segment.width, field);
  }
}

std::string InstructionWhere(std::string_view where, std::size_t index,
                             std::uint8_t opcode) {
  const EventOpcodeSpec* spec = FindEventOpcode(opcode);
  return spec == nullptr
             ? std::format("{}: instruction {} (opcode {:#04x})", where, index,
                           opcode)
             : std::format("{}: instruction {} ({})", where, index, spec->name);
}

// The byte offsets of the instructions of `code`, up to the end of the event
// the rest of which is zero padding.
std::expected<std::vector<std::size_t>, std::string> InstructionStarts(
    std::span<const std::byte> code, std::string_view where) {
  std::vector<std::size_t> starts;
  std::size_t at = 0;
  while (at < code.size()) {
    const std::uint8_t opcode = At(code, at);
    const EventOpcodeSpec* spec = FindEventOpcode(opcode);
    if (spec == nullptr || spec->length == 0) {
      return std::unexpected(std::format(
          "{}: byte {}: {:#04x} is not an operation", where, at, opcode));
    }
    if (code.size() - at < spec->length) {
      return std::unexpected(
          std::format("{}: byte {}: {} needs {} bytes; {} remain", where, at,
                      spec->name, spec->length, code.size() - at));
    }
    starts.push_back(at);
    at += spec->length;
    if (EndsEvent(opcode) && AllZero(code.subspan(at))) break;
  }
  return starts;
}

std::expected<std::int32_t, std::string> BranchTarget(
    std::span<const std::size_t> starts, std::size_t index,
    EventArgumentKind kind, std::int32_t distance, std::string_view where) {
  const auto from = static_cast<std::int64_t>(starts[index]);
  const std::int64_t to =
      kind == EventArgumentKind::kBranch ? from + distance : from - distance;
  const auto found = std::ranges::lower_bound(starts, to, {}, [](auto start) {
    return static_cast<std::int64_t>(start);
  });
  if (to < 0 || found == starts.end() ||
      static_cast<std::int64_t>(*found) != to) {
    return std::unexpected(std::format(
        "{} leads to byte {}, which starts no instruction", where, to));
  }
  return static_cast<std::int32_t>(found - starts.begin());
}

}  // namespace

std::uint32_t EventArgumentSpec::Bits() const {
  std::uint32_t top = 0;
  for (const EventArgumentBits& segment : Segments()) {
    top = std::max<std::uint32_t>(top, segment.value_shift + segment.bits);
  }
  return top;
}

std::int64_t EventArgumentSpec::Minimum() const {
  const std::uint32_t bits = Bits();
  return is_signed && bits > 0 ? -(std::int64_t{1} << (bits - 1)) : 0;
}

std::int64_t EventArgumentSpec::Maximum() const {
  const std::uint32_t bits = Bits();
  if (bits == 0) return 0;
  return is_signed ? (std::int64_t{1} << (bits - 1)) - 1
                   : (std::int64_t{1} << bits) - 1;
}

std::int32_t ReadEventArgument(const EventArgumentSpec& argument,
                               std::span<const std::byte> bytes) {
  std::uint32_t value = 0;
  for (const EventArgumentBits& segment : argument.Segments()) {
    if (std::size_t{segment.offset} + segment.width > bytes.size()) continue;
    value |= ((Little(bytes, segment.offset, segment.width) >> segment.shift) &
              Mask(segment.bits))
             << segment.value_shift;
  }
  const std::uint32_t bits = argument.Bits();
  if (argument.is_signed && bits > 0 && bits < kWordBits &&
      ((value >> (bits - 1)) & 1U) != 0) {
    value |= ~Mask(bits);
  }
  return std::bit_cast<std::int32_t>(value);
}

std::expected<DecodedEventCode, std::string> DecodeEventCode(
    std::span<const std::byte> code, std::string_view where) {
  auto starts = InstructionStarts(code, where);
  if (!starts) return std::unexpected(starts.error());
  DecodedEventCode decoded;
  decoded.consumed =
      starts->empty()
          ? 0
          : starts->back() + FindEventOpcode(At(code, starts->back()))->length;
  decoded.instructions.resize(starts->size());
  std::vector<bool> targeted(starts->size());
  for (std::size_t index = 0; index < starts->size(); ++index) {
    EventInstruction& instruction = decoded.instructions[index];
    instruction.opcode = At(code, (*starts)[index]);
    const EventOpcodeSpec& spec = *FindEventOpcode(instruction.opcode);
    const auto bytes = code.subspan((*starts)[index], spec.length);
    for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
      const EventArgumentSpec& argument = spec.arguments[slot];
      std::int32_t value = ReadEventArgument(argument, bytes);
      if (IsBranch(argument.kind)) {
        auto target = BranchTarget(
            *starts, index, argument.kind, value,
            std::format("{} {}", InstructionWhere(where, index, spec.code),
                        argument.name));
        if (!target) return std::unexpected(target.error());
        value = *target;
        targeted[static_cast<std::size_t>(value)] = true;
      } else if (argument.kind == EventArgumentKind::kBoolean) {
        value = value != 0 ? 1 : 0;
      }
      instruction.arguments.at(slot) = value;
    }
  }
  std::size_t label = 0;
  for (std::size_t index = 0; index < targeted.size(); ++index) {
    if (targeted[index]) {
      decoded.instructions[index].label = std::format("label-{}", label++);
    }
  }
  return decoded;
}

std::expected<std::vector<std::byte>, std::string> EncodeEventCode(
    std::span<const EventInstruction> instructions, std::string_view where) {
  std::vector<std::size_t> starts;
  std::size_t size = 0;
  for (std::size_t index = 0; index < instructions.size(); ++index) {
    const EventOpcodeSpec* spec = FindEventOpcode(instructions[index].opcode);
    if (spec == nullptr || spec->length == 0) {
      return std::unexpected(std::format(
          "{} is not an operation",
          InstructionWhere(where, index, instructions[index].opcode)));
    }
    starts.push_back(size);
    size += spec->length;
  }
  std::vector<std::byte> code(size);
  for (std::size_t index = 0; index < instructions.size(); ++index) {
    const EventInstruction& instruction = instructions[index];
    const EventOpcodeSpec& spec = *FindEventOpcode(instruction.opcode);
    const auto bytes = std::span(code).subspan(starts[index], spec.length);
    bytes[0] = static_cast<std::byte>(instruction.opcode);
    for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
      const EventArgumentSpec& argument = spec.arguments[slot];
      std::int64_t value = instruction.arguments.at(slot);
      if (IsBranch(argument.kind)) {
        if (value < 0 || std::cmp_greater_equal(value, starts.size())) {
          return std::unexpected(std::format(
              "{} {} leads to instruction {}, outside the program",
              InstructionWhere(where, index, spec.code), argument.name, value));
        }
        const auto from = static_cast<std::int64_t>(starts[index]);
        const auto to =
            static_cast<std::int64_t>(starts[static_cast<std::size_t>(value)]);
        value =
            argument.kind == EventArgumentKind::kBranch ? to - from : from - to;
      }
      const ValueRange range = FieldRange(argument);
      if (value < range.min || value > range.max) {
        return std::unexpected(std::format(
            "{} {} is {}; the original {}-bit field holds {} to {}",
            InstructionWhere(where, index, spec.code), argument.name, value,
            argument.Bits(), range.min, range.max));
      }
      WriteArgument(argument, value, bytes);
    }
  }
  return code;
}

namespace {

constexpr std::string_view kGlyphToken = "{glyph:";
constexpr std::string_view kCodeToken = "{code:";
constexpr std::uint8_t kTextTerminator = 0xE7;
constexpr std::uint8_t kFirstTextControl = 0xE5;
constexpr std::uint8_t kFirstParameterizedControl = 0xEC;

// The bytes one text element spans: a glyph or control, and the parameter of
// a control from 0xEC (TextBoxText.cpp, EncodedText.cpp).
std::size_t TextElementBytes(std::span<const std::byte> bytes, std::size_t at) {
  return std::to_integer<std::uint8_t>(bytes[at]) >=
                     kFirstParameterizedControl &&
                 at + 1 < bytes.size()
             ? 2
             : 1;
}

// The bytes a {glyph:XX} or {code:XX[,YY]} token names; refused when the codec
// names them, so each sequence has one markup.
std::expected<std::vector<std::byte>, std::string> RawTextToken(
    std::string_view token, std::string_view id, std::size_t at) {
  const bool glyph = token.starts_with(kGlyphToken);
  const std::string_view body = token.substr(
      (glyph ? kGlyphToken : kCodeToken).size(),
      token.size() - (glyph ? kGlyphToken : kCodeToken).size() - 1);
  std::vector<std::byte> bytes;
  const std::size_t comma = body.find(',');
  const auto first = DialogHexByte(body.substr(0, comma));
  const auto parameter = comma == std::string_view::npos
                             ? std::optional<std::uint8_t>{}
                             : DialogHexByte(body.substr(comma + 1));
  const auto refuse = [&](std::string_view reason) {
    return std::unexpected(
        std::format("{}: text byte {}: {} {}", id, at, token, reason));
  };
  if (!first || (comma != std::string_view::npos && !parameter)) {
    return refuse("needs two-digit hexadecimal bytes");
  }
  if (glyph) {
    if (comma != std::string_view::npos || *first >= kFirstTextControl ||
        GameGlyphIdentity(*first)) {
      return refuse("must name a glyph with no English identity");
    }
    return std::vector{static_cast<std::byte>(*first)};
  }
  const bool parameterized = *first >= kFirstParameterizedControl;
  if (*first < kFirstTextControl || parameterized != parameter.has_value()) {
    return refuse(
        "must name a control, with a parameter exactly when it is 0xEC or "
        "above");
  }
  bytes.push_back(static_cast<std::byte>(*first));
  if (parameter) bytes.push_back(static_cast<std::byte>(*parameter));
  bytes.push_back(static_cast<std::byte>(kTextTerminator));
  if (DecodeGameText(bytes, id)) {
    return refuse("has markup of its own");
  }
  bytes.pop_back();
  return bytes;
}

std::expected<void, std::string> AppendCodecText(std::vector<std::byte>& bytes,
                                                 std::string_view markup,
                                                 std::string_view id) {
  if (markup.empty()) return {};
  auto encoded = EncodeGameText(markup, id);
  if (!encoded) return std::unexpected(encoded.error());
  bytes.insert(bytes.end(), encoded->begin(), encoded->end() - 1);
  return {};
}

}  // namespace

std::expected<std::vector<std::byte>, std::string> EncodeEventText(
    std::string_view markup, std::string_view id) {
  std::vector<std::byte> bytes;
  std::size_t run = 0;
  for (std::size_t at = 0; at < markup.size();) {
    if (markup.substr(at).starts_with("{{") ||
        markup.substr(at).starts_with("}}")) {
      at += 2;
      continue;
    }
    if (!markup.substr(at).starts_with(kGlyphToken) &&
        !markup.substr(at).starts_with(kCodeToken)) {
      ++at;
      continue;
    }
    const std::size_t close = markup.find('}', at);
    if (close == std::string_view::npos) {
      return std::unexpected(
          std::format("{}: text byte {}: unterminated markup", id, at));
    }
    if (auto codec = AppendCodecText(bytes, markup.substr(run, at - run), id);
        !codec) {
      return std::unexpected(codec.error());
    }
    auto raw = RawTextToken(markup.substr(at, close + 1 - at), id, at);
    if (!raw) return std::unexpected(raw.error());
    bytes.insert(bytes.end(), raw->begin(), raw->end());
    at = run = close + 1;
  }
  if (auto codec = AppendCodecText(bytes, markup.substr(run), id); !codec) {
    return std::unexpected(codec.error());
  }
  bytes.push_back(static_cast<std::byte>(kTextTerminator));
  return bytes;
}

std::expected<std::string, std::string> DecodeEventText(
    std::span<const std::byte> bytes, std::string_view id) {
  std::string markup;
  for (std::size_t at = 0; at < bytes.size();) {
    const auto code = std::to_integer<std::uint8_t>(bytes[at]);
    if (code == kTextTerminator) return markup;
    const std::size_t size = TextElementBytes(bytes, at);
    std::vector<std::byte> element(
        bytes.begin() + static_cast<std::ptrdiff_t>(at),
        bytes.begin() + static_cast<std::ptrdiff_t>(at + size));
    element.push_back(static_cast<std::byte>(kTextTerminator));
    if (auto decoded = DecodeGameText(element, id); decoded) {
      markup += decoded->markup;
    } else if (code < kFirstTextControl) {
      markup += std::format("{{glyph:{:02X}}}", code);
    } else if (size == 2) {
      markup += std::format("{{code:{:02X},{:02X}}}", code,
                            std::to_integer<std::uint8_t>(bytes[at + 1]));
    } else if (code >= kFirstParameterizedControl) {
      return std::unexpected(
          std::format("{}: text byte {}: control has no parameter", id, at));
    } else {
      markup += std::format("{{code:{:02X}}}", code);
    }
    at += size;
  }
  return std::unexpected(
      std::format("{}: text byte {}: missing E7 terminator", id, bytes.size()));
}

namespace {

std::expected<std::vector<EventLine>, std::string> DecodeText(
    std::span<const std::byte> table, std::string_view where) {
  if (table.size() < kHalfBytes) {
    return std::unexpected(std::format("{}: the dialog table is empty", where));
  }
  const std::size_t entries = Half(table, 0);
  if (entries == 0 || entries > table.size() / kHalfBytes) {
    return std::unexpected(
        std::format("{}: the dialog table lists {} strings in {} bytes", where,
                    entries, table.size()));
  }
  std::vector<std::size_t> offsets;
  for (std::size_t index = 0; index < entries; ++index) {
    const std::size_t offset = Half(table, index * kHalfBytes) * kHalfBytes;
    if (offset < entries * kHalfBytes || offset >= table.size()) {
      return std::unexpected(std::format(
          "{}: dialog string {} starts outside its table", where, index));
    }
    offsets.push_back(offset);
  }
  std::vector<EventLine> lines;
  for (std::size_t index = 0; index < entries; ++index) {
    std::size_t end = table.size();
    for (const std::size_t other : offsets) {
      if (other > offsets[index] && other < end) end = other;
    }
    EventLine line{.id = std::format("line-{}", index), .markup = {}};
    auto decoded = DecodeEventText(
        table.subspan(offsets[index], end - offsets[index]), line.id);
    if (!decoded) {
      return std::unexpected(std::format("{}: {}", where, decoded.error()));
    }
    line.markup = std::move(*decoded);
    lines.push_back(std::move(line));
  }
  return lines;
}

std::expected<void, std::string> AppendText(std::vector<std::byte>& bytes,
                                            std::span<const EventLine> text,
                                            const EventScriptImport* provenance,
                                            std::string_view where) {
  const std::size_t table = bytes.size();
  bytes.resize(table + (text.size() * kHalfBytes));
  for (std::size_t index = 0; index < text.size(); ++index) {
    const std::size_t offset = (bytes.size() - table) / kHalfBytes;
    if (offset > kMaximumOriginalBytes) {
      return std::unexpected(
          std::format("{}: dialog line {} lies past the original table's reach",
                      where, text[index].id));
    }
    PutHalf(bytes, table + (index * kHalfBytes), offset);
    const auto& line = text[index];
    const auto original =
        provenance && line.Shared()
            ? OriginalDialogLine(line.markup, line.id, *provenance)
            : std::expected<std::string, std::string>(line.markup);
    if (!original) return std::unexpected(original.error());
    auto encoded = EncodeEventText(*original, line.id);
    if (!encoded) {
      return std::unexpected(std::format("{}: {}", where, encoded.error()));
    }
    bytes.insert(bytes.end(), encoded->begin(), encoded->end());
    Align<kHalfBytes>(bytes);
  }
  Align<kAlignment>(bytes);
  return {};
}

std::expected<EventFrameShape, std::string> DecodeFrame(
    std::span<const std::byte> bytes, std::string_view where) {
  if (bytes.size() < kFrameRecordBytes) {
    return std::unexpected(std::format("{} is truncated", where));
  }
  const std::size_t vertex_count = At(bytes, 0);
  const std::size_t part_count = At(bytes, 1);
  EventFrameShape shape;
  shape.base_vertices = At(bytes, 2);
  const std::size_t base_faces = At(bytes, kFrameBaseFacesField);
  const std::size_t vertex_offset = (part_count + 1) * kFrameRecordBytes;
  const std::size_t face_offset = vertex_offset + (vertex_count * kVertexBytes);
  if (bytes.size() < face_offset) {
    return std::unexpected(std::format("{} is truncated", where));
  }
  std::size_t faces = base_faces;
  std::vector<std::size_t> part_faces;
  for (std::size_t index = 0; index < part_count; ++index) {
    const auto record =
        bytes.subspan((index + 1) * kFrameRecordBytes, kFrameRecordBytes);
    shape.parts.push_back({.start_edge = At(record, 0),
                           .resume_edge = At(record, 1),
                           .vertex_count = At(record, 2),
                           .faces = {}});
    part_faces.push_back(At(record, kFrameBaseFacesField));
    faces += part_faces.back();
  }
  if (faces > (bytes.size() - face_offset) / kFrameRecordBytes) {
    return std::unexpected(std::format("{} is truncated", where));
  }
  for (std::size_t index = 0; index < vertex_count; ++index) {
    shape.vertices.push_back(
        {At(bytes, vertex_offset + (index * kVertexBytes)),
         At(bytes, vertex_offset + (index * kVertexBytes) + 1)});
  }
  std::size_t at = face_offset;
  const auto read_faces = [&](std::vector<EventFrameFace>& into,
                              std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
      into.push_back({At(bytes, at), At(bytes, at + 1), At(bytes, at + 2),
                      At(bytes, at + kFrameBaseFacesField)});
      at += kFrameRecordBytes;
    }
  };
  read_faces(shape.faces, base_faces);
  for (std::size_t index = 0; index < part_count; ++index) {
    read_faces(shape.parts[index].faces, part_faces[index]);
  }
  return shape;
}

void AppendFrame(std::vector<std::byte>& bytes, const EventFrameShape& shape) {
  Append(bytes, static_cast<std::uint8_t>(shape.vertices.size()));
  Append(bytes, static_cast<std::uint8_t>(shape.parts.size()));
  Append(bytes, shape.base_vertices);
  Append(bytes, static_cast<std::uint8_t>(shape.faces.size()));
  for (const EventFramePart& part : shape.parts) {
    Append(bytes, part.start_edge);
    Append(bytes, part.resume_edge);
    Append(bytes, part.vertex_count);
    Append(bytes, static_cast<std::uint8_t>(part.faces.size()));
  }
  for (const auto& vertex : shape.vertices) {
    Append(bytes, vertex[0]);
    Append(bytes, vertex[1]);
  }
  const auto append_faces = [&](const std::vector<EventFrameFace>& faces) {
    for (const EventFrameFace& face : faces) {
      for (const std::uint8_t corner : face) Append(bytes, corner);
    }
  };
  append_faces(shape.faces);
  for (const EventFramePart& part : shape.parts) append_faces(part.faces);
}

std::expected<EventVibrationEnvelope, std::string> DecodeEnvelope(
    std::span<const std::byte> pattern, std::size_t cursor,
    std::string_view where) {
  EventVibrationEnvelope envelope;
  while (true) {
    if (cursor + kVibrationStepBytes > pattern.size()) {
      return std::unexpected(std::format("{} runs past the script", where));
    }
    const std::uint8_t frames = At(pattern, cursor);
    const std::uint8_t level = At(pattern, cursor + 1);
    if (frames == 0) {
      envelope.end_level = level;
      return envelope;
    }
    envelope.steps.push_back({.frames = frames, .level = level});
    cursor += kVibrationStepBytes;
  }
}

void AppendEnvelope(std::vector<std::byte>& bytes,
                    const EventVibrationEnvelope& envelope) {
  for (const EventVibrationStep& step : envelope.steps) {
    Append(bytes, step.frames);
    Append(bytes, step.level);
  }
  Append(bytes, 0);
  Append(bytes, envelope.end_level);
}

std::expected<EventVibration, std::string> DecodeVibration(
    std::span<const std::byte> bytes, std::string_view where) {
  if (bytes.size() <= kVibrationHeader.size()) {
    return std::unexpected(std::format("{} is truncated", where));
  }
  const auto pattern = bytes.subspan(kVibrationHeader.size());
  EventVibration vibration;
  auto small = DecodeEnvelope(pattern, kSmallMotorStart,
                              std::format("{} small motor", where));
  if (!small) return std::unexpected(small.error());
  vibration.small_motor = std::move(*small);
  auto large = DecodeEnvelope(pattern, At(pattern, 0),
                              std::format("{} large motor", where));
  if (!large) return std::unexpected(large.error());
  vibration.large_motor = std::move(*large);
  return vibration;
}

// The byte form names the large motor's stream by a one-byte offset, which
// limits the small motor's steps; the typed form has no such limit.
std::expected<void, std::string> AppendVibration(
    std::vector<std::byte>& bytes, const EventVibration& vibration,
    std::string_view where) {
  constexpr std::size_t kMaximumSmallSteps =
      ((kAllBits - kSmallMotorStart) / kVibrationStepBytes) - 1;
  if (vibration.small_motor.steps.size() > kMaximumSmallSteps) {
    return std::unexpected(std::format(
        "{} has more than {} small motor steps; the original byte form holds "
        "at most {}",
        where, kMaximumSmallSteps, kMaximumSmallSteps));
  }
  for (const std::uint8_t value : kVibrationHeader) Append(bytes, value);
  Append(bytes,
         static_cast<std::uint8_t>(
             kSmallMotorStart +
             ((vibration.small_motor.steps.size() + 1) * kVibrationStepBytes)));
  AppendEnvelope(bytes, vibration.small_motor);
  AppendEnvelope(bytes, vibration.large_motor);
  return {};
}

// The entry `entry` of the table at the start of `table` (an offset from the
// table, 0 for none), checked to lie within it after the table itself.
std::expected<std::optional<std::size_t>, std::string> TableEntry(
    std::span<const std::byte> table, std::size_t entry,
    std::string_view where) {
  const std::size_t offset = Half(table, entry * kHalfBytes);
  if (offset == 0) return std::nullopt;
  if (offset < kTableBytes || offset >= table.size()) {
    return std::unexpected(
        std::format("{} entry {} points outside its table", where, entry));
  }
  return offset;
}

std::expected<void, std::string> DecodeFrameStyles(
    std::span<const std::byte> table, EventScript& script,
    std::string_view where) {
  for (std::size_t style = 0; style < kEventFrameStyles; ++style) {
    const std::size_t entry =
        kEventFrameStyleFirst + style - kFrameStyleEntryBias;
    auto offset =
        TableEntry(table, entry, std::format("{}: frame style", where));
    if (!offset) return std::unexpected(offset.error());
    if (!*offset) continue;
    auto shape = DecodeFrame(table.subspan(**offset),
                             std::format("{}: frame style {}", where,
                                         kEventFrameStyleFirst + style));
    if (!shape) return std::unexpected(shape.error());
    script.frame_styles.at(style) = std::move(*shape);
  }
  return {};
}

std::expected<void, std::string> DecodeVibrations(
    std::span<const std::byte> table, EventScript& script,
    std::string_view where) {
  for (std::size_t slot = 0; slot < kEventVibrationPatterns; ++slot) {
    auto offset = TableEntry(table, slot, std::format("{}: vibration", where));
    if (!offset) return std::unexpected(offset.error());
    if (!*offset) continue;
    auto vibration = DecodeVibration(
        table.subspan(**offset), std::format("{}: vibration {}", where, slot));
    if (!vibration) return std::unexpected(vibration.error());
    script.vibrations.at(slot) = std::move(*vibration);
  }
  return {};
}

// The bits of the code the event VM reads: opcodes and argument fields.
std::vector<std::uint8_t> ReadBits(std::span<const EventInstruction> code) {
  std::vector<std::uint8_t> bits;
  for (const EventInstruction& instruction : code) {
    const EventOpcodeSpec& spec = *FindEventOpcode(instruction.opcode);
    const std::size_t start = bits.size();
    bits.resize(start + spec.length);
    bits[start] = kAllBits;
    for (const EventArgumentSpec& argument : spec.arguments) {
      for (const EventArgumentBits& segment : argument.Segments()) {
        for (std::uint32_t bit = segment.shift;
             bit < std::uint32_t{segment.shift} + segment.bits; ++bit) {
          bits[start + segment.offset + (bit / kByteBits)] |=
              static_cast<std::uint8_t>(1U << (bit % kByteBits));
        }
      }
    }
  }
  return bits;
}

}  // namespace

std::expected<DecodedEventScript, std::string> DecodeEventScriptBytes(
    std::span<const std::byte> bytes, std::string_view where) {
  if (bytes.size() < kHeaderBytes) {
    return std::unexpected(std::format("{}: no script header", where));
  }
  const std::size_t total = Half(bytes, kTotalField);
  const std::size_t dialog = Half(bytes, kDialogField);
  const std::size_t frames = Half(bytes, kFrameTableField);
  const std::size_t vibrations = Half(bytes, kVibrationTableField);
  if (dialog < kHeaderBytes || frames < dialog ||
      vibrations < frames + kTableBytes || total < vibrations + kTableBytes ||
      total > bytes.size()) {
    return std::unexpected(std::format(
        "{}: the header's offsets ({}, {}, {}, {}) are out of order", where,
        total, dialog, frames, vibrations));
  }
  DecodedEventScript decoded;
  EventScript& script = decoded.script;
  auto code = DecodeEventCode(
      bytes.subspan(kHeaderBytes, dialog - kHeaderBytes), where);
  if (!code) return std::unexpected(code.error());
  script.instructions = std::move(code->instructions);
  if (dialog != frames) {
    auto text = DecodeText(bytes.subspan(dialog, frames - dialog), where);
    if (!text) return std::unexpected(text.error());
    script.text = std::move(*text);
  }
  if (auto styles = DecodeFrameStyles(
          bytes.subspan(frames, vibrations - frames), script, where);
      !styles) {
    return std::unexpected(styles.error());
  }
  if (auto patterns = DecodeVibrations(
          bytes.subspan(vibrations, total - vibrations), script, where);
      !patterns) {
    return std::unexpected(patterns.error());
  }
  auto canonical = EncodeEventScriptBytes(script, nullptr, where);
  if (!canonical) return std::unexpected(canonical.error());
  auto import = DiffEventBytes(*canonical, bytes, where);
  if (!import) return std::unexpected(import.error());
  const std::vector<std::uint8_t> read = ReadBits(script.instructions);
  for (const EventBytePatch& patch : import->patches) {
    const std::size_t at = patch.offset;
    if (at >= kHeaderBytes && at - kHeaderBytes < read.size() &&
        (read[at - kHeaderBytes] & patch.bits) != 0) {
      return std::unexpected(std::format(
          "{}: byte {} differs from its typed form in bits the VM reads", where,
          at));
    }
  }
  decoded.import = std::move(*import);
  return decoded;
}

std::expected<std::vector<std::byte>, std::string> EncodeEventScriptBytes(
    const EventScript& script, const EventScriptImport* import,
    std::string_view where) {
  if (auto valid = ValidateEventScript(script, where); !valid) {
    return std::unexpected(valid.error());
  }
  std::vector<std::byte> bytes(kHeaderBytes);
  auto code = EncodeEventCode(script.instructions, where);
  if (!code) return std::unexpected(code.error());
  bytes.insert(bytes.end(), code->begin(), code->end());
  Align<kAlignment>(bytes);
  const std::size_t dialog = bytes.size();
  if (!script.text.empty()) {
    if (auto text = AppendText(bytes, script.text, import, where); !text) {
      return std::unexpected(text.error());
    }
  }
  const std::size_t frames = bytes.size();
  bytes.resize(frames + kTableBytes);
  for (std::size_t style = 0; style < kEventFrameStyles; ++style) {
    if (!script.frame_styles.at(style)) continue;
    PutHalf(bytes,
            frames + ((kEventFrameStyleFirst + style - kFrameStyleEntryBias) *
                      kHalfBytes),
            bytes.size() - frames);
    AppendFrame(bytes, *script.frame_styles.at(style));
    Align<kAlignment>(bytes);
  }
  const std::size_t vibrations = bytes.size();
  bytes.resize(vibrations + kTableBytes);
  for (std::size_t slot = 0; slot < kEventVibrationPatterns; ++slot) {
    if (!script.vibrations.at(slot)) continue;
    PutHalf(bytes, vibrations + (slot * kHalfBytes), bytes.size() - vibrations);
    if (auto appended =
            AppendVibration(bytes, *script.vibrations.at(slot),
                            std::format("{}: vibration {}", where, slot));
        !appended) {
      return std::unexpected(appended.error());
    }
    Align<kAlignment>(bytes);
  }
  if (bytes.size() > kMaximumOriginalBytes) {
    return std::unexpected(
        std::format("{}: {} bytes; the original byte form holds at most {}",
                    where, bytes.size(), kMaximumOriginalBytes));
  }
  PutHalf(bytes, kTotalField, bytes.size());
  PutHalf(bytes, kDialogField, dialog);
  PutHalf(bytes, kFrameTableField, frames);
  PutHalf(bytes, kVibrationTableField, vibrations);
  if (import == nullptr) return bytes;
  return ApplyEventImport(std::move(bytes), *import, where);
}

std::expected<EventScriptImport, std::string> DiffEventBytes(
    std::span<const std::byte> canonical, std::span<const std::byte> original,
    std::string_view where) {
  if (original.size() < canonical.size() ||
      original.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(
        std::format("{}: the original's {} bytes cannot hold its canonical {}",
                    where, original.size(), canonical.size()));
  }
  EventScriptImport import{.bytes = static_cast<std::uint32_t>(original.size()),
                           .patches = {}};
  for (std::size_t index = 0; index < original.size(); ++index) {
    const std::uint8_t made =
        index < canonical.size() ? At(canonical, index) : 0;
    const auto bits = static_cast<std::uint8_t>(made ^ At(original, index));
    if (bits != 0) {
      import.patches.push_back(
          {.offset = static_cast<std::uint32_t>(index), .bits = bits});
    }
  }
  return import;
}

std::expected<std::vector<std::byte>, std::string> ApplyEventImport(
    std::vector<std::byte> canonical, const EventScriptImport& import,
    std::string_view where) {
  if (canonical.size() > import.bytes) {
    return std::unexpected(
        std::format("{}: {} canonical bytes exceed the original's {}", where,
                    canonical.size(), import.bytes));
  }
  canonical.resize(import.bytes);
  std::optional<std::uint32_t> previous;
  for (const EventBytePatch& patch : import.patches) {
    if (patch.offset >= import.bytes || patch.bits == 0 ||
        (previous && patch.offset <= *previous)) {
      return std::unexpected(std::format(
          "{}: the patch at byte {} is out of order or outside the original",
          where, patch.offset));
    }
    previous = patch.offset;
    canonical[patch.offset] ^= static_cast<std::byte>(patch.bits);
  }
  return canonical;
}

namespace {

std::expected<void, std::string> ValidateArgument(
    const EventScript& script, const EventArgumentSpec& argument,
    std::int64_t value, std::string_view where,
    std::int64_t special_operation) {
  const auto fail = [&](std::string_view expected) {
    return std::unexpected(std::format("{} {} is {}; it must be {}", where,
                                       argument.name, value, expected));
  };
  switch (argument.kind) {
    case EventArgumentKind::kBranch:
    case EventArgumentKind::kBranchBack:
      if (value < 0 ||
          std::cmp_greater_equal(value, script.instructions.size())) {
        return fail("an instruction of the program");
      }
      return {};
    case EventArgumentKind::kText:
      if (value < 0 || std::cmp_greater_equal(value, script.text.size())) {
        return fail("a dialog line of the program");
      }
      return {};
    case EventArgumentKind::kEventFile:
      if (value < 0) return fail("an event number");
      return {};
    case EventArgumentKind::kVibration: {
      // ScriptEffectCommands.cpp: 0xFF stops; 0-7 play a pattern, none when
      // the program lacks it; 8-15 buffer pattern 0-7, which must exist.
      constexpr std::int64_t kStop = 0xFF;
      constexpr std::int64_t kBuffered = 8;
      constexpr std::int64_t kSelectors = 16;
      constexpr std::int64_t kPatternMask = 7;
      if (value == kStop || (value >= 0 && value < kBuffered)) return {};
      if (value < kBuffered || value >= kSelectors ||
          !script.vibrations.at(
              static_cast<std::size_t>(value & kPatternMask))) {
        return fail(
            "255 (stop), 0 to 7, or 8 to 15 buffering a pattern of "
            "the program");
      }
      return {};
    }
    case EventArgumentKind::kBoolean:
      if (value != 0 && value != 1) return fail("true or false");
      return {};
    case EventArgumentKind::kAction:
      if (special_operation == kUnlockActionOperation) {
        if (value < 0 || value > std::numeric_limits<std::int32_t>::max()) {
          return fail("a nonnegative native action runtime index");
        }
        return {};
      }
      [[fallthrough]];
    default: {
      const ValueRange range = FieldRange(argument);
      if (value < range.min || value > range.max) {
        return fail(std::format("from {} to {}", range.min, range.max));
      }
      return {};
    }
  }
}

std::expected<void, std::string> ValidateInstructions(const EventScript& script,
                                                      std::string_view where) {
  std::set<std::string_view> labels;
  for (std::size_t index = 0; index < script.instructions.size(); ++index) {
    const EventInstruction& instruction = script.instructions[index];
    const std::string at = InstructionWhere(where, index, instruction.opcode);
    const EventOpcodeSpec* spec = FindEventOpcode(instruction.opcode);
    if (spec == nullptr || spec->length == 0) {
      return std::unexpected(std::format("{} is not an operation", at));
    }
    if (!instruction.label.empty() &&
        !labels.insert(instruction.label).second) {
      return std::unexpected(
          std::format("{} repeats label {}", at, instruction.label));
    }
    for (std::size_t slot = 0; slot < kMaximumEventArguments; ++slot) {
      const std::int64_t value = instruction.arguments.at(slot);
      if (slot >= spec->arguments.size()) {
        if (value != 0) {
          return std::unexpected(
              std::format("{} has a value in unused argument {}", at, slot));
        }
        continue;
      }
      const std::int64_t special_operation =
          spec->name == "run_special_operation" ? instruction.arguments[0] : -1;
      if (auto valid = ValidateArgument(script, spec->arguments[slot], value,
                                        at, special_operation);
          !valid) {
        return valid;
      }
    }
  }
  if (script.instructions.empty() ||
      !EndsEvent(script.instructions.back().opcode)) {
    return std::unexpected(std::format(
        "{}: the last instruction must end the event (end or finish_event)",
        where));
  }
  return {};
}

std::expected<void, std::string> ValidateFrame(const EventFrameShape& shape,
                                               std::string_view where) {
  const auto fail = [&](std::string_view problem) {
    return std::unexpected(std::format("{} {}", where, problem));
  };
  if (shape.vertices.size() > kAllBits || shape.parts.size() > kAllBits ||
      shape.faces.size() > kAllBits) {
    return fail("has more than 255 vertices, parts or faces");
  }
  if (shape.base_vertices == 0 || shape.base_vertices > shape.vertices.size()) {
    return fail("needs 1 to all of its vertices as the outline");
  }
  std::size_t vertices = shape.base_vertices;
  for (const EventFramePart& part : shape.parts) {
    if (part.start_edge >= shape.base_vertices ||
        part.resume_edge >= shape.base_vertices ||
        part.resume_edge < part.start_edge) {
      return fail("has a part whose edges are not outline edges in order");
    }
    if (part.faces.size() > kAllBits) return fail("has a part of 256 faces");
    vertices += part.vertex_count;
  }
  if (vertices > shape.vertices.size()) {
    return fail("has parts that use more vertices than it lists");
  }
  const auto valid_faces = [](const std::vector<EventFrameFace>& faces,
                              std::size_t initialized) {
    return std::ranges::all_of(faces, [&](const EventFrameFace& face) {
      for (std::size_t corner = 0; corner < face.size(); ++corner) {
        if (corner + 1 == face.size() &&
            face.at(corner) == kEventFrameTriangle) {
          continue;
        }
        if (face.at(corner) >= initialized) return false;
      }
      return true;
    });
  };
  if (!valid_faces(shape.faces, shape.base_vertices) ||
      !std::ranges::all_of(shape.parts, [&](const EventFramePart& part) {
        return valid_faces(part.faces, shape.vertices.size());
      })) {
    return fail("has a face corner past the vertices it may use");
  }
  return {};
}

std::expected<void, std::string> ValidateVibration(
    const EventVibration& vibration, std::string_view where) {
  for (const auto* envelope :
       {&vibration.small_motor, &vibration.large_motor}) {
    if (std::ranges::any_of(
            envelope->steps,
            [](const EventVibrationStep& step) { return step.frames == 0; })) {
      return std::unexpected(
          std::format("{} has a step of 0 frames; steps last 1 to 255", where));
    }
  }
  return {};
}

}  // namespace

std::expected<void, std::string> ValidateEventScript(const EventScript& script,
                                                     std::string_view where) {
  if (auto valid = ValidateInstructions(script, where); !valid) {
    return valid;
  }
  std::set<std::string_view> ids;
  for (const EventLine& line : script.text) {
    if (line.id.empty() || !ids.insert(line.id).second) {
      return std::unexpected(std::format(
          "{}: dialog line '{}' needs a unique id", where, line.id));
    }
    if (auto valid = ParseDialogText(line.markup, line.id); !valid) {
      return std::unexpected(std::format("{}: {}", where, valid.error()));
    }
  }
  for (std::size_t style = 0; style < kEventFrameStyles; ++style) {
    if (!script.frame_styles.at(style)) continue;
    if (auto valid = ValidateFrame(*script.frame_styles.at(style),
                                   std::format("{}: frame style {}", where,
                                               kEventFrameStyleFirst + style));
        !valid) {
      return valid;
    }
  }
  for (std::size_t slot = 0; slot < kEventVibrationPatterns; ++slot) {
    if (!script.vibrations.at(slot)) continue;
    if (auto valid =
            ValidateVibration(*script.vibrations.at(slot),
                              std::format("{}: vibration {}", where, slot));
        !valid) {
      return valid;
    }
  }
  return {};
}

namespace {
// Dialog owners supply the scene names. Silent scenes use their actual
// trigger room, transition, camera work or artwork, not inferred story names.
constexpr auto kEvents = std::to_array<EventIdentity>({
    {0, "event.game-over"},
    {1, "event.manor-raiders"},
    {2, "event.manor-entry"},
    {3, "event.visual-effects-credit"},
    {4, "event.manor-standoff"},
    {5, "event.manor-revival"},
    {6, "event.dragon-summons"},
    {7, "event.executive-producers-credit"},
    {8, "event.manor-escape"},
    {9, "event.hall-of-sacrilege-camera"},
    {10, "event.gallows-timer"},
    {11, "event.heros-winehall-camera-roll"},
    {12, "event.heros-winehall-timer"},
    {13, "event.cellar-briefing"},
    {14, "event.demo-standoff"},
    {15, "event.demo-escape"},
    {16, "event.good-luck-caption"},
    {17, "event.hall-of-sacrilege-door"},
    {18, "event.cleansing-chantry-transition"},
    {19, "event.beasts-domain"},
    {20, "event.graylands-orders"},
    {21, "event.gallows-to-storm-of-arrows"},
    {23, "event.forest-winds"},
    {25, "event.scene-timer"},
    {26, "event.picnic-vision"},
    {27, "event.hardin-departure"},
    {28, "event.prisoner-summoning"},
    {29, "event.sanity-and-madness"},
    {31, "event.order-and-chaos"},
    {32, "event.city-offer"},
    {33, "event.flayed-confessional"},
    {36, "event.tircolas-flow"},
    {37, "event.shared-vision"},
    {38, "event.false-memories"},
    {39, "event.door-release"},
    {40, "event.unexpected-partner"},
    {41, "event.heart-seer"},
    {42, "event.grimoire-dispute"},
    {43, "event.what-ails-you-kills-you"},
    {44, "event.battle-mode-transition"},
    {45, "event.merlose-appeal"},
    {46, "event.truth-and-lies"},
    {47, "event.wellspring-lesson"},
    {48, "event.doubt-after-vision"},
    {49, "event.rosencrantz-challenge"},
    {50, "event.chamber-of-reason"},
    {51, "event.battles-beginning"},
    {52, "event.smeltry-zone-music"},
    {53, "event.traitors-parting"},
    {54, "event.underdark-fishmarket"},
    {55, "event.fear-of-the-fall-zone-music"},
    {56, "event.picnic-aftermath"},
    {57, "event.lich-spirit"},
    {58, "event.gemsword-blackmarket"},
    {59, "event.time-rating"},
    {60, "event.dream-of-the-holy-land"},
    {61, "event.torture-without-end"},
    {62, "event.hall-of-the-wage-paying"},
    {63, "event.smeltry-camera-roll"},
    {64, "event.wandering-souls"},
    {65, "event.lost-command"},
    {66, "event.riskbreaker-history"},
    {67, "event.forest-pursuit"},
    {68, "event.burial"},
    {69, "event.hardin-past"},
    {70, "event.succession-test"},
    {71, "event.rood-inverse"},
    {72, "event.blood-sin-theft"},
    {73, "event.knight-withdrawal"},
    {74, "event.iron-maiden"},
    {75, "event.miners-end"},
    {76, "event.tomb-of-the-reborn"},
    {77, "event.distant-merlose"},
    {78, "event.forest-witnesses"},
    {79, "event.timer-room-transfer"},
    {80, "event.gallows-soul"},
    {81, "event.gallows-chase"},
    {82, "event.garden-memory"},
    {84, "event.bazaar-of-the-bizarre"},
    {85, "event.fear-of-the-fall-flag"},
    {86, "event.grissom-return"},
    {87, "event.family-farewell-transition"},
    {88, "event.door-lever"},
    {89, "event.family-farewell"},
    {400, "event.captured-screen-transition"},
    {401, "event.store-actor-tile-and-restore-camera"},
    {402, "event.camera-roll-wide-first"},
    {403, "event.camera-roll-close-first"},
    {404, "event.clear-camera-flag"},
    {500, "event.publisher-logo-and-briefing"},
    {501, "event.manor-occupation"},
    {502, "event.hostage-report"},
    {503, "event.sydney-objective"},
    {504, "event.debug-pursuit"},
    {505, "event.debug-story"},
    {506, "event.debug-trials"},
    {507, "event.debug-encounters"},
    {508, "event.debug-cellar"},
    {509, "event.debug-dialog"},
    {510, "event.clear-flag-and-change-zone"},
    {511, "event.debug-manor"},
});

std::string NumberedId(std::uint32_t number) {
  return std::format("event-{:04}", number);
}
}  // namespace

std::span<const EventIdentity> EventIdentities() { return kEvents; }

std::string EventId(std::uint32_t number) {
  const auto entry = std::ranges::find(kEvents, number, &EventIdentity::number);
  return entry == kEvents.end() ? NumberedId(number) : std::string(entry->id);
}

std::optional<std::uint32_t> EventNumber(std::string_view id) {
  constexpr std::string_view kPrefix = "event-";
  if (!id.starts_with(kPrefix)) {
    const auto entry = std::ranges::find(kEvents, id, &EventIdentity::id);
    if (entry == kEvents.end()) return std::nullopt;
    return entry->number;
  }
  const std::string_view digits = id.substr(kPrefix.size());
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error != std::errc() || end != digits.data() + digits.size() ||
      NumberedId(number) != id) {
    return std::nullopt;
  }
  return number;
}

std::string EventStorageKey(std::string_view id) {
  const auto number = EventNumber(id);
  return number ? NumberedId(*number) : std::string(id);
}

std::string EventPath(std::string_view id) {
  return std::format("{}/{}.json", kEventScriptDirectory, EventStorageKey(id));
}

std::string EventImportPath(std::string_view id) {
  return std::format("{}/import/{}.json", kEventScriptDirectory,
                     EventStorageKey(id));
}

std::string EventOutputId(std::string_view id) {
  return std::format("{}.{}", kEventScriptDirectory, EventStorageKey(id));
}

}  // namespace VS::Content
