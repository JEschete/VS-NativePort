// Hand-maintained (tools/port/owned.csv).
#include "Menu/Setup/Assembly.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string_view>

#include "Items/Inventory.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Menu::Setup {
namespace {
using Framework::MenuRow;
using Framework::PackXy;
using Framework::RowPlacement;
using Framework::RowState;
using Framework::RowText;
using Items::ItemCategory;

// The assembly screen's options: the blade, the grip, then the gems and
// "OK", option n on row 11 + n.
constexpr int kBladeOption = 0;
constexpr int kGripOption = 1;
constexpr int kFirstGemOption = 2;
constexpr int kGemOptionCount = 3;
constexpr int kOptionRowBase = 11;
constexpr int kOptionRowCount = 5;
// _popSelectionHistory's answer: 1 the blade, 2 the grip, from 3 a gem.
constexpr int kFirstGemPart = 3;
// The gem rows 13-15 fly out when the blade or the grip changes.
constexpr int kFirstGemRow = 13;
constexpr int kGemRowEnd = 16;
constexpr int kBladeHeader = 1;
constexpr int kGripHeader = 2;
constexpr int kGemHeader = 3;
constexpr int kFinishedHeader = 4;
constexpr RowPlacement kAssemblyHeader{
    .row = kHeaderRow,
    .x = 16,
    .y = 18,
    .w = 164,
    .background_width = 8,
};
constexpr std::uint32_t kWordBits = 32;
constexpr int kBladeListHeader = 11;
constexpr int kGripListHeader = 12;
// The stats the lists and the screens show.
constexpr int kBladeNoStatPages = 3;
constexpr int kGripNoStatPages = 4;
constexpr int kGemNoStatPages = 3;
constexpr int kAllStatPages = 7;
constexpr int kHideStatPages = -1;
constexpr int kListDpPp = 8;
constexpr int kAssemblyDpPp = 11;
constexpr int kShowDpPp = 3;
constexpr int kHideDpPp = 4;
constexpr int kShowPanel = 1;
constexpr int kHidePanel = 2;
// The assembly rows: the weapon, the blade and the grip slide in from the
// right edge, the gems from x 334, all 16 apart from y 18.
constexpr RowPlacement kWeaponRow{
    .row = kDetailRow,
    .x = 320,
    .y = 18,
    .w = 165,
    .background_width = 0,
};
constexpr int kWeaponRowX = 155;
constexpr RowPlacement kBladeRow{
    .row = kOptionRowBase,
    .x = 327,
    .y = 34,
    .w = 158,
    .background_width = 0,
};
constexpr RowPlacement kGripRow{
    .row = kOptionRowBase + 1,
    .x = 327,
    .y = 50,
    .w = 158,
    .background_width = 0,
};
constexpr int kPartRowX = 162;
constexpr int kGemStartX = 334;
constexpr int kGemRowX = 169;
constexpr int kGemRowWidth = 151;
constexpr int kOffscreenX = 320;
constexpr int kRowTopY = 18;
constexpr int kRowPitch = 16;
constexpr int kGripIconBase = 10;
constexpr std::uint8_t kGemIcon = 22;
// "OK" follows the last gem row; the cursor rises 4 onto it.
constexpr int kOkLabelOffset = 2;
constexpr int kOkCursorRaise = 4;
constexpr std::uint8_t kBlinkStep = 16;
constexpr int kInformationRowState = 16;
// UpdateThreeChoicePrompt opened without a cancel row, and its answers.
constexpr int kNoCancelRow = 3;
constexpr int kAnswerYes = 1;
constexpr int kAnswerNo = 2;
constexpr int kAnswerCancel = 3;
// The gem screen: its equipment list, the equipment's part rows (1-5), its
// header, the gem rows' offset after a weapon's blade and grip, and the
// cursor.
constexpr int kGemListRowInfo = 0x19137;
constexpr int kComponentRows = 5;
constexpr RowPlacement kGemEquipmentRow{
    .row = kDetailRow,
    .x = 320,
    .y = 18,
    .w = 137,
    .background_width = 0,
};
constexpr int kGemEquipmentX = 155;
constexpr int kWeaponGemRowOffset = 2;
constexpr int kGemCursorX = 155;
constexpr int kGemCursorTopY = 26;
constexpr int kShieldTextStride = 2;
constexpr int kRowIconShift = 26;
constexpr int kMaterialShift = 16;
constexpr std::int32_t kMaterialMask = 7;
// _attachGemsTopMenu.
constexpr int kGemCategoryRowInfo = 566;
constexpr int kGemSubtitleRow = 11;
constexpr std::array<ItemCategory, 2> kGemCategories{
    ItemCategory::kWeapon,
    ItemCategory::kShield,
};

enum AssemblyStep : std::uint8_t {
  kAssemblyTitle,
  kAssemblyRows,
  kAssemblyChoose,
  kAssemblyBlade,
  kAssemblyGrip,
  kAssemblyGem,
  kAssemblyAsk,
  kAssemblyAnswer,
  kAssemblyFinish,
};
// _attachGemsMenu's steps after the shared ones.
enum GemStep : std::uint8_t {
  kGemChoose = kScreenParts + 1,
  kGemSelect,
  kGemAsk,
  kGemAnswer,
};
// The part lists' steps.
enum PartStep : std::uint8_t { kPartList, kPartChoose, kPartChosen };

void RebuildWeaponOrder(Context& context) {
  const auto status = Items::Inventory::RebuildDisplayIndices(
      ItemCategory::kWeapon, context.host.Inventory());
  if (!status) {
    context.host.Refuse(status.error());
  }
}

// The native equipment rule permits three gem sockets.
std::size_t GemSlotCount(Context& context, int slots) {
  if (slots < 0 || slots > static_cast<int>(Items::kWeaponGemCount)) {
    context.host.Refuse(
        std::format("{} gem slots outside the native socket capacity", slots));
    return 0;
  }
  return static_cast<std::size_t>(slots);
}

// The gem slots of 1-based weapon or shield `reference`: the shield's or
// the weapon grip's; 0 when refused.
int EquipmentGemSlots(Context& context, bool is_shield, ItemSelection item) {
  auto& inventory = context.host.Inventory();
  if (!item || !CheckItem(context, *item,
                          is_shield ? Items::InventoryTable::kShield
                                    : Items::InventoryTable::kWeapon)) {
    return 0;
  }
  if (is_shield) {
    return inventory.Shield(*item)->base.gem_capacity;
  }
  const auto* weapon = inventory.Weapon(*item);
  const auto grip =
      inventory.HandleAt(Items::InventoryTable::kGrip, weapon->grip);
  return grip ? inventory.Grip(*grip)->gem_capacity : 0;
}

// The combining weapon's or shield's gems; empty when refused.
GemSelection AttachedGems(Context& context, bool is_shield) {
  const auto item = context.state.combining_item;
  if (!item || !CheckItem(context, *item,
                          is_shield ? Items::InventoryTable::kShield
                                    : Items::InventoryTable::kWeapon)) {
    return {};
  }
  auto& inventory = context.host.Inventory();
  const auto& sockets =
      is_shield ? inventory.Shield(*item)->gems : inventory.Weapon(*item)->gems;
  GemSelection gems{};
  for (std::size_t i = 0; i < sockets.size(); ++i) {
    if (sockets[i]) {
      gems[i] = inventory.HandleAt(Items::InventoryTable::kGem, *sockets[i]);
    }
  }
  return gems;
}

// Ashley takes the changed weapon or shield again when she holds it.
void ReequipCombining(Context& context, bool is_shield) {
  const auto item = context.state.combining_item;
  if (!item || !CheckItem(context, *item,
                          is_shield ? Items::InventoryTable::kShield
                                    : Items::InventoryTable::kWeapon)) {
    return;
  }
  const auto& inventory = context.host.Inventory();
  if (is_shield) {
    if (inventory.Shield(*item)->equipped) {
      context.host.EquipShield(*item);
    }
  } else if (inventory.Weapon(*item)->equipped) {
    context.host.EquipWeapon(*item);
  }
}

// The row types the information box reads from `first`: an empty slot is
// unselectable, and so is the row after the last ("OK").
void MarkEmptyRows(Context& context, std::size_t first,
                   std::span<const ItemSelection> slots) {
  const std::span<std::int32_t> types = context.host.RowTypes();
  if (types.size() <= first + slots.size()) {
    context.host.Refuse("row type buffer shorter than the screen's rows");
    return;
  }
  for (std::size_t i = 0; i < slots.size(); ++i) {
    types[first + i] = slots[i] ? 0 : 1;
  }
  types[first + slots.size()] = 1;
}

// _assembleMenu's and _attachGemsMenu's question: the stat panel hides and
// the prompt asks to attach.
void AskAttachment(Context& context, std::uint8_t& step) {
  context.host.UpdatePrimaryStatPanel(kHidePanel);
  UpdateThreeChoicePrompt(context, kNoCancelRow);
  context.host.SetInformationMessage(
      Menu12Text(context, menu12::kAttachmentConfirm));
  ++step;
}

void FlyOutGemRows(Context& context) {
  for (int row = kFirstGemRow; row < kGemRowEnd; ++row) {
    context.host.FlyOutRowRight(row);
  }
}

bool AssembleStaged(Context& context) {
  const AssemblyState& assembly = context.state.assembly;
  return assembly.blade && assembly.grip &&
         AssembleWeapon(context, *assembly.blade, *assembly.grip,
                        assembly.gems);
}

PartSelectionRequest GemListRequest(int header, std::size_t slot,
                                    const GemSelection& gems) {
  return {.current = gems.at(slot), .header_row = header + kDetailRow};
}

// The three part lists' differences.
struct BladePart {
  using Record = Items::BladeItem;
  static constexpr auto kTable = Items::InventoryTable::kBlade;
  static constexpr auto kCategory = ItemCategory::kBlade;
  static constexpr std::size_t kPlaceholderName = menu12::kBlades;
  static constexpr std::size_t kPlaceholderText = menu12::kBladesDesc;

  static PartSelectionState& Selection(State& state) {
    return state.blade_selection;
  }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Blade(item);
  }
  static Framework::ItemRowText Format(Context& context, const Record& part,
                                       std::span<std::uint8_t> buffer) {
    return Framework::FormatPartRow(context.host.ItemRows(), part, buffer);
  }
  static void Open(Context& context, PartSelectionState& selection,
                   const PartSelectionRequest& request) {
    selection.current = request.current;
    selection.partner = request.partner;
    AnimateItemHeader(context, kBladeListHeader);
  }
  // A blade must fit the grip already chosen.
  static std::optional<std::size_t> Invalid(Context& context,
                                            const PartSelectionState& selection,
                                            const Record& part) {
    const auto* grip = selection.partner
                           ? context.host.Inventory().Grip(*selection.partner)
                           : nullptr;
    if (selection.partner && grip == nullptr) {
      return menu12::kInvalidBlade;
    }
    if (IsGripCompatible(context, &part, grip)) {
      return std::nullopt;
    }
    return menu12::kInvalidBlade;
  }
  static void ShowListed(Context& context, ItemSelection id) {
    if (id) {
      context.host.SetBladeStats(id);
      return;
    }
    context.host.SetEnabledStatPages(kBladeNoStatPages);
    context.host.ResetEquipmentStats();
    context.host.SetRangeAndRisk(0, 0, 0, 1);
  }
};

struct GripPart {
  using Record = Items::GripItem;
  static constexpr auto kTable = Items::InventoryTable::kGrip;
  static constexpr auto kCategory = ItemCategory::kGrip;
  static constexpr std::size_t kPlaceholderName = menu12::kGrips;
  static constexpr std::size_t kPlaceholderText = menu12::kGripsDesc;

  static PartSelectionState& Selection(State& state) {
    return state.grip_selection;
  }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Grip(item);
  }
  static Framework::ItemRowText Format(Context& context, const Record& part,
                                       std::span<std::uint8_t> buffer) {
    return Framework::FormatPartRow(context.host.ItemRows(), part, buffer);
  }
  static void Open(Context& context, PartSelectionState& selection,
                   const PartSelectionRequest& request) {
    selection.current = request.current;
    selection.partner = request.partner;
    AnimateItemHeader(context, kGripListHeader);
  }
  // A grip must hold the blade already chosen.
  static std::optional<std::size_t> Invalid(Context& context,
                                            const PartSelectionState& selection,
                                            const Record& part) {
    const auto* blade = selection.partner
                            ? context.host.Inventory().Blade(*selection.partner)
                            : nullptr;
    if (selection.partner && blade == nullptr) {
      return menu12::kInvalidGrip;
    }
    if (IsGripCompatible(context, blade, &part)) {
      return std::nullopt;
    }
    return menu12::kInvalidGrip;
  }
  static void ShowListed(Context& context, ItemSelection id) {
    context.host.UpdateDpPpBars(kListDpPp);
    if (id) {
      context.host.SetGripStats(id);
      return;
    }
    context.host.SetEnabledStatPages(kGripNoStatPages);
    context.host.ResetEquipmentStats();
  }
};

struct GemPart {
  using Record = Items::GemItem;
  static constexpr auto kTable = Items::InventoryTable::kGem;
  static constexpr auto kCategory = ItemCategory::kGem;
  static constexpr std::size_t kPlaceholderName = menu12::kGems;
  static constexpr std::size_t kPlaceholderText = menu12::kGemsDesc;

  static PartSelectionState& Selection(State& state) {
    return state.gem_selection;
  }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Gem(item);
  }
  static Framework::ItemRowText Format(Context& context, const Record& part,
                                       std::span<std::uint8_t> buffer) {
    return Framework::FormatPartRow(context.host.ItemRows(), part, buffer);
  }
  static void Open(Context& context, PartSelectionState& selection,
                   const PartSelectionRequest& request) {
    selection.current = request.current;
    AnimateItemHeader(context, request.header_row);
  }
  // Any free gem fits.
  static std::optional<std::size_t> Invalid(
      Context& /*context*/, const PartSelectionState& /*selection*/,
      const Record& /*part*/) {
    return std::nullopt;
  }
  static void ShowListed(Context& context, ItemSelection id) {
    context.host.UpdateDpPpBars(kListDpPp);
    if (id) {
      context.host.SetGemStats(id);
      return;
    }
    context.host.SetEnabledStatPages(kGemNoStatPages);
    context.host.ResetEquipmentStats();
  }
};

// Row 0 shows the current part (or the placeholder), then every free part
// in display order, those that do not fit unselectable with the reason.
template <typename Part>
void ListParts(Context& context, const PartSelectionState& selection) {
  auto& inventory = context.host.Inventory();
  PartListRows rows(inventory.Policy().Capacity(Part::kTable));
  const typename Part::Record* shown =
      selection.current ? Part::Get(inventory, *selection.current) : nullptr;
  if (shown != nullptr) {
    AddPartRow(context, rows,
               Part::Format(context, *shown, NextPartBuffer(rows)),
               selection.current);
  } else {
    AddPlaceholderRow(context, rows, Part::kPlaceholderName,
                      Part::kPlaceholderText);
  }
  for (const auto part_id : OrderedItems(context, Part::kCategory)) {
    if (part_id == selection.current) {
      continue;
    }
    const typename Part::Record* part = Part::Get(inventory, part_id);
    const auto parent = inventory.Parent(part_id);
    if (part == nullptr || !parent || *parent) {
      continue;
    }
    const std::span<std::uint8_t> text_buffer = NextPartBuffer(rows);
    if (text_buffer.empty()) {
      context.host.Refuse("part list full");
      break;
    }
    AddPartRow(context, rows, Part::Format(context, *part, text_buffer),
               part_id);
    if (const std::optional<std::size_t> reason =
            Part::Invalid(context, selection, *part)) {
      MarkLastPartInvalid(context, rows, *reason);
    }
  }
  ShowPartList(context, rows);
}

// A request opens the list; its state retains the chosen handle while the
// return value reports completion or cancellation.
template <typename Part>
int SelectPart(Context& context, std::optional<PartSelectionRequest> request) {
  PartSelectionState& selection = Part::Selection(context.state);
  if (request) {
    selection = {};
    Part::Open(context, selection, *request);
    selection.step = kPartList;
    return 0;
  }
  if (selection.step == kPartList) {
    if (context.host.RowsIdle()) {
      ListParts<Part>(context, selection);
      selection.step = kPartChoose;
    }
    return 0;
  }
  if (selection.step == kPartChoose) {
    Part::ShowListed(context, ListedPart(context));
    return ChoosePart(context, selection.selected_row, selection.chosen,
                      selection.step);
  }
  if (selection.step == kPartChosen && context.host.RowsIdle()) {
    if (selection.chosen &&
        !CheckItem(context, *selection.chosen, Part::kTable)) {
      return -1;
    }
    return selection.selected_row;
  }
  return 0;
}

// The staged blade and grip and the grip's gem slots once both are chosen.
struct AssemblyParts {
  const Items::BladeItem* blade = nullptr;
  const Items::GripItem* grip = nullptr;
  bool ready = false;
  int gem_slots = 0;
};

AssemblyParts StagedParts(Context& context) {
  const AssemblyState& assembly = context.state.assembly;
  auto& inventory = context.host.Inventory();
  AssemblyParts parts;
  if (assembly.blade) {
    parts.blade = inventory.Blade(*assembly.blade);
  }
  if (assembly.grip) {
    parts.grip = inventory.Grip(*assembly.grip);
  }
  parts.ready = parts.blade != nullptr && parts.grip != nullptr;
  if (parts.ready) {
    parts.gem_slots =
        static_cast<int>(GemSlotCount(context, parts.grip->gem_capacity));
  }
  return parts;
}

void StartAssembly(Context& context) {
  context.host.InitInformationTextBox(1);
  RecordSlotSelection(context, static_cast<int>(kSlotHistoryCount));
  context.host.ClearMenuExcept(kNoRow);
  AssemblyState& assembly = context.state.assembly;
  if (assembly.weapon) {
    DisassembleWeapon(context, *assembly.weapon);
  }
  assembly = {};
  context.state.combining_item.reset();
  context.state.blade_selection = {};
  context.state.grip_selection = {};
  context.state.gem_selection = {};
  context.state.item_list = {};
  context.state.available_items.clear();
  assembly.selected_option = kBladeOption;
  assembly.step = kAssemblyTitle;
}

template <typename Part>
MenuRow* AssemblyPartRow(Context& context, const RowPlacement& placement,
                         const Part* part, std::size_t placeholder) {
  if (part) {
    return context.host.ItemRows().SetDefinitionRow(placement,
                                                    part->definition);
  }
  auto& row =
      context.host.SetMenuItem(placement, Menu12Text(context, placeholder));
  row.font_color = 1;
  return &row;
}

// Step 1: the weapon, blade, grip and gem rows slide in.
bool ShowAssemblyRows(Context& context, const AssemblyParts& parts) {
  MenuRow& weapon = context.host.SetMenuItem(
      kWeaponRow, Menu12Text(context, menu12::kWeapon));
  weapon.state = RowState::kSlideX;
  weapon.selected = 1;
  weapon.target0 = kWeaponRowX;
  auto* blade =
      AssemblyPartRow(context, kBladeRow, parts.blade, menu12::kBlades);
  if (!blade) return false;
  blade->state = RowState::kSlideX;
  blade->target0 = kPartRowX;
  if (parts.blade != nullptr) {
    blade->row_icon = parts.blade->category;
    blade->material = MaterialIndex(context, parts.blade->material);
  }
  auto* grip = AssemblyPartRow(context, kGripRow, parts.grip, menu12::kGrips);
  if (!grip) return false;
  grip->state = RowState::kSlideX;
  grip->target0 = kPartRowX;
  if (parts.grip != nullptr) {
    grip->row_icon =
        static_cast<std::uint8_t>(parts.grip->category + kGripIconBase);
  }
  const AssemblyState& assembly = context.state.assembly;
  for (int i = 0; i < parts.gem_slots; ++i) {
    const auto gem_id = assembly.gems[static_cast<std::size_t>(i)];
    const auto* gem = gem_id ? context.host.Inventory().Gem(*gem_id) : nullptr;
    if (gem_id && !gem) {
      context.host.Refuse("assembly row references a missing gem");
      return false;
    }
    auto* row =
        AssemblyPartRow(context,
                        {.row = kFirstGemRow + i,
                         .x = kGemStartX,
                         .y = ((i + kFirstGemPart) * kRowPitch) + kRowTopY,
                         .w = kGemRowWidth,
                         .background_width = 0},
                        gem, menu12::kGems);
    if (!row) return false;
    row->state = RowState::kSlideX;
    row->target0 = kGemRowX;
    if (gem != nullptr) {
      row->row_icon = kGemIcon;
    }
  }
  return true;
}

// Cross: the last chosen part goes back (or, with none, the screen
// closes).
int ReturnAssemblyPart(Context& context) {
  AssemblyState& assembly = context.state.assembly;
  const auto previous_history = context.state.slot_history;
  const int part = PopSlotSelection(context, kSlotHistoryCount);
  if (part == 0) {
    return CancelAssembly(context);
  }
  std::size_t placeholder = menu12::kGems;
  if (part < kFirstGemPart) {
    if (assembly.weapon && !DisassembleWeapon(context, *assembly.weapon)) {
      context.state.slot_history = previous_history;
      return 0;
    }
    (part == kBladeOption + 1 ? assembly.blade : assembly.grip).reset();
    assembly.gems = {};
    FlyOutGemRows(context);
    placeholder = part == kBladeOption + 1 ? menu12::kBlades : menu12::kGrips;
  } else {
    auto& gem = assembly.gems[static_cast<std::size_t>(part - kFirstGemPart)];
    const auto previous = gem;
    gem.reset();
    if (!AssembleStaged(context)) {
      gem = previous;
      context.state.slot_history = previous_history;
      return 0;
    }
  }
  context.host.PlaySound(MenuSound::kLeave);
  assembly.selected_option = static_cast<std::uint8_t>(part - 1);
  MenuRow& row = context.host.SetMenuItem(
      {.row = part + kDetailRow,
       .x = part < kFirstGemPart ? kPartRowX : kGemRowX,
       .y = (part * kRowPitch) + kRowTopY,
       .w = kGemRowWidth,
       .background_width = 0},
      Menu12Text(context, placeholder));
  row.selected = 1;
  row.font_color = 1;
  SetAssemblyStats(context, assembly.blade, assembly.grip);
  return 0;
}

// Circle on a part: its list opens.
void OpenAssemblyPart(Context& context) {
  AssemblyState& assembly = context.state.assembly;
  const int option = assembly.selected_option;
  context.host.ClearMenuExcept(kNoRow);
  if (option == kBladeOption) {
    SetAssemblyHeader(context, kBladeHeader);
    SelectAssemblyBlade(context,
                        PartSelectionRequest{.current = assembly.blade,
                                             .partner = assembly.grip});
    assembly.step = kAssemblyBlade;
  } else if (option == kGripOption) {
    SetAssemblyHeader(context, kGripHeader);
    SelectAssemblyGrip(context,
                       PartSelectionRequest{.current = assembly.grip,
                                            .partner = assembly.blade});
    assembly.step = kAssemblyGrip;
  } else {
    SetAssemblyHeader(context, kGemHeader);
    SelectGem(context,
              GemListRequest(option + 1,
                             static_cast<std::size_t>(option - kFirstGemOption),
                             assembly.gems));
    assembly.step = kAssemblyGem;
  }
}

// The selected part's row, whose description replaces the prompt; nothing
// on an empty option or past the gems.
std::optional<Framework::ItemRowText> SelectedPartRow(
    Context& context, std::span<std::uint8_t> buffer) {
  const AssemblyState& assembly = context.state.assembly;
  auto& inventory = context.host.Inventory();
  const int option = assembly.selected_option;
  if (option == kBladeOption && assembly.blade) {
    if (const auto* blade = inventory.Blade(*assembly.blade)) {
      return Framework::FormatPartRow(context.host.ItemRows(), *blade, buffer);
    }
  } else if (option == kGripOption && assembly.grip) {
    if (const auto* grip = inventory.Grip(*assembly.grip)) {
      return Framework::FormatPartRow(context.host.ItemRows(), *grip, buffer);
    }
  } else if (option >= kFirstGemOption &&
             option < kFirstGemOption + kGemOptionCount) {
    const auto gem_id =
        assembly.gems[static_cast<std::size_t>(option - kFirstGemOption)];
    const auto* gem = gem_id ? inventory.Gem(*gem_id) : nullptr;
    if (gem != nullptr) {
      return Framework::FormatPartRow(context.host.ItemRows(), *gem, buffer);
    }
  }
  return std::nullopt;
}

void ShowAssemblyMessage(Context& context, int gem_slots) {
  const int option = context.state.assembly.selected_option;
  int entry = option + menu12::kSelectBladeToAssembleIndex;
  if (option >= kFirstGemOption) {
    entry = option == gem_slots + kFirstGemOption ? menu12::kPressOkIndex
                                                  : menu12::kSelectGemIndex;
  }
  std::span<const std::uint8_t> message = Menu12Entry(context, entry);
  const std::span<std::uint8_t> buffer = context.host.StringBuffer();
  const std::optional<Framework::ItemRowText> row =
      SelectedPartRow(context, buffer);
  if (row) {
    ShowPartInformation(context, *row, buffer, message);
    return;
  }
  context.host.SetInformationMessage(message);
}

void DrawAssemblyCursor(Context& context, int gem_slots) {
  AssemblyState& assembly = context.state.assembly;
  const std::size_t entry = assembly.selected_option + std::size_t{1};
  if (entry >= kAssemblyCursorPositions.size()) {
    context.host.Refuse(std::format("assembly option {} past the cursor table",
                                    assembly.selected_option));
    return;
  }
  std::uint32_t position = kAssemblyCursorPositions[entry];
  if (assembly.selected_option == gem_slots + kFirstGemOption) {
    position -= PackXy(0, kOkCursorRaise);
  }
  assembly.cursor = static_cast<std::uint8_t>(
      context.host.DrawCursor(assembly.cursor, position));
}

// Up and down move over the parts, the gems and (once ready) "OK".
void MoveAssemblyOption(Context& context, const AssemblyParts& parts,
                        const Framework::Buttons& buttons) {
  AssemblyState& assembly = context.state.assembly;
  const int last = parts.gem_slots + (parts.ready ? 1 : 0) + 1;
  int option = assembly.selected_option;
  if (Repeated(buttons, pad::kUp)) {
    option = option == 0 ? last : option - 1;
  }
  if (Repeated(buttons, pad::kDown)) {
    option = option == last ? 0 : option + 1;
  }
  if (option != assembly.selected_option) {
    context.host.PlaySound(MenuSound::kChange);
    assembly.selected_option = static_cast<std::uint8_t>(option);
  }
  for (int row = 0; row < kOptionRowCount; ++row) {
    context.host.MenuItem(row + kOptionRowBase).selected =
        row == assembly.selected_option ? 1 : 0;
  }
  // The blade and the grip first (the third row's mark gives way to the
  // gems'), then the gem slots and "OK".
  const std::array<ItemSelection, 2> chosen{assembly.blade, assembly.grip};
  MarkEmptyRows(context, 0, chosen);
  MarkEmptyRows(context, kFirstGemOption,
                std::span(assembly.gems)
                    .first(static_cast<std::size_t>(parts.gem_slots)));
  context.host.UpdateInformationVisibility(assembly.selected_option,
                                           kInformationRowState);
  ShowAssemblyMessage(context, parts.gem_slots);
  DrawAssemblyCursor(context, parts.gem_slots);
}

// Step 2: the rows take the pad.
int RunAssemblyRows(Context& context, const AssemblyParts& parts) {
  AssemblyState& assembly = context.state.assembly;
  if (!context.host.RowsIdle()) {
    assembly.ok_blink = 0;
    return 0;
  }
  const Framework::Buttons buttons = context.host.Input();
  if (Pressed(buttons, pad::kTriangle)) {
    return CancelAssembly(context);
  }
  if (parts.ready) {
    if (!AssembleStaged(context)) return 0;
    DrawConfirmationLabel(context, parts.gem_slots + kOkLabelOffset,
                          assembly.ok_blink);
  }
  if (Pressed(buttons, pad::kCross)) {
    return ReturnAssemblyPart(context);
  }
  const int ok_option = parts.gem_slots + kFirstGemOption;
  if (Pressed(buttons, pad::kStart) && parts.ready) {
    context.host.PlaySound(MenuSound::kSelect);
    context.host.MenuItem(assembly.selected_option + kOptionRowBase).selected =
        0;
    assembly.selected_option = static_cast<std::uint8_t>(ok_option);
    assembly.step = kAssemblyAsk;
    return 0;
  }
  if (Pressed(buttons, pad::kCircle)) {
    context.host.PlaySound(MenuSound::kSelect);
    if (assembly.selected_option != ok_option) {
      OpenAssemblyPart(context);
      return 0;
    }
    if (parts.ready) assembly.step = kAssemblyAsk;
  }
  MoveAssemblyOption(context, parts, buttons);
  return 0;
}

void ReturnToAssemblyRows(Context& context) {
  AssemblyState& assembly = context.state.assembly;
  SetAssemblyHeader(context, 0);
  assembly.step = kAssemblyRows;
}

// Steps 3 and 4: the blade or grip list's choice. Choosing the current part
// takes it off; another replaces it and the staged gems.
int TakeChosenPart(Context& context, bool is_blade) {
  AssemblyState& assembly = context.state.assembly;
  const int result =
      is_blade ? SelectAssemblyBlade(context) : SelectAssemblyGrip(context);
  if (result == 0) {
    return 0;
  }
  if (result == -2) {
    return CancelAssembly(context);
  }
  const auto chosen = is_blade ? context.state.blade_selection.chosen
                               : context.state.grip_selection.chosen;
  if (result > 0 && chosen) {
    const auto previous = assembly;
    const auto previous_history = context.state.slot_history;
    auto& part = is_blade ? assembly.blade : assembly.grip;
    const auto other = is_blade ? assembly.grip : assembly.blade;
    const int history = is_blade ? kBladeOption : kGripOption;
    assembly.gems = {};
    FlyOutGemRows(context);
    if (chosen == part) {
      if (assembly.weapon && !DisassembleWeapon(context, *assembly.weapon)) {
        assembly = previous;
        context.state.slot_history = previous_history;
        return 0;
      }
      part.reset();
      PopSlotSelection(context, history);
    } else {
      part = chosen;
      if (is_blade) {
        assembly.selected_option = kGripOption;
      } else {
        assembly.selected_option = assembly.blade ? kFirstGemOption : 0;
      }
      if (other && !AssembleStaged(context)) {
        assembly = previous;
        context.state.slot_history = previous_history;
        return 0;
      }
      RecordSlotSelection(context, history);
    }
  }
  ReturnToAssemblyRows(context);
  return 0;
}

// Step 5: the gem list's choice. Choosing the slot's gem takes it off;
// another goes in and the cursor moves on.
int TakeChosenGem(Context& context) {
  AssemblyState& assembly = context.state.assembly;
  const int result = SelectGem(context);
  if (result == 0) {
    return 0;
  }
  if (result == -2) {
    return CancelAssembly(context);
  }
  const auto chosen = context.state.gem_selection.chosen;
  if (result > 0 && chosen) {
    const auto previous = assembly;
    const auto previous_history = context.state.slot_history;
    const int option = assembly.selected_option;
    const auto gem = static_cast<std::size_t>(option - kFirstGemOption);
    if (option < kFirstGemOption || gem >= assembly.gems.size()) {
      context.host.Refuse(
          std::format("assembly option {} is not a gem slot", option));
    } else if (chosen == assembly.gems[gem]) {
      assembly.gems[gem].reset();
      PopSlotSelection(context, option);
    } else {
      assembly.gems[gem] = chosen;
      RecordSlotSelection(context, option);
      ++assembly.selected_option;
    }
    if (!AssembleStaged(context)) {
      assembly = previous;
      context.state.slot_history = previous_history;
      return 0;
    }
  }
  ReturnToAssemblyRows(context);
  return 0;
}

// Step 7: yes keeps the weapon, no returns to the rows, cancel takes it
// apart.
int AnswerAssembly(Context& context) {
  AssemblyState& assembly = context.state.assembly;
  switch (UpdateThreeChoicePrompt(context, 0)) {
    case kAnswerYes:
      if (!AssembleStaged(context)) {
        assembly.step = kAssemblyChoose;
        return 0;
      }
      context.host.PlaySound(MenuSound::kSelect);
      context.host.ClearMenuExcept(kDetailRow);
      context.host.UpdateEquipmentStatPages(kHideStatPages);
      context.host.UpdateDpPpBars(kHideDpPp);
      assembly.step = kAssemblyFinish;
      break;
    case kAnswerNo:
      context.host.UpdatePrimaryStatPanel(kShowPanel);
      assembly.step = kAssemblyChoose;
      break;
    case kAnswerCancel:
      return CancelAssembly(context);
    default:
      break;
  }
  return 0;
}

// Step 8: the new weapon goes to the menu that names it.
int FinishAssembly(Context& context) {
  if (!context.host.RowsIdle()) {
    return 0;
  }
  context.host.SetCursorColor(0);
  if (!context.state.assembly.weapon ||
      !context.host.RequestRename(
          {.edit_existing = false, .weapon = *context.state.assembly.weapon})) {
    return CancelAssembly(context);
  }
  context.state.assembly.weapon.reset();
  SetAssemblyHeader(context, kFinishedHeader);
  context.host.SetMenuCommandLabel();
  return 1;
}

// _attachGemsMenu's list: each weapon or shield with its gem slot count.
void ListGemEquipment(Context& context, bool is_shield) {
  EquipmentRows rows(context.host.Inventory().Policy().Capacity(
      is_shield ? Items::InventoryTable::kShield
                : Items::InventoryTable::kWeapon));
  context.state.available_items.assign(1, std::nullopt);
  for (const auto equipment :
       OrderedItems(context, is_shield ? ItemCategory::kShield
                                       : ItemCategory::kWeapon)) {
    const std::size_t row = rows.count;
    const std::span<std::uint8_t> description = rows.descriptions[row];
    FormatEquipmentRow(context, rows, is_shield, equipment, description);
    const int slots = EquipmentGemSlots(context, is_shield, equipment);
    context.host.SetTextInteger(0, slots);
    const int entry = (is_shield ? kShieldTextStride : 0) +
                      (slots != 0 ? menu12::kWeaponGemSlotsIndex
                                  : menu12::kWeaponNoGemSlotsIndex);
    if (Render::FormatEncodedText(description, Menu12Entry(context, entry),
                                  context.host.ItemRows().TextArguments())) {
      rows.texts[row].description = description;
    } else {
      context.host.Refuse("gem slot text did not format");
    }
    rows.types[row] |= slots == 0 ? 1 : 0;
    ++rows.count;
    context.state.available_items.push_back(equipment);
  }
  CreateMenuRows(context, kGemListRowInfo + (is_shield ? 1 : 0),
                 std::span(rows.texts).first(rows.count),
                 std::span(rows.types).first(rows.count));
}

// Step 3: the chosen equipment settles into the header and its gems are
// staged.
void SettleGemEquipment(Context& context) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  const bool is_shield = attachment.screen.is_shield;
  const auto id = SettleEquipmentRow(context, attachment.screen,
                                     is_shield ? kShieldIcon : kWeaponIcon);
  if (!id) {
    attachment.screen.step = kScreenTitle;
    return;
  }
  if (is_shield) {
    context.host.SetShieldStats(id);
  } else {
    context.host.SetWeaponStats(id);
  }
  attachment.gem_slots = static_cast<std::uint8_t>(
      GemSlotCount(context, EquipmentGemSlots(context, is_shield, id)));
  context.host.UpdateEquipmentStatPages(kAllStatPages);
  context.host.UpdateDpPpBars(kShowDpPp);
  context.host.UpdatePrimaryStatPanel(kShowPanel);
  attachment.staged = AttachedGems(context, is_shield);
  attachment.screen.appear_step = 0;
  attachment.selected_slot = 0;
  attachment.screen.step = kScreenParts;
  attachment.target = attachment.staged;
  attachment.active = true;
}

// Step 4: the equipment's part rows appear one a frame; an empty gem slot
// gets the "gems" row.
void ShowGemRows(Context& context) {
  EquipmentScreenState& screen = context.state.gem_attachment.screen;
  if (screen.appear_step >= kComponentRows) {
    screen.step = kGemChoose;
    return;
  }
  ++screen.appear_step;
  const auto reference = context.state.combining_item;
  if (!reference) return;
  const MenuRow* row =
      screen.is_shield
          ? Framework::CreateShieldGemRow(context.host.ItemRows(),
                                          screen.appear_step, *reference, true)
          : Framework::CreateWeaponComponentRow(
                context.host.ItemRows(), screen.appear_step, *reference, true);
  if (row != nullptr && row->unselectable != 0) {
    CreateEmptyGemSlotRow(context, screen.appear_step);
  }
}

int GemRowOffset(bool is_shield) { return is_shield ? 0 : kWeaponGemRowOffset; }

void ShowGemMessage(Context& context) {
  const GemAttachmentState& attachment = context.state.gem_attachment;
  std::array<std::uint8_t, kRowTextBytes> buffer{};
  std::span<const std::uint8_t> message =
      Menu12Text(context, menu12::kSelectGem);
  const std::size_t slot = attachment.selected_slot;
  if (slot == attachment.gem_slots) {
    message = Menu12Text(context, menu12::kPressOk);
  } else if (slot < attachment.staged.size() && attachment.staged[slot]) {
    const auto* gem = context.host.Inventory().Gem(*attachment.staged[slot]);
    if (gem != nullptr) {
      const Framework::ItemRowText row =
          Framework::FormatPartRow(context.host.ItemRows(), *gem, buffer);
      ShowPartInformation(context, row, buffer, message);
      return;
    }
  }
  context.host.SetInformationMessage(message);
}

// Up and down move over the gem slots and "OK".
void MoveGemSlot(Context& context, const Framework::Buttons& buttons) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  const int last = attachment.gem_slots;
  int slot = attachment.selected_slot;
  if (Repeated(buttons, pad::kUp)) {
    slot = slot == 0 ? last : slot - 1;
  }
  if (Repeated(buttons, pad::kDown)) {
    slot = slot == last ? 0 : slot + 1;
  }
  if (slot != attachment.selected_slot) {
    context.host.PlaySound(MenuSound::kChange);
    attachment.selected_slot = static_cast<std::uint8_t>(slot);
  }
  const int offset = GemRowOffset(attachment.screen.is_shield);
  for (int i = 0; i < last; ++i) {
    context.host.MenuItem(kOptionRowBase + offset + i).selected =
        i == attachment.selected_slot ? 1 : 0;
  }
  MarkEmptyRows(
      context, 0,
      std::span(attachment.staged).first(static_cast<std::size_t>(last)));
  context.host.UpdateInformationVisibility(attachment.selected_slot,
                                           kInformationRowState);
  ShowGemMessage(context);
  int y = ((offset + attachment.selected_slot) * kRowPitch) + kGemCursorTopY;
  if (attachment.selected_slot == last) {
    y -= kOkCursorRaise;
  }
  attachment.cursor = static_cast<std::uint8_t>(
      context.host.DrawCursor(attachment.cursor, PackXy(kGemCursorX, y)));
}

// Step 5: the gem rows take the pad.
int RunGemRows(Context& context) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  EquipmentScreenState& screen = attachment.screen;
  if (!context.host.RowsIdle()) {
    attachment.ok_blink = 0;
    return 0;
  }
  const Framework::Buttons buttons = context.host.Input();
  if (Pressed(buttons, pad::kTriangle)) {
    return RestoreGemsAndLeaveSelection(context, attachment.target,
                                        screen.is_shield);
  }
  const int offset = GemRowOffset(screen.is_shield);
  attachment.ok_blink =
      static_cast<std::uint8_t>(attachment.ok_blink + kBlinkStep);
  DrawConfirmationLabel(context, attachment.gem_slots + offset,
                        attachment.ok_blink);
  if (Pressed(buttons, pad::kCross)) {
    if (RestoreGemsAndLeaveSelection(context, attachment.target,
                                     screen.is_shield) != 0) {
      screen.step = kScreenTitle;
    }
  } else if (Pressed(buttons, pad::kStart)) {
    context.host.PlaySound(MenuSound::kSelect);
    context.host.MenuItem(offset + attachment.selected_slot + kOptionRowBase)
        .selected = 0;
    screen.step = kGemAsk;
    attachment.selected_slot = attachment.gem_slots;
  } else if (Pressed(buttons, pad::kCircle)) {
    context.host.PlaySound(MenuSound::kSelect);
    const int slot = attachment.selected_slot;
    if (slot == attachment.gem_slots) {
      screen.step = kGemAsk;
    } else {
      context.host.ClearMenuExcept(kNoRow);
      SelectGem(context, GemListRequest(slot + offset + 1,
                                        static_cast<std::size_t>(slot),
                                        attachment.staged));
      screen.step = kGemSelect;
    }
  } else {
    MoveGemSlot(context, buttons);
  }
  return 0;
}

// The chosen gem goes into the selected slot (or, when it is the slot's,
// comes out) at once, and the cursor moves on.
void SwapSlotGem(Context& context, Items::ItemHandle chosen) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  const bool is_shield = attachment.screen.is_shield;
  const std::size_t slot = attachment.selected_slot;
  if (slot >= attachment.staged.size() || slot >= attachment.gem_slots ||
      !context.state.combining_item) {
    context.host.Refuse(std::format("gem slot {} outside the record", slot));
    return;
  }
  auto next = attachment.staged;
  const bool remove = next[slot] == chosen;
  next[slot] = remove ? ItemSelection{} : chosen;
  const auto changed = context.host.Inventory().SetGems(
      *context.state.combining_item, {next.begin(), next.end()});
  if (!changed) {
    context.host.Refuse(changed.error());
    return;
  }
  attachment.staged = next;
  if (!remove) ++attachment.selected_slot;
  ReequipCombining(context, is_shield);
}

// The changed equipment's header row and stats.
void ShowGemEquipment(Context& context) {
  const bool is_shield = context.state.gem_attachment.screen.is_shield;
  const auto reference = context.state.combining_item;
  if (!reference || !CheckItem(context, *reference,
                               is_shield ? Items::InventoryTable::kShield
                                         : Items::InventoryTable::kWeapon)) {
    return;
  }
  context.host.SetEnabledStatPages(kAllStatPages);
  context.host.UpdateDpPpBars(kAssemblyDpPp);
  if (is_shield) {
    context.host.SetShieldStats(reference);
  } else {
    context.host.SetWeaponStats(reference);
  }
  EquipmentRows rows(1);
  FormatEquipmentRow(context, rows, is_shield, *reference,
                     rows.descriptions[0]);
  const auto& text = rows.texts[0];
  auto* row = text.name_id.empty()
                  ? &context.host.SetMenuItem(kGemEquipmentRow, text.name)
                  : context.host.ItemRows().SetMenuItemLabel(kGemEquipmentRow,
                                                             text.name_id);
  if (!row) return;
  row->state = RowState::kSlideX;
  row->target0 = kGemEquipmentX;
  row->selected = 1;
  const std::int32_t type = rows.types[0];
  row->row_icon = static_cast<std::uint8_t>(type >> kRowIconShift);
  row->material =
      static_cast<std::uint8_t>((type >> kMaterialShift) & kMaterialMask);
}

// Step 6: the gem list's choice.
int TakeSlotGem(Context& context) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  const int result = SelectGem(context);
  if (result == 0) {
    return 0;
  }
  if (result == -2) {
    return RestoreGemsAndLeaveSelection(context, attachment.target,
                                        attachment.screen.is_shield);
  }
  if (result > 0 && context.state.gem_selection.chosen) {
    SwapSlotGem(context, *context.state.gem_selection.chosen);
  }
  ShowGemEquipment(context);
  attachment.screen.appear_step = 0;
  attachment.screen.step = kScreenParts;
  return 0;
}

// Step 8: yes keeps the gems, no returns to the slots, cancel restores
// them.
int AnswerGemAttachment(Context& context) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  switch (UpdateThreeChoicePrompt(context, 0)) {
    case kAnswerYes: {
      if (!context.state.combining_item) return 0;
      const auto committed = context.host.Inventory().SetGems(
          *context.state.combining_item,
          {attachment.staged.begin(), attachment.staged.end()});
      if (!committed) {
        context.host.Refuse(committed.error());
        attachment.screen.step = kGemChoose;
        return 0;
      }
      ReequipCombining(context, attachment.screen.is_shield);
      attachment.active = false;
      context.host.PlaySoundEffect(sfx::kCombine);
      context.host.InitializeInformationBox();
      context.host.UpdateEquipmentStatPages(kHideStatPages);
      context.host.UpdateDpPpBars(kHideDpPp);
      context.host.ClearMenuExcept(kNoRow);
      context.host.FlyOutRowLeft(kTitleRow);
      return 1;
    }
    case kAnswerNo:
      context.host.PlaySound(MenuSound::kLeave);
      context.host.UpdatePrimaryStatPanel(kShowPanel);
      attachment.screen.step = kGemChoose;
      break;
    case kAnswerCancel:
      return RestoreGemsAndLeaveSelection(context, attachment.target,
                                          attachment.screen.is_shield);
    default:
      break;
  }
  return 0;
}

// _attachGemsTopMenu's rows: weapons and shields, "no items" when there are
// none.
void ShowGemCategoryRows(Context& context, CategoryState& menu) {
  std::array<RowText, kGemCategories.size()> texts{};
  std::array<std::int32_t, kGemCategories.size()> types{};
  const auto& inventory = context.host.Inventory();
  for (std::size_t row = 0; row < kGemCategories.size(); ++row) {
    const int name_entry = menu12::kWeaponsIndex + static_cast<int>(row * 2);
    texts[row] = {.name = Menu12Entry(context, name_entry),
                  .description = Menu12Entry(context, name_entry + 1)};
    if (Items::Inventory::CountItems(kGemCategories[row], inventory) == 0) {
      types[row] = 1;
      texts[row].description = Menu12Text(context, menu12::kNoItems);
    }
  }
  CreateCategoryRows(context, menu, kGemCategoryRowInfo, texts, types);
}

int OpenGemScreen(Context& context, CategoryState& menu) {
  const int category = context.host.SelectedRow() + 1;
  if (category < 0) {
    context.host.ClearMenuExcept(kTitleRow);
    return category;
  }
  if (category > 0) {
    context.host.ClearMenuExcept(kNoRow);
    UpdateGemAttachment(context, category);
    menu.step = kCategoryRun;
  }
  return 0;
}

int RunGemScreen(Context& context, CategoryState& menu) {
  const int result = UpdateGemAttachment(context, 0);
  if (result != -1) {
    return result;
  }
  menu.step = kCategoryReturn;
  return 0;
}
}  // namespace

// decomp: MENUC.PRG pushSelectionHistory (src/MENU/MENUC.PRG/168.c:66; was
// _pushSelectionHistory)
void RecordSlotSelection(Context& context, int index) {
  std::array<std::uint32_t, kSlotHistoryCount>& history =
      context.state.slot_history;
  if (index < 0) {
    context.host.Refuse(std::format("selection history slot {}", index));
    return;
  }
  if (static_cast<std::size_t>(index) >= history.size()) {
    history.fill(0);
    return;
  }
  history[static_cast<std::size_t>(index)] =
      *std::ranges::max_element(history) + 1;
}

// decomp: MENUC.PRG popSelectionHistory (src/MENU/MENUC.PRG/168.c:93; was
// _popSelectionHistory)
int PopSlotSelection(Context& context, int index) {
  std::array<std::uint32_t, kSlotHistoryCount>& history =
      context.state.slot_history;
  if (index < 0) {
    context.host.Refuse(std::format("selection history slot {}", index));
    return 0;
  }
  if (static_cast<std::size_t>(index) < history.size()) {
    history[static_cast<std::size_t>(index)] = 0;
    return 0;
  }
  // The latest selection is the first greatest entry.
  const auto latest = std::ranges::max_element(history);
  if (*latest == 0) {
    return 0;
  }
  *latest = 0;
  return static_cast<int>(latest - history.begin()) + 1;
}

// decomp: MENUC.PRG disassembleWeapon (src/MENU/MENUC.PRG/168.c:320; was
// _disassembleWeapon)
bool DisassembleWeapon(Context& context, Items::ItemHandle weapon) {
  const auto removed = context.host.Inventory().Disassemble(weapon);
  if (!removed) {
    context.host.Refuse(removed.error());
    return false;
  }
  if (context.state.assembly.weapon == weapon) {
    context.state.assembly.weapon.reset();
  }
  if (context.state.combining_item == weapon) {
    context.state.combining_item.reset();
  }
  RebuildWeaponOrder(context);
  return true;
}

// decomp: MENUC.PRG assembleWeapon (src/MENU/MENUC.PRG/168.c:355; was
// _assembleWeapon)
bool AssembleWeapon(Context& context, Items::ItemHandle blade,
                    Items::ItemHandle grip, const GemSelection& gems) {
  Items::WeaponAssembly assembly{
      .blade = blade, .grip = grip, .gems = {gems.begin(), gems.end()}};
  assembly.name.fill(static_cast<char>(Render::kTextTerminator));
  const auto built = context.host.Inventory().Assemble(
      assembly, context.state.assembly.weapon);
  if (!built) {
    context.host.Refuse(built.error());
    return false;
  }
  context.state.assembly.weapon = *built;
  context.state.combining_item = *built;
  RebuildWeaponOrder(context);
  return true;
}

// decomp: MENUC.PRG disassembleShield (src/MENU/MENUC.PRG/168.c:394; was
// _disassembleShield)
bool DetachShieldGems(Context& context, Items::ItemHandle shield) {
  if (!CheckItem(context, shield, Items::InventoryTable::kShield)) return false;
  const auto detached = context.host.Inventory().SetGems(shield, {});
  if (!detached) {
    context.host.Refuse(detached.error());
    return false;
  }
  return true;
}

// decomp: MENUC.PRG isValidGrip (src/MENU/MENUC.PRG/168.c:413; was
// _isValidGrip)
bool IsGripCompatible(Context& context, const Items::BladeItem* blade,
                      const Items::GripItem* grip) {
  if (blade == nullptr || grip == nullptr) {
    return true;
  }
  if (grip->category >= kGripBladeCategories.size()) {
    context.host.Refuse(std::format("grip category {} outside the {} kinds",
                                    grip->category,
                                    kGripBladeCategories.size()));
    return false;
  }
  if (blade->category >= kWordBits) {
    context.host.Refuse(std::format("blade category {} past the category bits",
                                    blade->category));
    return false;
  }
  return ((1U << blade->category) & kGripBladeCategories[grip->category]) != 0;
}

// decomp: MENUC.PRG setUiStats (src/MENU/MENUC.PRG/168.c:739; was _setUiStats)
void SetAssemblyStats(Context& context, ItemSelection blade,
                      ItemSelection grip) {
  context.host.ResetEquipmentStats();
  context.host.SetRangeAndRisk(0, 0, 0, 1);
  context.host.SetEquipmentSubtype(0);
  if (blade && grip && context.state.assembly.weapon) {
    context.host.SetWeaponStats(context.state.assembly.weapon);
  } else if (blade) {
    context.host.SetBladeStats(blade);
  } else if (grip) {
    context.host.SetGripStats(grip);
  }
  context.host.SetEnabledStatPages(kAllStatPages);
  context.host.UpdateDpPpBars(kAssemblyDpPp);
}

// decomp: MENUC.PRG assembleBladeMenuHeader (src/MENU/MENUC.PRG/168.c:773; was
// _assembleBladeMenuHeader)
void SetAssemblyHeader(Context& context, int text) {
  MenuRow& row = context.host.SetMenuItem(
      kAssemblyHeader, Menu12Entry(context, text + menu12::kAssembleIndex));
  row.row_icon = static_cast<std::uint8_t>(kWeaponIcon);
  row.selected = 1;
  if (text == 0) {
    SetAssemblyStats(context, context.state.assembly.blade,
                     context.state.assembly.grip);
  }
}

// decomp: MENUC.PRG assembleBladeMenu (src/MENU/MENUC.PRG/168.c:811; was
// _assembleBladeMenu)
int SelectAssemblyBlade(Context& context,
                        std::optional<PartSelectionRequest> request) {
  return SelectPart<BladePart>(context, request);
}

// decomp: MENUC.PRG assembleGripMenu (src/MENU/MENUC.PRG/168.c:932; was
// _assembleGripMenu)
int SelectAssemblyGrip(Context& context,
                       std::optional<PartSelectionRequest> request) {
  return SelectPart<GripPart>(context, request);
}

// decomp: MENUC.PRG attachGem (src/MENU/MENUC.PRG/168.c:1054; was _attachGem)
int SelectGem(Context& context, std::optional<PartSelectionRequest> request) {
  return SelectPart<GemPart>(context, request);
}

// decomp: MENUC.PRG leaveAssembleMenu (src/MENU/MENUC.PRG/168.c:1159; was
// _leaveAssembleMenu)
int CancelAssembly(Context& context) {
  if (context.state.assembly.weapon) {
    DisassembleWeapon(context, *context.state.assembly.weapon);
  }
  context.state.assembly = {};
  context.state.combining_item.reset();
  return LeaveItemSelection(context, true);
}

// decomp: MENUC.PRG assembleMenu (src/MENU/MENUC.PRG/168.c:1173; was
// _assembleMenu)
int UpdateAssembly(Context& context, bool initialize) {
  AssemblyState& assembly = context.state.assembly;
  if (initialize) {
    StartAssembly(context);
    return 0;
  }
  const auto& inventory = context.host.Inventory();
  if ((assembly.weapon && inventory.Weapon(*assembly.weapon) == nullptr) ||
      (assembly.blade && inventory.Blade(*assembly.blade) == nullptr) ||
      (assembly.grip && inventory.Grip(*assembly.grip) == nullptr) ||
      std::ranges::any_of(assembly.gems, [&](const auto& gem) {
        return gem && inventory.Gem(*gem) == nullptr;
      })) {
    context.host.Refuse("assembly contains a stale or foreign selection");
    return CancelAssembly(context);
  }
  const AssemblyParts parts = StagedParts(context);
  assembly.ok_blink = static_cast<std::uint8_t>(assembly.ok_blink + kBlinkStep);
  if (assembly.step != kAssemblyChoose) {
    assembly.ok_blink = 0;
  }
  switch (assembly.step) {
    case kAssemblyTitle:
      if (context.host.RowsIdle()) {
        InitializeEquipmentHeader(context, menu12::kAssemble, kWeaponIcon);
        context.host.SetEquipmentSubtype(0);
        assembly.step = kAssemblyRows;
      }
      break;
    case kAssemblyRows:
      if (!ShowAssemblyRows(context, parts)) return CancelAssembly(context);
      assembly.step = kAssemblyChoose;
      break;
    case kAssemblyChoose:
      return RunAssemblyRows(context, parts);
    case kAssemblyBlade:
      return TakeChosenPart(context, true);
    case kAssemblyGrip:
      return TakeChosenPart(context, false);
    case kAssemblyGem:
      return TakeChosenGem(context);
    case kAssemblyAsk:
      AskAttachment(context, assembly.step);
      break;
    case kAssemblyAnswer:
      return AnswerAssembly(context);
    case kAssemblyFinish:
      return FinishAssembly(context);
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG addGemSelector (src/MENU/MENUC.PRG/168.c:1608; was
// _addGemSelector)
void CreateEmptyGemSlotRow(Context& context, int row) {
  MenuRow& slot = context.host.SetMenuItem({.row = row + kDetailRow,
                                            .x = kOffscreenX,
                                            .y = (row * kRowPitch) + kRowTopY,
                                            .w = kGemRowWidth,
                                            .background_width = 0},
                                           Menu12Text(context, menu12::kGems));
  slot.state = RowState::kSlideX;
  slot.target0 = kGemRowX;
  slot.font_color = 1;
}

// decomp: MENUC.PRG attachGems (src/MENU/MENUC.PRG/168.c:1624; was _attachGems)
int RestoreGemsAndLeaveSelection(Context& context, const GemSelection& gems,
                                 bool is_shield) {
  if (context.state.combining_item) {
    const auto restored = context.host.Inventory().SetGems(
        *context.state.combining_item, {gems.begin(), gems.end()});
    if (!restored) {
      context.host.Refuse(restored.error());
      return 0;
    }
    ReequipCombining(context, is_shield);
    context.state.gem_attachment.staged = gems;
  }
  context.state.gem_attachment.active = false;
  return LeaveItemSelection(context, true);
}

// decomp: MENUC.PRG attachGemsMenu (src/MENU/MENUC.PRG/168.c:1674; was
// _attachGemsMenu)
int UpdateGemAttachment(Context& context, int category) {
  GemAttachmentState& attachment = context.state.gem_attachment;
  EquipmentScreenState& screen = attachment.screen;
  if (category != 0) {
    if (attachment.active && screen.item) {
      const auto restored = context.host.Inventory().SetGems(
          *screen.item, {attachment.target.begin(), attachment.target.end()});
      if (!restored) {
        context.host.Refuse(restored.error());
        return 0;
      }
      context.state.combining_item = screen.item;
      ReequipCombining(context, screen.is_shield);
    }
    attachment = {};
    context.state.combining_item.reset();
    context.state.gem_selection = {};
    context.state.item_list = {};
    context.state.available_items.clear();
    context.host.InitInformationTextBox(1);
    screen.is_shield = category - 1 != 0;
    screen.step = kScreenTitle;
    return 0;
  }
  if (screen.step >= kScreenParts &&
      (!context.state.combining_item ||
       !CheckItem(context, *context.state.combining_item,
                  screen.is_shield ? Items::InventoryTable::kShield
                                   : Items::InventoryTable::kWeapon))) {
    attachment = {};
    context.state.combining_item.reset();
    return LeaveItemSelection(context, true);
  }
  switch (screen.step) {
    case kScreenTitle:
      if (context.host.RowsIdle()) {
        SetTitleRow(context, kTitleRow,
                    Menu12EntryOffset(context, (screen.is_shield ? 1 : 0) +
                                                   menu12::kAttachWeaponIndex));
        screen.step = kScreenList;
      }
      break;
    case kScreenList:
      if (context.host.RowsIdle()) {
        ListGemEquipment(context, screen.is_shield);
        screen.step = kScreenPick;
      }
      break;
    case kScreenPick:
      return PickEquipmentRow(context, screen);
    case kScreenSettle:
      if (context.host.RowsIdle()) {
        SettleGemEquipment(context);
      }
      break;
    case kScreenParts:
      ShowGemRows(context);
      break;
    case kGemChoose:
      return RunGemRows(context);
    case kGemSelect:
      return TakeSlotGem(context);
    case kGemAsk:
      AskAttachment(context, screen.step);
      break;
    case kGemAnswer:
      return AnswerGemAttachment(context);
    default:
      break;
  }
  return 0;
}

// decomp: MENUC.PRG attachGemsTopMenu (src/MENU/MENUC.PRG/168.c:2024; was
// _attachGemsTopMenu)
int UpdateGemCategoryMenu(Context& context, bool initialize) {
  CategoryState& menu = context.state.gem_category;
  if (initialize) {
    menu.keep_cursor = true;
    context.host.FlyOutRowsAndHoistSelection(1, 1);
    menu.step = kCategoryRows;
    return 0;
  }
  if (menu.step == kCategoryRows) {
    if (context.host.RowsIdle()) {
      ShowGemCategoryRows(context, menu);
    }
  } else if (menu.step == kCategoryChoose) {
    return OpenGemScreen(context, menu);
  } else if (menu.step == kCategoryRun) {
    return RunGemScreen(context, menu);
  } else if (menu.step == kCategoryReturn) {
    ReturnToCategory(context, menu, kGemSubtitleRow, menu12::kAttachGems);
  }
  return 0;
}
}  // namespace VS::Menu::Setup
