#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Extract/EnemyGraphSource.hpp"

namespace VS::Extract {

// One original enemy record as the identity policy (#586) classes it.
struct EnemyIdentityOrigin {
  std::string source;
  std::uint32_t template_index = 0;
  // The original kind (sub_type): one species each.
  std::uint32_t kind = 0;
  // The record's name text; empty for none.
  std::string name;
  // Records with equal complete body plans share a value.
  std::size_t body = 0;
  // Records of one kind with equal complete definitions share a value.
  std::size_t definition = 0;
};

// The identity policy's bindings for `origins`, in source/slot order, which
// is first-appearance order. Each kind becomes species.<slug>, the slug being
// EnemyNameSlug's of its first record's name (the name ImportEnemyGraph gives
// the species), with the next free -2, -3 suffix when an earlier species
// holds it. Within a species, the definition with the most originals (the
// earliest on a tie) is enemy.<species slug>; each other is
// enemy.<species slug>.variant-<n>, numbered from 2 in first-appearance
// order. Equal body plans share bodyplan.<slug of the first species using
// it>. Refuses repeated origins and a kind with differing body plans.
[[nodiscard]] std::expected<std::vector<EnemyGraphIdentity>, std::string>
NameEnemyGraphIdentities(std::span<const EnemyIdentityOrigin> origins);

// Classes every source record by its complete body plan and, through
// CanonicalEnemyGraphIdentities, its complete definition within its kind,
// names the classes by NameEnemyGraphIdentities and checks that
// ImportEnemyGraph composes the result. Publishes nothing.
[[nodiscard]] std::expected<std::vector<EnemyGraphIdentity>, std::string>
AssignEnemyGraphIdentities(const EnemySourceCollection& sources,
                           const EnemyGraphResources& resources);

}  // namespace VS::Extract
