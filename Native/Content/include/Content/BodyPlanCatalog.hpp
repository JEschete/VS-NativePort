#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"

namespace VS::Content {

inline constexpr std::string_view kBodyPlansPath{
    "catalogs/enemies/body-plans.csv",
};
inline constexpr std::string_view kBodyPartsPath{
    "catalogs/enemies/body-parts.csv",
};

struct BodyPartDefinition {
  std::string id;
  // Local semantic key used by enemy stats, armor, actions and loot.
  std::string part;
  std::uint32_t order = 0;
  std::uint32_t bone = 0;
  std::string name;
  bool operator==(const BodyPartDefinition&) const = default;
};

struct BodyPlanDefinition {
  std::string id;
  std::vector<BodyPartDefinition> parts;
  bool operator==(const BodyPlanDefinition&) const = default;
};

struct BodyPlanRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const BodyPlanRef&) const = default;
};

class BodyPlanCatalog {
 public:
  // Parts are ordered contiguously from zero, without the imported six-part
  // limit. Different parts may share a bone, including the root.
  [[nodiscard]] static std::expected<BodyPlanCatalog, std::string> Create(
      std::vector<BodyPlanDefinition> definitions);
  [[nodiscard]] std::span<const BodyPlanDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] std::optional<BodyPlanRef> Find(std::string_view id) const;
  [[nodiscard]] const BodyPlanDefinition* Get(BodyPlanRef ref) const;
  [[nodiscard]] const BodyPartDefinition* FindPart(BodyPlanRef ref,
                                                   std::string_view part) const;

 private:
  std::vector<BodyPlanDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

// The species/archetype loader must validate against its resolved body,
// not merely against the body-plan table's numeric field range.
[[nodiscard]] std::expected<void, std::string> ValidateBodyPlanSkeleton(
    const BodyPlanDefinition& plan, std::size_t bone_count);

[[nodiscard]] const TableSpec& BodyPlanTableSpec();
[[nodiscard]] const TableSpec& BodyPartTableSpec();
[[nodiscard]] std::array<CatalogTableSource, 2> BodyPlanCatalogSources();
[[nodiscard]] std::expected<BodyPlanCatalog, std::string> ParseBodyPlans(
    std::string_view plans, std::string_view parts);
[[nodiscard]] std::expected<BodyPlanCatalog, std::string> LoadBodyPlans(
    const CatalogDatabase& database);

}  // namespace VS::Content
