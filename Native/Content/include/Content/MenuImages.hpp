#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"

namespace VS::Content {

struct MenuImage {
  ConverterVersion converter;
  std::string_view id;
  std::string_view source;
  std::string_view stem;
  std::string_view display_name;
  ImageDepth depth;
  std::uint32_t width;
  std::uint32_t height;
  std::uint32_t palettes;
  ImageMaterial material;
};

inline constexpr MenuImage kMainMenuImage{
    .converter = kMenuBackgroundConverter,
    .id = "image.ui.menu-background",
    .source = "MENU/MENUBG.BIN",
    .stem = "menu-background",
    .display_name = "Main menu background",
    .depth = ImageDepth::kIndexed8,
    .width = 192,
    .height = 240,
    .palettes = 1,
    .material = {ZeroWord::kTransparent, SemiTransparency::kAdd},
};

inline constexpr MenuImage kAreaMapImage{
    .converter = kMenuBackgroundConverter,
    .id = "image.ui.area-map-background",
    .source = "MENU/MAPBG.BIN",
    .stem = "area-map-background",
    .display_name = "Area map background",
    .depth = ImageDepth::kIndexed8,
    .width = 320,
    .height = 240,
    .palettes = 1,
    .material = {ZeroWord::kTransparent, SemiTransparency::kAdd},
};

inline constexpr MenuImage kGameOverImage{
    .converter = kGameOverImageConverter,
    .id = "image.ui.game-over-choices",
    .source = "MENU/GAMEOVER.BIN",
    .stem = "game-over-choices",
    .display_name = "Game Over: Continue, Title and highlights",
    .depth = ImageDepth::kIndexed4,
    .width = 96,
    .height = 128,
    .palettes = 4,
    .material = {ZeroWord::kTransparent, SemiTransparency::kAverage},
};

inline constexpr std::string_view kGameOverPaletteSource = "MENU/MENU7.PRG";

[[nodiscard]] bool IsMenuImage(const NativeImage& image, const MenuImage& spec);

[[nodiscard]] std::expected<NativeImage, std::string> LoadMenuImage(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const MenuImage& spec);

[[nodiscard]] std::expected<NativeImage, std::string> LoadLiveMenuImage(
    const MenuImage& spec);

}  // namespace VS::Content
