#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Content/NativeImage.hpp"

namespace VS::Content {

inline constexpr std::size_t kHelpAssetHeaderBytes = 8;
inline constexpr std::size_t kHelpSpriteTileBytes = 128;
inline constexpr std::size_t kHelpClutBytes = 32;
inline constexpr std::uint32_t kHelpSpriteTileLimit = 768;
inline constexpr std::uint32_t kHelpClutLimit = 256;
inline constexpr std::size_t kHelpIllustrationAnimationHalfwords = 8;
inline constexpr std::size_t kHelpIllustrationFixedHalfwords = 15;

struct HelpIllustrationReference {
  std::size_t record_byte_offset = 0;
  std::array<std::int16_t, kHelpIllustrationAnimationHalfwords> animation{};
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t width = 0;
  std::int16_t height = 0;
  std::int16_t declared_tile_count = 0;
  std::int16_t source_color_count = 0;
  std::int16_t palette_index = 0;
  std::vector<std::uint16_t> tile_indices;

  bool operator==(const HelpIllustrationReference&) const = default;
};

struct HelpPageArtContext {
  std::uint32_t text_section_bytes = 0;
  std::uint32_t illustration_section_bytes = 0;
  std::vector<HelpIllustrationReference> illustrations;

  bool operator==(const HelpPageArtContext&) const = default;
};

struct HelpAsset {
  std::uint32_t sprite_tile_count = 0;
  std::uint32_t clut_count = 0;
  std::vector<std::byte> sprite_tile_bytes;
  std::vector<std::uint16_t> clut_words;

  bool operator==(const HelpAsset&) const = default;
};

// Decodes the bounded HF0 section that lists illustration records and their
// source tile, depth and palette references.
[[nodiscard]] std::expected<HelpPageArtContext, std::string>
DecodeHelpPageArtContext(std::span<const std::byte> bytes);

// Decodes HF1's header, packed tile bank and 16-colour CLUT bank exactly.
[[nodiscard]] std::expected<HelpAsset, std::string> DecodeHelpAsset(
    std::span<const std::byte> bytes);

// Checks every HF0 illustration reference against the paired HF1 asset.
[[nodiscard]] std::expected<void, std::string> ValidateHelpAssetContext(
    const HelpAsset& asset, const HelpPageArtContext& context);

}  // namespace VS::Content
