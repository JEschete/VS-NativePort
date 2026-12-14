#include "Menu/MapTerminalLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapDrawingLive.hpp"
#include "Menu/MapLoadingLive.hpp"
#include "Menu/MapNavigationLive.hpp"
#include "Menu/MapSceneStorageLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/Display.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Menu::map {
namespace {
namespace memory = Core::Memory;
constexpr std::size_t kBackgroundBytes = 0xB600;
constexpr std::size_t kClutBytes = 0x200;
constexpr std::uint32_t kCaptionOffset = 0x64C4;
constexpr std::size_t kCaptionBytes = 0x20;
constexpr std::uint8_t kTextEnd = 0xE7;
constexpr std::size_t kStatePacketWords = 3;
constexpr std::size_t kStripPacketWords = 5;
constexpr std::size_t kStripUvWord = 3;
constexpr std::size_t kStripSizeWord = 4;
constexpr int kMaskSlot = 2047;
constexpr int kSceneCountLive = kSceneCount;
constexpr std::uint32_t kMaskCommand = 0xE6000001;
constexpr std::uint32_t kRawSpriteCommand = 0x67000000;
constexpr std::uint32_t kShadedSpriteCommand = 0x66808080;
constexpr std::uint32_t kColorMask = 0xFFFFFF;
constexpr std::uint32_t kClutMask = 0xFFFF0000;
constexpr std::uint32_t kTagLengthMask = 0xFF000000;
constexpr std::uint32_t kTexturePageCommand = 0xE1000200;
constexpr unsigned kTextureRowShift = 8;
constexpr int kMenuSound = 0x7E;
constexpr int kRoomTextY = 224;
constexpr int kRoomTextX = 60;
constexpr int kRoomTextColumns = 16;
constexpr int kSceneReadPhase = 4;
constexpr Render::PageSpace::Rect kMapClut{768, 227, 256, 1};
constexpr Render::PageSpace::Rect kMapBackground{672, 256, 96, 240};
constexpr Render::PageSpace::Rect kLeftMargin{640, 256, 32, 240};
constexpr Render::PageSpace::Rect kRightMargin{768, 256, 32, 240};

std::array<std::uint8_t, kCaptionBytes> caption{};
std::size_t captionStart = 0;
bool captionLoaded = false;
std::uint64_t refused = 0;

void Refuse(std::string_view operation, std::string_view reason) {
  if (std::has_single_bit(++refused)) {
    VS::Core::LogWarn("menu.map", "{} refused: {} ({} refusals)", operation,
                      reason, refused);
  }
}

bool ValidScene(int scene) { return scene >= 0 && scene < kSceneCountLive; }

MapAngles AnglesOf(const SVECTOR& value) {
  return {value.vx, value.vy, value.vz, value.pad};
}

void StoreAngles(SVECTOR& target, MapAngles value) {
  target.vx = value.x;
  target.vy = value.y;
  target.vz = value.z;
  target.pad = value.pad;
}

MapMenuState ReadState() {
  const AreaMapState& area = AreaMap();
  return {.view = ReadLiveMapView(),
          .selected_map = area.chosen_map,
          .label_y = area.map_label_y};
}

void StoreState(const MapMenuState& state) {
  WriteLiveMapView(state.view);
  AreaMapState& area = AreaMap();
  area.chosen_map = state.selected_map;
  area.map_label_y = state.label_y;
}

std::span<std::byte> Payload(void* pointer) {
  const auto capacity = memory::LivePayloadCapacity(pointer);
  return capacity ? std::span{static_cast<std::byte*>(pointer), *capacity}
                  : std::span<std::byte>{};
}

// Closes `scene`, first releasing a text box that still shows one of its
// room names.
void ReleaseScene(std::optional<AreaScene>& scene) {
  if (!scene) return;
  ClearLiveMapTextBorrow(scene->NameBytes());
  scene.reset();
}

AreaScene* SceneOf(MapScreenInstance& screen) {
  return screen.scene ? &*screen.scene : nullptr;
}

// A room without a name (placeholder areas) shows no text.
bool ShowRoomText(std::int32_t room, AreaScene* scene) {
  if (scene == nullptr || room < 0) return false;
  char* const name = scene->Name(static_cast<std::size_t>(room));
  if (name == nullptr) return false;
  SetLiveTextBoxText(0, name);
  return true;
}

// AddPrim and the shared insertTPage macro preserve the chain head's upper
// byte. LivePacketQueue otherwise replaces the entire head with its handle.
class MapPacketQueue final : public Render::PacketQueue {
 public:
  explicit MapPacketQueue(std::uint32_t* entry)
      : entry_(entry), queue_(entry) {}
  std::uint32_t ChainLink() const override { return queue_.ChainLink(); }
  bool CanEmit(std::size_t words) const {
    return entry_ != nullptr && queue_.CanEmit(words);
  }
  bool Emit(std::span<const std::uint32_t> words) override {
    if (entry_ == nullptr) return false;
    const auto length = *entry_ & kTagLengthMask;
    if (!queue_.Emit(words)) return false;
    *entry_ = length | (*entry_ & Render::kPacketLinkMask);
    return true;
  }

 private:
  std::uint32_t* entry_;
  Render::LivePacketQueue queue_;
};

class LiveFramebuffer final : public FramebufferHost {
 public:
  bool TexturePage(std::int32_t slot, std::uint16_t page) override {
    MapPacketQueue queue(
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, slot));
    // insertTPage.h emits a trailing zero; the generic draw-mode helper's
    // two-word packet has a different cursor and tag length.
    return queue.Emit(std::array<std::uint32_t, kStatePacketWords>{
        Render::PackTagWord(kStatePacketWords - 1, queue.ChainLink()),
        kTexturePageCommand | page, 0});
  }
  bool Strip(std::int32_t slot, const FramebufferStrip& strip) override {
    auto* entry =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, slot);
    MapPacketQueue queue(entry);
    if (entry == nullptr || !queue.CanEmit(kStripPacketWords)) return false;
    auto* destination = Render::ReserveLivePrimitiveWords(kStripPacketWords);
    if (destination == nullptr) return false;
    std::array<std::uint32_t, kStripPacketWords> words{};
    std::memcpy(words.data(), destination, sizeof(words));
    words[0] = Render::PackTagWord(kStripPacketWords - 1, queue.ChainLink());
    words[1] = strip.raw_texture ? (words[1] & kColorMask) | kRawSpriteCommand
                                 : kShadedSpriteCommand;
    words[2] =
        static_cast<std::uint32_t>(Render::PackScreenWord(strip.x, strip.y));
    words[kStripUvWord] =
        (strip.clear_clut ? 0U : words[kStripUvWord] & kClutMask) |
        (static_cast<std::uint32_t>(strip.texture_y) << kTextureRowShift);
    words[kStripSizeWord] = static_cast<std::uint32_t>(
        Render::PackScreenWord(strip.width, strip.height));
    return queue.Emit(words);
  }
};

void DrawPalingDistortionFrame(std::int32_t frame_counter) {
  LiveFramebuffer host;
  if (!DrawPalingDistortion(host, VS::Render::frameBuf != 0, frame_counter)) {
    Refuse("DrawPalingDistortion", "packet capacity or ordering table");
  }
}

void ApplyCameraView(SceneMapView& view) {
  const auto camera = ApplyCamera(view.camera_angles, view.camera_distance,
                                  view.camera_position);
  view.camera_position = camera.position;
  view.camera_transform = camera.transform;
}

class LiveFrame final : public MapFrameHost {
 public:
  LiveFrame(Framework::Context* context, SceneMapView& view,
            const AreaScene* scene)
      : context_(context), view_(view), scene_(scene) {}

  void DrawControls() override { LiveDrawControlsOwned(context_, view_); }
  bool EnableMaskWrite() override {
    auto* entry = Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kMaskSlot);
    MapPacketQueue queue(entry);
    if (entry == nullptr) return false;
    return queue.Emit(std::array<std::uint32_t, kStatePacketWords>{
        Render::PackTagWord(kStatePacketWords - 1, queue.ChainLink()),
        kMaskCommand, 0});
  }
  void DrawDistortion() override {
    DrawPalingDistortionFrame(view_.menu_frames);
  }
  void SetPalingCaption() override {
    const auto text = LiveMapPalingText();
    if (!text.empty()) {
      SetLiveTextBoxText(
          0, reinterpret_cast<char*>(caption.data() + captionStart));
    }
  }
  void ApplyView() override { ApplyCameraView(view_); }
  void Darken() override { LiveDarkenBackground(); }
  void DrawRooms() override {
    if (scene_ != nullptr) {
      LiveDrawVisitedRoomsOwned(*scene_, view_, context_);
    } else {
      Refuse("DrawRooms", "no open area");
    }
  }

 private:
  Framework::Context* context_;
  SceneMapView& view_;
  const AreaScene* scene_;
};

void DrawMapFrame(Framework::Context* context, SceneMapView& view,
                  const AreaScene* scene) {
  if (!ValidScene(view.current_scene)) {
    Refuse("DrawFrame", "scene outside Paling flags");
    return;
  }
  LiveFrame host(context, view, scene);
  if (!DrawFrame(host,
                 VS::State::stateFlags.map_paling[view.current_scene] != 0,
                 view.is_paling != 0)) {
    Refuse("DrawFrame", "mask command has no frame capacity");
  }
}

class LiveMapMenu final : public MapMenuHost {
 public:
  LiveMapMenu(MapMenuState& state, MapScreenInstance& screen,
              Framework::Context* context)
      : state_(state), screen_(screen), context_(context) {}

  void SetFarColorBlack() override { VS::Render::SetLiveFarColor(0, 0, 0); }
  void SetBackgroundPriority(std::int32_t slot,
                             std::int32_t brightness) override {
    if (context_ != nullptr) {
      Framework::SetBackgroundPriority(*context_, slot, brightness);
    } else {
      Call([&] { Framework::SetLiveBackgroundPriority(slot, brightness); });
    }
  }
  void SetVisible(bool visible) override {
    if (context_ != nullptr) {
      Framework::SetMenuVisible(*context_, visible ? 1 : 0);
    } else {
      Call([&] { Framework::SetLiveMenuVisible(visible ? 1 : 0); });
    }
  }
  void PlaySound(std::int32_t volume) override {
    Audio::LivePlaySfxCentered(kMenuSound, volume);
  }
  bool InitializeRoomText() override {
    InitLiveTextBox(0, 0, kRoomTextX, kRoomTextY, kRoomTextColumns, 1,
                    kRoomTextX, kRoomTextY);
    return true;
  }
  bool ShowRoomName(std::int32_t room) override {
    return ShowRoomText(room, SceneOf(screen_));
  }
  void DismissRoomText() override { DismissLiveTextBox(0); }
  std::int32_t PollAreas(bool initialize) override {
    int result = kAreaSelectionPending;
    if (context_ != nullptr) {
      result =
          LiveUpdateOwnedAreaSelection(context_, screen_, initialize ? 1 : 0);
    } else {
      Call([&] {
        result =
            LiveUpdateOwnedAreaSelection(nullptr, screen_, initialize ? 1 : 0);
      });
    }
    return result;
  }
  void ShowAreaName(std::int32_t scene, bool current) override {
    if (!ValidScene(scene)) return;
    if (context_ != nullptr) {
      LiveShowAreaNameContext(*context_, scene, static_cast<char>(current));
      return;
    }
    const std::size_t offset = mapNames[scene];
    if (offset >= std::size(mapNames)) {
      Refuse("ShowAreaName", "offset outside names");
      return;
    }
    Call([&] {
      LiveShowAreaName(reinterpret_cast<char*>(&mapNames[offset]),
                       static_cast<char>(current));
    });
  }
  bool BeginSceneRead(std::int32_t scene) override {
    if (screen_.pending_scene || !ValidScene(scene)) return false;
    screen_.pending_scene = OpenLiveAreaScene(scene);
    return screen_.pending_scene.has_value();
  }
  std::int32_t SceneReadState() override {
    if (screen_.pending_scene) return kDiscReadLoaded;
    Refuse("SceneReadState", "no area opened");
    return std::to_underlying(VS::Content::DiscRequestState::kError);
  }
  bool InstallSceneRead(std::int32_t scene) override {
    if (!ValidScene(scene) || !screen_.pending_scene ||
        screen_.pending_scene->Scene() != static_cast<std::uint32_t>(scene)) {
      return false;
    }
    ReleaseScene(screen_.scene);
    screen_.scene = std::move(screen_.pending_scene);
    screen_.pending_scene.reset();
    RestoreSceneVisits(*screen_.scene);
    ScaleSceneRooms(*screen_.scene, kMapRoomScale);
    return true;
  }
  bool FreeScene() override {
    ReleaseScene(screen_.scene);
    return true;
  }
  std::int32_t InitialRoom() override {
    if (!screen_.scene) {
      Refuse("InitialRoom", "no open area");
      return 0;
    }
    return SceneInitialRoom(*screen_.scene, state_.view.current_scene_room);
  }
  void CenterOnRoom(std::int32_t room) override {
    if (screen_.scene) {
      CenterSceneOnRoom(*screen_.scene, room, state_.view.center_point);
    }
  }
  std::int32_t SelectRoom(std::int32_t direction,
                          std::int32_t current) override {
    state_.view.current_room = current;
    if (screen_.scene) {
      const auto selected = SelectSceneRoom(*screen_.scene, current, direction);
      if (selected.has_value()) state_.view.current_room = *selected;
    }
    return state_.view.current_room;
  }
  void SetCenterTarget(std::int32_t room) override {
    if (screen_.scene) {
      SetSceneCenterTarget(*screen_.scene, room, state_.view.center_point);
    }
  }
  void DrawFrame() override {
    DrawMapFrame(context_, state_.view, SceneOf(screen_));
  }
  void AnimateCentering() override {
    if (screen_.scene) {
      AnimateSceneCentering(*screen_.scene, state_.view.center_point);
    }
  }

 private:
  // Without a framework context the legacy rows and area chooser own parts
  // of the same view. Publish before calling them and read back their
  // changes before continuing.
  template <typename Function>
  void Call(Function&& function) {
    StoreState(state_);
    std::forward<Function>(function)();
    state_ = ReadState();
  }
  MapMenuState& state_;
  MapScreenInstance& screen_;
  Framework::Context* context_;
};

int UpdateMapMenuLive(MapScreenInstance& screen, Framework::Context* context);

class LiveScreen final : public MapScreenHost {
 public:
  LiveScreen(MapScreenInstance& screen, Framework::Context* context)
      : screen_(screen), context_(context) {}

  bool CaptureBackground() override {
    MapScreenResources& resources = screen_.resources;
    if (resources.background != nullptr) return false;
    screen_.current_map_row = -1;
    resources.background = memory::AllocateLiveFromHighEnd(kBackgroundBytes);
    if (resources.background == nullptr) return false;
    const auto projection = Render::GetLiveProjectionScreenOffset();
    resources.projection_x = projection.x;
    resources.projection_y = projection.y;
    Render::GamePages().Download(
        kMapClut, static_cast<std::uint16_t*>(resources.background));
    Render::GamePages().Download(
        kMapBackground,
        reinterpret_cast<std::uint16_t*>(
            static_cast<std::byte*>(resources.background) + kClutBytes));
    return true;
  }
  std::int32_t LoadBackground(bool begin) override {
    return context_ != nullptr
               ? LiveLoadBackgroundContext(*context_, screen_, begin ? 1 : 0)
               : LiveLoadBackground(begin ? 1 : 0);
  }
  std::int32_t LoadScene() override {
    return LiveLoadSceneMapOwned(context_, screen_);
  }
  void FadeBackground(bool fade) override {
    if (context_ != nullptr) {
      Framework::SetBackgroundFade(*context_, fade ? 1 : 0);
    } else {
      Framework::SetLiveBackgroundFade(fade ? 1 : 0);
    }
  }
  void SetFieldRendering(bool enabled) override {
    Field::LiveSetFieldRenderingEnabled(enabled ? 1 : 0);
    screen_.resources.field_hidden = !enabled;
  }
  void SetHudHidden(bool hidden) override {
    Battle::SetLiveHudHidden(hidden ? 1 : 0);
  }
  void SetHudSlide(std::int32_t offset) override {
    VS::Battle::hudSlideOffset = offset;
  }
  std::int32_t MenuRowsIdle() override {
    return context_ != nullptr ? Framework::AreMenuRowsIdle(*context_)
                               : Framework::AreLiveMenuRowsIdle();
  }
  std::int32_t UpdateMenu() override {
    return UpdateMapMenuLive(screen_, context_);
  }
  void RestoreMenuPriority() override {
    if (context_ != nullptr) {
      Framework::SetBackgroundPriority(*context_, kBackgroundOrderOffset,
                                       kBackgroundBrightness);
    } else {
      Framework::SetLiveBackgroundPriority(kBackgroundOrderOffset,
                                           kBackgroundBrightness);
    }
  }
  void ClearCommand() override {
    if (context_ != nullptr) {
      Framework::SetCommandLabel(*context_, Framework::MenuCommand::kNone);
    } else {
      Framework::SetLiveCommandLabel(Framework::MenuCommand::kNone);
    }
  }
  void ClearRows() override {
    if (context_ != nullptr) {
      Framework::ClearMenuExcept(*context_, Framework::kNoRow);
    } else {
      Framework::ClearLiveMenuExcept(Framework::kNoRow);
    }
  }
  bool RestoreBackground() override {
    const MapScreenResources& resources = screen_.resources;
    const auto bytes = Payload(resources.background);
    if (bytes.size() < kBackgroundBytes) return false;
    Render::GamePages().Fill(kLeftMargin, 0, 0, 0);
    Render::GamePages().Fill(kRightMargin, 0, 0, 0);
    Render::LoadLiveClutColors(
        static_cast<const std::uint16_t*>(resources.background),
        kBackgroundClutRow, 0, kMapClut.w);
    Render::GamePages().Upload(
        kMapBackground,
        reinterpret_cast<const std::uint16_t*>(bytes.data() + kClutBytes));
    return true;
  }
  bool ReleaseBackground() override {
    MapScreenResources& resources = screen_.resources;
    if (Payload(resources.background).size() < kBackgroundBytes) {
      return false;
    }
    memory::FreeLiveFromHighEnd(resources.background);
    resources.background = nullptr;
    Render::SetLiveProjectionScreenOffset(
        {resources.projection_x, resources.projection_y});
    return true;
  }
  void SetDestination(std::uint8_t menu) override {
    if (context_ != nullptr) {
      context_->state.control.current_menu = menu;
    } else {
      VS::Menu::Framework::SessionState().control.current_menu = menu;
    }
  }
  void ShowMenu() override {
    if (context_ != nullptr) {
      Framework::SetMenuVisible(*context_, 1);
    } else {
      VS::Menu::Framework::SessionState().main_menu.hide_menu = 0;
    }
  }

 private:
  MapScreenInstance& screen_;
  Framework::Context* context_;
};

bool RestoreAndReleaseScreenResources(MapScreenInstance& screen,
                                      Framework::Context* context) {
  LiveScreen host(screen, context);
  if (screen.resources.background != nullptr) {
    if (!host.RestoreBackground() || !host.ReleaseBackground()) return false;
    host.RestoreMenuPriority();
    host.FadeBackground(false);
    host.ShowMenu();
  }
  if (screen.resources.field_hidden) {
    host.SetHudHidden(false);
    host.SetHudSlide(0);
    host.SetFieldRendering(true);
    host.ClearCommand();
  }
  return true;
}

int UpdateMapMenuLive(MapScreenInstance& screen, Framework::Context* context) {
  try {
    const std::int32_t menu_state = screen.menu_state_initialized
                                        ? screen.menu.view.menu_state
                                        : AreaMap().menu_state;
    if (!screen.scene &&
        !(menu_state == kSceneReadPhase && screen.pending_scene)) {
      Refuse("UpdateMapMenu", "no open area or area being opened");
      return 0;
    }
    if (!screen.menu_state_initialized) {
      screen.menu = ReadState();
      screen.menu_state_initialized = true;
    }
    MapMenuState& state = screen.menu;
    LiveMapMenu host(state, screen, context);
    const auto buttons = VS::Input::LiveButtons();
    const auto sticks = VS::Input::LiveSticks();
    // MapInput's left fields hold the legacy l fields: the physical right
    // stick.
    const MapInput input{.pressed = buttons.pressed,
                         .held = buttons.previous,
                         .repeated = buttons.repeat,
                         .left_x = sticks.right.x,
                         .left_y = sticks.right.y,
                         .right_x = sticks.left.x,
                         .right_y = sticks.left.y,
                         .field_yaw = static_cast<std::uint16_t>(
                             VS::Render::FrameScratchpad().camera.angles.vy)};
    const auto result = UpdateMapMenu(host, state, input,
                                      {reinterpret_cast<const std::uint8_t*>(
                                           VS::State::stateFlags.map_paling),
                                       kSceneCount},
                                      screen.scene_rows);
    StoreState(state);
    if (!result) Refuse("UpdateMapMenu", "scene, selection or owned resource");
    return result.value_or(0);
  } catch (const std::exception& error) {
    Refuse("UpdateMapMenu", error.what());
    return 0;
  }
}

int UpdateScreenLive(MapScreenInstance& screen, std::uint8_t& step,
                     Framework::Context* context) {
  try {
    LiveScreen host(screen, context);
    const auto result = UpdateScreen(
        host, screen.screen, step,
        context != nullptr ? context->state.main_menu.background_fade_step
                           : VS::Menu::Framework::SessionState()
                                 .main_menu.background_fade_step);
    if (!result) Refuse("UpdateScreen", "background is not owned");
    return result.value_or(0);
  } catch (const std::exception& error) {
    Refuse("UpdateScreen", error.what());
    return 0;
  }
}

void ResetInstance(MapScreenInstance& instance) {
  instance.screen = {};
  instance.resources = {};
  instance.menu = {};
  instance.area_selection = {};
  instance.scene_rows.fill(0);
  instance.current_map_row = -1;
  instance.menu_state_initialized = false;
  instance.step = 0;
}

bool ReleaseMapScreenInstanceImpl(MapScreenInstance& instance,
                                  Framework::Context* context) {
  if (!DrainMapScreenLoadingLive(instance)) {
    Refuse("ReleaseScreen", "pending background read");
    return false;
  }
  ReleaseScene(instance.pending_scene);
  ReleaseScene(instance.scene);
  if (!RestoreAndReleaseScreenResources(instance, context)) {
    Refuse("ReleaseScreen", "screen resource");
    return false;
  }
  ResetInstance(instance);
  return true;
}
}  // namespace

// F02690: _setCamera, src/MENU/MENU5.PRG/4D8.c:948.
void LiveApplyCamera() {
  AreaMapState& area = AreaMap();
  const auto camera =
      ApplyCamera(AnglesOf(area.camera_angles), area.camera_distance,
                  AnglesOf(area.camera_pos));
  StoreAngles(area.camera_pos, camera.position);
  area.camera_transform = camera.transform;
}

// F02699: _darkenBackground, src/MENU/MENU5.PRG/4D8.c:1788.
void LiveDarkenBackground() {
  LiveFramebuffer host;
  if (!DarkenBackground(host, VS::Render::frameBuf != 0)) {
    Refuse("DarkenBackground", "packet capacity or ordering table");
  }
}

// F02702: _applyPalingScreenEffect, src/MENU/MENU5.PRG/4D8.c:1880.
void LiveDrawPalingDistortion() {
  DrawPalingDistortionFrame(AreaMap().menu_frames_counter);
}

int LiveUpdateOwnedScreen(MapScreenInstance& instance) {
  return UpdateScreenLive(instance, instance.step, nullptr);
}

int RunLiveScreen(Framework::Context& context,
                  Framework::OwnedScreen<MapScreenInstance>& owned_screen,
                  int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             context.state.submenu_states.size()) {
    Refuse("RunScreen", "submenu state outside the framework");
    return 0;
  }
  std::uint8_t& entry_state =
      context.state.submenu_states[static_cast<std::size_t>(state_index)];
  if (entry_state == 0) {
    if (context.host.HasItems(Framework::ItemList::kRows)) {
      static_cast<void>(Framework::CloseRowsAndRememberCursor(context));
    }
    owned_screen.DestroyWith([&](MapScreenInstance& screen) {
      if (!ReleaseMapScreenInstance(screen, context)) {
        VS::Core::LogError("menu.framework",
                           "map screen cleanup refused after exit");
        std::abort();
      }
    });
    return 0;
  }

  MapScreenInstance* current = owned_screen.Get();
  if (current == nullptr) current = &owned_screen.Enter();
  if (current->step == 0) current->step = entry_state;

  const int result = UpdateScreenLive(*current, current->step, &context);
  if (result == 0) {
    entry_state = current->step;
    return 0;
  }
  owned_screen.DestroyWith([&](MapScreenInstance& screen) {
    if (!ReleaseMapScreenInstance(screen, context)) {
      VS::Core::LogError("menu.framework",
                         "map screen cleanup refused after completion");
      std::abort();
    }
    if (context.host.HasItems(Framework::ItemList::kRows)) {
      static_cast<void>(Framework::CloseRowsAndRememberCursor(context));
    }
  });
  return Framework::ApplyScreenExit(
      context, state_index,
      {.outcome = Framework::ScreenOutcome::kReturn,
       .screen = Framework::Submenu::kMap});
}

std::span<const std::uint8_t> LiveMapPalingText() {
  if (!captionLoaded) {
    const auto* store = Content::DataStore::Get();
    const auto* entry = store ? store->Find("MENU/MENU5.PRG") : nullptr;
    std::array<std::uint8_t, kCaptionBytes> bytes{};
    if (entry == nullptr || !store->Read(*entry, kCaptionOffset, bytes)) {
      Refuse("PalingText", "original MENU5 caption is unavailable");
      return {};
    }
    const std::size_t start =
        (bytes[0] | (static_cast<std::size_t>(bytes[1]) << 8)) * 2;
    if (start < sizeof(std::uint16_t) || start >= bytes.size() ||
        std::find(bytes.begin() + static_cast<std::ptrdiff_t>(start),
                  bytes.end(), kTextEnd) == bytes.end()) {
      Refuse("PalingText", "caption offset or terminator");
      return {};
    }
    caption = bytes;
    captionStart = start;
    captionLoaded = true;
  }
  return std::span(caption).subspan(captionStart);
}

bool DrainMapTerminalLive() { return DrainMapLoadingLive(); }

bool ReleaseMapScreenInstance(MapScreenInstance& instance) {
  return ReleaseMapScreenInstanceImpl(instance, nullptr);
}

bool ReleaseMapScreenInstance(MapScreenInstance& instance,
                              Framework::Context& context) {
  return ReleaseMapScreenInstanceImpl(instance, &context);
}

bool DrainMapTerminalLive(MapScreenInstance& instance) {
  if (!DrainMapLoadingLive() || !DrainMapScreenLoadingLive(instance)) {
    Refuse("Drain", "cancel writes before releasing their destination");
    return false;
  }
  ReleaseScene(instance.pending_scene);
  ReleaseScene(instance.scene);
  if (!RestoreAndReleaseScreenResources(instance, nullptr)) {
    Refuse("Drain", "background is not owned");
    return false;
  }
  ResetInstance(instance);
  return true;
}

bool ResetMapTerminalColdState() {
  if (!DrainMapLoadingLive()) return false;
  ResetMapDrawingLive();
  Framework::EndProgramState(Framework::MenuProgram::kMenu5);
  ClearLiveMapTextBorrow(std::as_bytes(std::span(caption)));
  caption = {};
  captionStart = 0;
  captionLoaded = false;
  return true;
}

std::uint64_t MapTerminalLiveRefusalCount() noexcept { return refused; }
}  // namespace VS::Menu::map
