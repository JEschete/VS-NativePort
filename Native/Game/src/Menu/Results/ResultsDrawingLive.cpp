// Hand-maintained (tools/port/owned.csv).
// Binds the typed results draws (ResultsDrawing.cpp) to the results atlas
// (kDisMap) and the native field.
#include "Menu/Results/ResultsDrawingLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Core/Log.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawing.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Images.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureRegionDraw.hpp"
#include "Render/TextureRegionDrawLive.hpp"
#include "Render/UiTexturedQuads.hpp"

namespace VS::Menu::Results {
namespace {

std::uint64_t refusals = 0;

void Refuse(const char* what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.results",
                      "Results drawing refused: {} ({} refusals)", what,
                      refusals);
  }
}

class LiveResultsTarget final : public ResultsDrawTarget {
 public:
  bool DrawQuad(const Render::UiTexturedQuad& quad) override {
    if (!quad.raw_texture) return Render::SubmitRegion(quad);
    const auto* field = Render::LiveFieldText();
    if (!field) return false;
    const auto& icon = kPromptButtonTexture;
    constexpr auto kUv = static_cast<std::uint16_t>(
        kPromptButtonTexture.u | (kPromptButtonTexture.v << 8));
    auto draw = field->Art().Rectangle(
        {.palette = Render::InterfacePalette::kBadge, .uv = kUv},
        {quad.top_left.x, quad.top_left.y, icon.width, icon.height});
    draw.material.raw_texture = true;
    return Render::SubmitSceneOverlay(Render::kResultLayer,
                                      std::span(&draw, 1));
  }

  void DrawText(std::string_view text, std::int32_t xy,
                std::uint32_t color) override {
    const auto* field = Render::LiveFieldText();
    const auto* font = Render::LiveCompactFont();
    if (!field || !font ||
        !Render::SubmitCompactText(field->Art(),
                                   Render::OverlayLayer::kMenuFront, *font,
                                   text, xy, color)) {
      Refuse("no field layer for prompt text");
    }
  }
};

void Report(ResultsDrawResult result) {
  if (result == ResultsDrawResult::kInvalidTexture) {
    Refuse("texture index outside the atlas");
  } else if (result == ResultsDrawResult::kFull) {
    Refuse("no bound image or field capacity");
  }
}
}  // namespace

const std::array<Render::TextureRegion, kResultsAtlasEntries>&
LiveResultsAtlas() noexcept {
  return kDisMap;
}

// decomp: MENUF.PRG renderTextureFadeIn (src/MENU/MENUF.PRG/3B8.c:1889; was
// _renderTextureFadeIn).
void LiveDrawFadingTexture(int x, int y, int texture_index, int brightness) {
  const auto& atlas = LiveResultsAtlas();
  LiveResultsTarget target;
  Report(DrawFadingTexture(atlas, x, y, texture_index, brightness, target));
}

// decomp: MENUF.PRG renderTextureFadeInClut (src/MENU/MENUF.PRG/3B8.c:1926; was
// _renderTextureFadeInClut).
void LiveDrawFadingTextureClut(int x, int y, int texture_index, int brightness,
                               int clut) {
  const auto& atlas = LiveResultsAtlas();
  LiveResultsTarget target;
  Report(DrawFadingTextureClut(atlas, x, y, texture_index, brightness, clut,
                               target));
}

// decomp: MENUF.PRG renderTime (src/MENU/MENUF.PRG/3B8.c:1963; was
// _renderTime).
void LiveDrawTime(int x, int y, int timer, int time, int is_new_record) {
  const auto& atlas = LiveResultsAtlas();
  LiveResultsTarget target;
  Report(DrawTime(atlas, x, y, timer, time, is_new_record != 0, target));
}

// decomp: MENUF.PRG renderPressButtonPrompt (src/MENU/MENUF.PRG/3B8.c:2128; was
// _renderPressButtonPrompt).
void LiveDrawPressButtonPrompt(int x, int y, int slide_timer,
                               int bounce_timer) {
  LiveResultsTarget target;
  Report(DrawPressButtonPrompt(x, y, slide_timer, bounce_timer, target));
}
}  // namespace VS::Menu::Results
