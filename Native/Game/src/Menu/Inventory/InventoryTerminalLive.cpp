#include "Menu/Inventory/InventoryTerminalLive.hpp"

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
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/StringTables.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryLiveState.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/EquipmentMenusLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/InventorySortingLive.hpp"
#include "Menu/Inventory/InventoryTerminal.hpp"
#include "Menu/Inventory/ItemDetailDispatchLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Inventory/ItemListRows.hpp"
#include "Menu/Inventory/ItemListRowsLive.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/StateFlags.hpp"

namespace battle_menu_strings = VS::Content::text::battle_prg::menu_strings;
namespace itemhelp_text = VS::Content::text::itemhelp_bin;
namespace menu3_menu_text = VS::Content::text::menu3_prg::menu_text;
namespace menub_menu_text = VS::Content::text::menub_prg::menu_text;

namespace VS::Menu::Inventory {
namespace {
using Category = TerminalCategory;
constexpr std::size_t kInformationBox = 7;
constexpr std::size_t kLootTextModuleOffset = 0x7A80;
constexpr std::int32_t kQuantityFont = 5;
constexpr std::int32_t kQuantityY = 130;
constexpr std::int32_t kDiscardSound = 126;
constexpr std::int32_t kDiscardSoundArgument = 28;
constexpr std::uint32_t kTarnished = 0x80000;
constexpr std::uint32_t kByteMask = 255;
constexpr unsigned kCategoryShift = 8;
constexpr unsigned kKindShift = 16;
constexpr unsigned kDetailsShift = 4;
constexpr std::uint32_t kStatusColor = 0x202020;
constexpr std::uint32_t kShiftMask = 31;
constexpr std::int32_t kTextPairEntries = 2;
constexpr std::int32_t kStatusBackgroundX = 16;
constexpr std::int32_t kStatusBackgroundY = 38;
constexpr std::int32_t kStatusBackgroundWidth = 88;
constexpr std::int32_t kStatusBackgroundHeight = 10;
constexpr std::int32_t kStatusButtonX = 8;
constexpr std::int32_t kStatusButtonY = 36;
constexpr std::int32_t kStatusTextX = 28;
constexpr char kMiscTitle[] = "\x16\x12\x1C\x0C\xE7\0\0\xF8";

enum class Controller : std::size_t {
  kSort,
  kDiscard,
  kNavigation,
  kShortcut,
  kScreen
};
static_assert(static_cast<std::size_t>(Controller::kScreen) + 1 ==
              kInventoryTerminalControllerCount);
using ContextState = InventoryTerminalContextState;
LootInventoryText lootText;
std::uint64_t refusals = 0;

int NavigateLive(ItemRowsContext context, int initialize,
                 ContextState& context_state,
                 Framework::Context* framework = nullptr);

[[noreturn]] void Refuse(std::string_view reason) {
  ++refusals;
  VS::Core::Errorf("menu.inventory", "Inventory terminal refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}
void RequireIdleContext(const ContextState& context) {
  if (std::ranges::find(context.active, true) != context.active.end()) {
    Refuse("reset during an active inventory terminal call");
  }
}
// MENU3.PRG's controllers: the item menu's, which MAINMENU's misc shortcut
// also runs on, and the registered entry's screen. Its reload restarts them.
struct ItemMenuTerminal {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu3};
  ContextState context;
  InventoryScreenState screen;
  void Release() const { RequireIdleContext(context); }
};
// MENUB.PRG's controllers, which its reload restarts.
struct LootMenuTerminal {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuB};
  ContextState context;
  void Release() const { RequireIdleContext(context); }
};
// MAINMENU.PRG's misc item shortcut, which runs on the item menu's
// controllers; MAINMENU's reload restarts it, but not during a shortcut call.
struct ShortcutProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMainMenu};
  MiscShortcutState shortcut;
  static void Release() {
    if (Framework::ProgramState<ItemMenuTerminal>()
            .context.active[static_cast<std::size_t>(Controller::kShortcut)]) {
      Refuse("MAINMENU reload during an active shortcut call");
    }
  }
};
MiscShortcutState& MiscShortcut() {
  return Framework::ProgramState<ShortcutProgramState>().shortcut;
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
    Refuse("missing inventory presentation frame");
  }
}
std::span<const std::uint8_t> ByteView(std::span<const char> bytes) {
  return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
}
template <typename T, std::size_t Count>
std::span<const std::uint8_t> ByteView(const T (&table)[Count]) {
  return {reinterpret_cast<const std::uint8_t*>(table), sizeof(table)};
}
std::span<const std::uint8_t> OffsetText(std::span<const std::uint8_t> table,
                                         std::size_t halfword) {
  const auto text = Framework::ItemHelpText(table, halfword);
  if (!text) Refuse("text offset outside its loaded asset");
  return table.subspan(text->offset);
}
std::span<const std::uint8_t> EntryText(std::span<const std::uint8_t> table,
                                        std::int32_t entry) {
  const auto text = Framework::ItemHelpEntry(table, entry);
  if (!text) Refuse("text entry outside its loaded asset");
  return table.subspan(text->offset);
}
ContextState& ContextOf(ItemRowsContext context) {
  if (context == ItemRowsContext::kItemMenu) {
    return Framework::ProgramState<ItemMenuTerminal>().context;
  }
  return Framework::ProgramState<LootMenuTerminal>().context;
}
std::span<std::uint8_t> FixedOrder(Category category) {
  auto& indices = VS::Items::inventoryIndices;
  const std::array<std::span<std::uint8_t>, 7> tables{
      indices.weapons, indices.blades, indices.grips, indices.shields,
      indices.armor,   indices.gems,   indices.misc};
  const auto index = static_cast<std::size_t>(category);
  if (index >= tables.size()) Refuse("order category outside the inventory");
  return tables[index];
}

// The framework State the screen runs on: its context's, or the session's.
Framework::State& StateOf(Framework::Context* framework) {
  return framework != nullptr ? framework->state
                              : VS::Menu::Framework::SessionState();
}

void ReadRuntime(TerminalRuntime& runtime, Framework::Context* framework) {
  const Framework::State& state = StateOf(framework);
  runtime.cursor = VS::Menu::Framework::SessionMenuMemory().inventory_cursors;
  runtime.presentation = {VS::Menu::Inventory::secondaryTitleEnabled,
                          VS::Menu::Inventory::itemCategoryIconsEnabled,
                          VS::Menu::Inventory::statusCommandState,
                          VS::Menu::Inventory::secondaryTitleAnimationStep,
                          VS::Menu::Inventory::itemCategoryIconsAnimationStep,
                          VS::Menu::Inventory::statusCommandAnimationStep,
                          VS::Menu::Inventory::selectedItemCategoryIconOnTop,
                          VS::Menu::Inventory::AshleyPreview().render_state};
  const auto& control = state.control;
  runtime.control.current_menu = control.current_menu;
  runtime.control.return_state = control.return_state;
  runtime.control.execute_ability_type = control.execute_ability_type;
  const auto& use = state.action_selection;
  runtime.use = {use.menu_status, use.selection_kind,
                 VS::Menu::Framework::ExecuteAbilityAction(use),
                 VS::Menu::Framework::ExecuteAbilityItem(use),
                 VS::Items::miscItemInvoked};
  runtime.cursor_memory_enabled =
      static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  runtime.freeze_tabs = VS::Menu::Inventory::FreezeTabArrows();
  runtime.restrictions = state.action_restrictions;
  runtime.hud_slide_offset = VS::Battle::hudSlideOffset;
}
void WriteRuntime(const TerminalRuntime& runtime,
                  Framework::Context* framework) {
  Framework::State& state = StateOf(framework);
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors = runtime.cursor;
  const auto& panels = runtime.presentation;
  VS::Menu::Inventory::secondaryTitleEnabled =
      static_cast<std::uint8_t>(panels.secondary_title);
  VS::Menu::Inventory::itemCategoryIconsEnabled =
      static_cast<std::uint8_t>(panels.category_icons);
  VS::Menu::Inventory::statusCommandState =
      static_cast<std::uint8_t>(panels.status_command);
  VS::Menu::Inventory::secondaryTitleAnimationStep =
      static_cast<std::uint8_t>(panels.secondary_step);
  VS::Menu::Inventory::itemCategoryIconsAnimationStep =
      static_cast<std::uint8_t>(panels.icons_step);
  VS::Menu::Inventory::statusCommandAnimationStep =
      static_cast<std::uint8_t>(panels.status_step);
  VS::Menu::Inventory::selectedItemCategoryIconOnTop =
      static_cast<std::uint8_t>(panels.icon_on_top);
  VS::Menu::Inventory::AshleyPreview().render_state = panels.ashley_layout;
  auto& control = state.control;
  control.current_menu = runtime.control.current_menu;
  control.return_state = runtime.control.return_state;
  control.execute_ability_type = runtime.control.execute_ability_type;
  auto& use = state.action_selection;
  use.menu_status = runtime.use.command;
  use.selection_kind = runtime.use.kind;
  VS::Menu::Framework::SetExecuteAbility(use, runtime.use.action,
                                         runtime.use.item);
  VS::Items::miscItemInvoked = runtime.use.slot;
  VS::Input::settings.cursor_memory =
      static_cast<char>(runtime.cursor_memory_enabled);
  VS::Menu::Inventory::FreezeTabArrows() = runtime.freeze_tabs;
  state.action_restrictions = runtime.restrictions;
  VS::Battle::hudSlideOffset = runtime.hud_slide_offset;
}

class CallGuard {
 public:
  explicit CallGuard(bool& active) : active_(active) {
    if (active_) Refuse("same inventory controller reentered before returning");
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
struct RowStorage {
  Items::InventoryContents inventory;
  std::array<std::array<std::uint8_t, Framework::kRowDescriptionBufferBytes>,
             kTerminalRows>
      description{};
};

class LiveTerminalHost final : public InventoryTerminalHost,
                               public ItemRowsWorld {
 public:
  // With a framework context the screen runs on its State.
  explicit LiveTerminalHost(ItemRowsContext context,
                            ContextState& context_state, bool shortcut = false,
                            Framework::Context* framework = nullptr)
      : context_(context),
        context_state_(context_state),
        shortcut_(shortcut),
        framework_(framework) {
    ReadRuntime(runtime_, framework_);
  }
  void Publish() { WriteRuntime(runtime_, framework_); }
  template <typename Function>
  auto Call(Function&& function) -> std::invoke_result_t<Function> {
    Publish();
    if constexpr (std::is_void_v<std::invoke_result_t<Function>>) {
      CallOut(std::forward<Function>(function));
      ReadRuntime(runtime_, framework_);
    } else {
      std::invoke_result_t<Function> result =
          CallOut(std::forward<Function>(function));
      ReadRuntime(runtime_, framework_);
      return result;
    }
  }
  // A framework operation: the typed call on the screen's context, or the
  // Live entry when the controller runs without one.
  template <typename Typed, typename Live>
  auto Route(Typed&& typed, Live&& live) -> std::invoke_result_t<Live> {
    return Call([&]() -> std::invoke_result_t<Live> {
      if (framework_ != nullptr) {
        return std::invoke(std::forward<Typed>(typed), *framework_);
      }
      return std::invoke(std::forward<Live>(live));
    });
  }
  TerminalRuntime& Runtime() override { return runtime_; }
  Input::PadState Buttons() override {
    const auto buttons = VS::Input::LiveButtons();
    return {.held = buttons.held,
            .pressed = buttons.pressed,
            .repeat = buttons.repeat,
            .sticks = {}};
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
  std::span<const std::uint8_t> Text(TerminalText text,
                                     std::int32_t index) override {
    Framework::LiveItemRowsHost texts;
    const auto help = texts.HelpText();
    const auto menu = context_ == ItemRowsContext::kItemMenu
                          ? ByteView(VS::Menu::Inventory::menuText)
                          : LiveLootInventoryText();
    switch (text) {
      case TerminalText::kSortName:
        return EntryText(
            help, itemhelp_text::index::kSortMenu + index * kTextPairEntries);
      case TerminalText::kSortDescription:
        return EntryText(help, itemhelp_text::index::kSortMenuDesc +
                                   index * kTextPairEntries);
      case TerminalText::kYesNo:
        return EntryText(help, itemhelp_text::index::kConfirmYes + index);
      case TerminalText::kDiscardPrompt:
        return EntryText(help, itemhelp_text::index::kDiscardConfirm + index);
      case TerminalText::kQuantityPrompt:
        return OffsetText(help, itemhelp_text::offset::kDiscardConfirm);
      case TerminalText::kNoItems:
        return OffsetText(help, itemhelp_text::offset::kNoItemsInCategory);
      case TerminalText::kManage:
        return EntryText(
            menu, (context_ == ItemRowsContext::kItemMenu
                       ? static_cast<int>(menu3_menu_text::index::kEquip)
                       : static_cast<int>(menub_menu_text::index::kEquip)) +
                      index);
      case TerminalText::kTarnished:
        return OffsetText(menu, menu3_menu_text::offset::kEquipmentTarnished);
      case TerminalText::kUse:
        return OffsetText(help, itemhelp_text::offset::kUseItem);
      case TerminalText::kUseDescription:
        return OffsetText(help, itemhelp_text::offset::kUseItemDesc);
      case TerminalText::kCannotUse:
        return OffsetText(help, itemhelp_text::offset::kCannotUse);
      case TerminalText::kInsufficientMp:
        return OffsetText(menu, menu3_menu_text::offset::kInsufficientMp);
      case TerminalText::kUseProhibited:
        return OffsetText(menu, menub_menu_text::offset::kItemUseProhibited);
      case TerminalText::kSearch:
        return OffsetText(help, itemhelp_text::offset::kSearchItem);
      case TerminalText::kSearchDescription:
        return OffsetText(help, itemhelp_text::offset::kSearchItemDesc);
      case TerminalText::kInvalidSearch:
        return OffsetText(help, itemhelp_text::offset::kInvalidSearch);
      case TerminalText::kDiscard:
        return OffsetText(help, itemhelp_text::offset::kDiscardItem);
      case TerminalText::kDiscardDescription:
        return OffsetText(help, itemhelp_text::offset::kDiscardItemDesc);
      case TerminalText::kDiscardRestriction:
        return EntryText(
            help, itemhelp_text::index::kCannotDiscardEquipped - 1 + index);
      case TerminalText::kDiscardAll:
        return OffsetText(help, itemhelp_text::offset::kDiscardAll);
      case TerminalText::kDiscardAllDescription:
        return OffsetText(help, itemhelp_text::offset::kDiscardAllDesc);
      case TerminalText::kCannotDiscard:
        return OffsetText(help, itemhelp_text::offset::kCannotDiscard);
      case TerminalText::kSort:
        return OffsetText(help, itemhelp_text::offset::kSortItem);
      case TerminalText::kSortHint:
        return OffsetText(help, itemhelp_text::offset::kSortItemDesc);
      case TerminalText::kItemsTitle:
        return EntryText(ByteView(VS::Menu::menuStrings),
                         battle_menu_strings::index::kItems);
      case TerminalText::kMiscTitle:
        return ByteView(kMiscTitle);
      case TerminalText::kCategoryTitle:
        return EntryText(
            menu, (context_ == ItemRowsContext::kItemMenu
                       ? static_cast<int>(menu3_menu_text::index::kWeapons)
                       : static_cast<int>(menub_menu_text::index::kWeapons)) +
                      index);
    }
    Refuse("unknown inventory text selector");
  }
  void InitializeInformation() override {
    Route(
        [](Framework::Context& ctx) {
          Framework::InitializeInformationBox(ctx);
        },
        [] { Framework::InitializeLiveInformationBox(); });
  }
  void InitializeDiscardInformation() override {
    Route(
        [](Framework::Context& ctx) {
          ctx.host.InitInformationBox(InformationHeader::kCaution);
        },
        [] { Menu::InitLiveInformationTextBox(InformationHeader::kCaution); });
  }
  void DismissInformation() override {
    Route(
        [](Framework::Context& ctx) { Framework::DismissInformationBox(ctx); },
        [] { Framework::DismissLiveInformationBox(); });
  }
  void SetInformation(std::span<const std::uint8_t> text) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetInformationMessage(ctx, text);
        },
        [&] { Framework::SetLiveInformationMessageText(text); });
  }
  void PlaySound(TerminalSound sound) override {
    if (sound == TerminalSound::kDiscard) {
      Call([] {
        Audio::LivePlaySfxCentered(kDiscardSound, kDiscardSoundArgument);
      });
      return;
    }
    Route(
        [sound](Framework::Context& ctx) {
          ctx.host.PlaySound(FrameworkSoundFor(sound));
        },
        [sound] {
          switch (sound) {
            case TerminalSound::kSelect:
              Menu::PlaySelectSound();
              break;
            case TerminalSound::kLeave:
              Menu::PlayLeaveSound();
              break;
            case TerminalSound::kChange:
              Menu::PlayChangeSound();
              break;
            case TerminalSound::kInvalid:
            case TerminalSound::kDiscard:
              Menu::PlayInvalidSound();
              break;
          }
        });
  }
  [[nodiscard]] static Framework::MenuSound FrameworkSoundFor(
      TerminalSound sound) {
    switch (sound) {
      case TerminalSound::kSelect:
        return Framework::MenuSound::kSelect;
      case TerminalSound::kLeave:
        return Framework::MenuSound::kLeave;
      case TerminalSound::kChange:
        return Framework::MenuSound::kChange;
      case TerminalSound::kInvalid:
      case TerminalSound::kDiscard:
        break;
    }
    return Framework::MenuSound::kInvalid;
  }
  void UpdateActions() override {
    RequireRows();
    RequireFrame();
    Route([](Framework::Context& ctx) { Framework::UpdateActionMenu(ctx); },
          [] { Framework::UpdateLiveActionMenu(); });
  }
  std::int32_t ActionResult() override {
    return Route(
        [](Framework::Context& ctx) {
          return Framework::ActionSelectionResult(ctx);
        },
        [] { return Framework::LiveActionSelectionResult(); });
  }
  void CreateActions(std::int32_t menu,
                     std::span<const Framework::RowText> rows,
                     std::span<const std::int32_t> flags) override {
    RequireRows();
    if (rows.size() != flags.size()) Refuse("action text/type extent mismatch");
    Route(
        [&](Framework::Context& ctx) {
          Framework::CreateActionRows(ctx, static_cast<int>(rows.size()), menu,
                                      rows, flags);
        },
        [&] { Framework::CreateLiveActionRowsText(menu, rows, flags); });
  }
  void UpdateActionInformation() override {
    Route(
        [](Framework::Context& ctx) {
          Framework::UpdateInformationVisibility(
              ctx, Framework::HighlightedActionRow(ctx),
              ctx.state.main_menu.action_menu_state);
        },
        [] {
          Framework::UpdateLiveInformationVisibility(
              Framework::LiveHighlightedActionRow(),
              VS::Menu::Framework::SessionState().main_menu.action_menu_state);
        });
  }
  void Sort(Category category, std::int32_t stat) override {
    Call([&] {
      if (framework_ != nullptr) {
        SortOwnedCategory(*framework_, category, stat);
      } else if (category == Category::kMisc) {
        SortLiveMisc(stat);
      } else if (category == Category::kWeapon) {
        SortLiveWeapons(stat);
      } else if (category == Category::kShield) {
        SortLiveShields(stat);
      } else {
        SortLiveEquipment(static_cast<int>(category), stat);
      }
    });
  }
  Framework::MenuRow& Row(std::int32_t row) override {
    RequireRows();
    if (row < 0 || static_cast<std::size_t>(row) >= Framework::kRowCount) {
      Refuse("row outside the active menu table");
    }
    if (framework_ != nullptr) return Framework::MenuItem(*framework_, row);
    return Framework::LiveMenuRow(row);
  }
  Framework::MenuRow& SetRow(const Framework::RowPlacement& placement,
                             std::span<const std::uint8_t> text) override {
    static_cast<void>(Row(placement.row));
    return Route(
        [&](Framework::Context& ctx) -> Framework::MenuRow& {
          return Framework::SetMenuItemText(ctx, placement, text);
        },
        [&]() -> Framework::MenuRow& {
          return Framework::SetLiveMenuItemText(placement, text);
        });
  }
  void ClearExcept(std::int32_t row) override {
    RequireRows();
    Route(
        [&](Framework::Context& ctx) { Framework::ClearMenuExcept(ctx, row); },
        [&] { Framework::ClearLiveMenuExcept(row); });
  }
  void FlyOutExcept(std::int32_t row) override {
    RequireRows();
    Route(
        [&](Framework::Context& ctx) {
          Framework::FlyOutRowsLeftExcept(ctx, row);
        },
        [&] { Framework::FlyOutLiveRowsLeftExcept(row); });
  }
  void SetQuantityFont() override {
    Render::SetLiveMenuFontStyle(kQuantityFont);
  }
  void DrawQuantityDigit(std::uint32_t digit, std::int32_t x) override {
    RequireFrame();
    const auto widths = Render::LiveVariableFontGlyphWidths();
    if (digit >= widths.size()) Refuse("quantity digit outside the font");
    auto* foreground =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0);
    if (foreground == nullptr) Refuse("missing quantity foreground target");
    Render::LivePacketQueue queue(foreground);
    Render::DrawVariableWidthGlyph(queue, Render::LiveFontStyle(), widths,
                                   digit, x, kQuantityY);
  }
  std::int32_t DrawQuantityCursor(std::uint8_t animation, std::int32_t x,
                                  std::int32_t y) override {
    RequireFrame();
    return Route(
        [&](Framework::Context& ctx) {
          return Framework::DrawCursor(ctx, animation, Framework::PackXy(x, y));
        },
        [&] {
          return Framework::DrawLiveCursor(
              animation, static_cast<int>(Framework::PackXy(x, y)));
        });
  }
  Items::InventoryContents Inventory() override { return VS::Items::inventory; }
  std::span<std::uint8_t> Order(Category category) override {
    if (shortcut_) return FixedOrder(category);
    const auto index = static_cast<std::size_t>(category);
    if (index >= static_cast<std::size_t>(Category::kManage)) {
      Refuse("inventory order category outside bound tables");
    }
    auto* pointer = VS::Menu::Inventory::CategoryOrders()[index];
    for (std::size_t table = 0;
         table < static_cast<std::size_t>(Category::kManage); ++table) {
      const auto entries = FixedOrder(static_cast<Category>(table));
      for (std::size_t offset = 0; offset < entries.size(); ++offset) {
        if (pointer == &entries[offset]) return entries.subspan(offset);
      }
    }
    Refuse("inventory display order has no current owner");
  }
  void SetMiscCount(std::size_t slot, std::uint8_t count) override {
    auto items = std::span(VS::Items::inventory.misc);
    if (slot >= items.size()) Refuse("misc write outside the inventory");
    items[slot].count = static_cast<char>(count);
  }
  void ClearItem(Category category, std::uint8_t slot) override {
    Call([&] {
      Items::Inventory::ClearLiveItemSlot(static_cast<int>(category), slot);
    });
  }
  void RebuildInventory(Category category) override {
    Call([&] {
      Items::Inventory::RebuildLiveDisplayIndices(static_cast<int>(category));
    });
  }
  std::int32_t ParentWeapon(Category category, std::int32_t slot) override {
    const auto parent =
        ParentWeaponIndex(static_cast<int>(category), slot, Inventory());
    if (!parent) Refuse("parent weapon read outside inventory");
    return *parent;
  }
  std::int32_t ParentShield(Category category, std::int32_t slot) override {
    const auto parent =
        ParentShieldIndex(static_cast<int>(category), slot, Inventory());
    if (!parent) Refuse("parent shield read outside inventory");
    return *parent;
  }
  std::int32_t FindItem(Category category, std::int32_t slot) override {
    return Call([&] {
      return Items::Inventory::FindLiveDisplayPosition(
          static_cast<int>(category), slot);
    });
  }
  std::uint8_t MiscAction(std::size_t row) override {
    const auto actions = std::span(VS::Menu::Inventory::miscActions);
    if (row >= actions.size()) Refuse("misc action row outside its table");
    return actions[row];
  }
  std::span<const std::uint8_t> MiscActionMap() override {
    return VS::Menu::Inventory::kMiscItemToActionMap;
  }
  bool ActionUnlocked(std::uint32_t action) override {
    const auto actions = std::span(VS::Battle::actionDefinitions);
    if (action >= actions.size()) {
      Refuse("misc action outside battle definitions");
    }
    return actions[action].unlocked != 0;
  }
  std::int32_t ActionFlags(std::uint8_t action) override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      Refuse("action flags without Ashley or a valid action");
    }
    return Call(
        [&] { return Battle::LiveActorActionRestrictionFlags(0, action); });
  }
  std::uint8_t IntroState() override {
    return VS::State::stateFlags.intro_state;
  }
  bool EquipmentTarnished() override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      Refuse("Manage menu without Ashley's equipment state");
    }
    return (VS::Battle::characterState->stats->statuses & kTarnished) != 0;
  }
  void BeginRows() override {
    if (storage_) Refuse("native row workspace already in use");
    storage_ = std::make_unique<RowStorage>();
  }
  void EndRows() noexcept override {
    active_rows_ = nullptr;
    storage_.reset();
  }
  std::int32_t PopulateRows(ItemRowsContext context, Category category,
                            TerminalRows& rows) override {
    if (!storage_) Refuse("row population without a native workspace");
    storage_->inventory = Inventory();
    active_rows_ = &rows;
    const auto result = BuildItemRows({.category = category,
                                       .context = context,
                                       .order = Order(category),
                                       .capacity = Capacity(category),
                                       .misc_action_map = MiscActionMap(),
                                       .row_capacity = kTerminalRows},
                                      storage_->inventory, *this);
    if (!result) {
      Refuse("inventory row builder refused its records or action map");
    }
    return *result;
  }
  void FormatMisc(std::size_t slot, std::size_t row,
                  TerminalRows& rows) override {
    if (!storage_) Refuse("misc formatting without a native workspace");
    storage_->inventory = Inventory();
    active_rows_ = &rows;
    FormatRow(Category::kMisc, slot, row);
  }
  void FormatRow(Category category, std::size_t slot,
                 std::size_t row) override {
    if (!storage_ || active_rows_ == nullptr || row >= kTerminalRows ||
        static_cast<std::size_t>(category) >=
            static_cast<std::size_t>(Category::kManage) ||
        slot >=
            Items::kCategoryCapacities[static_cast<std::size_t>(category)]) {
      Refuse("formatting outside native row storage or inventory");
    }
    Framework::LiveItemRowsHost texts;
    auto& inventory = storage_->inventory;
    auto& buffer = storage_->description[row];
    Framework::ItemRowText formatted;
    switch (category) {
      case Category::kWeapon:
        formatted = Framework::FormatInventoryWeaponRow(
            texts, inventory.weapons[slot], buffer);
        break;
      case Category::kBlade:
        formatted =
            Framework::FormatBladeRow(texts, inventory.blades[slot], buffer);
        break;
      case Category::kGrip:
        formatted =
            Framework::FormatGripRow(texts, inventory.grips[slot], buffer);
        break;
      case Category::kShield:
        formatted = Framework::FormatInventoryShieldRow(
            texts, inventory.shields[slot], buffer);
        break;
      case Category::kArmor:
        formatted = Framework::FormatInventoryArmorRow(
            texts, inventory.armor[slot], buffer);
        break;
      case Category::kGem:
        formatted =
            Framework::FormatGemRow(texts, inventory.gems[slot], buffer);
        break;
      case Category::kMisc:
        formatted =
            Framework::FormatMiscItemRow(texts, inventory.misc[slot], buffer);
        break;
      case Category::kManage:
        Refuse("Manage is not an inventory formatter");
    }
    if (!formatted.name || !formatted.description) {
      Refuse("formatter omitted a meaningful row text");
    }
    active_rows_->text[row] = {ResolveText(*formatted.name, row, slot),
                               ResolveText(*formatted.description, row, slot)};
    active_rows_->flags[row] = static_cast<std::int32_t>(formatted.row_type);
  }
  void AddRowFlags(std::size_t row, std::uint32_t flags) override {
    if (active_rows_ == nullptr || row >= kTerminalRows) {
      Refuse("row flag write outside workspace");
    }
    active_rows_->flags[row] = static_cast<std::int32_t>(
        static_cast<std::uint32_t>(active_rows_->flags[row]) | flags);
  }
  void StoreMiscAction(std::size_t row, std::uint8_t action) override {
    auto actions = std::span(VS::Menu::Inventory::miscActions);
    if (row >= actions.size()) Refuse("misc action write outside row table");
    actions[row] = action;
  }
  void CreateList(std::int32_t menu, std::span<const Framework::RowText> rows,
                  std::span<const std::int32_t> flags) override {
    RequireRows();
    if (rows.size() > kTerminalRows || rows.size() != flags.size()) {
      Refuse("list text/type extent mismatch");
    }
    std::array<std::array<std::uint8_t, Framework::kRowNameCopyBytes>,
               kTerminalRows>
        names{};
    std::array<std::array<std::uint8_t, Framework::kRowDescriptionCopyBytes>,
               kTerminalRows>
        descriptions{};
    std::array<char*, kTerminalRows * 2> text{};
    std::array<Framework::RowText, kTerminalRows> row_text{};
    std::array<int, kTerminalRows> types{};
    for (std::size_t row = 0; row < rows.size(); ++row) {
      names[row].fill(Render::kTextTerminator);
      descriptions[row].fill(Render::kTextTerminator);
      std::ranges::copy(rows[row].name.first(
                            std::min(rows[row].name.size(), names[row].size())),
                        names[row].begin());
      std::ranges::copy(
          rows[row].description.first(
              std::min(rows[row].description.size(), descriptions[row].size())),
          descriptions[row].begin());
      text[row * 2] = reinterpret_cast<char*>(names[row].data());
      text[row * 2 + 1] = reinterpret_cast<char*>(descriptions[row].data());
      row_text[row] = {.name = names[row], .description = descriptions[row]};
      types[row] = flags[row];
    }
    Route(
        [&](Framework::Context& ctx) {
          Framework::CreateMenuRows(
              ctx, static_cast<int>(rows.size()), menu,
              std::span<const Framework::RowText>(row_text).first(rows.size()),
              std::span<const std::int32_t>(types).first(rows.size()));
        },
        [&] {
          Framework::CreateLiveMenuRows(static_cast<int>(rows.size()), menu,
                                        text.data(), types.data());
        });
  }
  void RestoreRows(Category category) override {
    RequireRows();
    Route(
        [&](Framework::Context& ctx) {
          RestoreOwnedItemRows(ctx, static_cast<int>(category));
        },
        [&] { LiveRestoreItemRows(static_cast<int>(category)); });
  }
  std::int32_t SelectedRow() override {
    RequireRows();
    return Route(
        [](Framework::Context& ctx) { return Framework::GetSelectedRow(ctx); },
        [] { return Framework::LiveSelectedRow(); });
  }
  std::int32_t StoreCursor() override {
    RequireRows();
    return Route(
        [](Framework::Context& ctx) {
          return Framework::CloseRowsAndRememberCursor(ctx);
        },
        [] { return Framework::CloseLiveRowsAndRememberCursor(); });
  }
  std::int32_t Details(std::optional<ItemDetailRequest> request) override {
    std::uint32_t packed = 0;
    if (request) {
      packed = ((static_cast<std::uint32_t>(request->stored_cursor) + 1U)
                << kDetailsShift) |
               static_cast<std::uint32_t>(request->category);
    }
    return Route(
        [&](Framework::Context& ctx) {
          return UpdateOwnedItemDetailDispatch(ctx, static_cast<int>(packed));
        },
        [&] { return UpdateLiveItemDetails(static_cast<int>(packed)); });
  }
  std::int32_t Discard(std::optional<InventoryDiscardEntry> entry) override {
    return Call([&] {
      auto& state = context_state_;
      const CallGuard guard(
          state.active[static_cast<std::size_t>(Controller::kDiscard)]);
      LiveTerminalHost host(context_, state, false, framework_);
      const auto result =
          UpdateDiscardMenu(state.discard, state.presentation, host, entry);
      host.Publish();
      return result;
    });
  }
  std::int32_t SortMenu(std::optional<Category> category) override {
    return Call([&] {
      auto& state = context_state_;
      const CallGuard guard(
          state.active[static_cast<std::size_t>(Controller::kSort)]);
      LiveTerminalHost host(context_, state, false, framework_);
      const auto result = UpdateSortMenu(state.sort, host, category);
      host.Publish();
      return result;
    });
  }
  bool ItemNamesLoaded() override {
    return VS::Menu::Framework::ItemNames() != nullptr;
  }
  bool LoadItemText(bool initialize) override {
    return Call(
        [&] { return Framework::LoadLiveItemText(initialize ? 1 : 0) != 0; });
  }
  bool UnloadItemText() override {
    return Call([] { return Framework::UnloadLiveItemTextWhenReady() != 0; });
  }
  void RenderScreen() override {
    RequireRows();
    RequireFrame();
    Route([](Framework::Context& ctx) { Framework::UpdateScreen(ctx); },
          [] { Framework::UpdateLiveScreen(); });
  }
  void PopulateBaseStats(std::int32_t actor) override {
    Call([&] { Framework::SetLiveActorComparisonStats(actor); });
  }
  void SetFieldRenderingEnabled(bool enabled) override {
    Call([&] { Field::LiveSetFieldRenderingEnabled(enabled ? 1 : 0); });
  }
  void SetHudHidden(bool hidden) override {
    Call([&] { Battle::SetLiveHudHidden(hidden ? 1 : 0); });
  }
  void RenderAshley(Framework::AshleyRenderMode mode) override {
    if (mode == Framework::AshleyRenderMode::kRender) RequireFrame();
    Route([&](Framework::Context& ctx) { Framework::RenderAshley(ctx, mode); },
          [&] { Framework::RenderLiveAshley(mode); });
  }
  std::int32_t Navigation(std::int32_t initialize) override {
    return Call([&] {
      return NavigateLive(context_, initialize, context_state_, framework_);
    });
  }
  std::int32_t EquipmentMenu(bool initialize) override {
    return Route(
        [&](Framework::Context& ctx) {
          return UpdateOwnedEquipmentMenu(ctx, initialize ? 1 : 0);
        },
        [&] { return UpdateLiveEquipmentMenu(initialize ? 1 : 0); });
  }
  void SetBackgroundPriority(std::int32_t offset,
                             std::int32_t brightness) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetBackgroundPriority(ctx, offset, brightness);
        },
        [&] { Framework::SetLiveBackgroundPriority(offset, brightness); });
  }
  void CloseBackground() override {
    Route([](Framework::Context& ctx) { Framework::SetBackgroundFade(ctx, 0); },
          [] { Framework::SetLiveBackgroundFade(0); });
  }
  void ClearCommand() override {
    Route(
        [](Framework::Context& ctx) {
          Framework::SetCommandLabel(ctx, Framework::MenuCommand::kNone);
        },
        [] { Framework::SetLiveCommandLabel(Framework::MenuCommand::kNone); });
  }
  std::int32_t BackgroundFadeStep() override {
    if (framework_ != nullptr) {
      return framework_->state.main_menu.background_fade_step;
    }
    return VS::Menu::Framework::SessionState().main_menu.background_fade_step;
  }
  std::int32_t AnimationOffset(std::size_t step) override {
    const auto offsets = std::span(VS::Menu::Framework::rowAnimationSteps);
    if (step >= offsets.size()) Refuse("panel animation outside its curve");
    return static_cast<std::uint8_t>(offsets[step]);
  }
  std::uint8_t Capacity(Category category) override {
    const auto index = static_cast<std::size_t>(category);
    const auto capacity = std::span(VS::Items::kCategoryCapacities);
    if (index >= capacity.size()) {
      Refuse("capacity outside inventory categories");
    }
    return capacity[index];
  }
  std::int32_t CountItems(Category category) override {
    return Call([&] {
      return Items::Inventory::CountLiveItems(static_cast<int>(category),
                                              nullptr);
    });
  }
  void DrawCategoryIcons(std::uint8_t step, std::uint8_t on_top) override {
    RequireFrame();
    Route(
        [&](Framework::Context& ctx) {
          DrawOwnedItemCategoryIcons(ctx, step, on_top);
        },
        [&] { DrawLiveItemCategoryIcons(step, on_top); });
  }
  void DrawStatusCommand(std::int32_t offset, std::uint8_t state) override {
    RequireFrame();
    const Framework::Box box{.x = kStatusBackgroundX - offset,
                             .y = kStatusBackgroundY,
                             .w = kStatusBackgroundWidth,
                             .h = kStatusBackgroundHeight};
    Call([&] {
      if (framework_ != nullptr) {
        Framework::DrawButtonPromptBackground(*framework_, box);
        // The Live entry's null `before` is the overlay table's head, which
        // is the default Layer.
        Framework::DrawButtonIcon(*framework_, Framework::ButtonIcon::kSquare,
                                  kStatusButtonX - offset, kStatusButtonY,
                                  Framework::Layer{});
      } else {
        Framework::DrawLiveButtonPromptBackground(box.x, box.y, box.w, box.h);
        Framework::DrawLiveButtonIcon(Framework::ButtonIcon::kSquare,
                                      kStatusButtonX - offset, kStatusButtonY,
                                      nullptr);
      }
      Render::DrawLiveCompactTextColor(
          "STATUS",
          static_cast<int>(
              Framework::PackXy(kStatusTextX - offset, kStatusBackgroundY)),
          static_cast<int>(kStatusColor << (state & kShiftMask)), nullptr);
    });
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    Inventory::Refuse(reason);
  }

 private:
  template <typename Function>
  auto CallOut(Function&& function) -> std::invoke_result_t<Function> {
    return std::invoke(std::forward<Function>(function));
  }
  std::span<const std::uint8_t> ResolveText(Framework::TextRef reference,
                                            std::size_t row, std::size_t slot) {
    if (!storage_) Refuse("text resolve without row storage");
    Framework::LiveItemRowsHost texts;
    std::span<const std::uint8_t> bytes;
    switch (reference.source) {
      case Framework::TextSource::kNone:
        return {};
      case Framework::TextSource::kEmpty: {
        static constexpr std::array<std::uint8_t, 1> kEmpty{
            Render::kTextTerminator};
        return kEmpty;
      }
      case Framework::TextSource::kBuffer:
        bytes = storage_->description[row];
        break;
      case Framework::TextSource::kWeaponName:
        if (slot >= storage_->inventory.weapons.size()) {
          Refuse("weapon name outside inventory");
        }
        bytes = ByteView(
            std::span<const char>(storage_->inventory.weapons[slot].name));
        break;
      case Framework::TextSource::kHelp:
        bytes = texts.HelpText();
        break;
      case Framework::TextSource::kNames:
        bytes = texts.NameText();
        break;
    }
    if (reference.offset >= bytes.size()) {
      Refuse("formatter text outside its owner");
    }
    return bytes.subspan(reference.offset);
  }
  ItemRowsContext context_;
  ContextState& context_state_;
  bool shortcut_;
  Framework::Context* framework_;
  TerminalRuntime runtime_;
  std::unique_ptr<RowStorage> storage_;
  TerminalRows* active_rows_ = nullptr;
};

std::optional<Category> SortEntry(int initialize) {
  if (initialize == 0) return std::nullopt;
  return static_cast<Category>(
      static_cast<std::uint8_t>(static_cast<std::uint32_t>(initialize) - 1U));
}
std::optional<InventoryDiscardEntry> DiscardEntry(int initialize) {
  if (initialize == 0) return std::nullopt;
  const auto packed = static_cast<std::uint32_t>(initialize);
  return InventoryDiscardEntry{
      static_cast<Category>((packed >> kCategoryShift) & kByteMask),
      static_cast<std::uint8_t>(packed),
      static_cast<std::uint8_t>(packed >> kKindShift)};
}
template <typename Function>
int Execute(ItemRowsContext context, Controller controller, Function&& function,
            ContextState* context_override = nullptr,
            Framework::Context* framework = nullptr) {
  ContextState& state =
      context_override == nullptr ? ContextOf(context) : *context_override;
  const CallGuard guard(state.active[static_cast<std::size_t>(controller)]);
  try {
    LiveTerminalHost host(context, state, controller == Controller::kShortcut,
                          framework);
    const int result = function(host, state);
    host.Publish();
    return result;
  } catch (const std::bad_alloc&) {
    Refuse("inventory terminal allocation failed");
  }
}
int SortLive(ItemRowsContext context, int initialize) {
  return Execute(context, Controller::kSort, [&](auto& host, auto& state) {
    return UpdateSortMenu(state.sort, host, SortEntry(initialize));
  });
}
int DiscardLive(ItemRowsContext context, int initialize) {
  return Execute(context, Controller::kDiscard, [&](auto& host, auto& state) {
    return UpdateDiscardMenu(state.discard, state.presentation, host,
                             DiscardEntry(initialize));
  });
}
int NavigateLive(ItemRowsContext context, int initialize) {
  return NavigateLive(context, initialize, ContextOf(context));
}
int NavigateLive(ItemRowsContext context, int initialize,
                 ContextState& context_state, Framework::Context* framework) {
  return Execute(
      context, Controller::kNavigation,
      [&](auto& host, auto& state) {
        return UpdateItemList(state.navigation, host, context, initialize);
      },
      &context_state, framework);
}
int RunScreen(InventoryScreenState& screen, ContextState& context,
              std::uint8_t& step, Framework::Context* framework) {
  return Execute(
      ItemRowsContext::kItemMenu, Controller::kScreen,
      [&](auto& host, auto&) {
        return UpdateInventoryScreen(screen, step, host);
      },
      &context, framework);
}
}  // namespace

void BindLiveLootInventoryText(std::span<const std::uint8_t> bytes) {
  if (!BindLootInventoryText(lootText, bytes)) {
    Refuse("MENUB text table has an invalid extent, offset or terminator");
  }
}
std::span<const std::uint8_t> LiveLootInventoryText() {
  if (!lootText.loaded) {
    try {
      const auto* store = Content::DataStore::Get();
      const auto* entry = store ? store->Find("MENU/MENUB.PRG") : nullptr;
      if (store == nullptr || entry == nullptr) {
        Refuse("MENUB text has no extracted module source");
      }
      std::array<std::uint8_t, kLootInventoryTextBytes> bytes{};
      if (!store->Read(*entry, kLootTextModuleOffset, bytes)) {
        Refuse("MENUB text could not be read from its module");
      }
      BindLiveLootInventoryText(bytes);
    } catch (const std::bad_alloc&) {
      Refuse("MENUB text loading allocation failed");
    }
  }
  return lootText.bytes;
}

// decomp: sortItems (src/MENU/items1.h:1081; was _sortItems), separately
// compiled in both overlays.
int UpdateLiveSortMenu(int initialize) {
  return SortLive(ItemRowsContext::kItemMenu, initialize);
}
int UpdateLiveLootSortMenu(int initialize) {
  return SortLive(ItemRowsContext::kLoot, initialize);
}
// decomp: discardMenu (src/MENU/items1.h:1189; was _discardMenu).
int UpdateLiveDiscardMenu(int initialize) {
  return DiscardLive(ItemRowsContext::kItemMenu, initialize);
}
int UpdateLiveLootDiscardMenu(int initialize) {
  return DiscardLive(ItemRowsContext::kLoot, initialize);
}
// decomp: itemNavigation (src/MENU/items2.h:206; was _itemNavigation), MENU3
// _ITEMMENU versus MENUB.
int UpdateLiveItemList(int initialize) {
  return NavigateLive(ItemRowsContext::kItemMenu, initialize);
}
int UpdateLiveLootItemList(int initialize) {
  return NavigateLive(ItemRowsContext::kLoot, initialize);
}
int UpdateOwnedLootItemList(Framework::Context& framework, int initialize) {
  return NavigateLive(ItemRowsContext::kLoot, initialize,
                      ContextOf(ItemRowsContext::kLoot), &framework);
}
// decomp: vs_mainMenu_miscItemsShortcutMenu (src/MENU/MAINMENU.PRG/C48.c:480).
void UpdateLiveMiscItemShortcut(int initialize) {
  static_cast<void>(Execute(ItemRowsContext::kItemMenu, Controller::kShortcut,
                            [&](auto& host, auto&) {
                              UpdateMiscItemShortcut(MiscShortcut(), host,
                                                     initialize);
                              return 0;
                            }));
}
void UpdateOwnedMiscItemShortcut(Framework::Context& framework,
                                 int initialize) {
  static_cast<void>(Execute(
      ItemRowsContext::kItemMenu, Controller::kShortcut,
      [&](auto& host, auto&) {
        UpdateMiscItemShortcut(MiscShortcut(), host, initialize);
        return 0;
      },
      nullptr, &framework));
}
// decomp: vs_menu3_exec (src/MENU/MENU3.PRG/16C.c:1236).
int UpdateLiveInventoryScreen(unsigned char* step) {
  if (step == nullptr) Refuse("inventory screen without a menu state");
  auto& terminal = Framework::ProgramState<ItemMenuTerminal>();
  return RunScreen(terminal.screen, terminal.context, *step, nullptr);
}
int UpdateLiveOwnedInventoryScreen(Framework::Context& framework,
                                   InventoryScreenState& screen,
                                   InventoryTerminalContextState& context,
                                   std::uint8_t& step) {
  return RunScreen(screen, context, step, &framework);
}
void ResetInventoryTerminalSession() {
  auto& item_menu = Framework::ProgramState<ItemMenuTerminal>();
  auto& loot = Framework::ProgramState<LootMenuTerminal>();
  RequireIdleContext(item_menu.context);
  RequireIdleContext(loot.context);
  item_menu = {};
  loot = {};
  MiscShortcut() = {};
  lootText = {};
}
std::uint64_t InventoryTerminalLiveRefusalCount() noexcept { return refusals; }
}  // namespace VS::Menu::Inventory
