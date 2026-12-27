// Hand-maintained (tools/port/owned.csv).
#include "Menu/Framework/ItemRowsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Content/DataStore.hpp"
#include "Core/Log.hpp"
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

namespace VS::Menu::Framework {
namespace {
// Lists first appeared two updates after opening. Preserve that animation
// boundary independently of catalog availability and the number of polls.
constexpr int kEntranceFrames = 2;
// decomp: vs_mainMenu_weaponHands' module image values
// (src/MENU/MAINMENU.PRG/2D10.c:157).
constexpr WeaponHandTable kInitialWeaponHands{
    0, 0, 1, 0, 1, 0, 1, 1, 1, 0,
};

struct ItemTextProgramState {
  static constexpr ProgramSet kPrograms{MenuProgram::kMainMenu};
  // decomp: vs_mainMenu_itemNames (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/2D10.h:235): the module image value is null.
  ItemTextLoadState text;
  int entrance_frames = 0;
  // decomp: vs_mainMenu_weaponHands (MENU/MAINMENU.PRG
  // src/MENU/MAINMENU.PRG/2D10.c:131)
  WeaponHandTable weapon_hands = kInitialWeaponHands;
};

void Warn(std::string_view what) {
  VS::Core::LogWarn("menu.framework", "{}", what);
}

[[nodiscard]] std::uint8_t* Bytes(void* block) {
  return static_cast<std::uint8_t*>(block);
}

}  // namespace

WeaponHandTable& BladeCategoryHands() {
  return ProgramState<ItemTextProgramState>().weapon_hands;
}

void LiveItemRowsHost::Refuse(std::string_view what) { Warn(what); }

std::span<const std::uint8_t> LiveItemRowsHost::WeaponHands() {
  return BladeCategoryHands();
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
  switch (text.source) {
    case TextSource::kEmpty:
      return kEmpty;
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
  DetailRowText result{bytes(text.name), bytes(text.description),
                       text.row_type,    text.name_id,
                       text.help_id,     text.DetailLine()};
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

bool LiveItemTextBound() {
  return ProgramState<ItemTextProgramState>().text.owner != nullptr;
}

bool LiveItemTextReady() {
  return ProgramState<ItemTextProgramState>().text.Ready(
      Content::DataStore::Get());
}

void AdvanceItemMenuEntrance() {
  auto& frames = ProgramState<ItemTextProgramState>().entrance_frames;
  if (frames > 0) --frames;
}

int LoadLiveItemText(int load) {
  auto& program = ProgramState<ItemTextProgramState>();
  auto& state = program.text;
  if (load != 0) {
    program.entrance_frames = 0;
    if (auto loaded = LoadItemText(state, Content::DataStore::Get()); !loaded) {
      Warn(loaded.error());
      return 0;
    }
    program.entrance_frames = kEntranceFrames;
    return 1;
  } else if (!LiveItemTextReady()) {
    Warn("item text: missing or expired catalog owner");
    return 0;
  }
  return program.entrance_frames == 0;
}

int UnloadLiveItemTextWhenReady() {
  auto& program = ProgramState<ItemTextProgramState>();
  program.entrance_frames = 0;
  UnloadItemTextWhenReady(program.text);
  return !program.text.owner;
}
}  // namespace VS::Menu::Framework

// decomp: vs_mainMenu_itemHelp (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:54)
// No shared byte table survives the menu session.
// decomp: vs_mainMenu_menu12Text (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:48)
// The Setup screen uses the shared text catalog.
