// Hand-maintained (tools/port/owned.csv).
// Live binding for the loot screen's capacity panel, visible rows, row
// description and leave and organize prompts (LootPolicies.cpp): MENUB.PRG's
// loot list, cursor and staged inventory, Ashley's inventory, the menu rows,
// the information box and the controller.
#include "Menu/Loot/LootPoliciesLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Audio/SfxLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Loot/LootPolicies.hpp"
#include "Menu/Loot/LootRows.hpp"
#include "Menu/Loot/LootRowsLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/Paging.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"

namespace menub_menu_text = VS::Content::text::menub_prg::menu_text;

namespace VS::Menu::Loot::Live {
namespace {
namespace items = VS::Items;
namespace item_live = VS::Items::Live;
using Framework::kItemNameRowBytes;
using Framework::MenuRow;
using Framework::RowPlacement;

constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
constexpr std::size_t kNameTableBytes = Framework::kItemNamesBytes;
constexpr std::size_t kItemNameCount = kNameTableBytes / kItemNameRowBytes;
// decomp: _menuText[(availableAction + 4) * 2] names the action's row text.
constexpr std::size_t kActionTextBase = 4;
constexpr int kDiscardSoundGroup = 0x7E;
constexpr int kDiscardSound = 0x1C;
// vs_mainMenu_initInformationTextBox(1).
constexpr auto kCautionHeader = InformationHeader::kCaution;

std::uint64_t refusals = 0;

// _discardItems' and _organizeInventory's statics, MENUB.PRG program state
// that its reload restarts.
struct PolicyPrompts {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuB};
  LeaveConfirmation leave;
  OrganizeMenu organize;
};

PolicyPrompts& Prompts() { return Framework::ProgramState<PolicyPrompts>(); }

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.loot", "loot policies: {} (refusal {})", reason,
                      refusals);
  }
}

[[nodiscard]] std::span<LootRow> LiveRows() {
  return {lootList, lootListCapacity};
}

[[nodiscard]] std::vector<LootRow> LoadRows() {
  const auto live = LiveRows();
  return {live.begin(), live.end()};
}

void StoreRows(std::span<const LootRow> rows) {
  const auto live = LiveRows();
  for (std::size_t i = 0; i < live.size(); ++i) {
    live[i] = rows[i];
  }
}

[[nodiscard]] LootCursor LiveCursor() {
  return {.count = lootListCount,
          .offset = lootListOffset,
          .selected = selectedLoot};
}

[[nodiscard]] std::span<const std::uint8_t> ItemNameText(std::uint16_t id) {
  if (Framework::ItemNames() == nullptr || id >= kItemNameCount) {
    Refuse("an item name outside vs_mainMenu_itemNames");
    return {};
  }
  const auto* names =
      reinterpret_cast<const std::uint8_t*>(Framework::ItemNames());
  const std::size_t first = std::size_t{id} * kItemNameRowBytes;
  return std::span(names, Framework::kItemNamesBytes).subspan(first);
}

[[nodiscard]] std::span<const std::uint8_t> MenuText(std::size_t offset) {
  const auto bytes = Inventory::LiveLootInventoryText();
  const auto text = Framework::ItemHelpText(bytes, offset);
  if (!text) {
    Refuse("a prompt text outside _menuText");
    return {};
  }
  return bytes.subspan(text->offset);
}

[[nodiscard]] std::span<const std::uint8_t> ActionText(std::size_t action) {
  const auto bytes = Inventory::LiveLootInventoryText();
  const auto text = Framework::ItemHelpEntry(
      bytes, static_cast<std::int32_t>((action + kActionTextBase) * 2));
  if (!text) {
    Refuse("an action text outside _menuText");
    return {};
  }
  return bytes.subspan(text->offset);
}

[[nodiscard]] std::span<const std::uint8_t> PromptTextBytes(PromptText text) {
  switch (text) {
    case PromptText::kOptionYes:
      return MenuText(menub_menu_text::offset::kOptionYes);
    case PromptText::kOptionNo:
      return MenuText(menub_menu_text::offset::kOptionNo);
    case PromptText::kItemsRemaining:
      return MenuText(menub_menu_text::offset::kItemsRemaining);
    case PromptText::kInvalidDiscard:
      return MenuText(menub_menu_text::offset::kInvalidDiscard);
    case PromptText::kDiscardAllConfirm:
      return MenuText(menub_menu_text::offset::kDiscardAllConfirm);
    case PromptText::kDisassemble:
      return ActionText(1);
    case PromptText::kOrganize:
      return ActionText(2);
    case PromptText::kOrganizeInventory:
      return MenuText(menub_menu_text::offset::kOrganizeInventory);
    case PromptText::kDisassembleInfo:
      return MenuText(menub_menu_text::offset::kDisassembleInfo);
    case PromptText::kOrganizeInfo:
      return MenuText(menub_menu_text::offset::kOrganizeInfo);
    case PromptText::kOrganizeInventoryInfo:
      return MenuText(menub_menu_text::offset::kOrganizeInventoryInfo);
  }
  return {};
}

// The row and information-box calls the hosts share: on the screen's
// framework context when given, otherwise through the Live entries.
MenuRow& RowOf(Framework::Context* framework, int row) {
  return framework != nullptr ? Framework::MenuItem(*framework, row)
                              : Framework::LiveMenuRow(row);
}

MenuRow& SetRowText(Framework::Context* framework,
                    const RowPlacement& placement,
                    std::span<const std::uint8_t> text) {
  return framework != nullptr
             ? Framework::SetMenuItemText(*framework, placement, text)
             : Framework::SetLiveMenuItemText(placement, text);
}

void Inform(Framework::Context* framework,
            std::span<const std::uint8_t> message) {
  if (framework != nullptr) {
    Framework::SetInformationMessage(*framework, message);
    return;
  }
  Framework::SetLiveInformationMessageText(message);
}

class LiveCapacityHost final : public CapacityHost {
 public:
  void DrawLabel(CapacityLabel label, std::uint32_t xy) override {
    Render::DrawLiveCompactText(Label(label, 0), static_cast<int>(xy), nullptr);
  }
  void DrawColoredLabel(CapacityLabel label, std::uint8_t category,
                        std::uint32_t xy, std::uint32_t color) override {
    Render::DrawLiveCompactTextColor(Label(label, category),
                                     static_cast<int>(xy),
                                     static_cast<int>(color), nullptr);
  }
  std::int32_t CountItems(std::uint8_t category) override {
    return items::Inventory::CountLiveItems(category, nullptr);
  }
  std::int32_t CountContained(std::uint8_t category,
                              const LootRow& row) override {
    return Live::CountContainedCategory(category, LiveRow(row));
  }
  // The Live entries' null `before` is the caller's chain for integers and
  // the overlay table's head, the default Layer, for buttons.
  void DrawInteger(std::int32_t value, std::uint32_t xy,
                   std::uint32_t color) override {
    if (framework_ != nullptr) {
      (void)Framework::DrawColoredInteger(
          *framework_, {.value = value, .position = xy, .color = color},
          Framework::Layer{.base = Framework::LayerBase::kCaller});
      return;
    }
    (void)Framework::DrawLiveColoredInteger(value, static_cast<int>(xy),
                                            static_cast<int>(color), nullptr);
  }
  void DrawButtonBackground(std::int32_t x, std::int32_t y, std::int32_t w,
                            std::int32_t h) override {
    if (framework_ != nullptr) {
      Framework::DrawButtonPromptBackground(*framework_,
                                            {.x = x, .y = y, .w = w, .h = h});
      return;
    }
    Framework::DrawLiveButtonPromptBackground(x, y, w, h);
  }
  void DrawButton(Framework::ButtonIcon button, std::int32_t x,
                  std::int32_t y) override {
    if (framework_ != nullptr) {
      Framework::DrawButtonIcon(*framework_, button, x, y, Framework::Layer{});
      return;
    }
    Framework::DrawLiveButtonIcon(button, x, y, nullptr);
  }

  LiveCapacityHost(std::span<const LootRow> rows, Framework::Context* framework)
      : rows_(rows), framework_(framework) {}

 private:
  [[nodiscard]] static const char* Label(CapacityLabel label,
                                         std::uint8_t category) {
    switch (label) {
      case CapacityLabel::kGadgetBag:
        return "GADGET BAG";
      case CapacityLabel::kSlash:
        return "/";
      case CapacityLabel::kCategory:
        return kItemCategoryHeaders[category];
      case CapacityLabel::kGet:
        return "GET";
      case CapacityLabel::kAll:
        return "ALL";
      case CapacityLabel::kEnd:
        return "END";
    }
    return "";
  }

  // The live row the typed copy came from (CountContainedCategory reads it).
  [[nodiscard]] LootRow* LiveRow(const LootRow& row) const {
    const auto index = static_cast<std::size_t>(&row - rows_.data());
    return &LiveRows()[index];
  }

  std::span<const LootRow> rows_;
  Framework::Context* framework_;
};

class LiveLootRowsHost final : public LootRowsHost {
 public:
  explicit LiveLootRowsHost(Framework::Context* framework)
      : framework_(framework) {}
  MenuRow& Row(int row) override { return RowOf(framework_, row); }
  MenuRow& SetRow(const RowPlacement& placement,
                  std::span<const std::uint8_t> text) override {
    return SetRowText(framework_, placement, text);
  }
  std::span<const std::uint8_t> ItemName(std::uint16_t id) override {
    return ItemNameText(id);
  }

 private:
  Framework::Context* framework_;
};

class LiveDescriptionHost final : public DescriptionHost {
 public:
  explicit LiveDescriptionHost(Framework::Context* framework)
      : framework_(framework) {}
  std::span<const std::uint8_t> FormatDescription(
      items::ItemHandle item, const items::InventoryModel& inventory) override {
    Framework::LiveItemRowsHost host(framework_, &inventory);
    auto buffer = host.StringBuffer();
    Framework::ItemRowText text;
    switch (item.table) {
      case items::InventoryTable::kWeapon:
        text = Framework::FormatInventoryWeaponRow(host, item, buffer);
        break;
      case items::InventoryTable::kBlade:
        if (const auto* part = inventory.Blade(item)) {
          text = Framework::FormatBladeRow(host, *part, buffer);
        }
        break;
      case items::InventoryTable::kGrip:
        if (const auto* part = inventory.Grip(item)) {
          text = Framework::FormatGripRow(host, *part, buffer);
        }
        break;
      case items::InventoryTable::kShield:
        text = Framework::FormatInventoryShieldRow(host, item, buffer);
        break;
      case items::InventoryTable::kArmor:
        if (const auto* part = inventory.Armor(item)) {
          text = Framework::FormatInventoryArmorRow(host, *part, buffer);
        }
        break;
      case items::InventoryTable::kGem:
        if (const auto* part = inventory.Gem(item)) {
          text = Framework::FormatGemRow(host, *part, buffer);
        }
        break;
      case items::InventoryTable::kMisc:
        if (const auto* part = inventory.Misc(item)) {
          text = Framework::FormatMiscItemRow(host, *part, buffer);
        }
        break;
    }
    return text.description ? host.TextBytes(*text.description)
                            : std::span<const std::uint8_t>{};
  }
  void ShowInformation(std::span<const std::uint8_t> message) override {
    Inform(framework_, message);
  }

 private:
  Framework::Context* framework_;
};

class LivePromptHost final : public PromptHost {
 public:
  explicit LivePromptHost(Framework::Context* framework)
      : framework_(framework) {}
  MenuRow& SetRow(const RowPlacement& placement, PromptText text) override {
    return SetRowText(framework_, placement, PromptTextBytes(text));
  }
  MenuRow& Row(int row) override { return RowOf(framework_, row); }
  void InitInformationTextBox() override {
    InitLiveInformationTextBox(kCautionHeader);
  }
  void InitInformationBox() override {
    if (framework_ != nullptr) {
      Framework::InitializeInformationBox(*framework_);
      return;
    }
    Framework::InitializeLiveInformationBox();
  }
  void ShowInformation(PromptText text) override {
    Inform(framework_, PromptTextBytes(text));
  }
  bool RowsIdle() override {
    return framework_ != nullptr ? Framework::AreMenuRowsIdle(*framework_)
                                 : Framework::AreLiveMenuRowsIdle() != 0;
  }
  void FlyOutRight(int row) override {
    if (framework_ != nullptr) {
      Framework::FlyOutRowRight(*framework_, row);
      return;
    }
    Framework::FlyOutLiveRowRight(row);
  }
  void DismissInformationBox() override {
    if (framework_ != nullptr) {
      Framework::DismissInformationBox(*framework_);
      return;
    }
    Framework::DismissLiveInformationBox();
  }
  void PlayLeaveSound() override { Menu::PlayLeaveSound(); }
  void PlayChangeSound() override { Menu::PlayChangeSound(); }
  void PlaySelectSound() override { Menu::PlaySelectSound(); }
  void PlayDiscardSound() override {
    Audio::LivePlaySfxCentered(kDiscardSoundGroup, kDiscardSound);
  }
  std::uint8_t DrawCursor(std::uint8_t step, int position) override {
    return static_cast<std::uint8_t>(
        framework_ != nullptr
            ? Framework::DrawMainMenuCursor(*framework_, step, position)
            : Framework::DrawLiveMainMenuCursor(step, position));
  }
  void SetStringItem(std::uint16_t item_id) override {
    if (Framework::ItemNames() == nullptr || item_id >= kItemNameCount) {
      Refuse("a kept item outside vs_mainMenu_itemNames");
      return;
    }
    VS::Battle::stringContext.strings[0] = Framework::ItemNames()[item_id];
  }

 private:
  Framework::Context* framework_;
};

[[nodiscard]] PromptInput LiveInput() {
  const auto buttons = VS::Input::LiveButtons();
  return {.pressed = buttons.pressed,
          .repeat = buttons.repeat,
          .information_shown = VS::Input::LiveSettings().information != 0};
}

[[nodiscard]] bool HaveLootList(const char* operation) {
  if (lootList == nullptr || stagedInventory == nullptr) {
    item_live::WarnNullRecord(operation);
    return false;
  }
  return true;
}

void BagCapacities(Framework::Context* framework, int edge_x) {
  if (lootList == nullptr) {
    item_live::WarnNullRecord("RenderBagCapacities");
    return;
  }
  const auto rows = LoadRows();
  std::array<std::uint16_t, kListedCategories> capacities{};
  for (std::size_t category = 0; category < capacities.size(); ++category) {
    const auto table = items::Inventory::TableForCategory(
        static_cast<items::ItemCategory>(category));
    if (table) {
      capacities[category] = items::LiveInventory().Policy().Capacity(*table);
    }
  }
  const CapacityPanel panel{
      .rows = rows,
      .cursor = LiveCursor(),
      .previewed = previewedLoot,
      .controls_enabled = ScreenControls().controls_enabled,
      .capacities = capacities};
  LiveCapacityHost host(rows, framework);
  if (!VS::Menu::Loot::RenderBagCapacities(edge_x, panel, host)) {
    Refuse("the previewed loot row is outside the loot list");
  }
}

void LootRows(Framework::Context* framework, int x) {
  if (!HaveLootList("RenderLootRows")) return;
  auto rows = LoadRows();
  LootRowsView view{
      .rows = rows,
      .cursor = LiveCursor(),
      .gradient_state_index = ScreenControls().gradient_state_index};
  const auto& inventory = *stagedInventory;
  LiveLootRowsHost host(framework);
  item_live::WarnRefusal("RenderLootRows", VS::Menu::Loot::RenderLootRows(
                                               x, view, inventory, host));
  StoreRows(rows);
  ScreenControls().gradient_state_index = view.gradient_state_index;
}

void LootDescription(Framework::Context* framework, int loot_index) {
  if (!HaveLootList("ShowLootDescription")) return;
  if (loot_index < 0 || static_cast<std::size_t>(loot_index) >= lootListCount ||
      static_cast<std::size_t>(loot_index) >= lootListCapacity) {
    Refuse("a described loot row outside the loot list");
    return;
  }
  const auto row = LiveRows()[static_cast<std::size_t>(loot_index)];
  LiveDescriptionHost host(framework);
  item_live::WarnRefusal(
      "ShowLootDescription",
      VS::Menu::Loot::ShowLootDescription(row, *stagedInventory, host));
}

int LeaveConfirmation(Framework::Context* framework, int init) {
  auto& prompt = Prompts().leave;
  const bool claimed = lootClaimed != 0;
  if (init != 0) {
    if (!HaveLootList("UpdateLeaveConfirmation")) return 0;
    const auto rows = LoadRows();
    const LeaveContext context{
        .rows = rows,
        .count = lootListCount,
        .claimed = claimed,
        .single_entry = Framework::SessionLootEntry() != nullptr};
    item_live::WarnRefusal(
        "UpdateLeaveConfirmation",
        InitLeaveConfirmation(prompt, context, *stagedInventory));
    return 0;
  }
  LivePromptHost host(framework);
  const auto result = VS::Menu::Loot::UpdateLeaveConfirmation(
      prompt, claimed, LiveInput(), host);
  if (!result) {
    Refuse("a leave choice outside yes and no");
    return 0;
  }
  return *result;
}

int OrganizationMenu(Framework::Context* framework, LootRow* loot) {
  auto& menu = Prompts().organize;
  LivePromptHost host(framework);
  if (loot != nullptr) {
    if (stagedInventory == nullptr) {
      item_live::WarnNullRecord("UpdateOrganizationMenu");
      return 0;
    }
    item_live::WarnRefusal(
        "UpdateOrganizationMenu",
        InitOrganizeMenu(menu, *loot, *stagedInventory, host));
    return 0;
  }
  const auto result = UpdateOrganizeMenu(menu, LiveInput(), host);
  if (!result) {
    Refuse("an organize row outside the two choices");
    return 0;
  }
  return *result;
}
}  // namespace

void RenderBagCapacities(int edge_x) { BagCapacities(nullptr, edge_x); }

void RenderOwnedBagCapacities(Framework::Context& framework, int edge_x) {
  BagCapacities(&framework, edge_x);
}

void RenderLootRows(int x) { LootRows(nullptr, x); }

void RenderOwnedLootRows(Framework::Context& framework, int x) {
  LootRows(&framework, x);
}

void ShowLootDescription(int loot_index) {
  LootDescription(nullptr, loot_index);
}

void ShowOwnedLootDescription(Framework::Context& framework, int loot_index) {
  LootDescription(&framework, loot_index);
}

int UpdateLeaveConfirmation(int init) {
  return LeaveConfirmation(nullptr, init);
}

int UpdateOwnedLeaveConfirmation(Framework::Context& framework, int init) {
  return LeaveConfirmation(&framework, init);
}

int UpdateOrganizationMenu(LootRow* loot) {
  return OrganizationMenu(nullptr, loot);
}

int UpdateOwnedOrganizationMenu(Framework::Context& framework, LootRow* loot) {
  return OrganizationMenu(&framework, loot);
}
}  // namespace VS::Menu::Loot::Live
