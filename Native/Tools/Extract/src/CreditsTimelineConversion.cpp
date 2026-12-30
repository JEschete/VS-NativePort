#include "Extract/CreditsTimelineConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
namespace {
using Content::CreditsEvent;
using Content::CreditsEventKind;
using Content::CreditsTextLine;
using Content::CreditsTimeline;

constexpr std::string_view kSchema = "vs.credits-timeline-import";
constexpr std::uint32_t kSchemaVersion = 1;

// The script's opcodes and the special opcode's operands.
constexpr std::uint8_t kOpWait = 1;
constexpr std::uint8_t kOpText = 2;
constexpr std::uint8_t kOpIllustrations = 3;
constexpr std::uint8_t kOpSpecial = 4;
constexpr std::uint8_t kOpFadeIn = 5;
constexpr std::uint8_t kOpFadeOut = 6;
constexpr std::uint8_t kOpFreezeScroll = 7;
constexpr std::uint8_t kOpHold = 8;
constexpr std::uint8_t kOpEnd = 0xFF;
constexpr std::array kSpecials{
    CreditsEventKind::kCopyright,
    CreditsEventKind::kTitleLogo,
    CreditsEventKind::kFinCaption,
    CreditsEventKind::kRipple,
};
// A wait's operand counts frame pairs.
constexpr std::uint32_t kWaitFramesPerUnit = 2;
constexpr std::uint32_t kMaximumWaitUnits = 0xFF;
// A hold operand is the illustration, then the time plus this bias as a
// little-endian halfword.
constexpr std::uint32_t kHoldBias = 160;
constexpr std::size_t kHoldBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr std::uint32_t kMaximumHoldWord = 0xFFFF;

using source_bytes::Append;
using source_bytes::Hex;
using source_bytes::Read;
using source_bytes::Unhex;

template <typename T>
using Result = std::expected<T, std::string>;

std::uint8_t ByteAt(std::span<const std::byte> bytes, std::size_t at) {
  return static_cast<std::uint8_t>(bytes[at]);
}

// One encoded line's codes after its length byte.
Result<CreditsTextLine> LineOf(std::span<const std::byte> codes,
                               std::size_t at) {
  CreditsTextLine line;
  std::size_t index = 0;
  if (index < codes.size() &&
      ByteAt(codes, index) == Content::kCreditsSecondFaceCode) {
    line.face = Content::CreditsFace::kSecond;
    ++index;
  }
  if (index < codes.size() &&
      ByteAt(codes, index) == Content::kCreditsUnderlineCode) {
    line.underline = true;
    ++index;
  }
  for (; index < codes.size(); ++index) {
    const std::uint8_t code = ByteAt(codes, index);
    if (code == Content::kCreditsKernCode) {
      line.kern.push_back(line.text.size());
      continue;
    }
    if (code < Content::kFirstCreditsCode) {
      return std::unexpected(std::format(
          "credits script text at {:#x}: code {:#04x} at character {} has no "
          "timeline form",
          at, code, index));
    }
    line.text.push_back(static_cast<char>(code));
  }
  return line;
}

Result<CreditsEvent> TextAt(std::span<const std::byte> script,
                            std::size_t& at) {
  const std::size_t start = at;
  if (at + 2 > script.size()) {
    return std::unexpected(
        std::format("credits script text at {:#x} runs past the script", at));
  }
  const std::size_t length = ByteAt(script, at + 1);
  if (at + 2 + length > script.size()) {
    return std::unexpected(
        std::format("credits script text at {:#x} runs past the script", at));
  }
  auto line = LineOf(script.subspan(at + 2, length), start);
  if (!line) return std::unexpected(line.error());
  at += 2 + length;
  return CreditsEvent{.kind = CreditsEventKind::kText,
                      .line = std::move(*line)};
}

// The event at `at`, advancing `at` past it.
Result<CreditsEvent> EventAt(std::span<const std::byte> script,
                             std::size_t& at) {
  const std::uint8_t opcode = ByteAt(script, at);
  const auto operands = [&](std::size_t count) -> Result<void> {
    if (at + 1 + count <= script.size()) return {};
    return std::unexpected(std::format(
        "credits script opcode {} at {:#x} runs past the script", opcode, at));
  };
  const auto simple = [&](CreditsEventKind kind) {
    ++at;
    return CreditsEvent{.kind = kind};
  };
  switch (opcode) {
    case kOpWait: {
      if (auto held = operands(1); !held) {
        return std::unexpected(held.error());
      }
      const CreditsEvent event{
          .kind = CreditsEventKind::kWait,
          .frames = ByteAt(script, at + 1) * kWaitFramesPerUnit};
      at += 2;
      return event;
    }
    case kOpText:
      return TextAt(script, at);
    case kOpIllustrations:
      return simple(CreditsEventKind::kIllustrations);
    case kOpSpecial: {
      if (auto held = operands(1); !held) {
        return std::unexpected(held.error());
      }
      const std::uint8_t special = ByteAt(script, at + 1);
      if (special >= kSpecials.size()) {
        return std::unexpected(std::format(
            "credits script special {} at {:#x} has no timeline form", special,
            at));
      }
      at += 2;
      return CreditsEvent{.kind = kSpecials.at(special)};
    }
    case kOpFadeIn:
      return simple(CreditsEventKind::kFadeIn);
    case kOpFadeOut:
      return simple(CreditsEventKind::kFadeOut);
    case kOpFreezeScroll:
      return simple(CreditsEventKind::kFreezeScroll);
    case kOpHold: {
      if (auto held = operands(kHoldBytes - 1); !held) {
        return std::unexpected(held.error());
      }
      const std::uint32_t word = Read(script, at + 2, kHalfBytes);
      const CreditsEvent event{
          .kind = CreditsEventKind::kHold,
          .frames = word >= kHoldBias ? word - kHoldBias : 0,
          .illustration = ByteAt(script, at + 1)};
      if (word <= kHoldBias ||
          event.illustration >= Content::kCreditsIllustrationCount) {
        return std::unexpected(std::format(
            "credits script hold at {:#x} (illustration {}, word {}) has no "
            "timeline form",
            at, event.illustration, word));
      }
      at += kHoldBytes;
      return event;
    }
    case kOpEnd:
      return simple(CreditsEventKind::kEnd);
    default:
      return std::unexpected(
          std::format("credits script opcode {} at {:#x} has no timeline form",
                      opcode, at));
  }
}

std::optional<std::uint8_t> OpcodeOf(CreditsEventKind kind) {
  switch (kind) {
    case CreditsEventKind::kWait:
      return kOpWait;
    case CreditsEventKind::kText:
      return kOpText;
    case CreditsEventKind::kIllustrations:
      return kOpIllustrations;
    case CreditsEventKind::kFadeIn:
      return kOpFadeIn;
    case CreditsEventKind::kFadeOut:
      return kOpFadeOut;
    case CreditsEventKind::kFreezeScroll:
      return kOpFreezeScroll;
    case CreditsEventKind::kHold:
      return kOpHold;
    case CreditsEventKind::kEnd:
      return kOpEnd;
    default:
      return std::nullopt;
  }
}

Result<void> EncodeEvent(const CreditsEvent& event, std::size_t index,
                         std::vector<std::byte>& bytes) {
  const auto special = std::ranges::find(kSpecials, event.kind);
  if (special != kSpecials.end()) {
    Append(bytes, kOpSpecial, 1);
    Append(
        bytes,
        static_cast<std::uint32_t>(std::distance(kSpecials.begin(), special)),
        1);
    return {};
  }
  const std::optional<std::uint8_t> opcode = OpcodeOf(event.kind);
  if (!opcode) {
    return std::unexpected(
        std::format("credits event {}: {} has no byte script opcode", index,
                    Content::CreditsEventName(event.kind)));
  }
  Append(bytes, *opcode, 1);
  if (event.kind == CreditsEventKind::kWait) {
    if (event.frames % kWaitFramesPerUnit != 0 ||
        event.frames / kWaitFramesPerUnit > kMaximumWaitUnits) {
      return std::unexpected(std::format(
          "credits event {}: the byte script waits an even 0 to {} frames, "
          "not {}",
          index, kMaximumWaitUnits * kWaitFramesPerUnit, event.frames));
    }
    Append(bytes, event.frames / kWaitFramesPerUnit, 1);
  } else if (event.kind == CreditsEventKind::kText) {
    Content::CreditsTextBytes text{};
    const auto encoded = Content::EncodeCreditsText(event.line, text);
    if (encoded.empty()) {
      return std::unexpected(
          std::format("credits event {}: the line does not fit", index));
    }
    for (const auto code : encoded) Append(bytes, code, 1);
  } else if (event.kind == CreditsEventKind::kHold) {
    if (event.frames + kHoldBias > kMaximumHoldWord) {
      return std::unexpected(std::format(
          "credits event {}: the byte script holds at most {} frames", index,
          kMaximumHoldWord - kHoldBias));
    }
    Append(bytes, static_cast<std::uint32_t>(event.illustration), 1);
    Append(bytes, event.frames + kHoldBias, kHalfBytes);
  }
  return {};
}

Result<std::vector<std::byte>> HexMember(const Content::JsonMembers& members,
                                         std::string_view key,
                                         std::size_t size) {
  auto text = members.String(key);
  if (!text) return std::unexpected(text.error());
  auto bytes = Unhex(*text);
  if (!bytes || bytes->size() != size) {
    return std::unexpected(std::format("{} must hold {} hexadecimal bytes",
                                       members.Where(key), size));
  }
  return std::move(*bytes);
}

Result<void> Write(const std::filesystem::path& staging,
                   const std::filesystem::path& root,
                   const CreditsTimeline& timeline,
                   const CreditsTimelineSource& source, std::string_view hash,
                   bool preserve) {
  const auto document = Content::FormatCreditsTimeline(timeline);
  const auto schema = Content::FormatCreditsTimelineSchema();
  const auto provenance = FormatCreditsTimelineProvenance(source, hash);
  const auto bytes = [](const std::string& text) {
    return std::as_bytes(std::span(text));
  };
  const std::array files{
      OutputBytes{Content::kCreditsTimelinePath, bytes(document)},
      OutputBytes{Content::kCreditsTimelineSchemaPath, bytes(schema)},
      OutputBytes{kCreditsTimelineImportPath, bytes(provenance)}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve || !std::filesystem::exists(root / file.name)) {
      pending.push_back(file);
    }
  }
  return WriteOutputFiles(staging, pending);
}
}  // namespace

std::expected<ImportedCreditsTimeline, std::string> DecodeCreditsTimeline(
    std::span<const std::byte> script, std::span<const std::byte> hold_frames) {
  if (hold_frames.size() != kCreditsHoldFramesBytes) {
    return std::unexpected(std::format("credits hold times: expected {} bytes",
                                       kCreditsHoldFramesBytes));
  }
  ImportedCreditsTimeline imported;
  auto& timeline = imported.timeline;
  for (std::size_t index = 0; index < timeline.hold_frames.size(); ++index) {
    timeline.hold_frames.at(index) = static_cast<std::uint16_t>(
        Read(hold_frames, index * kHalfBytes, kHalfBytes));
  }
  std::size_t at = 0;
  while (timeline.events.empty() ||
         timeline.events.back().kind != CreditsEventKind::kEnd) {
    if (at >= script.size()) {
      return std::unexpected("credits script: no end code");
    }
    auto event = EventAt(script, at);
    if (!event) return std::unexpected(event.error());
    timeline.events.push_back(std::move(*event));
  }
  if (auto valid = Content::ValidateCreditsTimeline(timeline); !valid) {
    return std::unexpected(valid.error());
  }
  imported.script_bytes = at;
  return imported;
}

std::expected<std::vector<std::byte>, std::string> EncodeCreditsScript(
    const CreditsTimeline& timeline) {
  std::vector<std::byte> bytes;
  for (std::size_t index = 0; index < timeline.events.size(); ++index) {
    if (auto encoded = EncodeEvent(timeline.events[index], index, bytes);
        !encoded) {
      return std::unexpected(encoded.error());
    }
  }
  return bytes;
}

std::string FormatCreditsTimelineProvenance(const CreditsTimelineSource& source,
                                            std::string_view source_sha256) {
  return Content::FormatJsonText(
             {{"schema", kSchema},
              {"schema_version", kSchemaVersion},
              {"source", Content::kCreditsTimelineSource},
              {"source_sha256", source_sha256},
              {"script_offset", kCreditsScriptOffset},
              {"script", Hex(source.script)},
              {"hold_frames_offset", kCreditsHoldFramesOffset},
              {"hold_frames", Hex(source.hold_frames)}}) +
         "\n";
}

std::expected<CreditsTimelineSource, std::string>
ParseCreditsTimelineProvenance(std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, kCreditsTimelineImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers members(*json,
                                     std::string(kCreditsTimelineImportPath));
  if (auto only = members.Only({"schema", "schema_version", "source",
                                "source_sha256", "script_offset", "script",
                                "hold_frames_offset", "hold_frames"});
      !only) {
    return std::unexpected(only.error());
  }
  auto origin = Content::JsonSourceOf(members, kCreditsTimelineImportPath,
                                      kSchema, kSchemaVersion);
  auto script_offset = members.Unsigned("script_offset", kCreditsScriptOffset);
  auto holds_offset =
      members.Unsigned("hold_frames_offset", kCreditsHoldFramesOffset);
  if (!origin || origin->source != Content::kCreditsTimelineSource ||
      !script_offset || *script_offset != kCreditsScriptOffset ||
      !holds_offset || *holds_offset != kCreditsHoldFramesOffset) {
    return std::unexpected(
        "credits timeline provenance: incompatible source extent");
  }
  CreditsTimelineSource source;
  auto script = HexMember(members, "script", kCreditsScriptBytes);
  if (!script) return std::unexpected(script.error());
  source.script = std::move(*script);
  auto holds = HexMember(members, "hold_frames", kCreditsHoldFramesBytes);
  if (!holds) return std::unexpected(holds.error());
  source.hold_frames = std::move(*holds);
  return source;
}

std::expected<TableConversionReport, std::string> ConvertDiscCreditsTimeline(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch =
      StartBatch(start->previous, Content::kCreditsTimelineConverter.name,
                 Content::kCreditsTimelineConverter.version, force);
  if (!force && !batch.reuse &&
      start->previous.Find(Content::kCreditsTimelineOutputId)) {
    return std::unexpected(
        "upgrade the credits artwork and holds with VS.Extract images <dir>");
  }
  const auto entry =
      std::ranges::find(start->entries, Content::kCreditsTimelineSource,
                        &Content::DataStore::Entry::path);
  if (entry == start->entries.end()) return TableConversionReport{};
  if (entry->form != "raw") {
    return std::unexpected("credits timeline import requires raw ENDING.PRG");
  }
  auto file = ReadSource(root, Content::kCreditsTimelineSource);
  if (!file) return std::unexpected(file.error());
  if (file->bytes.size() < kCreditsScriptOffset + kCreditsScriptBytes ||
      file->bytes.size() < kCreditsHoldFramesOffset + kCreditsHoldFramesBytes) {
    return std::unexpected(
        "ENDING.PRG is too short for the credits script at 0x5BFC and the "
        "hold times at 0x72FB4");
  }
  Content::ConversionOutput output{
      .id = std::string(Content::kCreditsTimelineOutputId),
      .source = file->path,
      .source_sha256 = HashOf(*file),
      .converter = std::string(Content::kCreditsTimelineConverter.name),
      .files = {},
      .dependencies = {},
      .note =
          "G00787 and G00803 only: the 7040-byte staff roll script at 0x5BFC "
          "and the 16 starting hold times at 0x72FB4. The script's padding "
          "after its end code is preserved offline. Not whole ENDING.PRG "
          "conversion.",
      .alias_of = {}};
  if (batch.reuse && MatchingOutput(start->previous, root, output) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  const auto bytes = std::span(file->bytes);
  const CreditsTimelineSource source{
      .script = {bytes.begin() + kCreditsScriptOffset,
                 bytes.begin() + kCreditsScriptOffset + kCreditsScriptBytes},
      .hold_frames = {
          bytes.begin() + kCreditsHoldFramesOffset,
          bytes.begin() + kCreditsHoldFramesOffset + kCreditsHoldFramesBytes}};
  auto imported = DecodeCreditsTimeline(source.script, source.hold_frames);
  if (!imported) return std::unexpected(imported.error());
  auto rebuilt = EncodeCreditsScript(imported->timeline);
  if (!rebuilt ||
      !std::ranges::equal(
          *rebuilt, std::span(source.script).first(imported->script_bytes))) {
    return std::unexpected("credits timeline exact source preservation failed");
  }
  output.files = {std::string(Content::kCreditsTimelinePath),
                  std::string(Content::kCreditsTimelineSchemaPath),
                  std::string(kCreditsTimelineImportPath)};
  auto published = PublishAuthoredBatch(
      start->previous, root, batch, output, force, [&](const auto& staging) {
        return Write(staging, root, imported->timeline, source,
                     output.source_sha256, !force);
      });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
