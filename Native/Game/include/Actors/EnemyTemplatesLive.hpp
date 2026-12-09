#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "Actors/ActorSpawning.hpp"
#include "Actors/EnemyTemplates.hpp"

namespace VS::Content {
class DataStore;
}  // namespace VS::Content

// The live game's enemy templates, built from the published enemy catalog
// (#199) in place of the zone file's records.
namespace VS::Actors {

// The special-animation slots of `store`'s enemies: an ordinary body's banks
// from its archetype; for the weapon-category model (legacy model 2) its
// category's bank from the loaded material-model sequence tables, as the live
// loader plays it. The resolver keeps `store` and must not outlive it.
[[nodiscard]] EnemySpecialSlotResolver LiveEnemySpecialSlots(
    const Content::DataStore& store);

// The template of catalog enemy `enemy_id` for the loaded zone's enemy
// `zud_index`, built from the current data store, its native text and the
// loaded AI settings tables. Refuses, with a reason, a store without the
// enemy catalog or native text, an id the catalog does not define, and any
// definition BuildEnemyTemplate refuses.
[[nodiscard]] std::expected<CharacterTemplate, std::string>
BuildLiveEnemyTemplate(std::string_view enemy_id, std::int32_t zud_index);

// Whether catalog enemy `enemy_id` spawns with a secondary body: its legacy
// model's policy. False for an id the current catalog does not define.
[[nodiscard]] bool LiveEnemyUsesSecondaryBody(std::string_view enemy_id);

}  // namespace VS::Actors
