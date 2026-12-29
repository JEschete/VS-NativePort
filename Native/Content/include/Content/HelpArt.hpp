#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace VS::Content {
class DataStore;
struct HelpAtlasAssets;

[[nodiscard]] std::expected<std::vector<HelpAtlasAssets>, std::string>
LoadHelpAtlases(const DataStore& store, std::uint32_t topic);

// A manual topic's illustration art as the help pages upload it, built from
// the topic's native atlases (HelpAtlas.hpp) instead of its HF1 file. Each
// tile is the 4 x 16 halfwords of packed 4-bit or 8-bit texels the atlas
// holds for an HF1 tile index, and each CLUT the 16 colour words of an HF1
// CLUT index; the slot is that index, which the HF0 records name.
inline constexpr std::size_t kHelpArtTileHalfwords = 64;
inline constexpr std::size_t kHelpArtClutColors = 16;

struct HelpArtTile {
  std::uint32_t slot = 0;
  std::array<std::uint16_t, kHelpArtTileHalfwords> words{};

  bool operator==(const HelpArtTile&) const = default;
};

struct HelpArtClut {
  std::uint32_t slot = 0;
  std::array<std::uint16_t, kHelpArtClutColors> colors{};

  bool operator==(const HelpArtClut&) const = default;
};

// Tiles and CLUTs in ascending slot order, each slot once.
struct HelpArt {
  std::vector<HelpArtTile> tiles;
  std::vector<HelpArtClut> cluts;

  bool operator==(const HelpArt&) const = default;
};

// Packs one topic's validated atlases (one per depth). A slot that two
// atlases fill must hold the same words in both; otherwise nothing is packed.
[[nodiscard]] std::expected<HelpArt, std::string> PackHelpArt(
    std::span<const HelpAtlasAssets> atlases);

// Loads and packs the registered atlases of manual topic `topic` (1 to 14)
// after verifying that their conversions are current. A topic without art
// (the HF1 placeholders) has none registered and yields empty art. Data from
// a help atlas converter older than the native ids is refused.
[[nodiscard]] std::expected<HelpArt, std::string> LoadHelpArt(
    const DataStore& store, std::uint32_t topic);

}  // namespace VS::Content
