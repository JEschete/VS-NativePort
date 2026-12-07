#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "Content/CatalogTable.hpp"

namespace VS::Content {

// ItemRows.cpp uses material - 1 + WoodName, category - 1 + Dagger and
// damage_type - 1 + Blunt. StringTables.hpp preserves those source lists.
inline constexpr std::array<EnumValue, 8> kMaterials{{
    {0, "none"},
    {1, "wood"},
    {2, "leather"},
    {3, "bronze"},
    {4, "iron"},
    {5, "hagane"},
    {6, "silver"},
    {7, "damascus"},
}};
inline constexpr std::array<EnumValue, 10> kBladeCategories{{
    {0, "none"},
    {1, "dagger"},
    {2, "sword"},
    {3, "great-sword"},
    {4, "axe-mace"},
    {5, "great-axe"},
    {6, "staff"},
    {7, "heavy-mace"},
    {8, "polearm"},
    {9, "crossbow"},
}};
// ItemRows.cpp uses category - 1 + ShortGrip (ITEMHELP 641-644: "Grip for
// Daggers/Swords/Great Swords", "Grip for Axes/Maces/Staves", "Grip for
// Polearms", "Bolt for Crossbows"); the names are the decomp's asset keys.
// Assembly.hpp's kGripBladeCategories lists the blade categories each holds.
inline constexpr std::array<EnumValue, 5> kGripTypes{{
    {0, "none"},
    {1, "short-grip"},
    {2, "long-grip"},
    {3, "polearm-grip"},
    {4, "crossbow-grip"},
}};
// ItemRows.cpp uses category - 1 + Shield (ITEMHELP 645-649) for shields and
// armor pieces. Accessories (7) never combine; 6 has no ITEMHELP text.
inline constexpr std::array<EnumValue, 6> kArmorCategories{{
    {0, "none"},
    {1, "shield"},
    {2, "helm"},
    {3, "breast-armor"},
    {4, "leggings"},
    {5, "glove"},
}};
// The category of a shield, armour piece or accessory: kArmorCategories and
// the accessory (Combination.cpp's kAccessoryCategory).
inline constexpr std::array<EnumValue, 7> kWornCategories{{
    {0, "none"},
    {1, "shield"},
    {2, "helm"},
    {3, "breast-armor"},
    {4, "leggings"},
    {5, "glove"},
    {7, "accessory"},
}};
// A part's gem effect, as ZoneTables.cpp AddPartFields' gem_effects
// describes; no code reads 10, 15, 17, 20 or above 21, so they have no name.
inline constexpr std::array<EnumValue, 18> kGemEffects{{
    {0, "none"},
    {1, "physical-hit-chance-up"},
    {2, "spell-hit-chance-up"},
    {3, "physical-damage-up"},
    {4, "spell-damage-up"},
    {5, "physical-evasion-up"},
    {6, "spell-evasion-up"},
    {7, "physical-damage-taken-down"},
    {8, "spell-damage-taken-down"},
    {9, "weapon-pp-up-shield-pp-down"},
    {11, "evade-strength-down"},
    {12, "evade-intelligence-down"},
    {13, "evade-agility-down"},
    {14, "evade-legs-impaired"},
    {16, "evade-silence"},
    {18, "evade-paralysis"},
    {19, "evade-poison"},
    {21, "evade-numbness"},
}};
// The volume kinds the targeting code implements; 0 is no volume.
// decomp: VolumeKind (Native/Game/src/Battle/SphereContainment.cpp:28)
inline constexpr std::array<EnumValue, 8> kVolumeShapes{{
    {0, "none"},
    {1, "ellipsoid"},
    {2, "centered-cylinder"},
    {3, "cylinder"},
    {4, "cone"},
    {5, "reversed-cone"},
    {6, "rectangle"},
    {7, "diamond"},
}};
inline constexpr std::array<EnumValue, 4> kDamageTypes{{
    {0, "none"},
    {1, "blunt"},
    {2, "edged"},
    {3, "piercing"},
}};
// ActionCostsLive.cpp consumes weapon cost_type through ActionCosts.cpp's
// resource selector, not ActionDefinition::type.
inline constexpr std::array<EnumValue, 5> kCostResources{{
    {0, "none"},
    {1, "mp"},
    {2, "risk"},
    {3, "hp"},
    {4, "weapon-pp"},
}};
// Targeting.cpp selects status strings as enemy_class + Human (51).
enum class EnemyClass { kHuman, kBeast, kUndead, kPhantom, kDragon, kEvil };
inline constexpr std::array<EnumValue, 6> kEnemyClasses{{
    {0, "human"},
    {1, "beast"},
    {2, "undead"},
    {3, "phantom"},
    {4, "dragon"},
    {5, "evil"},
}};
// A part's affinity ratings: damage indexes them by the hit's affinity
// (ActionCatalog.cpp, 0 for the drawn weapon's) less one.
inline constexpr std::array<EnumValue, 7> kPartAffinities{{
    {0, "physical"},
    {1, "air"},
    {2, "fire"},
    {3, "earth"},
    {4, "water"},
    {5, "light"},
    {6, "dark"},
}};

// An enemy's AI settings bits 21-22 and 28-29 (Battle/Ai/ActorSettings.cpp):
// the zone template columns relation_category and flee_rule, which
// ZoneTables.cpp describes, and a room placement's template override.
inline constexpr std::array<EnumValue, 4> kRelationCategories{{
    {0, "hostile"},
    {1, "neutral"},
    {2, "passive"},
    {3, "ashley-ally"},
}};
inline constexpr std::array<EnumValue, 4> kFleeRules{{
    {0, "never"},
    {1, "below-quarter-hp"},
    {2, "below-half-hp"},
    {3, "on-sight-of-hostile"},
}};

// ActorSpawning and the AI locomotion rules use these independent capabilities
// for the walking and alternate gaits; they are not equipment materials.
inline constexpr std::array<EnumValue, 8> kEnemyMovementFlags{{
    {0x01, "stationary-marker"},
    {0x02, "walk"},
    {0x04, "run"},
    {0x08, "fixed-distance"},
    {0x10, "flight-walk"},
    {0x20, "flight-run"},
    {0x40, "drop-walk"},
    {0x80, "drop-run"},
}};

// The names of a domain whose codes count from 0, in code order: the column
// or member names of a rating per damage type, class or affinity.
template <std::size_t kCount>
consteval std::array<std::string_view, kCount> NamesOf(
    const std::array<EnumValue, kCount>& values) {
  std::array<std::string_view, kCount> names{};
  for (std::size_t code = 0; code < kCount; ++code) {
    names[code] = values[code].name;
  }
  return names;
}

}  // namespace VS::Content
