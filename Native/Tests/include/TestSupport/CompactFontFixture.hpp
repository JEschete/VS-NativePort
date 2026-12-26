#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>

#include "Content/CompactFont.hpp"
#include "Render/GameFontLive.hpp"

namespace VS::test_support {
struct StockFontSet {
  Content::CompactFont compact;
  Content::VariableFontAdvances advances;
};

inline const StockFontSet& StockFonts() {
  static const auto fonts = [] {
    const auto root = std::filesystem::path("Native") / "data";
    const auto manifest = Content::LoadConversionManifest(root);
    if (!manifest) throw std::runtime_error(manifest.error());
    if (!*manifest) throw std::runtime_error("missing font manifest");
    const auto asset = Content::LoadCompactFont(root, **manifest);
    if (!asset) throw std::runtime_error(asset.error());
    const auto advances = Content::LoadVariableFont(root, **manifest);
    if (!advances) throw std::runtime_error(advances.error());
    return StockFontSet{asset->metrics, *advances};
  }();
  return fonts;
}

inline const Content::CompactFont& StockCompactFont() {
  return StockFonts().compact;
}

inline Content::CompactFont FixedCompactFont(int advance = 6) {
  Content::CompactFont font;
  for (std::size_t i = 0; i < font.glyphs.size(); ++i) {
    const auto cell = static_cast<int>(i);
    font.glyphs.at(i) = {cell & ~1, 76 + (cell % 2) * 10, advance, 10, advance,
                         true};
  }
  return font;
}

struct CompactFontFixture {
  Content::CompactFont metrics = FixedCompactFont();
  Render::ScopedLiveCompactFont binding{metrics};
};

inline char StockCompactCharacter(std::uint32_t texture, std::uint32_t size) {
  const auto& cells = StockCompactFont().glyphs;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const auto& cell = cells.at(i);
    if (!cell.visible || cell.advance == 0) continue;
    const auto uv = static_cast<std::uint32_t>(cell.x | (cell.y << 8));
    const auto extent =
        static_cast<std::uint32_t>(cell.width | (cell.height << 16));
    if (texture == (uv | 0x37F60000U) && size == extent) {
      return static_cast<char>(i + ' ');
    }
  }
  throw std::runtime_error("unknown compact font sprite");
}
}  // namespace VS::test_support
