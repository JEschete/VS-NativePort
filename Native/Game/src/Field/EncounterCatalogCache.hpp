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

// One zone's projection and the digest of every input it was read from.
struct CachedZone {
  Core::Sha256Digest key{};
  EncounterZone zone;

  bool operator==(const CachedZone&) const = default;
};

struct Contents {
  bool current = false;  // written for the requested whole-catalog identity
  std::vector<CachedZone> zones;
};

// Missing and obsolete caches are misses. A cache for another whole-catalog
// identity still returns its zones, for reuse by matching zone keys. Damaged
// caches return errors; the caller reports them and rebuilds from captured
// inputs.
std::expected<std::optional<Contents>, std::string> Read(
    const std::filesystem::path& path, const Core::Sha256Digest& identity);
std::expected<void, std::string> Write(const std::filesystem::path& path,
                                       const Core::Sha256Digest& identity,
                                       std::span<const CachedZone> zones);

}  // namespace VS::Game::encounter_cache
