#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"

namespace VS::Content {
inline constexpr std::string_view kSystemArtSource = "BATTLE/SYSTEM.DAT";
inline constexpr std::string_view kLoadingArtSource = "SLUS_010.40";
inline constexpr std::uint32_t kCompactFontPaletteRow = 14;
inline constexpr std::uint32_t kSystemMenuPaletteRow = 12;
inline constexpr ImageMaterial kLoadingMaterial{
    .zero_word = ZeroWord::kBlack,
    .semi_transparency = SemiTransparency::kOff,
};

enum class SystemImage {
  kHud,
  kMenu,
  kInterfacePalette,
  kLeftGrid,
  kRightGrid,
  kEffects,
  kEffectPalette,
  kPrimaryFont,
  kSecondaryFont,
  kDebugFont,
  kLoading,
};

struct SystemImageSpec {
  SystemImage role;
  std::string_view id;
  std::string_view stem;
  std::string_view display_name;
  ImageDepth depth;
  std::uint32_t width;
  std::uint32_t height;
  std::uint32_t palettes;
};

[[nodiscard]] std::span<const SystemImageSpec> SystemImageSpecs(
    std::string_view source);
[[nodiscard]] std::size_t SystemImageCount(std::string_view source);
[[nodiscard]] std::optional<PreviewPalette> SystemImagePreview(
    SystemImage role);
[[nodiscard]] std::expected<NativeImage, std::string> LoadSystemImage(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const SystemImageSpec& spec);
[[nodiscard]] std::expected<NativeImage, std::string> LoadLiveSystemImage(
    SystemImage role);

struct BattleImages {
  std::array<NativeImage, static_cast<std::size_t>(SystemImage::kLoading)>
      images;
  [[nodiscard]] const NativeImage& Get(SystemImage role) const {
    return images.at(static_cast<std::size_t>(role));
  }
};

// Validate the entire set before replacing any part of the live interface.
[[nodiscard]] std::expected<BattleImages, std::string> LoadBattleImages(
    const std::filesystem::path& root, const ConversionManifest& manifest);
}  // namespace VS::Content
