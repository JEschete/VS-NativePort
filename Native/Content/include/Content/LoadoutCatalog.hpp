#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/BodyPlanCatalog.hpp"

namespace VS::Content {

struct NativeTextCatalog;
inline constexpr std::string_view kLoadoutsPath{
    "catalogs/enemies/loadouts.csv",
};
inline constexpr std::string_view kLoadoutArmorPath{
    "catalogs/enemies/loadout-armor.csv",
};

enum class LoadoutEquipmentKind { kWeapon, kShield, kAccessory, kArmor };

struct LoadoutArmorBinding {
  std::string part;
  std::string armor;
  bool operator==(const LoadoutArmorBinding&) const = default;
};

struct LoadoutDefinition {
  std::string id;
  std::optional<std::string> weapon;
  std::optional<std::string> shield;
  std::optional<std::string> accessory;
  // Sorted by semantic part key, not combat or loot-roll order.
  std::vector<LoadoutArmorBinding> armor;
  std::optional<std::string> unarmed_name;
  bool operator==(const LoadoutDefinition&) const = default;
};

struct LoadoutRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const LoadoutRef&) const = default;
};

// The equipment producer validates the complete template and dependencies,
// including that an armor template is suitable for the requested slot.
using LoadoutEquipmentResolver =  // NOLINTNEXTLINE(whitespace/indent_namespace)
    std::function<std::expected<void, std::string>(LoadoutEquipmentKind,
                                                   std::string_view)>;

class LoadoutCatalog {
 public:
  [[nodiscard]] static std::expected<LoadoutCatalog, std::string> Parse(
      std::string_view loadouts, std::string_view armor,
      const LoadoutEquipmentResolver& resolve_equipment,
      const NativeTextCatalog& names);
  [[nodiscard]] static std::expected<LoadoutCatalog, std::string> Load(
      const CatalogDatabase& database,
      const LoadoutEquipmentResolver& resolve_equipment,
      const NativeTextCatalog& names);
  [[nodiscard]] std::span<const LoadoutDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] std::optional<LoadoutRef> Find(std::string_view id) const;
  [[nodiscard]] const LoadoutDefinition* Get(LoadoutRef ref) const;

 private:
  [[nodiscard]] static std::expected<LoadoutCatalog, std::string> FromRows(
      std::span<const TableRow> loadouts, std::span<const TableRow> armor,
      const LoadoutEquipmentResolver& resolve_equipment,
      const NativeTextCatalog& names);

  std::vector<LoadoutDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

// A loadout can serve several species. Each enemy binding must check the
// resolved armor map against that species' body plan.
[[nodiscard]] std::expected<void, std::string> ValidateLoadoutBodyPlan(
    const LoadoutDefinition& loadout, const BodyPlanDefinition& plan);

[[nodiscard]] const TableSpec& LoadoutTableSpec();
[[nodiscard]] const TableSpec& LoadoutArmorTableSpec();
[[nodiscard]] std::array<CatalogTableSource, 2> LoadoutCatalogSources();

}  // namespace VS::Content
