#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Hud.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/ContainerMenuDialogsLiveFixture.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/EquipmentMenus.hpp"
#include "Menu/Inventory/EquipmentMenusLive.hpp"
#include "Menu/Inventory/EquipmentRows.hpp"
#include "Menu/Inventory/EquipmentRowsLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Render/EncodedText.hpp"
#include "TestSupport/Inventory.hpp"

// Contracts of the equipment menu (MENU3.PRG 16C.c:343-1233): the four slot
// menus, the handler table that picks one for a top-menu row, and the top
// menu.
namespace {
namespace inv = VS::Menu::Inventory;
namespace fw = VS::Menu::Framework;
namespace item = VS::Items;
namespace test = VS::test_support;
using inv::EquipmentMenu;
using inv::EquipmentTable;
using Calls = std::vector<std::string>;

// _getSelectedItemRow while the list is open, after Cross and Triangle.
constexpr std::int32_t kListOpen = -1;
constexpr std::int32_t kListBack = -2;
constexpr std::int32_t kListQuit = -3;
// _menuText's halfword offsets the fake host serves for "none" and hints.
constexpr std::uint16_t kNoneName = 300;
constexpr std::uint16_t kNoneDescription = 310;
constexpr std::uint16_t kFirstHint = 400;
constexpr int kRowTypeShift = 9;
constexpr std::array<std::int32_t, inv::kEquipmentTopRows> kTopRowTypes{
    0x78, 0x79, 0x69, 0x6A, 0x68, 0x6D, 0x6B, 0x7A,
};

[[nodiscard]] constexpr std::size_t Index(EquipmentTable table) {
  return static_cast<std::size_t>(table);
}

// The flags the fake host's formatter returns for a 0-based slot.
[[nodiscard]] constexpr std::int32_t FormatFlags(EquipmentTable table,
                                                 std::int32_t slot) {
  return (0x100 * (static_cast<std::int32_t>(table) + 1)) + slot;
}

// Native identity no longer occupies the row's presentation flags.
[[nodiscard]] constexpr std::int32_t ChoiceFlags(EquipmentTable table,
                                                 std::int32_t slot) {
  return FormatFlags(table, slot);
}

item::InventoryTable NativeTable(EquipmentTable table) {
  switch (table) {
    case EquipmentTable::kWeapons:
      return item::InventoryTable::kWeapon;
    case EquipmentTable::kShields:
      return item::InventoryTable::kShield;
    case EquipmentTable::kArmor:
      return item::InventoryTable::kArmor;
    case EquipmentTable::kBlades:
      return item::InventoryTable::kBlade;
  }
  throw std::logic_error("unknown equipment table");
}

item::InventoryModel MenuInventory(std::uint16_t capacity) {
  auto policy = item::kCarriedPolicy;
  if (capacity != 0) policy.capacities.fill(capacity);
  item::InventoryState state;
  for (std::uint16_t slot = 0;
       slot < policy.Capacity(item::InventoryTable::kBlade); ++slot) {
    state.blades.push_back({slot, test::InventoryBlade()});
  }
  for (std::uint16_t slot = 0;
       slot < policy.Capacity(item::InventoryTable::kGrip); ++slot) {
    state.grips.push_back({slot, test::InventoryGrip()});
  }
  for (std::uint16_t slot = 0;
       slot < policy.Capacity(item::InventoryTable::kWeapon); ++slot) {
    state.weapons.push_back({slot, {.blade = slot, .grip = slot}});
  }
  for (std::uint16_t slot = 0;
       slot < policy.Capacity(item::InventoryTable::kShield); ++slot) {
    state.shields.push_back({slot, {.base = test::InventoryArmor(127)}});
  }
  for (std::uint16_t slot = 0;
       slot < policy.Capacity(item::InventoryTable::kArmor); ++slot) {
    state.armor.push_back({slot, test::InventoryArmor()});
  }
  return test::InventoryValue(item::InventoryModel::FromState(
      test::InventoryCatalog(), policy, std::move(state)));
}

// Records each call the menus make, in order, and serves configurable
// inventory, rows and input.
class FakeHost final : public inv::EquipmentMenusHost {
 public:
  Calls calls;
  item::InventoryModel inventory;
  std::array<std::int32_t, 5> counts{};
  std::array<std::vector<std::uint16_t>, 3> listed{};
  std::optional<std::uint16_t> blade_reference_override;
  std::optional<inv::BladeModel> blade_override;
  std::optional<inv::HeldBlade> held = inv::HeldBlade{};
  std::array<bool, 11> two_handed{};
  bool rows_idle = true;
  std::array<std::uint16_t, inv::kEquipmentMenuTextEntries> menu_text{};
  std::int32_t selected_choice = kListOpen;
  std::optional<item::ItemHandle> highlighted_item;
  // The list's input moves the highlight here.
  std::optional<std::optional<item::ItemHandle>> item_after_input;
  int reload_frames = 0;
  std::vector<std::int32_t> choice_flags;
  std::vector<std::optional<item::ItemHandle>> choice_items;
  std::array<std::int32_t, inv::kEquipmentTopRows> top_flags{};
  std::deque<fw::MenuRow> items;
  bool square = false;
  std::int32_t selected_row = kListOpen;
  std::int32_t highlighted_row = 0;
  std::int32_t dispatch_result = 0;

  explicit FakeHost(std::uint16_t capacity = 0)
      : inventory(MenuInventory(capacity)) {
    menu_text[20] = kNoneName;
    menu_text[21] = kNoneDescription;
    for (std::uint16_t row = 0; row < inv::kEquipmentTopRows; ++row) {
      menu_text[12U + row] = static_cast<std::uint16_t>(kFirstHint + row);
    }
  }

  item::ItemHandle Item(EquipmentTable table, std::int32_t slot) {
    const auto value = ItemAt(table, slot);
    if (!value) FAIL("missing menu fixture item");
    return *value;
  }
  void AfterInput(EquipmentTable table, std::uint16_t token) {
    item_after_input.emplace(token == 0 ? std::nullopt
                                        : ItemAt(table, token - 1));
  }
  void Wear(std::int32_t slot, std::uint8_t limb) {
    test::InventoryOk(inventory.Wear(Item(EquipmentTable::kArmor, slot), limb));
  }
  void SetCategory(std::int32_t slot, std::uint8_t category) {
    const auto handle = Item(EquipmentTable::kArmor, slot);
    const auto* current = inventory.Armor(handle);
    if (current == nullptr) FAIL("missing menu armor");
    auto armor = *current;
    armor.category = category;
    test::InventoryOk(inventory.Update(handle, std::move(armor)));
  }
  void SetEquipped(EquipmentTable table, std::int32_t slot) {
    test::InventoryOk(inventory.SetEquipped(Item(table, slot), true));
  }
  void SetWeaponModel(std::int32_t slot, inv::BladeModel model) {
    const auto* weapon = inventory.Weapon(Item(EquipmentTable::kWeapons, slot));
    if (weapon == nullptr) FAIL("missing menu weapon");
    const auto blade = test::InventoryHandle(
        inventory, item::InventoryTable::kBlade, weapon->blade);
    const auto* current = inventory.Blade(blade);
    if (current == nullptr) FAIL("missing menu blade");
    auto value = *current;
    value.category = model.category;
    value.model = model.model_id;
    value.material = VS::Content::kMaterialIds.at(model.material);
    test::InventoryOk(inventory.Update(blade, std::move(value)));
  }
  void SetShieldModel(std::int32_t slot, inv::ShieldModel model) {
    const auto handle = Item(EquipmentTable::kShields, slot);
    const auto* current = inventory.Shield(handle);
    if (current == nullptr) FAIL("missing menu shield");
    auto value = current->base;
    value.model = model.model_id;
    value.material = VS::Content::kMaterialIds.at(model.material);
    test::InventoryOk(inventory.Update(handle, std::move(value)));
  }

  void Log(std::string_view name, std::initializer_list<std::int64_t> values) {
    std::string call(name);
    for (const std::int64_t value : values) {
      call += ' ';
      call += std::to_string(value);
    }
    calls.push_back(call);
  }

  std::int32_t CountItems(std::int32_t category) override {
    Log("count", {category});
    return counts.at(static_cast<std::size_t>(category));
  }
  std::int32_t Capacity(EquipmentTable table) override {
    return inventory.Policy().Capacity(NativeTable(table));
  }
  std::optional<item::ItemHandle> ItemAt(EquipmentTable table,
                                         std::int32_t slot) override {
    return slot < 0 ? std::nullopt
                    : inventory.HandleAt(NativeTable(table),
                                         static_cast<std::size_t>(slot));
  }
  bool Contains(item::ItemHandle handle) override {
    return inventory.Check(handle).has_value();
  }
  std::uint16_t ListedSlot(EquipmentTable table,
                           std::int32_t position) override {
    const auto& order = listed.at(Index(table));
    return static_cast<std::size_t>(position) < order.size()
               ? order[static_cast<std::size_t>(position)]
               : 0;
  }
  bool IsEquipped(EquipmentTable table, std::int32_t slot) override {
    const auto handle = ItemAt(table, slot);
    if (!handle) return false;
    switch (table) {
      case EquipmentTable::kWeapons: {
        const auto* weapon = inventory.Weapon(*handle);
        return weapon != nullptr && weapon->equipped;
      }
      case EquipmentTable::kShields: {
        const auto* shield = inventory.Shield(*handle);
        return shield != nullptr && shield->equipped;
      }
      case EquipmentTable::kArmor:
      case EquipmentTable::kBlades:
        break;
    }
    return false;
  }
  std::uint8_t ArmorLimb(std::int32_t slot) override {
    const auto handle = ItemAt(EquipmentTable::kArmor, slot);
    const auto* armor = handle ? inventory.Armor(*handle) : nullptr;
    return armor != nullptr ? armor->worn_limb : 0;
  }
  std::uint8_t ArmorCategory(std::int32_t slot) override {
    const auto handle = ItemAt(EquipmentTable::kArmor, slot);
    const auto* armor = handle ? inventory.Armor(*handle) : nullptr;
    return armor != nullptr ? armor->category : 0;
  }
  std::uint16_t WeaponBlade(std::int32_t slot) override {
    if (blade_reference_override) return *blade_reference_override;
    const auto* weapon = inventory.Weapon(Item(EquipmentTable::kWeapons, slot));
    if (weapon == nullptr) FAIL("missing menu weapon");
    return static_cast<std::uint16_t>(weapon->blade + 1);
  }
  inv::BladeModel Blade(std::int32_t slot) override {
    if (blade_override) return *blade_override;
    const auto* blade = inventory.Blade(Item(EquipmentTable::kBlades, slot));
    if (blade == nullptr) FAIL("missing menu blade");
    item::EquipmentPart part{};
    test::InventoryOk(
        item::ReadInventoryBladeStats(part, *blade, inventory.Items()));
    return {part.category, static_cast<std::uint8_t>(part.weapon_model_id),
            part.material};
  }
  inv::ShieldModel Shield(std::int32_t slot) override {
    const auto* shield = inventory.Shield(Item(EquipmentTable::kShields, slot));
    if (shield == nullptr) FAIL("missing menu shield");
    item::EquipmentPart part{};
    test::InventoryOk(
        item::ReadInventoryArmorStats(part, shield->base, inventory.Items()));
    return {static_cast<std::uint8_t>(part.weapon_model_id), part.material};
  }
  std::optional<inv::HeldBlade> HeldWeapon() override {
    Log("held", {});
    return held;
  }
  bool IsTwoHanded(std::uint8_t category) override {
    Log("hands", {category});
    return two_handed.at(category);
  }
  bool RowsIdle() override { return rows_idle; }
  void SetRowText(std::int32_t row, std::uint16_t name,
                  std::uint16_t description) override {
    Log("text", {row, name, description});
  }
  std::uint16_t MenuTextEntry(std::size_t index) override {
    return menu_text.at(index);
  }
  std::int32_t FormatRow(EquipmentTable table, std::int32_t slot,
                         std::int32_t row) override {
    Log("format", {static_cast<std::int64_t>(table), slot, row});
    return FormatFlags(table, slot);
  }
  void CreateChoiceRows(
      std::span<const inv::EquipmentChoice> choices) override {
    Log("rows", {static_cast<std::int64_t>(choices.size())});
    choice_flags.clear();
    choice_items.clear();
    for (const auto& choice : choices) {
      choice_flags.push_back(choice.flags);
      choice_items.push_back(choice.item);
    }
  }
  void UpdateChoices(std::int32_t has_sfx) override {
    Log("choices", {has_sfx});
    if (item_after_input) {
      highlighted_item = *item_after_input;
    }
  }
  std::int32_t SelectedChoice() override { return selected_choice; }
  std::optional<item::ItemHandle> HighlightedItem() override {
    return highlighted_item;
  }
  void PreviewItem(EquipmentMenu menu, std::int32_t item) override {
    Log("preview", {static_cast<std::int64_t>(menu), item});
  }
  void UpdateStatPages(std::int32_t command) override {
    Log("pages", {command});
  }
  void UpdateDpPpBars(std::int32_t flags) override { Log("bars", {flags}); }
  void UpdatePrimaryStatPanel(std::int32_t animate) override {
    Log("panel", {animate});
  }
  void ClearMenuExcept(std::int32_t row) override { Log("clear", {row}); }
  void FlyOutRowLeft(std::int32_t row) override { Log("flyout", {row}); }
  void UnequipWeapon() override {
    Log("unequip weapon", {});
    Unequip(EquipmentTable::kWeapons);
  }
  void UnequipShield() override {
    Log("unequip shield", {});
    Unequip(EquipmentTable::kShields);
  }
  void EquipWeapon(item::ItemHandle handle) override {
    Log("equip weapon", {handle.slot});
    test::InventoryOk(inventory.SetEquipped(handle, true));
  }
  void EquipShield(item::ItemHandle handle) override {
    Log("equip shield", {handle.slot});
    test::InventoryOk(inventory.SetEquipped(handle, true));
  }
  void EquipArmor(std::int32_t part,
                  std::optional<item::ItemHandle> handle) override {
    Log("equip armor", {part, handle ? handle->slot : -1});
    SetWorn(handle, static_cast<std::uint8_t>(part + 1));
  }
  void EquipAccessory(std::optional<item::ItemHandle> handle) override {
    Log("equip accessory", {handle ? handle->slot : -1});
    SetWorn(handle, inv::kAccessoryLimb);
  }
  bool ReloadModels(std::int32_t category, std::int32_t model_id,
                    std::int32_t material) override {
    Log("reload", {category, model_id, material});
    if (reload_frames > 0) {
      --reload_frames;
      return true;
    }
    return false;
  }
  fw::MenuRow& SetMenuItem(const fw::RowPlacement& placement,
                           std::uint16_t text) override {
    Log("item", {placement.row, placement.x, placement.y, placement.w,
                 placement.background_width, text});
    return items.emplace_back();
  }
  void CreateTopRows(
      std::span<const std::int32_t, inv::kEquipmentTopRows> flags,
      std::int32_t row_info) override {
    Log("top rows", {row_info});
    std::ranges::copy(flags, top_flags.begin());
  }
  bool SquarePressed() override { return square; }
  void PlayInvalidSound() override { Log("invalid", {}); }
  std::int32_t SelectedRow() override { return selected_row; }
  std::int32_t HighlightedRow() override { return highlighted_row; }
  void StartTransition(std::int32_t row) override { Log("start", {row}); }
  void ContinueTransition(std::int32_t row) override { Log("continue", {row}); }
  void SetPreviewState(std::int32_t state) override {
    Log("preview state", {state});
  }
  void SetCategoryIconsEnabled(std::uint8_t enabled) override {
    Log("icons", {enabled});
  }
  void SetStatusCommandState(std::uint8_t state) override {
    Log("status", {state});
  }
  void SetCategoryIconOnTop(std::int32_t icon) override { Log("icon", {icon}); }
  std::int32_t Dispatch(std::int32_t row) override {
    Log("dispatch", {row});
    return dispatch_result;
  }

 private:
  void Unequip(EquipmentTable table) {
    for (std::int32_t slot = 0; slot < Capacity(table); ++slot) {
      if (IsEquipped(table, slot)) {
        test::InventoryOk(inventory.SetEquipped(Item(table, slot), false));
        return;
      }
    }
  }
  void SetWorn(std::optional<item::ItemHandle> handle, std::uint8_t limb) {
    if (handle) {
      test::InventoryOk(inventory.Wear(*handle, limb));
      return;
    }
    for (std::int32_t slot = 0; slot < Capacity(EquipmentTable::kArmor);
         ++slot) {
      if (ArmorLimb(slot) == limb) {
        Wear(slot, 0);
        return;
      }
    }
  }
};

[[nodiscard]] bool Called(const FakeHost& host, std::string_view call) {
  return std::ranges::find(host.calls, call) != host.calls.end();
}

// The calls a slot menu makes when a row is chosen: the closing rows and
// panels, with the DP/PP bars unless it is the accessory menu.
[[nodiscard]] Calls Closing(bool bars) {
  Calls calls{"clear 40", "flyout -1", "pages -1"};
  if (bars) {
    calls.emplace_back("bars 4");
  }
  calls.emplace_back("panel 2");
  return calls;
}

[[nodiscard]] Calls Join(Calls first, const Calls& second) {
  first.insert(first.end(), second.begin(), second.end());
  return first;
}

constexpr auto kArmor = EquipmentTable::kArmor;
constexpr auto kWeapons = EquipmentTable::kWeapons;
constexpr auto kShields = EquipmentTable::kShields;

// ---------------------------------------------------------------------------
// F02630 _equipAccessoryMenu

TEST_CASE("Accessory menu opens on the worn accessory's stat preview",
          "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kArmor)] = {3, 2};
  host.Wear(1, inv::kAccessoryLimb);
  inv::AccessoryMenuState state{.selected = 5, .step = 3};
  CHECK(inv::UpdateAccessoryMenu(state, host, 1) == 0);
  CHECK(state.step == 0);
  CHECK(host.calls == Calls{"preview 3 2", "pages 7", "panel 1"});

  FakeHost bare;
  inv::AccessoryMenuState none{.step = 3};
  CHECK(inv::UpdateAccessoryMenu(none, bare, 1) == 0);
  CHECK(none.step == 0);
  CHECK(bare.calls.front() == "preview 3 0");
}

TEST_CASE("Accessory menu lists the worn accessory then spare ones",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[4] = 3;
  host.listed[Index(kArmor)] = {3, 2, 1};
  host.Wear(1, inv::kAccessoryLimb);
  host.SetCategory(0, inv::kAccessoryLimb);
  host.SetCategory(2, inv::kAccessoryLimb);
  host.Wear(2, 3);
  inv::AccessoryMenuState state{};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(state.step == 1);
  CHECK(host.calls ==
        Calls{"count 4", "format 2 1 0", "format 2 0 1", "rows 2"});
  CHECK(host.choice_flags ==
        std::vector{ChoiceFlags(kArmor, 1), ChoiceFlags(kArmor, 0)});
  CHECK(host.choice_items == std::vector<std::optional<item::ItemHandle>>{
                                 host.Item(kArmor, 1), host.Item(kArmor, 0)});
}

TEST_CASE("Accessory menu shows none without a worn accessory",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[4] = 1;
  host.listed[Index(kArmor)] = {1};
  host.SetCategory(0, inv::kAccessoryLimb);
  inv::AccessoryMenuState state{};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(host.calls ==
        Calls{"count 4", "text 0 300 310", "format 2 0 1", "rows 2"});
  CHECK(host.choice_flags == std::vector{1, ChoiceFlags(kArmor, 0)});
}

TEST_CASE("Accessory menu waits for idle rows before listing",
          "[equipment-menus]") {
  FakeHost host;
  host.rows_idle = false;
  inv::AccessoryMenuState state{};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(state.step == 0);
  CHECK(host.calls.empty());
}

TEST_CASE("Accessory menu swaps the worn accessory for the chosen one",
          "[equipment-menus]") {
  FakeHost host;
  host.Wear(1, inv::kAccessoryLimb);
  host.highlighted_item = host.Item(kArmor, 1);
  host.selected_choice = 1;
  host.AfterInput(kArmor, 1);
  inv::AccessoryMenuState state{.step = 1};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 3 2", "choices 1"}, Closing(false)),
                           {"equip accessory 0"}));
  CHECK(state.selected == 2);
  CHECK(state.step == 2);
  host.calls.clear();
  host.rows_idle = false;
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(state.step == 3);
  host.rows_idle = true;
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 2);
  CHECK(host.calls.empty());
}

TEST_CASE("Accessory menu none row takes the accessory off",
          "[equipment-menus]") {
  FakeHost host;
  host.Wear(1, inv::kAccessoryLimb);
  host.selected_choice = 0;
  inv::AccessoryMenuState state{.step = 1};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 3 0", "choices 1"}, Closing(false)),
                           {"equip accessory -1"}));
  CHECK(host.ArmorLimb(1) == 0);
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 1);
}

TEST_CASE("Accessory menu closes without equipping on back and quit",
          "[equipment-menus]") {
  for (const auto [choice, result] :
       {std::pair{kListBack, -1}, std::pair{kListQuit, -2}}) {
    FakeHost host;
    host.selected_choice = choice;
    host.Wear(1, inv::kAccessoryLimb);
    inv::AccessoryMenuState state{.step = 1};
    CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
    CHECK(state.step == 3);
    CHECK(host.calls == Join({"preview 3 0", "choices 1"}, Closing(false)));
    host.rows_idle = false;
    CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
    host.rows_idle = true;
    CHECK(inv::UpdateAccessoryMenu(state, host, 0) == result);
    CHECK(host.ArmorLimb(1) == inv::kAccessoryLimb);
  }
}

TEST_CASE("Accessory menu keeps the list open until a row is chosen",
          "[equipment-menus]") {
  FakeHost open;
  inv::AccessoryMenuState state{.step = 1};
  CHECK(inv::UpdateAccessoryMenu(state, open, 0) == 0);
  CHECK(state.step == 1);
  CHECK(state.selected == 0);
}

TEST_CASE("Accessory menu refuses listed slots and counts past the table",
          "[equipment-menus]") {
  FakeHost listed;
  listed.listed[Index(kArmor)] = {17};
  inv::AccessoryMenuState state{.selected = 4, .step = 3};
  CHECK_FALSE(inv::UpdateAccessoryMenu(state, listed, 1).has_value());
  CHECK(state.step == 3);
  CHECK(listed.calls.empty());

  state.step = 0;
  listed.counts[4] = 17;
  CHECK_FALSE(inv::UpdateAccessoryMenu(state, listed, 0).has_value());
  listed.counts[4] = 1;
  CHECK_FALSE(inv::UpdateAccessoryMenu(state, listed, 0).has_value());
  CHECK(listed.calls == Calls{"count 4", "count 4"});
  CHECK(state.step == 0);
}

TEST_CASE("Accessory menu refuses previews and rows past the table",
          "[equipment-menus]") {
  inv::AccessoryMenuState state{.selected = 4, .step = 1};
  FakeHost previewed;
  auto missing = previewed.Item(kArmor, 0);
  missing.slot = 16;
  previewed.highlighted_item = missing;
  CHECK_FALSE(inv::UpdateAccessoryMenu(state, previewed, 0).has_value());
  CHECK(previewed.calls.empty());
  FakeHost row;
  row.selected_choice = 17;
  CHECK_FALSE(inv::UpdateAccessoryMenu(state, row, 0).has_value());
  for (const std::uint16_t token : {std::uint16_t{0}, std::uint16_t{17}}) {
    FakeHost chosen;
    chosen.selected_choice = 1;
    chosen.AfterInput(kArmor, token);
    CHECK_FALSE(inv::UpdateAccessoryMenu(state, chosen, 0).has_value());
    CHECK_FALSE(Called(chosen, "clear 40"));
  }
  CHECK(state.selected == 4);
  CHECK(state.step == 1);
}

TEST_CASE("Accessory menu refuses a stale instance after slot reuse",
          "[equipment-menus]") {
  FakeHost worn;
  worn.selected_choice = 0;
  const auto removed = worn.Item(kArmor, 1);
  worn.highlighted_item = removed;
  test::InventoryOk(worn.inventory.Remove(removed));
  const auto replacement =
      test::InventoryValue(worn.inventory.Add(test::InventoryArmor()));
  CHECK(replacement.slot == removed.slot);
  inv::AccessoryMenuState stale{.step = 1};
  CHECK_FALSE(inv::UpdateAccessoryMenu(stale, worn, 0).has_value());
  CHECK_FALSE(Called(worn, "clear 40"));
  CHECK(stale.step == 1);
}

TEST_CASE("Accessory menu reopens on the newly worn accessory",
          "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kArmor)] = {2, 1};
  host.Wear(1, inv::kAccessoryLimb);
  host.selected_choice = 2;
  host.AfterInput(kArmor, 1);
  inv::AccessoryMenuState state{};
  CHECK(inv::UpdateAccessoryMenu(state, host, 1) == 0);
  state.step = 1;
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 3);
  host.calls.clear();
  CHECK(inv::UpdateAccessoryMenu(state, host, 1) == 0);
  CHECK(host.ArmorLimb(0) == inv::kAccessoryLimb);
  CHECK(state.step == 0);
  CHECK(host.calls.front() == "preview 3 1");
}

TEST_CASE("Accessory menu stays idle for an unknown step",
          "[equipment-menus]") {
  FakeHost host;
  inv::AccessoryMenuState state{.selected = 2, .step = 9};
  CHECK(inv::UpdateAccessoryMenu(state, host, 0) == 0);
  CHECK(host.calls.empty());
  CHECK(state.step == 9);
}

// ---------------------------------------------------------------------------
// F02631 _equipWeaponMenu

TEST_CASE("Weapon menu opens on the held weapon with DP and PP bars",
          "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kWeapons)] = {3, 1};
  host.SetEquipped(kWeapons, 0);
  inv::WeaponMenuState state{.step = 2};
  CHECK(inv::UpdateWeaponMenu(state, host, 1) == 0);
  CHECK(state.step == 0);
  CHECK(host.calls == Calls{"preview 1 1", "pages 7", "bars 3", "panel 1"});
}

TEST_CASE("Weapon menu lists the held weapon then the spare weapons",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[0] = 2;
  host.listed[Index(kWeapons)] = {3, 1};
  host.SetEquipped(kWeapons, 0);
  inv::WeaponMenuState state{};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(state.step == 1);
  CHECK(host.calls ==
        Calls{"count 0", "format 0 0 0", "format 0 2 1", "rows 2"});
  CHECK(host.choice_flags ==
        std::vector{ChoiceFlags(kWeapons, 0), ChoiceFlags(kWeapons, 2)});
}

TEST_CASE("Weapon menu shows none when the held weapon is unlisted",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[0] = 1;
  host.listed[Index(kWeapons)] = {1};
  host.SetEquipped(kWeapons, 5);
  inv::WeaponMenuState state{};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.calls ==
        Calls{"count 0", "text 0 300 310", "format 0 0 1", "rows 2"});
  CHECK(host.choice_flags == std::vector{1, ChoiceFlags(kWeapons, 0)});
}

TEST_CASE("Weapon menu equips a one-handed weapon with its model",
          "[equipment-menus]") {
  FakeHost host;
  host.highlighted_item = host.Item(kWeapons, 0);
  host.selected_choice = 1;
  host.AfterInput(kWeapons, 3);
  host.SetWeaponModel(2, {.category = 2, .model_id = 7, .material = 3});
  host.reload_frames = 1;
  inv::WeaponMenuState state{.step = 1};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 1 1", "choices 0"}, Closing(true)),
                           {"hands 2", "equip weapon 2"}));
  CHECK(state.selected == 2);
  CHECK(state.step == 2);
  CHECK(state.category == 2);
  CHECK(state.model_id == 7);
  CHECK(state.material == 3);
}

TEST_CASE("Weapon menu waits for the model reload before closing",
          "[equipment-menus]") {
  FakeHost host;
  host.reload_frames = 1;
  inv::WeaponMenuState state{
      .selected = 2, .step = 2, .category = 2, .model_id = 7, .material = 3};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(state.step == 2);
  host.rows_idle = false;
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(state.step == 3);
  CHECK(host.calls == Calls{"reload 2 7 3", "reload 2 7 3"});
  host.rows_idle = true;
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 2);
}

TEST_CASE("Weapon menu drops the shield for a two-handed weapon",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 1;
  host.AfterInput(kWeapons, 1);
  host.SetWeaponModel(0, {.category = 8, .model_id = 4, .material = 1});
  host.two_handed[8] = true;
  inv::WeaponMenuState state{.step = 1};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 1 0", "choices 0"}, Closing(true)),
                           {"hands 8", "unequip shield", "equip weapon 0"}));
  CHECK(state.category == 8);
}

TEST_CASE("Weapon menu none row leaves Ashley bare-handed",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 0;
  inv::WeaponMenuState state{
      .step = 1, .category = 2, .model_id = 7, .material = 3};
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 1 0", "choices 0"}, Closing(true)),
                           {"unequip weapon"}));
  CHECK(state.category == inv::kUnarmedCategory);
  CHECK(state.model_id == 0);
  CHECK(state.material == 0);
  host.calls.clear();
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 1);
  CHECK(host.calls == Calls{"reload 10 0 0"});
}

TEST_CASE("Weapon menu back and quit close without a model reload",
          "[equipment-menus]") {
  for (const auto [choice, result] :
       {std::pair{kListBack, -1}, std::pair{kListQuit, -2}}) {
    FakeHost host;
    host.selected_choice = choice;
    inv::WeaponMenuState state{.step = 1};
    CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
    CHECK(state.step == 3);
    CHECK(host.calls == Join({"preview 1 0", "choices 0"}, Closing(true)));
    host.calls.clear();
    CHECK(inv::UpdateWeaponMenu(state, host, 0) == result);
    CHECK(host.calls.empty());
  }
}

TEST_CASE("Weapon menu refuses blades and categories outside the tables",
          "[equipment-menus]") {
  struct Case {
    std::uint8_t blade;
    std::uint8_t category;
  };
  for (const Case bad : {Case{0, 1}, Case{17, 1}, Case{1, 0}, Case{1, 11}}) {
    FakeHost host;
    host.selected_choice = 1;
    host.AfterInput(kWeapons, 1);
    host.blade_reference_override = bad.blade;
    host.blade_override = inv::BladeModel{.category = bad.category};
    inv::WeaponMenuState state{.step = 1};
    CHECK_FALSE(inv::UpdateWeaponMenu(state, host, 0).has_value());
    CHECK(state.selected == 0);
    CHECK(state.step == 1);
    CHECK_FALSE(Called(host, "clear 40"));
  }
  FakeHost listed;
  listed.listed[Index(kWeapons)] = {9};
  inv::WeaponMenuState state{.step = 3};
  CHECK_FALSE(inv::UpdateWeaponMenu(state, listed, 1).has_value());
  CHECK(state.step == 3);
}

TEST_CASE("Weapon menu reopens on the newly held weapon", "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kWeapons)] = {1, 2};
  host.SetEquipped(kWeapons, 0);
  host.selected_choice = 1;
  host.AfterInput(kWeapons, 2);
  host.SetWeaponModel(1, {.category = 3, .material = 1});
  inv::WeaponMenuState state{};
  CHECK(inv::UpdateWeaponMenu(state, host, 1) == 0);
  state.step = 1;
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(inv::UpdateWeaponMenu(state, host, 0) == 2);
  CHECK_FALSE(host.IsEquipped(kWeapons, 0));
  CHECK(host.IsEquipped(kWeapons, 1));
  host.calls.clear();
  CHECK(inv::UpdateWeaponMenu(state, host, 1) == 0);
  CHECK(state.step == 0);
  CHECK(host.calls.front() == "preview 1 2");
}

TEST_CASE("Weapon choices use host capacity and keep native slots above 255",
          "[equipment-menus]") {
  FakeHost host(300);
  host.counts[0] = 1;
  host.listed[Index(kWeapons)] = {260};
  host.SetWeaponModel(259, {.category = 2, .model_id = 7, .material = 3});
  const auto selected = host.Item(kWeapons, 259);
  inv::WeaponMenuState state{};
  REQUIRE(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.choice_items ==
        std::vector<std::optional<item::ItemHandle>>{std::nullopt, selected});
  CHECK(host.choice_flags == std::vector{1, FormatFlags(kWeapons, 259)});
  host.selected_choice = 1;
  host.AfterInput(kWeapons, 260);
  REQUIRE(inv::UpdateWeaponMenu(state, host, 0) == 0);
  CHECK(host.IsEquipped(kWeapons, 259));
  CHECK(Called(host, "equip weapon 259"));
  CHECK(state.model_id == 7);
}

TEST_CASE("Weapon choices refuse foreign and reused-slot handles atomically",
          "[equipment-menus]") {
  FakeHost host;
  auto foreign = host.inventory;
  host.selected_choice = 1;
  host.item_after_input.emplace(
      test::InventoryHandle(foreign, item::InventoryTable::kWeapon));
  inv::WeaponMenuState state{.step = 1};
  const auto original = host.inventory.State();
  CHECK_FALSE(inv::UpdateWeaponMenu(state, host, 0).has_value());
  CHECK(host.inventory.State() == original);
  const auto stale = host.Item(kWeapons, 0);
  test::InventoryOk(host.inventory.Remove(stale));
  const auto replacement =
      test::InventoryValue(host.inventory.Deliver(test::InventoryWeapon()));
  CHECK(replacement.slot == stale.slot);
  host.highlighted_item.reset();
  host.item_after_input.emplace(stale);
  const auto replaced = host.inventory.State();
  CHECK_FALSE(inv::UpdateWeaponMenu(state, host, 0).has_value());
  CHECK(host.inventory.State() == replaced);
  CHECK_FALSE(Called(host, "clear 40"));
  CHECK(state.step == 1);
}

TEST_CASE("Weapon choices refuse a valid handle from the wrong native table",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 1;
  host.item_after_input.emplace(host.Item(kArmor, 0));
  const auto previous = host.inventory.State();
  inv::WeaponMenuState state{.step = 1};
  CHECK_FALSE(inv::UpdateWeaponMenu(state, host, 0).has_value());
  CHECK(host.inventory.State() == previous);
  CHECK_FALSE(Called(host, "clear 40"));
  CHECK(state.step == 1);
}

// ---------------------------------------------------------------------------
// F02632 _equipShieldMenu

TEST_CASE("Shield menu opens on the held shield with DP and PP bars",
          "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kShields)] = {2};
  host.SetEquipped(kShields, 1);
  inv::ShieldMenuState state{.step = 3};
  CHECK(inv::UpdateShieldMenu(state, host, 1) == 0);
  CHECK(state.step == 0);
  CHECK(host.calls == Calls{"preview 2 2", "pages 7", "bars 3", "panel 1"});
}

TEST_CASE("Shield menu lists the held shield then the spare shields",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[3] = 3;
  host.listed[Index(kShields)] = {2, 1, 4};
  host.SetEquipped(kShields, 1);
  inv::ShieldMenuState state{};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(state.step == 1);
  CHECK(host.calls == Calls{"count 3", "format 1 1 0", "format 1 0 1",
                            "format 1 3 2", "rows 3"});
  CHECK(host.choice_flags == std::vector{ChoiceFlags(kShields, 1),
                                         ChoiceFlags(kShields, 0),
                                         ChoiceFlags(kShields, 3)});
}

TEST_CASE("Shield menu keeps a one-handed weapon when equipping",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 1;
  host.AfterInput(kShields, 2);
  host.held = inv::HeldBlade{.present = true, .category = 2};
  host.SetShieldModel(1, {.model_id = 9, .material = 4});
  inv::ShieldMenuState state{.step = 1};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(host.calls ==
        Join(Join({"preview 2 0", "choices 0", "held"}, Closing(true)),
             {"hands 2", "equip shield 1"}));
  CHECK(state.model_id == 9);
  CHECK(state.material == 4);
  host.calls.clear();
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 2);
  CHECK(host.calls == Calls{"reload 0 9 4"});
}

TEST_CASE("Shield menu frees the hand a two-handed weapon holds",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 1;
  host.AfterInput(kShields, 1);
  host.held = inv::HeldBlade{.present = true, .category = 6};
  host.two_handed[6] = true;
  inv::ShieldMenuState state{.step = 1};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(host.calls ==
        Join(Join({"preview 2 0", "choices 0", "held"}, Closing(true)),
             {"hands 6", "unequip weapon", "equip shield 0"}));
}

TEST_CASE("Shield menu skips the hand check for an empty hand",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 1;
  host.AfterInput(kShields, 1);
  host.held = inv::HeldBlade{.present = false, .category = 0};
  inv::ShieldMenuState state{.step = 1};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK_FALSE(Called(host, "hands 0"));
  CHECK_FALSE(Called(host, "unequip weapon"));
  CHECK(Called(host, "equip shield 0"));
}

TEST_CASE("Shield menu none row removes the shield", "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = 0;
  host.held.reset();
  inv::ShieldMenuState state{.step = 1, .model_id = 9, .material = 4};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 2 0", "choices 0"}, Closing(true)),
                           {"unequip shield"}));
  CHECK(state.model_id == 0);
  CHECK(state.material == 0);
  host.calls.clear();
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 1);
  CHECK(host.calls == Calls{"reload 0 0 0"});
}

TEST_CASE("Shield menu refuses a shield without Ashley's battle stats",
          "[equipment-menus]") {
  for (const std::optional<inv::HeldBlade> held :
       {std::optional<inv::HeldBlade>{},
        std::optional{inv::HeldBlade{.present = true, .category = 11}},
        std::optional{inv::HeldBlade{.present = true, .category = 0}}}) {
    FakeHost host;
    host.selected_choice = 1;
    host.AfterInput(kShields, 1);
    host.held = held;
    inv::ShieldMenuState state{.step = 1};
    CHECK_FALSE(inv::UpdateShieldMenu(state, host, 0).has_value());
    CHECK(state.selected == 0);
    CHECK(state.step == 1);
    CHECK_FALSE(Called(host, "clear 40"));
  }
}

TEST_CASE("Shield menu waits for the model reload before closing",
          "[equipment-menus]") {
  FakeHost host;
  host.reload_frames = 2;
  inv::ShieldMenuState state{
      .selected = 2, .step = 2, .model_id = 9, .material = 4};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(state.step == 2);
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 2);
  CHECK(state.step == 3);
  CHECK(host.calls == Calls{"reload 0 9 4", "reload 0 9 4", "reload 0 9 4"});
}

TEST_CASE("Shield menu back closes without a model reload",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_choice = kListBack;
  inv::ShieldMenuState state{.step = 1};
  CHECK(inv::UpdateShieldMenu(state, host, 0) == 0);
  CHECK(host.calls == Join({"preview 2 0", "choices 0"}, Closing(true)));
  host.calls.clear();
  CHECK(inv::UpdateShieldMenu(state, host, 0) == -1);
  CHECK(host.calls.empty());
}

// ---------------------------------------------------------------------------
// F02633 _equipArmorMenu

TEST_CASE("Armor menu opens on the armor worn on the body part",
          "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kArmor)] = {4, 2};
  host.Wear(3, 1);
  host.Wear(1, 3);
  inv::ArmorMenuState state{.step = 3};
  CHECK(inv::UpdateArmorMenu(state, host, 3) == 0);
  CHECK(state.step == 0);
  CHECK(state.body_part == 3);
  CHECK(host.calls == Calls{"preview 0 2", "pages 7", "bars 1", "panel 1"});
}

TEST_CASE("Armor menu lists spares of the body part's category",
          "[equipment-menus]") {
  FakeHost host;
  host.counts[4] = 4;
  host.listed[Index(kArmor)] = {4, 2, 1, 3};
  host.Wear(1, 3);
  host.SetCategory(3, 2);
  host.SetCategory(0, 2);
  host.Wear(0, 4);
  host.SetCategory(2, 5);
  inv::ArmorMenuState state{.body_part = 3};
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  CHECK(state.step == 1);
  CHECK(host.calls ==
        Calls{"count 4", "format 2 1 0", "format 2 3 1", "rows 2"});
  CHECK(host.choice_flags ==
        std::vector{ChoiceFlags(kArmor, 1), ChoiceFlags(kArmor, 3)});

  FakeHost arms;
  arms.counts[4] = 1;
  arms.listed[Index(kArmor)] = {1};
  arms.SetCategory(0, 5);
  inv::ArmorMenuState left{.body_part = 2};
  CHECK(inv::UpdateArmorMenu(left, arms, 0) == 0);
  CHECK(arms.choice_flags == std::vector{1, ChoiceFlags(kArmor, 0)});
}

TEST_CASE("Armor menu moves the chosen armor onto the body part",
          "[equipment-menus]") {
  FakeHost host;
  host.Wear(1, 3);
  host.highlighted_item = host.Item(kArmor, 1);
  host.selected_choice = 1;
  host.AfterInput(kArmor, 4);
  inv::ArmorMenuState state{.step = 1, .body_part = 3};
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 0 2", "choices 1"}, Closing(true)),
                           {"equip armor 2 3"}));
  CHECK(state.step == 2);
  host.calls.clear();
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 2);
  CHECK(host.calls.empty());
}

TEST_CASE("Armor menu none row empties the body part", "[equipment-menus]") {
  FakeHost host;
  host.Wear(1, 5);
  host.selected_choice = 0;
  inv::ArmorMenuState state{.step = 1, .body_part = 5};
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  CHECK(host.calls == Join(Join({"preview 0 0", "choices 1"}, Closing(true)),
                           {"equip armor 4 -1"}));
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 1);
}

TEST_CASE("Armor menu refuses body parts outside one to seven",
          "[equipment-menus]") {
  FakeHost host;
  inv::ArmorMenuState state{.step = 3, .body_part = 2};
  for (const std::int32_t part : {8, -1, 256}) {
    CHECK_FALSE(inv::UpdateArmorMenu(state, host, part).has_value());
  }
  CHECK(state.step == 3);
  CHECK(state.body_part == 2);
  CHECK(host.calls.empty());
}

TEST_CASE("Armor menu refuses a stale body part or armor slot",
          "[equipment-menus]") {
  FakeHost host;
  inv::ArmorMenuState unset{};
  CHECK_FALSE(inv::UpdateArmorMenu(unset, host, 0).has_value());
  FakeHost chosen;
  chosen.selected_choice = 0;
  inv::ArmorMenuState stale{.step = 1, .body_part = 9};
  CHECK_FALSE(inv::UpdateArmorMenu(stale, chosen, 0).has_value());
  chosen.selected_choice = 1;
  chosen.AfterInput(kArmor, 17);
  inv::ArmorMenuState worn{.step = 1, .body_part = 1};
  CHECK_FALSE(inv::UpdateArmorMenu(worn, chosen, 0).has_value());
  CHECK_FALSE(Called(chosen, "clear 40"));
}

TEST_CASE("Armor menu opens on body part seven", "[equipment-menus]") {
  inv::ArmorMenuState state{.step = 3, .body_part = 2};
  FakeHost accessory;
  accessory.listed[Index(kArmor)] = {1};
  accessory.Wear(0, inv::kAccessoryLimb);
  CHECK(inv::UpdateArmorMenu(state, accessory, 7) == 0);
  CHECK(accessory.calls.front() == "preview 0 1");
}

TEST_CASE("Armor menu back closes the bars without equipping",
          "[equipment-menus]") {
  FakeHost host;
  host.Wear(1, 3);
  host.selected_choice = kListQuit;
  inv::ArmorMenuState state{.step = 1, .body_part = 3};
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  CHECK(host.calls == Join({"preview 0 0", "choices 1"}, Closing(true)));
  CHECK(host.ArmorLimb(1) == 3);
  host.rows_idle = false;
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  host.rows_idle = true;
  CHECK(inv::UpdateArmorMenu(state, host, 0) == -2);
}

TEST_CASE("Armor menu reopens on another body part", "[equipment-menus]") {
  FakeHost host;
  host.listed[Index(kArmor)] = {1, 2};
  host.Wear(0, 3);
  host.Wear(1, 5);
  host.selected_choice = kListBack;
  inv::ArmorMenuState state{};
  CHECK(inv::UpdateArmorMenu(state, host, 3) == 0);
  state.step = 1;
  CHECK(inv::UpdateArmorMenu(state, host, 0) == 0);
  CHECK(inv::UpdateArmorMenu(state, host, 0) == -1);
  host.calls.clear();
  CHECK(inv::UpdateArmorMenu(state, host, 5) == 0);
  CHECK(state.body_part == 5);
  CHECK(state.step == 0);
  CHECK(host.calls.front() == "preview 0 2");
}

// ---------------------------------------------------------------------------
// F02634 _dispatchEquipMenu

std::vector<std::pair<int, int>> handledCalls;

template <int Menu>
int Record(int argument) {
  handledCalls.emplace_back(Menu, argument);
  return (Menu * 100) + argument;
}

constexpr inv::EquipmentMenuHandlers kRecorders{
    Record<0>,
    Record<1>,
    Record<2>,
    Record<3>,
};

TEST_CASE("Dispatch opens the weapon and shield menus on rows 1 and 2",
          "[equipment-menus]") {
  handledCalls.clear();
  std::uint8_t current = 3;
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 1) == 101);
  CHECK(current == 1);
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 2) == 202);
  CHECK(current == 2);
  CHECK(handledCalls == std::vector<std::pair<int, int>>{{1, 1}, {2, 2}});
}

TEST_CASE("Dispatch opens the armor menu on parts 1 to 5 for rows 3 to 7",
          "[equipment-menus]") {
  for (int row = 3; row <= 7; ++row) {
    handledCalls.clear();
    std::uint8_t current = 1;
    CHECK(inv::DispatchEquipmentMenu(current, kRecorders, row) == row - 2);
    CHECK(current == 0);
    CHECK(handledCalls == std::vector<std::pair<int, int>>{{0, row - 2}});
  }
}

TEST_CASE("Dispatch opens the accessory menu on row 8", "[equipment-menus]") {
  handledCalls.clear();
  std::uint8_t current = 0;
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 8) == 308);
  CHECK(current == 3);
  CHECK(handledCalls == std::vector<std::pair<int, int>>{{3, 8}});
}

TEST_CASE("Dispatch row 0 updates the open menu", "[equipment-menus]") {
  handledCalls.clear();
  std::uint8_t current = 2;
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 0) == 200);
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 0) == 200);
  CHECK(current == 2);
  current = 0;
  CHECK(inv::DispatchEquipmentMenu(current, kRecorders, 0) == 0);
  CHECK(handledCalls ==
        std::vector<std::pair<int, int>>{{2, 0}, {2, 0}, {0, 0}});
}

TEST_CASE("Dispatch calls whichever handler the table binds",
          "[equipment-menus]") {
  handledCalls.clear();
  constexpr inv::EquipmentMenuHandlers kReversed{Record<3>, Record<2>,
                                                 Record<1>, Record<0>};
  std::uint8_t current = 0;
  CHECK(inv::DispatchEquipmentMenu(current, kReversed, 1) == 201);
  CHECK(inv::DispatchEquipmentMenu(current, kReversed, 8) == 8);
  CHECK(inv::DispatchEquipmentMenu(current, kReversed, 4) == 302);
  CHECK(current == 0);
  CHECK(handledCalls ==
        std::vector<std::pair<int, int>>{{2, 1}, {0, 8}, {3, 2}});
}

TEST_CASE("Dispatch refuses rows outside the menu and unbound handlers",
          "[equipment-menus]") {
  handledCalls.clear();
  std::uint8_t current = 2;
  CHECK_FALSE(inv::DispatchEquipmentMenu(current, kRecorders, -1));
  CHECK_FALSE(inv::DispatchEquipmentMenu(current, kRecorders, 9));
  CHECK(current == 2);
  constexpr inv::EquipmentMenuHandlers kUnbound{Record<0>, nullptr, Record<2>,
                                                Record<3>};
  CHECK_FALSE(inv::DispatchEquipmentMenu(current, kUnbound, 1));
  CHECK(current == 2);
  current = 7;
  CHECK_FALSE(inv::DispatchEquipmentMenu(current, kRecorders, 0));
  CHECK(current == 7);
  CHECK(handledCalls.empty());
}

// ---------------------------------------------------------------------------
// F02635 _equipMenu

[[nodiscard]] Calls NoneTexts() {
  Calls calls;
  for (int row = 0; row < 8; ++row) {
    calls.push_back("text " + std::to_string(row) + " 300 310");
  }
  return calls;
}

TEST_CASE("Equipment menu initializer clears the rows and lights icon 1",
          "[equipment-menus]") {
  FakeHost host;
  inv::EquipmentMenuState state{.selected_row = 4, .step = 5};
  CHECK(inv::UpdateEquipmentMenu(state, host, 1) == 0);
  CHECK(state.step == 0);
  CHECK(state.selected_row == 4);
  CHECK(host.calls == Calls{"clear 40", "icon 1"});
}

TEST_CASE("Equipment menu shows the title then builds the top rows",
          "[equipment-menus]") {
  FakeHost host;
  host.highlighted_row = 3;
  inv::EquipmentMenuState state{};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(state.step == 2);
  CHECK(host.calls ==
        Join(Join({"item 31 320 18 126 8 53", "icon 1"}, NoneTexts()),
             {"top rows 102708", "item 31 180 18 140 8 403"}));
  REQUIRE(host.items.size() == 2);
  CHECK(host.items[0].state == fw::RowState::kSlideX);
  CHECK(host.items[0].target0 == 180);
  CHECK(host.items[0].selected == 1);
  CHECK(host.items[1].selected == 1);
  for (std::size_t row = 0; row < inv::kEquipmentTopRows; ++row) {
    CHECK(host.top_flags.at(row) == kTopRowTypes.at(row) << kRowTypeShift);
  }
}

TEST_CASE("Equipment menu top rows follow exclusive native placement",
          "[equipment-menus]") {
  FakeHost host;
  host.SetEquipped(kWeapons, 5);
  host.SetEquipped(kWeapons, 2);
  host.SetEquipped(kShields, 4);
  host.Wear(9, 1);
  host.Wear(3, 1);
  host.Wear(6, 5);
  host.Wear(7, inv::kAccessoryLimb);
  host.Wear(8, 6);
  inv::EquipmentMenuState state{.step = 1};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls ==
        Join(Join({"icon 1"}, NoneTexts()),
             {"format 0 2 0", "format 1 4 1", "format 2 3 2", "format 2 6 6",
              "format 2 7 7", "top rows 102708", "item 31 180 18 140 8 400"}));
  const std::array expected{FormatFlags(kWeapons, 2) | (0x78 << kRowTypeShift),
                            FormatFlags(kShields, 4) | (0x79 << kRowTypeShift),
                            FormatFlags(kArmor, 3) | (0x69 << kRowTypeShift),
                            0x6A << kRowTypeShift,
                            0x68 << kRowTypeShift,
                            0x6D << kRowTypeShift,
                            FormatFlags(kArmor, 6) | (0x6B << kRowTypeShift),
                            FormatFlags(kArmor, 7) | (0x7A << kRowTypeShift)};
  CHECK(host.top_flags == expected);
  CHECK_FALSE(host.IsEquipped(kWeapons, 5));
  CHECK(host.ArmorLimb(9) == 0);
}

TEST_CASE("Equipment menu waits for idle rows before the title and rows",
          "[equipment-menus]") {
  FakeHost host;
  host.rows_idle = false;
  for (const std::uint8_t step : {std::uint8_t{0}, std::uint8_t{1}}) {
    inv::EquipmentMenuState state{.step = step};
    CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
    CHECK(state.step == step);
  }
  CHECK(host.calls.empty());
}

TEST_CASE("Equipment menu opens the chosen slot menu through dispatch",
          "[equipment-menus]") {
  FakeHost host;
  host.selected_row = 1;
  inv::EquipmentMenuState state{.step = 2};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls == Calls{"start 11"});
  CHECK(state.selected_row == 2);
  CHECK(state.step == 4);
  host.calls.clear();
  host.rows_idle = false;
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls.empty());
  host.rows_idle = true;
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls == Calls{"preview state 1", "continue 11", "icons 0",
                            "status 0", "dispatch 2"});
  CHECK(state.step == 5);
}

TEST_CASE("Equipment menu returns to the top after a slot menu closes",
          "[equipment-menus]") {
  FakeHost host;
  inv::EquipmentMenuState state{.selected_row = 3, .step = 5};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls == Calls{"dispatch 0"});
  CHECK(state.step == 5);
  for (const std::int32_t result : {-1, 3}) {
    host.calls.clear();
    host.dispatch_result = result;
    state.step = 5;
    CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
    CHECK(host.calls == Calls{"dispatch 0", "preview state 0", "icons 1",
                              "icon 2", "status 1"});
    CHECK(state.selected_row == result);
    CHECK(state.step == 0);
  }
}

TEST_CASE("Equipment menu quits at once when a slot menu quits",
          "[equipment-menus]") {
  FakeHost host;
  host.dispatch_result = -2;
  inv::EquipmentMenuState state{.step = 5};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(state.step == 3);
  host.rows_idle = false;
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == -2);
  CHECK(host.calls == Calls{"dispatch 0"});
}

TEST_CASE("Equipment menu back and quit light the header icons",
          "[equipment-menus]") {
  for (const auto [row, result] :
       {std::pair{kListBack, -1}, std::pair{kListQuit, -2}}) {
    FakeHost host;
    host.selected_row = row;
    inv::EquipmentMenuState state{.step = 2};
    CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
    CHECK(host.calls == Calls{"icon " + std::to_string(-result), "clear 40"});
    CHECK(state.step == 3);
    host.rows_idle = false;
    CHECK(inv::UpdateEquipmentMenu(state, host, 0) == (result == -2 ? -2 : 0));
    host.rows_idle = true;
    CHECK(inv::UpdateEquipmentMenu(state, host, 0) == result);
  }
}

TEST_CASE("Equipment menu shows the highlighted row's hint",
          "[equipment-menus]") {
  FakeHost host;
  host.highlighted_row = 5;
  inv::EquipmentMenuState state{.step = 2};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls == Calls{"item 31 180 18 140 8 405"});
  REQUIRE(host.items.size() == 1);
  CHECK(host.items[0].selected == 1);
  CHECK(state.step == 2);
  CHECK(state.selected_row == 0);
}

TEST_CASE("Equipment menu plays the invalid sound for Square",
          "[equipment-menus]") {
  FakeHost host;
  host.square = true;
  inv::EquipmentMenuState state{.step = 2};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls == Calls{"invalid", "item 31 180 18 140 8 400"});
  host.calls.clear();
  host.square = false;
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK_FALSE(Called(host, "invalid"));
}

TEST_CASE("Equipment menu refuses rows outside the menu", "[equipment-menus]") {
  FakeHost selected;
  selected.selected_row = 8;
  inv::EquipmentMenuState state{.selected_row = 4, .step = 2};
  CHECK_FALSE(inv::UpdateEquipmentMenu(state, selected, 0).has_value());
  CHECK(state.selected_row == 4);
  CHECK(state.step == 2);
  CHECK(selected.calls.empty());

  for (const std::int32_t row : {-1, 8}) {
    FakeHost highlighted;
    highlighted.highlighted_row = row;
    CHECK_FALSE(inv::UpdateEquipmentMenu(state, highlighted, 0).has_value());
    CHECK(highlighted.items.empty());
  }
}

TEST_CASE("Equipment menu refuses hint and none texts past the menu",
          "[equipment-menus]") {
  inv::EquipmentMenuState state{.selected_row = 4, .step = 2};
  FakeHost hint;
  hint.menu_text[12] = inv::kEquipmentMenuTextEntries;
  CHECK_FALSE(inv::UpdateEquipmentMenu(state, hint, 0).has_value());
  CHECK(hint.items.empty());

  FakeHost none;
  none.menu_text[21] = inv::kEquipmentMenuTextEntries;
  inv::EquipmentMenuState building{.step = 1};
  CHECK_FALSE(inv::UpdateEquipmentMenu(building, none, 0).has_value());
  CHECK(building.step == 1);
  CHECK(none.calls.empty());
}

TEST_CASE("Equipment menu stays idle for an unknown step",
          "[equipment-menus]") {
  FakeHost host;
  inv::EquipmentMenuState state{.selected_row = 2, .step = 6};
  CHECK(inv::UpdateEquipmentMenu(state, host, 0) == 0);
  CHECK(host.calls.empty());
  CHECK(state.step == 6);
}

// ---------------------------------------------------------------------------
// Live entries through real input, native inventory ownership and menu rows.

namespace detail = equipment_detail_tests;
namespace dialogs = container_dialog_live_tests;
using Entry = int (*)(int);

// MENU3.PRG's list and preview globals the menus write; restored after each
// run (constructed before the fixture loads _menuText).
struct MenuGlobals {
  detail::ValueRestore<std::uint8_t> step{VS::Menu::Inventory::equipListStep};
  detail::ValueRestore<int> selected{VS::Menu::Inventory::selectedItemRow};
  detail::ValueRestore<std::int32_t> count{VS::Menu::Inventory::menuRowCount};
  detail::ValueRestore<std::int32_t> first{VS::Menu::Inventory::itemsFirstRow};
  detail::ValueRestore<std::optional<item::ItemHandle>> equipped{
      VS::Menu::Inventory::equippedItem};
  detail::ValueRestore<std::vector<std::optional<item::ItemHandle>>> choices{
      VS::Menu::Inventory::equipmentChoices};
  detail::ValueRestore<fw::ItemText*> items{VS::Menu::Inventory::itemsText};
  detail::ValueRestore<std::uint8_t> load{VS::Content::objectDataLoadStep};
  detail::ArrayRestore<std::uint16_t, std::size(VS::Menu::Inventory::menuText)>
      text{VS::Menu::Inventory::menuText};
  detail::ArrayRestore<std::uint8_t, VS::Menu::Framework::kWeaponHandCategories>
      hands{VS::Menu::Framework::BladeCategoryHands().data()};

  MenuGlobals() {
    VS::Menu::Inventory::itemsText = nullptr;
    VS::Menu::Inventory::equipListStep = 0;
    VS::Menu::Inventory::equippedItem.reset();
    VS::Menu::Inventory::equipmentChoices.clear();
    std::ranges::fill(VS::Menu::Framework::BladeCategoryHands(),
                      std::uint8_t{0});
    VS::Menu::Framework::EndProgramState(
        VS::Menu::Framework::MenuProgram::kMenu3);
  }
  ~MenuGlobals() {
    VS::Menu::Framework::EndProgramState(
        VS::Menu::Framework::MenuProgram::kMenu3);
  }
  MenuGlobals(const MenuGlobals&) = delete;
  MenuGlobals& operator=(const MenuGlobals&) = delete;
};

struct MenusFixture : MenuGlobals, dialogs::EquippedFixture {
  static void AddArmor(item::InventoryState& state, std::uint16_t slot,
                       std::uint16_t id, std::uint8_t category,
                       std::uint8_t limb) {
    auto armor = test::InventoryArmor(id);
    armor.model = 0;
    armor.category = category;
    armor.durability = {.dp = 50, .max_dp = 100};
    armor.attributes = {.strength = 2};
    armor.material = "material.wood";
    armor.worn_limb = limb;
    state.armor.push_back({slot, std::move(armor)});
  }
  // A shield, two arm armors (one worn on part 1) and two accessories (one
  // worn), besides the fixture's spare weapon.
  void AddEquipment() {
    AddShield();
    auto state = item::LiveInventory().State();
    state.armor.clear();
    AddArmor(state, 0, 143, 5, 0);
    AddArmor(state, 3, 144, 5, 1);
    AddArmor(state, 5, 223, inv::kAccessoryLimb, 0);
    AddArmor(state, 9, 224, inv::kAccessoryLimb, inv::kAccessoryLimb);
    state.armor[2].item.attributes = {70000, -500, 300};
    state.order.armor = {3, 0, 9, 5};
    item::ReplaceLiveInventory(
        test::InventoryValue(item::InventoryModel::FromState(
            test::InventoryCatalog(), item::kCarriedPolicy, std::move(state))));
    auto& owner = item::LiveInventory();
    fw::SessionShownItems().Show(owner);
    test::InventoryOk(item::LoadInventoryArmorStats(
        stats.limbs[0].armor,
        test::InventoryHandle(owner, item::InventoryTable::kArmor, 3), owner));
    test::InventoryOk(item::LoadInventoryAccessoryStats(
        stats.accessory,
        test::InventoryHandle(owner, item::InventoryTable::kArmor, 9), owner));
  }
};

struct RowSnapshot {
  std::uint8_t selected = 0;
  std::uint8_t icon = 0;
  std::uint8_t material = 0;
  bool terminated = false;
};

struct Snapshot {
  item::InventoryState inventory;
  item::WeaponLoadout weapon;
  item::ShieldLoadout shield;
  item::AccessorySpawnLoadout accessory;
  std::array<item::ArmorLoadout, item::kLimbCount> armor{};
  std::optional<item::ItemHandle> highlighted;
  std::array<RowSnapshot, inv::kEquipmentVisibleRows> rows{};
  std::uint16_t detail_item = 0;
  std::uint8_t pages = 0;
  std::int32_t primary_strength = 0;
  bool choices_open = false;
  bool choices_owned = false;
  bool identities_valid = false;
};

[[nodiscard]] Snapshot Take(MenusFixture& fixture) {
  const auto& owner = item::LiveInventory();
  Snapshot snapshot;
  snapshot.inventory = owner.State();
  snapshot.weapon = fixture.stats.weapon;
  snapshot.shield = fixture.stats.shield;
  snapshot.accessory = fixture.stats.accessory;
  snapshot.highlighted = inv::equippedItem;
  const auto valid = [&owner](std::optional<item::ItemHandle> handle) {
    return !handle || owner.Check(*handle).has_value();
  };
  snapshot.identities_valid = valid(snapshot.weapon.inventory_item) &&
                              valid(snapshot.shield.inventory_item) &&
                              valid(snapshot.accessory.inventory_item) &&
                              valid(snapshot.highlighted);
  for (std::size_t limb = 0; limb < snapshot.armor.size(); ++limb) {
    snapshot.armor[limb] = fixture.stats.limbs[limb].armor;
    snapshot.identities_valid &= valid(snapshot.armor[limb].inventory_item);
  }
  for (std::size_t index = 0; index < snapshot.rows.size(); ++index) {
    const auto& row = fixture.rows[inv::kEquipmentFirstRow + index];
    const auto bytes = fw::MenuRowText(fw::SessionState(), row);
    snapshot.rows[index] = {
        row.selected, row.row_icon, row.material,
        std::ranges::find(bytes, std::uint8_t{0xFF}) != bytes.end()};
  }
  const fw::EquipmentDetailsState& details = fw::SessionEquipmentDetails();
  snapshot.detail_item = details.item;
  snapshot.pages = details.enabled_pages;
  snapshot.primary_strength = details.primary[0];
  snapshot.choices_open = inv::itemsText != nullptr;
  snapshot.choices_owned =
      !snapshot.choices_open ||
      VS::Core::Memory::LivePayloadContaining(inv::itemsText).has_value();
  return snapshot;
}

struct MenuRun {
  std::vector<int> results;
  std::vector<Snapshot> snapshots;
};

// One menu entry driven through real frames and input.
class Script {
 public:
  Script(MenusFixture& fixture, Entry entry)
      : fixture_(fixture), entry_(entry) {}
  void Open(int argument) { run_.results.push_back(entry_(argument)); }
  void Press(std::uint32_t buttons) {
    run_.results.push_back(fixture_.Frame(entry_, buttons));
  }
  void Wait(int frames = dialogs::kDialogFrames) {
    for (int frame = 0; frame < frames; ++frame) {
      Press(0);
    }
  }
  void Snap() { run_.snapshots.push_back(Take(fixture_)); }
  [[nodiscard]] MenuRun Result() const { return run_; }

 private:
  MenusFixture& fixture_;
  Entry entry_;
  MenuRun run_;
};

template <typename Setup, typename Steps>
[[nodiscard]] MenuRun Play(Entry entry, Setup setup, Steps steps) {
  MenusFixture fixture;
  detail::ValueRestore<std::uint8_t> saved_categories{
      VS::Menu::Inventory::itemCategoryIconsEnabled};
  detail::ValueRestore<std::uint8_t> saved_command{
      VS::Menu::Inventory::statusCommandState};
  detail::ValueRestore<std::optional<item::ItemHandle>> saved_equipped{
      VS::Menu::Inventory::equippedItem};
  detail::ValueRestore<int> saved_selected{
      VS::Menu::Inventory::selectedItemRow};
  detail::ValueRestore<std::int32_t> saved_row_count{
      VS::Menu::Inventory::menuRowCount};
  detail::ArrayRestore<char*, std::size(VS::Battle::limbNames)>
      saved_limb_names{VS::Battle::limbNames.data()};
  VS::Menu::Inventory::itemCategoryIconsEnabled = 0;
  VS::Menu::Inventory::statusCommandState = 0;
  VS::Menu::Inventory::equippedItem.reset();
  VS::Menu::Inventory::selectedItemRow = 0;
  VS::Menu::Inventory::menuRowCount = 0;
  std::ranges::fill(VS::Battle::limbNames, nullptr);
  setup(fixture);
  Script script(fixture, entry);
  steps(script);
  return script.Result();
}

[[nodiscard]] bool Returned(const MenuRun& run, int result) {
  return std::ranges::find(run.results, result) != run.results.end();
}

void CheckSelectedRow(const RowSnapshot& row, std::uint8_t icon) {
  CHECK(row.selected == 1);
  CHECK(row.icon == icon);
  CHECK(row.material == 1);
  CHECK(row.terminated);
}

void CheckSelectedChoice(const Snapshot& snapshot, item::InventoryTable table,
                         std::uint16_t slot, std::uint8_t icon,
                         std::int32_t strength) {
  if (!snapshot.highlighted) FAIL("menu did not highlight a native item");
  CHECK(snapshot.highlighted->table == table);
  CHECK(snapshot.highlighted->slot == slot);
  CHECK(snapshot.detail_item == slot + 1);
  CHECK(snapshot.pages == 7);
  CheckSelectedRow(snapshot.rows[1], icon);
  CHECK(snapshot.primary_strength == strength);
}

void CheckChoiceRun(const MenuRun& live, item::InventoryTable table,
                    std::uint16_t slot, std::uint8_t icon,
                    std::int32_t strength) {
  if (live.snapshots.size() != 5) FAIL("incomplete equipment-menu replay");
  const auto& opened = live.snapshots[0];
  const auto& cancelled = live.snapshots[1];
  const auto& selected = live.snapshots[2];
  const auto& equipped = live.snapshots[3];
  const auto& settled = live.snapshots[4];
  CHECK(opened.inventory == cancelled.inventory);
  CHECK(cancelled.inventory == selected.inventory);
  CHECK(equipped.inventory == settled.inventory);
  CHECK((opened.choices_open && !cancelled.choices_open &&
         selected.choices_open && !equipped.choices_open));
  CHECK(opened.rows[0].selected == 1);
  for (const auto& snapshot : live.snapshots) {
    CHECK((snapshot.identities_valid && snapshot.choices_owned));
  }
  CheckSelectedChoice(selected, table, slot, icon, strength);
}

// Opens a slot menu, backs out, reopens it and chooses the second row.
void BackThenChoose(Script& script, int argument) {
  script.Open(argument);
  script.Wait();
  script.Snap();
  script.Press(VS::Input::Cross);
  script.Wait();
  script.Snap();
  script.Open(argument);
  script.Wait();
  script.Press(VS::Input::Down);
  script.Press(0);
  script.Snap();
  script.Press(VS::Input::Circle);
  script.Snap();
  script.Wait();
  script.Snap();
}

void AddEquipment(MenusFixture& fixture) { fixture.AddEquipment(); }

TEST_CASE("Live accessory menu reopens and equips the selected native instance",
          "[equipment-menus-live]") {
  const auto steps = [](Script& script) { BackThenChoose(script, 1); };
  const MenuRun live = Play(inv::UpdateLiveAccessoryMenu, AddEquipment, steps);
  CheckChoiceRun(live, item::InventoryTable::kArmor, 5, 21, 70000);
  CHECK(live.snapshots.at(4).accessory.inventory_item ==
        live.snapshots.at(2).highlighted);
  CHECK(live.snapshots.at(4).accessory.current_strength == 70000);
  CHECK(live.snapshots.at(4).accessory.current_intelligence == -500);
  CHECK(live.snapshots.at(4).inventory.armor.at(2).item.worn_limb == 7);
  CHECK(live.snapshots.at(4).inventory.armor.at(3).item.worn_limb == 0);
  CHECK(Returned(live, -1));
  CHECK(Returned(live, 2));
}

TEST_CASE("Live weapon menu equips native identity and releases a held shield",
          "[equipment-menus-live]") {
  // A two-handed blade with a shield held: equipping drops the shield.
  const auto setup = [](MenusFixture& fixture) {
    fixture.AddEquipment();
    auto& owner = item::LiveInventory();
    const auto shield =
        test::InventoryHandle(owner, item::InventoryTable::kShield);
    test::InventoryOk(
        item::LoadInventoryShieldStats(fixture.stats.shield, shield, owner));
    test::InventoryOk(owner.SetEquipped(shield, true));
    VS::Menu::Framework::BladeCategoryHands()[0] = 1;
  };
  const auto steps = [](Script& script) { BackThenChoose(script, 1); };
  const MenuRun live = Play(inv::UpdateLiveWeaponMenu, setup, steps);
  CheckChoiceRun(live, item::InventoryTable::kWeapon, 0, 1,
                 detail::kBladeStrength + detail::kGripStrength);
  CHECK(live.snapshots.at(4).weapon.inventory_item ==
        live.snapshots.at(2).highlighted);
  CHECK(live.snapshots.at(4).weapon.attributes.current_strength ==
        detail::kBladeStrength + detail::kGripStrength);
  CHECK(live.snapshots.at(4).weapon.current_dp == detail::kCurrentDp);
  CHECK(live.snapshots.at(4).weapon.range.range == detail::kBladeRange);
  CHECK_FALSE(live.snapshots.at(4).shield.inventory_item.has_value());
  CHECK_FALSE(live.snapshots.at(4).inventory.shields.at(0).item.equipped);
  CHECK(Returned(live, -1));
  CHECK(Returned(live, 2));
}

TEST_CASE("Live shield menu releases the native two-handed weapon",
          "[equipment-menus-live]") {
  // Ashley holds a two-handed blade: the shield frees its hand.
  const auto setup = [](MenusFixture& fixture) {
    fixture.AddEquipment();
    auto& owner = item::LiveInventory();
    const auto weapon =
        test::InventoryHandle(owner, item::InventoryTable::kWeapon);
    test::InventoryOk(
        item::LoadInventoryWeaponStats(fixture.stats.weapon, weapon, owner));
    test::InventoryOk(owner.SetEquipped(weapon, true));
    VS::Menu::Framework::BladeCategoryHands()[0] = 1;
  };
  const auto steps = [](Script& script) { BackThenChoose(script, 1); };
  const MenuRun live = Play(inv::UpdateLiveShieldMenu, setup, steps);
  CheckChoiceRun(live, item::InventoryTable::kShield, 0, 15, 0);
  CHECK(live.snapshots.at(4).shield.inventory_item ==
        live.snapshots.at(2).highlighted);
  CHECK(live.snapshots.at(4).shield.max_dp == detail::kMaxDp);
  CHECK(live.snapshots.at(4).shield.max_pp == detail::kMaxPp);
  CHECK_FALSE(live.snapshots.at(4).weapon.inventory_item.has_value());
  CHECK_FALSE(live.snapshots.at(4).inventory.weapons.at(0).item.equipped);
  CHECK(Returned(live, -1));
  CHECK(Returned(live, 2));
}

TEST_CASE("Live armor menu transfers native placement to the chosen armor",
          "[equipment-menus-live]") {
  const auto steps = [](Script& script) { BackThenChoose(script, 1); };
  const MenuRun live = Play(inv::UpdateLiveArmorMenu, AddEquipment, steps);
  CheckChoiceRun(live, item::InventoryTable::kArmor, 0, 19, 2);
  CHECK(live.snapshots.at(4).armor[0].inventory_item ==
        live.snapshots.at(2).highlighted);
  CHECK(live.snapshots.at(4).armor[0].attributes.current_strength == 2);
  CHECK(live.snapshots.at(4).armor[0].current_dp == 50);
  CHECK(live.snapshots.at(4).inventory.armor.at(0).item.worn_limb == 1);
  CHECK(live.snapshots.at(4).inventory.armor.at(1).item.worn_limb == 0);
  CHECK(Returned(live, -1));
  CHECK(Returned(live, 2));
}

TEST_CASE("Live dispatch retains native equipment across successive slot menus",
          "[equipment-menus-live]") {
  const auto steps = [](Script& script) {
    for (const int row : {2, 8, 4, 1}) {
      script.Open(row);
      script.Wait();
      script.Snap();
      script.Press(VS::Input::Down);
      script.Press(0);
      script.Press(VS::Input::Circle);
      script.Wait();
      script.Snap();
    }
  };
  const MenuRun live =
      Play(inv::DispatchLiveEquipmentMenu, AddEquipment, steps);
  REQUIRE(live.snapshots.size() == 8);
  CHECK(live.snapshots.at(1).shield.inventory_item.has_value());
  CHECK(live.snapshots.at(3).accessory.inventory_item.has_value());
  CHECK(live.snapshots.at(5).armor[1].inventory_item.has_value());
  CHECK(live.snapshots.at(7).weapon.inventory_item.has_value());
  CHECK(live.snapshots.at(7).inventory.armor.at(0).item.worn_limb == 2);
  for (const auto& snapshot : live.snapshots) {
    CHECK((snapshot.identities_valid && snapshot.choices_owned));
  }
  CHECK(Returned(live, 2));
}

void EquipWeaponThenCancelArmor(Script& script) {
  script.Open(1);
  script.Wait();
  script.Snap();
  // The weapon row opens the weapon menu; the spare weapon is chosen.
  script.Press(VS::Input::Circle);
  script.Wait();
  script.Snap();
  script.Press(VS::Input::Down);
  script.Press(0);
  script.Press(VS::Input::Circle);
  script.Wait();
  script.Snap();
  // The first armor row opens part 1's list, which is backed out of.
  script.Press(VS::Input::Down);
  script.Press(0);
  script.Press(VS::Input::Down);
  script.Press(0);
  script.Press(VS::Input::Circle);
  script.Wait();
  script.Snap();
  script.Press(VS::Input::Cross);
  script.Wait();
  script.Snap();
  script.Press(VS::Input::Square);
  script.Press(VS::Input::Cross);
  script.Wait();
  script.Snap();
}

TEST_CASE("Live equipment menu preserves native equipment when backing out",
          "[equipment-menus-live]") {
  const MenuRun live = Play(inv::UpdateLiveEquipmentMenu, AddEquipment,
                            EquipWeaponThenCancelArmor);
  REQUIRE(live.snapshots.size() == 6);
  CHECK(live.snapshots.at(0).inventory == live.snapshots.at(1).inventory);
  CHECK(live.snapshots.at(2).weapon.inventory_item.has_value());
  CHECK(live.snapshots.at(2).inventory == live.snapshots.at(5).inventory);
  CHECK(live.snapshots.at(2).weapon.inventory_item ==
        live.snapshots.at(5).weapon.inventory_item);
  for (const auto& snapshot : live.snapshots) {
    CHECK((snapshot.identities_valid && snapshot.choices_owned));
  }
  CHECK(Returned(live, -1));
}

TEST_CASE("Live equipment top rows pad full native names across re-entry",
          "[equipment-menus-live]") {
  MenusFixture fixture;
  fixture.AddEquipment();
  auto& owner = item::LiveInventory();
  const auto weapon =
      test::InventoryHandle(owner, item::InventoryTable::kWeapon);
  test::InventoryOk(owner.SetEquipped(weapon, true));
  const auto refusals = inv::LiveEquipmentMenusRefusalCount();
  for (const char glyph : {'\x21', '\x22'}) {
    item::ItemName name{};
    name.fill(glyph);
    test::InventoryOk(owner.Rename(weapon, name));
    test::InventoryOk(
        item::LoadInventoryWeaponStats(fixture.stats.weapon, weapon, owner));
    REQUIRE(inv::UpdateLiveEquipmentMenu(1) == 0);
    fixture.RunFrames(inv::UpdateLiveEquipmentMenu);
    const auto stored = fixture.FirstItem();
    CHECK(std::equal(name.begin(), name.end(), stored.name.begin()));
    CHECK(std::ranges::all_of(
        std::span(stored.name).subspan(item::kNameBytes),
        [](std::uint8_t byte) { return byte == VS::Render::kTextTerminator; }));
    CHECK(fixture.stats.weapon.inventory_item == weapon);
    fixture.Frame(inv::UpdateLiveEquipmentMenu, VS::Input::Cross);
    CHECK(fixture.RunFrames(inv::UpdateLiveEquipmentMenu) ==
          inv::kEquipmentMenuBack);
  }
  CHECK(inv::LiveEquipmentMenusRefusalCount() == refusals);
}

TEST_CASE("Live handler table binds the four Live slot menus",
          "[equipment-menus-live]") {
  const inv::EquipmentMenuHandlers& handlers = inv::LiveEquipmentMenuHandlers();
  CHECK(handlers[0] == &inv::UpdateLiveArmorMenu);
  CHECK(handlers[1] == &inv::UpdateLiveWeaponMenu);
  CHECK(handlers[2] == &inv::UpdateLiveShieldMenu);
  CHECK(handlers[3] == &inv::UpdateLiveAccessoryMenu);
}

TEST_CASE("Live equipment menus refuse invalid routes and reject foreign order",
          "[equipment-menus-live]") {
  MenusFixture fixture;
  fixture.AddEquipment();
  const std::uint64_t before = inv::LiveEquipmentMenusRefusalCount();
  const std::uint8_t pages = fw::SessionEquipmentDetails().enabled_pages;
  auto foreign = item::LiveInventory();
  const auto foreign_armor =
      test::InventoryHandle(foreign, item::InventoryTable::kArmor);
  const auto original_order = item::LiveInventory().State().order;
  CHECK_FALSE(
      item::LiveInventory()
          .SetOrder(item::InventoryTable::kArmor, std::array{foreign_armor})
          .has_value());
  CHECK(item::LiveInventory().State().order == original_order);
  CHECK(inv::UpdateLiveArmorMenu(8) == 0);
  CHECK(inv::DispatchLiveEquipmentMenu(9) == 0);
  CHECK(inv::DispatchLiveEquipmentMenu(-1) == 0);
  CHECK(inv::LiveEquipmentMenusRefusalCount() == before + 3);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == pages);
}

TEST_CASE("Live equipment choices refuse another owner's highlighted handle",
          "[equipment-menus-live]") {
  MenusFixture fixture;
  fixture.AddEquipment();
  REQUIRE(inv::UpdateLiveWeaponMenu(1) == 0);
  fixture.RunFrames(inv::UpdateLiveWeaponMenu);
  const auto foreign = item::LiveInventory();
  inv::equippedItem =
      test::InventoryHandle(foreign, item::InventoryTable::kWeapon);
  const auto previous = item::LiveInventory().State();
  const auto refusals = inv::LiveEquipmentMenusRefusalCount();
  CHECK(fixture.Frame(inv::UpdateLiveWeaponMenu) == 0);
  CHECK(inv::LiveEquipmentMenusRefusalCount() == refusals + 1);
  CHECK(item::LiveInventory().State() == previous);
  CHECK(inv::itemsText != nullptr);
  inv::equippedItem = test::InventoryHandle(item::LiveInventory(),
                                            item::InventoryTable::kWeapon);
  fixture.Frame(inv::UpdateLiveWeaponMenu, VS::Input::Cross);
}

TEST_CASE("Live equipment menu reset forgets the open slot menu",
          "[equipment-menus-live]") {
  MenusFixture fixture;
  fixture.AddEquipment();
  CHECK(inv::DispatchLiveEquipmentMenu(2) == 0);
  std::uint64_t before = inv::LiveEquipmentMenusRefusalCount();
  CHECK(inv::DispatchLiveEquipmentMenu(0) == 0);
  CHECK(inv::LiveEquipmentMenusRefusalCount() == before);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenu3);
  before = inv::LiveEquipmentMenusRefusalCount();
  // The reset menu is the armor menu with no body part chosen yet.
  CHECK(inv::DispatchLiveEquipmentMenu(0) == 0);
  CHECK(inv::LiveEquipmentMenusRefusalCount() == before + 1);
}
}  // namespace
