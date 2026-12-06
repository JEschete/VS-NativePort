#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"

namespace VS::Content {

inline constexpr std::string_view kEnemyLootPath{"catalogs/enemies/loot.csv"};
inline constexpr std::string_view kEnemyLootRollsPath{
    "catalogs/enemies/loot-rolls.csv",
};
inline constexpr std::uint32_t kImportedDropDenominator = 255;

enum class EnemyLootSource : std::uint8_t {
  kWeapon,
  kShield,
  kAccessory,
  kArmor,
};

// Not reduced: imported chances keep denominator 255, including 0 and 255.
// Changing the denominator changes the bounded random draw.
struct DropProbability {
  std::uint32_t numerator = 0;
  std::uint32_t denominator = kImportedDropDenominator;
  bool operator==(const DropProbability&) const = default;
};

struct EnemyLootRoll {
  std::string id;
  std::uint32_t order = 0;
  EnemyLootSource source = EnemyLootSource::kWeapon;
  // A named body-plan part, required only for equipped armor. The enemy
  // definition validates that this part exists in its body plan.
  std::string limb;
  DropProbability chance;
  bool operator==(const EnemyLootRoll&) const = default;
};

struct EnemyLootDefinition {
  std::string id;
  std::vector<EnemyLootRoll> rolls;
  bool operator==(const EnemyLootDefinition&) const = default;
};

struct EnemyLootRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const EnemyLootRef&) const = default;
};

// Immutable, shareable drop parameters. The items being dropped belong to
// the actor, never to this catalog. Carried-item drops belong to room spawns.
class EnemyLootCatalog {
 public:
  // Sorts each table's rolls by order, which must be contiguous from zero.
  // Refuses malformed/duplicate identities, invalid sources/limbs and chances
  // outside [0,1] or beyond the signed bounded-draw range.
  [[nodiscard]] static std::expected<EnemyLootCatalog, std::string> Create(
      std::vector<EnemyLootDefinition> definitions);
  [[nodiscard]] std::span<const EnemyLootDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] std::optional<EnemyLootRef> Find(std::string_view id) const;
  [[nodiscard]] const EnemyLootDefinition* Get(EnemyLootRef ref) const;

 private:
  std::vector<EnemyLootDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& EnemyLootTableSpec();
[[nodiscard]] const TableSpec& EnemyLootRollTableSpec();
[[nodiscard]] std::array<CatalogTableSource, 2> EnemyLootCatalogSources();
[[nodiscard]] std::expected<EnemyLootCatalog, std::string> ParseEnemyLoot(
    std::string_view definitions, std::string_view rolls);
[[nodiscard]] std::expected<EnemyLootCatalog, std::string> LoadEnemyLoot(
    const CatalogDatabase& database);

}  // namespace VS::Content
