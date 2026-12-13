#include "Extract/EnemyDefinitionSource.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ConvertedModels.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ZndConversion.hpp"

namespace VS::Extract {
namespace {

using enemy_source::Cells;
using enemy_source::Fields;
using enemy_source::kSourceLimbs;
using enemy_source::Overrides;
using enemy_source::SourceFields;
constexpr std::size_t kSourceActions = 4;
constexpr std::uint8_t kSourceLowLimbMask = 0x0F;

template <typename T>
bool SameResource(const std::shared_ptr<const T>& left,
                  const std::shared_ptr<const T>& right) {
  return left == right || (left && right && *left == *right);
}

bool SameArchetypeResources(const Content::ActorArchetypeDefinition& left,
                            const Content::ActorArchetypeDefinition& right) {
  return left.header == right.header && SameResource(left.body, right.body) &&
         left.body_model_id == right.body_model_id &&
         left.weapon_model_id == right.weapon_model_id &&
         left.shield_model_id == right.shield_model_id &&
         SameResource(left.weapon, right.weapon) &&
         SameResource(left.shield, right.shield) &&
         left.common_animation_id == right.common_animation_id &&
         left.battle_animation_id == right.battle_animation_id &&
         SameResource(left.common_animation, right.common_animation) &&
         SameResource(left.battle_animation, right.battle_animation);
}

std::expected<std::uint32_t, std::string> SourceZoneIndex(
    std::string_view path) {
  constexpr std::string_view kPrefix = "MAP/ZONE";
  if (!path.starts_with(kPrefix) || !path.ends_with(Content::kZndExtension)) {
    return std::unexpected(std::string(path) + ": invalid original zone path");
  }
  const auto digits =
      path.substr(kPrefix.size(),
                  path.size() - kPrefix.size() - Content::kZndExtension.size());
  std::uint32_t index = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), index);
  if (error != std::errc() || end != digits.data() + digits.size()) {
    return std::unexpected(std::string(path) +
                           ": invalid original zone number");
  }
  return index;
}

// Loads each archetype in a scope of its own. A resource-only store has no
// item catalog, so the headers name their items from the supplied item
// table, read when the first archetype needs it.
class SourceArchetypes final {
 public:
  SourceArchetypes(const Content::DataStore& store,
                   const Content::ZoneTableReader& read)
      : store_(store), read_(read) {}

  std::expected<std::shared_ptr<const Content::ActorArchetypeDefinition>,
                std::string>
  Load(std::string_view id) {
    const Content::ItemCatalog* items = store_.Items();
    if (items == nullptr) {
      if (!items_) {
        auto text = read_(Content::kItemTablePath);
        if (!text) return std::unexpected(text.error());
        auto parsed = Content::ParseItems(*text);
        if (!parsed) return std::unexpected(parsed.error());
        items_ = std::move(*parsed);
      }
      items = &*items_;
    }
    return Content::ActorModelResourceScope(store_, items).Archetype(id);
  }

 private:
  const Content::DataStore& store_;
  const Content::ZoneTableReader& read_;
  std::optional<Content::ItemCatalog> items_;
};

std::expected<void, std::string> AppendSourceZone(
    EnemySourceCollection& collection, const Content::DataStore& store,
    const Content::DataStore::Entry& entry, const PathIdentities& archetypes,
    const Content::ZoneTableReader& read, SourceArchetypes& loader) {
  auto index = SourceZoneIndex(entry.path);
  if (!index) return std::unexpected(index.error());
  auto source = ReadSource(store.Root(), entry.path);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() != entry.size) {
    return std::unexpected(entry.path + ": source size differs from files.tsv");
  }
  auto records = ReadEnemySourceRecords(*source, *index, store.Entries(),
                                        archetypes, read);
  if (!records) return std::unexpected(records.error());
  collection.zones.push_back({source->path, HashOf(*source)});
  for (auto& record : *records) {
    auto fields = enemy_source::ReadSourceFields(record.fields);
    if (!fields) return std::unexpected(fields.error());
    const auto& id = fields->enemy.at("archetype").text;
    if (!collection.archetypes.contains(id)) {
      auto archetype = loader.Load(id);
      if (!archetype) {
        return std::unexpected(
            std::format("{}: {}: {}", entry.path, id, archetype.error()));
      }
      collection.archetypes.emplace(id, std::move(*archetype));
    }
    collection.records.push_back(std::move(record));
  }
  return {};
}

std::string PartKey(std::string_view name, std::set<std::string>& used) {
  auto base = Content::ActionSlug(name);
  constexpr std::array kSides{
      std::pair{"r-arm", "right-arm"}, std::pair{"l-arm", "left-arm"},
      std::pair{"r-leg", "right-leg"}, std::pair{"l-leg", "left-leg"}};
  for (const auto& [source, native] : kSides) {
    if (base == source) base = native;
  }
  if (base.empty()) base = "unlabeled";
  auto key = base;
  for (std::size_t repeat = 2; !used.insert(key).second; ++repeat) {
    key = std::format("{}-{}", base, repeat);
  }
  return key;
}

std::expected<Overrides, std::string> AiOverrides(
    const Content::EnemyAiParameters& ai) {
  const std::array<std::pair<std::string_view, std::uint32_t>, 22> values{{
      {"facing_turn_scale", ai.facing_turn_scale},
      {"wander_move_period", ai.wander_move_period},
      {"wander_rest_period", ai.wander_rest_period},
      {"wander_restart_exponent", ai.wander_restart_exponent},
      {"step_height", ai.step_height},
      {"tile_step_limit", ai.tile_step_limit},
      {"view_angle", ai.view_angle},
      {"perception_range_squared", ai.perception_range_squared},
      {"relation_category", ai.relation_category},
      {"flee_rule", ai.flee_rule},
      {"avoided_trap_marks", ai.avoided_trap_marks},
      {"approaches_target_point", ai.approaches_target_point},
      {"walks_to_waypoints", ai.walks_to_waypoints},
      {"chases_lost_target", ai.chases_lost_target},
      {"area_lock", ai.area_lock},
      {"ignores_line_of_sight", ai.ignores_line_of_sight},
      {"decays_hostility", ai.decays_hostility},
      {"shares_ally_hostility", ai.shares_ally_hostility},
      {"hostile_on_harm", ai.hostile_on_harm},
      {"hostile_on_unprovoked_harm", ai.hostile_on_unprovoked_harm},
      {"can_ally_with_ashley", ai.can_ally_with_ashley},
      {"orbiting_boss", ai.orbiting_boss},
  }};
  Overrides result;
  const auto columns = Content::EnemyTableSpec().columns;
  for (const auto& [name, value] : values) {
    const auto column =
        std::ranges::find(columns, name, &Content::ColumnSpec::name);
    if (column == columns.end()) {
      return std::unexpected("missing enemy AI column " + std::string(name));
    }
    std::string text = std::to_string(value);
    if (column->type == Content::ColumnType::kFlags) {
      text = Content::FormatFlags(column->enumeration, value);
    } else if (column->type == Content::ColumnType::kEnum) {
      const auto item = std::ranges::find(column->enumeration, value,
                                          &Content::EnumValue::code);
      if (item == column->enumeration.end()) {
        return std::unexpected("invalid imported enemy AI " +
                               std::string(name));
      }
      text = item->name;
    }
    result.emplace(name, std::move(text));
  }
  return result;
}

class DefinitionImporter {
 public:
  DefinitionImporter(const SourceFields& source,
                     const EnemyDefinitionBinding& binding,
                     const Content::BodyPlanDefinition& body,
                     const EnemyDefinitionResources& resources)
      : source_(source), binding_(binding), body_(body), resources_(resources) {
    for (const auto& table : Content::EnemyCatalogSources()) {
      result_.tables.push_back({.source = table, .rows = {}});
    }
    result_.dependencies = {resources.battle.path, resources.executable.path,
                            binding.import.source, resources.archetype.source,
                            resources.archetype.body->source};
  }

  std::expected<ImportedEnemyDefinition, std::string> Run() {
    if (auto done = Scalars(); !done) {
      return std::unexpected(done.error());
    }
    if (auto done = Actor(); !done) {
      return std::unexpected(done.error());
    }
    if (auto done = Mobility(); !done) {
      return std::unexpected(done.error());
    }
    for (std::size_t at = 0; at < kSourceLimbs; ++at) {
      if (auto done = Part(at); !done) {
        return std::unexpected(done.error());
      }
    }
    if (auto done = Provenance(); !done) {
      return std::unexpected(done.error());
    }
    std::ranges::sort(result_.dependencies);
    const auto duplicates = std::ranges::unique(result_.dependencies);
    result_.dependencies.erase(duplicates.begin(), duplicates.end());
    return std::move(result_);
  }

 private:
  std::string Id(std::string_view family, std::string_view role) const {
    return std::format("{}.{}.{}", family, binding_.enemy, role);
  }

  std::expected<void, std::string> Add(const Content::TableSpec& spec,
                                       Cells cells) {
    return enemy_source::AppendRow(result_.tables, spec, std::move(cells),
                                   binding_.enemy);
  }

  std::expected<void, std::string> Project(const Content::TableSpec& spec,
                                           const Fields& fields,
                                           const Overrides& overrides) {
    auto cells = enemy_source::Project(spec, fields, overrides);
    if (!cells) return std::unexpected(cells.error());
    return Add(spec, std::move(*cells));
  }

  std::expected<std::string, std::string> BodyPart(std::int64_t at) const {
    if (at < 0 || at >= static_cast<std::int64_t>(body_.parts.size())) {
      return std::unexpected(binding_.enemy +
                             ": source limb outside body plan");
    }
    return body_.parts.at(static_cast<std::size_t>(at)).part;
  }

  std::expected<std::string, std::string> Name() {
    const auto& text = source_.enemy.at("name").text;
    if (text.empty()) return std::string{"none"};
    const auto id = "text." + binding_.enemy + ".name";
    if (auto checked = Content::ParseNativeText(text, id); !checked) {
      return std::unexpected(checked.error());
    }
    result_.strings.emplace(id, text);
    return id;
  }

  std::expected<void, std::string> Scalars() {
    auto ai =
        ImportEnemyAiParameters(resources_.battle, binding_.import.ai_settings,
                                binding_.import.sub_type);
    if (!ai) return std::unexpected(ai.error());
    auto overrides = AiOverrides(*ai);
    if (!overrides) return std::unexpected(overrides.error());
    auto name = Name();
    if (!name) return std::unexpected(name.error());
    auto target = BodyPart(source_.enemy.at("default_target_limb").value);
    if (!target) return std::unexpected(target.error());
    overrides->insert({{"id", binding_.enemy},
                       {"extends", ""},
                       {"species", binding_.species},
                       {"name", *name},
                       {"archetype", resources_.archetype.id},
                       {"loadout", binding_.loadout},
                       {"loot", binding_.loot},
                       {"mobility", Id("mobility", "parts")},
                       {"default_target_part", *target}});
    return Project(Content::EnemyTableSpec(), source_.enemy, *overrides);
  }

  std::expected<void, std::string> Actor() {
    auto actor = ImportEnemyActorBinding(
        resources_.battle, resources_.executable, resources_.files,
        resources_.manifest, binding_.import.model_id);
    if (!actor) return std::unexpected(actor.error());
    if (actor->secondary_source) {
      result_.dependencies.push_back(*actor->secondary_source);
    }
    return Add(Content::EnemyActorBindingTableSpec(),
               {binding_.enemy, std::to_string(binding_.import.model_id),
                actor->actor.secondary_body.value_or("none"),
                actor->actor.model_less ? "enabled" : "disabled"});
  }

  std::expected<void, std::string> Mobility() {
    const auto set = Id("mobility", "parts");
    if (auto done = Add(Content::EnemyMobilitySetTableSpec(), {set}); !done) {
      return done;
    }
    constexpr std::array<std::string_view, 2> kColumns{"mobility_limb_1",
                                                       "mobility_limb_2"};
    for (std::size_t at = 0; at < kColumns.size(); ++at) {
      const auto index = source_.enemy.at(kColumns.at(at)).value;
      auto part = BodyPart(index);
      if (!part) return std::unexpected(part.error());
      const auto order = std::to_string(at);
      if (auto done = Add(Content::EnemyMobilityPartTableSpec(),
                          {set + "." + order, set, order, *part,
                           index == 0 ? "disabled" : "enabled"});
          !done) {
        return done;
      }
    }
    return {};
  }

  std::expected<std::uint16_t, std::string> SourceAction(
      const std::string& id) const {
    if (id.empty()) return 0;
    const auto& actions = resources_.actions.actions;
    const auto found = std::ranges::find(actions, id, &Content::ActionRule::id);
    if (found == actions.end() || found == actions.begin() ||
        std::ranges::count(actions, id, &Content::ActionRule::id) != 1) {
      return std::unexpected(binding_.enemy + ": unresolved source action " +
                             id);
    }
    return static_cast<std::uint16_t>(std::distance(actions.begin(), found));
  }

  std::expected<void, std::string> Actions(std::size_t limb,
                                           const std::string& set) {
    if (auto done = Add(Content::EnemyActionSetTableSpec(), {set}); !done) {
      return done;
    }
    const auto& blade = source_.parts.at("weapon.blade");
    const auto category = blade.at("weapon_model_id").value == 0
                              ? Content::kBareHandsWeaponCategory
                              : blade.at("category").value;
    for (std::size_t at = 0; at < kSourceActions; ++at) {
      const auto key = std::format("action_{}", at + 1);
      const auto& fields = source_.limbs.at(limb);
      const auto& id = fields.at(key).text;
      auto action = SourceAction(id);
      if (!action) return std::unexpected(action.error());
      auto bank = ImportEnemyAnimationBinding(
          resources_.battle, resources_.files, resources_.manifest,
          resources_.archetype, binding_.import.model_id,
          static_cast<std::uint8_t>(category), *action,
          static_cast<std::uint8_t>(
              fields.at(key + "_special_sequence").value));
      if (!bank) return std::unexpected(bank.error());
      if (bank->source) result_.dependencies.push_back(*bank->source);
      const auto order = std::to_string(at);
      if (auto done =
              Add(Content::EnemyActionTableSpec(),
                  {set + "." + order, set, order, id.empty() ? "none" : id,
                   bank->animation.value_or("none"),
                   bank->refuse_animation ? "enabled" : "disabled"});
          !done) {
        return done;
      }
    }
    return {};
  }

  std::expected<void, std::string> Part(std::size_t at) {
    const auto& part = body_.parts.at(at).part;
    const auto& fields = source_.limbs.at(at);
    const auto actions = Id("actions", part);
    if (auto done = Actions(at, actions); !done) {
      return done;
    }
    if (auto done = Project(Content::EnemyPartTableSpec(), fields,
                            {{"id", Id("part-stats", part)},
                             {"enemy", binding_.enemy},
                             {"part", part},
                             {"actions", actions}});
        !done) {
      return done;
    }
    for (std::size_t target = 0; target < kSourceLimbs; ++target) {
      const auto& to = body_.parts.at(target).part;
      const auto& share =
          fields.at(std::format("dp_splash_limb_{}_percent", target));
      if (auto done = Add(Content::EnemyDamageShareTableSpec(),
                          {Id("damage-share", part + "." + to), binding_.enemy,
                           part, to, share.text});
          !done) {
        return done;
      }
    }
    return {};
  }

  std::expected<void, std::string> Provenance() {
    const auto& original = binding_.import;
    auto id = Content::EnemyImportId(original.source, original.template_index);
    if (!id) return std::unexpected(id.error());
    return Add(
        Content::EnemyImportTableSpec(),
        {*std::move(id), binding_.enemy, original.source,
         original.source_sha256, std::to_string(original.zone_index),
         std::to_string(original.template_index),
         std::to_string(original.template_offset),
         std::to_string(original.sub_type), std::to_string(original.model_id),
         std::to_string(original.ai_settings)});
  }

  const SourceFields& source_;
  const EnemyDefinitionBinding& binding_;
  const Content::BodyPlanDefinition& body_;
  const EnemyDefinitionResources& resources_;
  ImportedEnemyDefinition result_;
};

}  // namespace

std::expected<std::map<std::string, std::string>, std::string>
CanonicalEnemyArchetypes(
    std::span<const std::shared_ptr<const Content::ActorArchetypeDefinition>>
        archetypes) {
  std::map<std::string,
           std::shared_ptr<const Content::ActorArchetypeDefinition>>
      ordered;
  for (const auto& archetype : archetypes) {
    if (!archetype || !Content::IsContentId(archetype->id) ||
        !archetype->body) {
      return std::unexpected(
          "enemy import requires a named archetype and body");
    }
    const auto [found, inserted] = ordered.emplace(archetype->id, archetype);
    if (!inserted &&
        (found->second->source != archetype->source ||
         found->second->source_sha256 != archetype->source_sha256 ||
         !SameArchetypeResources(*found->second, *archetype))) {
      return std::unexpected(archetype->id +
                             ": conflicting imported archetype snapshots");
    }
  }
  std::vector<std::shared_ptr<const Content::ActorArchetypeDefinition>> owners;
  std::map<std::string, std::string> result;
  for (const auto& [id, archetype] : ordered) {
    const auto same = std::ranges::find_if(owners, [&](const auto& owner) {
      return SameArchetypeResources(*archetype, *owner);
    });
    if (same == owners.end()) {
      owners.push_back(archetype);
      result.emplace(id, id);
    } else {
      result.emplace(id, (*same)->id);
    }
  }
  return result;
}

std::expected<std::vector<EnemySourceRecord>, std::string>
ReadEnemySourceRecords(const SourceFile& source, std::uint32_t zone_index,
                       std::span<const Content::DataStore::Entry> files,
                       const PathIdentities& archetypes,
                       const Content::ZoneTableReader& read) {
  if (source.path != std::format("MAP/ZONE{:03}.ZND", zone_index)) {
    return std::unexpected(source.path +
                           ": inconsistent original zone selector");
  }
  auto original = Content::DecodeZndFile(source.bytes);
  if (!original) return std::unexpected(source.path + ": " + original.error());
  auto enemies =
      DecodeZoneEnemyRecords(source.path, *original, files, archetypes);
  if (!enemies) return std::unexpected(enemies.error());
  // Import-only rows: the zone column holds the zone file's legacy id.
  const Content::ZoneRecord zone{.id = Content::LegacyZoneId(zone_index),
                                 .legacy_zone = zone_index,
                                 .music = {},
                                 .wave_bank = {},
                                 .rooms = {},
                                 .textures = {},
                                 .enemies = std::move(*enemies)};
  auto fields = Content::DecodeZoneEnemyFields(std::span(&zone, 1), read);
  if (!fields) return std::unexpected(fields.error());
  if (fields->size() != original->enemies.size()) {
    return std::unexpected(source.path +
                           ": incomplete source enemy projection");
  }
  const auto hash = HashOf(source);
  std::vector<EnemySourceRecord> records;
  for (std::size_t at = 0; at < fields->size(); ++at) {
    auto offset = Content::ZndTemplateOffset(*original, at);
    if (!offset) return std::unexpected(source.path + ": " + offset.error());
    auto values = enemy_source::ReadSourceFields(fields->at(at));
    if (!values) return std::unexpected(values.error());
    auto import_id =
        Content::EnemyImportId(source.path, static_cast<std::uint32_t>(at));
    if (!import_id) return std::unexpected(import_id.error());
    const Content::EnemyImportProvenance origin{
        .id = *std::move(import_id),
        .source = source.path,
        .source_sha256 = hash,
        .zone_index = zone_index,
        .template_index = static_cast<std::uint32_t>(at),
        .template_offset = *offset,
        .sub_type = fields->at(at).source_kind,
        .model_id =
            static_cast<std::uint8_t>(values->enemy.at("model_id").value),
        .ai_settings = fields->at(at).source_ai_settings};
    records.push_back({.fields = std::move(fields->at(at)),
                       .import = origin,
                       .original = original->enemies.at(at).data});
  }
  return records;
}

std::expected<EnemySourceCollection, std::string> ReadEnemySources(
    const Content::DataStore& store, const Content::ZoneTableReader& read) {
  std::vector<const Content::DataStore::Entry*> zones;
  for (const auto& entry : store.Entries()) {
    if (!entry.path.ends_with(Content::kZndExtension)) continue;
    if (entry.form != "raw") {
      return std::unexpected(entry.path + ": expected a raw ZND source");
    }
    zones.push_back(&entry);
  }
  if (zones.empty()) {
    return std::unexpected("enemy import has no original zones");
  }
  std::ranges::sort(zones, {}, [](const auto* entry) { return entry->path; });
  const auto identities =
      ReadArchetypeIdentities(store.Root(), store.Entries());
  if (!identities) return std::unexpected(identities.error());
  EnemySourceCollection collection;
  SourceArchetypes loader(store, read);
  for (const auto* zone : zones) {
    if (auto added = AppendSourceZone(collection, store, *zone, *identities,
                                      read, loader);
        !added) {
      return std::unexpected(added.error());
    }
  }
  std::vector<std::shared_ptr<const Content::ActorArchetypeDefinition>>
      archetypes;
  for (const auto& [id, archetype] : collection.archetypes) {
    archetypes.push_back(archetype);
  }
  auto aliases = CanonicalEnemyArchetypes(archetypes);
  if (!aliases) return std::unexpected(aliases.error());
  collection.canonical_archetypes = std::move(*aliases);
  return collection;
}

std::expected<Content::BodyPlanDefinition, std::string> ImportEnemyBodyPlan(
    std::string_view id, const Content::ShpModelDocument& body,
    std::span<const std::string> limb_names) {
  if (limb_names.empty() || !limb_names.front().empty()) {
    return std::unexpected(
        "enemy body import requires the empty source name zero");
  }
  Content::BodyPlanDefinition plan{.id = std::string(id), .parts = {}};
  std::set<std::string> used;
  const auto& bones = body.shp.bones;
  for (std::size_t at = 0; at < kSourceLimbs; ++at) {
    const auto bone =
        std::ranges::find(bones, at + 1, [](const Content::ShpBone& value) {
          return value.limb_ids & kSourceLowLimbMask;
        });
    std::uint32_t anchor = 0;
    std::string name;
    if (bone != bones.end()) {
      if (bone->tag >= limb_names.size()) {
        return std::unexpected(std::format(
            "{}: limb {} has unknown source name {}", id, at, bone->tag));
      }
      anchor = static_cast<std::uint32_t>(std::distance(bones.begin(), bone));
      name = limb_names[bone->tag];
    }
    auto key = PartKey(name, used);
    plan.parts.push_back({.id = plan.id + "." + key,
                          .part = std::move(key),
                          .order = static_cast<std::uint32_t>(at),
                          .bone = anchor,
                          .name = std::move(name)});
  }
  if (auto checked = Content::ValidateBodyPlanSkeleton(plan, bones.size());
      !checked) {
    return std::unexpected(checked.error());
  }
  auto checked = Content::BodyPlanCatalog::Create({std::move(plan)});
  if (!checked) return std::unexpected(checked.error());
  return checked->Definitions().front();
}

std::expected<ImportedEnemyDefinition, std::string> ImportEnemyDefinition(
    const Content::ZoneEnemyFields& source,
    const EnemyDefinitionBinding& binding,
    const Content::BodyPlanDefinition& body,
    const EnemyDefinitionResources& resources) {
  auto fields = enemy_source::ReadSourceFields(source);
  if (!fields) return std::unexpected(fields.error());
  if (source.source_kind != binding.import.sub_type ||
      source.source_ai_settings != binding.import.ai_settings ||
      fields->enemy.at("model_id").value != binding.import.model_id ||
      fields->enemy.at("slot").value != binding.import.template_index) {
    return std::unexpected(binding.enemy + ": inconsistent source provenance");
  }
  if (fields->enemy.at("archetype").text != resources.archetype.id ||
      !resources.archetype.body) {
    return std::unexpected(binding.enemy + ": inconsistent source archetype");
  }
  if (body.parts.size() != kSourceLimbs) {
    return std::unexpected(binding.enemy + ": import requires six body parts");
  }
  auto plans = Content::BodyPlanCatalog::Create({body});
  if (!plans) return std::unexpected(plans.error());
  const auto& ordered = plans->Definitions().front();
  if (auto checked = Content::ValidateBodyPlanSkeleton(
          ordered, resources.archetype.body->shp.bones.size());
      !checked) {
    return std::unexpected(checked.error());
  }
  return DefinitionImporter(*fields, binding, ordered, resources).Run();
}

}  // namespace VS::Extract
