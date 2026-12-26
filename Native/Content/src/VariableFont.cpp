#include "Content/VariableFont.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/FileFonts.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/NativeTextJson.hpp"

namespace VS::Content {
namespace {
constexpr int kMaximumAdvance = 4096;
constexpr int kSpace = 6;
constexpr int kAlternateBlank = 12;
static_assert(kVariableFontFirstArrow + kContinuationKeys.size() ==
              kVariableFontBankSize);

std::expected<void, std::string> ReadAdvances(const JsonDocument& map,
                                              std::string_view key,
                                              std::size_t slot,
                                              VariableFontAdvances& widths) {
  const auto found = map.find(key);
  if (found == map.end()) {
    return std::unexpected(std::format("variable font: missing '{}'", key));
  }
  const JsonMembers pair(*found, std::format("variable font '{}'", key));
  if (auto only = pair.Only({"base", "alternate"}); !only) {
    return std::unexpected(only.error());
  }
  const auto base = pair.Integer("base", 1, kMaximumAdvance);
  const auto alternate = pair.Integer(
      "alternate", slot >= kVariableFontFirstArrow ? 0 : 1, kMaximumAdvance);
  if (!base || !alternate ||
      (key == " " && (*base != kSpace || *alternate != kSpace))) {
    return std::unexpected(
        std::format("variable font: invalid advance for '{}'", key));
  }
  widths.at(slot) = static_cast<std::uint16_t>(*base);
  widths.at(slot + kVariableFontBankSize) =
      static_cast<std::uint16_t>(*alternate);
  return {};
}
}  // namespace

std::optional<std::uint32_t> VariableFontCell(std::string_view identity) {
  static const auto cells = [] {
    std::map<std::string, std::uint32_t, std::less<>> result;
    for (std::uint32_t cell = 0; cell < kVariableFontFirstArrow; ++cell) {
      if (auto key = GameGlyphIdentity(cell)) {
        result.emplace(std::move(*key), cell);
      }
    }
    return result;
  }();
  const auto found = cells.find(identity);
  if (found == cells.end()) return std::nullopt;
  return found->second;
}

std::expected<VariableFontAdvances, std::string> ParseVariableFont(
    std::span<const std::byte> bytes, const FontMetricsSpec& spec) {
  const auto json = text_json::ParseDocument(bytes, spec.path);
  if (!json) return std::unexpected(json.error());
  const JsonMembers fields(*json, std::string(spec.path));
  if (auto only = fields.Only({"schema", "schema_version", "id", "image",
                               "glyphs", "continuation"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto valid = CheckJsonSchema(fields, spec.path, kVariableFontSchema,
                                   kVariableFontSchemaVersion);
      !valid) {
    return std::unexpected(valid.error());
  }
  const auto id = fields.String("id");
  const auto image = fields.String("image");
  const auto glyphs = fields.Get("glyphs");
  const auto arrows = fields.Get("continuation");
  constexpr auto kReserved =
      kVariableFontLastBlank - kVariableFontFirstBlank + 1;
  if (!id || *id != spec.id || !image || *image != spec.image || !glyphs ||
      !(**glyphs).is_object() ||
      (**glyphs).size() != kVariableFontFirstArrow - kReserved || !arrows ||
      !(**arrows).is_object() ||
      (**arrows).size() != kContinuationKeys.size()) {
    return std::unexpected(
        "variable font: invalid identity, atlas or glyph set");
  }
  VariableFontAdvances widths{};
  for (std::size_t slot = 0; slot < kVariableFontFirstArrow; ++slot) {
    if (slot >= kVariableFontFirstBlank && slot <= kVariableFontLastBlank) {
      widths.at(slot) = kSpace;
      widths.at(slot + kVariableFontBankSize) = kAlternateBlank;
      continue;
    }
    const auto key = GameGlyphIdentity(static_cast<unsigned>(slot));
    if (!key) return std::unexpected("variable font: unnamed atlas slot");
    if (auto read = ReadAdvances(**glyphs, *key, slot, widths); !read) {
      return std::unexpected(read.error());
    }
  }
  for (std::size_t i = 0; i < kContinuationKeys.size(); ++i) {
    if (auto read = ReadAdvances(**arrows, kContinuationKeys.at(i),
                                 kVariableFontFirstArrow + i, widths);
        !read) {
      return std::unexpected(read.error());
    }
  }
  if (spec.converter.name == kFileFontConverter.name && widths.back() != 0) {
    return std::unexpected("file font: no early alternate continuation cell");
  }
  return widths;
}

std::expected<VariableFontAdvances, std::string> LoadVariableFont(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const FontMetricsSpec& spec) {
  const auto bytes = ReadFontMetrics(root, manifest, spec);
  if (!bytes) return std::unexpected(bytes.error());
  return ParseVariableFont(*bytes, spec);
}

std::expected<VariableFontAdvances, std::string> LoadLiveVariableFont() {
  const auto* store = DataStore::Get();
  if (!store || !store->Conversions()) {
    return std::unexpected("variable font requires an open image catalog");
  }
  return LoadVariableFont(store->Root(), *store->Conversions());
}
}  // namespace VS::Content
