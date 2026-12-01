// Hand-maintained (tools/port/owned.csv).
#include "Menu/MagicCostsLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Field/RoomStateLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Magic.hpp"
#include "Menu/MagicCosts.hpp"
#include "State/StateFlags.hpp"

namespace battle_menu_strings = VS::Content::text::battle_prg::menu_strings;
namespace menu0_teleportation = VS::Content::text::menu0_prg::teleportation;

namespace VS::Menu::Magic {
namespace {
constexpr std::size_t kTeleportCursorRow = 22;
constexpr std::size_t kTeleportCursorScroll = 23;
constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
TeleportMenuState legacyTeleportState{};
std::uint32_t refusals = 0;

char ToStorageChar(std::uint8_t value) { return std::bit_cast<char>(value); }

std::optional<std::span<const std::uint8_t>> NullTerminated(
    std::span<const std::uint16_t> strings, std::size_t offset) {
  if (offset >= strings.size()) {
    return std::nullopt;
  }
  const std::span<const std::uint8_t> bytes(
      reinterpret_cast<const std::uint8_t*>(strings.data() + offset),
      (strings.size() - offset) * sizeof(strings[0]));
  const auto terminator = std::ranges::find(bytes, std::uint8_t{0});
  if (terminator == bytes.end()) {
    return std::nullopt;
  }
  return bytes.first(static_cast<std::size_t>(terminator - bytes.begin()) + 1);
}

class LiveHost final : public Host {
 public:
  explicit LiveHost(Framework::Context* context = nullptr)
      : context_(context) {}

  void Refuse(std::string_view reason) override {
    ++refusals;
    if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
      VS::Core::LogWarn("menu.magic", "{} (refusal {})", reason, refusals);
    }
  }

  std::optional<std::uint8_t> ActionCost(int action_id) override {
    if (ValidAction(action_id)) {
      return VS::Battle::actionDefinitions[action_id].cost;
    }
    return std::nullopt;
  }
  std::optional<std::uint32_t> ActionRestrictionFlags(int action_id) override {
    if (ValidAction(action_id) && VS::Battle::characterState != nullptr) {
      // The spell's restriction bits for the player (actor slot 0).
      return static_cast<std::uint32_t>(
          VS::Battle::LiveActorActionRestrictionFlags(0, action_id));
    }
    return std::nullopt;
  }
  void SetActionCostText(int index, std::string_view text, int x,
                         int disabled) override {
    const std::string terminated(text);
    if (context_ != nullptr) {
      const auto bytes =
          std::span(reinterpret_cast<const std::uint8_t*>(terminated.c_str()),
                    terminated.size() + 1);
      Framework::SetActionCostText(*context_, index, bytes, x, disabled);
    } else {
      Framework::SetLiveActionCostText(index, terminated.c_str(), x, disabled);
    }
  }

  int CurrentRoomId() override { return VS::Field::LiveCurrentRoomId(); }
  const SavePointTable& SavePoints() override { return OriginalSavePoints(); }
  std::span<const std::uint8_t> SavePointStates() override {
    return {reinterpret_cast<const std::uint8_t*>(
                VS::State::stateFlags.save_point_states),
            std::size(VS::State::stateFlags.save_point_states)};
  }
  std::optional<std::int16_t> CurrentMp() override {
    if (VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      return std::nullopt;
    }
    return VS::Battle::characterState->stats->current_mp;
  }
  std::span<const std::uint16_t> TeleportationStrings() override {
    return teleportationStrings;
  }
  std::uint16_t LocationsIndex() const override {
    return menu0_teleportation::index::kLocations;
  }
  std::uint16_t DisabledDescriptionOffset() const override {
    return menu0_teleportation::offset::kTeleportationDisabled;
  }

  void FlyOutRowsAndHoistSelection(int row, int offset) override {
    if (context_ != nullptr) {
      Framework::FlyOutRowsAndHoistSelection(*context_, row, offset);
    } else {
      Framework::FlyOutLiveRowsAndHoistSelection(row, offset);
    }
  }
  bool RowsIdle() override {
    return context_ != nullptr ? Framework::AreMenuRowsIdle(*context_)
                               : Framework::AreLiveMenuRowsIdle() != 0;
  }
  std::uint32_t ActionRestrictions() override {
    return static_cast<std::uint32_t>(
        context_ != nullptr ? context_->state.action_restrictions
                            : VS::Menu::Framework::actionRestrictions);
  }
  void SetTeleportCursorMemory(std::uint8_t row, std::uint8_t scroll) override {
    const auto memory = context_ != nullptr ? context_->host.MenuMemory()
                                            : Framework::LiveMenuCursorMemory();
    memory[kTeleportCursorRow] = row;
    memory[kTeleportCursorScroll] = scroll;
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t value) override {
    VS::Input::settings.cursor_memory = ToStorageChar(value);
  }
  void CreateRows(int row_info, std::span<const TeleportRow> rows) override {
    if (rows.size() > kSavePointCount) {
      Refuse("Magic teleport row count exceeds the live row buffer");
      return;
    }
    std::array<char*, kSavePointCount * 2> strings{};
    std::array<Framework::RowText, kSavePointCount> row_texts{};
    std::array<int, kSavePointCount> types{};
    const std::span<const std::uint16_t> table = TeleportationStrings();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto name = NullTerminated(table, rows[i].name_offset);
      const auto description =
          NullTerminated(table, rows[i].description_offset);
      if (!name || !description) {
        Refuse("Magic teleport row text is unavailable or unterminated");
        return;
      }
      if (context_ != nullptr) {
        row_texts[i] = {.name = *name, .description = *description};
      } else {
        strings[i * 2] =
            reinterpret_cast<char*>(const_cast<std::uint8_t*>(name->data()));
        strings[(i * 2) + 1] = reinterpret_cast<char*>(
            const_cast<std::uint8_t*>(description->data()));
      }
      types[i] = rows[i].type;
    }
    if (context_ != nullptr) {
      Framework::CreateMenuRows(*context_, static_cast<int>(rows.size()),
                                row_info,
                                std::span(row_texts).first(rows.size()),
                                std::span(types).first(rows.size()));
    } else {
      Framework::CreateLiveMenuRows(static_cast<int>(rows.size()), row_info,
                                    strings.data(), types.data());
    }
  }
  int SelectedRow() override {
    return context_ != nullptr ? Framework::GetSelectedRow(*context_)
                               : Framework::LiveSelectedRow();
  }
  int HighlightedRow() override {
    return context_ != nullptr ? Framework::HighlightedRow(*context_)
                               : Framework::LiveHighlightedRow();
  }
  void SetDisplayActionCost(int enabled) override {
    if (context_ != nullptr) {
      context_->state.main_menu.display_action_cost =
          static_cast<std::uint8_t>(enabled);
    } else {
      VS::Menu::Framework::displayActionCost = static_cast<char>(enabled);
    }
  }
  void ClearRowsExcept(int row) override {
    if (context_ != nullptr) {
      Framework::ClearMenuExcept(*context_, row);
    } else {
      Framework::ClearLiveMenuExcept(row);
    }
  }
  void DismissInformationBox() override {
    if (context_ != nullptr) {
      Framework::DismissInformationBox(*context_);
    } else {
      Framework::DismissLiveInformationBox();
    }
  }
  void SetCommandLabel(Framework::MenuCommand command) override {
    if (context_ != nullptr) {
      Framework::SetCommandLabel(*context_, command);
    } else {
      Framework::SetLiveCommandLabel(command);
    }
  }

  std::span<const std::uint16_t> BattleMenuStrings() override {
    return VS::Menu::menuStrings;
  }
  std::uint16_t MagicHeaderIndex() const override {
    return battle_menu_strings::index::kMagic;
  }
  void SetMenuItem(const MenuItem& item) override {
    const auto text = NullTerminated(VS::Menu::menuStrings, item.text_offset);
    if (!text) {
      Refuse("Magic header text is unavailable or unterminated");
      return;
    }
    const Framework::RowPlacement placement{
        .row = item.row,
        .x = item.x,
        .y = item.y,
        .w = item.width,
        .background_width = item.background_width};
    Framework::MenuRow& row =
        context_ != nullptr
            ? Framework::SetMenuItem(*context_, placement, *text)
            : Framework::SetLiveMenuItemText(placement, *text);
    row.state = static_cast<Framework::RowState>(item.state);
    row.target0 = item.target_position;
    row.selected = item.selected;
  }
  void InitializeInformationBox() override {
    if (context_ != nullptr) {
      Framework::InitializeInformationBox(*context_);
    } else {
      Framework::InitializeLiveInformationBox();
    }
  }

 private:
  Framework::Context* context_;

  static bool ValidAction(int action_id) {
    return action_id >= 0 && static_cast<std::size_t>(action_id) < kActionCount;
  }
};
}  // namespace

// decomp: MENU0.PRG teleportMenu (src/MENU/MENU0.PRG/15AC.c:23; was
// _teleportMenu).
int UpdateTeleportMenuLive(int init) {
  return UpdateOwnedTeleportMenuLive(init, legacyTeleportState);
}

int UpdateOwnedTeleportMenuLive(int init, TeleportMenuState& state) {
  LiveHost host;
  const TeleportMenuResult result = UpdateTeleportMenu(init, state, host);
  if (result.destination) {
    return PackTeleportDestination(*result.destination);
  }
  return result.selection;
}

int UpdateTeleportMenuInContext(int init, TeleportMenuState& state,
                                Framework::Context& context) {
  LiveHost host(&context);
  const TeleportMenuResult result = UpdateTeleportMenu(init, state, host);
  if (result.destination) {
    return PackTeleportDestination(*result.destination);
  }
  return result.selection;
}

// decomp: MENU0.PRG setMenuHeader (src/MENU/MENU0.PRG/15AC.c:148; was
// _setMenuHeader).
void CreateHeaderLive() {
  LiveHost host;
  CreateHeader(host);
}

void CreateHeaderInContext(Framework::Context& context) {
  LiveHost host(&context);
  CreateHeader(host);
}

// decomp: MENU0.PRG setMPCost (src/MENU/MENU0.PRG/84.c:23; was _setMPCost).
void SetSpellMpCostLive(int id) {
  LiveHost host;
  SetSpellMpCost(id, host);
}

void SetSpellMpCostInContext(int id, Framework::Context& context) {
  LiveHost host(&context);
  SetSpellMpCost(id, host);
}

// decomp: MENU0.PRG setMPCostDirect (src/MENU/MENU0.PRG/84.c:69; was
// _setMPCostDirect).
void SetTeleportMpCostLive(int cost_decimal, int disabled) {
  LiveHost host;
  SetTeleportMpCost(cost_decimal, disabled, host);
}

// decomp: MENU0.PRG getTeleportCost (src/MENU/MENU0.PRG/84.c:128; was
// _getTeleportCost).
int TeleportMpCostLive(int target_save_point) {
  LiveHost host;
  const std::optional<int> cost = TeleportMpCost(
      target_save_point, host.CurrentRoomId(), host.SavePoints());
  if (!cost) {
    host.Refuse("Magic teleport cost target exceeds the save-point table");
    return 0;
  }
  return *cost;
}

void ResetTeleportMenuLiveState() { legacyTeleportState = {}; }
}  // namespace VS::Menu::Magic
