#include "Content/CompactFont.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeTextJson.hpp"
#include "Content/SystemImages.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kHudId = "image.system.hud";
constexpr std::string_view kPaletteId = "image.system.primary-font";
constexpr int kLineHeight = 10;

std::expected<void, std::string> ReadTrims(CompactFont& font,
                                           const JsonDocument& pairs) {
  if (!pairs.is_object()) {
    return std::unexpected("compact font: expected a kerning object");
  }
  for (const auto& [pair, value] : pairs.items()) {
    const auto pixels = JsonWholeNumber(value);
    if (pair.size() != 2 ||
        !std::ranges::all_of(pair,
                             [](char c) { return c >= 'A' && c <= 'Z'; }) ||
        !pixels || *pixels < 0 ||
        font.glyphs.at(static_cast<std::size_t>(pair.back() - ' ')).advance ==
            0 ||
        *pixels >= font.glyphs.at(static_cast<std::size_t>(pair.front() - ' '))
                       .advance) {
      return std::unexpected(
          std::format("compact font: invalid kerning pair '{}' or trim outside "
                      "the first advance",
                      pair));
    }
    const auto first = static_cast<std::size_t>(pair.front() - 'A');
    const auto second = static_cast<std::size_t>(pair.back() - 'A');
    font.trims.at(first * kCompactCapitals + second) =
        static_cast<int>(*pixels);
  }
  return {};
}
}  // namespace

std::expected<CompactFont, std::string> ParseCompactFont(
    std::span<const std::byte> bytes, const NativeImage& hud) {
  const auto json = text_json::ParseDocument(bytes, kCompactFontPath);
  if (!json) return std::unexpected(json.error());
  const JsonMembers fields(*json, std::string(kCompactFontPath));
  if (auto only = fields.Only({"schema", "schema_version", "font", "kerning",
                               "palette_image", "palette_row"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto valid = CheckJsonSchema(fields, kCompactFontPath, kCompactFontSchema,
                                   kCompactFontSchemaVersion);
      !valid) {
    return std::unexpected(valid.error());
  }
  const auto document = fields.Get("font");
  const auto pairs = fields.Get("kerning");
  const auto palette = fields.String("palette_image");
  const auto row = fields.Unsigned("palette_row", kCompactFontPaletteRow);
  if (!document || !pairs || !palette || *palette != kPaletteId || !row ||
      *row != kCompactFontPaletteRow) {
    return std::unexpected(
        "compact font: missing metrics, kerning or primary font palette");
  }
  const auto parsed = text_json::ReadFont(**document, hud, kCompactFontPath);
  if (!parsed) {
    return std::unexpected(
        std::format("{}: {}", kCompactFontId, parsed.error()));
  }
  if (parsed->id != kCompactFontId || parsed->image != kHudId ||
      parsed->line_height != kLineHeight || parsed->glyphs.empty()) {
    return std::unexpected(
        "compact font: invalid font ID, HUD atlas or line height");
  }
  CompactFont result;
  for (const auto& [key, metric] : parsed->glyphs) {
    if (key.size() != 1 || key.front() < ' ' || key.front() > 'Z' ||
        key == "#" || key == "$") {
      return std::unexpected(
          std::format("compact font: unsupported glyph '{}'", key));
    }
    result.glyphs.at(static_cast<std::size_t>(key.front() - ' ')) = metric;
  }
  if (auto read = ReadTrims(result, **pairs); !read) {
    return std::unexpected(read.error());
  }
  return result;
}

std::expected<NativeImage, std::string> LoadCompactFontAtlas(
    const std::filesystem::path& root, const ConversionManifest& manifest) {
  const auto* hud = manifest.Find(kHudId);
  const auto* font = manifest.Find(kPaletteId);
  if (!hud || !font || hud->source_sha256 != font->source_sha256) {
    return std::unexpected(
        "compact font: missing or inconsistent HUD and primary font; run "
        "VS.Extract system-images <dir>");
  }
  const auto specs = SystemImageSpecs(kSystemArtSource);
  const auto load =
      [&](SystemImage role) -> std::expected<NativeImage, std::string> {
    const auto spec = std::ranges::find(specs, role, &SystemImageSpec::role);
    if (spec == specs.end()) return std::unexpected("unknown system image");
    return LoadSystemImage(root, manifest, *spec);
  };
  auto image = load(SystemImage::kHud);
  if (!image) return std::unexpected(image.error());
  auto palette = load(SystemImage::kPrimaryFont);
  if (!palette) return std::unexpected(palette.error());
  image->palettes.front() =
      std::move(palette->palettes.at(kCompactFontPaletteRow));
  return image;
}

std::expected<CompactFontAsset, std::string> LoadCompactFont(
    const std::filesystem::path& root, const ConversionManifest& manifest) {
  const auto* output = manifest.Find(kCompactFontId);
  const auto* hud = manifest.Find(kHudId);
  const auto version = manifest.converters.find(kCompactFontConverter.name);
  if (!output || !hud || version == manifest.converters.end() ||
      version->second != kCompactFontConverter.version ||
      output->converter != kCompactFontConverter.name ||
      output->source != kCompactFontSource || output->files.size() != 1 ||
      output->files.front() != kCompactFontPath || output->unreferenced ||
      !output->alias_of.empty() || output->dependencies.size() != 1 ||
      output->dependencies.front().source != kSystemArtSource ||
      output->dependencies.front().source_sha256 != hud->source_sha256) {
    return std::unexpected(
        "invalid compact font registration; run VS.Extract compact-font <dir>");
  }
  auto image = LoadCompactFontAtlas(root, manifest);
  if (!image) return std::unexpected(image.error());
  const auto bytes = DirectoryFileReader(root)(output->files.front());
  if (!bytes) {
    return std::unexpected("cannot read compact font " + output->files.front());
  }
  auto font = ParseCompactFont(*bytes, *image);
  if (!font) return std::unexpected(font.error());
  return CompactFontAsset{std::move(*image), std::move(*font)};
}

std::expected<CompactFontAsset, std::string> LoadLiveCompactFont() {
  const auto* store = DataStore::Get();
  if (!store || !store->Conversions()) {
    return std::unexpected("compact font requires an open image catalog");
  }
  return LoadCompactFont(store->Root(), *store->Conversions());
}
}  // namespace VS::Content
