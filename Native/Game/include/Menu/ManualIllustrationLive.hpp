#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/HelpAtlas.hpp"
#include "Render/DrawPolygon.hpp"

namespace VS::Content {
struct HelpPageLine;
struct HelpPageSprite;
}  // namespace VS::Content

namespace VS::Menu::manual {
struct BlinkState;

struct IllustrationSheet {
  std::shared_ptr<const Render::TextureInstance> texture;
  std::map<std::uint32_t, Content::HelpAtlasUvRect> tiles;
  std::map<std::uint32_t, std::uint32_t> palettes;
};

using IllustrationArt = std::map<Content::ImageDepth, IllustrationSheet>;

[[nodiscard]] std::expected<IllustrationArt, std::string> BindIllustrationArt(
    std::vector<Content::HelpAtlasAssets> atlases);

// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
[[nodiscard]] bool LiveDrawIllustration(
    const Content::HelpPageSprite& sprite, BlinkState& blink,
    std::int32_t scroll_position, const IllustrationArt& art,
    Render::ScreenRect clip, std::vector<Render::DrawPolygon>& draws);
// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
[[nodiscard]] bool LiveDrawDiagramLines(
    std::span<const Content::HelpPageLine> lines, std::span<BlinkState> blinks,
    std::int32_t scroll_position, Render::ScreenRect clip,
    std::vector<Render::DrawPolygon>& draws);
// Refusals logged since start-up.
[[nodiscard]] std::uint64_t LiveIllustrationRefusalCount();
}  // namespace VS::Menu::manual
