#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Hud.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/MenuText.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Extract/IndexedText.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/InventoryTerminalWorld.hpp"
#include "Menu/Loot/LootPoliciesLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootTerminal.hpp"
#include "Menu/Loot/LootTerminalLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/Inventory.hpp"

using VS::Content::disc::Locate;
using VS::Content::disc::LocateAs;

namespace {
namespace inventory = VS::Menu::Inventory;
namespace framework = VS::Menu::Framework;
namespace content = VS::Content;
namespace loot = VS::Menu::Loot;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
constexpr std::string_view kItemModule = "MENU/MENU3.PRG";
constexpr std::string_view kLootModule = "MENU/MENUB.PRG";
constexpr unsigned kItemNavigation = 0x801053EC;
constexpr unsigned kLootNavigation = 0x80105454;
constexpr std::size_t kReadBudget = 32;
constexpr std::size_t kAnimationBudget = 32;
constexpr std::uint8_t kLootTeardown = 5;
constexpr std::uint8_t kContainerReturn = 8;
constexpr std::uint8_t kInventoryCountdown = 11;
constexpr unsigned kConfirm = 0x20;
constexpr unsigned kCancel = 0x40;
constexpr std::size_t kSoundSlots = 0x180;
constexpr std::size_t kAshleyActor = 0;
constexpr std::int32_t kLootTitleRow = 3;
constexpr std::uint8_t kBattleMenu = 4;
constexpr char kItemShortcut = 5;
constexpr loot::LootRow kTail = {
    .category = 5,
    .item = {.table = VS::Items::InventoryTable::kGem,
             .slot = 47,
             .generation = 1,
             .owner = 1},
    .slide_step = 9,
    .state = 5,
};

template <typename Entry>
bool IsBound(std::string_view module, unsigned address, Entry entry) {
  return content::ResolveModuleAddress(VS::Content::ModuleSymbols(), module,
                                       address) ==
         reinterpret_cast<void*>(entry);
}

int Navigate(std::string_view module, unsigned address, int initialize) {
  auto* entry = content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                              module, address);
  if (entry == nullptr) throw std::runtime_error("missing inventory entry");
  return reinterpret_cast<int (*)(int)>(entry)(initialize);
}

void EnterEmptyNavigation(std::string_view module, unsigned address) {
  REQUIRE(Navigate(module, address, 2) == 0);
  REQUIRE(Navigate(module, address, 0) == 0);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items == nullptr);
}

struct TerminalSession {
  TerminalSession() { inventory::ResetInventoryTerminalSession(); }
  ~TerminalSession() { inventory::ResetInventoryTerminalSession(); }
};

struct TerminalFixture : equipment_detail_tests::LiveFixture {
  std::vector<std::byte> arena = std::vector<std::byte>(0x20000);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  TerminalSession session;
  ValueRestore<decltype(VS::Battle::characterState)> saved_actor{
      VS::Battle::characterState};
  ValueRestore<VS::Battle::Actor*> saved_ashley{
      VS::Battle::actors[kAshleyActor]};
  ValueRestore<int> saved_sound_group{VS::Audio::nextSfxChannelGroup7E};
  ValueRestore<decltype(VS::State::stateFlags)> saved_flags{
      VS::State::stateFlags};
  ValueRestore<VS::Input::Settings> saved_settings{VS::Input::LiveSettings()};
  menu_session_tests::SavedMenuControl saved_control;
  ValueRestore<decltype(VS::Menu::Framework::SessionState().action_selection)>
      saved_action{VS::Menu::Framework::SessionState().action_selection};
  ValueRestore<decltype(VS::Battle::hudHidden)> saved_hud{
      VS::Battle::hudHidden};
  ValueRestore<decltype(VS::Battle::hudSlideOffset)> saved_hud_offset{
      VS::Battle::hudSlideOffset};
  ValueRestore<decltype(VS::Field::isFieldRenderingEnabled)> saved_field{
      VS::Field::isFieldRenderingEnabled};
  ValueRestore<int> saved_background{
      VS::Menu::Framework::SessionState().main_menu.background_fade_step};
  ValueRestore<int> saved_restrictions{
      VS::Menu::Framework::SessionState().action_restrictions};
  ValueRestore<VS::Menu::Framework::TrackedItems> saved_items{
      VS::Menu::Framework::SessionItemRows()};
  ValueRestore<std::span<int>> saved_types{
      VS::Menu::Framework::SessionWorkspace().row_types};
  ValueRestore<std::uint8_t> saved_freeze{
      VS::Menu::Inventory::FreezeTabArrows()};
  ValueRestore<std::uint8_t> saved_title_step{
      VS::Menu::Inventory::secondaryTitleAnimationStep};
  ValueRestore<std::uint8_t> saved_icons_step{
      VS::Menu::Inventory::itemCategoryIconsAnimationStep};
  ValueRestore<std::uint8_t> saved_status_step{
      VS::Menu::Inventory::statusCommandAnimationStep};
  content::DataStore::ScopedOverride text_store;
  std::array<int, framework::kRowTypeCount> row_types{};
  std::remove_pointer_t<decltype(VS::Battle::characterState)> actor{};
  std::remove_pointer_t<decltype(actor.stats)> stats{};
  std::array<std::uint32_t, kSoundSlots> sound_offsets{};
  std::array<std::uint16_t, kSoundSlots> sound_banks{};
  VS::Audio::Playback::ScopedLiveEffectTables sounds{
      {.program_offsets = sound_offsets,
       .bank_selectors = sound_banks,
       .program_data = {}}};

  TerminalFixture() {
    framework::ResetLiveMainMenuStatics();
    BindInventory();
    VS::Battle::characterState = &actor;
    VS::Battle::actors[kAshleyActor] = &actor;
    actor.stats = &stats;
    sound_offsets.fill(std::numeric_limits<std::uint32_t>::max());
    VS::State::stateFlags.intro_state = 3;
    VS::Input::LiveSettings().cursor_memory = 0;
    menu_session_tests::ClearMenuControl();
    VS::Menu::Framework::SessionState().action_selection = {};
    VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
    VS::Menu::Framework::SessionMenuMemory() = {};
    VS::Menu::Framework::SessionState().action_restrictions = 0;
    VS::Menu::Framework::SessionItemRows() = {};
    VS::Menu::Framework::SessionWorkspace().row_types = row_types;
    VS::Menu::Inventory::secondaryTitleEnabled = 0;
    VS::Menu::Inventory::itemCategoryIconsEnabled = 0;
    VS::Menu::Inventory::statusCommandState = 0;
    VS::Menu::Inventory::secondaryTitleAnimationStep = 0;
    VS::Menu::Inventory::itemCategoryIconsAnimationStep = 0;
    VS::Menu::Inventory::statusCommandAnimationStep = 0;
    const auto opened = content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) throw std::runtime_error(opened.error());
  }
  ~TerminalFixture() {
    CloseList();
    framework::ResetLiveMainMenuStatics();
  }

  void CloseList() {
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      static_cast<void>(framework::CloseLiveRowsAndRememberCursor());
    }
    framework::ClearLiveMenuExcept(framework::kNoRow);
  }
};

struct TextLoadingFixture : TerminalFixture {
  ArrayRestore<VS::Content::DiscQueueSlot,
               std::size(VS::Content::discRequestSlots)>
      saved_requests{VS::Content::discRequestSlots.data()};
  ValueRestore<VS::Content::DiscRequestCounts> saved_request_counts{
      VS::Content::discRequestCounts};
  ValueRestore<VS::Content::DiscDrive> saved_drive{VS::Content::discDriveState};

  TextLoadingFixture() {
    content::ResetLiveDiscDrive();
    content::InitializeLiveDiscQueue();
  }
  ~TextLoadingFixture() {
    if (VS::Core::Memory::LivePayloadCapacity(
            VS::Menu::Framework::ItemNames()) &&
        !UnloadText()) {
      VS::Core::Errorf("tests",
                       "menu terminal fixture could not drain its item text");
      std::abort();
    }
    content::ResetLiveDiscDrive();
  }
  bool CompleteTextRead() {
    for (std::size_t tick = 0; tick < kReadBudget; ++tick) {
      content::UpdateLiveDiscQueue();
      if (framework::LoadLiveItemText(0) != 0) return true;
    }
    return false;
  }
  bool UnloadText() {
    return CompleteTextRead() && framework::UnloadLiveItemTextWhenReady() != 0;
  }
  bool SettleRows() {
    for (std::size_t tick = 0; tick < kAnimationBudget; ++tick) {
      if (framework::AreLiveMenuRowsIdle() != 0) return true;
      ResetFrame();
      framework::UpdateLiveScreen();
    }
    return false;
  }
};

struct LootFixture : TextLoadingFixture {
  std::array<loot::LootRow, 3> consolidation_rows{};
  ValueRestore<VS::Items::InventoryModel*> saved_loot_inventory{
      loot::stagedInventory};
  ValueRestore<std::optional<VS::Items::InventoryModel>*> saved_backup{
      loot::inventoryBackup};
  ValueRestore<loot::LootRow*> saved_loot_rows{loot::lootList};
  ValueRestore<loot::LootRow*> saved_working{loot::lootListWorkingCopy};
  ValueRestore<VS::Menu::Framework::LootListId> saved_room_loot{
      VS::Menu::Framework::SessionState().loot_lists};
  ValueRestore<VS::Menu::Framework::LootEntryId> saved_chest{
      VS::Menu::Framework::SessionState().loot_entry};
  std::remove_pointer_t<decltype(VS::Menu::Framework::SessionLootEntry())>
      chest{};
  ValueRestore<std::size_t> saved_count{loot::lootListCount};
  ValueRestore<std::size_t> saved_offset{loot::lootListOffset};
  ValueRestore<std::size_t> saved_selected{loot::selectedLoot};
  ValueRestore<decltype(loot::previewedLoot)> saved_previewed{
      loot::previewedLoot};
  ValueRestore<decltype(loot::lootClaimed)> saved_claimed{loot::lootClaimed};
  ValueRestore<std::uint8_t> saved_controls{
      loot::ScreenControls().controls_enabled};
  ValueRestore<std::uint8_t> saved_show_inventory{loot::showInventory};
  ValueRestore<std::uint8_t> saved_show_loot{loot::showLoot};
  ValueRestore<std::uint8_t> saved_inventory_step{
      loot::inventoryCapacityFlyinTimer};
  ValueRestore<std::uint8_t> saved_loot_step{loot::lootLeftEdge};

  LootFixture() {
    if (loot::stagedInventory != nullptr || loot::inventoryBackup != nullptr ||
        loot::lootList != nullptr || loot::lootListWorkingCopy != nullptr) {
      throw std::runtime_error("loot integration requires an unused workspace");
    }
    const auto* store = content::DataStore::Get();
    if (!store || !store->Items())
      throw std::runtime_error("missing loot catalog");
    VS::Items::ReplaceLiveInventory(
        VS::test_support::InventoryValue(VS::Items::InventoryModel::Create(
            store->ItemsShared(), VS::Items::kCarriedPolicy)));
    BindInventory();
    loot::ResetLootTerminalSession();
    VS::Menu::Framework::SetSessionLootLists(nullptr);
    VS::Menu::Framework::SetSessionLootEntry(&chest);
    std::ranges::fill(VS::Menu::textBoxes, VS::Menu::TextBoxState{});
  }
  ~LootFixture() { loot::ResetLootTerminalSession(); }
  int Open() {
    ResetFrame();
    std::uint8_t step = 0;
    auto* entry = content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                                kLootModule, 0x80109E90);
    if (entry == nullptr) throw std::runtime_error("missing loot screen entry");
    return reinterpret_cast<int (*)(unsigned char*)>(entry)(&step);
  }
  void OpenAndLoad() {
    REQUIRE(Open() == 0);
    REQUIRE(CompleteTextRead());
    REQUIRE(loot::stagedInventory != nullptr);
    REQUIRE(loot::inventoryBackup != nullptr);
    REQUIRE(loot::lootList != nullptr);
    REQUIRE(loot::lootListWorkingCopy != nullptr);
  }
  void BeginInventoryTransition() {
    REQUIRE(loot::UpdateLiveInventoryTransition(1) == 0);
    REQUIRE(loot::UpdateLiveInventoryTransition(0) == 0);
  }
  static void CheckReleased() {
    CHECK(loot::stagedInventory == nullptr);
    CHECK(loot::inventoryBackup == nullptr);
    CHECK(loot::lootList == nullptr);
    CHECK(loot::lootListWorkingCopy == nullptr);
    CHECK(VS::Battle::stringContext.strings[0] == nullptr);
  }
  static std::string Definition(const VS::Items::InventoryModel& model,
                                std::uint32_t id) {
    const auto ref = model.Items().FindLegacy(id);
    const auto* definition = ref ? model.Items().Get(*ref) : nullptr;
    if (definition == nullptr) {
      throw std::runtime_error("missing loot fixture definition");
    }
    return definition->id;
  }
  void SeedConsolidation() {
    auto& staged = *loot::stagedInventory;
    const auto first = VS::test_support::InventoryValue(
        staged.Add(VS::Items::MiscItem{Definition(staged, 323), 2}));
    const auto second = VS::test_support::InventoryValue(
        staged.Add(VS::Items::MiscItem{Definition(staged, 323), 3}));
    auto blade = VS::test_support::InventoryBlade(17);
    blade.definition = Definition(staged, 17);
    const auto part =
        VS::test_support::InventoryValue(staged.Add(std::move(blade)));
    auto& inventory = VS::Items::LiveInventory();
    VS::test_support::InventoryValue(
        inventory.Add(VS::Items::MiscItem{Definition(inventory, 323), 80}));
    consolidation_rows = {loot::LootRow{1, part, 0, 0},
                          loot::LootRow{6, first, 0, 0},
                          loot::LootRow{6, second, 0, 0}};
    loot::lootListCount = consolidation_rows.size();
    for (std::size_t index = 0; index < consolidation_rows.size(); ++index) {
      loot::lootList[index] = consolidation_rows[index];
    }
    loot::lootList[loot::kLootRowCapacity - 1] = kTail;
    REQUIRE(loot::UpdateLiveStackConsolidation(2) == 0);
    loot::lootLeftEdge = 6;
  }
  void OpenConsolidationPrompt() {
    REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
    REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
    REQUIRE(VS::Menu::LiveInformationHelp() != nullptr);
    REQUIRE(SettleRows());
    REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
  }
  static void AnswerConsolidation(bool confirm) {
    VS::Input::LiveControllerState().buttons.pressed =
        confirm ? kConfirm : kCancel;
    REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
    VS::Input::LiveControllerState().buttons.pressed = 0;
    loot::lootLeftEdge = 6;
    REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
  }
  void CheckRestoredRows() const {
    for (std::size_t index = 0; index < consolidation_rows.size(); ++index) {
      CHECK(loot::lootList[index] == consolidation_rows[index]);
    }
    CHECK(loot::lootList[loot::kLootRowCapacity - 1] == kTail);
  }
};

// The menu framework's own loot screen, driven as UpdateMainMenu dispatches
// event menu 12.
struct LootOwnerFixture : LootFixture {
  static constexpr int kStateIndex = 12;
  static constexpr std::uint8_t kLoadText = 1;
  static constexpr std::uint8_t kSelection = 3;
  static constexpr std::uint8_t kSelectionInitialize = 0;
  static constexpr std::uint8_t kSelectionLeave = 2;
  static constexpr std::uint8_t kSelectionWaitPanels = 8;
  static constexpr std::uint8_t kMarker = 3;

  ValueRestore<std::uint8_t> saved_state{
      framework::SessionState().submenu_states[kStateIndex]};

  LootOwnerFixture() { framework::DestroyLiveMenuScreens(); }
  ~LootOwnerFixture() { framework::DestroyLiveMenuScreens(); }
  LootOwnerFixture(const LootOwnerFixture&) = delete;
  LootOwnerFixture& operator=(const LootOwnerFixture&) = delete;
  LootOwnerFixture(LootOwnerFixture&&) = delete;
  LootOwnerFixture& operator=(LootOwnerFixture&&) = delete;

  // One framework frame from `step`.
  int Run(std::uint8_t step) {
    ResetFrame();
    framework::SessionState().submenu_states[kStateIndex] =
        static_cast<char>(step);
    return framework::RunLiveSubmenu(
        static_cast<int>(framework::Submenu::kLoot), kStateIndex);
  }
  [[nodiscard]] static std::uint8_t Step() {
    return static_cast<std::uint8_t>(
        framework::SessionState().submenu_states[kStateIndex]);
  }

  // Opens the screen through the framework and loads its workspace and text.
  void OpenScreen() {
    REQUIRE(Run(0) == 0);
    REQUIRE(Step() == kLoadText);
    REQUIRE(CompleteTextRead());
    REQUIRE(loot::stagedInventory != nullptr);
  }

  // The first framework entry creates the screen's controllers.
  loot::LootControllers& Enter() {
    REQUIRE(framework::LiveLootScreen() == nullptr);
    OpenScreen();
    loot::LootControllers* const owned = framework::LiveLootScreen();
    REQUIRE(owned != nullptr);
    return *owned;
  }

  // One selection frame waiting for the loot panel, which has arrived.
  void RunPanelWait(loot::LootControllers& owned) {
    owned.selection.step = kSelectionWaitPanels;
    loot::lootLeftEdge = 0;
    REQUIRE(Run(kSelection) == 0);
  }

  // The teardown releases the workspace and leaves the screen.
  void Leave() {
    REQUIRE(Run(kLootTeardown) == 1);
    REQUIRE(Step() == 0);
    CheckReleased();
  }
};
}  // namespace

TEST_CASE("Inventory terminals retain all six distinct shared-header entries",
          "[inventory-terminal-live][F02591][F02592][F02597]") {
  CHECK(IsBound(kItemModule, 0x80104530, &inventory::UpdateLiveSortMenu));
  CHECK(IsBound(kLootModule, 0x80104608, &inventory::UpdateLiveLootSortMenu));
  CHECK(IsBound(kItemModule, 0x80104788, &inventory::UpdateLiveDiscardMenu));
  CHECK(
      IsBound(kLootModule, 0x80104860, &inventory::UpdateLiveLootDiscardMenu));
  CHECK(IsBound(kItemModule, kItemNavigation, &inventory::UpdateLiveItemList));
  CHECK(IsBound(kLootModule, kLootNavigation,
                &inventory::UpdateLiveLootItemList));
}

TEST_CASE("Inventory shortcut and screen keep their original module entries",
          "[inventory-terminal-live][F02553][F02636]") {
  CHECK(IsBound("MENU/MAINMENU.PRG", 0x800FAEBC,
                &inventory::UpdateLiveMiscItemShortcut));
  CHECK(
      IsBound(kItemModule, 0x80108970, &inventory::UpdateLiveInventoryScreen));
}

TEST_CASE("F02597 Live Manage uses independent MENU3 and MENUB text and flags",
          "[inventory-terminal-live][F02597]") {
  TerminalFixture fixture;
  REQUIRE(Navigate(kItemModule, kItemNavigation, 1) == 0);
  REQUIRE(Navigate(kItemModule, kItemNavigation, 0) == 0);
  const auto& labels = framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 2);
  CHECK(labels.front().name == "text.inventory.manage.equip");
  CHECK(fixture.FirstItem().flags == 0);
  fixture.CloseList();
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuB);
  REQUIRE(Navigate(kLootModule, kLootNavigation, 1) == 0);
  REQUIRE(Navigate(kLootModule, kLootNavigation, 0) == 0);
  REQUIRE(labels.size() == 2);
  CHECK(labels.front().name == "text.loot.manage.equip");
  CHECK(fixture.FirstItem().flags == 1);
}

TEST_CASE("F02597 Live loot does not inherit item-menu global restrictions",
          "[inventory-terminal-live][F02597]") {
  TerminalFixture fixture;
  fixture.AddWeapon();
  VS::Menu::Framework::SessionState().action_restrictions = 7;
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category = 1;
  REQUIRE(Navigate(kItemModule, kItemNavigation, 2) == 0);
  REQUIRE(Navigate(kItemModule, kItemNavigation, 0) == 0);
  CHECK((fixture.FirstItem().flags & 1) != 0);
  fixture.CloseList();
  REQUIRE(Navigate(kLootModule, kLootNavigation, 2) == 0);
  REQUIRE(Navigate(kLootModule, kLootNavigation, 0) == 0);
  CHECK((fixture.FirstItem().flags & 1) == 0);
}

TEST_CASE(
    "F02597 overlay reload resets only its file-backed navigation controller",
    "[inventory-terminal-live][inventory-reload][F02597][menu-overlay-"
    "reload]") {
  const bool loot = GENERATE(false, true);
  TerminalFixture fixture;
  const auto module = loot ? kLootModule : kItemModule;
  const auto address = loot ? kLootNavigation : kItemNavigation;
  const auto other_module = loot ? kItemModule : kLootModule;
  const auto other_address = loot ? kItemNavigation : kLootNavigation;
  menu_overlay_tests::Load load(
      loot ? 12 : 4, loot ? VS::Content::DiscFile{Locate("MENU/MENUB.PRG").lba,
                                                  Locate("MENU/MENUB.PRG").size}
                          : LocateAs<VS::Content::DiscFile>("MENU/MENU3.PRG"));
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category = 1;
  EnterEmptyNavigation(other_module, other_address);
  EnterEmptyNavigation(module, address);
  fixture.AddWeapon();
  CHECK(load.Poll() == 0);
  CHECK(Navigate(module, address, 0) == 0);
  CHECK(VS::Menu::Framework::SessionItemRows().items == nullptr);
  CHECK(load.Complete() == 1);
  CHECK(Navigate(other_module, other_address, 0) == 0);
  CHECK(VS::Menu::Framework::SessionItemRows().items == nullptr);
  REQUIRE(Navigate(module, address, 0) == 0);
  CHECK(VS::Menu::Framework::SessionItemRows().items != nullptr);
}

TEST_CASE("MENUB text loads its original module bytes again after a cold reset",
          "[inventory-terminal-live][F02597]") {
  content::DataStore::ScopedOverride restore;
  TerminalSession session;
  REQUIRE(content::DataStore::OpenShared(R"(Native\data)").has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr) {
    FAIL("data store was not opened");
    return;
  }
  const auto* entry = store->Find(kLootModule);
  if (entry == nullptr) {
    FAIL("MENUB module was not extracted");
    return;
  }
  const auto& table = VS::Extract::kLootTable;
  std::vector<std::uint8_t> expected(table.bytes);
  REQUIRE(store->Read(*entry, table.offset, expected));
  const auto original =
      VS::Extract::DecodeIndexedText(table, std::as_bytes(std::span(expected)));
  if (!original || !store->SaveText()) FAIL("missing original loot text");
  const auto check = [&] {
    for (const auto id : table.ids) {
      const auto line = store->SaveText()->catalog.Find(id);
      if (!line) FAIL(line.error());
      CHECK(content::FormatNativeText(*line, id) ==
            original->at(id).get<std::string>());
    }
  };
  check();
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuB);
  check();
  inventory::ResetInventoryTerminalSession();
  check();
}

TEST_CASE("F02553 MAINMENU reload restarts the live shortcut title phase",
          "[inventory-terminal-live][inventory-reload][F02553][menu-overlay-"
          "reload]") {
  TextLoadingFixture fixture;
  const int logical_submenu = GENERATE(0, 4);
  inventory::UpdateLiveMiscItemShortcut(0);
  CHECK(framework::LiveMenuRow(0).native_text_slot != 0);
  REQUIRE(fixture.UnloadText());
  framework::ClearLiveMenuExcept(framework::kNoRow);
  REQUIRE(fixture.SettleRows());
  {
    menu_overlay_tests::Load load(
        4, {Locate("MENU/MENU3.PRG").lba, Locate("MENU/MENU3.PRG").size});
    CHECK(load.Complete() == 1);
  }
  inventory::UpdateLiveMiscItemShortcut(0);
  CHECK(VS::Menu::Framework::ItemNames() == nullptr);
  menu_overlay_tests::Load load(
      logical_submenu,
      {Locate("MENU/MAINMENU.PRG").lba, Locate("MENU/MAINMENU.PRG").size});
  VS::Menu::Framework::SessionState().shortcut_invoked = kItemShortcut;
  CHECK(load.Complete() == 0);
  inventory::UpdateLiveMiscItemShortcut(0);
  CHECK(VS::Core::Memory::LivePayloadCapacity(VS::Menu::Framework::ItemNames())
            .has_value());
  REQUIRE(fixture.UnloadText());
}

TEST_CASE("MAINMENU reload restarts only MAINMENU program state",
          "[inventory-terminal-live][inventory-reload][menu-overlay-reload]"
          "[menu-program]") {
  VS::test_support::LiveInventoryScope inventory_scope;
  const int logical_submenu = GENERATE(0, 4);
  ValueRestore<framework::ItemNameRows> saved_names{framework::ItemNames()};
  const auto saved_order =
      inventory::CategoryOrder(VS::Items::ItemCategory::kWeapon);
  ValueRestore<framework::AshleyPreviewState> saved_preview{
      inventory::AshleyPreview()};
  inventory::FreezeTabArrows() = 1;
  framework::BladeCategoryHands()[0] = 9;
  framework::StatusViewCursorTable()[0] = 0;
  framework::StatusViewNavigationTable()[3][0] = 9;
  inventory::AshleyPreview().y_offset = 5;
  {
    menu_overlay_tests::Load load(
        logical_submenu,
        {Locate("MENU/MAINMENU.PRG").lba, Locate("MENU/MAINMENU.PRG").size});
    CHECK(load.Complete() == 1);
  }
  CHECK(inventory::FreezeTabArrows() == 0);
  CHECK(inventory::CategoryOrder(VS::Items::ItemCategory::kWeapon) ==
        saved_order);
  CHECK(framework::BladeCategoryHands() ==
        framework::WeaponHandTable{0, 0, 1, 0, 1, 0, 1, 1, 1, 0});
  CHECK(framework::StatusViewCursorTable() ==
        framework::kStatusViewCursorPositions);
  CHECK(framework::StatusViewNavigationTable() ==
        framework::kStatusViewNavigation);
  CHECK(framework::ItemNames() == nullptr);
  CHECK(inventory::AshleyPreview().y_offset == 5);
}

TEST_CASE("F02636 only MENU3 reload clears the live exit countdown",
          "[inventory-terminal-live][inventory-reload][F02636]") {
  TerminalFixture fixture;
  VS::Menu::Framework::ItemNames() = nullptr;
  VS::Menu::Framework::SessionState().control.return_state = 1;
  std::uint8_t step = kContainerReturn;
  REQUIRE(inventory::UpdateLiveInventoryScreen(&step) == 0);
  REQUIRE(step == kInventoryCountdown);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuB);
  CHECK(inventory::UpdateLiveInventoryScreen(&step) == 0);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenu3);
  CHECK(inventory::UpdateLiveInventoryScreen(&step) == 1);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu ==
        kBattleMenu);
}

TEST_CASE("Inventory framework path retains its screen state across frames",
          "[inventory-terminal-live][menu-screen]") {
  TerminalFixture fixture;
  constexpr int kStateIndex = 0;
  struct ScreenCleanup {
    ~ScreenCleanup() { framework::DestroyLiveMenuScreens(); }
  } cleanup;
  ValueRestore<std::uint8_t> saved_submenu{
      framework::SessionState().submenu_states[kStateIndex]};
  framework::SessionState().submenu_states[kStateIndex] = kContainerReturn;
  framework::SessionState().control.return_state = 1;

  REQUIRE(framework::RunLiveSubmenu(
              static_cast<int>(framework::Submenu::kInventory), kStateIndex) ==
          0);
  REQUIRE(framework::SessionState().submenu_states[kStateIndex] ==
          kInventoryCountdown);
  framework::SessionState().submenu_states[kStateIndex] =
      static_cast<char>(0x7f);
  REQUIRE(framework::RunLiveSubmenu(
              static_cast<int>(framework::Submenu::kInventory), kStateIndex) ==
          0);
  REQUIRE(framework::SessionState().submenu_states[kStateIndex] ==
          kInventoryCountdown);
  bool remained_active = true;
  for (int frame = 0; frame < 9; ++frame) {
    const int result = framework::RunLiveSubmenu(
        static_cast<int>(framework::Submenu::kInventory), kStateIndex);
    remained_active = remained_active && result == 0;
  }
  CHECK(remained_active);
  CHECK(framework::SessionState().submenu_states[kStateIndex] ==
        kInventoryCountdown);
}

// The owned screen runs on the framework State: its exit reaches the menu
// control through the State, which the framework entry stores last.
TEST_CASE("Inventory framework path leaves through the framework State",
          "[inventory-terminal-live][menu-screen]") {
  TerminalFixture fixture;
  constexpr int kStateIndex = 0;
  constexpr int kFrameBudget = 16;
  constexpr int kExitFrame = 12;
  struct ScreenCleanup {
    ~ScreenCleanup() { framework::DestroyLiveMenuScreens(); }
  } cleanup;
  ValueRestore<std::uint8_t> saved_submenu{
      framework::SessionState().submenu_states[kStateIndex]};
  ValueRestore<framework::ItemNameRows> saved_names{framework::ItemNames()};
  framework::ItemNames() = nullptr;
  framework::SessionState().submenu_states[kStateIndex] = kContainerReturn;
  framework::SessionState().control.return_state = 1;

  int frames = 0;
  int result = 0;
  while (result == 0 && frames < kFrameBudget) {
    result = framework::RunLiveSubmenu(
        static_cast<int>(framework::Submenu::kInventory), kStateIndex);
    ++frames;
  }
  CHECK(result == 1);
  CHECK(frames == kExitFrame);
  CHECK(framework::SessionState().control.current_menu == kBattleMenu);
  CHECK(framework::SessionState().submenu_states[kStateIndex] == 0);
}

TEST_CASE("Loot terminal module entries retain their distinct call shapes",
          "[loot-terminal-live][F02843][F02844][F02845][F02864][F02865]") {
  CHECK(IsBound(kLootModule, 0x801066CC, &loot::UpdateLiveInventoryTransition));
  CHECK(IsBound(kLootModule, 0x80106B80, &loot::UpdateLiveDisassembly));
  CHECK(IsBound(kLootModule, 0x801073E0, &loot::UpdateLiveStackConsolidation));
  CHECK(IsBound(kLootModule, 0x80109750, &loot::UpdateLiveLootSelection));
  CHECK(IsBound(kLootModule, 0x80109E90, &loot::UpdateLiveLootScreen));
}

TEST_CASE(
    "F02843 MENUB reload restarts its controller without releasing storage",
    "[loot-terminal-live][inventory-reload][F02843][menu-overlay-reload]") {
  LootFixture fixture;
  fixture.OpenAndLoad();
  auto* const owned = loot::stagedInventory;
  fixture.BeginInventoryTransition();
  {
    menu_overlay_tests::Load load(
        4, {Locate("MENU/MENU3.PRG").lba, Locate("MENU/MENU3.PRG").size});
    CHECK(load.Complete() == 1);
  }
  VS::Menu::Inventory::selectedItemCategoryIconOnTop = 1;
  REQUIRE(loot::UpdateLiveInventoryTransition(0) == 0);
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 0);
  framework::ClearLiveMenuExcept(framework::kNoRow);
  REQUIRE(fixture.SettleRows());
  menu_overlay_tests::Load load(
      12, {Locate("MENU/MENUB.PRG").lba, Locate("MENU/MENUB.PRG").size});
  CHECK(load.Complete() == 1);
  CHECK(loot::stagedInventory == owned);
  REQUIRE(loot::UpdateLiveInventoryTransition(0) == 0);
  CHECK(framework::LiveMenuRow(kLootTitleRow).state ==
        framework::RowState::kSlideX);
  const auto* store = content::DataStore::Get();
  if (!store || !store->SaveText()) FAIL("unloaded loot catalog");
  CHECK(content::ValidateLootText(store->SaveText()->catalog));
}

TEST_CASE(
    "F02865 live teardown and cold session permit another owned workspace",
    "[loot-terminal-live][F02865]") {
  const bool cold = GENERATE(false, true);
  LootFixture fixture;
  const auto refusals = loot::LootTerminalLiveRefusalCount();
  for (int visit = 0; visit < 2; ++visit) {
    fixture.OpenAndLoad();
    auto delivery = VS::test_support::InventoryWeapon();
    delivery.blade.definition =
        LootFixture::Definition(*loot::stagedInventory, 1);
    delivery.grip.definition =
        LootFixture::Definition(*loot::stagedInventory, 96);
    const auto item = VS::test_support::InventoryValue(
        loot::stagedInventory->Deliver(std::move(delivery)));
    const auto* weapon = loot::stagedInventory->Weapon(item);
    REQUIRE(weapon != nullptr);
    if (weapon == nullptr) return;
    VS::Battle::stringContext.strings[0] =
        const_cast<char*>(weapon->name.data());
    if (cold) {
      const auto entry = +[] { return 0; };
      CHECK(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
      REQUIRE(fixture.UnloadText());
    } else {
      std::uint8_t step = kLootTeardown;
      REQUIRE(loot::UpdateLiveLootScreen(&step) == 1);
      CHECK(step == 0);
    }
    fixture.CheckReleased();
  }
  CHECK(loot::LootTerminalLiveRefusalCount() == refusals);
}

TEST_CASE("The framework loot screen owns its nested controllers",
          "[loot-terminal-live][loot-owner][F02864][F02865]") {
  LootOwnerFixture fixture;
  loot::LootControllers& owned = fixture.Enter();
  fixture.RunPanelWait(owned);
  CHECK(owned.selection.step == LootOwnerFixture::kSelectionInitialize);
  CHECK(loot::ScreenControls().controls_enabled == 1);
  owned.selection.step = LootOwnerFixture::kSelectionWaitPanels;
  REQUIRE(loot::UpdateLiveLootSelection(1) == 0);
  CHECK(owned.selection.step == LootOwnerFixture::kSelectionWaitPanels);
  CHECK(framework::LiveLootScreen() == &owned);
}

TEST_CASE("The framework loot screen persists across exits and other loads",
          "[loot-terminal-live][loot-owner][F02865]") {
  LootOwnerFixture fixture;
  loot::LootControllers& owned = fixture.Enter();
  owned.consolidation.saved_count = LootOwnerFixture::kMarker;
  fixture.Leave();
  {
    menu_overlay_tests::Load other(
        3, LocateAs<content::DiscFile>("MENU/MENU2.PRG"));
    REQUIRE(other.Complete() == 1);
  }
  {
    menu_overlay_tests::Load pending(
        12, LocateAs<content::DiscFile>("MENU/MENUB.PRG"));
    REQUIRE(pending.Poll() == 0);
    CHECK(framework::LiveLootScreen() == &owned);
  }
  fixture.OpenScreen();
  CHECK(framework::LiveLootScreen() == &owned);
  CHECK(owned.consolidation.saved_count == LootOwnerFixture::kMarker);
  framework::DestroyLiveMenuScreens();
  CHECK(framework::LiveLootScreen() == nullptr);
}

TEST_CASE("A completed MENUB load replaces the framework loot screen",
          "[loot-terminal-live][loot-owner][F02865][menu-overlay-reload]") {
  LootOwnerFixture fixture;
  static_cast<void>(fixture.Enter());
  fixture.Leave();
  {
    menu_overlay_tests::Load reload(
        12, LocateAs<content::DiscFile>("MENU/MENUB.PRG"));
    REQUIRE(reload.Complete() == 1);
  }
  CHECK(framework::LiveLootScreen() == nullptr);
  CHECK(fixture.Enter().consolidation.saved_count == 0);
}

// The screen runs on the framework State, so the result it leaves for the
// main menu must reach the State; RunLiveSubmenu stores that State over the
// live variables when it returns.
TEST_CASE("The framework loot screen reports its result on the State",
          "[loot-terminal-live][loot-owner][F02864][F02865]") {
  LootOwnerFixture fixture;
  const ValueRestore<decltype(framework::SessionState().action_selection)>
      saved_selection{framework::SessionState().action_selection};
  loot::LootControllers& owned = fixture.Enter();
  loot::lootListCount = 0;
  REQUIRE(loot::Live::UpdateLeaveConfirmation(1) == 0);
  owned.selection.step = LootOwnerFixture::kSelectionLeave;
  framework::SessionState().action_selection.selection_kind = 0;
  REQUIRE(fixture.Run(LootOwnerFixture::kSelection) == 0);
  CHECK(LootOwnerFixture::Step() == kLootTeardown);
  CHECK(framework::SessionState().action_selection.selection_kind == 1);
  fixture.Leave();
  CHECK(framework::SessionState().action_selection.selection_kind == 1);
}

TEST_CASE(
    "F02845 live consolidation conserves small loot on confirm and cancel",
    "[loot-terminal-live][F02845][issue-412]") {
  const bool confirm = GENERATE(false, true);
  LootFixture fixture;
  fixture.OpenAndLoad();
  fixture.SeedConsolidation();
  auto& staged = *loot::stagedInventory;
  const auto before = staged.State();
  REQUIRE(loot::UpdateLiveStackConsolidation(0) == 0);
  CHECK(loot::lootListCount == 1);
  CHECK(staged.State().misc.front().item.count == 5);
  fixture.OpenConsolidationPrompt();
  fixture.AnswerConsolidation(confirm);
  const auto after = staged.State();
  std::uint32_t total = 0;
  for (const auto& item : after.misc) {
    if (item.item.definition == LootFixture::Definition(staged, 323)) {
      total += item.item.count;
    }
  }
  CHECK(total == 5);
  CHECK(after.blades == before.blades);
  if (confirm) {
    CHECK(after.misc.size() == 1);
    CHECK(loot::lootListCount == 2);
  } else {
    CHECK(after == before);
    fixture.CheckRestoredRows();
  }
}

TEST_CASE("Protected loot grows the caution for a wrapped name and arrow",
          "[inventory-text][loot-terminal-live]") {
  LootFixture fixture;
  VS::Menu::InitLiveInformationTextBox(VS::Menu::InformationHeader::kCaution);
  const auto original = VS::Menu::textBoxes[7].y_indent;
  const auto name = content::ParseNativeText(
      "{palette:slot=1,bank=current}" + std::string(42, 'A') + " Seal",
      "test.key");
  if (!name) FAIL(name.error());
  REQUIRE(VS::Menu::ShowLiveInformationItem("text.loot.leave.protected", {},
                                            *name));
  const auto* shown = VS::Menu::LiveInformationHelp();
  if (!shown || shown->glyphs.size() < 2)
    FAIL("missing protected-item warning");
  CHECK(shown->glyphs.back().y == 26);
  CHECK(shown->glyphs.at(shown->glyphs.size() - 2).palette == 1);
  CHECK(shown->glyphs.back().palette == 0);
  CHECK(VS::Menu::textBoxes[7].y_indent == original - 13);
  REQUIRE(VS::Menu::ShowLiveInformationHelp("text.loot.chest.empty"));
  CHECK(VS::Menu::textBoxes[7].y_indent == original);
}

TEST_CASE("Loot confirmations own the name and retire a failed replacement",
          "[inventory-text][loot-terminal-live]") {
  LootFixture fixture;
  const auto previous = VS::Battle::stringContext.strings[0];
  const auto prompt = "text.loot.disassemble.confirm";
  {
    auto name = content::ParseNativeText(
        "{palette:slot=1,bank=current}Practice{spacing:6}Blade", "test.name");
    if (!name) FAIL(name.error());
    REQUIRE(VS::Menu::ShowLiveInformationItem(prompt, {}, *name));
  }
  const auto* shown = VS::Menu::LiveInformationHelp();
  if (!shown || shown->glyphs.size() < 2) FAIL("missing disassembly prompt");
  CHECK(shown->glyphs.at(shown->glyphs.size() - 2).palette == 1);
  CHECK(shown->glyphs.back().palette == 0);
  CHECK(VS::Battle::stringContext.strings[0] == previous);
  CHECK_FALSE(VS::Menu::ShowLiveInformationItem(prompt, "blade.missing"));
  CHECK(VS::Menu::LiveInformationHelp() == nullptr);
  CHECK(VS::Menu::textBoxes[7].speed == 0);
  CHECK(VS::Menu::textBoxes[7].flags.done != 0);
}
