#include "Content/SystemImages.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"

namespace VS::Content {
namespace {
using enum SystemImage;
using enum ImageDepth;
constexpr std::array kBattleImages{
    SystemImageSpec{kHud, "image.system.hud", "hud",
                    "Battle HUD and compact font", kIndexed4, 256, 224, 1},
    SystemImageSpec{kMenu, "image.system.menu", "menu", "Battle menu artwork",
                    kIndexed4, 256, 240, 1},
    SystemImageSpec{kInterfacePalette, "image.system.interface-palette",
                    "interface-palette", "Interface palette", kDirect16, 128, 1,
                    0},
    SystemImageSpec{kLeftGrid, "image.system.left-grid", "left-grid",
                    "Left grid", kIndexed4, 128, 128, 1},
    SystemImageSpec{kRightGrid, "image.system.right-grid", "right-grid",
                    "Right grid", kIndexed4, 128, 128, 1},
    SystemImageSpec{kEffects, "image.system.effects", "effects",
                    "Resident battle effects", kIndexed4, 256, 256, 1},
    SystemImageSpec{kEffectPalette, "image.system.effect-palette",
                    "effect-palette", "Resident effect palette", kDirect16, 256,
                    1, 0},
    SystemImageSpec{kPrimaryFont, "image.system.primary-font", "primary-font",
                    "Primary interface font", kIndexed4, 256, 220, 16},
    SystemImageSpec{kSecondaryFont, "image.system.secondary-font",
                    "secondary-font", "Secondary interface font", kIndexed4,
                    256, 220, 16},
    SystemImageSpec{kDebugFont, "image.system.debug-font", "debug-font",
                    "Debug font", kIndexed4, 256, 154, 16},
};
constexpr std::array kLoadingArt{
    SystemImageSpec{kLoading, "image.ui.loading", "loading", "Now Loading",
                    kDirect16, 126, 20, 0},
};
static_assert(kBattleImages.size() == static_cast<std::size_t>(kLoading));
}  // namespace

std::span<const SystemImageSpec> SystemImageSpecs(std::string_view source) {
  if (source == kSystemArtSource) return kBattleImages;
  if (source == kLoadingArtSource) return kLoadingArt;
  return {};
}

std::size_t SystemImageCount(std::string_view source) {
  return SystemImageSpecs(source).size();
}

std::optional<PreviewPalette> SystemImagePreview(SystemImage role) {
  switch (role) {
    case kHud:
      return PreviewPalette{"image.system.primary-font", kCompactFontPaletteRow,
                            0};
    case kMenu:
      return PreviewPalette{"image.system.secondary-font",
                            kSystemMenuPaletteRow, 0};
    case kLeftGrid:
    case kRightGrid:
      return PreviewPalette{"image.system.interface-palette", 0, 0};
    case kEffects:
      return PreviewPalette{"image.system.effect-palette", 0, 0};
    default:
      return std::nullopt;
  }
}

std::expected<NativeImage, std::string> LoadSystemImage(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const SystemImageSpec& spec) {
  const auto source =
      spec.role == kLoading ? kLoadingArtSource : kSystemArtSource;
  const auto version = manifest.converters.find(kSystemImageConverter.name);
  const auto* output = manifest.Find(spec.id);
  if (version == manifest.converters.end() ||
      version->second != kSystemImageConverter.version || !output ||
      output->source != source ||
      output->converter != kSystemImageConverter.name ||
      !output->dependencies.empty() || !output->alias_of.empty() ||
      output->unreferenced) {
    return std::unexpected(std::format(
        "{}: invalid registration (run VS.Extract system-images <dir>)",
        spec.id));
  }
  auto document = LoadConvertedImageById(root, manifest, spec.id);
  if (!document) return std::unexpected(document.error());
  auto& image = document->image;
  if (image.depth != spec.depth || image.width != spec.width ||
      image.height != spec.height || image.palettes.size() != spec.palettes ||
      image.PaletteEntries() != PaletteCapacity(spec.depth) ||
      !document->provenance.dependencies.empty() ||
      document->provenance.preview_palette != SystemImagePreview(spec.role) ||
      (spec.role == kLoading && document->material != kLoadingMaterial)) {
    return std::unexpected(std::format(
        "{}: expected {}x{} at {} bits with {} palette rows", spec.id,
        spec.width, spec.height, BitsPerPixel(spec.depth), spec.palettes));
  }
  return std::move(image);
}

std::expected<NativeImage, std::string> LoadLiveSystemImage(SystemImage role) {
  const auto* store = DataStore::Get();
  if (!store || !store->Conversions()) {
    return std::unexpected("system art requires an open image catalog");
  }
  const auto specs =
      SystemImageSpecs(role == kLoading ? kLoadingArtSource : kSystemArtSource);
  const auto spec = std::ranges::find(specs, role, &SystemImageSpec::role);
  if (spec == specs.end()) return std::unexpected("unknown system image");
  return LoadSystemImage(store->Root(), *store->Conversions(), *spec);
}

std::expected<BattleImages, std::string> LoadBattleImages(
    const std::filesystem::path& root, const ConversionManifest& manifest) {
  BattleImages result;
  for (const auto& spec : kBattleImages) {
    auto image = LoadSystemImage(root, manifest, spec);
    if (!image) return std::unexpected(image.error());
    result.images.at(static_cast<std::size_t>(spec.role)) = std::move(*image);
  }
  return result;
}
}  // namespace VS::Content
