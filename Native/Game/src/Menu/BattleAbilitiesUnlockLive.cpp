#include "Menu/BattleAbilitiesUnlockLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/LearningLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Menu/BattleAbilities.hpp"
#include "Menu/BattleAbilitiesLiveState.hpp"
#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "State/Progress.hpp"

namespace menu2_battle_abilities_menu =
    VS::Content::text::menu2_prg::battle_abilities_menu;

namespace VS::Menu::BattleAbilities {
namespace {
constexpr int kInformationBox = 7;
constexpr int kCategoryRowInfo = 0x1A;
constexpr std::size_t kAbilityCategoryCount = 2;
constexpr int kChainRowInfo = 0x11B;
constexpr int kDefenseRowInfo = 0x11C;
constexpr std::size_t kPointersPerRow = 2;
constexpr std::uint32_t kConfirmButtons = 0xFF;

void Refuse(std::string_view reason) {
  VS::Core::LogWarn("menu.battle-abilities", "Ability menu refused: {}",
                    reason);
}

template <typename Array>
bool InRange(const Array& array, int index) {
  return index >= 0 && static_cast<std::size_t>(index) < std::size(array);
}

std::span<const std::uint8_t> WordBytes(std::span<const std::uint16_t> words) {
  return {reinterpret_cast<const std::uint8_t*>(words.data()),
          words.size_bytes()};
}

char* MenuText(std::size_t offset) {
  return offset < std::size(battleAbilityMenuStrings)
             ? reinterpret_cast<char*>(battleAbilityMenuStrings + offset)
             : nullptr;
}

// The unlock string at a halfword offset, through the end of its table.
std::span<const std::uint8_t> MenuTextBytes(std::size_t offset) {
  if (offset >= std::size(battleAbilityMenuStrings)) {
    Refuse("unlock text offset outside its table");
    return {};
  }
  return WordBytes(
      std::span<const std::uint16_t>(battleAbilityMenuStrings).subspan(offset));
}

// A legacy name extends through its table record; native names use their
// bounded definition field.
std::span<const std::uint8_t> ActionNameBytes(int action) {
  if (action < 0) return {};
  auto* definition =
      VS::Battle::ActionDefinitionAt(static_cast<std::size_t>(action));
  if (definition == nullptr) return {};
  if (static_cast<std::size_t>(action) >=
      std::size(VS::Battle::actionDefinitions)) {
    return {reinterpret_cast<const std::uint8_t*>(definition->name.data()),
            definition->name.size()};
  }
  const auto table = std::as_bytes(std::span(VS::Battle::actionDefinitions));
  const auto* name =
      reinterpret_cast<const std::byte*>(definition->name.data());
  const auto rest =
      table.subspan(static_cast<std::size_t>(name - table.data()));
  return {reinterpret_cast<const std::uint8_t*>(rest.data()), rest.size()};
}

std::span<const std::uint16_t> AbilityDescription(int ability) {
  const auto text =
      UnlockDescription(ability, battleAbilityStrings, battleAbilityMenuStrings,
                        menu2_battle_abilities_menu::offset::kUnknown1);
  if (text.empty()) Refuse("ability description outside text table");
  return text;
}

bool InformationDone() { return textBoxes[kInformationBox].flags.done != 0; }

bool ConfirmPressed(Framework::Context& ctx) {
  return (ctx.host.Input().pressed & kConfirmButtons) != 0;
}

class LiveProgress final : public UnlockProgress {
 public:
  int EquippedWeaponCategory() const override {
    return VS::Battle::characterState != nullptr
               ? VS::Battle::characterState->equipped_weapon_category
               : -1;
  }
  int ArtsLearned(int category) const override {
    return VS::State::artsStatus.arts_learned[category];
  }
  void SetArtsLearned(int category, int count) override {
    VS::State::artsStatus.arts_learned[category] =
        static_cast<std::uint8_t>(count);
  }
  int WeaponCategoryKills(int category) const override {
    return VS::State::artsStatus.kills.weapon_category_kills[category];
  }
  std::optional<int> BreakArtRequirement(int category,
                                         int tier) const override {
    return VS::Battle::LiveBreakArtRequirement(category, tier);
  }
  std::optional<int> BreakArtActionId(int category, int tier) const override {
    return VS::Battle::LiveNextBreakArtAction(category, tier);
  }
  int BattleAbilitiesUnlocked() const override {
    return VS::State::artsStatus.kills.battle_abilities_unlocked;
  }
  void SetBattleAbilitiesUnlocked(int count) override {
    VS::State::artsStatus.kills.battle_abilities_unlocked =
        static_cast<std::uint16_t>(count);
  }
  std::optional<int> BattleAbilityRequirement(int tier) const override {
    return VS::Battle::LiveBattleAbilityRequirement(tier);
  }
  int TotalKills() const override {
    return VS::State::artsStatus.kills.total_kills;
  }
  bool ActionUnlocked(int action) const override {
    return VS::Battle::LiveActionUnlocked(action);
  }
  void UnlockAction(int action) override {
    VS::Battle::SetLiveActionUnlocked(action, true);
  }
};

class LiveBreakArtHost final : public BreakArtUnlockHost {
 public:
  explicit LiveBreakArtHost(Framework::Context& ctx) : ctx_(ctx) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  void InitializeInformationBox() override {
    ctx_.host.InitInformationBox(InformationHeader::kCheck);
  }
  void SetBreakArtMessage(int weapon, int action) override {
    VS::Battle::stringContext.strings[0] =
        MenuText(battleAbilityMenuStrings[weapon]);
    auto* definition =
        action >= 0
            ? VS::Battle::ActionDefinitionAt(static_cast<std::size_t>(action))
            : nullptr;
    if (definition == nullptr) {
      Refuse("Break Art action definition is unavailable");
      return;
    }
    VS::Battle::stringContext.strings[1] = definition->name.data();
    Framework::SetInformationMessage(
        ctx_,
        MenuTextBytes(menu2_battle_abilities_menu::offset::kBreakArtUnlock));
  }
  bool InformationBoxDone() const override { return InformationDone(); }
  bool ConfirmPressed() const override {
    return BattleAbilities::ConfirmPressed(ctx_);
  }

 private:
  Framework::Context& ctx_;
};

class LiveRiskHost final : public RiskCostHost {
 public:
  explicit LiveRiskHost(Framework::Context& ctx) : ctx_(ctx) {}

  void SetActionCostText(int index, std::string_view text, int x,
                         bool disabled) override {
    // The framework copies a full 16-byte legacy header, not just the text.
    std::array<std::uint8_t, kRiskTextCapacity> terminated{};
    std::ranges::copy(text, terminated.begin());
    Framework::SetActionCostText(ctx_, index, terminated, x, disabled ? 1 : 0);
  }

 private:
  Framework::Context& ctx_;
};

class LiveAbilityHost final : public AbilityUnlockHost {
 public:
  explicit LiveAbilityHost(Framework::Context& ctx) : ctx_(ctx) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  void ResetUnlockMenuMemory() override {
    namespace layout = Framework::menu_memory_layout;
    const auto memory = ctx_.host.MenuMemory();
    if (memory.size() <
        layout::kCursorMemoryBytes + layout::kAbilityUnlockCursorBytes) {
      Refuse("menu memory has no ability unlock cursors");
      return;
    }
    std::ranges::fill(memory.subspan(layout::kCursorMemoryBytes,
                                     layout::kAbilityUnlockCursorBytes),
                      std::uint8_t{0});
  }
  int SelectedRow() const override { return Framework::GetSelectedRow(ctx_); }
  bool ShowCategory(const AbilityCategoryRow& row) override {
    const bool chain = row.kind == AbilityKind::kChain;
    auto& item = Framework::SetMenuItem(
        ctx_,
        {.row = chain ? 0 : 1,
         .x = row.x,
         .y = row.y,
         .w = row.width,
         .background_width = row.background_width},
        MenuTextBytes(
            chain ? menu2_battle_abilities_menu::offset::kChainAbilities
                  : menu2_battle_abilities_menu::offset::kDefenseAbilities));
    item.state = row.state;
    item.target0 = static_cast<std::int16_t>(row.target_x);
    item.selected = row.selected ? 1 : 0;
    return true;
  }
  void ShowBothCategories() override {
    const auto select =
        MenuTextBytes(menu2_battle_abilities_menu::offset::kSelect);
    const std::array<Framework::RowText, kAbilityCategoryCount> texts{
        {{.name = MenuTextBytes(
              menu2_battle_abilities_menu::offset::kChainAbilities),
          .description = select},
         {.name = MenuTextBytes(
              menu2_battle_abilities_menu::offset::kDefenseAbilities),
          .description = select}}};
    const std::array<std::int32_t, kAbilityCategoryCount> types{};
    Framework::CreateMenuRows(ctx_, static_cast<int>(kAbilityCategoryCount),
                              kCategoryRowInfo, texts, types, true);
  }
  bool ShowAbilityList(AbilityKind kind, std::span<const int> actions,
                       int visible_rows, bool force_cursor) override {
    if (actions.size() > kUnlockableAbilityCount) {
      Refuse("unlock list longer than the unlockable abilities");
      return false;
    }
    std::array<Framework::RowText, kUnlockableAbilityCount> texts{};
    const std::array<std::int32_t, kUnlockableAbilityCount> types{};
    for (std::size_t index = 0; index < actions.size(); ++index) {
      const auto description = AbilityDescription(actions[index]);
      if (description.empty()) return false;
      texts[index] = {.name = ActionNameBytes(actions[index]),
                      .description = WordBytes(description)};
    }
    const int row_info =
        kind == AbilityKind::kChain ? kChainRowInfo : kDefenseRowInfo;
    Framework::CreateMenuRows(
        ctx_, visible_rows, row_info, std::span(texts).first(actions.size()),
        std::span(types).first(actions.size()), force_cursor);
    return true;
  }
  void ClearMenu() override {
    Framework::ClearMenuExcept(ctx_, Framework::kNoRow);
  }
  void FlyOutRowsAndHoistSelection(int row) override {
    Framework::FlyOutRowsAndHoistSelection(ctx_, row, 0);
  }
  bool MenuRowsIdle() const override {
    return Framework::AreMenuRowsIdle(ctx_);
  }
  void SetAbilityMessage(bool all_unlocked, int action) override {
    if (!all_unlocked) {
      auto* definition =
          action >= 0
              ? VS::Battle::ActionDefinitionAt(static_cast<std::size_t>(action))
              : nullptr;
      if (definition == nullptr) {
        Refuse("ability action definition is unavailable");
        return;
      }
      VS::Battle::stringContext.strings[1] = definition->name.data();
    }
    Framework::SetInformationMessage(
        ctx_,
        MenuTextBytes(
            all_unlocked
                ? menu2_battle_abilities_menu::offset::kAllAbilitiesUnlocked
                : menu2_battle_abilities_menu::offset::kBattleAbilityUnlock));
  }
  void InitializeInformationBox() override {
    ctx_.host.InitInformationBox(InformationHeader::kCheck);
  }
  bool InformationBoxDone() const override { return InformationDone(); }
  bool ConfirmPressed() const override {
    return BattleAbilities::ConfirmPressed(ctx_);
  }

 private:
  Framework::Context& ctx_;
};

// decomp: breakArtUnlocked (src/MENU/MENU2.PRG/143C.c:31; was
// _breakArtUnlocked).
int UpdateLiveBreakArt(Framework::Context& ctx, BreakArtUnlockState& state,
                       bool initialize) {
  LiveProgress progress;
  if (initialize) {
    const int weapon = progress.EquippedWeaponCategory();
    if (InRange(battleAbilityMenuStrings, weapon) &&
        MenuText(battleAbilityMenuStrings[weapon]) == nullptr) {
      Refuse("Break Art category text outside menu table");
      return 1;
    }
  }
  LiveBreakArtHost host(ctx);
  return UpdateBreakArtUnlock(state, progress, host, initialize);
}

// decomp: battleAbilityUnlocked (src/MENU/MENU2.PRG/143C.c:129; was
// _battleAbilityUnlocked).
int UpdateLiveAbility(Framework::Context& ctx, AbilityUnlockState& state,
                      bool initialize) {
  LiveProgress progress;
  LiveAbilityHost host(ctx);
  return UpdateAbilityUnlock(state, progress, host, initialize);
}

class LiveNotificationHost final : public UnlockNotificationHost {
 public:
  explicit LiveNotificationHost(Framework::Context& ctx) : ctx_(ctx) {}

  void InitializeInformationBox() override {
    Framework::InitializeInformationBox(ctx_);
  }
  bool BreakArtPending() const override {
    return ctx_.state.unlocked_break_art != 0;
  }
  bool AbilityPending() const override {
    return ctx_.state.unlocked_battle_ability != 0;
  }
  int UpdateBreakArt(BreakArtUnlockState& state, bool initialize) override {
    return UpdateLiveBreakArt(ctx_, state, initialize);
  }
  int UpdateAbility(AbilityUnlockState& state, bool initialize) override {
    return UpdateLiveAbility(ctx_, state, initialize);
  }
  int DismissInformationBox() override {
    return DismissLiveTextBox(kInformationBox);
  }

 private:
  Framework::Context& ctx_;
};

class LiveRowsHost final : public AbilityRowsHost {
 public:
  LiveRowsHost(Framework::Context& ctx, AbilityScreenState& screen)
      : ctx_(ctx), screen_(screen) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  bool HasAbilityText() const override { return screen_.has_ability_text; }
  bool CursorMemoryEnabled() const override {
    return ctx_.host.MenuSettings().cursor_memory != 0;
  }
  AbilityCursor SavedCursor(AbilityMenuType type) const override {
    const auto index = static_cast<std::size_t>(type) * kPointersPerRow;
    const auto memory = ctx_.host.MenuMemory();
    if (index + 1 >= memory.size()) return {};
    return {memory[index], memory[index + 1]};
  }
  std::optional<int> ActionAt(AbilityMenuType type, int index) const override {
    return AbilityActionAt(screen_, type, index);
  }
  void SetRiskCost(int action) override { SetLiveRiskCost(ctx_, action); }
  std::span<std::uint16_t> AllocateAbilityText(std::size_t words) override {
    if (words > screen_.ability_text.size()) return {};
    return std::span(screen_.ability_text).first(words);
  }
  void PublishRows(const AbilityRowsState& state,
                   std::span<std::uint16_t> /*text*/) override {
    screen_.ability_rows = state;
    screen_.has_ability_text = true;
  }

 private:
  Framework::Context& ctx_;
  AbilityScreenState& screen_;
};

bool CopyOwnedWords(const std::uint16_t* source,
                    std::span<std::uint16_t> destination) {
  const std::array<std::span<const std::byte>, 3> owners{
      std::as_bytes(std::span(VS::Battle::actionDefinitions)),
      std::as_bytes(std::span(battleAbilityStrings)),
      std::as_bytes(std::span(battleAbilityMenuStrings))};
  const auto address = reinterpret_cast<std::uintptr_t>(source);
  for (const auto owner : owners) {
    const auto base = reinterpret_cast<std::uintptr_t>(owner.data());
    if (address < base || address - base > owner.size()) continue;
    const auto offset = static_cast<std::size_t>(address - base);
    if (destination.size_bytes() <= owner.size() - offset) {
      // The original 14-word name read includes four bytes after name[24].
      // Copy through the checked enclosing action array, not a uint16_t alias.
      std::memcpy(destination.data(), owner.data() + offset,
                  destination.size_bytes());
      return true;
    }
  }
  return false;
}

struct StagedRows {
  std::array<std::array<std::uint16_t, kAbilityNameWords>, kAbilityCapacity>
      names{};
  std::array<std::array<std::uint16_t, kAbilityDescriptionWords>,
             kAbilityCapacity>
      descriptions{};
  std::array<AbilityRowText, kAbilityCapacity> rows{};

  bool Read(std::span<std::uint16_t* const> text, std::size_t count) {
    for (std::size_t row = 0; row < count; ++row) {
      const auto* name = text[row * kPointersPerRow];
      const auto* description = text[row * kPointersPerRow + 1];
      if (name != nullptr) {
        if (!CopyOwnedWords(name, names[row])) return false;
        rows[row].name = names[row];
      }
      if (description != nullptr) {
        if (!CopyOwnedWords(description, descriptions[row])) return false;
        rows[row].description = descriptions[row];
      }
    }
    return true;
  }
};
}  // namespace

// decomp: MENU2.PRG vs_menu2_actionUnlock (src/MENU/MENU2.PRG/143C.c:426).
int RunLiveUnlockNotifications(
    Framework::Context& ctx,
    Framework::OwnedScreen<UnlockNotificationScreen>& screen, int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    Refuse("unlock notification state outside the menu");
    return 0;
  }
  std::uint8_t& byte =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  UnlockNotificationScreen* current = screen.Get();
  if (current == nullptr) current = &screen.Enter();
  // The step is the caller's byte; the unlock records last with the screen.
  current->step = byte;
  LiveNotificationHost host(ctx);
  const int result = UpdateUnlockNotifications(*current, host);
  byte = current->step;
  if (result == 0) return 0;
  screen.Destroy();
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = Framework::ScreenOutcome::kReturn,
       .screen = Framework::Submenu::kUnlockNotifications});
}

// decomp: setRiskCost (src/MENU/MENU2.PRG/64.c:22; was _setRiskCost).
void SetLiveRiskCost(Framework::Context& ctx, int action) {
  if (!InRange(VS::Battle::actionDefinitions, action)) {
    Refuse("Risk action outside action table");
    return;
  }
  RiskCostState state{};
  LiveRiskHost host(ctx);
  SetRiskCost(state, VS::Battle::actionDefinitions[action].cost, host);
}

// decomp: initAbilityMenu (src/MENU/MENU2.PRG/64.c:73; was _initAbilityMenu).
int CreateLiveAbilityRows(Framework::Context& ctx, AbilityScreenState& screen,
                          int count, AbilityMenuType type,
                          std::span<std::uint16_t* const> menu_text) {
  if (screen.has_ability_text) return 0;
  if (count <= 0 || count > static_cast<int>(kAbilityCapacity) ||
      menu_text.size() < static_cast<std::size_t>(count) * kPointersPerRow ||
      (type != AbilityMenuType::kChain && type != AbilityMenuType::kDefense)) {
    Refuse("invalid learned ability rows");
    return 0;
  }
  StagedRows staged;
  if (!staged.Read(menu_text, static_cast<std::size_t>(count))) {
    Refuse("ability row text outside its native owner");
    return 0;
  }
  LiveRowsHost host(ctx, screen);
  AbilityRowsState state;
  return CreateAbilityRows(state, host, count, type, staged.rows);
}
}  // namespace VS::Menu::BattleAbilities
