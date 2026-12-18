#include "Menu/Status/LimbControllersLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Actors/SkeletonLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/StringTables.hpp"
#include "Core/Diagnostics.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Sprites.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Battle::LimbStats;

namespace menu4_status = VS::Content::text::menu4_prg::status;

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
namespace {
constexpr int kStatusIconChain = -2;  // original byte offset -8
constexpr int kLeaderChain = -1;
constexpr int kPreviewActor = 1;
// decomp: limbStatuses (src/MENU/MENU4.PRG/120.c:290), the condition labels
// indexed by LiveLimbCondition (120.c:1213, 1258, 1288). The original's
// trailing NULL only padded the table.
constexpr std::array<const char*, kLimbConditionCount> kLimbStatuses{
    "DYING", "BAD", "AVERAGE", "GOOD", "EXCELLENT",
};
// The panel's and the navigation's statics: MENU4 bytes 801080C4..C6,
// 80108138..815F and 80108168..817F, zeros in its 80102800..80108208 image
// (#420), so its reload restarts them. The BATTLE-owned selection/dimming byte
// and the MAINMENU workspace and text are not part of them.
struct LimbProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu4};
  LimbPanelState panel;
  StatusEffectNavigationState navigation;
};
[[nodiscard]] LimbProgramState& LimbState() {
  return Framework::ProgramState<LimbProgramState>();
}
std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, LimbControllerError error) {
  if (std::has_single_bit(++refusedCalls)) {
    const auto message = LimbControllerErrorText(error);
    VS::Core::Warnf("menu", "status limbs: %.*s refused: %.*s",
                    static_cast<int>(call.size()), call.data(),
                    static_cast<int>(message.size()), message.data());
  }
}
void Report(std::string_view call, const LimbControllerResult& result) {
  if (!result) Refuse(call, result.error());
}

[[nodiscard]] VS::Battle::ActorStats* StatsOf(std::int32_t slot) {
  if (slot < 0 ||
      static_cast<std::size_t>(slot) >= std::size(VS::Battle::actors)) {
    return nullptr;
  }
  const VS::Battle::Actor* const actor =
      VS::Battle::actors[static_cast<std::size_t>(slot)];
  return actor == nullptr ? nullptr : actor->stats;
}
[[nodiscard]] std::optional<std::int32_t> SlotOf(
    const VS::Battle::ActorStats* stats) {
  if (stats == nullptr) return std::nullopt;
  for (std::size_t slot = 0; slot < std::size(VS::Battle::actors); ++slot) {
    if (StatsOf(static_cast<std::int32_t>(slot)) == stats) {
      return static_cast<std::int32_t>(slot);
    }
  }
  return std::nullopt;
}
[[nodiscard]] std::expected<LimbStats*, LimbControllerError> SelectedLimb() {
  const auto slot = std::bit_cast<std::int32_t>(
      static_cast<std::uint32_t>(StatusScreen().selected_actor) - 1U);
  VS::Battle::ActorStats* const stats = StatsOf(slot);
  if (stats == nullptr) {
    return std::unexpected(LimbControllerError::kMissingActor);
  }
  const auto element =
      StatusScreen().first_limb + StatusScreen().selected_element;
  if (StatusScreen().selected_element >= kStatusLimbSlots ||
      element >= stats->limbs.size()) {
    return std::unexpected(LimbControllerError::kInvalidLimb);
  }
  return &stats->limbs[element];
}

[[nodiscard]] std::span<const std::uint8_t> TextAt(
    std::span<const std::uint16_t> words, std::size_t offset) {
  if (offset >= words.size()) return {};
  const auto tail = words.subspan(offset);
  const std::span bytes(reinterpret_cast<const std::uint8_t*>(tail.data()),
                        tail.size_bytes());
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    if (bytes[index] == Render::kTextTerminator) return bytes.first(index + 1);
    if (bytes[index] >= Render::kTextFirstParameterized) ++index;
  }
  return {};
}
[[nodiscard]] std::span<const std::uint8_t> IndexedText(
    std::span<const std::uint16_t> words, std::size_t index) {
  return index < words.size() ? TextAt(words, words[index])
                              : std::span<const std::uint8_t>{};
}

class LiveIcons final : public StatusIconHost {
 public:
  bool QueueStatusSprite(const VitalsSprite& sprite) override {
    Render::LivePacketQueue queue(Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kStatusIconChain));
    auto packet =
        Render::BuildSpritePacket({.draw_mode = Render::kDefaultSpriteDrawMode,
                                   .brightness_transparency = sprite.brightness,
                                   .packed_position = sprite.xy,
                                   .packed_size = sprite.wh},
                                  queue.ChainLink());
    packet[Render::kSpriteTextureWord] = sprite.uv_clut;
    return queue.Emit(packet);
  }
};
[[nodiscard]] LimbControllerResult DrawLiveIcons(VS::Battle::ActorStats* actor,
                                                 int slide) {
  if (!SlotOf(actor)) {
    return std::unexpected(LimbControllerError::kMissingActor);
  }
  LiveIcons host;
  return DrawStatusEffectIcons(host, Battle::LiveStatusIconFlags(actor), slide,
                               std::span(VS::Battle::statusIconTexOffsets));
}
[[nodiscard]] LimbControllerResult DrawLiveIndicator(
    const LimbIndicatorRequest& request) {
  Render::LivePacketQueue queue(
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0));
  return DrawLimbConditionIndicator(queue, VS::Battle::limbStatusColors,
                                    request);
}
[[nodiscard]] LimbControllerResult DrawLiveLeader(
    const LimbLeaderRequest& request) {
  Render::LivePacketQueue queue(Render::LiveFrameOrderingEntry(
      Render::LiveOrderingBase::kScene, kLeaderChain));
  return DrawLimbLeaderLine(queue, request);
}
void DrawLabel(const char* label, std::int32_t position,
               std::optional<std::uint32_t> color) {
  if (color) {
    Render::DrawLiveCompactTextColor(
        label, position, std::bit_cast<std::int32_t>(*color), nullptr);
  } else {
    Render::DrawLiveCompactText(label, position, nullptr);
  }
}

class LivePanel final : public LimbPanelHost {
 public:
  std::optional<LimbNameIndices> Names(std::uint8_t actor_slot) override {
    const VS::Battle::ActorStats* const stats = StatsOf(actor_slot);
    if (stats == nullptr) return std::nullopt;
    LimbNameIndices names(stats->limbs.size());
    for (std::size_t limb = 0; limb < names.size(); ++limb) {
      names[limb] = {stats->limbs[limb].name_index,
                     stats->limbs[limb].display_name,
                     stats->limbs[limb].compact_name};
    }
    return names;
  }
  bool PopulateComparisonStats(std::uint8_t actor_slot) override {
    if (StatsOf(actor_slot) == nullptr) return false;
    Framework::SetLiveActorComparisonStats(actor_slot);
    return true;
  }
  bool DrawIcons(std::uint8_t actor_slot, std::int32_t slide) override {
    return DrawLiveIcons(StatsOf(actor_slot), slide).has_value();
  }
  bool DrawName(const LimbName& name, std::int32_t position,
                std::optional<std::uint32_t> color) override {
    if (!name.encoded.empty()) {
      if (name.compact.empty()) return false;
      DrawLabel(name.compact.c_str(), position, color);
      return true;
    }
    if (name.legacy_index >= std::size(VS::Battle::limbNames) ||
        VS::Battle::limbNames[name.legacy_index] == nullptr) {
      return false;
    }
    DrawLabel(VS::Battle::limbNames[name.legacy_index], position, color);
    return true;
  }
  std::optional<std::uint8_t> Condition(std::uint8_t actor_slot,
                                        std::size_t limb) override {
    VS::Battle::ActorStats* const stats = StatsOf(actor_slot);
    if (stats == nullptr || limb >= std::size(stats->limbs)) {
      return std::nullopt;
    }
    const int condition = Battle::LiveLimbCondition(&stats->limbs[limb]);
    if (condition < 0 ||
        static_cast<std::size_t>(condition) >= kLimbConditionCount) {
      return std::nullopt;
    }
    return static_cast<std::uint8_t>(condition);
  }
  bool DrawCondition(std::uint8_t condition, std::int32_t position,
                     std::optional<std::uint32_t> color) override {
    if (condition >= kLimbConditionCount) return false;
    DrawLabel(kLimbStatuses[condition], position, color);
    return true;
  }
  bool DrawIndicator(const LimbIndicatorRequest& request) override {
    return DrawLiveIndicator(request).has_value();
  }
  std::optional<std::int32_t> ProjectAnchor(std::uint8_t actor_slot,
                                            std::size_t limb) override {
    const VS::Battle::ActorStats* const stats = StatsOf(actor_slot);
    if (stats == nullptr || limb >= std::size(stats->limbs)) {
      return std::nullopt;
    }
    std::array<int, 2> screen{};
    const auto anchor = stats->limbs[limb].anchor_bone;
    if (!std::in_range<int>(anchor)) {
      return std::nullopt;
    }
    if (Actors::ProjectLiveActorBone(kPreviewActor, static_cast<int>(anchor),
                                     screen.data(), 0) < 0) {
      return std::nullopt;
    }
    return screen.front();
  }
  bool DrawLeader(const LimbLeaderRequest& request) override {
    return DrawLiveLeader(request).has_value();
  }
};

class LiveNavigation final : public StatusEffectNavigationHost {
 public:
  explicit LiveNavigation(Framework::Context& framework)
      : framework_(framework) {}
  void PlayChangeSound() override { Menu::PlayChangeSound(); }
  bool ShowStatusDescription(std::uint8_t effect) override {
    const auto text = IndexedText(
        statusStrings,
        static_cast<std::size_t>(menu4_status::index::kStrDown) + effect);
    if (text.empty()) return false;
    Framework::SetInformationMessage(framework_, text);
    return true;
  }
  std::int32_t DrawCursor(std::uint8_t animation,
                          std::int32_t position) override {
    return Framework::DrawCursor(framework_, animation,
                                 static_cast<std::uint32_t>(position));
  }

 private:
  Framework::Context& framework_;
};

[[nodiscard]] LimbPanelFrame PanelFrame() {
  const StatusScreenState& screen = StatusScreen();
  return {
      .selected_actor = screen.selected_actor,
      .selection_and_dimming =
          VS::Menu::Framework::SessionMenuMemory().limb_selection_and_dimming,
      .fade_screen = screen.fade_screen,
      .background_first = screen.draw_background_first,
      .row_offsets = VS::Menu::Framework::rowAnimationSteps,
      .first_limb = screen.first_limb};
}
[[nodiscard]] std::expected<std::int32_t, LimbControllerError> UpdateLivePanel(
    int request) {
  LimbPanelFrame frame = PanelFrame();
  LivePanel host;
  const auto result = UpdateLimbPanel(LimbState().panel, frame, request, host);
  VS::Menu::Framework::SessionMenuMemory().limb_selection_and_dimming =
      frame.selection_and_dimming;
  return result;
}

class LiveSelection final : public SelectedLimbHost {
 public:
  // Without a context and arguments, it shows no information.
  LiveSelection() = default;
  LiveSelection(Framework::Context& framework,
                const Render::EncodedTextArguments& arguments)
      : framework_(&framework), arguments_(&arguments) {}
  bool ShowInformation(std::span<const std::uint8_t> text) override {
    if (framework_ == nullptr || arguments_ == nullptr) return false;
    for (std::size_t index = 0; index < 2; ++index) {
      // These views borrow immutable module tables; the legacy context does
      // not own or modify them, but its ABI still has mutable char pointers.
      VS::Battle::stringContext.strings[index] = reinterpret_cast<char*>(
          const_cast<std::uint8_t*>(arguments_->strings[index].data()));
    }
    Framework::SetInformationMessage(*framework_, text);
    return true;
  }
  bool SelectLimb(std::int32_t request) override {
    return UpdateLivePanel(request).has_value();
  }

 private:
  Framework::Context* framework_ = nullptr;
  const Render::EncodedTextArguments* arguments_ = nullptr;
};

[[nodiscard]] StatusEffectNavigationFrame NavigationFrame() {
  const StatusScreenState& screen = StatusScreen();
  const auto buttons = VS::Input::LiveButtons();
  const auto stick = VS::Input::LiveSticks().left;
  return {.selected_element = screen.selected_element,
          .cursor_color =
              VS::Menu::Framework::SessionState().main_menu.cursor_color,
          .yaw = screen.screen_x_pos,
          .pitch = screen.screen_y_pos,
          .pressed = buttons.pressed,
          .held = buttons.held,
          .repeat = buttons.repeat,
          .stick_x = stick.x,
          .stick_y = stick.y};
}
void StoreNavigationFrame(const StatusEffectNavigationFrame& frame) {
  StatusScreenState& screen = StatusScreen();
  screen.selected_element = frame.selected_element;
  VS::Menu::Framework::SessionState().main_menu.cursor_color =
      frame.cursor_color;
  screen.screen_x_pos = frame.yaw;
  screen.screen_y_pos = frame.pitch;
}
}  // namespace

// decomp: drawStatusIndicator (MENU4.PRG src/MENU/MENU4.PRG/120.c:851; was
// _drawStatusIndicator).
void LiveDrawLimbConditionIndicator(int condition, int position, int dimming) {
  Report(
      "DrawLimbConditionIndicator",
      DrawLiveIndicator(
          {.condition = condition, .position = position, .dimming = dimming}));
}
// decomp: drawLimbLeaderLine (MENU4.PRG src/MENU/MENU4.PRG/120.c:874; was
// _drawLimbLeaderLine).
void LiveDrawLimbLeaderLine(int limb, int position, int unused_fade,
                            int opacity) {
  (void)unused_fade;
  Report(
      "DrawLimbLeaderLine",
      DrawLiveLeader({.limb = limb, .position = position, .opacity = opacity}));
}
// decomp: renderStatusIcons (MENU4.PRG src/MENU/MENU4.PRG/120.c:916; was
// _renderStatusIcons).
void LiveDrawStatusEffectIcons(VS::Battle::ActorStats* actor,
                               int animation_step) {
  Report("DrawStatusEffectIcons", DrawLiveIcons(actor, animation_step));
}
// decomp: navigateStatusModifiers (MENU4.PRG src/MENU/MENU4.PRG/120.c:964; was
// _navigateStatusModifiers).
int LiveNavigateStatusEffects(VS::Battle::ActorStats* actor,
                              int selection_active) {
  return Framework::WithLiveContext([&](Framework::Context& framework) {
    return NavigateOwnedStatusEffects(framework, actor, selection_active);
  });
}

int NavigateOwnedStatusEffects(Framework::Context& framework,
                               VS::Battle::ActorStats* actor,
                               int selection_active) {
  std::optional<StatusEffectTarget> target;
  if (actor != nullptr) {
    const auto slot = SlotOf(actor);
    if (!slot) {
      Refuse("NavigateStatusEffects", LimbControllerError::kMissingActor);
      return 1;
    }
    target = StatusEffectTarget{.actor_slot = *slot,
                                .flags = static_cast<std::uint32_t>(
                                    Battle::LiveStatusIconFlags(actor))};
  }
  auto frame = NavigationFrame();
  LiveNavigation host(framework);
  const auto result = NavigateStatusEffects(
      LimbState().navigation, frame, target, selection_active != 0, host);
  StoreNavigationFrame(frame);
  if (!result) {
    Refuse("NavigateStatusEffects", result.error());
    return 1;
  }
  return *result;
}
// decomp: renderLimbUi (MENU4.PRG src/MENU/MENU4.PRG/120.c:1149; was
// _renderLimbUi).
int LiveUpdateLimbPanel(int request) {
  const auto result = UpdateLivePanel(request);
  if (!result) {
    Refuse("UpdateLimbPanel", result.error());
    return 0;
  }
  return *result;
}
// decomp: renderSelectedLimbCondition (MENU4.PRG src/MENU/MENU4.PRG/120.c:2231;
// was _renderSelectedLimbCondition).
void LiveShowSelectedLimbCondition() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    ShowOwnedSelectedLimbCondition(framework);
  });
}

void ShowOwnedSelectedLimbCondition(Framework::Context& framework) {
  const auto selected = SelectedLimb();
  if (!selected) {
    Refuse("ShowSelectedLimbCondition", selected.error());
    return;
  }
  const std::span<char> strings =
      VS::Menu::Framework::SessionWorkspace().strings;
  if (strings.empty()) {
    Refuse("ShowSelectedLimbCondition", LimbControllerError::kInvalidText);
    return;
  }
  LimbStats* const limb = *selected;
  const int condition = Battle::LiveLimbCondition(limb);
  if (condition < 0 ||
      static_cast<std::size_t>(condition) >= kLimbConditionCount) {
    Refuse("ShowSelectedLimbCondition", LimbControllerError::kInvalidCondition);
    return;
  }
  const SelectedLimbText text{
      .name = limb->display_name.empty()
                  ? IndexedText(VS::Battle::statusStrings, limb->name_index)
                  : std::span<const std::uint8_t>(
                        reinterpret_cast<const std::uint8_t*>(
                            limb->display_name.data()),
                        limb->display_name.size()),
      .condition =
          IndexedText(statusStrings,
                      static_cast<std::size_t>(menu4_status::index::kCritical) +
                          static_cast<std::size_t>(condition)),
      .format = TextAt(statusStrings, menu4_status::offset::kValues)};
  if (text.name.empty() || text.condition.empty() || text.format.empty()) {
    Refuse("ShowSelectedLimbCondition", LimbControllerError::kInvalidText);
    return;
  }
  Render::EncodedTextArguments arguments;
  LiveSelection host(framework, arguments);
  const std::span output(reinterpret_cast<std::uint8_t*>(strings.data()),
                         strings.size());
  Report("ShowSelectedLimbCondition",
         ShowSelectedLimbCondition(StatusScreen().selected_element, text,
                                   arguments, output, host));
}
// decomp: renderSelectedLimbStats (MENU4.PRG src/MENU/MENU4.PRG/120.c:2248; was
// _renderSelectedLimbStats).
void LivePopulateSelectedLimbDefense() {
  const auto selected = SelectedLimb();
  if (!selected) {
    Refuse("PopulateSelectedLimbDefense", selected.error());
    return;
  }
  const LimbStats* const limb = *selected;
  LiveSelection host;
  Report("PopulateSelectedLimbDefense",
         PopulateSelectedLimbDefense(
             StatusScreen().selected_element,
             {.affinities = std::span(limb->affinities),
              .damage_types = std::span(limb->types)},
             VS::Menu::Framework::SessionEquipmentDetails().stats, host));
}

const LimbPanelState& LiveLimbPanelControllerState() {
  return LimbState().panel;
}
const StatusEffectNavigationState& LiveStatusEffectNavigationControllerState() {
  return LimbState().navigation;
}
std::uint64_t RefusedLiveLimbControllerCount() { return refusedCalls; }
}  // namespace VS::Menu::Status
