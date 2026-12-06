#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/BodyPlanCatalog.hpp"
#include "Content/GameplayDomains.hpp"

namespace VS::Content {

inline constexpr std::string_view kSpeciesPath{"catalogs/enemies/species.csv"};
struct NativeTextCatalog;

struct SpeciesDefinition {
  std::string id;
  std::string name;
  EnemyClass enemy_class = EnemyClass::kHuman;
  BodyPlanRef body_plan;
  std::string archetype;
  // Import/compatibility mapping, not native identity. Model-based splits
  // may share a source kind; new species need no source number.
  std::optional<std::uint32_t> legacy_kind;
};

struct SpeciesRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const SpeciesRef&) const = default;
};

// Resolve the archetype and its body through their validated producer, then
// return that body's bone count. Missing, stale or incompatible assets fail.
using SpeciesBodyResolver =  // NOLINTNEXTLINE(whitespace/indent_namespace)
    std::function<std::expected<std::size_t, std::string>(std::string_view)>;

class SpeciesCatalog {
 public:
  [[nodiscard]] static std::expected<SpeciesCatalog, std::string> Parse(
      std::string_view text, BodyPlanCatalog plans,
      const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names);
  [[nodiscard]] static std::expected<SpeciesCatalog, std::string> Load(
      const CatalogDatabase& database, BodyPlanCatalog plans,
      const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names);
  [[nodiscard]] std::span<const SpeciesDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] const BodyPlanCatalog& BodyPlans() const { return m_plans_; }
  [[nodiscard]] std::optional<SpeciesRef> Find(std::string_view id) const;
  [[nodiscard]] const SpeciesDefinition* Get(SpeciesRef ref) const;

 private:
  [[nodiscard]] static std::expected<SpeciesCatalog, std::string> FromRows(
      std::span<const TableRow> rows, BodyPlanCatalog plans,
      const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names);

  BodyPlanCatalog m_plans_;
  std::vector<SpeciesDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& SpeciesTableSpec();
[[nodiscard]] CatalogTableSource SpeciesCatalogSource();

}  // namespace VS::Content
