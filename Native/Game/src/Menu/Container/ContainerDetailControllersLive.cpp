#include "Menu/Container/ContainerDetailControllersLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Battle/Actor.hpp"
#include "Core/Diagnostics.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerDetailControllers.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Framework/DetailDispatchLiveSupport.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"

namespace VS::Menu::container {
namespace {
using Category = Items::ItemCategory;
constexpr std::size_t kControllerCount = 6;
constexpr std::size_t kGemCountTextBytes = 8;
constexpr std::size_t kTextOwnerCount = 4;
constexpr int kWeaponFirstGemRow = 3;
constexpr std::size_t kGemDigit = 6;
constexpr int kGemCountIcon = 22 | (1 << 8);
constexpr int kGemIconX = 256;
constexpr int kGemIconY = 32;
constexpr int kGemTextX = 280;
constexpr int kGemTextY = 36;
constexpr std::uint8_t kDigitZero = 0x30;
constexpr std::uint8_t kAccessoryCategory = 7;
constexpr std::uint32_t kSelectionRowShift = 8;
constexpr std::uint32_t kDispatchCategoryShift = 4;
constexpr std::uint32_t kDispatchCategoryMask = 0xF;
constexpr std::uint32_t kNonzeroSelection = 1U << 16;
constexpr std::int32_t kIconSize = 16;
constexpr std::int32_t kCategoryHeader = 31;
constexpr int kIconSceneLayer = -3;
constexpr std::uint32_t kFirstIconU = 120;
constexpr std::uint32_t kIconV = 128;
constexpr std::uint32_t kSelectedIconPalette = 0x37FD0000;
constexpr std::uint32_t kIdleIconPalette = 0x37FE0000;
std::array<ControllerState, kControllerCount> controllerStates{};
DispatcherState detailDispatcher;
using GemCountText = std::array<char, kGemCountTextBytes>;
GemCountText gemCountText{'X', ' ', ' ', ' ', ' ', ' ', '0', '\0'};

ControllerState& State(Category category) {
  return controllerStates[static_cast<std::size_t>(category)];
}

[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.container",
                   "Container detail controller refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

void RequireRows() {
  if (VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    Refuse("missing current container menu row workspace");
  }
}

Framework::MenuRow& Row(Framework::Context& framework, DetailRow row) {
  RequireRows();
  if (row.index < 0 ||
      static_cast<std::size_t>(row.index) >= Framework::kRowCount) {
    Refuse("container detail row outside current menu workspace");
  }
  return Framework::MenuItem(framework, row.index);
}

Items::InventoryModel& Records() {
  if (containerData == nullptr) {
    Refuse("missing current container record owner");
  }
  return containerData->items;
}

Items::ItemHandle Referenced(const Items::InventoryModel& inventory,
                             Category category, ContainerSlot item) {
  const auto handle =
      Items::Inventory::ReferenceItem(inventory, category, item.one_based);
  if (!handle) Refuse(handle.error());
  return *handle;
}

template <typename Item>
const Item& Required(const Item* item) {
  if (item == nullptr) Refuse("missing native container detail item");
  return *item;
}

void RequireShown(const Items::InventoryModel& current) {
  if (!Framework::SessionShownItems().Shows(current)) {
    Refuse("container detail bound table is not the current container");
  }
}

void RequireAshleyStats() {
  if (VS::Battle::characterState == nullptr ||
      VS::Battle::characterState->stats == nullptr) {
    Refuse("missing current equipped actor statistics");
  }
}

void RequireText(bool names, bool buffer) {
  if (VS::Menu::Framework::itemHelp == nullptr ||
      (names && VS::Menu::Framework::ItemNames() == nullptr)) {
    Refuse("missing used container item name or help text");
  }
  if (buffer && VS::Menu::Framework::SessionWorkspace().strings.empty()) {
    Refuse("missing current container row description workspace");
  }
}

std::optional<ControllerEntry> Selection(int selection) {
  if (selection == 0) {
    return std::nullopt;
  }
  const auto command = static_cast<std::uint32_t>(selection);
  return ControllerEntry{
      DetailRow{static_cast<std::uint8_t>(command >> kSelectionRowShift)},
      DetailPage{static_cast<std::uint8_t>(command - 1)}};
}

int ControllerCommand(std::optional<ControllerEntry> selection) {
  if (!selection.has_value()) {
    return 0;
  }
  const auto entry = selection.value();
  const auto page = static_cast<std::uint8_t>(
      static_cast<std::uint32_t>(entry.page.index) + 1);
  const auto command =
      (static_cast<std::uint32_t>(static_cast<std::uint8_t>(entry.row.index))
       << kSelectionRowShift) |
      page;
  return static_cast<int>(command != 0 ? command : kNonzeroSelection);
}

std::optional<DispatchEntry> Dispatch(int selection) {
  if (selection == 0) {
    return std::nullopt;
  }
  return DispatchEntry{
      static_cast<Category>(static_cast<std::uint32_t>(selection) &
                            kDispatchCategoryMask),
      Selection(selection >> kDispatchCategoryShift)};
}

using TextOwners = std::array<std::span<const char>, kTextOwnerCount>;

TextOwners BorrowTextOwners(std::span<const char> weapon_name) {
  return {
      weapon_name, VS::Menu::Framework::SessionWorkspace().strings,
      std::span<char>{reinterpret_cast<char*>(VS::Menu::Framework::itemHelp),
                      VS::Menu::Framework::itemHelp == nullptr
                          ? 0
                          : Framework::kItemHelpBytes},
      std::span<char>{reinterpret_cast<char*>(VS::Menu::Framework::ItemNames()),
                      VS::Menu::Framework::ItemNames() == nullptr
                          ? 0
                          : Framework::kItemNamesBytes}};
}

std::span<const char> BorrowedText(char* text, const TextOwners& owners) {
  if (text == nullptr) {
    Refuse("formatter did not supply used container row text");
  }
  const auto address = reinterpret_cast<std::uintptr_t>(text);
  for (const auto table : owners) {
    const auto first = reinterpret_cast<std::uintptr_t>(table.data());
    if (!table.empty() && address >= first && address - first < table.size()) {
      return {text, table.size() - (address - first)};
    }
  }
  Refuse("formatter text outside its borrowed container owners");
}

void RequireFrame(bool overlay) {
  if (VS::Render::FrameScratchpad().primitive_cursor == nullptr ||
      (overlay ? VS::Render::FrameScratchpad().overlay_ordering_table
               : VS::Render::FrameScratchpad().ordering_table) == nullptr) {
    Refuse("missing used container presentation frame");
  }
}

void RequireGem(std::optional<std::uint16_t> reference) {
  if (!reference) {
    return;
  }
  auto& records = Records();
  RequireShown(records);
  if (!records.HandleAt(Items::InventoryTable::kGem, *reference)) {
    Refuse("missing native container gem");
  }
}

class LiveControllerWorld final : public ControllerWorld {
 public:
  LiveControllerWorld(Framework::Context& framework, Category category)
      : framework_(framework), category_(category) {}
  std::int32_t RowsReady() override {
    RequireRows();
    return Framework::AreMenuRowsIdle(framework_) ? 1 : 0;
  }
  std::uint32_t PressedButtons() override {
    return VS::Input::LiveButtons().pressed;
  }
  void BeginTransition(DetailRow row) override {
    BeginOwnedDetailsTransition(framework_, row.index);
  }
  void InitializeLayout(DetailRow row, std::int32_t pages) override {
    InitializeOwnedDetailsLayout(framework_, row.index, pages);
  }
  ContainerSlot CurrentItem(DetailPage page) override {
    const auto order = CurrentOrder();
    if (page.index < 0 ||
        static_cast<std::size_t>(page.index) >= order.size()) {
      Refuse("current page outside direct container display order");
    }
    const auto item = order[static_cast<std::size_t>(page.index)];
    if (!Records().Check(item)) Refuse("stale container details selection");
    return {static_cast<std::uint16_t>(item.slot + 1U)};
  }
  void SetStatistics(ContainerSlot item) override {
    switch (category_) {
      case Category::kWeapon:
        if (item.one_based != 0) {
          auto& records = Records();
          RequireShown(Records());
          if (Required(records.Weapon(Referenced(records, category_, item)))
                  .equipped) {
            RequireAshleyStats();
          }
        }
        Framework::SetLiveWeaponStats(item.one_based);
        break;
      case Category::kBlade:
        RequireShown(Records());
        (void)Referenced(Records(), category_, item);
        Framework::SetLiveBladeStats(item.one_based);
        break;
      case Category::kGrip:
        RequireShown(Records());
        (void)Referenced(Records(), category_, item);
        Framework::SetLiveGripStats(item.one_based);
        break;
      case Category::kShield:
        if (item.one_based != 0) {
          auto& records = Records();
          RequireShown(Records());
          if (Required(records.Shield(Referenced(records, category_, item)))
                  .equipped) {
            RequireAshleyStats();
          }
        }
        Framework::SetLiveShieldStats(item.one_based);
        break;
      case Category::kArmor:
        SetArmorStatistics(item);
        break;
      case Category::kGem:
        RequireShown(Records());
        (void)Referenced(Records(), category_, item);
        Framework::SetLiveGemStats(item.one_based);
        break;
      default:
        Refuse("unsupported container statistics category");
    }
  }
  void OpenDpPpBars() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kBoth);
  }
  void OpenDpBar() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kDp);
  }
  void CreateComponentRow(std::int32_t row, ContainerSlot item,
                          bool slide_in) override {
    RequireRows();
    if (category_ == Category::kWeapon) {
      RequireWeaponRow(row, item);
      (void)Framework::CreateOwnedWeaponComponentRow(
          framework_, row, Referenced(Records(), category_, item),
          slide_in ? 1 : 0);
    } else if (category_ == Category::kShield) {
      RequireShieldRow(row, item);
      (void)Framework::CreateOwnedShieldGemRow(
          framework_, row, Referenced(Records(), category_, item),
          slide_in ? 1 : 0);
    } else {
      Refuse("component row requested for a container component");
    }
  }
  void Exit(bool hide_dp_pp) override {
    ExitOwnedDetailsView(framework_, hide_dp_pp);
  }
  void RememberTriangleClose(bool triangle) override {
    detailsClosedWithTriangle = triangle ? Input::Triangle : 0;
  }
  DetailPage PollPaging(DetailPage page) override {
    return {PollOwnedDetailsPaging(framework_, static_cast<int>(category_),
                                   page.index)};
  }
  ContainerSlot SelectItem(DetailPage page) override {
    return {static_cast<std::uint16_t>(SelectOwnedDetailsItem(
        framework_, static_cast<int>(category_), page.index))};
  }
  DetailRowText FormatItem(ContainerSlot item) override {
    std::array<char*, 2> text{};
    int row_type = 0;
    auto& records = Records();
    std::span<const char> name;
    if (category_ == Category::kWeapon) {
      name =
          Required(records.Weapon(Referenced(records, category_, item))).name;
    }
    const auto owners = BorrowTextOwners(name);
    const bool buffer =
        category_ != Category::kArmor ||
        Required(records.Armor(Referenced(records, category_, item)))
                .category != kAccessoryCategory;
    RequireText(category_ != Category::kGrip, buffer);
    FormatRecord(item, text, row_type);
    return {.name = BorrowedText(text[0], owners),
            .description = BorrowedText(text[1], owners),
            .row_type = static_cast<std::uint32_t>(row_type)};
  }
  void ChangePage(DetailRow row, const DetailRowText& text,
                  DetailPage page) override {
    (void)Row(framework_, row);
    const Framework::RowText borrowed{
        .name = {reinterpret_cast<const std::uint8_t*>(text.name.data()),
                 text.name.size()},
        .description = {
            reinterpret_cast<const std::uint8_t*>(text.description.data()),
            text.description.size()}};
    Framework::UpdateItemDetailsSelection(framework_, row.index, borrowed,
                                          text.row_type, page.index);
  }
  std::uint8_t GripGemSlots(ContainerSlot item) override {
    return Required(Records().Grip(Referenced(Records(), category_, item)))
        .gem_capacity;
  }
  void DrawGripGemSlotCount(std::uint8_t slots) override {
    gemCountText[kGemDigit] =
        static_cast<char>(static_cast<std::uint8_t>(slots + kDigitZero));
    RequireFrame(true);
    Framework::DrawRowIcon(framework_, kGemCountIcon, kGemIconX, kGemIconY);
    Render::DrawLiveCompactText(
        gemCountText.data(),
        static_cast<int>(Framework::PackXy(kGemTextX, kGemTextY)), nullptr);
  }
  bool SelectedArmorShowsDp(ContainerSlot item) override {
    // #366: the original inventory owner disagrees with this container view.
    return Required(Records().Armor(Referenced(Records(), category_, item)))
               .category != kAccessoryCategory;
  }

 private:
  std::span<const Items::ItemHandle> CurrentOrder() const {
    if (containerData == nullptr) {
      Refuse("missing current container display-order owner");
    }
    return containerData->Order(category_);
  }
  void SetArmorStatistics(ContainerSlot item) const {
    if (item.one_based != 0) {
      RequireShown(Records());
      const auto& armor =
          Required(Records().Armor(Referenced(Records(), category_, item)));
      if (armor.worn_limb >= 1 && armor.worn_limb <= Items::kLimbCount) {
        RequireAshleyStats();
      }
    }
    Framework::SetLiveArmorStats(item.one_based);
  }
  void FormatRecord(ContainerSlot item, std::array<char*, 2>& text,
                    int& row_type) const {
    auto& records = Records();
    const auto handle = Referenced(records, category_, item);
    char* const buffer = VS::Menu::Framework::SessionWorkspace().strings.data();
    switch (category_) {
      case Category::kWeapon:
        RequireShown(records);
        Framework::FormatLiveInventoryWeaponRow(handle, text.data(), &row_type,
                                                buffer, &records);
        break;
      case Category::kBlade:
        Framework::FormatLiveBladeRow(records.Blade(handle), text.data(),
                                      &row_type, buffer, &records);
        break;
      case Category::kGrip:
        Framework::FormatLiveGripRow(records.Grip(handle), text.data(),
                                     &row_type, buffer, &records);
        break;
      case Category::kShield:
        RequireShown(records);
        Framework::FormatLiveInventoryShieldRow(handle, text.data(), &row_type,
                                                buffer, &records);
        break;
      case Category::kArmor:
        Framework::FormatLiveInventoryArmorRow(
            records.Armor(handle), text.data(), &row_type, buffer, &records);
        break;
      case Category::kGem:
        Framework::FormatLiveGemRow(records.Gem(handle), text.data(), &row_type,
                                    buffer, &records);
        break;
      default:
        Refuse("unsupported container row formatter");
    }
  }
  void RequireWeaponRow(int row, ContainerSlot item) const {
    RequireShown(Records());
    const auto& inventory = Records();
    const auto& weapon =
        Required(inventory.Weapon(Referenced(inventory, category_, item)));
    if (row == 1) {
      if (!inventory.HandleAt(Items::InventoryTable::kBlade, weapon.blade)) {
        Refuse("missing container weapon blade");
      }
      RequireText(true, true);
      return;
    }
    const auto grip_handle =
        inventory.HandleAt(Items::InventoryTable::kGrip, weapon.grip);
    if (!grip_handle) Refuse("missing container weapon grip");
    const auto& grip = Required(inventory.Grip(*grip_handle));
    if (row == 2) {
      RequireText(false, true);
    } else if (row >= kWeaponFirstGemRow &&
               std::cmp_less(row,
                             kWeaponFirstGemRow + Items::kWeaponGemCount) &&
               row - kWeaponFirstGemRow < grip.gem_capacity) {
      const auto gem =
          weapon.gems[static_cast<std::size_t>(row - kWeaponFirstGemRow)];
      RequireGem(gem);
      if (gem) {
        RequireText(true, true);
      }
    }
  }
  void RequireShieldRow(int row, ContainerSlot item) const {
    RequireShown(Records());
    const auto& shield =
        Required(Records().Shield(Referenced(Records(), category_, item)));
    if (row >= 1 && std::cmp_less_equal(row, Items::kWeaponGemCount) &&
        row - 1 < shield.base.gem_capacity) {
      const auto gem = shield.gems[static_cast<std::size_t>(row - 1)];
      RequireGem(gem);
      if (gem) {
        RequireText(true, true);
      }
    }
  }
  Framework::Context& framework_;
  Category category_;
};

class LiveIconWorld final : public CategoryIconWorld {
 public:
  explicit LiveIconWorld(Framework::Context& framework)
      : framework_(framework) {}
  std::uint8_t CurrentCategory() override {
    return VS::Menu::Framework::SessionMenuMemory().container_cursors.category;
  }
  void DrawListTabNavigation() override {
    RequireFrame(true);
    Framework::DrawTabNavigation(framework_, 0);
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(framework_, {kCategoryHeader});
  }
  void DrawIcon(CategoryIcon icon) override {
    RequireFrame(icon.overlay);
    const auto xy = static_cast<int>(Framework::PackXy(icon.x, icon.y));
    const auto size = static_cast<int>(Framework::PackXy(kIconSize, kIconSize));
    std::uint32_t* chain = nullptr;
    if (!icon.overlay) {
      chain = Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene,
                                             kIconSceneLayer);
      if (chain == nullptr) {
        Refuse("container icon outside current scene ordering table");
      }
    }
    auto* packet = icon.overlay
                       ? Render::QueueLiveDefaultSprite(size, xy)
                       : Render::QueueLiveSpriteWithTexturePage(
                             Render::kDefaultSpriteBrightness, xy, size, chain);
    packet[Render::kSpriteTextureWord] =
        (kFirstIconU + icon.category * kIconSize) |
        (kIconV << Framework::kByteShift) |
        (icon.selected_palette ? kSelectedIconPalette : kIdleIconPalette);
  }

 private:
  Framework::Context& framework_;
};

class LiveDispatcherWorld final
    : public Framework::LiveDetailDispatcherWorld<DispatcherWorld, RequireRows,
                                                  RequireFrame> {
  using Base = Framework::LiveDetailDispatcherWorld<DispatcherWorld,
                                                    RequireRows, RequireFrame>;

 public:
  explicit LiveDispatcherWorld(Framework::Context& framework)
      : Base(framework, "used container detail cursor outside its elements") {}
  void SetViewMode(DetailViewMode mode) override {
    detailsViewPhase = static_cast<std::uint8_t>(mode);
  }
  void RememberTriangleClose(bool triangle) override {
    detailsClosedWithTriangle = triangle ? Input::Triangle : 0;
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(FrameworkContext(), {kCategoryHeader});
  }
  void SetCommand(DetailCommand command) override {
    Framework::SetOwnedDetailCommand(FrameworkContext(),
                                     command == DetailCommand::kMenu);
  }
  std::int32_t RunController(
      Category category, std::optional<ControllerEntry> selection) override {
    const int command = ControllerCommand(selection);
    static constexpr std::array<Framework::OwnedDetailController,
                                kControllerCount>
        kControllers{UpdateOwnedWeaponDetails, UpdateOwnedBladeDetails,
                     UpdateOwnedGripDetails,   UpdateOwnedShieldDetails,
                     UpdateOwnedArmorDetails,  UpdateOwnedGemDetails};
    const auto result = Framework::RunOwnedDetailController(
        FrameworkContext(), static_cast<std::uint8_t>(category), command,
        kControllers);
    if (!result.has_value()) {
      container::Refuse("container dispatcher category outside controllers");
    }
    return result.value();
  }
  bool ClosedWithTriangle() override { return detailsClosedWithTriangle != 0; }
  void SetIconsVisibility(std::uint8_t visibility) override {
    categoryIconsVisible = static_cast<std::uint8_t>(visibility);
  }
  void SetControlsVisibility(std::uint8_t visibility) override {
    controlsPanelMode = static_cast<std::uint8_t>(visibility);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }
};
}  // namespace

// decomp: func_80103E24 (src/MENU/MENUD.PRG/234.c:701).
void DrawLiveCategoryIcons(int animation_step, int details_phase) {
  Framework::WithLiveContext([&](Framework::Context& framework) {
    DrawOwnedCategoryIcons(framework, animation_step, details_phase);
  });
}

void DrawOwnedCategoryIcons(Framework::Context& framework, int animation_step,
                            int details_phase) {
  LiveIconWorld world(framework);
  DrawCategoryIcons(world, animation_step, details_phase);
}

// decomp: weaponNavigation (src/MENU/MENUD.PRG/234.c:830; was
// _weaponNavigation).
int UpdateLiveWeaponDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedWeaponDetails(framework, selection);
  });
}

int UpdateOwnedWeaponDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kWeapon);
  return UpdateWeaponDetails(State(Category::kWeapon), world,
                             Selection(selection));
}

// decomp: bladeNavigation (src/MENU/MENUD.PRG/234.c:903; was _bladeNavigation).
int UpdateLiveBladeDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedBladeDetails(framework, selection);
  });
}

int UpdateOwnedBladeDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kBlade);
  return UpdateBladeDetails(State(Category::kBlade), world,
                            Selection(selection));
}

// decomp: gripNavigation (src/MENU/MENUD.PRG/234.c:966; was _gripNavigation).
int UpdateLiveGripDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedGripDetails(framework, selection);
  });
}

int UpdateOwnedGripDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kGrip);
  return UpdateGripDetails(State(Category::kGrip), world, Selection(selection));
}

// decomp: shieldNavigation (src/MENU/MENUD.PRG/234.c:1038; was
// _shieldNavigation).
int UpdateLiveShieldDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedShieldDetails(framework, selection);
  });
}

int UpdateOwnedShieldDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kShield);
  return UpdateShieldDetails(State(Category::kShield), world,
                             Selection(selection));
}

// decomp: armorNavigation (src/MENU/MENUD.PRG/234.c:1111; was
// _armorNavigation).
int UpdateLiveArmorDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedArmorDetails(framework, selection);
  });
}

int UpdateOwnedArmorDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kArmor);
  return UpdateArmorDetails(State(Category::kArmor), world,
                            Selection(selection));
}

// decomp: gemNavigation (src/MENU/MENUD.PRG/234.c:1177; was _gemNavigation).
int UpdateLiveGemDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedGemDetails(framework, selection);
  });
}

int UpdateOwnedGemDetails(Framework::Context& framework, int selection) {
  LiveControllerWorld world(framework, Category::kGem);
  return UpdateGemDetails(State(Category::kGem), world, Selection(selection));
}

// decomp: func_80105008 (src/MENU/MENUD.PRG/234.c:1236).
int UpdateLiveItemDetails(int selection) {
  return Framework::WithLiveContext([selection](Framework::Context& framework) {
    return UpdateOwnedItemDetailDispatch(framework, selection);
  });
}

int UpdateOwnedItemDetailDispatch(Framework::Context& framework,
                                  int selection) {
  LiveDispatcherWorld world(framework);
  return UpdateItemDetails(detailDispatcher, world, Dispatch(selection));
}

void ResetLiveContainerDetailControllers() {
  controllerStates = {};
  detailDispatcher = {};
  gemCountText = {'X', ' ', ' ', ' ', ' ', ' ', '0', '\0'};
}
}  // namespace VS::Menu::container
