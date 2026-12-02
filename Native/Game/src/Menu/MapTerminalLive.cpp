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
#include "Battle/StatusEffects.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Gte.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Memory/WordCopyLive.hpp"
#include "Field/MapLive.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLiveState.hpp"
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
#include "Render/Display.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Gte::MATRIX;
using VS::Core::Gte::SetRotMatrix;
using VS::Core::Gte::SetTransMatrix;
using VS::Core::Gte::SVECTOR;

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
constexpr std::size_t kRoomNameBytes = 32;
constexpr int kSceneReadPhase = 4;
constexpr Render::PageSpace::Rect kMapClut{768, 227, 256, 1};
constexpr Render::PageSpace::Rect kMapBackground{672, 256, 96, 240};
constexpr Render::PageSpace::Rect kLeftMargin{640, 256, 32, 240};
constexpr Render::PageSpace::Rect kRightMargin{768, 256, 32, 240};

// The legacy entries' screen, MENU5.PRG program state: its reload drains the
// screen and restarts it.
struct LegacyTerminal {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu5};
  MapScreenInstance screen;

  void Release() {
    if (!DrainMapTerminalLive(screen)) {
      VS::Core::LogError("menu.map",
                         "map screen cleanup refused before MENU5 reload");
      std::abort();
    }
  }
};

[[nodiscard]] MapScreenInstance& LegacyScreen() {
  return Framework::ProgramState<LegacyTerminal>().screen;
}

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

std::optional<std::span<std::byte>> LoadedScene(void* scene_buffer) {
  const auto bound = BoundLiveMapScene(scene_buffer);
  const auto capacity = Payload(scene_buffer);
  if (!bound || bound->empty() || bound->size() > capacity.size()) {
    return std::nullopt;
  }
  return bound;
}

bool ReleaseScene(MapScreenInstance* screen = nullptr) {
  void*& scene_buffer =
      screen != nullptr ? screen->scene_buffer : VS::Battle::sceneBuffer;
  if (scene_buffer == nullptr) return true;
  void* const owned_buffer = scene_buffer;
  if (!LoadedScene(owned_buffer)) return false;
  const auto bytes = Payload(owned_buffer);
  ClearLiveMapTextBorrow(bytes);
  if (!Content::CancelLiveDiscWrites(bytes)) return false;
  Field::MapRoomName*& legacy_names = AreaMap().room_names_table;
  if (screen != nullptr) {
    if (legacy_names == screen->room_names) legacy_names = nullptr;
    screen->room_names = nullptr;
  } else {
    legacy_names = nullptr;
  }
  ForgetLiveMapScene(owned_buffer);
  if (VS::Battle::sceneBuffer == owned_buffer) {
    VS::Battle::sceneBuffer = nullptr;
  }
  memory::FreeLiveFromHighEnd(owned_buffer);
  scene_buffer = nullptr;
  return true;
}

bool ShowRoomText(std::int32_t room, Field::MapRoomName* room_names,
                  void* scene_buffer) {
  const auto bytes = LoadedScene(scene_buffer);
  if (!bytes || bytes->size() < sizeof(std::int32_t) || room < 0 ||
      room_names == nullptr) {
    return false;
  }
  std::int32_t count = 0;
  std::memcpy(&count, bytes->data(), sizeof(count));
  if (room >= count) return false;
  const auto first = reinterpret_cast<std::uintptr_t>(bytes->data());
  const auto names = reinterpret_cast<std::uintptr_t>(room_names);
  if (names < first || names - first > bytes->size()) return false;
  const auto start = static_cast<std::size_t>(names - first);
  if (static_cast<std::size_t>(room) >=
      (bytes->size() - start) / Field::kMapSceneRoomNameBytes) {
    return false;
  }
  const auto name = bytes->subspan(
      start + static_cast<std::size_t>(room) * Field::kMapSceneRoomNameBytes,
      kRoomNameBytes);
  if (std::ranges::find(name, static_cast<std::byte>(kTextEnd)) == name.end()) {
    return false;
  }
  SetLiveTextBoxText(0, reinterpret_cast<char*>(name.data()));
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
  MATRIX matrix{};
  Core::Math::StoreTransform(matrix, camera.transform);
  SetRotMatrix(&matrix);
  SetTransMatrix(&matrix);
}

class LiveFrame final : public MapFrameHost {
 public:
  LiveFrame(Framework::Context* context, SceneMapView* view, void* scene_buffer)
      : context_(context), view_(view), scene_buffer_(scene_buffer) {}

  void DrawControls() override {
    if (view_ != nullptr) {
      LiveDrawControlsOwned(context_, *view_);
    } else if (context_ != nullptr) {
      LiveDrawControlsContext(*context_);
    } else {
      LiveDrawControls();
    }
  }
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
    DrawPalingDistortionFrame(view_ != nullptr ? view_->menu_frames
                                               : AreaMap().menu_frames_counter);
  }
  void SetPalingCaption() override {
    const auto text = LiveMapPalingText();
    if (!text.empty()) {
      SetLiveTextBoxText(
          0, reinterpret_cast<char*>(caption.data() + captionStart));
    }
  }
  void ApplyView() override {
    if (view_ != nullptr) {
      ApplyCameraView(*view_);
    } else {
      LiveApplyCamera();
    }
  }
  void Darken() override { LiveDarkenBackground(); }
  void DrawRooms() override {
    if (LoadedScene(scene_buffer_)) {
      auto* const scene = static_cast<Field::MapScene*>(scene_buffer_);
      if (view_ != nullptr) {
        LiveDrawVisitedRoomsOwned(scene, *view_, context_);
      } else {
        LiveDrawVisitedRooms(scene);
      }
    } else {
      Refuse("DrawRooms", "no owned loaded scene");
    }
  }

 private:
  Framework::Context* context_;
  SceneMapView* view_;
  void* scene_buffer_;
};

void DrawMapFrame(Framework::Context* context, SceneMapView* view,
                  void* scene_buffer);

class LiveMapMenu final : public MapMenuHost {
 public:
  LiveMapMenu(MapMenuState& state, MapScreenInstance& screen, bool owns_state,
              Framework::Context* context)
      : state_(state),
        screen_(screen),
        owns_state_(owns_state),
        context_(context) {}

  void SetFarColorBlack() override { VS::Core::Gte::SetFarColor(0, 0, 0); }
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
    bool shown = false;
    Field::MapRoomName* const names =
        owns_state_ ? screen_.room_names : AreaMap().room_names_table;
    if (owns_state_) {
      shown = ShowRoomText(room, names, SceneBuffer());
    } else {
      Call([&] { shown = ShowRoomText(room, names, SceneBuffer()); });
    }
    return shown;
  }
  void DismissRoomText() override { DismissLiveTextBox(0); }
  std::int32_t PollAreas(bool initialize) override {
    int result = kAreaSelectionPending;
    if (context_ != nullptr) {
      result = LiveUpdateAreaSelectionContext(*context_, screen_,
                                              initialize ? 1 : 0);
    } else {
      Call([&] { result = LiveUpdateAreaSelection(initialize ? 1 : 0); });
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
  bool BeginSceneRead(std::int32_t scene, DiscFileRange file) override {
    PendingSceneRead& pending = screen_.pending_scene;
    if (pending.destination != nullptr || pending.request != nullptr ||
        !ValidScene(scene)) {
      return false;
    }
    auto* destination =
        memory::AllocateLiveFromHighEnd(static_cast<std::size_t>(file.bytes));
    if (destination == nullptr) return false;
    const auto* original_file = &kSceneArmFiles[scene];
    auto* request = Content::AllocateLiveDiscRequest(original_file);
    if (request != nullptr) {
      Content::EnqueueLiveDiscRequest(request, destination);
    } else {
      request =
          Content::CompleteLiveRefusedDiscRequest(original_file, destination);
    }
    pending = {request, Content::LiveDiscRequestGeneration(request),
               destination, file};
    if (!owns_state_) {
      AreaMap().arm_file_buff = destination;
      AreaMap().scene_cd_queue_slot = request;
    }
    return request != nullptr;
  }
  std::int32_t SceneReadState() override {
    const PendingSceneRead& pending = screen_.pending_scene;
    if (pending.read_completed && pending.destination != nullptr) {
      return kDiscReadLoaded;
    }
    if (pending.request == nullptr || pending.generation == 0 ||
        Content::LiveDiscRequestGeneration(pending.request) !=
            pending.generation) {
      Refuse("SceneReadState", "missing or reused request");
      return std::to_underlying(VS::Content::DiscRequestState::kError);
    }
    return std::to_underlying(pending.request->state);
  }
  bool InstallSceneRead(std::int32_t scene, DiscFileRange file) override {
    PendingSceneRead& pending = screen_.pending_scene;
    if (!ValidScene(scene) || pending.file != file ||
        SceneReadState() != kDiscReadLoaded) {
      return false;
    }
    const auto bytes = Payload(pending.destination);
    if (file.bytes <= 0 ||
        static_cast<std::size_t>(file.bytes) > bytes.size() ||
        !Field::IsValidMapScene(
            bytes.first(static_cast<std::size_t>(file.bytes)))) {
      return false;
    }
    if (!pending.read_completed) {
      Content::ReleaseLiveDiscRequest(pending.request);
      pending.request = nullptr;
      pending.generation = 0;
      pending.read_completed = true;
      if (!owns_state_) AreaMap().scene_cd_queue_slot = nullptr;
    }
    if (!ReleaseScene(owns_state_ ? &screen_ : nullptr)) return false;
    auto* destination =
        memory::AllocateLiveFromHighEnd(static_cast<std::size_t>(file.bytes));
    if (destination == nullptr) return false;
    memory::CopyLiveAlignedWords(destination, pending.destination, file.bytes);
    memory::FreeLiveFromHighEnd(pending.destination);
    pending = {};
    if (!owns_state_) AreaMap().arm_file_buff = nullptr;
    SceneBuffer() = destination;
    if (!owns_state_) VS::Battle::sceneBuffer = destination;
    BindLiveMapScene(destination, static_cast<std::size_t>(file.bytes));
    Field::MapRoomName* const names = Field::ResolveLiveSceneRoomData(
        destination, static_cast<std::size_t>(file.bytes));
    if (owns_state_) {
      screen_.room_names = names;
    } else {
      AreaMap().room_names_table = names;
    }
    Field::RestoreLiveSceneRoomVisits(destination,
                                      static_cast<std::size_t>(file.bytes));
    const auto scale_rooms = [&] {
      LiveScaleRoomVertices(static_cast<Field::MapScene*>(destination),
                            kMapRoomScale);
    };
    if (owns_state_) {
      scale_rooms();
    } else {
      Call(scale_rooms);
    }
    return true;
  }
  bool FreeScene() override {
    return ReleaseScene(owns_state_ ? &screen_ : nullptr);
  }
  std::int32_t InitialRoom() override {
    if (owns_state_) {
      return LiveInitialRoomIndexOwned(
          static_cast<Field::MapScene*>(SceneBuffer()),
          state_.view.current_scene_room);
    }
    int room = 0;
    Call([&] {
      room = LiveInitialRoomIndex(static_cast<Field::MapScene*>(SceneBuffer()));
    });
    return room;
  }
  void CenterOnRoom(std::int32_t room) override {
    auto* const scene = static_cast<Field::MapScene*>(SceneBuffer());
    if (owns_state_) {
      LiveCenterOnRoomOwned(scene, room, state_.view.center_point);
    } else {
      Call([&] { LiveCenterOnRoom(scene, room); });
    }
  }
  std::int32_t SelectRoom(std::int32_t direction,
                          std::int32_t current) override {
    state_.view.current_room = current;
    if (owns_state_) {
      const auto selected = LiveSelectAdjacentVisitedRoomOwned(
          static_cast<Field::MapScene*>(SceneBuffer()), current, direction,
          screen_.room_names);
      if (selected.has_value()) state_.view.current_room = *selected;
    } else {
      Call([&] { LiveSelectAdjacentVisitedRoom(direction); });
    }
    return state_.view.current_room;
  }
  void SetCenterTarget(std::int32_t room) override {
    auto* const scene = static_cast<Field::MapScene*>(SceneBuffer());
    if (owns_state_) {
      LiveSetRoomCenterTargetOwned(scene, room, state_.view.center_point);
    } else {
      Call([&] { LiveSetRoomCenterTarget(scene, room); });
    }
  }
  void DrawFrame() override {
    if (owns_state_) {
      DrawMapFrame(context_, &state_.view, SceneBuffer());
    } else {
      Call([&] { DrawMapFrame(context_, nullptr, SceneBuffer()); });
    }
  }
  void AnimateCentering() override {
    auto* const scene = static_cast<Field::MapScene*>(SceneBuffer());
    if (owns_state_) {
      LiveAnimateCenteringOwned(scene, state_.view.center_point);
    } else {
      Call([&] { LiveAnimateCentering(scene); });
    }
  }

 private:
  void*& SceneBuffer() {
    return owns_state_ ? screen_.scene_buffer : VS::Battle::sceneBuffer;
  }

  // Drawing, selection and navigation own parts of the same view. Publish
  // before calling them and read back their changes before continuing.
  template <typename Function>
  void Call(Function&& function) {
    StoreState(state_);
    std::forward<Function>(function)();
    state_ = ReadState();
  }
  MapMenuState& state_;
  MapScreenInstance& screen_;
  bool owns_state_;
  Framework::Context* context_;
};

int UpdateMapMenuLive(MapScreenInstance& screen, bool owns_menu_state,
                      Framework::Context* context);

class LiveScreen final : public MapScreenHost {
 public:
  LiveScreen(MapScreenInstance& screen, bool owns_menu_state,
             Framework::Context* context)
      : screen_(screen), owns_menu_state_(owns_menu_state), context_(context) {}

  bool CaptureBackground() override {
    MapScreenResources& resources = screen_.resources;
    if (resources.background != nullptr) return false;
    if (owns_menu_state_) {
      screen_.current_map_row = -1;
    } else {
      AreaMap().current_map_row = -1;
    }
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
    return owns_menu_state_ ? LiveLoadSceneMapOwned(context_, screen_)
                            : LiveLoadSceneMap();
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
    return UpdateMapMenuLive(screen_, owns_menu_state_, context_);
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
    Render::LoadLiveFrameViewMatrix();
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
  bool owns_menu_state_;
  Framework::Context* context_;
};

bool DrainPendingScene(MapScreenInstance& screen, bool owns_state) {
  PendingSceneRead& pending = screen.pending_scene;
  if (pending.destination == nullptr) return true;
  const auto bytes = Payload(pending.destination);
  if (bytes.empty() || !Content::CancelLiveDiscWrites(bytes)) return false;
  if (pending.generation != 0 && Content::LiveDiscRequestGeneration(
                                     pending.request) == pending.generation) {
    Content::ReleaseLiveDiscRequest(pending.request);
  }
  if (!owns_state && AreaMap().scene_cd_queue_slot == pending.request) {
    AreaMap().scene_cd_queue_slot = nullptr;
  }
  if (!owns_state && AreaMap().arm_file_buff == pending.destination) {
    AreaMap().arm_file_buff = nullptr;
  }
  memory::FreeLiveFromHighEnd(pending.destination);
  pending = {};
  return true;
}

bool RestoreAndReleaseScreenResources(MapScreenInstance& screen,
                                      Framework::Context* context) {
  LiveScreen host(screen, true, context);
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

int UpdateMapMenuLive(MapScreenInstance& screen, bool owns_menu_state,
                      Framework::Context* context) {
  try {
    const PendingSceneRead& pending = screen.pending_scene;
    void* const scene_buffer =
        owns_menu_state ? screen.scene_buffer : VS::Battle::sceneBuffer;
    if (!LoadedScene(scene_buffer) &&
        !(AreaMap().menu_state == kSceneReadPhase && pending.read_completed &&
          !Payload(pending.destination).empty())) {
      Refuse("UpdateMapMenu",
             "no owned loaded scene or completed staging read");
      return 0;
    }
    if (!owns_menu_state || !screen.menu_state_initialized) {
      screen.menu = ReadState();
      screen.menu_state_initialized = owns_menu_state;
    }
    MapMenuState& state = screen.menu;
    LiveMapMenu host(state, screen, owns_menu_state, context);
    const MapInput input{
        .pressed = VS::Input::buttonsPressed,
        .held = static_cast<std::uint32_t>(VS::Input::previousButtons),
        .repeated = static_cast<std::uint32_t>(VS::Input::buttonRepeat),
        .left_x = static_cast<std::uint8_t>(VS::Input::stickPosBuf.l_stick_x),
        .left_y = static_cast<std::uint8_t>(VS::Input::stickPosBuf.l_stick_y),
        .right_x = static_cast<std::uint8_t>(VS::Input::stickPosBuf.r_stick_x),
        .right_y = static_cast<std::uint8_t>(VS::Input::stickPosBuf.r_stick_y),
        .field_yaw = static_cast<std::uint16_t>(
            VS::Render::FrameScratchpad().camera.angles.vy)};
    std::array<DiscFileRange, kSceneCount> files{};
    for (std::size_t index = 0; index < files.size(); ++index) {
      files[index] = {kSceneArmFiles[index].lba, kSceneArmFiles[index].size};
    }
    const std::span<const std::int32_t> area_rows =
        owns_menu_state
            ? std::span<const std::int32_t>{screen.scene_rows}
            : std::span<const std::int32_t>{AreaMap().scene_row_id_map};
    const auto result = UpdateMapMenu(host, state, input,
                                      {reinterpret_cast<const std::uint8_t*>(
                                           VS::State::stateFlags.map_paling),
                                       kSceneCount},
                                      area_rows, files);
    StoreState(state);
    if (!result) Refuse("UpdateMapMenu", "scene, selection or owned resource");
    return result.value_or(0);
  } catch (const std::exception& error) {
    Refuse("UpdateMapMenu", error.what());
    return 0;
  }
}

void DrawMapFrame(Framework::Context* context, SceneMapView* view,
                  void* scene_buffer) {
  const std::int32_t scene =
      view != nullptr ? view->current_scene : AreaMap().current_scene;
  const std::int32_t paling =
      view != nullptr ? view->is_paling : AreaMap().is_paling;
  if (!ValidScene(scene)) {
    Refuse("DrawFrame", "scene outside Paling flags");
    return;
  }
  LiveFrame host(context, view, scene_buffer);
  if (!DrawFrame(host, VS::State::stateFlags.map_paling[scene] != 0,
                 paling != 0)) {
    Refuse("DrawFrame", "mask command has no frame capacity");
  }
}
}  // namespace

// F02689: _renderScreen, src/MENU/MENU5.PRG/4D8.c:905.
void LiveDrawFrame() {
  DrawMapFrame(nullptr, nullptr, VS::Battle::sceneBuffer);
}

// F02690: _setCamera, src/MENU/MENU5.PRG/4D8.c:948.
void LiveApplyCamera() {
  AreaMapState& area = AreaMap();
  const auto camera =
      ApplyCamera(AnglesOf(area.camera_angles), area.camera_distance,
                  AnglesOf(area.camera_pos));
  StoreAngles(area.camera_pos, camera.position);
  MATRIX matrix{};
  Core::Math::StoreTransform(matrix, camera.transform);
  SetRotMatrix(&matrix);
  SetTransMatrix(&matrix);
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

// F04151: _menuManager, src/MENU/MENU5.PRG/4D8.c:523.
int LiveUpdateMapMenu() {
  return UpdateMapMenuLive(LegacyScreen(), false, nullptr);
}

namespace {
int UpdateScreenLive(MapScreenInstance& screen, std::uint8_t& step,
                     bool owns_menu_state, Framework::Context* context) {
  try {
    LiveScreen host(screen, owns_menu_state, context);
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
}  // namespace

// F04149: vs_menu5_exec, src/MENU/MENU5.PRG/4D8.c:240.
int LiveUpdateScreen(unsigned char* step) {
  if (step == nullptr) {
    Refuse("UpdateScreen", "missing step");
    return 0;
  }
  MapScreenInstance& legacy = LegacyScreen();
  const int result = UpdateScreenLive(legacy, *step, false, nullptr);
  if (result != 0) {
    legacy.menu = {};
    legacy.menu_state_initialized = false;
  }
  return result;
}

int LiveUpdateOwnedScreen(MapScreenInstance& instance) {
  return UpdateScreenLive(instance, instance.step, true, nullptr);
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

  const int result = UpdateScreenLive(*current, current->step, true, &context);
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

bool DrainMapTerminalLive() { return DrainMapTerminalLive(LegacyScreen()); }

namespace {
bool ReleaseMapScreenInstanceImpl(MapScreenInstance& instance,
                                  Framework::Context* context) {
  if (!DrainMapScreenLoadingLive(instance) ||
      !DrainPendingScene(instance, true) || !ReleaseScene(&instance) ||
      !RestoreAndReleaseScreenResources(instance, context)) {
    Refuse("ReleaseScreen", "pending scene or screen resource");
    return false;
  }
  instance.screen = {};
  instance.resources = {};
  instance.menu = {};
  instance.area_selection = {};
  instance.scene_rows.fill(0);
  instance.current_map_row = -1;
  instance.scene_buffer = nullptr;
  instance.room_names = nullptr;
  instance.menu_state_initialized = false;
  instance.step = 0;
  return true;
}
}  // namespace

bool ReleaseMapScreenInstance(MapScreenInstance& instance) {
  return ReleaseMapScreenInstanceImpl(instance, nullptr);
}

bool ReleaseMapScreenInstance(MapScreenInstance& instance,
                              Framework::Context& context) {
  return ReleaseMapScreenInstanceImpl(instance, &context);
}

bool DrainMapTerminalLive(MapScreenInstance& instance) {
  MapScreenInstance* const scene_owner =
      &instance == &LegacyScreen() ? nullptr : &instance;
  void* const scene_buffer = scene_owner != nullptr ? scene_owner->scene_buffer
                                                    : VS::Battle::sceneBuffer;
  if (scene_buffer != nullptr && !LoadedScene(scene_buffer)) {
    Refuse("Drain", "scene alias does not identify the bound allocation");
    return false;
  }
  ClearLiveMapTextBorrow(Payload(scene_buffer));
  if (!DrainMapLoadingLive() || !DrainMapScreenLoadingLive(instance) ||
      !DrainPendingScene(instance, scene_owner != nullptr) ||
      !ReleaseScene(scene_owner)) {
    Refuse("Drain", "cancel writes before releasing their destination");
    return false;
  }
  if (!RestoreAndReleaseScreenResources(instance, nullptr)) {
    Refuse("Drain", "background is not owned");
    return false;
  }
  if (scene_owner == nullptr) AreaMap().room_names_table = nullptr;
  instance.screen = {};
  instance.resources = {};
  instance.menu = {};
  instance.area_selection = {};
  instance.scene_rows.fill(0);
  instance.current_map_row = -1;
  instance.scene_buffer = nullptr;
  instance.room_names = nullptr;
  instance.menu_state_initialized = false;
  instance.step = 0;
  return true;
}

bool ResetMapTerminalColdState() {
  if (!DrainMapTerminalLive(LegacyScreen())) return false;
  ResetMapDrawingLive();
  Framework::EndProgramState(Framework::MenuProgram::kMenu5);
  ClearLiveMapTextBorrow(std::as_bytes(std::span(caption)));
  caption = {};
  captionStart = 0;
  captionLoaded = false;
  return true;
}

const MapScreenState& LiveMapScreenState() noexcept {
  return LegacyScreen().screen;
}

std::uint64_t MapTerminalLiveRefusalCount() noexcept { return refused; }
}  // namespace VS::Menu::map
