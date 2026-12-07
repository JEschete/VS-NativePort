#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

#include "Content/ActorArchetype.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {

// Import-only decoding. Room overrides, collision radius and waypoint gates
// remain runtime inputs; original selectors stay in enemy import provenance.
[[nodiscard]] std::expected<Content::EnemyAiParameters, std::string>
ImportEnemyAiParameters(const SourceFile& battle, std::uint32_t settings,
                        std::uint16_t source_kind);

struct ImportedEnemyActorBinding {
  Content::EnemyActorBinding actor;
  std::optional<std::string> secondary_source;
};

// Original templates whose trailing ZUD index names their own slot. Use the
// template selector, not the ZUD visual header, and retain both module
// sources and any resolved SHP as hashed dependencies.
[[nodiscard]] std::expected<ImportedEnemyActorBinding, std::string>
ImportEnemyActorBinding(const SourceFile& battle, const SourceFile& executable,
                        std::span<const Content::DataStore::Entry> files,
                        std::uint8_t template_model);

struct ImportedEnemyAnimationBinding {
  std::optional<std::string> animation;
  std::optional<std::string> source;
  bool refuse_animation = false;
};

// Resolves the copied low nibble even for an empty action slot. Zero leaves
// the current animation bank unchanged; nonzero names a registered producer.
// Nonempty actions outside the native special-action range do not use the
// selector; retain those original values in source provenance, not bank refs.
// A selected body slot with no whole source sectors explicitly preserves the
// native refusal. It is not a missing-resource fallback or a successful no-op.
// The caller validates the actual animation payload/body and retains its source
// plus BATTLE/model dependencies before publishing the complete graph.
[[nodiscard]] std::expected<ImportedEnemyAnimationBinding, std::string>
ImportEnemyAnimationBinding(const SourceFile& battle,
                            std::span<const Content::DataStore::Entry> files,
                            const Content::ActorArchetypeDefinition& archetype,
                            std::uint8_t template_model,
                            std::uint8_t weapon_category,
                            std::uint16_t source_action,
                            std::uint8_t source_selection);

}  // namespace VS::Extract
