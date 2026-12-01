#include "Menu/MagicMenusLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Magic.hpp"
#include "Menu/MagicCostsLive.hpp"
#include "Menu/MagicMenus.hpp"
#include "Menu/MagicTerminal.hpp"
#include "Menu/MagicTerminalLive.hpp"
#include "Menu/Sounds.hpp"
#include "Render/Text/CompactFont.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/StateFlags.hpp"

namespace battle_menu_strings = VS::Content::text::battle_prg::menu_strings;

namespace VS::Menu::Magic {
namespace {
constexpr std::uint64_t kLogFirst = 16;
constexpr std::uint64_t kLogInterval = 1024;
constexpr std::size_t kRankSelection = 12;
constexpr std::size_t kRankCount = 13;
constexpr std::size_t kRankScroll = 14;
constexpr std::size_t kBlinkSteps = 16;
constexpr std::size_t kRowStorageBytes = Framework::kItemDescriptionBytes;
constexpr int kTitleFirstRow = 10;
constexpr int kTitleX = 320;
constexpr int kTitleY = 34;
constexpr int kTitleBackgroundWidth = 8;
ScreenState legacyScreenState{};
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kLogFirst || refusals % kLogInterval == 0) {
    VS::Core::LogWarn("menu.magic", "{} (refusal {})", reason, refusals);
  }
}

char StorageByte(std::uint8_t value) { return std::bit_cast<char>(value); }

std::optional<std::span<const std::uint8_t>> Terminated(
    std::span<const std::uint8_t> bytes) {
  const auto end = std::ranges::find(bytes, std::uint8_t{0});
  if (end == bytes.end()) {
    return std::nullopt;
  }
  return bytes.first(static_cast<std::size_t>(end - bytes.begin()) + 1);
}

std::optional<std::span<const std::uint8_t>> TableText(
    std::span<const std::uint16_t> table, std::size_t offset) {
  if (offset >= table.size()) {
    return std::nullopt;
  }
  const auto tail = table.subspan(offset);
  return Terminated(
      {reinterpret_cast<const std::uint8_t*>(tail.data()), tail.size_bytes()});
}

class LiveHost final : public MenuHost {
 public:
  explicit LiveHost(Framework::Context* context = nullptr)
      : context_(context) {}

  void Refuse(std::string_view reason) override { Magic::Refuse(reason); }
  std::span<const std::uint16_t> MagicStrings() override {
    return magicStrings;
  }
  std::span<const std::uint8_t> SpellIds(School school) override {
    switch (school) {
      case School::kWarlock:
        return warlockSpellIds;
      case School::kShaman:
        return shamanSpellIds;
      case School::kSorcerer:
        return sorcererSpellIds;
      case School::kEnchanter:
        return enchanterSpellIds;
    }
    return {};
  }
  std::optional<bool> SpellUnlocked(int action) override {
    if (!ValidAction(action)) {
      return std::nullopt;
    }
    return VS::Battle::actionDefinitions[action].unlocked != 0;
  }
  std::optional<std::uint32_t> SpellRestrictions(int action) override {
    if (!ValidAction(action) || VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      return std::nullopt;
    }
    return static_cast<std::uint32_t>(
        VS::Battle::LiveActorActionRestrictionFlags(0, action));
  }
  std::uint32_t ActionRestrictions() override {
    return static_cast<std::uint32_t>(
        context_ != nullptr ? context_->state.action_restrictions
                            : VS::Menu::Framework::actionRestrictions);
  }
  std::uint8_t ShortcutInvoked() override {
    return context_ != nullptr ? context_->state.shortcut_invoked
                               : static_cast<std::uint8_t>(
                                     VS::Menu::Framework::shortcutInvoked);
  }
  bool RowsIdle() override {
    return context_ != nullptr ? Framework::AreMenuRowsIdle(*context_)
                               : Framework::AreLiveMenuRowsIdle() != 0;
  }
  int SelectedRow() override {
    return context_ != nullptr ? Framework::GetSelectedRow(*context_)
                               : Framework::LiveSelectedRow();
  }
  int HighlightedRow() override {
    return context_ != nullptr ? Framework::HighlightedRow(*context_)
                               : Framework::LiveHighlightedRow();
  }
  std::uint8_t CursorMemory() override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemory(std::uint8_t value) override {
    VS::Input::settings.cursor_memory = StorageByte(value);
  }
  bool CreateRows(int style, std::span<const SpellRow> rows) override {
    if (rows.size() > AvailableSpellList::kCapacity) {
      Refuse("Magic rows exceed the native row capacity");
      return false;
    }
    std::array<char*, AvailableSpellList::kCapacity * 2> pointers{};
    std::array<Framework::RowText, AvailableSpellList::kCapacity> texts{};
    std::array<std::int32_t, AvailableSpellList::kCapacity> types{};
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto name = Resolve(rows[i].name);
      const auto description = Resolve(rows[i].description);
      if (!name || !description) {
        Refuse("Magic row text is out of bounds or unterminated");
        return false;
      }
      if (context_ != nullptr) {
        texts[i] = {.name = *name, .description = *description};
      } else {
        CopyRowText(*name, row_text_[i * 2]);
        CopyRowText(*description, row_text_[i * 2 + 1]);
        pointers[i * 2] = row_text_[i * 2].data();
        pointers[i * 2 + 1] = row_text_[i * 2 + 1].data();
      }
      types[i] = rows[i].type;
    }
    if (context_ != nullptr) {
      Framework::CreateMenuRows(*context_, static_cast<int>(rows.size()), style,
                                std::span(texts).first(rows.size()),
                                std::span(types).first(rows.size()));
    } else {
      // The framework synchronously copies row text into its owned item rows.
      Framework::CreateLiveMenuRows(static_cast<int>(rows.size()), style,
                                    pointers.data(), types.data());
    }
    return true;
  }
  void FlyOutRows(int row, int offset) override {
    if (context_ != nullptr) {
      Framework::FlyOutRowsAndHoistSelection(*context_, row, offset);
    } else {
      Framework::FlyOutLiveRowsAndHoistSelection(row, offset);
    }
  }
  void FlyOutRow(int row) override {
    if (context_ != nullptr) {
      Framework::FlyOutRowRight(*context_, row);
    } else {
      Framework::FlyOutLiveRowRight(row);
    }
  }
  void DisplayCost(bool enabled) override {
    if (context_ != nullptr) {
      context_->state.main_menu.display_action_cost =
          static_cast<std::uint8_t>(enabled);
    } else {
      VS::Menu::Framework::displayActionCost = enabled ? 1 : 0;
    }
  }
  bool SpellCost(int action) override {
    const auto id = action < 0 ? -static_cast<std::int64_t>(action) : action;
    if (id >= static_cast<std::int64_t>(
                  std::size(VS::Battle::actionDefinitions)) ||
        VS::Battle::characterState == nullptr ||
        VS::Battle::characterState->stats == nullptr) {
      Refuse("Magic MP cost action or player is unavailable");
      return false;
    }
    if (context_ != nullptr) {
      SetSpellMpCostInContext(action, *context_);
    } else {
      SetSpellMpCostLive(action);
    }
    return true;
  }
  void ClearRows(int except) override {
    if (context_ != nullptr) {
      Framework::ClearMenuExcept(*context_, except);
    } else {
      Framework::ClearLiveMenuExcept(except);
    }
  }
  void DismissInformation() override {
    if (context_ != nullptr) {
      Framework::DismissInformationBox(*context_);
    } else {
      Framework::DismissLiveInformationBox();
    }
  }
  void InitializeInformation() override {
    if (context_ != nullptr) {
      Framework::InitializeInformationBox(*context_);
    } else {
      Framework::InitializeLiveInformationBox();
    }
  }
  void SetCommand(Framework::MenuCommand command) override {
    if (context_ != nullptr) {
      Framework::SetCommandLabel(*context_, command);
    } else {
      Framework::SetLiveCommandLabel(command);
    }
  }
  RankCursor ReadRankCursor() override {
    const auto memory = context_ != nullptr ? context_->host.MenuMemory()
                                            : Framework::LiveMenuCursorMemory();
    return {memory[kRankSelection], memory[kRankCount], memory[kRankScroll]};
  }
  void SetRankCount(std::uint8_t count) override {
    const auto memory = context_ != nullptr ? context_->host.MenuMemory()
                                            : Framework::LiveMenuCursorMemory();
    memory[kRankCount] = count;
  }
  void SetRankSelection(std::uint8_t selected) override {
    const auto memory = context_ != nullptr ? context_->host.MenuMemory()
                                            : Framework::LiveMenuCursorMemory();
    memory[kRankSelection] = selected;
  }
  RankInput ReadRankInput() override {
    const auto input =
        context_ != nullptr
            ? context_->host.Input()
            : Framework::Buttons{
                  .pressed =
                      static_cast<std::uint32_t>(VS::Input::buttonsPressed),
                  .repeat =
                      static_cast<std::uint32_t>(VS::Input::buttonRepeat)};
    const auto pressed = input.pressed;
    const auto repeat = input.repeat;
    return {.quit = (pressed & VS::Input::Triangle) != 0,
            .back = (pressed & VS::Input::Cross) != 0,
            .confirm = (pressed & VS::Input::Circle) != 0,
            .right = (repeat & VS::Input::Right) != 0,
            .left = (repeat & VS::Input::Left) != 0};
  }
  void PlaySound(MenuSound sound) override {
    if (context_ != nullptr) {
      switch (sound) {
        case MenuSound::kLeave:
          context_->host.PlaySound(Framework::MenuSound::kLeave);
          break;
        case MenuSound::kSelect:
          context_->host.PlaySound(Framework::MenuSound::kSelect);
          break;
        case MenuSound::kInvalid:
          context_->host.PlaySound(Framework::MenuSound::kInvalid);
          break;
        case MenuSound::kChange:
          context_->host.PlaySound(Framework::MenuSound::kChange);
          break;
      }
      return;
    }
    switch (sound) {
      case MenuSound::kLeave:
        PlayLeaveSound();
        break;
      case MenuSound::kSelect:
        PlaySelectSound();
        break;
      case MenuSound::kInvalid:
        PlayInvalidSound();
        break;
      case MenuSound::kChange:
        PlayChangeSound();
        break;
    }
  }
  std::optional<RankTarget> RankDrawing() override {
    const auto brightness =
        context_ != nullptr
            ? context_->tables.cursor_brightness
            : Bytes(VS::Menu::Framework::cursorBrightnessAnimation);
    if (brightness.size() < kBlinkSteps) {
      return std::nullopt;
    }
    Render::PacketQueue* text_queue = nullptr;
    Render::PacketQueue* icon_queue = nullptr;
    if (context_ != nullptr) {
      text_queue = &context_->host.Queue(
          {.base = Framework::LayerBase::kOverlay, .slot = 0});
      icon_queue = &context_->host.Queue(
          {.base = Framework::LayerBase::kScene, .slot = -1});
    } else {
      auto* text =
          Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0);
      auto* icons =
          Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, -1);
      if (text == nullptr || icons == nullptr) {
        return std::nullopt;
      }
      text_queue_ = Render::LivePacketQueue(text);
      icon_queue_ = Render::LivePacketQueue(icons);
      text_queue = &text_queue_;
      icon_queue = &icon_queue_;
    }
    return RankTarget{*text_queue,
                      *icon_queue,
                      {.widths = VS::Render::compactGlyphWidths,
                       .left_trim = VS::Render::compactGlyphLeftTrim,
                       .indices = VS::Render::compactGlyphIndices},
                      brightness.first(kBlinkSteps)};
  }
  bool SchoolUnlocked(School school) override {
    return VS::Battle::LiveHasUnlockedSpellClass(static_cast<int>(school)) != 0;
  }
  std::uint8_t TeleportAvailability() override {
    return static_cast<std::uint8_t>(VS::State::stateFlags.teleportation_state);
  }
  std::span<const std::uint8_t> SavePointStates() override {
    return Bytes(VS::State::stateFlags.save_point_states);
  }
  bool AtSavePoint() override {
    return VS::Field::CurrentSavePointIdEntry() != 0;
  }
  bool SetSchoolTitle(School school, TextRef text, int width) override {
    const auto index = static_cast<std::size_t>(school);
    const auto bytes = Resolve(text);
    if (index >= kSchoolCount || !bytes) {
      Refuse("Magic school title is invalid or unterminated");
      return false;
    }
    const Framework::RowPlacement placement{
        .row = static_cast<int>(index) + kTitleFirstRow,
        .x = kTitleX,
        .y = kTitleY,
        .w = width,
        .background_width = kTitleBackgroundWidth};
    auto& row = context_ != nullptr
                    ? Framework::SetMenuItem(*context_, placement, *bytes)
                    : Framework::SetLiveMenuItemText(placement, *bytes);
    row.selected = 1;
    return true;
  }
  bool CreateHeader() override {
    constexpr auto kHeader = battle_menu_strings::index::kMagic;
    if (!TableText(VS::Menu::menuStrings, VS::Menu::menuStrings[kHeader])) {
      Refuse("Magic header text is invalid or unterminated");
      return false;
    }
    if (context_ != nullptr) {
      CreateHeaderInContext(*context_);
    } else {
      CreateHeaderLive();
    }
    return true;
  }
  std::optional<int> RunSchool(School school, unsigned int init,
                               SpellMenuState& state) override {
    switch (school) {
      case School::kWarlock:
        return UpdateWarlockMenu(init, state, *this);
      case School::kShaman:
        return UpdateShamanMenu(init, state, *this);
      case School::kSorcerer:
        return UpdateSorcererMenu(init, state, *this);
      case School::kEnchanter:
        return UpdateEnchanterMenu(init, state, *this);
    }
    Refuse("Magic school dispatch is invalid");
    return std::nullopt;
  }
  int RunTeleport(int init, TeleportMenuState& state) override {
    return context_ != nullptr
               ? UpdateTeleportMenuInContext(init, state, *context_)
               : UpdateOwnedTeleportMenuLive(init, state);
  }
  void SetActionSelection(std::int32_t action) override {
    if (context_ != nullptr) {
      context_->state.action_selection.execute_ability = action;
    } else {
      VS::Menu::Framework::actionSelection.execute_ability = action;
    }
  }
  void SetAbilityType(std::uint8_t type) override {
    if (context_ != nullptr) {
      context_->state.control.execute_ability_type = type;
    } else {
      VS::Menu::Framework::menuState.control.execute_ability_type = type;
    }
  }
  void SetSelectionKind(std::int16_t kind) override {
    if (context_ != nullptr) {
      context_->state.action_selection.selection_kind = kind;
    } else {
      VS::Menu::Framework::actionSelection.selection_kind = kind;
    }
  }
  std::uint8_t CurrentMenu() override {
    return context_ != nullptr
               ? context_->state.control.current_menu
               : VS::Menu::Framework::menuState.control.current_menu;
  }
  void SetCurrentMenu(std::uint8_t menu) override {
    if (context_ != nullptr) {
      context_->state.control.current_menu = menu;
    } else {
      VS::Menu::Framework::menuState.control.current_menu = menu;
    }
  }
  void SetReturnMenu(std::uint8_t menu) override {
    if (context_ != nullptr) {
      context_->state.control.return_state = menu;
    } else {
      VS::Menu::Framework::menuState.control.return_state = menu;
    }
  }

 private:
  Framework::Context* context_;

  template <typename Byte, std::size_t N>
  static std::span<const std::uint8_t> Bytes(const Byte (&bytes)[N]) {
    static_assert(sizeof(Byte) == 1);
    return {reinterpret_cast<const std::uint8_t*>(bytes), N};
  }
  template <typename Byte, std::size_t N>
  static std::span<const std::uint8_t> Bytes(const std::array<Byte, N>& bytes) {
    static_assert(sizeof(Byte) == 1);
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()), N};
  }
  static bool ValidAction(int action) {
    return action >= 0 && static_cast<std::size_t>(action) <
                              std::size(VS::Battle::actionDefinitions);
  }
  std::optional<std::span<const std::uint8_t>> Resolve(TextRef text) {
    switch (text.table) {
      case TextTable::kMagic:
        return TableText(magicStrings, text.index);
      case TextTable::kTeleport:
        return TableText(teleportationStrings, text.index);
      case TextTable::kActionName:
        if (ValidAction(text.index)) {
          return Terminated(
              Bytes(VS::Battle::actionDefinitions[text.index].name));
        }
        break;
    }
    return std::nullopt;
  }
  static void CopyRowText(std::span<const std::uint8_t> source,
                          std::array<char, kRowStorageBytes>& destination) {
    destination.fill(0);
    std::copy_n(source.begin(), std::min(source.size(), destination.size()),
                destination.begin());
  }

  std::array<std::array<char, kRowStorageBytes>,
             AvailableSpellList::kCapacity * 2>
      row_text_{};
  Render::LivePacketQueue text_queue_{nullptr};
  Render::LivePacketQueue icon_queue_{nullptr};
};

int RunLiveSchool(School school, unsigned int init) {
  LiveHost host;
  const auto index = static_cast<std::size_t>(school);
  const auto result =
      host.RunSchool(school, init, legacyScreenState.schools[index]);
  // The legacy ABI has no error result. Refusals have already been reported;
  // hold the menu pending rather than returning a success or cancel action.
  return result ? *result : 0;
}
}  // namespace

// decomp: warlockMagicMenu (src/MENU/MENU0.PRG/84.c:177; was
// _warlockMagicMenu).
int UpdateWarlockMenuLive(unsigned int init_shortcut_invoked) {
  return RunLiveSchool(School::kWarlock, init_shortcut_invoked);
}
// decomp: shamanMagicMenu (src/MENU/MENU0.PRG/84.c:525; was _shamanMagicMenu).
int UpdateShamanMenuLive(unsigned int init_shortcut_invoked) {
  return RunLiveSchool(School::kShaman, init_shortcut_invoked);
}
// decomp: sorcererMagicMenu (src/MENU/MENU0.PRG/84.c:628; was
// _sorcererMagicMenu).
int UpdateSorcererMenuLive(unsigned int init_shortcut_invoked) {
  return RunLiveSchool(School::kSorcerer, init_shortcut_invoked);
}
// decomp: enchanterMagicMenu (src/MENU/MENU0.PRG/84.c:729; was
// _enchanterMagicMenu).
int UpdateEnchanterMenuLive(unsigned int init_shortcut_invoked) {
  return RunLiveSchool(School::kEnchanter, init_shortcut_invoked);
}
// decomp: vs_menu0_exec (src/MENU/MENU0.PRG/15AC.c:166).
int UpdateLive(std::uint8_t* state) {
  if (state == nullptr) {
    Refuse("Magic terminal state pointer is null");
    return 0;
  }
  legacyScreenState.step = *state;
  LiveHost host;
  const auto result = Update(legacyScreenState, host);
  *state = legacyScreenState.step;
  return result ? *result : 0;
}

int UpdateOwnedScreen(ScreenState& state, Framework::Context& context) {
  LiveHost host(&context);
  const auto result = Update(state, host);
  return result ? *result : 0;
}

void ResetMagicMenusLiveState() { legacyScreenState = {}; }
std::uint64_t RefusedMagicMenuCount() { return refusals; }
}  // namespace VS::Menu::Magic
