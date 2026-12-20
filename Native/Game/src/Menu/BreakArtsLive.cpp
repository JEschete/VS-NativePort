// Hand-maintained (tools/port/owned.csv).
#include "Menu/BreakArtsLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionCostsLive.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/LearningLive.hpp"
#include "Content/StringTables.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/BreakArts.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "State/Progress.hpp"

namespace battle_menu_strings = VS::Content::text::battle_prg::menu_strings;
namespace menu1_strings = VS::Content::text::menu1_prg::strings;

namespace VS::Menu::break_arts {
// decomp: _strings (_strings@src/MENU/MENU1.PRG/30.c)
std::uint16_t strings[kMenuStringHalfwords];

namespace {
constexpr std::size_t kActionNameBytes = 24;
constexpr std::size_t kAnimationCount = 11;
constexpr int kMenuItemTargetPosition = 180;

char ToStorageChar(std::uint8_t value) { return std::bit_cast<char>(value); }

std::optional<std::span<const std::uint8_t>> NullTerminated(
    const std::uint8_t* bytes, std::size_t size) {
  if (bytes == nullptr) {
    return std::nullopt;
  }
  const auto* const end = std::find(bytes, bytes + size, std::uint8_t{0});
  if (end == bytes + size) {
    return std::nullopt;
  }
  return std::span<const std::uint8_t>(
      bytes, static_cast<std::size_t>(end - bytes) + 1);
}

// A text reference's string up to its NUL, and its table from the string to
// the table's end: the row builder copies a fixed length from the start, as
// the original read past a short name into the next record.
struct ResolvedText {
  std::span<const std::uint8_t> terminated;
  std::span<const std::uint8_t> extent;
};

bool ValidAction(int action_id) {
  return action_id >= 0 && VS::Battle::ActionDefinitionAt(
                               static_cast<std::size_t>(action_id)) != nullptr;
}

template <class Table>
std::span<const std::uint8_t> TableBytes(const Table& table) {
  return {reinterpret_cast<const std::uint8_t*>(std::data(table)),
          sizeof(table)};
}

std::optional<ResolvedText> Within(std::span<const std::uint8_t> table,
                                   const void* start,
                                   std::size_t terminator_limit) {
  const auto offset = static_cast<std::size_t>(
      static_cast<const std::uint8_t*>(start) - table.data());
  const std::span<const std::uint8_t> extent = table.subspan(offset);
  const auto terminated =
      NullTerminated(extent.data(), std::min(terminator_limit, extent.size()));
  if (!terminated) {
    return std::nullopt;
  }
  return ResolvedText{.terminated = *terminated, .extent = extent};
}

std::optional<ResolvedText> Resolve(TextRef text) {
  switch (text.kind) {
    case TextKind::kMenuOffset: {
      if (text.value < 0 ||
          static_cast<std::size_t>(text.value) >= std::size(strings)) {
        return std::nullopt;
      }
      const auto table = TableBytes(strings);
      return Within(table, &strings[static_cast<std::size_t>(text.value)],
                    table.size());
    }
    case TextKind::kActionName: {
      if (text.value < 0) return std::nullopt;
      const auto* definition =
          VS::Battle::ActionDefinitionAt(static_cast<std::size_t>(text.value));
      if (definition == nullptr) return std::nullopt;
      return Within(TableBytes(definition->name), definition->name.data(),
                    kActionNameBytes);
    }
    case TextKind::kBattleMenuIndex: {
      const auto size = std::size(VS::Menu::menuStrings);
      if (text.value < 0 || static_cast<std::size_t>(text.value) >= size ||
          VS::Menu::menuStrings[static_cast<std::size_t>(text.value)] >= size) {
        return std::nullopt;
      }
      const auto table = TableBytes(VS::Menu::menuStrings);
      return Within(
          table,
          &VS::Menu::menuStrings[VS::Menu::menuStrings[static_cast<std::size_t>(
              text.value)]],
          table.size());
    }
  }
  return std::nullopt;
}

// The Break Arts screen's view of the menu framework it runs in: typed
// framework calls on the framework's own context, never the live wrappers
// (their scope would reload the menu state the caller already holds).
class FrameworkHost final : public Host {
 public:
  explicit FrameworkHost(Framework::Context& ctx) : ctx_(ctx) {}

  void Refuse(std::string_view reason) override {
    VS::Core::LogWarn("menu.break_arts", "{}", reason);
  }

  std::span<const std::uint16_t> MenuStrings() override { return strings; }
  std::span<const std::uint16_t> BattleMenuStrings() override {
    return VS::Menu::menuStrings;
  }
  std::uint16_t DaggerArtDescriptionIndex() const override {
    return menu1_strings::index::kDaggerArt1;
  }
  std::uint16_t ViewArtsNameOffset() const override {
    return menu1_strings::offset::kViewArts;
  }
  std::uint16_t ViewArtsDescriptionOffset() const override {
    return menu1_strings::offset::kViewArtsDesc;
  }
  std::uint16_t BreakArtsHeaderIndex() const override {
    return battle_menu_strings::index::kBreakArts;
  }
  std::optional<int> BreakArtActionId(int category, int tier) override {
    return VS::Battle::LiveBreakArtAction(category, tier);
  }

  std::optional<std::uint8_t> ActionCost(int action_id) override {
    const auto* definition = ValidAction(action_id)
                                 ? VS::Battle::ActionDefinitionAt(action_id)
                                 : nullptr;
    return definition != nullptr ? std::optional{definition->cost}
                                 : std::nullopt;
  }
  std::optional<std::uint32_t> ActionRestrictionFlags(int action_id) override {
    if (!ValidAction(action_id) || VS::Battle::characterState == nullptr) {
      return std::nullopt;
    }
    return static_cast<std::uint32_t>(
        VS::Battle::LiveActorActionRestrictionFlags(0, action_id));
  }
  std::optional<bool> ActionUnlocked(int action_id) override {
    const auto* definition = ValidAction(action_id)
                                 ? VS::Battle::ActionDefinitionAt(action_id)
                                 : nullptr;
    return definition != nullptr
               ? std::optional{VS::Battle::LiveActionUnlocked(action_id)}
               : std::nullopt;
  }
  bool ActionNameAvailable(int action_id) override {
    const auto* definition = ValidAction(action_id)
                                 ? VS::Battle::ActionDefinitionAt(action_id)
                                 : nullptr;
    return definition != nullptr && std::memchr(definition->name.data(), '\0',
                                                kActionNameBytes) != nullptr;
  }
  std::optional<int> EquippedWeaponMenuType() override {
    if (VS::Battle::characterState == nullptr) {
      return std::nullopt;
    }
    return MenuWeaponTypeFromEquippedCategory(
        VS::Battle::characterState->equipped_weapon_category);
  }
  std::optional<int> ArtsLearned(int category) override {
    if (category < 0 || static_cast<std::size_t>(category) >=
                            std::size(VS::State::artsStatus.arts_learned)) {
      return std::nullopt;
    }
    return VS::State::artsStatus.arts_learned[category];
  }
  std::optional<int> CategoryKills(int category) override {
    if (category < 0 ||
        static_cast<std::size_t>(category) >=
            std::size(VS::State::artsStatus.kills.weapon_category_kills)) {
      return std::nullopt;
    }
    return VS::State::artsStatus.kills.weapon_category_kills[category];
  }
  std::optional<int> PointRequirement(int category, int art_index) override {
    return VS::Battle::LiveBreakArtRequirement(category, art_index);
  }

  std::uint8_t CursorMemory() override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemory(std::uint8_t value) override {
    VS::Input::LiveSettings().cursor_memory = ToStorageChar(value);
  }
  bool RowsIdle() override { return Framework::AreMenuRowsIdle(ctx_); }
  int SelectedRow() override { return Framework::GetSelectedRow(ctx_); }
  int HighlightedRow() override { return Framework::HighlightedRow(ctx_); }
  std::span<const std::uint8_t> AnimationIndices() override {
    return std::span(VS::Menu::Framework::animationIndices)
        .first(kAnimationCount);
  }
  std::span<const std::uint8_t> RowAnimationSteps() override {
    return ctx_.tables.row_animation_steps;
  }

  bool SetMenuItem(const RowPlacement& placement, TextRef text) override {
    const auto value = Resolve(text);
    if (!value) {
      Refuse("Break Arts menu item text is unavailable or unterminated");
      return false;
    }
    // The framework reads up to its row terminator; a string that ends at
    // its NUL reads terminators after it.
    std::array<std::uint8_t, VS::Render::kTrustedEncodedTextBytes> copy{};
    copy.fill(static_cast<std::uint8_t>(VS::Render::kTextTerminator));
    std::copy_n(value->terminated.begin(),
                std::min(value->terminated.size(), copy.size() - 1),
                copy.begin());
    Framework::MenuRow& row =
        Framework::SetMenuItem(ctx_,
                               {.row = placement.row,
                                .x = placement.x,
                                .y = placement.y,
                                .w = placement.width,
                                .background_width = placement.background_width},
                               copy);
    row.state = Framework::RowState::kSlideX;
    row.target0 = kMenuItemTargetPosition;
    row.selected = 1;
    if (placement.icon >= 0) {
      row.row_icon = static_cast<std::uint8_t>(placement.icon);
    }
    return true;
  }
  bool CreateRows(int row_info, std::span<const Row> rows) override {
    if (rows.size() > kCategoryCount) {
      Refuse("Break Arts row count exceeds the live row buffer");
      return false;
    }
    std::array<Framework::RowText, kCategoryCount> texts{};
    std::array<std::int32_t, kCategoryCount> types{};
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const auto name = Resolve(rows[i].name);
      const auto description = Resolve(rows[i].description);
      if (!name || !description) {
        Refuse("Break Arts row text is unavailable or unterminated");
        return false;
      }
      texts[i] = {.name = name->extent, .description = description->extent};
      types[i] = rows[i].type;
    }
    Framework::CreateMenuRows(ctx_, static_cast<int>(rows.size()), row_info,
                              std::span(texts).first(rows.size()),
                              std::span(types).first(rows.size()));
    return true;
  }
  void SetActionCostText(int index, std::string_view text, int x,
                         int disabled) override {
    std::array<std::uint8_t, Framework::kTextHeaderBytes> copy{};
    std::copy_n(text.begin(), std::min(text.size(), copy.size() - 1),
                copy.begin());
    Framework::SetActionCostText(ctx_, index, copy, x, disabled);
  }
  void DrawCompactText(std::string_view text, std::uint32_t position) override {
    const std::string terminated(text);
    Render::DrawLiveCompactText(terminated.c_str(), static_cast<int>(position),
                                nullptr);
  }
  void SetDisplayActionCost(int enabled) override {
    ctx_.state.main_menu.display_action_cost =
        static_cast<std::uint8_t>(enabled);
  }
  void ClearRowsExcept(int row) override {
    Framework::ClearMenuExcept(ctx_, row);
  }
  void DismissInformationBox() override {
    Framework::DismissInformationBox(ctx_);
  }
  void InitializeInformationBox() override {
    Framework::InitializeInformationBox(ctx_);
  }
  void SetCommandLabel(Framework::MenuCommand command) override {
    Framework::SetCommandLabel(ctx_, command);
  }

 private:
  Framework::Context& ctx_;
};

int Close(Framework::Context& ctx, Framework::OwnedScreen<Screen>& screen,
          int state_index) {
  screen.Destroy();
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = Framework::ScreenOutcome::kClose,
       .screen = Framework::Submenu::kBreakArts});
}
}  // namespace

// decomp: MENU1.PRG vs_menu1_exec (src/MENU/MENU1.PRG/30.c:361).
int RunScreen(Framework::Context& ctx, Framework::OwnedScreen<Screen>& screen,
              int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    VS::Core::LogWarn("menu.break_arts", "Break Arts state {} outside the menu",
                      state_index);
    return 0;
  }
  std::uint8_t& byte =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  const auto step = static_cast<ScreenStep>(byte);
  if (step == ScreenStep::kNone) {
    return 0;
  }
  Screen* current = screen.Get();
  if (step == ScreenStep::kInit &&
      (current == nullptr || current->Suspended() ||
       current->Step() != ScreenStep::kInit)) {
    current = &screen.Enter(EntryFacts{
        .shortcut = ctx.state.shortcut_invoked != 0,
        .action_restrictions =
            static_cast<std::uint32_t>(ctx.state.action_restrictions)});
  } else if (step == ScreenStep::kArtsInitWithTitle && current != nullptr &&
             current->Suspended()) {
    current->Resume();
  } else if (current == nullptr || current->Suspended() ||
             current->Step() != step) {
    VS::Core::LogWarn("menu.break_arts",
                      "Break Arts state {} does not match its screen", byte);
    return Close(ctx, screen, state_index);
  }
  FrameworkHost host(ctx);
  const Framework::ScreenOutcome outcome = current->Update(host);
  if (outcome == Framework::ScreenOutcome::kRunning) {
    byte = static_cast<std::uint8_t>(current->Step());
    return 0;
  }
  const int action = current->SelectedAction();
  if (outcome != Framework::ScreenOutcome::kExecuteAction) {
    screen.Destroy();
  }
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = outcome,
       .screen = Framework::Submenu::kBreakArts,
       .action = action,
       .resume_step = static_cast<std::uint8_t>(ScreenStep::kArtsInitWithTitle),
       .selection_kind = kSelectionKind});
}
}  // namespace VS::Menu::break_arts
