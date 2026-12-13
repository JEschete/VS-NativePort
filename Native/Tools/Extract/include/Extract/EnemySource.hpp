#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {

struct EnemySourceTable {
  Content::CatalogTableSource source;
  std::vector<std::vector<std::string>> rows;
};

namespace enemy_source {
inline constexpr std::size_t kSourceLimbs = 6;
inline constexpr std::size_t kSourceGems = 3;
inline constexpr std::size_t kSourceParts = 16;
using Cells = std::vector<std::string>;
using Overrides = std::map<std::string_view, std::string>;

struct Field {
  std::string text;
  std::int64_t value = 0;
};
using Fields = std::map<std::string_view, Field>;

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct SourceFields {
  Fields enemy;
  std::array<Fields, kSourceLimbs> limbs;
  std::map<std::string, Fields, std::less<>> parts;
};

// Revalidates complete source rows and normalizes named enum/flag cells.
[[nodiscard]] std::expected<SourceFields, std::string> ReadSourceFields(
    const Content::ZoneEnemyFields& source);
[[nodiscard]] std::expected<Cells, std::string> Project(
    const Content::TableSpec& spec, const Fields& fields,
    const Overrides& overrides);
[[nodiscard]] std::expected<void, std::string> AppendRow(
    std::vector<EnemySourceTable>& tables, const Content::TableSpec& spec,
    Cells cells, std::string_view owner);
}  // namespace enemy_source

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
// sources and any resolved SHP as hashed dependencies. The resolved SHP's
// model id is its shp-gltf output in `manifest`.
[[nodiscard]] std::expected<ImportedEnemyActorBinding, std::string>
ImportEnemyActorBinding(const SourceFile& battle, const SourceFile& executable,
                        std::span<const Content::DataStore::Entry> files,
                        const Content::ConversionManifest& manifest,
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
// plus BATTLE/model dependencies before publishing the complete graph. A
// category bank's id is its seq-gltf output in `manifest`.
[[nodiscard]] std::expected<ImportedEnemyAnimationBinding, std::string>
ImportEnemyAnimationBinding(const SourceFile& battle,
                            std::span<const Content::DataStore::Entry> files,
                            const Content::ConversionManifest& manifest,
                            const Content::ActorArchetypeDefinition& archetype,
                            std::uint8_t template_model,
                            std::uint8_t weapon_category,
                            std::uint16_t source_action,
                            std::uint8_t source_selection);

}  // namespace VS::Extract
