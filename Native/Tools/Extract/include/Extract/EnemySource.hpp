#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "Content/EnemyCatalog.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {

// Import-only decoding. Room overrides, collision radius and waypoint gates
// remain runtime inputs; original selectors stay in enemy import provenance.
[[nodiscard]] std::expected<Content::EnemyAiParameters, std::string>
ImportEnemyAiParameters(const SourceFile& battle, std::uint32_t settings,
                        std::uint16_t source_kind);

}  // namespace VS::Extract
