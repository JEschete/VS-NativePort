#include "Menu/BattleAbilitiesTerminalLive.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/AbilitiesLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionMenu.hpp"
#include "Battle/LearningLive.hpp"
#include "Content/AbilityText.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/BattleAbilitiesUnlockLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/VariableText.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Progress.hpp"

namespace menu2_battle_abilities =
    VS::Content::text::menu2_prg::battle_abilities;

namespace VS::Menu::BattleAbilities {
// decomp: battleAbilityStrings (src/MENU/MENU2.PRG/64.c:49): halfword
// offsets, then the strings; ModuleData.cpp fills it from the disc.
// decomp: battleAbilityStrings (src/MENU/MENU2.PRG/64.c:49): filled from the
// disc (ModuleData.cpp).
namespace {
constexpr int kSetSound = 35;
constexpr int kCategoryRowInfo = 0x117;
constexpr int kPreservedCategory = 2;
constexpr int kBattleMenu = 3;
constexpr std::size_t kPointersPerRow = 2;
constexpr std::size_t kCategoryCount = 2;
constexpr std::size_t kAssignmentLayerByteOffset = 8;
constexpr std::uint32_t kCircle = 0x20;
constexpr std::uint32_t kTriangle = 0x10;
constexpr std::uint32_t kSquare = 0x80;
constexpr std::uint32_t kCancel = 0x40;
constexpr std::uint32_t kUp = 0x1000;
constexpr std::uint32_t kDown = 0x4000;

void Refuse(std::string_view reason) {
  VS::Core::LogWarn("menu.battle-abilities", "Ability terminal refused: {}",
                    reason);
}

bool RowExists(Framework::Context& ctx, int row) {
  return row >= 0 && static_cast<std::size_t>(row) < ctx.host.Rows().size();
}

class LiveAssignmentHost final : public AssignmentHost {
 public:
  LiveAssignmentHost(Framework::Context& ctx, AbilityScreenState& screen)
      : ctx_(ctx), screen_(screen) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  std::optional<std::uint8_t> LearnedAction(AbilityMenuType type,
                                            int index) const override {
    return AbilityActionAt(screen_, type, index);
  }
  std::span<std::uint8_t> Mappings(AbilityMenuType type) override {
    if (type == AbilityMenuType::kChain) {
      return VS::Input::LiveSettings().mapped_chain_abilities;
    }
    if (type == AbilityMenuType::kDefense) {
      return VS::Input::LiveSettings().mapped_defense_abilities;
    }
    return {};
  }
  void PlaySound(AssignmentSound sound) override {
    switch (sound) {
      case AssignmentSound::kLeave:
        PlayLeaveSound();
        break;
      case AssignmentSound::kSet:
        Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, kSetSound);
        break;
      case AssignmentSound::kChange:
        PlayChangeSound();
        break;
    }
  }
  std::span<const AbilityRowText> AbilityText() const override {
    if (!screen_.has_ability_text || screen_.ability_rows.count <= 0 ||
        screen_.ability_rows.count > static_cast<int>(kAbilityCapacity)) {
      return {};
    }
    return std::span(screen_.ability_text).first(screen_.ability_rows.count);
  }
  bool ShowRow(const AssignmentRow& row, const AbilityRowText& text) override {
    auto* item = Framework::SetMenuItemTokens(ctx_,
                                              {.row = row.row,
                                               .x = row.x,
                                               .y = row.y,
                                               .w = row.width,
                                               .background_width = 0},
                                              text.action_id, text.name);
    if (!item) return false;
    if (row.entering) {
      item->state = Framework::RowState::kSlideX;
      item->target0 = static_cast<std::int16_t>(row.target_x);
    }
    item->is_scrollable = static_cast<std::uint8_t>(row.scroll);
    if (row.gradient) item->gradient_state = *row.gradient;
    return true;
  }
  std::optional<std::uint8_t> RowGradient(int row) override {
    if (!RowExists(ctx_, row)) {
      Refuse("ability row is missing");
      return std::nullopt;
    }
    return Framework::MenuItem(ctx_, row).gradient_state;
  }
  bool SelectRow(int row, bool selected) override {
    if (!RowExists(ctx_, row)) {
      Refuse("selected ability row is missing");
      return false;
    }
    Framework::MenuItem(ctx_, row).selected = selected ? 1 : 0;
    return true;
  }
  void ShowDescription(std::string_view id) override {
    ctx_.host.ShowItemHelp(id, {});
  }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(ctx_); }
  void HideActionCost() override {
    ctx_.state.main_menu.display_action_cost = 0;
  }
  void DrawButton(AssignmentButton button, int x, int y) override {
    const std::array<Framework::ButtonIcon, kAssignmentButtonCount> icons{
        Framework::ButtonIcon::kCircle, Framework::ButtonIcon::kTriangle,
        Framework::ButtonIcon::kSquare};
    const Framework::Layer layer{
        Framework::LayerBase::kOverlay,
        static_cast<int>(kAssignmentLayerByteOffset / sizeof(std::uint32_t))};
    Framework::DrawButtonIcon(ctx_, icons[static_cast<std::size_t>(button)], x,
                              y, layer);
  }
  AssignmentInput Input() const override {
    const auto input = ctx_.host.Input();
    return {.circle = (input.pressed & kCircle) != 0,
            .triangle = (input.pressed & kTriangle) != 0,
            .square = (input.pressed & kSquare) != 0,
            .cancel = (input.pressed & kCancel) != 0,
            .repeat_up = (input.repeat & kUp) != 0,
            .repeat_down = (input.repeat & kDown) != 0,
            .pressed_up = (input.pressed & kUp) != 0,
            .pressed_down = (input.pressed & kDown) != 0};
  }
  void ReleaseAbilityText() override {
    screen_.ability_text = {};
    screen_.has_ability_text = false;
  }
  void RememberCursor(AbilityMenuType type, AbilityCursor cursor) override {
    const auto slot = static_cast<std::size_t>(type) * kPointersPerRow;
    const auto memory = ctx_.host.MenuMemory();
    if (slot + 1 >= memory.size()) {
      Refuse("ability cursor slot outside menu memory");
      return;
    }
    memory[slot] = static_cast<std::uint8_t>(cursor.highlighted);
    memory[slot + 1] = static_cast<std::uint8_t>(cursor.first);
  }
  int DrawCursor(int animation, int position) override {
    return Framework::DrawCursor(ctx_, static_cast<std::uint32_t>(animation),
                                 static_cast<std::uint32_t>(position));
  }
  void SetRiskCost(std::uint8_t action) override {
    SetLiveRiskCost(ctx_, action);
  }

 private:
  Framework::Context& ctx_;
  AbilityScreenState& screen_;
};

class LiveListHost final : public AbilityListHost {
 public:
  LiveListHost(Framework::Context& ctx, AbilityScreenState& screen)
      : ctx_(ctx), screen_(screen) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  void FlyOutCategory(AbilityKind kind) override {
    Framework::FlyOutRowsAndHoistSelection(
        ctx_, kind == AbilityKind::kChain ? 0 : 1, 1);
  }
  bool ShortcutInvoked() const override {
    return ctx_.state.shortcut_invoked != 0;
  }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(ctx_); }
  std::span<const std::uint8_t> ActionOrder(AbilityKind kind) const override {
    const auto actions = kind == AbilityKind::kChain
                             ? std::span(VS::Battle::chainAbilityActionIds)
                             : std::span(VS::Battle::defenseAbilityActionIds);
    return {reinterpret_cast<const std::uint8_t*>(actions.data()),
            actions.size()};
  }
  bool ActionUnlocked(std::uint8_t action) const override {
    return VS::Battle::LiveActionUnlocked(action);
  }
  void StoreLearnedAction(AbilityKind kind, int index,
                          std::uint8_t action) override {
    auto& actions = kind == AbilityKind::kChain ? screen_.chain_actions
                                                : screen_.defense_actions;
    if (index < 0 || static_cast<std::size_t>(index) >= actions.size()) {
      Refuse("learned ability index outside the screen's list");
      return;
    }
    actions[static_cast<std::size_t>(index)] = action;
  }
  void CreateRows(AbilityKind kind,
                  std::span<const LearnedAbility> rows) override {
    std::array<AbilityRowText, kLearnedAbilitySlots> text{};
    const auto description_base =
        kind == AbilityKind::kChain
            ? menu2_battle_abilities::index::kChainAbilityEffect0
            : menu2_battle_abilities::index::kDefenseAbilityEffect0;
    for (std::size_t row = 0; row < rows.size(); ++row) {
      const auto description = static_cast<std::size_t>(description_base) +
                               rows[row].description_slot;
      if (row >= text.size() ||
          rows[row].description_slot >= kLearnedAbilitySlots) {
        Refuse("learned ability description outside its family");
        return;
      }
      const auto* action = VS::Battle::LiveActionRule(rows[row].action);
      if (!action || action->name.empty()) {
        Refuse("learned ability action has no catalog name");
        return;
      }
      auto name = Content::ParseNativeText(action->name, action->id);
      if (!name) {
        Refuse(name.error());
        return;
      }
      constexpr int kButtonIndent = 16;
      name->insert(name->begin(),
                   Content::TextToken{
                       Content::TextTokenKind::kSpacing, {}, kButtonIndent});
      text.at(row) = {action->id, std::move(*name),
                      std::string(Content::kAbilityTextIds.at(description))};
    }
    const int created = CreateLiveAbilityRows(
        ctx_, screen_,
        kind == AbilityKind::kChain ? AbilityMenuType::kChain
                                    : AbilityMenuType::kDefense,
        std::span(text).first(rows.size()));
    if (created != 0) screen_.assignment = {};
  }
  int UpdateAssignments() override {
    LiveAssignmentHost host(ctx_, screen_);
    return BattleAbilities::UpdateAssignments(screen_.ability_rows,
                                              screen_.assignment, host);
  }
  void ClearAbilityRows() override {
    Framework::ClearMenuExcept(ctx_, kPreservedCategory);
  }

 private:
  Framework::Context& ctx_;
  AbilityScreenState& screen_;
};

class LivePointsHost final : public UnlockPointsHost {
 public:
  explicit LivePointsHost(Framework::Context& ctx) : ctx_(ctx) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  int UnlockCount() const override {
    return VS::State::artsStatus.kills.battle_abilities_unlocked;
  }
  std::uint16_t TotalKills() const override {
    return VS::State::artsStatus.kills.total_kills;
  }
  std::optional<int> Requirement(int count) const override {
    return VS::Battle::LiveBattleAbilityRequirement(count);
  }
  void DrawCompactText(std::string_view text, std::uint32_t position) override {
    if (text.size() >= kUnlockPointsTextCapacity) {
      Refuse("ability points text exceeds its compact buffer");
      return;
    }
    ctx_.host.DrawCompactText(
        {.base = Framework::LayerBase::kOverlay, .slot = 0}, text, position,
        Render::kCompactTextGray);
  }

 private:
  Framework::Context& ctx_;
};

class LiveScreenHost final : public AbilityScreenHost {
 public:
  LiveScreenHost(Framework::Context& ctx, AbilityScreenState& screen)
      : ctx_(ctx), screen_(screen) {}

  void Refuse(std::string_view reason) override {
    BattleAbilities::Refuse(reason);
  }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(ctx_); }
  void InitializeInformationBox() override {
    Framework::InitializeInformationBox(ctx_);
  }
  int Shortcut() const override { return ctx_.state.shortcut_invoked; }
  bool ShowShortcutCategory(const AbilityShortcutRow& row) override {
    const auto index = row.kind == AbilityKind::kChain
                           ? menu2_battle_abilities::index::kChainAbilities
                           : menu2_battle_abilities::index::kDefenseAbilities;
    const auto* catalog = ctx_.host.TextCatalog();
    if (!catalog) {
      Refuse("missing ability category text catalog");
      return false;
    }
    auto* item = Framework::SetMenuItemLabel(
        ctx_,
        {.row = row.row,
         .x = row.x,
         .y = row.y,
         .w = row.width,
         .background_width = row.background_width},
        *catalog, Content::kAbilityTextIds.at(index));
    if (!item) return false;
    item->selected = 1;
    return true;
  }
  bool HasLearnedAbility(AbilityKind kind) override {
    return Battle::LiveHasUnlockedBattleAbility(
               kind == AbilityKind::kDefense ? 1 : 0) != 0;
  }
  void ShowCategories(bool chain_available, bool defense_available,
                      bool force_cursor_memory) override {
    namespace role = menu2_battle_abilities::index;
    const auto& ids = Content::kAbilityTextIds;
    std::array<Framework::RowText, kCategoryCount> texts{
        {{.name = {},
          .description = {},
          .name_id = ids.at(role::kChainAbilities),
          .help_id = ids.at(chain_available ? role::kChainAbilitiesDesc
                                            : role::kNoChainAbilities)},
         {.name = {},
          .description = {},
          .name_id = ids.at(role::kDefenseAbilities),
          .help_id = ids.at(defense_available ? role::kDefenseAbilitiesDesc
                                              : role::kNoDefenseAbilities)}}};
    // Original 0x801039FC skips the first glyph of the absent-chain
    // label, not the row type. Do not mistake a UTF-8 byte for a cell.
    std::string shifted;
    if (!chain_available) {
      const auto* catalog = ctx_.host.TextCatalog();
      if (!catalog) {
        Refuse("missing locked chain label");
        return;
      }
      const auto id = texts.front().name_id;
      const auto label = catalog->Find(id);
      if (!label) {
        Refuse(label.error());
        return;
      }
      if (label->size() > 1 &&
          label->front().kind == Content::TextTokenKind::kGlyph) {
        auto markup = Content::FormatNativeText(label->subspan(1), id);
        if (!markup) {
          Refuse(markup.error());
          return;
        }
        shifted = std::move(*markup);
        texts.front().name_markup = shifted;
      }
    }
    const std::array<std::int32_t, kCategoryCount> types{
        0, defense_available ? 0 : 1};
    Framework::CreateMenuRows(ctx_, static_cast<int>(kCategoryCount),
                              kCategoryRowInfo, texts, types,
                              force_cursor_memory);
  }
  int SelectedCategory() override { return Framework::GetSelectedRow(ctx_); }
  int UpdateAbilityList(AbilityKind kind, bool initialize) override {
    LiveListHost host(ctx_, screen_);
    return kind == AbilityKind::kChain
               ? UpdateChainAbilityMenu(screen_.chain_list, host, initialize)
               : UpdateDefenseAbilityMenu(screen_.defense_list, host,
                                          initialize);
  }
  void ClearMenu() override {
    Framework::ClearMenuExcept(ctx_, Framework::kNoRow);
  }
  void DismissInformationBox() override {
    Framework::DismissInformationBox(ctx_);
  }
  void ClearCommand() override {
    Framework::SetCommandLabel(ctx_, Framework::MenuCommand::kNone);
  }
  void ReturnToBattleMenu() override {
    ctx_.state.control.current_menu = kBattleMenu;
  }
  std::optional<std::uint8_t> AnimationOffset(
      std::uint8_t step) const override {
    const auto steps = ctx_.tables.row_animation_steps;
    if (step >= steps.size()) {
      return std::nullopt;
    }
    return steps[step];
  }
  void DrawNextUnlockPoints(int x_offset) override {
    LivePointsHost host(ctx_);
    BattleAbilities::DrawNextUnlockPoints(x_offset, host);
  }

 private:
  Framework::Context& ctx_;
  AbilityScreenState& screen_;
};
}  // namespace

// decomp: MENU2.PRG vs_menu2_exec (src/MENU/MENU2.PRG/64.c:665).
int RunLiveAbilityScreen(Framework::Context& ctx,
                         Framework::OwnedScreen<AbilityScreenState>& screen,
                         int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    Refuse("ability screen state outside the menu");
    return 0;
  }
  std::uint8_t& byte =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  if (byte == 0) {
    screen.Destroy();
    return 0;
  }
  AbilityScreenState* current = screen.Get();
  if (current == nullptr) current = &screen.Enter();
  // The phase is the caller's byte; the lists and rows live with the screen.
  current->phase = byte;
  LiveScreenHost host(ctx, *current);
  const int result =
      UpdateAbilityScreen(current->phase, current->animation, host);
  byte = current->phase;
  if (result == 0) return 0;
  screen.Destroy();
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = Framework::ScreenOutcome::kReturn,
       .screen = Framework::Submenu::kBattleAbilities});
}
}  // namespace VS::Menu::BattleAbilities
