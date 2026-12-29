// Hand-maintained (tools/port/owned.csv).
// Native Manual panels, scroll fades and clipped page content.
#include "Menu/ManualPageLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Content/HelpPage.hpp"
#include "Core/Log.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Menu/ManualIllustrationLive.hpp"
#include "Menu/ManualPage.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/InterfaceArt.hpp"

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

Render::DrawCorner Corner(PagePoint point, PageColor color,
                          PageTexel texel = {}) {
  return {point.x,    point.y, color.red, color.green,
          color.blue, texel.u, texel.v};
}

class LivePrimitiveTarget final : public PagePrimitiveTarget {
 public:
  void DrawGradientQuad(std::int32_t slot, const GradientQuad& quad) override {
    auto& draw = Append(slot);
    draw.material = {.gouraud = true,
                     .solid_blend = Render::BlendMode::kAddQuarter,
                     .dither = true};
    for (std::size_t i = 0; i < kQuadCorners; ++i) {
      draw.corners.at(i) = Corner(quad.corners.at(i), quad.colors.at(i));
    }
  }
  void DrawTexturedQuad(std::int32_t slot, const TexturedQuad& quad) override {
    auto& draw = Append(slot);
    const bool backdrop = quad.image == PageImage::kBackdrop;
    draw.material = {.textured = true,
                     .semi_transparent = backdrop,
                     .raw_texture = !backdrop,
                     .dither = backdrop};
    if (backdrop) {
      const auto& texture = Framework::SessionWorkspace().backdrop;
      if (!texture) {
        valid_ = false;
        return;
      }
      draw.material.native_texture =
          Render::NativeTextureMaterial{texture, 0, Render::BlendMode::kAdd};
    } else {
      const auto* field = Render::LiveFieldText();
      if (!field) {
        valid_ = false;
        return;
      }
      draw.material.native_texture = field->Art().Material(
          Render::InterfaceSheet::kHud,
          quad.image == PageImage::kDimArrow
              ? Render::InterfacePalette::kStatus
              : Render::InterfacePalette::kStatusAlternate);
    }
    for (std::size_t i = 0; i < kQuadCorners; ++i) {
      draw.corners.at(i) =
          Corner(quad.corners.at(i), quad.color, quad.texels.at(i));
    }
  }
  void DrawTile(std::int32_t slot, const PageTile& tile) override {
    auto& draw = Append(slot);
    constexpr unsigned kGray = 0x010101;
    draw = Render::SolidRectangle(
        {tile.position.x, tile.position.y, tile.width, tile.height},
        tile.color.red * kGray);
    draw.material.semi_transparent = tile.semi_transparent;
    draw.material.solid_blend = Render::BlendMode::kSubtract;
  }
  void DrawGradientLine(std::int32_t slot, const GradientLine& line) override {
    auto& draw = Append(slot);
    // The control hints follow the compact page number at this depth.
    draw.material = {.gouraud = true,
                     .solid_blend = Render::BlendMode::kAverage,
                     .dither = false};
    draw.corner_count = Render::kFieldLineEndpoints;
    draw.corners = {Corner(line.from, line.from_color),
                    Corner(line.to, line.to_color)};
  }
  void DrawFlatQuad(std::int32_t slot, const FlatQuad& quad) override {
    auto& draw = Append(slot);
    draw.material = {.solid_blend = Render::BlendMode::kAverage,
                     .dither = false};
    for (std::size_t i = 0; i < kQuadCorners; ++i) {
      draw.corners.at(i) = Corner(quad.corners.at(i), quad.color);
    }
  }
  [[nodiscard]] bool Submit() const {
    return valid_ && Render::SubmitSceneOverlay(depth_, draws_);
  }

 private:
  Render::DrawPolygon& Append(std::int32_t depth) {
    if (!draws_.empty() && depth != depth_) valid_ = false;
    depth_ = depth;
    auto& draw = draws_.emplace_back();
    draw.corner_count = Render::kDrawQuadCorners;
    return draw;
  }
  std::vector<Render::DrawPolygon> draws_;
  std::int32_t depth_ = 0;
  bool valid_ = true;
};

template <typename Draw>
void DrawChecked(std::string_view refused, Draw draw) {
  LivePrimitiveTarget target;
  if (draw(target) == PageDrawResult::kRefused) {
    Refuse(refused);
  } else if (!target.Submit()) {
    Refuse("Manual panel needs bound art and a complete field layer");
  }
}

PageArrowState ArrowState() {
  return {.animation_state = pageArrowAnimState,
          .square_held =
              (VS::Input::LiveButtons().previous & VS::Input::Square) != 0};
}

class LiveContentTarget final : public PageContentTarget {
 public:
  LiveContentTarget(const Content::HelpPage& page,
                    std::span<BlinkState> illustration_blinks,
                    std::span<BlinkState> line_blinks,
                    std::int32_t scroll_position, const IllustrationArt& art)
      : page_(page),
        illustration_blinks_(illustration_blinks.begin(),
                             illustration_blinks.end()),
        line_blinks_(line_blinks.begin(), line_blinks.end()),
        scroll_position_(scroll_position),
        art_(art) {}

  void DrawDiagramLines(Render::ScreenRect clip) override {
    valid_ = LiveDrawDiagramLines(page_.diagram_lines, line_blinks_,
                                  scroll_position_, clip, draws_);
  }
  void DrawIllustration(std::size_t index, Render::ScreenRect clip) override {
    if (valid_) {
      valid_ = LiveDrawIllustration(page_.illustrations.at(index),
                                    illustration_blinks_.at(index),
                                    scroll_position_, art_, clip, draws_);
    }
  }
  void Submit(std::span<BlinkState> illustrations,
              std::span<BlinkState> lines) const {
    if (!valid_) return;
    if (!draws_.empty() &&
        !Render::SubmitSceneOverlay(kPageContentSlot, draws_)) {
      Refuse("Manual illustrations do not fit the field");
      return;
    }
    std::ranges::copy(illustration_blinks_, illustrations.begin());
    std::ranges::copy(line_blinks_, lines.begin());
  }

 private:
  const Content::HelpPage& page_;
  std::vector<BlinkState> illustration_blinks_;
  std::vector<BlinkState> line_blinks_;
  std::int32_t scroll_position_;
  const IllustrationArt& art_;
  std::vector<Render::DrawPolygon> draws_;
  bool valid_ = true;
};
}  // namespace

// decomp: MENUE.PRG drawContent (src/MENU/MENUE.PRG/494.c:581; was
// _drawContent)
void LiveDrawPageContent(const Content::HelpPage& page,
                         std::span<BlinkState> illustration_blinks,
                         std::span<BlinkState> line_blinks,
                         std::int32_t scroll_position,
                         const IllustrationArt& art) {
  if (illustration_blinks.size() != page.illustrations.size() ||
      line_blinks.size() != page.diagram_lines.size()) {
    Refuse("Manual page blinks do not match its illustrations and lines");
    return;
  }
  LiveContentTarget target(page, illustration_blinks, line_blinks,
                           scroll_position, art);
  DrawPageContent(page.illustrations.size(), target);
  target.Submit(illustration_blinks, line_blinks);
}

// decomp: MENUE.PRG setPageBg (src/MENU/MENUE.PRG/494.c:720; was _setPageBg)
void LiveDrawPageBackground(int x, int y, int w, int h, int color) {
  DrawChecked("Manual page background colour is outside its palette",
              [&](PagePrimitiveTarget& target) {
                return DrawPageBackground(
                    {.x = x, .y = y, .width = w, .height = h}, color, target);
              });
}

// decomp: MENUE.PRG fadeMenuUpper (src/MENU/MENUE.PRG/494.c:744; was
// _fadeMenuUpper)
void LiveDrawUpperScrollFade() {
  const PageArrowState arrow = ArrowState();
  DrawChecked("Manual upper scroll fade refused",
              [&](PagePrimitiveTarget& target) {
                DrawUpperScrollFade(arrow, target);
                return PageDrawResult::kDrawn;
              });
}

// decomp: MENUE.PRG fadeMenuLower (src/MENU/MENUE.PRG/494.c:795; was
// _fadeMenuLower)
void LiveDrawLowerScrollFade() {
  const PageArrowState arrow = ArrowState();
  DrawChecked("Manual lower scroll fade refused",
              [&](PagePrimitiveTarget& target) {
                DrawLowerScrollFade(arrow, target);
                return PageDrawResult::kDrawn;
              });
}

// decomp: MENUE.PRG drawPaginationArrow (src/MENU/MENUE.PRG/494.c:848; was
// _drawPaginationArrow)
void LiveDrawPageArrow(PageArrow arrow) {
  if (arrow != PageArrow::kUp && arrow != PageArrow::kDown) {
    Refuse("Manual page arrow type is unknown");
    return;
  }
  const PageArrowState state = ArrowState();
  DrawChecked("Manual page arrow refused", [&](PagePrimitiveTarget& target) {
    DrawPageArrow(arrow, state, target);
    return PageDrawResult::kDrawn;
  });
}

// decomp: MENUE.PRG drawControlsBg (src/MENU/MENUE.PRG/494.c:966; was
// _drawControlsBg)
void LiveDrawControlsBackground(int x, int y, int w, int h) {
  DrawChecked("Manual control hint box exceeds the line limit",
              [&](PagePrimitiveTarget& target) {
                return DrawControlsBackground(
                    {.x = x, .y = y, .width = w, .height = h}, target);
              });
}

std::uint64_t LivePageRefusalCount() { return refusals; }
}  // namespace VS::Menu::manual
