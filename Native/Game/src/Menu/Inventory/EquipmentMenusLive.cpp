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
#include <stdexcept>
#include <string_view>
#include <vector>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Core/Log.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentMenus.hpp"
#include "Menu/Inventory/EquipmentRows.hpp"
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

Items::ItemCategory Category(EquipmentTable table) {
  switch (table) {
    case EquipmentTable::kWeapons:
      return Items::ItemCategory::kWeapon;
    case EquipmentTable::kShields:
      return Items::ItemCategory::kShield;
    case EquipmentTable::kArmor:
      return Items::ItemCategory::kArmor;
    case EquipmentTable::kBlades:
      return Items::ItemCategory::kBlade;
  }
  Refuse("unknown equipment table");
  throw std::invalid_argument("unknown equipment table");
}

Items::InventoryTable Table(EquipmentTable table) {
  const auto native = Items::Inventory::TableForCategory(Category(table));
  if (!native) throw std::logic_error("equipment table has no inventory");
  return *native;
}

[[nodiscard]] std::size_t MenuTextIndex(std::uint16_t offset) {
  return std::min<std::size_t>(offset, kEquipmentMenuTextEntries - 1);
}

int DispatchOwnedEquipmentMenu(Framework::Context& framework, int row);

// The equipment menus on a screen's framework context.
class LiveEquipmentMenusHost final : public EquipmentMenusHost {
 public:
  explicit LiveEquipmentMenusHost(Framework::Context& framework)
      : framework_(framework) {
    const auto& policy = Items::LiveInventory().Policy();
    const auto count = std::max<std::size_t>(
        kEquipmentTopRows,
        1U + std::max({policy.Capacity(Items::InventoryTable::kWeapon),
                       policy.Capacity(Items::InventoryTable::kShield),
                       policy.Capacity(Items::InventoryTable::kArmor)}));
    text_.resize(count);
    buffers_.resize(count);
  }

  std::int32_t CountItems(std::int32_t category) override {
    return Items::Inventory::CountLiveItems(category, nullptr);
  }
  std::int32_t Capacity(EquipmentTable table) override {
    return Items::LiveInventory().Policy().Capacity(Table(table));
  }
  std::optional<Items::ItemHandle> ItemAt(EquipmentTable table,
                                          std::int32_t slot) override {
    if (slot < 0) return std::nullopt;
    return Items::LiveInventory().HandleAt(Table(table),
                                           static_cast<std::size_t>(slot));
  }
  bool Contains(Items::ItemHandle item) override {
    return Items::LiveInventory().Check(item).has_value();
  }
  std::uint16_t ListedSlot(EquipmentTable table,
                           std::int32_t position) override {
    const auto list =
        Items::Inventory::DisplayOrder(Items::LiveInventory(), Category(table));
    if (position < 0 || static_cast<std::size_t>(position) >= list.size()) {
      return 0;
    }
    return list[static_cast<std::size_t>(position)];
  }
  bool IsEquipped(EquipmentTable table, std::int32_t slot) override {
    if (table == EquipmentTable::kWeapons) {
      const auto item = ItemAt(table, slot);
      const auto* weapon =
          item ? Items::LiveInventory().Weapon(*item) : nullptr;
      return weapon != nullptr && weapon->equipped;
    }
    const auto item = ItemAt(table, slot);
    const auto* shield = item ? Items::LiveInventory().Shield(*item) : nullptr;
    return table == EquipmentTable::kShields && shield != nullptr &&
           shield->equipped;
  }
  std::uint8_t ArmorLimb(std::int32_t slot) override {
    const auto item = ItemAt(EquipmentTable::kArmor, slot);
    const auto* armor = item ? Items::LiveInventory().Armor(*item) : nullptr;
    return armor != nullptr ? armor->worn_limb : 0;
  }
  std::uint8_t ArmorCategory(std::int32_t slot) override {
    const auto item = ItemAt(EquipmentTable::kArmor, slot);
    const auto* armor = item ? Items::LiveInventory().Armor(*item) : nullptr;
    return armor != nullptr ? static_cast<std::uint8_t>(armor->category) : 0;
  }
  std::uint16_t WeaponBlade(std::int32_t slot) override {
    const auto item = ItemAt(EquipmentTable::kWeapons, slot);
    const auto* weapon = item ? Items::LiveInventory().Weapon(*item) : nullptr;
    return weapon != nullptr ? static_cast<std::uint16_t>(weapon->blade + 1U)
                             : 0;
  }
  BladeModel Blade(std::int32_t slot) override {
    const auto item = ItemAt(EquipmentTable::kBlades, slot);
    const auto& inventory = Items::LiveInventory();
    const auto* blade = item ? inventory.Blade(*item) : nullptr;
    if (blade == nullptr) {
      Refuse("blade preview has no native instance");
      return {};
    }
    Items::EquipmentPart part;
    const auto read =
        Items::ReadInventoryBladeStats(part, *blade, inventory.Items());
    if (!read) {
      Refuse(read.error());
      return {};
    }
    return {.category = blade->category,
            .model_id = blade->model,
            .material = part.material,
            .appearance = part.appearance};
  }
  ShieldModel Shield(std::int32_t slot) override {
    const auto item = ItemAt(EquipmentTable::kShields, slot);
    const auto& inventory = Items::LiveInventory();
    const auto* shield = item ? inventory.Shield(*item) : nullptr;
    if (shield == nullptr) {
      Refuse("shield preview has no native instance");
      return {};
    }
    Items::EquipmentPart part;
    const auto read =
        Items::ReadInventoryArmorStats(part, shield->base, inventory.Items());
    if (!read) {
      Refuse(read.error());
      return {};
    }
    return {.model_id = shield->base.model,
            .material = part.material,
            .appearance = part.appearance};
  }
  std::optional<HeldBlade> HeldWeapon() override {
    const VS::Battle::Actor* actor = VS::Battle::characterState;
    if (actor == nullptr || actor->stats == nullptr) {
      return std::nullopt;
    }
    const auto& blade = actor->stats->weapon.blade;
    return HeldBlade{.present = Items::HasEquipment(blade),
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
    auto* texts = RowTexts(row);
    if (texts == nullptr) {
      return;
    }
    *texts = {.name = MenuText(name), .description = MenuText(description)};
  }
  std::uint16_t MenuTextEntry(std::size_t index) override {
    if (index >= kEquipmentMenuTextEntries) {
      return kEquipmentMenuTextEntries;
    }
    return std::span(VS::Menu::Inventory::menuText)[index];
  }
  std::int32_t FormatRow(EquipmentTable table, std::int32_t slot,
                         std::int32_t row) override {
    auto* texts = RowTexts(row);
    if (texts == nullptr) {
      return 0;
    }
    const std::span<std::uint8_t> buffer =
        buffers_.at(static_cast<std::size_t>(row));
    const auto item = ItemAt(table, slot);
    if (!item) {
      Refuse("equipment row instance is missing");
      return 0;
    }
    const auto& inventory = Items::LiveInventory();
    Framework::LiveItemRowsHost host(&framework_, &inventory);
    Framework::ItemRowText formatted;
    switch (table) {
      case EquipmentTable::kWeapons:
        formatted = Framework::FormatInventoryWeaponRow(host, *item, buffer);
        break;
      case EquipmentTable::kShields:
        formatted = Framework::FormatInventoryShieldRow(host, *item, buffer);
        break;
      case EquipmentTable::kArmor: {
        const auto* armor = inventory.Armor(*item);
        if (armor == nullptr) {
          Refuse("equipment armor instance is missing");
          return 0;
        }
        formatted = Framework::FormatInventoryArmorRow(host, *armor, buffer);
        break;
      }
      case EquipmentTable::kBlades:
        Refuse("blade is not an assembled equipment choice");
        return 0;
    }
    if ((!formatted.name && formatted.name_id.empty()) ||
        (!formatted.description && !formatted.help_id)) {
      Refuse("equipment row formatter omitted its text");
      return 0;
    }
    const auto resolve = [&](Framework::TextRef reference) {
      if (reference.source == Framework::TextSource::kBuffer) {
        if (reference.offset >= buffer.size()) {
          throw std::out_of_range(
              "equipment description is outside its buffer");
        }
        return std::span<const std::uint8_t>(buffer.subspan(reference.offset));
      }
      return host.TextBytes(reference);
    };
    *texts = {};
    texts->name_id = formatted.name_id;
    texts->help_id = formatted.help_id;
    if (formatted.name) texts->name = resolve(*formatted.name);
    if (formatted.description)
      texts->description = resolve(*formatted.description);
    return static_cast<std::int32_t>(formatted.row_type);
  }
  void CreateChoiceRows(std::span<const EquipmentChoice> choices) override {
    if (choices.size() > buffers_.size()) {
      Refuse("choice rows exceed the policy-sized workspace");
      return;
    }
    std::vector<EquipmentRowSource> rows;
    rows.reserve(choices.size());
    for (std::size_t row = 0; row < choices.size(); ++row) {
      rows.push_back({.name = text_[row].name,
                      .description = text_[row].description,
                      .flags = choices[row].flags,
                      .item = choices[row].item,
                      .name_id = text_[row].name_id,
                      .help_id = text_[row].help_id});
    }
    CreateOwnedEquipmentRows(framework_, rows);
  }
  void UpdateChoices(std::int32_t has_sfx) override {
    UpdateOwnedEquipmentChoices(framework_, has_sfx);
  }
  std::int32_t SelectedChoice() override { return LiveSelectedEquipmentRow(); }
  std::optional<Items::ItemHandle> HighlightedItem() override {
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
  void EquipWeapon(Items::ItemHandle item) override {
    Items::EquipLiveAshleyWeapon(item);
  }
  void EquipShield(Items::ItemHandle item) override {
    Items::EquipLiveAshleyShield(item);
  }
  void EquipArmor(std::int32_t part,
                  std::optional<Items::ItemHandle> item) override {
    Items::EquipLiveAshleyArmor(part, item);
  }
  void EquipAccessory(std::optional<Items::ItemHandle> item) override {
    Items::EquipLiveAshleyAccessory(item);
  }
  bool ReloadModels(const EquipmentModelChoice& choice) override {
    return ReloadLiveEquipmentChoice(choice) != 0;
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
        std::span<const Framework::RowText>(text_).first(kEquipmentTopRows),
        flags);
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
  [[nodiscard]] Framework::RowText* RowTexts(std::int32_t row) {
    if (row < 0 || static_cast<std::size_t>(row) >= buffers_.size()) {
      Refuse("equipment text row is outside its workspace");
      return nullptr;
    }
    return &text_[static_cast<std::size_t>(row)];
  }
  [[nodiscard]] static std::span<const std::uint8_t> MenuText(
      std::uint16_t offset) {
    const auto text =
        std::span(VS::Menu::Inventory::menuText).subspan(MenuTextIndex(offset));
    return {reinterpret_cast<const std::uint8_t*>(text.data()),
            text.size_bytes()};
  }

  Framework::Context& framework_;
  // The rows' texts and description buffers, as the original's stack
  // arrays: built and handed to the row builder within one call.
  std::vector<Framework::RowText> text_;
  std::vector<std::array<std::uint8_t, kRowBufferBytes>> buffers_;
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
