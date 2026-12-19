#include "Menu/Inventory/EquipmentDetailControllersLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

#include "Battle/Actor.hpp"
#include "Core/Diagnostics.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentDetailControllers.hpp"
#include "Menu/Inventory/ItemDetailLiveSupport.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

namespace VS::Menu::Inventory {
namespace {
using Category = Items::ItemCategory;
constexpr std::size_t kControllerCount = 4;
constexpr std::size_t kShieldControllerIndex = 3;
constexpr std::size_t kGemDigit = 6;
constexpr int kSelectionRowShift = 8;
constexpr int kFirstWeaponGemRow = 3;
constexpr int kLastWeaponGemRow = 5;
constexpr int kLastShieldGemRow = 3;
constexpr int kGemCountIcon = 22 | (1 << 8);
constexpr int kGemIconX = 256;
constexpr int kGemIconY = 32;
constexpr int kGemTextX = 280;
constexpr int kGemTextY = 36;
constexpr std::uint8_t kDigitZero = 0x30;
std::array<EquipmentDetailState, kControllerCount> detailStates{};
std::array gemCountText{'X', ' ', ' ', ' ', ' ', ' ', '0', '\0'};

[[noreturn]] void Refuse(const char* reason) {
  VS::Core::Errorf("menu.inventory", "Equipment details refused: %s", reason);
  std::abort();
}

void RequireRows() {
  if (VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    Refuse("missing menu row workspace");
  }
}

Items::ItemHandle Referenced(Category category, std::uint32_t reference) {
  const auto item = Items::Inventory::ReferenceItem(Items::LiveInventory(),
                                                    category, reference);
  if (!item) Refuse(item.error().c_str());
  return *item;
}

void RequireInventoryShown() {
  if (!VS::Menu::Framework::SessionShownItems().Shows(Items::LiveInventory())) {
    Refuse("equipment table is not the current inventory");
  }
}

void RequireText(bool names, bool buffer) {
  if (VS::Menu::Framework::itemHelp == nullptr) {
    Refuse("missing item help text");
  }
  if (names && VS::Menu::Framework::ItemNames() == nullptr) {
    Refuse("missing item name text");
  }
  if (buffer && VS::Menu::Framework::SessionWorkspace().strings.empty()) {
    Refuse("missing item description workspace");
  }
}

void RequireAshleyStats() {
  if (VS::Battle::characterState == nullptr ||
      VS::Battle::characterState->stats == nullptr) {
    Refuse("missing current equipped actor statistics");
  }
}

std::optional<DetailSelection> Selection(int item_info) {
  if (item_info == 0) {
    return std::nullopt;
  }
  const auto command = static_cast<std::uint32_t>(item_info);
  return DetailSelection{
      DetailRowId{static_cast<std::uint8_t>(command >> kSelectionRowShift)},
      DetailPage{static_cast<std::uint8_t>(command - 1)}};
}

std::span<char> TextView(char* text, std::span<const char> weapon_name = {}) {
  if (text == nullptr) {
    Refuse("formatter did not supply a used row text");
  }
  if (auto view = FindLiveItemDetailText(text, weapon_name); !view.empty()) {
    return view;
  }
  Refuse("formatter row text is outside its current owners");
}

class LiveWorld final : public LiveDetailWorld<EquipmentDetailWorld> {
 public:
  LiveWorld(Framework::Context& framework, Category category)
      : LiveDetailWorld(framework, RequireRows), category_(category) {}

  InventorySlot CurrentItem(DetailPage page) override {
    const auto order = CurrentOrder();
    if (page.index < 0 ||
        static_cast<std::size_t>(page.index) >= order.size()) {
      Refuse("current equipment page outside its inventory display order");
    }
    return InventorySlot{order[static_cast<std::size_t>(page.index)]};
  }
  void SetStatistics(InventorySlot slot) override {
    const int reference = slot.one_based;
    switch (category_) {
      case Category::kWeapon:
        if (reference != 0) {
          RequireInventoryShown();
          const auto* weapon =
              Items::LiveInventory().Weapon(Referenced(category_, reference));
          if (weapon == nullptr) Refuse("missing weapon instance");
          if (weapon->equipped) {
            RequireAshleyStats();
          }
        }
        Framework::SetLiveWeaponStats(reference);
        break;
      case Category::kBlade:
        RequireInventoryShown();
        (void)Referenced(category_, reference);
        Framework::SetLiveBladeStats(reference);
        break;
      case Category::kGrip:
        RequireInventoryShown();
        (void)Referenced(category_, reference);
        Framework::SetLiveGripStats(reference);
        break;
      case Category::kShield:
        if (reference != 0) {
          RequireInventoryShown();
          const auto* shield =
              Items::LiveInventory().Shield(Referenced(category_, reference));
          if (shield == nullptr) Refuse("missing shield instance");
          if (shield->equipped) {
            RequireAshleyStats();
          }
        }
        Framework::SetLiveShieldStats(reference);
        break;
      default:
        Refuse("unsupported equipment detail category");
    }
  }
  void OpenDpPpBars() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kBoth);
  }
  void CreateComponentRow(std::int32_t row, InventorySlot slot,
                          bool slide_in) override {
    RequireRows();
    if (category_ == Category::kWeapon) {
      RequireWeaponRow(row, slot);
      (void)Framework::CreateOwnedWeaponComponentRow(
          FrameworkContext(), row,
          Referenced(Category::kWeapon, slot.one_based), slide_in ? 1 : 0);
    } else if (category_ == Category::kShield) {
      RequireShieldRow(row, slot);
      (void)Framework::CreateOwnedShieldGemRow(
          FrameworkContext(), row,
          Referenced(Category::kShield, slot.one_based), slide_in ? 1 : 0);
    } else {
      Refuse("component rows requested for a component-only item");
    }
  }
  void Exit(bool clear_dp_pp) override {
    ExitOwnedDetailsView(FrameworkContext(), clear_dp_pp ? 1 : 0);
  }
  DetailPage PollPaging(DetailPage page) override {
    return DetailPage{PollOwnedDetailsPaging(
        FrameworkContext(), static_cast<int>(category_), page.index)};
  }
  InventorySlot SelectItem(DetailPage page) override {
    return InventorySlot{static_cast<std::uint16_t>(SelectOwnedDetailsItem(
        FrameworkContext(), static_cast<int>(category_), page.index))};
  }
  DetailRowView FormatItem(InventorySlot slot) override {
    std::array<char*, 2> text{};
    int row_type = 0;
    std::span<const char> weapon_name;
    RequireText(category_ != Category::kGrip, true);
    char* const buffer = VS::Menu::Framework::SessionWorkspace().strings.data();
    const auto item = Referenced(category_, slot.one_based);
    const auto& inventory = Items::LiveInventory();
    switch (category_) {
      case Category::kWeapon: {
        const auto* weapon = inventory.Weapon(item);
        if (weapon == nullptr) Refuse("missing weapon instance");
        RequireInventoryShown();
        weapon_name = weapon->name;
        Framework::FormatLiveInventoryWeaponRow(item, text.data(), &row_type,
                                                buffer);
        break;
      }
      case Category::kBlade:
        Framework::FormatLiveBladeRow(inventory.Blade(item), text.data(),
                                      &row_type, buffer);
        break;
      case Category::kGrip:
        Framework::FormatLiveGripRow(inventory.Grip(item), text.data(),
                                     &row_type, buffer);
        break;
      case Category::kShield: {
        RequireInventoryShown();
        Framework::FormatLiveInventoryShieldRow(item, text.data(), &row_type,
                                                buffer);
        break;
      }
      default:
        Refuse("unsupported equipment row formatter");
    }
    return {.name = TextView(text[0], weapon_name),
            .description = TextView(text[1]),
            .row_type = static_cast<std::uint32_t>(row_type)};
  }
  void ChangePage(DetailRowId row, const DetailRowView& text,
                  DetailPage page) override {
    RequireRows();
    if (row.index < 0 ||
        static_cast<std::size_t>(row.index) >= Framework::kRowCount) {
      Refuse("equipment selection row outside its menu workspace");
    }
    const Framework::RowText bounded{
        {reinterpret_cast<const std::uint8_t*>(text.name.data()),
         text.name.size()},
        {reinterpret_cast<const std::uint8_t*>(text.description.data()),
         text.description.size()}};
    Framework::UpdateItemDetailsSelection(FrameworkContext(), row.index,
                                          bounded, text.row_type, page.index);
  }
  std::uint8_t GripGemSlots(InventorySlot slot) override {
    const auto* grip = Items::LiveInventory().Grip(
        Referenced(Category::kGrip, slot.one_based));
    if (grip == nullptr) Refuse("missing grip instance");
    return grip->gem_capacity;
  }
  void DrawGripGemSlotCount(std::uint8_t slots) override {
    gemCountText[kGemDigit] =
        static_cast<char>(static_cast<std::uint8_t>(slots + kDigitZero));
    if (VS::Render::FrameScratchpad().primitive_cursor == nullptr ||
        VS::Render::FrameScratchpad().overlay_ordering_table == nullptr) {
      Refuse("missing current equipment presentation frame");
    }
    Framework::DrawRowIcon(FrameworkContext(), kGemCountIcon, kGemIconX,
                           kGemIconY);
    Render::DrawLiveCompactText(
        gemCountText.data(),
        static_cast<int>(Framework::PackXy(kGemTextX, kGemTextY)), nullptr);
  }

 private:
  std::vector<std::uint16_t> CurrentOrder() const {
    return CategoryOrder(category_);
  }
  void RequireWeaponRow(int row, InventorySlot slot) const {
    RequireInventoryShown();
    const auto& inventory = Items::LiveInventory();
    const auto* weapon =
        inventory.Weapon(Referenced(Category::kWeapon, slot.one_based));
    if (weapon == nullptr) Refuse("missing weapon instance");
    if (row == 1) {
      RequireText(true, true);
      return;
    }
    const auto grip_handle =
        inventory.HandleAt(Items::InventoryTable::kGrip, weapon->grip);
    const auto* grip = grip_handle ? inventory.Grip(*grip_handle) : nullptr;
    if (grip == nullptr) Refuse("weapon grip is missing");
    if (row == 2) {
      RequireText(false, true);
    } else if (row >= kFirstWeaponGemRow && row <= kLastWeaponGemRow &&
               row - kFirstWeaponGemRow < grip->gem_capacity) {
      RequireText(false, false);
    }
  }
  void RequireShieldRow(int row, InventorySlot slot) const {
    RequireInventoryShown();
    const auto* shield = Items::LiveInventory().Shield(
        Referenced(Category::kShield, slot.one_based));
    if (shield == nullptr) Refuse("missing shield instance");
    if (row >= 1 && row <= kLastShieldGemRow &&
        row - 1 < shield->base.gem_capacity) {
      RequireText(false, false);
    }
  }
  Category category_;
};
}  // namespace

// decomp: weaponStatusView (src/MENU/items1.h:103-190; was _weaponStatusView).
int UpdateLiveWeaponDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedWeaponDetails(framework, item_info);
  });
}

int UpdateOwnedWeaponDetails(Framework::Context& framework, int item_info) {
  LiveWorld world(framework, Category::kWeapon);
  return UpdateWeaponDetails(detailStates[0], world, Selection(item_info));
}

// decomp: bladeStatusView (src/MENU/items1.h:200-270; was _bladeStatusView).
int UpdateLiveBladeDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedBladeDetails(framework, item_info);
  });
}

int UpdateOwnedBladeDetails(Framework::Context& framework, int item_info) {
  LiveWorld world(framework, Category::kBlade);
  return UpdateBladeDetails(detailStates[1], world, Selection(item_info));
}

// decomp: gripStatusView (src/MENU/items1.h:280-360; was _gripStatusView).
int UpdateLiveGripDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedGripDetails(framework, item_info);
  });
}

int UpdateOwnedGripDetails(Framework::Context& framework, int item_info) {
  LiveWorld world(framework, Category::kGrip);
  return UpdateGripDetails(detailStates[2], world, Selection(item_info));
}

// decomp: shieldStatusView (src/MENU/items1.h:370-459; was _shieldStatusView).
int UpdateLiveShieldDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedShieldDetails(framework, item_info);
  });
}

int UpdateOwnedShieldDetails(Framework::Context& framework, int item_info) {
  LiveWorld world(framework, Category::kShield);
  return UpdateShieldDetails(detailStates[kShieldControllerIndex], world,
                             Selection(item_info));
}

void ResetLiveEquipmentDetailControllers() {
  detailStates = {};
  gemCountText = {'X', ' ', ' ', ' ', ' ', ' ', '0', '\0'};
}
}  // namespace VS::Menu::Inventory
