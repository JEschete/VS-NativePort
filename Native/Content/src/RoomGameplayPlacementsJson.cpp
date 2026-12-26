#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Content/GameplayDomains.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZoneTables.hpp"

// The placement and loot members of the JSON form.
namespace VS::Content::room_gameplay_json {
namespace {

using room_gameplay::LootField;
using room_gameplay::LootFieldRole;

constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kWordMax = 0xFFFFFFFF;
constexpr std::int64_t kSignedWordMin = -0x80000000LL;
constexpr std::int64_t kSignedWordMax = 0x7FFFFFFF;

constexpr std::array<std::string_view, 4> kFlagTests{
    "none",
    "equal",
    "at-most",
    "at-least",
};
constexpr std::array<std::string_view, 6> kStatTests{
    "none",       "hp-at-most",   "hp-at-least",
    "flag-equal", "flag-at-most", "flag-at-least",
};
constexpr std::array<std::string_view, 4> kSceneTests{
    "none",
    "flag-1-clear",
    "flag-1-set",
    "flag-2-set",
};
constexpr std::array<std::string_view, 3> kDispositions{
    "peaceful",
    "neutral",
    "hostile",
};
constexpr std::array<std::string_view, 2> kPlacementKinds{"enemy", "object"};
// The gimmick kinds in RoomGimmickKind order.
constexpr std::array<std::string_view, kRoomGimmickKinds> kGimmicks{
    "rolling", "breakable",  "sliding",    "gliding",
    "carried", "stacking-a", "stacking-b", "fixed",
};
// The enemy combat poses (Battle/ActionAnimations.cpp SetEnemyCombatPose).
constexpr std::array<std::string_view, kRoomCombatPoses> kCombatPoses{
    "idle",
    "ready",
    "alternate-ready",
};
// The decision table's entries in order (Battle/Ai/Decisions.hpp; the
// BATTLE.PRG table at 0x800F1790).
constexpr std::array<std::string_view, kRoomEnemyDecisions> kDecisions{
    "flee-or-wander", "adaptive-pursuit", "support-follow",
    "close-follow",   "enemy-pursuit",    "guard-movement",
    "patrol-combat",  "escort-combat",    "engagement-approach",
};
constexpr std::string_view kRoams = "roam";
// The chance of turning back per patrol update, by the patrol rate bit
// (Battle/Ai/ActorState.cpp kPatrolRates 9 and 7: 1 in 2^rate).
constexpr std::array<std::uint32_t, 2> kTurnBackOneIn{512, 128};

// The template override's fields: AI settings bits 21-31 from bit 0
// (ZoneTables.cpp describes each).
constexpr std::array<std::string_view, 4> kRelationNames =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    NamesOf(kRelationCategories);
constexpr std::array<std::string_view, 4> kFleeNames = NamesOf(kFleeRules);
constexpr std::uint32_t kTwoBits = 3;
constexpr unsigned kRelationShift = 0;
constexpr unsigned kFleeShift = 7;
constexpr unsigned kTerrainShift = 9;
struct OverrideFlag {
  std::string_view name;
  unsigned shift;
};
constexpr std::array<OverrideFlag, 5> kOverrideFlags{{
    {"decays_hostility", 2},
    {"shares_ally_hostility", 3},
    {"hostile_on_harm", 4},
    {"hostile_on_unprovoked_harm", 5},
    {"can_ally_with_ashley", 6},
}};

std::string Named(std::span<const std::string_view> names, std::size_t index) {
  return std::string(names[index]);
}

template <typename Item>
JsonDocument LootItemJson(const Item& item, const RoomReferences& references) {
  if (!item.definition.empty()) return item.definition;
  return RefJson(references, kRoomItemDomain, item.item);
}

template <typename Item>
void ReadMiscIdentity(JsonErrors& errors, JsonFields& fields,
                      const RoomReferences& references, Item& item) {
  const auto& name = fields.Member("item");
  if (name.is_string()) {
    const auto& id = name.get_ref<const std::string&>();
    if (const auto kind = references.NativeItemKind(id)) {
      if (*kind < ItemKind::kConsumable) {
        errors.Fail(std::format("{}: '{}' is not a miscellaneous item",
                                fields.Where("item"), id));
        return;
      }
      item.definition = id;
      return;
    }
  }
  item.item = static_cast<std::uint32_t>(RefOf(errors, name, references,
                                               kRoomItemDomain,
                                               fields.Where("item"), kWordMax));
}

JsonDocument DropJson(const std::optional<RoomItemDrop>& drop,
                      const RoomReferences& references,
                      std::string_view amount) {
  if (!drop) return nullptr;
  return {{"item", LootItemJson(*drop, references)},
          {std::string(amount), drop->amount}};
}

std::optional<RoomItemDrop> DropOf(JsonErrors& errors, const JsonDocument& json,
                                   const RoomReferences& references,
                                   const std::string& where,
                                   std::string_view amount) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  JsonFields fields(errors, json, where, {"item", amount});
  RoomItemDrop drop;
  ReadMiscIdentity(errors, fields, references, drop);
  drop.amount = fields.Unsigned(amount, kWordMax);
  return drop;
}

JsonDocument WanderJson(const RoomEnemyAi& ai) {
  if (ai.wander_radius == kRoomWanderRoams) return std::string(kRoams);
  return {{"center", {{"x", ai.wander_x}, {"z", ai.wander_z}}},
          {"radius", ai.wander_radius}};
}

void WanderOf(JsonErrors& errors, const JsonDocument& json,
              const std::string& where, RoomEnemyAi& ai) {
  if (json.is_string()) {
    if (json.get_ref<const std::string&>() == kRoams) {
      ai.wander_radius = kRoomWanderRoams;
    } else {
      errors.Fail(
          std::format("{} must be \"{}\" or an object with center and radius",
                      where, kRoams));
    }
    return;
  }
  JsonFields wander(errors, json, where, {"center", "radius"});
  JsonFields center(errors, wander.Member("center"), wander.Where("center"),
                    {"x", "z"});
  ai.wander_x = center.Unsigned("x", kWordMax);
  ai.wander_z = center.Unsigned("z", kWordMax);
  ai.wander_radius = wander.Unsigned("radius", kRoomWanderRoams - 1);
}

JsonDocument OverrideJson(const std::optional<std::uint32_t>& bits) {
  if (!bits) return nullptr;
  const auto two = [&](unsigned shift) { return (*bits >> shift) & kTwoBits; };
  JsonDocument json{
      {"relation_category", Named(kRelationNames, two(kRelationShift))}};
  for (const OverrideFlag& flag : kOverrideFlags) {
    json[std::string(flag.name)] = ((*bits >> flag.shift) & 1) != 0;
  }
  json["flee_rule"] = Named(kFleeNames, two(kFleeShift));
  json["terrain_preset"] = two(kTerrainShift);
  return json;
}

std::optional<std::uint32_t> OverrideOf(JsonErrors& errors,
                                        JsonFields& fields) {
  if (fields.IsNull("template_override")) return std::nullopt;
  JsonFields named(
      errors, fields.Member("template_override"),
      fields.Where("template_override"),
      {"relation_category", "decays_hostility", "shares_ally_hostility",
       "hostile_on_harm", "hostile_on_unprovoked_harm", "can_ally_with_ashley",
       "flee_rule", "terrain_preset"});
  std::uint32_t bits = static_cast<std::uint32_t>(
                           named.Name("relation_category", kRelationNames))
                       << kRelationShift;
  for (const OverrideFlag& flag : kOverrideFlags) {
    bits |= static_cast<std::uint32_t>(named.Boolean(flag.name)) << flag.shift;
  }
  bits |= static_cast<std::uint32_t>(named.Name("flee_rule", kFleeNames))
          << kFleeShift;
  bits |= named.Unsigned("terrain_preset", kTwoBits) << kTerrainShift;
  return bits;
}

JsonDocument AiJson(const RoomEnemyAi& ai) {
  return {{"group", ai.group},
          {"decision", Named(kDecisions, ai.decision)},
          {"follows_group", ai.linked_group >= kRoomNoLinkedGroup
                                ? JsonDocument(nullptr)
                                : JsonDocument(ai.linked_group)},
          {"patrol_row", ai.patrol_row},
          {"wander", WanderJson(ai)},
          {"template_override", OverrideJson(ai.settings_override)},
          {"special_mode", ai.special_mode},
          {"allow_fallback", ai.allow_fallback},
          {"patrol_turn_back_one_in",
           kTurnBackOneIn.at(static_cast<std::size_t>(ai.patrol_rate))}};
}

RoomEnemyAi AiOf(JsonErrors& errors, const JsonDocument& json,
                 const std::string& where) {
  JsonFields fields(errors, json, where,
                    {"group", "decision", "follows_group", "patrol_row",
                     "wander", "template_override", "special_mode",
                     "allow_fallback", "patrol_turn_back_one_in"});
  RoomEnemyAi ai;
  ai.group = fields.Unsigned("group", kWordMax);
  ai.decision = static_cast<std::uint32_t>(fields.Name("decision", kDecisions));
  ai.linked_group =
      fields.IsNull("follows_group")
          ? kRoomNoLinkedGroup
          : fields.Unsigned("follows_group", kRoomNoLinkedGroup - 1);
  ai.patrol_row = fields.Unsigned("patrol_row", kWordMax);
  WanderOf(errors, fields.Member("wander"), fields.Where("wander"), ai);
  ai.settings_override = OverrideOf(errors, fields);
  ai.special_mode = fields.Boolean("special_mode");
  ai.allow_fallback = fields.Boolean("allow_fallback");
  const std::uint32_t one_in =
      fields.Unsigned("patrol_turn_back_one_in", kWordMax);
  ai.patrol_rate = one_in == kTurnBackOneIn[1];
  if (!errors.Failed() && one_in != kTurnBackOneIn[0] && !ai.patrol_rate) {
    errors.Fail(std::format("{} must be 512 or 128",
                            fields.Where("patrol_turn_back_one_in")));
  }
  return ai;
}

JsonDocument EnemyJson(const RoomEnemyPlacement& enemy,
                       const RoomReferences& references) {
  const auto index = [](auto value) { return static_cast<std::size_t>(value); };
  const bool untemplated = enemy.enemy == kRoomUntemplatedEnemy;
  const bool drops_in = untemplated && enemy.surface == kRoomDropInLayer;
  JsonDocument json = {{"kind", "enemy"},
                       {"enemy", untemplated ? JsonDocument(nullptr)
                                             : JsonDocument(enemy.enemy_id)}};
  if (!untemplated && enemy.enemy != kRoomNoTemplateSlot) {
    json["template"] =
        RefJson(references, kRoomEnemyTemplateDomain, enemy.enemy);
  }
  json["slot"] =
      enemy.slot == 0 ? JsonDocument(nullptr) : JsonDocument(enemy.slot);
  json["tile"] = {{"x", enemy.tile_x},
                  {"z", enemy.tile_z},
                  {"layer", drops_in ? 0U : enemy.surface}};
  if (untemplated) json["drops_in"] = drops_in;
  json["facing_quadrant"] = enemy.facing_quadrant;
  json["disposition"] = Named(kDispositions, index(enemy.disposition));
  json["retain_after_defeat"] = enemy.retain_after_defeat;
  json["palette_set"] = enemy.variant;
  json["combat_pose"] = Named(kCombatPoses, index(enemy.combat_pose));
  json["spawn_if"] = {{"story_progress",
                       {{"test", Named(kFlagTests, index(enemy.flag_test))},
                        {"value", enemy.flag_value}}},
                      {"stat",
                       {{"test", Named(kStatTests, index(enemy.stat_test))},
                        {"value", enemy.stat_value},
                        {"flag", enemy.stat_flag}}},
                      {"scene", Named(kSceneTests, index(enemy.scene_test))}};
  json["ai"] = AiJson(enemy.ai);
  json["drop"] = DropJson(enemy.drop, references, "count");
  json["second_drop"] = DropJson(enemy.second_drop, references, "count");
  json["random_drop"] = DropJson(enemy.random_drop, references, "rate");
  if (!enemy.additional_drops.empty()) {
    auto& drops = json["additional_drops"] = JsonDocument::array();
    for (const auto& drop : enemy.additional_drops) {
      drops.push_back(
          {{"item", LootItemJson(drop, references)}, {"count", drop.amount}});
    }
  }
  return json;
}

void SpawnIfOf(JsonErrors& errors, const JsonDocument& json,
               const std::string& where, RoomEnemyPlacement& enemy) {
  JsonFields fields(errors, json, where, {"story_progress", "stat", "scene"});
  JsonFields flag(errors, fields.Member("story_progress"),
                  fields.Where("story_progress"), {"test", "value"});
  enemy.flag_test = static_cast<RoomFlagTest>(flag.Name("test", kFlagTests));
  enemy.flag_value = flag.Unsigned("value", kWordMax);
  JsonFields stat(errors, fields.Member("stat"), fields.Where("stat"),
                  {"test", "value", "flag"});
  enemy.stat_test = static_cast<RoomStatTest>(stat.Name("test", kStatTests));
  enemy.stat_value = stat.Unsigned("value", kWordMax);
  enemy.stat_flag = stat.Unsigned("flag", kWordMax);
  enemy.scene_test =
      static_cast<RoomSceneTest>(fields.Name("scene", kSceneTests));
}

// The enemy member names the definition the placement spawns, or null for the
// untemplated enemy; the optional template names the enemy-imports row of the
// zone template the MPD record held, which only an imported enemy keeps.
std::uint32_t TemplateOf(JsonErrors& errors, JsonFields& fields,
                         const RoomReferences& references, bool untemplated,
                         bool names_template) {
  if (untemplated) {
    if (names_template && !errors.Failed()) {
      errors.Fail(std::format("{}: the untemplated enemy has no template",
                              fields.Where("template")));
    }
    return kRoomUntemplatedEnemy;
  }
  if (!names_template) return kRoomNoTemplateSlot;
  const std::string where = fields.Where("template");
  const JsonDocument& name = fields.Member("template");
  if (name.is_string() && !errors.Failed() &&
      !references.LegacyOf(kRoomEnemyTemplateDomain, name.get<std::string>())) {
    errors.Fail(std::format(
        "{}: '{}' is no enemy-imports row of the room's zone; an enemy placed "
        "by its definition alone names no template",
        where, name.get<std::string>()));
    return kRoomNoTemplateSlot;
  }
  return static_cast<std::uint32_t>(RefOf(
      errors, name, references, kRoomEnemyTemplateDomain, where, kByteMax));
}

RoomEnemyPlacement EnemyOf(JsonErrors& errors, JsonFields& fields,
                           const RoomReferences& references,
                           bool names_template) {
  RoomEnemyPlacement enemy;
  const bool untemplated = fields.IsNull("enemy");
  if (!untemplated) enemy.enemy_id = fields.String("enemy");
  if (!untemplated && enemy.enemy_id.empty() && !errors.Failed()) {
    errors.Fail(std::format(
        "{}: name an enemy definition, or null for the untemplated enemy",
        fields.Where("enemy")));
  }
  enemy.enemy =
      TemplateOf(errors, fields, references, untemplated, names_template);
  enemy.slot = fields.IsNull("slot") ? 0 : fields.Unsigned("slot", kWordMax);
  JsonFields tile(errors, fields.Member("tile"), fields.Where("tile"),
                  {"x", "z", "layer"});
  enemy.tile_x = tile.Unsigned("x", kWordMax);
  enemy.tile_z = tile.Unsigned("z", kWordMax);
  if (enemy.enemy == kRoomUntemplatedEnemy) {
    const std::uint32_t layer = tile.Unsigned("layer", kRoomDropInLayer - 1);
    const bool drops_in = fields.Boolean("drops_in");
    if (drops_in && layer != 0 && !errors.Failed()) {
      errors.Fail(std::format("{}: a drop in lands on layer 0, not {}",
                              fields.Where("tile"), layer));
    }
    enemy.surface = drops_in ? kRoomDropInLayer : layer;
  } else {
    enemy.surface = tile.Unsigned("layer", 1);
  }
  enemy.facing_quadrant = fields.Unsigned("facing_quadrant", kWordMax);
  enemy.disposition =
      static_cast<RoomDisposition>(fields.Name("disposition", kDispositions));
  enemy.retain_after_defeat = fields.Boolean("retain_after_defeat");
  enemy.variant = fields.Unsigned("palette_set", 1);
  enemy.combat_pose =
      static_cast<std::uint32_t>(fields.Name("combat_pose", kCombatPoses));
  SpawnIfOf(errors, fields.Member("spawn_if"), fields.Where("spawn_if"), enemy);
  enemy.ai = AiOf(errors, fields.Member("ai"), fields.Where("ai"));
  enemy.drop = DropOf(errors, fields.Member("drop"), references,
                      fields.Where("drop"), "count");
  enemy.second_drop = DropOf(errors, fields.Member("second_drop"), references,
                             fields.Where("second_drop"), "count");
  if (fields.Has("additional_drops")) {
    const auto where = fields.Where("additional_drops");
    const auto rows = ArrayOf(errors, fields.Member("additional_drops"), where);
    for (std::size_t i = 0; i < rows.size() && !errors.Failed(); ++i) {
      const auto path = At(where, i);
      auto drop = DropOf(errors, rows[i], references, path, "count");
      if (!drop) {
        errors.Fail(std::format("{}: expected a guaranteed drop", path));
        break;
      }
      enemy.additional_drops.push_back(*drop);
    }
  }
  enemy.random_drop = DropOf(errors, fields.Member("random_drop"), references,
                             fields.Where("random_drop"), "rate");
  return enemy;
}

// The name of `code` in `domain`. Validation refuses a value with no name
// before the JSON form is written, so the number is never written.
JsonDocument NameJson(std::span<const EnumValue> domain, std::int64_t code) {
  const auto found = std::ranges::find(domain, code, &EnumValue::code);
  if (found != domain.end()) return std::string(found->name);
  return code;
}

std::int32_t CodeOf(JsonErrors& errors, const JsonDocument& json,
                    std::span<const EnumValue> domain,
                    const std::string& where) {
  if (errors.Failed()) return 0;
  const auto found =
      json.is_string()
          ? std::ranges::find(
                domain, std::string_view(json.get_ref<const std::string&>()),
                &EnumValue::name)
          : domain.end();
  if (found == domain.end()) {
    std::string known;
    for (const EnumValue& each : domain) {
      known += known.empty() ? "" : ", ";
      known += each.name;
    }
    errors.Fail(std::format("{} must be one of {}", where, known));
    return 0;
  }
  return static_cast<std::int32_t>(found->code);
}

// A loot slot's difficulties (kRoomLootDifficulties), bit i named
// kDifficultyNames[i].
constexpr std::array<std::string_view, 2> kDifficultyNames{
    "difficulty-0",
    "normal",
};

std::uint32_t DifficultiesOf(JsonErrors& errors, JsonFields& fields) {
  return FlagsOf(errors, fields.Member("difficulties"),
                 fields.Where("difficulties"), kDifficultyNames);
}

JsonDocument ObjectJson(const RoomObjectPlacement& object) {
  JsonDocument json = {
      {"kind", "object"},
      {"gimmick", Named(kGimmicks, static_cast<std::size_t>(object.gimmick))}};
  if (object.gimmick == RoomGimmickKind::kBreakable) {
    json["durability"] = object.durability;
  }
  json["material"] = NameJson(kMaterials, object.material);
  json["visible_if"] = {{"flag", object.flag},
                        {"min", object.flag_min},
                        {"max", object.flag_max}};
  json["slot"] =
      object.slot ? JsonDocument(*object.slot) : JsonDocument(nullptr);
  json["tile"] = {{"x", object.tile_x},
                  {"z", object.tile_z},
                  {"layer", object.surface & kRoomObjectLayerMask}};
  json["raised_tiles"] = object.surface >> kRoomObjectRaisedShift;
  json["facing_quadrant"] = object.facing_quadrant;
  return json;
}

RoomObjectPlacement ObjectOf(JsonErrors& errors, JsonFields& fields,
                             bool names_durability) {
  RoomObjectPlacement object;
  object.gimmick =
      static_cast<RoomGimmickKind>(fields.Name("gimmick", kGimmicks));
  if (object.gimmick == RoomGimmickKind::kBreakable) {
    object.durability = fields.Unsigned("durability", kWordMax);
  } else if (names_durability && !errors.Failed()) {
    errors.Fail(std::format("{}: only a breakable gimmick has durability",
                            fields.Where("durability")));
  }
  object.material = static_cast<std::uint32_t>(CodeOf(
      errors, fields.Member("material"), kMaterials, fields.Where("material")));
  JsonFields visible(errors, fields.Member("visible_if"),
                     fields.Where("visible_if"), {"flag", "min", "max"});
  object.flag = visible.Unsigned("flag", kWordMax);
  object.flag_min = visible.Unsigned("min", kWordMax);
  object.flag_max = visible.Unsigned("max", kWordMax);
  if (!fields.IsNull("slot")) object.slot = fields.Unsigned("slot", kWordMax);
  JsonFields tile(errors, fields.Member("tile"), fields.Where("tile"),
                  {"x", "z", "layer"});
  object.tile_x = tile.Unsigned("x", kWordMax);
  object.tile_z = tile.Unsigned("z", kWordMax);
  object.surface = tile.Unsigned("layer", kRoomObjectLayerMask) |
                   (fields.Unsigned("raised_tiles", kRoomObjectRaisedMax)
                    << kRoomObjectRaisedShift);
  object.facing_quadrant = fields.Unsigned("facing_quadrant", kWordMax);
  return object;
}

RoomPlacement PlacementOf(JsonErrors& errors, const JsonDocument& json,
                          const RoomReferences& references,
                          const std::string& where) {
  const auto is = [&json](std::string_view key, auto&& test) {
    return json.is_object() && json.contains(key) && test(json.at(key));
  };
  const bool enemy = is("kind", [](const JsonDocument& kind) {
    return kind.is_string() && kind.get<std::string>() == kPlacementKinds[0];
  });
  // Only an untemplated enemy names a drop in (RoomEnemyPlacement::surface).
  const bool untemplated =
      is("enemy", [](const JsonDocument& name) { return name.is_null(); });
  constexpr std::array<std::string_view, 16> kEnemyKeys{
      "kind",        "enemy",           "template",    "slot",
      "tile",        "facing_quadrant", "disposition", "retain_after_defeat",
      "palette_set", "combat_pose",     "spawn_if",    "ai",
      "drop",        "second_drop",     "random_drop", "additional_drops"};
  std::vector<std::string_view> enemy_keys(kEnemyKeys.begin(),
                                           kEnemyKeys.end());
  if (untemplated) enemy_keys.emplace_back("drops_in");
  JsonFields fields =
      enemy ? JsonFields(errors, json, where, enemy_keys)
            : JsonFields(
                  errors, json, where,
                  {"kind", "gimmick", "durability", "material", "visible_if",
                   "slot", "tile", "raised_tiles", "facing_quadrant"});
  if (fields.Name("kind", kPlacementKinds) == 0) {
    return EnemyOf(errors, fields, references,
                   json.is_object() && json.contains("template"));
  }
  // Only a breakable gimmick names its durability.
  return ObjectOf(errors, fields,
                  json.is_object() && json.contains("durability"));
}

// --- Loot records through the shared field descriptors.

template <typename Record>
JsonDocument LootValueJson(std::int32_t value, const LootField<Record>& field,
                           const RoomReferences& references) {
  if (field.role == LootFieldRole::kItem && value >= 0) {
    return RefJson(references, kRoomItemDomain, value);
  }
  if (field.role == LootFieldRole::kEnum) return NameJson(field.domain, value);
  return value;
}

template <typename Record>
std::int32_t LootValueOf(JsonErrors& errors, const JsonDocument& json,
                         const LootField<Record>& field,
                         const RoomReferences& references,
                         const std::string& where) {
  if (field.role == LootFieldRole::kEnum) {
    return CodeOf(errors, json, field.domain, where);
  }
  if (field.role == LootFieldRole::kItem && json.is_string()) {
    return static_cast<std::int32_t>(RefOf(
        errors, json, references, kRoomItemDomain, where, kSignedWordMax));
  }
  return IntegerOf(errors, json, where, kSignedWordMin, kSignedWordMax);
}

// A field of several values is an object with one member per key.
template <typename Record>
void PutRecordJson(const Record& record,
                   std::span<const LootField<Record>> descriptors,
                   const RoomReferences& references, JsonDocument& json) {
  Record copy = record;
  for (const LootField<Record>& field : descriptors) {
    if (!record.definition.empty()) {
      if (field.name == "sub_id") continue;
      if (field.role == LootFieldRole::kItem) {
        json["item"] = record.definition;
        continue;
      }
    }
    const std::span<std::int32_t> values = field.values(copy);
    if (field.keys.empty()) {
      json[std::string(field.name)] =
          LootValueJson(values[0], field, references);
      continue;
    }
    JsonDocument members = JsonDocument::object();
    for (std::size_t index = 0; index < values.size(); ++index) {
      members[std::string(field.keys[index].name)] = values[index];
    }
    json[std::string(field.name)] = members;
  }
}

template <typename Record>
std::vector<std::string_view> KeysOf(
    std::span<const LootField<Record>> descriptors,
    std::initializer_list<std::string_view> extra) {
  std::vector<std::string_view> keys(extra);
  for (const LootField<Record>& field : descriptors) keys.push_back(field.name);
  return keys;
}

template <typename Record>
Record RecordOf(JsonErrors& errors, JsonFields& fields,
                std::span<const LootField<Record>> descriptors,
                const RoomReferences& references) {
  Record record;
  const auto& item = fields.Member("item");
  if (item.is_string()) {
    const auto& id = item.get_ref<const std::string&>();
    if (const auto kind = references.NativeItemKind(id)) {
      const bool matches =
          (std::is_same_v<Record, RoomLootBlade> &&
           *kind == ItemKind::kBlade) ||
          (std::is_same_v<Record, RoomLootGrip> && *kind == ItemKind::kGrip) ||
          (std::is_same_v<Record, RoomLootGem> && *kind == ItemKind::kGem) ||
          (std::is_same_v<Record, RoomLootArmor> &&
           *kind >= ItemKind::kShield && *kind <= ItemKind::kAccessory);
      if (!matches) {
        errors.Fail(std::format("{}: '{}' has the wrong equipment kind",
                                fields.Where("item"), id));
        return record;
      }
      record.definition = id;
    }
  }
  for (const LootField<Record>& field : descriptors) {
    if (!record.definition.empty() &&
        (field.role == LootFieldRole::kItem ||
         (field.name == "sub_id" && !fields.Has("sub_id")))) {
      continue;
    }
    const std::span<std::int32_t> values = field.values(record);
    const JsonDocument& member = fields.Member(field.name);
    const std::string where = fields.Where(field.name);
    if (field.keys.empty()) {
      values[0] = LootValueOf(errors, member, field, references, where);
      continue;
    }
    std::vector<std::string_view> keys;
    for (const EnumValue& key : field.keys) keys.push_back(key.name);
    JsonFields members(errors, member, where, std::span(keys));
    for (std::size_t index = 0; index < values.size(); ++index) {
      values[index] =
          members.Integer(keys[index], kSignedWordMin, kSignedWordMax);
    }
  }
  return record;
}

template <typename Record>
JsonDocument PartJson(const std::optional<RoomLootPart<Record>>& part,
                      std::span<const LootField<Record>> descriptors,
                      const RoomReferences& references) {
  if (!part) return nullptr;
  JsonDocument json{
      {"difficulties", FlagsJson(part->difficulty_flags, kDifficultyNames)}};
  PutRecordJson(part->record, descriptors, references, json);
  return json;
}

template <typename Record>
std::optional<RoomLootPart<Record>> PartOf(
    JsonErrors& errors, const JsonDocument& json,
    std::span<const LootField<Record>> descriptors,
    const RoomReferences& references, const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  const auto keys = KeysOf(descriptors, {"difficulties"});
  JsonFields fields(errors, json, where, std::span(keys));
  RoomLootPart<Record> part;
  part.difficulty_flags = DifficultiesOf(errors, fields);
  part.record = RecordOf(errors, fields, descriptors, references);
  return part;
}

JsonDocument GemsJson(std::span<const std::optional<RoomLootGem>> gems,
                      const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const auto& gem : gems) {
    if (!gem) {
      json.push_back(nullptr);
      continue;
    }
    JsonDocument record = JsonDocument::object();
    PutRecordJson(*gem, room_gameplay::GemFields(), references, record);
    json.push_back(record);
  }
  return json;
}

std::vector<std::optional<RoomLootGem>> GemsOf(JsonErrors& errors,
                                               const JsonDocument& json,
                                               const RoomReferences& references,
                                               const std::string& where) {
  std::vector<std::optional<RoomLootGem>> gems;
  const auto descriptors = room_gameplay::GemFields();
  const auto keys = KeysOf(descriptors, {});
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    if (array[index].is_null()) {
      gems.emplace_back();
      continue;
    }
    JsonFields fields(errors, array[index], At(where, index), std::span(keys));
    gems.emplace_back(RecordOf(errors, fields, descriptors, references));
  }
  return gems;
}

}  // namespace

JsonDocument PlacementsJson(std::span<const RoomPlacement> placements,
                            const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const RoomPlacement& placement : placements) {
    if (const auto* enemy = std::get_if<RoomEnemyPlacement>(&placement)) {
      json.push_back(EnemyJson(*enemy, references));
    } else {
      json.push_back(ObjectJson(std::get<RoomObjectPlacement>(placement)));
    }
  }
  return json;
}

std::vector<RoomPlacement> PlacementsOf(JsonErrors& errors,
                                        const JsonDocument& json,
                                        const RoomReferences& references,
                                        const std::string& where) {
  std::vector<RoomPlacement> placements;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    placements.push_back(
        PlacementOf(errors, array[index], references, At(where, index)));
  }
  return placements;
}

namespace {

JsonDocument WeaponJson(const std::optional<RoomLootWeapon>& weapon,
                        const RoomReferences& references) {
  if (!weapon) return nullptr;
  JsonDocument blade = JsonDocument::object();
  PutRecordJson(weapon->blade, room_gameplay::BladeFields(), references, blade);
  JsonDocument grip = JsonDocument::object();
  PutRecordJson(weapon->grip, room_gameplay::GripFields(), references, grip);
  const auto name = ZoneNameText(room_gameplay::LootNameSlot(weapon->name),
                                 "loot weapon name");
  return {
      {"difficulties", FlagsJson(weapon->difficulty_flags, kDifficultyNames)},
      {"blade", blade},
      {"grip", grip},
      {"gems", GemsJson(weapon->gems, references)},
      {"name", name.value_or(std::string())}};
}

std::optional<RoomLootWeapon> WeaponOf(JsonErrors& errors,
                                       const JsonDocument& json,
                                       const RoomReferences& references,
                                       const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  JsonFields fields(errors, json, where,
                    {"difficulties", "blade", "grip", "gems", "name"});
  RoomLootWeapon weapon;
  weapon.difficulty_flags = DifficultiesOf(errors, fields);
  const auto blade_keys = KeysOf(room_gameplay::BladeFields(), {});
  JsonFields blade(errors, fields.Member("blade"), fields.Where("blade"),
                   std::span(blade_keys));
  weapon.blade =
      RecordOf(errors, blade, room_gameplay::BladeFields(), references);
  const auto grip_keys = KeysOf(room_gameplay::GripFields(), {});
  JsonFields grip(errors, fields.Member("grip"), fields.Where("grip"),
                  std::span(grip_keys));
  weapon.grip = RecordOf(errors, grip, room_gameplay::GripFields(), references);
  weapon.gems =
      GemsOf(errors, fields.Member("gems"), references, fields.Where("gems"));
  const std::string text = fields.String("name");
  if (errors.Failed()) return weapon;
  const auto name = EncodeZoneName(text, fields.Where("name"));
  if (!name) {
    errors.Fail(name.error());
    return weapon;
  }
  for (const std::byte each : *name) {
    weapon.name.push_back(std::to_integer<std::uint8_t>(each));
  }
  while (!weapon.name.empty() && weapon.name.back() == 0) {
    weapon.name.pop_back();
  }
  return weapon;
}

JsonDocument ShieldJson(const std::optional<RoomLootShield>& shield,
                        const RoomReferences& references) {
  if (!shield) return nullptr;
  JsonDocument json{
      {"difficulties", FlagsJson(shield->difficulty_flags, kDifficultyNames)}};
  PutRecordJson(shield->shield, room_gameplay::ArmorFields(), references, json);
  json["gems"] = GemsJson(shield->gems, references);
  return json;
}

std::optional<RoomLootShield> ShieldOf(JsonErrors& errors,
                                       const JsonDocument& json,
                                       const RoomReferences& references,
                                       const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  const auto keys =
      KeysOf(room_gameplay::ArmorFields(), {"difficulties", "gems"});
  JsonFields fields(errors, json, where, std::span(keys));
  RoomLootShield shield;
  shield.difficulty_flags = DifficultiesOf(errors, fields);
  shield.shield =
      RecordOf(errors, fields, room_gameplay::ArmorFields(), references);
  shield.gems =
      GemsOf(errors, fields.Member("gems"), references, fields.Where("gems"));
  return shield;
}

JsonDocument ItemsJson(std::span<const std::optional<RoomLootItem>> items,
                       const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const auto& item : items) {
    if (!item) {
      json.push_back(nullptr);
      continue;
    }
    json.push_back(
        {{"item", LootItemJson(*item, references)},
         {"difficulties", FlagsJson(item->difficulty_flags, kDifficultyNames)},
         {"count", item->count}});
  }
  return json;
}

std::vector<std::optional<RoomLootItem>> ItemsOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where) {
  std::vector<std::optional<RoomLootItem>> items;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    if (array[index].is_null()) {
      items.emplace_back();
      continue;
    }
    JsonFields fields(errors, array[index], At(where, index),
                      {"item", "difficulties", "count"});
    RoomLootItem item;
    ReadMiscIdentity(errors, fields, references, item);
    item.difficulty_flags = DifficultiesOf(errors, fields);
    item.count = fields.Unsigned("count", kWordMax);
    items.emplace_back(item);
  }
  return items;
}

}  // namespace

JsonDocument LootJson(const std::optional<RoomLoot>& loot,
                      const RoomReferences& references) {
  if (!loot) return nullptr;
  JsonDocument armor = JsonDocument::array();
  for (const auto& part : loot->armor) {
    armor.push_back(PartJson(part, room_gameplay::ArmorFields(), references));
  }
  return {
      {"weapon", WeaponJson(loot->weapon, references)},
      {"blade",
       PartJson(loot->blade, room_gameplay::BladeFields(), references)},
      {"grip", PartJson(loot->grip, room_gameplay::GripFields(), references)},
      {"shield", ShieldJson(loot->shield, references)},
      {"armor", armor},
      {"accessory",
       PartJson(loot->accessory, room_gameplay::ArmorFields(), references)},
      {"gem", PartJson(loot->gem, room_gameplay::GemFields(), references)},
      {"items", ItemsJson(loot->items, references)}};
}

std::optional<RoomLoot> LootOf(JsonErrors& errors, const JsonDocument& json,
                               const RoomReferences& references,
                               const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  JsonFields fields(errors, json, where,
                    {"weapon", "blade", "grip", "shield", "armor", "accessory",
                     "gem", "items"});
  RoomLoot loot;
  loot.weapon = WeaponOf(errors, fields.Member("weapon"), references,
                         fields.Where("weapon"));
  loot.blade =
      PartOf(errors, fields.Member("blade"), room_gameplay::BladeFields(),
             references, fields.Where("blade"));
  loot.grip = PartOf(errors, fields.Member("grip"), room_gameplay::GripFields(),
                     references, fields.Where("grip"));
  loot.shield = ShieldOf(errors, fields.Member("shield"), references,
                         fields.Where("shield"));
  const std::string armor_at = fields.Where("armor");
  const auto armor = ArrayOf(errors, fields.Member("armor"), armor_at);
  for (std::size_t index = 0; index < armor.size() && !errors.Failed();
       ++index) {
    loot.armor.push_back(PartOf(errors, armor[index],
                                room_gameplay::ArmorFields(), references,
                                At(armor_at, index)));
  }
  loot.accessory =
      PartOf(errors, fields.Member("accessory"), room_gameplay::ArmorFields(),
             references, fields.Where("accessory"));
  loot.gem = PartOf(errors, fields.Member("gem"), room_gameplay::GemFields(),
                    references, fields.Where("gem"));
  loot.items = ItemsOf(errors, fields.Member("items"), references,
                       fields.Where("items"));
  return loot;
}

}  // namespace VS::Content::room_gameplay_json
