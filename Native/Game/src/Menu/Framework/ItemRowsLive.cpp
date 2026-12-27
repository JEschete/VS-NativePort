// Hand-maintained (tools/port/owned.csv).
// Live binding for the item rows (ItemRows.hpp): defines the item texts
// (ItemRowsLiveState.hpp) and implements the hosts over them, the native items
// the menus show, the battle string context, the menu rows and the disc queue.
#include "Menu/Framework/ItemRowsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "Battle/StringContextLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"

using VS::Content::disc::Locate;

namespace itemhelp_text = VS::Content::text::itemhelp_bin;
namespace itemname_text = VS::Content::text::itemname_bin;

namespace VS::Menu::Framework {
namespace {
// The typed constants name the disc's tables.
static_assert(kItemNamesBytes == Locate("MENU/ITEMNAME.BIN").size);
static_assert(kItemHelpBytes == Locate("MENU/ITEMHELP.BIN").size);
static_assert(kMenu12Bytes == Locate("MENU/MENU12.BIN").size);
static_assert(kRowDescriptionBufferBytes == kStringBufferBytes);
static_assert(item_text::kBattleKnifeDesc ==
              itemhelp_text::index::kBattleKnifeDesc);
static_assert(item_text::kGemFeldspar == itemhelp_text::index::kGemFeldspar);
static_assert(item_text::kCureRootDesc == itemhelp_text::index::kCureRootDesc);
static_assert(item_text::kWarriorEquipment ==
              itemhelp_text::index::kWarriorEquipment);
static_assert(item_text::kWeaponBasePrestige ==
              itemhelp_text::index::kWeaponBasePrestige);
static_assert(item_text::kArmorBasePrestige ==
              itemhelp_text::index::kArmorBasePrestige);
static_assert(item_text::kDagger == itemhelp_text::index::kDagger);
static_assert(item_text::kBlunt == itemhelp_text::index::kBlunt);
static_assert(item_text::kOneHanded == itemhelp_text::index::kOneHanded);
static_assert(item_text::kPhantomPointsDesc ==
              itemhelp_text::index::kPhantomPointsDesc);
static_assert(item_text::kHumanClassDesc ==
              itemhelp_text::index::kHumanClassDesc);
static_assert(item_text::kPhysicalAffinityDesc ==
              itemhelp_text::index::kPhysicalAffinityDesc);
static_assert(item_text::kBluntTypeDesc ==
              itemhelp_text::index::kBluntTypeDesc);
static_assert(item_text::kRangeDesc == itemhelp_text::index::kRangeDesc);
static_assert(item_text::kWeaponPrestige ==
              itemhelp_text::index::kWeaponPrestige);
static_assert(item_text::kArmorPrestige ==
              itemhelp_text::index::kArmorPrestige);
static_assert(item_text::kRoodNecklace == itemhelp_text::index::kRoodNecklace);
static_assert(item_text::kShortGrip == itemhelp_text::index::kShortGrip);
static_assert(item_text::kArmorCategory ==
              itemhelp_text::index::kArmorCategory);
static_assert(item_text::kAttackStr == itemhelp_text::index::kAttackStr);
static_assert(item_text::kDefStr == itemhelp_text::index::kDefStr);
static_assert(item_text::kArmorBasePrestigeOffset ==
              itemhelp_text::offset::kArmorBasePrestige);
static_assert(item_text::kArmorCategoryOffset ==
              itemhelp_text::offset::kArmorCategory);
static_assert(item_text::kClassTemplateOffset ==
              itemhelp_text::offset::kClassTemplate);
static_assert(item_text::kWeaponDescTemplateOffset ==
              itemhelp_text::offset::kWeaponDescTemplate);
static_assert(item_text::kGripTemplateOffset ==
              itemhelp_text::offset::kGripTemplate);
static_assert(item_text::kArmorTemplateOffset ==
              itemhelp_text::offset::kArmorTemplate);
static_assert(item_text::kNoneOffset == itemhelp_text::offset::kNone);
static_assert(item_text::kNoGemsOffset == itemhelp_text::offset::kNoGems);
static_assert(item_text::kEndsSetupOffset == itemhelp_text::offset::kEndsSetup);
static_assert(item_text::kItem0Name == itemname_text::index::kItem0);
static_assert(item_text::kWoodName == itemname_text::index::kWood);
static_assert(sizeof(std::remove_pointer_t<ItemNameRows>) == kItemNameRowBytes);

// decomp: vs_mainMenu_weaponHands' module image values
// (src/MENU/MAINMENU.PRG/2D10.c:157).
constexpr WeaponHandTable kInitialWeaponHands{
    0, 0, 1, 0, 1, 0, 1, 1, 1, 0,
};

// The texts MAINMENU.PRG's reload restarts: the block pointer, whose block
// the reload dropped without freeing, and the hand texts.
struct ItemTextProgramState {
  static constexpr ProgramSet kPrograms{MenuProgram::kMainMenu};
  // decomp: vs_mainMenu_itemNames (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/2D10.h:235): the module image value is null.
  ItemNameRows item_names = nullptr;
  // decomp: vs_mainMenu_weaponHands (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/2D10.c:131)
  WeaponHandTable weapon_hands = kInitialWeaponHands;
};

// The read the last load queued (_itemNamesCdQueueSlot, 2D10.c:1138) and the
// load state (_itemNamesLoading, 2D10.c:1142).
VS::Content::DiscQueueSlot* itemTextRequest = nullptr;
ItemTextLoadState itemTextLoad;

void Warn(std::string_view what) {
  VS::Core::LogWarn("menu.framework", "{}", what);
}

[[nodiscard]] std::uint8_t* Bytes(void* block) {
  return static_cast<std::uint8_t*>(block);
}

// The text tables in the loaded block; empty before the first load.
[[nodiscard]] std::span<const std::uint8_t> HelpBytes() {
  if (itemHelp == nullptr) {
    return {};
  }
  return {Bytes(itemHelp), kItemHelpBytes};
}

[[nodiscard]] std::span<const std::uint8_t> NameBytes() {
  if (ItemNames() == nullptr) {
    return {};
  }
  return {Bytes(ItemNames()), kItemNamesBytes};
}

// The empty text a refused row shows.
[[nodiscard]] char* EmptyText() {
  static std::array<char, 1> empty{};
  empty.front() = static_cast<char>(Render::kTextTerminator);
  return empty.data();
}

// The menu's borrowed pointer, resolved from the current native owner.
[[nodiscard]] char* LiveText(LiveItemRowsHost& host, TextRef text,
                             void* buffer) {
  if (text.source == TextSource::kBuffer) {
    return static_cast<char*>(buffer);
  }
  const auto bytes = host.TextBytes(text);
  if (bytes.empty()) {
    if (text.source == TextSource::kNone) return nullptr;
    if (text.source != TextSource::kWeaponName) {
      host.Refuse("item rows: a text reference past its loaded table");
    }
    return EmptyText();
  }
  return reinterpret_cast<char*>(const_cast<std::uint8_t*>(bytes.data()));
}

template <typename Item, typename Formatter>
void FormatItemRow(Formatter format, const Item* item, char* menu_text[],
                   int* row_type, void* buffer,
                   const Items::InventoryModel* inventory = nullptr) {
  RegisteredItemRowsHost host(nullptr, inventory);
  if (item == nullptr || menu_text == nullptr || row_type == nullptr) {
    host.Refuse("item rows: a null record, text array or row type");
    return;
  }
  const std::span<std::uint8_t> bytes =
      buffer == nullptr
          ? std::span<std::uint8_t>{}
          : std::span<std::uint8_t>{Bytes(buffer), kRowDescriptionBufferBytes};
  const ItemRowText text = format(host, *item, bytes);
  if (text.name) {
    menu_text[0] = LiveText(host, *text.name, buffer);
  }
  if (text.description) {
    menu_text[1] = LiveText(host, *text.description, buffer);
  }
  *row_type = static_cast<int>(text.row_type);
}

// The ITEMNAME/ITEMHELP/MENU12 block and its read.
class LiveItemTextLoadHost final : public ItemTextLoadHost {
 public:
  void Refuse(std::string_view what) override { Warn(what); }

  void StartItemTextLoad() override {
    itemTextRequest = nullptr;
    void* block = Core::Memory::AllocateLiveFromHighEnd(kItemTextBytes);
    if (block == nullptr) {
      Warn("item text: no memory for the text block");
      return;
    }
    ItemNames() = static_cast<ItemNameRows>(block);
    itemHelp = reinterpret_cast<std::uint16_t*>(Bytes(block) + kItemNamesBytes);
    menu12Text = reinterpret_cast<std::uint16_t*>(
        Bytes(block) + kItemNamesBytes + kItemHelpBytes);
    // The three files are contiguous on the disc.
    const VS::Content::DiscFile file{.lba = Locate("MENU/ITEMNAME.BIN").lba,
                                     .size = static_cast<int>(kItemTextBytes)};
    itemTextRequest = Content::AllocateLiveDiscRequest(&file);
    if (itemTextRequest != nullptr) {
      Content::EnqueueLiveDiscRequest(itemTextRequest, block);
    } else {
      itemTextRequest = Content::CompleteLiveRefusedDiscRequest(&file, block);
    }
  }

  [[nodiscard]] std::optional<bool> ItemTextLoaded() override {
    if (itemTextRequest == nullptr) {
      return std::nullopt;
    }
    return itemTextRequest->state == VS::Content::DiscRequestState::kLoaded;
  }

  void ReleaseItemTextRequest() override {
    Content::ReleaseLiveDiscRequest(itemTextRequest);
    itemTextRequest = nullptr;
  }

  [[nodiscard]] bool ItemTextAllocated() override {
    return ItemNames() != nullptr;
  }

  void FreeItemText() override {
    Core::Memory::FreeLiveFromHighEnd(ItemNames());
    ItemNames() = nullptr;
  }
};
}  // namespace

ItemNameRows& ItemNames() {
  return ProgramState<ItemTextProgramState>().item_names;
}

WeaponHandTable& BladeCategoryHands() {
  return ProgramState<ItemTextProgramState>().weapon_hands;
}

char* ResolveLiveItemRowText(TextRef text, void* buffer,
                             const Items::InventoryModel* inventory) {
  LiveItemRowsHost host(nullptr, inventory);
  return LiveText(host, text, buffer);
}

void LiveItemRowsHost::Refuse(std::string_view what) { Warn(what); }

std::span<const std::uint8_t> LiveItemRowsHost::HelpText() {
  return HelpBytes();
}

std::span<const std::uint8_t> LiveItemRowsHost::NameText() {
  return NameBytes();
}

std::span<const std::uint8_t> LiveItemRowsHost::WeaponHands() {
  return BladeCategoryHands();
}

Render::EncodedTextArguments LiveItemRowsHost::TextArguments() {
  return VS::Battle::LiveEncodedTextArguments();
}

void LiveItemRowsHost::SetStringArgument(std::size_t slot,
                                         std::span<const std::uint8_t> text) {
  if (slot >= std::size(VS::Battle::stringContext.strings)) {
    Warn("item rows: a string argument past the string context");
    return;
  }
  VS::Battle::stringContext.strings[slot] =
      reinterpret_cast<char*>(const_cast<std::uint8_t*>(text.data()));
}

const Items::InventoryModel* LiveItemRowsHost::Inventory() {
  return inventory_ != nullptr ? inventory_ : SessionShownItems().Get();
}

std::span<std::uint8_t> LiveItemRowsHost::StringBuffer() {
  if (context_ != nullptr) {
    return context_->host.Strings();
  }
  const std::span<char> strings = SessionWorkspace().strings;
  return {Bytes(strings.data()), strings.size()};
}

void LiveItemRowsHost::DeactivateRow(int row) {
  if (context_ != nullptr) {
    ::VS::Menu::Framework::DeactivateRow(*context_, row);
    return;
  }
  DeactivateLiveRow(row);
}

MenuRow* LiveItemRowsHost::SetMenuItem(const RowPlacement& placement,
                                       TextRef text) {
  if (context_ != nullptr) {
    return &::VS::Menu::Framework::SetMenuItem(*context_, placement,
                                               TextBytes(text));
  }
  return &SetLiveMenuItemText(placement, TextBytes(text));
}

MenuRow* LiveItemRowsHost::SetMenuItemLabel(const RowPlacement& placement,
                                            std::string_view name_id) {
  const auto place = [&](Context& ctx) -> MenuRow* {
    const auto* catalog = ctx.host.TextCatalog();
    if (!catalog) {
      Refuse("item rows: no native text catalog for the item label");
      return nullptr;
    }
    return Framework::SetMenuItemLabel(ctx, placement, *catalog, name_id);
  };
  return context_ ? place(*context_) : WithLiveContext(place);
}

std::span<const std::uint8_t> LiveItemRowsHost::TextBytes(TextRef text) {
  static constexpr std::array<std::uint8_t, 1> kEmpty{Render::kTextTerminator};
  const auto tail = [&text](std::span<const std::uint8_t> table) {
    return text.offset < table.size() ? table.subspan(text.offset)
                                      : std::span<const std::uint8_t>{};
  };
  switch (text.source) {
    case TextSource::kEmpty:
      return kEmpty;
    case TextSource::kHelp:
      return tail(HelpText());
    case TextSource::kNames:
      return tail(NameText());
    case TextSource::kBuffer:
      return StringBuffer();
    case TextSource::kWeaponName: {
      const auto* inventory = Inventory();
      const auto* weapon = inventory != nullptr && text.item
                               ? inventory->Weapon(*text.item)
                               : nullptr;
      if (weapon == nullptr) {
        Refuse("item rows: no such weapon for its name");
        return {};
      }
      return {reinterpret_cast<const std::uint8_t*>(weapon->name.data()),
              weapon->name.size()};
    }
    case TextSource::kNone:
      break;
  }
  return {};
}

std::expected<DetailRowText, std::string> LiveItemRowsHost::DetailRow(
    Items::ItemHandle item) {
  const auto* inventory = Inventory();
  if (!inventory) return std::unexpected("no detail row inventory");
  if (auto valid = inventory->Check(item); !valid) {
    return std::unexpected(valid.error());
  }
  auto buffer = StringBuffer();
  ItemRowText text;
  switch (item.table) {
    case Items::InventoryTable::kWeapon:
      text = FormatInventoryWeaponRow(*this, item, buffer);
      break;
    case Items::InventoryTable::kBlade:
      text = FormatPartRow(*this, *inventory->Blade(item), buffer);
      break;
    case Items::InventoryTable::kGrip:
      text = FormatPartRow(*this, *inventory->Grip(item), buffer);
      break;
    case Items::InventoryTable::kShield:
      text = FormatInventoryShieldRow(*this, item, buffer);
      break;
    case Items::InventoryTable::kArmor:
      text = FormatInventoryArmorRow(*this, *inventory->Armor(item), buffer);
      break;
    case Items::InventoryTable::kGem:
      text = FormatPartRow(*this, *inventory->Gem(item), buffer);
      break;
    case Items::InventoryTable::kMisc:
      return std::unexpected("no equipment detail page for a stack");
  }
  const auto bytes =
      [this](const std::optional<TextRef>& ref) -> std::span<const char> {
    if (!ref || ref->source == TextSource::kEmpty) return {};
    const auto view = TextBytes(*ref);
    return {reinterpret_cast<const char*>(view.data()), view.size()};
  };
  DetailRowText result{bytes(text.name), bytes(text.description), text.row_type,
                       text.name_id, text.help_id};
  if ((result.name.empty() && result.name_id.empty()) ||
      (result.description.empty() && !result.help_id)) {
    return std::unexpected("equipment detail row has no name or description");
  }
  return result;
}

MenuRow* CreateLiveWeaponComponentRow(int row, Items::ItemHandle weapon,
                                      int slide) {
  LiveItemRowsHost host;
  return CreateWeaponComponentRow(host, row, weapon, (slide & 1) != 0);
}

MenuRow* CreateLiveShieldGemRow(int row, Items::ItemHandle shield, int slide) {
  LiveItemRowsHost host;
  return CreateShieldGemRow(host, row, shield, (slide & 1) != 0);
}

MenuRow* CreateOwnedWeaponComponentRow(Context& framework, int row,
                                       Items::ItemHandle weapon, int slide) {
  LiveItemRowsHost host(&framework);
  return CreateWeaponComponentRow(host, row, weapon, (slide & 1) != 0);
}

MenuRow* CreateOwnedShieldGemRow(Context& framework, int row,
                                 Items::ItemHandle shield, int slide) {
  LiveItemRowsHost host(&framework);
  return CreateShieldGemRow(host, row, shield, (slide & 1) != 0);
}

void FormatLiveWeaponRow(const Items::WeaponLoadout* weapon, char* menu_text[],
                         int* row_type, void* buffer) {
  FormatItemRow(FormatWeaponRow, weapon, menu_text, row_type, buffer);
}

void FormatLiveInventoryWeaponRow(Items::ItemHandle weapon, char* menu_text[],
                                  int* row_type, void* buffer,
                                  const Items::InventoryModel* inventory) {
  FormatItemRow(FormatInventoryWeaponRow, &weapon, menu_text, row_type, buffer,
                inventory);
}

void FormatLiveBladeRow(const Items::BladeItem* blade, char* menu_text[],
                        int* row_type, void* buffer,
                        const Items::InventoryModel* inventory) {
  FormatItemRow(FormatBladeRow, blade, menu_text, row_type, buffer, inventory);
}

void FormatLiveGripRow(const Items::GripItem* grip, char* menu_text[],
                       int* row_type, void* buffer,
                       const Items::InventoryModel* inventory) {
  FormatItemRow(FormatGripRow, grip, menu_text, row_type, buffer, inventory);
}

void FormatLiveShieldRow(const Items::ShieldLoadout* shield, char* menu_text[],
                         int* row_type, void* buffer) {
  FormatItemRow(FormatShieldRow, shield, menu_text, row_type, buffer);
}

void FormatLiveInventoryShieldRow(Items::ItemHandle shield, char* menu_text[],
                                  int* row_type, void* buffer,
                                  const Items::InventoryModel* inventory) {
  FormatItemRow(FormatInventoryShieldRow, &shield, menu_text, row_type, buffer,
                inventory);
}

void FormatLiveArmorRow(const Items::ArmorLoadout* armor, char* menu_text[],
                        int* row_type, void* buffer) {
  FormatItemRow(FormatArmorRow, armor, menu_text, row_type, buffer);
}

void FormatLiveInventoryArmorRow(const Items::ArmorItem* armor,
                                 char* menu_text[], int* row_type, void* buffer,
                                 const Items::InventoryModel* inventory) {
  FormatItemRow(FormatInventoryArmorRow, armor, menu_text, row_type, buffer,
                inventory);
}

void FormatLiveGemRow(const Items::GemItem* gem, char* menu_text[],
                      int* row_type, void* buffer,
                      const Items::InventoryModel* inventory) {
  FormatItemRow(FormatGemRow, gem, menu_text, row_type, buffer, inventory);
}

void FormatLiveMiscItemRow(const Items::MiscItem* misc, char* menu_text[],
                           int* row_type, void* buffer,
                           const Items::InventoryModel* inventory) {
  FormatItemRow(FormatMiscItemRow, misc, menu_text, row_type, buffer,
                inventory);
}

int LoadLiveItemText(int load) {
  LiveItemTextLoadHost host;
  return LoadItemText(itemTextLoad, host, load != 0);
}

int UnloadLiveItemTextWhenReady() {
  LiveItemTextLoadHost host;
  return UnloadItemTextWhenReady(itemTextLoad, host);
}
}  // namespace VS::Menu::Framework

// decomp: vs_mainMenu_itemHelp (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:54)
std::uint16_t* VS::Menu::Framework::itemHelp = nullptr;
// decomp: vs_mainMenu_menu12Text (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:48)
std::uint16_t* VS::Menu::Framework::menu12Text = nullptr;
