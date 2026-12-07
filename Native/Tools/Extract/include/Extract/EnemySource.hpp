#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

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

}  // namespace VS::Extract
