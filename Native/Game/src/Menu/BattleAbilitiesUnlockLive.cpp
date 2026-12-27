#include "Menu/BattleAbilitiesUnlockLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>

#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/LearningLive.hpp"
#include "Content/AbilityText.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Menu/BattleAbilities.hpp"
#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "State/Progress.hpp"

namespace menu2_battle_abilities_menu =
    VS::Content::text::menu2_prg::battle_abilities_menu;

namespace VS::Menu::BattleAbilities {
// decomp: battleAbilityMenuStrings (src/MENU/MENU2.PRG/143C.c:16): the unlock
// screens' string table, filled the same way.
// decomp: battleAbilityMenuStrings (src/MENU/MENU2.PRG/143C.c:16): filled from
// the disc (ModuleData.cpp).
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

void ShowUnlock(Framework::Context& ctx, int action,
                std::optional<int> weapon) {
  const auto refuse_message = [](std::string_view reason) {
    Refuse(reason);
    // The reward is already earned. Complete the empty box so the
    // notification timer can still run if binding failed before layout.
    if (auto cleared = ShowLiveInformationHelp({}); !cleared) {
      Refuse(cleared.error());
    }
  };
  const auto* rule = Battle::LiveActionRule(action);
  const auto* catalog = ctx.host.TextCatalog();
  if (!catalog || !rule) {
    refuse_message("missing unlock text or action definition");
    return;
  }
  const auto message = Content::BindUnlockMessage(*catalog, rule->name, weapon);
  if (!message) {
    refuse_message(message.error());
    return;
  }
  const auto id = weapon ? Content::kArtNotice : Content::kSkillNotice;
  if (auto shown = ShowLiveInformationText(id, *message); !shown) {
    Refuse(shown.error());
  }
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
    ShowUnlock(ctx_, action, weapon);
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
    const auto* catalog = ctx_.host.TextCatalog();
    if (!catalog) {
      Refuse("no ability unlock catalog");
      return false;
    }
    namespace role = menu2_battle_abilities_menu::index;
    auto* item = Framework::SetMenuItemLabel(
        ctx_,
        {.row = chain ? 0 : 1,
         .x = row.x,
         .y = row.y,
         .w = row.width,
         .background_width = row.background_width},
        *catalog,
        Content::kAbilityUnlockIds.at(chain ? role::kChainAbilities
                                            : role::kDefenseAbilities));
    if (!item) return false;
    item->state = row.state;
    item->target0 = static_cast<std::int16_t>(row.target_x);
    item->selected = row.selected ? 1 : 0;
    return true;
  }
  void ShowBothCategories() override {
    namespace role = menu2_battle_abilities_menu::index;
    const auto& ids = Content::kAbilityUnlockIds;
    const auto select = ids.at(role::kSelect);
    const std::array<Framework::RowText, kAbilityCategoryCount> texts{
        {{.name = {},
          .description = {},
          .name_id = ids.at(role::kChainAbilities),
          .help_id = select},
         {.name = {},
          .description = {},
          .name_id = ids.at(role::kDefenseAbilities),
          .help_id = select}}};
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
      const auto* rule = Battle::LiveActionRule(actions[index]);
      if (!rule || rule->name.empty()) {
        Refuse("no unlock action name");
        return false;
      }
      texts[index] = {.name = {},
                      .description = {},
                      .name_id = rule->id,
                      .help_id = UnlockDescription(actions[index]),
                      .name_markup = rule->name};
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
      ShowUnlock(ctx_, action, std::nullopt);
      return;
    }
    const auto id = Content::kAbilityUnlockIds.at(
        menu2_battle_abilities_menu::index::kAllAbilitiesUnlocked);
    if (auto shown = ShowLiveInformationHelp(id); !shown) {
      Refuse(shown.error());
    }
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
  std::span<AbilityRowText> AllocateAbilityText(std::size_t count) override {
    if (count > screen_.ability_text.size()) return {};
    return std::span(screen_.ability_text).first(count);
  }
  void PublishRows(const AbilityRowsState& state) override {
    screen_.ability_rows = state;
    screen_.has_ability_text = true;
  }

 private:
  Framework::Context& ctx_;
  AbilityScreenState& screen_;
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
  const auto* rule = VS::Battle::LiveActionRule(action);
  if (rule == nullptr) {
    Refuse("Risk action outside action table");
    return;
  }
  RiskCostState state{};
  LiveRiskHost host(ctx);
  SetRiskCost(state, rule->cost, host);
}

// decomp: initAbilityMenu (src/MENU/MENU2.PRG/64.c:73; was _initAbilityMenu).
int CreateLiveAbilityRows(Framework::Context& ctx, AbilityScreenState& screen,
                          AbilityMenuType type,
                          std::span<const AbilityRowText> rows) {
  LiveRowsHost host(ctx, screen);
  AbilityRowsState state;
  return CreateAbilityRows(state, host, static_cast<int>(rows.size()), type,
                           rows);
}
}  // namespace VS::Menu::BattleAbilities
