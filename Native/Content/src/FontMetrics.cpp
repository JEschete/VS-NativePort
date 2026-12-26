#include "Content/FontMetrics.hpp"

#include <format>
#include <string>
#include <utility>

#include "Content/ImageFiles.hpp"
#include "Content/SystemImages.hpp"

namespace VS::Content {
std::expected<std::vector<std::byte>, std::string> ReadFontMetrics(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const FontMetricsSpec& spec) {
  const auto* output = manifest.Find(spec.id);
  const auto* atlas = manifest.Find(spec.image);
  const auto version = manifest.converters.find(spec.converter.name);
  const auto images = manifest.converters.find(kSystemImageConverter.name);
  if (!atlas || images == manifest.converters.end() ||
      images->second != kSystemImageConverter.version ||
      atlas->source != kSystemArtSource ||
      atlas->converter != kSystemImageConverter.name || atlas->unreferenced ||
      !atlas->alias_of.empty()) {
    return std::unexpected(std::format(
        "{}: invalid font atlas; run VS.Extract system-images <dir>", spec.id));
  }
  if (!output || version == manifest.converters.end() ||
      version->second != spec.converter.version ||
      output->converter != spec.converter.name ||
      output->source != kFontMetricsSource || output->files.size() != 1 ||
      output->files.front() != spec.path || output->unreferenced ||
      !output->alias_of.empty() || output->dependencies.size() != 1 ||
      output->dependencies.front().source != kSystemArtSource ||
      output->dependencies.front().source_sha256 != atlas->source_sha256) {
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
