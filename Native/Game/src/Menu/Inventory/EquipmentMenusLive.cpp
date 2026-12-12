// Hand-maintained (tools/port/owned.csv).
// Live binding for the equipment menu (EquipmentMenus.cpp): Ashley's
// inventory, MENU3.PRG's globals, the menu rows, the equipment stat panels,
// the choice list and Ashley's equipment.
#include "Menu/Inventory/EquipmentMenusLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Core/Log.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentMenus.hpp"
#include "Menu/Inventory/EquipmentRowsLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Sounds.hpp"

namespace VS::Menu::Inventory {
namespace {
using Framework::MenuRow;
using Framework::RowPlacement;

constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
// The description buffer each formatted row writes (ItemRowsLive.hpp).
constexpr std::size_t kRowBufferBytes = 96;
static_assert(std::size(VS::Menu::Inventory::menuText) ==
                  kEquipmentMenuTextEntries,
              "_menuText holds 472 halfwords");

std::uint64_t refusals = 0;
// decomp: the slot menus' statics (src/MENU/MENU3.PRG/16C.c:347-350, 507-511,
// 687-691, 864-867), _dispatchEquipMenu's currentEquipMenu
// (src/MENU/MENU3.PRG/16C.c:1028) and _equipMenu's selectedRow and state
// (src/MENU/MENU3.PRG/16C.c:30), MENU3.PRG program state.
struct SlotMenus {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu3};
  AccessoryMenuState accessory;
  WeaponMenuState weapon;
  ShieldMenuState shield;
  ArmorMenuState armor;
  std::uint8_t current = 0;
  EquipmentMenuState equipment;
};

[[nodiscard]] SlotMenus& Menus() {
  return Framework::ProgramState<SlotMenus>();
}

// decomp: _dispatchEquipMenu's equipMenuHandlers
// (src/MENU/MENU3.PRG/16C.c:1025).
constexpr EquipmentMenuHandlers kLiveHandlers{
    UpdateLiveArmorMenu,
    UpdateLiveWeaponMenu,
    UpdateLiveShieldMenu,
    UpdateLiveAccessoryMenu,
};

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.inventory", "equipment menus: {} (refusal {})",
                      reason, refusals);
  }
}

[[nodiscard]] int Resolve(std::optional<std::int32_t> result,
                          std::string_view reason) {
  if (!result) {
    Refuse(reason);
    return 0;
  }
  return *result;
}

// The record at a 0-based slot, or nullptr outside the table.
template <typename T, std::size_t N>
[[nodiscard]] T* Slot(std::array<T, N>& table, std::int32_t slot) {
  if (slot < 0 || static_cast<std::size_t>(slot) >= N) {
    return nullptr;
  }
  return &table[static_cast<std::size_t>(slot)];
}

[[nodiscard]] std::span<const std::uint8_t> IndexList(EquipmentTable table) {
  switch (table) {
    case EquipmentTable::kWeapons:
      return VS::Items::inventoryIndices.weapons;
    case EquipmentTable::kShields:
      return VS::Items::inventoryIndices.shields;
    case EquipmentTable::kArmor:
      return VS::Items::inventoryIndices.armor;
  }
  return {};
}

[[nodiscard]] std::size_t MenuTextIndex(std::uint16_t offset) {
  return std::min<std::size_t>(offset, kEquipmentMenuTextEntries - 1);
}

int DispatchOwnedEquipmentMenu(Framework::Context& framework, int row);

// The equipment menus on a screen's framework context.
class LiveEquipmentMenusHost final : public EquipmentMenusHost {
 public:
  explicit LiveEquipmentMenusHost(Framework::Context& framework)
      : framework_(framework) {}

  std::int32_t CountItems(std::int32_t category) override {
    return Items::Inventory::CountLiveItems(category, nullptr);
  }
  std::uint8_t ListedSlot(EquipmentTable table,
                          std::int32_t position) override {
    const auto list = IndexList(table);
    if (position < 0 || static_cast<std::size_t>(position) >= list.size()) {
      return 0;
    }
    return list[static_cast<std::size_t>(position)];
  }
  bool IsEquipped(EquipmentTable table, std::int32_t slot) override {
    if (table == EquipmentTable::kWeapons) {
      const auto* weapon = Slot(VS::Items::inventory.weapons, slot);
      return weapon != nullptr && weapon->is_equipped != 0;
    }
    const auto* shield = Slot(VS::Items::inventory.shields, slot);
    return table == EquipmentTable::kShields && shield != nullptr &&
           shield->is_equipped != 0;
  }
  void MarkEquipped(EquipmentTable table, std::int32_t slot) override {
    if (table == EquipmentTable::kWeapons) {
      if (auto* weapon = Slot(VS::Items::inventory.weapons, slot)) {
        weapon->is_equipped = 1;
      }
    } else if (table == EquipmentTable::kShields) {
      if (auto* shield = Slot(VS::Items::inventory.shields, slot)) {
        shield->is_equipped = 1;
      }
    }
  }
  std::uint8_t ArmorLimb(std::int32_t slot) override {
    const auto* armor = Slot(VS::Items::inventory.armor, slot);
    return armor != nullptr ? armor->limb : 0;
  }
  std::uint8_t ArmorCategory(std::int32_t slot) override {
    const auto* armor = Slot(VS::Items::inventory.armor, slot);
    return armor != nullptr ? static_cast<std::uint8_t>(armor->category) : 0;
  }
  void SetArmorLimb(std::int32_t slot, std::uint8_t limb) override {
    if (auto* armor = Slot(VS::Items::inventory.armor, slot)) {
      armor->limb = limb;
    }
  }
  std::uint8_t WeaponBlade(std::int32_t slot) override {
    const auto* weapon = Slot(VS::Items::inventory.weapons, slot);
    return weapon != nullptr ? weapon->blade : 0;
  }
  BladeModel Blade(std::int32_t slot) override {
    const auto* blade = Slot(VS::Items::inventory.blades, slot);
    if (blade == nullptr) {
      return {};
    }
    return {.category = static_cast<std::uint8_t>(blade->category),
            .model_id = static_cast<std::uint8_t>(blade->weapon_model_id),
            .material = static_cast<std::uint8_t>(blade->material)};
  }
  ShieldModel Shield(std::int32_t slot) override {
    const auto* shield = Slot(VS::Items::inventory.shields, slot);
    if (shield == nullptr) {
      return {};
    }
    return {.model_id = static_cast<std::uint8_t>(shield->base.weapon_model_id),
            .material = static_cast<std::uint8_t>(shield->base.material)};
  }
  std::optional<HeldBlade> HeldWeapon() override {
    const VS::Battle::Actor* actor = VS::Battle::characterState;
    if (actor == nullptr || actor->stats == nullptr) {
      return std::nullopt;
    }
    const auto& blade = actor->stats->weapon.blade;
    return HeldBlade{.id = blade.id,
                     .category = static_cast<std::uint8_t>(blade.category)};
  }
  bool IsTwoHanded(std::uint8_t category) override {
    if (category == 0 ||
        category > VS::Menu::Framework::kWeaponHandCategories) {
      return false;
    }
    return VS::Menu::Framework::BladeCategoryHands()[category - 1U] != 0;
  }

  bool RowsIdle() override { return Framework::AreMenuRowsIdle(framework_); }
  void SetRowText(std::int32_t row, std::uint16_t name,
                  std::uint16_t description) override {
    const auto texts = RowTexts(row);
    if (texts.empty()) {
      return;
    }
    texts[0] = MenuText(name);
    texts[1] = MenuText(description);
  }
  std::uint16_t MenuTextEntry(std::size_t index) override {
    if (index >= kEquipmentMenuTextEntries) {
      return kEquipmentMenuTextEntries;
    }
    return std::span(VS::Menu::Inventory::menuText)[index];
  }
  std::int32_t FormatRow(EquipmentTable table, std::int32_t slot,
                         std::int32_t row) override {
    const auto texts = RowTexts(row);
    if (texts.empty()) {
      return 0;
    }
    void* buffer = buffers_.at(static_cast<std::size_t>(row)).data();
    int flags = 0;
    switch (table) {
      case EquipmentTable::kWeapons:
        Framework::FormatLiveInventoryWeaponRow(
            Slot(VS::Items::inventory.weapons, slot), texts.data(), &flags,
            buffer);
        break;
      case EquipmentTable::kShields:
        Framework::FormatLiveInventoryShieldRow(
            Slot(VS::Items::inventory.shields, slot), texts.data(), &flags,
            buffer);
        break;
      case EquipmentTable::kArmor:
        Framework::FormatLiveInventoryArmorRow(
            Slot(VS::Items::inventory.armor, slot), texts.data(), &flags,
            buffer);
        break;
    }
    return flags;
  }
  void CreateChoiceRows(std::span<const std::int32_t> flags) override {
    std::array<int, kEquipmentChoiceRows> row_types{};
    const std::size_t count = std::min(flags.size(), row_types.size());
    std::copy_n(flags.begin(), count, row_types.begin());
    CreateOwnedEquipmentRows(framework_, static_cast<int>(count),
                             reinterpret_cast<std::uint16_t**>(text_.data()),
                             row_types.data());
  }
  void UpdateChoices(std::int32_t has_sfx) override {
    UpdateOwnedEquipmentChoices(framework_, has_sfx);
  }
  std::int32_t SelectedChoice() override { return LiveSelectedEquipmentRow(); }
  std::uint8_t HighlightedItem() override {
    return VS::Menu::Inventory::equippedItem;
  }

  void PreviewItem(EquipmentMenu menu, std::int32_t item) override {
    switch (menu) {
      case EquipmentMenu::kArmor:
        Framework::SetLiveArmorStats(item);
        break;
      case EquipmentMenu::kWeapon:
        Framework::SetLiveWeaponStats(item);
        break;
      case EquipmentMenu::kShield:
        Framework::SetLiveShieldStats(item);
        break;
      case EquipmentMenu::kAccessory:
        SetLiveAccessoryPreviewStats(item);
        break;
    }
  }
  void UpdateStatPages(std::int32_t command) override {
    Framework::UpdateOwnedEquipmentStatPages(framework_, command);
  }
  void UpdateDpPpBars(std::int32_t flags) override {
    Framework::UpdateLiveDpPpBars(flags);
  }
  void UpdatePrimaryStatPanel(std::int32_t animate) override {
    Framework::UpdateOwnedPrimaryStatPanel(framework_, animate);
  }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearMenuExcept(framework_, row);
  }
  void FlyOutRowLeft(std::int32_t row) override {
    Framework::FlyOutRowLeft(framework_, row);
  }

  void UnequipWeapon() override { Items::Inventory::UnequipLiveWeapon(); }
  void UnequipShield() override { Items::Inventory::UnequipLiveShield(); }
  void EquipWeapon(std::int32_t slot) override {
    Items::EquipLiveAshleyWeapon(Slot(VS::Items::inventory.weapons, slot));
  }
  void EquipShield(std::int32_t slot) override {
    Items::EquipLiveAshleyShield(Slot(VS::Items::inventory.shields, slot));
  }
  void EquipArmor(std::int32_t part,
                  std::optional<std::int32_t> slot) override {
    Items::EquipLiveAshleyArmor(
        part, slot ? Slot(VS::Items::inventory.armor, *slot) : nullptr);
  }
  void EquipAccessory(std::optional<std::int32_t> slot) override {
    Items::EquipLiveAshleyAccessory(
        slot ? Slot(VS::Items::inventory.armor, *slot) : nullptr);
  }
  bool ReloadModels(std::int32_t category, std::int32_t model_id,
                    std::int32_t material) override {
    return ReloadLiveEquipmentModels(category, model_id, material) != 0;
  }

  MenuRow& SetMenuItem(const RowPlacement& placement,
                       std::uint16_t text) override {
    const auto bytes = std::as_bytes(std::span(VS::Menu::Inventory::menuText))
                           .subspan(MenuTextIndex(text) *
                                    sizeof(VS::Menu::Inventory::menuText[0]));
    return Framework::SetMenuItemText(
        framework_, placement,
        {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
  }
  void CreateTopRows(std::span<const std::int32_t, kEquipmentTopRows> flags,
                     std::int32_t row_info) override {
    Framework::CreateMenuRows(
        framework_, static_cast<int>(kEquipmentTopRows), row_info,
        Framework::LegacyRowTexts(text_.data(), kEquipmentTopRows), flags);
  }
  bool SquarePressed() override {
    return (VS::Input::LiveButtons().pressed & VS::Input::Square) != 0;
  }
  void PlayInvalidSound() override { Menu::PlayInvalidSound(); }
  std::int32_t SelectedRow() override {
    return Framework::GetSelectedRow(framework_);
  }
  std::int32_t HighlightedRow() override {
    return Framework::HighlightedRow(framework_);
  }
  void StartTransition(std::int32_t row) override {
    BeginOwnedDetailsTransition(framework_, row);
  }
  void ContinueTransition(std::int32_t row) override {
    Framework::ContinueItemDetailsTransition(framework_, row);
  }
  void SetPreviewState(std::int32_t state) override {
    VS::Menu::Inventory::AshleyPreview().render_state = state;
  }
  void SetCategoryIconsEnabled(std::uint8_t enabled) override {
    VS::Menu::Inventory::itemCategoryIconsEnabled =
        static_cast<std::uint8_t>(enabled);
  }
  void SetStatusCommandState(std::uint8_t state) override {
    VS::Menu::Inventory::statusCommandState = static_cast<std::uint8_t>(state);
  }
  void SetCategoryIconOnTop(std::int32_t icon) override {
    VS::Menu::Inventory::selectedItemCategoryIconOnTop =
        static_cast<std::uint8_t>(icon);
  }
  std::int32_t Dispatch(std::int32_t row) override {
    return DispatchOwnedEquipmentMenu(framework_, row);
  }

 private:
  // A row's name and description pointers; empty outside the list.
  [[nodiscard]] std::span<char*> RowTexts(std::int32_t row) {
    if (row < 0 || static_cast<std::size_t>(row) >= kEquipmentChoiceRows) {
      return {};
    }
    return std::span(text_).subspan(static_cast<std::size_t>(row) * 2, 2);
  }
  [[nodiscard]] static char* MenuText(std::uint16_t offset) {
    return reinterpret_cast<char*>(
        &std::span(VS::Menu::Inventory::menuText)[MenuTextIndex(offset)]);
  }

  Framework::Context& framework_;
  // The rows' texts and description buffers, as the original's stack
  // arrays: built and handed to the row builder within one call.
  std::array<char*, kEquipmentChoiceRows * 2> text_{};
  std::array<std::array<char, kRowBufferBytes>, kEquipmentChoiceRows>
      buffers_{};
};

constexpr std::string_view kAccessoryRefusal{
    "accessory menu: an armor count, listed slot or chosen accessory outside "
    "the inventory",
};
constexpr std::string_view kWeaponRefusal{
    "weapon menu: a weapon count, listed slot, chosen weapon, blade or "
    "category outside the inventory",
};
constexpr std::string_view kShieldRefusal{
    "shield menu: a shield count, listed slot or chosen shield outside the "
    "inventory, or no battle stats for Ashley",
};
constexpr std::string_view kArmorRefusal{
    "armor menu: a body part, armor count, listed slot or chosen armor "
    "outside the inventory",
};
constexpr std::string_view kDispatchRefusal{
    "dispatch: a row outside the equipment menu",
};

int UpdateOwnedAccessoryMenu(Framework::Context& framework, int initialize) {
  LiveEquipmentMenusHost host(framework);
  return Resolve(UpdateAccessoryMenu(Menus().accessory, host, initialize),
                 kAccessoryRefusal);
}

int UpdateOwnedWeaponMenu(Framework::Context& framework, int initialize) {
  LiveEquipmentMenusHost host(framework);
  return Resolve(UpdateWeaponMenu(Menus().weapon, host, initialize),
                 kWeaponRefusal);
}

int UpdateOwnedShieldMenu(Framework::Context& framework, int initialize) {
  LiveEquipmentMenusHost host(framework);
  return Resolve(UpdateShieldMenu(Menus().shield, host, initialize),
                 kShieldRefusal);
}

int UpdateOwnedArmorMenu(Framework::Context& framework, int body_part) {
  LiveEquipmentMenusHost host(framework);
  return Resolve(UpdateArmorMenu(Menus().armor, host, body_part),
                 kArmorRefusal);
}

// DispatchLiveEquipmentMenu's routing on the screen's context: the slot menus
// it opens are this file's, so it calls them directly.
int DispatchOwnedEquipmentMenu(Framework::Context& framework, int row) {
  const auto route = RouteEquipmentMenu(Menus().current, row);
  if (!route) {
    return Resolve(std::nullopt, kDispatchRefusal);
  }
  Menus().current = route->menu;
  switch (static_cast<EquipmentMenu>(route->menu)) {
    case EquipmentMenu::kArmor:
      return UpdateOwnedArmorMenu(framework, route->argument);
    case EquipmentMenu::kWeapon:
      return UpdateOwnedWeaponMenu(framework, route->argument);
    case EquipmentMenu::kShield:
      return UpdateOwnedShieldMenu(framework, route->argument);
    case EquipmentMenu::kAccessory:
      return UpdateOwnedAccessoryMenu(framework, route->argument);
  }
  return Resolve(std::nullopt, kDispatchRefusal);
}
}  // namespace

int UpdateLiveAccessoryMenu(int initialize) {
  return Framework::WithLiveContext([initialize](Framework::Context& ctx) {
    return UpdateOwnedAccessoryMenu(ctx, initialize);
  });
}

int UpdateLiveWeaponMenu(int initialize) {
  return Framework::WithLiveContext([initialize](Framework::Context& ctx) {
    return UpdateOwnedWeaponMenu(ctx, initialize);
  });
}

int UpdateLiveShieldMenu(int initialize) {
  return Framework::WithLiveContext([initialize](Framework::Context& ctx) {
    return UpdateOwnedShieldMenu(ctx, initialize);
  });
}

int UpdateLiveArmorMenu(int body_part) {
  return Framework::WithLiveContext([body_part](Framework::Context& ctx) {
    return UpdateOwnedArmorMenu(ctx, body_part);
  });
}

int DispatchLiveEquipmentMenu(int row) {
  return Resolve(DispatchEquipmentMenu(Menus().current, kLiveHandlers, row),
                 kDispatchRefusal);
}

int UpdateLiveEquipmentMenu(int initialize) {
  return Framework::WithLiveContext([initialize](Framework::Context& ctx) {
    return UpdateOwnedEquipmentMenu(ctx, initialize);
  });
}

int UpdateOwnedEquipmentMenu(Framework::Context& framework, int initialize) {
  LiveEquipmentMenusHost host(framework);
  return Resolve(UpdateEquipmentMenu(Menus().equipment, host, initialize),
                 "equipment menu: a selected row, hint or none text outside "
                 "the menu");
}

const EquipmentMenuHandlers& LiveEquipmentMenuHandlers() {
  return kLiveHandlers;
}

std::uint64_t LiveEquipmentMenusRefusalCount() { return refusals; }
}  // namespace VS::Menu::Inventory
