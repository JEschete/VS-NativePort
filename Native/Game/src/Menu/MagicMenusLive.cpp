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
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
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
constexpr std::int16_t kTeleportSelectionKind = 10;
constexpr std::size_t kBlinkSteps = 16;
constexpr int kTitleFirstRow = 10;
constexpr int kTitleX = 320;
constexpr int kTitleY = 34;
constexpr int kTitleBackgroundWidth = 8;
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
  explicit LiveHost(Framework::Context& context) : context_(context) {}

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
    return VS::Battle::LiveActionUnlocked(action);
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
    return static_cast<std::uint32_t>(context_.state.action_restrictions);
  }
  std::uint8_t ShortcutInvoked() override {
    return context_.state.shortcut_invoked;
  }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(context_); }
  int SelectedRow() override { return Framework::GetSelectedRow(context_); }
  int HighlightedRow() override { return Framework::HighlightedRow(context_); }
  std::uint8_t CursorMemory() override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemory(std::uint8_t value) override {
    VS::Input::LiveSettings().cursor_memory = StorageByte(value);
  }
  bool CreateRows(int style, std::span<const SpellRow> rows) override {
    if (rows.size() > AvailableSpellList::kCapacity) {
      Refuse("Magic rows exceed the native row capacity");
      return false;
    }
    std::array<Framework::RowText, AvailableSpellList::kCapacity> texts{};
    std::array<std::int32_t, AvailableSpellList::kCapacity> types{};
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto name = Resolve(rows[i].name);
      const auto description = Resolve(rows[i].description);
      if (!name || !description) {
        Refuse("Magic row text is out of bounds or unterminated");
        return false;
      }
      texts[i] = {.name = *name, .description = *description};
      types[i] = rows[i].type;
    }
    Framework::CreateMenuRows(context_, static_cast<int>(rows.size()), style,
                              std::span(texts).first(rows.size()),
                              std::span(types).first(rows.size()));
    return true;
  }
  void FlyOutRows(int row, int offset) override {
    Framework::FlyOutRowsAndHoistSelection(context_, row, offset);
  }
  void FlyOutRow(int row) override { Framework::FlyOutRowRight(context_, row); }
  void DisplayCost(bool enabled) override {
    context_.state.main_menu.display_action_cost =
        static_cast<std::uint8_t>(enabled);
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
    SetSpellMpCostInContext(action, context_);
    return true;
  }
  void ClearRows(int except) override {
    Framework::ClearMenuExcept(context_, except);
  }
  void DismissInformation() override {
    Framework::DismissInformationBox(context_);
  }
  void InitializeInformation() override {
    Framework::InitializeInformationBox(context_);
  }
  void SetCommand(Framework::MenuCommand command) override {
    Framework::SetCommandLabel(context_, command);
  }
  RankCursor ReadRankCursor() override {
    const auto memory = context_.host.MenuMemory();
    return {memory[kRankSelection], memory[kRankCount], memory[kRankScroll]};
  }
  void SetRankCount(std::uint8_t count) override {
    const auto memory = context_.host.MenuMemory();
    memory[kRankCount] = count;
  }
  void SetRankSelection(std::uint8_t selected) override {
    const auto memory = context_.host.MenuMemory();
    memory[kRankSelection] = selected;
  }
  RankInput ReadRankInput() override {
    const auto input = context_.host.Input();
    const auto pressed = input.pressed;
    const auto repeat = input.repeat;
    return {.quit = (pressed & VS::Input::Triangle) != 0,
            .back = (pressed & VS::Input::Cross) != 0,
            .confirm = (pressed & VS::Input::Circle) != 0,
            .right = (repeat & VS::Input::Right) != 0,
            .left = (repeat & VS::Input::Left) != 0};
  }
  void PlaySound(MenuSound sound) override {
    switch (sound) {
      case MenuSound::kLeave:
        context_.host.PlaySound(Framework::MenuSound::kLeave);
        break;
      case MenuSound::kSelect:
        context_.host.PlaySound(Framework::MenuSound::kSelect);
        break;
      case MenuSound::kInvalid:
        context_.host.PlaySound(Framework::MenuSound::kInvalid);
        break;
      case MenuSound::kChange:
        context_.host.PlaySound(Framework::MenuSound::kChange);
        break;
    }
  }
  std::optional<RankTarget> RankDrawing() override {
    const auto brightness = context_.tables.cursor_brightness;
    if (brightness.size() < kBlinkSteps) {
      return std::nullopt;
    }
    auto& text_queue = context_.host.Queue(
        {.base = Framework::LayerBase::kOverlay, .slot = 0});
    auto& icon_queue =
        context_.host.Queue({.base = Framework::LayerBase::kScene, .slot = -1});
    return RankTarget{text_queue,
                      icon_queue,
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
    auto& row = Framework::SetMenuItem(context_, placement, *bytes);
    row.selected = 1;
    return true;
  }
  bool CreateHeader() override {
    constexpr auto kHeader = battle_menu_strings::index::kMagic;
    if (!TableText(VS::Menu::menuStrings, VS::Menu::menuStrings[kHeader])) {
      Refuse("Magic header text is invalid or unterminated");
      return false;
    }
    CreateHeaderInContext(context_);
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
  TeleportMenuResult RunTeleport(int init, TeleportMenuState& state) override {
    return UpdateTeleportMenuInContext(init, state, context_);
  }

 private:
  Framework::Context& context_;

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
};

}  // namespace

int RunLiveScreen(Framework::Context& context,
                  Framework::OwnedScreen<ScreenState>& screen,
                  int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             context.state.submenu_states.size()) {
    Refuse("Magic screen state outside the menu");
    return 0;
  }
  std::uint8_t& byte =
      context.state.submenu_states[static_cast<std::size_t>(state_index)];
  if (byte == 0) {
    screen.Destroy();
    return 0;
  }
  ScreenState* current = screen.Get();
  if (current == nullptr) {
    current = &screen.Enter();
  }
  if (current->step == 0) {
    current->step = byte;
  }
  LiveHost host(context);
  const auto outcome = Update(*current, host);
  if (!outcome) {
    return 0;
  }
  if (*outcome == Framework::ScreenOutcome::kRunning) {
    return 0;
  }
  if (*outcome == Framework::ScreenOutcome::kClose &&
      current->selection_kind == kTeleportSelectionKind) {
    context.state.action_selection.execute_ability = current->action;
    context.state.action_selection.selection_kind = current->selection_kind;
  }
  const Framework::ScreenExit exit{
      .outcome = *outcome,
      .screen = Framework::Submenu::kMagic,
      .action = static_cast<std::uint16_t>(current->action),
      .resume_step = current->resume_step,
      .selection_kind = current->selection_kind};
  if (*outcome != Framework::ScreenOutcome::kExecuteAction) {
    screen.Destroy();
  }
  return Framework::ApplyScreenExit(context, state_index, exit);
}

std::uint64_t RefusedMagicMenuCount() { return refusals; }
}  // namespace VS::Menu::Magic
