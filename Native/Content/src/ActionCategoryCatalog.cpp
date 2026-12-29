#include "Content/ActionCategoryCatalog.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "Platform/Paths.hpp"

namespace VS::Content {
static_assert(std::is_nothrow_move_constructible_v<ActionCategoryCatalog>);

namespace {
// Names for the sixteen four-bit compatibility indexes, from the target
// collector each rule combination selects: CollectDirectActionTargets,
// CollectGroundAreaActionTargets, CollectSourceAreaActionTargets or
// CommitEnvironmentAction. Cloudstone, treasure chest and trap are the
// original's own target-info labels for 9, 10 and 13; 14 is the one direct
// category whose mask also names objects; 15 is unreferenced.
// decomp: D_800E8184 (D_800E8184@BATTLE/BATTLE.PRG)
constexpr std::array<std::string_view, kActionCategoryCount> kNames{
    "environment",
    "direct-actor-including-user",
    "ground-area-including-user",
    "direct-actor",
    "ground-area",
    "direct-limb-including-user",
    "ground-area-limb-including-user",
    "direct-limb",
    "ground-area-limb",
    "cloudstone",
    "treasure-chest",
    "source-area-limb-including-user",
    "source-area-limb",
    "trap",
    "direct-limb-or-object",
    "unused",
};
constexpr std::uint32_t kObjectTarget = 0x10;
constexpr std::uint32_t kCloudstoneTarget = 0x20;
constexpr std::uint32_t kChestTarget = 0x80;
constexpr std::array<EnumValue, 7> kTargetKinds{{
    {0x01, "leader"},
    {0x02, "neutral"},
    {0x04, "hostile"},
    {0x08, "peaceful"},
    {kObjectTarget, "object"},
    {kCloudstoneTarget, "cloudstone"},
    {kChestTarget, "chest"},
}};
constexpr std::array<EnumValue, 2> kSelection{{
    {0, "automatic"},
    {1, "chosen"},
}};
constexpr std::array<EnumValue, 2> kExtent{{
    {0, "single"},
    {1, "area"},
}};
constexpr std::array<EnumValue, 2> kIncludesUser{{
    {0, "no"},
    {1, "yes"},
}};
constexpr std::array<EnumValue, 2> kAim{{
    {0, "actor"},
    {1, "limb"},
}};
constexpr ColumnSpec Choice(std::string_view name, std::string_view description,
                            std::span<const EnumValue> values) {
  return {.name = name,
          .type = ColumnType::kEnum,
          .minimum = 0,
          .maximum = 1,
          .references = {},
          .description = description,
          .enumeration = values};
}
constexpr std::array kColumns{
    ColumnSpec{
        .name = "id",
        .type = ColumnType::kId,
        .references = {},
        .description = "Semantic identity.",
    },
    Choice("selection",
           "Whether the player or AI picks the target. Automatic categories "
           "resolve without a target list: an environment action, or the "
           "area around the user.",
           kSelection),
    Choice("extent",
           "A single target, or every target inside the action's area: around "
           "a chosen ground point (chosen) or around the user (automatic).",
           kExtent),
    Choice("includes_user",
           "Whether the acting actor may appear in the target list.",
           kIncludesUser),
    Choice("aim",
           "Whether each target is a whole actor or one of its limbs. Limb "
           "categories list every limb of each actor.",
           kAim),
    ColumnSpec{
        .name = "target_kinds",
        .type = ColumnType::kFlags,
        .minimum = 0,
        .maximum = UINT32_MAX,
        .references = {},
        .description =
            "Actor kinds the category may target; 'none' targets no actor. "
            "Chest also adds the room's treasure chests to the target list.",
        .enumeration = kTargetKinds,
    },
};
constexpr std::array<std::string_view, 1> kKey{"id"};
// Value indexes in a parsed row; column 0 is the id.
constexpr std::size_t kSelectionColumn = 1;
constexpr std::size_t kExtentColumn = 2;
constexpr std::size_t kIncludesUserColumn = 3;
constexpr std::size_t kAimColumn = 4;
constexpr std::size_t kTargetKindsColumn = 5;
constexpr TableSpec kSpec = {
    .name = "action-categories",
    .description =
        "How each action category selects and filters its targets; the "
        "actions table references a category by its id.",
    .columns = kColumns,
    .key = kKey,
};

constexpr std::string_view kPrefix = "action-category.";

std::optional<ActionCategoryPolicy> OriginalPolicy(std::string_view id) {
  if (!id.starts_with(kPrefix)) return std::nullopt;
  const auto found = std::ranges::find(kNames, id.substr(kPrefix.size()));
  if (found == kNames.end()) return std::nullopt;
  return static_cast<ActionCategoryPolicy>(found - kNames.begin());
}

// New identities share a known collector policy but keep their own targeting
// flags and kind mask. Stock identities keep their policy even after an edit.
std::optional<ActionCategoryPolicy> NativePolicy(
    const ActionCategoryRule& rule) {
  using enum ActionCategoryPolicy;
  const bool user = rule.includes_acting_actor;
  if (!rule.needs_target_selection) {
    if (rule.area_target && rule.targets_body_parts) {
      return user ? kSourceAreaLimbIncludingUser : kSourceAreaLimb;
    }
    if (rule.area_target || rule.targets_body_parts || user) {
      return std::nullopt;
    }
    if (rule.target_kinds == 0) return kEnvironment;
    if (rule.target_kinds == kCloudstoneTarget) return kCloudstone;
    return std::nullopt;
  }
  if (rule.area_target) {
    if (rule.targets_body_parts) {
      return user ? kGroundAreaLimbIncludingUser : kGroundAreaLimb;
    }
    return user ? kGroundAreaIncludingUser : kGroundArea;
  }
  if (rule.targets_body_parts) {
    if (user) return kDirectLimbIncludingUser;
    return (rule.target_kinds & kObjectTarget) != 0 ? kDirectLimbOrObject
                                                    : kDirectLimb;
  }
  if (rule.target_kinds == kChestTarget) return kTreasureChest;
  return user ? kDirectActorIncludingUser : kDirectActor;
}

std::expected<ActionCategoryCatalog, std::string> FromRows(
    std::span<const TableRow> rows) {
  ActionCategoryCatalog catalog;
  std::set<ActionCategoryPolicy> seen;
  for (const auto& row : rows) {
    const auto& id = row.cells.front();
    const ActionCategoryRule rule{
        .needs_target_selection = row.values[kSelectionColumn] != 0,
        .area_target = row.values[kExtentColumn] != 0,
        .includes_acting_actor = row.values[kIncludesUserColumn] != 0,
        .targets_body_parts = row.values[kAimColumn] != 0,
        .target_kinds =
            static_cast<std::uint32_t>(row.values[kTargetKindsColumn]),
    };
    if (const auto policy = OriginalPolicy(id)) {
      if (!seen.insert(*policy).second) {
        return std::unexpected(
            CellError(row.source, row.line, "id", "duplicate action category"));
      }
      catalog.rules.at(static_cast<std::size_t>(*policy)) = rule;
    } else {
      if (!id.starts_with(kPrefix) || id.size() == kPrefix.size() ||
          !catalog.AddNativeRule(id, rule)) {
        return std::unexpected(
            CellError(row.source, row.line, "id",
                      "invalid or duplicate action category"));
      }
      if (!NativePolicy(rule)) {
        return std::unexpected(
            CellError(row.source, row.line, "selection",
                      "unsupported automatic target policy"));
      }
    }
  }
  if (seen.size() != kNames.size()) {
    return std::unexpected(CellError(kActionCategoriesPath, 1, "id",
                                     "missing required action category"));
  }
  return catalog;
}

std::string_view Name(std::span<const EnumValue> values, bool set) {
  return values[set ? 1 : 0].name;
}
}  // namespace

std::span<const EnumValue> ActionTargetKinds() { return kTargetKinds; }
ActionPartTarget PartTargetOf(ActionCategoryPolicy policy) {
  using enum ActionCategoryPolicy;
  switch (policy) {
    case kDirectActorIncludingUser:
    case kGroundAreaIncludingUser:
    case kDirectActor:
    case kGroundArea:
      return ActionPartTarget::kActor;
    case kDirectLimbIncludingUser:
    case kDirectLimb:
    case kDirectLimbOrObject:
      return ActionPartTarget::kDirectLimb;
    case kGroundAreaLimbIncludingUser:
    case kGroundAreaLimb:
    case kSourceAreaLimbIncludingUser:
    case kSourceAreaLimb:
      return ActionPartTarget::kAreaLimbs;
    default:
      return ActionPartTarget::kNone;
  }
}
std::string ActionCategoryIdentity(std::size_t legacy_category) {
  return "action-category." + std::string(kNames.at(legacy_category));
}
std::string ActionCategoryRef::Identity() const {
  return native_id.empty()
             ? ActionCategoryIdentity(static_cast<std::size_t>(policy))
             : native_id;
}
bool ActionCategoryCatalog::AddNativeRule(std::string_view id,
                                          const ActionCategoryRule& rule) {
  const auto at =
      std::ranges::lower_bound(native_rules_, id, {}, &NativeRule::first);
  if (at != native_rules_.end() && at->first == id) return false;
  native_rules_.emplace(at, id, rule);
  return true;
}

const ActionCategoryCatalog::NativeRule* ActionCategoryCatalog::FindNativeRule(
    std::string_view id) const {
  const auto at =
      std::ranges::lower_bound(native_rules_, id, {}, &NativeRule::first);
  return at != native_rules_.end() && at->first == id ? &*at : nullptr;
}

std::optional<ActionCategoryRef> ActionCategoryCatalog::Resolve(
    std::string_view id) const {
  if (const auto original = OriginalPolicy(id)) {
    return ActionCategoryRef{*original, {}};
  }
  const auto* found = FindNativeRule(id);
  if (!found) return std::nullopt;
  const auto policy = NativePolicy(found->second);
  if (!policy) return std::nullopt;
  return ActionCategoryRef{*policy, found->first};
}
const ActionCategoryRule* ActionCategoryCatalog::Rule(
    const ActionCategoryRef& category) const {
  if (category.native_id.empty()) {
    return Rule(static_cast<int>(category.policy));
  }
  const auto* found = FindNativeRule(category.native_id);
  return found ? &found->second : nullptr;
}
const ActionCategoryRule* ActionCategoryCatalog::Rule(
    int legacy_category) const {
  return legacy_category >= 0 &&
                 static_cast<std::size_t>(legacy_category) < rules.size()
             ? &rules[static_cast<std::size_t>(legacy_category)]
             : nullptr;
}
const TableSpec& ActionCategoriesSpec() { return kSpec; }
std::vector<CatalogTableSource> ActionCategoryCatalogSources() {
  return {{kSpec, Platform::Utf8Path(kActionCategoriesPath)}};
}
std::string FormatActionCategories(const ActionCategoryCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{{"id", "display_name", "selection",
                                              "extent", "includes_user", "aim",
                                              "target_kinds"}};
  const auto append = [&rows](const std::string& id,
                              const ActionCategoryRule& rule) {
    std::string label = id.substr(kPrefix.size());
    std::ranges::replace(label, '-', ' ');
    rows.push_back(
        {id, label, std::string(Name(kSelection, rule.needs_target_selection)),
         std::string(Name(kExtent, rule.area_target)),
         std::string(Name(kIncludesUser, rule.includes_acting_actor)),
         std::string(Name(kAim, rule.targets_body_parts)),
         FormatFlags(kTargetKinds, rule.target_kinds)});
  };
  for (std::size_t index = 0; index < catalog.rules.size(); ++index) {
    append(ActionCategoryIdentity(index), catalog.rules[index]);
  }
  for (const auto& [id, rule] : catalog.NativeRules()) append(id, rule);
  return FormatCsv(rows);
}
std::expected<ActionCategoryCatalog, std::string> ParseActionCategoryCatalog(
    std::string_view text) {
  auto rows = ReadTable(kSpec, text, kActionCategoriesPath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}
std::expected<ActionCategoryCatalog, std::string> LoadActionCategoryCatalog(
    const CatalogDatabase& database) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}
}  // namespace VS::Content
