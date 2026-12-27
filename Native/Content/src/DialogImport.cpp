#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DialogText.hpp"
#include "Content/EventScript.hpp"
#include "Content/VariableFont.hpp"
#include "Core/String/GameText.hpp"

namespace VS::Content {
namespace {
constexpr std::uint8_t kFirstIgnoredEventControl = 0xED;

// Every original unidentified cell is in a shaped frame. The drawing bank
// is alternate, but the justification reader measures the unbanked cell.
std::expected<std::string, std::string> ImportedControl(
    std::string_view tag, std::span<const std::uint16_t> widths, bool justify) {
  if (tag.starts_with("{glyph:")) {
    constexpr std::string_view kGlyphPrefix = "{glyph:";
    const auto cell = DialogHexByte(
        tag.substr(kGlyphPrefix.size(), tag.size() - kGlyphPrefix.size() - 1));
    if (!cell || *cell >= widths.size()) {
      return std::unexpected("missing glyph metrics");
    }
    const auto alternate = *cell + kVariableFontBankSize;
    if (alternate < widths.size() && !((*cell >= kVariableFontFirstBlank &&
                                        *cell <= kVariableFontLastBlank) ||
                                       *cell == kVariableFontFirstArrow + 1)) {
      return std::unexpected("unverified alternate glyph");
    }
    const auto advance = alternate < widths.size() ? widths[alternate] : 0;
    return std::format("{{reveal-gap:advance={},measure={}}}", advance,
                       widths[*cell]);
  }
  if (tag.starts_with("{code:")) {
    tag.remove_prefix(std::string_view("{code:").size());
    tag.remove_suffix(1);
    const auto comma = tag.find(',');
    if (comma == std::string_view::npos) {
      return std::unexpected("expected a control and its operand");
    }
    const auto code = DialogHexByte(tag.substr(0, comma));
    const auto operand = DialogHexByte(tag.substr(comma + 1));
    if (!code || *code < kFirstIgnoredEventControl ||
        *code >= Core::String::kGameTextChunkSize || !operand) {
      return std::unexpected("unverified dialog control");
    }
    // The drawing paths consume both bytes. MeasureEncodedTextLine skips
    // only the first below F8, counting a glyph-valued operand towards width.
    if (justify && *operand < Core::String::kGameTextFirstControl) {
      if (*operand >= widths.size()) {
        return std::unexpected("missing operand metrics");
      }
      return std::format("{{measure:{}}}", widths[*operand]);
    }
    return std::string{};
  }
  for (std::size_t i = 0; i < kDialogTimerRoles.size(); ++i) {
    if (tag == std::format("{{decimal:arg={},digits=2}}", i)) {
      return std::format("{{decimal:{},digits=2}}", kDialogTimerRoles.at(i));
    }
  }
  return std::unexpected("unmapped dialog argument");
}
}  // namespace

std::expected<std::string, std::string> ImportDialogLine(
    std::string_view markup, std::string_view id,
    std::span<const std::uint16_t> widths, EventScriptImport& provenance) {
  std::string text;
  bool justify = false;
  std::vector<DialogPatch> patches;
  for (std::size_t at = 0; at < markup.size();) {
    const auto rest = markup.substr(at);
    if (rest.starts_with("{{") || rest.starts_with("}}")) {
      text += rest.substr(0, 2);
      at += 2;
      continue;
    }
    if (rest.front() != '{') {
      text += markup[at++];
      continue;
    }
    const auto end = markup.find('}', at);
    if (end == std::string_view::npos) {
      return std::unexpected(
          std::format("{}: text byte {}: unclosed control", id, at));
    }
    const auto tag = markup.substr(at, end + 1 - at);
    if (tag == "{justify:toggle}") justify = !justify;
    if (tag.starts_with("{glyph:") || tag.starts_with("{code:") ||
        tag.starts_with("{decimal:arg=")) {
      auto value = ImportedControl(tag, widths, justify);
      if (!value) {
        return std::unexpected(
            std::format("{}: text byte {}: {}", id, at, value.error()));
      }
      patches.push_back(
          {std::string(id), text.size(), std::string(tag), *value});
      text += *value;
    } else {
      text += tag;
    }
    at = end + 1;
  }
  if (auto valid = ParseDialogText(text, id); !valid) {
    return std::unexpected(valid.error());
  }
  for (auto& patch : patches) provenance.dialog.push_back(std::move(patch));
  return text;
}

std::expected<std::string, std::string> OriginalDialogLine(
    std::string_view markup, std::string_view id,
    const EventScriptImport& provenance) {
  std::string result;
  std::size_t at = 0;
  for (const auto& patch : provenance.dialog) {
    if (patch.id != id) continue;
    if (patch.offset < at || patch.offset > markup.size() ||
        !markup.substr(patch.offset).starts_with(patch.native)) {
      return std::unexpected(
          std::format("{}: text byte {}: original operand does not match", id,
                      patch.offset));
    }
    result += markup.substr(at, patch.offset - at);
    result += patch.original;
    at = patch.offset + patch.native.size();
  }
  result += markup.substr(at);
  return result;
}
}  // namespace VS::Content
