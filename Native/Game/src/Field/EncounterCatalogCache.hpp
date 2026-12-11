#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Battle/Encounter.hpp"
#include "Core/Sha256.hpp"

namespace VS::Game::encounter_cache {

// Missing, obsolete and differently keyed caches are misses. Damaged caches
// return errors; the caller reports them and rebuilds from captured inputs.
std::expected<std::optional<std::vector<EncounterZone>>, std::string> Read(
    const std::filesystem::path& path, const Core::Sha256Digest& identity);
std::expected<void, std::string> Write(const std::filesystem::path& path,
                                       const Core::Sha256Digest& identity,
                                       std::span<const EncounterZone> zones);

}  // namespace VS::Game::encounter_cache
