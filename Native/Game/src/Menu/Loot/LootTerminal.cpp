#include "Menu/Loot/LootTerminal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace VS::Menu::Loot {
namespace {
constexpr std::uint8_t kAnimationSteps = 10;
constexpr std::uint8_t kIconSteps = 4;
constexpr std::uint8_t kPreviewChangeStep = 6;
constexpr std::uint8_t kPreviewAll = 128;
constexpr std::int32_t kSlidePixels = 32;
constexpr std::int32_t kTitleRow = 3;
constexpr std::int32_t kYesRow = 30;
constexpr std::int32_t kNoRow = 31;
constexpr std::int32_t kFirstLootRow = 32;
constexpr std::int32_t kMenuRight = 320;
constexpr std::int32_t kTitleX = 180;
constexpr std::int32_t kTitleY = 18;
constexpr std::int32_t kCategoryY = 34;
constexpr std::int32_t kTitleWidth = 126;
constexpr std::int32_t kCategoryWidth = 140;
constexpr std::int32_t kTitleStyle = 8;
constexpr std::int32_t kPromptX = 194;
constexpr std::int32_t kYesY = 146;
constexpr std::int32_t kNoY = 162;
constexpr std::int32_t kPromptCursorBase = 8;
constexpr std::int32_t kLootCursorX = 10;
constexpr std::int32_t kLootCursorY = 42;
constexpr std::int32_t kRowHeight = 16;
constexpr std::int32_t kHiddenHudOffset = 0x200000;
constexpr std::int32_t kComparisonActor = 16;
constexpr std::uint16_t kStackMaximum = 100;
constexpr std::uint32_t kFaceButtons = 255;
constexpr std::uint32_t kConfirm = 0x20;
constexpr std::uint32_t kCancel = 0x40;
constexpr std::uint32_t kTakeAll = 0x80;
constexpr std::uint32_t kUp = 0x1000;
constexpr std::uint32_t kDown = 0x4000;
constexpr std::uint8_t kClaimDelay = 3;
constexpr std::uint8_t kSelectionStateMask = 7;
constexpr std::uint8_t kPreviewRowMask = 15;
constexpr std::uint8_t kDisassemblyRoot = 2;
constexpr std::uint8_t kDetachedShield = 3;
constexpr std::uint8_t kDetachedPart = 4;
constexpr std::uint8_t kDetachedGem = 5;
constexpr std::uint8_t kWeaponPartsWithRoot = 3;

enum TransitionStep : std::uint8_t {
  kTransitionBegin,
  kTransitionHideHud,
  kTransitionInventory,
  kTransitionReturn,
};
enum ScreenStep : std::uint8_t {
  kScreenInitialize,
  kScreenLoadText,
  kScreenWaitRows,
  kScreenSelection,
  kScreenEmpty,
  kScreenTeardown,
};
enum OrganizationChoice : std::int32_t {
  kOrganizeInventory = 1,
  kDisassembleItem,
  kConsolidateStack,
};

enum PromptStep : std::uint8_t {
  kPreview,
  kShowYes,
  kShowNo,
  kWaitRows,
  kChoose,
  kApply,
  kRestore,
  kWaitExit,
};
enum SelectionStep : std::uint8_t {
  kInitialize,
  kInput,
  kLeave,
  kOrganize,
  kInventory,
  kDisassemble,
  kConsolidate,
  kWaitInput,
  kWaitPanels,
  kRemoveClaimed,
};

void RequireCategory(LootCategory category, LootTerminalHost& host) {
  if (category >= LootCategory::kManage) {
    host.Refuse("loot category outside the seven item tables");
  }
}
void RequireCount(std::size_t count, LootTerminalHost& host) {
  if (count > host.Workspace().rows.size()) {
    host.Refuse("loot count exceeds owned rows");
  }
}
void RequireItem(const LootRow& row, LootTerminalHost& host) {
  const auto category = static_cast<LootCategory>(row.category);
  RequireCategory(category, host);
  if (CheckLootRow(row, host.Workspace().inventory) !=
      Items::ItemsStatus::kOk) {
    host.Refuse("loot row has a stale, foreign or mismatched item handle");
  }
}
void RequireRows(std::span<const LootRow> rows, std::size_t count,
                 const Items::InventoryModel& inventory,
                 LootTerminalHost& host) {
  RequireCount(count, host);
  if (count > rows.size()) host.Refuse("loot row span is too short");
  for (const auto& row : rows.first(count)) {
    if (CheckLootRow(row, inventory) != Items::ItemsStatus::kOk) {
      host.Refuse("loot row has a stale, foreign or mismatched item handle");
    }
  }
}
void RequireRows(std::span<const LootRow> rows, std::size_t count,
                 LootTerminalHost& host) {
  RequireRows(rows, count, host.Workspace().inventory, host);
}
Items::ItemHandle PartHandle(const Items::InventoryModel& inventory,
                             Items::InventoryTable table, std::size_t slot,
                             LootTerminalHost& host) {
  const auto part = inventory.HandleAt(table, slot);
  if (!part) host.Refuse("loot component is missing");
  return *part;
}
const Content::ItemDefinition& LootDefinition(
    const Items::InventoryModel& inventory, std::string_view definition,
    LootTerminalHost& host) {
  const auto reference = inventory.Items().Find(definition);
  const auto* item = reference ? inventory.Items().Get(*reference) : nullptr;
  if (item == nullptr) host.Refuse("loot item definition is missing");
  return *item;
}
std::size_t SelectedRow(LootTerminalHost& host) {
  const auto& cursor = host.Runtime().cursor;
  RequireCount(cursor.count, host);
  if (cursor.selected >= kVisibleLootRows || cursor.offset >= cursor.count) {
    host.Refuse("selected loot row outside the visible list");
  }
  const auto index = std::size_t{cursor.selected} + cursor.offset;
  if (cursor.selected >= kVisibleLootRows || index >= cursor.count) {
    host.Refuse("selected loot row outside the visible list");
  }
  RequireItem(host.Workspace().rows[index], host);
  return index;
}
void EraseRow(std::span<LootRow> rows, std::size_t& count, std::size_t index) {
  --count;
  for (; index < count; ++index) rows[index] = rows[index + 1];
  rows[count] = {};
}
void ShowPromptRow(LootTerminalHost& host, bool yes) {
  auto& row = host.SetRow(
      {.row = yes ? kYesRow : kNoRow,
       .x = kMenuRight,
       .y = yes ? kYesY : kNoY,
       .w = kTitleWidth,
       .background_width = 0},
      host.Text(yes ? LootTerminalText::kYes : LootTerminalText::kNo));
  row.state = Framework::RowState::kSlideX;
  row.target0 = kPromptX;
}
void HidePrompt(LootTerminalHost& host) {
  host.FlyOutRight(kYesRow);
  host.FlyOutRight(kNoRow);
  host.Runtime().show_loot = 0;
}

PromptStep OpenConfirmation(LootTerminalHost& host, LootTerminalText prompt,
                            std::string_view definition) {
  host.InitializeInformation(true);
  if (host.SetInformation(host.Text(prompt), definition)) return kWaitRows;
  HidePrompt(host);
  host.DismissInformation();
  host.PlaySound(LootTerminalSound::kInvalid);
  return kRestore;
}

void PollPrompt(std::uint8_t& step, std::uint8_t& choice,
                std::uint8_t& animation, LootTerminalHost& host,
                LootTerminalSound apply_sound) {
  if (choice > 1) host.Refuse("loot confirmation choice is not yes or no");
  host.Row(kYesRow + choice).selected = 1;
  host.Row(kNoRow - choice).selected = 0;
  const auto buttons = host.Buttons();
  if ((buttons.pressed & (kConfirm | kCancel)) != 0) {
    HidePrompt(host);
    const bool cancel = choice != 0 || (buttons.pressed & kCancel) != 0;
    host.PlaySound(cancel ? LootTerminalSound::kLeave : apply_sound);
    step = cancel ? kRestore : kApply;
    if (host.Runtime().information_shown == 0) host.DismissInformation();
    return;
  }
  if ((buttons.repeat & (kUp | kDown)) != 0) {
    host.PlaySound(LootTerminalSound::kChange);
    choice = 1 - choice;
  }
  animation = host.DrawPromptCursor(animation, choice + kPromptCursorBase);
}
std::int32_t PanelOffset(std::uint8_t enabled, std::uint8_t& step,
                         LootTerminalHost& host) {
  if (step > kAnimationSteps) host.Refuse("loot panel animation outside curve");
  if (enabled != 0) {
    if (step < kAnimationSteps) ++step;
    return host.AnimationOffset(kAnimationSteps - step);
  }
  if (step != 0) --step;
  return (kAnimationSteps - step) * kSlidePixels;
}
void RenderInventoryPanels(LootTerminalHost& host) {
  auto& ui = host.Runtime().inventory_ui;
  const auto secondary =
      PanelOffset(ui.secondary_title, ui.secondary_step, host);
  if (ui.secondary_step != 0 && ui.icon_on_top == 0) {
    const auto category = static_cast<LootCategory>(
        (host.Runtime().inventory_category - 1U) & kSelectionStateMask);
    auto& row = host.SetRow({.row = kNoRow,
                             .x = secondary + kTitleX,
                             .y = kCategoryY,
                             .w = kCategoryWidth,
                             .background_width = kTitleStyle},
                            host.Text(LootTerminalText::kCategoryTitle,
                                      static_cast<std::int32_t>(category)));
    row.selected = 1;
    if (category != LootCategory::kManage) {
      row.max = host.Capacity(category);
      row.count = static_cast<std::uint16_t>(host.CountItems(category));
    }
  }
  host.RenderAshley(Framework::AshleyRenderMode::kRender);
  if (ui.icons_step > kIconSteps) {
    host.Refuse("loot icon animation outside curve");
  }
  if (ui.category_icons != 0) {
    if (ui.icons_step < kIconSteps) ++ui.icons_step;
  } else if (ui.icons_step != 0) {
    --ui.icons_step;
  }
  host.DrawCategoryIcons(ui.icons_step, ui.icon_on_top);
  const auto status = PanelOffset(ui.status_command, ui.status_step, host);
  if (ui.status_step != 0) host.DrawStatusCommand(status, ui.status_command);
}
void BeginInventoryView(InventoryTransitionState& state,
                        LootTerminalHost& host) {
  host.HideInventoryPanels();
  auto& runtime = host.Runtime();
  runtime.inventory_ui.secondary_step = 0;
  runtime.inventory_ui.icons_step = 0;
  runtime.inventory_ui.status_step = 0;
  runtime.inventory_ui.icon_on_top = 0;
  if (!host.RowsReady()) return;
  host.SetFieldRenderingEnabled(false);
  state.hud_was_hidden = runtime.hud_hidden;
  if (state.hud_was_hidden == 0) {
    host.SetHudHidden(true);
    runtime.hud_slide_offset = kHiddenHudOffset;
  }
  host.RenderAshley(Framework::AshleyRenderMode::kInit);
  static_cast<void>(host.LootInventory(true));
  state.step = kTransitionInventory;
}
void EndInventoryView(InventoryTransitionState& state, LootTerminalHost& host) {
  if (host.LootInventory(false) == 0) return;
  host.HideInventoryPanels();
  host.ClearMenu();
  host.SetFieldRenderingEnabled(true);
  if (state.hud_was_hidden == 0) {
    host.SetHudHidden(false);
    host.Runtime().hud_slide_offset = 0;
  }
  host.RenderAshley(Framework::AshleyRenderMode::kRestore);
  state.step = kTransitionReturn;
  if (host.Runtime().information_shown == 0) host.DismissInformation();
}
Items::GemSockets AttachedGems(const Items::InventoryModel& inventory,
                               LootCategory category, Items::ItemHandle item,
                               LootTerminalHost& host) {
  RequireCategory(category, host);
  Items::GemSockets gems{};
  if (category == LootCategory::kWeapon) {
    const auto* weapon = inventory.Weapon(item);
    if (weapon == nullptr) {
      host.Refuse("disassembly weapon is stale or foreign");
    }
    static_cast<void>(PartHandle(inventory, Items::InventoryTable::kBlade,
                                 weapon->blade, host));
    static_cast<void>(PartHandle(inventory, Items::InventoryTable::kGrip,
                                 weapon->grip, host));
    gems = weapon->gems;
  } else if (category == LootCategory::kShield) {
    const auto* shield = inventory.Shield(item);
    if (shield == nullptr) {
      host.Refuse("disassembly shield is stale or foreign");
    }
    gems = shield->gems;
  } else {
    host.Refuse("only weapons and shields can be disassembled");
  }
  for (auto gem : gems) {
    if (gem) {
      static_cast<void>(
          PartHandle(inventory, Items::InventoryTable::kGem, *gem, host));
    }
  }
  return gems;
}
Items::ItemHandle DisassemblyItem(const DisassemblyState& state,
                                  LootTerminalHost& host) {
  RequireCount(state.saved_count, host);
  if (state.target_row >= state.saved_count) {
    host.Refuse("disassembly target outside saved loot rows");
  }
  const auto& row = host.Workspace().working_rows[state.target_row];
  if (row.category != static_cast<std::uint8_t>(state.category)) {
    host.Refuse("disassembly target category changed during preview");
  }
  RequireItem(row, host);
  return row.item;
}
void PreviewDisassembly(const DisassemblyState& state, LootTerminalHost& host) {
  auto& workspace = host.Workspace();
  auto& runtime = host.Runtime();
  const auto item = DisassemblyItem(state, host);
  const auto gems =
      AttachedGems(workspace.inventory, state.category, item, host);
  const auto components = std::ranges::count_if(
      gems, [](const auto& gem) { return gem.has_value(); });
  const std::size_t preview_count =
      (state.category == LootCategory::kWeapon ? 3U : 2U) +
      static_cast<std::size_t>(components);
  if (preview_count > workspace.rows.size()) {
    host.Refuse("disassembly preview exceeds the owned rows");
  }
  std::ranges::fill(workspace.rows, LootRow{});
  workspace.rows[0] = {static_cast<std::uint8_t>(state.category), item, 0,
                       kDisassemblyRoot};
  if (state.category == LootCategory::kWeapon) {
    const auto* weapon = workspace.inventory.Weapon(item);
    if (weapon == nullptr) host.Refuse("disassembly weapon disappeared");
    workspace.rows[1] = {
        static_cast<std::uint8_t>(LootCategory::kBlade),
        PartHandle(workspace.inventory, Items::InventoryTable::kBlade,
                   weapon->blade, host),
        0, kDetachedPart};
    workspace.rows[2] = {
        static_cast<std::uint8_t>(LootCategory::kGrip),
        PartHandle(workspace.inventory, Items::InventoryTable::kGrip,
                   weapon->grip, host),
        0, kDetachedPart};
    runtime.cursor.count = kWeaponPartsWithRoot;
  } else {
    workspace.rows[1] = {static_cast<std::uint8_t>(LootCategory::kShield), item,
                         0, kDetachedShield};
    runtime.cursor.count = 2;
  }
  for (auto gem : gems) {
    if (gem) {
      if (runtime.cursor.count >= workspace.rows.size()) {
        host.Refuse("disassembly preview exceeds the owned rows");
      }
      workspace.rows[runtime.cursor.count++] = {
          static_cast<std::uint8_t>(LootCategory::kGem),
          PartHandle(workspace.inventory, Items::InventoryTable::kGem, *gem,
                     host),
          0, kDetachedGem};
    }
  }
  runtime.loot_step = kAnimationSteps;
  runtime.show_loot = 1;
}
void ApplyDisassembly(DisassemblyState& state, LootTerminalHost& host) {
  auto& workspace = host.Workspace();
  const auto count = host.Runtime().cursor.count;
  const auto item = DisassemblyItem(state, host);
  if (count < 2 ||
      state.saved_count + count - 2 > workspace.working_rows.size()) {
    host.Refuse("disassembly component rows exceed the backup");
  }
  RequireRows(workspace.rows, count, host);
  const auto changed = state.category == LootCategory::kWeapon
                           ? workspace.inventory.Disassemble(item)
                           : workspace.inventory.SetGems(item, {});
  if (!changed) host.Refuse(changed.error());
  EraseRow(workspace.working_rows, state.saved_count, state.target_row);
  const auto destination =
      std::span(workspace.working_rows).subspan(state.saved_count);
  std::ranges::copy(std::span(workspace.rows).subspan(1, count - 1),
                    destination.begin());
  state.saved_count += count - 1;
}
void RestoreDisassembly(DisassemblyState& state, LootTerminalHost& host) {
  RequireCount(state.saved_count, host);
  host.Runtime().cursor.count = state.saved_count;
  host.Workspace().rows = host.Workspace().working_rows;
  host.RefreshClaimableRows();
  host.Runtime().loot_step = kAnimationSteps;
  host.Runtime().show_loot = 1;
  state.step = kWaitExit;
}
void BeginConsolidation(StackConsolidationState& state, LootTerminalHost& host,
                        std::size_t row) {
  auto& workspace = host.Workspace();
  auto& runtime = host.Runtime();
  if (workspace.inventory_backup) {
    host.Refuse("consolidation cannot reenter an active preview");
  }
  RequireCount(runtime.cursor.count, host);
  if (row >= runtime.cursor.count) {
    host.Refuse("consolidation row outside loot");
  }
  const auto target = workspace.rows[row];
  RequireItem(target, host);
  if (target.category != static_cast<std::uint8_t>(LootCategory::kMisc)) {
    host.Refuse("only misc loot can be consolidated");
  }
  const auto* item = workspace.inventory.Misc(target.item);
  if (item == nullptr) host.Refuse("consolidation item disappeared");
  const auto& definition =
      LootDefinition(workspace.inventory, item->definition, host);
  if (item->count == 0 || IsProtectedLoot(definition.kind)) {
    host.Refuse("consolidation requires an ordinary nonempty misc item");
  }
  workspace.working_rows = workspace.rows;
  state = {};
  runtime.show_loot = 0;
  state.saved_count = runtime.cursor.count;
  state.definition = item->definition;
  runtime.cursor.selected = 0;
  runtime.cursor.offset = 0;
  state.choice = 0;
  state.step = kPreview;
}
void PreviewConsolidation(StackConsolidationState& state,
                          LootTerminalHost& host) {
  auto& workspace = host.Workspace();
  if (workspace.inventory_backup) {
    host.Refuse("consolidation preview already open");
  }
  const auto count = host.Runtime().cursor.count;
  RequireRows(workspace.rows, count, host);
  std::size_t room = 0;
  for (const auto& entry : host.AshleyInventory().State().misc) {
    if (entry.item.definition == state.definition) {
      if (entry.item.count > kStackMaximum) {
        host.Refuse("Ashley stack exceeds 100 items");
      }
      room += kStackMaximum - entry.item.count;
    }
  }
  auto preview = workspace.inventory;
  std::size_t remaining = 0;
  for (const auto& row : std::span(workspace.rows).first(count)) {
    const auto* item = workspace.inventory.Misc(row.item);
    if (item == nullptr || item->definition != state.definition) continue;
    if (item->count > kStackMaximum) {
      host.Refuse("loot stack exceeds 100 items");
    }
    remaining += item->count;
    const auto handle =
        PartHandle(preview, row.item.table, row.item.slot, host);
    const auto removed = preview.Remove(handle);
    if (!removed) host.Refuse(removed.error());
  }
  std::vector<LootRow> rows(workspace.rows.size());
  std::size_t preview_count = 0;
  while (remaining != 0) {
    // #412: existing-stack capacity is not a supply of loot.
    const auto amount = std::min(
        remaining,
        room != 0 ? std::min<std::size_t>(room, kStackMaximum) : kStackMaximum);
    const auto item = preview.Add(
        Items::MiscItem{.definition = state.definition,
                        .count = static_cast<std::uint8_t>(amount)});
    if (!item) host.Refuse(item.error());
    if (preview_count >= rows.size()) {
      host.Refuse("consolidation has no free row");
    }
    rows[preview_count++] = {static_cast<std::uint8_t>(LootCategory::kMisc),
                             *item, 0, static_cast<std::uint8_t>(room != 0)};
    remaining -= amount;
    if (room != 0) room -= amount;
  }
  workspace.inventory_backup.emplace(std::move(workspace.inventory));
  workspace.inventory = std::move(preview);
  workspace.rows = std::move(rows);
  state.remaining = remaining;
  state.stack_room = room;
  host.Runtime().cursor.count = preview_count;
  host.Runtime().loot_step = kAnimationSteps;
  host.Runtime().show_loot = 1;
}
void ApplyConsolidation(StackConsolidationState& state,
                        LootTerminalHost& host) {
  auto& workspace = host.Workspace();
  if (!workspace.inventory_backup) {
    host.Refuse("missing consolidation original");
  }
  const auto& original = *workspace.inventory_backup;
  RequireRows(workspace.working_rows, state.saved_count, original, host);
  std::vector<LootRow> rows(workspace.rows.size());
  std::size_t count = 0;
  for (auto row : std::span(workspace.working_rows).first(state.saved_count)) {
    const auto* item = original.Misc(row.item);
    if (item != nullptr && item->definition == state.definition) continue;
    row.item =
        PartHandle(workspace.inventory, row.item.table, row.item.slot, host);
    rows[count++] = row;
  }
  const auto preview_count = host.Runtime().cursor.count;
  RequireRows(workspace.rows, preview_count, host);
  for (std::size_t row = 0; row < preview_count; ++row) {
    const auto& preview = workspace.rows[row];
    if (preview.category != static_cast<std::uint8_t>(LootCategory::kMisc)) {
      host.Refuse("consolidation preview contains a non-misc row");
    }
    if (count == rows.size()) {
      host.Refuse("consolidation result exceeds the saved inventory");
    }
    rows[count++] = preview;
  }
  workspace.working_rows = std::move(rows);
  workspace.inventory_backup.reset();
  state.saved_count = count;
}
void NavigateLoot(LootCursor& cursor, const Input::PadState& buttons) {
  const auto last = cursor.count - 1U;
  if ((buttons.repeat & kUp) != 0) {
    if (cursor.count <= kVisibleLootRows) {
      cursor.selected = cursor.selected == 0 ? last : cursor.selected - 1U;
    } else if (cursor.offset == 0) {
      if (cursor.selected != 0) {
        --cursor.selected;
      } else if ((buttons.pressed & kUp) != 0) {
        cursor.selected = kVisibleLootRows - 1;
        cursor.offset = cursor.count - kVisibleLootRows;
      }
    } else if (cursor.selected == 1) {
      --cursor.offset;
    } else {
      --cursor.selected;
    }
  }
  if ((buttons.repeat & kDown) == 0) return;
  if (cursor.count <= kVisibleLootRows) {
    cursor.selected = cursor.selected == last ? 0 : cursor.selected + 1U;
  } else if (cursor.offset == cursor.count - kVisibleLootRows) {
    if (cursor.selected != kVisibleLootRows - 1) {
      ++cursor.selected;
    } else if ((buttons.pressed & kDown) != 0) {
      cursor.selected = 0;
      cursor.offset = 0;
    }
  } else if (cursor.selected == kVisibleLootRows - 2) {
    ++cursor.offset;
  } else {
    ++cursor.selected;
  }
}
bool ClaimRow(const LootRow& row, LootTerminalHost& host) {
  auto& inventory = host.Workspace().inventory;
  const auto* item = inventory.Misc(row.item);
  std::optional<std::uint16_t> key;
  if (item != nullptr) {
    const auto& definition = LootDefinition(inventory, item->definition, host);
    if (IsProtectedLoot(definition.kind) && definition.legacy_id) {
      key = static_cast<std::uint16_t>(*definition.legacy_id);
    }
  }
  if (!host.ClaimItem(row)) return false;
  if (key) host.RecordKey(*key);
  return true;
}
bool ClaimAll(LootTerminalHost& host) {
  auto& runtime = host.Runtime();
  auto& rows = host.Workspace().rows;
  RequireRows(rows, runtime.cursor.count, host);
  const auto previous = runtime.claimed;
  for (std::size_t index = 0; index < runtime.cursor.count; ++index) {
    const auto row = rows[index];
    if (!ClaimRow(row, host)) continue;
    rows[index].slide_step = 1;
    ++runtime.claimed;
  }
  if (previous == runtime.claimed) {
    host.PlaySound(LootTerminalSound::kInvalid);
    return false;
  }
  host.PlaySound(LootTerminalSound::kClaim);
  return true;
}
void ProcessLootInput(LootSelectionState& state, LootTerminalHost& host) {
  auto& runtime = host.Runtime();
  runtime.controls_enabled = 1;
  const auto buttons = host.Buttons();
  if (runtime.cursor.count == 0) {
    runtime.controls_enabled = 0;
    static_cast<void>(host.LeaveMenu(true));
    state.step = kLeave;
    return;
  }
  if ((buttons.pressed & kCancel) != 0) {
    host.PlaySound(LootTerminalSound::kLeave);
    runtime.controls_enabled = 0;
    static_cast<void>(host.LeaveMenu(true));
    state.step = kLeave;
    return;
  }
  if ((buttons.pressed & kTakeAll) != 0 && ClaimAll(host)) {
    state.step = kRemoveClaimed;
    return;
  }
  const auto index = SelectedRow(host);
  const auto row = host.Workspace().rows[index];
  if ((buttons.pressed & kConfirm) == 0) {
    NavigateLoot(runtime.cursor, buttons);
    const auto selected = SelectedRow(host);
    if (selected != index) host.PlaySound(LootTerminalSound::kChange);
    host.ShowDescription(selected);
    state.cursor_animation = host.DrawLootCursor(
        state.cursor_animation, kLootCursorX,
        static_cast<std::int32_t>(runtime.cursor.selected) * kRowHeight +
            kLootCursorY);
  } else if (row.state == 0) {
    host.PlaySound(LootTerminalSound::kSelect);
    runtime.controls_enabled = 0;
    static_cast<void>(host.OrganizeMenu(index));
    state.step = kOrganize;
  } else {
    if (!ClaimRow(row, host)) {
      host.PlaySound(LootTerminalSound::kInvalid);
      host.RefreshClaimableRows();
      return;
    }
    host.PlaySound(LootTerminalSound::kClaim);
    host.Workspace().rows[index].slide_step = 1;
    state.removal_delay = kClaimDelay;
    ++runtime.claimed;
    state.step = kRemoveClaimed;
  }
}
void ProcessOrganization(LootSelectionState& state, LootTerminalHost& host) {
  const auto result = host.OrganizeMenu(std::nullopt);
  if (result == 0) return;
  if (result < 0) {
    state.step = kInitialize;
    return;
  }
  const auto row = SelectedRow(host);
  switch (result) {
    case kOrganizeInventory:
      static_cast<void>(host.InventoryTransition(
          static_cast<LootCategory>(host.Workspace().rows[row].category)));
      state.step = kInventory;
      break;
    case kDisassembleItem:
      static_cast<void>(host.Disassemble(row));
      state.step = kDisassemble;
      break;
    case kConsolidateStack:
      static_cast<void>(host.Consolidate(row));
      state.step = kConsolidate;
      break;
    default:
      host.Refuse("organization returned an unknown loot action");
  }
}
void RemoveClaimed(LootSelectionState& state, LootTerminalHost& host) {
  if (state.removal_delay != 0) {
    --state.removal_delay;
    return;
  }
  auto& runtime = host.Runtime();
  auto& rows = host.Workspace().rows;
  RequireCount(runtime.cursor.count, host);
  for (std::size_t index = 0; index < runtime.cursor.count;) {
    if (rows[index].slide_step != 0) {
      EraseRow(rows, runtime.cursor.count, index);
    } else {
      ++index;
    }
  }
  host.RefreshClaimableRows();
  if (runtime.cursor.count == 0) {
    runtime.controls_enabled = 0;
    static_cast<void>(host.LeaveMenu(true));
    state.step = kLeave;
  } else {
    state.step = kInitialize;
  }
}
void RenderScreen(LootTerminalHost& host) {
  auto& runtime = host.Runtime();
  const auto advance = [&](std::uint8_t shown, std::uint8_t& step) {
    if (step > kAnimationSteps) {
      host.Refuse("loot screen animation outside curve");
    }
    if (shown != 0) {
      if (step != 0) --step;
      return host.AnimationOffset(step);
    }
    if (step < kAnimationSteps) ++step;
    return step * kSlidePixels;
  };
  const auto inventory =
      advance(runtime.show_inventory, runtime.inventory_step);
  if (runtime.inventory_step < kAnimationSteps) {
    host.RenderCapacities(inventory);
  }
  const auto loot = advance(runtime.show_loot, runtime.loot_step);
  if (runtime.loot_step < kAnimationSteps) {
    host.RenderLoot(loot);
    if ((runtime.previewed & kPreviewRowMask) != 0) {
      if (runtime.previewed > kVisibleLootRows) {
        host.Refuse("previewed loot row outside the menu rows");
      }
      host.Row(runtime.previewed + kFirstLootRow - 1).selected = 1;
    }
  }
}
void InitializeScreen(std::uint8_t& step, LootTerminalHost& host) {
  host.PlaySound(LootTerminalSound::kOpen);
  host.PopulateBaseStats(kComparisonActor);
  for (std::size_t index = 0;
       index < static_cast<std::size_t>(LootCategory::kManage); ++index) {
    host.RebuildInventory(static_cast<LootCategory>(index));
  }
  host.AcquireWorkspace();
  auto& runtime = host.Runtime();
  runtime.claimed = 0;
  runtime.cursor.count = 0;
  runtime.cursor.offset = 0;
  runtime.cursor.selected = 0;
  static_cast<void>(host.LoadItemText(true));
  host.BuildStagedInventory();
  runtime.controls_enabled = 0;
  runtime.show_inventory = 1;
  runtime.inventory_step = kAnimationSteps;
  runtime.show_loot = 0;
  runtime.loot_step = kAnimationSteps;
  step = kScreenLoadText;
}
void LoadScreenText(std::uint8_t& step, LootTerminalHost& host) {
  if (!host.LoadItemText(false)) return;
  host.Runtime().show_loot = 1;
  if (host.Runtime().cursor.count == 0) {
    host.InitializeInformation(true);
    if (!host.SetInformation(host.Text(LootTerminalText::kEmptyChest), {})) {
      host.Refuse("missing empty chest message");
    }
    step = kScreenEmpty;
  } else {
    host.InitializeInformation(false);
    step = kScreenWaitRows;
  }
}
}  // namespace

// decomp: topLevelMenuTransition (src/MENU/MENUB.PRG/260.c:64; was
// _topLevelMenuTransition), original MENUB.PRG [0x801066CC, 0x80106B80).
std::int32_t UpdateInventoryTransition(InventoryTransitionState& state,
                                       LootTerminalHost& host,
                                       std::optional<LootCategory> category) {
  if (category) {
    RequireCategory(*category, host);
    host.Runtime().inventory_category =
        static_cast<std::uint8_t>(static_cast<std::uint8_t>(*category) + 1U);
    host.Runtime().show_inventory = 0;
    host.Runtime().show_loot = 0;
    state.step = kTransitionBegin;
    return 0;
  }
  switch (state.step) {
    case kTransitionBegin:
      if (host.RowsReady()) {
        host.SetBackgroundFade(true);
        host.SetMenuCommand(true);
        auto& row = host.SetRow({.row = kTitleRow,
                                 .x = kMenuRight,
                                 .y = kTitleY,
                                 .w = kTitleWidth,
                                 .background_width = kTitleStyle},
                                host.Text(LootTerminalText::kItemsTitle));
        row.state = Framework::RowState::kSlideX;
        row.target0 = kTitleX;
        row.selected = 1;
        state.step = kTransitionHideHud;
      }
      break;
    case kTransitionHideHud:
      BeginInventoryView(state, host);
      break;
    case kTransitionInventory:
      EndInventoryView(state, host);
      break;
    case kTransitionReturn:
      host.SetBackgroundFade(false);
      host.SetMenuCommand(false);
      if (host.RowsReady()) {
        host.Runtime().show_inventory = 1;
        host.Runtime().show_loot = 1;
        return 1;
      }
      break;
    default:
      host.Refuse("unknown loot inventory-transition state");
  }
  RenderInventoryPanels(host);
  return 0;
}

// decomp: disassembleItem (src/MENU/MENUB.PRG/260.c:235; was _disassembleItem),
// original MENUB.PRG [0x80106B80, 0x801073E0).
std::int32_t UpdateDisassembly(DisassemblyState& state, LootTerminalHost& host,
                               std::optional<std::size_t> row) {
  host.RequireBackups(false);
  auto& workspace = host.Workspace();
  auto& runtime = host.Runtime();
  if (row) {
    if (workspace.inventory_backup) {
      host.Refuse("disassembly cannot replace a consolidation preview");
    }
    RequireCount(runtime.cursor.count, host);
    if (*row >= runtime.cursor.count) {
      host.Refuse("disassembly row outside loot");
    }
    const auto target = workspace.rows[*row];
    RequireItem(target, host);
    const auto category = static_cast<LootCategory>(target.category);
    static_cast<void>(
        AttachedGems(workspace.inventory, category, target.item, host));
    state = {};
    workspace.working_rows = workspace.rows;
    runtime.show_loot = 0;
    state.saved_count = runtime.cursor.count;
    state.target_row = *row;
    state.category = category;
    runtime.cursor.selected = 0;
    runtime.cursor.offset = 0;
    state.choice = 0;
    state.step = kPreview;
    return 0;
  }
  switch (state.step) {
    case kPreview:
      if (runtime.loot_step == kPreviewChangeStep) {
        PreviewDisassembly(state, host);
        state.step = kShowYes;
      }
      break;
    case kShowYes:
      ShowPromptRow(host, true);
      state.step = kShowNo;
      break;
    case kShowNo: {
      const auto item = DisassemblyItem(state, host);
      ShowPromptRow(host, false);
      std::string_view definition;
      if (state.category == LootCategory::kWeapon) {
        host.SetWeaponName(item);
      } else {
        const auto* shield = workspace.inventory.Shield(item);
        if (shield == nullptr) host.Refuse("disassembly shield disappeared");
        definition = shield->base.definition;
      }
      state.step = OpenConfirmation(host, LootTerminalText::kDisassembleConfirm,
                                    definition);
      break;
    }
    case kWaitRows:
      if (host.RowsReady()) state.step = kChoose;
      break;
    case kChoose:
      PollPrompt(state.step, state.choice, state.cursor_animation, host,
                 LootTerminalSound::kDisassemble);
      break;
    case kApply:
      if (runtime.loot_step != kPreviewChangeStep) break;
      ApplyDisassembly(state, host);
      [[fallthrough]];
    case kRestore:
      if (runtime.loot_step == kPreviewChangeStep) {
        RestoreDisassembly(state, host);
      }
      break;
    case kWaitExit:
      if (runtime.loot_step == 0) return -1;
      break;
    default:
      host.Refuse("unknown loot disassembly state");
  }
  return 0;
}

// decomp: consolidateMiscItems (src/MENU/MENUB.PRG/260.c:461; was
// _consolidateMiscItems), original MENUB.PRG [0x801073E0, 0x80107C54).
std::int32_t UpdateStackConsolidation(StackConsolidationState& state,
                                      LootTerminalHost& host,
                                      std::optional<std::size_t> row) {
  host.RequireBackups(true);
  if (row) {
    BeginConsolidation(state, host, *row);
    return 0;
  }
  auto& workspace = host.Workspace();
  auto& runtime = host.Runtime();
  switch (state.step) {
    case kPreview:
      if (runtime.loot_step == kPreviewChangeStep) {
        PreviewConsolidation(state, host);
        state.step = kShowYes;
      }
      break;
    case kShowYes:
      ShowPromptRow(host, true);
      state.step = kShowNo;
      break;
    case kShowNo:
      ShowPromptRow(host, false);
      state.step = OpenConfirmation(host, LootTerminalText::kOrganizeConfirm,
                                    state.definition);
      break;
    case kWaitRows:
      if (host.RowsReady()) state.step = kChoose;
      break;
    case kChoose:
      PollPrompt(state.step, state.choice, state.cursor_animation, host,
                 LootTerminalSound::kSelect);
      break;
    case kApply:
      if (runtime.loot_step != kPreviewChangeStep) break;
      ApplyConsolidation(state, host);
      [[fallthrough]];
    case kRestore:
      if (runtime.loot_step == kPreviewChangeStep) {
        RequireCount(state.saved_count, host);
        runtime.cursor.count = state.saved_count;
        workspace.rows = workspace.working_rows;
        if (workspace.inventory_backup) {
          workspace.inventory = std::move(*workspace.inventory_backup);
          workspace.inventory_backup.reset();
        }
        runtime.loot_step = kAnimationSteps;
        runtime.show_loot = 1;
        state.step = kWaitExit;
      }
      break;
    case kWaitExit:
      if (runtime.loot_step == 0) return -1;
      break;
    default:
      host.Refuse("unknown loot consolidation state");
  }
  return 0;
}

// decomp: processLootMenu (src/MENU/MENUB.PRG/260.c:1625; was
// _processLootMenu), original MENUB.PRG [0x80109750, 0x80109E90).
std::int32_t UpdateLootSelection(LootSelectionState& state,
                                 LootTerminalHost& host, bool initialize) {
  auto& runtime = host.Runtime();
  if (initialize) {
    runtime.cursor.selected = 0;
    state = {};
    return 0;
  }
  switch (state.step) {
    case kInitialize:
      if (!host.RowsReady()) break;
      host.InitializeInformation(false);
      state.step = kInput;
      [[fallthrough]];
    case kInput:
      ProcessLootInput(state, host);
      break;
    case kLeave: {
      const auto result = host.LeaveMenu(false);
      if (result < 0) {
        state.step = kWaitPanels;
      } else if (result != 0) {
        if (!host.AdvanceBatch()) return result;
        runtime.controls_enabled = 0;
        runtime.show_loot = 1;
        state.step = kInitialize;
      }
      break;
    }
    case kOrganize:
      ProcessOrganization(state, host);
      break;
    case kInventory:
      if (host.InventoryTransition(std::nullopt) != 0) state.step = kWaitPanels;
      break;
    case kDisassemble:
      if (host.Disassemble(std::nullopt) != 0) state.step = kWaitPanels;
      break;
    case kConsolidate:
      if (host.Consolidate(std::nullopt) != 0) state.step = kWaitPanels;
      break;
    case kWaitInput:
      if (host.Buttons().pressed == 0) break;
      [[fallthrough]];
    case kWaitPanels:
      if (runtime.loot_step == 0) {
        runtime.controls_enabled = 1;
        state.step = kInitialize;
        host.RefreshClaimableRows();
      }
      break;
    case kRemoveClaimed:
      RemoveClaimed(state, host);
      break;
    default:
      host.Refuse("unknown loot selection state");
  }
  runtime.previewed =
      state.step == kInput
          ? static_cast<std::uint8_t>(runtime.cursor.selected + 1U)
          : kPreviewAll;
  return 0;
}

// decomp: vs_menuB_exec (src/MENU/MENUB.PRG/260.c:1954),
// original MENUB.PRG [0x80109E90, 0x8010A24C).
std::int32_t UpdateLootScreen(std::uint8_t& step, LootTerminalHost& host) {
  auto& runtime = host.Runtime();
  runtime.previewed = 0;
  switch (step) {
    case kScreenInitialize:
      InitializeScreen(step, host);
      break;
    case kScreenLoadText:
      LoadScreenText(step, host);
      break;
    case kScreenWaitRows:
      if (!host.RowsReady() || runtime.loot_step != 0) break;
      static_cast<void>(host.Selection(true));
      step = kScreenSelection;
      [[fallthrough]];
    case kScreenSelection: {
      const auto result = host.Selection(false);
      if (result != 0) {
        runtime.result_kind = result == 1 ? 1 : 0;
        step = kScreenTeardown;
      }
      break;
    }
    case kScreenEmpty:
      if (host.InformationDone() &&
          (host.Buttons().pressed & kFaceButtons) != 0) {
        step = kScreenTeardown;
      }
      break;
    case kScreenTeardown:
      runtime.show_inventory = 0;
      runtime.show_loot = 0;
      if (host.DismissScreenText() || !host.UnloadItemText()) break;
      host.ResetPaging();
      host.ReleaseWorkspace();
      if (host.HaveRoomLoot()) host.ClearRoomLoot();
      step = kScreenInitialize;
      return 1;
    default:
      host.Refuse("unknown loot screen state");
  }
  RenderScreen(host);
  return 0;
}
}  // namespace VS::Menu::Loot
