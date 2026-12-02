// Hand-maintained (tools/port/owned.csv).
// Live binding for the item rows (ItemRows.hpp): defines the item texts
// (ItemRowsLiveState.hpp) and implements the hosts over them, the item tables
// the menus show, the battle string context, the menu rows and the disc queue.
#include "Menu/Framework/ItemRowsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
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
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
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

[[nodiscard]] VS::Items::ContainerData* OpenContainer() {
  return VS::Menu::container::containerData == nullptr
             ? nullptr
             : &VS::Menu::container::containerData->items;
}

// The record a 1-based reference names in the shown table: Ashley's
// inventory's or the open container's.
template <typename Record>
[[nodiscard]] std::optional<Record> Referenced(
    std::span<const Record> inventory, std::span<const Record> container,
    int reference) {
  const ShownItems& shown = SessionShownItems();
  const VS::Items::ContainerData* open = OpenContainer();
  std::span<const Record> bound;
  if (shown.Shows(VS::Items::inventory)) {
    bound = inventory;
  } else if (open != nullptr && shown.Shows(*open)) {
    bound = container;
  } else {
    Warn(
        "item rows: the item table is neither the inventory's nor the "
        "container's");
    return std::nullopt;
  }
  const Record* record =
      Items::ReferencedSlot(bound, static_cast<std::uint32_t>(reference));
  if (record == nullptr) {
    return std::nullopt;
  }
  return *record;
}

template <typename Record, std::size_t Count>
[[nodiscard]] std::span<const Record> ContainerTable(
    std::array<Record, Count> VS::Items::ContainerData::* table) {
  VS::Items::ContainerData* container = OpenContainer();
  if (container == nullptr) {
    return {};
  }
  return container->*table;
}

// The legacy pointer a row text names, for the copied menus.
[[nodiscard]] char* LegacyText(TextRef text, void* buffer, char* weapon_name) {
  switch (text.source) {
    case TextSource::kEmpty:
      return EmptyText();
    case TextSource::kHelp:
      return reinterpret_cast<char*>(itemHelp) + text.offset;
    case TextSource::kNames:
      return reinterpret_cast<char*>(ItemNames()) + text.offset;
    case TextSource::kBuffer:
      return static_cast<char*>(buffer);
    case TextSource::kWeaponName:
      return weapon_name;
    case TextSource::kNone:
      break;
  }
  return nullptr;
}

template <typename Record>
using RowFormat = ItemRowText (*)(ItemTextHost&, const Record&,
                                  std::span<std::uint8_t>);

// Runs the typed formatter over the record and writes the texts it sets and
// the row type back in the original's shape.
template <typename Record>
void FormatRecordRow(RowFormat<Record> format, const Record* record,
                     char* menu_text[], int* row_type, void* buffer,
                     char* weapon_name) {
  LiveItemRowsHost host;
  if (record == nullptr || menu_text == nullptr || row_type == nullptr) {
    host.Refuse("item rows: a null record, text array or row type");
    return;
  }
  const std::span<std::uint8_t> bytes =
      buffer == nullptr
          ? std::span<std::uint8_t>{}
          : std::span<std::uint8_t>{Bytes(buffer), kRowDescriptionBufferBytes};
  const ItemRowText text = format(host, *record, bytes);
  if (text.name) {
    menu_text[0] = LegacyText(*text.name, buffer, weapon_name);
  }
  if (text.description) {
    menu_text[1] = LegacyText(*text.description, buffer, weapon_name);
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

char* ResolveLiveItemRowText(TextRef text, void* buffer, char* weapon_name) {
  return LegacyText(text, buffer, weapon_name);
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

std::optional<Items::WeaponLoadout> LiveItemRowsHost::InventoryWeaponLoadout(
    const Items::InventoryWeapon& weapon) {
  VS::Items::WeaponLoadout loadout{};
  if (SessionShownItems().Shows(VS::Items::inventory)) {
    Items::LoadLiveInventoryWeaponStats(&loadout, &weapon);
  } else if (VS::Items::ContainerData* container = OpenContainer()) {
    VS::Menu::container::BuildLiveWeaponStats(&loadout, &weapon, container);
  } else {
    return std::nullopt;
  }
  return loadout;
}

std::optional<Items::ShieldLoadout> LiveItemRowsHost::InventoryShieldLoadout(
    const Items::InventoryShield& shield) {
  VS::Items::ShieldLoadout loadout{};
  if (SessionShownItems().Shows(VS::Items::inventory)) {
    Items::LoadLiveInventoryShieldStats(&loadout, &shield);
  } else if (VS::Items::ContainerData* container = OpenContainer()) {
    VS::Menu::container::BuildLiveShieldStats(&loadout, &shield, container);
  } else {
    return std::nullopt;
  }
  return loadout;
}

std::optional<Items::InventoryWeapon> LiveItemRowsHost::Weapon(int reference) {
  return Referenced<VS::Items::InventoryWeapon>(
      VS::Items::inventory.weapons,
      ContainerTable(&VS::Items::ContainerData::weapons), reference);
}

std::optional<Items::InventoryBlade> LiveItemRowsHost::Blade(int reference) {
  return Referenced<VS::Items::InventoryBlade>(
      VS::Items::inventory.blades,
      ContainerTable(&VS::Items::ContainerData::blades), reference);
}

std::optional<Items::InventoryGrip> LiveItemRowsHost::Grip(int reference) {
  return Referenced<VS::Items::InventoryGrip>(
      VS::Items::inventory.grips,
      ContainerTable(&VS::Items::ContainerData::grips), reference);
}

std::optional<Items::InventoryShield> LiveItemRowsHost::Shield(int reference) {
  return Referenced<VS::Items::InventoryShield>(
      VS::Items::inventory.shields,
      ContainerTable(&VS::Items::ContainerData::shields), reference);
}

std::optional<Items::InventoryArmor> LiveItemRowsHost::Armor(int reference) {
  return Referenced<VS::Items::InventoryArmor>(
      VS::Items::inventory.armor,
      ContainerTable(&VS::Items::ContainerData::armor), reference);
}

std::optional<Items::InventoryGem> LiveItemRowsHost::Gem(int reference) {
  return Referenced<VS::Items::InventoryGem>(
      VS::Items::inventory.gems,
      ContainerTable(&VS::Items::ContainerData::gems), reference);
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
    case TextSource::kNone:
    case TextSource::kWeaponName:
      break;
  }
  return {};
}

MenuRow* CreateLiveWeaponComponentRow(int row, int weapon_index, int slide) {
  LiveItemRowsHost host;
  return CreateWeaponComponentRow(host, row, weapon_index, (slide & 1) != 0);
}

MenuRow* CreateLiveShieldGemRow(int row, int shield_index, int slide) {
  LiveItemRowsHost host;
  return CreateShieldGemRow(host, row, shield_index, (slide & 1) != 0);
}

MenuRow* CreateOwnedWeaponComponentRow(Context& framework, int row,
                                       int weapon_index, int slide) {
  LiveItemRowsHost host(&framework);
  return CreateWeaponComponentRow(host, row, weapon_index, (slide & 1) != 0);
}

MenuRow* CreateOwnedShieldGemRow(Context& framework, int row, int shield_index,
                                 int slide) {
  LiveItemRowsHost host(&framework);
  return CreateShieldGemRow(host, row, shield_index, (slide & 1) != 0);
}

void FormatLiveWeaponRow(VS::Items::WeaponLoadout* weapon, char* menu_text[],
                         int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::WeaponLoadout>(FormatWeaponRow, weapon, menu_text,
                                            row_type, buffer, nullptr);
}

void FormatLiveInventoryWeaponRow(VS::Items::InventoryWeapon* weapon,
                                  char* menu_text[], int* row_type,
                                  void* buffer) {
  FormatRecordRow<VS::Items::InventoryWeapon>(
      FormatInventoryWeaponRow, weapon, menu_text, row_type, buffer,
      weapon == nullptr ? nullptr : weapon->name.data());
}

void FormatLiveBladeRow(VS::Items::InventoryBlade* blade, char* menu_text[],
                        int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::InventoryBlade>(FormatBladeRow, blade, menu_text,
                                             row_type, buffer, nullptr);
}

void FormatLiveGripRow(VS::Items::InventoryGrip* grip, char* menu_text[],
                       int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::InventoryGrip>(FormatGripRow, grip, menu_text,
                                            row_type, buffer, nullptr);
}

void FormatLiveShieldRow(VS::Items::ShieldLoadout* shield, char* menu_text[],
                         int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::ShieldLoadout>(FormatShieldRow, shield, menu_text,
                                            row_type, buffer, nullptr);
}

void FormatLiveInventoryShieldRow(VS::Items::InventoryShield* shield,
                                  char* menu_text[], int* row_type,
                                  void* buffer) {
  FormatRecordRow<VS::Items::InventoryShield>(
      FormatInventoryShieldRow, shield, menu_text, row_type, buffer, nullptr);
}

void FormatLiveArmorRow(VS::Items::ArmorLoadout* armor, char* menu_text[],
                        int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::ArmorLoadout>(FormatArmorRow, armor, menu_text,
                                           row_type, buffer, nullptr);
}

void FormatLiveInventoryArmorRow(VS::Items::InventoryArmor* armor,
                                 char* menu_text[], int* row_type,
                                 void* buffer) {
  FormatRecordRow<VS::Items::InventoryArmor>(
      FormatInventoryArmorRow, armor, menu_text, row_type, buffer, nullptr);
}

void FormatLiveGemRow(VS::Items::InventoryGem* gem, char* menu_text[],
                      int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::InventoryGem>(FormatGemRow, gem, menu_text,
                                           row_type, buffer, nullptr);
}

void FormatLiveMiscItemRow(VS::Items::InventoryMisc* misc, char* menu_text[],
                           int* row_type, void* buffer) {
  FormatRecordRow<VS::Items::InventoryMisc>(FormatMiscItemRow, misc, menu_text,
                                            row_type, buffer, nullptr);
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
