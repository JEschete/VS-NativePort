#include "Content/DialogText.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "Content/GameTextCodec.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Core/String/GameText.hpp"

namespace VS::Content {
std::optional<std::uint8_t> DialogHexByte(std::string_view text) {
  constexpr int kHex = 16;
  std::uint8_t value = 0;
  if (text.size() != 2) return std::nullopt;
  const auto parsed =
      std::from_chars(text.data(), text.data() + text.size(), value, kHex);
  if (parsed.ec != std::errc() || parsed.ptr != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

namespace {
using Core::String::DialogOp;
using Core::String::DialogToken;
constexpr std::size_t kMaximumMarkup = 65536;
constexpr int kMaximumPixels = 4096;
constexpr int kMaximumStyle = 255;
constexpr int kMaximumDigits = 10;

std::optional<int> Number(std::string_view value, int low, int high) {
  int result = 0;
  const auto parsed =
      std::from_chars(value.data(), value.data() + value.size(), result);
  if (parsed.ec != std::errc() || parsed.ptr != value.data() + value.size() ||
      result < low || result > high) {
    return std::nullopt;
  }
  return result;
}

std::optional<DialogToken> Integer(std::string_view field, DialogOp op,
                                   bool local) {
  constexpr std::string_view kDigits = ",digits=";
  const auto split = field.find(kDigits);
  if (split == std::string_view::npos) return std::nullopt;
  const auto role = field.substr(0, split);
  const auto width = field.substr(split + kDigits.size());
  const auto digits =
      width == "auto" ? std::optional{0} : Number(width, 1, kMaximumDigits);
  if (!digits) return std::nullopt;
  if (local && role.starts_with("arg=")) {
    if (const auto slot = Number(role.substr(4), 0, 9)) {
      return DialogToken{.op = op,
                         .value = *slot,
                         .digits = static_cast<std::uint8_t>(*digits)};
    }
    return std::nullopt;
  }
  for (std::size_t index = 0; index < kDialogTimerRoles.size(); ++index) {
    if (role == kDialogTimerRoles.at(index)) {
      return DialogToken{.op = op,
                         .value = static_cast<int>(index),
                         .digits = static_cast<std::uint8_t>(*digits)};
    }
  }
  return std::nullopt;
}

std::optional<DialogToken> Operation(std::string_view token, bool local) {
  if (token == "page") return DialogToken{DialogOp::kPage};
  if (token == "confirm") return DialogToken{DialogOp::kConfirm};
  if (token == "justify:toggle") return DialogToken{DialogOp::kJustify};
  if (token == "font:base") return DialogToken{DialogOp::kBaseFont};
  if (token == "font:alternate") return DialogToken{DialogOp::kAlternateFont};
  const auto colon = token.find(':');
  if (colon == std::string_view::npos) return std::nullopt;
  const auto name = token.substr(0, colon);
  const auto field = token.substr(colon + 1);
  if (name == "decimal") return Integer(field, DialogOp::kDecimal, local);
  if (name == "hex") return Integer(field, DialogOp::kHex, local);
  if (name == "reveal-gap" && field.starts_with("advance=")) {
    constexpr std::string_view kMeasure = ",measure=";
    const auto split = field.find(kMeasure);
    if (split == std::string_view::npos) return std::nullopt;
    const auto advance = Number(field.substr(8, split - 8), 0, kMaximumPixels);
    const auto measure =
        Number(field.substr(split + kMeasure.size()), 0, kMaximumPixels);
    if (advance && measure) {
      return DialogToken{DialogOp::kRevealGap, *advance,
                         static_cast<std::uint16_t>(*measure)};
    }
    return std::nullopt;
  }
  const auto value =
      Number(field, name == "spacing" ? -kMaximumPixels : 0, kMaximumPixels);
  if (!value) return std::nullopt;
  if (name == "spacing") return DialogToken{DialogOp::kSpacing, *value};
  if (name == "down") return DialogToken{DialogOp::kDown, *value};
  if (name == "measure") {
    return DialogToken{DialogOp::kMeasure, 0,
                       static_cast<std::uint16_t>(*value)};
  }
  if (*value > kMaximumStyle) return std::nullopt;
  if (name == "glyph-cost") return DialogToken{DialogOp::kGlyphCost, *value};
  if (name == "speaker-pause") {
    return DialogToken{DialogOp::kSpeakerPause, *value};
  }
  if (name == "sound-selector") return DialogToken{DialogOp::kSound, *value};
  return std::nullopt;
}

// Room scripts have their own inline vocabulary. Resolve their previously
// imported non-printing operands directly, never by rebuilding a byte stream.
std::expected<void, std::string> LocalControl(Core::String::DialogText& text,
                                              std::string_view token,
                                              std::string_view next) {
  namespace codes = Core::String;
  if (token.starts_with("glyph:")) {
    const auto cell = DialogHexByte(token.substr(6));
    if (!cell) return std::unexpected("expected hexadecimal glyph");
    if (*cell >= codes::kGameTextFirstControl || GameGlyphIdentity(*cell)) {
      return std::unexpected("expected an unnamed font cell");
    }
    text.push_back({DialogOp::kGlyph, *cell});
    return {};
  }
  token.remove_prefix(std::string_view("code:").size());
  const auto comma = token.find(',');
  const auto code = DialogHexByte(token.substr(0, comma));
  if (!code) return std::unexpected("expected hexadecimal control");
  if (*code < codes::kGameTextFirstParameterized ||
      *code >= codes::kGameTextChunkSize) {
    return std::unexpected("control has markup of its own");
  }
  if (comma == std::string_view::npos) {
    return std::unexpected("expected control parameter");
  }
  const auto operand = DialogHexByte(token.substr(comma + 1));
  if (!operand) return std::unexpected("expected hexadecimal parameter");
  if (*operand < codes::kGameTextFirstControl) {
    text.push_back({DialogOp::kMeasureCell, *operand});
  } else if (*operand == codes::kGameTextPageBreak ||
             *operand == codes::kGameTextNewline ||
             *operand == codes::kGameTextTerminator) {
    text.push_back({DialogOp::kMeasureEnd});
  } else if (*operand == codes::kGameTextSpacing) {
    // The width reader in room 416 consumes the next control as a spacing
    // operand, then measures that control's argument as a glyph.
    const auto pixels = next.starts_with("{code:")
                            ? DialogHexByte(next.substr(6, 2))
                            : std::nullopt;
    if (!pixels) return std::unexpected("missing inline measurement operand");
    text.push_back(
        {DialogOp::kMeasure, 0, static_cast<std::uint16_t>(*pixels)});
  }
  return {};
}

std::expected<void, std::string> AppendLiteral(Core::String::DialogText& result,
                                               std::string_view run,
                                               std::string_view id,
                                               std::size_t start) {
  if (run.empty()) return {};
  auto text = ParseNativeText(run, id);
  if (!text) {
    return std::unexpected(
        std::format("{} (run starts at byte {})", text.error(), start));
  }
  for (const auto& token : *text) {
    if (token.kind == TextTokenKind::kNewline) {
      result.push_back({DialogOp::kNewline});
    } else if (token.kind == TextTokenKind::kPalette) {
      result.push_back({DialogOp::kPalette, token.palette});
    } else if (token.kind == TextTokenKind::kGlyph) {
      const auto cell = VariableFontCell(token.identity);
      if (!cell) {
        return std::unexpected(
            std::format("{}: token {}: missing dialog glyph '{}'", id,
                        result.size(), token.identity));
      }
      result.push_back({DialogOp::kGlyph, static_cast<int>(*cell)});
    } else {
      return std::unexpected(std::format(
          "{}: token {}: unsupported dialog value", id, result.size()));
    }
  }
  return {};
}
}  // namespace

std::expected<Core::String::DialogText, std::string> ParseDialogText(
    std::string_view markup, std::string_view id) {
  if (markup.size() > kMaximumMarkup) {
    return std::unexpected(std::format(
        "{}: text byte {}: dialog resource limit", id, kMaximumMarkup));
  }
  Core::String::DialogText result;
  const bool local = !id.starts_with("text.event.");
  std::size_t start = 0;
  for (std::size_t at = 0; at < markup.size();) {
    const auto rest = markup.substr(at);
    if (rest.starts_with("{{") || rest.starts_with("}}")) {
      at += 2;
      continue;
    }
    if (rest.front() != '{') {
      ++at;
      continue;
    }
    const auto end = markup.find('}', at + 1);
    if (end == std::string_view::npos) {
      return std::unexpected(
          std::format("{}: text byte {}: unclosed {}control", id, at,
                      rest.starts_with("{glyph:") ? "hexadecimal " : ""));
    }
    const auto token = markup.substr(at + 1, end - at - 1);
    if (auto run =
            AppendLiteral(result, markup.substr(start, at - start), id, start);
        !run) {
      return std::unexpected(run.error());
    }
    if (local && (token.starts_with("glyph:") || token.starts_with("code:"))) {
      if (auto added = LocalControl(result, token, markup.substr(end + 1));
          !added) {
        return std::unexpected(
            std::format("{}: text byte {}: {}", id, at, added.error()));
      }
    } else if (const auto op = Operation(token, local)) {
      result.push_back(*op);
    } else if (auto symbol = AppendLiteral(
                   result, markup.substr(at, end + 1 - at), id, at);
               !symbol) {
      return std::unexpected(std::format(
          "{}: text byte {}: invalid dialog control '{}'", id, at, token));
    }
    at = start = end + 1;
  }
  if (auto run = AppendLiteral(result, markup.substr(start), id, start); !run) {
    return std::unexpected(run.error());
  }
  return result;
}
}  // namespace VS::Content
