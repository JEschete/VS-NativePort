#include "Content/FontMetrics.hpp"

#include <format>
#include <string>
#include <utility>

#include "Content/ImageFiles.hpp"
#include "Content/SystemImages.hpp"
#include "Content/TitleImages.hpp"

namespace VS::Content {
namespace {
bool MatchesAtlas(const ConversionOutput& metrics,
                  const ConversionOutput& atlas) {
  if (metrics.source == atlas.source) {
    return metrics.dependencies.empty() &&
           metrics.source_sha256 == atlas.source_sha256;
  }
  return metrics.dependencies.size() == 1 &&
         metrics.dependencies.front().source == atlas.source &&
         metrics.dependencies.front().source_sha256 == atlas.source_sha256;
}
}  // namespace

std::expected<std::vector<std::byte>, std::string> ReadFontMetrics(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const FontMetricsSpec& spec) {
  const auto* output = manifest.Find(spec.id);
  const auto* atlas = manifest.Find(spec.image);
  const auto version = manifest.converters.find(spec.converter.name);
  const bool title = spec.source == kTitleImageSource;
  const auto converter = title ? ConverterVersion{kTitleImageConverterName,
                                                  kTitleImageConverterVersion}
                               : kSystemImageConverter;
  const auto images = manifest.converters.find(converter.name);
  if (!atlas || images == manifest.converters.end() ||
      images->second != converter.version ||
      atlas->source != (title ? kTitleImageSource : kSystemArtSource) ||
      atlas->converter != converter.name || atlas->unreferenced ||
      !atlas->alias_of.empty()) {
    return std::unexpected(
        std::format("{}: invalid font atlas; run VS.Extract {} <dir>", spec.id,
                    title ? "images" : "system-images"));
  }
  if (!output || version == manifest.converters.end() ||
      version->second != spec.converter.version ||
      output->converter != spec.converter.name ||
      output->source != spec.source || output->files.size() != 1 ||
      output->files.front() != spec.path || output->unreferenced ||
      !output->alias_of.empty() || !MatchesAtlas(*output, *atlas)) {
    return std::unexpected(
        std::format("{}: invalid registration; run VS.Extract {} <dir>",
                    spec.id, spec.command));
  }
  auto bytes = DirectoryFileReader(root)(output->files.front());
  if (!bytes) {
    return std::unexpected("cannot read font " + output->files.front());
  }
  return std::move(*bytes);
}
}  // namespace VS::Content
