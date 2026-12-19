// Hand-maintained (tools/port/owned.csv).
#include "Menu/Setup/Combination.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MaterialCatalog.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/Inventory.hpp"
#include "Menu/Setup/Assembly.hpp"

namespace VS::Menu::Setup {
namespace {
using Framework::MenuRow;
using Framework::PackXy;
using Framework::RowPlacement;
using Framework::RowState;
using Items::ItemCategory;

// _setClassAffinities' factor choice (0-2) by the first and the second
// ingredient's strongest class (or affinity).
using ClassRow = std::array<std::uint8_t, Items::kClassCount>;
using AffinityRow = std::array<std::uint8_t, Items::kAffinityCount>;
constexpr std::array<ClassRow, Items::kClassCount> kClassFactorLookup{{
    {2, 0, 1, 1, 1, 0},
    {0, 2, 0, 1, 1, 1},
    {1, 0, 2, 0, 1, 1},
    {1, 1, 0, 2, 0, 1},
    {1, 1, 1, 0, 2, 0},
    {0, 1, 1, 1, 0, 2},
}};
constexpr std::array<AffinityRow, Items::kAffinityCount> kAffinityFactorLookup{{
    {2, 1, 1, 1, 1, 1, 1},
    {1, 2, 1, 0, 1, 1, 1},
    {1, 1, 2, 1, 0, 1, 1},
    {1, 0, 1, 2, 1, 1, 1},
    {1, 1, 0, 1, 2, 1, 1},
    {1, 1, 1, 1, 1, 2, 0},
    {1, 1, 1, 1, 1, 0, 2},
}};
// The factors are tenths.
constexpr int kFactorDivisor = 10;
// _setTypeValues combines the three physical types after entry 0.
constexpr std::size_t kFirstPhysicalType = 1;
constexpr std::size_t kPhysicalTypeCount = 3;

// BLADE.SYD's material table by both blades' material (from bronze, 3) and
// category, and its result table by both blade ids.
constexpr int kBladeMaterialBase = 3;
constexpr int kBladeFirstMaterialStride = 500;
constexpr int kBladeFirstCategoryStride = 50;
constexpr int kBladeSecondMaterialStride = 10;
constexpr int kBladeIdStride = 96;
// SHIELD.SYD's by both materials and both sub ids.
constexpr int kShieldMaterialStride = 8;
constexpr int kShieldSubIdStride = 17;
// ARMOR.SYD's by both materials and categories (from 2), and both sub ids
// (from 16).
constexpr int kArmorFirstMaterialStride = 128;
constexpr int kArmorFirstCategoryStride = 32;
constexpr int kArmorSecondMaterialStride = 4;
constexpr int kArmorCategoryBase = 2;
constexpr int kArmorSubIdBase = 16;
constexpr int kArmorSubIdStride = 65;
// A combined shield's or armor piece's id follows its sub id.
constexpr int kArmorIdOffset = 126;
// The blade shape byte: the shape in bits 0-2, the angle in bits 3-7.
constexpr unsigned kAttackAngleShift = 3;

// The screens' rows: the result (row 0) slides in to (155, 18); ingredient
// slot s (1-2) is row 10 + s at y 18 + 16s, sliding in to x 169.
constexpr RowPlacement kResultRow{
    .row = kTitleRow,
    .x = 155,
    .y = 18,
    .w = 165,
    .background_width = 0,
};
constexpr int kOffscreenX = 320;
constexpr int kIngredientStartX = 334;
constexpr int kIngredientX = 169;
constexpr int kIngredientWidth = 151;
constexpr int kIngredientTopY = 18;
constexpr int kRowPitch = 16;
// The screen's rows: the result, the two ingredients and "OK".
constexpr int kIngredientCount = 2;
constexpr int kOkRow = 3;
constexpr int kBothIngredients = 3;
constexpr int kOkLabelRow = 2;
constexpr std::uint8_t kBlinkStep = 16;
constexpr int kInformationRowState = 16;
// The cursor points at x 155 and y 10 + 16 a row, nudged left for the
// result and up for "OK".
constexpr int kCursorX = 155;
constexpr int kCursorTopY = 10;
constexpr int kResultCursorNudge = 14;
constexpr int kOkCursorRaise = 4;
// The ingredient lists mark parts in use: on an equipped weapon (or
// equipped), or on a carried weapon.
constexpr std::int32_t kInUseEquipped = 0xCA00;
constexpr std::int32_t kInUseCarried = 0xCC00;
constexpr std::uint8_t kEquippedOutset = 1;
constexpr std::uint8_t kCarriedOutset = 2;
constexpr std::uint8_t kShieldRowIcon = 15;
constexpr int kArmorRowIconBase = 14;
constexpr std::uint8_t kAccessoryCategory = 7;
// The equipment details: the stat pages, the panel and the subtypes.
constexpr std::size_t kClassAffinityStatRows = 16;
constexpr std::size_t kAffinityStatBase = 16;
constexpr std::size_t kTypeStatBase = 32;
constexpr std::size_t kPartSlotMask = 7;
constexpr std::size_t kStrengthValue = 4;
constexpr std::size_t kIntelligenceValue = 5;
constexpr std::size_t kAgilityValue = 6;
constexpr int kBladeSubtype = 2;
constexpr int kShieldSubtype = 8;
constexpr int kArmorSubtype = 16;
constexpr int kShowPanel = 1;
constexpr int kHidePanel = 2;
constexpr int kHideStatPages = -1;
constexpr int kHideDpPp = 4;
// The three-choice prompt: its "cancel combine" row and its answers.
constexpr int kCancelRow = 2;
constexpr int kAnswerCombine = 1;
constexpr int kAnswerBack = 2;
constexpr int kAnswerCancel = 3;
// _combineTopMenu: the rows hoist from the top menu's row 5 and its title
// returns on row 15; a category with fewer than two items reads "no items"
// (or "one item", four entries before).
constexpr int kCombineHoistRow = 5;
constexpr int kCombineSubtitleRow = 15;
constexpr int kCategoryRowInfo = 0x23D;
constexpr int kMinimumIngredients = 2;
constexpr int kFewItemsStride = 4;

// _combineBladeMenu's steps (the shield and armor menus share them).
enum CombineStep : std::uint8_t {
  kCombineHeader,
  kCombineRows,
  kCombineChoose,
  kCombinePick,
  kCombineAsk,
  kCombineAnswer,
  kCombineReload,
};
// _selectBlade's steps.
enum IngredientStep : std::uint8_t {
  kIngredientList,
  kIngredientChoose,
  kIngredientChosen,
};
// _combineTopMenu's steps after the choice: one per menu, then the return.
constexpr std::uint8_t kCombineReturn = kCategoryRun + kRecipeKindCount;

// The index of the first strictly greatest value (0 when none beats -128).
std::size_t StrongestIndex(std::span<const std::int8_t> values) {
  std::int8_t best = std::numeric_limits<std::int8_t>::min();
  std::size_t index = 0;
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (best < values[i]) {
      best = values[i];
      index = i;
    }
  }
  return index;
}

std::int8_t ScaledSum(int first, int second, int factor) {
  return static_cast<std::int8_t>(
      std::clamp(((first + second) * factor) / kFactorDivisor,
                 -kCombinedValueLimit, kCombinedValueLimit));
}

std::expected<std::int32_t, std::string> WithBonus(std::int32_t base,
                                                   std::int32_t bonus,
                                                   std::string_view stat) {
  const auto sum = static_cast<std::int64_t>(base) + bonus;
  if (sum < std::numeric_limits<std::int32_t>::min() ||
      sum > std::numeric_limits<std::int32_t>::max()) {
    return std::unexpected(std::format(
        "combined {} {} exceeds native attribute range", stat, sum));
  }
  return static_cast<std::int32_t>(sum);
}

template <typename Record, typename Recipe>
std::expected<void, std::string> ApplyBonuses(Record& record,
                                              const Recipe& recipe,
                                              const MaterialBonus& bonus) {
  auto strength = WithBonus(recipe.strength, bonus.strength, "strength");
  if (!strength) {
    return std::unexpected(strength.error());
  }
  auto intelligence =
      WithBonus(recipe.intelligence, bonus.intelligence, "intelligence");
  if (!intelligence) {
    return std::unexpected(intelligence.error());
  }
  auto agility = WithBonus(recipe.agility, bonus.agility, "agility");
  if (!agility) {
    return std::unexpected(agility.error());
  }
  record.attributes = {.strength = *strength,
                       .intelligence = *intelligence,
                       .agility = *agility};
  return {};
}

std::expected<int, std::string> RecipeMaterial(std::string_view material) {
  const auto found = std::ranges::find(Content::kMaterialIds, material);
  if (found == Content::kMaterialIds.end()) {
    return std::unexpected(std::format(
        "unsupported workshop material '{}': recipe policy has eight kinds",
        material));
  }
  return static_cast<int>(found - Content::kMaterialIds.begin());
}

std::expected<int, std::string> RecipeId(const Content::ItemCatalog& catalog,
                                         std::string_view definition,
                                         RecipeKind kind) {
  const auto ref = catalog.Find(definition);
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  if (item == nullptr || item->legacy_id == 0) {
    return std::unexpected(std::format(
        "workshop item '{}' has no recipe presentation mapping", definition));
  }
  const bool matches =
      kind == RecipeKind::kBlade ? item->kind == Content::ItemKind::kBlade
      : kind == RecipeKind::kShield
          ? item->kind == Content::ItemKind::kShield
          : item->kind == Content::ItemKind::kHelm ||
                item->kind == Content::ItemKind::kBreastArmor ||
                item->kind == Content::ItemKind::kLeggings ||
                item->kind == Content::ItemKind::kGlove;
  if (!matches) {
    return std::unexpected(
        std::format("workshop ingredient '{}' has the wrong kind", definition));
  }
  return static_cast<int>(item->legacy_id);
}

std::expected<std::string, std::string> ResultDefinition(
    const Content::ItemCatalog& catalog, int legacy_id, RecipeKind kind) {
  const auto ref = catalog.FindLegacy(static_cast<std::uint32_t>(legacy_id));
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  if (item == nullptr) {
    return std::unexpected(std::format(
        "workshop result {} has no native item definition", legacy_id));
  }
  const bool matches =
      kind == RecipeKind::kBlade ? item->kind == Content::ItemKind::kBlade
      : kind == RecipeKind::kShield
          ? item->kind == Content::ItemKind::kShield
          : item->kind == Content::ItemKind::kHelm ||
                item->kind == Content::ItemKind::kBreastArmor ||
                item->kind == Content::ItemKind::kLeggings ||
                item->kind == Content::ItemKind::kGlove;
  if (!matches) {
    return std::unexpected(std::format(
        "workshop result {} has the wrong native item kind", legacy_id));
  }
  return item->id;
}

std::expected<std::uint8_t, std::string> RecipeEntry(
    std::span<const std::uint8_t> table, int index, std::string_view what) {
  if (index < 0 || static_cast<std::size_t>(index) >= table.size()) {
    return std::unexpected(
        std::format("{} entry {} outside the recipe tables", what, index));
  }
  return table[static_cast<std::size_t>(index)];
}

template <typename Record>
std::expected<Record, std::string> RecipeRecord(
    const std::vector<Record>& records, std::size_t index) {
  if (index >= records.size()) {
    return std::unexpected(
        std::format("recipe record {} outside the recipe tables", index));
  }
  return records[index];
}

std::expected<MaterialBonus, std::string> BonusOf(
    const MaterialBonuses& bonuses, std::size_t material) {
  if (material >= bonuses.size()) {
    return std::unexpected(
        std::format("combined material {} has no stat bonus", material));
  }
  return bonuses[material];
}

// The combined record's material and sub id (its result record's index),
// from the material and result table entries, and the material's bonus.
struct RecipeResult {
  std::uint8_t material = 0;
  std::uint8_t sub_id = 0;
  MaterialBonus bonus;
};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): table entries.
std::expected<RecipeResult, std::string> LookUpRecipe(
    const RecipeBook& recipes, RecipeKind kind, const MaterialBonuses& bonuses,
    int material_index, int result_index) {
  if (recipes.kind != kind) {
    return std::unexpected(std::format(
        "recipe book {} loaded where book {} belongs",
        static_cast<int>(recipes.kind) + 1, static_cast<int>(kind) + 1));
  }
  const auto material =
      RecipeEntry(recipes.materials, material_index, "combined material");
  if (!material) {
    return std::unexpected(material.error());
  }
  const auto sub_id = RecipeEntry(recipes.results, result_index, "combination");
  if (!sub_id) {
    return std::unexpected(sub_id.error());
  }
  const auto bonus = BonusOf(bonuses, *material);
  if (!bonus) {
    return std::unexpected(bonus.error());
  }
  return RecipeResult{
      .material = *material, .sub_id = *sub_id, .bonus = *bonus};
}

// _combineShields' and _combineArmor's shared part: the material, ids,
// stats, DP and values; the shield also takes the model and gem slots.
std::expected<Items::ArmorItem, std::string> BuildCombinedArmorPiece(
    const Items::ArmorItem& first, const Items::ArmorItem& second,
    const RecipeBook& recipes, const RecipeResult& recipe,
    const Content::ItemCatalog& catalog) {
  const auto info = RecipeRecord(recipes.armor, recipe.sub_id);
  if (!info) {
    return std::unexpected(info.error());
  }
  const auto definition =
      ResultDefinition(catalog, recipe.sub_id + kArmorIdOffset, recipes.kind);
  if (!definition) return std::unexpected(definition.error());
  Items::ArmorItem result = first;
  result.material = Content::kMaterialIds[recipe.material];
  result.definition = *definition;
  result.category = info->category;
  if (auto applied = ApplyBonuses(result, *info, recipe.bonus); !applied) {
    return std::unexpected(applied.error());
  }
  result.durability.max_dp = static_cast<std::uint16_t>(
      (first.durability.max_dp + second.durability.max_dp) / 2);
  result.durability.dp = result.durability.max_dp;
  const bool different = first.material != second.material;
  CombineClassOrAffinityValues(first.classes, second.classes, result.classes,
                               different, false);
  CombineClassOrAffinityValues(first.affinities, second.affinities,
                               result.affinities, different, true);
  CombinePhysicalTypeValues(first.types, second.types, result.types, different);
  return result;
}

std::uint16_t HalfSum(std::uint16_t first, std::uint16_t second) {
  return static_cast<std::uint16_t>((first + second) >> 1);
}

// The equipment details' class (0-15) and affinity (16-31) entries, each
// table repeating its eight values.
void ShowClassesAndAffinities(Context& context,
                              const Items::PartClasses& classes,
                              const Items::PartAffinities& affinities) {
  for (std::size_t i = 0; i < kClassAffinityStatRows; ++i) {
    context.host.SetEquipmentStat(i, classes[i & kPartSlotMask]);
    context.host.SetEquipmentStat(kAffinityStatBase + i,
                                  affinities[i & kPartSlotMask]);
  }
}

// A shield's or armor piece's values, DP and stats as the details show them.
void ShowArmorValues(Context& context, const Items::ArmorItem& armor,
                     int subtype) {
  ShowClassesAndAffinities(context, armor.classes, armor.affinities);
  for (std::size_t i = 0; i < armor.types.size(); ++i) {
    context.host.SetEquipmentStat(kTypeStatBase + i, armor.types[i]);
  }
  context.host.SetDpPp(armor.durability.dp, armor.durability.max_dp, 0, 0);
  context.host.SetPrimaryStats(armor.attributes.strength,
                               armor.attributes.intelligence,
                               armor.attributes.agility, 1);
  context.host.SetPrimaryStatValue(kStrengthValue, armor.attributes.strength);
  context.host.SetPrimaryStatValue(kIntelligenceValue,
                                   armor.attributes.intelligence);
  context.host.SetPrimaryStatValue(kAgilityValue, armor.attributes.agility);
  context.host.SetEquipmentSubtype(subtype);
}

void ClearBladeStats(Context& context) {
  context.host.ResetEquipmentStats();
  context.host.SetRangeAndRisk(0, 0, 0, 1);
}

// Whether the current workshop works `material`.
bool WorkshopWorks(Context& context, std::string_view material) {
  const std::uint8_t workshop = context.state.combination.workshop;
  if (workshop >= kWorkshopMaterials.size()) {
    context.host.Refuse(std::format("workshop {} outside the table", workshop));
    return false;
  }
  const auto number = RecipeMaterial(material);
  if (!number) {
    context.host.Refuse(number.error());
    return false;
  }
  return ((kWorkshopMaterials[workshop] >> *number) & 1) != 0;
}

// The three combination screens' differences.
struct BladeKind {
  using Record = Items::BladeItem;
  static constexpr auto kTable = Items::InventoryTable::kBlade;
  static constexpr int kItemType = 0;
  static constexpr std::size_t kHeaderText = menu12::kCombineBlade;
  static constexpr int kIcon = kWeaponIcon;
  static constexpr std::size_t kEmptyText = menu12::kBlade;
  static constexpr std::size_t kSelectText = menu12::kSelectBladeToCombine;
  static constexpr std::size_t kInvalidMaterialText =
      menu12::kInvalidBladeMaterial;
  static constexpr ItemCategory kCategory = ItemCategory::kBlade;
  static constexpr bool kReloads = true;
  static constexpr int kReloadMode = 0;

  static CombinationMenuState& Menu(CombinationState& state) {
    return state.blade_menu;
  }
  static IngredientSelectionState& Selection(CombinationState& state) {
    return state.blade_selection;
  }
  static std::array<ItemSelection, 2>& Ids(CombinationState& state) {
    return state.blade_ids;
  }
  static Record& Buffer(CombinationState& state) { return state.blade; }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Blade(item);
  }
  static int Id(Context& context, const Record& record) {
    return static_cast<int>(PresentationId(context, record.definition));
  }
  static std::string_view Material(const Record& record) {
    return record.material;
  }
  static bool Listable(const Record& /*record*/) { return true; }
  static bool InUse(Context& context, const Record& /*record*/,
                    Items::ItemHandle item) {
    const auto parent = context.host.Inventory().Parent(item);
    return parent && parent->has_value();
  }
  static std::int32_t InUseFlags(Context& context, const Record& /*record*/,
                                 Items::ItemHandle item) {
    const auto& inventory = context.host.Inventory();
    const auto parent = inventory.Parent(item);
    const auto* weapon =
        parent && *parent ? inventory.Weapon(**parent) : nullptr;
    if (weapon == nullptr) {
      return 0;
    }
    return weapon->equipped ? kInUseEquipped : kInUseCarried;
  }
  static Framework::ItemRowText Format(Context& context, const Record& record,
                                       std::span<std::uint8_t> buffer) {
    return Framework::FormatBladeRow(context.host.ItemRows(), record, buffer);
  }
  static void SetRow(Context& context, MenuRow& row, const Record& record,
                     ItemSelection item = std::nullopt) {
    SetCombinationBladeRow(context, row, record, item);
  }
  static void ShowListed(Context& context, ItemSelection id) {
    if (id) {
      context.host.SetBladeStats(id);
    } else {
      ClearBladeStats(context);
    }
  }
  static void Preview(Context& context, int selection) {
    PreviewBladeCombination(context, selection);
  }
  static int Select(Context& context, int slot) {
    return SelectCombinationBlade(context, slot);
  }
  static std::expected<Record, std::string> Build(
      const Record& first, const Record& second, const RecipeBook& recipes,
      const MaterialBonuses& bonuses, const Content::ItemCatalog& catalog) {
    return BuildCombinedBlade(first, second, recipes, bonuses, catalog);
  }
  static void Store(Record& buffer, const Record& built) { buffer = built; }
  static void ClearInUse(Record& /*record*/) {}
  static Record Result(const Record& record) { return record; }
  static int Equipped(Context& context, const Record& record,
                      Items::ItemHandle item) {
    return InUseFlags(context, record, item) == kInUseEquipped ? 1 : 0;
  }
  static bool Finish(Context& context, int equipped) {
    if (equipped == 0) return false;
    context.host.UnequipWeapon();
    return true;
  }
};

struct ShieldKind {
  using Record = Items::ShieldItem;
  static constexpr auto kTable = Items::InventoryTable::kShield;
  static constexpr int kItemType = 1;
  static constexpr std::size_t kHeaderText = menu12::kCombineShield;
  static constexpr int kIcon = kShieldIcon;
  static constexpr std::size_t kEmptyText = menu12::kShield;
  static constexpr std::size_t kSelectText = menu12::kSelectShield;
  static constexpr std::size_t kInvalidMaterialText =
      menu12::kInvalidShieldMaterial;
  static constexpr ItemCategory kCategory = ItemCategory::kShield;
  static constexpr bool kReloads = true;
  static constexpr int kReloadMode = 1;

  static CombinationMenuState& Menu(CombinationState& state) {
    return state.shield_menu;
  }
  static IngredientSelectionState& Selection(CombinationState& state) {
    return state.shield_selection;
  }
  static std::array<ItemSelection, 2>& Ids(CombinationState& state) {
    return state.shield_ids;
  }
  static Record& Buffer(CombinationState& state) { return state.shield; }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Shield(item);
  }
  static int Id(Context& context, const Record& record) {
    return static_cast<int>(PresentationId(context, record.base.definition));
  }
  static std::string_view Material(const Record& record) {
    return record.base.material;
  }
  static bool Listable(const Record& /*record*/) { return true; }
  // Equipped, or holding a gem in one of its slots.
  static bool InUse(Context& /*context*/, const Record& record,
                    Items::ItemHandle /*item*/) {
    return record.equipped ||
           std::ranges::any_of(record.gems,
                               [](const auto& gem) { return gem.has_value(); });
  }
  static std::int32_t InUseFlags(Context& /*context*/, const Record& record,
                                 Items::ItemHandle /*item*/) {
    return record.equipped ? kInUseEquipped : 0;
  }
  static Framework::ItemRowText Format(Context& context, const Record& record,
                                       std::span<std::uint8_t> buffer) {
    return SetShieldRowWithoutGems(context, record, buffer);
  }
  static void SetRow(Context& context, MenuRow& row, const Record& record,
                     ItemSelection /*item*/ = std::nullopt) {
    SetCombinationShieldRow(context, row, record);
  }
  static void ShowListed(Context& context, ItemSelection id) {
    const Record* shield = id ? context.host.Inventory().Shield(*id) : nullptr;
    if (shield != nullptr) {
      SetShieldBaseStats(context, *shield);
    } else {
      context.host.ResetEquipmentStats();
    }
  }
  static void Preview(Context& context, int selection) {
    PreviewShieldCombination(context, selection);
  }
  static int Select(Context& context, int slot) {
    return SelectCombinationShield(context, slot);
  }
  static std::expected<Items::ArmorItem, std::string> Build(
      const Record& first, const Record& second, const RecipeBook& recipes,
      const MaterialBonuses& bonuses, const Content::ItemCatalog& catalog) {
    return BuildCombinedShield(first.base, second.base, recipes, bonuses,
                               catalog);
  }
  // The preview keeps the rest of the shield empty.
  static void Store(Record& buffer, const Items::ArmorItem& built) {
    buffer.base = built;
  }
  static void ClearInUse(Record& record) { record.equipped = false; }
  static Items::ArmorItem Result(const Record& record) { return record.base; }
  static int Equipped(Context& /*context*/, const Record& record,
                      Items::ItemHandle /*item*/) {
    return record.equipped ? 1 : 0;
  }
  static bool Finish(Context& context, int equipped) {
    if (equipped == 0) return false;
    context.host.UnequipShield();
    return true;
  }
};

struct ArmorKind {
  using Record = Items::ArmorItem;
  static constexpr auto kTable = Items::InventoryTable::kArmor;
  static constexpr int kItemType = 2;
  static constexpr std::size_t kHeaderText = menu12::kCombineArmor;
  static constexpr int kIcon = kArmorIcon;
  static constexpr std::size_t kEmptyText = menu12::kArmor;
  static constexpr std::size_t kSelectText = menu12::kSelectArmor;
  static constexpr std::size_t kInvalidMaterialText =
      menu12::kInvalidArmorMaterial;
  static constexpr ItemCategory kCategory = ItemCategory::kArmor;
  static constexpr bool kReloads = false;

  static CombinationMenuState& Menu(CombinationState& state) {
    return state.armor_menu;
  }
  static IngredientSelectionState& Selection(CombinationState& state) {
    return state.armor_selection;
  }
  static std::array<ItemSelection, 2>& Ids(CombinationState& state) {
    return state.armor_ids;
  }
  static Record& Buffer(CombinationState& state) { return state.armor; }
  static const Record* Get(const Items::InventoryModel& inventory,
                           Items::ItemHandle item) {
    return inventory.Armor(item);
  }
  static int Id(Context& context, const Record& record) {
    return static_cast<int>(PresentationId(context, record.definition));
  }
  static std::string_view Material(const Record& record) {
    return record.material;
  }
  // Accessories share the table but do not combine.
  static bool Listable(const Record& record) {
    return record.category != kAccessoryCategory;
  }
  static bool InUse(Context& /*context*/, const Record& record,
                    Items::ItemHandle /*item*/) {
    return record.worn_limb != Items::kNotWorn;
  }
  static std::int32_t InUseFlags(Context& /*context*/, const Record& record,
                                 Items::ItemHandle /*item*/) {
    return record.worn_limb != Items::kNotWorn ? kInUseEquipped : 0;
  }
  static Framework::ItemRowText Format(Context& context, const Record& record,
                                       std::span<std::uint8_t> buffer) {
    return Framework::FormatInventoryArmorRow(context.host.ItemRows(), record,
                                              buffer);
  }
  static void SetRow(Context& context, MenuRow& row, const Record& record,
                     ItemSelection /*item*/ = std::nullopt) {
    SetCombinationArmorRow(context, row, record);
  }
  static void ShowListed(Context& context, ItemSelection id) {
    if (id) {
      context.host.SetArmorStats(id);
    } else {
      context.host.ResetEquipmentStats();
    }
  }
  static void Preview(Context& context, int selection) {
    PreviewArmorCombination(context, selection);
  }
  static int Select(Context& context, int slot) {
    return SelectCombinationArmor(context, slot);
  }
  static std::expected<Record, std::string> Build(
      const Record& first, const Record& second, const RecipeBook& recipes,
      const MaterialBonuses& bonuses, const Content::ItemCatalog& catalog) {
    return BuildCombinedArmor(first, second, recipes, bonuses, catalog);
  }
  static void Store(Record& buffer, const Record& built) { buffer = built; }
  static void ClearInUse(Record& record) { record.worn_limb = Items::kNotWorn; }
  static Record Result(const Record& record) { return record; }
  static int Equipped(Context& /*context*/, const Record& record,
                      Items::ItemHandle /*item*/) {
    return record.worn_limb;
  }
  static bool Finish(Context& context, int limb) {
    if (limb != Items::kNotWorn) {
      context.host.EquipArmor(limb - 1, std::nullopt);
    }
    return false;
  }
};

// The preview record: empty, the one ingredient, or (both chosen) the
// combined record; its in-use mark cleared. Returns which ingredients are
// chosen (bit 0 the first, bit 1 the second).
template <typename Kind>
int BuildPreview(Context& context) {
  CombinationState& combination = context.state.combination;
  const auto& ids = Kind::Ids(combination);
  const int mask = (ids[0] ? 1 : 0) + (ids[1] ? 2 : 0);
  typename Kind::Record& buffer = Kind::Buffer(combination);
  const auto& inventory = context.host.Inventory();
  buffer = {};
  combination.refused = false;
  if (mask == kBothIngredients) {
    const auto* first = Kind::Get(inventory, *ids[0]);
    const auto* second = Kind::Get(inventory, *ids[1]);
    const RecipeBook* recipes = context.host.Recipes();
    if (first == nullptr || second == nullptr || ids[0] == ids[1]) {
      context.host.Refuse("combination needs two distinct current ingredients");
      combination.refused = true;
    } else if (recipes == nullptr) {
      context.host.Refuse("combination without a loaded recipe book");
      combination.refused = true;
    } else {
      const auto materials = context.host.Materials();
      if (!materials) {
        context.host.Refuse(materials.error());
        combination.refused = true;
      } else if (auto built = Kind::Build(*first, *second, *recipes, *materials,
                                          inventory.Items())) {
        Kind::Store(buffer, *built);
      } else {
        context.host.Refuse(built.error());
        combination.refused = true;
      }
    }
  } else if (mask != 0) {
    const auto* record = Kind::Get(inventory, *(ids[0] ? ids[0] : ids[1]));
    if (record != nullptr) {
      buffer = *record;
    } else {
      context.host.Refuse("combination ingredient is stale or foreign");
      combination.refused = true;
    }
  }
  Kind::ClearInUse(buffer);
  return mask;
}

// The ingredient list: row 0 holds the slot's ingredient (or its
// placeholder), then the other listable records in display order, those
// the workshop cannot work unselectable.
template <typename Kind>
void ListIngredients(Context& context, ItemSelection current) {
  CombinationState& combination = context.state.combination;
  const auto& ids = Kind::Ids(combination);
  const auto& inventory = context.host.Inventory();
  PartListRows rows(inventory.Policy().Capacity(Kind::kTable));
  const typename Kind::Record* record =
      current ? Kind::Get(inventory, *current) : nullptr;
  if (record == nullptr) {
    AddPlaceholderRow(context, rows, Kind::kEmptyText, Kind::kSelectText);
  } else {
    AddPartRow(context, rows,
               Kind::Format(context, *record, NextPartBuffer(rows)), current);
  }
  for (const auto id : OrderedItems(context, Kind::kCategory)) {
    if (id == ids[0] || id == ids[1]) {
      continue;
    }
    const typename Kind::Record* listed = Kind::Get(inventory, id);
    if (listed == nullptr || !Kind::Listable(*listed)) {
      continue;
    }
    const std::span<std::uint8_t> buffer = NextPartBuffer(rows);
    if (buffer.empty() ||
        !AddPartRow(context, rows, Kind::Format(context, *listed, buffer),
                    id)) {
      break;
    }
    if (!WorkshopWorks(context, Kind::Material(*listed))) {
      MarkLastPartInvalid(context, rows, Kind::kInvalidMaterialText);
    }
    rows.types[rows.count - 1] |= Kind::InUseFlags(context, *listed, id);
  }
  ShowPartList(context, rows);
}

// A slot (1-2) opens the list. Its state retains the chosen handle; the
// return value reports completion or cancellation.
template <typename Kind>
int SelectIngredient(Context& context, int slot) {
  CombinationState& combination = context.state.combination;
  IngredientSelectionState& selection = Kind::Selection(combination);
  if (slot != 0) {
    if (!CheckReference(context, slot, kIngredientCount, "ingredient slot")) {
      return -1;
    }
    selection = {};
    selection.slot = static_cast<std::uint8_t>(slot);
    AnimateItemHeader(context, slot + kDetailRow);
    selection.step = kIngredientList;
    return 0;
  }
  switch (selection.step) {
    case kIngredientList: {
      if (!context.host.RowsIdle()) {
        break;
      }
      const auto& ids = Kind::Ids(combination);
      ItemSelection current;
      if (CheckReference(context, selection.slot, ids.size(),
                         "ingredient slot")) {
        current = ids[static_cast<std::size_t>(selection.slot - 1)];
      }
      ListIngredients<Kind>(context, current);
      selection.step = kIngredientChoose;
      break;
    }
    case kIngredientChoose:
      Kind::ShowListed(context, ListedPart(context));
      return ChoosePart(context, selection.selected_row, selection.chosen,
                        selection.step);
    case kIngredientChosen:
      if (context.host.RowsIdle()) {
        if (selection.chosen &&
            !CheckItem(context, *selection.chosen, Kind::kTable)) {
          return -1;
        }
        return selection.selected_row;
      }
      break;
    default:
      break;
  }
  return 0;
}

RowPlacement IngredientPlacement(int slot, int x) {
  return {.row = slot + kDetailRow,
          .x = x,
          .y = (slot * kRowPitch) + kIngredientTopY,
          .w = kIngredientWidth,
          .background_width = 0};
}

// The ingredient record in slot `slot` (1-2); null when empty or refused.
template <typename Kind>
const typename Kind::Record* Ingredient(Context& context, int slot) {
  const auto id =
      Kind::Ids(context.state.combination)[static_cast<std::size_t>(slot - 1)];
  if (!id) {
    return nullptr;
  }
  return Kind::Get(context.host.Inventory(), *id);
}

// Steps 0-1: the result row and the two ingredient rows slide in.
template <typename Kind>
void ShowCombinationRows(Context& context) {
  CombinationState& combination = context.state.combination;
  const typename Kind::Record& buffer = Kind::Buffer(combination);
  const int result_id = Kind::Id(context, buffer);
  MenuRow& result =
      AnimateCombinationResult(context, Kind::kItemType, result_id);
  if (result_id != 0) {
    Kind::SetRow(context, result, buffer);
  }
  for (int slot = 1; slot <= kIngredientCount; ++slot) {
    const typename Kind::Record* record = Ingredient<Kind>(context, slot);
    MenuRow& row = context.host.SetMenuItem(
        IngredientPlacement(slot, kIngredientStartX),
        record == nullptr ? Menu12Text(context, Kind::kEmptyText)
                          : ItemName(context, Kind::Id(context, *record)));
    row.state = RowState::kSlideX;
    row.target0 = kIngredientX;
    if (record == nullptr) {
      row.font_color = 1;
    } else {
      Kind::SetRow(context, row, *record,
                   Kind::Ids(combination)[static_cast<std::size_t>(slot - 1)]);
    }
  }
}

// Cross on the screen: the last chosen ingredient goes back (or, with none,
// the screen closes).
template <typename Kind>
int ReturnIngredient(Context& context) {
  CombinationState& combination = context.state.combination;
  CombinationMenuState& menu = Kind::Menu(combination);
  const int slot = PopSlotSelection(context, kSlotHistoryCount);
  if (slot == 0) {
    return LeaveItemSelection(context, true);
  }
  if (slot > kIngredientCount) {
    context.host.Refuse(std::format("ingredient slot {} returned", slot));
    return LeaveItemSelection(context, true);
  }
  context.host.PlaySound(MenuSound::kLeave);
  menu.row = static_cast<std::uint8_t>(slot);
  Kind::Ids(combination)[static_cast<std::size_t>(slot - 1)].reset();
  Kind::Preview(context, slot);
  MenuRow& row =
      context.host.SetMenuItem(IngredientPlacement(slot, kIngredientX),
                               Menu12Text(context, Kind::kEmptyText));
  row.selected = 1;
  row.font_color = 1;
  const typename Kind::Record& buffer = Kind::Buffer(combination);
  const int result_id = Kind::Id(context, buffer);
  MenuRow& result =
      SetCombinationResultRow(context, Kind::kItemType, result_id);
  if (result_id != 0) {
    Kind::SetRow(context, result, buffer);
  }
  return 0;
}

// The information box's text for row `row`: the record's description, the
// "press OK" text or the screen's prompt.
template <typename Kind>
std::span<const std::uint8_t> CombinationMessage(Context& context, int row) {
  CombinationState& combination = context.state.combination;
  std::span<const std::uint8_t> message =
      Menu12Text(context, Kind::kSelectText);
  const typename Kind::Record* record = nullptr;
  if (row == 0) {
    if (Kind::Id(context, Kind::Buffer(combination)) != 0) {
      record = &Kind::Buffer(combination);
    }
  } else if (row == kOkRow) {
    return Menu12Text(context, menu12::kPressOk);
  } else if (row <= kIngredientCount) {
    record = Ingredient<Kind>(context, row);
  }
  if (record != nullptr) {
    const std::span<std::uint8_t> buffer = context.host.StringBuffer();
    const Framework::ItemRowText text = Kind::Format(context, *record, buffer);
    if (text.description) {
      message = RowTextBytes(context, text.description, buffer);
    }
  }
  return message;
}

// The screen's rows' marks, the information box and the cursor.
template <typename Kind>
void ShowCombinationChoice(Context& context, int row) {
  CombinationState& combination = context.state.combination;
  CombinationMenuState& menu = Kind::Menu(combination);
  const auto& ids = Kind::Ids(combination);
  const std::span<std::int32_t> types = context.host.RowTypes();
  if (types.size() <= static_cast<std::size_t>(kOkRow)) {
    context.host.Refuse("row type buffer shorter than the combination rows");
  } else {
    types[0] = Kind::Id(context, Kind::Buffer(combination)) < 1 ? 1 : 0;
    types[kOkRow] = 1;
  }
  for (int slot = 1; slot <= kIngredientCount; ++slot) {
    context.host.MenuItem(slot + kDetailRow).selected =
        static_cast<std::uint8_t>(slot == menu.row);
    if (types.size() > static_cast<std::size_t>(kOkRow)) {
      types[static_cast<std::size_t>(slot)] =
          ids[static_cast<std::size_t>(slot - 1)] ? 0 : 1;
    }
  }
  context.host.UpdateInformationVisibility(row, kInformationRowState);
  context.host.SetInformationMessage(CombinationMessage<Kind>(context, row));
  const int x = kCursorX - (row == 0 ? kResultCursorNudge : 0);
  const int y =
      (row * kRowPitch) + kCursorTopY - (row == kOkRow ? kOkCursorRaise : 0);
  menu.cursor = static_cast<std::uint8_t>(
      context.host.DrawCursor(menu.cursor, PackXy(x, y)));
}

// Step 2: the pad on the screen.
template <typename Kind>
int ChooseCombinationRow(Context& context, bool ready) {
  CombinationMenuState& menu = Kind::Menu(context.state.combination);
  const Framework::Buttons buttons = context.host.Input();
  if (Pressed(buttons, pad::kTriangle)) {
    return LeaveItemSelection(context, true);
  }
  if (ready) {
    DrawConfirmationLabel(context, kOkLabelRow, menu.ok_blink);
  }
  if (Pressed(buttons, pad::kCross)) {
    return ReturnIngredient<Kind>(context);
  }
  if (ready && Pressed(buttons, pad::kStart)) {
    context.host.PlaySound(MenuSound::kSelect);
    context.host.MenuItem(menu.row + kDetailRow).selected = 0;
    menu.row = kOkRow;
    menu.step = kCombineAsk;
    Kind::Preview(context, kOkRow);
    return 0;
  }
  int row = menu.row;
  if (Pressed(buttons, pad::kCircle)) {
    if (row == 0) {
      context.host.PlaySound(MenuSound::kInvalid);
    } else {
      context.host.PlaySound(MenuSound::kSelect);
      if (row == kOkRow && ready) {
        menu.step = kCombineAsk;
      } else if (row != kOkRow) {
        context.host.ClearMenuExcept(kNoRow);
        Kind::Select(context, row);
        menu.step = kCombinePick;
      }
      return 0;
    }
  }
  const int last = (ready ? 1 : 0) + kIngredientCount;
  if (Repeated(buttons, pad::kUp)) {
    row = row == 0 ? last : row - 1;
  }
  if (Repeated(buttons, pad::kDown)) {
    row = row == last ? 0 : row + 1;
  }
  if (row != menu.row) {
    context.host.PlaySound(MenuSound::kChange);
    menu.row = static_cast<std::uint8_t>(row);
    Kind::Preview(context, row);
  }
  ShowCombinationChoice<Kind>(context, row);
  return 0;
}

// Step 3: the list's choice fills (or, chosen again, empties) the slot.
template <typename Kind>
int PickIngredient(Context& context) {
  CombinationState& combination = context.state.combination;
  CombinationMenuState& menu = Kind::Menu(combination);
  const int result = Kind::Select(context, 0);
  if (result == 0) {
    return 0;
  }
  if (result == -2) {
    return LeaveItemSelection(context, true);
  }
  const auto chosen = Kind::Selection(combination).chosen;
  const int slot = menu.row - 1;
  if (result > 0 && (slot < 0 || slot >= kIngredientCount)) {
    context.host.Refuse(std::format("ingredient row {} chosen", menu.row));
  } else if (result > 0 && chosen) {
    auto& id = Kind::Ids(combination)[static_cast<std::size_t>(slot)];
    if (chosen == id) {
      id.reset();
      PopSlotSelection(context, slot);
    } else {
      id = chosen;
      RecordSlotSelection(context, slot);
      ++menu.row;
      if (slot == 1 && !Kind::Ids(combination)[0]) {
        menu.row = static_cast<std::uint8_t>(slot);
      }
    }
    Kind::Preview(context, menu.row);
  }
  menu.step = kCombineRows;
  return 0;
}

// Step 4: the prompt, warning when an ingredient is in use.
template <typename Kind>
void AskCombination(Context& context) {
  CombinationMenuState& menu = Kind::Menu(context.state.combination);
  context.host.UpdatePrimaryStatPanel(kHidePanel);
  UpdateThreeChoicePrompt(context, kCancelRow);
  bool in_use = false;
  for (int slot = 1; slot <= kIngredientCount; ++slot) {
    const typename Kind::Record* record = Ingredient<Kind>(context, slot);
    const auto id = Kind::Ids(
        context.state.combination)[static_cast<std::size_t>(slot - 1)];
    in_use = (record != nullptr && id && Kind::InUse(context, *record, *id)) ||
             in_use;
  }
  context.host.SetInformationMessage(
      Menu12Text(context, in_use ? menu12::kCancelCombineConfirm
                                 : menu12::kAttachmentConfirm));
  menu.step = kCombineAnswer;
}

// The combination itself: both ingredients leave Ashley's equipment and the
// inventory, and the preview record takes the first one's slot. 1 once
// done, 0 while Ashley's model reloads.
template <typename Kind>
int CombineIngredients(Context& context) {
  CombinationState& combination = context.state.combination;
  CombinationMenuState& menu = Kind::Menu(combination);
  const auto ids = Kind::Ids(combination);
  if (BuildPreview<Kind>(context) != kBothIngredients || combination.refused) {
    context.host.Refuse("combination without a recipe result");
    menu.step = kCombineChoose;
    return 0;
  }
  std::array<int, kIngredientCount> equipped{};
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const auto* ingredient = Kind::Get(context.host.Inventory(), *ids[i]);
    if (ingredient == nullptr ||
        !WorkshopWorks(context, Kind::Material(*ingredient))) {
      context.host.Refuse(
          "combination ingredient is unavailable to this workshop");
      menu.step = kCombineChoose;
      return 0;
    }
    equipped[i] = Kind::Equipped(context, *ingredient, *ids[i]);
  }
  const auto combined = context.host.Inventory().Combine(
      *ids[0], *ids[1], Kind::Result(Kind::Buffer(combination)));
  if (!combined) {
    context.host.Refuse(combined.error());
    combination.refused = true;
    menu.step = kCombineChoose;
    return 0;
  }
  for (const int worn : equipped) {
    if (Kind::Finish(context, worn)) menu.step = kCombineReload;
  }
  context.host.PlaySoundEffect(sfx::kCombine);
  context.host.InitializeInformationBox();
  context.host.UpdateEquipmentStatPages(kHideStatPages);
  context.host.UpdateDpPpBars(kHideDpPp);
  context.host.ClearMenuExcept(kNoRow);
  context.host.FlyOutRowLeft(kTitleRow);
  Kind::Ids(combination) = {};
  return menu.step != kCombineReload ? 1 : 0;
}

// Step 5: the prompt's answer.
template <typename Kind>
int AnswerCombination(Context& context) {
  CombinationMenuState& menu = Kind::Menu(context.state.combination);
  switch (UpdateThreeChoicePrompt(context, 0)) {
    case kAnswerCombine:
      return CombineIngredients<Kind>(context);
    case kAnswerBack:
      context.host.PlaySound(MenuSound::kLeave);
      context.host.UpdatePrimaryStatPanel(kShowPanel);
      menu.step = kCombineChoose;
      break;
    case kAnswerCancel:
      return LeaveItemSelection(context, true);
    default:
      break;
  }
  return 0;
}

// _combineBladeMenu, _combineShieldMenu and _combineArmorMenu.
template <typename Kind>
int UpdateCombinationMenu(Context& context, bool initialize) {
  CombinationState& combination = context.state.combination;
  CombinationMenuState& menu = Kind::Menu(combination);
  auto& ids = Kind::Ids(combination);
  if (initialize) {
    RecordSlotSelection(context, kSlotHistoryCount);
    ids = {};
    Kind::Selection(combination) = {};
    menu = {};
    Kind::Preview(context, 0);
    menu.row = 1;
    menu.step = kCombineHeader;
    return 0;
  }
  const bool ready = ids[0] && ids[1] && !combination.refused;
  menu.ok_blink = static_cast<std::uint8_t>(menu.ok_blink + kBlinkStep);
  if (menu.step != kCombineChoose) {
    menu.ok_blink = 0;
  }
  switch (menu.step) {
    case kCombineHeader:
      if (!context.host.RowsIdle()) {
        break;
      }
      InitializeEquipmentHeader(context, Kind::kHeaderText, Kind::kIcon);
      [[fallthrough]];
    case kCombineRows:
      ShowCombinationRows<Kind>(context);
      menu.step = kCombineChoose;
      break;
    case kCombineChoose:
      if (context.host.RowsIdle()) {
        return ChooseCombinationRow<Kind>(context, ready);
      }
      menu.ok_blink = 0;
      break;
    case kCombinePick:
      return PickIngredient<Kind>(context);
    case kCombineAsk:
      AskCombination<Kind>(context);
      break;
    case kCombineAnswer:
      return AnswerCombination<Kind>(context);
    case kCombineReload:
      if constexpr (Kind::kReloads) {
        if (ReloadAshleyEquipment(context, Kind::kReloadMode) == 0) {
          return -1;
        }
      }
      break;
    default:
      break;
  }
  return 0;
}

using CombinationMenu = int (*)(Context&, bool);
constexpr std::array<CombinationMenu, kRecipeKindCount> kCombinationMenus{
    UpdateBladeCombination,
    UpdateShieldCombination,
    UpdateArmorCombination,
};

void CreateCombinationRows(Context& context, CategoryState& menu) {
  std::array<Framework::RowText, kRecipeKindCount> texts{};
  std::array<std::int32_t, kRecipeKindCount> types{};
  for (std::size_t i = 0; i < kRecipeKindCount; ++i) {
    const int kind = static_cast<int>(i);
    const int count = CountCombinationIngredients(context, kind);
    texts[i].name = Menu12Entry(context, kind + menu12::kBladeIndex);
    texts[i].description =
        count < kMinimumIngredients
            ? Menu12Entry(context,
                          menu12::kNoItemsIndex - (count * kFewItemsStride))
            : Menu12Entry(context, kind + menu12::kCombineBladesIndex);
    types[i] = count < kMinimumIngredients ? 1 : 0;
  }
  CreateCategoryRows(context, menu, kCategoryRowInfo, texts, types);
}

int ChooseCombination(Context& context, CategoryState& menu) {
  const int selected = context.host.SelectedRow();
  UpdateListInformation(context, selected);
  const int choice = selected + 1;
  if (choice == 0) {
    return 0;
  }
  if (choice < 0) {
    context.host.ClearMenuExcept(kTitleRow);
    return choice;
  }
  if (static_cast<std::size_t>(selected) >= kCombinationMenus.size()) {
    context.host.Refuse(std::format("combination row {} chosen", selected));
    return 0;
  }
  context.host.ClearMenuExcept(kNoRow);
  kCombinationMenus[static_cast<std::size_t>(selected)](context, true);
  LoadCombinationRecipes(context, choice);
  menu.step = static_cast<std::uint8_t>(selected + kCategoryRun);
  return 0;
}

int RunCombination(Context& context, CategoryState& menu) {
  if (LoadCombinationRecipes(context, 0) == 0) {
    return 0;
  }
  const int result =
      kCombinationMenus[static_cast<std::size_t>(menu.step - kCategoryRun)](
          context, false);
  if (result == 0) {
    return 0;
  }
  context.host.FreeRecipes();
  if (result == -1) {
    menu.step = kCombineReturn;
    return 0;
  }
  return result;
}
}  // namespace

// decomp: MENUC.PRG setClassAffinities (src/MENU/MENUC.PRG/168.c:4763; was
// _setClassAffinities)
void CombineClassOrAffinityValues(const Items::PartClasses& first,
                                  const Items::PartClasses& second,
                                  Items::PartClasses& result,
                                  bool materials_different, bool affinities) {
  const std::size_t count =
      affinities ? Items::kAffinityCount : Items::kClassCount;
  const std::span<const std::int8_t> ones = std::span(first).first(count);
  const std::span<const std::int8_t> twos = std::span(second).first(count);
  const std::size_t first_strongest = StrongestIndex(ones);
  const std::size_t second_strongest = StrongestIndex(twos);
  const std::int8_t greatest =
      std::max(std::ranges::max(ones), std::ranges::max(twos));
  const std::int8_t least =
      std::min(std::ranges::min(ones), std::ranges::min(twos));
  const int lookup =
      affinities ? kAffinityFactorLookup[first_strongest][second_strongest]
                 : kClassFactorLookup[first_strongest][second_strongest];
  const auto& factors = materials_different ? kDifferentMaterialStatFactors
                                            : kSameMaterialStatFactors;
  for (std::size_t i = 0; i < count; ++i) {
    if (ones[i] == greatest || twos[i] == greatest) {
      result[i] = greatest;
    } else if (ones[i] == least || twos[i] == least) {
      result[i] = least;
    } else {
      result[i] = ScaledSum(ones[i], twos[i],
                            factors[static_cast<std::size_t>(lookup)]);
    }
  }
}

// decomp: MENUC.PRG setTypeValues (src/MENU/MENUC.PRG/168.c:4868; was
// _setTypeValues)
void CombinePhysicalTypeValues(const Items::PartTypes& first,
                               const Items::PartTypes& second,
                               Items::PartTypes& result,
                               bool materials_different) {
  const std::size_t first_strongest = StrongestIndex(
      std::span(first).subspan(kFirstPhysicalType, kPhysicalTypeCount));
  const std::size_t second_strongest = StrongestIndex(
      std::span(second).subspan(kFirstPhysicalType, kPhysicalTypeCount));
  const auto& factors = materials_different ? kDifferentMaterialTypeFactors
                                            : kSameMaterialTypeFactors;
  const int factor = factors[first_strongest == second_strongest ? 1U : 0U];
  for (std::size_t i = kFirstPhysicalType;
       i < kFirstPhysicalType + kPhysicalTypeCount; ++i) {
    result[i] = ScaledSum(first[i], second[i], factor);
  }
}

// decomp: MENUC.PRG combineBlades (src/MENU/MENUC.PRG/168.c:4938; was
// _combineBlades)
std::expected<Items::BladeItem, std::string> BuildCombinedBlade(
    const Items::BladeItem& first, const Items::BladeItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog) {
  const auto first_material = RecipeMaterial(first.material);
  const auto second_material = RecipeMaterial(second.material);
  if (!first_material) return std::unexpected(first_material.error());
  if (!second_material) return std::unexpected(second_material.error());
  if (*first_material < kBladeMaterialBase ||
      *second_material < kBladeMaterialBase ||
      first.category >= kBladeSecondMaterialStride ||
      second.category >= kBladeSecondMaterialStride) {
    return std::unexpected(
        "blade material or category is outside the recipe policy");
  }
  const auto first_id = RecipeId(catalog, first.definition, RecipeKind::kBlade);
  const auto second_id =
      RecipeId(catalog, second.definition, RecipeKind::kBlade);
  if (!first_id) return std::unexpected(first_id.error());
  if (!second_id) return std::unexpected(second_id.error());
  const int material_index =
      ((*first_material - kBladeMaterialBase) * kBladeFirstMaterialStride) +
      (first.category * kBladeFirstCategoryStride) +
      ((*second_material - kBladeMaterialBase) * kBladeSecondMaterialStride) +
      second.category;
  const auto recipe =
      LookUpRecipe(recipes, RecipeKind::kBlade, bonuses, material_index,
                   (*first_id * kBladeIdStride) + *second_id);
  if (!recipe) {
    return std::unexpected(recipe.error());
  }
  const auto info = RecipeRecord(recipes.blades, recipe->sub_id);
  if (!info) {
    return std::unexpected(info.error());
  }
  const auto definition =
      ResultDefinition(catalog, recipe->sub_id, RecipeKind::kBlade);
  if (!definition) return std::unexpected(definition.error());
  Items::BladeItem result = first;
  result.material = Content::kMaterialIds[recipe->material];
  result.definition = *definition;
  result.model = info->model;
  result.category = info->category;
  result.cost = info->cost;
  result.damage_type = info->damage_type;
  result.cost_type = info->cost_type;
  result.recovery_delay = info->recovery_delay;
  result.range = info->range;
  if (auto applied = ApplyBonuses(result, *info, recipe->bonus); !applied) {
    return std::unexpected(applied.error());
  }
  result.durability.max_dp =
      HalfSum(first.durability.max_dp, second.durability.max_dp);
  result.durability.dp = result.durability.max_dp;
  result.durability.max_pp =
      HalfSum(first.durability.max_pp, second.durability.max_pp);
  result.durability.pp = HalfSum(first.durability.pp, second.durability.pp);
  const bool different = first.material != second.material;
  CombineClassOrAffinityValues(first.classes, second.classes, result.classes,
                               different, false);
  CombineClassOrAffinityValues(first.affinities, second.affinities,
                               result.affinities, different, true);
  return result;
}

// decomp: MENUC.PRG combineShields (src/MENU/MENUC.PRG/168.c:5017; was
// _combineShields)
std::expected<Items::ArmorItem, std::string> BuildCombinedShield(
    const Items::ArmorItem& first, const Items::ArmorItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog) {
  const auto first_material = RecipeMaterial(first.material);
  const auto second_material = RecipeMaterial(second.material);
  if (!first_material) return std::unexpected(first_material.error());
  if (!second_material) return std::unexpected(second_material.error());
  const auto first_id =
      RecipeId(catalog, first.definition, RecipeKind::kShield);
  const auto second_id =
      RecipeId(catalog, second.definition, RecipeKind::kShield);
  if (!first_id) return std::unexpected(first_id.error());
  if (!second_id) return std::unexpected(second_id.error());
  const auto recipe =
      LookUpRecipe(recipes, RecipeKind::kShield, bonuses,
                   (*first_material * kShieldMaterialStride) + *second_material,
                   ((*first_id - kArmorIdOffset) * kShieldSubIdStride) +
                       (*second_id - kArmorIdOffset));
  if (!recipe) {
    return std::unexpected(recipe.error());
  }
  auto result =
      BuildCombinedArmorPiece(first, second, recipes, *recipe, catalog);
  if (result) {
    const ArmorRecipe& info = recipes.armor[recipe->sub_id];
    result->model = info.model;
    result->gem_capacity = info.gem_slots;
    result->durability.max_pp =
        HalfSum(first.durability.max_pp, second.durability.max_pp);
    result->durability.pp = HalfSum(first.durability.pp, second.durability.pp);
  }
  return result;
}

// decomp: MENUC.PRG combineArmor (src/MENU/MENUC.PRG/168.c:5067; was
// _combineArmor)
std::expected<Items::ArmorItem, std::string> BuildCombinedArmor(
    const Items::ArmorItem& first, const Items::ArmorItem& second,
    const RecipeBook& recipes, const MaterialBonuses& bonuses,
    const Content::ItemCatalog& catalog) {
  const auto first_material = RecipeMaterial(first.material);
  const auto second_material = RecipeMaterial(second.material);
  if (!first_material) return std::unexpected(first_material.error());
  if (!second_material) return std::unexpected(second_material.error());
  if (first.category < kArmorCategoryBase ||
      second.category < kArmorCategoryBase ||
      first.category >= kArmorCategoryBase + kArmorSecondMaterialStride ||
      second.category >= kArmorCategoryBase + kArmorSecondMaterialStride) {
    return std::unexpected("armor category is outside the recipe policy");
  }
  const auto first_id = RecipeId(catalog, first.definition, RecipeKind::kArmor);
  const auto second_id =
      RecipeId(catalog, second.definition, RecipeKind::kArmor);
  if (!first_id) return std::unexpected(first_id.error());
  if (!second_id) return std::unexpected(second_id.error());
  const int material_index =
      (*first_material * kArmorFirstMaterialStride) +
      ((first.category - kArmorCategoryBase) * kArmorFirstCategoryStride) +
      (*second_material * kArmorSecondMaterialStride) +
      (second.category - kArmorCategoryBase);
  const int result_index =
      ((*first_id - kArmorIdOffset - kArmorSubIdBase) * kArmorSubIdStride) +
      (*second_id - kArmorIdOffset - kArmorSubIdBase);
  const auto recipe = LookUpRecipe(recipes, RecipeKind::kArmor, bonuses,
                                   material_index, result_index);
  if (!recipe) {
    return std::unexpected(recipe.error());
  }
  return BuildCombinedArmorPiece(first, second, recipes, *recipe, catalog);
}

std::expected<RecipeBook, std::string> BuildRecipeBook(
    const Content::WorkshopRecipeTable& table) {
  static_assert(std::to_underlying(RecipeKind::kBlade) ==
                    std::to_underlying(Content::WorkshopKind::kBlade) &&
                std::to_underlying(RecipeKind::kShield) ==
                    std::to_underlying(Content::WorkshopKind::kShield) &&
                std::to_underlying(RecipeKind::kArmor) ==
                    std::to_underlying(Content::WorkshopKind::kArmor));
  auto matrices = Content::DenseWorkshopTables(table);
  if (!matrices) {
    return std::unexpected(matrices.error());
  }
  RecipeBook book{};
  book.kind = static_cast<RecipeKind>(std::to_underlying(table.kind));
  book.results = std::move(matrices->results);
  book.materials = std::move(matrices->materials);
  for (const Content::BladeResult& blade : table.blades) {
    book.blades.push_back(
        {.model = blade.model,
         .category = blade.category,
         .damage_type = blade.damage_type,
         .cost_type = blade.cost_type,
         .cost = blade.cost,
         .recovery_delay = blade.recovery_delay,
         .strength = blade.stats.strength,
         .intelligence = blade.stats.intelligence,
         .agility = blade.stats.agility,
         .range = {.range = blade.range,
                   .range_y = blade.range_y,
                   .range_z = blade.range_z,
                   .shape_bits = static_cast<std::uint8_t>(
                       blade.attack_shape |
                       (blade.attack_angle << kAttackAngleShift))}});
  }
  for (const Content::PieceResult& piece : table.pieces) {
    book.armor.push_back({.model = piece.model,
                          .category = piece.category,
                          .gem_slots = piece.gem_slots,
                          .strength = piece.stats.strength,
                          .intelligence = piece.stats.intelligence,
                          .agility = piece.stats.agility});
  }
  return book;
}

// decomp: MENUC.PRG loadSyd (src/MENU/MENUC.PRG/168.c:2666; was _loadSyd)
int LoadCombinationRecipes(Context& context, int id) {
  CombinationState& combination = context.state.combination;
  if (id != 0) {
    if (id < 1 || id > static_cast<int>(kRecipeKindCount)) {
      context.host.Refuse(std::format("recipe book {} outside 1-3", id));
      return 0;
    }
    context.host.StartRecipeLoad(static_cast<RecipeKind>(id - 1));
    combination.recipes_loading = true;
    return 0;
  }
  if (!combination.recipes_loading) {
    return 1;
  }
  const std::optional<bool> loaded = context.host.RecipeLoaded();
  if (!loaded) {
    context.host.Refuse("recipe book loading without a pending load");
    combination.recipes_loading = false;
    return 1;
  }
  if (*loaded) {
    context.host.ReleaseRecipeRequest();
    combination.recipes_loading = false;
    return 1;
  }
  return 0;
}

// decomp: MENUC.PRG setItemRow (src/MENU/MENUC.PRG/168.c:2704; was _setItemRow)
MenuRow& SetCombinationResultRow(Context& context, int item_type, int item_id) {
  MenuRow& row = context.host.SetMenuItem(
      kResultRow, item_id == 0
                      ? Menu12Entry(context, item_type + menu12::kNewBladeIndex)
                      : ItemName(context, item_id));
  row.selected = 1;
  return row;
}

// decomp: MENUC.PRG initItemRow (src/MENU/MENUC.PRG/168.c:2718; was
// _initItemRow)
MenuRow& AnimateCombinationResult(Context& context, int item_type,
                                  int item_id) {
  MenuRow& row = SetCombinationResultRow(context, item_type, item_id);
  row.state = RowState::kSlideX;
  row.target0 = static_cast<std::int16_t>(kResultRow.x);
  row.x = kOffscreenX;
  return row;
}

// decomp: MENUC.PRG setCombineBladeUi (src/MENU/MENUC.PRG/168.c:2743; was
// _setCombineBladeUi)
void PreviewBladeCombination(Context& context, int selection) {
  const int mask = BuildPreview<BladeKind>(context);
  const auto& blade = context.state.combination.blade;
  ClearBladeStats(context);
  const auto ingredient = static_cast<unsigned>(selection - 1);
  if (ingredient >= static_cast<unsigned>(kIngredientCount)) {
    if (!blade.definition.empty()) {
      ShowClassesAndAffinities(context, blade.classes, blade.affinities);
      context.host.SetDpPp(blade.durability.dp, blade.durability.max_dp,
                           blade.durability.pp, blade.durability.max_pp);
      context.host.SetPrimaryStats(blade.attributes.strength,
                                   blade.attributes.intelligence,
                                   blade.attributes.agility, 1);
      context.host.SetRangeAndRisk(blade.range.range, blade.cost, 0, 1);
      context.host.SetEquipmentSubtype(kBladeSubtype);
    }
  } else if ((mask & selection) != 0) {
    context.host.SetBladeStats(context.state.combination.blade_ids[ingredient]);
  }
}

// decomp: MENUC.PRG selectBlade (src/MENU/MENUC.PRG/168.c:2809; was
// _selectBlade)
int SelectCombinationBlade(Context& context, int slot) {
  return SelectIngredient<BladeKind>(context, slot);
}

// decomp: MENUC.PRG setBladeMenuItem (src/MENU/MENUC.PRG/168.c:2927; was
// _setBladeMenuItem)
void SetCombinationBladeRow(Context& context, MenuRow& row,
                            const Items::BladeItem& blade, ItemSelection item) {
  row.row_icon = blade.category;
  row.material = MaterialIndex(context, blade.material);
  if (!item) {
    return;
  }
  const auto& inventory = context.host.Inventory();
  const auto parent = inventory.Parent(*item);
  const auto* weapon = parent && *parent ? inventory.Weapon(**parent) : nullptr;
  if (weapon != nullptr) {
    row.outset_icon = weapon->equipped ? kEquippedOutset : kCarriedOutset;
  }
}

// decomp: MENUC.PRG combineBladeMenu (src/MENU/MENUC.PRG/168.c:2946; was
// _combineBladeMenu)
int UpdateBladeCombination(Context& context, bool initialize) {
  return UpdateCombinationMenu<BladeKind>(context, initialize);
}

// decomp: MENUC.PRG setShieldUi (src/MENU/MENUC.PRG/168.c:3324; was
// _setShieldUi)
void SetShieldBaseStats(Context& context, const Items::ShieldItem& shield) {
  context.host.ResetEquipmentStats();
  ShowArmorValues(context, shield.base, kShieldSubtype);
}

// decomp: MENUC.PRG initCombineShields (src/MENU/MENUC.PRG/168.c:3360; was
// _initCombineShields)
void PreviewShieldCombination(Context& context, int selection) {
  const int mask = BuildPreview<ShieldKind>(context);
  const auto& shield = context.state.combination.shield;
  context.host.ResetEquipmentStats();
  const auto ingredient = static_cast<unsigned>(selection - 1);
  if (ingredient >= static_cast<unsigned>(kIngredientCount)) {
    if (!shield.base.definition.empty()) {
      SetShieldBaseStats(context, shield);
    }
  } else if ((mask & selection) != 0) {
    const Items::ShieldItem* listed =
        Ingredient<ShieldKind>(context, selection);
    if (listed != nullptr) {
      SetShieldBaseStats(context, *listed);
    }
  }
}

// decomp: MENUC.PRG initUiShield (src/MENU/MENUC.PRG/168.c:3411; was
// _initUiShield)
Framework::ItemRowText SetShieldRowWithoutGems(Context& context,
                                               const Items::ShieldItem& shield,
                                               std::span<std::uint8_t> buffer) {
  Items::ShieldSpawnLoadout parts{};
  const auto read = Items::ReadInventoryArmorStats(
      parts.base, shield.base, context.host.Inventory().Items());
  if (!read) {
    context.host.Refuse(read.error());
    return {};
  }
  parts.material = parts.base.material;
  Items::ShieldLoadout bare{};
  Items::BuildShieldStatsFromParts(bare, parts);
  return Framework::FormatShieldRow(context.host.ItemRows(), bare, buffer);
}

// decomp: MENUC.PRG selectShields (src/MENU/MENUC.PRG/168.c:3428; was
// _selectShields)
int SelectCombinationShield(Context& context, int slot) {
  return SelectIngredient<ShieldKind>(context, slot);
}

// decomp: MENUC.PRG setShieldMenuItem (src/MENU/MENUC.PRG/168.c:3555; was
// _setShieldMenuItem)
void SetCombinationShieldRow(Context& context, MenuRow& row,
                             const Items::ShieldItem& shield) {
  row.row_icon = kShieldRowIcon;
  row.material = MaterialIndex(context, shield.base.material);
  row.outset_icon = shield.equipped ? 1 : 0;
}

// decomp: MENUC.PRG combineShieldMenu (src/MENU/MENUC.PRG/168.c:3568; was
// _combineShieldMenu)
int UpdateShieldCombination(Context& context, bool initialize) {
  return UpdateCombinationMenu<ShieldKind>(context, initialize);
}

// decomp: MENUC.PRG initCombineArmor (src/MENU/MENUC.PRG/168.c:3952; was
// _initCombineArmor)
void PreviewArmorCombination(Context& context, int selection) {
  const int mask = BuildPreview<ArmorKind>(context);
  const auto& armor = context.state.combination.armor;
  context.host.ResetEquipmentStats();
  const auto ingredient = static_cast<unsigned>(selection - 1);
  if (ingredient >= static_cast<unsigned>(kIngredientCount)) {
    if (!armor.definition.empty()) {
      ShowArmorValues(context, armor, kArmorSubtype);
    }
  } else if ((mask & selection) != 0) {
    context.host.SetArmorStats(context.state.combination.armor_ids[ingredient]);
  }
}

// decomp: MENUC.PRG initUiArmor (src/MENU/MENUC.PRG/168.c:4024; was
// _initUiArmor)
int SelectCombinationArmor(Context& context, int slot) {
  return SelectIngredient<ArmorKind>(context, slot);
}

// decomp: MENUC.PRG setArmorMenuItem (src/MENU/MENUC.PRG/168.c:4131; was
// _setArmorMenuItem)
void SetCombinationArmorRow(Context& context, MenuRow& row,
                            const Items::ArmorItem& armor) {
  row.row_icon = static_cast<std::uint8_t>(armor.category + kArmorRowIconBase);
  row.material = MaterialIndex(context, armor.material);
  row.outset_icon = armor.worn_limb != Items::kNotWorn ? 1 : 0;
}

// decomp: MENUC.PRG combineArmorMenu (src/MENU/MENUC.PRG/168.c:4144; was
// _combineArmorMenu)
int UpdateArmorCombination(Context& context, bool initialize) {
  return UpdateCombinationMenu<ArmorKind>(context, initialize);
}

// decomp: MENUC.PRG countItems (src/MENU/MENUC.PRG/168.c:4432; was _countItems)
int CountCombinationIngredients(Context& context, int category) {
  const auto& inventory = context.host.Inventory();
  switch (category) {
    case 0:
      return Items::Inventory::CountItems(ItemCategory::kBlade, inventory);
    case 1:
      return Items::Inventory::CountItems(ItemCategory::kShield, inventory);
    case 2:
      return static_cast<int>(
          std::ranges::count_if(inventory.State().armor, [](const auto& armor) {
            return armor.item.category != kAccessoryCategory;
          }));
    default:
      context.host.Refuse(
          std::format("combination category {} outside 0-2", category));
      return 0;
  }
}

// decomp: MENUC.PRG combineTopMenu (src/MENU/MENUC.PRG/168.c:4459; was
// _combineTopMenu)
int UpdateCombinationCategory(Context& context, bool initialize) {
  CategoryState& menu = context.state.combination.category;
  if (initialize) {
    menu.keep_cursor = true;
    context.host.FlyOutRowsAndHoistSelection(kCombineHoistRow, 1);
    menu.step = kCategoryRows;
    return 0;
  }
  switch (menu.step) {
    case kCategoryRows:
      if (context.host.RowsIdle()) {
        CreateCombinationRows(context, menu);
      }
      break;
    case kCategoryChoose:
      return ChooseCombination(context, menu);
    case kCombineReturn:
      ReturnToCategory(context, menu, kCombineSubtitleRow, menu12::kCombine);
      break;
    default:
      if (menu.step >= kCategoryRun && menu.step < kCombineReturn) {
        return RunCombination(context, menu);
      }
      break;
  }
  return 0;
}
}  // namespace VS::Menu::Setup
