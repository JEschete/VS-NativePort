// Hand-maintained (tools/port/owned.csv).
#include "Menu/Loot/LootPolicies.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Content/MaterialCatalog.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Loot/LootRows.hpp"

namespace VS::Menu::Loot {
namespace {
using Framework::MenuRow;
using Framework::RowPlacement;
using Framework::RowState;
using Items::ItemCategory;
using Items::ItemsStatus;

// The preview nibble of D_8010A6B7.
constexpr std::uint8_t kPreviewRowMask = 0xF;
// MIPS sllv shifts by the low five bits.
constexpr std::uint32_t kShiftMask = 31;
// Colors whose top component is lit (0x808080) take the room colors.
constexpr int kLitColorShift = 23;
constexpr int kPanelLeft = 176;
constexpr int kTitleY = 12;
constexpr int kFirstCategoryY = 24;
constexpr int kCategoryStepY = 12;
constexpr int kSlashX = 272;
constexpr int kHeaderX = 192;
constexpr int kCapacityX = 296;
constexpr int kButtonBackgroundX = 184;
constexpr int kGetRowY = 112;
constexpr int kEndRowY = 128;
constexpr int kGetBackgroundW = 112;
constexpr int kEndBackgroundW = 64;
constexpr int kButtonBackgroundH = 10;
constexpr int kCommandX = 196;
constexpr int kAllX = 252;
constexpr int kCircleX = 176;
constexpr int kSquareX = 232;
constexpr int kButtonIconY = 110;
constexpr int kEndIconY = 126;

constexpr int kRowLeft = 24;
constexpr int kRowTop = 50;
constexpr int kRowStepY = 16;
constexpr int kRowWidth = 152;
constexpr int kSlideStepX = 48;
constexpr std::uint8_t kSlideDone = 4;
constexpr std::uint8_t kRowScrollsUp = 1;
constexpr std::uint8_t kRowScrollsDown = 2;
constexpr std::uint8_t kChosenRowState = 2;
constexpr std::uint8_t kChosenRowBackground = 0x18;
constexpr std::uint8_t kFirstIndentedRowState = 3;
constexpr int kIndentStepX = 7;
constexpr std::uint8_t kGripIconBase = 10;
constexpr std::uint8_t kShieldIcon = 15;
constexpr std::uint8_t kArmorIconBase = 0xE;
constexpr std::uint8_t kGemIcon = 22;
constexpr int kPromptX = 0x140;
constexpr int kPromptFirstY = 0x92;
constexpr int kPromptSecondY = 0xA2;
constexpr int kPromptWidth = 0x7E;
constexpr std::int16_t kPromptTargetX = 0xC2;
// The leave prompt waits for a choice in this state.
constexpr std::uint8_t kLeaveChoiceState = 3;
constexpr std::uint8_t kLeaveEmptyState = 4;
constexpr std::uint8_t kLeaveSingleEntryState = 5;
constexpr std::uint8_t kLeaveKeyItemState = 6;
constexpr std::uint8_t kLeaveResultBase = 3;
constexpr std::uint8_t kNoChoice = 1;
constexpr std::int32_t kStay = -1;
constexpr std::int32_t kLeaveClaimed = 1;
constexpr std::int32_t kLeaveUnclaimed = 2;
constexpr std::uint8_t kDisassembleAction = 1;
constexpr std::uint8_t kOrganizeStackAction = 2;
constexpr std::uint8_t kOrganizeInventoryRow = 1;
constexpr std::uint8_t kOrganizeRefused = 3;

constexpr int kYShift = 16;

[[nodiscard]] constexpr std::uint32_t Xy(std::int32_t x, std::int32_t y) {
  return static_cast<std::uint32_t>(x) |
         (static_cast<std::uint32_t>(y) << kYShift);
}

[[nodiscard]] constexpr std::uint32_t DimShifted(std::uint32_t shift) {
  return kCapacityDimColor << (shift & kShiftMask);
}

const Content::ItemDefinition* Definition(
    const Items::InventoryModel& inventory, std::string_view definition) {
  const auto reference = inventory.Items().Find(definition);
  return reference ? inventory.Items().Get(*reference) : nullptr;
}

bool SetMaterialIcon(MenuRow& row, std::string_view id,
                     const Items::InventoryModel& inventory) {
  const auto* material = inventory.Items().Material(id);
  const auto appearance = material == nullptr
                              ? std::nullopt
                              : Content::MaterialAppearance(*material);
  if (!appearance) return false;
  row.material = *appearance;
  return true;
}

// The preview: nullopt for none, a null row for every row, else the row.
struct Preview {
  bool shown{};
  const LootRow* row{};
  // The "ALL" command is lit unless a previewed row's list has no room.
  std::uint32_t all_rows_state{1};
};

[[nodiscard]] std::optional<Preview> ReadPreview(const CapacityPanel& panel) {
  Preview preview;
  if (panel.cursor.count > panel.rows.size() ||
      panel.cursor.offset > panel.cursor.count) {
    return std::nullopt;
  }
  if (panel.previewed == 0) return preview;
  preview.shown = true;
  if ((panel.previewed & kPreviewRowMask) == 0) return preview;
  const std::size_t index =
      static_cast<std::size_t>(panel.cursor.offset) + panel.previewed - 1;
  if (index >= panel.cursor.count) {
    return std::nullopt;
  }
  preview.row = &panel.rows[index];
  preview.all_rows_state = 0;
  for (const auto& row : panel.rows.first(panel.cursor.count)) {
    preview.all_rows_state += row.state;
  }
  return preview;
}

void DrawCategory(std::int32_t edge_x, const CapacityPanel& panel,
                  const Preview& preview, std::uint8_t category,
                  CapacityHost& host) {
  std::uint32_t color = kCapacityNeutralColor;
  const std::int32_t capacity = panel.capacities[category];
  const std::int32_t count = host.CountItems(category);
  if (preview.shown) {
    const bool lit = preview.row == nullptr ||
                     host.CountContained(category, *preview.row) != 0;
    color = DimShifted(lit ? 1 : 0);
  }
  const std::int32_t y = kFirstCategoryY + (category * kCategoryStepY);
  host.DrawColoredLabel(CapacityLabel::kSlash, category,
                        Xy(edge_x + kSlashX, y), color);
  host.DrawColoredLabel(CapacityLabel::kCategory, category,
                        Xy(edge_x + kHeaderX, y), color);
  host.DrawInteger(capacity, Xy(edge_x + kCapacityX, y), color);
  if ((color >> kLitColorShift) != 0) {
    if (count * 2 < capacity) color = kCapacityRoomyColor;
    if (preview.row != nullptr &&
        capacity < host.CountContained(category, *preview.row) + count) {
      color = kCapacityOverflowColor;
    }
  }
  host.DrawInteger(count, Xy(edge_x + kSlashX, y), color);
}

void DrawCommands(std::int32_t edge_x, const CapacityPanel& panel,
                  const Preview& preview, CapacityHost& host) {
  host.DrawButtonBackground(edge_x + kButtonBackgroundX, kGetRowY,
                            kGetBackgroundW, kButtonBackgroundH);
  host.DrawButtonBackground(edge_x + kButtonBackgroundX, kEndRowY,
                            kEndBackgroundW, kButtonBackgroundH);
  host.DrawColoredLabel(CapacityLabel::kGet, 0,
                        Xy(edge_x + kCommandX, kGetRowY),
                        DimShifted(panel.controls_enabled));
  host.DrawButton(Framework::ButtonIcon::kCircle, edge_x + kCircleX,
                  kButtonIconY);
  const std::uint32_t all_color = preview.all_rows_state != 0
                                      ? DimShifted(panel.controls_enabled & 1U)
                                      : kCapacityDimColor;
  host.DrawColoredLabel(CapacityLabel::kAll, 0, Xy(edge_x + kAllX, kGetRowY),
                        all_color);
  host.DrawButton(Framework::ButtonIcon::kSquare, edge_x + kSquareX,
                  kButtonIconY);
  host.DrawColoredLabel(CapacityLabel::kEnd, 0,
                        Xy(edge_x + kCommandX, kEndRowY),
                        DimShifted(panel.controls_enabled));
  host.DrawButton(Framework::ButtonIcon::kCross, edge_x + kCircleX, kEndIconY);
}

[[nodiscard]] std::span<const std::uint8_t> WeaponName(
    const Items::WeaponItem& weapon) {
  const auto bytes = std::as_bytes(std::span(weapon.name));
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
}

// The row the item's name and look fill in; false when its slot is outside
// its table (the menu row keeps its old look).
bool FillItemRow(const LootRow& loot, const RowPlacement& placement,
                 const Items::InventoryModel& inventory, LootRowsHost& host,
                 MenuRow*& row) {
  const auto category = static_cast<ItemCategory>(loot.category);
  if (CheckLootRow(loot, inventory) != ItemsStatus::kOk) return false;
  const auto named = [&](std::string_view definition) {
    const auto* item = Definition(inventory, definition);
    if (!item) return false;
    auto* label = host.SetItemRow(placement, *item);
    if (!label) return false;
    row = label;
    return true;
  };
  switch (category) {
    case ItemCategory::kWeapon: {
      const auto* weapon = inventory.Weapon(loot.item);
      if (weapon == nullptr) return false;
      row = &host.SetRow(placement, WeaponName(*weapon));
      // decomp: the blade is read at blades[blade - 1]; blade 0 is not one.
      const auto part =
          inventory.HandleAt(Items::InventoryTable::kBlade, weapon->blade);
      const auto* blade = part ? inventory.Blade(*part) : nullptr;
      if (blade == nullptr) return false;
      row->row_icon = blade->category;
      return SetMaterialIcon(*row, blade->material, inventory);
    }
    case ItemCategory::kBlade: {
      const auto* blade = inventory.Blade(loot.item);
      if (blade == nullptr || !named(blade->definition)) return false;
      row->row_icon = blade->category;
      return SetMaterialIcon(*row, blade->material, inventory);
    }
    case ItemCategory::kGrip: {
      const auto* grip = inventory.Grip(loot.item);
      if (grip == nullptr || !named(grip->definition)) return false;
      row->row_icon = static_cast<std::uint8_t>(grip->category + kGripIconBase);
      return true;
    }
    case ItemCategory::kShield: {
      const auto* shield = inventory.Shield(loot.item);
      if (shield == nullptr || !named(shield->base.definition)) return false;
      row->row_icon = kShieldIcon;
      return SetMaterialIcon(*row, shield->base.material, inventory);
    }
    case ItemCategory::kArmor: {
      const auto* armor = inventory.Armor(loot.item);
      if (armor == nullptr || !named(armor->definition)) return false;
      row->row_icon =
          static_cast<std::uint8_t>(armor->category + kArmorIconBase);
      return SetMaterialIcon(*row, armor->material, inventory);
    }
    case ItemCategory::kGem: {
      const auto* gem = inventory.Gem(loot.item);
      if (gem == nullptr || !named(gem->definition)) return false;
      row->row_icon = kGemIcon;
      return true;
    }
    case ItemCategory::kMisc: {
      const auto* misc = inventory.Misc(loot.item);
      if (misc == nullptr || !named(misc->definition)) return false;
      row->count = misc->count;
      const auto* item = Definition(inventory, misc->definition);
      row->font_color = item && IsProtectedLoot(item->kind) ? 1 : 0;
      return true;
    }
    case ItemCategory::kManage:
      break;
  }
  return false;
}

void SlideRow(LootRow& loot, MenuRow& row) {
  if (loot.slide_step == 0) return;
  row.x = static_cast<std::int16_t>(row.x - (loot.slide_step * kSlideStepX));
  ++loot.slide_step;
  if (loot.slide_step == kSlideDone) row.gradient_state = 0;
}

void MarkRow(int visible_row, LootRow& loot, const LootCursor& cursor,
             std::uint8_t gradient, MenuRow& row) {
  row.gradient_state = gradient;
  row.unselectable = loot.state == 0 ? 1 : 0;
  SlideRow(loot, row);
  if (visible_row == 0 && cursor.offset != 0) row.is_scrollable = kRowScrollsUp;
  if (visible_row == kVisibleLootRows - 1 &&
      cursor.offset != cursor.count - kVisibleLootRows) {
    row.is_scrollable = kRowScrollsDown;
  }
  if (loot.state == kChosenRowState) {
    row.background_width = kChosenRowBackground;
  }
  if (loot.state > kChosenRowState) {
    row.x = static_cast<std::int16_t>(
        row.x + ((loot.state - kFirstIndentedRowState) * kIndentStepX));
  }
}

[[nodiscard]] RowPlacement PromptPlacement(int row, int y) {
  return {.row = row,
          .x = kPromptX,
          .y = y,
          .w = kPromptWidth,
          .background_width = 0};
}

bool SlidePromptRow(PromptHost& host, int row, int y, PromptText text) {
  auto* slid = host.SetRow(PromptPlacement(row, y), text);
  if (!slid) return false;
  slid->state = RowState::kSlideX;
  slid->target0 = kPromptTargetX;
  return true;
}

void SelectPromptRow(PromptHost& host, std::uint8_t selected) {
  host.Row(kFirstPromptRow + selected).selected = 1;
  host.Row(kFirstPromptRow + 1 - selected).selected = 0;
}

void FlyOutPromptRows(PromptHost& host) {
  host.FlyOutRight(kFirstPromptRow);
  host.FlyOutRight(kFirstPromptRow + 1);
}

std::int32_t ConfirmLeave(LeaveConfirmation& prompt, bool claimed,
                          const PromptInput& input, PromptHost& host) {
  FlyOutPromptRows(host);
  if (!input.information_shown) host.DismissInformationBox();
  if (prompt.choice == 0 && (input.pressed & kPromptCancelButton) == 0) {
    host.PlayDiscardSound();
    return claimed ? kLeaveClaimed : kLeaveUnclaimed;
  }
  host.PlayLeaveSound();
  return kStay;
}

std::optional<std::int32_t> ChooseLeave(LeaveConfirmation& prompt, bool claimed,
                                        const PromptInput& input,
                                        PromptHost& host) {
  if (prompt.choice > kNoChoice) return std::nullopt;
  SelectPromptRow(host, prompt.choice);
  if ((input.pressed & kPromptConfirmButtons) != 0) {
    return ConfirmLeave(prompt, claimed, input, host);
  }
  if ((input.repeat & kPromptToggleButtons) != 0) {
    host.PlayChangeSound();
    prompt.choice = static_cast<std::uint8_t>(kNoChoice - prompt.choice);
  }
  prompt.cursor_step =
      host.DrawCursor(prompt.cursor_step, kPromptCursorBase + prompt.choice);
  return 0;
}

[[nodiscard]] PromptText OrganizeInformation(const OrganizeMenu& menu) {
  if (menu.selected_row != 0) return PromptText::kOrganizeInventoryInfo;
  return menu.action == kDisassembleAction ? PromptText::kDisassembleInfo
                                           : PromptText::kOrganizeInfo;
}

std::optional<std::int32_t> ChooseOrganize(OrganizeMenu& menu,
                                           const PromptInput& input,
                                           PromptHost& host) {
  if (menu.selected_row > kOrganizeInventoryRow) return std::nullopt;
  SelectPromptRow(host, menu.selected_row);
  if ((input.pressed & kPromptConfirmButtons) != 0) {
    FlyOutPromptRows(host);
    if ((input.pressed & kPromptCancelButton) != 0) {
      host.PlayLeaveSound();
      return kStay;
    }
    host.PlaySelectSound();
    if (menu.selected_row == 0) {
      menu.selected_row = static_cast<std::uint8_t>(menu.action + 1);
    }
    return menu.selected_row;
  }
  if (menu.action != 0 && (input.repeat & kPromptToggleButtons) != 0) {
    host.PlayChangeSound();
    menu.selected_row =
        static_cast<std::uint8_t>(kOrganizeInventoryRow - menu.selected_row);
  }
  if (!host.ShowInformation(OrganizeInformation(menu), {})) {
    FlyOutPromptRows(host);
    host.DismissInformationBox();
    return kStay;
  }
  menu.cursor_step =
      host.DrawCursor(menu.cursor_step, kPromptCursorBase + menu.selected_row);
  return 0;
}
}  // namespace

// decomp: MENUB.PRG displayInventoryCapacities
// (src/MENU/MENUB.PRG/260.c:1018; was _displayInventoryCapacities), 8010837C
bool RenderBagCapacities(std::int32_t edge_x, const CapacityPanel& panel,
                         CapacityHost& host) {
  if (panel.capacities.size() < kListedCategories) return false;
  const auto preview = ReadPreview(panel);
  if (!preview) return false;
  host.DrawLabel(CapacityLabel::kGadgetBag, Xy(edge_x + kPanelLeft, kTitleY));
  for (std::uint8_t category = 0; category < kListedCategories; ++category) {
    DrawCategory(edge_x, panel, *preview, category, host);
  }
  DrawCommands(edge_x, panel, *preview, host);
  return true;
}

// decomp: MENUB.PRG displayCurrentLoot (src/MENU/MENUB.PRG/260.c:1194; was
// _displayCurrentLoot), 80108938
ItemsStatus RenderLootRows(std::int32_t x, LootRowsView& view,
                           const Items::InventoryModel& inventory,
                           LootRowsHost& host) {
  if (view.cursor.count > view.rows.size() ||
      view.cursor.offset > view.cursor.count) {
    return ItemsStatus::kSlotOutOfRange;
  }
  std::array<std::uint8_t, kVisibleLootRows> gradients{};
  for (int i = 0; i < kVisibleLootRows; ++i) {
    MenuRow& row = host.Row(kFirstLootMenuRow + i);
    gradients[static_cast<std::size_t>(i)] = row.gradient_state;
    row.state = RowState::kInactive;
  }
  const auto count = static_cast<int>(std::min<std::size_t>(
      view.cursor.count - view.cursor.offset, kVisibleLootRows));
  ItemsStatus status = ItemsStatus::kOk;
  for (int i = 0; i < count; ++i) {
    const std::size_t at = static_cast<std::size_t>(view.cursor.offset) + i;
    if (at >= view.rows.size()) {
      status = ItemsStatus::kSlotOutOfRange;
      break;
    }
    LootRow& loot = view.rows[at];
    MenuRow* row = &host.Row(kFirstLootMenuRow + i);
    const RowPlacement placement{.row = kFirstLootMenuRow + i,
                                 .x = kRowLeft - x,
                                 .y = kRowTop + (i * kRowStepY),
                                 .w = kRowWidth,
                                 .background_width = 0};
    if (loot.slide_step != 0 && !inventory.Check(loot.item)) {
      // The claimed item has moved owners; the menu already owns its text.
      row->state = RowState::kIdle;
      row->x = static_cast<std::int16_t>(placement.x);
      row->y = static_cast<std::int16_t>(placement.y);
    } else if (!FillItemRow(loot, placement, inventory, host, row)) {
      status = ItemsStatus::kSlotOutOfRange;
    }
    const auto previous = at - std::min(at, view.gradient_state_index);
    const auto gradient =
        at >= view.gradient_state_index && previous < gradients.size()
            ? gradients[previous]
            : std::uint8_t{0};
    MarkRow(i, loot, view.cursor, gradient, *row);
  }
  view.gradient_state_index = view.cursor.offset;
  return status;
}

// decomp: MENUB.PRG populateLootItem (src/MENU/MENUB.PRG/260.c:1321; was
// _populateLootItem), 80108E78
ItemsStatus ShowLootDescription(const LootRow& row,
                                const Items::InventoryModel& inventory,
                                DescriptionHost& host) {
  const auto status = CheckLootRow(row, inventory);
  if (status != ItemsStatus::kOk) return status;
  const auto direct = [&](std::string_view id) {
    const auto* item = Definition(inventory, id);
    if (!item) return ItemsStatus::kSlotOutOfRange;
    host.ShowItemHelp(item->help);
    return ItemsStatus::kOk;
  };
  if (const auto* misc = inventory.Misc(row.item))
    return direct(misc->definition);
  if (const auto* gem = inventory.Gem(row.item)) return direct(gem->definition);
  if (const auto* armor = inventory.Armor(row.item)) {
    const auto* item = Definition(inventory, armor->definition);
    if (item && item->kind == Content::ItemKind::kAccessory) {
      return direct(armor->definition);
    }
  }
  host.ShowEquipmentDescription(row.item, inventory);
  return ItemsStatus::kOk;
}

// decomp: MENUB.PRG discardItems (src/MENU/MENUB.PRG/260.c:1379; was
// _discardItems), 801090A4 (the init != 0 half)
ItemsStatus InitLeaveConfirmation(LeaveConfirmation& prompt,
                                  const LeaveContext& context,
                                  const Items::InventoryModel& inventory) {
  prompt.choice = kNoChoice;
  prompt.state = 0;
  if (context.count == 0) {
    prompt.state = kLeaveEmptyState;
    return ItemsStatus::kOk;
  }
  if (!context.claimed && context.single_entry) {
    prompt.state = kLeaveSingleEntryState;
    return ItemsStatus::kOk;
  }
  ItemsStatus status = ItemsStatus::kOk;
  const std::size_t count =
      std::min<std::size_t>(context.count, context.rows.size());
  if (count < context.count) status = ItemsStatus::kSlotOutOfRange;
  for (const auto& row : context.rows.first(count)) {
    if (row.category != static_cast<std::uint8_t>(ItemCategory::kMisc)) {
      continue;
    }
    const auto* item = inventory.Misc(row.item);
    if (item == nullptr) {
      status = ItemsStatus::kSlotOutOfRange;
      continue;
    }
    const auto* definition = Definition(inventory, item->definition);
    if (definition == nullptr) {
      status = ItemsStatus::kSlotOutOfRange;
      continue;
    }
    if (IsProtectedLoot(definition->kind)) {
      prompt.kept_item = definition->id;
      prompt.state = kLeaveKeyItemState;
    }
  }
  return status;
}

// decomp: MENUB.PRG discardItems (src/MENU/MENUB.PRG/260.c:1379; was
// _discardItems), 801090A4 (the per-frame half)
std::optional<std::int32_t> UpdateLeaveConfirmation(LeaveConfirmation& prompt,
                                                    bool claimed,
                                                    const PromptInput& input,
                                                    PromptHost& host) {
  switch (prompt.state) {
    case 0:
      if (!SlidePromptRow(host, kFirstPromptRow, kPromptFirstY,
                          PromptText::kOptionYes))
        return kStay;
      prompt.state = 1;
      break;
    case 1:
      if (!SlidePromptRow(host, kFirstPromptRow + 1, kPromptSecondY,
                          PromptText::kOptionNo)) {
        host.FlyOutRight(kFirstPromptRow);
        return kStay;
      }
      host.InitInformationTextBox();
      if (!host.ShowInformation(claimed ? PromptText::kItemsRemaining
                                        : PromptText::kDiscardAllConfirm,
                                {})) {
        FlyOutPromptRows(host);
        host.DismissInformationBox();
        return kStay;
      }
      prompt.state = 2;
      break;
    case 2:
      if (host.RowsIdle()) ++prompt.state;
      break;
    case kLeaveChoiceState:
      return ChooseLeave(prompt, claimed, input, host);
    case kLeaveEmptyState:
    case kLeaveSingleEntryState:
      return prompt.state - kLeaveResultBase;
    case kLeaveKeyItemState:
      host.InitInformationTextBox();
      if (!host.ShowInformation(PromptText::kInvalidDiscard,
                                prompt.kept_item)) {
        host.DismissInformationBox();
        return kStay;
      }
      prompt.state = kLeaveKeyItemState + 1;
      [[fallthrough]];
    case kLeaveKeyItemState + 1:
      if ((input.pressed & kPromptAnyFaceButtons) != 0) {
        host.PlayLeaveSound();
        return kStay;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENUB.PRG organizeInventory (src/MENU/MENUB.PRG/260.c:1513; was
// _organizeInventory), 80109444 (the loot != NULL half)
ItemsStatus InitOrganizeMenu(OrganizeMenu& menu, const LootRow& row,
                             const Items::InventoryModel& inventory,
                             PromptHost& host) {
  const bool misc =
      row.category == static_cast<std::uint8_t>(ItemCategory::kMisc);
  const auto status = CheckLootRow(row, inventory);
  if (status != ItemsStatus::kOk) return status;
  const auto* item = misc ? inventory.Misc(row.item) : nullptr;
  const auto* definition =
      item ? Definition(inventory, item->definition) : nullptr;
  if (misc && !definition) return ItemsStatus::kSlotOutOfRange;
  host.InitInformationBox();
  menu.category = row.category;
  menu.state = 0;
  menu.selected_row = 0;
  menu.action = 0;
  if (row.category == static_cast<std::uint8_t>(ItemCategory::kWeapon) ||
      row.category == static_cast<std::uint8_t>(ItemCategory::kShield)) {
    menu.action = kDisassembleAction;
  } else if (definition && !IsProtectedLoot(definition->kind)) {
    menu.action = kOrganizeStackAction;
  } else {
    menu.selected_row = kOrganizeInventoryRow;
  }
  if (menu.action != 0) {
    if (!SlidePromptRow(host, kFirstPromptRow, kPromptFirstY,
                        menu.action == kDisassembleAction
                            ? PromptText::kDisassemble
                            : PromptText::kOrganize)) {
      menu.state = kOrganizeRefused;
    }
  }
  return ItemsStatus::kOk;
}

// decomp: MENUB.PRG organizeInventory (src/MENU/MENUB.PRG/260.c:1513; was
// _organizeInventory), 80109444 (the per-frame half)
std::optional<std::int32_t> UpdateOrganizeMenu(OrganizeMenu& menu,
                                               const PromptInput& input,
                                               PromptHost& host) {
  switch (menu.state) {
    case 0:
      if (!SlidePromptRow(host, kFirstPromptRow + 1, kPromptSecondY,
                          PromptText::kOrganizeInventory)) {
        if (menu.action != 0) host.FlyOutRight(kFirstPromptRow);
        host.DismissInformationBox();
        return kStay;
      }
      menu.state = 1;
      break;
    case 1:
      if (host.RowsIdle()) ++menu.state;
      break;
    case 2:
      return ChooseOrganize(menu, input, host);
    case kOrganizeRefused:
      host.DismissInformationBox();
      return kStay;
    default:
      break;
  }
  return 0;
}
}  // namespace VS::Menu::Loot
