// Hand-maintained (tools/port/owned.csv).
#include "Menu/Setup/SetupScreen.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MaterialCatalog.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Items/Inventory.hpp"
#include "Menu/Setup/Assembly.hpp"
#include "Menu/Setup/Combination.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Menu::Setup {
namespace {
using Framework::MenuRow;
using Framework::PackXy;
using Framework::RowPlacement;
using Framework::RowState;
using Framework::RowText;
using Items::ItemCategory;

constexpr std::uint8_t kTerminator = Render::kTextTerminator;
constexpr std::size_t kMenu12OffsetBytes = 2;
constexpr std::size_t kByteBits = 8;
// An offset no MENU12 block reaches: a refused entry's.
constexpr std::size_t kMissingOffset = static_cast<std::size_t>(-1) / 4;

// The rows slide in from the right edge; the lists step 16 lines a row.
constexpr int kOffscreenX = 320;
constexpr int kRowPitch = 16;

// _drawOk: "OK" beside a row, pulsing with the blink phase.
constexpr int kOkX = 175;
constexpr int kOkTopY = 32;
constexpr int kBlinkAngleScale = 8;
constexpr int kBlinkShift = 5;
constexpr int kBlinkBase = 64;
constexpr std::uint32_t kGreyStep = 0x010101;

// _setMenuTitle.
constexpr int kTitleY = 18;
constexpr int kSubtitleY = 34;
constexpr int kTitleWidth = 140;
constexpr int kTitleBackground = 8;
constexpr int kTitleTargetX = 180;

// _initMenuItem's header, dropping in from the left.
constexpr RowPlacement kEquipmentHeader{
    .row = kHeaderRow,
    .x = -164,
    .y = 18,
    .w = 164,
    .background_width = 8,
};
constexpr int kHeaderTargetX = 16;

// The equipment details' commands.
constexpr int kAllStatPages = 7;
constexpr int kWeaponStatPages = 3;
constexpr int kHideStatPages = -1;
constexpr int kShowDpPp = 3;
constexpr int kShowDpOnly = 1;
constexpr int kHideDpPp = 4;
constexpr int kShowPanel = 1;
constexpr int kHidePanel = 2;

// The prompts: their rows slide to x 194 from y 146 (two choices) or 130
// (three); the cursor's main-menu positions start at 8 and 7.
constexpr int kPromptTargetX = 194;
constexpr int kPromptWidth = kOffscreenX - kPromptTargetX;
constexpr int kConfirmTopY = 146;
constexpr int kThreeChoiceTopY = 130;
constexpr int kConfirmChoices = 2;
constexpr int kThreeChoices = 3;
constexpr int kConfirmCursorBase = 8;
constexpr int kThreeChoiceCursorBase = 7;
constexpr std::uint8_t kPromptRowsAppeared = 2;
constexpr std::uint8_t kThreeChoiceRowsAppeared = 3;
constexpr std::uint8_t kPromptChoosing = 3;
constexpr std::uint8_t kThreeChoiceChoosing = 4;
constexpr int kChoiceUp = 2;
constexpr int kChooseYes = 1;
constexpr int kChooseNo = 2;
constexpr int kChooseCancel = 3;

// The item list.
constexpr RowPlacement kListHeader{
    .row = kItemListRow,
    .x = 155,
    .y = 18,
    .w = 165,
    .background_width = 0,
};
constexpr int kListTopY = 18;
constexpr int kListRowX = 169;
constexpr int kListRowWidth = 151;
constexpr std::uint8_t kListShown = 16;
constexpr std::uint8_t kListChoosing = 17;
constexpr int kListCursorX = 155;
constexpr int kListCursorTop = 10;
constexpr int kFirstRowCursorNudge = 14;
constexpr int kListScrollWindowEnd = kItemListVisibleRows - 1;
constexpr int kListScrollDownAt = 4;
constexpr std::uint8_t kScrollMore = 2;
constexpr std::uint8_t kScrollBack = 1;
constexpr int kListLeftNoSound = 2;
constexpr int kListLeftClosed = -3;
// The entries' flags: unselectable (bit 0), the outset count (bits 9-15,
// shown less 100), the material (16-18), an unused field (19-25) and the
// icon (26-31).
constexpr int kOutsetShift = 9;
constexpr int kOutsetMask = 0x7F;
constexpr int kOutsetBias = 100;
constexpr int kMaterialShift = 16;
constexpr int kMaterialMask = 7;
constexpr int kRowInfoShift = 19;
constexpr int kRowInfoMask = 0x7F;
constexpr int kIconShift = 26;
// The description chunk code that opens a copied description.
constexpr std::uint8_t kChunkCode = 0xF8;

// The selection screens: the title slides to x 16 at width 164, the chosen
// row to (155, 18); five component rows appear one a frame.
constexpr int kSelectedTitleWidth = 164;
constexpr int kSelectedTitleX = 16;
constexpr int kSelectedRowX = 155;
constexpr int kSelectedRowY = 18;
constexpr std::uint8_t kComponentRows = 5;
constexpr int kDisassemblyRowInfo = 0x19100;
constexpr int kDisassemblyTitle = 58;
constexpr int kRenameRowInfo = 0x1913C;
constexpr int kCategoryRowInfo = 0x239;
constexpr int kCategoryCountShift = 9;
constexpr int kCategoryRowFlags = 0x400000;
constexpr int kDisassemblySubtitleRow = 12;
constexpr int kConfirmIndexStride = 4;

// The workshop's top menu.
constexpr int kTopRowInfo = 0x135;
constexpr int kTopRows = 6;
constexpr int kTopBackgroundOt = 2046;
constexpr int kTopBackgroundBrightness = 128;
constexpr int kTopTitleX = 180;
// The top menu's rows, in order.
enum TopRow : std::uint8_t {
  kTopRowAssemble,
  kTopRowAttachGems,
  kTopRowDisassemble,
  kTopRowRename,
  kTopRowRepair,
  kTopRowCombine,
};
constexpr int kEquipMenu = 8;
constexpr int kRepairHoist = 4;
constexpr int kRepairInfoHeader = 3;
constexpr int kRepairPpDivisor = 100;
constexpr std::uint8_t kAccessoryCategory = 7;

// _loadObject.
constexpr int kMenuSequenceModel = 10;
constexpr int kShieldReload = 1;

// _disassembleMenu after the parts: the prompt for unequipped or equipped
// equipment, then Ashley's model reload.
constexpr std::uint8_t kDisassemblyConfirm = kScreenParts + 1;
constexpr std::uint8_t kDisassemblyReload = kDisassemblyConfirm + 2;
// _renameWeaponMenu after the parts: the prompt, then the rename screen.
constexpr std::uint8_t kRenameConfirm = kScreenParts + 1;
constexpr std::uint8_t kRenameStart = kRenameConfirm + 1;
// The top menu's repair row flies out (14).
constexpr int kRepairMenuRow = 14;

enum RepairStep : std::uint8_t {
  kRepairAsk,
  kRepairAnswer,
  kRepairApply,
  kRepairResult,
  kRepairLeave,
};

enum TopStep : std::uint8_t {
  kTopEnter,
  kTopTitle,
  kTopRowsStep,
  kTopChoose,
  kTopAssembly,
  kTopGems,
  kTopDisassembly,
  kTopRename,
  kTopRepair,
  kTopCombination,
  kTopReturn,
  kTopLeave,
};

std::span<const std::uint8_t> TerminatorText() {
  static constexpr std::array<std::uint8_t, 1> kEmpty{kTerminator};
  return kEmpty;
}

// Copies at most `count` bytes of `source` into `target`, padding with the
// terminator.
void CopyPadded(std::span<std::uint8_t> target,
                std::span<const std::uint8_t> source) {
  const std::size_t copied = std::min(source.size(), target.size());
  std::copy_n(source.begin(), copied, target.begin());
  std::fill(target.begin() + static_cast<std::ptrdiff_t>(copied), target.end(),
            kTerminator);
}

void ApplyListFlags(MenuRow& row, std::int32_t flags) {
  row.unselectable = static_cast<std::uint8_t>(flags & 1);
  row.row_icon = static_cast<std::uint8_t>(flags >> kIconShift);
  const int outset = (flags >> kOutsetShift) & kOutsetMask;
  if (outset != 0) {
    row.outset_icon = static_cast<std::uint8_t>(outset - kOutsetBias);
  }
  row.material =
      static_cast<std::uint8_t>((flags >> kMaterialShift) & kMaterialMask);
}

std::uint8_t RowInfo(std::int32_t flags) {
  return static_cast<std::uint8_t>((flags >> kRowInfoShift) & kRowInfoMask);
}

void SlideOutPrompt(Context& context, int action, int rows) {
  if (action == kChooseNo) {
    context.host.PlaySound(MenuSound::kLeave);
  }
  for (int i = 0; i < rows; ++i) {
    context.host.FlyOutRowRight(kPromptRow + i);
  }
}

// The pad's answer to a prompt: Triangle cancels, Cross says no, Circle
// takes the choice; 0 otherwise.
int PromptAnswer(const Framework::Buttons& buttons, int selected) {
  if (Pressed(buttons, pad::kTriangle)) {
    return kChooseCancel;
  }
  if (Pressed(buttons, pad::kCross)) {
    return kChooseNo;
  }
  if (Pressed(buttons, pad::kCircle)) {
    return selected + 1;
  }
  return 0;
}

ItemListState& List(Context& context) { return context.state.item_list; }

void RefuseList(Context& context) {
  auto& list = List(context);
  list = {};
  list.selection = -2;
  context.state.available_items.clear();
}

MenuRow* PlacePartEntry(Context& context, const RowPlacement& placement,
                        std::size_t index) {
  const auto& list = List(context);
  const auto& name = list.labels[index].name;
  if (name.empty()) {
    return &context.host.SetMenuItem(placement, list.items[index].name);
  }
  auto* row = context.host.ItemRows().SetMenuItemLabel(placement, name);
  if (!row) RefuseList(context);
  return row;
}

// The six visible rows after the window moved, with each entry's gradient.
void RedrawListWindow(Context& context, int previous_window) {
  ItemListState& list = List(context);
  std::vector<std::uint8_t> saved(list.items.size());
  const int visible = std::min<int>(list.count, kItemListVisibleRows);
  for (int i = 1; i < visible; ++i) {
    const int index = i + previous_window;
    const auto entry = static_cast<std::size_t>(index);
    if (entry < saved.size()) {
      saved[entry] = context.host.MenuItem(i + kItemListRow).gradient_state;
    }
  }
  for (int i = 1;;) {
    const int index = i + list.window;
    const auto entry = static_cast<std::size_t>(index);
    if (entry >= list.items.size()) {
      context.host.Refuse(
          std::format("item list entry {} outside the list", entry));
      break;
    }
    auto* row = PlacePartEntry(context,
                               {.row = i + kItemListRow,
                                .x = kListRowX,
                                .y = i * kRowPitch + kListTopY,
                                .w = kListRowWidth,
                                .background_width = 0},
                               entry);
    if (!row) return;
    row->gradient_state = saved[entry];
    ApplyListFlags(*row, list.items[entry].flags);
    ++i;
    if (i == list.count) {
      break;
    }
    if (i == kItemListVisibleRows) {
      if (list.window + kItemListVisibleRows < list.count) {
        row->is_scrollable = kScrollMore;
      }
      break;
    }
  }
  if (list.window != 0) {
    context.host.MenuItem(kItemListRow + 1).is_scrollable = kScrollBack;
  }
}

void MoveListUp(ItemListState& list) {
  if (list.count < kItemListVisibleRows + 1 || list.window == 0) {
    if (list.selection != 0) {
      --list.selection;
    }
  } else if (list.selection == 2) {
    --list.window;
  } else {
    --list.selection;
  }
}

void MoveListDown(ItemListState& list) {
  if (list.count < kItemListVisibleRows + 1) {
    if (list.selection < list.count - 1) {
      ++list.selection;
    }
  } else if (list.window == list.count - kItemListVisibleRows) {
    if (list.selection < kListScrollWindowEnd) {
      ++list.selection;
    }
  } else if (list.selection == kListScrollDownAt) {
    ++list.window;
  } else {
    ++list.selection;
  }
}

// _navigateItemsList's step 17: the pad over the shown list.
void ChooseListEntry(Context& context, int flags, int previous_selection) {
  ItemListState& list = List(context);
  const Framework::Buttons buttons = context.host.Input();
  MenuRow& current = context.host.MenuItem(list.selection + kItemListRow);
  if (Pressed(buttons, pad::kTriangle)) {
    if ((flags & kListLeftNoSound) == 0) {
      context.host.PlaySound(MenuSound::kLeave);
    }
    list.open = false;
    list.selection = kListLeftClosed;
    return;
  }
  if (Pressed(buttons, pad::kCircle)) {
    if (current.unselectable == 0) {
      list.open = false;
      list.selection = previous_selection;
      if (flags != 0) {
        context.host.PlaySoundEffect(
            previous_selection == 0 ? sfx::kListFirstChoice : sfx::kListChoice);
      }
      return;
    }
    context.host.PlaySound(MenuSound::kInvalid);
  }
  current.selected = 0;
  if (Pressed(buttons, pad::kCross)) {
    context.host.PlaySound(MenuSound::kLeave);
    list.open = false;
    list.selection = -2;
    return;
  }
  const int previous_window = list.window;
  if (Repeated(buttons, pad::kUp)) {
    MoveListUp(list);
  }
  if (Repeated(buttons, pad::kDown)) {
    MoveListDown(list);
  }
  const int entry = list.selection + list.window;
  if (previous_selection != entry) {
    context.host.PlaySound(MenuSound::kChange);
    if (list.window != previous_window) {
      RedrawListWindow(context, previous_window);
      if (!list.open) return;
    }
    list.row_info_unused =
        RowInfo(list.items[static_cast<std::size_t>(entry)].flags);
  }
  context.host.MenuItem(list.selection + kItemListRow).selected = 1;
  int position = (((list.selection * kRowPitch) + kListCursorTop)
                  << Framework::kHalfwordShift) |
                 kListCursorX;
  if (list.selection == 0) {
    position -= kFirstRowCursorNudge;
  }
  list.cursor = static_cast<std::uint8_t>(context.host.DrawCursor(
      list.cursor, static_cast<std::uint32_t>(position)));
}

void ShowListRow(Context& context) {
  ItemListState& list = List(context);
  const auto& entry = list.items[list.step];
  auto* row = PlacePartEntry(context,
                             {.row = list.step + kItemListRow,
                              .x = kOffscreenX,
                              .y = (list.step * kRowPitch) + kListTopY,
                              .w = kListRowWidth,
                              .background_width = 0},
                             list.step);
  if (!row) return;
  row->state = RowState::kSlideX;
  row->target0 = kListRowX;
  ApplyListFlags(*row, entry.flags);
  ++list.step;
  if (list.step == kItemListVisibleRows) {
    if (list.count >= kItemListVisibleRows + 1) {
      row->is_scrollable = kScrollMore;
    }
    list.step = kListShown;
  }
}

void ListEquipment(Context& context, EquipmentRows& rows, bool is_shield,
                   std::size_t description_offset) {
  context.state.available_items.assign(1, std::nullopt);
  for (const Items::ItemHandle item :
       OrderedItems(context, is_shield ? ItemCategory::kShield
                                       : ItemCategory::kWeapon)) {
    FormatEquipmentRow(context, rows, is_shield, item,
                       rows.descriptions[rows.count]);
    rows.texts[rows.count].description =
        Menu12Text(context, description_offset);
    if (is_shield) {
      const auto* shield = context.host.Inventory().Shield(item);
      if (shield == nullptr) continue;
      if (std::ranges::none_of(
              shield->gems, [](const auto& gem) { return gem.has_value(); })) {
        rows.texts[rows.count].description =
            Menu12Text(context, menu12::kNoGems);
        rows.types[rows.count] |= 1;
      }
    }
    ++rows.count;
    context.state.available_items.push_back(item);
  }
}

void CreateEquipmentRows(Context& context, const EquipmentRows& rows,
                         int row_info) {
  CreateMenuRows(context, row_info, std::span(rows.texts).first(rows.count),
                 std::span(rows.types).first(rows.count));
}

void RepairDurability(std::uint16_t max_dp, std::uint16_t& current_dp,
                      std::uint16_t& current_pp) {
  const int cost = (max_dp - current_dp) / kRepairPpDivisor;
  const int remaining = current_pp - cost;
  current_dp = max_dp;
  current_pp = static_cast<std::uint16_t>(remaining >= 0 ? remaining : 0);
}

// _repairMenu's step 2: every listed blade, shield and armor piece back to
// full DP for PP, and Ashley's equipped pieces refreshed.
bool RepairEverything(Context& context) {
  auto& inventory = context.host.Inventory();
  std::vector<Items::ItemUpdate> repairs;
  std::vector<Items::ItemHandle> weapons;
  std::vector<Items::ItemHandle> shields;
  std::vector<std::pair<int, Items::ItemHandle>> armor;
  for (const auto handle : OrderedItems(context, ItemCategory::kBlade)) {
    auto blade = *inventory.Blade(handle);
    auto& durability = blade.durability;
    RepairDurability(durability.max_dp, durability.dp, durability.pp);
    repairs.push_back({handle, std::move(blade)});
  }
  for (const auto handle : OrderedItems(context, ItemCategory::kWeapon)) {
    if (inventory.Weapon(handle)->equipped) weapons.push_back(handle);
  }
  for (const auto handle : OrderedItems(context, ItemCategory::kShield)) {
    const auto& shield = *inventory.Shield(handle);
    auto base = shield.base;
    auto& durability = base.durability;
    RepairDurability(durability.max_dp, durability.dp, durability.pp);
    repairs.push_back({handle, std::move(base)});
    if (shield.equipped) shields.push_back(handle);
  }
  for (const auto handle : OrderedItems(context, ItemCategory::kArmor)) {
    auto part = *inventory.Armor(handle);
    if (part.category == kAccessoryCategory) continue;
    auto& durability = part.durability;
    RepairDurability(durability.max_dp, durability.dp, durability.pp);
    if (part.worn_limb != Items::kNotWorn) {
      armor.emplace_back(part.worn_limb - 1, handle);
    }
    repairs.push_back({handle, std::move(part)});
  }
  const auto repaired = inventory.Update(repairs);
  if (!repaired) {
    context.host.Refuse(repaired.error());
    return false;
  }
  for (const auto handle : weapons) context.host.EquipWeapon(handle);
  for (const auto handle : shields) context.host.EquipShield(handle);
  for (const auto& [limb, handle] : armor) {
    context.host.EquipArmor(limb, handle);
  }
  return true;
}

void CreateTopRows(Context& context) {
  std::array<RowText, kTopRows> texts{};
  std::span<std::int32_t> types = context.host.RowTypes();
  if (types.size() < texts.size()) {
    context.host.Refuse("row type buffer shorter than the top menu");
    return;
  }
  for (std::size_t i = 0; i < texts.size(); ++i) {
    const int entry = static_cast<int>(i) * 2;
    texts[i] = {
        .name = Menu12Entry(context, entry + menu12::kAssembleWeaponsIndex),
        .description =
            Menu12Entry(context, entry + menu12::kAssembleWeaponsDescIndex)};
    types[i] = 0;
  }
  const int weapons = Items::Inventory::CountItems(ItemCategory::kWeapon,
                                                   context.host.Inventory());
  if (weapons >= context.host.Inventory().Policy().Capacity(
                     Items::InventoryTable::kWeapon)) {
    texts[kTopRowAssemble].description =
        Menu12Text(context, menu12::kWeaponsFull);
    types[kTopRowAssemble] = 1;
  }
  if (weapons == 0) {
    texts[kTopRowRename].description = Menu12Text(context, menu12::kNoWeapons);
    types[kTopRowRename] = 1;
  }
  const int workshop = context.host.CurrentWorkshop();
  context.state.combination.workshop = static_cast<std::uint8_t>(workshop);
  if (workshop == 0) {
    // Only disassembly, renaming and gem attachment work outside a workshop.
    for (const TopRow row : {kTopRowRepair, kTopRowCombine, kTopRowAssemble}) {
      texts[row].description = Menu12Text(context, menu12::kNotInWorkshop);
      types[row] = 1;
    }
  }
  const int memory = context.host.CursorMemory();
  if (!context.state.first_entry) {
    context.host.SetCursorMemory(1);
  }
  context.state.first_entry = false;
  CreateMenuRows(context, kTopRowInfo, texts, types.first(texts.size()));
  context.host.SetCursorMemory(memory);
}

void OpenTopEntry(Context& context, int selected, std::uint8_t& step) {
  switch (selected) {
    case kTopRowAssemble:
      UpdateAssembly(context, true);
      step = kTopAssembly;
      break;
    case kTopRowAttachGems:
      UpdateGemCategoryMenu(context, true);
      step = kTopGems;
      break;
    case kTopRowDisassemble:
      UpdateDisassemblyCategory(context, true);
      step = kTopDisassembly;
      break;
    case kTopRowRename:
      UpdateWeaponRename(context, true);
      step = kTopRename;
      break;
    case kTopRowRepair:
      UpdateRepair(context, true);
      step = kTopRepair;
      break;
    case kTopRowCombine:
      UpdateCombinationCategory(context, true);
      step = kTopCombination;
      break;
    default:
      break;
  }
}

void ChooseTopEntry(Context& context, std::uint8_t& step) {
  const int selected = context.host.SelectedRow();
  UpdateListInformation(context, selected);
  const int choice = selected + 1;
  if (choice == 0) {
    return;
  }
  if (choice > 0) {
    OpenTopEntry(context, selected, step);
    return;
  }
  context.host.ClearMenuExcept(kNoRow);
  if (choice == -2) {
    context.host.CloseInformationTextBox();
    step = kTopLeave;
  } else {
    context.host.ReturnFromSetup(0);
    step = kTopEnter;
  }
}

// The submenus' results: -2 leaves the workshop, anything else returns to
// its top menu.
void FinishSubmenu(int result, std::uint8_t& step) {
  if (result != 0) {
    step = result == -2 ? kTopLeave : kTopReturn;
  }
}

void FinishAssembly(Context& context, int result, std::uint8_t& step) {
  if (result == 0) {
    return;
  }
  if (result == -2) {
    step = kTopLeave;
    return;
  }
  step = kTopReturn;
  if (result == 1) {
    context.host.OpenMenu(kEquipMenu);
    context.host.DismissInformationBox();
  } else {
    context.host.InitializeInformationBox();
  }
}

void FinishRename(Context& context, int result, std::uint8_t& step) {
  if (result == 0) {
    return;
  }
  if (result == -2) {
    step = kTopLeave;
    return;
  }
  step = kTopReturn;
  if (result == 1) {
    context.host.OpenMenu(kEquipMenu);
  }
}

void EnterTop(Context& context, std::uint8_t& step) {
  for (std::uint8_t category = 0;
       category <= static_cast<std::uint8_t>(ItemCategory::kMisc); ++category) {
    const auto status = Items::Inventory::RebuildDisplayIndices(
        static_cast<ItemCategory>(category), context.host.Inventory());
    if (!status) {
      context.host.Refuse(status.error());
    }
  }
  context.host.SetBackgroundPriority(kTopBackgroundOt,
                                     kTopBackgroundBrightness);
  const MenuRow& title = context.host.MenuItem(kTitleRow);
  if (title.state != RowState::kIdle || title.x != kTopTitleX) {
    SetTitleRow(context, kTitleRow, menu12::kSetup);
  }
  step = kTopRowsStep;
}

int DisassemblyConfirmed(Context& context, int confirmation) {
  EquipmentScreenState& screen = context.state.disassembly;
  switch (confirmation) {
    case kChooseYes:
      if (!context.state.combining_item) return -1;
      if (screen.is_shield) {
        if (!DetachShieldGems(context, *context.state.combining_item)) {
          return -1;
        }
      } else {
        if (!DisassembleWeapon(context, *context.state.combining_item)) {
          return -1;
        }
      }
      context.host.PlaySoundEffect(sfx::kDisassemble);
      if (screen.step == kDisassemblyConfirm) {
        return -1;
      }
      if (screen.is_shield) {
        context.host.UnequipShield();
      } else {
        context.host.UnequipWeapon();
      }
      screen.step = kDisassemblyReload;
      break;
    case kChooseNo:
      screen.step = kScreenTitle;
      break;
    case kChooseCancel:
      return LeaveItemSelection(context, false);
    default:
      break;
  }
  return 0;
}

// _disassembleMenu's step 4: the parts appear, then the prompt (asked twice
// over for equipped equipment).
int AskDisassembly(Context& context) {
  EquipmentScreenState& screen = context.state.disassembly;
  const auto item = context.state.combining_item;
  if (!item || !CheckItem(context, *item,
                          screen.is_shield ? Items::InventoryTable::kShield
                                           : Items::InventoryTable::kWeapon)) {
    return LeaveItemSelection(context, false);
  }
  if (screen.appear_step < kComponentRows) {
    ++screen.appear_step;
    if (screen.is_shield) {
      Framework::CreateShieldGemRow(context.host.ItemRows(), screen.appear_step,
                                    *item, true);
    } else {
      Framework::CreateWeaponComponentRow(context.host.ItemRows(),
                                          screen.appear_step, *item, true);
    }
    return 0;
  }
  const auto& inventory = context.host.Inventory();
  const int equipped = screen.is_shield ? inventory.Shield(*item)->equipped
                                        : inventory.Weapon(*item)->equipped;
  UpdateConfirmationPrompt(context, true);
  context.host.SetInformationMessage(Menu12Entry(
      context, (screen.is_shield ? kConfirmIndexStride : 0) +
                   menu12::kDisassembleWeaponConfirmIndex + (equipped != 0)));
  screen.step = static_cast<std::uint8_t>(equipped + kDisassemblyConfirm);
  return 0;
}
}  // namespace

std::span<const std::uint8_t> Menu12Text(Context& context, std::size_t offset) {
  const std::span<const std::uint8_t> text = context.host.Menu12();
  if (offset >= text.size() / kMenu12OffsetBytes) {
    context.host.Refuse(std::format("MENU12 offset {} outside the {}-byte text",
                                    offset, text.size()));
    return {};
  }
  return text.subspan(offset * kMenu12OffsetBytes);
}

std::size_t Menu12EntryOffset(Context& context, int index) {
  const std::span<const std::uint8_t> text = context.host.Menu12();
  const auto byte = static_cast<std::size_t>(index) * kMenu12OffsetBytes;
  if (index < 0 || byte + 1 >= text.size()) {
    context.host.Refuse(std::format("MENU12 entry {} outside the {}-byte text",
                                    index, text.size()));
    return kMissingOffset;
  }
  return static_cast<std::size_t>(text[byte] | (text[byte + 1] << kByteBits));
}

std::span<const std::uint8_t> Menu12Entry(Context& context, int index) {
  const std::size_t offset = Menu12EntryOffset(context, index);
  return offset == kMissingOffset ? std::span<const std::uint8_t>{}
                                  : Menu12Text(context, offset);
}

bool CheckReference(Context& context, int reference, std::size_t count,
                    std::string_view table) {
  if (reference < 1 || static_cast<std::size_t>(reference) > count) {
    context.host.Refuse(std::format("{} reference {} outside the {}-slot table",
                                    table, reference, count));
    return false;
  }
  return true;
}

bool CheckItem(Context& context, Items::ItemHandle item,
               Items::InventoryTable table) {
  const auto checked = context.host.Inventory().Check(item);
  if (!checked) {
    context.host.Refuse(checked.error());
    return false;
  }
  if (item.table != table) {
    context.host.Refuse(
        std::format("expected a {} item", Items::InventoryTableName(table)));
    return false;
  }
  return true;
}

std::vector<Items::ItemHandle> OrderedItems(Context& context,
                                            ItemCategory category) {
  const auto& inventory = context.host.Inventory();
  std::vector<Items::ItemHandle> items;
  for (const auto token : Items::Inventory::DisplayOrder(inventory, category)) {
    if (token == 0) continue;
    const auto item =
        Items::Inventory::ReferenceItem(inventory, category, token);
    if (!item) {
      context.host.Refuse(item.error());
    } else {
      items.push_back(*item);
    }
  }
  return items;
}

std::uint8_t MaterialIndex(Context& context, std::string_view material) {
  const auto* definition = context.host.Inventory().Items().Material(material);
  const auto appearance = definition == nullptr
                              ? std::nullopt
                              : Content::MaterialAppearance(*definition);
  if (!appearance) {
    context.host.Refuse(
        std::format("unknown workshop material appearance '{}'", material));
    return 0;
  }
  return *appearance;
}

std::span<const std::uint8_t> RowTextBytes(
    Context& context, std::optional<Framework::TextRef> text,
    std::span<const std::uint8_t> buffer,
    std::span<const std::uint8_t> weapon_name) {
  if (!text) {
    return {};
  }
  const auto tail = [&context, &text](std::span<const std::uint8_t> table) {
    if (text->offset >= table.size()) {
      context.host.Refuse(
          std::format("row text at {} outside its table", text->offset));
      return std::span<const std::uint8_t>{};
    }
    return table.subspan(text->offset);
  };
  switch (text->source) {
    case Framework::TextSource::kEmpty:
      return TerminatorText();
    case Framework::TextSource::kHelp:
      return tail(context.host.ItemRows().HelpText());
    case Framework::TextSource::kNames:
      return tail(context.host.ItemRows().NameText());
    case Framework::TextSource::kBuffer:
      return tail(buffer);
    case Framework::TextSource::kWeaponName:
      if (text->item) {
        const auto* weapon = context.host.Inventory().Weapon(*text->item);
        if (weapon != nullptr) {
          return {reinterpret_cast<const std::uint8_t*>(weapon->name.data()),
                  weapon->name.size()};
        }
        context.host.Refuse("weapon name refers to a stale or foreign item");
        return {};
      }
      return weapon_name;
    case Framework::TextSource::kNone:
      break;
  }
  return {};
}

void ApplyRowText(Context& context, Framework::RowText& row,
                  const Framework::ItemRowText& text,
                  std::span<const std::uint8_t> buffer) {
  row.name_id = text.name_id;
  row.help_id = text.help_id;
  if (text.name) {
    row.name = RowTextBytes(context, text.name, buffer);
  }
  if (text.description) {
    row.description = RowTextBytes(context, text.description, buffer);
  }
}

void ShowPartInformation(Context& context, const Framework::ItemRowText& text,
                         std::span<const std::uint8_t> buffer,
                         std::span<const std::uint8_t> prompt) {
  if (text.help_id) {
    context.host.ShowItemHelp(*text.help_id,
                              RowTextBytes(context, text.description, buffer));
    return;
  }
  context.host.SetInformationMessage(
      text.description ? RowTextBytes(context, text.description, buffer)
                       : prompt);
}

void FormatEquipmentRow(Context& context, EquipmentRows& rows, bool is_shield,
                        Items::ItemHandle item,
                        std::span<std::uint8_t> buffer) {
  if (rows.count >= rows.texts.size()) {
    context.host.Refuse("equipment list full");
    return;
  }
  const std::size_t row = rows.count;
  Framework::ItemRowsHost& item_rows = context.host.ItemRows();
  const auto& inventory = context.host.Inventory();
  if (!CheckItem(context, item,
                 is_shield ? Items::InventoryTable::kShield
                           : Items::InventoryTable::kWeapon)) {
    return;
  }
  Framework::ItemRowText text;
  if (is_shield) {
    text = Framework::FormatInventoryShieldRow(item_rows, item, buffer);
  } else {
    const auto& weapon = *inventory.Weapon(item);
    std::ranges::transform(weapon.name, rows.names[row].begin(),
                           [](char c) { return static_cast<std::uint8_t>(c); });
    text = Framework::FormatInventoryWeaponRow(item_rows, item, buffer);
  }
  rows.texts[row] = {
      .name = RowTextBytes(context, text.name, buffer, rows.names[row]),
      .description = RowTextBytes(context, text.description, buffer),
      .name_id = text.name_id,
      .help_id = text.help_id};
  rows.types[row] = static_cast<std::int32_t>(text.row_type);
}

int PickEquipmentRow(Context& context, EquipmentScreenState& screen) {
  screen.selected_row = context.host.SelectedRow() + 1;
  if (screen.selected_row == 0) {
    return 0;
  }
  context.host.ClearMenuExcept(kNoRow);
  if (screen.selected_row < 0) {
    return screen.selected_row;
  }
  const auto index = static_cast<std::size_t>(screen.selected_row);
  if (index >= context.state.available_items.size() ||
      !context.state.available_items[index]) {
    context.host.Refuse("equipment selection is outside the list");
    return -1;
  }
  screen.item = context.state.available_items[index];
  if (!CheckItem(context, *screen.item,
                 screen.is_shield ? Items::InventoryTable::kShield
                                  : Items::InventoryTable::kWeapon)) {
    return -1;
  }
  screen.menu_row = context.host.SelectedMenuRow();
  MenuRow& title = context.host.MenuItem(kTitleRow);
  title.state = RowState::kSlideX;
  title.w = kSelectedTitleWidth;
  title.target0 = kSelectedTitleX;
  MenuRow& chosen = context.host.MenuItem(screen.menu_row);
  chosen.state = RowState::kSlideXy;
  chosen.target0 = kSelectedRowX;
  chosen.target1 = kSelectedRowY;
  ++screen.step;
  return 0;
}

ItemSelection SettleEquipmentRow(Context& context,
                                 const EquipmentScreenState& screen, int icon) {
  if (!screen.item ||
      !CheckItem(context, *screen.item,
                 screen.is_shield ? Items::InventoryTable::kShield
                                  : Items::InventoryTable::kWeapon)) {
    context.state.combining_item.reset();
    return std::nullopt;
  }
  context.host.MenuItem(kTitleRow).row_icon = static_cast<std::uint8_t>(icon);
  MoveMenuRow(context, kTitleRow, kHeaderRow);
  MoveMenuRow(context, screen.menu_row, kDetailRow);
  context.state.combining_item = screen.item;
  return screen.item;
}

std::span<std::uint8_t> NextPartBuffer(PartListRows& rows) {
  if (rows.count >= rows.buffers.size()) {
    return {};
  }
  return rows.buffers[rows.count];
}

bool AddPartRow(Context& context, PartListRows& rows,
                const Framework::ItemRowText& text, ItemSelection item) {
  if (rows.count >= rows.texts.size()) {
    context.host.Refuse("part list full");
    return false;
  }
  const std::size_t row = rows.count;
  rows.texts[row] = {.name = TerminatorText(), .description = TerminatorText()};
  ApplyRowText(context, rows.texts[row], text, rows.buffers[row]);
  rows.types[row] = static_cast<std::int32_t>(text.row_type);
  if (row == 0) context.state.available_items.clear();
  context.state.available_items.push_back(item);
  ++rows.count;
  return true;
}

void AddPlaceholderRow(Context& context, PartListRows& rows,
                       std::size_t name_offset,
                       std::size_t description_offset) {
  if (rows.count >= rows.texts.size()) {
    context.host.Refuse("part list full");
    return;
  }
  const std::size_t row = rows.count;
  rows.texts[row] = {.name = Menu12Text(context, name_offset),
                     .description = Menu12Text(context, description_offset)};
  rows.types[row] = 1;
  if (row == 0) context.state.available_items.clear();
  context.state.available_items.push_back(std::nullopt);
  ++rows.count;
}

void MarkLastPartInvalid(Context& context, PartListRows& rows,
                         std::size_t description_offset) {
  if (rows.count == 0) {
    return;
  }
  rows.texts[rows.count - 1].description =
      Menu12Text(context, description_offset);
  rows.texts[rows.count - 1].help_id.reset();
  rows.types[rows.count - 1] |= 1;
}

void ShowPartList(Context& context, const PartListRows& rows) {
  const std::span<std::int32_t> shared = context.host.RowTypes();
  std::ranges::copy(
      std::span(rows.types).first(std::min(rows.count, shared.size())),
      shared.begin());
  BuildItemList(context, std::span(rows.texts).first(rows.count),
                std::span(rows.types).first(rows.count));
}

ItemSelection ListedPart(Context& context) {
  const ItemListState& list = List(context);
  const std::size_t row = static_cast<std::size_t>(list.window) +
                          static_cast<std::size_t>(std::max(list.selection, 0));
  if (list.selection < 0 || row >= context.state.available_items.size()) {
    context.host.Refuse(std::format("listed part {} outside the list", row));
    return std::nullopt;
  }
  const auto item = context.state.available_items[row];
  if (item) {
    const auto checked = context.host.Inventory().Check(*item);
    if (!checked) {
      context.host.Refuse(checked.error());
      return std::nullopt;
    }
  }
  return item;
}

int ChoosePart(Context& context, int& selected_row, ItemSelection& chosen,
               std::uint8_t& step) {
  const ItemListState& list = List(context);
  const auto highlighted = static_cast<std::size_t>(list.selection) +
                           static_cast<std::size_t>(list.window);
  const auto types = context.host.RowTypes();
  if (highlighted < list.items.size() && !types.empty()) {
    const auto visible = highlighted < types.size() ? highlighted : 0;
    types[visible] = list.items[highlighted].flags;
    context.host.UpdateInformationVisibility(static_cast<int>(visible),
                                             list.step);
  }
  UpdateItemList(context, kListLeftNoSound);
  selected_row = GetSelectedItemRow(context.state) + 1;
  if (selected_row == 0) {
    return 0;
  }
  context.host.ClearMenuExcept(kNoRow);
  if (selected_row == -2) {
    return -2;
  }
  if (selected_row > 0) {
    const auto row = static_cast<std::size_t>(selected_row - 1);
    if (row >= context.state.available_items.size()) {
      context.host.Refuse(std::format("chosen part {} outside the list", row));
      selected_row = -1;
    } else {
      chosen = context.state.available_items[row];
      if (chosen) {
        const auto checked = context.host.Inventory().Check(*chosen);
        if (!checked) {
          context.host.Refuse(checked.error());
          chosen.reset();
        }
      }
      selected_row = chosen ? 1 : -1;
    }
  }
  step = 2;
  return 0;
}

void CreateCategoryRows(Context& context, CategoryState& menu, int row_info,
                        std::span<const RowText> texts,
                        std::span<const std::int32_t> row_types) {
  const int memory = context.host.CursorMemory();
  if (!menu.keep_cursor) {
    context.host.SetCursorMemory(1);
  }
  menu.keep_cursor = false;
  CreateMenuRows(context, row_info, texts, row_types);
  context.host.SetCursorMemory(memory);
  menu.step = kCategoryChoose;
}

void UpdateListInformation(Context& context, int selected) {
  if (selected < kNoRow) {
    return;
  }
  const int row = context.host.HighlightedRow();
  const auto types = context.host.RowTypes();
  const auto& saved = context.state.menu_row_types;
  if (row >= 0 && static_cast<std::size_t>(row) < saved.size() &&
      !types.empty()) {
    const auto index = static_cast<std::size_t>(row) < types.size()
                           ? static_cast<std::size_t>(row)
                           : 0;
    types[index] = saved[static_cast<std::size_t>(row)];
    context.host.UpdateInformationVisibility(static_cast<int>(index),
                                             context.host.ItemsListRow());
  } else {
    context.host.UpdateInformationVisibility(row, context.host.ItemsListRow());
  }
}

void CreateMenuRows(Context& context, int row_info,
                    std::span<const RowText> texts,
                    std::span<const std::int32_t> row_types) {
  context.state.menu_row_types.assign(row_types.begin(), row_types.end());
  context.host.CreateMenuRows(row_info, texts, row_types);
}

void ReturnToCategory(Context& context, CategoryState& menu, int subtitle_row,
                      std::size_t subtitle_offset) {
  if (context.host.RowsIdle()) {
    context.host.InitializeInformationBox();
    SetTitleRow(context, kTitleRow, menu12::kSetup);
    SetTitleRow(context, subtitle_row, subtitle_offset);
    menu.step = kCategoryRows;
  }
}

// decomp: MENUC.PRG drawOk (src/MENU/MENUC.PRG/168.c:29; was _drawOk)
void DrawConfirmationLabel(Context& context, int row, int brightness) {
  const std::int32_t level =
      (Core::Math::Sine(brightness * kBlinkAngleScale) >> kBlinkShift) +
      kBlinkBase;
  context.host.DrawConfirmationText(
      PackXy(kOkX, (row * kRowPitch) + kOkTopY),
      static_cast<std::uint32_t>(level) * kGreyStep);
}

// decomp: MENUC.PRG setMenuTitle (src/MENU/MENUC.PRG/168.c:39; was
// _setMenuTitle)
void SetTitleRow(Context& context, int row_id, std::size_t text_offset) {
  MenuRow& row =
      context.host.SetMenuItem({.row = row_id,
                                .x = kOffscreenX,
                                .y = row_id != 0 ? kSubtitleY : kTitleY,
                                .w = kTitleWidth,
                                .background_width = kTitleBackground},
                               Menu12Text(context, text_offset));
  row.state = RowState::kSlideX;
  row.target0 = kTitleTargetX;
  row.selected = 1;
}

// decomp: MENUC.PRG initMenuItem (src/MENU/MENUC.PRG/168.c:120; was
// _initMenuItem)
void InitializeEquipmentHeader(Context& context, std::size_t text_offset,
                               int icon) {
  MenuRow& row = context.host.SetMenuItem(kEquipmentHeader,
                                          Menu12Text(context, text_offset));
  row.state = RowState::kDismiss;
  row.target0 = kHeaderTargetX;
  row.selected = 1;
  row.row_icon = static_cast<std::uint8_t>(icon);
  context.host.ResetEquipmentStats();
  int pages = kAllStatPages;
  if (icon == kWeaponIcon) {
    context.host.SetRangeAndRisk(0, 0, 0, 1);
    pages = kWeaponStatPages;
  }
  context.host.UpdateEquipmentStatPages(pages);
  context.host.UpdateDpPpBars(icon == kArmorIcon ? kShowDpOnly : kShowDpPp);
  context.host.UpdatePrimaryStatPanel(kShowPanel);
}

// decomp: MENUC.PRG copyMenuItem (src/MENU/MENUC.PRG/168.c:151; was
// _copyMenuItem)
void MoveMenuRow(Context& context, int source, int target) {
  if (source != target) {
    auto& from = context.host.MenuItem(source);
    auto& to = context.host.MenuItem(target);
    if (from.native_text_slot != 0) {
      const auto labels = context.host.RowLabels();
      const auto index = static_cast<std::size_t>(target);
      if (from.native_text_slot > labels.size() || index >= labels.size()) {
        context.host.Refuse("moving workshop text outside the row workspace");
        return;
      }
      // The component rows can reuse the source slot on the very next frame.
      const auto previous = from.native_text_slot - 1;
      if (previous != index) labels[index] = std::move(labels[previous]);
      to = from;
      to.native_text_slot = static_cast<std::uint32_t>(index + 1);
      from.native_text_slot = 0;
    } else {
      to = from;
    }
    context.host.DeactivateRow(source);
  }
}

// decomp: MENUC.PRG confirmationPrompt (src/MENU/MENUC.PRG/168.c:165; was
// _confirmationPrompt)
int UpdateConfirmationPrompt(Context& context, bool initialize) {
  PromptState& prompt = context.state.confirmation;
  if (initialize) {
    context.host.InitInformationTextBox(1);
    prompt.selected = 0;
    prompt.step = 0;
    return 0;
  }
  int action = 0;
  if (prompt.step < kPromptRowsAppeared) {
    MenuRow& row = context.host.SetMenuItem(
        {.row = prompt.step + kPromptRow,
         .x = kOffscreenX,
         .y = (prompt.step * kRowPitch) + kConfirmTopY,
         .w = kPromptWidth,
         .background_width = 0},
        Menu12Entry(context, prompt.step + menu12::kOptionYesIndex));
    row.state = RowState::kSlideX;
    row.target0 = kPromptTargetX;
    ++prompt.step;
  } else if (prompt.step == kPromptRowsAppeared) {
    prompt.step += context.host.RowsIdle() ? 1 : 0;
  } else if (prompt.step == kPromptChoosing) {
    for (int i = 0; i < kConfirmChoices; ++i) {
      context.host.MenuItem(i + kPromptRow).selected =
          static_cast<std::uint8_t>(i == prompt.selected);
    }
    const Framework::Buttons buttons = context.host.Input();
    action = PromptAnswer(buttons, prompt.selected);
    if (action == 0) {
      if (Repeated(buttons, pad::kUp | pad::kDown)) {
        context.host.PlaySound(MenuSound::kChange);
        prompt.selected = static_cast<std::uint8_t>(1 - prompt.selected);
      }
      prompt.cursor = static_cast<std::uint8_t>(context.host.DrawMainMenuCursor(
          prompt.cursor, prompt.selected + kConfirmCursorBase));
    }
  }
  if (action != 0) {
    SlideOutPrompt(context, action, kConfirmChoices);
  }
  return action;
}

// decomp: MENUC.PRG confirmCombine (src/MENU/MENUC.PRG/168.c:235; was
// _confirmCombine)
int UpdateThreeChoicePrompt(Context& context, int cancel_row) {
  PromptState& prompt = context.state.three_choice;
  if (cancel_row != 0) {
    context.host.InitInformationTextBox(1);
    prompt.cancel_row = static_cast<std::uint8_t>(cancel_row);
    prompt.selected = 0;
    prompt.step = 0;
    return 0;
  }
  int action = 0;
  if (prompt.step < kThreeChoiceRowsAppeared) {
    const std::span<const std::uint8_t> text =
        prompt.step == prompt.cancel_row
            ? Menu12Text(context, menu12::kCancelCombine)
            : Menu12Entry(context, prompt.step + menu12::kOptionYesIndex);
    MenuRow& row = context.host.SetMenuItem(
        {.row = prompt.step + kPromptRow,
         .x = kOffscreenX,
         .y = (prompt.step * kRowPitch) + kThreeChoiceTopY,
         .w = kPromptWidth,
         .background_width = 0},
        text);
    row.state = RowState::kSlideX;
    row.target0 = kPromptTargetX;
    ++prompt.step;
  } else if (prompt.step == kThreeChoiceRowsAppeared) {
    prompt.step += context.host.RowsIdle() ? 1 : 0;
  } else if (prompt.step == kThreeChoiceChoosing) {
    for (int i = 0; i < kThreeChoices; ++i) {
      context.host.MenuItem(i + kPromptRow).selected =
          static_cast<std::uint8_t>(i == prompt.selected);
    }
    const Framework::Buttons buttons = context.host.Input();
    action = PromptAnswer(buttons, prompt.selected);
    if (action == 0) {
      int choice = prompt.selected;
      if (Repeated(buttons, pad::kUp)) {
        choice += kChoiceUp;
      }
      if (Repeated(buttons, pad::kDown)) {
        ++choice;
      }
      if (choice >= kThreeChoices) {
        choice -= kThreeChoices;
      }
      if (choice != prompt.selected) {
        context.host.PlaySound(MenuSound::kChange);
        prompt.selected = static_cast<std::uint8_t>(choice);
      }
      prompt.cursor = static_cast<std::uint8_t>(context.host.DrawMainMenuCursor(
          prompt.cursor, prompt.selected + kThreeChoiceCursorBase));
    }
  }
  if (action != 0) {
    SlideOutPrompt(context, action, kThreeChoices);
  }
  return action;
}

// decomp: MENUC.PRG leaveItemSlotSelection (src/MENU/MENUC.PRG/168.c:429; was
// _leaveItemSlotSelection)
int LeaveItemSelection(Context& context, bool hide_equipment_panels) {
  context.host.PlaySound(MenuSound::kLeave);
  context.host.ClearMenuExcept(kNoRow);
  context.host.FlyOutRowLeft(kTitleRow);
  if (hide_equipment_panels) {
    context.host.UpdateEquipmentStatPages(kHideStatPages);
    context.host.UpdatePrimaryStatPanel(kHidePanel);
    context.host.UpdateDpPpBars(kHideDpPp);
  }
  context.host.SetMenuCommandLabel();
  return Pressed(context.host.Input(), pad::kTriangle) ? -2 : -1;
}

// decomp: MENUC.PRG populateItemsList (src/MENU/MENUC.PRG/168.c:460; was
// _populateItemsList)
void BuildItemList(Context& context, std::span<const RowText> texts,
                   std::span<const std::int32_t> row_types) {
  ItemListState& list = List(context);
  const std::size_t count = texts.size();
  const auto& capacities = context.host.Inventory().Policy().capacities;
  const auto capacity =
      static_cast<std::size_t>(std::ranges::max(capacities)) + 1;
  if (count == 0 || count > capacity) {
    context.host.Refuse(std::format(
        "item list of {} entries outside policy capacity {}", count, capacity));
    RefuseList(context);
    return;
  }
  if (row_types.size() < count) {
    context.host.Refuse("item list with fewer row types than texts");
  }
  list.count = static_cast<int>(count);
  list.window = 0;
  list.selection = 0;
  list.step = 1;
  list.open = true;
  list.items.assign(count, {});
  list.labels.clear();
  list.labels.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    list.labels.push_back({std::string(texts[i].name_id),
                           std::optional<std::string>(texts[i].help_id)});
    Framework::ItemText& entry = list.items[i];
    entry.flags = i < row_types.size() ? row_types[i] : 0;
    if (texts[i].name.empty()) {
      entry.name[0] = kTerminator;
      entry.name[1] = kTerminator;
    } else {
      CopyPadded(std::span(entry.name).first(Framework::kRowNameCopyBytes),
                 texts[i].name.first(std::min(texts[i].name.size(),
                                              Framework::kRowNameCopyBytes)));
      entry.name[Framework::kRowNameCopyBytes] = kTerminator;
      entry.name[Framework::kRowNameCopyBytes + 1] = kTerminator;
    }
    if (texts[i].description.empty()) {
      entry.description[0] = kTerminator;
      entry.description[1] = kTerminator;
    } else {
      // The chunk code and its argument, the text, then two terminators.
      constexpr std::size_t kTextStart = 2;
      constexpr std::size_t kTextEnd =
          kTextStart + Framework::kRowDescriptionCopyBytes;
      entry.description[0] = kChunkCode;
      entry.description[1] = 0;
      const auto body =
          std::span(entry.description)
              .subspan(kTextStart, Framework::kRowDescriptionCopyBytes);
      CopyPadded(body, texts[i].description.first(
                           std::min(texts[i].description.size(),
                                    Framework::kRowDescriptionCopyBytes)));
      entry.description[kTextEnd] = kTerminator;
      entry.description[kTextEnd + 1] = kTerminator;
    }
  }
  const std::int32_t flags = list.items[0].flags;
  auto* row = PlacePartEntry(context, kListHeader, 0);
  if (!row) return;
  row->unselectable = static_cast<std::uint8_t>(flags & 1);
  row->row_icon = static_cast<std::uint8_t>(flags >> kIconShift);
  row->material =
      static_cast<std::uint8_t>((flags >> kMaterialShift) & kMaterialMask);
  row->selected = 1;
  list.row_info_unused = RowInfo(flags);
}

// decomp: MENUC.PRG getSelectedRow (src/MENU/MENUC.PRG/168.c:521; was
// _getSelectedRow)
int GetSelectedItemRow(const State& state) {
  return state.item_list.open ? -1 : state.item_list.selection;
}

// decomp: MENUC.PRG navigateItemsList (src/MENU/MENUC.PRG/168.c:528; was
// _navigateItemsList)
void UpdateItemList(Context& context, int flags) {
  ItemListState& list = List(context);
  if (!list.open || list.items.empty()) return;
  if (list.step < kItemListVisibleRows) {
    if (list.step == list.count) {
      list.step = kListShown;
    } else {
      ShowListRow(context);
    }
    return;
  }
  const int previous_selection = list.selection + list.window;
  if (previous_selection < 0 ||
      static_cast<std::size_t>(previous_selection) >= list.items.size()) {
    context.host.Refuse(std::format("item list selection {} outside the list",
                                    previous_selection));
    return;
  }
  const auto index = static_cast<std::size_t>(previous_selection);
  const auto& item = list.items[index];
  if (const auto& help = list.labels[index].help) {
    context.host.ShowItemHelp(*help, item.DetailLine());
  } else {
    context.host.SetInformationMessage(item.description);
  }
  if (list.step == kListShown) {
    if (context.host.RowsIdle()) {
      list.step = kListChoosing;
    }
  } else if (list.step == kListChoosing) {
    ChooseListEntry(context, flags, previous_selection);
    if (!list.open) list.labels.clear();
  }
}

// decomp: MENUC.PRG initMenuHeader (src/MENU/MENUC.PRG/168.c:793; was
// _initMenuHeader)
void AnimateItemHeader(Context& context, int row) {
  MenuRow& header = context.host.MenuItem(row);
  header.state = RowState::kSlideXy;
  header.target0 = kListCursorX;
  header.target1 = kListTopY;
}

// decomp: MENUC.PRG disassembleMenu (src/MENU/MENUC.PRG/168.c:2108; was
// _disassembleMenu)
int UpdateDisassembly(Context& context, int category) {
  EquipmentScreenState& screen = context.state.disassembly;
  if (category != 0) {
    context.host.InitInformationTextBox(1);
    screen = {};
    context.state.combining_item.reset();
    screen.is_shield = category != 1;
    screen.step = 0;
    return 0;
  }
  switch (screen.step) {
    case kScreenTitle:
      if (context.host.RowsIdle()) {
        SetTitleRow(
            context, kTitleRow,
            Menu12EntryOffset(context, static_cast<int>(screen.is_shield) +
                                           menu12::kDisassembleWeaponIndex));
        screen.step = kScreenList;
      }
      break;
    case kScreenList:
      if (context.host.RowsIdle()) {
        EquipmentRows rows(context.host.Inventory().Policy().Capacity(
            screen.is_shield ? Items::InventoryTable::kShield
                             : Items::InventoryTable::kWeapon));
        ListEquipment(context, rows, screen.is_shield,
                      screen.is_shield ? menu12::kChooseShieldDisassemble
                                       : menu12::kChooseWeaponDisassemble);
        CreateEquipmentRows(
            context, rows,
            (static_cast<int>(screen.is_shield) + kDisassemblyTitle) |
                kDisassemblyRowInfo);
        screen.step = kScreenPick;
      }
      break;
    case kScreenPick:
      return PickEquipmentRow(context, screen);
    case kScreenSettle:
      if (context.host.RowsIdle()) {
        const auto id = SettleEquipmentRow(
            context, screen, screen.is_shield ? kShieldIcon : kWeaponIcon);
        if (!id) return LeaveItemSelection(context, false);
        if (screen.is_shield) {
          context.host.SetShieldStats(id);
        } else {
          context.host.SetWeaponStats(id);
        }
        context.host.UpdateEquipmentStatPages(kAllStatPages);
        context.host.UpdateDpPpBars(kShowDpPp);
        screen.appear_step = 0;
        screen.step = kScreenParts;
      }
      break;
    case kScreenParts:
      return AskDisassembly(context);
    case kDisassemblyConfirm:
    case kDisassemblyConfirm + 1: {
      const int confirmation = UpdateConfirmationPrompt(context, false);
      if (confirmation == 0) {
        break;
      }
      context.host.UpdateEquipmentStatPages(kHideStatPages);
      context.host.UpdateDpPpBars(kHideDpPp);
      context.host.ClearMenuExcept(kNoRow);
      context.host.FlyOutRowLeft(kTitleRow);
      return DisassemblyConfirmed(context, confirmation);
    }
    case kDisassemblyReload:
      if (ReloadAshleyEquipment(context,
                                screen.is_shield ? kShieldReload : 0) == 0) {
        return -1;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG disassembleTopMenu (src/MENU/MENUC.PRG/168.c:2293; was
// _disassembleTopMenu)
int UpdateDisassemblyCategory(Context& context, bool initialize) {
  CategoryState& menu = context.state.disassembly_category;
  if (initialize) {
    menu.keep_cursor = true;
    context.host.FlyOutRowsAndHoistSelection(2, 1);
    menu.step = 0;
    return 0;
  }
  int selection = 0;
  switch (menu.step) {
    case kCategoryRows: {
      if (!context.host.RowsIdle()) {
        break;
      }
      std::array<RowText, 2> texts{};
      std::array<std::int32_t, 2> types{};
      for (int i = 0; i < 2; ++i) {
        auto& text = texts[static_cast<std::size_t>(i)];
        auto& type = types[static_cast<std::size_t>(i)];
        text.name = Menu12Entry(context, (i * 2) + menu12::kWeaponsIndex);
        text.description =
            Menu12Entry(context, i + menu12::kDisassembleWeaponDescIndex);
        const int count = Items::Inventory::CountItems(
            i != 0 ? ItemCategory::kShield : ItemCategory::kWeapon,
            context.host.Inventory());
        type = (count << kCategoryCountShift) + kCategoryRowFlags;
        if (count == 0) {
          text.description = Menu12Text(context, menu12::kNoItems);
          type |= 1;
        }
      }
      CreateCategoryRows(context, menu, kCategoryRowInfo, texts, types);
      break;
    }
    case kCategoryChoose:
      selection = context.host.SelectedRow() + 1;
      if (selection == 0) {
        break;
      }
      if (selection < 0) {
        context.host.ClearMenuExcept(kTitleRow);
        return selection;
      }
      context.host.ClearMenuExcept(kNoRow);
      UpdateDisassembly(context, selection);
      menu.step = kCategoryRun;
      break;
    case kCategoryRun:
      selection = UpdateDisassembly(context, 0);
      if (selection == 0) {
        break;
      }
      if (selection != -1) {
        return selection;
      }
      menu.step = kCategoryReturn;
      break;
    case kCategoryReturn:
      ReturnToCategory(context, menu, kDisassemblySubtitleRow,
                       menu12::kDisassemble);
      break;
    default:
      break;
  }
  return 0;
}

namespace {

// The rename prompt's answer: yes opens the rename screen, no returns to the
// list and cancel leaves.
int AnswerRename(Context& context) {
  EquipmentScreenState& screen = context.state.rename;
  const int answer = UpdateConfirmationPrompt(context, false);
  if (answer == 0) {
    return 0;
  }
  context.host.UpdateEquipmentStatPages(kHideStatPages);
  context.host.UpdateDpPpBars(kHideDpPp);
  if (answer == kChooseYes) {
    context.host.PlaySound(MenuSound::kSelect);
    context.host.ClearMenuExcept(kDetailRow);
    context.host.MenuItem(kDetailRow).background_width = 1;
    screen.step = kRenameStart;
  } else if (answer == kChooseNo) {
    context.host.ClearMenuExcept(kNoRow);
    context.host.FlyOutRowLeft(kTitleRow);
    screen.step = kScreenTitle;
  } else if (answer == kChooseCancel) {
    return LeaveItemSelection(context, false);
  }
  return 0;
}

}  // namespace

// decomp: MENUC.PRG renameWeaponMenu (src/MENU/MENUC.PRG/168.c:2382; was
// _renameWeaponMenu)
int UpdateWeaponRename(Context& context, bool initialize) {
  EquipmentScreenState& screen = context.state.rename;
  if (initialize) {
    context.host.InitInformationTextBox(1);
    context.host.SetInformationMessage(
        Menu12Text(context, menu12::kChooseWeaponRename));
    context.host.ClearMenuExcept(kNoRow);
    screen = {};
    context.state.combining_item.reset();
    return 0;
  }
  switch (screen.step) {
    case kScreenTitle:
      if (context.host.RowsIdle()) {
        SetTitleRow(context, kTitleRow, menu12::kRename);
        screen.step = kScreenList;
      }
      break;
    case kScreenList:
      if (context.host.RowsIdle()) {
        EquipmentRows rows(context.host.Inventory().Policy().Capacity(
            Items::InventoryTable::kWeapon));
        ListEquipment(context, rows, false, menu12::kChooseWeaponRename);
        CreateEquipmentRows(context, rows, kRenameRowInfo);
        screen.step = kScreenPick;
      }
      break;
    case kScreenPick:
      return PickEquipmentRow(context, screen);
    case kScreenSettle:
      if (context.host.RowsIdle()) {
        const auto item = SettleEquipmentRow(context, screen, kWeaponIcon);
        if (!item) return LeaveItemSelection(context, false);
        context.host.SetWeaponStats(item);
        context.host.UpdateEquipmentStatPages(kAllStatPages);
        context.host.UpdateDpPpBars(kShowDpPp);
        screen.appear_step = 0;
        screen.step = kScreenParts;
      }
      break;
    case kScreenParts:
      if (!context.state.combining_item ||
          !CheckItem(context, *context.state.combining_item,
                     Items::InventoryTable::kWeapon)) {
        return LeaveItemSelection(context, false);
      }
      if (screen.appear_step < kComponentRows) {
        ++screen.appear_step;
        Framework::CreateWeaponComponentRow(
            context.host.ItemRows(), screen.appear_step,
            *context.state.combining_item, true);
        return 0;
      }
      UpdateConfirmationPrompt(context, true);
      context.host.SetInformationMessage(
          Menu12Text(context, menu12::kRenamePrompt));
      screen.step = kRenameConfirm;
      break;
    case kRenameConfirm:
      return AnswerRename(context);
    case kRenameStart:
      if (context.host.RowsIdle()) {
        context.host.SetCursorColor(0);
        if (!context.state.combining_item ||
            !context.host.RequestRename(
                {.edit_existing = true,
                 .weapon = *context.state.combining_item})) {
          return LeaveItemSelection(context, false);
        }
        context.host.SetMenuCommandLabel();
        return 1;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG repairMenu (src/MENU/MENUC.PRG/168.c:2517; was _repairMenu)
int UpdateRepair(Context& context, bool initialize) {
  RepairState& repair = context.state.repair;
  if (initialize) {
    context.host.FlyOutRowsAndHoistSelection(kRepairHoist, 1);
    repair.step = 0;
    return 0;
  }
  switch (repair.step) {
    case kRepairAsk:
      if (context.host.RowsIdle()) {
        UpdateConfirmationPrompt(context, true);
        context.host.SetInformationMessage(
            Menu12Text(context, menu12::kRepairConfirm));
        repair.step = kRepairAnswer;
      }
      break;
    case kRepairAnswer: {
      const int answer = UpdateConfirmationPrompt(context, false);
      if (answer == 0) {
        break;
      }
      repair.returned_from_prompt = -1;
      if (answer == kChooseYes) {
        context.host.PlaySoundEffect(sfx::kRepair);
        repair.step = kRepairApply;
      } else if (answer == kChooseCancel) {
        context.host.PlaySound(MenuSound::kLeave);
        return -2;
      } else {
        context.host.InitializeInformationBox();
        context.host.FlyOutRowRight(kRepairMenuRow);
        repair.step = kRepairLeave;
      }
      break;
    }
    case kRepairApply:
      if (!RepairEverything(context)) return -1;
      context.host.InitInformationTextBox(kRepairInfoHeader);
      context.host.SetInformationMessage(
          Menu12Text(context, menu12::kRepairComplete));
      repair.step = kRepairResult;
      break;
    case kRepairResult: {
      const Framework::Buttons buttons = context.host.Input();
      if (Pressed(buttons, pad::kLowByte)) {
        context.host.PlaySound(MenuSound::kLeave);
        context.host.FlyOutRowRight(kRepairMenuRow);
        if (Pressed(buttons, pad::kTriangle)) {
          return -2;
        }
        context.host.InitializeInformationBox();
        repair.step = kRepairLeave;
      }
      break;
    }
    case kRepairLeave:
      if (context.host.RowsIdle()) {
        return repair.returned_from_prompt;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG vs_menuC_exec (src/MENU/MENUC.PRG/168.c:4554)
int Update(Context& context, std::uint8_t& step) {
  switch (step) {
    case kTopEnter:
      context.state.first_entry = true;
      [[fallthrough]];
    case kTopTitle:
      EnterTop(context, step);
      break;
    case kTopRowsStep:
      if (context.host.RowsIdle()) {
        CreateTopRows(context);
        step = kTopChoose;
      }
      break;
    case kTopChoose:
      ChooseTopEntry(context, step);
      break;
    case kTopAssembly:
      FinishAssembly(context, UpdateAssembly(context, false), step);
      break;
    case kTopGems:
      FinishSubmenu(UpdateGemCategoryMenu(context, false), step);
      break;
    case kTopDisassembly:
      FinishSubmenu(UpdateDisassemblyCategory(context, false), step);
      break;
    case kTopRename:
      FinishRename(context, UpdateWeaponRename(context, false), step);
      break;
    case kTopRepair:
      FinishSubmenu(UpdateRepair(context, false), step);
      break;
    case kTopCombination:
      FinishSubmenu(UpdateCombinationCategory(context, false), step);
      break;
    case kTopReturn:
      context.host.InitializeInformationBox();
      if (context.host.RowsIdle()) {
        step = kTopTitle;
      }
      break;
    case kTopLeave:
      context.host.ReturnFromSetup(1);
      step = kTopEnter;
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG loadObject (src/MENU/MENUC.PRG/9258.c:9; was _loadObject)
int ReloadAshleyEquipment(Context& context, int mode) {
  if (mode == kShieldReload) {
    context.host.ReleaseWeaponModel(1);
    context.host.ResetEquipmentPose();
    return 0;
  }
  switch (context.host.EquipmentModelLoadStep()) {
    case 0: {
      if (context.state.equipment_reload_ticket !=
          Content::ActorAssetTicket::kNone) {
        const Content::ActorAssetTicket previous =
            context.state.equipment_reload_ticket;
        context.host.UpdateAssetQueue();
        const Content::ActorAssetOutcome outcome =
            context.host.AssetOutcome(previous);
        if (outcome == Content::ActorAssetOutcome::kPending) return 1;
        context.host.ForgetAsset(previous);
        context.state.equipment_reload_ticket =
            Content::ActorAssetTicket::kNone;
        if (outcome != Content::ActorAssetOutcome::kLoaded) {
          context.host.Refuse("Ashley's weapon animation request failed");
          context.host.ResetEquipmentPose();
          return 0;
        }
      }
      const std::optional<int> model = context.host.AshleySequenceModel();
      if (!model) {
        context.host.Refuse("no Ashley actor to reload the weapon onto");
        return 0;
      }
      if (*model == kMenuSequenceModel) {
        return 0;
      }
      context.host.ReleaseWeaponModel(0);
      context.state.equipment_reload_ticket =
          context.host.QueueWeaponAnimations(kMenuSequenceModel)
              .value_or(Content::ActorAssetTicket::kNone);
      if (context.state.equipment_reload_ticket ==
          Content::ActorAssetTicket::kNone) {
        context.host.Refuse("Ashley's weapon animation request failed");
        context.host.ResetEquipmentPose();
        return 0;
      }
      context.host.SetEquipmentModelLoadStep(1);
      break;
    }
    case 1: {
      if (context.state.equipment_reload_ticket ==
          Content::ActorAssetTicket::kNone) {
        context.host.Refuse(
            "Ashley's weapon animation request ticket was lost");
        context.host.ResetEquipmentPose();
        context.host.SetEquipmentModelLoadStep(0);
        return 0;
      }
      const Content::ActorAssetTicket ticket =
          context.state.equipment_reload_ticket;
      context.host.UpdateAssetQueue();
      const Content::ActorAssetOutcome outcome =
          context.host.AssetOutcome(ticket);
      if (outcome == Content::ActorAssetOutcome::kPending) return 1;
      context.host.ForgetAsset(ticket);
      context.state.equipment_reload_ticket = Content::ActorAssetTicket::kNone;
      if (outcome != Content::ActorAssetOutcome::kLoaded) {
        context.host.Refuse("Ashley's weapon animation request failed");
        context.host.ResetEquipmentPose();
        context.host.SetEquipmentModelLoadStep(0);
        return 0;
      }
      context.host.ResetEquipmentPose();
      context.host.SetEquipmentModelLoadStep(0);
      return 0;
    }
    default:
      break;
  }
  return 1;
}
}  // namespace VS::Menu::Setup
