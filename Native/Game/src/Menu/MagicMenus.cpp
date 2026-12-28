#include "Menu/MagicMenus.hpp"  // NOLINT(build/include): typed public API.

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/MagicText.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Menu::Magic {
namespace {
constexpr std::array<std::uint16_t, kSchoolCount> kDescriptionIndices = {
    12,
    30,
    36,
    54,
};
constexpr std::uint16_t kWarlockNames = 62;
constexpr std::array<std::uint8_t, 7> kRankedSpells = {
    106, 110, 114, 118, 122, 126, 130,
};
constexpr std::array<std::string_view, 5> kRankLabels = {
    "LV1", "LV2", "LV3", "LV4", "--",
};
constexpr int kSchoolStyle = 0x207;
constexpr int kNoRow = 40;
constexpr int kRankColumns = 4;
constexpr int kRankSpacing = 32;
constexpr int kRankTextX = 99;
constexpr int kLockedTextX = 102;
constexpr int kRankTextY = 103;
constexpr int kRankIconX = 96;
constexpr int kRankIconY = 100;
constexpr int kRankHeight = 16;
constexpr int kRankIconU = 192;
constexpr int kRankIconV = 112;
constexpr int kArrowX = 80;
constexpr int kArrowU = 80;
constexpr int kArrowV = 48;
constexpr int kArrowSize = 16;
constexpr int kFirstRankRow = 20;
constexpr int kRankRows = 10;
constexpr int kDimBrightness = 64;
constexpr std::uint8_t kBlinkMask = 15;
constexpr std::uint32_t kLockedTint = 0x602000;
constexpr std::uint32_t kGrayScale = 0x010101;
constexpr unsigned kUvShift = 8;

std::optional<int> Refuse(MenuHost& host, std::string_view reason) {
  host.Refuse(reason);
  return std::nullopt;
}

bool Ranked(int action) {
  return std::ranges::find(kRankedSpells, action) != kRankedSpells.end();
}

void CloseSpellMenu(MenuHost& host) {
  host.ClearRows(kNoRow);
  host.DismissInformation();
  host.SetCommand(Framework::MenuCommand::kNone);
}

bool InitializeRows(School school, SpellMenuState& state, MenuHost& host) {
  const auto school_index = static_cast<std::size_t>(school);
  const auto ids = host.SpellIds(school);
  const auto& strings = Content::kMagicTextIds;
  const std::size_t count = kSpellCounts[school_index];
  const auto description = kDescriptionIndices[school_index];
  if (ids.size() < count) {
    host.Refuse("Magic spell action list is truncated");
    return false;
  }
  std::array<SpellCandidate, AvailableSpellList::kCapacity> candidates{};
  for (std::size_t i = 0; i < count; ++i) {
    const auto unlocked = host.SpellUnlocked(ids[i]);
    if (!unlocked) {
      host.Refuse("Magic spell action is unavailable");
      return false;
    }
    candidates[i] = {static_cast<std::uint8_t>(i), ids[i], *unlocked};
  }
  const auto available =
      BuildAvailableSpellList(std::span(candidates).first(count));
  if (!available) {
    host.Refuse("Magic spell list exceeds its capacity");
    return false;
  }
  std::array<SpellRow, AvailableSpellList::kCapacity> rows{};
  std::array<int, AvailableSpellList::kCapacity> types{};
  for (std::size_t row = 0; row < available->count; ++row) {
    const auto spell = available->spells[row];
    const auto flags = host.SpellRestrictions(spell.action_id);
    if (!flags) {
      host.Refuse("Magic spell restriction source is unavailable");
      return false;
    }
    if (school == School::kWarlock) {
      rows[row].name_id = strings.at(kWarlockNames + spell.source_index);
    } else {
      rows[row].action = spell.action_id;
    }
    rows[row].help_id = strings.at(description + spell.source_index);
    types[row] = *flags != 0 ? 1 : 0;
  }
  ApplyGlobalSpellRestrictions(*available, types,
                               std::bit_cast<int>(host.ActionRestrictions()));
  for (std::size_t row = 0; row < available->count; ++row) {
    rows[row].type = types[row];
  }
  const auto previous_cursor = host.CursorMemory();
  if (state.remember_cursor) {
    host.SetCursorMemory(1);
  }
  const bool created = host.CreateRows(kSchoolStyle + static_cast<int>(school),
                                       std::span(rows).first(available->count));
  host.SetCursorMemory(previous_cursor);
  if (!created) {
    return false;
  }
  // Retain unused entries as the original statics do, but never index them.
  std::copy_n(available->spells.begin(), available->count,
              state.available.spells.begin());
  state.available.count = available->count;
  state.step = SpellMenuStep::kInput;
  return true;
}

std::optional<int> AvailableAction(int row, const SpellMenuState& state,
                                   MenuHost& host) {
  if (row < 0 || state.available.count > state.available.spells.size() ||
      static_cast<std::size_t>(row) >= state.available.count) {
    return Refuse(host, "Magic selected or highlighted row is not populated");
  }
  return state.available.spells[static_cast<std::size_t>(row)].action_id;
}

std::optional<int> HandleInput(School school, SpellMenuState& state,
                               MenuHost& host) {
  // ADDIU wraps all 32 bits before the original signed branch.
  const int selection = std::bit_cast<std::int32_t>(
      static_cast<std::uint32_t>(host.SelectedRow()) + 1U);
  if (selection == 0) {
    state.selection = 0;
    auto action = AvailableAction(host.HighlightedRow(), state, host);
    if (!action) {
      return std::nullopt;
    }
    if (school == School::kWarlock && Ranked(*action)) {
      const auto unlocked = host.SpellUnlocked(*action + 1);
      if (!unlocked) {
        return Refuse(host, "Magic next spell rank is unavailable");
      }
      if (*unlocked) {
        *action = -*action;
      }
    }
    return host.SpellCost(*action) ? std::optional<int>{0} : std::nullopt;
  }
  std::optional<int> action;
  bool ranks = false;
  if (selection > 0) {
    action = AvailableAction(selection - 1, state, host);
    if (!action) {
      return std::nullopt;
    }
    if (school == School::kWarlock && Ranked(*action)) {
      const auto unlocked = host.SpellUnlocked(*action + 1);
      if (!unlocked) {
        return Refuse(host, "Magic next spell rank is unavailable");
      }
      ranks = *unlocked;
    }
  }
  state.selection = selection;
  host.DisplayCost(false);
  if (host.ShortcutInvoked() != 0 && state.selection == -1) {
    state.selection = -2;
  }
  if (state.selection == -1) {
    host.ClearRows(0);
  } else {
    if (action) {
      state.selection = *action;
    }
    if (ranks) {
      host.FlyOutRows(host.ReadRankCursor().scroll, 2);
      host.DisplayCost(true);
      state.step = SpellMenuStep::kInitRanks;
      return 0;
    }
    CloseSpellMenu(host);
  }
  state.step = SpellMenuStep::kReturn;
  return 0;
}

std::optional<int> InitializeRanks(SpellMenuState& state, MenuHost& host) {
  if (!host.RowsIdle()) {
    return 0;
  }
  if (!Ranked(state.selection)) {
    return Refuse(host, "Magic rank selection has no ranked base spell");
  }
  std::uint8_t count = 2;
  const auto third = host.SpellUnlocked(state.selection + 2);
  if (!third) {
    return Refuse(host, "Magic third spell rank is unavailable");
  }
  if (*third) {
    const auto fourth = host.SpellUnlocked(state.selection + kRankColumns - 1);
    if (!fourth) {
      return Refuse(host, "Magic fourth spell rank is unavailable");
    }
    count =
        static_cast<std::uint8_t>(*fourth ? kRankColumns : kRankColumns - 1);
  }
  const auto cursor = host.ReadRankCursor();
  host.SetRankCount(count);
  if (cursor.selected >= count) {
    host.SetRankSelection(static_cast<std::uint8_t>(count - 1U));
  }
  state.blink = 0;
  state.step = SpellMenuStep::kRanks;
  return 0;
}

void DrawRankColumn(RankPanel& panel, const RankTarget& target, int level,
                    RankCursor cursor, std::uint8_t blink) {
  const bool locked = level >= cursor.count;
  const bool highlighted = level <= cursor.selected;
  const auto label = kRankLabels.at(locked ? kRankColumns : level);
  const int offset = level * kRankSpacing;
  const auto glyphs = Render::LayoutCompactText(
      *target.font, label,
      Render::PackScreenWord((locked ? kLockedTextX : kRankTextX) + offset,
                             kRankTextY));
  for (auto glyph = glyphs.rbegin(); glyph != glyphs.rend(); ++glyph) {
    auto& draw = panel.labels.emplace_back(target.art.Sprite(
        {.palette = Render::InterfacePalette::kStatWord, .uv = glyph->uv},
        glyph->sprite));
    draw.material.semi_transparent = true;
    draw.material.native_texture = target.art.Material(
        Render::InterfaceSheet::kHud, Render::InterfacePalette::kStatWord,
        Render::BlendMode::kAdd);
  }
  const auto palette = highlighted ? Render::InterfacePalette::kPointer
                                   : Render::InterfacePalette::kRowIcon;
  const auto brightness =
      highlighted ? target.brightness[blink] : kDimBrightness;
  panel.icons.push_back(target.art.Rectangle(
      {.palette = palette, .uv = kRankIconU | (kRankIconV << kUvShift)},
      {static_cast<std::int16_t>(kRankIconX + offset), kRankIconY, kRankSpacing,
       kRankHeight},
      locked ? kLockedTint
             : static_cast<std::uint32_t>(brightness) * kGrayScale));
}

void DrawRankArrows(RankPanel& panel, const Render::InterfaceArt& art) {
  constexpr Render::InterfaceSample kArrow{
      .palette = Render::InterfacePalette::kPointer,
      .uv = kArrowU | (kArrowV << kUvShift)};
  panel.icons.push_back(
      art.Rectangle(kArrow, {kArrowX, kRankIconY, kArrowSize, kArrowSize}));
  constexpr int kRightX = kRankIconX + kRankColumns * kRankSpacing;
  auto& right = panel.icons.emplace_back(
      art.Rectangle(kArrow, {kRightX, kRankIconY, kArrowSize, kArrowSize}));
  for (auto& corner : right.corners) {
    corner.u = static_cast<std::uint16_t>(kArrowU + kArrowSize - 1 -
                                          (corner.x - kRightX));
  }
}

std::optional<int> HandleRanks(SpellMenuState& state, MenuHost& host) {
  auto cursor = host.ReadRankCursor();
  const auto input = host.ReadRankInput();
  if (input.quit) {
    host.PlaySound(MenuSound::kLeave);
    host.DisplayCost(false);
    CloseSpellMenu(host);
    state.selection = -2;
    state.step = SpellMenuStep::kReturn;
    return 0;
  }
  if (input.back) {
    host.PlaySound(MenuSound::kLeave);
    for (int row = kFirstRankRow; row < kFirstRankRow + kRankRows; ++row) {
      host.FlyOutRow(row);
    }
    state.step = SpellMenuStep::kInit;
    return 0;
  }
  if (!Ranked(state.selection) || cursor.count < 2 ||
      cursor.count > kRankColumns || cursor.selected >= cursor.count ||
      state.blink > kBlinkMask) {
    return Refuse(host, "Magic rank cursor or base spell is invalid");
  }
  if (input.confirm) {
    const auto flags =
        host.SpellRestrictions(state.selection + cursor.selected);
    if (!flags) {
      return Refuse(host, "Magic rank restriction source is unavailable");
    }
    if (*flags == 0) {
      host.PlaySound(MenuSound::kSelect);
      host.DisplayCost(false);
      CloseSpellMenu(host);
      state.step = SpellMenuStep::kReturn;
      state.selection += cursor.selected;
      return 0;
    }
    host.PlaySound(MenuSound::kInvalid);
  }
  if (input.right && cursor.selected < cursor.count - 1) {
    ++cursor.selected;
  }
  if (input.left && cursor.selected > 0) {
    --cursor.selected;
  }
  if (cursor.selected != host.ReadRankCursor().selected) {
    host.PlaySound(MenuSound::kChange);
    host.SetRankSelection(cursor.selected);
  }
  if (!host.SpellCost(state.selection + cursor.selected)) {
    return std::nullopt;
  }
  auto target = host.RankDrawing();
  if (!target || target->brightness.size() <= kBlinkMask || !target->font) {
    return Refuse(host, "Magic rank drawing target or font tables are missing");
  }
  RankPanel panel;
  panel.icons.reserve(kRankColumns + 2);
  panel.labels.reserve(kRankColumns * kRankLabels.front().size());
  for (int level = 0; level < kRankColumns; ++level) {
    DrawRankColumn(panel, *target, level, cursor, state.blink);
  }
  DrawRankArrows(panel, target->art);
  if (!host.SubmitRanks(panel)) {
    return Refuse(host, "Magic rank layers refused");
  }
  state.blink = static_cast<std::uint8_t>((state.blink + 1U) & kBlinkMask);
  return 0;
}

std::optional<int> UpdateSchool(School school, unsigned int init,
                                SpellMenuState& state, MenuHost& host) {
  if (init != 0) {
    state.remember_cursor = init == 2;
    host.FlyOutRows(static_cast<int>(school), 1);
    state.step = SpellMenuStep::kInit;
    return 0;
  }
  switch (state.step) {
    case SpellMenuStep::kInit:
      if (host.ShortcutInvoked() == 0 && !host.RowsIdle()) {
        return 0;
      }
      return InitializeRows(school, state, host) ? std::optional<int>{0}
                                                 : std::nullopt;
    case SpellMenuStep::kInput:
      return HandleInput(school, state, host);
    case SpellMenuStep::kReturn:
      return host.RowsIdle() ? state.selection : 0;
    case SpellMenuStep::kInitRanks:
      if (school == School::kWarlock) {
        return InitializeRanks(state, host);
      }
      break;
    case SpellMenuStep::kRanks:
      if (school == School::kWarlock) {
        return HandleRanks(state, host);
      }
      break;
  }
  return Refuse(host, "Magic school state is invalid");
}
}  // namespace

// decomp: warlockMagicMenu (src/MENU/MENU0.PRG/84.c:177; was
// _warlockMagicMenu).
std::optional<int> UpdateWarlockMenu(unsigned int init, SpellMenuState& state,
                                     MenuHost& host) {
  return UpdateSchool(School::kWarlock, init, state, host);
}
// decomp: shamanMagicMenu (src/MENU/MENU0.PRG/84.c:525; was _shamanMagicMenu).
std::optional<int> UpdateShamanMenu(unsigned int init, SpellMenuState& state,
                                    MenuHost& host) {
  return UpdateSchool(School::kShaman, init, state, host);
}
// decomp: sorcererMagicMenu (src/MENU/MENU0.PRG/84.c:628; was
// _sorcererMagicMenu).
std::optional<int> UpdateSorcererMenu(unsigned int init, SpellMenuState& state,
                                      MenuHost& host) {
  return UpdateSchool(School::kSorcerer, init, state, host);
}
// decomp: enchanterMagicMenu (src/MENU/MENU0.PRG/84.c:729; was
// _enchanterMagicMenu).
std::optional<int> UpdateEnchanterMenu(unsigned int init, SpellMenuState& state,
                                       MenuHost& host) {
  return UpdateSchool(School::kEnchanter, init, state, host);
}
}  // namespace VS::Menu::Magic
