// The workshop combination recipe tables (WorkshopRecipes.hpp).
#include "Content/WorkshopRecipes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Content/GameplayDomains.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
namespace fs = std::filesystem;

// Matrix entries are bytes; 0 reads as no combination.
constexpr std::int64_t kMaxLegacyId = 255;
constexpr std::int64_t kByteMax = 255;
constexpr auto kStatMin = std::numeric_limits<std::int32_t>::min();
constexpr auto kStatMax = std::numeric_limits<std::int32_t>::max();
constexpr std::int64_t kBladeCategoryMax = 9;
constexpr std::int64_t kDamageTypeMax = 3;
constexpr std::int64_t kCostTypeMax = 4;
constexpr std::int64_t kAttackShapeMax = 7;
constexpr std::int64_t kAttackAngleMax = 31;
constexpr std::int64_t kPieceCategoryMax = 5;
constexpr std::int64_t kFirstArmorCategory = 2;
constexpr std::int64_t kGemSlotsMax = 3;
constexpr std::int64_t kFirstMaterial = 1;
constexpr std::int64_t kLastMaterial = 7;

constexpr std::array kLayouts{
    WorkshopLayout{.name = "blade",
                   .source = "MENU/BLADE.SYD",
                   .pair_side = 96,
                   .first_pair_id = 0,
                   .material_entries = 2500,
                   .material_base = 3,
                   .material_count = 5,
                   .by_category = true,
                   .category_base = 0,
                   .category_count = 10,
                   .first_material_stride = 500,
                   .first_category_stride = 50,
                   .second_material_stride = 10,
                   .record_bytes = 16},
    WorkshopLayout{.name = "shield",
                   .source = "MENU/SHIELD.SYD",
                   .pair_side = 17,
                   .first_pair_id = 0,
                   .material_entries = 64,
                   .material_base = 0,
                   .material_count = 8,
                   .by_category = false,
                   .category_base = 0,
                   .category_count = 0,
                   .first_material_stride = 8,
                   .first_category_stride = 0,
                   .second_material_stride = 1,
                   .record_bytes = 8},
    WorkshopLayout{.name = "armor",
                   .source = "MENU/ARMOR.SYD",
                   .pair_side = 65,
                   .first_pair_id = 16,
                   .material_entries = 1024,
                   .material_base = 0,
                   .material_count = 8,
                   .by_category = true,
                   .category_base = 2,
                   .category_count = 4,
                   .first_material_stride = 128,
                   .first_category_stride = 32,
                   .second_material_stride = 4,
                   .record_bytes = 8},
};
static_assert(kLayouts.size() == kWorkshopKindCount);

constexpr ColumnSpec Id(std::string_view name, std::string_view description) {
  return {.name = name,
          .type = ColumnType::kId,
          .minimum = 0,
          .maximum = 0,
          .references = {},
          .description = description};
}

constexpr ColumnSpec Integer(std::string_view name, std::int64_t minimum,
                             std::int64_t maximum, std::string_view description,
                             bool optional = false) {
  return {.name = name,
          .type = ColumnType::kInteger,
          .minimum = minimum,
          .maximum = maximum,
          .references = {},
          .description = description,
          .optional = optional};
}

constexpr ColumnSpec Reference(std::string_view name, std::string_view table,
                               std::string_view description) {
  return {.name = name,
          .type = ColumnType::kReference,
          .minimum = 0,
          .maximum = 0,
          .references = table,
          .description = description};
}

constexpr ColumnSpec Enumeration(std::string_view name, std::int64_t minimum,
                                 std::int64_t maximum,
                                 std::span<const EnumValue> values,
                                 std::string_view description) {
  return {.name = name,
          .type = ColumnType::kEnum,
          .minimum = minimum,
          .maximum = maximum,
          .references = {},
          .description = description,
          .enumeration = values};
}

constexpr std::string_view kBladeResults = "combination-blade-results";
constexpr std::string_view kShieldResults = "combination-shield-results";
constexpr std::string_view kArmorResults = "combination-armor-results";

constexpr std::string_view kIdText{
    "Shared item definition ID; pairs name it.",
};
constexpr std::string_view kLegacyIdText{
    "Original record alias. Leave empty for a native-only result. "
    "Offline SYD export requires contiguous byte-sized ids.",
};
constexpr std::string_view kImportModelText{
    "Original model byte for SYD export. Leave empty for a native-only "
    "result; the item definition selects the model.",
};
constexpr std::string_view kStrengthText{
    "Base strength, before the material's bonus.",
};
constexpr std::string_view kIntelligenceText{
    "Base intelligence, before the material's bonus.",
};
constexpr std::string_view kAgilityText{
    "Base agility, before the material's bonus.",
};
enum BladeColumn : std::uint8_t {
  kBladeId,
  kBladeLegacyId,
  kBladeModel,
  kBladeCategory,
  kBladeDamageType,
  kBladeCostType,
  kBladeCost,
  kBladeRecoveryDelay,
  kBladeStrength,
  kBladeIntelligence,
  kBladeAgility,
  kBladeRange,
  kBladeRangeY,
  kBladeRangeZ,
  kBladeAttackShape,
  kBladeAttackAngle,
};

// The equipped blade's extents and angle replace a base attack's (range_x
// 255), and the wielder's reach is added; nothing reads the stored shape.
// decomp: vs_battle_equipWeapon (src/BATTLE/BATTLE.PRG/146C.c:1035)
// decomp: func_80071F68 (src/BATTLE/BATTLE.PRG/146C.c:3898)
constexpr std::array kBladeResultColumns{
    Id("id", kIdText),
    Integer("legacy_id", 0, UINT32_MAX, kLegacyIdText, true),
    Integer("model", 0, kByteMax, kImportModelText, true),
    Enumeration("category", 0, kBladeCategoryMax, kBladeCategories,
                "The blade category; material rules use the same domain."),
    Enumeration("damage_type", 0, kDamageTypeMax, kDamageTypes,
                "The attack's damage type."),
    Enumeration("cost_type", 0, kCostTypeMax, kCostResources,
                "The base attack's resource cost; none requires zero cost."),
    Integer("cost", 0, kByteMax, "How much each attack costs."),
    Integer("recovery_delay", 0, UINT16_MAX,
            "The native recovery delay: after an action that takes "
            "the weapon's delay, the wielder waits (this + its recovery "
            "bonus) * 256 / 35 battle updates to act again."),
    Integer("strength", kStatMin, kStatMax, kStrengthText),
    Integer("intelligence", kStatMin, kStatMax, kIntelligenceText),
    Integer("agility", kStatMin, kStatMax, kAgilityText),
    Integer("range", 0, kByteMax,
            "The attack's horizontal x extent, 32 world units a step; the "
            "wielder's reach is added to it and to the other two extents."),
    Integer("range_y", 0, kByteMax,
            "The attack's vertical extent, 32 world units a step (the "
            "vertical radius of the base attacks' ellipsoid)."),
    Integer("range_z", 0, kByteMax,
            "The attack's horizontal z extent, 32 world units a step."),
    Enumeration("attack_shape", 0, kAttackShapeMax, kVolumeShapes,
                "The shape byte's low three bits, kept with the blade but "
                "unread: an attack keeps the action's range_shape."),
    Integer("attack_angle", 0, kAttackAngleMax,
            "The attack volume's pitch (the shape byte's high five bits), in "
            "11.25-degree steps (1/32 turn)."),
};
static_assert(kBladeResultColumns.size() == kBladeAttackAngle + 1);

enum PieceColumn : std::uint8_t {
  kPieceId,
  kPieceLegacyId,
  kPieceModel,
  kPieceCategory,
  kPieceGemSlots,
  kPieceStrength,
  kPieceIntelligence,
  kPieceAgility,
};

constexpr std::array kPieceResultColumns{
    Id("id", kIdText),
    Integer("legacy_id", 0, UINT32_MAX, kLegacyIdText, true),
    Integer("model", 0, kByteMax, kImportModelText, true),
    Enumeration("category", 0, kPieceCategoryMax, kArmorCategories,
                "The item category: shield results use shield, armor results "
                "the armor pieces (the armor material rules match helm to "
                "glove); none is the empty result."),
    Integer("gem_slots", 0, kGemSlotsMax,
            "How many gems a combined shield holds. Armor pieces hold none; "
            "the armor book's copies of the shield records (legacy ids "
            "1-16) also keep 0, as no armor pair makes them."),
    Integer("strength", kStatMin, kStatMax, kStrengthText),
    Integer("intelligence", kStatMin, kStatMax, kIntelligenceText),
    Integer("agility", kStatMin, kStatMax, kAgilityText),
};
static_assert(kPieceResultColumns.size() == kPieceAgility + 1);

enum PairColumn : std::uint8_t {
  kPairFirst,
  kPairSecond,
  kPairResult,
  kPairColumnCount
};

constexpr std::string_view kFirstText = "The first ingredient's result id.";
constexpr std::string_view kSecondText = "The second ingredient's result id.";
constexpr std::string_view kResultText = "The result the two make.";

constexpr std::array kBladePairColumns{
    Reference("first", kBladeResults, kFirstText),
    Reference("second", kBladeResults, kSecondText),
    Reference("result", kBladeResults, kResultText),
};
constexpr std::array kShieldPairColumns{
    Reference("first", kShieldResults, kFirstText),
    Reference("second", kShieldResults, kSecondText),
    Reference("result", kShieldResults, kResultText),
};
constexpr std::array kArmorPairColumns{
    Reference("first", kArmorResults, kFirstText),
    Reference("second", kArmorResults, kSecondText),
    Reference("result", kArmorResults, kResultText),
};

enum MaterialColumn : std::uint8_t {
  kFirstMaterialColumn,
  kFirstCategoryColumn,
  kSecondMaterialColumn,
  kSecondCategoryColumn,
  kMaterialColumn,
};

constexpr std::string_view kFirstMaterialText{
    "The first ingredient's registered material identity.",
};
constexpr std::string_view kSecondMaterialText{
    "The second ingredient's material.",
};
constexpr std::string_view kFirstCategoryText{
    "The first ingredient's category.",
};
constexpr std::string_view kSecondCategoryText{
    "The second ingredient's category.",
};
constexpr std::string_view kMaterialText = "The combined item's material.";

constexpr std::array kBladeMaterialColumns{
    Reference("first_material", "materials", kFirstMaterialText),
    Enumeration("first_category", 0, kBladeCategoryMax, kBladeCategories,
                kFirstCategoryText),
    Reference("second_material", "materials", kSecondMaterialText),
    Enumeration("second_category", 0, kBladeCategoryMax, kBladeCategories,
                kSecondCategoryText),
    Reference("material", "materials", kMaterialText),
};
constexpr std::array kShieldMaterialColumns{
    Reference("first_material", "materials", kFirstMaterialText),
    Reference("second_material", "materials", kSecondMaterialText),
    Reference("material", "materials", kMaterialText),
};
constexpr std::array kArmorMaterialColumns{
    Reference("first_material", "materials", kFirstMaterialText),
    Enumeration("first_category", kFirstArmorCategory, kPieceCategoryMax,
                kArmorCategories, kFirstCategoryText),
    Reference("second_material", "materials", kSecondMaterialText),
    Enumeration("second_category", kFirstArmorCategory, kPieceCategoryMax,
                kArmorCategories, kSecondCategoryText),
    Reference("material", "materials", kMaterialText),
};

constexpr std::array<std::string_view, 1> kResultKey{"id"};
constexpr std::array<std::string_view, 2> kPairKey{"first", "second"};
constexpr std::array<std::string_view, 4> kCategoryMaterialKey{
    "first_material",
    "first_category",
    "second_material",
    "second_category",
};
constexpr std::array<std::string_view, 2> kMaterialKey{
    "first_material",
    "second_material",
};

constexpr std::string_view kResultsText{
    "Workshop combination results: the item each combination makes.",
};
constexpr std::string_view kPairsText{
    "Workshop combinations: the result two ingredients make. Pairs not "
    "listed do not combine.",
};
constexpr std::string_view kMaterialsText{
    "Workshop combinations: the material two ingredients' materials give. "
    "Pairs not listed give no material.",
};

using KindSpecs = std::array<TableSpec, kWorkshopTablePartCount>;
constexpr std::array<KindSpecs, kWorkshopKindCount> kSpecs{{
    {{
        {.name = kBladeResults,
         .description = kResultsText,
         .columns = kBladeResultColumns,
         .key = kResultKey,
         .legacy_alias_prefix = kLayouts[0].name},
        {.name = "combination-blade-pairs",
         .description = kPairsText,
         .columns = kBladePairColumns,
         .key = kPairKey},
        {.name = "combination-blade-materials",
         .description = kMaterialsText,
         .columns = kBladeMaterialColumns,
         .key = kCategoryMaterialKey},
    }},
    {{
        {.name = kShieldResults,
         .description = kResultsText,
         .columns = kPieceResultColumns,
         .key = kResultKey,
         .legacy_alias_prefix = kLayouts[1].name},
        {.name = "combination-shield-pairs",
         .description = kPairsText,
         .columns = kShieldPairColumns,
         .key = kPairKey},
        {.name = "combination-shield-materials",
         .description = kMaterialsText,
         .columns = kShieldMaterialColumns,
         .key = kMaterialKey},
    }},
    {{
        {.name = kArmorResults,
         .description = kResultsText,
         .columns = kPieceResultColumns,
         .key = kResultKey,
         .legacy_alias_prefix = kLayouts[2].name},
        {.name = "combination-armor-pairs",
         .description = kPairsText,
         .columns = kArmorPairColumns,
         .key = kPairKey},
        {.name = "combination-armor-materials",
         .description = kMaterialsText,
         .columns = kArmorMaterialColumns,
         .key = kCategoryMaterialKey},
    }},
}};

std::size_t IndexOf(WorkshopKind kind) {
  return static_cast<std::size_t>(kind);
}
std::size_t IndexOf(WorkshopTablePart part) {
  return static_cast<std::size_t>(part);
}

template <typename Value>
std::string Text(Value value) {
  return std::to_string(static_cast<int>(value));
}

std::vector<std::string> RowOf(const BladeResult& blade) {
  return {blade.id,
          blade.legacy_id ? std::to_string(*blade.legacy_id) : "",
          blade.legacy_id || blade.model != 0 ? Text(blade.model) : "",
          Text(blade.category),
          Text(blade.damage_type),
          Text(blade.cost_type),
          Text(blade.cost),
          Text(blade.recovery_delay),
          Text(blade.stats.strength),
          Text(blade.stats.intelligence),
          Text(blade.stats.agility),
          Text(blade.range),
          Text(blade.range_y),
          Text(blade.range_z),
          Text(blade.attack_shape),
          Text(blade.attack_angle)};
}

std::vector<std::string> RowOf(const PieceResult& piece) {
  return {piece.id,
          piece.legacy_id ? std::to_string(*piece.legacy_id) : "",
          piece.legacy_id || piece.model != 0 ? Text(piece.model) : "",
          Text(piece.category),
          Text(piece.gem_slots),
          Text(piece.stats.strength),
          Text(piece.stats.intelligence),
          Text(piece.stats.agility)};
}

std::vector<std::string> RowOf(const MaterialRule& rule, bool by_category) {
  if (!by_category) {
    return {rule.first_material, rule.second_material, rule.material};
  }
  return {rule.first_material, Text(rule.first_category), rule.second_material,
          Text(rule.second_category), rule.material};
}

std::uint8_t Byte(const TableRow& row, std::size_t column) {
  return static_cast<std::uint8_t>(row.values[column]);
}

std::int32_t Signed(const TableRow& row, std::size_t column) {
  return static_cast<std::int32_t>(row.values[column]);
}

std::optional<std::uint32_t> ImportAlias(const TableRow& row,
                                         std::size_t column) {
  if (row.cells[column].empty()) return std::nullopt;
  return static_cast<std::uint32_t>(row.values[column]);
}

BladeResult BladeOf(const TableRow& row) {
  return {.id = row.cells[kBladeId],
          .legacy_id = ImportAlias(row, kBladeLegacyId),
          .model = Byte(row, kBladeModel),
          .category = Byte(row, kBladeCategory),
          .damage_type = Byte(row, kBladeDamageType),
          .cost_type = Byte(row, kBladeCostType),
          .cost = Byte(row, kBladeCost),
          .recovery_delay =
              static_cast<std::uint16_t>(row.values[kBladeRecoveryDelay]),
          .stats = {.strength = Signed(row, kBladeStrength),
                    .intelligence = Signed(row, kBladeIntelligence),
                    .agility = Signed(row, kBladeAgility)},
          .range = Byte(row, kBladeRange),
          .range_y = Byte(row, kBladeRangeY),
          .range_z = Byte(row, kBladeRangeZ),
          .attack_shape = Byte(row, kBladeAttackShape),
          .attack_angle = Byte(row, kBladeAttackAngle)};
}

PieceResult PieceOf(const TableRow& row) {
  return {.id = row.cells[kPieceId],
          .legacy_id = ImportAlias(row, kPieceLegacyId),
          .model = Byte(row, kPieceModel),
          .category = Byte(row, kPieceCategory),
          .gem_slots = Byte(row, kPieceGemSlots),
          .stats = {.strength = Signed(row, kPieceStrength),
                    .intelligence = Signed(row, kPieceIntelligence),
                    .agility = Signed(row, kPieceAgility)}};
}

std::expected<MaterialRule, std::string> RuleOf(const TableRow& row,
                                                const TableSpec& spec,
                                                bool by_category) {
  for (std::size_t column = 0; column < spec.columns.size(); ++column) {
    if (spec.columns[column].references == "materials" &&
        !row.cells[column].starts_with("material.")) {
      return std::unexpected(CellError(row.source, row.line,
                                       spec.columns[column].name,
                                       "expected a material ID; upgrade legacy "
                                       "aliases with VS.Extract authoring"));
    }
  }
  if (!by_category) {
    return MaterialRule{.first_material = row.cells[0],
                        .first_category = 0,
                        .second_material = row.cells[1],
                        .second_category = 0,
                        .material = row.cells[2]};
  }
  return MaterialRule{.first_material = row.cells[kFirstMaterialColumn],
                      .first_category = Byte(row, kFirstCategoryColumn),
                      .second_material = row.cells[kSecondMaterialColumn],
                      .second_category = Byte(row, kSecondCategoryColumn),
                      .material = row.cells[kMaterialColumn]};
}

// Offline result record numbers, never native lookup indices.
using ResultIds = std::unordered_map<std::string, std::uint32_t>;
using ResultRows = std::unordered_map<std::string, std::size_t>;

std::expected<ResultRows, std::string> ResultRowsOf(
    const WorkshopLayout& layout, const std::vector<TableRow>& rows,
    std::size_t legacy_column, std::string_view file) {
  ResultRows ids;
  std::unordered_map<std::uint32_t, std::size_t> lines;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const TableRow& row = rows[index];
    ids.emplace(row.cells[0], index);
    if (row.cells[legacy_column].empty()) continue;
    const auto legacy = static_cast<std::uint32_t>(row.values[legacy_column]);
    const auto [found, added] = lines.emplace(legacy, row.line);
    if (!added) {
      return std::unexpected(CellError(
          file, row.line, "legacy_id",
          std::format("{} repeats line {}'s", legacy, found->second)));
    }
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    if (rows[index].cells[legacy_column].empty()) continue;
    const auto legacy =
        static_cast<std::uint32_t>(rows[index].values[legacy_column]);
    const std::string alias = LegacyWorkshopResultId(layout, legacy);
    const auto [found, added] = ids.emplace(alias, index);
    if (!added && found->second != index) {
      return std::unexpected(
          std::format("{}: legacy alias '{}' conflicts with another result id",
                      file, alias));
    }
  }
  return ids;
}

std::expected<std::size_t, std::string> Resolve(const ResultRows& ids,
                                                const TableSpec& spec,
                                                const TableRow& row,
                                                std::size_t column,
                                                std::string_view file) {
  if (!row.source.empty()) file = row.source;
  const std::string& id = row.cells[column];
  const auto found = ids.find(id);
  if (found == ids.end()) {
    return std::unexpected(
        CellError(file, row.line, spec.columns[column].name,
                  std::format("'{}' names no row of {}", id,
                              spec.columns[column].references)));
  }
  return found->second;
}

// Why `legacy` cannot be an ingredient of `layout`'s pair matrix, if it
// cannot.
std::optional<std::string> IngredientProblem(const WorkshopLayout& layout,
                                             std::string_view id,
                                             std::uint32_t legacy) {
  if (legacy >= layout.first_pair_id &&
      legacy - layout.first_pair_id < layout.pair_side) {
    return std::nullopt;
  }
  return std::format(
      "'{}' (legacy_id {}) is outside the ingredients' legacy ids {}..{}", id,
      legacy, layout.first_pair_id,
      layout.first_pair_id + layout.pair_side - 1);
}

std::expected<std::vector<WorkshopPair>, std::string> PairsOf(
    const TableSpec& spec, const std::vector<TableRow>& rows,
    const ResultRows& ids, const std::vector<TableRow>& results,
    std::string_view file) {
  std::vector<WorkshopPair> pairs;
  pairs.reserve(rows.size());
  std::set<std::pair<std::size_t, std::size_t>> ingredients;
  for (const TableRow& row : rows) {
    std::array<std::size_t, kPairColumnCount> resolved{};
    for (const std::size_t column : {kPairFirst, kPairSecond, kPairResult}) {
      auto result = Resolve(ids, spec, row, column, file);
      if (!result) return std::unexpected(result.error());
      resolved.at(column) = *result;
    }
    if (!ingredients.emplace(resolved[kPairFirst], resolved[kPairSecond])
             .second) {
      return std::unexpected(
          CellError(file, row.line, "first",
                    "duplicate ingredients after legacy alias resolution"));
    }
    pairs.push_back({.first = results.at(resolved[kPairFirst]).cells.at(0),
                     .second = results.at(resolved[kPairSecond]).cells.at(0),
                     .result = results.at(resolved[kPairResult]).cells.at(0)});
  }
  return pairs;
}

std::expected<std::string, std::string> ReadText(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return std::unexpected(
        std::format("cannot open {}", Platform::PathText(path)));
  }
  std::string text{std::istreambuf_iterator<char>(input),
                   std::istreambuf_iterator<char>()};
  if (input.bad()) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  return text;
}

// The legacy ids `table`'s results hold, which must run from 0 in order.
std::expected<ResultIds, std::string> DenseIds(
    const WorkshopRecipeTable& table) {
  ResultIds ids;
  const auto add =
      [&ids](const std::string& id, std::optional<std::uint32_t> alias,
             std::size_t index) -> std::expected<void, std::string> {
    if (!alias) {
      return std::unexpected(
          std::format("result {} has no legacy_id for SYD export", id));
    }
    const auto legacy = *alias;
    if (legacy != index) {
      return std::unexpected(std::format(
          "result {} has legacy_id {} at index {}; results run from 0 in "
          "order",
          id, legacy, index));
    }
    if (legacy > kMaxLegacyId || !ids.emplace(id, legacy).second) {
      return std::unexpected(std::format(
          "result {} repeats an id or exceeds legacy id {}", id, kMaxLegacyId));
    }
    return {};
  };
  for (std::size_t index = 0; index < table.blades.size(); ++index) {
    const BladeResult& blade = table.blades[index];
    if (auto added = add(blade.id, blade.legacy_id, index); !added) {
      return std::unexpected(added.error());
    }
  }
  for (std::size_t index = 0; index < table.pieces.size(); ++index) {
    const PieceResult& piece = table.pieces[index];
    if (auto added = add(piece.id, piece.legacy_id, index); !added) {
      return std::unexpected(added.error());
    }
  }
  return ids;
}

std::expected<std::uint32_t, std::string> DenseResolve(const ResultIds& ids,
                                                       const std::string& id) {
  const auto found = ids.find(id);
  if (found == ids.end()) {
    return std::unexpected(std::format("pair names no result '{}'", id));
  }
  return found->second;
}

std::expected<std::vector<std::uint8_t>, std::string> DenseResults(
    const WorkshopRecipeTable& table, const ResultIds& ids) {
  const WorkshopLayout& layout = LayoutOf(table.kind);
  std::vector<std::uint8_t> results(layout.pair_side * layout.pair_side);
  for (const WorkshopPair& pair : table.pairs) {
    auto first = DenseResolve(ids, pair.first);
    if (!first) return std::unexpected(first.error());
    auto second = DenseResolve(ids, pair.second);
    if (!second) return std::unexpected(second.error());
    auto result = DenseResolve(ids, pair.result);
    if (!result) return std::unexpected(result.error());
    for (const auto& [id, legacy] :
         {std::pair{&pair.first, *first}, std::pair{&pair.second, *second}}) {
      if (auto problem = IngredientProblem(layout, *id, legacy)) {
        return std::unexpected(*problem);
      }
    }
    const std::size_t index =
        ((*first - layout.first_pair_id) * layout.pair_side) +
        (*second - layout.first_pair_id);
    if (*result == 0 || results[index] != 0) {
      return std::unexpected(
          std::format("pair ({}, {}) repeats or makes legacy id 0", pair.first,
                      pair.second));
    }
    results[index] = static_cast<std::uint8_t>(*result);
  }
  return results;
}

bool InRange(std::uint8_t value, std::uint8_t base, std::uint8_t count) {
  return value >= base && value - base < count;
}

std::expected<std::uint8_t, std::string> LegacyMaterial(
    std::string_view material) {
  const auto found = std::ranges::find(kMaterialIds, material);
  if (found == kMaterialIds.end()) {
    return std::unexpected(std::format(
        "material '{}' has no legacy SYD representation", material));
  }
  return static_cast<std::uint8_t>(found - kMaterialIds.begin());
}

std::expected<std::vector<std::uint8_t>, std::string> DenseMaterials(
    const WorkshopRecipeTable& table) {
  const WorkshopLayout& layout = LayoutOf(table.kind);
  std::vector<std::uint8_t> materials(layout.material_entries);
  for (const MaterialRule& rule : table.materials) {
    const auto index = MaterialIndex(layout, rule);
    if (!index) return std::unexpected(index.error());
    const auto material = LegacyMaterial(rule.material);
    if (!material) return std::unexpected(material.error());
    if (*material < kFirstMaterial || *material > kLastMaterial ||
        materials[*index] != 0) {
      return std::unexpected(std::format(
          "material rule ({}, {}, {}, {}) is out of range or repeats",
          rule.first_material, rule.first_category, rule.second_material,
          rule.second_category));
    }
    materials[*index] = *material;
  }
  return materials;
}

std::expected<void, std::string> CheckMaterialReferences(
    const WorkshopRecipeTable& table, std::span<const std::string> identities) {
  for (const MaterialRule& rule : table.materials) {
    for (const auto* id :
         {&rule.first_material, &rule.second_material, &rule.material}) {
      if (std::ranges::find(identities, *id) == identities.end()) {
        return std::unexpected(std::format(
            "{}: unknown material reference '{}'",
            WorkshopTablePath(table.kind, WorkshopTablePart::kMaterials), *id));
      }
    }
  }
  return {};
}

std::expected<std::vector<std::string>, std::string> MaterialIdentitiesAt(
    const fs::path& root) {
  const fs::path path = root / Platform::Utf8Path(kMaterialTablePath);
  std::error_code error;
  const bool present = fs::is_regular_file(path, error);
  if (error && error != std::errc::no_such_file_or_directory) {
    return std::unexpected(
        std::format("{}: {}", Platform::PathText(path), error.message()));
  }
  if (!present) return OriginalWorkshopMaterialIdentities().ids;
  const auto text = ReadText(path);
  if (!text) return std::unexpected(text.error());
  const auto materials = ParseMaterials(*text);
  if (!materials) return std::unexpected(materials.error());
  std::vector<std::string> identities;
  for (const auto& material : *materials) identities.push_back(material.id);
  return identities;
}

}  // namespace

const WorkshopLayout& LayoutOf(WorkshopKind kind) {
  return kLayouts.at(IndexOf(kind));
}

const TableSpec& WorkshopTableSpec(WorkshopKind kind, WorkshopTablePart part) {
  return kSpecs.at(IndexOf(kind)).at(IndexOf(part));
}

std::string LegacyWorkshopResultId(const WorkshopLayout& layout,
                                   std::size_t legacy_id) {
  return std::format("{}-{:03}", layout.name, legacy_id);
}

std::string WorkshopTablePath(WorkshopKind kind, WorkshopTablePart part) {
  return std::format("{}/{}{}", kWorkshopTableDirectory,
                     WorkshopTableSpec(kind, part).name, kCsvSuffix);
}

std::string WorkshopSchemaPath(WorkshopKind kind, WorkshopTablePart part) {
  return std::format("{}/{}{}", kWorkshopTableDirectory,
                     WorkshopTableSpec(kind, part).name, kTableSchemaSuffix);
}

WorkshopTexts FormatWorkshopTables(const WorkshopRecipeTable& table) {
  const WorkshopLayout& layout = LayoutOf(table.kind);
  std::vector<std::vector<std::string>> results;
  for (const BladeResult& blade : table.blades) results.push_back(RowOf(blade));
  for (const PieceResult& piece : table.pieces) results.push_back(RowOf(piece));
  std::vector<std::vector<std::string>> pairs;
  pairs.reserve(table.pairs.size());
  for (const WorkshopPair& pair : table.pairs) {
    pairs.push_back({pair.first, pair.second, pair.result});
  }
  std::vector<std::vector<std::string>> materials;
  materials.reserve(table.materials.size());
  for (const MaterialRule& rule : table.materials) {
    materials.push_back(RowOf(rule, layout.by_category));
  }
  return {
      FormatTable(WorkshopTableSpec(table.kind, WorkshopTablePart::kResults),
                  results),
      FormatTable(WorkshopTableSpec(table.kind, WorkshopTablePart::kPairs),
                  pairs),
      FormatTable(WorkshopTableSpec(table.kind, WorkshopTablePart::kMaterials),
                  materials)};
}

namespace {
std::expected<WorkshopRecipeTable, std::string> ParseWorkshopRows(
    WorkshopKind kind,
    std::array<std::vector<TableRow>, kWorkshopTablePartCount> rows) {
  const WorkshopLayout& layout = LayoutOf(kind);
  std::vector<TableRow>& results = rows[IndexOf(WorkshopTablePart::kResults)];
  const std::size_t legacy_column = kind == WorkshopKind::kBlade
                                        ? std::size_t{kBladeLegacyId}
                                        : std::size_t{kPieceLegacyId};
  const std::size_t model_column = kind == WorkshopKind::kBlade
                                       ? std::size_t{kBladeModel}
                                       : std::size_t{kPieceModel};
  std::ranges::stable_sort(results, {}, [legacy_column](const TableRow& row) {
    return std::pair{row.cells[legacy_column].empty(),
                     row.values[legacy_column]};
  });
  auto ids = ResultRowsOf(layout, results, legacy_column,
                          WorkshopTablePath(kind, WorkshopTablePart::kResults));
  if (!ids) return std::unexpected(ids.error());
  WorkshopRecipeTable table{};
  table.kind = kind;
  for (const TableRow& row : results) {
    if (row.cells[legacy_column].empty() != row.cells[model_column].empty()) {
      return std::unexpected(CellError(row.source, row.line, "model",
                                       "supply both legacy_id and model for "
                                       "imports, neither for native results"));
    }
    if (kind == WorkshopKind::kBlade) {
      auto blade = BladeOf(row);
      if (blade.cost_type == 0 && blade.cost != 0) {
        return std::unexpected(CellError(row.source, row.line, "cost",
                                         "none cost_type requires zero cost"));
      }
      table.blades.push_back(std::move(blade));
    } else {
      table.pieces.push_back(PieceOf(row));
    }
  }
  auto pairs = PairsOf(WorkshopTableSpec(kind, WorkshopTablePart::kPairs),
                       rows[IndexOf(WorkshopTablePart::kPairs)], *ids, results,
                       WorkshopTablePath(kind, WorkshopTablePart::kPairs));
  if (!pairs) return std::unexpected(pairs.error());
  table.pairs = std::move(*pairs);
  for (const TableRow& row : rows[IndexOf(WorkshopTablePart::kMaterials)]) {
    auto rule =
        RuleOf(row, WorkshopTableSpec(kind, WorkshopTablePart::kMaterials),
               layout.by_category);
    if (!rule) return std::unexpected(rule.error());
    table.materials.push_back(std::move(*rule));
  }
  return table;
}
}  // namespace

std::expected<WorkshopRecipeTable, std::string> ParseWorkshopTables(
    WorkshopKind kind, const WorkshopTexts& texts) {
  std::array<std::vector<TableRow>, kWorkshopTablePartCount> rows;
  for (const WorkshopTablePart part : kWorkshopTableParts) {
    auto read =
        ReadTable(WorkshopTableSpec(kind, part), texts.at(IndexOf(part)),
                  WorkshopTablePath(kind, part));
    if (!read) return std::unexpected(read.error());
    rows.at(IndexOf(part)) = std::move(*read);
  }
  return ParseWorkshopRows(kind, std::move(rows));
}

std::expected<WorkshopRecipeTable, std::string> CheckWorkshopRecipeTable(
    const WorkshopRecipeTable& table) {
  if (static_cast<std::size_t>(table.kind) >= kWorkshopKindCount) {
    return std::unexpected("unknown workshop recipe kind");
  }
  const bool blades = table.kind == WorkshopKind::kBlade;
  if ((blades && !table.pieces.empty()) || (!blades && !table.blades.empty())) {
    return std::unexpected(std::format("{} tables hold another kind's results",
                                       LayoutOf(table.kind).name));
  }
  if (table.kind == WorkshopKind::kShield &&
      std::ranges::any_of(table.materials, [](const MaterialRule& rule) {
        return rule.first_category != 0 || rule.second_category != 0;
      })) {
    return std::unexpected("shield material rules do not have categories");
  }
  return ParseWorkshopTables(table.kind, FormatWorkshopTables(table));
}

CatalogIdentitySource OriginalWorkshopMaterialIdentities() {
  CatalogIdentitySource source{.table = "materials", .ids = {}};
  for (const auto id : kMaterialIds) source.ids.emplace_back(id);
  return source;
}

std::expected<std::size_t, std::string> MaterialIndex(
    const WorkshopLayout& layout, const MaterialRule& rule) {
  const auto first = LegacyMaterial(rule.first_material);
  if (!first) return std::unexpected(first.error());
  const auto second = LegacyMaterial(rule.second_material);
  if (!second) return std::unexpected(second.error());
  if (!InRange(*first, layout.material_base, layout.material_count) ||
      !InRange(*second, layout.material_base, layout.material_count) ||
      (layout.by_category
           ? !InRange(rule.first_category, layout.category_base,
                      layout.category_count) ||
                 !InRange(rule.second_category, layout.category_base,
                          layout.category_count)
           : rule.first_category != 0 || rule.second_category != 0)) {
    return std::unexpected(std::format(
        "material rule ({}, {}, {}, {}) is outside the legacy SYD layout",
        rule.first_material, rule.first_category, rule.second_material,
        rule.second_category));
  }
  std::size_t index =
      (static_cast<std::size_t>(*first - layout.material_base) *
       layout.first_material_stride) +
      (static_cast<std::size_t>(*second - layout.material_base) *
       layout.second_material_stride);
  if (layout.by_category) {
    index +=
        (static_cast<std::size_t>(rule.first_category - layout.category_base) *
         layout.first_category_stride) +
        static_cast<std::size_t>(rule.second_category - layout.category_base);
  }
  return index;
}

std::expected<WorkshopMatrices, std::string> DenseWorkshopTables(
    const WorkshopRecipeTable& table) {
  const bool blades = table.kind == WorkshopKind::kBlade;
  if ((blades && !table.pieces.empty()) || (!blades && !table.blades.empty())) {
    return std::unexpected(std::format("{} tables hold another kind's results",
                                       LayoutOf(table.kind).name));
  }
  auto ids = DenseIds(table);
  if (!ids) return std::unexpected(ids.error());
  auto results = DenseResults(table, *ids);
  if (!results) return std::unexpected(results.error());
  auto materials = DenseMaterials(table);
  if (!materials) return std::unexpected(materials.error());
  return WorkshopMatrices{.results = std::move(*results),
                          .materials = std::move(*materials)};
}

std::expected<void, std::string> CheckSharedWorkshopResults(
    const WorkshopRecipeCatalog& catalog) {
  std::unordered_map<std::string, const PieceResult*> definitions;
  for (const auto& table : catalog.tables) {
    for (const auto& piece : table.pieces) {
      const auto [found, added] = definitions.emplace(piece.id, &piece);
      if (!added && (found->second->category != piece.category ||
                     found->second->stats != piece.stats)) {
        return std::unexpected(std::format(
            "shared result '{}' differs between recipe tables; reconcile "
            "the definition or assign an explicit variant id",
            piece.id));
      }
    }
  }
  return {};
}

std::expected<void, std::string> CheckWorkshopItem(const ItemCatalog& items,
                                                   std::string_view id,
                                                   WorkshopKind kind) {
  const auto ref = items.Find(id);
  const auto* item = ref ? items.Get(*ref) : nullptr;
  if (!item) {
    return std::unexpected(
        std::format("workshop item '{}' has no native item definition", id));
  }
  const bool matches =
      kind == WorkshopKind::kBlade ? item->kind == ItemKind::kBlade
      : kind == WorkshopKind::kShield
          ? item->kind == ItemKind::kShield
          : item->kind >= ItemKind::kHelm && item->kind <= ItemKind::kGlove;
  if (!matches) {
    return std::unexpected(
        std::format("workshop item '{}' has the wrong kind", id));
  }
  return {};
}

std::expected<void, std::string> CheckWorkshopItems(
    const WorkshopRecipeCatalog& recipes, const ItemCatalog& items) {
  for (const auto& table : recipes.tables) {
    const auto empty = std::format("{}.none", LayoutOf(table.kind).name);
    if (items.Find(empty)) {
      return std::unexpected(
          std::format("workshop empty result '{}' cannot be an item", empty));
    }
    for (const auto& result : table.blades) {
      if (result.id == empty && result.legacy_id == 0 && result.category == 0)
        continue;
      if (auto bound = CheckWorkshopItem(items, result.id, table.kind);
          !bound) {
        return bound;
      }
    }
    for (const auto& result : table.pieces) {
      if (result.id == empty && result.legacy_id == 0 && result.category == 0)
        continue;
      const auto ref = items.Find(result.id);
      const auto* item = ref ? items.Get(*ref) : nullptr;
      if (!item || result.category == 0 ||
          result.category >= kArmorCategories.size() ||
          ItemKindName(item->kind) != kArmorCategories[result.category].name ||
          (table.kind == WorkshopKind::kShield &&
           item->kind != ItemKind::kShield)) {
        return std::unexpected(std::format(
            "workshop result '{}' has no matching item for category {}",
            result.id, result.category));
      }
    }
    for (const auto& pair : table.pairs) {
      for (const auto* id : {&pair.first, &pair.second, &pair.result}) {
        if (auto bound = CheckWorkshopItem(items, *id, table.kind); !bound) {
          return bound;
        }
      }
    }
  }
  return {};
}

std::expected<WorkshopRecipeCatalog, std::string> LoadWorkshopRecipes(
    const fs::path& root) {
  auto materials = MaterialIdentitiesAt(root);
  if (!materials) return std::unexpected(materials.error());
  WorkshopRecipeCatalog catalog;
  for (const WorkshopKind kind : kWorkshopKinds) {
    WorkshopTexts texts;
    for (const WorkshopTablePart part : kWorkshopTableParts) {
      auto text =
          ReadText(root / Platform::Utf8Path(WorkshopTablePath(kind, part)));
      if (!text) return std::unexpected(text.error());
      texts.at(IndexOf(part)) = std::move(*text);
    }
    auto table = ParseWorkshopTables(kind, texts);
    if (!table) return std::unexpected(table.error());
    if (auto checked = CheckMaterialReferences(*table, *materials); !checked) {
      return std::unexpected(checked.error());
    }
    catalog.tables.at(IndexOf(kind)) = std::move(*table);
  }
  if (auto shared = CheckSharedWorkshopResults(catalog); !shared) {
    return std::unexpected(shared.error());
  }
  return catalog;
}

std::vector<CatalogTableSource> WorkshopCatalogSources() {
  std::vector<CatalogTableSource> sources;
  for (const auto kind : kWorkshopKinds) {
    for (const auto part : kWorkshopTableParts) {
      sources.push_back({WorkshopTableSpec(kind, part),
                         Platform::Utf8Path(WorkshopTablePath(kind, part))});
    }
  }
  return sources;
}

std::expected<WorkshopRecipeCatalog, std::string> LoadWorkshopRecipes(
    const CatalogDatabase& database) {
  static constexpr std::array kIdentityColumns{Id("id", "Material identity.")};
  static constexpr TableSpec kIdentitySpec{
      .name = "materials",
      .description = "Registered material identities.",
      .columns = kIdentityColumns,
      .key = kResultKey};
  auto material_rows = database.Read(kIdentitySpec);
  if (!material_rows) return std::unexpected(material_rows.error());
  std::vector<std::string> materials;
  for (const auto& row : *material_rows) materials.push_back(row.cells.at(0));
  WorkshopRecipeCatalog catalog;
  for (const auto kind : kWorkshopKinds) {
    std::array<std::vector<TableRow>, kWorkshopTablePartCount> rows;
    for (const auto part : kWorkshopTableParts) {
      auto read = database.Read(WorkshopTableSpec(kind, part));
      if (!read) return std::unexpected(read.error());
      rows.at(IndexOf(part)) = std::move(*read);
    }
    auto table = ParseWorkshopRows(kind, std::move(rows));
    if (!table) return std::unexpected(table.error());
    if (auto checked = CheckMaterialReferences(*table, materials); !checked) {
      return std::unexpected(checked.error());
    }
    catalog.tables.at(IndexOf(kind)) = std::move(*table);
  }
  if (auto shared = CheckSharedWorkshopResults(catalog); !shared) {
    return std::unexpected(shared.error());
  }
  return catalog;
}

}  // namespace VS::Content
