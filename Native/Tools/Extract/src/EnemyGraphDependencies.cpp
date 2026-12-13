#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ConvertedModels.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/EnemyGraphSource.hpp"

namespace VS::Extract {
namespace {

class DependencyCollector {
 public:
  // The archetype headers name their items from `items`: the graph's item
  // table, since a resource-only store has no item catalog.
  DependencyCollector(const Content::DataStore& store,
                      const Content::ItemCatalog& items)
      : store_(store), resources_(store, &items), hashes_(store.Root()) {}

  std::expected<std::vector<Content::SourceDependency>, std::string> Run(
      const EnemySourceCollection& sources,
      const EnemyGraphResources& resources, const ImportedEnemyGraph& graph) {
    for (const auto& zone : sources.zones) {
      if (auto added = Source(zone); !added) {
        return std::unexpected(added.error());
      }
    }
    for (const auto& record : sources.records) {
      if (auto added =
              Source({record.import.source, record.import.source_sha256});
          !added) {
        return std::unexpected(added.error());
      }
    }
    for (const auto* source : {&resources.battle, &resources.executable}) {
      if (auto added = Source({source->path, HashOf(*source)}); !added) {
        return std::unexpected(added.error());
      }
    }
    for (const auto& [id, snapshot] : sources.archetypes) {
      if (!snapshot || snapshot->id != id) {
        return std::unexpected(id + ": inconsistent archetype snapshot");
      }
      auto current = resources_.Archetype(id);
      if (!current) return std::unexpected(current.error());
      const std::array versions{snapshot, *current};
      if (auto same = CanonicalEnemyArchetypes(versions); !same) {
        return std::unexpected(same.error());
      }
      if (auto added = Resource(id, kArchetype); !added) {
        return std::unexpected(added.error());
      }
    }
    if (auto added = SharedCatalogs(); !added) {
      return std::unexpected(added.error());
    }
    if (auto added = References(graph.tables); !added) {
      return std::unexpected(added.error());
    }
    for (const auto& path : graph.dependencies) {
      if (!sources_.contains(path)) {
        return std::unexpected(path + ": unclaimed enemy graph dependency");
      }
    }
    std::vector<Content::SourceDependency> result;
    for (const auto& [path, hash] : sources_) result.push_back({path, hash});
    return result;
  }

 private:
  static constexpr Content::ConverterVersion kArchetype{
      Content::kZudArchetypeConverterName,
      Content::kZudArchetypeConverterVersion};
  static constexpr Content::ConverterVersion kModel{
      Content::kShpModelConverterName, Content::kShpModelConverterVersion};
  static constexpr Content::ConverterVersion kWeapon{
      Content::kWepModelConverterName, Content::kWepModelConverterVersion};
  static constexpr Content::ConverterVersion kAnimation{
      Content::kSeqAnimationConverterName,
      Content::kSeqAnimationConverterVersion};
  static constexpr std::array kResourceTables{
      std::pair{"archetypes", kArchetype},
      std::pair{"character-models", kModel},
      std::pair{"weapon-models", kWeapon}, std::pair{"animations", kAnimation}};

  std::expected<void, std::string> Source(
      const Content::SourceDependency& source) {
    if (!Content::IsDataRelativePath(source.source) ||
        !Content::IsLowercaseSha256(source.source_sha256)) {
      return std::unexpected(source.source + ": invalid source snapshot");
    }
    const auto [found, inserted] =
        sources_.emplace(source.source, source.source_sha256);
    if (!inserted) {
      if (found->second != source.source_sha256) {
        return std::unexpected(source.source + ": conflicting source hashes");
      }
      return {};
    }
    const auto* entry = store_.Find(source.source);
    if (entry == nullptr || entry->form != "raw") {
      return std::unexpected(source.source + ": missing raw source entry");
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(store_.FileOf(*entry), error);
    if (error) {
      return std::unexpected(source.source + ": " + error.message());
    }
    if (size != entry->size) {
      return std::unexpected(source.source + ": source size mismatch");
    }
    auto hash = hashes_.Of(source.source);
    if (!hash) return std::unexpected(hash.error());
    if (*hash != source.source_sha256) {
      return std::unexpected(source.source + ": stale source snapshot");
    }
    return {};
  }

  std::expected<void, std::string> Claims(
      const Content::ConversionOutput& output) {
    if (auto added = Source({output.source, output.source_sha256}); !added) {
      return added;
    }
    for (const auto& dependency : output.dependencies) {
      if (auto added = Source(dependency); !added) {
        return added;
      }
    }
    return {};
  }

  std::expected<void, std::string> Registration(
      std::string_view id, Content::ConverterVersion converter) {
    if (auto valid = store_.RequireConversion(id, converter); !valid) {
      return valid;
    }
    const auto* manifest = store_.Conversions();
    const auto* output = manifest == nullptr ? nullptr : manifest->Find(id);
    if (output == nullptr) {
      return std::unexpected(std::string(id) + ": missing registration");
    }
    if (auto added = Claims(*output); !added) {
      return added;
    }
    const auto* owner = manifest->FilesOf(*output);
    if (owner == nullptr) {
      return std::unexpected(std::string(id) + ": missing file owner");
    }
    return Claims(*owner);
  }

  std::expected<void, std::string> SharedCatalogs() {
    constexpr std::array kCatalogs{
        std::pair{Content::kItemOutputId,
                  Content::ConverterVersion{Content::kItemConverterName,
                                            Content::kItemConverterVersion}},
        std::pair{Content::kActionOutputId, Content::kActionCatalogConverter},
        std::pair{
            Content::kMaterialOutputId,
            Content::ConverterVersion{Content::kMaterialConverterName,
                                      Content::kMaterialConverterVersion}}};
    for (const auto& [id, converter] : kCatalogs) {
      if (auto added = Registration(id, converter); !added) {
        return added;
      }
    }
    return {};
  }

  std::expected<void, std::string> Body(
      const Content::ShpModelDocument& document) {
    if (auto added = Source({document.source, document.source_sha256});
        !added) {
      return added;
    }
    for (const auto& bank : document.sequences) {
      if (auto added = Resource(bank.id, kAnimation); !added) {
        return added;
      }
    }
    return {};
  }

  std::expected<void, std::string> Archetype(std::string_view id) {
    auto loaded = resources_.Archetype(id);
    if (!loaded) return std::unexpected(loaded.error());
    const auto& document = **loaded;
    for (const auto& [reference, converter] :
         {std::pair{&document.body_model_id, kModel},
          std::pair{&document.weapon_model_id, kWeapon},
          std::pair{&document.shield_model_id, kWeapon},
          std::pair{&document.common_animation_id, kAnimation},
          std::pair{&document.battle_animation_id, kAnimation}}) {
      if (*reference) {
        if (auto added = Resource(**reference, converter); !added) {
          return added;
        }
      }
    }
    if (!document.body) {
      return std::unexpected(std::string(id) + ": missing archetype body");
    }
    return Body(*document.body);
  }

  std::expected<void, std::string> Animation(std::string_view id) {
    auto bank = Content::LoadCharacterAnimationDefinition(store_, id);
    if (!bank) return std::unexpected(bank.error());
    const auto* manifest = store_.Conversions();
    const auto* output = manifest == nullptr ? nullptr : manifest->Find(id);
    if (output == nullptr) {
      return std::unexpected(std::string(id) + ": missing bank registration");
    }
    // The typed bank reader authenticates this unique SHP owner relationship.
    for (const auto& dependency : output->dependencies) {
      if (!dependency.source.ends_with(Content::kShpExtension)) continue;
      const auto* owner = manifest->FindSource(kModel.name, dependency.source);
      if (owner == nullptr) {
        return std::unexpected(std::string(id) + ": missing bank owner");
      }
      return Resource(owner->id, kModel);
    }
    return std::unexpected(std::string(id) + ": missing bank owner source");
  }

  std::expected<void, std::string> Resource(
      std::string_view id, Content::ConverterVersion converter) {
    if (!visited_.emplace(std::string(id), std::string(converter.name))
             .second) {
      return {};
    }
    if (auto added = Registration(id, converter); !added) {
      return added;
    }
    if (converter.name == kArchetype.name) return Archetype(id);
    if (converter.name == kAnimation.name) return Animation(id);
    if (converter.name == kModel.name) {
      auto model = Content::LoadCharacterModelDefinition(store_, id);
      if (!model) return std::unexpected(model.error());
      return Body(**model);
    }
    auto weapon = Content::LoadWeaponModelDefinition(store_, id);
    if (!weapon) return std::unexpected(weapon.error());
    return Source({(*weapon)->source, (*weapon)->source_sha256});
  }

  std::expected<void, std::string> Reference(const Content::ColumnSpec& column,
                                             std::string_view id) {
    if (column.type != Content::ColumnType::kReference || id.empty() ||
        Content::IsExplicitNoneReference(column, id)) {
      return {};
    }
    for (const auto& [table, converter] : kResourceTables) {
      if (column.references == table) return Resource(id, converter);
    }
    return {};
  }

  std::expected<void, std::string> References(
      std::span<const EnemySourceTable> tables) {
    for (const auto& table : tables) {
      const auto& spec = table.source.spec;
      for (const auto& row : table.rows) {
        auto checked = Content::ReadTableRow(spec, row, spec.name, 1);
        if (!checked) return std::unexpected(checked.error());
        for (std::size_t at = 0; at < spec.columns.size(); ++at) {
          if (auto added = Reference(spec.columns[at], row[at]); !added) {
            return added;
          }
        }
      }
    }
    return {};
  }

  const Content::DataStore& store_;
  Content::EnemyCatalogResourceScope resources_;
  SourceHashes hashes_;
  std::map<std::string, std::string> sources_;
  std::set<std::pair<std::string, std::string>> visited_;
};

}  // namespace

std::expected<std::vector<Content::SourceDependency>, std::string>
CollectEnemyGraphDependencies(const Content::DataStore& store,
                              const EnemySourceCollection& sources,
                              const EnemyGraphResources& resources,
                              const ImportedEnemyGraph& graph) {
  return DependencyCollector(store, resources.items)
      .Run(sources, resources, graph);
}

}  // namespace VS::Extract
