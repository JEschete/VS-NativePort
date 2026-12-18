#include "Menu/Loot/LootTerminalLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/StringTables.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Items/LootLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Inventory/ItemDetailDispatchLive.hpp"
#include "Menu/Loot/LootPoliciesLive.hpp"
#include "Menu/Loot/LootRowsLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootTerminal.hpp"
#include "Menu/Loot/Paging.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"

namespace battle_menu_strings = VS::Content::text::battle_prg::menu_strings;
namespace menub_menu_text = VS::Content::text::menub_prg::menu_text;

namespace VS::Menu::Loot {
namespace {
constexpr std::size_t kControllerCount = 5;
constexpr std::size_t kInformationBox = 7;
constexpr std::uint32_t kStatusColor = 0x202020;
constexpr unsigned kShiftMask = 31;
constexpr std::int32_t kStatusBackgroundX = 16;
constexpr std::int32_t kStatusBackgroundY = 38;
constexpr std::int32_t kStatusBackgroundWidth = 88;
constexpr std::int32_t kStatusBackgroundHeight = 10;
constexpr std::int32_t kStatusButtonX = 8;
constexpr std::int32_t kStatusButtonY = 36;
constexpr std::int32_t kStatusTextX = 28;
constexpr std::int32_t kSoundGroup = 126;
constexpr std::int32_t kClaimSound = 13;
constexpr std::int32_t kDisassembleSound = 25;

enum class Controller : std::size_t {
  kTransition,
  kDisassembly,
  kConsolidation,
  kSelection,
  kScreen,
};
// These are views for the remaining checked Live helpers, not a PS1 heap
// layout. Ownership is one native allocation, invalidated on release/reset.
struct WorkspaceViews {
  VS::Items::InventoryContents inventory{};
  VS::Items::InventoryContents inventory_backup{};
  std::array<LootRow, kLootRowCapacity> rows{};
  std::array<LootRow, kLootRowCapacity> working_rows{};
};
std::array<bool, kControllerCount> activeControllers{};
std::unique_ptr<WorkspaceViews> workspaceViews;
std::uint64_t refusals = 0;

[[noreturn]] void Refuse(std::string_view reason) {
  ++refusals;
  VS::Core::Errorf("menu.loot", "Loot terminal refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}
void RequireIdleControllers() {
  if (std::ranges::find(activeControllers, true) != activeControllers.end()) {
    Refuse("reset during an active loot terminal call");
  }
}
// The registered MENUB entries' controllers, MENUB.PRG program state that its
// reload restarts; the framework's loot screen owns its own
// (UpdateLiveOwnedLootScreen).
struct RegisteredEntries {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuB};
  LootControllers controllers;
  void Release() const { RequireIdleControllers(); }
};
LootControllers& RegisteredControllers() {
  return Framework::ProgramState<RegisteredEntries>().controllers;
}
void RequireRows() {
  if (VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    Refuse("missing menu row workspace");
  }
}
void RequireFrame() {
  if (VS::Render::FrameScratchpad().primitive_cursor == nullptr ||
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0) ==
          nullptr) {
    Refuse("missing loot presentation frame");
  }
}
// On the framework's screen the action selection is the State's; the
// registered entries keep the live variable.
void ReadRuntime(LootTerminalRuntime& runtime,
                 const Framework::Context* framework) {
  runtime.cursor = {lootListCount, lootListOffset, selectedLoot};
  runtime.inventory_ui = {VS::Menu::Inventory::secondaryTitleEnabled,
                          VS::Menu::Inventory::itemCategoryIconsEnabled,
                          VS::Menu::Inventory::statusCommandState,
                          VS::Menu::Inventory::secondaryTitleAnimationStep,
                          VS::Menu::Inventory::itemCategoryIconsAnimationStep,
                          VS::Menu::Inventory::statusCommandAnimationStep,
                          VS::Menu::Inventory::selectedItemCategoryIconOnTop,
                          VS::Menu::Inventory::AshleyPreview().render_state};
  runtime.inventory_category =
      VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category;
  runtime.show_inventory = showInventory;
  runtime.inventory_step = inventoryCapacityFlyinTimer;
  runtime.show_loot = showLoot;
  runtime.loot_step = lootLeftEdge;
  runtime.controls_enabled = ScreenControls().controls_enabled;
  runtime.previewed = previewedLoot;
  runtime.claimed = lootClaimed;
  runtime.information_shown =
      static_cast<std::uint8_t>(VS::Input::settings.information);
  runtime.hud_hidden = static_cast<std::uint8_t>(VS::Battle::hudHidden);
  runtime.hud_slide_offset = VS::Battle::hudSlideOffset;
  runtime.result_kind =
      framework != nullptr
          ? framework->state.action_selection.selection_kind
          : VS::Menu::Framework::SessionState().action_selection.selection_kind;
}
void WriteRuntime(const LootTerminalRuntime& runtime,
                  Framework::Context* framework) {
  lootListCount = runtime.cursor.count;
  lootListOffset = runtime.cursor.offset;
  selectedLoot = runtime.cursor.selected;
  const auto& ui = runtime.inventory_ui;
  VS::Menu::Inventory::secondaryTitleEnabled =
      static_cast<std::uint8_t>(ui.secondary_title);
  VS::Menu::Inventory::itemCategoryIconsEnabled =
      static_cast<std::uint8_t>(ui.category_icons);
  VS::Menu::Inventory::statusCommandState =
      static_cast<std::uint8_t>(ui.status_command);
  VS::Menu::Inventory::secondaryTitleAnimationStep =
      static_cast<std::uint8_t>(ui.secondary_step);
  VS::Menu::Inventory::itemCategoryIconsAnimationStep =
      static_cast<std::uint8_t>(ui.icons_step);
  VS::Menu::Inventory::statusCommandAnimationStep =
      static_cast<std::uint8_t>(ui.status_step);
  VS::Menu::Inventory::selectedItemCategoryIconOnTop =
      static_cast<std::uint8_t>(ui.icon_on_top);
  VS::Menu::Inventory::AshleyPreview().render_state = ui.ashley_layout;
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category =
      runtime.inventory_category;
  showInventory = runtime.show_inventory;
  inventoryCapacityFlyinTimer = runtime.inventory_step;
  showLoot = runtime.show_loot;
  lootLeftEdge = runtime.loot_step;
  ScreenControls().controls_enabled = runtime.controls_enabled;
  previewedLoot = runtime.previewed;
  lootClaimed = runtime.claimed;
  VS::Input::settings.information =
      static_cast<char>(runtime.information_shown);
  VS::Battle::hudHidden = static_cast<char>(runtime.hud_hidden);
  VS::Battle::hudSlideOffset = runtime.hud_slide_offset;
  if (framework != nullptr) {
    framework->state.action_selection.selection_kind = runtime.result_kind;
  } else {
    VS::Menu::Framework::SessionState().action_selection.selection_kind =
        runtime.result_kind;
  }
}
void InvalidateWorkspace() {
  if (workspaceViews) {
    for (auto& weapon : workspaceViews->inventory.weapons) {
      if (VS::Battle::stringContext.strings[0] == weapon.name.data()) {
        VS::Battle::stringContext.strings[0] = nullptr;
      }
    }
  }
  stagedInventory = nullptr;
  inventoryBackup = nullptr;
  lootList = nullptr;
  lootListWorkingCopy = nullptr;
  workspaceViews.reset();
}
void RequireOwnedWorkspace() {
  if (!workspaceViews || stagedInventory != &workspaceViews->inventory ||
      inventoryBackup != &workspaceViews->inventory_backup ||
      lootList != workspaceViews->rows.data() ||
      lootListWorkingCopy != workspaceViews->working_rows.data()) {
    Refuse("loot workspace cannot be released by a different owner");
  }
}
std::span<const std::uint8_t> OffsetText(std::span<const std::uint8_t> table,
                                         std::size_t halfword) {
  const auto text = Framework::ItemHelpText(table, halfword);
  if (!text) Refuse("loot text offset outside its loaded asset");
  return table.subspan(text->offset);
}
std::span<const std::uint8_t> EntryText(std::span<const std::uint8_t> table,
                                        std::int32_t entry) {
  const auto text = Framework::ItemHelpEntry(table, entry);
  if (!text) Refuse("loot text entry outside its loaded asset");
  return table.subspan(text->offset);
}
int LegacyRow(std::optional<std::size_t> row) {
  if (!row) return 0;
  if (*row >= kLootRowCapacity) Refuse("nested loot row outside owned storage");
  return static_cast<int>(*row + 1);
}
class CallGuard {
 public:
  explicit CallGuard(Controller controller)
      : active_(activeControllers[static_cast<std::size_t>(controller)]) {
    if (active_) Refuse("same loot controller reentered before returning");
    active_ = true;
  }
  ~CallGuard() { active_ = false; }
  CallGuard(const CallGuard&) = delete;
  CallGuard& operator=(const CallGuard&) = delete;
  CallGuard(CallGuard&&) = delete;
  CallGuard& operator=(CallGuard&&) = delete;

 private:
  bool& active_;
};

// The controllers below run on `controllers`: the module's for the registered
// entries, the framework's for its owned screen, which also passes its
// context.
int RunInventoryTransition(LootControllers& controllers,
                           Framework::Context* framework, int initialize);
int RunDisassembly(LootControllers& controllers, Framework::Context* framework,
                   int initialize);
int RunStackConsolidation(LootControllers& controllers,
                          Framework::Context* framework, int initialize);
int RunLootSelection(LootControllers& controllers,
                     Framework::Context* framework, int initialize);

class LiveTerminalHost final : public LootTerminalHost {
 public:
  // With a framework context the screen runs on its State: framework
  // operations take the context.
  LiveTerminalHost(LootControllers& controllers, Framework::Context* framework)
      : controllers_(controllers), framework_(framework) {
    ReadRuntime(runtime_, framework_);
  }
  LootTerminalRuntime& Runtime() override { return runtime_; }
  LootTerminalWorkspace& Workspace() override {
    if (!primary_loaded_) {
      ReadPrimary();
      primary_loaded_ = true;
    }
    return workspace_;
  }
  void RequireBackups(bool inventory) override {
    if (lootListWorkingCopy == nullptr) {
      Refuse("missing loot row backup");
    }
    if (!rows_backup_loaded_) {
      ReadRowBackup();
      rows_backup_loaded_ = true;
    }
    if (inventory) {
      if (inventoryBackup == nullptr) {
        Refuse("missing staged inventory backup");
      }
      if (!inventory_backup_loaded_) {
        workspace_.inventory_backup = *inventoryBackup;
        inventory_backup_loaded_ = true;
      }
    }
  }
  void Publish() {
    WriteRuntime(runtime_, framework_);
    if (primary_loaded_) {
      if (stagedInventory == nullptr || lootList == nullptr) {
        Refuse("staged workspace was invalidated during a loot call");
      }
      *stagedInventory = workspace_.inventory;
      const auto rows = std::span(lootList, kLootRowCapacity);
      for (std::size_t index = 0; index < rows.size(); ++index) {
        rows[index] = workspace_.rows[index];
      }
    }
    if (rows_backup_loaded_) {
      if (lootListWorkingCopy == nullptr) {
        Refuse("row backup was invalidated");
      }
      const auto rows = std::span(lootListWorkingCopy, kLootRowCapacity);
      for (std::size_t index = 0; index < rows.size(); ++index) {
        rows[index] = workspace_.working_rows[index];
      }
    }
    if (inventory_backup_loaded_) {
      if (inventoryBackup == nullptr) {
        Refuse("inventory backup was invalidated");
      }
      *inventoryBackup = workspace_.inventory_backup;
    }
  }
  template <typename Function, typename... Arguments>
  auto Call(Function&& function, Arguments&&... arguments)
      -> std::invoke_result_t<Function, Arguments...> {
    return OnState([&]() -> std::invoke_result_t<Function, Arguments...> {
      return std::invoke(std::forward<Function>(function),
                         std::forward<Arguments>(arguments)...);
    });
  }
  // Publishes the runtime and workspace, runs `function`, then reads them
  // back.
  template <typename Function>
  auto OnState(Function&& function) -> std::invoke_result_t<Function> {
    Publish();
    if constexpr (std::is_void_v<std::invoke_result_t<Function>>) {
      std::invoke(std::forward<Function>(function));
      Refresh();
    } else {
      std::invoke_result_t<Function> result =
          std::invoke(std::forward<Function>(function));
      Refresh();
      return result;
    }
  }
  // A framework operation: `typed` on the owned screen's context, `live`
  // through the Live entry for the registered module entries.
  template <typename Typed, typename Live>
  auto Route(Typed&& typed, Live&& live) -> std::invoke_result_t<Live> {
    if (framework_ == nullptr) return Call(std::forward<Live>(live));
    return OnState([&]() -> std::invoke_result_t<Live> {
      return std::invoke(std::forward<Typed>(typed), *framework_);
    });
  }
  Items::InventoryContents AshleyInventory() override {
    return VS::Items::inventory;
  }
  Input::PadState Buttons() override {
    const auto buttons = VS::Input::LiveButtons();
    return {.pressed = buttons.pressed, .repeat = buttons.repeat, .sticks = {}};
  }
  bool RowsReady() override {
    RequireRows();
    return Route(
        [](Framework::Context& ctx) { return Framework::AreMenuRowsIdle(ctx); },
        [] { return Framework::AreLiveMenuRowsIdle() != 0; });
  }
  bool InformationDone() override {
    return textBoxes[kInformationBox].flags.done != 0;
  }
  std::span<const std::uint8_t> Text(LootTerminalText text,
                                     std::int32_t index) override {
    if (text == LootTerminalText::kItemsTitle) {
      return EntryText(
          {reinterpret_cast<const std::uint8_t*>(VS::Menu::menuStrings),
           sizeof(VS::Menu::menuStrings)},
          battle_menu_strings::index::kItems);
    }
    const auto menu = Inventory::LiveLootInventoryText();
    switch (text) {
      case LootTerminalText::kCategoryTitle:
        if (index < 0 || index >= static_cast<int>(Items::kItemCategoryCount)) {
          Refuse("loot category-title index outside text table");
        }
        return EntryText(menu, menub_menu_text::index::kWeapons + index);
      case LootTerminalText::kYes:
        return OffsetText(menu, menub_menu_text::offset::kOptionYes);
      case LootTerminalText::kNo:
        return OffsetText(menu, menub_menu_text::offset::kOptionNo);
      case LootTerminalText::kDisassembleConfirm:
        return OffsetText(menu, menub_menu_text::offset::kDisassembleConfirm);
      case LootTerminalText::kOrganizeConfirm:
        return OffsetText(menu, menub_menu_text::offset::kOrganizeConfirm);
      case LootTerminalText::kEmptyChest:
        return OffsetText(menu, menub_menu_text::offset::kEmptyChest);
      case LootTerminalText::kItemsTitle:
        break;
    }
    Refuse("unknown loot text selector");
  }
  Framework::MenuRow& Row(std::int32_t row) override {
    RequireRows();
    if (row < 0 || static_cast<std::size_t>(row) >= Framework::kRowCount) {
      Refuse("loot menu row outside the active table");
    }
    if (framework_ != nullptr) return Framework::MenuItem(*framework_, row);
    return Framework::LiveMenuRow(row);
  }
  Framework::MenuRow& SetRow(const Framework::RowPlacement& placement,
                             std::span<const std::uint8_t> text) override {
    static_cast<void>(Row(placement.row));
    if (text.empty()) Refuse("loot menu row has no encoded text");
    return Route(
        [&](Framework::Context& ctx) -> Framework::MenuRow& {
          return Framework::SetMenuItemText(ctx, placement, text);
        },
        [&]() -> Framework::MenuRow& {
          return Framework::SetLiveMenuItemText(placement, text);
        });
  }
  void SetWeaponName(std::size_t slot) override {
    static_cast<void>(Workspace());
    if (slot >= Items::kWeaponSlots) {
      Refuse("weapon name outside staged inventory");
    }
    Publish();
    VS::Battle::stringContext.strings[0] =
        stagedInventory->weapons[slot].name.data();
  }
  void SetItemName(std::uint16_t id) override {
    constexpr auto kItemNameCount =
        Framework::kItemNamesBytes / Framework::kItemNameRowBytes;
    if (VS::Menu::Framework::ItemNames() == nullptr || id >= kItemNameCount) {
      Refuse("loot item name outside its loaded table");
    }
    VS::Battle::stringContext.strings[0] = VS::Menu::Framework::ItemNames()[id];
  }
  void InitializeInformation(bool caution) override {
    if (caution) {
      Call([] {
        Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
      });
      return;
    }
    Route(
        [](Framework::Context& ctx) {
          Framework::InitializeInformationBox(ctx);
        },
        [] { Framework::InitializeLiveInformationBox(); });
  }
  void SetInformation(std::span<const std::uint8_t> text) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetInformationMessage(ctx, text);
        },
        [&] { Framework::SetLiveInformationMessageText(text); });
  }
  void DismissInformation() override {
    Route(
        [](Framework::Context& ctx) { Framework::DismissInformationBox(ctx); },
        [] { Framework::DismissLiveInformationBox(); });
  }
  void FlyOutRight(std::int32_t row) override {
    static_cast<void>(Row(row));
    Route([&](Framework::Context& ctx) { Framework::FlyOutRowRight(ctx, row); },
          [&] { Framework::FlyOutLiveRowRight(row); });
  }
  void PlaySound(LootTerminalSound sound) override {
    Call([&] {
      switch (sound) {
        case LootTerminalSound::kOpen:
          Menu::PlayOpenSound();
          break;
        case LootTerminalSound::kSelect:
          Menu::PlaySelectSound();
          break;
        case LootTerminalSound::kLeave:
          Menu::PlayLeaveSound();
          break;
        case LootTerminalSound::kChange:
          Menu::PlayChangeSound();
          break;
        case LootTerminalSound::kInvalid:
          Menu::PlayInvalidSound();
          break;
        case LootTerminalSound::kClaim:
          Audio::LivePlaySfxCentered(kSoundGroup, kClaimSound);
          break;
        case LootTerminalSound::kDisassemble:
          Audio::LivePlaySfxCentered(kSoundGroup, kDisassembleSound);
          break;
      }
    });
  }
  std::uint8_t DrawPromptCursor(std::uint8_t animation,
                                std::int32_t position) override {
    RequireFrame();
    return static_cast<std::uint8_t>(Route(
        [&](Framework::Context& ctx) {
          return Framework::DrawMainMenuCursor(ctx, animation, position);
        },
        [&] {
          return Framework::DrawLiveMainMenuCursor(animation, position);
        }));
  }
  std::uint8_t DrawLootCursor(std::uint8_t animation, std::int32_t x,
                              std::int32_t y) override {
    RequireFrame();
    const auto position = Framework::PackXy(x, y);
    return static_cast<std::uint8_t>(Route(
        [&](Framework::Context& ctx) {
          return Framework::DrawCursor(ctx, animation,
                                       static_cast<std::uint32_t>(position));
        },
        [&] {
          return Framework::DrawLiveCursor(animation,
                                           static_cast<int>(position));
        }));
  }
  void SetBackgroundFade(bool enabled) override {
    const int fade = enabled ? 1 : 0;
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetBackgroundFade(ctx, fade);
        },
        [&] { Framework::SetLiveBackgroundFade(fade); });
  }
  void SetMenuCommand(bool enabled) override {
    const auto command =
        enabled ? Framework::MenuCommand::kMenu : Framework::MenuCommand::kNone;
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetCommandLabel(ctx, command);
        },
        [&] { Framework::SetLiveCommandLabel(command); });
  }
  void HideInventoryPanels() override {
    Call([] { Inventory::SetLivePanelVisibility(0); });
  }
  void ClearMenu() override {
    RequireRows();
    constexpr auto kAllRows = static_cast<int>(Framework::kRowCount);
    Route(
        [](Framework::Context& ctx) {
          Framework::ClearMenuExcept(ctx, kAllRows);
        },
        [] { Framework::ClearLiveMenuExcept(kAllRows); });
  }
  void SetFieldRenderingEnabled(bool enabled) override {
    Call(Field::LiveSetFieldRenderingEnabled, enabled ? 1 : 0);
  }
  void SetHudHidden(bool hidden) override {
    Call(Battle::SetLiveHudHidden, hidden ? 1 : 0);
  }
  void RenderAshley(Framework::AshleyRenderMode mode) override {
    if (mode == Framework::AshleyRenderMode::kRender) RequireFrame();
    Route([&](Framework::Context& ctx) { Framework::RenderAshley(ctx, mode); },
          [&] { Framework::RenderLiveAshley(mode); });
  }
  std::int32_t LootInventory(bool initialize) override {
    return Route(
        [&](Framework::Context& ctx) {
          return Inventory::UpdateOwnedLootItemList(ctx, initialize ? 1 : 0);
        },
        [&] { return Inventory::UpdateLiveLootItemList(initialize ? 1 : 0); });
  }
  std::int32_t AnimationOffset(std::size_t step) override {
    const auto curve = std::span(VS::Menu::Framework::rowAnimationSteps);
    if (step >= curve.size()) Refuse("loot animation outside its curve");
    return curve[step];
  }
  std::uint8_t Capacity(LootCategory category) override {
    const auto capacities = std::span(VS::Items::kCategoryCapacities);
    const auto index = static_cast<std::size_t>(category);
    if (index >= capacities.size()) {
      Refuse("loot category outside capacity table");
    }
    return capacities[index];
  }
  std::int32_t CountItems(LootCategory category) override {
    return Call([&] {
      return Items::Inventory::CountLiveItems(static_cast<int>(category),
                                              nullptr);
    });
  }
  void DrawCategoryIcons(std::uint8_t step, std::uint8_t on_top) override {
    RequireFrame();
    Route(
        [&](Framework::Context& ctx) {
          Inventory::DrawOwnedItemCategoryIcons(ctx, step, on_top);
        },
        [&] { Inventory::DrawLiveItemCategoryIcons(step, on_top); });
  }
  void DrawStatusCommand(std::int32_t offset, std::uint8_t state) override {
    RequireFrame();
    const auto text_position =
        Framework::PackXy(kStatusTextX - offset, kStatusBackgroundY);
    const auto color = kStatusColor << (state & kShiftMask);
    const Framework::Box background{.x = kStatusBackgroundX - offset,
                                    .y = kStatusBackgroundY,
                                    .w = kStatusBackgroundWidth,
                                    .h = kStatusBackgroundHeight};
    Route(
        [&](Framework::Context& ctx) {
          Framework::DrawButtonPromptBackground(ctx, background);
          Framework::DrawButtonIcon(ctx, Framework::ButtonIcon::kSquare,
                                    kStatusButtonX - offset, kStatusButtonY,
                                    Framework::Layer{});
        },
        [&] {
          Framework::DrawLiveButtonPromptBackground(background.x, background.y,
                                                    background.w, background.h);
          Framework::DrawLiveButtonIcon(Framework::ButtonIcon::kSquare,
                                        kStatusButtonX - offset, kStatusButtonY,
                                        nullptr);
        });
    Render::DrawLiveCompactTextColor("STATUS", static_cast<int>(text_position),
                                     static_cast<int>(color), nullptr);
  }
  void RefreshClaimableRows() override {
    static_cast<void>(Workspace());
    Call([] { Live::RefreshClaimableRows(); });
  }
  void ShowDescription(std::size_t row) override {
    static_cast<void>(Workspace());
    if (inventoryBackup == nullptr) {
      Refuse("missing description inventory backup");
    }
    if (row >= runtime_.cursor.count) {
      Refuse("description outside staged loot rows");
    }
    Route(
        [&](Framework::Context& ctx) {
          Live::ShowOwnedLootDescription(ctx, static_cast<int>(row));
        },
        [&] { Live::ShowLootDescription(static_cast<int>(row)); });
  }
  bool ClaimItem(const LootRow& row) override {
    static_cast<void>(Workspace());
    return Call([&] {
      constexpr int kWriteItem = 16;
      return Items::Inventory::CopyLiveItem(
                 row.category | kWriteItem, &VS::Items::inventory,
                 row.item_index, stagedInventory) != 0;
    });
  }
  void RecordKey(std::uint16_t id) override {
    Call([&] { Live::RecordClaimedKey(id); });
  }
  std::int32_t LeaveMenu(bool initialize) override {
    static_cast<void>(Workspace());
    return Route(
        [&](Framework::Context& ctx) {
          return Live::UpdateOwnedLeaveConfirmation(ctx, initialize ? 1 : 0);
        },
        [&] { return Live::UpdateLeaveConfirmation(initialize ? 1 : 0); });
  }
  std::int32_t OrganizeMenu(std::optional<std::size_t> row) override {
    static_cast<void>(Workspace());
    if (row && *row >= runtime_.cursor.count) {
      Refuse("organization row outside loot");
    }
    auto* const entry = row ? &lootList[*row] : nullptr;
    return Route(
        [&](Framework::Context& ctx) {
          return Live::UpdateOwnedOrganizationMenu(ctx, entry);
        },
        [&] { return Live::UpdateOrganizationMenu(entry); });
  }
  std::int32_t InventoryTransition(
      std::optional<LootCategory> category) override {
    return OnState([&] {
      return RunInventoryTransition(
          controllers_, framework_,
          category ? static_cast<int>(*category) + 1 : 0);
    });
  }
  std::int32_t Disassemble(std::optional<std::size_t> row) override {
    return OnState([&] {
      return RunDisassembly(controllers_, framework_, LegacyRow(row));
    });
  }
  std::int32_t Consolidate(std::optional<std::size_t> row) override {
    return OnState([&] {
      return RunStackConsolidation(controllers_, framework_, LegacyRow(row));
    });
  }
  bool AdvanceBatch() override {
    static_cast<void>(Workspace());
    return Call(
        [] { return VS::Menu::Loot::Live::AdvanceStagedInventory() != 0; });
  }
  void PopulateBaseStats(std::int32_t actor) override {
    Call([&] { Framework::SetLiveActorComparisonStats(actor); });
  }
  void RebuildInventory(LootCategory category) override {
    Call([&] {
      Items::Inventory::RebuildLiveDisplayIndices(static_cast<int>(category));
    });
  }
  void AcquireWorkspace() override {
    Publish();
    if (workspaceViews || stagedInventory != nullptr ||
        inventoryBackup != nullptr || lootList != nullptr ||
        lootListWorkingCopy != nullptr) {
      Refuse("loot workspace already acquired or borrowed by another owner");
    }
    workspaceViews = std::make_unique<WorkspaceViews>();
    stagedInventory = &workspaceViews->inventory;
    inventoryBackup = &workspaceViews->inventory_backup;
    lootList = workspaceViews->rows.data();
    lootListWorkingCopy = workspaceViews->working_rows.data();
    ForgetWorkspace();
    ReadRuntime(runtime_, framework_);
  }
  void ReleaseWorkspace() override {
    Publish();
    RequireOwnedWorkspace();
    InvalidateWorkspace();
    ForgetWorkspace();
  }
  void ResetPaging() override {
    Call([] { VS::Menu::Loot::Live::ResetPaging(); });
  }
  void BuildStagedInventory() override {
    Call([] {
      Live::BuildStagedInventory(VS::Menu::Framework::SessionLootLists());
    });
  }
  bool HaveRoomLoot() override {
    if (framework_ != nullptr) {
      return framework_->state.loot_lists != Framework::LootListId{};
    }
    return VS::Menu::Framework::SessionLootLists() != nullptr;
  }
  void ClearRoomLoot() override {
    Call([] { Items::ClearLiveRoomLootList(); });
  }
  bool LoadItemText(bool initialize) override {
    return Call(
        [&] { return Framework::LoadLiveItemText(initialize ? 1 : 0) != 0; });
  }
  bool UnloadItemText() override {
    return Call([] { return Framework::UnloadLiveItemTextWhenReady() != 0; });
  }
  bool DismissScreenText() override {
    return Call([] { return Menu::DismissLiveTextBox(kInformationBox) != 0; });
  }
  std::int32_t Selection(bool initialize) override {
    return OnState([&] {
      return RunLootSelection(controllers_, framework_, initialize ? 1 : 0);
    });
  }
  void RenderCapacities(std::int32_t x) override {
    RequireFrame();
    static_cast<void>(Workspace());
    Route(
        [&](Framework::Context& ctx) {
          Live::RenderOwnedBagCapacities(ctx, x);
        },
        [&] { Live::RenderBagCapacities(x); });
  }
  void RenderLoot(std::int32_t x) override {
    RequireRows();
    RequireFrame();
    static_cast<void>(Workspace());
    Route([&](Framework::Context& ctx) { Live::RenderOwnedLootRows(ctx, x); },
          [&] { Live::RenderLootRows(x); });
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    Loot::Refuse(reason);
  }

 private:
  void ReadPrimary() {
    if (stagedInventory == nullptr || lootList == nullptr) {
      Refuse("missing staged inventory or loot rows");
    }
    workspace_.inventory = *stagedInventory;
    const auto rows = std::span(lootList, kLootRowCapacity);
    for (std::size_t index = 0; index < rows.size(); ++index) {
      workspace_.rows[index] = rows[index];
    }
  }
  void ReadRowBackup() {
    if (lootListWorkingCopy == nullptr) {
      Refuse("missing loot row backup");
    }
    const auto rows = std::span(lootListWorkingCopy, kLootRowCapacity);
    for (std::size_t index = 0; index < rows.size(); ++index) {
      workspace_.working_rows[index] = rows[index];
    }
  }
  void Refresh() {
    ReadRuntime(runtime_, framework_);
    if (primary_loaded_) ReadPrimary();
    if (rows_backup_loaded_) ReadRowBackup();
    if (inventory_backup_loaded_) {
      if (inventoryBackup == nullptr) {
        Refuse("inventory backup was invalidated");
      }
      workspace_.inventory_backup = *inventoryBackup;
    }
  }
  void ForgetWorkspace() {
    primary_loaded_ = false;
    rows_backup_loaded_ = false;
    inventory_backup_loaded_ = false;
  }
  LootTerminalRuntime runtime_;
  LootTerminalWorkspace workspace_;
  LootControllers& controllers_;
  Framework::Context* framework_;
  bool primary_loaded_ = false;
  bool rows_backup_loaded_ = false;
  bool inventory_backup_loaded_ = false;
};

template <typename Function>
int Execute(Controller controller, LootControllers& controllers,
            Framework::Context* framework, Function&& function) {
  const CallGuard guard(controller);
  try {
    LiveTerminalHost host(controllers, framework);
    const auto result = std::invoke(std::forward<Function>(function), host);
    host.Publish();
    return result;
  } catch (const std::bad_alloc&) {
    Refuse("allocation failed while executing a loot controller");
  }
}
std::optional<std::size_t> RowEntry(int initialize) {
  if (initialize == 0) return std::nullopt;
  if (initialize < 1 || initialize > static_cast<int>(kLootRowCapacity)) {
    Refuse("loot entry is not a one-based row in owned storage");
  }
  return static_cast<std::size_t>(initialize - 1);
}

int RunInventoryTransition(LootControllers& controllers,
                           Framework::Context* framework, int initialize) {
  if (initialize < 0 || initialize > static_cast<int>(LootCategory::kManage)) {
    Refuse("loot inventory entry is not an item category");
  }
  const auto category =
      initialize != 0 ? std::optional(static_cast<LootCategory>(initialize - 1))
                      : std::nullopt;
  return Execute(Controller::kTransition, controllers, framework,
                 [&](auto& host) {
                   return UpdateInventoryTransition(controllers.transition,
                                                    host, category);
                 });
}
int RunDisassembly(LootControllers& controllers, Framework::Context* framework,
                   int initialize) {
  const auto row = RowEntry(initialize);
  return Execute(Controller::kDisassembly, controllers, framework,
                 [&](auto& host) {
                   return UpdateDisassembly(controllers.disassembly, host, row);
                 });
}
int RunStackConsolidation(LootControllers& controllers,
                          Framework::Context* framework, int initialize) {
  const auto row = RowEntry(initialize);
  return Execute(
      Controller::kConsolidation, controllers, framework, [&](auto& host) {
        return UpdateStackConsolidation(controllers.consolidation, host, row);
      });
}
int RunLootSelection(LootControllers& controllers,
                     Framework::Context* framework, int initialize) {
  return Execute(Controller::kSelection, controllers, framework,
                 [&](auto& host) {
                   return UpdateLootSelection(controllers.selection, host,
                                              initialize != 0);
                 });
}
}  // namespace

// decomp: topLevelMenuTransition (src/MENU/MENUB.PRG/260.c:64; was
// _topLevelMenuTransition).
int UpdateLiveInventoryTransition(int initialize) {
  return RunInventoryTransition(RegisteredControllers(), nullptr, initialize);
}
// decomp: disassembleItem (src/MENU/MENUB.PRG/260.c:235; was _disassembleItem).
int UpdateLiveDisassembly(int initialize) {
  return RunDisassembly(RegisteredControllers(), nullptr, initialize);
}
// decomp: consolidateMiscItems (src/MENU/MENUB.PRG/260.c:461; was
// _consolidateMiscItems).
int UpdateLiveStackConsolidation(int initialize) {
  return RunStackConsolidation(RegisteredControllers(), nullptr, initialize);
}
// decomp: processLootMenu (src/MENU/MENUB.PRG/260.c:1625; was
// _processLootMenu).
int UpdateLiveLootSelection(int initialize) {
  return RunLootSelection(RegisteredControllers(), nullptr, initialize);
}
// decomp: vs_menuB_exec (src/MENU/MENUB.PRG/260.c:1954).
int UpdateLiveLootScreen(unsigned char* step) {
  if (step == nullptr) Refuse("loot screen without a caller-owned state");
  return Execute(Controller::kScreen, RegisteredControllers(), nullptr,
                 [&](auto& host) { return UpdateLootScreen(*step, host); });
}
int UpdateLiveOwnedLootScreen(Framework::Context& framework, std::uint8_t& step,
                              LootControllers& owned) {
  return Execute(Controller::kScreen, owned, &framework,
                 [&](auto& host) { return UpdateLootScreen(step, host); });
}
void ResetLootTerminalSession() {
  RequireIdleControllers();
  VS::Menu::Loot::Live::ResetPaging();
  InvalidateWorkspace();
  RegisteredControllers() = {};
  lootListCount = 0;
  lootListOffset = 0;
  selectedLoot = 0;
  previewedLoot = 0;
  lootClaimed = 0;
  ScreenControls().controls_enabled = 0;
  showInventory = 0;
  showLoot = 0;
  inventoryCapacityFlyinTimer = 0;
  lootLeftEdge = 0;
}
std::uint64_t LootTerminalLiveRefusalCount() noexcept { return refusals; }
}  // namespace VS::Menu::Loot
