#include "Battle/FloatingLabelRenderingLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>

#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelQueue.hpp"
#include "Battle/FloatingLabelRendering.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Diagnostics.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFont.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"

namespace VS::Battle {
namespace {
constexpr std::size_t kLabelBytes = 24;
constexpr std::uint32_t kHalfMask = 0xFFFF;
constexpr int kHalfShift = 16;
constexpr std::uint8_t kFirstValueCaption = 3;
constexpr std::size_t kValueCaptionCount = 6;
constexpr std::size_t kLockedHeightSteps = 5;
constexpr std::size_t kLockedPieceCount = 4;
constexpr std::string_view kBattleModule = "BATTLE/BATTLE.PRG";
static_assert(sizeof(VS::Battle::FloatingLabel) == kLabelBytes);

[[noreturn]] void Refuse(const char* reason) {
  VS::Core::Errorf("battle.labels.render", "%s", reason);
  std::abort();
}

void RequireDataOwner(const void* owner, std::size_t bytes) {
  for (const auto& entry : VS::Content::ModuleDataEntries()) {
    if (entry.target == owner && entry.module != nullptr &&
        entry.module == kBattleModule && entry.size >= bytes &&
        entry.capacity >= entry.size) {
      return;
    }
  }
  Refuse("Floating-label atlas has no bounded BATTLE data owner");
}

void RequireCaptionOwner() {
  for (const auto& entry : VS::Content::ModuleSymbols()) {
    if (entry.target == kLabelCaptionRects.data() && entry.module != nullptr &&
        entry.module == kBattleModule &&
        entry.size >= sizeof(kLabelCaptionRects)) {
      return;
    }
  }
  Refuse("Floating-label caption atlas has no current bounded symbol owner");
}

FloatingLabelAppearance Appearance(const VS::Battle::FloatingLabel* label) {
  if (VS::Battle::floatingLabels != nullptr && label != nullptr) {
    for (const auto& current : *VS::Battle::floatingLabels) {
      if (&current == label) {
        return {.elapsed_frames = current.frame,
                .value = current.value,
                .raw_mode = current.color_flags,
                .text_length = current.text_length};
      }
    }
  }
  Refuse("Floating-label presentation is outside the current32-record owner");
}

const Render::InterfaceArt& Artwork() {
  const auto* field = Render::LiveFieldText();
  if (!field) Refuse("Floating label requires an active field scene");
  return field->Art();
}

class LiveLabelRenderWorld final : public FloatingLabelRenderWorld {
 public:
  std::optional<FloatingLabelAtlasRect> ValueCaption(
      std::uint8_t raw_mode) override {
    const auto index =
        static_cast<std::uint32_t>(raw_mode) - kFirstValueCaption;
    if (index >= kValueCaptionCount) return std::nullopt;
    RequireDataOwner(VS::Battle::valueCaptionRects.data(),
                     kValueCaptionCount * sizeof(int));
    const auto rectangle = std::span(VS::Battle::valueCaptionRects)[index];
    if (rectangle < 0 ||
        static_cast<std::size_t>(rectangle) >= kLabelCaptionRects.size()) {
      return std::nullopt;
    }
    RequireCaptionOwner();
    return kLabelCaptionRects.at(static_cast<std::size_t>(rectangle));
  }
  std::optional<std::int16_t> LockedHalfHeight(std::int32_t step) override {
    if (step < 0 || static_cast<std::size_t>(step) >= kLockedHeightSteps) {
      return std::nullopt;
    }
    RequireDataOwner(
        VS::Battle::lockedLabelHalfHeights.data(),
        kLockedHeightSteps * sizeof(VS::Battle::lockedLabelHalfHeights[0]));
    return std::span(
        VS::Battle::lockedLabelHalfHeights)[static_cast<std::size_t>(step)];
  }
  std::optional<FloatingLabelAtlasRect> LockedPiece(
      std::size_t piece) override {
    if (piece >= kLockedPieceCount) return std::nullopt;
    RequireDataOwner(VS::Battle::lockedLabelPieces.data(),
                     kLockedPieceCount * sizeof(FloatingLabelAtlasRect));
    return lockedLabelPieces.at(piece);
  }
  bool DrawQuad(const FloatingLabelQuad& quad) override {
    return DrawLiveFloatingLabelQuad(quad,
                                     Render::OverlayLayer::kFloatingLabel);
  }
  bool DrawText(std::string_view text, FloatingLabelScreenPoint origin,
                std::uint32_t color, float scale) override {
    const auto* font = Render::LiveCompactFont();
    if (!font) Refuse("Floating-label compact font is not bound");
    const auto position = static_cast<std::int32_t>(
        (static_cast<std::uint32_t>(origin.x) & kHalfMask) |
        (static_cast<std::uint32_t>(origin.y) << kHalfShift));
    return Render::SubmitCompactText(Artwork(),
                                     Render::OverlayLayer::kHudNumber, *font,
                                     text, position, color, scale);
  }
};
}  // namespace

bool DrawLiveFloatingLabelQuad(const FloatingLabelQuad& quad,
                               Render::OverlayLayer layer) {
  const auto& source = quad.texture;
  const auto right = static_cast<std::uint8_t>(source.u + source.width);
  const auto bottom = static_cast<std::uint8_t>(source.v + source.height);
  const auto tint = quad.tint.value_or(Render::QuadColor{});
  const auto vertex = [&](std::int16_t x, std::int16_t y, std::uint8_t u,
                          std::uint8_t v) {
    return Render::DrawCorner{x, y, tint.r, tint.g, tint.b, u, v};
  };
  const auto& a = quad.top_left;
  const auto& b = quad.bottom_right;
  Render::DrawPolygon draw{
      .material = {.textured = true,
                   .semi_transparent = quad.translucent,
                   .raw_texture = quad.raw_texture,
                   .native_texture = Artwork().Material(
                       source.sheet, source.palette, source.blend),
                   .dither = false},
      .corner_count = Render::kDrawQuadCorners,
      .corners = {vertex(a.x, a.y, source.u, source.v),
                  vertex(b.x, a.y, right, source.v),
                  vertex(a.x, b.y, source.u, bottom),
                  vertex(b.x, b.y, right, bottom)}};
  return Render::SubmitFieldOverlay(layer, std::span(&draw, 1));
}

FloatingLabelRenderWorld& LiveFloatingLabelRenderer() {
  static LiveLabelRenderWorld world;
  return world;
}

// decomp: F00723 func_80094E18 (src/BATTLE/BATTLE.PRG/2842C.c:2138).
int DrawLiveValueLabelCaption(int x, int y, VS::Battle::FloatingLabel* label) {
  const auto appearance = Appearance(label);
  LiveLabelRenderWorld world;
  const auto width = DrawValueLabelCaption(world, {x, y}, appearance);
  if (!width) {
    Refuse("Floating value caption has no valid selected atlas entry");
  }
  return width.value();
}

// decomp: F00724 func_8009506C (src/BATTLE/BATTLE.PRG/2842C.c:2167).
void DrawLiveLockedFloatingLabel(int x, int y,
                                 VS::Battle::FloatingLabel* label) {
  const auto appearance = Appearance(label);
  LiveLabelRenderWorld world;
  if (!DrawLockedFloatingLabel(world, {x, y}, appearance)) {
    Refuse("Locked label has an out-of-owner animation step or atlas piece");
  }
}

// decomp: F00726 func_800957D0 (src/BATTLE/BATTLE.PRG/2842C.c:2312).
void DrawLiveStatusRemovalMarker(int x, int y, int animation_step) {
  LiveLabelRenderWorld world;
  if (!DrawStatusRemovalMarker(world, {x, y}, animation_step)) {
    Refuse("Status-removal marker could not reach its render target");
  }
}

// decomp: F00727 func_800958A4 (src/BATTLE/BATTLE.PRG/2842C.c:2332).
void DrawLiveAbilityTimingResult(int x, int y,
                                 VS::Battle::FloatingLabel* label) {
  const auto appearance = Appearance(label);
  LiveLabelRenderWorld world;
  if (!DrawAbilityTimingResult(world, {x, y}, appearance)) {
    Refuse("Ability timing result has an out-of-owner frame or phrase index");
  }
}

// decomp: F00728 func_80095A4C (src/BATTLE/BATTLE.PRG/2842C.c:2359).
void DrawLiveChainCount(int x, int y, VS::Battle::FloatingLabel* label) {
  const auto appearance = Appearance(label);
  LiveLabelRenderWorld world;
  if (!DrawChainCount(world, {x, y}, appearance)) {
    Refuse("Chain label has an out-of-owner frame or formatted text");
  }
}

void DrawLiveGearNotice(int frame, std::string_view name,
                        std::string_view details) {
  constexpr int kLeft = 12, kTop = 56;
  LiveLabelRenderWorld world;
  if (!DrawGearNotice(world, {kLeft - Render::LiveFieldSide(), kTop}, frame,
                      name, details)) {
    Refuse("Could not draw gear label");
  }
}

// decomp: F00741 func_800970BC (src/BATTLE/BATTLE.PRG/2842C.c:2864).
void DrawLiveAbilityTimingCue() {
  const FloatingLabelScreenPoint origin{
      VS::Battle::abilityTimingCuePosition.vx,
      VS::Battle::abilityTimingCuePosition.vy};
  LiveLabelRenderWorld world;
  if (!DrawAbilityTimingCue(world, origin)) {
    Refuse("Ability timing cue could not reach its render target");
  }
}
}  // namespace VS::Battle
