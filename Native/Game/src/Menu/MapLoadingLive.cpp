// Hand-maintained (tools/port/owned.csv).
#include "Menu/MapLoadingLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMapLoading.hpp"
#include "Content/DataStore.hpp"
#include "Content/MapText.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeText.hpp"
#include "Core/Log.hpp"
#include "Core/Math/Records.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapNavigationLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Render/Camera.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Menu::map {
namespace {
static_assert(Content::kMapAreaIds.size() == kSceneCount);
static_assert(sizeof(VS::State::stateFlags.map_paling) == kSceneCount);

std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("menu", "map loading: {} refused: {} ({} refusals)", call,
                      reason, refusedCalls);
  }
}

bool HasAreaName(Framework::Context& ctx, std::int32_t scene) {
  const auto* catalog = ctx.host.TextCatalog();
  if (scene < 0 || scene >= kSceneCount || !catalog) return false;
  const auto name = catalog->Find(Content::kMapAreaIds.at(scene));
  return name && !name->empty();
}

// vs_getXY: the packed VRAM position or size word.
[[nodiscard]] int PackedPair(std::int32_t low, std::int32_t high) {
  constexpr std::uint32_t kHalfBits = 16U;
  constexpr std::uint32_t kHalfMask = 0xFFFFU;
  return static_cast<int>((static_cast<std::uint32_t>(high) << kHalfBits) |
                          (static_cast<std::uint32_t>(low) & kHalfMask));
}

class ContextAreaMenu final : public AreaMenuHost {
 public:
  explicit ContextAreaMenu(Framework::Context& context) : context_(context) {}

  std::uint8_t CursorMemorySetting() override {
    return Input::LiveSettings().cursor_memory;
  }
  void SetCursorMemorySetting(std::uint8_t setting) override {
    Input::LiveSettings().cursor_memory = setting;
  }
  void ListAreas(std::span<const std::int32_t> areas) override {
    row_texts_.assign(areas.size(), {});
    for (std::size_t row = 0; row < areas.size(); ++row) {
      row_texts_[row].name_id = Content::kMapAreaIds.at(areas[row]);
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

// The legacy entries' background load and area chooser, MENU5.PRG program
// state: its reload drains the load and restarts them.
struct LegacyLoads {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu5};
  MapBackgroundLoad background;
  AreaSelection area_selection;
};

[[nodiscard]] LegacyLoads& Legacy() {
  return Framework::ProgramState<LegacyLoads>();
}

class LiveBackground final : public BackgroundLoadHost {
 public:
  explicit LiveBackground(Framework::Context* context) : context_(context) {}

  std::expected<Content::NativeImage, std::string> LoadImage() override {
    return Content::LoadLiveMenuImage(Content::kAreaMapImage);
  }
  void RefuseImage(std::string_view reason) override {
    Refuse("LoadBackground", reason);
  }
  void UploadBackground(const Content::NativeImage& image) override {
    const auto words = Content::PackedWords(image);
    const auto width = image.width / Content::PixelsPerHalfword(image.depth);
    Render::LoadLiveClutColors(
        image.palettes.front().data(), kBackgroundClutRow, 0,
        static_cast<std::uint32_t>(image.PaletteEntries()));
    Render::UploadLiveImageRectangle(
        PackedPair(kBackgroundX, kBackgroundY), words.data(),
        PackedPair(static_cast<int>(width), static_cast<int>(image.height)));
  }
  void SetBackgroundPriority(std::int32_t order_offset,
                             std::int32_t brightness) override {
    if (context_ != nullptr) {
      Framework::SetBackgroundPriority(*context_, order_offset, brightness);
    } else {
      Framework::SetLiveBackgroundPriority(order_offset, brightness);
    }
  }

 private:
  Framework::Context* context_;
};

class LiveSceneMap final : public SceneMapHost {
 public:
  LiveSceneMap(std::optional<AreaScene>& scene, SceneMapView& view,
               Framework::Context* context)
      : scene_(scene), view_(view), context_(context) {}

  bool HasScene() override { return scene_.has_value(); }
  std::uint16_t CameraYaw() override {
    return static_cast<std::uint16_t>(
        VS::Render::FrameScratchpad().camera.angles.vy);
  }
  std::int32_t CurrentSceneId() override { return Field::LiveCurrentSceneId(); }
  bool BeginSceneLoad(std::int32_t scene) override {
    scene_ = OpenLiveAreaScene(scene);
    return scene_.has_value();
  }
  void RestoreRoomVisits() override {
    if (scene_) RestoreSceneVisits(*scene_);
  }
  void ScaleRooms(std::int32_t factor) override {
    if (scene_) ScaleSceneRooms(*scene_, factor);
  }
  std::int32_t InitialRoom() override {
    return scene_ ? SceneInitialRoom(*scene_, view_.current_scene_room) : 0;
  }
  void CenterOnRoom(std::int32_t room) override {
    view_.current_room = room;
    if (scene_) CenterSceneOnRoom(*scene_, room, view_.center_point);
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
      LiveShowAreaName(scene, static_cast<char>(font_color));
    }
  }

 private:
  std::optional<AreaScene>& scene_;
  SceneMapView& view_;
  Framework::Context* context_;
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

int LoadSceneMapLive(Framework::Context* context, MapScreenInstance& screen) {
  if (!screen.menu_state_initialized) {
    screen.menu = {.view = ViewOfGlobals(),
                   .selected_map = AreaMap().chosen_map,
                   .label_y = AreaMap().map_label_y};
    screen.menu_state_initialized = true;
  }
  SceneMapView& view = screen.menu.view;
  if (screen.scene &&
      (view.current_scene < 0 || view.current_scene >= kSceneCount)) {
    Refuse("LoadSceneMap", "scene outside the area maps");
    return 0;
  }
  LiveSceneMap host(screen.scene, view, context);
  std::uint8_t* paling = VS::State::stateFlags.map_paling;
  SceneMapProgress progress{
      .map_paling = {paling, static_cast<std::size_t>(kSceneCount)},
      .room_flags = static_cast<std::uint32_t>(
          VS::State::roomVisitProgress.room_flags[1])};
  const SceneMapLoad result = LoadSceneMap(host, view, progress);
  VS::State::roomVisitProgress.room_flags[1] =
      static_cast<int>(progress.room_flags);
  StoreView(view);
  if (result == SceneMapLoad::kRefused) {
    Refuse("LoadSceneMap", "scene outside the area maps");
  }
  return result == SceneMapLoad::kLoaded ? 1 : 0;
}
int UpdateAreaSelectionLive(Framework::Context* context,
                            MapScreenInstance* screen, int initialize) {
  if (!context) {
    return Framework::WithLiveContext([&](Framework::Context& ctx) {
      return UpdateAreaSelectionLive(&ctx, screen, initialize);
    });
  }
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
      if (visited && !HasAreaName(*context, scene)) {
        Refuse("UpdateAreaSelection", "missing visited area label");
        return kNoVisitedAreas;
      }
    }
  }
  const AreaSelectionInput input{
      .visited_areas = static_cast<std::uint32_t>(
          VS::State::roomVisitProgress.area_flags[0]),
      .current_scene = view.current_scene,
      .current_scene_row = view.current_scene_row};
  ContextAreaMenu host(*context);
  return UpdateAreaSelection(host, selection, input, scene_rows, current_row,
                             initialize);
}
}  // namespace

SceneMapView ReadLiveMapView() { return ViewOfGlobals(); }

void WriteLiveMapView(const SceneMapView& view) { StoreView(view); }

// decomp: MENU5.PRG configureMapMenu (src/MENU/MENU5.PRG/4D8.c:139; was
// _configureMapMenu).
void LiveConfigureAreaList(std::span<const std::int32_t> scenes,
                           int current_map) {
  Framework::WithLiveContext([&](Framework::Context& ctx) {
    if (scenes.empty() || scenes.size() > Content::kMapAreaIds.size()) {
      Refuse("ConfigureAreaList", "invalid area count");
      return;
    }
    for (auto scene : scenes) {
      if (!HasAreaName(ctx, scene)) {
        Refuse("ConfigureAreaList", "missing area label");
        return;
      }
    }
    ContextAreaMenu host(ctx);
    host.ListAreas(scenes);
    ConfigureAreaList(host, static_cast<int>(scenes.size()), current_map,
                      AreaMap().current_map_row);
  });
}

// decomp: MENU5.PRG mapSelection (src/MENU/MENU5.PRG/4D8.c:185; was
// _mapSelection).
int LivePollAreaSelection() {
  return Framework::WithLiveContext([](Framework::Context& ctx) {
    ContextAreaMenu host(ctx);
    return PollAreaSelection(host);
  });
}

// decomp: MENU5.PRG setMenuItemMapName (src/MENU/MENU5.PRG/4D8.c:198; was
// _setMenuItemMapName).
void LiveShowAreaName(int scene, char font_color) {
  Framework::WithLiveContext([&](Framework::Context& ctx) {
    LiveShowAreaNameContext(ctx, scene, font_color);
  });
}

void LiveShowAreaNameContext(Framework::Context& context, int scene,
                             char font_color) {
  const auto* catalog = context.host.TextCatalog();
  if (scene < 0 || scene >= kSceneCount || !catalog) {
    Refuse("ShowAreaName", "missing area or text catalog");
    return;
  }
  if (context.host.Rows().empty()) {
    Refuse("ShowAreaName", "no menu row");
    return;
  }
  const AreaNameRow area = AreaNameRowOf(font_color);
  auto* row = Framework::SetMenuItemLabel(
      context,
      {.row = area.placement.row,
       .x = area.placement.x,
       .y = area.placement.y,
       .w = area.placement.width,
       .background_width = area.placement.background_width},
      *catalog, Content::kMapAreaIds.at(scene));
  if (!row) return;
  row->state = area.state;
  row->target0 = area.target_x;
  row->selected = area.selected;
  row->font_color = area.font_color;
}

// decomp: MENU5.PRG menuReady (src/MENU/MENU5.PRG/4D8.c:214; was _menuReady).
void LivePollMenuReady() {
  LiveMenuReady host;
  PollMenuReady(host);
}

// decomp: MENU5.PRG loadMapBackground (src/MENU/MENU5.PRG/4D8.c:216; was
// _loadMapBackground).
int LiveLoadBackground(int begin_background_load) {
  LiveBackground host(nullptr);
  return LoadBackground(host, Legacy().background, begin_background_load != 0);
}

int LiveLoadBackgroundContext(Framework::Context* context,
                              MapScreenInstance& screen,
                              int begin_background_load) {
  LiveBackground host(context);
  return LoadBackground(host, screen.background_load,
                        begin_background_load != 0);
}

std::optional<AreaScene> OpenLiveAreaScene(std::int32_t scene) {
  if (scene < 0 || scene >= kSceneCount) {
    Refuse("OpenAreaScene", "scene outside the area maps");
    return std::nullopt;
  }
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) {
    Refuse("OpenAreaScene", "no data store");
    return std::nullopt;
  }
  const auto catalog = Content::LoadAreaMaps(*store);
  if (!catalog) {
    Refuse("OpenAreaScene", catalog.error());
    return std::nullopt;
  }
  auto built = AreaScene::Build(*catalog, static_cast<std::uint32_t>(scene));
  if (!built) {
    Refuse("OpenAreaScene", built.error());
    return std::nullopt;
  }
  return std::move(*built);
}

int LiveLoadSceneMapOwned(Framework::Context* context,
                          MapScreenInstance& screen) {
  return LoadSceneMapLive(context, screen);
}

// decomp: MENU5.PRG mapSelectionMenu (src/MENU/MENU5.PRG/4D8.c:984; was
// _mapSelectionMenu).
int LiveUpdateAreaSelection(int initialize) {
  return UpdateAreaSelectionLive(nullptr, nullptr, initialize);
}

int LiveUpdateOwnedAreaSelection(Framework::Context* context,
                                 MapScreenInstance& screen, int initialize) {
  return UpdateAreaSelectionLive(context, &screen, initialize);
}

void DrainMapLoadingLive() { Legacy().background = {}; }
}  // namespace VS::Menu::map
