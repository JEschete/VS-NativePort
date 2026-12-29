#include "Content/ActionCatalog.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Content/ActionCategoryCatalog.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableLabel.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
constexpr std::int64_t kByteMax = 255;
constexpr std::int64_t kFiveBitMax = 31;

template <std::size_t N>
constexpr std::array<EnumValue, N> Numbered(
    const std::array<std::string_view, N>& names) {
  std::array<EnumValue, N> values{};
  for (std::size_t code = 0; code < N; ++code) {
    values[code] = {static_cast<std::int64_t>(code), names[code]};
  }
  return values;
}

// The action record's 3-bit type. It also selects the cost resource: the
// battle code spends MP, RISK, HP or weapon PP for kinds 1 to 4.
// decomp: vs_Action.type (src/SLUS_010.40/actions.h:29-62)
constexpr std::array<std::string_view, 8> kKindNames{
    "none",      "spell", "ability",     "break-art",
    "weapon-pp", "item",  "base-attack", "trap",
};
constexpr auto kKinds = Numbered(kKindNames);
constexpr std::array<std::string_view, 4> kZoomNames{
    "follow",
    "zoom-in",
    "zoom-out",
    "hold",
};
constexpr auto kZooms = Numbered(kZoomNames);
constexpr std::array<EnumValue, 2> kSlots{{
    {0, "first"},
    {1, "second"},
}};
// Bits 4 to 15 are the record's AI flag word; 0 to 3 are never read. Only the
// enemy AI reads bits 4 to 15. The last three are the record's own flags.
// Docs\pipeline\ACTION_HITS.md section 4.7.2 defines each.
// decomp: vs_ActionFlags (src/SLUS_010.40/actions.h:17-27)
// decomp: BATTLE.PRG func_800DCC94 (src/BATTLE/BATTLE.PRG/74088.c:164)
// decomp: func_800E4CF4 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:496)
constexpr std::array<EnumValue, 15> kBehaviors{{
    {0x10, "special-mode"},
    {0x20, "rarely-chosen"},
    {0x40, "fallback-eligible"},
    {0x80, "shaped-area"},
    {0x100, "targets-unconditionally"},
    {0x200, "targets-status-restricted"},
    {0x400, "targets-low-mp"},
    {0x800, "targets-low-hp"},
    {0x1000, "ignores-sight"},
    {0x2000, "radial-area"},
    {0x4000, "beneficial"},
    {0x8000, "harmful"},
    {kBehaviorMenuAction, "menu-action"},
    {kBehaviorHitsFirstObstruction, "hits-first-obstruction"},
    {kBehaviorStartsUnlocked, "starts-unlocked"},
}};
// The attack prerequisite table's slots. Several slots behave identically
// (never 0 to 3, always 0 to 2); the data uses distinct codes, so each keeps
// its own name.
// decomp: attackPrerequisiteFunctions (src/BATTLE/BATTLE.PRG/146C.c:301)
constexpr std::array<std::string_view, 40> kPrerequisiteNames{
    "never-0",
    "always-0",
    "always-1",
    "always-2",
    "undead",
    "not-undead",
    "never-1",
    "never-2",
    "never-3",
    "can-apply-strength-down",
    "can-apply-intelligence-down",
    "can-apply-agility-down",
    "can-apply-equipment-down",
    "can-apply-half-movement",
    "can-apply-strength-up",
    "can-apply-intelligence-up",
    "can-apply-agility-up",
    "can-apply-equipment-up",
    "can-apply-quicken",
    "can-apply-silence",
    "can-apply-magic-ward",
    "can-apply-regeneration",
    "can-apply-paralysis",
    "can-apply-poison",
    "can-apply-numbness",
    "can-apply-curse",
    "can-apply-air-attack-up",
    "can-apply-fire-attack-up",
    "can-apply-earth-attack-up",
    "can-apply-water-attack-up",
    "can-apply-air-defense-up",
    "can-apply-fire-defense-up",
    "can-apply-earth-defense-up",
    "can-apply-water-defense-up",
    "can-apply-analyze",
    "can-apply-instant-defeat-undead",
    "can-apply-instant-defeat-living",
    "unused-0",
    "unused-1",
    "unused-2",
};
constexpr auto kPrerequisites = Numbered(kPrerequisiteNames);
// The upstream names of slots 34-36, which this catalog spelled until the
// names said what they check: 34 the analyze rule, 35 and 36 the
// instant-defeat rule for undead and for living targets (Banish and Drain
// Mind use 36).
// decomp: hitPrerequisiteCanApplyBanish (src/BATTLE/BATTLE.PRG/146C.c:10429)
// decomp: hitPrerequisiteCanApplyExorcise (src/BATTLE/BATTLE.PRG/146C.c:10434)
// decomp: hitPrerequisiteCanApplyDrain (src/BATTLE/BATTLE.PRG/146C.c:10443)
constexpr std::array<EnumValue, 3> kLegacyPrerequisites{{
    {34, "can-apply-banish"},
    {35, "can-apply-exorcise"},
    {36, "can-apply-drain"},
}};
// The battle effect table's slots. apply-* and cure-* add or remove the status
// rule of that name. recover-hp-on-* heal only when the hit being answered
// matches. The mark-success slots behave identically, as do the unused
// slots, which are empty in the original and refused natively.
// decomp: actionEffectMediators (src/BATTLE/BATTLE.PRG/146C.c:302)
constexpr std::array<std::string_view, 70> kEffectNames{
    "unused-0",
    "apply-strength-down",
    "apply-intelligence-down",
    "apply-agility-down",
    "apply-equipment-down",
    "apply-legs-impaired",
    "apply-strength-up",
    "apply-intelligence-up",
    "apply-agility-up",
    "apply-equipment-up",
    "apply-quicken",
    "apply-silence",
    "apply-magic-ward",
    "apply-regeneration",
    "apply-analyze",
    "apply-paralysis",
    "apply-poison",
    "apply-numbness",
    "apply-curse",
    "apply-air-attack-up",
    "apply-fire-attack-up",
    "apply-earth-attack-up",
    "apply-water-attack-up",
    "apply-air-defense-up",
    "apply-fire-defense-up",
    "apply-earth-defense-up",
    "apply-water-defense-up",
    "cure-paralysis",
    "cure-poison",
    "cure-curse",
    "cure-numbness",
    "dispel",
    "cure-paralysis-poison-and-numbness",
    "mark-success-0",
    "instant-defeat",
    "armor-wear-from-damage",
    "mark-success-1",
    "set-script-flag-64",
    "set-script-flag-32",
    "mark-success-2",
    "recover-hp-on-spell-hit",
    "recover-hp-on-non-spell-hit",
    "recover-hp-on-physical-hit",
    "recover-hp-on-air-hit",
    "recover-hp-on-fire-hit",
    "recover-hp-on-earth-hit",
    "recover-hp-on-water-hit",
    "recover-hp-on-light-hit",
    "recover-hp-on-dark-hit",
    "recover-hp-on-damage",
    "random-strength-increase",
    "random-intelligence-increase",
    "random-agility-increase",
    "random-max-hp-increase",
    "random-max-mp-increase",
    "random-strength-decrease",
    "random-intelligence-decrease",
    "random-agility-decrease",
    "damage",
    "drain-mp",
    "drain-weapon-pp",
    "drain-shield-pp",
    "recover-hp",
    "recover-mp",
    "recover-weapon-pp",
    "recover-weapon-dp",
    "reduce-risk",
    "unused-1",
    "unused-2",
    "unused-3",
};
constexpr auto kEffects = Numbered(kEffectNames);
static_assert(kEffects.size() ==
              static_cast<std::size_t>(HitEffect::kUnused3) + 1);
// decomp: hitFunctions (Native/Game/src/Battle/HitChance.hpp:25)
constexpr std::array<std::string_view, 8> kHitFunctionNames{
    "none",
    "follows-previous-hit",
    "gem-modifier",
    "agility-difference",
    "intelligence-difference",
    "agility-difference-2",
    "risk",
    "chain-evasion",
};
constexpr auto kHitFunctions = Numbered(kHitFunctionNames);
// decomp: statCalculators (src/BATTLE/BATTLE.PRG/146C.c:303)
constexpr std::array<std::string_view, 27> kStatCalculatorNames{
    "none",
    "last-value",
    "physical-damage-without-status-modifiers",
    "magic-damage",
    "previous-hit-factor-0",
    "hp-lost-factor",
    "previous-hit-factor-1",
    "current-hp-factor",
    "weapon-pp",
    "magic-damage-received-factor",
    "physical-damage-received-factor-0",
    "mp-lost-factor",
    "trap-panel-damage",
    "hp-healed",
    "heal-panel-hp-healed",
    "item-recovery",
    "recoverable-hp",
    "recoverable-mp",
    "previous-hit-factor-2",
    "magic-damage-received-of-type-factor",
    "physical-damage-received-factor-1",
    "spell-cost-factor",
    "damage-received-factor",
    "shield-pp",
    "last-value-factor",
    "physical-damage-with-status-modifiers",
    "risk",
};
constexpr auto kStatCalculators = Numbered(kStatCalculatorNames);
// Slot 23 reads the user's shield PP, not DP; the catalog spelled it as
// upstream does until it was named for what it reads.
// decomp: getEquippedShieldDp (src/BATTLE/BATTLE.PRG/146C.c:12138)
constexpr std::array<EnumValue, 1> kLegacyStatCalculators{{
    {23, "equipped-shield-dp"},
}};
// Zero follows the drawn weapon; the others are the physical and six elemental
// affinities in the order the item tables use.
constexpr std::array<std::string_view, 8> kAffinityNames{
    "weapon", "physical", "air", "fire", "earth", "water", "light", "dark",
};
constexpr auto kAffinities = Numbered(kAffinityNames);

constexpr ColumnSpec Integer(std::string_view name, std::int64_t maximum,
                             std::string_view description) {
  return {.name = name,
          .type = ColumnType::kInteger,
          .minimum = 0,
          .maximum = maximum,
          .references = {},
          .description = description};
}
constexpr ColumnSpec Renamed(ColumnSpec column,
                             std::span<const EnumValue> legacy_values) {
  column.legacy_values = legacy_values;
  return column;
}

// Volume extents are 32 world units a step (a room tile is 128); see the zone
// part ranges for each axis. For a chosen single target, range_x 255 takes
// the attacker's weapon extents and angle in place of range_x, range_y,
// range_z and range_angle but keeps the action's shape; the area collector's
// test for it never matches, so area actions keep their own values. A source
// area aims the range volume at the target instead of using range_angle. The
// angle tilts the volume about its across axis; an actor faces away from its
// heading's +z, so 24 leans a range volume forward (ACTION_HITS.md 4.7.3).
// decomp: func_80071F68 (src/BATTLE/BATTLE.PRG/146C.c:3898)
// decomp: func_80072734 (src/BATTLE/BATTLE.PRG/146C.c:4054)
// decomp: func_800719FC (src/BATTLE/BATTLE.PRG/146C.c:3803)
// decomp: func_800C1564 (src/BATTLE/BATTLE.PRG/58578.c:360)
// decomp: func_800E437C (src/BATTLE/BATTLE.PRG/6E4CCShared.h:478)
constexpr std::string_view kRangeXText{
    "The range volume's extent, 32 world units a step. 255, on an action "
    "whose category has a chosen single target (as the base attacks do), "
    "takes the attacker's weapon extents (blade range plus reach) and angle "
    "in place of range_x, range_y, range_z and range_angle, keeping "
    "range_shape; actions with an area extent always use the values "
    "written.",
};
constexpr std::string_view kRangeText{
    "The range volume's extent, 32 world units a step; replaced by the "
    "weapon's when range_x 255 takes the weapon extents.",
};
constexpr std::string_view kRangeAngleText{
    "The range volume's tilt, in 11.25-degree steps (1/32 turn): 24 lays its "
    "height axis flat ahead of the user, 8 flat behind and 16 upside down "
    "(ACTION_HITS.md section 4.7.3). Replaced by the weapon's when range_x "
    "255 takes the weapon extents; a source-area action aims the volume at "
    "its target instead.",
};
constexpr std::string_view kAreaText{
    "The area volume's extent around its centre, 32 world units a step.",
};
constexpr std::string_view kAngleText{
    "The area volume's tilt, in 11.25-degree steps (1/32 turn): 8 lays its "
    "height axis flat toward the map's +z, 24 toward its -z and 16 upside "
    "down (ACTION_HITS.md section 4.7.3).",
};
constexpr std::array kActionColumns{
    ColumnSpec{
        .name = "id",
        .type = ColumnType::kId,
        .references = {},
        .description =
            "Semantic identity: action.<name> or action.placeholder-<role>. "
            "Repeated names have distinct suffixes.",
    },
    ColumnSpec{
        .name = "name",
        .type = ColumnType::kText,
        .references = {},
        .description =
            "Single-line native label with ordinary spaces and {level} for "
            "the level glyph. Only original export limits the encoded size.",
    },
    ColumnSpec{
        .name = "legacy_id",
        .type = ColumnType::kInteger,
        .minimum = 0,
        .maximum = kByteMax,
        .references = {},
        .description = "The original table index, when this action has a "
                       "memory-card or imported-script representation.",
        .optional = true,
    },
    EnumColumn("kind", kKinds,
               "What the action is. Spells spend MP, abilities RISK, break "
               "arts HP and weapon-pp actions the equipped weapon's PP; "
               "items and traps spend nothing here, and a base attack's "
               "cost comes from the weapon. No shipped action is "
               "weapon-pp."),
    ColumnSpec{
        .name = "category",
        .type = ColumnType::kReference,
        .references = "action-categories",
        .description = "How the action picks and filters its targets.",
    },
    Integer("cost", std::numeric_limits<std::int32_t>::max(),
            "How much of the kind's resource one use spends; 255 on the base "
            "attack means the weapon decides."),
    Integer("recovery_delay", UINT16_MAX,
            "The delay before the actor acts again: the actor waits (this + "
            "its recovery bonus) * 256 / 35 battle updates. 255 means the "
            "equipped weapon's delay; actions 22-53 add no delay."),
    EnumColumn("camera_zoom", kZooms,
               "Camera mode, not a distance. Zoom-in becomes follow at 449 "
               "world units or more from the source root to the first target. "
               "Zoom-in and zoom-out move the camera by up to 192 units per "
               "update toward 1536 and 2304 respectively."),
    // decomp: func_8007138C (src/BATTLE/BATTLE.PRG/146C.c:3618)
    // decomp: func_80073D30 (src/BATTLE/BATTLE.PRG/146C.c:4639)
    // Chest targets are tagged 0x20 | index (func_80071F68) and the swap
    // tests 0x10 of that tag (func_800708EC), so chests 16 and up.
    // decomp: func_80071F68 (src/BATTLE/BATTLE.PRG/146C.c:3898)
    // decomp: func_800708EC (src/BATTLE/BATTLE.PRG/146C.c:3368)
    ColumnSpec{
        .name = "effect_package",
        .type = ColumnType::kReference,
        .references = kEffectCatalogTable,
        .description =
            "The effect an action whose behavior has menu-action plays when "
            "it is presented, by effect id: effect.rend is "
            "effects/rend.json. Empty or none plays no effect. Other actions "
            "never read it: a trap panel plays the package numbered like its "
            "action whatever this says. Actions may share an effect. An "
            "action set to the effect converted from EFFECT/E039.P plays the "
            "one from EFFECT/E036.P instead when its target is a treasure "
            "chest 17th or later in its room's chest list.",
        .legacy_name = "effect_id",
        .optional = true,
        .allow_none = true,
    },
    Integer("range_x", kByteMax, kRangeXText),
    Integer("range_y", kByteMax, kRangeText),
    Integer("range_z", kByteMax, kRangeText),
    EnumColumn("range_shape", kVolumeShapes,
               "The range volume's shape; none contains nothing. "
               "ACTION_HITS.md section 4.7.3 gives each shape's geometry "
               "and where each category places the volume."),
    Integer("range_angle", kFiveBitMax, kRangeAngleText),
    Integer("area_range_x", kByteMax, kAreaText),
    Integer("area_range_y", kByteMax, kAreaText),
    Integer("area_range_z", kByteMax, kAreaText),
    EnumColumn("area_shape", kVolumeShapes,
               "The area volume's shape, centred on the point a ground-area "
               "action chooses; other categories do not target with it "
               "(ACTION_HITS.md section 4.7.3)."),
    Integer("area_angle", kFiveBitMax, kAngleText),
    ColumnSpec{
        .name = "behavior",
        .type = ColumnType::kFlags,
        .minimum = 0,
        .maximum = UINT32_MAX,
        .references = {},
        .description =
            "Flags the battle and AI code read; ACTION_HITS.md section "
            "4.7.2 defines each. The first twelve matter only when an "
            "enemy uses the action. harmful limits the AI to opponents and "
            "beneficial to allies; a beneficial action also needs "
            "targets-unconditionally or an ally matching targets-low-hp "
            "(HP below half), targets-low-mp or targets-status-restricted. "
            "ignores-sight allows a target out of sight; shaped-area and "
            "radial-area keep the target beyond the area's reach; "
            "rarely-chosen makes the AI pass the action over in 115 of 128 "
            "evaluations; fallback-eligible keeps it as a last resort; "
            "special-mode makes an enemy spawned in special-action mode "
            "skip its hit simulation. menu-action actions are chosen from "
            "a menu (cancelling targeting returns to it) and are presented "
            "with their effect rather than a melee animation; "
            "hits-first-obstruction hits the terrain or actor in the way "
            "instead of the target; starts-unlocked is the state a new game "
            "begins in.",
        .enumeration = kBehaviors,
    },
};
enum ActionColumn : std::size_t {
  kIdColumn,
  kNameColumn,
  kLegacyIdColumn,
  kKindColumn,
  kCategoryColumn,
  kCostColumn,
  kRecoveryDelayColumn,
  kCameraZoomColumn,
  kEffectPackageColumn,
  kRangeXColumn,
  kRangeYColumn,
  kRangeZColumn,
  kRangeShapeColumn,
  kRangeAngleColumn,
  kAreaXColumn,
  kAreaYColumn,
  kAreaZColumn,
  kAreaShapeColumn,
  kAreaAngleColumn,
  kBehaviorColumn,
  kActionColumnCount,
};
static_assert(kActionColumns.size() == kActionColumnCount);

// The hit columns describe what the battle code does with each value; the
// formulas are in Docs/pipeline/ACTION_HITS.md (ASSET_PIPELINE §4.7.1).
// decomp: canPerformAttack (src/BATTLE/BATTLE.PRG/146C.c:10458)
// decomp: doesAttackHit (src/BATTLE/BATTLE.PRG/146C.c:10059)
// decomp: getPhysicalAttackDamage (src/BATTLE/BATTLE.PRG/146C.c:11202)
// decomp: damageFromTrapPanel (src/BATTLE/BATTLE.PRG/146C.c:11655)
// decomp: itemRecovery (src/BATTLE/BATTLE.PRG/146C.c:12032)
constexpr std::array kHitColumns{
    ColumnSpec{
        .name = "action",
        .type = ColumnType::kReference,
        .references = "actions",
        .description = "The action the hit belongs to.",
    },
    ColumnSpec{.name = "slot",
               .type = ColumnType::kInteger,
               .minimum = 0,
               .maximum = std::numeric_limits<int>::max() - 1,
               .references = {},
               .description =
                   "Zero-based hit order: first (0), second (1), then 2, 3 "
                   "and so on. Either original slot may be absent. "
                   "Additional slots start at 2 and cannot skip numbers.",
               .enumeration = kSlots},
    EnumColumn(
        "effect", kEffects,
        "What the hit does to each target it lands on, using the stat "
        "calculator's amount where it needs one. apply-X and cure-X add or "
        "remove status X; cure-paralysis-poison-and-numbness removes all three "
        "and dispel removes every stat, element, quicken, silence, "
        "regeneration and magic-ward status. damage takes the amount from HP "
        "and wears the equipment. drain-mp takes the amount from MP, at most "
        "what the target has; drain-weapon-pp empties the target's weapon PP "
        "and drain-shield-pp its shield PP (only when the answered hit did "
        "damage). recover-hp, recover-mp, recover-weapon-pp and "
        "recover-weapon-dp add the amount; reduce-risk lowers risk by it. "
        "recover-hp-on-X heals the amount only when the hit being answered "
        "matches X: a spell, a non-spell, that affinity or any damage. "
        "random-X-increase and -decrease change that stat by 1-4. "
        "instant-defeat clears the statuses the instant-defeat rule lists and "
        "takes all remaining HP. armor-wear-from-damage wears the hit limb's "
        "armor DP by twice the HP damage already queued. mark-success-0 to "
        "-2 mark the user's action as succeeded for the field abilities that "
        "check it. set-script-flag-32 and -64 set that script flag to 1 when "
        "executed. unused-0 to -3 are refused."),
    Renamed(
        EnumColumn(
            "prerequisite", kPrerequisites,
            "Which targets the hit applies to, checked per target before the "
            "roll; a target that fails is skipped, and on the first hit it "
            "also counts as a miss. never-0 disables the hit. never-1, never-2 "
            "and never-3 make it direct: it applies once to the first target "
            "with no check and no roll, so hit_function is unread. always-2 "
            "applies it to the user instead. always-0, always-1 and unused-0 "
            "to -2 accept every target, except that always-0 on the second hit "
            "skips a target whose first hit was cancelled. undead and "
            "not-undead accept only that enemy class. can-apply-X accepts a "
            "target that can receive status X: the rule exists, the target is "
            "not immune and no blocking status is active. Equipment up and "
            "down also need armor, a shield or a blade; the attack-ups a "
            "blade; the defense-ups armor or a shield. "
            "can-apply-instant-defeat-undead and -living also accept only "
            "undead or only living targets. Earlier names: can-apply-banish "
            "(now -analyze), can-apply-exorcise (-instant-defeat-undead) and "
            "can-apply-drain (-instant-defeat-living)."),
        kLegacyPrerequisites),
    EnumColumn(
        "hit_function", kHitFunctions,
        "How the percent chance to hit is worked out when the hit rolls. "
        "follows-previous-hit: 100 if the action's last roll landed (for one "
        "target, its first hit), else a miss. gem-modifier: 100, +20 with the "
        "matching accuracy gem on the user's drawn weapon, -20 for each "
        "matching protective gem on the target's drawn shield. "
        "agility-difference: 100 + the user's agility - the target's agility "
        "and limb defense, each scaled by (100 - its risk)%. "
        "intelligence-difference: the same with intelligence and no 100, the "
        "target's side also scaled by its HP fraction. agility-difference-2: "
        "130 - the action's cost in place of 100. These three vary by up to "
        "5 either way when executed and add the gem bonuses. risk: (user's "
        "risk + 150) x 100 / 256. chain-evasion: (255 - the target limb's "
        "chain_evasion) x 100 / 255. none: refused if rolled. A spell starts "
        "at 0 against a spell-immune target. The chance doubles against a "
        "left-arm-impaired target and is capped at 100; the player's rolls "
        "then get a hidden +10."),
    Renamed(
        EnumColumn(
            "stat_calculator", kStatCalculators,
            "How the amount the effect uses is worked out. "
            "physical-damage-with-status-modifiers and -without- use strength "
            "(with halves it while the user is right-arm-impaired), "
            "magic-damage intelligence and hp-healed intelligence for "
            "healing: the user's stat and gear rating scaled by stat_factor, "
            "less the target's stat, armor and shield defense, with random "
            "variation. item-recovery: 5 x stat_factor, varying by up to 5. "
            "recoverable-hp and -mp: the target's missing HP or MP. risk: the "
            "target's risk. weapon-pp and shield-pp: the user's weapon or "
            "shield PP (shield-pp was equipped-shield-dp). hp-lost-factor and "
            "mp-lost-factor: the user's missing HP or MP x stat_factor / 10. "
            "current-hp-factor: the target's HP x stat_factor / 100. "
            "previous-hit-factor-0 to -2: the HP and MP damage the chained "
            "attack dealt its first target x stat_factor / 10. magic-, "
            "physical- and damage-received factors: the answered hit's damage "
            "x stat_factor / 10 when it did damage and was a spell, not a "
            "spell, or either. spell-cost-factor: the answered spell's MP "
            "cost x stat_factor / 10. last-value: the previous calculation's "
            "amount; last-value-factor: it x stat_factor / 10. "
            "trap-panel-damage and heal-panel-hp-healed: the target's max HP / "
            "10 x stat_factor + 10 per trap level, less its defense. "
            "weapon-pp and the hp-lost, mp-lost, current-hp and previous-hit "
            "calculators add 1 for each earlier ability in a chain. none: no "
            "amount, for status effects."),
        kLegacyStatCalculators),
    Integer("stat_factor", kByteMax,
            "The stat calculator's multiplier: +10% attack per point for the "
            "damage and healing calculators, 5 HP or MP per point for "
            "item-recovery, tenths for the *-factor calculators (hundredths "
            "for current-hp-factor) and the max-HP multiplier for the trap "
            "panels. The other calculators ignore it."),
    EnumColumn("damage_type", kDamageTypes,
               "The hit's damage type; none lets a physical hit use the "
               "user's weapon's, or blunt without a blade."),
    EnumColumn("affinity", kAffinities,
               "The hit's element. weapon takes the user's drawn blade's "
               "highest affinity, or physical when the weapon is sheathed, "
               "absent or has none above zero. hp-healed refuses weapon, and "
               "physical while the user's weapon is drawn."),
};
enum HitColumn : std::size_t {
  kHitActionColumn,
  kHitSlotColumn,
  kHitEffectColumn,
  kHitPrerequisiteColumn,
  kHitFunctionColumn,
  kHitStatCalculatorColumn,
  kHitStatFactorColumn,
  kHitDamageTypeColumn,
  kHitAffinityColumn,
  kHitColumnCount,
};
static_assert(kHitColumns.size() == kHitColumnCount);

constexpr std::array<std::string_view, 1> kActionKey{"id"};
constexpr std::array<std::string_view, 2> kHitKey{"action", "slot"};
constexpr TableSpec kActionsSpec = {
    .name = "actions",
    .description =
        "Every battle action: spells, abilities, break arts, items, traps and "
        "the base attacks. Hits are in action-hits.",
    .columns = kActionColumns,
    .key = kActionKey,
};
constexpr TableSpec kActionHitsSpec = {
    .name = "action-hits",
    .description = "Each action's hits, resolved in slot order.",
    .columns = kHitColumns,
    .key = kHitKey,
};

std::string_view LabelOf(std::span<const EnumValue> domain, std::int64_t code) {
  const auto found = std::ranges::find(domain, code, &EnumValue::code);
  return found == domain.end() ? std::string_view{} : found->name;
}

std::string Label(std::span<const EnumValue> domain, std::int64_t code) {
  const auto name = LabelOf(domain, code);
  return name.empty() ? std::to_string(code) : std::string(name);
}

std::expected<ActionCatalog, std::string> FromRows(
    std::span<const TableRow> actions, std::span<const TableRow> hits,
    const ActionCategoryCatalog& categories) {
  ActionCatalog catalog;
  std::array<bool, kActionCount> seen{};
  catalog.native_actions.reserve(actions.size());
  std::map<std::string, ActionRule*> by_id;
  for (const auto& row : actions) {
    const bool has_legacy_id = !row.cells[kLegacyIdColumn].empty();
    std::size_t legacy = 0;
    if (has_legacy_id) {
      legacy = static_cast<std::size_t>(row.values[kLegacyIdColumn]);
      if (seen[legacy]) {
        return std::unexpected(CellError(row.source, row.line, "legacy_id",
                                         "duplicate action index"));
      }
      seen[legacy] = true;
    }
    const auto category = categories.Resolve(row.cells[kCategoryColumn]);
    if (!category) {
      return std::unexpected(CellError(row.source, row.line, "category",
                                       "unknown action category"));
    }
    const auto& identity = row.cells[kIdColumn];
    const auto name = ParseNativeText(row.cells[kNameColumn], identity);
    if (!name) {
      return std::unexpected(
          CellError(row.source, row.line, "name", name.error()));
    }
    if (auto valid = ValidateVariableLabel(*name, identity); !valid) {
      return std::unexpected(
          CellError(row.source, row.line, "name", valid.error()));
    }
    const auto byte = [&row](std::size_t column) {
      return static_cast<std::uint8_t>(row.values[column]);
    };
    ActionRule rule{
        .id = row.cells[kIdColumn],
        .name = row.cells[kNameColumn],
        .kind = byte(kKindColumn),
        .category = *category,
        .cost = static_cast<std::uint32_t>(row.values[kCostColumn]),
        .recovery_delay =
            static_cast<std::uint16_t>(row.values[kRecoveryDelayColumn]),
        .camera_zoom = byte(kCameraZoomColumn),
        .effect = row.cells[kEffectPackageColumn] == kNoneReference
                      ? std::string()
                      : row.cells[kEffectPackageColumn],
        .behavior = static_cast<std::uint32_t>(row.values[kBehaviorColumn]),
        .range = {{byte(kRangeXColumn), byte(kRangeYColumn),
                   byte(kRangeZColumn)},
                  byte(kRangeShapeColumn),
                  byte(kRangeAngleColumn)},
        .area = {{byte(kAreaXColumn), byte(kAreaYColumn), byte(kAreaZColumn)},
                 byte(kAreaShapeColumn),
                 byte(kAreaAngleColumn)},
    };
    ActionRule* stored = nullptr;
    if (has_legacy_id) {
      catalog.actions[legacy] = std::move(rule);
      stored = &catalog.actions[legacy];
    } else {
      if (catalog.native_actions.size() >
          static_cast<std::size_t>(std::numeric_limits<int>::max()) -
              kActionCount) {
        return std::unexpected(
            CellError(row.source, row.line, "id",
                      "native actions exceed the runtime action index range"));
      }
      catalog.native_actions.push_back(std::move(rule));
      stored = &catalog.native_actions.back();
    }
    by_id.emplace(row.cells[kIdColumn], stored);
  }
  if (std::ranges::find(seen, false) != seen.end()) {
    return std::unexpected(CellError(kActionsPath, 1, "legacy_id",
                                     "missing required action index"));
  }
  // Grow from actual rows, never from the largest authored slot number.
  std::vector<const TableRow*> ordered;
  ordered.reserve(hits.size());
  for (const auto& row : hits) ordered.push_back(&row);
  std::ranges::sort(ordered, {}, [](const TableRow* row) {
    return row->values[kHitSlotColumn];
  });
  for (const auto* entry : ordered) {
    const auto& row = *entry;
    const auto owner = by_id.find(row.cells[kHitActionColumn]);
    if (owner == by_id.end()) {
      return std::unexpected(CellError(row.source, row.line, "action",
                                       "names no action in actions.csv"));
    }
    const auto byte = [&row](std::size_t column) {
      return static_cast<std::uint8_t>(row.values[column]);
    };
    const ActionHit hit{
        .effect = static_cast<HitEffect>(row.values[kHitEffectColumn]),
        .prerequisite = byte(kHitPrerequisiteColumn),
        .hit_function = byte(kHitFunctionColumn),
        .stat_calculator = byte(kHitStatCalculatorColumn),
        .stat_factor = byte(kHitStatFactorColumn),
        .damage_type = byte(kHitDamageTypeColumn),
        .affinity = byte(kHitAffinityColumn),
    };
    if (hit == ActionHit{}) {
      return std::unexpected(
          CellError(row.source, row.line, "effect",
                    "an all-zero hit is no hit; remove the row instead"));
    }
    auto& sequence = owner->second->hits;
    const auto slot = static_cast<std::size_t>(row.values[kHitSlotColumn]);
    if (slot > sequence.size()) {
      return std::unexpected(
          CellError(row.source, row.line, "slot",
                    std::format("action '{}' is missing hit slot {}",
                                owner->first, sequence.size())));
    }
    if (slot == sequence.size()) {
      sequence.push_back(hit);
    } else if (sequence[slot]) {
      return std::unexpected(
          CellError(row.source, row.line, "slot", "duplicate hit slot"));
    } else {
      sequence[slot] = hit;
    }
  }
  return catalog;
}
}  // namespace

std::span<const EnumValue> ActionKinds() { return kKinds; }
std::span<const EnumValue> ActionVolumeShapes() { return kVolumeShapes; }
std::span<const EnumValue> ActionCameraZooms() { return kZooms; }
std::span<const EnumValue> ActionBehaviors() { return kBehaviors; }
std::span<const EnumValue> HitPrerequisites() { return kPrerequisites; }
std::span<const EnumValue> HitEffects() { return kEffects; }
std::span<const EnumValue> HitFunctions() { return kHitFunctions; }
std::span<const EnumValue> HitStatCalculators() { return kStatCalculators; }
std::span<const EnumValue> HitAffinities() { return kAffinities; }

const ActionRule* ActionCatalog::Rule(int legacy_action) const {
  return legacy_action >= 0 &&
                 static_cast<std::size_t>(legacy_action) < actions.size()
             ? &actions[static_cast<std::size_t>(legacy_action)]
             : nullptr;
}

const ActionRule* ActionCatalog::RuleByIdentity(
    std::string_view identity) const {
  const auto index = RuntimeIndex(identity);
  return index ? RuleByRuntimeIndex(*index) : nullptr;
}

const ActionRule* ActionCatalog::RuleByRuntimeIndex(int index) const {
  if (index < 0) return nullptr;
  if (static_cast<std::size_t>(index) < actions.size()) {
    return &actions[static_cast<std::size_t>(index)];
  }
  const auto native_index = index - static_cast<int>(actions.size());
  return native_index >= 0 &&
                 static_cast<std::size_t>(native_index) < native_actions.size()
             ? &native_actions[static_cast<std::size_t>(native_index)]
             : nullptr;
}

std::optional<int> ActionCatalog::RuntimeIndex(
    std::string_view identity) const {
  for (std::size_t index = 0; index < actions.size(); ++index) {
    if (actions[index].id == identity) {
      return static_cast<int>(index);
    }
  }
  for (std::size_t index = 0; index < native_actions.size(); ++index) {
    if (native_actions[index].id == identity &&
        index <= static_cast<std::size_t>(std::numeric_limits<int>::max()) -
                     actions.size()) {
      return static_cast<int>(actions.size() + index);
    }
  }
  for (const auto& role : PlaceholderActions()) {
    if (role.previous == identity && actions.at(role.legacy).id == role.id) {
      return static_cast<int>(role.legacy);
    }
  }
  return std::nullopt;
}

std::optional<std::uint8_t> ActionCatalog::LegacyId(
    std::string_view identity) const {
  const auto index = RuntimeIndex(identity);
  if (index && static_cast<std::size_t>(*index) < actions.size()) {
    return static_cast<std::uint8_t>(*index);
  }
  return std::nullopt;
}

std::span<const PlaceholderAction> PlaceholderActions() {
  // These are names for the imported controls, not replacements for the
  // literal in-game text. A grid slot need not have a hit or a menu action.
  static constexpr auto kRoles = std::to_array<PlaceholderAction>({
      {0, "action.untitled-000", "action.placeholder-empty"},
      {15, "action.untitled-015", "action.placeholder-grid-no-hit"},
      {16, "action.untitled-016", "action.placeholder-grid-no-hit-2"},
      {20, "action.untitled-020",
       "action.placeholder-grid-aqua-guard-reference"},
      {33, "action.untitled-033", "action.placeholder-ignores-sight"},
      {36, "action.untitled-036", "action.placeholder-ignores-sight-2"},
      {38, "action.untitled-038", "action.placeholder-ignores-sight-3"},
      {39, "action.untitled-039", "action.placeholder-ignores-sight-4"},
      {59, "action.untitled-059", "action.placeholder-menu-death-vapor"},
      {64, "action.untitled-064", "action.placeholder-menu-holy-light"},
      {89, "action.untitled-089", "action.placeholder-menu-target-gimmick"},
      {142, "action.untitled-142", "action.placeholder-menu-lich-spirit"},
      {150, "action.untitled-150", "action.placeholder-item-idle-timeline"},
      {166, "action.untitled-166", "action.placeholder-item-child-impact"},
      {175, "action.untitled-175", "action.placeholder-item-signal-source"},
      {176, "action.untitled-176", "action.placeholder-item-signal-source-2"},
      {183, "action.untitled-183",
       "action.placeholder-item-harmful-child-impact"},
  });
  return kRoles;
}

std::string ActionSlug(std::string_view name) {
  std::string slug;
  bool separate = false;
  for (std::size_t at = 0; at < name.size(); ++at) {
    const char glyph = name[at];
    if (glyph == '{') {
      const auto close = name.find('}', at);
      if (close == std::string_view::npos) break;
      at = close;
      separate = true;
    } else if ((glyph >= 'a' && glyph <= 'z') ||
               (glyph >= '0' && glyph <= '9')) {
      if (separate && !slug.empty()) slug += '-';
      separate = false;
      slug += glyph;
    } else if (glyph >= 'A' && glyph <= 'Z') {
      if (separate && !slug.empty()) slug += '-';
      separate = false;
      slug += static_cast<char>(glyph - 'A' + 'a');
    } else if (glyph != '\'') {
      separate = true;
    }
  }
  return slug;
}

std::array<std::string, kActionCount> ActionIdentities(
    const std::array<std::string, kActionCount>& names) {
  std::array<std::string, kActionCount> identities;
  std::set<std::string> used;
  for (std::size_t index = 0; index < kActionCount; ++index) {
    auto base = ActionSlug(names[index]);
    if (base.empty() || base == "untitled") {
      const auto roles = PlaceholderActions();
      const auto role =
          std::ranges::find(roles, index, &PlaceholderAction::legacy);
      base = role == roles.end()
                 ? "placeholder"
                 : role->id.substr(std::string_view("action.").size());
    }
    auto candidate = "action." + base;
    for (int repeat = 2; !used.insert(candidate).second; ++repeat) {
      candidate = std::format("action.{}-{}", base, repeat);
    }
    identities[index] = std::move(candidate);
  }
  return identities;
}

const TableSpec& ActionsSpec() { return kActionsSpec; }
const TableSpec& ActionHitsSpec() { return kActionHitsSpec; }
std::vector<CatalogTableSource> ActionCatalogSources() {
  return {{kActionsSpec, Platform::Utf8Path(kActionsPath)},
          {kActionHitsSpec, Platform::Utf8Path(kActionHitsPath)}};
}

std::string FormatActions(const ActionCatalog& catalog) {
  std::vector<std::vector<std::string>> rows;
  const auto append = [&rows](const ActionRule& rule,
                              std::optional<std::size_t> legacy_id) {
    const auto number = [](std::uint32_t value) {
      return std::to_string(value);
    };
    rows.push_back({
        rule.id,
        rule.name,
        legacy_id ? std::to_string(*legacy_id) : std::string(),
        Label(kKinds, rule.kind),
        rule.category.Identity(),
        number(rule.cost),
        number(rule.recovery_delay),
        Label(kZooms, rule.camera_zoom),
        rule.effect.empty() ? std::string(kNoneReference) : rule.effect,
        number(rule.range.extent[0]),
        number(rule.range.extent[1]),
        number(rule.range.extent[2]),
        Label(kVolumeShapes, rule.range.shape),
        number(rule.range.angle),
        number(rule.area.extent[0]),
        number(rule.area.extent[1]),
        number(rule.area.extent[2]),
        Label(kVolumeShapes, rule.area.shape),
        number(rule.area.angle),
        FormatFlags(kBehaviors, rule.behavior),
    });
  };
  for (std::size_t index = 0; index < catalog.actions.size(); ++index) {
    append(catalog.actions[index], index);
  }
  for (const auto& rule : catalog.native_actions) {
    append(rule, std::nullopt);
  }
  return FormatTable(kActionsSpec, rows);
}

std::string FormatActionHits(const ActionCatalog& catalog) {
  std::vector<std::vector<std::string>> rows;
  const auto append = [&rows](const ActionRule& rule) {
    for (std::size_t slot = 0; slot < rule.hits.size(); ++slot) {
      if (!rule.hits[slot]) continue;
      const auto& hit = *rule.hits[slot];
      rows.push_back({
          rule.id,
          Label(kSlots, static_cast<std::int64_t>(slot)),
          Label(kEffects, static_cast<std::uint8_t>(hit.effect)),
          Label(kPrerequisites, hit.prerequisite),
          Label(kHitFunctions, hit.hit_function),
          Label(kStatCalculators, hit.stat_calculator),
          std::to_string(hit.stat_factor),
          Label(kDamageTypes, hit.damage_type),
          Label(kAffinities, hit.affinity),
      });
    }
  };
  for (const auto& rule : catalog.actions) {
    append(rule);
  }
  for (const auto& rule : catalog.native_actions) {
    append(rule);
  }
  return FormatTable(kActionHitsSpec, rows);
}

std::expected<ActionCatalog, std::string> ParseActionCatalog(
    std::string_view actions, std::string_view hits,
    const ActionCategoryCatalog& categories) {
  auto action_rows = ReadTable(kActionsSpec, actions, kActionsPath);
  auto hit_rows = ReadTable(kActionHitsSpec, hits, kActionHitsPath);
  if (!action_rows) return std::unexpected(action_rows.error());
  if (!hit_rows) return std::unexpected(hit_rows.error());
  return FromRows(*action_rows, *hit_rows, categories);
}

std::expected<ActionCatalog, std::string> LoadActionCatalog(
    const CatalogDatabase& database) {
  const auto categories = LoadActionCategoryCatalog(database);
  if (!categories) return std::unexpected(categories.error());
  return LoadActionCatalog(database, *categories);
}

std::expected<ActionCatalog, std::string> LoadActionCatalog(
    const CatalogDatabase& database, const ActionCategoryCatalog& categories) {
  auto actions = database.Read(kActionsSpec);
  auto hits = database.Read(kActionHitsSpec);
  if (!actions) return std::unexpected(actions.error());
  if (!hits) return std::unexpected(hits.error());
  return FromRows(*actions, *hits, categories);
}

std::expected<ActionIds, std::string> ReadActionIds(std::string_view actions) {
  auto rows = ReadTable(kActionsSpec, actions, kActionsPath);
  if (!rows) return std::unexpected(rows.error());
  ActionIds ids;
  for (const TableRow& row : *rows) {
    if (row.cells[kLegacyIdColumn].empty()) continue;
    const std::int64_t legacy = row.values[kLegacyIdColumn];
    std::string& id = ids.at(static_cast<std::size_t>(legacy));
    if (!id.empty()) {
      return std::unexpected(
          CellError(row.source, row.line, "legacy_id",
                    std::format("{} also names action {}", id, legacy)));
    }
    id = row.cells[kIdColumn];
  }
  return ids;
}
}  // namespace VS::Content
