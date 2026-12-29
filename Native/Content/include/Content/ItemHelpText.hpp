#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "Content/GameplayDomains.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {
inline constexpr auto kMaterialTextIds = std::to_array<std::string_view>({
    "text.equipment.material.wood",
    "text.equipment.material.leather",
    "text.equipment.material.bronze",
    "text.equipment.material.iron",
    "text.equipment.material.hagane",
    "text.equipment.material.silver",
    "text.equipment.material.damascus",
});
inline constexpr std::string_view kNoEquipmentPrefix =
    "text.equipment.prefix.none";

// ITEMHELP fields that are not owned by an individual item definition.
// ItemRows::SetTitleStrings uses the runner-up score's ten-point bands.
inline constexpr auto kEquipmentPrefixes = std::to_array<std::string_view>({
    "text.equipment.prefix.warriors",
    "text.equipment.prefix.knightly",
    "text.equipment.prefix.prestigious",
    "text.equipment.prefix.brave",
    "text.equipment.prefix.warlords",
    "text.equipment.prefix.champions",
    "text.equipment.prefix.glorious",
    "text.equipment.prefix.legendary",
    "text.equipment.prefix.supreme",
    "text.equipment.prefix.divine",
});
inline constexpr auto kWeaponBaseTitles = std::to_array<std::string_view>({
    "text.equipment.base.dagger",
    "text.equipment.base.sword",
    "text.equipment.base.great-sword",
    "text.equipment.base.axe-mace",
    "text.equipment.base.great-axe",
    "text.equipment.base.staff",
    "text.equipment.base.heavy-mace",
    "text.equipment.base.polearm",
    "text.equipment.base.crossbow",
});
inline constexpr auto kArmorBaseTitles = std::to_array<std::string_view>({
    "text.equipment.base.shield",
    "text.equipment.base.helm",
    "text.equipment.base.breast-armor",
    "text.equipment.base.leggings",
    "text.equipment.base.glove",
    "text.equipment.base.unused-category-6",
    "text.equipment.base.unused-accessory",
});
inline constexpr auto kWeaponTypeLabels = std::to_array<std::string_view>({
    "text.equipment.type.dagger",
    "text.equipment.type.sword",
    "text.equipment.type.great-sword",
    "text.equipment.type.axe-mace",
    "text.equipment.type.great-axe",
    "text.equipment.type.staff",
    "text.equipment.type.heavy-mace",
    "text.equipment.type.polearm",
    "text.equipment.type.crossbow",
    "text.equipment.type.bare-hands",
});
inline constexpr auto kAttackTypeLabels = std::to_array<std::string_view>({
    "text.equipment.type.blunt",
    "text.equipment.type.edged",
    "text.equipment.type.piercing",
});
inline constexpr auto kWeaponHandLabels = std::to_array<std::string_view>({
    "text.equipment.hands.one",
    "text.equipment.hands.two",
});
inline constexpr auto kEquipmentStatHelp = std::to_array<std::string_view>({
    "text.equipment.stat.damage-points",
    "text.equipment.stat.phantom-points",
    "text.equipment.stat.class.human",
    "text.equipment.stat.class.beast",
    "text.equipment.stat.class.undead",
    "text.equipment.stat.class.phantom",
    "text.equipment.stat.class.dragon",
    "text.equipment.stat.class.evil",
    "text.equipment.stat.affinity.physical",
    "text.equipment.stat.affinity.air",
    "text.equipment.stat.affinity.fire",
    "text.equipment.stat.affinity.earth",
    "text.equipment.stat.affinity.water",
    "text.equipment.stat.affinity.light",
    "text.equipment.stat.affinity.dark",
    "text.equipment.stat.damage.blunt",
    "text.equipment.stat.damage.edged",
    "text.equipment.stat.damage.piercing",
    "text.equipment.stat.range",
    "text.equipment.stat.risk",
    "text.equipment.stat.strength",
    "text.equipment.stat.intelligence",
    "text.equipment.stat.agility",
    "text.equipment.stat.reserved",
});

// InventoryTerminal::SortStats and ContainerMenuDialogs::Criteria use
// separate attack and defense lists. The final class/affinity pairs
// have no selection in either menu; do not alias them to the earlier ones.
inline constexpr auto kItemSortKeys = std::to_array<std::string_view>({
    "category",
    "material",
    "range",
    "blade-type",
    "damage-points",
    "max-damage-points",
    "phantom-points",
    "max-phantom-points",
    "strength",
    "intelligence",
    "agility",
    "attack.human",
    "attack.beast",
    "attack.undead",
    "attack.phantom",
    "attack.dragon",
    "attack.evil",
    "attack.physical",
    "attack.air",
    "attack.fire",
    "attack.earth",
    "attack.water",
    "attack.light",
    "attack.dark",
    "attack.blunt",
    "attack.edged",
    "attack.piercing",
    "defense.human",
    "defense.beast",
    "defense.undead",
    "defense.phantom",
    "defense.dragon",
    "defense.evil",
    "defense.physical",
    "defense.air",
    "defense.fire",
    "defense.earth",
    "defense.water",
    "defense.light",
    "defense.dark",
    "defense.blunt",
    "defense.edged",
    "defense.piercing",
    "unused.human",
    "unused.beast",
    "unused.undead",
    "unused.phantom",
    "unused.dragon",
    "unused.evil",
    "unused.physical",
    "unused.air",
    "unused.fire",
    "unused.earth",
    "unused.water",
    "unused.light",
    "unused.dark",
    "quantity",
});
inline constexpr auto kItemConfirmations = std::to_array<std::string_view>({
    "text.equipment.choice.yes",
    "text.equipment.choice.no",
    "text.equipment.discard.ask",
    "text.equipment.discard.quantity",
    "text.equipment.discard.all",
    "text.equipment.repair.ask",
});
inline constexpr auto kGripDescriptions = std::to_array<std::string_view>({
    "text.equipment.grip.short",
    "text.equipment.grip.long",
    "text.equipment.grip.polearm",
    "text.equipment.grip.crossbow",
});
inline constexpr auto kArmorTypeLabels = std::to_array<std::string_view>({
    "text.equipment.type.shield",
    "text.equipment.type.helm",
    "text.equipment.type.breast-armor",
    "text.equipment.type.leggings",
    "text.equipment.type.glove",
});
inline constexpr std::string_view kClassLine = "text.equipment.line.class";
inline constexpr std::string_view kWeaponLine = "text.equipment.line.weapon";
inline constexpr std::string_view kGripLine = "text.equipment.line.grip";
inline constexpr std::string_view kArmorLine = "text.equipment.line.armor";
// RowFormatter::SetString, SetBladeStrings and SetGripStrings. Slots
// 2, 3 and 4 have no operand in these four templates.
inline constexpr auto kEquipmentRoles = std::to_array<std::string_view>({
    "prefix",
    "title",
    {},
    {},
    {},
    "grip",
    "hands",
    "damage",
    "category",
    "material",
});
inline constexpr auto kDiscardHelp = std::to_array<std::string_view>({
    "text.equipment.item.discard.help",
    "text.equipment.discard.equipped",
    "text.equipment.discard.individual",
    "text.equipment.discard.forbidden",
});
inline constexpr auto kAttackStatHelp = std::to_array<std::string_view>({
    "text.equipment.attack.strength",
    "text.equipment.attack.intelligence",
    "text.equipment.attack.agility",
});
inline constexpr auto kDefenseStatHelp = std::to_array<std::string_view>({
    "text.equipment.defense.strength",
    "text.equipment.defense.intelligence",
    "text.equipment.defense.agility",
});
inline constexpr auto kItemDetailIds = std::to_array<std::string_view>({
    "text.equipment.category.empty",
    kClassLine,
    kWeaponLine,
    kGripLine,
    kArmorLine,
    "text.equipment.none",
    "text.equipment.no-gems",
    "text.equipment.ends-setup",
    kAttackStatHelp[0],
    kAttackStatHelp[1],
    kAttackStatHelp[2],
    kDefenseStatHelp[0],
    kDefenseStatHelp[1],
    kDefenseStatHelp[2],
    kDiscardHelp[1],
    kDiscardHelp[2],
    kDiscardHelp[3],
    "text.equipment.item.use",
    "text.equipment.item.use.help",
    "text.equipment.item.search",
    "text.equipment.item.search.help",
    "text.equipment.item.discard",
    kDiscardHelp[0],
    "text.equipment.item.discard-all",
    "text.equipment.item.discard-all.help",
    "text.equipment.item.sort",
    "text.equipment.item.sort.help",
    "text.equipment.item.search.invalid",
    "text.equipment.item.use.invalid",
});
struct ItemSortLabel {
  std::string name;
  std::string help;
};
using ItemSortLabels = std::array<ItemSortLabel, kItemSortKeys.size()>;
[[nodiscard]] const ItemSortLabels& ItemSortText();

// EquipmentTitleRanks compares six classes and then seven affinities.
// The two nonzero ranks begin at scores 50 and 95.
inline constexpr auto kPrestigeTypes =
    kEnemyClasses.size() + kPartAffinities.size();
using PrestigeTitles = std::array<std::array<std::string, 2>, kPrestigeTypes>;
[[nodiscard]] const PrestigeTitles& WeaponPrestigeTitles();
[[nodiscard]] const PrestigeTitles& ArmorPrestigeTitles();
[[nodiscard]] std::expected<void, std::string> ValidateEquipmentText(
    const NativeTextCatalog& catalog);
}  // namespace VS::Content
