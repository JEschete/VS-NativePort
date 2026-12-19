#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "Content/WorkshopRecipes.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Setup/SetupScreen.hpp"

// MENUC.PRG's blade, shield and armor combination (168.c:2658-5100): the
// recipe books (from the workshop recipe tables), the combined records'
// formulas, the ingredient lists and the three combination screens.
namespace VS::Menu::Setup {
// _workshopMaterials: per workshop, the materials (one bit each) it works.
inline constexpr std::array<std::uint8_t, 7> kWorkshopMaterials{
    0, 0xE, 0x18, 0x38, 0xC0, 0x3E, 0xFE,
};
// _setClassAffinities' factors in tenths, by the factor lookup (0-2), for
// ingredients of different and of the same material.
inline constexpr std::array<std::int16_t, 3> kDifferentMaterialStatFactors{
    3,
    5,
    7,
};
inline constexpr std::array<std::int16_t, 3> kSameMaterialStatFactors{4, 6, 8};
// _setTypeValues' factors, by whether both ingredients peak in one type.
inline constexpr std::array<std::int16_t, 2> kDifferentMaterialTypeFactors{
    4,
    6,
};
inline constexpr std::array<std::int16_t, 2> kSameMaterialTypeFactors{6, 8};
// The combined values stay within +-100.
inline constexpr int kCombinedValueLimit = 100;

// A combined blade's recipe record (Content::BladeResult, BLADE.SYD's
// _combineBlades info): the combined blade's model, category, damage and cost
// types, cost, recovery delay (the decomp's unk6, copied to the blade's unk12
// at MENUC.PRG src/MENU/MENUC.PRG/168.c:4973), base strength, intelligence
// and agility and its ranges and shape.
struct BladeRecipe {
  std::uint8_t model = 0;
  std::uint8_t category = 0;
  std::uint8_t damage_type = 0;
  std::uint8_t cost_type = 0;
  std::uint8_t cost = 0;
  std::uint16_t recovery_delay = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  Items::WeaponRange range;
};
// A combined shield's or armor piece's recipe record (Content::PieceResult,
// SHIELD.SYD's and ARMOR.SYD's _armorInfo): the model, the category, the gem
// slots and the base strength, intelligence and agility.
struct ArmorRecipe {
  std::uint8_t model = 0;
  std::uint8_t category = 0;
  std::uint8_t gem_slots = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
};

struct MaterialRecipeKey {
  std::string first_material;
  std::uint8_t first_category = 0;
  std::string second_material;
  std::uint8_t second_category = 0;

  auto operator<=>(const MaterialRecipeKey&) const = default;
};

// Directed semantic lookups compiled from the single authored recipe graph.
// Neither import record numbers nor palette appearances participate.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct RecipeBook {
  RecipeKind kind = RecipeKind::kBlade;
  std::map<std::pair<std::string, std::string>, std::string> results;
  std::map<MaterialRecipeKey, std::string> materials;
  std::map<std::string, BladeRecipe, std::less<>> blades;
  std::map<std::string, ArmorRecipe, std::less<>> armor;
};
// The book of a kind's workshop recipe tables (catalogs\menu\, #499), or why
// they do not make one.
[[nodiscard]] std::expected<RecipeBook, std::string> BuildRecipeBook(
    const Content::WorkshopRecipeTable& table);

// Combines six classes (or seven affinities): a value either ingredient
// shares with the pair's greatest or least stays; the others take the sum
// scaled by the factor their strongest entries pick, within +-100.
void CombineClassOrAffinityValues(const Items::PartClasses& first,
                                  const Items::PartClasses& second,
                                  Items::PartClasses& result,
                                  bool materials_different, bool affinities);
// Combines the three physical types (entries 1-3; entry 0 stays).
void CombinePhysicalTypeValues(const Items::PartTypes& first,
                               const Items::PartTypes& second,
                               Items::PartTypes& result,
                               bool materials_different);
// The combined record from the recipe book `recipes` (the first
// ingredient with the recipe's id, material, base stats and the combined
// values). No directed pair/material rule is normal unavailability; malformed
// or unknown references and arithmetic overflow are errors.
template <typename Item>
using CombinationResult = std::expected<std::optional<Item>, std::string>;
[[nodiscard]] CombinationResult<Items::BladeItem> BuildCombinedBlade(
    const Items::BladeItem& first, const Items::BladeItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog);
[[nodiscard]] CombinationResult<Items::ArmorItem> BuildCombinedShield(
    const Items::ArmorItem& first, const Items::ArmorItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog);
[[nodiscard]] CombinationResult<Items::ArmorItem> BuildCombinedArmor(
    const Items::ArmorItem& first, const Items::ArmorItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog);

// Starts loading recipe book `id` (1-3), or (0) polls it: 1 once loaded or
// when nothing loads.
int LoadCombinationRecipes(Context& context, int id);
// The result row (row 0): the item's name, or "new blade/shield/armor".
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
Framework::MenuRow& SetCombinationResultRow(Context& context, int item_type,
                                            int item_id);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
Framework::MenuRow& AnimateCombinationResult(Context& context, int item_type,
                                             int item_id);
void PreviewBladeCombination(Context& context, int selection);
int SelectCombinationBlade(Context& context, int slot);
void SetCombinationBladeRow(Context& context, Framework::MenuRow& row,
                            const Items::BladeItem& blade,
                            ItemSelection item = std::nullopt);
int UpdateBladeCombination(Context& context, bool initialize);
void SetShieldBaseStats(Context& context, const Items::ShieldItem& shield);
void PreviewShieldCombination(Context& context, int selection);
// The shield's row as it reads without its gems.
[[nodiscard]] Framework::ItemRowText SetShieldRowWithoutGems(
    Context& context, const Items::ShieldItem& shield,
    std::span<std::uint8_t> buffer);
int SelectCombinationShield(Context& context, int slot);
void SetCombinationShieldRow(Context& context, Framework::MenuRow& row,
                             const Items::ShieldItem& shield);
int UpdateShieldCombination(Context& context, bool initialize);
void PreviewArmorCombination(Context& context, int selection);
int SelectCombinationArmor(Context& context, int slot);
void SetCombinationArmorRow(Context& context, Framework::MenuRow& row,
                            const Items::ArmorItem& armor);
int UpdateArmorCombination(Context& context, bool initialize);
// How many blades (0), shields (1) or armor pieces other than accessories
// (2) Ashley carries.
[[nodiscard]] int CountCombinationIngredients(Context& context, int category);
int UpdateCombinationCategory(Context& context, bool initialize);
}  // namespace VS::Menu::Setup
