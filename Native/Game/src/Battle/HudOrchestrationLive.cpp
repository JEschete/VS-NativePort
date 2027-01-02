// Hand-maintained (tools/port/owned.csv).
#include "Battle/HudOrchestrationLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudLayout.hpp"
#include "Battle/HudOrchestration.hpp"
#include "Battle/HudRenderingLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Items/GearShortcuts.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBox.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFont.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

namespace VS::Battle {
namespace {
constexpr std::size_t kQueuedHudSprites = 32;
constexpr std::size_t kHudLimbLayouts = kHudDisplayedLimbs * 2;
constexpr std::size_t kHudLimbColors = 5;
constexpr std::size_t kShortcutClosingSteps = 12;
constexpr std::size_t kShortcutRowSteps = 20;
constexpr std::size_t kLimbCoveringTextBox = 7;
using Render::OverlayLayer;
constexpr std::uint32_t kLimbPalette = 0x37F4;
constexpr int kTimerPosition = 0xC80080;
constexpr int kRiskMaximum = 100;
constexpr std::size_t kTimerCharacters = 8;
constexpr int kCoordinateShift = 16;

[[noreturn]] void Refuse(const char* message) {
  VS::Core::Errorf("battle.hud", "%s", message);
  std::abort();
}

const Render::InterfaceArt& Artwork() {
  const auto* field = Render::LiveFieldText();
  if (!field) Refuse("HUD presentation requires an active field scene");
  return field->Art();
}

bool DrawText(std::string_view text, std::int32_t position,
              OverlayLayer layer) {
  const auto* font = Render::LiveCompactFont();
  if (!font) Refuse("HUD compact font is not bound");
  if (!Render::SubmitCompactText(Artwork(), layer, *font, text, position,
                                 Render::kCompactTextGray)) {
    Refuse("HUD text refused by the field scene");
  }
  return true;
}

class LiveHudSpriteConsumer final : public HudSpriteConsumer {
 public:
  void Bind(OverlayLayer layer, const Render::InterfaceSprite& sprite,
            std::optional<HudItem> item) {
    layer_ = layer;
    sprite_ = sprite;
    item_ = item;
  }
  void SetColor(std::uint32_t color) override { tint_ = color; }
  void SetTexture(Render::InterfaceSample texture) override {
    auto draw = Artwork().Sprite(texture, sprite_);
    if (tint_) Render::TintRectangle(draw, *tint_);
    index_ = Render::FieldDrawCount();
    if (!Render::SubmitFieldOverlay(layer_, std::array{draw})) {
      Refuse("HUD sprite refused by the field scene");
    }
    if (item_) LiveHudEditor().Place(*item_, *index_);
  }
  void ModulateColor(std::int32_t delta) override {
    const auto modulate = [delta](Render::DrawPolygon& draw) {
      const auto& tint = draw.corners.front();
      constexpr unsigned kGreenShift = 8;
      const auto color = tint.red | (std::uint32_t{tint.green} << kGreenShift) |
                         (std::uint32_t{tint.blue} << kCoordinateShift);
      Render::TintRectangle(draw, color + static_cast<std::uint32_t>(delta));
    };
    if (!index_ || !Render::ModifyFieldDraws(*index_, *index_ + 1, modulate)) {
      Refuse("HUD modulation requires a submitted sprite");
    }
  }

 private:
  OverlayLayer layer_ = OverlayLayer::kHudStatus;
  std::optional<HudItem> item_;
  Render::InterfaceSprite sprite_{};
  std::optional<std::uint32_t> tint_;
  std::optional<std::size_t> index_;
};

class LiveHudOrchestrationWorld final : public HudOrchestrationWorld {
 public:
  explicit LiveHudOrchestrationWorld(bool capture_actor) {
    if (capture_actor) {
      if (VS::Battle::characterState == nullptr ||
          VS::Battle::characterState->stats == nullptr) {
        Refuse("Battle HUD requires its current actor and stats");
      }
      stats_ = VS::Battle::characterState->stats;
    }
  }

  HudPresentationState Presentation() override {
    return {.commands = ReadLiveHudState(),
            .slide = VS::Battle::hudSlideOffset,
            .shortcut_step = VS::Battle::shortcutHudAnimationStep,
            .indicator_step =
                static_cast<std::uint8_t>(VS::Battle::battleModeIndicatorStep),
            .status_icons_hidden =
                static_cast<std::uint8_t>(VS::Battle::hudStatusIconsHidden),
            .indicator_phase = VS::Battle::battleModeIndicatorWobble,
            .carousel = VS::Battle::statusIconCarousel.bytes};
  }
  void SetShortcutRequest(std::uint8_t command) override {
    VS::Battle::shortcutHudRequested = static_cast<char>(command);
  }
  void SetShortcutStep(std::uint8_t step) override {
    VS::Battle::shortcutHudAnimationStep = step;
  }
  void SetIndicatorStep(std::uint8_t step) override {
    VS::Battle::battleModeIndicatorStep = static_cast<char>(step);
  }
  void SetIndicatorPhase(std::uint16_t phase) override {
    VS::Battle::battleModeIndicatorWobble = phase;
  }
  void SetSlide(std::int32_t slide) override {
    VS::Battle::hudSlideOffset = slide;
  }
  void SetCarousel(std::size_t slot, std::uint8_t icon) override {
    if (slot >= std::size(VS::Battle::statusIconCarousel.bytes)) {
      Refuse("Status carousel slot is outside its owner");
    }
    std::span(VS::Battle::statusIconCarousel.bytes)[slot] = icon;
  }
  std::optional<std::uint8_t> ClosingShortcutStep(std::uint8_t step) override {
    const auto steps = std::span(VS::Menu::Framework::animationIndices)
                           .first<kShortcutClosingSteps>();
    if (step >= steps.size()) return std::nullopt;
    return static_cast<std::uint8_t>(steps[step]);
  }
  std::optional<std::uint8_t> ShortcutDisplacement(std::uint8_t step) override {
    const auto steps = std::span(VS::Menu::Framework::rowAnimationSteps)
                           .first<kShortcutRowSteps>();
    if (step >= steps.size()) return std::nullopt;
    return static_cast<std::uint8_t>(steps[step]);
  }
  std::optional<HudShortcutTone> ShortcutTone(int shortcut) override {
    return static_cast<HudShortcutTone>(LiveShortcutIconBrightness(shortcut));
  }
  std::optional<HudPoint> ShortcutMarkerPosition(HudShortcutRow row,
                                                 std::size_t slot) override {
    if (slot >= kHudShortcutRowSize) return std::nullopt;
    const std::span<const std::uint8_t> positions =
        row == HudShortcutRow::kAbilities
            ? std::span(VS::Battle::secondShortcutMarkerPositions)
                  .first<kHudShortcutRowSize * 2>()
            : std::span(VS::Battle::firstShortcutMarkerPositions)
                  .first<kHudShortcutRowSize * 2>();
    return HudPoint{.x = positions[slot],
                    .y = positions[slot + kHudShortcutRowSize]};
  }
  std::optional<HudElementGeometry> ShortcutIconGeometry(
      HudShortcutRow row, std::size_t slot) override {
    if (slot >= kHudShortcutRowSize) return std::nullopt;
    const std::span<const std::uint8_t> positions =
        row == HudShortcutRow::kAbilities
            ? std::span(VS::Battle::secondShortcutIconPositions)
                  .first<kHudShortcutRowSize * 2>()
            : std::span(VS::Battle::firstShortcutIconPositions)
                  .first<kHudShortcutRowSize * 2>();
    const std::span<const int> sizes =
        row == HudShortcutRow::kAbilities
            ? std::span(VS::Battle::secondShortcutIconSizes)
                  .first<kHudShortcutRowSize>()
            : std::span(VS::Battle::firstShortcutIconSizes)
                  .first<kHudShortcutRowSize>();
    return HudElementGeometry{
        .position = positions[slot] |
                    (positions[slot + kHudShortcutRowSize] << kCoordinateShift),
        .size = sizes[slot]};
  }
  std::optional<std::uint16_t> ShortcutIconTexture(HudShortcutRow row,
                                                   std::size_t slot) override {
    if (slot >= kHudShortcutRowSize) return std::nullopt;
    return row == HudShortcutRow::kAbilities
               ? std::span(VS::Battle::secondShortcutIconTexCoords)
                     .first<kHudShortcutRowSize>()[slot]
               : std::span(VS::Battle::firstShortcutIconTexCoords)
                     .first<kHudShortcutRowSize>()[slot];
  }
  std::optional<std::int32_t> ShortcutDigitPosition(
      std::size_t digit) override {
    if (digit >= kHudShortcutRowSize) return std::nullopt;
    return std::span(VS::Battle::firstShortcutDigitOffsets)
        .first<kHudShortcutRowSize>()[digit];
  }
  bool DrawShortcutMarker(std::int32_t position,
                          HudShortcutTone tone) override {
    DrawLiveShortcutButtonMarker(position, static_cast<int>(tone));
    return true;
  }
  HudSpriteConsumer* QueueSprite(
      HudPresentationLayer layer,
      const Render::InterfaceSprite& sprite) override {
    OverlayLayer destination;
    std::optional<HudItem> item;
    switch (layer) {
      case HudPresentationLayer::kShortcut:
        destination = OverlayLayer::kShortcut;
        break;
      case HudPresentationLayer::kIndicator:
        destination = OverlayLayer::kHudGauge;
        item = HudItem::kBattle;
        break;
      case HudPresentationLayer::kLimbs:
        destination = OverlayLayer::kHudStatus;
        item = HudItem::kBody;
        break;
      case HudPresentationLayer::kStatusCount:
        destination = OverlayLayer::kHudCounter;
        item = HudItem::kBuffs;
        break;
      default:
        Refuse("unknown HUD presentation layer");
    }
    if (used_sprites_ >= sprites_.size()) Refuse("HUD sprite limit exceeded");
    auto& consumer = sprites_.at(used_sprites_++);
    consumer.Bind(destination, sprite, item);
    return &consumer;
  }
  void DrawShortcutPanel() override { DrawLiveShortcutHud(); }
  std::int32_t Sine(std::uint16_t phase) override {
    return Core::Math::Sine(phase);
  }
  std::int32_t TickSpeed() override { return VS::State::tickSpeed; }
  bool LimbDisplayAllowed() override {
    const auto& box = std::span(VS::Menu::textBoxes)[kLimbCoveringTextBox];
    return !ReadLiveHudState().SuppressesLimbDisplay() &&
           (LiveHudEditor().View() == HudView::kOptions || box.state == 0 ||
            box.state != static_cast<std::uint8_t>(box.open_duration) + 1);
  }
  std::optional<HudElementGeometry> LimbGeometry(std::size_t layout) override {
    if (layout >= kHudLimbLayouts) return std::nullopt;
    return HudElementGeometry{
        .position = std::span(VS::Battle::limbDisplaySpriteOffsets)
                        .first<kHudLimbLayouts>()[layout],
        .size = std::span(VS::Battle::limbDisplaySpriteSizes)
                    .first<kHudLimbLayouts>()[layout]};
  }
  std::optional<HudLimbCondition> CurrentLimbCondition(
      std::size_t limb) override {
    auto* const actor = VS::Battle::characterState;
    if (actor == nullptr || actor->stats == nullptr ||
        limb >= std::size(actor->stats->limbs)) {
      return std::nullopt;
    }
    return static_cast<HudLimbCondition>(
        LiveLimbCondition(&std::span(actor->stats->limbs)[limb]));
  }
  std::optional<std::uint32_t> LimbColor(HudLimbCondition condition) override {
    const auto index = static_cast<std::size_t>(condition);
    if (index >= kHudLimbColors) return std::nullopt;
    return std::span(VS::Battle::limbStatusColors)
        .first<kHudLimbColors>()[index];
  }
  std::optional<Render::InterfaceSample> LimbTexture(
      std::size_t layout) override {
    if (layout >= kHudLimbLayouts) return std::nullopt;
    const auto source = std::span(VS::Battle::limbDisplaySpriteTexCoords)
                            .first<kHudLimbLayouts>()[layout];
    if ((source >> kCoordinateShift) != kLimbPalette) {
      Refuse("Limb layout selects an unknown palette");
    }
    return Render::InterfaceSample{.uv = static_cast<std::uint16_t>(source)};
  }
  bool DrawActorGauge(HudGaugeKind kind) override {
    if (stats_ == nullptr) return false;
    const auto start = Render::FieldDrawCount();
    if (kind == HudGaugeKind::kHp) {
      DrawLiveHudStatGauge(static_cast<int>(kind), stats_->current_hp,
                           stats_->max_hp);
    } else {
      DrawLiveHudStatGauge(static_cast<int>(kind), stats_->current_mp,
                           stats_->max_mp);
    }
    LiveHudEditor().Place(
        kind == HudGaugeKind::kHp ? HudItem::kHealth : HudItem::kMagic, start);
    return true;
  }
  std::uint16_t ActorRisk() override {
    if (stats_ == nullptr) Refuse("HUD risk has no captured stats owner");
    return stats_->risk;
  }
  bool DrawRiskGauge(std::uint16_t risk) override {
    const auto start = Render::FieldDrawCount();
    DrawLiveHudStatGauge(static_cast<int>(HudGaugeKind::kRisk), risk,
                         kRiskMaximum);
    LiveHudEditor().Place(HudItem::kRisk, start);
    return true;
  }
  bool DrawZeroRisk(std::int32_t position) override {
    const auto start = Render::FieldDrawCount();
    const auto ok = DrawText(LiveHudEditor().ShowLabels() ? "RISK  ZERO" : "0",
                             position, OverlayLayer::kHudGauge);
    LiveHudEditor().Place(HudItem::kRisk, start);
    return ok;
  }
  std::optional<std::uint32_t> ActorStatusFlags() override {
    if (stats_ == nullptr) return std::nullopt;
    return static_cast<std::uint32_t>(LiveStatusIconFlags(stats_));
  }
  bool DrawStatusIcon(const SlidingHudStatusIcon& icon) override {
    const auto start = Render::FieldDrawCount();
    DrawLiveSlidingStatusIcon(icon.icon, icon.slide, icon.slot);
    LiveHudEditor().Place(HudItem::kBuffs, start);
    return true;
  }

 private:
  VS::Battle::ActorStats* stats_ = nullptr;
  std::array<LiveHudSpriteConsumer, kQueuedHudSprites> sprites_;
  std::size_t used_sprites_ = 0;
};
}  // namespace

// decomp: F00729 func_80095B70 (src/BATTLE/BATTLE.PRG/2842C.c:2367).
void SetLiveActorMarkersHidden(int command) {
  HudFeedbackState state;
  SetActorMarkersHidden(state, command);
  VS::Battle::actorMarkersHidden = state.marker_visibility_command;
}

// decomp: F00730 func_80095B7C (src/BATTLE/BATTLE.PRG/2842C.c:2381).
void SetLiveActorMarker(int actor_slot, int command) {
  auto markers = std::as_writable_bytes(
      std::span(VS::Battle::actorMarkers).first<kActorMarkerCount>());
  if (!SetActorMarker(markers, actor_slot, command)) {
    Refuse("Actor marker slot is outside its sixteen-byte owner");
  }
}

// decomp: F00743 func_8009722C (src/BATTLE/BATTLE.PRG/2842C.c:2881).
void SuppressLiveAshleyStatusLabels() {
  HudFeedbackState state;
  SuppressAshleyStatusLabels(state);
  VS::Battle::ashleyStatusLabelsSuppressed = state.ashley_label_suppression;
}

// decomp: F01361 func_800C9FE8 (src/BATTLE/BATTLE.PRG/5BF94.c:2800).
void DrawLiveShortcutHud() {
  LiveHudOrchestrationWorld world(false);
  if (!DrawShortcutHud(world, Items::LiveGear().picking)) {
    Refuse("Shortcut HUD requires its used animation, layout and services");
  }
}

// decomp: F01362 func_800CA2DC (src/BATTLE/BATTLE.PRG/5BF94.c:2857).
void DrawLiveBattleHud() {
  LiveHudOrchestrationWorld world(true);
  if (!DrawBattleHud(world)) {
    Refuse("Battle HUD requires its used actor, layout and services");
  }
}

// decomp: F01384 renderTimer (src/BATTLE/BATTLE.PRG/5BF94.c:3410; was
// _renderTimer).
void DrawLivePuzzleTimer(const State::SceneTimer* timer) {
  if (timer == nullptr) Refuse("Puzzle HUD requires its scene timer");
  const State::SceneTime& time = timer->time;
  const auto hundredths =
      static_cast<std::uint8_t>(State::stateFlags.puzzle_timer_hundredths);
  FormatPuzzleTimer(time, hundredths, std::span(VS::Battle::puzzleTimerText));
  VS::Core::Debugf("hud.timer",
                   "text=%s seconds=%d minutes=%d hours=%d frames=%d",
                   VS::Battle::puzzleTimerText.data(), time.seconds,
                   time.minutes, time.hours, time.frames);
  const auto start = Render::FieldDrawCount();
  DrawText(
      std::string_view(VS::Battle::puzzleTimerText.data(), kTimerCharacters),
      kTimerPosition, OverlayLayer::kHudStatus);
  LiveHudEditor().Place(HudItem::kTimer, start);
}
}  // namespace VS::Battle
