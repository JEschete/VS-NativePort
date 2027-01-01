// Hand-maintained (tools/port/owned.csv).
#include "Menu/Framework/EquipmentDetails.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Battle/StatValues.hpp"
#include "Content/ItemHelpText.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Menu::Framework {
namespace {
constexpr std::uint32_t kPadUp = 0x1000;
constexpr std::uint32_t kPadRight = 0x2000;
constexpr std::uint32_t kPadDown = 0x4000;
constexpr std::uint32_t kPadLeft = 0x8000;
constexpr std::uint32_t kPadSquare = 0x80;
constexpr int kDirectionUp = 1;
constexpr int kDirectionDown = 2;
constexpr int kDirectionLeft = 3;
constexpr int kDirectionRight = 4;

// vs_mainMenu_equipmentStats' layout.
constexpr std::size_t kClassStats = 0;
constexpr std::size_t kAffinityStats = 16;
constexpr std::size_t kClassAffinityStats = 32;
constexpr std::size_t kTypeStats = 32;
constexpr std::size_t kDamageTypeStat = 36;
constexpr std::size_t kComparisonEnabledStat = 63;
constexpr std::size_t kTotalsSetStride = 8;

// The detail screen's elements (vs_mainMenu_statusViewNavigationMap): the
// DP (0) and PP (1) gauges, the stat page's rows (2-8), the item and its
// component rows (9-14), the unused element 15, range and risk (16-17) and
// strength, intelligence and agility (18-20).
constexpr int kLastGaugeElement = 1;
constexpr int kFirstStatPageElement = 2;
constexpr int kLastStatPageElement = 8;
constexpr int kLastShieldGemElement = 12;
constexpr int kFirstWeaponGemElement = 12;
constexpr int kLastComponentElement = 14;
constexpr int kUnusedElement = 15;
constexpr int kFirstRangeElement = 16;
constexpr int kFirstPrimaryElement = 18;
constexpr int kShieldFirstGemElement = 10;
constexpr std::uint32_t kStatPageElementSpan = 14;
constexpr std::uint32_t kShieldSlotNudgeSpan = 2;
constexpr std::uint32_t kShieldSlotNudge = 7;
constexpr int kElement15Shift = 20;
constexpr std::uint8_t kGaugeElementsSubtypes = 0xB;
constexpr std::uint8_t kPpElementSubtypes = 0x1B;
constexpr std::uint8_t kRangeRiskSubtypes = 3;
constexpr std::uint8_t kAttackSubtypes = 7;
constexpr std::uint8_t kDefenseSubtypes = 0x18;
constexpr int kSubtypeBits = 7;
// vs_mainMenu_renderStatusView's dispatch: one description per subtype bit.
constexpr int kWeaponBit = 0;
constexpr int kBladeBit = 1;
constexpr int kGripBit = 2;
constexpr int kShieldBit = 3;
constexpr int kArmorBit = 4;
constexpr int kAccessoryBit = 5;

// The detail screen's menu rows: the item at 10, its components from 11.
constexpr int kDetailMenuRowBase = 10;
constexpr int kFirstComponentMenuRow = 11;
constexpr int kLastComponentMenuRow = 15;
constexpr int kWeaponBladeRow = 1;
constexpr int kWeaponGripRow = 2;
constexpr int kWeaponFirstGemRow = 3;
constexpr int kWeaponLastGemRow = 5;
constexpr int kShieldFirstGemRow = 1;
constexpr int kShieldLastGemRow = 3;

constexpr std::uint8_t kAccessoryCategory = 7;
constexpr std::uint32_t kEquippedLimbs = 5;
constexpr int kDpPercent = 100;
constexpr int kDpRounding = 99;

// vs_mainMenu_drawClassAffinityType's panel and page turn.
constexpr std::uint8_t kPanelSlideSteps = 10;
constexpr int kPanelSlidePitch = 24;
constexpr int kStatPagesCycle = 4;
constexpr std::uint32_t kStatPageMask = 3;

// _renderStatPage's layout.
constexpr int kStatRowPitch = 16;
constexpr int kStatRowShift = 4;
constexpr int kStatRowTop = 64;
constexpr int kClassRowsHeight = 0x60;
constexpr int kAffinityRowsHeight = 0x70;
constexpr int kTypeRowsHeight = 48;
constexpr std::size_t kHighestAffinityRows = 7;
constexpr int kNoHighestAffinity = 0xFFFF;
constexpr std::size_t kClassComparison = 48;
constexpr std::size_t kAffinityComparison = 56;
constexpr std::size_t kDisplayedTypes = 33;
constexpr int kStatNumberX = 88;
constexpr int kStatComparisonX = 0xA4;
constexpr int kStatHeaderX = 0x40;
constexpr std::uint32_t kStatHeadersPerPage = 8;
constexpr int kBarOriginX = 116;
constexpr int kBarFrameTop = 0x42;
constexpr int kBarFrameBottom = 0x45;
constexpr int kBarShadowBottom = 0x47;
constexpr std::uint32_t kBarFrameColor = 0xD0E030;
constexpr std::uint32_t kBarShadowColor = 0x978918;
constexpr int kBarScale = 24;
constexpr int kBarPercent = 100;
constexpr int kBarLines = 4;
constexpr int kPositiveBarTop = 66;
constexpr int kNegativeBarBottom = 0x45;
// decomp: local statics of renderStatPage (src/MENU/MAINMENU.PRG/C48.c:811; was
// _renderStatPage, src/MENU/MAINMENU.PRG/C48.c:831): vs_getRGB0(LineF2, r, g,
// b) words.
constexpr std::array<std::uint32_t, kBarLines> kPositiveBarColors{
    0x817318,
    0xD0E030,
    0xD0E030,
    0x817318,
};
constexpr std::array<std::uint32_t, kBarLines> kNegativeBarColors{
    0x693F6E,
    0x9F78DC,
    0x9F78DC,
    0x693F6E,
};
constexpr int kBackgroundLeftEdge = 97;
constexpr int kBackgroundInnerEdge = 142;
constexpr int kBackgroundOuterEdge = 145;
constexpr int kInnerBackgroundFirst = 2;
constexpr int kInnerBackgroundEnd = 6;
constexpr int kOuterBackgroundEnd = 8;
constexpr std::uint32_t kInnerBackgroundColor = 0x330500;
constexpr std::uint32_t kOuterBackgroundColor = 0x5D3200;
constexpr int kGradientLines = 11;
constexpr int kGradientRight = 0x60;
constexpr int kPromptX = 24;
constexpr int kPromptY = 48;
constexpr int kPromptWidth = 135;
constexpr int kPromptHeight = 12;
constexpr int kSquareIconX = 16;
constexpr int kSquareIconY = 46;
constexpr int kHeaderX = 0x22;
constexpr int kHeaderY = 0x30;
constexpr std::uint8_t kFontStyleEscape = 0xFB;
constexpr int kFontStyleBias = 4;
constexpr std::uint8_t kEnabledPagePalette = 0;
constexpr std::uint8_t kDisabledPagePalette = 3;
constexpr std::uint8_t kCurrentPagePalette = 1;

// decomp: local statics of renderStatPage (src/MENU/MAINMENU.PRG/C48.c:789; was
// _renderStatPage, src/MENU/MAINMENU.PRG/C48.c:882): the header texts (null
// between the pages) and the page tabs, whose font style bytes 1, 11 and 24
// mark the class, affinity and type tabs.
constexpr std::array<const char*, 19> kStatHeaders{
    "#HUMAN", "#BEAST", "#UNDEAD", "#PHANTOM",  "#DRAGON",
    "#EVIL",  nullptr,  nullptr,   "#PHYSICAL", "#AIR",
    "#FIRE",  "#EARTH", "#WATER",  "#LIGHT",    "#DARK",
    nullptr,  "#BLUNT", "#EDGED",  "#PIERCING",
};
constexpr std::array<std::uint8_t, 29> kStatPageTabs{
    0xFB, 0x00, 0x0C, 0x15, 0x0A, 0x1C, 0x1C, 0xFB, 0x00, 0xA1,
    0xFB, 0x00, 0x0A, 0x0F, 0x0F, 0x12, 0x17, 0x12, 0x1D, 0x22,
    0xFB, 0x00, 0xA1, 0xFB, 0x00, 0x1D, 0x22, 0x19, 0x0E,
};
constexpr std::array<std::size_t, 3> kStatPageTabStyles{1, 11, 24};

// vs_mainMenu_renderEquipStats' panel.
constexpr std::uint32_t kPrimaryPanelOrigin = PackXy(248, 126);
constexpr std::uint32_t kPrimaryPanelLine = PackXy(0, 10);
constexpr std::uint32_t kPrimaryPanelSkip = PackXy(0, 20);
constexpr std::uint32_t kPanelHeaderX = 4;
constexpr std::uint32_t kPanelOriginalX = 28;
constexpr std::uint32_t kPanelEquippedX = 60;
constexpr std::uint32_t kWideColumnPitch = 64;
constexpr int kStockNumberMinimum = -99;
constexpr int kStockNumberMaximum = 999;
constexpr int kSmallStatFont = 0;
constexpr std::uint32_t kSmallStatGlyphWidth = 6;
constexpr std::uint32_t kSmallStatDigitAdvance = 5;
constexpr std::uint32_t kSmallStatSignGap = 2;
constexpr std::uint32_t kDecimalRadix = 10;
constexpr int kPrimarySlideShift = 5;
constexpr int kPrimarySlideEnd = 8;
constexpr int kPrimarySlideBase = 15;
constexpr int kPrimarySlidePerStep = 4;
// vs_mainMenu_strIntAgi's values the primary stats compare with.
constexpr std::size_t kComparedPrimaryStats = kPrimaryStats + 1;
constexpr std::size_t kPrimaryKnown = 3;
constexpr std::size_t kRangeRiskShown = 3;
constexpr std::size_t kComparisonActor = 3;
constexpr std::uint8_t kActorMask = 0xF;
constexpr int kBattleActorCount = 16;
constexpr std::size_t kAttackStatNames = 4;
constexpr std::size_t kDefenseStatNames = 8;
// decomp: local statics of vs_mainMenu_renderEquipStats
// (src/MENU/MAINMENU.PRG/C48.c:1074, src/MENU/MAINMENU.PRG/C48.c:1096).
constexpr std::array<const char*, 2> kRangeRiskNames{"#RANGE", "#RISK"};
constexpr std::array<const char*, 11> kPrimaryStatNames{
    "#STRENGTH",    "#INTELLIGENCE", "#AGILITY", nullptr,
    "#ATTACK/STR",  "#ATTACK/INT",   "#AGILITY", nullptr,
    "#DEFENSE/STR", "#DEFENSE/INT",  "#AGILITY",
};
constexpr std::array<const char*, kPrimaryStats> kWidePrimaryNames{
    "#STR",
    "#INT",
    "#AGI",
};
constexpr std::array<const char*, 2> kWideRangeRiskNames{"#RNG", "#RSK"};

// vs_mainMenu_renderDpPpBars' layout.
constexpr std::uint16_t kBarsShown = 5;
constexpr std::uint8_t kBarsSlideIn = 0;
constexpr std::uint8_t kBarsSlideOut = 1;
constexpr std::uint8_t kBarsStatic = 2;
constexpr int kBarsStateShift = 2;
constexpr std::uint8_t kBarsTargetMask = 3;
constexpr int kBarsPitch = 8;
constexpr std::uint32_t kBarsLabelLift = PackXy(0, -1);
constexpr std::uint32_t kDpLabelX = 10;
constexpr std::uint32_t kPpLabelX = 80;
constexpr std::uint32_t kDpNumberX = 66;
constexpr std::uint32_t kPpNumberX = 136;
constexpr std::uint32_t kCurrentNumberOffset = PackXy(-7, -2);
constexpr int kMaxFont = 0;
constexpr int kCurrentFont = 1;
constexpr int kSeparatorFont = 2;
constexpr int kDpGaugeColor = 0;
constexpr int kPpGaugeColor = 1;
constexpr int kGaugeWidthShift = 6;

[[nodiscard]] std::uint32_t Half(int value) {
  return static_cast<std::uint32_t>(value) & kHalfwordMask;
}

[[nodiscard]] std::uint32_t Line(int y) {
  return static_cast<std::uint32_t>(y) << kHalfwordShift;
}

template <typename Classes, typename Affinities>
void CopyPartClassAffinity(EquipmentDetailsState& state, const Classes& classes,
                           const Affinities& affinities) {
  // The parts' class and affinity values are signed bytes (lb), widened
  // with their sign.
  for (std::size_t i = 0; i < kAffinityStats; ++i) {
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    state.stats[kClassStats + i] = classes[i % classes.size()];
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    state.stats[kAffinityStats + i] = affinities[i % affinities.size()];
  }
}

void CopyClassAffinityTotals(EquipmentDetailsState& state,
                             const Items::ClassAffinityCurrent& totals) {
  std::size_t stat = kClassStats;
  for (const auto& set : totals.classes) {
    for (const std::int16_t value : set) {
      state.stats[stat++] = value;
    }
  }
  for (const auto& set : totals.affinities) {
    for (const std::int16_t value : set) {
      state.stats[stat++] = value;
    }
  }
  static_assert(sizeof(Items::ClassAffinityCurrent) ==
                kClassAffinityStats * sizeof(std::int16_t));
}

template <typename Types>
void CopyTypes(EquipmentDetailsState& state, const Types& types) {
  // The type values are signed bytes (lb), widened with their sign.
  for (std::size_t i = 0; i < types.size(); ++i) {
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    state.stats[kTypeStats + i] = static_cast<std::int16_t>(types[i]);
  }
}

void SetBaseStats(EquipmentDetailsState& state,
                  const Items::LoadoutAttributes& attributes) {
  state.primary[kComparedPrimaryStats] = attributes.base_strength;
  state.primary[kComparedPrimaryStats + 1] = attributes.base_intelligence;
  state.primary[kComparedPrimaryStats + 2] = attributes.base_agility;
}

void SetCurrentStats(EquipmentDetailsState& state,
                     const Items::LoadoutAttributes& attributes, int known) {
  SetPrimaryStats(state,
                  {attributes.current_strength, attributes.current_intelligence,
                   attributes.current_agility, known});
}

std::optional<Items::ItemHandle> ItemReference(
    const Items::InventoryModel* inventory, Items::InventoryTable table,
    int reference) {
  if (inventory == nullptr || reference < 1 ||
      reference > inventory->Policy().Capacity(table)) {
    return std::nullopt;
  }
  return inventory->HandleAt(table, static_cast<std::size_t>(reference - 1));
}

std::uint16_t ItemToken(int reference) {
  return std::in_range<std::uint16_t>(reference)
             ? static_cast<std::uint16_t>(reference)
             : 0;
}

std::optional<Items::WeaponLoadout> WeaponLoadoutOf(
    EquipmentDetailsContext& ctx, int weapon) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kWeapon, weapon);
  const auto* record =
      inventory != nullptr && handle ? inventory->Weapon(*handle) : nullptr;
  if (record == nullptr || !handle) {
    ctx.host.Refuse("weapon stats of a weapon past the table");
    return std::nullopt;
  }
  auto loadout = record->equipped ? ctx.host.EquippedWeapon(*handle)
                                  : rows.InventoryWeaponLoadout(*handle);
  if (!loadout || loadout->inventory_item != *handle) {
    ctx.host.Refuse("weapon stats without the weapon's loadout");
    return std::nullopt;
  }
  return loadout;
}

std::optional<Items::ShieldLoadout> ShieldLoadoutOf(
    EquipmentDetailsContext& ctx, int shield) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kShield, shield);
  const auto* record =
      inventory != nullptr && handle ? inventory->Shield(*handle) : nullptr;
  if (record == nullptr || !handle) {
    ctx.host.Refuse("shield stats of a shield past the table");
    return std::nullopt;
  }
  auto loadout = record->equipped ? ctx.host.EquippedShield(*handle)
                                  : rows.InventoryShieldLoadout(*handle);
  if (!loadout || loadout->inventory_item != *handle) {
    ctx.host.Refuse("shield stats without the shield's loadout");
    return std::nullopt;
  }
  return loadout;
}

std::optional<Items::ArmorLoadout> ArmorLoadoutOf(EquipmentDetailsContext& ctx,
                                                  int armor) {
  const auto* inventory = ctx.host.Rows().Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kArmor, armor);
  const auto* record =
      inventory != nullptr && handle ? inventory->Armor(*handle) : nullptr;
  if (record == nullptr || !handle) {
    ctx.host.Refuse("armor stats of an armor past the table");
    return std::nullopt;
  }
  const std::uint32_t limb = static_cast<std::uint32_t>(record->worn_limb) - 1U;
  auto loadout = limb < kEquippedLimbs
                     ? ctx.host.EquippedArmor(*handle)
                     : ctx.host.InventoryArmorLoadout(*handle);
  if (!loadout || loadout->inventory_item != *handle) {
    ctx.host.Refuse("armor stats without the armor's loadout");
    return std::nullopt;
  }
  return loadout;
}

// A native gem socket's row and stats; no gem resets the stats.
std::optional<TextRef> SelectGemDetail(EquipmentDetailsContext& ctx,
                                       std::optional<std::uint16_t> gem) {
  if (!gem) {
    ResetEquipmentStats(ctx.state, ctx.display);
    return std::nullopt;
  }
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const int reference = static_cast<int>(*gem) + 1;
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kGem, reference);
  const auto* record =
      inventory != nullptr && handle ? inventory->Gem(*handle) : nullptr;
  if (record == nullptr) {
    ctx.host.Refuse("detail row of a gem past the table");
    return std::nullopt;
  }
  auto description = FormatPartRow(rows, *record, rows.StringBuffer());
  SetGemStats(ctx, reference);
  return description.Detail();
}

std::optional<TextRef> SelectWeaponComponent(
    EquipmentDetailsContext& ctx, const Items::InventoryModel& inventory,
    Items::ItemHandle handle, const Items::WeaponItem& weapon, int row) {
  auto& rows = ctx.host.Rows();
  if (row == 0) {
    return FormatInventoryWeaponRow(rows, handle, rows.StringBuffer()).Detail();
  }
  if (row == kWeaponBladeRow) {
    UpdateDpPpBars(ctx, dp_pp_bars::kBoth | dp_pp_bars::kStatic);
    const auto blade_handle =
        inventory.HandleAt(Items::InventoryTable::kBlade, weapon.blade);
    const auto* blade = blade_handle ? inventory.Blade(*blade_handle) : nullptr;
    if (blade == nullptr) {
      ctx.host.Refuse("detail row of a blade past the table");
      return std::nullopt;
    }
    auto description = FormatPartRow(rows, *blade, rows.StringBuffer());
    SetBladeStats(ctx, static_cast<int>(weapon.blade) + 1);
    return description.Detail();
  }
  UpdateDpPpBars(ctx, dp_pp_bars::kStatic);
  if (row != kWeaponGripRow) {
    return SelectGemDetail(
        ctx, weapon.gems[static_cast<std::size_t>(row - kWeaponFirstGemRow)]);
  }
  const auto grip_handle =
      inventory.HandleAt(Items::InventoryTable::kGrip, weapon.grip);
  const auto* grip = grip_handle ? inventory.Grip(*grip_handle) : nullptr;
  if (grip == nullptr) {
    ctx.host.Refuse("detail row of a grip past the table");
    return std::nullopt;
  }
  auto description = FormatPartRow(rows, *grip, rows.StringBuffer());
  SetGripStats(ctx, static_cast<int>(weapon.grip) + 1);
  return description.Detail();
}

[[nodiscard]] bool IsComponentElementReachable(EquipmentDetailsContext& ctx,
                                               int element) {
  const auto& state = ctx.state;
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  if (element <= kLastShieldGemElement &&
      (state.subtype & equipment_subtype::kShield) != 0 && state.item != 0) {
    const int slot = element - kShieldFirstGemElement;
    if (slot < 0) {
      return true;
    }
    const auto handle =
        ItemReference(inventory, Items::InventoryTable::kShield, state.item);
    const auto* shield =
        inventory != nullptr && handle ? inventory->Shield(*handle) : nullptr;
    if (shield == nullptr) {
      ctx.host.Refuse("detail element of a shield past the table");
      return false;
    }
    return slot < shield->base.gem_capacity;
  }
  if ((state.subtype & equipment_subtype::kWeapon) != 0 && state.item != 0) {
    const int slot = element - kFirstWeaponGemElement;
    if (slot < 0) {
      return true;
    }
    const auto handle =
        ItemReference(inventory, Items::InventoryTable::kWeapon, state.item);
    const auto* weapon =
        inventory != nullptr && handle ? inventory->Weapon(*handle) : nullptr;
    const auto grip_handle =
        weapon != nullptr
            ? inventory->HandleAt(Items::InventoryTable::kGrip, weapon->grip)
            : std::nullopt;
    const auto* grip = inventory != nullptr && grip_handle
                           ? inventory->Grip(*grip_handle)
                           : nullptr;
    if (grip == nullptr) {
      ctx.host.Refuse("detail element of a weapon past the tables");
      return false;
    }
    return slot < grip->gem_capacity;
  }
  return element == kFirstDetailElement;
}

[[nodiscard]] int InputDirection(std::uint32_t repeat) {
  if ((repeat & kPadUp) != 0) {
    return kDirectionUp;
  }
  if ((repeat & kPadDown) != 0) {
    return kDirectionDown;
  }
  if ((repeat & kPadLeft) != 0) {
    return kDirectionLeft;
  }
  return (repeat & kPadRight) != 0 ? kDirectionRight : 0;
}

// The element `direction` leads to from `element`; nothing past the map.
std::optional<std::uint8_t> NavigateFrom(EquipmentDetailsContext& ctx,
                                         std::uint8_t element, int direction) {
  const auto& map = ctx.display.navigation;
  if (element >= map.size() || direction < kDirectionUp ||
      direction > kDirectionRight) {
    ctx.host.Refuse("detail navigation past the map");
    return std::nullopt;
  }
  const std::uint8_t next =
      map[element][static_cast<std::size_t>(direction - 1)];
  if (next >= map.size()) {
    ctx.host.Refuse("detail navigation to an element past the map");
    return std::nullopt;
  }
  return next;
}

// Steps one element at a time until one is reachable.
bool StepToReachableElement(EquipmentDetailsContext& ctx, int step) {
  auto& selected = ctx.state.selected;
  for (std::size_t tries = 0; tries <= kStatusViewElementCount; ++tries) {
    selected = static_cast<std::uint8_t>(selected + step);
    if (IsItemDetailElementReachable(ctx, selected)) {
      return true;
    }
  }
  ctx.host.Refuse("detail element search found nothing reachable");
  return false;
}

// Follows the navigation map in `direction` until an element is reachable;
// where it ends on an unreachable element, steps to the nearest one.
bool SelectReachableElement(EquipmentDetailsContext& ctx, int direction) {
  auto& selected = ctx.state.selected;
  std::uint8_t current = selected;
  if (direction != 0) {
    const auto next = NavigateFrom(ctx, current, direction);
    if (!next) {
      return false;
    }
    selected = *next;
  }
  for (std::size_t tries = 0; !IsItemDetailElementReachable(ctx, selected);
       ++tries) {
    if (current == selected) {
      const bool middle =
          static_cast<std::uint32_t>(current) - 2U < kStatPageElementSpan;
      return StepToReachableElement(ctx, middle ? -1 : 1);
    }
    const auto next = NavigateFrom(ctx, selected, direction);
    if (!next || tries == kStatusViewElementCount) {
      ctx.host.Refuse("detail navigation found nothing reachable");
      return false;
    }
    current = selected;
    selected = *next;
  }
  return true;
}

void RefreshSelectedItemStats(EquipmentDetailsContext& ctx) {
  auto& state = ctx.state;
  if ((state.subtype & equipment_subtype::kWeapon) != 0) {
    UpdateDpPpBars(ctx, dp_pp_bars::kBoth | dp_pp_bars::kStatic);
    SetWeaponStats(ctx, state.item);
  }
  if ((state.subtype & equipment_subtype::kShield) != 0) {
    UpdateDpPpBars(ctx, dp_pp_bars::kBoth | dp_pp_bars::kStatic);
    SetShieldStats(ctx, state.item);
  }
  if ((state.subtype & equipment_subtype::kArmor) != 0) {
    UpdateDpPpBars(ctx, dp_pp_bars::kDp | dp_pp_bars::kStatic);
  }
  if ((state.subtype & equipment_subtype::kAccessory) != 0) {
    UpdateDpPpBars(ctx, dp_pp_bars::kStatic);
  }
}

// vs_mainMenu_renderStatusView's dispatch over the subtype's bits, each
// re-read after the previous description; the last one wins.
std::optional<TextRef> ComponentDescription(EquipmentDetailsContext& ctx,
                                            int row) {
  std::optional<TextRef> description;
  bool described = false;
  for (int bit = 0; bit < kSubtypeBits; ++bit) {
    if (((ctx.state.subtype >> bit) & 1) == 0) {
      continue;
    }
    described = true;
    switch (bit) {
      case kWeaponBit:
        description = SelectWeaponDetailRow(ctx, row);
        break;
      case kBladeBit:
        description = BladeDetailDescription(ctx);
        break;
      case kGripBit:
        description = GripDetailDescription(ctx);
        break;
      case kShieldBit:
        description = SelectShieldDetailRow(ctx, row);
        break;
      case kArmorBit:
      case kAccessoryBit:
        description = ArmorDetailDescription(ctx);
        break;
      default:
        description = GemDetailDescription(ctx);
        break;
    }
  }
  if (!described) {
    ctx.host.Refuse("detail description without an item subtype");
  }
  return description;
}

std::optional<TextRef> ItemDetailHelp(EquipmentDetailsContext& ctx) {
  const int element = ctx.state.selected;
  if (element >= kFirstDetailElement && element <= kLastComponentElement) {
    return ComponentDescription(ctx, element - kFirstDetailElement);
  }
  if (element == kUnusedElement) {
    return TextRef{.help_id = "text.equipment.ends-setup"};
  }
  const auto help =
      EquipmentStatHelp(element, ctx.state.page, ctx.state.subtype);
  if (!help) {
    ctx.host.Refuse("detail help of a stat page past the type page");
    return std::nullopt;
  }
  return TextRef{.help_id = help};
}

void DrawItemDetailCursor(EquipmentDetailsContext& ctx) {
  auto& display = ctx.display;
  const std::uint8_t element = ctx.state.selected;
  std::uint32_t position = display.cursor_positions[element];
  if (element == kUnusedElement) {
    position += static_cast<std::uint32_t>(display.element15_enabled)
                << kElement15Shift;
  }
  if ((ctx.state.subtype & equipment_subtype::kShield) != 0 &&
      static_cast<std::uint32_t>(element) - kShieldFirstGemElement <
          kShieldSlotNudgeSpan) {
    position += kShieldSlotNudge;
  }
  display.cursor_step = static_cast<std::uint8_t>(
      ctx.host.DrawCursor(display.cursor_step, position));
  display.element15_enabled = 0;
}

struct StatPageView {
  std::size_t displayed = 0;
  std::size_t thresholds = 0;
  std::size_t comparison = 0;
  int height = 0;
  // The affinity page's greatest value until a row shows it.
  int highest = 0;
};

std::optional<StatPageView> StatPageViewOf(const EquipmentDetailsState& state) {
  switch (state.page) {
    case stat_page::kClass:
      return StatPageView{kClassStats, kClassStats + kTotalsSetStride,
                          kClassComparison, kClassRowsHeight, 0};
    case stat_page::kAffinity: {
      const auto first =
          std::span(state.stats).subspan(kAffinityStats, kHighestAffinityRows);
      return StatPageView{kAffinityStats, kAffinityStats + kTotalsSetStride,
                          kAffinityComparison, kAffinityRowsHeight,
                          *std::max_element(first.begin(), first.end())};
    }
    case stat_page::kType:
      return StatPageView{kDisplayedTypes, kDisplayedTypes, 0, kTypeRowsHeight,
                          0};
    default:
      return std::nullopt;
  }
}

void DrawStatComparison(EquipmentDetailsContext& ctx, const StatPageView& view,
                        int x_offset, int row) {
  const auto& stats = ctx.state.stats;
  const auto index = static_cast<std::size_t>(row);
  const int value = stats[view.displayed + index];
  const int compared = stats[view.comparison + index];
  const std::uint32_t end =
      ctx.host.DrawComparedInteger(value - compared,
                                   Half(x_offset + kStatComparisonX) |
                                       Line(row * kStatRowPitch + kStatRowTop),
                                   0, detail_layer::kStatPage);
  if (value > compared) {
    ctx.host.DrawCompactText("#+", end + 1, kStatTextGain,
                             detail_layer::kStatPage);
  }
  if (value == compared) {
    ctx.host.DrawCompactText("#*", end + 1, kStatTextGray,
                             detail_layer::kStatPage);
  }
}

// Draws the row's value; returns its header's colour.
std::uint32_t DrawStatValue(EquipmentDetailsContext& ctx, StatPageView& view,
                            int x_offset, int row) {
  const auto& state = ctx.state;
  const auto index = static_cast<std::size_t>(row);
  const int value = state.stats[view.displayed + index];
  const int threshold = state.stats[view.thresholds + index];
  const std::uint32_t xy =
      Half(x_offset + kStatNumberX) | Line(row * kStatRowPitch + kStatRowTop);
  if (state.subtype != equipment_subtype::kWeapon ||
      state.enabled_pages != stat_page::kAllEnabled ||
      state.page == stat_page::kClass) {
    ctx.host.DrawComparedInteger(value, xy, threshold, detail_layer::kStatPage);
    return kStatTextGray;
  }
  if (state.page == stat_page::kAffinity) {
    std::uint32_t color = kStatTextGray;
    if (threshold != value) {
      color = threshold < value ? kStatTextGain : kStatTextLoss;
    } else if (threshold != view.highest) {
      color = kStatTextDim;
    }
    ctx.host.DrawColoredInteger(value, xy, color, detail_layer::kStatPage);
    if (value != view.highest) {
      return kStatTextDim;
    }
    view.highest = kNoHighestAffinity;
    return kStatTextGray;
  }
  const std::uint32_t color =
      row != state.stats[kDamageTypeStat] - 1 ? kStatTextDim : kStatTextGray;
  ctx.host.DrawColoredInteger(value, xy, color, detail_layer::kStatPage);
  return color;
}

using StatLines = std::vector<Render::DrawPolygon>;

void InsertLine(StatLines& lines, std::uint32_t color, std::uint32_t from,
                std::uint32_t to,
                std::optional<std::uint32_t> end_color = std::nullopt) {
  const auto corner = [](std::uint32_t xy, std::uint32_t rgb) {
    return Render::DrawCorner{Core::Math::WrapSigned16(xy),
                              Core::Math::WrapSigned16(xy >> kHalfwordShift),
                              static_cast<std::uint8_t>(rgb),
                              static_cast<std::uint8_t>(rgb >> kByteShift),
                              static_cast<std::uint8_t>(rgb >> kHalfwordShift)};
  };
  lines.push_back({.material = {.gouraud = end_color.has_value(),
                                .solid_blend = Render::BlendMode::kAverage,
                                .dither = end_color.has_value()},
                   .corner_count = Render::kFieldLineEndpoints,
                   .corners = {corner(from, color),
                               corner(to, end_color.value_or(color))}});
}

void DrawStatBar(StatLines& lines, int x_offset, int y, std::int16_t value) {
  const std::uint32_t origin = Half(x_offset + kBarOriginX);
  InsertLine(lines, kBarFrameColor, origin | Line(y + kBarFrameTop),
             origin | Line(y + kBarFrameBottom));
  InsertLine(lines, kBarShadowColor, origin | Line(y + kStatRowTop),
             origin | Line(y + kBarShadowBottom));
  int length =
      std::clamp(value * kBarScale / kBarPercent, -kBarScale, kBarScale);
  if (length >= 0) {
    for (int i = 0; i < kBarLines; ++i) {
      const std::uint32_t line = Line(y + i + kPositiveBarTop);
      InsertLine(lines, kPositiveBarColors[static_cast<std::size_t>(i)],
                 origin | line, Half(x_offset + length + kBarOriginX) | line);
      if (length == kBarScale - i) {
        --length;
      }
    }
    return;
  }
  for (int i = 0; i < kBarLines; ++i) {
    const std::uint32_t line = Line(y - i + kNegativeBarBottom);
    InsertLine(lines, kNegativeBarColors[static_cast<std::size_t>(i)],
               origin | line, Half(x_offset + length + kBarOriginX) | line);
    if (length == i - kBarScale) {
      length = i - kBarScale + 1;
    }
  }
}

void DrawStatRowBackground(StatLines& lines, int x_offset, int y) {
  for (int i = kInnerBackgroundFirst; i < kInnerBackgroundEnd; ++i) {
    const std::uint32_t line = Line(y + i + kStatRowTop);
    InsertLine(
        lines, kInnerBackgroundColor,
        OffsetStatBarCoordinate(x_offset, i, kBackgroundLeftEdge) | line,
        OffsetStatBarCoordinate(x_offset, i, kBackgroundInnerEdge) | line);
  }
  for (int i = 0; i < kOuterBackgroundEnd; ++i) {
    const std::uint32_t line = Line(y + i + kStatRowTop);
    InsertLine(
        lines, kOuterBackgroundColor,
        OffsetStatBarCoordinate(x_offset, i, kBackgroundLeftEdge) | line,
        OffsetStatBarCoordinate(x_offset, i, kBackgroundOuterEdge) | line);
  }
  for (int i = 0; i < kGradientLines; ++i) {
    const std::uint32_t line = Line(y + i + kStatRowTop);
    InsertLine(lines, kInnerBackgroundColor, Half(x_offset) | line,
               Half(x_offset - (i - kGradientRight)) | line,
               kOuterBackgroundColor);
  }
}

void DrawStatRow(EquipmentDetailsContext& ctx, StatLines& lines,
                 StatPageView& view, int x_offset, int y) {
  const auto& state = ctx.state;
  const int row = y >> kStatRowShift;
  if (state.stats[kComparisonEnabledStat] != 0 &&
      state.enabled_pages == stat_page::kAllEnabled &&
      state.page != stat_page::kType) {
    DrawStatComparison(ctx, view, x_offset, row);
  }
  const std::uint32_t color = DrawStatValue(ctx, view, x_offset, row);
  ctx.host.DrawCompactText(
      kStatHeaders[static_cast<std::size_t>(row) +
                   (static_cast<std::size_t>(state.page) *
                    kStatHeadersPerPage)],
      Half(x_offset + kStatHeaderX) | Line(y + kStatRowTop), color,
      detail_layer::kStatPage);
  DrawStatBar(lines, x_offset, y,
              state.stats[view.displayed + static_cast<std::size_t>(row)]);
  DrawStatRowBackground(lines, x_offset, y);
}

// The page tabs, each tab's style by whether its page is enabled or shown.
void DrawStatPageTabs(EquipmentDetailsContext& ctx, int x_offset) {
  ctx.host.DrawButtonPromptBackground(x_offset + kPromptX, kPromptY,
                                      kPromptWidth, kPromptHeight);
  ctx.host.DrawButtonIcon(ButtonIcon::kSquare, x_offset + kSquareIconX,
                          kSquareIconY, detail_layer::kButtonIcon);
  auto tabs = kStatPageTabs;
  for (std::size_t page = 0; page < kStatPageTabStyles.size(); ++page) {
    tabs[kStatPageTabStyles[page]] =
        ((ctx.state.enabled_pages >> page) & 1) != 0 ? kEnabledPagePalette
                                                     : kDisabledPagePalette;
  }
  tabs[kStatPageTabStyles[ctx.state.page]] = kCurrentPagePalette;
  int x = static_cast<int>(Half(x_offset)) + kHeaderX;
  std::size_t i = 0;
  while (i < tabs.size()) {
    if (tabs[i] == kFontStyleEscape && i + 1 < tabs.size()) {
      ctx.host.SetFontStyle(tabs[i + 1] + kFontStyleBias);
      i += 2;
      continue;
    }
    x = ctx.host.DrawGlyph(tabs[i], x, kHeaderY, detail_layer::kHeaderGlyphs);
    ++i;
  }
}

std::pair<std::int32_t, std::int32_t> PrimaryComparison(
    const EquipmentDetailsState& state, std::size_t index, int known) {
  const std::int64_t stat = state.primary[index];
  const std::int64_t accessory =
      (known & 1) != 0 ? state.comparison_accessory[index] : 0;
  return {VS::Battle::SaturateStat(stat + state.comparison_deltas[index] +
                                   accessory),
          VS::Battle::SaturateStat(stat + state.comparison_totals[index] +
                                   accessory)};
}

bool WidePrimaryPanel(const EquipmentDetailsState& state, int known) {
  if (known == 0) return false;
  const auto wide = [](std::int32_t value) {
    return value < kStockNumberMinimum || value > kStockNumberMaximum;
  };
  for (std::size_t i = 0; i < kPrimaryStats; ++i) {
    if (wide(state.primary[i]) ||
        wide(PrimaryComparison(state, i, known).first)) {
      return true;
    }
  }
  return false;
}

struct PrimaryRowPositions {
  std::uint32_t label;
  std::uint32_t original;
  std::uint32_t equipped;
};

PrimaryRowPositions PrimaryPositions(std::uint32_t position, bool wide) {
  const auto equipped = position + kPanelEquippedX;
  return wide ? PrimaryRowPositions{equipped - 2 * kWideColumnPitch,
                                    equipped - kWideColumnPitch, equipped}
              : PrimaryRowPositions{position, position + kPanelOriginalX,
                                    equipped};
}

void DrawPrimaryHeader(EquipmentDetailsContext& ctx, std::uint32_t position,
                       bool wide) {
  if (!wide) {
    ctx.host.DrawCompactText("ORG/EQP", position + kPanelHeaderX, kStatTextGray,
                             detail_layer::kPrimaryPanel);
    return;
  }
  const auto columns = PrimaryPositions(position, true);
  ctx.host.DrawCompactText("#ORG", columns.original, kStatTextGray,
                           detail_layer::kPrimaryPanel);
  ctx.host.DrawCompactText("#EQP", columns.equipped, kStatTextGray,
                           detail_layer::kPrimaryPanel);
}

// The small numeric font fits a signed native value in each 64-pixel column.
void DrawWidePrimaryNumber(EquipmentDetailsContext& ctx, std::int32_t value,
                           std::uint32_t right, std::int32_t threshold) {
  const auto color = value == threshold  ? kStatTextGray
                     : value > threshold ? kStatTextGain
                                         : kStatTextLoss;
  auto digits =
      static_cast<std::uint32_t>(value < 0 ? -std::int64_t{value} : value);
  auto position = right - kSmallStatGlyphWidth;
  do {
    const auto glyph = Render::LayoutNumericGlyph(
        {.font = kSmallStatFont,
         .position = static_cast<std::int32_t>(position),
         .digit = static_cast<std::int32_t>(digits % kDecimalRadix)});
    if (!ctx.host.DrawDigit(detail_layer::kPrimaryPanel, glyph, color)) {
      ctx.host.Refuse("field refused primary stat number");
      return;
    }
    digits /= kDecimalRadix;
    position -= kSmallStatDigitAdvance;
  } while (digits != 0);
  if (value < 0) {
    ctx.host.DrawCompactText(
        "#-", position + kSmallStatDigitAdvance - kSmallStatSignGap, color,
        detail_layer::kPrimaryPanel);
  }
}

void DrawRangeRiskRows(EquipmentDetailsContext& ctx, std::uint32_t& position,
                       bool known, bool wide) {
  auto& host = ctx.host;
  DrawPrimaryHeader(ctx, position, wide);
  for (std::size_t i = 0; i < kRangeRiskNames.size(); ++i) {
    position += kPrimaryPanelLine;
    const auto columns = PrimaryPositions(position, wide);
    host.DrawCompactText(wide ? kWideRangeRiskNames[i] : kRangeRiskNames[i],
                         columns.label, kStatTextGray,
                         detail_layer::kPrimaryPanel);
    if (!known) {
      host.DrawCompactText("#??", position + kPanelOriginalX, kStatTextGray,
                           detail_layer::kPrimaryPanel);
      host.DrawCompactText("#??", position + kPanelEquippedX, kStatTextGray,
                           detail_layer::kPrimaryPanel);
      continue;
    }
    int stat = ctx.state.range_risk[i];
    if (wide) {
      DrawWidePrimaryNumber(ctx, stat, columns.original, stat);
    } else {
      host.DrawNeutralInteger(stat, columns.original,
                              detail_layer::kPrimaryPanel);
    }
    if (i == 0) {
      const auto actor =
          host.ActorStats(ctx.state.comparison_deltas[kComparisonActor]);
      if (!actor) {
        host.Refuse("range comparison of an absent actor");
        continue;
      }
      stat += actor->current_range - actor->weapon_range;
    }
    if (wide) {
      DrawWidePrimaryNumber(ctx, stat, columns.equipped, stat);
    } else {
      host.DrawNeutralInteger(stat, columns.equipped,
                              detail_layer::kPrimaryPanel);
    }
  }
}

void DrawPrimaryStatRows(EquipmentDetailsContext& ctx, std::uint32_t position,
                         int known, bool wide) {
  const auto& state = ctx.state;
  auto& host = ctx.host;
  const std::size_t names =
      ((state.subtype & kAttackSubtypes) != 0 ? kAttackStatNames : 0) +
      ((state.subtype & kDefenseSubtypes) != 0 ? kDefenseStatNames : 0);
  if (names + kPrimaryStats > kPrimaryStatNames.size()) {
    host.Refuse("primary stat names past the table");
    return;
  }
  for (std::size_t i = 0; i < kPrimaryStats; ++i) {
    position += kPrimaryPanelLine;
    const auto columns = PrimaryPositions(position, wide);
    host.DrawCompactText(
        wide ? kWidePrimaryNames[i] : kPrimaryStatNames[names + i],
        columns.label, kStatTextGray, detail_layer::kPrimaryPanel);
    if (known == 0) {
      host.DrawCompactText("#??", position + kPanelOriginalX, kStatTextGray,
                           detail_layer::kPrimaryPanel);
      host.DrawCompactText("#??", position + kPanelEquippedX, kStatTextGray,
                           detail_layer::kPrimaryPanel);
      continue;
    }
    const auto [equipped, threshold] = PrimaryComparison(state, i, known);
    if (wide) {
      DrawWidePrimaryNumber(ctx, state.primary[i], columns.original,
                            state.primary[kComparedPrimaryStats + i]);
      DrawWidePrimaryNumber(ctx, equipped, columns.equipped, threshold);
    } else {
      host.DrawComparedInteger(state.primary[i], columns.original,
                               state.primary[kComparedPrimaryStats + i],
                               detail_layer::kPrimaryPanel);
      host.DrawComparedInteger(equipped, columns.equipped, threshold,
                               detail_layer::kPrimaryPanel);
    }
  }
}
}  // namespace

// decomp: MAINMENU.PRG vs_mainMenu_resetStats
// (src/MENU/MAINMENU.PRG/2D10.c:353)
void ResetEquipmentStats(EquipmentDetailsState& state,
                         EquipmentDetailsDisplay& display) {
  state.stats.fill(0);
  SetDpPp(display, {0, 0, 0, 0});
  SetPrimaryStats(state, {0, 0, 0, 1});
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromWeapon
// (src/MENU/MAINMENU.PRG/2D10.c:360)
void SetWeaponStats(EquipmentDetailsContext& ctx, int weapon) {
  auto& state = ctx.state;
  ResetEquipmentStats(state, ctx.display);
  SetRangeAndRisk(state, {0, 0, 0, 1});
  if (weapon != 0) {
    if (const auto loadout = WeaponLoadoutOf(ctx, weapon)) {
      CopyClassAffinityTotals(state, loadout->class_affinity);
      CopyTypes(state, loadout->grip.types);
      state.stats[kDamageTypeStat] = loadout->damage_type;
      SetDpPp(ctx.display, {loadout->current_dp, loadout->max_dp,
                            loadout->current_pp, loadout->max_pp});
      SetCurrentStats(state, loadout->attributes, 1);
      SetRangeAndRisk(state, {loadout->range.range, loadout->risk, 0, 1});
      SetBaseStats(state, loadout->attributes);
    }
  }
  state.subtype = equipment_subtype::kWeapon;
  state.item = ItemToken(weapon);
  SetEnabledStatPages(ctx, stat_page::kAllEnabled);
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromBlade
// (src/MENU/MAINMENU.PRG/2D10.c:409)
void SetBladeStats(EquipmentDetailsContext& ctx, int blade) {
  auto& state = ctx.state;
  const auto* inventory = ctx.host.Rows().Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kBlade, blade);
  const auto* record =
      inventory != nullptr && handle ? inventory->Blade(*handle) : nullptr;
  if (record == nullptr) {
    ctx.host.Refuse("blade stats of a blade past the table");
    return;
  }
  CopyPartClassAffinity(state, record->classes, record->affinities);
  const auto& durability = record->durability;
  SetDpPp(ctx.display,
          {durability.dp, durability.max_dp, durability.pp, durability.max_pp});
  const auto& attributes = record->attributes;
  SetPrimaryStats(state, {attributes.strength, attributes.intelligence,
                          attributes.agility, 1});
  SetRangeAndRisk(state, {record->range.range, record->cost, 0, 1});
  state.subtype = equipment_subtype::kBlade;
  state.item = ItemToken(blade);
  SetEnabledStatPages(ctx,
                      stat_page::kClassEnabled | stat_page::kAffinityEnabled);
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromGrip
// (src/MENU/MAINMENU.PRG/2D10.c:429)
void SetGripStats(EquipmentDetailsContext& ctx, int grip) {
  auto& state = ctx.state;
  const auto* inventory = ctx.host.Rows().Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kGrip, grip);
  const auto* record =
      inventory != nullptr && handle ? inventory->Grip(*handle) : nullptr;
  if (record == nullptr) {
    ctx.host.Refuse("grip stats of a grip past the table");
    return;
  }
  CopyTypes(state, record->types);
  const auto& attributes = record->attributes;
  SetPrimaryStats(state, {attributes.strength, attributes.intelligence,
                          attributes.agility, 1});
  state.subtype = equipment_subtype::kGrip;
  state.item = ItemToken(grip);
  SetEnabledStatPages(ctx, stat_page::kTypeEnabled);
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromShield
// (src/MENU/MAINMENU.PRG/2D10.c:445)
void SetShieldStats(EquipmentDetailsContext& ctx, int shield) {
  auto& state = ctx.state;
  ResetEquipmentStats(state, ctx.display);
  if (shield != 0) {
    if (const auto loadout = ShieldLoadoutOf(ctx, shield)) {
      CopyClassAffinityTotals(state, loadout->class_affinity);
      CopyTypes(state, loadout->types);
      SetDpPp(ctx.display, {loadout->current_dp, loadout->max_dp,
                            loadout->current_pp, loadout->max_pp});
      SetCurrentStats(state, loadout->attributes, 1);
      SetBaseStats(state, loadout->attributes);
    }
  }
  state.subtype = equipment_subtype::kShield;
  state.item = ItemToken(shield);
  SetEnabledStatPages(ctx, stat_page::kAllEnabled);
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromArmor
// (src/MENU/MAINMENU.PRG/2D10.c:486)
void SetArmorStats(EquipmentDetailsContext& ctx, int armor) {
  auto& state = ctx.state;
  bool accessory = false;
  ResetEquipmentStats(state, ctx.display);
  if (armor != 0) {
    if (const auto loadout = ArmorLoadoutOf(ctx, armor)) {
      accessory = loadout->armor.category == kAccessoryCategory;
      CopyClassAffinityTotals(state, loadout->class_affinity);
      CopyTypes(state, loadout->types);
      SetDpPp(ctx.display, {loadout->current_dp, loadout->max_dp, 0, 0});
      SetCurrentStats(state, loadout->attributes, accessory ? 2 : 1);
      SetBaseStats(state, loadout->attributes);
    }
  }
  state.subtype =
      accessory ? equipment_subtype::kAccessory : equipment_subtype::kArmor;
  state.item = ItemToken(armor);
  SetEnabledStatPages(ctx, stat_page::kAllEnabled);
}

// decomp: MAINMENU.PRG vs_mainMenu_setStatsFromGem
// (src/MENU/MAINMENU.PRG/2D10.c:533)
void SetGemStats(EquipmentDetailsContext& ctx, int gem) {
  auto& state = ctx.state;
  const auto* inventory = ctx.host.Rows().Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kGem, gem);
  const auto* record =
      inventory != nullptr && handle ? inventory->Gem(*handle) : nullptr;
  if (record == nullptr) {
    ctx.host.Refuse("gem stats of a gem past the table");
    return;
  }
  CopyPartClassAffinity(state, record->classes, record->affinities);
  const auto& attributes = record->attributes;
  SetPrimaryStats(state, {attributes.strength, attributes.intelligence,
                          attributes.agility, 1});
  state.subtype = equipment_subtype::kGem;
  state.item = ItemToken(gem);
  SetEnabledStatPages(ctx,
                      stat_page::kClassEnabled | stat_page::kAffinityEnabled);
}

// decomp: MAINMENU.PRG weaponStatusView (src/MENU/MAINMENU.PRG/2D10.c:558; was
// _weaponStatusView)
std::optional<TextRef> SelectWeaponDetailRow(EquipmentDetailsContext& ctx,
                                             int row) {
  std::optional<TextRef> description =
      TextRef{.help_id = "text.equipment.no-gems"};
  const std::uint16_t weapon_id = ctx.state.item;
  if (row >= 0 && row <= kWeaponLastGemRow) {
    const auto* inventory = ctx.host.Rows().Inventory();
    const auto handle =
        ItemReference(inventory, Items::InventoryTable::kWeapon, weapon_id);
    const auto* weapon =
        inventory != nullptr && handle ? inventory->Weapon(*handle) : nullptr;
    if (inventory != nullptr && weapon != nullptr && handle) {
      if (const auto text =
              SelectWeaponComponent(ctx, *inventory, *handle, *weapon, row)) {
        description = text;
      }
    } else {
      ctx.host.Refuse("detail row of a weapon past the table");
    }
  }
  ctx.state.subtype = equipment_subtype::kWeapon;
  ctx.state.item = weapon_id;
  ctx.host.SetRowSelected(row + kDetailMenuRowBase, true);
  return description;
}

// decomp: MAINMENU.PRG bladeStatusView (src/MENU/MAINMENU.PRG/2D10.c:622; was
// _bladeStatusView)
std::optional<TextRef> BladeDetailDescription(EquipmentDetailsContext& ctx) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kBlade, ctx.state.item);
  const auto* blade =
      inventory != nullptr && handle ? inventory->Blade(*handle) : nullptr;
  if (blade == nullptr) {
    ctx.host.Refuse("detail description of a blade past the table");
    return std::nullopt;
  }
  return FormatPartRow(rows, *blade, rows.StringBuffer()).Detail();
}

// decomp: MAINMENU.PRG gripStatusView (src/MENU/MAINMENU.PRG/2D10.c:640; was
// _gripStatusView)
std::optional<TextRef> GripDetailDescription(EquipmentDetailsContext& ctx) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kGrip, ctx.state.item);
  const auto* grip =
      inventory != nullptr && handle ? inventory->Grip(*handle) : nullptr;
  if (grip == nullptr) {
    ctx.host.Refuse("detail description of a grip past the table");
    return std::nullopt;
  }
  return FormatPartRow(rows, *grip, rows.StringBuffer()).Detail();
}

// decomp: MAINMENU.PRG shieldStatusView (src/MENU/MAINMENU.PRG/2D10.c:658; was
// _shieldStatusView)
std::optional<TextRef> SelectShieldDetailRow(EquipmentDetailsContext& ctx,
                                             int row) {
  std::optional<TextRef> description =
      TextRef{.help_id = "text.equipment.no-gems"};
  const std::uint16_t shield_id = ctx.state.item;
  if (row >= 0 && row <= kShieldLastGemRow) {
    auto& rows = ctx.host.Rows();
    const auto* inventory = rows.Inventory();
    const auto handle =
        ItemReference(inventory, Items::InventoryTable::kShield, shield_id);
    const auto* shield =
        inventory != nullptr && handle ? inventory->Shield(*handle) : nullptr;
    std::optional<TextRef> text;
    if (shield == nullptr || !handle) {
      ctx.host.Refuse("detail row of a shield past the table");
    } else if (row == 0) {
      text =
          FormatInventoryShieldRow(rows, *handle, rows.StringBuffer()).Detail();
    } else {
      UpdateDpPpBars(ctx, dp_pp_bars::kStatic);
      text = SelectGemDetail(
          ctx,
          shield->gems[static_cast<std::size_t>(row - kShieldFirstGemRow)]);
    }
    if (text) {
      description = text;
    }
  }
  ctx.state.subtype = equipment_subtype::kShield;
  ctx.state.item = shield_id;
  ctx.host.SetRowSelected(row + kDetailMenuRowBase, true);
  return description;
}

// decomp: MAINMENU.PRG armorStatusView (src/MENU/MAINMENU.PRG/2D10.c:705; was
// _armorStatusView)
std::optional<TextRef> ArmorDetailDescription(EquipmentDetailsContext& ctx) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kArmor, ctx.state.item);
  const auto* armor =
      inventory != nullptr && handle ? inventory->Armor(*handle) : nullptr;
  if (armor == nullptr) {
    ctx.host.Refuse("detail description of an armor past the table");
    return std::nullopt;
  }
  return FormatInventoryArmorRow(rows, *armor, rows.StringBuffer()).Detail();
}

// decomp: MAINMENU.PRG gemStatusView (src/MENU/MAINMENU.PRG/2D10.c:724; was
// _gemStatusView)
std::optional<TextRef> GemDetailDescription(EquipmentDetailsContext& ctx) {
  auto& rows = ctx.host.Rows();
  const auto* inventory = rows.Inventory();
  const auto handle =
      ItemReference(inventory, Items::InventoryTable::kGem, ctx.state.item);
  const auto* gem =
      inventory != nullptr && handle ? inventory->Gem(*handle) : nullptr;
  if (gem == nullptr) {
    ctx.host.Refuse("detail description of a gem past the table");
    return std::nullopt;
  }
  return FormatPartRow(rows, *gem, rows.StringBuffer()).Detail();
}

// decomp: MAINMENU.PRG vs_mainMenu_resetStatusViewCursor
// (src/MENU/MAINMENU.PRG/2D10.c:736)
void ResetItemDetailCursor(EquipmentDetailsState& state) {
  state.selected = kFirstDetailElement;
}

std::optional<std::string_view> EquipmentStatHelp(int element,
                                                  std::uint8_t page,
                                                  std::uint8_t subtype) {
  if (element < 0 || element >= static_cast<int>(kStatusViewElementCount)) {
    return std::nullopt;
  }
  if (element <= kLastGaugeElement) {
    return Content::kEquipmentStatHelp.at(kLastGaugeElement - element);
  }
  if (element <= kLastStatPageElement) {
    constexpr std::size_t kClass = 2;
    constexpr auto kAffinity = kClass + Items::kClassCount;
    constexpr auto kDamage = kAffinity + Items::kAffinityCount;
    constexpr std::size_t kTypes = 3;
    constexpr std::array kPages{
        std::span(Content::kEquipmentStatHelp)
            .subspan(kClass, Items::kClassCount),
        std::span(Content::kEquipmentStatHelp)
            .subspan(kAffinity, Items::kAffinityCount),
        std::span(Content::kEquipmentStatHelp).subspan(kDamage, kTypes)};
    if (page >= kPages.size()) return std::nullopt;
    const auto row = static_cast<std::size_t>(element - kFirstStatPageElement);
    const auto labels = kPages.at(page);
    if (row >= labels.size()) return std::nullopt;
    return labels[row];
  }
  if (element < kFirstRangeElement) return std::nullopt;
  if (element >= kFirstPrimaryElement) {
    const auto row = static_cast<std::size_t>(element - kFirstPrimaryElement);
    if ((subtype & kDefenseSubtypes) != 0) {
      return Content::kDefenseStatHelp.at(row);
    }
    if ((subtype & kAttackSubtypes) != 0) {
      return Content::kAttackStatHelp.at(row);
    }
  }
  constexpr std::size_t kRange = 18;
  return Content::kEquipmentStatHelp.at(
      kRange + static_cast<std::size_t>(element - kFirstRangeElement));
}

// decomp: MAINMENU.PRG isUiElementReachable (src/MENU/MAINMENU.PRG/2D10.c:752;
// was _isUiElementReachable)
bool IsItemDetailElementReachable(EquipmentDetailsContext& ctx, int element) {
  const auto& state = ctx.state;
  if (element >= kFirstDetailElement && element <= kLastComponentElement) {
    return IsComponentElementReachable(ctx, element);
  }
  if (element >= kFirstStatPageElement && element <= kLastStatPageElement) {
    constexpr int kLastFixedRow = 4;
    constexpr int kLastClassRow = 7;
    if (element <= kLastFixedRow) {
      return true;
    }
    return element <= kLastClassRow ? state.page != stat_page::kType
                                    : state.page == stat_page::kAffinity;
  }
  switch (element) {
    case 0:
      return (state.subtype & kGaugeElementsSubtypes) != 0;
    case kLastGaugeElement:
      return (state.subtype & kPpElementSubtypes) != 0;
    case kUnusedElement:
      return ctx.display.element15_enabled != 0;
    case kFirstRangeElement:
    case kFirstRangeElement + 1:
      return (state.subtype & kRangeRiskSubtypes) != 0;
    default:
      return element >= kFirstPrimaryElement &&
             element < static_cast<int>(kStatusViewElementCount);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_renderStatusView
// (src/MENU/MAINMENU.PRG/2D10.c:839)
void UpdateItemDetails(EquipmentDetailsContext& ctx) {
  auto& state = ctx.state;
  if (state.selected >= kStatusViewElementCount) {
    ctx.host.Refuse("item details with a selection past the elements");
    return;
  }
  const std::uint8_t original = state.selected;
  if (!SelectReachableElement(ctx, InputDirection(ctx.host.Input().repeat))) {
    return;
  }
  if (ctx.display.previous_item == state.item) {
    if (original != state.selected) {
      ctx.host.PlaySound(MenuSound::kChange);
    }
  } else {
    ctx.display.previous_item = state.item;
  }
  for (int row = kFirstComponentMenuRow; row <= kLastComponentMenuRow; ++row) {
    ctx.host.SetRowSelected(row, false);
  }
  RefreshSelectedItemStats(ctx);
  if (const auto help = ItemDetailHelp(ctx)) {
    ctx.host.SetInformationMessage(*help);
  } else {
    ctx.host.Refuse("item details without a help text");
  }
  DrawItemDetailCursor(ctx);
}

// decomp: MAINMENU.PRG subtract (src/MENU/MAINMENU.PRG/C48.c:660; was
// _subtract)
std::uint16_t OffsetStatBarCoordinate(int panel_x, int scanline_offset,
                                      int edge_base_x) {
  return static_cast<std::uint16_t>(panel_x - (scanline_offset - edge_base_x));
}

// decomp: MAINMENU.PRG renderStatPage (src/MENU/MAINMENU.PRG/C48.c:665; was
// _renderStatPage)
void DrawEquipmentStatPage(EquipmentDetailsContext& ctx, int x_offset) {
  auto view = StatPageViewOf(ctx.state);
  if (!view) {
    ctx.host.Refuse("stat page past the type page");
    return;
  }
  StatLines lines;
  constexpr std::size_t kLinesPerRow = 2 + kBarLines + kInnerBackgroundEnd -
                                       kInnerBackgroundFirst +
                                       kOuterBackgroundEnd + kGradientLines;
  lines.reserve(kLinesPerRow);
  for (int y = 0; y < view->height; y += kStatRowPitch) {
    lines.clear();
    DrawStatRow(ctx, lines, *view, x_offset, y);
    if (!ctx.host.DrawLines(detail_layer::kStatPage, lines)) {
      ctx.host.Refuse("field refused stat row");
      return;
    }
  }
  DrawStatPageTabs(ctx, x_offset);
}

// decomp: MAINMENU.PRG getNextStatPage (src/MENU/MAINMENU.PRG/C48.c:894; was
// _getNextStatPage)
std::optional<std::uint8_t> NextEnabledStatPage(
    const EquipmentDetailsState& state, int page) {
  auto next = static_cast<std::uint32_t>(page);
  for (int tries = 0; tries < kStatPagesCycle; ++tries) {
    next = (next + 1) & kStatPageMask;
    if (((state.enabled_pages >> next) & 1U) != 0) {
      return static_cast<std::uint8_t>(next);
    }
  }
  return std::nullopt;
}

// decomp: MAINMENU.PRG vs_mainMenu_updateStatPage
// (src/MENU/MAINMENU.PRG/C48.c:903)
void SetEnabledStatPages(EquipmentDetailsContext& ctx, int enabled) {
  auto& state = ctx.state;
  constexpr std::uint32_t kShiftMask = 31;
  state.enabled_pages = static_cast<std::uint8_t>(enabled);
  if (((static_cast<std::uint32_t>(enabled) >> (state.page & kShiftMask)) &
       1U) != 0) {
    return;
  }
  if (const auto next = NextEnabledStatPage(state, state.page)) {
    state.page = *next;
  } else {
    ctx.host.Refuse("stat pages with none enabled");
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_drawClassAffinityType
// (src/MENU/MAINMENU.PRG/C48.c:920)
void UpdateEquipmentStatPages(EquipmentDetailsContext& ctx, int command) {
  auto& state = ctx.state;
  auto& display = ctx.display;
  if (command != 0) {
    if (command > 0) {
      state.page = stat_page::kNone;
      SetEnabledStatPages(ctx, command);
    }
    display.panel_direction = command;
    display.panel_slide = kPanelSlideSteps;
    return;
  }
  std::uint8_t page = state.page;
  int x_offset = 1;
  if (display.panel_direction > 0) {
    const auto steps = ctx.host.RowAnimationSteps();
    if (display.panel_slide >= steps.size()) {
      ctx.host.Refuse("stat page slide past the animation steps");
      return;
    }
    x_offset = -static_cast<int>(steps[display.panel_slide]);
    if (display.panel_slide != 0) {
      --display.panel_slide;
    } else if ((ctx.host.Input().pressed & kPadSquare) != 0) {
      const auto next = NextEnabledStatPage(state, page);
      if (!next) {
        ctx.host.Refuse("stat page turn with none enabled");
      } else if (*next != state.page) {
        page = *next;
        ctx.host.PlayPageSound();
      } else {
        ctx.host.PlaySound(MenuSound::kInvalid);
      }
    }
  } else if (display.panel_slide != 0) {
    --display.panel_slide;
    x_offset = (display.panel_slide - kPanelSlideSteps) * kPanelSlidePitch;
  }
  if (x_offset <= 0) {
    DrawEquipmentStatPage(ctx, x_offset - ctx.side);
  }
  state.page = page;
}

// decomp: MAINMENU.PRG vs_mainMenu_setRangeRisk
// (src/MENU/MAINMENU.PRG/C48.c:965)
void SetRangeAndRisk(EquipmentDetailsState& state,
                     const RangeRiskValues& range_risk) {
  for (std::size_t i = 0; i < range_risk.size(); ++i) {
    state.range_risk[i] = static_cast<std::uint8_t>(range_risk[i]);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_setStrIntAgi
// (src/MENU/MAINMENU.PRG/C48.c:981)
void SetPrimaryStats(EquipmentDetailsState& state,
                     const PrimaryStatValues& primary) {
  for (std::size_t i = 0; i < primary.size(); ++i) {
    state.primary[i] = primary[i];
  }
  SetRangeAndRisk(state, {0, 0, 0, 0});
  for (std::size_t i = 0; i < primary.size(); ++i) {
    state.primary[primary.size() + i] = state.primary[i];
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_populateBaseStats
// (src/MENU/MAINMENU.PRG/C48.c:992)
void SetActorComparisonStats(EquipmentDetailsContext& ctx, int actor) {
  auto& state = ctx.state;
  const int id = actor & kActorMask;
  const auto stats = ctx.host.ActorStats(id);
  if (!stats) {
    ctx.host.Refuse("comparison stats of an absent actor");
    return;
  }
  state.comparison_deltas[kComparisonActor] = id;
  for (std::size_t i = 0; i < kPrimaryStats; ++i) {
    state.comparison_accessory[i] = stats->accessory[i];
    state.comparison_deltas[i] = stats->base[i];
    state.comparison_totals[i] = stats->totals[i];
  }
  state.subtype = 0;
  if (actor >= kBattleActorCount) {
    return;
  }
  for (std::size_t i = 0; i < kPrimaryStats; ++i) {
    state.comparison_deltas[i] = VS::Battle::SaturateStat(
        std::int64_t{state.comparison_deltas[i]} - state.comparison_totals[i]);
  }
  SetPrimaryStats(state, {stats->totals[0], stats->totals[1], stats->totals[2],
                          (stats->analyzed || actor == 0) ? 1 : 0});
  state.comparison_totals.fill(0);
}

// decomp: MAINMENU.PRG vs_mainMenu_renderEquipStats
// (src/MENU/MAINMENU.PRG/C48.c:1025)
void UpdatePrimaryStatPanel(EquipmentDetailsContext& ctx, int animate) {
  const auto& state = ctx.state;
  auto& display = ctx.display;
  if (animate != 0) {
    if (static_cast<int>(display.primary_animation) != animate) {
      display.primary_animation = static_cast<std::uint8_t>(animate);
      display.primary_slide = static_cast<std::uint8_t>(
          kPrimarySlideBase - animate * kPrimarySlidePerStep);
    }
    return;
  }
  const int known = state.primary[kPrimaryKnown];
  const bool wide = WidePrimaryPanel(state, known);
  std::uint32_t position = kPrimaryPanelOrigin + Half(ctx.side);
  if (display.primary_animation == 1) {
    if (display.primary_slide != 0) {
      const auto steps = ctx.host.RowAnimationSteps();
      if (display.primary_slide >= steps.size()) {
        ctx.host.Refuse("primary stat slide past the animation steps");
        return;
      }
      position += steps[display.primary_slide];
      --display.primary_slide;
    }
  } else if (display.primary_slide == 0) {
    return;
  } else {
    position +=
        static_cast<std::uint32_t>(kPrimarySlideEnd - display.primary_slide)
        << kPrimarySlideShift;
    --display.primary_slide;
  }
  if (state.range_risk[kRangeRiskShown] != 0) {
    DrawRangeRiskRows(ctx, position, known != 0, wide);
  } else {
    position += kPrimaryPanelSkip;
    DrawPrimaryHeader(ctx, position, wide);
  }
  DrawPrimaryStatRows(ctx, position, known, wide);
}

// decomp: MAINMENU.PRG vs_mainMenu_setDpPp (src/MENU/MAINMENU.PRG/C48.c:1118)
void SetDpPp(EquipmentDetailsDisplay& display, const DpPpValues& dp_pp) {
  const auto [current_dp, max_dp, current_pp, max_pp] = dp_pp;
  display.current_pp = static_cast<std::uint16_t>(current_pp);
  display.max_pp = static_cast<std::uint16_t>(max_pp);
  display.current_dp =
      static_cast<std::uint16_t>((current_dp + kDpRounding) / kDpPercent);
  display.max_dp =
      static_cast<std::uint16_t>((max_dp + kDpRounding) / kDpPercent);
}

// decomp: MAINMENU.PRG vs_mainMenu_renderDpPpBars
// (src/MENU/MAINMENU.PRG/C48.c:1134)
void UpdateDpPpBars(EquipmentDetailsContext& ctx, int flags) {
  auto& display = ctx.display;
  auto& host = ctx.host;
  if (flags != 0) {
    display.bars_state = static_cast<std::uint8_t>(flags >> kBarsStateShift);
    if ((display.bars_state & 1) == 0) {
      display.bars_target = static_cast<std::uint8_t>(
          static_cast<std::uint32_t>(flags) & kBarsTargetMask);
    }
    return;
  }
  if (display.bars_state == kBarsSlideIn &&
      display.bars_animation < kBarsShown) {
    ++display.bars_animation;
  } else if (display.bars_state == kBarsSlideOut &&
             display.bars_animation != 0) {
    --display.bars_animation;
  } else if (display.bars_state == kBarsStatic) {
    display.bars_animation = kBarsShown;
  }
  if (display.bars_animation == 0) {
    return;
  }
  const std::array<bool, 2> shown{(display.bars_target & dp_pp_bars::kDp) != 0,
                                  (display.bars_target & dp_pp_bars::kPp) != 0};
  const auto left = [&](std::uint32_t x) {
    return Half(static_cast<int>(x) - ctx.side);
  };
  const std::array<std::uint32_t, 2> label_x{left(kDpLabelX), left(kPpLabelX)};
  const std::array<std::uint32_t, 2> number_x{left(kDpNumberX),
                                              left(kPpNumberX)};
  const std::array<int, 2> current{display.current_dp, display.current_pp};
  const std::array<int, 2> maximum{display.max_dp, display.max_pp};
  const std::array<const char*, 2> labels{"DP", "PP"};
  std::uint32_t y = Line(display.bars_animation * kBarsPitch - kBarsPitch);
  for (std::size_t bar = 0; bar < shown.size(); ++bar) {
    if (!shown[bar]) {
      continue;
    }
    host.DrawCompactText(labels[bar], (y + kBarsLabelLift) | label_x[bar],
                         kStatTextGray, detail_layer::kStatPage);
    const std::uint32_t end = host.DrawRightAlignedInteger(
        kMaxFont, y | number_x[bar], maximum[bar], detail_layer::kStatPage);
    host.DrawRightAlignedInteger(kSeparatorFont, end, 0,
                                 detail_layer::kStatPage);
    host.DrawRightAlignedInteger(kCurrentFont, end + kCurrentNumberOffset,
                                 current[bar], detail_layer::kStatPage);
  }
  y += Line(kBarsPitch);
  const std::array<int, 2> colors{kDpGaugeColor, kPpGaugeColor};
  for (std::size_t bar = 0; bar < shown.size(); ++bar) {
    if (shown[bar]) {
      const int divisor = std::max(maximum[bar], 1);
      host.DrawStatGauge(
          colors[bar],
          ((current[bar] << kGaugeWidthShift) + divisor - 1) / divisor,
          y | label_x[bar], detail_layer::kStatPage);
    }
  }
}
}  // namespace VS::Menu::Framework
