#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

#include "Actors/ActorRecord.hpp"
#include "Actors/ModelInstance.hpp"
#include "Battle/Hud.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/LimbControllersLive.hpp"
#include "Menu/Status/TerminalControllersLiveInternal.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/Display.hpp"
#include "Render/EncodedText.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Core::Math::MATRIX;

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status::terminal_live {
TerminalProgramState& TerminalState() {
  return Framework::ProgramState<TerminalProgramState>();
}
namespace {
std::uint64_t refused = 0;
constexpr int kWorkspaceOwner = 6;
constexpr int kPreviewSlot = 1;
constexpr int kBackgroundEntry = 2045;
constexpr std::size_t kGradientWords = 14;
constexpr std::size_t kBackgroundWords = 37;

[[nodiscard]] bool InPayload(const void* pointer, std::size_t bytes) {
  if (pointer == nullptr) {
    return false;
  }
  const auto capacity = Core::Memory::LivePayloadCapacity(pointer);
  return capacity && bytes <= *capacity;
}
}  // namespace

void Refuse(std::string_view reason) {
  ++refused;
  VS::Core::Warnf("menu", "status terminal refused: %.*s",
                  static_cast<int>(reason.size()), reason.data());
}
int Report(std::string_view entry, const TerminalResult& result) {
  if (result) {
    return *result;
  }
  ++refused;
  const auto reason = TerminalErrorText(result.error());
  VS::Core::Warnf("menu", "status terminal %.*s refused: %.*s",
                  static_cast<int>(entry.size()), entry.data(),
                  static_cast<int>(reason.size()), reason.data());
  return 0;
}

TerminalFrame LoadFrame() {
  const StatusScreenState& screen = StatusScreen();
  return {
      .selected_actor = screen.selected_actor,
      .previous_actor = screen.previous_actor,
      .animation_step = screen.screen_animation_step,
      .yaw = screen.screen_x_pos,
      .pitch = screen.screen_y_pos,
      .background_first = screen.draw_background_first,
      .fade = screen.fade_screen,
      .vitals_phase = screen.render_basic_stats_state,
      .vitals_slide = screen.basic_stats_anim_state,
      .initialized_actor = screen.initialized_actor,
      .model_delay = screen.delay_screen_update,
      .selected_element = screen.selected_element,
      .first_limb = screen.first_limb,
      .selected_stat = screen.selected_stat_row,
      .cursor_color =
          VS::Menu::Framework::SessionState().main_menu.cursor_color,
      .freeze_tabs = VS::Menu::Inventory::FreezeTabArrows(),
      .stat_page = VS::Menu::Framework::SessionEquipmentDetails().page,
      .enabled_pages =
          VS::Menu::Framework::SessionEquipmentDetails().enabled_pages,
      .selected_equipment = VS::Menu::Framework::SessionState().equipment_row +
                            VS::Menu::Framework::SessionState().equipment_page,
      .equipment_page = VS::Menu::Framework::SessionState().equipment_page,
      .cursor_memory =
          static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory),
      .hud_hidden = static_cast<std::uint8_t>(VS::Battle::hudStatusIconsHidden),
      .current_menu = VS::Menu::Framework::SessionState().control.current_menu,
      .pressed = VS::Input::LiveButtons().pressed,
      .held = VS::Input::LiveButtons().held,
      .repeat = VS::Input::LiveButtons().repeat,
      .stick_x = VS::Input::LiveSticks().left.x,
      .stick_y = VS::Input::LiveSticks().left.y};
}
TerminalFrame BorrowFrame(const TerminalFrame& owned) {
  TerminalFrame frame = LoadFrame();
  frame.selected_actor = owned.selected_actor;
  frame.previous_actor = owned.previous_actor;
  frame.animation_step = owned.animation_step;
  frame.yaw = owned.yaw;
  frame.pitch = owned.pitch;
  frame.background_first = owned.background_first;
  frame.fade = owned.fade;
  frame.vitals_phase = owned.vitals_phase;
  frame.vitals_slide = owned.vitals_slide;
  frame.initialized_actor = owned.initialized_actor;
  frame.model_delay = owned.model_delay;
  frame.selected_element = owned.selected_element;
  frame.first_limb = owned.first_limb;
  frame.selected_stat = owned.selected_stat;
  return frame;
}
void StoreFrame(const TerminalFrame& frame) {
  StatusScreenState& screen = StatusScreen();
  screen.selected_actor = frame.selected_actor;
  screen.previous_actor = frame.previous_actor;
  screen.screen_animation_step = frame.animation_step;
  screen.screen_x_pos = frame.yaw;
  screen.screen_y_pos = frame.pitch;
  screen.draw_background_first = frame.background_first;
  screen.fade_screen = frame.fade;
  screen.render_basic_stats_state = frame.vitals_phase;
  screen.basic_stats_anim_state = frame.vitals_slide;
  screen.initialized_actor = frame.initialized_actor;
  screen.delay_screen_update = frame.model_delay;
  screen.selected_element = frame.selected_element;
  screen.first_limb = frame.first_limb;
  screen.selected_stat_row = frame.selected_stat;
  VS::Menu::Framework::SessionState().main_menu.cursor_color =
      frame.cursor_color;
  VS::Menu::Inventory::FreezeTabArrows() = frame.freeze_tabs;
  VS::Menu::Framework::SessionEquipmentDetails().page = frame.stat_page;
  VS::Menu::Framework::SessionEquipmentDetails().enabled_pages =
      frame.enabled_pages;
  VS::Menu::Framework::SessionState().equipment_row =
      frame.selected_equipment - frame.equipment_page;
  VS::Menu::Framework::SessionState().equipment_page = frame.equipment_page;
  VS::Input::LiveSettings().cursor_memory =
      static_cast<char>(frame.cursor_memory);
  VS::Battle::hudStatusIconsHidden = static_cast<char>(frame.hud_hidden);
  VS::Menu::Framework::SessionState().control.current_menu = frame.current_menu;
}
TerminalView LoadView() {
  const MATRIX& view = VS::Render::FrameScratchpad().view_matrix;
  TerminalView result;
  static_assert(sizeof(TerminalCamera) == sizeof(VS::Render::Camera));
  result.camera =
      std::bit_cast<TerminalCamera>(VS::Render::FrameScratchpad().camera);
  for (std::size_t row = 0; row < result.rotation.m.size(); ++row) {
    std::ranges::copy(view.m[row], result.rotation.m[row].begin());
  }
  constexpr auto kPaddingOffset = offsetof(MATRIX, t) - sizeof(std::int16_t);
  std::memcpy(&result.rotation_padding,
              reinterpret_cast<const std::byte*>(&view) + kPaddingOffset,
              sizeof(result.rotation_padding));
  result.translation = {view.t[0], view.t[1], view.t[2]};
  return result;
}
void StoreView(const TerminalView& view) {
  MATRIX& target = VS::Render::FrameScratchpad().view_matrix;
  for (std::size_t row = 0; row < view.rotation.m.size(); ++row) {
    std::ranges::copy(view.rotation.m[row], target.m[row]);
  }
  constexpr auto kPaddingOffset = offsetof(MATRIX, t) - sizeof(std::int16_t);
  std::memcpy(reinterpret_cast<std::byte*>(&target) + kPaddingOffset,
              &view.rotation_padding, sizeof(view.rotation_padding));
  target.t[0] = view.translation.x;
  target.t[1] = view.translation.y;
  target.t[2] = view.translation.z;
  VS::Render::FrameScratchpad().camera =
      std::bit_cast<VS::Render::Camera>(view.camera);
}
bool Workspace() {
  constexpr std::size_t kRowsBytes =
      Framework::kRowCount * sizeof(Framework::MenuRow);
  constexpr std::size_t kWorkspaceBytes =
      kRowsBytes + Framework::kStringBufferBytes +
      Framework::kRowTypeCount * sizeof(int);
  const Framework::Workspace& workspace = Framework::SessionWorkspace();
  if (VS::Content::overlayWorkspaceOwner != kWorkspaceOwner ||
      workspace.rows.size() != Framework::kRowCount ||
      !InPayload(workspace.rows.data(), kWorkspaceBytes)) {
    Refuse("missing or foreign MAINMENU workspace owner");
    return false;
  }
  const auto* expected =
      reinterpret_cast<const char*>(workspace.rows.data()) + kRowsBytes;
  if (workspace.strings.data() != expected ||
      workspace.strings.size() != Framework::kStringBufferBytes ||
      reinterpret_cast<const char*>(workspace.row_types.data()) !=
          expected + Framework::kStringBufferBytes ||
      workspace.row_types.size() != Framework::kRowTypeCount) {
    Refuse(
        "description or row-type buffer is not the MAINMENU workspace borrow");
    return false;
  }
  return true;
}
bool ItemText() {
  if (!InPayload(VS::Menu::Framework::ItemNames(), Framework::kItemTextBytes)) {
    Refuse("missing or expired MAINMENU item text allocation");
    return false;
  }
  const auto* names =
      reinterpret_cast<const std::uint8_t*>(VS::Menu::Framework::ItemNames());
  if (reinterpret_cast<const std::uint8_t*>(VS::Menu::Framework::itemHelp) !=
      names + Framework::kItemNamesBytes) {
    Refuse("ITEMHELP is not the current MAINMENU text owner's view");
    return false;
  }
  return true;
}
bool RenderSpace() {
  auto* chain =
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0);
  Render::LivePacketQueue queue(chain);
  if (chain == nullptr || !queue.CanEmit(1)) {
    Refuse("missing active frame ordering table or primitive storage");
    return false;
  }
  return true;
}
VS::Battle::ActorStats* Stats(int slot) {
  if (slot < 0 || slot >= kInspectableActorSlots) {
    return nullptr;
  }
  auto* actor = VS::Battle::actors[slot];
  return actor == nullptr ? nullptr : actor->stats;
}
std::optional<TerminalActor> ActorView(int slot) {
  auto* stats = Stats(slot);
  if (stats == nullptr) {
    return std::nullopt;
  }
  TerminalActor result{
      .has_accessory = Items::HasEquipment(stats->accessory.accessory),
      .weapon_gem_slots =
          static_cast<std::uint8_t>(stats->weapon.grip.gem_slots),
      .shield_gem_slots =
          static_cast<std::uint8_t>(stats->shield.base.gem_slots),
      .analyzed = stats->is_analyzed != 0,
      .statuses =
          static_cast<std::uint32_t>(Battle::LiveStatusIconFlags(stats))};
  result.equipment_present[0] = Items::HasEquipment(stats->weapon.blade);
  result.equipment_present[1] = Items::HasEquipment(stats->shield.base);
  result.limb_names.resize(stats->limbs.size());
  result.equipment_present.resize(stats->limbs.size() + 2);
  for (std::size_t limb = 0; limb < stats->limbs.size(); ++limb) {
    result.limb_names[limb] = {stats->limbs[limb].name_index,
                               stats->limbs[limb].display_name,
                               stats->limbs[limb].compact_name};
    result.equipment_present[limb + 2] =
        Items::HasEquipment(stats->limbs[limb].armor.armor);
  }
  return result;
}
std::span<const std::uint8_t> Encoded(std::span<const std::uint8_t> bytes) {
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    if (bytes[index] == Render::kTextTerminator) {
      return bytes.first(index + 1);
    }
    if (bytes[index] >= Render::kTextFirstParameterized) {
      ++index;
    }
  }
  return {};
}
std::span<const std::uint8_t> StatusText(int index, bool indexed) {
  if (index < 0 ||
      static_cast<std::size_t>(index) >= std::size(statusStrings)) {
    return {};
  }
  const std::size_t offset =
      indexed ? statusStrings[index] : static_cast<std::size_t>(index);
  if (offset >= std::size(statusStrings)) {
    return {};
  }
  const auto words = std::span(statusStrings).subspan(offset);
  return Encoded({reinterpret_cast<const std::uint8_t*>(words.data()),
                  words.size_bytes()});
}
bool DrawFadeChecked() {
  if (StatusScreen().fade_screen == 0) {
    return true;
  }
  auto* chain =
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, -1);
  Render::LivePacketQueue queue(chain);
  return chain != nullptr && queue.CanEmit(kGradientWords) &&
         DrawModelSlideFade(queue, true, VS::Render::frameBuf != 0);
}
bool DrawBackgroundChecked() {
  auto* chain = Render::LiveFrameOrderingEntry(
      Render::LiveOrderingBase::kScene,
      StatusScreen().draw_background_first != 0 ? -1 : kBackgroundEntry);
  Render::LivePacketQueue queue(chain);
  return chain != nullptr && queue.CanEmit(kBackgroundWords) &&
         DrawBackground(queue, VS::Render::frameBuf != 0);
}
bool VitalsChecked() {
  const StatusScreenState& screen = StatusScreen();
  const auto selected = Core::Math::WrappingSubtract(screen.selected_actor, 1);
  if (Stats(selected) == nullptr || !RenderSpace()) {
    return false;
  }
  const auto phase = screen.render_basic_stats_state;
  if ((phase == vitals_phase::kHiding || phase == vitals_phase::kSwapping) &&
      screen.basic_stats_anim_state > 1 &&
      Stats(Core::Math::WrappingSubtract(screen.previous_actor, 1)) ==
          nullptr) {
    return false;
  }
  const auto dropped = Render::DroppedLiveUiPacketCount();
  const auto sprites = Render::DroppedLiveSpriteCount();
  LiveDrawVitals();
  return Render::DroppedLiveUiPacketCount() == dropped &&
         Render::DroppedLiveSpriteCount() == sprites;
}
namespace {
class FrameHost final : public TerminalFrameHost {
 public:
  FrameHost() : frame_(LoadFrame()), view_(LoadView()) {}
  ~FrameHost() override { Publish(); }
  TerminalFrame& Frame() override { return frame_; }
  TerminalCamera& Camera() override { return view_.camera; }
  std::optional<TerminalModelCamera> ModelCamera() override {
    const auto* record = VS::Actors::actorRecords[kPreviewSlot];
    if (!InPayload(record, sizeof(VS::Actors::ActorRecord))) {
      return std::nullopt;
    }
    return TerminalModelCamera{record->menu_camera_distance,
                               record->collision_height};
  }
  bool BuildCamera() override {
    Publish();
    Render::BuildLiveCameraViewMatrix();
    Refresh();
    return true;
  }
  bool DrawPreview() override {
    if (!InPayload(VS::Actors::actorRecords[kPreviewSlot],
                   sizeof(VS::Actors::ActorRecord)) ||
        !RenderSpace()) {
      return false;
    }
    Publish();
    static_cast<void>(Framework::DrawLiveActorPreview(
        &VS::Render::FrameScratchpad().view_matrix));
    Refresh();
    return true;
  }
  bool Background() override { return DrawBackgroundChecked(); }
  bool Fade() override { return DrawFadeChecked(); }
  bool LimbPanel() override {
    Publish();
    const auto refused_before = RefusedLiveLimbControllerCount();
    static_cast<void>(LiveUpdateLimbPanel(0));
    Refresh();
    return RefusedLiveLimbControllerCount() == refused_before;
  }
  bool Vitals() override {
    Publish();
    const bool result = VitalsChecked();
    Refresh();
    return result;
  }

 private:
  TerminalFrame frame_;
  TerminalView view_;
  void Publish() {
    StoreFrame(frame_);
    StoreView(view_);
  }
  void Refresh() {
    frame_ = LoadFrame();
    view_ = LoadView();
  }
};
}  // namespace
bool DrawFrameChecked() {
  FrameHost host;
  const auto result = DrawFrame(host);
  if (!result) {
    static_cast<void>(Report("frame", result));
    return false;
  }
  return true;
}
}  // namespace VS::Menu::Status::terminal_live

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
// decomp: fadeScreenLeft (src/MENU/MENU4.PRG/120.c:2083; was _fadeScreenLeft)
void LiveDrawModelSlideFade() {
  if (!terminal_live::DrawFadeChecked()) {
    terminal_live::Refuse("model fade frame storage");
  }
}
// decomp: drawMenuBackground (src/MENU/MENU4.PRG/120.c:2123; was
// _drawMenuBackground)
void LiveDrawBackground() {
  if (!terminal_live::DrawBackgroundChecked()) {
    terminal_live::Refuse("background frame storage");
  }
}
// decomp: drawScreen (src/MENU/MENU4.PRG/120.c:2192; was _drawScreen)
void LiveDrawFrame() { static_cast<void>(terminal_live::DrawFrameChecked()); }

const EquipmentDetailState& LiveEquipmentDetailControllerState() {
  return terminal_live::TerminalState().detail;
}
const EquipmentListState& LiveEquipmentListControllerState() {
  return terminal_live::TerminalState().list;
}
const StatusTerminalState& LiveStatusTerminalControllerState() {
  return terminal_live::TerminalState().screen;
}
std::uint64_t RefusedLiveTerminalControllerCount() {
  return terminal_live::refused;
}
}  // namespace VS::Menu::Status
