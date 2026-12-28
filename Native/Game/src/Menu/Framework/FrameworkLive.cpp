// Hand-maintained (tools/port/owned.csv).
// Live binding for the menu framework (Framework.hpp): keeps the session's
// State and the workspace variables (FrameworkLiveState.hpp) and implements
// the Host over the workspace block, the frame ordering tables, the disc
// queue, the text boxes, the battle interface, the camera and the submenus.
#include "Menu/Framework/FrameworkLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Hud.hpp"
#include "Battle/Sphere.hpp"
#include "Battle/TargetingState.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscImage.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeText.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/BattleAbilitiesTerminalLive.hpp"
#include "Menu/BattleAbilitiesUnlockLive.hpp"
#include "Menu/BreakArtsLive.hpp"
#include "Menu/Container/ContainerListTransfer.hpp"
#include "Menu/Container/ContainerListTransferLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/Screen.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventoryTerminal.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Loot/LootTerminalLive.hpp"
#include "Menu/MagicCostsLive.hpp"
#include "Menu/MagicMenusLive.hpp"
#include "Menu/MagicTerminalLive.hpp"
#include "Menu/ManualScreen.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/MapTerminalLive.hpp"
#include "Menu/Options.hpp"
#include "Menu/OptionsLive.hpp"
#include "Menu/RenameLive.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"
#include "Menu/Score/GazetteTerminalLive.hpp"
#include "Menu/Setup/SetupLive.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/Status/TerminalControllersLive.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/Camera.hpp"
#include "Render/CameraViewLive.hpp"
#include "Render/Display.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/NativeContainerLive.hpp"
#include "Save/NativeMenu.hpp"
#include "State/StateFlags.hpp"

using VS::Content::disc::Locate;

using VS::Core::Math::MATRIX;

using VS::Legacy::RECT;

// decomp: D_800EBA78 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:365): the
// main menu help text is VS::Content::battleMainMenuHelpText, filled from the
// module image (ModuleData.cpp); its last word opens the gradient window.

namespace VS::Menu::Framework {
namespace {
// The typed records view the live ones in place.
static_assert(std::is_standard_layout_v<MenuRow>);
static_assert(std::is_standard_layout_v<ItemText>);
static_assert(std::is_standard_layout_v<MenuMemory>);
// Stops 9..15 use the word preceding gradientTopColors, not editable text.
constexpr std::uint32_t kFirstGradientColor = 0x0000EBE7;

// AcquireLiveOverlayWorkspace's owner tag for the menu table.
constexpr int kMenuWorkspaceOwner = 6;
// vs_battle_stringBuf and vs_battle_rowTypeBuf follow the forty rows.
constexpr std::size_t kRowBytes = sizeof(MenuRow) * kRowCount;
constexpr std::size_t kRowTypeBytes = kRowTypeCount * sizeof(int);
constexpr std::size_t kStringsEnd = kRowBytes + kStringBufferBytes;
constexpr std::size_t kWorkspaceBytes = kStringsEnd + kRowTypeBytes;
// squashLba: the LBA over the size in sectors.
constexpr std::uint32_t kLbaShift = 8;
constexpr std::uint32_t kSectorShift = 11;
constexpr std::uint32_t kSectorCountMask = 0xFF;
// The menu texture pages (ReserveLiveTexturePageRange(0x1A, 3, 6)).
constexpr std::uint32_t kMenuTexturePageFirst = 0x1A;
constexpr std::uint32_t kMenuTexturePageCount = 3;
constexpr int kMenuTexturePageOwner = 6;
// The background CLUT: 256 colours into row 3.
constexpr std::uint32_t kBackgroundClutRow = 3;
constexpr std::uint32_t kClutColors = 256;
// The information box and its portrait.
constexpr int kInformationBox = 7;
constexpr std::uint32_t kInformationPortrait = 32;
// VS::Battle::lowerScreenUiState: the raised background bit and the bit kept.
constexpr int kLowerScreenBackgroundRaised = 2;
constexpr int kLowerScreenKept = 1;
// The Ashley preview camera.
constexpr int kPreviewProjectionDistance = 512;
constexpr int kPreviewFarClip = 0x1000;
constexpr std::size_t kAshleyRecord = 1;
// CreateActionRows keeps the row count in a byte.
constexpr std::uint32_t kByteMask = 0xFF;
constexpr int kSubmenuStateMask = 0xF;
// The words of the gradient window copied from the row animation steps.
constexpr std::size_t kGradientRowStepWord = 5;
constexpr Layer kCallerLayer{.base = LayerBase::kCaller, .slot = 0};

[[nodiscard]] constexpr std::uint32_t SquashLba(std::uint32_t lba,
                                                std::uint32_t size) {
  return lba << kLbaShift | size >> kSectorShift;
}
[[nodiscard]] constexpr std::uint32_t SquashLba(
    VS::Content::disc::FileExtent file) {
  return SquashLba(static_cast<std::uint32_t>(file.lba),
                   static_cast<std::uint32_t>(file.size));
}

// The item shortcut loads MAINMENU.PRG alone.
[[nodiscard]] constexpr std::uint32_t MainMenuProgram() {
  return SquashLba(Locate("MENU/MAINMENU.PRG"));
}

// decomp: _menuLbas (BATTLE/BATTLE.PRG 5BF94.c): MAINMENU.PRG with the
// background, then the submenus' programs.
constexpr std::array<std::uint32_t, kSubmenuStateCount> kMenuFiles = {
    MainMenuProgram(),
    SquashLba(Locate("MENU/MENU0.PRG")),
    SquashLba(Locate("MENU/MENU1.PRG")),
    SquashLba(Locate("MENU/MENU2.PRG")),
    SquashLba(Locate("MENU/MENU3.PRG")),
    SquashLba(Locate("MENU/MENU4.PRG")),
    SquashLba(Locate("MENU/MENU5.PRG")),
    SquashLba(Locate("MENU/MENU7.PRG")),
    SquashLba(Locate("MENU/MENU8.PRG")),
    SquashLba(Locate("MENU/MENU9.PRG")),
    SquashLba(Locate("MENU/MENUE.PRG")),
    SquashLba(Locate("MENU/MENUA.PRG").lba, 0),
    SquashLba(Locate("MENU/MENUB.PRG")),
    SquashLba(Locate("MENU/MENUC.PRG")),
    SquashLba(Locate("MENU/MENUD.PRG")),
    SquashLba(Locate("MENU/MENUF.PRG")),
};

// The menu frames and submenu runs in progress, and the Live entries entered
// inside them: an owned screen runs on its own context, so each such entry is
// a screen reaching the session's context-free bridge.
int ownedFrameDepth = 0;
std::uint64_t bridgeCallsInOwnedFrames = 0;
State frameworkState;
Workspace frameworkWorkspace;
// decomp: D_800F4EE8 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/battleUi.h:301)
MenuMemory frameworkMenuMemory{};
ContainerSession frameworkContainer;

// The item lists' blocks and their entry counts, MAINMENU.PRG program state:
// its reload drops both lists' pointers without freeing them (Program.hpp).
struct TrackedItemLists {
  static constexpr ProgramSet kPrograms{MenuProgram::kMainMenu};
  std::array<TrackedItems, 2> lists{};
};

[[nodiscard]] TrackedItems& Tracked(ItemList list) {
  return ProgramState<TrackedItemLists>().lists[static_cast<std::size_t>(list)];
}

[[noreturn]] void RefuseScreenRelease(std::string_view message) {
  VS::Core::LogError("menu.framework", "{}", message);
  std::abort();
}

struct InventoryScreenInstance {
  Inventory::InventoryScreenState screen{};
  Inventory::InventoryTerminalContextState terminal{};
  std::uint8_t step = 0;
};
struct StatusScreenInstance {
  std::uint8_t step = 0;
  bool view_initialized = false;
  Status::StatusTerminalState screen{};
  Status::EquipmentDetailState equipment_detail{};
  Status::EquipmentListState equipment_list{};
  Status::TerminalFrame frame{};
  Status::TerminalView view{};
};
struct ManualScreenInstance {
  manual::Screen screen{};
  manual::LiveResources resources{};
};
struct DataMenuScreenInstance {
  VS::Menu::Files::DataMenuScreen screen{};
  VS::Menu::Files::State state{};
  VS::Game::Save::FileMenuLiveResources picker{};
};
struct GameOverScreenInstance {
  VS::Menu::Files::GameOverScreen screen{};
  VS::Menu::Files::State state{};
  VS::Game::Save::FileMenuLiveResources picker{};
};
struct ContainerSaveScreenInstance {
  VS::Menu::Files::State state{};
  VS::Game::Save::FileMenuLiveResources picker{};
};

// The owners' release contracts (Screen.hpp). The Map screen's default one
// drains it, as a teardown or a MENU5 reload does; its own exit and the
// interface reset release it instead.
void DrainMapScreen(map::MapScreenInstance& screen) {
  if (!map::DrainMapTerminalLive(screen)) {
    RefuseScreenRelease("map screen cleanup refused during teardown");
  }
  if (Tracked(ItemList::kRows).items != nullptr) {
    static_cast<void>(CloseLiveRowsAndRememberCursor());
  }
}

void ReleaseMapScreen(map::MapScreenInstance& screen) {
  if (!map::ReleaseMapScreenInstance(screen)) {
    RefuseScreenRelease("map screen cleanup refused during interface reset");
  }
}

void ReleaseManualScreen(ManualScreenInstance& screen) {
  if (!manual::LiveCleanupOwnedResources(screen.screen, screen.resources)) {
    RefuseScreenRelease("manual resource cleanup refused during teardown");
  }
}

void ReleaseDataMenuScreen(DataMenuScreenInstance& screen) {
  VS::Game::Save::ResetFileMenuSession(screen.picker);
}

void ReleaseGameOverScreen(GameOverScreenInstance& screen) {
  VS::Game::Save::ResetFileMenuSession(screen.picker);
}

void ReleaseContainerSaveScreen(ContainerSaveScreenInstance& screen) {
  VS::Game::Save::ResetFileMenuSession(screen.picker);
}

void ReleaseResultsScreen(Results::ResultsScreen& screen) {
  if (!Results::CleanupLiveResultsResources(screen.resources)) {
    RefuseScreenRelease("results resource cleanup refused during teardown");
  }
}

// The framework-owned screens (Screen.hpp), each with its program: a
// completed load of that program ends them, as do InitGameInterface and a
// scene change.
OwnedScreen<map::MapScreenInstance> mapScreen(MenuProgram::kMenu5,
                                              DrainMapScreen);
OwnedScreen<InventoryScreenInstance> inventoryScreen(MenuProgram::kMenu3);
OwnedScreen<StatusScreenInstance> statusScreen(MenuProgram::kMenu4);
OwnedScreen<break_arts::Screen> breakArtsScreen(MenuProgram::kMenu1);
OwnedScreen<Magic::ScreenState> magicScreen(MenuProgram::kMenu0);
OwnedScreen<BattleAbilities::AbilityScreenState> battleAbilitiesScreen(
    MenuProgram::kMenu2);
OwnedScreen<Options::Screen> optionsScreen(MenuProgram::kMenu8);
OwnedScreen<Rename::Screen> renameScreen(MenuProgram::kMenu8);
OwnedScreen<BattleAbilities::UnlockNotificationScreen> unlockNotificationScreen(
    MenuProgram::kMenu2);
// The workshop session lives while MENUC.PRG stays loaded, as its statics
// did (#544).
OwnedScreen<VS::Menu::Setup::Session> setupScreen(MenuProgram::kMenuC);
// The container transfer screen's controllers likewise last while MENUD.PRG
// stays loaded: a later visit resumes their cursors and direction memory.
OwnedScreen<VS::Menu::container::TransferScreenState> containerScreen(
    MenuProgram::kMenuD);
// The loot screen's nested controllers last while MENUB.PRG stays loaded.
OwnedScreen<Loot::LootControllers> lootScreen(MenuProgram::kMenuB);
// The score screen's controller state lasts while MENU9.PRG stays loaded.
OwnedScreen<Score::GazetteScreenInstance> scoreScreen(MenuProgram::kMenu9);
// The game-clear, time-attack and cube-puzzle presentation record and its load
// owners last while MENUF.PRG stays loaded, as its statics did.
OwnedScreen<Results::ResultsScreen> resultsScreen(MenuProgram::kMenuF,
                                                  ReleaseResultsScreen);
OwnedScreen<ManualScreenInstance> manualScreen(MenuProgram::kMenuE,
                                               ReleaseManualScreen);
OwnedScreen<DataMenuScreenInstance> dataMenuScreen(MenuProgram::kMenu7,
                                                   ReleaseDataMenuScreen);
OwnedScreen<GameOverScreenInstance> gameOverScreen(MenuProgram::kMenu7,
                                                   ReleaseGameOverScreen);
OwnedScreen<ContainerSaveScreenInstance> containerSaveScreen(
    MenuProgram::kMenu7, ReleaseContainerSaveScreen);

// Every owner, the Map screen first: its drain runs before the other
// screens' releases, as the teardowns always ordered it.
template <class F>
void ForEachOwner(const F& visit) {
  std::apply(
      [&](auto&... owner) { (visit(owner), ...); },
      std::tie(mapScreen, inventoryScreen, statusScreen, breakArtsScreen,
               magicScreen, battleAbilitiesScreen, optionsScreen, renameScreen,
               unlockNotificationScreen, setupScreen, containerScreen,
               lootScreen, scoreScreen, resultsScreen, manualScreen,
               dataMenuScreen, gameOverScreen, containerSaveScreen));
}

void DestroyOwners() {
  ForEachOwner([](auto& owner) { owner.Destroy(); });
}

// The menu overlay read in flight.
VS::Content::DiscQueueSlot* overlayRequest = nullptr;

struct MenuImageStorage {
  Content::DiscImage main_menu;
  Content::DiscImage submenu;
  Content::DiscImage* loading = nullptr;
  bool failed = false;
};

MenuImageStorage& MenuImages() {
  static MenuImageStorage images;
  return images;
}

void ResetMenuImages() {
  MenuImageStorage& images = MenuImages();
  images.main_menu.Reset();
  images.submenu.Reset();
  images.loading = nullptr;
  images.failed = false;
  overlayRequest = nullptr;
}

// The record's signed bytes widen with their sign (lb).
[[nodiscard]] std::int32_t Signed(signed char value) {
  return static_cast<std::int32_t>(value);
}

[[nodiscard]] std::uint8_t SubmenuStep(int state_index) {
  return frameworkState.submenu_states[static_cast<std::size_t>(
      state_index & kSubmenuStateMask)];
}

void SetSubmenuStep(int state_index, std::uint8_t step) {
  const auto index = static_cast<std::size_t>(state_index & kSubmenuStateMask);
  frameworkState.submenu_states[index] = step;
}

// Original vs_battle_loadMenuPrg (5BF94.c:2576) replaces image-backed
// statics with the program bytes: a completed load ends the program's
// screens, then its state (Program.hpp).
void ResetLoadedSubmenu(int lba) {
  const std::optional<MenuProgram> program = ProgramAt(lba);
  if (!program) {
    VS::Core::LogWarn("menu.framework", "unknown completed menu program LBA {}",
                      lba);
    return;
  }
  ForEachOwner([&](auto& owner) {
    if (owner.Program() == *program) {
      owner.Destroy();
    }
  });
  EndProgramState(*program);
}

// _renderAshley's camera backups (MENU _renderAshley.h:27).
struct PreviewBackup {
  int projection_distance = 0;
  MATRIX view_matrix{};
  VS::Render::Camera camera{};
};
PreviewBackup previewBackup;

template <typename T>
[[nodiscard]] std::span<const std::uint8_t> BytesOf(const T& value) {
  return {reinterpret_cast<const std::uint8_t*>(&value), sizeof(value)};
}

// The module tables; the gradient window is copied from its sources on each
// call, since the module image loads after the first menu frame can run.
[[nodiscard]] Tables LiveTables() {
  static std::array<std::uint32_t, kGradientWindowWords> gradient{};
  gradient[0] = kFirstGradientColor;
  gradient[kGradientWindowTop] = VS::Menu::Framework::gradientTopColors[0];
  gradient[kGradientWindowTop + 1] = VS::Menu::Framework::gradientTopColors[1];
  gradient[kGradientWindowBottom] =
      VS::Menu::Framework::gradientBottomColors[0];
  gradient[kGradientWindowBottom + 1] =
      VS::Menu::Framework::gradientBottomColors[1];
  std::memcpy(
      &gradient[kGradientRowStepWord], VS::Menu::Framework::rowAnimationSteps,
      (kGradientWindowWords - kGradientRowStepWord) * sizeof(std::uint32_t));
  return {
      .gradient_colors = gradient,
      .row_animation_steps = BytesOf(VS::Menu::Framework::rowAnimationSteps),
      .ability_group_action_ranges =
          BytesOf(VS::Menu::Framework::abilityGroupActionRanges),
      .cursor_brightness =
          BytesOf(VS::Menu::Framework::cursorBrightnessAnimation),
      .glyph_widths = VS::Render::LiveVariableFontGlyphWidths(),
  };
}

// Caller text the original read up to its terminator or a fixed copy length;
// a null pointer is no text.
[[nodiscard]] std::span<const std::uint8_t> Trusted(const char* text) {
  if (text == nullptr) {
    return {};
  }
  return {reinterpret_cast<const std::uint8_t*>(text),
          VS::Render::kTrustedEncodedTextBytes};
}

[[nodiscard]] char* Mutable(std::span<const std::uint8_t> text) {
  return const_cast<char*>(reinterpret_cast<const char*>(text.data()));
}

[[nodiscard]] std::span<const std::int32_t> RowTypeSpan(const int* row_types,
                                                        std::size_t count) {
  if (row_types == nullptr) {
    return {};
  }
  return {row_types, count};
}

template <typename T, std::size_t Rows, std::size_t Columns>
void Flatten(const std::array<std::array<T, Columns>, Rows>& values,
             std::array<std::int32_t, kSortClassCount>& out) {
  static_assert(Rows * Columns <= kSortClassCount);
  for (std::size_t row = 0; row < Rows; ++row) {
    for (std::size_t column = 0; column < Columns; ++column) {
      out[(row * Columns) + column] = values[row][column];
    }
  }
}

[[nodiscard]] SortStats WeaponStats(const VS::Items::WeaponLoadout& weapon) {
  SortStats stats{.category = weapon.blade.category,
                  .material = weapon.blade.material,
                  .range = weapon.range.range,
                  .damage_type = weapon.damage_type,
                  .current_dp = weapon.current_dp,
                  .max_dp = weapon.max_dp,
                  .current_pp = weapon.current_pp,
                  .max_pp = weapon.max_pp,
                  .strength = weapon.attributes.current_strength,
                  .intelligence = weapon.attributes.current_intelligence,
                  .agility = weapon.attributes.current_agility};
  Flatten(weapon.class_affinity.classes, stats.classes);
  Flatten(weapon.class_affinity.affinities, stats.affinities);
  return stats;
}

[[nodiscard]] SortStats ShieldStats(const VS::Items::ShieldLoadout& shield) {
  SortStats stats{.material = shield.base.material,
                  .current_dp = shield.current_dp,
                  .max_dp = shield.max_dp,
                  .current_pp = shield.current_pp,
                  .max_pp = shield.max_pp,
                  .strength = shield.attributes.current_strength,
                  .intelligence = shield.attributes.current_intelligence,
                  .agility = shield.attributes.current_agility};
  for (std::size_t i = 0; i < kSortTypeCount; ++i) {
    stats.types[i] = shield.types[i];
  }
  Flatten(shield.class_affinity.classes, stats.classes);
  Flatten(shield.class_affinity.affinities, stats.affinities);
  return stats;
}

// The part's classes run on into its affinities, as in the record.
[[nodiscard]] SortStats EquipmentStats(const VS::Items::EquipmentPart& part) {
  SortStats stats{.category = part.category,
                  .material = part.material,
                  .range = part.range.range,
                  .damage_type = part.damage_type,
                  .current_dp = part.current_dp,
                  .max_dp = part.max_dp,
                  .current_pp = part.current_pp,
                  .max_pp = part.max_pp,
                  .strength = part.strength,
                  .intelligence = part.intelligence,
                  .agility = part.agility};
  for (std::size_t i = 0; i < kSortTypeCount; ++i) {
    stats.types[i] = Signed(part.types[i]);
  }
  const std::size_t classes = std::size(part.classes);
  for (std::size_t i = 0; i < classes; ++i) {
    stats.classes[i] = Signed(part.classes[i]);
    stats.classes[classes + i] = Signed(part.affinities[i]);
    stats.affinities[i] = Signed(part.affinities[i]);
  }
  return stats;
}

class LiveHost final : public Host {
 public:
  explicit LiveHost(std::uint32_t* caller_chain = nullptr)
      : caller_chain_(caller_chain) {}

  void Refuse(std::string_view what) override {
    VS::Core::LogWarn("menu.framework", "{}", what);
  }

  std::span<MenuRow> Rows() override { return frameworkWorkspace.rows; }

  std::span<std::uint8_t> Strings() override {
    const Workspace& workspace = frameworkWorkspace;
    if (workspace.rows.empty()) {
      return {};
    }
    return {reinterpret_cast<std::uint8_t*>(workspace.strings.data()),
            workspace.strings.size()};
  }

  std::span<std::int32_t> RowTypes() override {
    if (frameworkWorkspace.rows.empty()) {
      return {};
    }
    return frameworkWorkspace.row_types;
  }

  std::span<std::uint8_t> MenuMemory() override {
    return {reinterpret_cast<std::uint8_t*>(&frameworkMenuMemory),
            kMenuMemoryBytes};
  }

  bool AllocateWorkspace() override {
    VS::Content::AcquireLiveOverlayWorkspace(kMenuWorkspaceOwner);
    void* const block =
        VS::Core::Memory::AllocateLiveFromHighEnd(kWorkspaceBytes);
    if (block == nullptr) {
      VS::Content::ReleaseLiveOverlayWorkspace(kMenuWorkspaceOwner);
      ForgetWorkspace();
      return false;
    }
    auto* const rows = static_cast<MenuRow*>(block);
    auto* const strings = reinterpret_cast<char*>(rows + kRowCount);
    frameworkWorkspace.rows = {rows, kRowCount};
    frameworkWorkspace.strings = {strings, kStringBufferBytes};
    frameworkWorkspace.row_types = {
        reinterpret_cast<std::int32_t*>(strings + kStringBufferBytes),
        kRowTypeCount};
    return true;
  }

  void ReleaseWorkspace() override {
    ForgetOverlayLoad();
    if (frameworkWorkspace.rows.empty()) {
      return;
    }
    VS::Content::ReleaseLiveOverlayWorkspace(kMenuWorkspaceOwner);
    VS::Core::Memory::FreeLiveFromHighEnd(frameworkWorkspace.rows.data());
    ForgetWorkspace();
  }

  void ForgetWorkspace() override {
    frameworkWorkspace.rows = {};
    frameworkWorkspace.strings = {};
    frameworkWorkspace.row_types = {};
    frameworkWorkspace.backdrop.reset();
  }

  std::span<ItemText> Items(ItemList list) override {
    const TrackedItems& tracked = Tracked(list);
    if (tracked.items == nullptr) {
      return {};
    }
    return {tracked.items, tracked.count};
  }

  bool HasItems(ItemList list) override {
    return Tracked(list).items != nullptr;
  }

  std::span<ItemText> AllocateItems(ItemList list, int count) override {
    const auto entries = static_cast<std::size_t>(std::max(count, 0));
    auto* const items = static_cast<ItemText*>(
        VS::Core::Memory::AllocateLiveFromHighEnd(entries * sizeof(ItemText)));
    TrackedItems& tracked = Tracked(list);
    tracked = {.items = items, .count = items != nullptr ? entries : 0};
    if (items == nullptr) {
      return {};
    }
    return {items, entries};
  }

  void FreeItems(ItemList list) override {
    TrackedItems& tracked = Tracked(list);
    if (tracked.items != nullptr) {
      VS::Core::Memory::FreeLiveFromHighEnd(tracked.items);
    }
    tracked = {};
  }

  Buttons Input() override { return LiveButtons(); }

  Settings MenuSettings() override {
    return {.cursor_memory = VS::Input::LiveSettings().cursor_memory,
            .information = VS::Input::LiveSettings().information,
            .menu_flags = VS::Input::LiveSettings().menu_flags};
  }

  void SetMenuFlags(std::uint32_t flags) override {
    VS::Input::LiveSettings().menu_flags = static_cast<std::uint16_t>(flags);
  }

  void PlaySound(MenuSound sound) override {
    switch (sound) {
      case MenuSound::kChange:
        VS::Menu::PlayChangeSound();
        break;
      case MenuSound::kSelect:
        VS::Menu::PlaySelectSound();
        break;
      case MenuSound::kLeave:
        VS::Menu::PlayLeaveSound();
        break;
      case MenuSound::kInvalid:
        VS::Menu::PlayInvalidSound();
        break;
      case MenuSound::kOpen:
        VS::Menu::PlayOpenSound();
        break;
    }
  }

  void InitInformationBox(InformationHeader header) override {
    VS::Menu::InitLiveInformationTextBox(header);
  }

  void SetInformationBoxState(std::uint8_t state) override {
    textBoxes[kInformationBox].state = state;
  }

  void ShowCommandRestriction(std::size_t reason) override {
    if (auto result = ShowLiveCommandRestriction(reason); !result) {
      Refuse(result.error());
    }
  }

  void ShowInformationMessage(std::span<const std::uint8_t> text) override {
    if (text.empty()) {
      Refuse("information message without text");
      return;
    }
    textBoxes[kInformationBox].flags.speaker_texture = kInformationPortrait;
    VS::Menu::SetLiveTextBoxText(kInformationBox, Mutable(text));
  }

  const Content::NativeTextCatalog* TextCatalog() const override {
    const auto* store = Content::DataStore::Get();
    return store && store->SaveText() ? &store->SaveText()->catalog : nullptr;
  }

  void ShowItemHelp(std::string_view id,
                    const Content::EquipmentDetail& detail) override {
    if (auto result = ShowLiveInformationHelp(id, detail); !result) {
      Refuse(result.error());
    }
  }

  void ShowSlotCount(std::string_view id, int count) override {
    const auto* catalog = TextCatalog();
    if (!catalog) {
      Refuse("missing gem slot text catalog");
      return;
    }
    const auto text = catalog->Find(id);
    if (!text) {
      Refuse(text.error());
      return;
    }
    const auto line =
        Content::BindNativeText(*text, {{"slot-count", count}}, id);
    if (!line) {
      Refuse(line.error());
      return;
    }
    if (auto shown = ShowLiveInformationText(id, *line); !shown) {
      Refuse(shown.error());
    }
  }

  void DismissInformationBox() override {
    VS::Menu::DismissLiveTextBox(kInformationBox);
  }

  void SetStringArgument(std::span<const std::uint8_t> text) override {
    VS::Battle::stringContext.strings[0] =
        text.empty() ? nullptr : Mutable(text);
  }

  int CurrentSceneId() override { return VS::Field::LiveCurrentSceneId(); }

  std::optional<RestrictionInputs> Restrictions() override {
    const VS::Battle::Actor* const actor = VS::Battle::characterState;
    if (actor == nullptr || actor->stats == nullptr ||
        actor->model == nullptr) {
      Refuse("action restrictions without Ashley");
      return std::nullopt;
    }
    return RestrictionInputs{
        .state_flags = VS::Actors::LiveActorStateFlags(0),
        .weapon_drawn = actor->model->weapon_drawn != 0,
        .mp = actor->stats->current_mp,
        .hp = actor->stats->current_hp,
        .statuses = static_cast<std::uint32_t>(actor->stats->statuses)};
  }

  bool IsActionUnlocked(int action) override {
    if (VS::Battle::LiveActionRule(action) == nullptr) {
      Refuse("action outside the action catalog");
      return false;
    }
    return VS::Battle::LiveActionUnlocked(action);
  }

  StoryFlags Story() override {
    return {.teleportation_state = VS::State::stateFlags.teleportation_state,
            .intro_state = VS::State::stateFlags.intro_state,
            .game_over = VS::State::stateFlags.game_over};
  }

  bool HasUnlockedSpellClass(int spell_class) override {
    return VS::Battle::LiveHasUnlockedSpellClass(spell_class) != 0;
  }

  bool HasUnlockedWeaponBreakArt() override {
    return VS::Battle::LiveHasUnlockedWeaponBreakArt() != 0;
  }

  bool HasUnlockedBattleAbility(int ability) override {
    return VS::Battle::LiveHasUnlockedBattleAbility(ability) != 0;
  }

  std::span<const std::uint8_t> AshleyName() override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      return {};
    }
    return BytesOf(VS::Battle::characterState->stats->name);
  }

  const char* LimbName(int limb) override {
    if (limb < 0 ||
        static_cast<std::size_t>(limb) >= std::size(VS::Battle::limbNames)) {
      Refuse("limb outside the limb names");
      return nullptr;
    }
    return VS::Battle::limbNames[limb];
  }

  void BeginOverlayLoad(int sub_menu, bool main_menu_program) override {
    std::uint32_t file_data = MainMenuProgram();
    if (!main_menu_program) {
      if (sub_menu < 0 ||
          static_cast<std::size_t>(sub_menu) >= kMenuFiles.size()) {
        Refuse("menu overlay outside the menu files");
        ForgetOverlayLoad();
        MenuImages().failed = true;
        return;
      }
      file_data = kMenuFiles[static_cast<std::size_t>(sub_menu)];
    }
    const Content::DiscFileExtent file{
        .sector = static_cast<int>(file_data >> kLbaShift),
        .bytes =
            static_cast<int>((file_data & kSectorCountMask) << kSectorShift)};
    static_cast<void>(BeginLiveMenuImageRead(
        sub_menu == 0 ? MenuImageKind::kMainMenu : MenuImageKind::kSubmenu,
        file));
  }

  bool IsOverlayLoaded() override {
    const MenuImageStorage& images = MenuImages();
    if (images.failed) return false;
    if (images.loading != nullptr) {
      return images.loading->Loaded(overlayRequest);
    }
    if (overlayRequest != nullptr) {
      Refuse("menu read has no image owner");
      return false;
    }
    return true;
  }

  void FinishOverlayLoad() override {
    MenuImageStorage& images = MenuImages();
    std::optional<int> loaded_lba;
    if (images.loading != nullptr) {
      if (overlayRequest == nullptr ||
          !images.loading->Loaded(overlayRequest)) {
        Refuse("menu image completion without a loaded owned read");
        return;
      }
      loaded_lba = overlayRequest->file.lba;
      if (!images.loading->ReleaseRead(overlayRequest)) return;
      images.loading = nullptr;
      overlayRequest = nullptr;
    } else if (images.failed || overlayRequest != nullptr) {
      Refuse("menu image completion without an image owner");
      return;
    }
    VS::Boot::WaitForOverlayReadyLive();
    if (!loaded_lba) {
      return;
    }
    if (*loaded_lba == Locate("MENU/MAINMENU.PRG").lba) {
      // The core handles ordinary MAINMENU loads; the item shortcut can
      // load that same program for a nonzero logical submenu.
      if (frameworkState.loaded_sub_menu != 0) {
        frameworkState.main_menu = {};
        ResetMainMenuOverlay();
      }
      return;
    }
    ResetLoadedSubmenu(*loaded_lba);
  }

  void ForgetOverlayLoad() override {
    ResetMenuImages();
    ForgetBackgroundBuffer();
    frameworkWorkspace.backdrop.reset();
  }

  // MAINMENU.PRG's other files' state (Program.hpp).
  void ResetMainMenuOverlay() override {
    EndProgramState(MenuProgram::kMainMenu);
  }

  bool ReleaseBackgroundBuffer() override {
    if (!frameworkWorkspace.background) return false;
    ForgetBackgroundBuffer();
    return true;
  }

  void StoreEquippedStats() override {
    VS::Items::Inventory::StoreLiveEquippedStats();
  }

  const Content::NativeImage* AcquireBackground() override {
    ForgetBackgroundBuffer();
    frameworkWorkspace.backdrop.reset();
    auto image = Content::LoadLiveMenuImage(Content::kMainMenuImage);
    if (!image) {
      Refuse(image.error());
      return nullptr;
    }
    return &frameworkWorkspace.background.emplace(std::move(*image));
  }

  void ForgetBackgroundBuffer() override {
    frameworkWorkspace.background.reset();
  }

  bool BindBackground(const Content::NativeImage& image) override {
    constexpr auto kWidth = Content::kAreaMapImage.width;
    constexpr auto kInset = (kWidth - Content::kMainMenuImage.width) / 2;
    if (!Content::IsMenuImage(image, Content::kMainMenuImage)) {
      Refuse("invalid main menu image");
      return false;
    }
    auto panel = std::make_shared<Content::NativeImage>();
    panel->depth = image.depth;
    panel->width = kWidth;
    panel->height = image.height;
    panel->palettes = image.palettes;
    // The margins sample index zero of the same palette, not a fixed color.
    panel->indices.resize(static_cast<std::size_t>(kWidth) * image.height);
    for (std::size_t y = 0; y < image.height; ++y) {
      std::ranges::copy(
          std::span(image.indices).subspan(y * image.width, image.width),
          std::span(panel->indices)
              .subspan(y * kWidth + kInset, image.width)
              .begin());
    }
    auto texture = Render::TextureInstance::Create(std::move(panel));
    if (!texture) {
      Refuse(texture.error());
      return false;
    }
    frameworkWorkspace.backdrop =
        std::make_shared<Render::TextureInstance>(*std::move(texture));
    return true;
  }

  void UpdateMiscItemShortcut(int mode) override {
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    Inventory::UpdateOwnedMiscItemShortcut(context, mode);
  }

  int RunOwnedStatusTerminalScreen(int state_index) {
    const std::uint8_t entry_state = SubmenuStep(state_index);
    if (entry_state == 0) {
      statusScreen.Destroy();
      return 0;
    }
    StatusScreenInstance* current = statusScreen.Get();
    if (current == nullptr) current = &statusScreen.Enter();
    current->step = entry_state;
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    const int result = Status::LiveUpdateOwnedStatusTerminal(
        context, current->screen, current->equipment_detail,
        current->equipment_list, current->frame, current->view,
        current->view_initialized, current->step);
    SetSubmenuStep(state_index, result != 0 ? 0 : current->step);
    if (result != 0) {
      statusScreen.Destroy();
    }
    return result;
  }

  int RunOwnedManualScreen(int state_index) {
    ManualScreenInstance* current = manualScreen.Get();
    if (current == nullptr) {
      current = &manualScreen.Enter();
      current->screen.step = SubmenuStep(state_index);
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    const int result = manual::LiveUpdateOwnedScreen(context, current->screen,
                                                     current->resources);
    SetSubmenuStep(state_index, current->screen.step);
    if (result != 0) {
      manualScreen.Destroy();
    }
    return result;
  }

  // Unlike the container-save screen, the score screen keeps its state after
  // it exits; only a completed MENU9.PRG load or teardown destroys it.
  int RunOwnedScoreScreen(int state_index) {
    Score::GazetteScreenInstance* current = scoreScreen.Get();
    if (current == nullptr) {
      current = &scoreScreen.Enter();
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    std::uint8_t phase = SubmenuStep(state_index);
    const int result =
        Score::UpdateLiveOwnedGazetteScreen(context, phase, *current);
    SetSubmenuStep(state_index, phase);
    return result;
  }

  // The data screen keeps its picker while it runs and ends with its result.
  int RunOwnedDataScreen(int state_index) {
    DataMenuScreenInstance* current = dataMenuScreen.Get();
    if (current == nullptr) {
      current = &dataMenuScreen.Enter();
      current->screen.step = SubmenuStep(state_index);
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    const int result = VS::Menu::Files::UpdateLiveDataMenu(
        context, current->screen, current->state, current->picker);
    SetSubmenuStep(state_index, current->screen.step);
    if (result != 0) {
      dataMenuScreen.Destroy();
    }
    return result;
  }

  // The game-over screen keeps its image and picker until a load, the title
  // or a teardown leaves it.
  int RunOwnedGameOverScreen(int state_index) {
    GameOverScreenInstance* current = gameOverScreen.Get();
    if (current == nullptr) {
      current = &gameOverScreen.Enter();
      current->screen.step = SubmenuStep(state_index);
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    const int result = VS::Menu::Files::UpdateLiveGameOver(
        context, current->screen, current->state, current->picker);
    SetSubmenuStep(state_index, current->screen.step);
    return result;
  }

  // The container save keeps its picker until it finishes.
  int RunOwnedContainerSaveScreen(int state_index) {
    ContainerSaveScreenInstance* current = containerSaveScreen.Get();
    if (current == nullptr) {
      current = &containerSaveScreen.Enter();
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    std::uint8_t step = SubmenuStep(state_index);
    const int result = VS::Menu::Files::UpdateLiveContainerSave(
        context, step, current->state, current->picker);
    SetSubmenuStep(state_index, step);
    if (result != 0) {
      containerSaveScreen.Destroy();
    }
    return result;
  }

  // The loot screen keeps its controllers across exits; reloading MENUB and
  // the interface teardown release them.
  int RunOwnedLootScreen(int state_index) {
    Loot::LootControllers* current = lootScreen.Get();
    if (current == nullptr) {
      current = &lootScreen.Enter();
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    std::uint8_t step = SubmenuStep(state_index);
    const int result = Loot::UpdateLiveOwnedLootScreen(context, step, *current);
    SetSubmenuStep(state_index, step);
    return result;
  }

  // The transfer screen keeps its controllers across exits; reloading MENUD
  // and the interface teardown release them.
  int RunOwnedContainerScreen(int state_index) {
    VS::Menu::container::TransferScreenState* current = containerScreen.Get();
    if (current == nullptr) {
      current = &containerScreen.Enter();
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    std::uint8_t step = SubmenuStep(state_index);
    const int result =
        VS::Menu::container::LiveUpdateOwnedScreen(context, step, *current);
    SetSubmenuStep(state_index, step);
    return result;
  }

  // The workshop session lives until MENUC reloads, the interface resets or
  // the scene changes.
  int RunOwnedSetupScreen(int state_index) {
    VS::Menu::Setup::Session* current = setupScreen.Get();
    if (current == nullptr) {
      current = &setupScreen.Enter();
    }
    const Tables tables = LiveTables();
    Context context{.state = frameworkState, .host = *this, .tables = tables};
    std::uint8_t step = SubmenuStep(state_index);
    const int result =
        VS::Menu::Setup::UpdateLiveOwnedSetup(context, *current, step);
    SetSubmenuStep(state_index, step);
    return result;
  }

  // Screens that run on the caller's typed framework context.
  [[nodiscard]] static bool RunsOnContext(Submenu submenu) {
    switch (submenu) {
      case Submenu::kBreakArts:
      case Submenu::kMagic:
      case Submenu::kBattleAbilities:
      case Submenu::kOptions:
      case Submenu::kResults:
      case Submenu::kUnlockNotifications:
      case Submenu::kRename:
      case Submenu::kMap:
        return true;
      default:
        return false;
    }
  }

  int RunContextScreen(Submenu submenu, int state_index) {
    const Tables tables = LiveTables();
    Context ctx{.state = frameworkState, .host = *this, .tables = tables};
    const int index = state_index & kSubmenuStateMask;
    switch (submenu) {
      case Submenu::kMagic:
        return Magic::RunLiveScreen(ctx, magicScreen, index);
      case Submenu::kBreakArts:
        return break_arts::RunScreen(ctx, breakArtsScreen, index);
      case Submenu::kBattleAbilities:
        return BattleAbilities::RunLiveAbilityScreen(ctx, battleAbilitiesScreen,
                                                     index);
      case Submenu::kOptions:
        return Options::RunLiveScreen(ctx, optionsScreen, index);
      case Submenu::kResults:
        return Results::RunLiveResultsScreen(ctx, resultsScreen, index);
      case Submenu::kUnlockNotifications:
        return BattleAbilities::RunLiveUnlockNotifications(
            ctx, unlockNotificationScreen, index);
      case Submenu::kRename:
        return Rename::RunLiveScreen(ctx, renameScreen, index);
      case Submenu::kMap:
        return map::RunLiveScreen(ctx, mapScreen, index);
      default:
        VS::Core::LogError("menu.framework",
                           "submenu does not run on the framework context");
        std::abort();
    }
  }

  std::optional<int> TryRunOwnedSubmenu(Submenu submenu, int state_index) {
    if (submenu == Submenu::kStatus) {
      return RunOwnedStatusTerminalScreen(state_index);
    }
    if (submenu == Submenu::kManual) {
      return RunOwnedManualScreen(state_index);
    }
    if (submenu == Submenu::kScore) {
      return RunOwnedScoreScreen(state_index);
    }
    if (submenu == Submenu::kData) {
      return RunOwnedDataScreen(state_index);
    }
    if (submenu == Submenu::kGameOver) {
      return RunOwnedGameOverScreen(state_index);
    }
    if (submenu == Submenu::kContainerSave) {
      return RunOwnedContainerSaveScreen(state_index);
    }
    if (submenu == Submenu::kLoot) {
      return RunOwnedLootScreen(state_index);
    }
    if (submenu == Submenu::kContainer) {
      return RunOwnedContainerScreen(state_index);
    }
    if (submenu == Submenu::kSetup) {
      return RunOwnedSetupScreen(state_index);
    }
    if (RunsOnContext(submenu)) {
      return RunContextScreen(submenu, state_index);
    }
    if (submenu == Submenu::kInventory) {
      const std::uint8_t entry_state = SubmenuStep(state_index);
      if (entry_state == 0) {
        inventoryScreen.Destroy();
        return 0;
      }
      InventoryScreenInstance* current = inventoryScreen.Get();
      if (current == nullptr) {
        current = &inventoryScreen.Enter();
        current->step = entry_state;
      }
      const Tables tables = LiveTables();
      Context context{.state = frameworkState, .host = *this, .tables = tables};
      const int result = Inventory::UpdateLiveOwnedInventoryScreen(
          context, current->screen, current->terminal, current->step);
      SetSubmenuStep(state_index, result != 0 ? 0 : current->step);
      if (result != 0) {
        inventoryScreen.Destroy();
      }
      return result;
    }
    return std::nullopt;
  }

  int RunSubmenu(Submenu submenu, int state_index) override {
    // Every submenu runs as an owned screen on the framework State.
    return TryRunOwnedSubmenu(submenu, state_index).value_or(0);
  }

  void DestroyScreens() override {
    mapScreen.DestroyWith(ReleaseMapScreen);
    DestroyOwners();
  }

  void BindInventoryViews() override {
    const auto& inventory = VS::Items::LiveInventoryOwner();
    if (inventory) {
      SessionShownItems().Show(*inventory);
    } else {
      SessionShownItems().Clear();
    }
  }

  void UpdateStatPanels() override {
    const Tables tables = LiveTables();
    Context ctx{.state = frameworkState, .host = *this, .tables = tables};
    UpdateOwnedEquipmentStatPages(ctx, 0);
    UpdateOwnedPrimaryStatPanel(ctx, 0);
    UpdateLiveDpPpBars(0);
  }

  void ReserveMenuTexturePages() override {
    VS::Render::ReserveLiveTexturePageRange(
        kMenuTexturePageFirst, kMenuTexturePageCount, kMenuTexturePageOwner);
  }

  void RetireMenuTexturePages() override {
    VS::Render::RetireLiveTexturePageRange(
        kMenuTexturePageFirst, kMenuTexturePageCount, kMenuTexturePageOwner);
  }

  void UploadImage(std::uint32_t position, std::span<const std::byte> pixels,
                   std::uint32_t size) override {
    VS::Render::UploadLiveImageRectangle(static_cast<int>(position),
                                         pixels.data(), static_cast<int>(size));
  }

  void ClearImage(const ImageRect& rect) override {
    RECT area{.x = rect.x, .y = rect.y, .w = rect.w, .h = rect.h};
    VS::Legacy::ClearImage(&area, 0, 0, 0);
  }

  void LoadBackgroundClut(std::span<const std::uint16_t> colors) override {
    if (colors.size() != kClutColors) {
      Refuse("invalid menu background palette length");
      return;
    }
    VS::Render::LoadLiveClutColors(colors.data(), kBackgroundClutRow, 0,
                                   kClutColors);
  }

  // func_800CA9C0's resets outside the menu (BATTLE.PRG 5BF94.c:3484).
  void ResetBattleInterface() override {
    VS::Battle::reuseSphereVolumes = 0;
    VS::Battle::hudStatusIconsHidden = 0;
    VS::Battle::hudSlideOffset = 0;
    VS::Effects::screenEffectOverlay = nullptr;
    VS::Battle::targetSphere = nullptr;
    VS::Render::ForgetLiveGimImages();
    VS::Battle::lowerScreenUiState = 0;
    VS::Battle::hudHidden = 0;
    VS::Battle::hudBattleMode = 0;
    VS::Battle::battleModeIndicatorStep = 0;
    VS::Battle::statusIconCarousel.word = VS::Battle::kStatusIconCarouselIdle;
    sceneNotificationBuffer = nullptr;
    ClearLiveInformationItem();
    ClearLivePageText();
    VS::Effects::ScreenDistortion::ResetLiveScreenOverlay();
    VS::Battle::actionSelection = &frameworkState.action_selection;
    textBoxes[0] = TextBoxState{};
    SessionTextBoxOrdering().Begin(0);
  }

  void SetBackgroundRaised(bool raised) override {
    VS::Battle::lowerScreenUiState = static_cast<char>(
        raised ? (VS::Battle::lowerScreenUiState | kLowerScreenBackgroundRaised)
               : (VS::Battle::lowerScreenUiState & kLowerScreenKept));
  }

  void DrawBackdrop(std::int32_t depth, std::uint8_t brightness,
                    std::optional<std::uint8_t> underlay) override {
    const auto& texture = frameworkWorkspace.backdrop;
    if (!texture) {
      Refuse("menu has no bound background");
      return;
    }
    constexpr std::uint32_t kGray = 0x010101;
    const auto& image = texture->Image();
    auto draw =
        Render::SolidRectangle({0, 0, static_cast<std::int16_t>(image.width),
                                static_cast<std::int16_t>(image.height)},
                               brightness * kGray);
    draw.material = {
        .textured = true,
        .semi_transparent = underlay.has_value(),
        .native_texture =
            Render::NativeTextureMaterial{texture, 0, Render::BlendMode::kAdd},
        .dither = false};
    if (underlay) {
      draw.underlay = Render::UnderlayShade{.brightness = *underlay};
    }
    for (auto& corner : draw.corners) {
      corner.u = static_cast<std::uint16_t>(corner.x);
      corner.v = static_cast<std::uint16_t>(corner.y);
    }
    if (!Render::SubmitSceneOverlay(depth, std::span(&draw, 1))) {
      Refuse("field refused menu background");
    }
  }

  void DrawScrollPanel(std::span<const Render::DrawPolygon> draws) override {
    if (!Render::SubmitFieldOverlay(Render::OverlayLayer::kMenuRow, draws)) {
      Refuse("field refused scrolling panel");
    }
  }

  Render::PacketQueue& Queue(Layer layer) override {
    for (QueueSlot& slot : queue_slots_) {
      if (slot.queue && slot.layer.base == layer.base &&
          slot.layer.slot == layer.slot) {
        return *slot.queue;
      }
    }
    const auto empty = std::ranges::find_if(
        queue_slots_, [](const QueueSlot& slot) { return !slot.queue; });
    if (empty == queue_slots_.end()) {
      Refuse("live menu requested too many packet queue layers in one call");
      std::abort();
    }
    empty->layer = layer;
    return empty->queue.emplace(Chain(layer));
  }

  Render::FontStyle& FontStyle() override {
    return VS::Render::LiveFontStyle();
  }

  void DrawCompactText(Layer layer, std::string_view text,
                       std::uint32_t position, std::uint32_t color) override {
    std::uint32_t* const chain = Chain(layer);
    if (chain == nullptr && layer.base != LayerBase::kCaller) {
      Refuse("compact text outside the frame's ordering table");
      return;
    }
    const std::string terminated(text);
    VS::Render::DrawLiveCompactTextColor(terminated.c_str(),
                                         static_cast<int>(position),
                                         static_cast<int>(color), chain);
  }

  int FrameBufferIndex() override { return VS::Render::frameBuf; }

  bool TabArrowsFrozen() override {
    return VS::Menu::Inventory::FreezeTabArrows() != 0;
  }

  AshleyPreviewState AshleyPreview() override {
    return VS::Menu::Inventory::AshleyPreview();
  }

  void SetAshleyPreview(const AshleyPreviewState& preview) override {
    VS::Menu::Inventory::AshleyPreview() = preview;
  }

  std::optional<AshleyMetrics> Ashley() override {
    const VS::Actors::ActorRecord* const record =
        VS::Actors::actorRecords[kAshleyRecord];
    if (record == nullptr) {
      Refuse("Ashley preview without Ashley's record");
      return std::nullopt;
    }
    return AshleyMetrics{.camera_distance = record->menu_camera_distance,
                         .collision_height = record->collision_height};
  }

  void BeginAshleyPreview() override {
    VS::Render::Camera& camera = VS::Render::FrameScratchpad().camera;
    previewBackup.projection_distance = VS::Render::projectionDistance;
    VS::Render::SetLiveCameraProjectionDistance(kPreviewProjectionDistance);
    previewBackup.view_matrix = VS::Render::FrameScratchpad().view_matrix;
    previewBackup.camera = camera;
    camera.angles.vx = 0;
    camera.angles.vy = 0;
    camera.angles.vz = 0;
    camera.far_clip = kPreviewFarClip;
    VS::Render::BuildLiveCameraViewMatrix();
  }

  void LoadActorPreview() override { LoadLiveActorPreview(0); }

  void ReleaseActorPreview() override { ReleaseLiveActorPreview(); }

  void EndAshleyPreview() override {
    VS::Render::SetLiveCameraProjectionDistance(
        previewBackup.projection_distance);
    VS::Render::FrameScratchpad().view_matrix = previewBackup.view_matrix;
    VS::Render::FrameScratchpad().camera = previewBackup.camera;
  }

  void DrawAshleyPreview(const Core::Math::Vec3& look_at,
                         const Core::Math::Vec3& position) override {
    VS::Render::Camera& camera = VS::Render::FrameScratchpad().camera;
    camera.look_at.vx = look_at.x;
    camera.look_at.vy = look_at.y;
    camera.look_at.vz = look_at.z;
    camera.position.vx = position.x;
    camera.position.vy = position.y;
    camera.position.vz = position.z;
    camera.angles.vx = 0;
    camera.angles.vy = 0;
    camera.angles.vz = 0;
    camera.far_clip = kPreviewFarClip;
    VS::Render::BuildLiveCameraViewMatrix();
    DrawLiveBackdropPreview(VS::Render::FrameScratchpad().view_matrix);
  }

  void UpdateActorAssetQueue() override {
    VS::Content::UpdateLiveActorAssetQueue();
  }

  int FindFreeActorAssetRequest() override {
    return VS::Content::FindLiveFreeActorAssetRequest();
  }

 private:
  struct QueueSlot {
    Layer layer{};
    std::optional<VS::Render::LivePacketQueue> queue;
  };
  static constexpr std::size_t kPacketQueueLayerCapacity = 16;

  // The ordering table entry a layer links into; null when it lies outside
  // the frame's table.
  [[nodiscard]] std::uint32_t* Chain(Layer layer) const {
    switch (layer.base) {
      case LayerBase::kCaller:
        return caller_chain_;
      case LayerBase::kScene:
        return VS::Render::LiveFrameOrderingEntry(
            VS::Render::LiveOrderingBase::kScene, layer.slot);
      case LayerBase::kOverlay:
        return VS::Render::LiveFrameOrderingEntry(
            VS::Render::LiveOrderingBase::kOverlay, layer.slot);
    }
    return nullptr;
  }

  std::uint32_t* caller_chain_;
  std::array<QueueSlot, kPacketQueueLayerCapacity> queue_slots_{};
};

// A menu frame or submenu run: the screens it runs act on their contexts.
class OwnedFrame {
 public:
  OwnedFrame() {
    if (ownedFrameDepth == 0) AdvanceItemMenuEntrance();
    ++ownedFrameDepth;
  }
  ~OwnedFrame() { --ownedFrameDepth; }
  OwnedFrame(const OwnedFrame&) = delete;
  OwnedFrame& operator=(const OwnedFrame&) = delete;
  OwnedFrame(OwnedFrame&&) = delete;
  OwnedFrame& operator=(OwnedFrame&&) = delete;
};

void CountBridgeCall() {
  if (ownedFrameDepth == 0) {
    return;
  }
  if (bridgeCallsInOwnedFrames++ == 0) {
    VS::Core::LogWarn("menu.framework",
                      "a context-free Live entry ran inside a menu frame");
  }
}

// One Live entry: the typed call on the session's State through a host for
// the caller's ordering table.
class LiveCall {
 public:
  explicit LiveCall(std::uint32_t* caller_chain = nullptr)
      : host_(caller_chain), tables_(LiveTables()) {
    CountBridgeCall();
  }
  ~LiveCall() = default;
  LiveCall(const LiveCall&) = delete;
  LiveCall& operator=(const LiveCall&) = delete;
  LiveCall(LiveCall&&) = delete;
  LiveCall& operator=(LiveCall&&) = delete;

  [[nodiscard]] Context& Ctx() { return ctx_; }

 private:
  LiveHost host_;
  Tables tables_;
  Context ctx_{.state = frameworkState, .host = host_, .tables = tables_};
};

void CopyRotation(const Core::Math::Mat3& rotation, MATRIX& matrix) {
  for (std::size_t row = 0; row < rotation.m.size(); ++row) {
    for (std::size_t column = 0; column < rotation.m[row].size(); ++column) {
      matrix.m[row][column] = rotation.m[row][column];
    }
  }
}
}  // namespace

Content::DiscQueueSlot* BeginLiveMenuImageRead(MenuImageKind kind,
                                               Content::DiscFileExtent file) {
  MenuImageStorage& images = MenuImages();
  Content::DiscImage* next = nullptr;
  switch (kind) {
    case MenuImageKind::kMainMenu:
      next = &images.main_menu;
      break;
    case MenuImageKind::kSubmenu:
      next = &images.submenu;
      break;
    default:
      Core::LogWarn("menu.framework", "menu image read refused: unknown kind");
      return nullptr;
  }
  if (images.loading != nullptr) images.loading->Reset();
  images.loading = next;
  images.failed = false;
  overlayRequest = next->Allocate(file);
  if (overlayRequest != nullptr) {
    if (!next->Enqueue(overlayRequest)) {
      next->Reset();
      overlayRequest = nullptr;
    }
  } else {
    overlayRequest = next->CompleteRefused();
  }
  images.failed = overlayRequest == nullptr;
  return overlayRequest;
}

State& SessionState() { return frameworkState; }

std::uint64_t LiveBridgeCallsInOwnedFrames() {
  return bridgeCallsInOwnedFrames;
}

void RunInLiveContext(LiveWork& work) {
  LiveCall call;
  work.Run(call.Ctx());
}

std::vector<RowText> LegacyRowTexts(char* const* text, std::size_t count) {
  std::vector<RowText> texts(count);
  if (text == nullptr) {
    return texts;
  }
  for (std::size_t i = 0; i < count; ++i) {
    texts[i] = {.name = Trusted(text[i * 2]),
                .description = Trusted(text[(i * 2) + 1])};
  }
  return texts;
}

Workspace& SessionWorkspace() { return frameworkWorkspace; }

MenuMemory& SessionMenuMemory() { return frameworkMenuMemory; }

ContainerSession& SessionContainer() { return frameworkContainer; }

TrackedItems& SessionItemRows() { return Tracked(ItemList::kRows); }

VS::Content::DiscQueueSlot*& MenuOverlayRequest() { return overlayRequest; }

VS::Items::LootListNode* SessionLootLists() {
  return reinterpret_cast<VS::Items::LootListNode*>(
      static_cast<std::uintptr_t>(frameworkState.loot_lists));
}

VS::Items::BattleLoot* SessionLootEntry() {
  return reinterpret_cast<VS::Items::BattleLoot*>(
      static_cast<std::uintptr_t>(frameworkState.loot_entry));
}

void SetSessionLootLists(VS::Items::LootListNode* lists) {
  frameworkState.loot_lists =
      LootListId{reinterpret_cast<std::uintptr_t>(lists)};
}

void SetSessionLootEntry(VS::Items::BattleLoot* entry) {
  frameworkState.loot_entry =
      LootEntryId{reinterpret_cast<std::uintptr_t>(entry)};
}

// BATTLE.PRG (5BF94.c).
int LoadLiveMenuOverlay(int packed_menu_state) {
  LiveCall call;
  return LoadMenuOverlay(call.Ctx(), packed_menu_state);
}

MenuRow* LiveMenuItem(int row) {
  LiveCall call;
  return &MenuItem(call.Ctx(), row);
}

MenuRow* SetLiveMenuItem(int row, int x, int y, int w, int background_width,
                         char* text) {
  LiveCall call;
  return &SetMenuItem(call.Ctx(),
                      {.row = row,
                       .x = x,
                       .y = y,
                       .w = w,
                       .background_width = background_width},
                      Trusted(text));
}

MenuRow& SetMenuItemText(Context& ctx, const RowPlacement& placement,
                         std::span<const std::uint8_t> text) {
  std::array<char, VS::Render::kTrustedEncodedTextBytes> copy{};
  copy.fill(static_cast<char>(VS::Render::kTextTerminator));
  std::memcpy(copy.data(), text.data(), std::min(text.size(), copy.size() - 1));
  return SetMenuItem(ctx, placement, Trusted(copy.data()));
}

MenuRow& SetLiveMenuItemText(const RowPlacement& placement,
                             std::span<const std::uint8_t> text) {
  LiveCall call;
  return SetMenuItemText(call.Ctx(), placement, text);
}

MenuRow* SetLiveMenuItemLabel(const RowPlacement& placement,
                              const Content::NativeTextCatalog& catalog,
                              std::string_view id) {
  LiveCall call;
  return SetMenuItemLabel(call.Ctx(), placement, catalog, id);
}

MenuRow* SetCommandTitle(Context* context, Submenu command,
                         const RowPlacement& placement) {
  const auto place = [&](Context& ctx) -> MenuRow* {
    return SetCommandTitle(ctx, command, placement);
  };
  return context ? place(*context) : WithLiveContext(place);
}

MenuRow& LiveMenuRow(int row) {
  LiveCall call;
  return MenuItem(call.Ctx(), row);
}

Buttons LiveButtons() {
  const auto buttons = VS::Input::LiveButtons();
  return {.pressed = buttons.pressed,
          .repeat = buttons.repeat,
          .held = buttons.held};
}

int LiveGradientStopColor(std::uint32_t gradient, std::uint32_t color_index,
                          int brightness) {
  LiveCall call;
  return static_cast<int>(
      GradientStopColor(call.Ctx(), gradient, color_index, brightness));
}

void DrawLiveMenuItem(MenuRow* row) {
  if (row == nullptr) {
    VS::Core::LogWarn("menu.framework", "drawing an absent menu row");
    return;
  }
  LiveCall call;
  DrawMenuItem(call.Ctx(), *row);
}

int UpdateLiveMainMenuSelection(int mode) {
  LiveCall call;
  return UpdateMainMenuSelection(call.Ctx(), mode);
}

void UpdateLiveMenuOverlay() {
  LiveCall call;
  const OwnedFrame frame;
  UpdateMenuOverlay(call.Ctx());
}

void InitLiveGameInterface() {
  LiveCall call;
  InitGameInterface(call.Ctx());
}

void ResetLiveBattleProgramState() { ResetBattleProgramState(frameworkState); }

void ResumeLiveAfterActionSelection() {
  LiveCall call;
  ResumeAfterActionSelection(call.Ctx());
}

void DestroyLiveMenuScreens() { DestroyOwners(); }

const VS::Menu::BattleAbilities::AbilityScreenState*
LiveBattleAbilitiesScreen() {
  return battleAbilitiesScreen.Get();
}

VS::Menu::Setup::Session* LiveSetupSession() { return setupScreen.Get(); }

VS::Menu::container::TransferScreenState* LiveContainerScreen() {
  return containerScreen.Get();
}
VS::Menu::Loot::LootControllers* LiveLootScreen() { return lootScreen.Get(); }
VS::Menu::Score::GazetteScreenInstance* LiveScoreScreen() {
  return scoreScreen.Get();
}
VS::Menu::Results::ResultsScreen* LiveResultsScreen() {
  return resultsScreen.Get();
}

bool CleanupLiveResultsScreen() {
  Results::ResultsScreen* const current = resultsScreen.Get();
  return current == nullptr ||
         Results::CleanupLiveResultsResources(current->resources);
}

void DrainLiveMapScreen() { mapScreen.Destroy(); }

int RunLiveSubmenu(int submenu, int state_index) {
  if (submenu < 0 || submenu > static_cast<int>(Submenu::kGameOver)) {
    VS::Core::LogWarn("menu.framework", "submenu {} is not a menu screen",
                      submenu);
    return 0;
  }
  LiveCall call;
  const OwnedFrame frame;
  return call.Ctx().host.RunSubmenu(static_cast<Submenu>(submenu), state_index);
}

int LiveActionRestrictionFlags(int mode) {
  LiveCall call;
  return ActionRestrictionFlags(call.Ctx(), mode);
}

int OpenLiveGameMenu(int menu_state, int mode) {
  LiveCall call;
  return OpenGameMenu(call.Ctx(), menu_state, mode);
}

int OpenLiveShortcutMenu(int shortcut) {
  LiveCall call;
  return OpenShortcutMenu(call.Ctx(), shortcut);
}

void ReleaseLiveMenuRows() {
  LiveCall call;
  ReleaseMenuRows(call.Ctx());
}

void OpenLiveLootListMenu(VS::Items::LootListNode* lists) {
  LiveCall call;
  OpenLootListMenu(call.Ctx(),
                   LootListId{reinterpret_cast<std::uintptr_t>(lists)});
}

void OpenLiveLootEntryMenu(VS::Items::BattleLoot* entry) {
  LiveCall call;
  OpenLootEntryMenu(call.Ctx(),
                    LootEntryId{reinterpret_cast<std::uintptr_t>(entry)});
}

void OpenLiveChestStorageMenu(int location) {
  LiveCall call;
  OpenChestStorageMenu(call.Ctx(), location);
}

void OpenLiveAbilityUnlockMenu(int art, int ability) {
  LiveCall call;
  OpenAbilityUnlockMenu(call.Ctx(), art, ability);
}

void OpenLiveChallengeMenu() {
  LiveCall call;
  OpenChallengeMenu(call.Ctx());
}

ActionSelection* LiveActionSelectionState() {
  {
    LiveCall call;
    static_cast<void>(ActionSelectionState(call.Ctx()));
  }
  return &frameworkState.action_selection;
}

int DrawLiveMainMenuCursor(int step, int position) {
  LiveCall call;
  return DrawMainMenuCursor(call.Ctx(), step, position);
}

// MAINMENU.PRG (58EC.c, C48.c).
void CreateLiveActionRows(int row_count, int sub_menu_id, char* menu_text[],
                          int row_types[]) {
  const std::size_t count = static_cast<std::uint32_t>(row_count) & kByteMask;
  const std::vector<RowText> texts = LegacyRowTexts(menu_text, count);
  LiveCall call;
  CreateActionRows(call.Ctx(), row_count, sub_menu_id, texts,
                   RowTypeSpan(row_types, count));
}

int LiveHighlightedActionRow() {
  LiveCall call;
  return HighlightedActionRow(call.Ctx());
}

void CreateLiveActionRowsText(int sub_menu_id, std::span<const RowText> texts,
                              std::span<const std::int32_t> row_types) {
  LiveCall call;
  CreateActionRows(call.Ctx(), static_cast<int>(texts.size()), sub_menu_id,
                   texts, row_types);
}

std::span<std::uint8_t> LiveMenuCursorMemory() {
  LiveHost host;
  return host.MenuMemory();
}

int LiveActionSelectionResult() {
  LiveCall call;
  return ActionSelectionResult(call.Ctx());
}

MenuRow* CreateLiveActionRow(int row, int x) {
  LiveCall call;
  return &CreateActionRow(call.Ctx(), row, x);
}

void UpdateLiveActionMenu() {
  LiveCall call;
  UpdateActionMenu(call.Ctx());
}

void UpdateLiveInformationVisibility(int source_row, int action_menu_state) {
  LiveCall call;
  UpdateInformationVisibility(call.Ctx(), source_row, action_menu_state);
}

void SetLiveCommandLabel(MenuCommand action) {
  LiveCall call;
  SetCommandLabel(call.Ctx(), action);
}

void DrawLiveCommandLabel() {
  LiveCall call;
  DrawCommandLabel(call.Ctx());
}

void SetLiveBackgroundFade(int fade_state) {
  LiveCall call;
  SetBackgroundFade(call.Ctx(), fade_state);
}

void DeactivateLiveRow(int row) {
  LiveCall call;
  DeactivateRow(call.Ctx(), row);
}

void DismissLiveInformationBox() {
  LiveCall call;
  DismissInformationBox(call.Ctx());
}

void InitializeLiveInformationBox() {
  LiveCall call;
  InitializeInformationBox(call.Ctx());
}

void SetLiveInformationMessage(char* message) {
  LiveCall call;
  SetInformationMessage(call.Ctx(), Trusted(message));
}

void SetLiveInformationMessageText(std::span<const std::uint8_t> message) {
  LiveCall call;
  SetInformationMessage(call.Ctx(), message);
}

void DrawLiveButtonIcon(ButtonIcon button, int x, int y,
                        std::uint32_t* before) {
  std::uint32_t* const chain =
      before != nullptr
          ? before
          : static_cast<std::uint32_t*>(
                VS::Render::FrameScratchpad().overlay_ordering_table);
  LiveCall call(chain);
  DrawButtonIcon(call.Ctx(), button, x, y, kCallerLayer);
}

int DrawLiveCursor(std::uint32_t step, int position) {
  LiveCall call;
  return DrawCursor(call.Ctx(), step, static_cast<std::uint32_t>(position));
}

int DrawLiveColoredInteger(int value, int xy, int color,
                           std::uint32_t* before) {
  LiveCall call(before);
  return static_cast<int>(
      DrawColoredInteger(call.Ctx(),
                         {.value = value,
                          .position = static_cast<std::uint32_t>(xy),
                          .color = static_cast<std::uint32_t>(color)},
                         kCallerLayer));
}

int DrawLiveComparedInteger(int value, int xy, int threshold,
                            std::uint32_t* before) {
  LiveCall call(before);
  return static_cast<int>(DrawComparedInteger(call.Ctx(), value,
                                              static_cast<std::uint32_t>(xy),
                                              threshold, kCallerLayer));
}

void DrawLiveNeutralInteger(int value, int xy, std::uint32_t* before) {
  LiveCall call(before);
  DrawNeutralInteger(call.Ctx(), value, static_cast<std::uint32_t>(xy),
                     kCallerLayer);
}

void DrawLiveFeatheredRowIcon(int direction, int xy, int uv_clut,
                              std::uint32_t* before) {
  LiveCall call(before);
  DrawFeatheredRowIcon(call.Ctx(), direction, static_cast<std::uint32_t>(xy),
                       static_cast<std::uint32_t>(uv_clut), kCallerLayer);
}

void DrawLiveMaterialIndicator(int material, int xy) {
  LiveCall call;
  DrawMaterialIndicator(call.Ctx(), material, static_cast<std::uint32_t>(xy));
}

void DrawLiveEquipmentStateIcon(int icon, int xy) {
  LiveCall call;
  DrawEquipmentStateIcon(call.Ctx(), icon, static_cast<std::uint32_t>(xy));
}

void DrawLiveRowIcon(int icon, int x, int y) {
  LiveCall call;
  DrawRowIcon(call.Ctx(), icon, x, y);
}

void SetLiveActionCostText(int index, char const* text, int x_offset,
                           int disabled) {
  LiveCall call;
  SetActionCostText(call.Ctx(), index, Trusted(text), x_offset, disabled);
}

void DrawLiveActionCostPanel() {
  LiveCall call;
  DrawActionCostPanel(call.Ctx());
}

void DrawLiveButtonPromptBackground(int x, int y, int w, int h) {
  LiveCall call;
  DrawButtonPromptBackground(call.Ctx(), {.x = x, .y = y, .w = w, .h = h});
}

void SetLiveBackgroundPriority(int ot_offset, int brightness) {
  LiveCall call;
  SetBackgroundPriority(call.Ctx(), ot_offset, brightness);
}

void CreateLiveMenuRows(int row_count, int row_info, char* strings[],
                        int row_types[]) {
  const auto count = static_cast<std::size_t>(std::max(row_count, 0));
  const std::vector<RowText> texts = LegacyRowTexts(strings, count);
  LiveCall call;
  CreateMenuRows(call.Ctx(), row_count, row_info, texts,
                 RowTypeSpan(row_types, count));
}

int CloseLiveRowsAndRememberCursor() {
  LiveCall call;
  return CloseRowsAndRememberCursor(call.Ctx());
}

int LiveHighlightedRow() {
  LiveCall call;
  return HighlightedRow(call.Ctx());
}

int LiveSelectedRow() {
  LiveCall call;
  return GetSelectedRow(call.Ctx());
}

MenuRow* CreateLiveListRow(int row, int x) {
  LiveCall call;
  return &CreateListRow(call.Ctx(), row, x);
}

void UpdateLiveRowSelection() {
  LiveCall call;
  UpdateRowSelection(call.Ctx());
}

void DrawLiveBackground(int brightness) {
  LiveCall call;
  DrawBackground(call.Ctx(), brightness);
}

int DrawLiveFeatheredRowCharacter(std::uint32_t character, int x, MenuRow* row,
                                  std::uint32_t* before) {
  if (row == nullptr) {
    VS::Core::LogWarn("menu.framework", "row character without a menu row");
    return x;
  }
  LiveCall call(before);
  return DrawFeatheredRowCharacter(call.Ctx(), character, x, *row,
                                   kCallerLayer);
}

void DrawLiveTabNavigation(int mode) {
  LiveCall call;
  DrawTabNavigation(call.Ctx(), mode);
}

void DrawLiveScrollableRow(MenuRow* row) {
  if (row == nullptr) {
    VS::Core::LogWarn("menu.framework", "drawing an absent scrollable row");
    return;
  }
  LiveCall call;
  DrawScrollableRow(call.Ctx(), *row);
}

void UpdateAndDrawLiveRows() {
  LiveCall call;
  UpdateAndDrawRows(call.Ctx());
}

void UpdateLiveScreen() {
  LiveCall call;
  UpdateScreen(call.Ctx());
}

int LiveNextFreeActorAssetRequest() {
  LiveCall call;
  return NextFreeActorAssetRequest(call.Ctx());
}

void FlyOutLiveRowLeft(int row) {
  LiveCall call;
  FlyOutRowLeft(call.Ctx(), row);
}

void FlyOutLiveRowsLeftExcept(int row) {
  LiveCall call;
  FlyOutRowsLeftExcept(call.Ctx(), row);
}

void FlyOutLiveRowRight(int row) {
  LiveCall call;
  FlyOutRowRight(call.Ctx(), row);
}

void ClearLiveMenuExcept(int row) {
  LiveCall call;
  ClearMenuExcept(call.Ctx(), row);
}

void FlyOutLiveRowsAndHoistSelection(int row, int offset) {
  LiveCall call;
  FlyOutRowsAndHoistSelection(call.Ctx(), row, offset);
}

int AreLiveMenuRowsIdle() {
  LiveCall call;
  return AreMenuRowsIdle(call.Ctx()) ? 1 : 0;
}

int LiveQuitDelay() {
  LiveCall call;
  return QuitDelay(call.Ctx());
}

int ReturnLiveFromSubmenu(int packed_menu_state) {
  LiveCall call;
  return ReturnFromSubmenu(call.Ctx(), packed_menu_state);
}

void UpdateLiveMainMenu(int packed_menu_state) {
  LiveCall call;
  UpdateMainMenu(call.Ctx(), packed_menu_state);
}

// The MENU*.PRG copies.
void RenderLiveAshley(AshleyRenderMode mode) {
  LiveCall call;
  RenderAshley(call.Ctx(), mode);
}

void ContinueLiveItemDetailsTransition(int row) {
  LiveCall call;
  ContinueItemDetailsTransition(call.Ctx(), row);
}

void UpdateLiveItemDetailsSelection(int row, char* text[],
                                    std::uint32_t row_type, int page) {
  const RowText details =
      text != nullptr
          ? RowText{.name = Trusted(text[0]), .description = Trusted(text[1])}
          : RowText{};
  LiveCall call;
  UpdateItemDetailsSelection(call.Ctx(), row, details, row_type, page);
}

int LiveWeaponSortValue(int stat, const VS::Items::WeaponLoadout* weapon) {
  if (weapon == nullptr) {
    VS::Core::LogWarn("menu.framework", "sort key of an absent weapon");
    return 0;
  }
  LiveCall call;
  return WeaponSortValue(call.Ctx(), stat, WeaponStats(*weapon));
}

int LiveShieldSortValue(int stat, const VS::Items::ShieldLoadout* shield) {
  if (shield == nullptr) {
    VS::Core::LogWarn("menu.framework", "sort key of an absent shield");
    return 0;
  }
  LiveCall call;
  return ShieldSortValue(call.Ctx(), stat, ShieldStats(*shield));
}

SortStats WeaponSortStats(const VS::Items::WeaponLoadout& weapon) {
  return WeaponStats(weapon);
}

SortStats ShieldSortStats(const VS::Items::ShieldLoadout& shield) {
  return ShieldStats(shield);
}

SortStats EquipmentSortStats(const VS::Items::EquipmentPart& part) {
  return EquipmentStats(part);
}

int LiveMiscSortValue(int stat, const MiscSortStats* misc) {
  if (misc == nullptr) {
    VS::Core::LogWarn("menu.framework", "sort key of an absent item");
    return 0;
  }
  return MiscSortValue(stat, *misc);
}

int LiveEquipmentSortValue(int stat,
                           const VS::Items::EquipmentPart* equipment) {
  if (equipment == nullptr) {
    VS::Core::LogWarn("menu.framework", "sort key of absent equipment");
    return 0;
  }
  LiveCall call;
  return EquipmentSortValue(call.Ctx(), stat, EquipmentStats(*equipment));
}

void SetLiveMenuVisible(int display) {
  LiveCall call;
  SetMenuVisible(call.Ctx(), display);
}

void ClearLiveMenuExceptTitle() {
  LiveCall call;
  ClearMenuExceptTitle(call.Ctx());
}

void BuildLiveYawMatrix(MATRIX* matrix, std::int16_t angle) {
  if (matrix == nullptr) {
    VS::Core::LogWarn("menu.framework", "yaw matrix without a matrix");
    return;
  }
  CopyRotation(BuildYawMatrix(angle), *matrix);
}

void BuildLivePitchMatrix(MATRIX* matrix, std::int16_t angle) {
  if (matrix == nullptr) {
    VS::Core::LogWarn("menu.framework", "pitch matrix without a matrix");
    return;
  }
  CopyRotation(BuildPitchMatrix(angle), *matrix);
}

void ShowLiveSecondaryTitle(char* text) {
  LiveCall call;
  ShowSecondaryTitle(call.Ctx(), Trusted(text));
}

void ResetLiveMainMenuStatics() {
  frameworkState.main_menu = {};
  ProgramState<TrackedItemLists>() = {};
}
}  // namespace VS::Menu::Framework
