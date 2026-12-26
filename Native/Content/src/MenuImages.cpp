#include "Content/MenuImages.hpp"

#include <format>
#include <string>
#include <utility>

#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"

namespace VS::Content {

bool IsMenuImage(const NativeImage& image, const MenuImage& spec) {
  return image.depth == spec.depth && image.width == spec.width &&
         image.height == spec.height &&
         image.palettes.size() == spec.palettes &&
         image.PaletteEntries() == PaletteCapacity(spec.depth) &&
         ValidateImage(image).has_value();
}

std::expected<NativeImage, std::string> LoadMenuImage(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const MenuImage& spec) {
  const auto version = manifest.converters.find(spec.converter.name);
  const auto* output = manifest.Find(spec.id);
  if (version == manifest.converters.end() ||
      version->second != spec.converter.version || !output ||
      output->converter != spec.converter.name ||
      output->source != spec.source || !output->alias_of.empty() ||
      output->unreferenced) {
    return std::unexpected(std::format(
        "{}: invalid registration (run VS.Extract menu-images <dir>)",
        spec.id));
  }
  auto document = LoadConvertedImageById(root, manifest, spec.id);
  if (!document) return std::unexpected(document.error());
  const auto& sources = document->provenance.dependencies;
  if (spec.id == kGameOverImage.id) {
    if (output->dependencies.size() != 1 || sources.size() != 1 ||
        output->dependencies.front().source != kGameOverPaletteSource ||
        sources.front().source != kGameOverPaletteSource ||
        sources.front().source_sha256 !=
            output->dependencies.front().source_sha256) {
      return std::unexpected(
          "Game Over choices require the registered MENU7 palette source");
    }
  } else if (!sources.empty() || !output->dependencies.empty()) {
    return std::unexpected(
        std::format("{}: unexpected external palette source", spec.id));
  }
  auto& image = document->image;
  if (!IsMenuImage(image, spec) || document->material != spec.material) {
    return std::unexpected(
        std::format("{}: expected {}x{} indexed {}-bit pixels, {} full palette "
                    "rows and the menu material",
                    spec.id, spec.width, spec.height, BitsPerPixel(spec.depth),
                    spec.palettes));
  }
  return std::move(image);
}

std::expected<NativeImage, std::string> LoadLiveMenuImage(
    const MenuImage& spec) {
  const auto* store = DataStore::Get();
  if (!store || !store->Conversions()) {
    return std::unexpected(
        std::format("{} requires an open image catalog", spec.id));
  }
  return LoadMenuImage(store->Root(), *store->Conversions(), spec);
}

}  // namespace VS::Content
