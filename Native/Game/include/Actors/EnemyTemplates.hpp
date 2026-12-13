#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>

#include "Actors/ActorSpawning.hpp"
#include "Battle/Ai/ActorSettings.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/NativeText.hpp"

// An enemy's live character template built from the relational enemy catalog
// (#199): its species, stats, body-plan parts, loadout, loot and AI
// parameters, written the way the live game reads the ZND template they
// replace. A value the live template cannot hold is refused, not truncated.
namespace VS::Actors {

// What one special-animation slot of an enemy plays: a bank, the explicit
// refusal of a slot with no bank, or nothing (the current bank stays).
struct EnemySpecialSlot {
  std::optional<std::string> animation;
  bool refuse_animation = false;
  bool operator==(const EnemySpecialSlot&) const = default;
};
// A limb action selects one of these slots (effect_model 1-4) or none (0).
inline constexpr std::size_t kEnemySpecialSlots = 4;

// The binding special-animation slot `slot` (0-3) gives `enemy`: its body's
// bank, or for the weapon-category model its category's bank.
using EnemySpecialSlotResolver =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped callback alias.
    std::function<std::expected<EnemySpecialSlot, std::string>(
        const Content::EnemyDefinition& enemy, std::uint8_t weapon_category,
        std::uint8_t slot)>;

struct EnemyTemplateSources {
  const Content::EnemyCatalog& enemies;
  // The text the enemy, weapon and unarmed names name.
  const Content::NativeTextCatalog& text;
  // The conversions whose WEP outputs give each weapon model's disc number.
  const Content::ConversionManifest& models;
  // The BATTLE.PRG tables the AI settings word indexes.
  const Battle::Ai::ActorAiSettingsTables& ai_tables;
  // Required only when a limb action binds a special animation.
  EnemySpecialSlotResolver special_slots;
};

// The template of `enemy`, loading its archetype's ZUD file. Its index fields
// stay zero and its equipment is always set. Refuses a reference the catalog
// did not issue and, naming the enemy, anything the live template cannot
// express: a body plan other than six parts, a species without a legacy kind,
// an enemy without a legacy model, a value outside its field, an AI parameter
// the live tables do not hold, a loot roll out of the live draw order or with
// a denominator other than 255, and an animation binding no special slot
// plays.
[[nodiscard]] std::expected<CharacterTemplate, std::string> BuildEnemyTemplate(
    const EnemyTemplateSources& sources, Content::EnemyRef enemy);

}  // namespace VS::Actors
