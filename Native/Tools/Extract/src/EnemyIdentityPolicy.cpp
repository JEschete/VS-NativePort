#include "Extract/EnemyIdentityPolicy.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Content/ZoneTables.hpp"
#include "Extract/EnemyDefinitionSource.hpp"

namespace VS::Extract {
namespace {

using SourceKey = std::pair<std::string, std::uint32_t>;
constexpr std::size_t kFirstSuffix = 2;
constexpr std::string_view kBodyClass = "bodyplan.import";

struct SpeciesRecords {
  std::string slug;
  std::size_t body = 0;
  std::vector<std::size_t> records;
};

bool SourceOrder(const EnemyIdentityOrigin* left,
                 const EnemyIdentityOrigin* right) {
  return std::tie(left->source, left->template_index) <
         std::tie(right->source, right->template_index);
}

std::string NextFree(std::set<std::string, std::less<>>& used,
                     const std::string& base) {
  auto slug = base;
  for (auto suffix = kFirstSuffix; used.contains(slug); ++suffix) {
    slug = std::format("{}-{}", base, suffix);
  }
  used.insert(slug);
  return slug;
}

// Each record's enemy ID, by index into `origins`.
void NameEnemies(std::span<const EnemyIdentityOrigin* const> origins,
                 const SpeciesRecords& species,
                 std::vector<std::string>& enemies) {
  std::vector<std::pair<std::size_t, std::size_t>> definitions;
  for (const auto at : species.records) {
    const auto definition = origins[at]->definition;
    const auto found = std::ranges::find(
        definitions, definition, &std::pair<std::size_t, std::size_t>::first);
    if (found == definitions.end()) {
      definitions.emplace_back(definition, 1);
    } else {
      ++found->second;
    }
  }
  // max_element keeps the first of equal counts: the earliest wins a tie.
  const auto base = std::ranges::max_element(
      definitions, {}, &std::pair<std::size_t, std::size_t>::second);
  std::map<std::size_t, std::string> names;
  auto variant = kFirstSuffix;
  for (const auto& [definition, count] : definitions) {
    names.emplace(definition, definition == base->first
                                  ? "enemy." + species.slug
                                  : std::format("enemy.{}.variant-{}",
                                                species.slug, variant++));
  }
  for (const auto at : species.records) {
    enemies[at] = names.at(origins[at]->definition);
  }
}

}  // namespace

std::expected<std::vector<EnemyGraphIdentity>, std::string>
NameEnemyGraphIdentities(std::span<const EnemyIdentityOrigin> origins) {
  std::vector<const EnemyIdentityOrigin*> sorted;
  for (const auto& origin : origins) sorted.push_back(&origin);
  std::ranges::sort(sorted, SourceOrder);
  for (std::size_t at = 1; at < sorted.size(); ++at) {
    if (!SourceOrder(sorted[at - 1], sorted[at])) {
      return std::unexpected(
          std::format("{} record {}: duplicate original enemy",
                      sorted[at]->source, sorted[at]->template_index));
    }
  }
  std::map<std::uint32_t, std::size_t> species_of;
  std::vector<SpeciesRecords> species;
  std::set<std::string, std::less<>> used;
  for (std::size_t at = 0; at < sorted.size(); ++at) {
    const auto& origin = *sorted[at];
    const auto [found, added] = species_of.emplace(origin.kind, species.size());
    if (added) {
      species.push_back({NextFree(used, Content::EnemyNameSlug(origin.name)),
                         origin.body,
                         {}});
    }
    auto& entry = species[found->second];
    if (entry.body != origin.body) {
      return std::unexpected(
          std::format("{} record {}: kind {} has differing body plans",
                      origin.source, origin.template_index, origin.kind));
    }
    entry.records.push_back(at);
  }
  std::map<std::size_t, std::string> bodies;
  for (const auto& entry : species) {
    bodies.emplace(entry.body, "bodyplan." + entry.slug);
  }
  std::vector<std::string> enemies(sorted.size());
  for (const auto& entry : species) NameEnemies(sorted, entry, enemies);
  std::vector<EnemyGraphIdentity> identities;
  for (std::size_t at = 0; at < sorted.size(); ++at) {
    const auto& origin = *sorted[at];
    const auto& entry = species[species_of.at(origin.kind)];
    identities.push_back({origin.source, origin.template_index, enemies[at],
                          "species." + entry.slug, bodies.at(entry.body)});
  }
  return identities;
}

std::expected<std::vector<EnemyGraphIdentity>, std::string>
AssignEnemyGraphIdentities(const EnemySourceCollection& sources,
                           const EnemyGraphResources& resources) {
  std::vector<EnemyIdentityOrigin> origins;
  std::vector<EnemyGraphIdentity> provisional;
  std::vector<Content::BodyPlanDefinition> bodies;
  const auto width = std::to_string(sources.records.size()).size();
  for (const auto& record : sources.records) {
    auto fields = enemy_source::ReadSourceFields(record.fields);
    if (!fields) return std::unexpected(fields.error());
    const auto& archetype = fields->enemy.at("archetype").text;
    const auto found = sources.archetypes.find(archetype);
    if (found == sources.archetypes.end() || !found->second ||
        !found->second->body) {
      return std::unexpected(archetype + ": missing collected archetype body");
    }
    auto body = ImportEnemyBodyPlan(kBodyClass, *found->second->body,
                                    resources.limb_names);
    if (!body) return std::unexpected(body.error());
    const auto known = std::ranges::find(bodies, *body);
    const auto body_class = static_cast<std::size_t>(known - bodies.begin());
    if (known == bodies.end()) bodies.push_back(std::move(*body));
    const auto& original = record.import;
    // Per-kind placeholders let the composer class equal definitions; a kind
    // with differing body plans is refused here as a body-plan conflict.
    provisional.push_back(
        {original.source, original.template_index,
         std::format("enemy.import.{:0{}}", provisional.size(), width),
         std::format("species.import.{}", original.sub_type),
         std::format("{}.{}", kBodyClass, original.sub_type)});
    origins.push_back({original.source, original.template_index,
                       original.sub_type, fields->enemy.at("name").text,
                       body_class, 0});
  }
  auto canonical =
      CanonicalEnemyGraphIdentities(sources, provisional, resources);
  if (!canonical) return std::unexpected(canonical.error());
  std::map<SourceKey, std::string> owners;
  for (auto& identity : *canonical) {
    owners.emplace(SourceKey{identity.source, identity.template_index},
                   std::move(identity.enemy));
  }
  std::map<std::string, std::size_t, std::less<>> definitions;
  for (auto& origin : origins) {
    const auto& owner = owners.at({origin.source, origin.template_index});
    origin.definition =
        definitions.emplace(owner, definitions.size()).first->second;
  }
  auto named = NameEnemyGraphIdentities(origins);
  if (!named) return named;
  if (auto graph = ImportEnemyGraph(sources, *named, resources); !graph) {
    return std::unexpected(graph.error());
  }
  return named;
}

}  // namespace VS::Extract
