// Hand-maintained (tools/port/owned.csv).
#include "Menu/ManualIllustrationLive.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/HelpPage.hpp"
#include "Core/Log.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Menu::manual {
namespace {
constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

class LiveIllustrationTarget final : public IllustrationTarget {
 public:
  LiveIllustrationTarget(const IllustrationArt& art, Render::ScreenRect clip,
                         std::vector<Render::DrawPolygon>& draws)
      : art_(art), clip_(clip), draws_(draws) {}

  void DrawTile(const IllustrationTile& tile) override {
    const auto sheet =
        art_.find(tile.four_bit ? Content::ImageDepth::kIndexed4
                                : Content::ImageDepth::kIndexed8);
    if (sheet == art_.end() || !sheet->second.texture) {
      valid_ = false;
      return;
    }
    const auto& image = sheet->second;
    const auto uv = image.tiles.find(tile.tile);
    const auto row = image.palettes.find(tile.palette);
    if (uv == image.tiles.end() || row == image.palettes.end()) {
      valid_ = false;
      return;
    }
    auto draw =
        Render::SolidRectangle({tile.x, tile.y, tile.width, tile.height}, 0);
    draw.material = {
        .textured = true,
        .raw_texture = true,
        .native_texture =
            Render::NativeTextureMaterial{image.texture, row->second},
        .dither = false};
    draw.clip = clip_;
    for (auto& corner : draw.corners) {
      corner.u =
          static_cast<std::uint16_t>(uv->second.u0 + (corner.x - tile.x));
      corner.v =
          static_cast<std::uint16_t>(uv->second.v0 + (corner.y - tile.y));
    }
    draws_.push_back(std::move(draw));
  }

  [[nodiscard]] bool Valid() const { return valid_; }

 private:
  const IllustrationArt& art_;
  Render::ScreenRect clip_;
  std::vector<Render::DrawPolygon>& draws_;
  bool valid_ = true;
};

class LiveDiagramLineTarget final : public DiagramLineTarget {
 public:
  LiveDiagramLineTarget(Render::ScreenRect clip,
                        std::vector<Render::DrawPolygon>& draws)
      : clip_(clip), draws_(draws) {}

  void DrawLine(const DiagramLine& line) override {
    draws_.push_back(
        {.material = {.solid_blend = Render::BlendMode::kAverage,
                      .dither = false},
         .corner_count = Render::kFieldLineEndpoints,
         .corners = {{{line.x0, line.y0, line.red, line.green, line.blue},
                      {line.x1, line.y1, line.red, line.green, line.blue}}},
         .clip = clip_});
  }

 private:
  Render::ScreenRect clip_;
  std::vector<Render::DrawPolygon>& draws_;
};
}  // namespace

std::expected<IllustrationArt, std::string> BindIllustrationArt(
    std::vector<Content::HelpAtlasAssets> atlases) {
  IllustrationArt art;
  for (auto& assets : atlases) {
    const auto& atlas = assets.atlas;
    if (auto valid = Content::ValidateHelpAtlasImage(atlas, assets.image);
        !valid) {
      return std::unexpected(valid.error());
    }
    auto [where, added] = art.try_emplace(atlas.depth);
    if (!added) return std::unexpected("Manual has duplicate atlas depth");
    auto& sheet = where->second;
    auto texture = Render::TextureInstance::Create(
        std::make_shared<Content::NativeImage>(std::move(assets.image.image)));
    if (!texture) return std::unexpected(texture.error());
    sheet.texture =
        std::make_shared<Render::TextureInstance>(*std::move(texture));
    for (const auto& tile : atlas.tiles) {
      if (!sheet.tiles.emplace(tile.source_index, tile.uv_rect).second) {
        return std::unexpected("Manual atlas repeats a tile");
      }
    }
    for (const auto& palette : atlas.palettes) {
      if (!sheet.palettes.emplace(palette.source_clut_start, palette.row)
               .second) {
        return std::unexpected("Manual atlas repeats a palette");
      }
    }
  }
  return art;
}

// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
bool LiveDrawIllustration(const Content::HelpPageSprite& sprite,
                          BlinkState& blink, std::int32_t scroll_position,
                          const IllustrationArt& art, Render::ScreenRect clip,
                          std::vector<Render::DrawPolygon>& draws) {
  LiveIllustrationTarget target(art, clip, draws);
  if (DrawIllustration(sprite, blink, scroll_position, target) ==
          DrawResult::kRefused ||
      !target.Valid()) {
    Refuse("Manual illustration lacks a tile or a palette");
    return false;
  }
  return true;
}

// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
bool LiveDrawDiagramLines(std::span<const Content::HelpPageLine> lines,
                          std::span<BlinkState> blinks,
                          std::int32_t scroll_position, Render::ScreenRect clip,
                          std::vector<Render::DrawPolygon>& draws) {
  LiveDiagramLineTarget target(clip, draws);
  if (DrawDiagramLines(lines, blinks, scroll_position, target) ==
      DrawResult::kRefused) {
    Refuse("Manual diagram lines and their blinks differ in number");
    return false;
  }
  return true;
}

std::uint64_t LiveIllustrationRefusalCount() { return refusals; }
}  // namespace VS::Menu::manual
