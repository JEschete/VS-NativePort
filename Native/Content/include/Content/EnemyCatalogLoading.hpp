#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/EnemyCatalog.hpp"

namespace VS::Content {

class DataStore;
struct ActorArchetypeDefinition;
struct ShpModelDocument;
struct ShpSequenceBankDocument;
struct WepModelDocument;

// One immutable catalog read resolves each resource once. A subsequent read
// creates a new scope so changed or deleted resources are validated again.
class EnemyCatalogResourceScope final {
 public:
  explicit EnemyCatalogResourceScope(const DataStore& store) : store_(store) {}

  [[nodiscard]]
  std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
  Archetype(std::string_view id);
  [[nodiscard]] std::expected<std::size_t, std::string> BodyBoneCount(
      std::string_view id);
  [[nodiscard]] std::expected<void, std::string> ValidateAnimation(
      std::string_view archetype, std::string_view animation);
  [[nodiscard]] std::expected<void, std::string> ValidateCharacter(
      std::string_view id);
  [[nodiscard]] std::expected<void, std::string> ValidateAppearance(
      std::string_view model, std::string_view material);

 private:
  template <typename Definition>
  using Definitions =
      std::map<std::string, std::shared_ptr<const Definition>, std::less<>>;

  const DataStore& store_;
  Definitions<ActorArchetypeDefinition> archetypes_;
  Definitions<ShpSequenceBankDocument> animations_;
  Definitions<ShpModelDocument> characters_;
  Definitions<WepModelDocument> weapons_;
  std::set<std::pair<std::string, std::string>> animation_bindings_;
};

inline constexpr ConverterVersion kEnemyCatalogConverter{"enemy-csv", 6};
inline constexpr std::string_view kEnemyCatalogOutputId = "catalog.enemies";
inline constexpr std::string_view kEnemyCatalogSource = "BATTLE/BATTLE.PRG";
// The source bindings full extraction keeps at the data root.
constexpr std::string_view kEnemyBindingsFile = "enemy-source-bindings.csv";

// All enemy-owned tables; items, materials and actions remain shared catalogs.
[[nodiscard]] std::vector<CatalogTableSource> EnemyCatalogGraphSources();

// Registered archetypes, animations, character models and weapon models.
// Typed graph loading separately validates each referenced resource payload.
[[nodiscard]] std::expected<std::vector<CatalogIdentitySource>, std::string>
EnemyCatalogResourceIdentities(const DataStore& store);

// Loads the complete immutable graph without publishing its SQL cache.
[[nodiscard]] std::expected<EnemyCatalog, std::string> LoadEnemyCatalogGraph(
    const CatalogDatabase& database, const DataStore& store,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials, const ActionCatalog& actions);

}  // namespace VS::Content
