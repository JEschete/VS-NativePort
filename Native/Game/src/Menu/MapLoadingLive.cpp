// Hand-maintained (tools/port/owned.csv).
#include "Menu/MapLoadingLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Battle/StatusEffects.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/MapLive.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapNavigationLive.hpp"
#include "Menu/MapSceneStorageLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Render/Camera.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Menu::map {
namespace {
// mapNames' halfwords: the offsets, then the names.
constexpr std::size_t kMapNameHalfwords = std::size(mapNames);
// A chooser row's two menu text entries: the name and no description.
constexpr std::size_t kMenuTextPerRow = 2;

static_assert(sizeof(VS::Content::DiscFile) == sizeof(DiscFileRange));
static_assert(sizeof(VS::State::stateFlags.map_paling) == kSceneCount);

std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("menu", "map loading: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

// Scene `scene`'s name in mapNames, or null when the scene or its
// offset is outside the table.
[[nodiscard]] char* AreaNameOf(std::int32_t scene) {
  if (scene < 0 || static_cast<std::size_t>(scene) >= kMapNameHalfwords) {
    return nullptr;
  }
  const std::size_t offset = mapNames[scene];
  if (offset >= kMapNameHalfwords) return nullptr;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return reinterpret_cast<char*>(&mapNames[offset]);
}

[[nodiscard]] std::span<const std::uint8_t> AreaNameBytes(std::int32_t scene) {
  if (scene < 0 || static_cast<std::size_t>(scene) >= kMapNameHalfwords) {
    return {};
  }
  const std::size_t offset = mapNames[scene];
  if (offset >= kMapNameHalfwords) return {};
  const auto* const text =
      reinterpret_cast<const std::uint8_t*>(&mapNames[offset]);
  const std::size_t available =
      (kMapNameHalfwords - offset) * sizeof(mapNames[0]);
  return {text, std::min(available, Render::kTrustedEncodedTextBytes)};
}

[[nodiscard]] std::span<const DiscFileRange> SceneFiles() {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return {reinterpret_cast<const DiscFileRange*>(kSceneArmFiles),
          static_cast<std::size_t>(kSceneCount)};
}

// vs_getXY: the packed VRAM position or size word.
[[nodiscard]] int PackedPair(std::int32_t low, std::int32_t high) {
  constexpr std::uint32_t kHalfBits = 16U;
  constexpr std::uint32_t kHalfMask = 0xFFFFU;
  return static_cast<int>((static_cast<std::uint32_t>(high) << kHalfBits) |
                          (static_cast<std::uint32_t>(low) & kHalfMask));
}

[[nodiscard]] VS::Content::DiscFile DiscFileOf(DiscFileRange file) {
  return {.lba = file.sector, .size = file.bytes};
}

class LiveAreaMenu final : public AreaMenuHost {
 public:
  explicit LiveAreaMenu(char** menu_text) : menu_text_(menu_text) {}

  void ListAreas(std::span<const std::int32_t> areas) override {
    listed_text_.assign(kSceneCount * kMenuTextPerRow, nullptr);
    for (std::size_t row = 0; row < areas.size(); ++row) {
      listed_text_[row * kMenuTextPerRow] = AreaNameOf(areas[row]);
    }
    menu_text_ = listed_text_.data();
  }
  void SetAreaCursor(AreaListCursor cursor) override {
    VS::Menu::Framework::SessionMenuMemory().cursor_memories[0] = cursor.row;
    VS::Menu::Framework::SessionMenuMemory().cursor_memories[1] =
        cursor.first_row;
  }
  std::uint8_t AreaCursorRow() override {
    return VS::Menu::Framework::SessionMenuMemory().cursor_memories[0];
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t setting) override {
    VS::Input::settings.cursor_memory = static_cast<char>(setting);
  }
  void ShowAreaRows(std::int32_t row_info,
                    std::span<const std::int32_t> row_types) override {
    std::vector<int> types(row_types.begin(), row_types.end());
    int no_rows = 0;
    Framework::CreateLiveMenuRows(static_cast<int>(row_types.size()), row_info,
                                  menu_text_,
                                  types.empty() ? &no_rows : types.data());
  }
  std::int32_t SelectedRow() override { return Framework::LiveSelectedRow(); }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearLiveMenuExcept(row);
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    Framework::FlyOutLiveRowsAndHoistSelection(row, offset);
  }

 private:
  char** menu_text_;
  std::vector<char*> listed_text_;
};

class ContextAreaMenu final : public AreaMenuHost {
 public:
  explicit ContextAreaMenu(Framework::Context& context) : context_(context) {}

  void ListAreas(std::span<const std::int32_t> areas) override {
    row_texts_.assign(areas.size(), {});
    for (std::size_t row = 0; row < areas.size(); ++row) {
      row_texts_[row].name = AreaNameBytes(areas[row]);
    }
  }
  void SetAreaCursor(AreaListCursor cursor) override {
    const auto memory = context_.host.MenuMemory();
    if (memory.size() < 2) {
      context_.host.Refuse("map area cursor memory is unavailable");
      return;
    }
    memory[0] = cursor.row;
    memory[1] = cursor.first_row;
  }
  std::uint8_t AreaCursorRow() override {
    const auto memory = context_.host.MenuMemory();
    if (memory.empty()) {
      context_.host.Refuse("map area cursor memory is unavailable");
      return 0;
    }
    return memory[0];
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t setting) override {
    VS::Input::settings.cursor_memory = static_cast<char>(setting);
  }
  void ShowAreaRows(std::int32_t row_info,
                    std::span<const std::int32_t> row_types) override {
    if (row_types.size() > row_texts_.size()) {
      context_.host.Refuse("map area row text count is too small");
      return;
    }
    Framework::CreateMenuRows(
        context_, static_cast<int>(row_types.size()), row_info,
        std::span<const Framework::RowText>(row_texts_).first(row_types.size()),
        row_types);
  }
  std::int32_t SelectedRow() override {
    return Framework::GetSelectedRow(context_);
  }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearMenuExcept(context_, row);
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    Framework::FlyOutRowsAndHoistSelection(context_, row, offset);
  }

 private:
  Framework::Context& context_;
  std::vector<Framework::RowText> row_texts_;
};

class LiveMenuReady final : public MenuReadyHost {
 public:
  std::int32_t MenuRowsIdle() override {
    return Framework::AreLiveMenuRowsIdle();
  }
};

// The legacy entries' loads and area chooser, MENU5.PRG program state: its
// reload drains the loads and restarts them.
struct LegacyLoads {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu5};
  MapBackgroundLoad background;
  MapInitialSceneRead initial_scene_read;
  AreaSelection area_selection;

  void Release();
};

[[nodiscard]] LegacyLoads& Legacy() {
  return Framework::ProgramState<LegacyLoads>();
}

class LiveBackground final : public BackgroundLoadHost {
 public:
  explicit LiveBackground(MapBackgroundLoad& state,
                          Framework::Context* context = nullptr)
      : state_(state), context_(context) {}

  void AllocateBackgroundRead(DiscFileRange file) override {
    state_.file = DiscFileOf(file);
    state_.request = Content::AllocateLiveDiscRequest(&state_.file);
    state_.generation = Content::LiveDiscRequestGeneration(state_.request);
  }
  void AllocateBackgroundImage(std::int32_t bytes) override {
    state_.image =
        Core::Memory::AllocateLiveFromHighEnd(static_cast<std::size_t>(bytes));
  }
  void EnqueueBackgroundRead() override {
    if (state_.request != nullptr) {
      Content::EnqueueLiveDiscRequest(state_.request, state_.image);
    } else {
      state_.request =
          Content::CompleteLiveRefusedDiscRequest(&state_.file, state_.image);
    }
    state_.generation = Content::LiveDiscRequestGeneration(state_.request);
  }
  std::int32_t BackgroundReadState() override {
    if (state_.request == nullptr || state_.generation == 0 ||
        Content::LiveDiscRequestGeneration(state_.request) !=
            state_.generation) {
      Refuse("LoadBackground", "missing or reused background read");
      return std::to_underlying(VS::Content::DiscRequestState::kFree);
    }
    return std::to_underlying(state_.request->state);
  }
  void ReleaseBackgroundRead() override {
    Content::ReleaseLiveDiscRequest(state_.request);
    state_.request = nullptr;
    state_.generation = 0;
  }
  void LoadBackgroundClut(std::int32_t row, std::int32_t first,
                          std::int32_t count) override {
    Render::LoadLiveClutColors(Image(), static_cast<std::uint32_t>(row),
                               static_cast<std::uint32_t>(first),
                               static_cast<std::uint32_t>(count));
  }
  void UploadBackground(std::int32_t x, std::int32_t y, std::int32_t offset,
                        std::int32_t width, std::int32_t height) override {
    Render::UploadLiveImageRectangle(PackedPair(x, y),
                                     std::next(Image(), offset),
                                     PackedPair(width, height));
  }
  void SetBackgroundPriority(std::int32_t order_offset,
                             std::int32_t brightness) override {
    if (context_ != nullptr) {
      Framework::SetBackgroundPriority(*context_, order_offset, brightness);
    } else {
      Framework::SetLiveBackgroundPriority(order_offset, brightness);
    }
  }
  void FreeBackgroundImage() override {
    if (state_.image == nullptr) {
      Refuse("LoadBackground", "background image already freed");
      return;
    }
    Core::Memory::FreeLiveFromHighEnd(state_.image);
    state_.image = nullptr;
  }

 private:
  MapBackgroundLoad& state_;
  Framework::Context* context_;

  [[nodiscard]] const std::uint16_t* Image() const {
    return static_cast<const std::uint16_t*>(state_.image);
  }
};

class LiveSceneMap final : public SceneMapHost {
 public:
  LiveSceneMap(MapInitialSceneRead& state, SceneMapView& view,
               void*& scene_buffer, Field::MapRoomName*& room_names,
               bool legacy, Framework::Context* context = nullptr)
      : state_(state),
        view_(view),
        scene_buffer_(scene_buffer),
        room_names_(room_names),
        legacy_(legacy),
        context_(context) {}

  bool HasSceneBuffer() override { return scene_buffer_ != nullptr; }
  std::uint16_t CameraYaw() override {
    return static_cast<std::uint16_t>(
        VS::Render::FrameScratchpad().camera.angles.vy);
  }
  std::int32_t CurrentSceneId() override { return Field::LiveCurrentSceneId(); }
  void AllocateSceneBuffer(std::int32_t bytes) override {
    scene_buffer_ =
        Core::Memory::AllocateLiveFromHighEnd(static_cast<std::size_t>(bytes));
    if (legacy_) VS::Battle::sceneBuffer = scene_buffer_;
    BindLiveMapScene(scene_buffer_, static_cast<std::size_t>(bytes));
  }
  void AllocateSceneRead(std::int32_t scene) override {
    file_ = &kSceneArmFiles[scene];
    state_.request = Content::AllocateLiveDiscRequest(file_);
  }
  void EnqueueSceneRead() override {
    if (state_.request != nullptr) {
      Content::EnqueueLiveDiscRequest(state_.request, scene_buffer_);
    } else {
      state_.request =
          Content::CompleteLiveRefusedDiscRequest(file_, scene_buffer_);
    }
    state_.generation = Content::LiveDiscRequestGeneration(state_.request);
    state_.destination = scene_buffer_;
    state_.bytes = static_cast<std::size_t>(file_->size);
    if (legacy_) AreaMap().scene_cd_queue_slot = state_.request;
  }
  std::int32_t SceneReadState() override {
    if (state_.request == nullptr || state_.generation == 0 ||
        Content::LiveDiscRequestGeneration(state_.request) !=
            state_.generation) {
      Refuse("LoadSceneMap", "missing or reused scene read");
      return std::to_underlying(VS::Content::DiscRequestState::kFree);
    }
    return std::to_underlying(state_.request->state);
  }
  void ReleaseSceneRead() override {
    Content::ReleaseLiveDiscRequest(state_.request);
    if (legacy_ && AreaMap().scene_cd_queue_slot == state_.request) {
      AreaMap().scene_cd_queue_slot = nullptr;
    }
    state_ = {};
  }
  void ResolveRoomNames() override {
    room_names_ = Field::ResolveLiveSceneRoomData(scene_buffer_, SceneBytes());
  }
  void RestoreRoomVisits() override {
    Field::RestoreLiveSceneRoomVisits(scene_buffer_, SceneBytes());
  }
  void ScaleRooms(std::int32_t factor) override {
    LiveScaleRoomVertices(Scene(), factor);
  }
  std::int32_t InitialRoom() override {
    return legacy_
               ? LiveInitialRoomIndex(Scene())
               : LiveInitialRoomIndexOwned(Scene(), view_.current_scene_room);
  }
  void CenterOnRoom(std::int32_t room) override {
    view_.current_room = room;
    if (legacy_) {
      AreaMap().current_room_index = room;
      LiveCenterOnRoom(Scene(), room);
    } else {
      LiveCenterOnRoomOwned(Scene(), room, view_.center_point);
    }
  }
  void SetFogNear(std::int32_t near_distance) override {
    Render::SetLiveFogNearDistance(near_distance,
                                   VS::Render::projectionDistance);
  }
  void SetFarColor(std::int32_t red, std::int32_t green,
                   std::int32_t blue) override {
    VS::Render::SetLiveFarColor(red, green, blue);
  }
  void ShowAreaName(std::int32_t scene, std::int32_t font_color) override {
    if (context_ != nullptr) {
      LiveShowAreaNameContext(*context_, scene, static_cast<char>(font_color));
    } else {
      LiveShowAreaName(AreaNameOf(scene), static_cast<char>(font_color));
    }
  }

 private:
  MapInitialSceneRead& state_;
  SceneMapView& view_;
  void*& scene_buffer_;
  Field::MapRoomName*& room_names_;
  bool legacy_;
  Framework::Context* context_;

  [[nodiscard]] Field::MapScene* Scene() const {
    return static_cast<Field::MapScene*>(scene_buffer_);
  }
  // The loaded scene's ARM file size (the owned view is checked before
  // polling).
  [[nodiscard]] std::size_t SceneBytes() const {
    return static_cast<std::size_t>(kSceneArmFiles[view_.current_scene].size);
  }

  const VS::Content::DiscFile* file_ = nullptr;
};

[[nodiscard]] SceneMapView ViewOfGlobals() {
  const AreaMapState& area = AreaMap();
  const auto angles = [](const SVECTOR& value) {
    return MapAngles{
        .x = value.vx, .y = value.vy, .z = value.vz, .pad = value.pad};
  };
  return {.trigger_hide_ui = area.trigger_hide_ui,
          .hide_ui = area.hide_ui,
          .camera_angles = angles(area.camera_angles),
          .camera_position = angles(area.camera_pos),
          .center_point = {.x = area.center_point.vx,
                           .y = area.center_point.vy,
                           .z = area.center_point.vz},
          .current_room = area.current_room_index,
          .current_scene_room = area.is_current_scene,
          .current_scene = area.current_scene,
          .current_scene_row = area.current_scene_row,
          .menu_state = area.menu_state,
          .background_brightness = area.background_brightness,
          .menu_frames = area.menu_frames_counter,
          .geometry_offset_x = area.geom_offset_x,
          .geometry_offset_y = area.geom_offset_y,
          .quit_state = area.quit_state,
          .camera_distance = area.camera_distance,
          .menu_commands_state = area.menu_commands_state,
          .ui_animation_state = area.ui_animation_state,
          .is_paling = area.is_paling,
          .camera_transform = area.camera_transform};
}

void StoreView(const SceneMapView& view) {
  const auto store = [](SVECTOR& target, MapAngles value) {
    target.vx = value.x;
    target.vy = value.y;
    target.vz = value.z;
    target.pad = value.pad;
  };
  AreaMapState& area = AreaMap();
  area.trigger_hide_ui = view.trigger_hide_ui;
  area.hide_ui = view.hide_ui;
  store(area.camera_angles, view.camera_angles);
  store(area.camera_pos, view.camera_position);
  area.center_point.vx = view.center_point.x;
  area.center_point.vy = view.center_point.y;
  area.center_point.vz = view.center_point.z;
  area.current_room_index = view.current_room;
  area.is_current_scene = view.current_scene_room;
  area.current_scene = view.current_scene;
  area.current_scene_row = view.current_scene_row;
  area.menu_state = view.menu_state;
  area.background_brightness = view.background_brightness;
  area.menu_frames_counter = view.menu_frames;
  area.geom_offset_x = view.geometry_offset_x;
  area.geom_offset_y = view.geometry_offset_y;
  area.quit_state = view.quit_state;
  area.camera_distance = view.camera_distance;
  area.menu_commands_state = view.menu_commands_state;
  area.ui_animation_state = view.ui_animation_state;
  area.is_paling = view.is_paling;
  area.camera_transform = view.camera_transform;
}

int LoadSceneMapLive(Framework::Context* context,
                     MapScreenInstance* screen = nullptr) {
  SceneMapView legacy_view{};
  SceneMapView* view = &legacy_view;
  if (screen != nullptr) {
    if (!screen->menu_state_initialized) {
      screen->menu = {.view = ViewOfGlobals(),
                      .selected_map = AreaMap().chosen_map,
                      .label_y = AreaMap().map_label_y};
      screen->menu_state_initialized = true;
    }
    view = &screen->menu.view;
  } else {
    legacy_view = ViewOfGlobals();
  }
  MapInitialSceneRead& state = screen != nullptr ? screen->initial_scene_read
                                                 : Legacy().initial_scene_read;
  Field::MapRoomName*& room_names =
      screen != nullptr ? screen->room_names : AreaMap().room_names_table;
  void*& scene_buffer =
      screen != nullptr ? screen->scene_buffer : VS::Battle::sceneBuffer;
  const bool has_scene_buffer =
      scene_buffer != nullptr ||
      (screen != nullptr && VS::Battle::sceneBuffer != nullptr);
  if (has_scene_buffer &&
      (view->current_scene < 0 || view->current_scene >= kSceneCount)) {
    Refuse("LoadSceneMap", "scene outside the ARM files");
    return 0;
  }
  if (screen != nullptr && scene_buffer == nullptr) {
    scene_buffer = VS::Battle::sceneBuffer;
  }
  LiveSceneMap host(state, *view, scene_buffer, room_names, screen == nullptr,
                    context);
  std::uint8_t* paling = VS::State::stateFlags.map_paling;
  SceneMapProgress progress{
      .map_paling = {paling, static_cast<std::size_t>(kSceneCount)},
      .room_flags = static_cast<std::uint32_t>(
          VS::State::roomVisitProgress.room_flags[1])};
  const SceneMapLoad result = LoadSceneMap(host, *view, progress, SceneFiles());
  VS::State::roomVisitProgress.room_flags[1] =
      static_cast<int>(progress.room_flags);
  StoreView(*view);
  if (result == SceneMapLoad::kRefused) {
    Refuse("LoadSceneMap", "scene outside the ARM files");
  }
  return result == SceneMapLoad::kLoaded ? 1 : 0;
}

int UpdateAreaSelectionLive(Framework::Context* context,
                            MapScreenInstance* screen, int initialize) {
  AreaSelection& selection =
      screen != nullptr ? screen->area_selection : Legacy().area_selection;
  std::span<std::int32_t> scene_rows =
      screen != nullptr ? std::span<std::int32_t>{screen->scene_rows}
                        : std::span<std::int32_t>{AreaMap().scene_row_id_map};
  std::int32_t& current_row =
      screen != nullptr ? screen->current_map_row : AreaMap().current_map_row;
  const SceneMapView view = screen != nullptr && screen->menu_state_initialized
                                ? screen->menu.view
                                : ViewOfGlobals();
  if (initialize != 0 || selection.step == 0) {
    for (std::int32_t scene = 1; scene < kSceneCount; ++scene) {
      const bool visited = (static_cast<std::uint32_t>(
                                VS::State::roomVisitProgress.area_flags[0]) &
                            (1U << static_cast<unsigned>(scene))) != 0;
      if (visited && AreaNameOf(scene) == nullptr) {
        Refuse("UpdateAreaSelection", "area name outside the table");
        return kNoVisitedAreas;
      }
    }
  }
  const AreaSelectionInput input{
      .visited_areas = static_cast<std::uint32_t>(
          VS::State::roomVisitProgress.area_flags[0]),
      .current_scene = view.current_scene,
      .current_scene_row = view.current_scene_row};
  if (context == nullptr) {
    LiveAreaMenu host(nullptr);
    return UpdateAreaSelection(host, selection, input, scene_rows, current_row,
                               initialize);
  }
  ContextAreaMenu host(*context);
  return UpdateAreaSelection(host, selection, input, scene_rows, current_row,
                             initialize);
}
}  // namespace

SceneMapView ReadLiveMapView() { return ViewOfGlobals(); }

void WriteLiveMapView(const SceneMapView& view) { StoreView(view); }

// decomp: MENU5.PRG configureMapMenu (src/MENU/MENU5.PRG/4D8.c:139; was
// _configureMapMenu).
void LiveConfigureAreaList(int row_count, int current_map, char* menu_text[]) {
  if (row_count < 0) {
    Refuse("ConfigureAreaList", "negative row count");
    return;
  }
  if (menu_text == nullptr && row_count > 0) {
    Refuse("ConfigureAreaList", "no menu text");
    return;
  }
  LiveAreaMenu host(menu_text);
  ConfigureAreaList(host, row_count, current_map, AreaMap().current_map_row);
}

// decomp: MENU5.PRG mapSelection (src/MENU/MENU5.PRG/4D8.c:185; was
// _mapSelection).
int LivePollAreaSelection() {
  LiveAreaMenu host(nullptr);
  return PollAreaSelection(host);
}

// decomp: MENU5.PRG setMenuItemMapName (src/MENU/MENU5.PRG/4D8.c:198; was
// _setMenuItemMapName).
void LiveShowAreaName(char* map_name, char font_color) {
  if (map_name == nullptr) {
    Refuse("ShowAreaName", "no area name");
    return;
  }
  const AreaNameRow area = AreaNameRowOf(font_color);
  Framework::MenuRow* row = Framework::SetLiveMenuItem(
      area.placement.row, area.placement.x, area.placement.y,
      area.placement.width, area.placement.background_width, map_name);
  if (row == nullptr) {
    Refuse("ShowAreaName", "no menu row");
    return;
  }
  row->state = area.state;
  row->target0 = area.target_x;
  row->selected = area.selected;
  row->font_color = area.font_color;
}

void LiveShowAreaNameContext(Framework::Context& context, int scene,
                             char font_color) {
  const auto text = AreaNameBytes(scene);
  if (text.empty()) {
    Refuse("ShowAreaName", "area name outside the table");
    return;
  }
  if (context.host.Rows().empty()) {
    Refuse("ShowAreaName", "no menu row");
    return;
  }
  const AreaNameRow area = AreaNameRowOf(font_color);
  Framework::MenuRow& row = Framework::SetMenuItem(
      context,
      {.row = area.placement.row,
       .x = area.placement.x,
       .y = area.placement.y,
       .w = area.placement.width,
       .background_width = area.placement.background_width},
      text);
  row.state = area.state;
  row.target0 = area.target_x;
  row.selected = area.selected;
  row.font_color = area.font_color;
}

// decomp: MENU5.PRG menuReady (src/MENU/MENU5.PRG/4D8.c:214; was _menuReady).
void LivePollMenuReady() {
  LiveMenuReady host;
  PollMenuReady(host);
}

// decomp: MENU5.PRG loadMapBackground (src/MENU/MENU5.PRG/4D8.c:216; was
// _loadMapBackground).
int LiveLoadBackground(int begin_background_load) {
  MapBackgroundLoad& background = Legacy().background;
  LiveBackground host(background);
  return LoadBackground(host, background.step, begin_background_load);
}

int LiveLoadBackgroundContext(Framework::Context& context,
                              MapScreenInstance& screen,
                              int begin_background_load) {
  LiveBackground host(screen.background_load, &context);
  return LoadBackground(host, screen.background_load.step,
                        begin_background_load);
}

// decomp: MENU5.PRG loadArmFile (src/MENU/MENU5.PRG/4D8.c:458; was
// _loadArmFile).
int LiveLoadSceneMap() { return LoadSceneMapLive(nullptr); }

int LiveLoadSceneMapOwned(Framework::Context* context,
                          MapScreenInstance& screen) {
  return LoadSceneMapLive(context, &screen);
}

// decomp: MENU5.PRG mapSelectionMenu (src/MENU/MENU5.PRG/4D8.c:984; was
// _mapSelectionMenu).
int LiveUpdateAreaSelection(int initialize) {
  return UpdateAreaSelectionLive(nullptr, nullptr, initialize);
}

int LiveUpdateAreaSelectionContext(Framework::Context& context,
                                   MapScreenInstance& screen, int initialize) {
  return UpdateAreaSelectionLive(&context, &screen, initialize);
}

namespace {
bool DrainBackgroundLoad(MapBackgroundLoad& state) {
  if (state.image != nullptr) {
    const auto capacity = Core::Memory::LivePayloadCapacity(state.image);
    if (!capacity || !Content::CancelLiveDiscWrites(
                         {static_cast<std::byte*>(state.image), *capacity})) {
      Refuse("Drain", "background destination is not safe to release");
      return false;
    }
  }
  if (state.request != nullptr && state.generation != 0 &&
      Content::LiveDiscRequestGeneration(state.request) == state.generation) {
    Content::ReleaseLiveDiscRequest(state.request);
  }
  if (state.image != nullptr) {
    Core::Memory::FreeLiveFromHighEnd(state.image);
  }
  state = {};
  return true;
}

bool DrainInitialSceneRead(MapInitialSceneRead& state,
                           MapScreenInstance* screen) {
  if (state.destination != nullptr) {
    const auto capacity = Core::Memory::LivePayloadCapacity(state.destination);
    if (!capacity || *capacity < state.bytes) {
      Refuse("Drain", "initial scene destination is not owned");
      return false;
    }
    const auto bytes =
        std::span{static_cast<std::byte*>(state.destination), *capacity};
    ClearLiveMapTextBorrow(bytes);
    if (!Content::CancelLiveDiscWrites(bytes)) {
      Refuse("Drain", "initial scene destination is not safe to release");
      return false;
    }
  }
  if (state.request != nullptr && state.generation != 0 &&
      Content::LiveDiscRequestGeneration(state.request) == state.generation) {
    Content::ReleaseLiveDiscRequest(state.request);
  }
  if (screen == nullptr && AreaMap().scene_cd_queue_slot == state.request) {
    AreaMap().scene_cd_queue_slot = nullptr;
  }
  if (state.destination != nullptr) {
    ForgetLiveMapScene(state.destination);
    const bool screen_owns_scene =
        screen != nullptr && screen->scene_buffer == state.destination;
    const bool legacy_owns_scene = VS::Battle::sceneBuffer == state.destination;
    if (screen_owns_scene) screen->scene_buffer = nullptr;
    if (legacy_owns_scene) VS::Battle::sceneBuffer = nullptr;
    Field::MapRoomName*& legacy_names = AreaMap().room_names_table;
    if (screen_owns_scene) {
      if (legacy_names == screen->room_names) legacy_names = nullptr;
      screen->room_names = nullptr;
    } else if (screen == nullptr && legacy_owns_scene) {
      legacy_names = nullptr;
    }
    Core::Memory::FreeLiveFromHighEnd(state.destination);
  }
  state = {};
  return true;
}

void LegacyLoads::Release() {
  if (!DrainBackgroundLoad(background) ||
      !DrainInitialSceneRead(initial_scene_read, nullptr)) {
    VS::Core::LogError("menu.map",
                       "map load cleanup refused before MENU5 reload");
    std::abort();
  }
}
}  // namespace

bool DrainMapScreenLoadingLive(MapScreenInstance& screen) {
  return DrainBackgroundLoad(screen.background_load) &&
         DrainInitialSceneRead(screen.initial_scene_read, &screen);
}

bool DrainMapLoadingLive() {
  LegacyLoads& legacy = Legacy();
  return DrainBackgroundLoad(legacy.background) &&
         DrainInitialSceneRead(legacy.initial_scene_read, nullptr);
}
}  // namespace VS::Menu::map
