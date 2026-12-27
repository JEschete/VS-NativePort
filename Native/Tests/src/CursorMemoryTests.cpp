#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/LearningCatalog.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/SettingsText.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Mpd.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/BreakArtsLive.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OptionsLive.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Setup/Assembly.hpp"
#include "Menu/Setup/Combination.hpp"
#include "Menu/Setup/SetupLive.hpp"
#include "Menu/Setup/SetupScreen.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/WorkshopInventory.hpp"
#include "Render/GameFontLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"

using VS::Content::WorkshopKind;

namespace {
struct CursorFixture {
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  VS::Menu::Framework::MenuMemory saved_memory =
      VS::Menu::Framework::SessionMenuMemory();
  std::span<VS::Menu::Framework::MenuRow> saved_items =
      VS::Menu::Framework::SessionWorkspace().rows;
  VS::Menu::Framework::TrackedItems saved_text =
      VS::Menu::Framework::SessionItemRows();
  int saved_selected =
      VS::Menu::Framework::SessionState().main_menu.selected_row;
  int saved_animation =
      VS::Menu::Framework::SessionState().main_menu_cursor_animation;
  std::uint8_t saved_root =
      VS::Menu::Framework::SessionState().submenu_states[0];
  std::uint8_t saved_page =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_page;
  std::uint8_t saved_row_info =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_row_info;
  std::uint8_t saved_row_y =
      VS::Menu::Framework::SessionState().main_menu.menu_row_y_offset;
  std::uint8_t saved_list_row =
      VS::Menu::Framework::SessionState().main_menu.items_list_row;
  std::uint8_t saved_id =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_id;
  std::uint16_t saved_count =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count;
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 768> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  struct {
    std::array<VS::Menu::Framework::MenuRow, 40> rows{};
    std::array<std::byte, 0x124> scratch{};
  } workspace;
  std::array<char*, 40> strings{};
  std::array<int, 20> row_types{};

  CursorFixture() {
    VS::Menu::Framework::SessionWorkspace().rows = workspace.rows;
    VS::Menu::Framework::SessionItemRows() = {};
    VS::Menu::Framework::SessionMenuMemory() = {};
    VS::Input::LiveSettings().menu_flags = 0x3FF;
  }

  ~CursorFixture() {
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      VS::Core::Memory::FreeLiveFromHighEnd(
          VS::Menu::Framework::SessionItemRows().items);
    }
    VS::Input::LiveSettings() = saved_settings;
    VS::Menu::Framework::SessionMenuMemory() = saved_memory;
    VS::Menu::Framework::SessionWorkspace().rows = saved_items;
    VS::Menu::Framework::SessionItemRows() = saved_text;
    VS::Menu::Framework::SessionState().main_menu.selected_row = saved_selected;
    VS::Menu::Framework::SessionState().main_menu_cursor_animation =
        saved_animation;
    VS::Menu::Framework::SessionState().submenu_states[0] = saved_root;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_page = saved_page;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_row_info =
        saved_row_info;
    VS::Menu::Framework::SessionState().main_menu.menu_row_y_offset =
        saved_row_y;
    VS::Menu::Framework::SessionState().main_menu.items_list_row =
        saved_list_row;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_id = saved_id;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count =
        saved_count;
  }

  void OpenRows(int count) {
    VS::Menu::Framework::CreateLiveMenuRows(count, 0x100, strings.data(),
                                            row_types.data());
  }
};

struct PuzzleOptionsFixture {
  CursorFixture rows;
  VS::test_support::CommandTextFixture catalog;
  std::uint8_t saved_disabled = VS::State::stateFlags.puzzle_mode_disabled;

  PuzzleOptionsFixture() {
    for (const auto id : VS::Content::kOptionsTextIds) {
      catalog.text["strings"][id] = "Option";
    }
    catalog.Publish();
  }

  ~PuzzleOptionsFixture() {
    VS::State::stateFlags.puzzle_mode_disabled = saved_disabled;
  }
};

struct BreakArtMenuFixture {
  static constexpr int kStateIndex = 2;

  CursorFixture rows;
  VS::Content::DataStore::ScopedOverride catalog;
  VS::Render::ScopedLiveVariableFont font{
      VS::test_support::StockFonts().advances};
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  VS::Battle::Actor* saved_actor = VS::Battle::actors[0];
  menu_session_tests::SavedMenuControl saved_control;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  decltype(VS::Menu::Framework::SessionState()
               .action_restrictions) saved_restrictions =
      VS::Menu::Framework::SessionState().action_restrictions;
  int category;
  int last_action{};
  decltype(VS::State::unlockedActionIds) saved_action_unlocks =
      VS::State::unlockedActionIds;
  decltype(std::to_array(VS::State::learnedActionFlags)) saved_legacy_unlocks =
      std::to_array(VS::State::learnedActionFlags);
  VS::Menu::Framework::ActionSelection saved_selection =
      VS::Menu::Framework::SessionState().action_selection;
  decltype(VS::Menu::Framework::SessionState().shortcut_invoked)
      saved_shortcut = VS::Menu::Framework::SessionState().shortcut_invoked;
  decltype(VS::Menu::Framework::SessionState()
               .main_menu.display_action_cost) saved_cost =
      VS::Menu::Framework::SessionState().main_menu.display_action_cost;
  std::uint8_t saved_state =
      VS::Menu::Framework::SessionState().submenu_states[kStateIndex];
  std::uint8_t saved_arts;

  explicit BreakArtMenuFixture(int weapon_category)
      : category(weapon_category),
        saved_arts(VS::State::artsStatus.arts_learned[category % 10]) {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) FAIL(opened.error());
    const auto* store = VS::Content::DataStore::Get();
    REQUIRE(store != nullptr);
    REQUIRE(store->Actions() != nullptr);
    VS::State::ClearActionUnlocks();
    VS::Battle::SyncLiveActionUnlockCompatibility();
    const int learning_category = category % 10;
    for (int tier = 1; tier <= 4; ++tier) {
      const auto runtime_index = VS::Battle::LiveActionRuntimeIndex(
          VS::Content::BreakArtActionIdentity(learning_category, tier));
      REQUIRE(runtime_index.has_value());
      VS::Battle::SetLiveActionUnlocked(*runtime_index, true);
      if (tier == 4) last_action = *runtime_index;
    }
    VS::Menu::Framework::DestroyLiveMenuScreens();
    VS::State::artsStatus.arts_learned[category % 10] = 4;
    VS::Battle::characterState = VS::Battle::actors[0] = &actor;
    actor.stats = &stats;
    actor.equipped_weapon_category = static_cast<std::uint8_t>(category);
    actor.weapon_drawn = 1;
    stats.current_hp = 999;
    VS::Menu::Framework::SessionState().action_restrictions = 0;
    VS::Menu::Framework::SessionState().shortcut_invoked = 0;
  }

  ~BreakArtMenuFixture() {
    VS::Menu::Framework::DestroyLiveMenuScreens();
    VS::Menu::Framework::SessionState().action_selection = saved_selection;
    VS::Menu::Framework::SessionState().submenu_states[kStateIndex] =
        saved_state;
    VS::State::unlockedActionIds = std::move(saved_action_unlocks);
    std::copy(saved_legacy_unlocks.begin(), saved_legacy_unlocks.end(),
              VS::State::learnedActionFlags);
    VS::Battle::characterState = saved_character;
    VS::Battle::actors[0] = saved_actor;
    VS::Menu::Framework::SessionState().shortcut_invoked = saved_shortcut;
    VS::Menu::Framework::SessionState().action_restrictions =
        saved_restrictions;
    VS::Menu::Framework::SessionState().main_menu.display_action_cost =
        saved_cost;
    VS::State::artsStatus.arts_learned[category % 10] = saved_arts;
  }

  void FinishRowAnimations() {
    for (auto& row : rows.workspace.rows) {
      row.state = VS::Menu::Framework::RowState::kIdle;
    }
  }

  // One framework frame of the Break Arts screen in submenu state 2.
  static int RunFrame() {
    return VS::Menu::Framework::RunLiveSubmenu(
        static_cast<int>(VS::Menu::Framework::Submenu::kBreakArts),
        kStateIndex);
  }

  static VS::Menu::break_arts::ScreenStep Step() {
    return static_cast<VS::Menu::break_arts::ScreenStep>(
        static_cast<std::uint8_t>(
            VS::Menu::Framework::SessionState().submenu_states[kStateIndex]));
  }

  // Enters the screen: the first frame titles the equipped category's arts,
  // etween runs before the rows are created on the second.
  template <class Between>
  void Open(Between between) {
    VS::Menu::Framework::SessionState().submenu_states[kStateIndex] =
        static_cast<char>(VS::Menu::break_arts::ScreenStep::kInit);
    REQUIRE(RunFrame() == 0);
    REQUIRE(Step() == VS::Menu::break_arts::ScreenStep::kArtsMenu);
    between();
    FinishRowAnimations();
    REQUIRE(RunFrame() == 0);
  }
  void Open() {
    Open([] {});
  }

  // Chooses a row and runs until the screen leaves its art list.
  VS::Menu::break_arts::ScreenStep SelectRow(int row) {
    VS::Menu::Framework::SessionState().main_menu.selected_row = row;
    VS::Menu::Framework::CloseLiveRowsAndRememberCursor();
    REQUIRE(RunFrame() == 0);
    FinishRowAnimations();
    REQUIRE(RunFrame() == 0);
    return Step();
  }
};

struct EquipmentGateFixture {
  CursorFixture rows;
  decltype(VS::State::stateFlags) saved_flags = VS::State::stateFlags;
  VS::test_support::LiveInventoryScope inventory_scope;
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  decltype(VS::Menu::Framework::SessionState()
               .action_restrictions) saved_restrictions =
      VS::Menu::Framework::SessionState().action_restrictions;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};

  EquipmentGateFixture() {
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    actor.stats = &stats;
    VS::Battle::characterState = &actor;
  }

  ~EquipmentGateFixture() {
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    VS::State::stateFlags = saved_flags;
    VS::Battle::characterState = saved_character;
    VS::Menu::Framework::SessionState().action_restrictions =
        saved_restrictions;
  }
};

namespace setup = VS::Menu::Setup;

// Runs a typed workshop call over `session` and the live host.
template <typename Call>
int RunSetup(setup::Session& session, const Call& call) {
  return setup::RunLiveSetup(session, [&call](setup::Context& context) {
    if constexpr (std::is_void_v<
                      std::invoke_result_t<const Call&, setup::Context&>>) {
      call(context);
      return 0;
    } else {
      return static_cast<int>(call(context));
    }
  });
}

struct WorkshopGateFixture {
  CursorFixture rows;
  workshop_tests::LiveInventory inventory;
  VS::Menu::Framework::ShownItems saved_shown =
      VS::Menu::Framework::SessionShownItems();
  std::span<std::int32_t> saved_types =
      VS::Menu::Framework::SessionWorkspace().row_types;
  VS::test_support::ScopedRoomInstance room;
  setup::Session session;
  WorkshopGateFixture(int workshop, int weapon_count, bool cursor_memory) {
    VS::Menu::Framework::SessionWorkspace().row_types = rows.row_types;
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
    VS::Content::RoomEnvironment environment;
    environment.workshop = static_cast<std::uint32_t>(workshop);
    room.Room().gameplay.environment = environment;
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(cursor_memory);
    for (int index = 0; index < weapon_count; ++index) {
      REQUIRE(VS::Items::LiveInventory()
                  .Deliver(VS::Items::WeaponDelivery{
                      .blade = workshop_tests::Blade(),
                      .grip = workshop_tests::Grip()})
                  .has_value());
    }
  }

  ~WorkshopGateFixture() {
    VS::Menu::Framework::SessionShownItems() = saved_shown;
    VS::Menu::Framework::SessionWorkspace().row_types = saved_types;
  }

  const VS::Menu::Framework::ItemText* Open() {
    std::uint8_t state = 2;
    REQUIRE(setup::UpdateLiveSetup(session, state) == 0);
    REQUIRE(state == 3);
    REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
            6);
    const auto* items = VS::Menu::Framework::SessionItemRows().items;
    REQUIRE(items != nullptr);
    return items;
  }
};

struct WorkshopChoicesFixture {
  VS::Content::DataStore::ScopedOverride text_store;
  VS::Render::ScopedLiveVariableFont font{
      VS::test_support::StockFonts().advances};
  WorkshopGateFixture setup{6, 0, false};
  decltype(VS::Battle::stringContext) saved_context = VS::Battle::stringContext;
  VS::Menu::Framework::ShownItems saved_shown =
      VS::Menu::Framework::SessionShownItems();
  std::array<int, 49> types{};

  WorkshopChoicesFixture() {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) FAIL(opened.error());
    ResetItems();
    VS::Menu::Framework::SessionWorkspace().row_types = types;
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
    setup.session.state.combination.workshop = 6;
    FillParts();
    FillProtection();
    for (int category = 1; category <= 5; ++category) {
      VS::Items::Inventory::RebuildLiveDisplayIndices(category);
    }
  }

  ~WorkshopChoicesFixture() {
    VS::Battle::stringContext = saved_context;
    VS::Menu::Framework::SessionShownItems() = saved_shown;
  }

  static void ResetItems() {
    const auto* store = VS::Content::DataStore::Get();
    if (!store || !store->Items()) FAIL("missing workshop catalog");
    auto inventory = VS::Items::InventoryModel::Create(
        store->ItemsShared(), VS::Items::kCarriedPolicy);
    if (!inventory) FAIL(inventory.error());
    VS::Items::ReplaceLiveInventory(std::move(*inventory));
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
  }

  static auto Part(auto item, std::uint32_t number) {
    const auto& items = VS::Items::LiveInventory().Items();
    const auto ref = items.FindLegacy(number);
    const auto* definition = ref ? items.Get(*ref) : nullptr;
    if (!definition || definition->name.empty())
      FAIL("missing workshop part " << number);
    item.definition = definition->id;
    return item;
  }

  void FillParts() {
    for (int index = 0; index < 16; ++index) {
      auto blade = Part(workshop_tests::Blade(), 1);
      blade.damage_type = 1;
      REQUIRE(VS::Items::LiveInventory().Add(blade).has_value());
      auto grip = Part(workshop_tests::Grip(), 97);
      REQUIRE(VS::Items::LiveInventory().Add(grip).has_value());
    }
    for (int index = 0; index < 48; ++index) {
      REQUIRE(VS::Items::LiveInventory()
                  .Add(Part(workshop_tests::Gem(), 261))
                  .has_value());
    }
  }

  void FillProtection() {
    for (int index = 0; index < 16; ++index) {
      auto armor = Part(workshop_tests::Armor(161, 3), 161);
      armor.durability.max_dp = 1000;
      REQUIRE(VS::Items::LiveInventory().Add(armor).has_value());
      if (index < 8) {
        auto base = Part(workshop_tests::Armor(132, 1), 132);
        base.durability.max_dp = 1000;
        REQUIRE(VS::Items::LiveInventory()
                    .Deliver(VS::Items::ShieldDelivery{.base = base})
                    .has_value());
      }
    }
  }

  VS::Items::InventoryState InventoryState() const {
    return VS::Items::LiveInventory().State();
  }

  using Selector = int (*)(setup::Context&, int);

  setup::State& State() { return setup.session.state; }

  template <typename Call>
  int Run(const Call& call) {
    return RunSetup(setup.session, call);
  }

  void Open(Selector select, int initial, int capacity) {
    REQUIRE(Run([&](setup::Context& c) { return select(c, initial); }) == 0);
    for (auto& row : setup.rows.workspace.rows) {
      row.state = VS::Menu::Framework::RowState::kIdle;
    }
    // InitializeHeap excludes the arena's final unit from the usable span.
    const auto slack =
        std::span(setup.rows.arena).last<VS::Core::Memory::kHeapUnitBytes>();
    const std::vector<std::byte> before(slack.begin(), slack.end());
    REQUIRE(Run([&](setup::Context& c) { return select(c, 0); }) == 0);
    CHECK(std::ranges::equal(before, slack));
    const auto& list = List();
    REQUIRE(list.count == capacity + 1);
    REQUIRE(list.open);
  }

  [[nodiscard]] const setup::ItemListState& List() const {
    return setup.session.state.item_list;
  }

  void CheckRows(int capacity, std::string_view expected) const {
    const auto& items = List().items;
    const auto& labels = List().labels;
    REQUIRE(labels.size() == items.size());
    const auto* store = VS::Content::DataStore::Get();
    if (!store || !store->SaveText()) FAIL("missing workshop labels");
    const auto label = store->SaveText()->catalog.Find(expected);
    if (!label || label->empty())
      FAIL("unresolved workshop label " << expected);
    CHECK((items[0].flags & 1) == 1);
    for (int row = 1; row <= capacity; ++row) {
      CAPTURE(row);
      const auto& selected = setup.session.state.available_items[row];
      REQUIRE(selected.has_value());
      if (!selected) return;
      CHECK(selected->slot == row - 1);
      CHECK(VS::Items::LiveInventory().Check(*selected).has_value());
      CHECK((items[row].flags & 1) == 0);
      CHECK(labels[row].name == expected);
      CHECK(labels[row].help.has_value());
    }
  }
};

int SelectWorkshopBlade(setup::Context& context, int initialize) {
  return setup::SelectAssemblyBlade(
      context, initialize != 0 ? std::optional{setup::PartSelectionRequest{}}
                               : std::nullopt);
}

int SelectWorkshopGrip(setup::Context& context, int initialize) {
  return setup::SelectAssemblyGrip(
      context, initialize != 0 ? std::optional{setup::PartSelectionRequest{}}
                               : std::nullopt);
}

int SelectWorkshopGem(setup::Context& context, int initialize) {
  return setup::SelectGem(
      context,
      initialize != 0
          ? std::optional{setup::PartSelectionRequest{.header_row = 13}}
          : std::nullopt);
}

struct WorkshopRepairFixture {
  WorkshopChoicesFixture setup;
  decltype(VS::Input::LiveControllerState().buttons.pressed) saved_pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  std::uint32_t saved_repeat = VS::Input::LiveControllerState().buttons.repeat;
  VS::Menu::TextBoxState saved_box = VS::Menu::textBoxes[7];
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  VS::Battle::Actor* saved_actor = VS::Battle::actors[0];
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  std::array<std::uint32_t, 0x180> sfx_offsets{};
  std::array<std::uint16_t, 0x180> sfx_selectors{};
  VS::Audio::Playback::ScopedLiveEffectTables sfx_tables{
      {.program_offsets = sfx_offsets,
       .bank_selectors = sfx_selectors,
       .program_data = {}}};

  WorkshopRepairFixture(int missing_dp, int pp) {
    sfx_offsets.fill(UINT32_MAX);
    setup.ResetItems();
    auto& inventory = VS::Items::LiveInventory();
    auto initialize = [missing_dp, pp](auto item) {
      item.durability = {.dp = static_cast<std::uint16_t>(10000 - missing_dp),
                         .max_dp = 10000,
                         .pp = static_cast<std::uint16_t>(pp),
                         .max_pp = 200};
      return item;
    };
    REQUIRE(
        inventory.Add(initialize(setup.Part(workshop_tests::Blade(14, 2), 14)))
            .has_value());
    REQUIRE(inventory
                .Deliver(VS::Items::ShieldDelivery{
                    .base = initialize(
                        setup.Part(workshop_tests::Armor(132, 1), 132))})
                .has_value());
    REQUIRE(inventory
                .Add(initialize(setup.Part(workshop_tests::Armor(161, 3), 161)))
                .has_value());
    REQUIRE(inventory
                .Add(initialize(setup.Part(workshop_tests::Armor(223, 7), 223)))
                .has_value());
    for (int category : {1, 3, 4}) {
      VS::Items::Inventory::RebuildLiveDisplayIndices(category);
    }
    VS::Input::LiveControllerState().buttons.repeat = 0;
  }

  ~WorkshopRepairFixture() {
    VS::Menu::ClearLiveInformationItem();
    VS::Input::LiveControllerState().buttons.pressed = saved_pressed;
    VS::Input::LiveControllerState().buttons.repeat = saved_repeat;
    VS::Menu::textBoxes[7] = saved_box;
    VS::Battle::characterState = saved_character;
    VS::Battle::actors[0] = saved_actor;
  }

  int Tick() {
    for (auto& row : setup.setup.rows.workspace.rows) {
      row.state = VS::Menu::Framework::RowState::kIdle;
    }
    return setup.Run(
        [](setup::Context& c) { return setup::UpdateRepair(c, false); });
  }

  void Equip() {
    auto& inventory = VS::Items::LiveInventory();
    VS::Battle::characterState = VS::Battle::actors[0] = &actor;
    actor.stats = &stats;
    const auto blade =
        workshop_tests::At(inventory, VS::Items::InventoryTable::kBlade, 0);
    const auto grip = inventory.Add(setup.Part(workshop_tests::Grip(), 96));
    REQUIRE(grip.has_value());
    const auto weapon = inventory.Assemble({.blade = blade, .grip = *grip});
    REQUIRE(weapon.has_value());
    VS::Items::Inventory::RebuildLiveDisplayIndices(0);
    VS::Items::EquipLiveAshleyWeapon(*weapon);
    VS::Items::EquipLiveAshleyShield(
        workshop_tests::At(inventory, VS::Items::InventoryTable::kShield, 0));
    VS::Items::EquipLiveAshleyArmor(
        0, workshop_tests::At(inventory, VS::Items::InventoryTable::kArmor, 0));
  }

  void Prompt(int button) {
    REQUIRE(setup.Run([](setup::Context& c) {
      return setup::UpdateRepair(c, true);
    }) == 0);
    VS::Input::LiveControllerState().buttons.pressed =
        static_cast<std::uint16_t>(button);
    for (int step = 0; step < 5; ++step) {
      CAPTURE(step);
      REQUIRE(Tick() == 0);
    }
  }
};

// Workshop recipe books from tables holding every record of the kind's SYD
// file, with the pairs and material rules each test adds.
struct WorkshopRecipeFixture {
  setup::MaterialBonuses bonuses{};

  WorkshopRecipeFixture() {
    for (const auto id : VS::Content::kMaterialIds) {
      bonuses.emplace(id, setup::MaterialBonus{});
    }
    bonuses["material.hagane"] = {
        .strength = 3, .intelligence = -2, .agility = -4};
  }

  template <typename Record>
  [[nodiscard]] static Record Combined(
      setup::CombinationResult<Record> result) {
    if (!result) FAIL(result.error());
    if (!*result) FAIL("expected an available directed recipe");
    return std::move(**result);
  }

  [[nodiscard]] static setup::RecipeBook Build(
      const VS::Content::WorkshopRecipeTable& table) {
    auto book = setup::BuildRecipeBook(table);
    INFO(book.error_or(""));
    REQUIRE(book.has_value());
    return *std::move(book);
  }

  // Shields 6 and 7 make record 12; armor 65 and 66 make record 60.
  // Material 3 (category
  // 5) with `second_material` (category 4) gives material 5.
  [[nodiscard]] static setup::RecipeBook ArmorBook(bool shield,
                                                   int second_material) {
    const WorkshopKind kind =
        shield ? WorkshopKind::kShield : WorkshopKind::kArmor;
    auto table = workshop_tests::RecipeTable(kind);
    table.pairs.push_back(
        {.first = workshop_tests::Definition(shield ? 132 : 191),
         .second = workshop_tests::Definition(shield ? 133 : 192),
         .result = workshop_tests::Definition(shield ? 138 : 186)});
    table.materials.push_back(
        {.first_material = "material.bronze",
         .first_category = static_cast<std::uint8_t>(shield ? 0 : 5),
         .second_material = std::string(VS::Content::kMaterialIds.at(
             static_cast<std::size_t>(second_material))),
         .second_category = static_cast<std::uint8_t>(shield ? 0 : 4),
         .material = "material.hagane"});
    VS::Content::PieceResult& record = table.pieces.at(shield ? 12 : 60);
    record.category = 4;
    if (shield) record.gem_slots = 3;
    record.stats = {.strength = 10, .intelligence = -5, .agility = 2};
    return Build(table);
  }

  // Blades 14 and 26 make record 31; material 3 (category 3) with
  // `second_material` (category 4) gives material 5.
  [[nodiscard]] static setup::RecipeBook BladeBook(int second_material) {
    constexpr WorkshopKind kBlade = WorkshopKind::kBlade;
    auto table = workshop_tests::RecipeTable(kBlade);
    table.pairs.push_back({.first = workshop_tests::Definition(14),
                           .second = workshop_tests::Definition(26),
                           .result = workshop_tests::Definition(31)});
    table.materials.push_back(
        {.first_material = "material.bronze",
         .first_category = 3,
         .second_material = std::string(VS::Content::kMaterialIds.at(
             static_cast<std::size_t>(second_material))),
         .second_category = 4,
         .material = "material.hagane"});
    VS::Content::BladeResult& record = table.blades.at(31);
    record.category = 4;
    record.damage_type = 2;
    record.cost_type = 2;
    record.cost = 7;
    record.recovery_delay = 9;
    record.stats = {.strength = 10, .intelligence = 6, .agility = 2};
    record.range = 1;
    record.range_y = 2;
    record.range_z = 3;
    record.attack_shape = 4;
    return Build(table);
  }

  void CheckArmor(const VS::Items::ArmorItem& result, bool shield) const {
    CHECK(result.definition == workshop_tests::Definition(shield ? 138 : 186));
    CHECK(result.material == VS::Content::kMaterialIds[5]);
    const std::array<int, 12> actual{result.category,
                                     result.attributes.strength,
                                     result.attributes.intelligence,
                                     result.attributes.agility,
                                     result.durability.max_dp,
                                     result.durability.dp,
                                     result.durability.max_pp,
                                     result.durability.pp,
                                     result.gem_capacity,
                                     result.model,
                                     result.worn_limb,
                                     result.types[0]};
    const std::array<int, 12> expected{4,
                                       13,
                                       -7,
                                       -2,
                                       1501,
                                       1501,
                                       shield ? 151 : 101,
                                       shield ? 61 : 41,
                                       shield ? 3 : 0,
                                       shield ? 9 : 0,
                                       2,
                                       7};
    for (std::size_t index = 0; index < actual.size(); ++index) {
      CAPTURE(index);
      CHECK(actual[index] == expected[index]);
    }
  }

  void CheckBlade(const VS::Items::BladeItem& result) const {
    CHECK(result.definition == workshop_tests::Definition(31));
    CHECK(result.material == VS::Content::kMaterialIds[5]);
    const std::array<int, 14> actual{result.model,
                                     result.category,
                                     result.attributes.strength,
                                     result.attributes.intelligence,
                                     result.attributes.agility,
                                     result.damage_type,
                                     result.cost_type,
                                     result.cost,
                                     result.recovery_delay,
                                     result.durability.max_dp,
                                     result.durability.dp,
                                     result.durability.max_pp,
                                     result.durability.pp,
                                     result.source_flags};
    const std::array<int, 14> expected{35, 4, 13,   4,    -2,  2,  2,
                                       7,  9, 1501, 1501, 151, 61, 1};
    for (std::size_t index = 0; index < actual.size(); ++index) {
      CAPTURE(index);
      CHECK(actual[index] == expected[index]);
    }
    const VS::Items::WeaponRange range{
        .range = 1, .range_y = 2, .range_z = 3, .shape_bits = 4};
    CHECK(result.range == range);
  }
};

struct WorkshopCorpus {
  VS::Content::WorkshopRecipeCatalog recipes;
  std::shared_ptr<const VS::Content::ItemCatalog> items;
};

// The converted recipes and their actual native item identities.
WorkshopCorpus ConvertedWorkshopRecipes() {
  for (auto directory = std::filesystem::current_path();
       directory != directory.parent_path();
       directory = directory.parent_path()) {
    const auto root = directory / "Native" / "data";
    if (!std::filesystem::exists(root / "catalogs" / "menu")) continue;
    VS::Content::DataStore::ScopedOverride restore;
    const auto opened = VS::Content::DataStore::OpenShared(root);
    if (!opened) FAIL(opened.error());
    const auto* store = VS::Content::DataStore::Get();
    if (store == nullptr || store->WorkshopRecipes() == nullptr ||
        store->Items() == nullptr) {
      FAIL("missing converted workshop catalogs");
    }
    return {.recipes = *store->WorkshopRecipes(),
            .items = store->ItemsShared()};
  }
  SKIP("Converted workshop recipe tables are unavailable");
  return {};
}

std::string CorpusDefinition(const WorkshopCorpus& corpus,
                             std::uint32_t legacy) {
  const auto ref = corpus.items->FindLegacy(legacy);
  const auto* item = ref ? corpus.items->Get(*ref) : nullptr;
  if (item == nullptr) FAIL("missing corpus item definition");
  return item->id;
}

// The menu framework's own workshop session, driven as UpdateMainMenu
// dispatches menu 13 through submenu state 13.
struct SetupOwnerFixture {
  static constexpr int kStateIndex = 13;
  static constexpr std::uint8_t kTitle = 1;
  static constexpr std::uint8_t kRowsStep = 2;
  static constexpr std::uint8_t kChoose = 3;
  static constexpr std::uint8_t kReturn = 10;

  WorkshopGateFixture gate{6, 1, false};
  equipment_detail_tests::ValueRestore<std::uint8_t> saved_state{
      VS::Menu::Framework::SessionState().submenu_states[kStateIndex]};
  equipment_detail_tests::ValueRestore<VS::Menu::TextBoxState> saved_box{
      VS::Menu::textBoxes[7]};

  SetupOwnerFixture() { VS::Menu::Framework::DestroyLiveMenuScreens(); }
  ~SetupOwnerFixture() { VS::Menu::Framework::DestroyLiveMenuScreens(); }
  SetupOwnerFixture(const SetupOwnerFixture&) = delete;
  SetupOwnerFixture& operator=(const SetupOwnerFixture&) = delete;
  SetupOwnerFixture(SetupOwnerFixture&&) = delete;
  SetupOwnerFixture& operator=(SetupOwnerFixture&&) = delete;

  // One framework frame from `step` with every row animation finished.
  std::uint8_t Frame(std::uint8_t step) {
    VS::Menu::Framework::SessionState().submenu_states[kStateIndex] =
        static_cast<char>(step);
    for (auto& row : gate.rows.workspace.rows) {
      row.state = VS::Menu::Framework::RowState::kIdle;
    }
    REQUIRE(VS::Menu::Framework::RunLiveSubmenu(
                static_cast<int>(VS::Menu::Framework::Submenu::kSetup),
                kStateIndex) == 0);
    return static_cast<std::uint8_t>(
        VS::Menu::Framework::SessionState().submenu_states[kStateIndex]);
  }

  // Opens the workshop's top rows through the framework and stages gems and
  // a list cursor in the session it creates.
  setup::Session& EnterStaged() {
    REQUIRE(VS::Menu::Framework::LiveSetupSession() == nullptr);
    REQUIRE(Frame(kRowsStep) == kChoose);
    setup::Session* const session = VS::Menu::Framework::LiveSetupSession();
    REQUIRE(session != nullptr);
    CHECK(session->state.combination.workshop == 6);
    CHECK(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          6);
    for (auto& gem : staged) {
      const auto added = VS::Items::LiveInventory().Add(workshop_tests::Gem());
      REQUIRE(added.has_value());
      gem = *added;
    }
    session->state.assembly.gems = staged;
    session->state.item_list.cursor = kStagedCursor;
    return *session;
  }

  // The session still exists and keeps what EnterStaged put in it.
  void CheckStaged(const setup::Session& session) const {
    REQUIRE(VS::Menu::Framework::LiveSetupSession() == &session);
    CHECK(session.state.assembly.gems == staged);
    for (const auto& gem : staged) {
      REQUIRE(gem.has_value());
      CHECK(VS::Items::LiveInventory().Check(*gem).has_value());
    }
    CHECK(session.state.item_list.cursor == kStagedCursor);
  }

  setup::GemSelection staged{};
  static constexpr std::uint8_t kStagedCursor = 5;
};

using VS::Content::DiscFile;
using VS::Content::disc::LocateAs;
constexpr auto kMenu2Program = LocateAs<DiscFile>("MENU/MENU2.PRG");
constexpr auto kMenucProgram = LocateAs<DiscFile>("MENU/MENUC.PRG");
}  // namespace

TEST_CASE("Workshop repair restores DP with original rounded PP cost",
          "[menu][equipment][workshop][repair][menu-setup]") {
  const int missing = GENERATE(0, 1, 99, 100, 101, 9999, 10000);
  const int pp = GENERATE(0, 1, 50, 200);
  CAPTURE(missing, pp);
  WorkshopRepairFixture fixture(missing, pp);
  const auto original = VS::Items::LiveInventory().State();
  fixture.Prompt(VS::Input::Cross);
  CHECK(VS::Items::LiveInventory().State() == original);
  REQUIRE(fixture.Tick() == -1);
  auto expected = original;
  auto repaired = [missing, pp](auto& item) {
    item.durability.dp = item.durability.max_dp;
    item.durability.pp =
        static_cast<std::uint16_t>(std::max(0, pp - missing / 100));
  };
  repaired(expected.blades[0].item);
  repaired(expected.shields[0].item.base);
  repaired(expected.armor[0].item);
  for (int repeat = 0; repeat < 2; ++repeat) {
    fixture.Prompt(VS::Input::Circle);
    REQUIRE(fixture.Tick() == 0);
    CHECK(VS::Items::LiveInventory().State() == expected);
    REQUIRE(fixture.Tick() == 0);
    REQUIRE(fixture.Tick() == -1);
  }
}

TEST_CASE("Workshop armor recipes retain original ownership and result rules",
          "[menu][equipment][workshop][recipes][menu-setup]") {
  const bool shield = GENERATE(false, true);
  const int second_material = GENERATE(3, 4);
  CAPTURE(shield, second_material);
  WorkshopRecipeFixture fixture;
  auto first = workshop_tests::Armor(shield ? 132 : 191, 5, 3);
  auto second = workshop_tests::Armor(
      shield ? 133 : 192, 4, static_cast<std::size_t>(second_material));
  first.worn_limb = 2;
  first.durability = {.dp = 123, .max_dp = 1001, .pp = 41, .max_pp = 101};
  first.types[0] = 7;
  second.durability = {.max_dp = 2002, .pp = 82, .max_pp = 202};
  const auto original = first;
  const auto build =
      shield ? setup::BuildCombinedShield : setup::BuildCombinedArmor;
  const auto book = WorkshopRecipeFixture::ArmorBook(shield, second_material);
  const auto result = WorkshopRecipeFixture::Combined(build(
      first, second, book, fixture.bonuses, workshop_tests::RecipeCatalog()));
  fixture.CheckArmor(result, shield);
  CHECK(first == original);
}

TEST_CASE("Workshop repair refreshes equipped runtime DP and PP",
          "[menu][equipment][workshop][repair][menu-setup]") {
  const int missing = GENERATE(101, 9999);
  const int pp = GENERATE(0, 50, 200);
  WorkshopRepairFixture fixture(missing, pp);
  fixture.Equip();
  REQUIRE(fixture.stats.weapon.current_dp == 10000 - missing);
  REQUIRE(fixture.stats.shield.current_dp == 10000 - missing);
  REQUIRE(fixture.stats.limbs[0].armor.current_dp == 10000 - missing);
  fixture.Prompt(VS::Input::Circle);
  REQUIRE(fixture.Tick() == 0);
  const std::array<int, 5> actual{
      fixture.stats.weapon.current_dp, fixture.stats.shield.current_dp,
      fixture.stats.limbs[0].armor.current_dp, fixture.stats.weapon.current_pp,
      fixture.stats.shield.current_pp};
  const int remaining_pp = std::max(0, pp - missing / 100);
  const std::array<int, 5> expected{10000, 10000, 10000, remaining_pp,
                                    remaining_pp};
  CHECK(actual == expected);
  CHECK(VS::Items::LiveInventory().State().weapons[0].item.equipped);
  CHECK(VS::Items::LiveInventory().State().shields[0].item.equipped);
  CHECK(VS::Items::LiveInventory().State().armor[0].item.worn_limb == 1);
}

TEST_CASE("Workshop blade recipes use ordered IDs materials and native stats",
          "[menu][equipment][workshop][recipes][menu-setup]") {
  const int second_material = GENERATE(3, 4);
  WorkshopRecipeFixture fixture;
  auto first = workshop_tests::Blade(14, 3, 3);
  auto second =
      workshop_tests::Blade(26, 4, static_cast<std::size_t>(second_material));
  first.source_flags = 1;
  first.durability = {.dp = 123, .max_dp = 1001, .pp = 41, .max_pp = 101};
  second.durability = {.max_dp = 2002, .pp = 82, .max_pp = 202};
  const auto original = first;
  const auto result = WorkshopRecipeFixture::Combined(setup::BuildCombinedBlade(
      first, second, WorkshopRecipeFixture::BladeBook(second_material),
      fixture.bonuses, workshop_tests::RecipeCatalog()));
  fixture.CheckBlade(result);
  CHECK(first == original);
}

TEST_CASE("Workshop stat fusion preserves extrema truncation and bounds",
          "[menu][equipment][workshop][recipes][menu-setup]") {
  const int different = GENERATE(0, 1);
  const int affinities = GENERATE(0, 1);
  const VS::Items::PartClasses values{100, 99, -99, -100, 4, -4, 3, 0};
  VS::Items::PartClasses result{};
  result.fill(77);
  setup::CombineClassOrAffinityValues(values, values, result, different != 0,
                                      affinities != 0);
  const int scaled = different ? 5 : 6;
  const std::array<int, 8> expected{
      100, 100, -100, -100, scaled, -scaled, affinities ? 4 : 77, 77};
  for (std::size_t index = 0; index < result.size(); ++index) {
    CAPTURE(index);
    CHECK(result[index] == expected[index]);
  }
}

TEST_CASE("Original blade recipe produces the inspected ordered result",
          "[menu][equipment][workshop][recipes][disc][menu-setup]") {
  WorkshopRecipeFixture fixture;
  const auto recipes = ConvertedWorkshopRecipes();
  auto first = workshop_tests::Blade(14, 2, 3);
  auto second = workshop_tests::Blade(25, 3, 4);
  first.definition = CorpusDefinition(recipes, 14);
  second.definition = CorpusDefinition(recipes, 25);
  first.durability.max_dp = 1001;
  second.durability.max_dp = 2002;
  const auto book =
      WorkshopRecipeFixture::Build(recipes.recipes.Of(WorkshopKind::kBlade));
  const auto result = WorkshopRecipeFixture::Combined(setup::BuildCombinedBlade(
      first, second, book, fixture.bonuses, *recipes.items));
  CHECK(result.definition == CorpusDefinition(recipes, 13));
  CHECK(result.material == VS::Content::kMaterialIds[4]);
  const std::array<int, 7> actual{result.model,
                                  result.category,
                                  result.attributes.strength,
                                  result.attributes.intelligence,
                                  result.attributes.agility,
                                  result.durability.max_dp,
                                  result.durability.dp};
  const std::array<int, 7> expected{14, 2, 5, 0, -1, 1501, 1501};
  CHECK(actual == expected);
}

TEST_CASE("Every workshop result kind accepts widened material modifiers",
          "[material-catalog][workshop][menu-setup]") {
  const int kind = GENERATE(0, 1, 2);
  WorkshopRecipeFixture fixture;
  fixture.bonuses["material.hagane"].strength = 40000;
  if (kind == 0) {
    auto book = WorkshopRecipeFixture::BladeBook(4);
    book.blades.at(workshop_tests::Definition(31)).strength = -40;
    const auto first = workshop_tests::Blade(14, 3, 3);
    const auto second = workshop_tests::Blade(26, 4, 4);
    const auto result =
        WorkshopRecipeFixture::Combined(setup::BuildCombinedBlade(
            first, second, book, fixture.bonuses, *workshop_tests::Catalog()));
    CHECK(result.attributes.strength == 39960);
  } else {
    const bool shield = kind == 1;
    auto book = WorkshopRecipeFixture::ArmorBook(shield, 4);
    book.armor.at(workshop_tests::Definition(shield ? 138 : 186)).strength =
        -40;
    const auto first = workshop_tests::Armor(shield ? 132 : 191, 5, 3);
    const auto second = workshop_tests::Armor(shield ? 133 : 192, 4, 4);
    const auto build =
        shield ? setup::BuildCombinedShield : setup::BuildCombinedArmor;
    const auto result = WorkshopRecipeFixture::Combined(build(
        first, second, book, fixture.bonuses, *workshop_tests::Catalog()));
    CHECK(result.attributes.strength == 39960);
  }
}

TEST_CASE(
    "Original shield and armor recipes use their distinct material tables",
    "[menu][equipment][workshop][recipes][disc][menu-setup]") {
  const bool shield = GENERATE(false, true);
  WorkshopRecipeFixture fixture;
  const auto recipes = ConvertedWorkshopRecipes();
  auto first = workshop_tests::Armor(shield ? 132 : 191, 5, shield ? 3 : 2);
  auto second = workshop_tests::Armor(shield ? 133 : 192, 5, shield ? 4 : 3);
  first.definition = CorpusDefinition(recipes, shield ? 132 : 191);
  second.definition = CorpusDefinition(recipes, shield ? 133 : 192);
  first.durability.max_dp = 1001;
  second.durability.max_dp = 2002;
  const auto build =
      shield ? setup::BuildCombinedShield : setup::BuildCombinedArmor;
  const auto book = WorkshopRecipeFixture::Build(recipes.recipes.Of(
      shield ? WorkshopKind::kShield : WorkshopKind::kArmor));
  const auto result = WorkshopRecipeFixture::Combined(
      build(first, second, book, fixture.bonuses, *recipes.items));
  CHECK(result.definition == CorpusDefinition(recipes, shield ? 134 : 192));
  CHECK(result.material == VS::Content::kMaterialIds[shield ? 5 : 3]);
  const std::array<int, 6> actual{result.category,
                                  result.attributes.strength,
                                  result.attributes.intelligence,
                                  result.attributes.agility,
                                  result.durability.max_dp,
                                  result.durability.dp};
  const std::array<int, 6> expected{shield ? 1 : 5,
                                    shield ? 17 : 2,
                                    shield ? 11 : 4,
                                    shield ? -6 : 0,
                                    1501,
                                    1501};
  CHECK(actual == expected);
}

TEST_CASE("Workshop physical fusion preserves sentinel type and signed bounds",
          "[menu][equipment][workshop][recipes][menu-setup]") {
  const int different = GENERATE(0, 1);
  const int same_type = GENERATE(0, 1);
  VS::Items::PartTypes types1{7, 100, -90, 9};
  VS::Items::PartTypes types2{8, -90, 100, -4};
  if (same_type) types2 = types1;
  VS::Items::PartTypes types_result{77, 77, 77, 77};
  setup::CombinePhysicalTypeValues(types1, types2, types_result,
                                   different != 0);
  CHECK(types_result[0] == 77);
  const int factor = different ? (same_type ? 6 : 4) : (same_type ? 8 : 6);
  for (int index = 1; index < 4; ++index) {
    const int expected =
        std::clamp((types1[index] + types2[index]) * factor / 10, -100, 100);
    CHECK(types_result[index] == expected);
  }
}

namespace {
void ReserveAssemblySlots(VS::Items::InventoryModel& inventory) {
  for (std::size_t part = 1; part < 3; ++part) {
    REQUIRE(
        inventory
            .Assemble({.blade = workshop_tests::At(
                           inventory, VS::Items::InventoryTable::kBlade, part),
                       .grip = workshop_tests::At(
                           inventory, VS::Items::InventoryTable::kGrip, part)})
            .has_value());
  }
  REQUIRE(
      inventory.RebuildOrder(VS::Items::InventoryTable::kWeapon).has_value());
}

void CheckAssemblyOwners(const VS::Items::InventoryModel& inventory,
                         VS::Items::ItemHandle blade,
                         VS::Items::ItemHandle grip,
                         VS::Items::ItemHandle assembled) {
  CHECK(inventory.Parent(blade).value() == assembled);
  CHECK(inventory.Parent(grip).value() == assembled);
}

std::optional<VS::Items::ItemHandle> CheckRepeatedAssembly(
    WorkshopChoicesFixture& fixture, const setup::GemSelection& gems,
    const VS::Items::InventoryState& expected) {
  auto& inventory = VS::Items::LiveInventory();
  const auto blade =
      workshop_tests::At(inventory, VS::Items::InventoryTable::kBlade, 0);
  const auto grip =
      workshop_tests::At(inventory, VS::Items::InventoryTable::kGrip, 0);
  REQUIRE(fixture.Run([&](setup::Context& c) {
    return setup::AssembleWeapon(c, blade, grip, gems);
  }) == 1);
  const auto assembled = fixture.State().assembly.weapon;
  REQUIRE(assembled.has_value());
  if (!assembled) return std::nullopt;
  CHECK(assembled->slot == 2);
  CHECK(inventory.State() == expected);
  CheckAssemblyOwners(inventory, blade, grip, *assembled);
  REQUIRE(fixture.Run([&](setup::Context& c) {
    return setup::AssembleWeapon(c, blade, grip, gems);
  }) == 1);
  CHECK(fixture.State().assembly.weapon == assembled);
  return assembled;
}
}  // namespace

TEST_CASE("Assembly and disassembly preserve parts and release gem ownership",
          "[menu][equipment][workshop][ownership][menu-setup]") {
  const int slots = GENERATE(0, 1, 2, 3);
  WorkshopChoicesFixture fixture;
  auto& inventory = VS::Items::LiveInventory();
  using Table = VS::Items::InventoryTable;
  const auto blade = workshop_tests::At(inventory, Table::kBlade, 0);
  const auto grip = workshop_tests::At(inventory, Table::kGrip, 0);
  auto grip_value = *inventory.Grip(grip);
  grip_value.gem_capacity = static_cast<std::uint8_t>(slots);
  REQUIRE(inventory.Update(grip, grip_value).has_value());
  ReserveAssemblySlots(inventory);
  const auto before = inventory.State();
  auto expected = before;
  VS::Items::WeaponItem weapon{.blade = blade.slot, .grip = grip.slot};
  weapon.name.fill(static_cast<char>(0xE7));
  setup::GemSelection gems{};
  for (int index = 0; index < slots; ++index) {
    const auto gem = workshop_tests::At(inventory, Table::kGem,
                                        static_cast<std::size_t>(index));
    gems[index] = gem;
    weapon.gems[index] = gem.slot;
  }
  expected.weapons.push_back({.slot = 2, .item = weapon});
  expected.order.weapons.push_back(2);
  for (int repeat = 0; repeat < 2; ++repeat) {
    const auto assembled = CheckRepeatedAssembly(fixture, gems, expected);
    if (!assembled) return;
    REQUIRE(fixture.Run([&](setup::Context& c) {
      return setup::DisassembleWeapon(c, *assembled);
    }) == 1);
    CHECK(inventory.State() == before);
    CHECK_FALSE(inventory.Check(*assembled).has_value());
    CHECK(inventory.Parent(blade).value() == std::nullopt);
  }
}

TEST_CASE("Shield disassembly releases only its attached gem ownership",
          "[menu][equipment][workshop][ownership][menu-setup]") {
  const int slots = GENERATE(0, 1, 2, 3);
  WorkshopChoicesFixture fixture;
  auto& inventory = VS::Items::LiveInventory();
  const auto shield =
      workshop_tests::At(inventory, VS::Items::InventoryTable::kShield, 4);
  auto base = inventory.Shield(shield)->base;
  base.gem_capacity = static_cast<std::uint8_t>(slots);
  REQUIRE(inventory.Update(shield, base).has_value());
  VS::Items::GemHandles gems;
  for (int index = 0; index < slots; ++index) {
    gems.push_back(workshop_tests::At(inventory,
                                      VS::Items::InventoryTable::kGem,
                                      static_cast<std::size_t>(index)));
  }
  REQUIRE(inventory.SetGems(shield, gems).has_value());
  auto expected = inventory.State();
  expected.shields[4].item.gems = {};
  REQUIRE(fixture.Run([&](setup::Context& c) {
    return setup::DetachShieldGems(c, shield);
  }) == 1);
  CHECK(inventory.State() == expected);
  for (const auto& gem : gems) {
    CHECK(inventory.Parent(*gem).value() == std::nullopt);
  }
}

TEST_CASE("Workshop combination choices enforce original material masks",
          "[menu][equipment][workshop][choices][menu-setup]") {
  const int workshop = GENERATE(0, 1, 2, 3, 4, 5, 6);
  const int material = GENERATE(1, 2, 3, 4, 5, 6, 7);
  const int category = GENERATE(0, 1, 2);
  CAPTURE(workshop, material, category);
  WorkshopChoicesFixture fixture;
  fixture.State().combination.workshop = static_cast<std::uint8_t>(workshop);
  auto& inventory = VS::Items::LiveInventory();
  std::vector<VS::Items::ItemUpdate> updates;
  for (const auto& entry : inventory.State().blades) {
    auto blade = entry.item;
    blade.material = VS::Content::kMaterialIds[material];
    updates.push_back(
        {workshop_tests::At(inventory, VS::Items::InventoryTable::kBlade,
                            entry.slot),
         blade});
  }
  for (const auto& entry : inventory.State().shields) {
    auto base = entry.item.base;
    base.material = VS::Content::kMaterialIds[material];
    updates.push_back(
        {workshop_tests::At(inventory, VS::Items::InventoryTable::kShield,
                            entry.slot),
         base});
  }
  for (const auto& entry : inventory.State().armor) {
    auto armor = entry.item;
    armor.material = VS::Content::kMaterialIds[material];
    updates.push_back(
        {workshop_tests::At(inventory, VS::Items::InventoryTable::kArmor,
                            entry.slot),
         armor});
  }
  REQUIRE(inventory.Update(updates).has_value());
  constexpr std::array<WorkshopChoicesFixture::Selector, 3> kSelectors{
      setup::SelectCombinationBlade, setup::SelectCombinationShield,
      setup::SelectCombinationArmor};
  const int capacity = category == 1 ? 8 : 16;
  const auto original = fixture.InventoryState();
  fixture.Open(kSelectors[category], 1, capacity);
  constexpr std::array kMasks{0, 0x0E, 0x18, 0x38, 0xC0, 0x3E, 0xFE};
  const bool disabled = (kMasks[workshop] & (1 << material)) == 0;
  const auto& rows = fixture.List().items;
  for (int row = 1; row <= capacity; ++row) {
    CHECK((rows[row].flags & 1) == disabled);
  }
  CHECK(original == fixture.InventoryState());
}

namespace {
void PrepareCombinationIngredients(WorkshopChoicesFixture& fixture) {
  auto& combination = fixture.State().combination;
  auto& inventory = VS::Items::LiveInventory();
  using Table = VS::Items::InventoryTable;
  for (std::size_t slot = 0; slot < 2; ++slot) {
    combination.blade_ids[slot] =
        workshop_tests::At(inventory, Table::kBlade, slot);
    combination.shield_ids[slot] =
        workshop_tests::At(inventory, Table::kShield, slot);
    combination.armor_ids[slot] =
        workshop_tests::At(inventory, Table::kArmor, slot);
  }
  REQUIRE(inventory.Remove(workshop_tests::At(inventory, Table::kArmor, 15))
              .has_value());
  REQUIRE(inventory.Add(fixture.Part(workshop_tests::Armor(223, 7), 223))
              .has_value());
  REQUIRE(inventory.RebuildOrder(Table::kArmor).has_value());
}

void CheckCombinationIngredients(WorkshopChoicesFixture& fixture,
                                 int capacity) {
  const auto& available = fixture.State().available_items;
  const auto& first = available[0];
  REQUIRE(first.has_value());
  if (!first) return;
  CHECK(first->slot == 0);
  CHECK((fixture.List().items[0].flags & 1) == 0);
  for (int row = 1; row <= capacity; ++row) {
    const auto& selected = available[row];
    REQUIRE(selected.has_value());
    if (!selected) return;
    CHECK(selected->slot == row + 1);
  }
}
}  // namespace

TEST_CASE("Combination choices exclude the other ingredient and accessories",
          "[menu][equipment][workshop][choices][menu-setup]") {
  const int category = GENERATE(0, 1, 2);
  WorkshopChoicesFixture fixture;
  PrepareCombinationIngredients(fixture);
  const int capacity = category == 1 ? 6 : (category == 2 ? 13 : 14);
  constexpr std::array<WorkshopChoicesFixture::Selector, 3> kSelectors{
      setup::SelectCombinationBlade, setup::SelectCombinationShield,
      setup::SelectCombinationArmor};
  const auto original = fixture.InventoryState();
  fixture.Open(kSelectors[category], 1, capacity);
  CheckCombinationIngredients(fixture, capacity);
  CHECK(original == fixture.InventoryState());
}

TEST_CASE("Workshop selectors copy full stock-capacity component lists",
          "[menu][equipment][workshop][choices][menu-setup]") {
  struct Selector {
    WorkshopChoicesFixture::Selector select;
    int initial;
    int capacity;
    std::string_view name;
  };
  constexpr std::array kSelectors{
      Selector{SelectWorkshopBlade, 1, 16, "text.item.blade.battle-knife.name"},
      Selector{SelectWorkshopGrip, 1, 16, "text.item.grip.swept-hilt.name"},
      Selector{SelectWorkshopGem, 1, 48, "text.item.gem.talos-feldspar.name"},
      Selector{setup::SelectCombinationBlade, 1, 16,
               "text.item.blade.battle-knife.name"},
      Selector{setup::SelectCombinationShield, 1, 8,
               "text.item.shield.tower-shield.name"},
      Selector{setup::SelectCombinationArmor, 1, 16,
               "text.item.armor.wizard-robe.name"}};
  const auto index = GENERATE(0, 1, 2, 3, 4, 5);
  CAPTURE(index);
  const auto& selector = kSelectors[index];
  WorkshopChoicesFixture fixture;
  const auto inventory = fixture.InventoryState();
  fixture.Open(selector.select, selector.initial, selector.capacity);
  fixture.CheckRows(selector.capacity, selector.name);
  CHECK(inventory == fixture.InventoryState());
}

TEST_CASE("Setup actions obey original workshop and weapon-capacity gates",
          "[menu][equipment][workshop][menu-setup]") {
  const int workshop = GENERATE(0, 1, 2, 3, 4, 5, 6);
  const int weapon_count = GENERATE(0, 1, 7, 8);
  const bool cursor_memory = GENERATE(false, true);
  CAPTURE(workshop, weapon_count, cursor_memory);
  WorkshopGateFixture fixture(workshop, weapon_count, cursor_memory);
  REQUIRE(VS::Items::Inventory::CountLiveItems(0, nullptr) == weapon_count);
  const auto* rows = fixture.Open();
  const auto& labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 6);
  CHECK(labels.front().name == "text.setup.command.assemble");
  CHECK(labels.at(3).help == (weapon_count == 0
                                  ? "text.setup.restriction.no-weapons"
                                  : "text.setup.command.rename.help"));
  CHECK(labels.at(4).help == (workshop == 0
                                  ? "text.setup.restriction.workshop-required"
                                  : "text.setup.command.repair.help"));
  REQUIRE(fixture.session.state.combination.workshop == workshop);
  CHECK(VS::Input::LiveSettings().cursor_memory == cursor_memory);
  for (int row = 0; row < 6; ++row) {
    CAPTURE(row);
    const bool disabled = (row == 0 && (workshop == 0 || weapon_count == 8)) ||
                          (row == 3 && weapon_count == 0) ||
                          ((row == 4 || row == 5) && workshop == 0);
    CHECK((rows[row].flags & 1) == disabled);
  }
}

TEST_CASE("The framework workshop session persists across frames and reloads",
          "[menu][workshop][menu-setup][setup-owner]") {
  SetupOwnerFixture fixture;
  setup::Session& session = fixture.EnterStaged();
  REQUIRE(fixture.Frame(SetupOwnerFixture::kReturn) ==
          SetupOwnerFixture::kTitle);
  fixture.CheckStaged(session);
  {
    menu_overlay_tests::Load other(3, kMenu2Program);
    REQUIRE(other.Complete() == 1);
  }
  fixture.CheckStaged(session);
  {
    menu_overlay_tests::Load pending(13, kMenucProgram);
    REQUIRE(pending.Poll() == 0);
    fixture.CheckStaged(session);
  }
  fixture.CheckStaged(session);
  VS::Menu::Framework::DestroyLiveMenuScreens();
  CHECK(VS::Menu::Framework::LiveSetupSession() == nullptr);
}

TEST_CASE("A completed MENUC load replaces the framework workshop session",
          "[menu][workshop][menu-setup][setup-owner]") {
  SetupOwnerFixture fixture;
  static_cast<void>(fixture.EnterStaged());
  {
    menu_overlay_tests::Load reload(13, kMenucProgram);
    REQUIRE(reload.Complete() == 1);
  }
  CHECK(VS::Menu::Framework::LiveSetupSession() == nullptr);
  REQUIRE(fixture.Frame(SetupOwnerFixture::kReturn) ==
          SetupOwnerFixture::kTitle);
  const setup::Session* const fresh = VS::Menu::Framework::LiveSetupSession();
  REQUIRE(fresh != nullptr);
  CHECK(fresh->state.assembly.gems == setup::GemSelection{});
  CHECK(fresh->state.item_list.cursor == 0);
}

// The workshop runs on the framework State, so leaving it must reach the
// State rather than the legacy bytes the State is stored over after the frame.
TEST_CASE("The framework workshop session returns through the State",
          "[menu][workshop][menu-setup][setup-owner]") {
  constexpr std::uint8_t kLeave = 11;
  constexpr std::uint8_t kCaller = 5;
  constexpr int kOtherRestriction = 1;
  constexpr int kWorkshopRestriction = 0x200;
  SetupOwnerFixture fixture;
  static_cast<void>(fixture.EnterStaged());
  equipment_detail_tests::ValueRestore<VS::Menu::Framework::MenuControl>
      control{VS::Menu::Framework::SessionState().control};
  equipment_detail_tests::ValueRestore<int> restrictions{
      VS::Menu::Framework::SessionState().action_restrictions};
  VS::Menu::Framework::SessionState().control.current_menu =
      SetupOwnerFixture::kStateIndex;
  VS::Menu::Framework::SessionState().control.return_state = kCaller;
  VS::Menu::Framework::SessionState().action_restrictions =
      kWorkshopRestriction | kOtherRestriction;
  REQUIRE(fixture.Frame(kLeave) == 0);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == kCaller);
  CHECK(VS::Menu::Framework::SessionState().control.return_state == 1);
  CHECK(VS::Menu::Framework::SessionState().action_restrictions ==
        kOtherRestriction);
  CHECK(VS::Menu::Framework::LiveSetupSession() != nullptr);
}

TEST_CASE("Equipment management obeys progression tarnish and action gates",
          "[menu][equipment][restrictions]") {
  const int intro = GENERATE(0, 1, 2, 3, 4);
  const bool tarnished = GENERATE(false, true);
  const int restrictions = GENERATE(0, 1, 2, 4, 7, 8, 0x80, 0x200);
  EquipmentGateFixture fixture;
  VS::State::stateFlags.intro_state = static_cast<char>(intro);
  fixture.stats.statuses = tarnished ? 0x80000 : 0;
  VS::Menu::Framework::SessionState().action_restrictions = restrictions;
  REQUIRE(VS::Menu::Inventory::UpdateLiveItemList(1) == 0);
  REQUIRE(VS::Menu::Inventory::UpdateLiveItemList(0) == 0);
  REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          2);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  const auto* rows = VS::Menu::Framework::SessionItemRows().items;
  const bool disabled = intro < 3 || tarnished || (restrictions & 7) != 0;
  for (int row = 0; row < 2; ++row) {
    CHECK(((rows[row].flags & 1) != 0) == disabled);
  }
}

TEST_CASE("Cursor Memory controls the actual root selection consumer",
          "[menu][options][cursor]") {
  const std::uint8_t enabled = GENERATE(std::uint8_t{0}, std::uint8_t{1});
  const std::uint16_t flags =
      GENERATE(std::uint16_t{0x3FF}, std::uint16_t{0x3F8});
  CursorFixture fixture;
  VS::Input::LiveSettings().cursor_memory = enabled;
  VS::Input::LiveSettings().menu_flags = flags;
  for (int visit = 0; visit < 3; ++visit) {
    VS::Menu::Framework::SessionState().submenu_states[0] = 7;
    CHECK(VS::Menu::Framework::UpdateLiveMainMenuSelection(2) == 0);
    CHECK(VS::Menu::Framework::SessionState().submenu_states[0] ==
          (enabled ? 7 : (flags == 0x3F8 ? 3 : 0)));
    CHECK(VS::Input::LiveSettings().cursor_memory == enabled);
  }
}

TEST_CASE("Cursor Memory restores shared row and scroll positions",
          "[menu][options][cursor]") {
  const std::uint8_t enabled = GENERATE(std::uint8_t{0}, std::uint8_t{1});
  CursorFixture fixture;
  VS::Input::LiveSettings().cursor_memory = enabled;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[0] = 3;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[1] = 5;
  fixture.OpenRows(20);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(VS::Menu::Framework::LiveHighlightedRow() == (enabled ? 8 : 0));
  VS::Menu::Framework::SessionState().main_menu.selected_row = 4;
  VS::Menu::Framework::SessionState().main_menu.sub_menu_page = 6;
  VS::Menu::Framework::CloseLiveRowsAndRememberCursor();
  CHECK(VS::Menu::Framework::SessionItemRows().items == nullptr);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[0] == 4);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[1] == 6);
  fixture.OpenRows(20);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(VS::Menu::Framework::LiveHighlightedRow() == (enabled ? 10 : 0));
}

TEST_CASE("Cursor Memory clamps a remembered selection after rows shrink",
          "[menu][options][cursor]") {
  CursorFixture fixture;
  VS::Input::LiveSettings().cursor_memory = 1;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[0] = 4;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[1] = 6;
  fixture.OpenRows(3);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(VS::Menu::Framework::LiveHighlightedRow() == 0);
}

TEST_CASE("Options retain the real Puzzle Mode availability gate",
          "[menu][options][puzzle]") {
  const char disabled = GENERATE(char{0}, char{1});
  PuzzleOptionsFixture fixture;
  VS::State::stateFlags.puzzle_mode_disabled = disabled;
  VS::Input::LiveSettings().cursor_memory = 0;
  VS::Menu::Framework::DestroyLiveMenuScreens();
  VS::Menu::Framework::SessionState().submenu_states[0] = 4;
  CHECK(VS::Menu::Framework::RunLiveSubmenu(
            static_cast<int>(VS::Menu::Framework::Submenu::kOptions), 0) == 0);
  CHECK(VS::Menu::Framework::SessionState().submenu_states[0] == 4);
  CHECK(VS::Input::LiveSettings().cursor_memory == 0);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  const auto& labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 9);
  CHECK(labels.at(6).help == (disabled
                                  ? "text.options.puzzle-mode.disabled.help"
                                  : "text.options.puzzle-mode.help"));
  const auto* rows = VS::Menu::Framework::SessionItemRows().items;
  for (int row = 0; row < 9; ++row) {
    CAPTURE(disabled, row);
    CHECK(rows[row].flags ==
          (row == 6 && disabled ? VS::Menu::Framework::kRowDisabled : 0));
  }
  VS::Menu::Framework::DestroyLiveMenuScreens();
}

TEST_CASE(
    "Four learned Break Arts preserve their navigation row and cursor policy",
    "[menu][break-arts][cursor]") {
  const int category = GENERATE(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
  const int flags = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const char shortcut = static_cast<char>(flags & 1);
  const bool equipped = (flags & 2) != 0;
  const auto cursor_memory = static_cast<std::uint8_t>((flags >> 2) & 1);
  BreakArtMenuFixture fixture(category);
  VS::Menu::Framework::SessionState().shortcut_invoked = shortcut;
  VS::Input::LiveSettings().cursor_memory = cursor_memory;
  const auto weapon_type =
      VS::Menu::break_arts::MenuWeaponTypeFromEquippedCategory(category);
  REQUIRE(weapon_type == category);
  VS::Menu::Framework::SessionMenuMemory()
      .cursor_memories[static_cast<std::size_t>(12 + category % 10) * 2] = 3;
  // Another equipped weapon disables the listed category's arts.
  fixture.Open([&] {
    if (!equipped) {
      fixture.actor.equipped_weapon_category =
          static_cast<std::uint8_t>(category % 10 + 1);
    }
  });
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  REQUIRE(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count ==
          (shortcut ? 4 : 5));
  const auto& labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == (shortcut ? 4 : 5));
  CHECK(labels.front().name ==
        VS::Content::BreakArtActionIdentity(category % 10, 1));
  REQUIRE(VS::Menu::Framework::LiveHighlightedRow() == (cursor_memory ? 3 : 0));
  CHECK(VS::Input::LiveSettings().cursor_memory == cursor_memory);
  const auto* rows = VS::Menu::Framework::SessionItemRows().items;
  for (int index = 0; index < 4; ++index) {
    CHECK(rows[index].flags ==
          (equipped ? 0 : VS::Menu::Framework::kRowDisabled));
  }
  if (!shortcut) {
    CHECK(rows[4].flags == 2);
    CHECK(fixture.SelectRow(4) ==
          VS::Menu::break_arts::ScreenStep::kWeaponCategoryMenu);
  }
}

TEST_CASE("The fourth learned Break Art remains an action in every category",
          "[menu][break-arts][cursor]") {
  const int category = GENERATE(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
  const char shortcut = GENERATE(char{0}, char{1});
  BreakArtMenuFixture fixture(category);
  VS::Menu::Framework::SessionState().shortcut_invoked = shortcut;
  fixture.Open();
  REQUIRE(fixture.SelectRow(3) ==
          VS::Menu::break_arts::ScreenStep::kExecuteArt);
  fixture.FinishRowAnimations();
  CHECK(BreakArtMenuFixture::RunFrame() == 1);
  CHECK(VS::Menu::Framework::SessionState()
            .submenu_states[BreakArtMenuFixture::kStateIndex] == 0);
  CHECK(VS::Menu::Framework::ExecuteAbilityAction(
            VS::Menu::Framework::SessionState().action_selection) ==
        fixture.last_action);
  CHECK(VS::Menu::Framework::SessionState().action_selection.selection_kind ==
        VS::Menu::break_arts::kSelectionKind);
}
