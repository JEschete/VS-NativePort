#include "Content/AreaMapLoading.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EventReferences.hpp"
#include "Content/ImageFiles.hpp"

namespace VS::Content {
namespace {

constexpr std::string_view kRerunAreas = " (run VS.Extract areas <dir>)";

std::expected<std::shared_ptr<const AreaMapCatalog>, std::string> ReadAreaMaps(
    const DataStore& store, const RoomReferences& references) {
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected(std::format("no conversion manifest publishes {}{}",
                                       kAreaMapConverter.name, kRerunAreas));
  }
  const ImageFileReader read = DirectoryFileReader(store.Root());
  std::vector<AreaMap> areas;
  for (const ConversionOutput& output : manifest->outputs) {
    if (output.converter != kAreaMapConverter.name) continue;
    const std::string path = AreaMapPath(output.id);
    if (std::ranges::find(output.files, path) == output.files.end()) {
      return std::unexpected(std::format("{} does not publish {}{}", output.id,
                                         path, kRerunAreas));
    }
    if (auto current = store.RequireConversion(output.id, kAreaMapConverter);
        !current) {
      return std::unexpected(current.error() + std::string(kRerunAreas));
    }
    auto bytes = read(path);
    if (!bytes) {
      return std::unexpected(
          std::format("cannot read {}{}", path, kRerunAreas));
    }
    auto area = ParseAreaMapDocument(*bytes, path, references);
    if (!area) return std::unexpected(area.error());
    if (area->id != output.id) {
      return std::unexpected(std::format("{}: its id is '{}'; expected '{}'",
                                         path, area->id, output.id));
    }
    areas.push_back(*std::move(area));
  }
  if (areas.empty()) {
    return std::unexpected(std::format("no {} output publishes an area{}",
                                       kAreaMapConverter.name, kRerunAreas));
  }
  auto catalog = AreaMapCatalog::Build(std::move(areas));
  if (!catalog) return std::unexpected(catalog.error());
  return std::make_shared<const AreaMapCatalog>(*std::move(catalog));
}

}  // namespace

std::expected<AreaMapCatalog, std::string> AreaMapCatalog::Build(
    std::vector<AreaMap> areas) {
  std::ranges::sort(areas, {}, &AreaMap::scene);
  std::set<std::string, std::less<>> ids;
  for (std::size_t index = 0; index < areas.size(); ++index) {
    if (index > 0 && areas[index - 1].scene == areas[index].scene) {
      return std::unexpected(std::format("{} and {} are both scene {}",
                                         areas[index - 1].id, areas[index].id,
                                         areas[index].scene));
    }
    if (!ids.insert(areas[index].id).second) {
      return std::unexpected(
          std::format("two areas are named '{}'", areas[index].id));
    }
  }
  for (const AreaMap& area : areas) {
    for (const AreaMapRoom& room : area.rooms) {
      for (const AreaMapMarker& marker : room.markers) {
        if (marker.leads_to && !ids.contains(*marker.leads_to)) {
          return std::unexpected(std::format(
              "{}: an exit of zone {} slot {} leads to '{}', which is not an "
              "area",
              area.id, room.zone, room.slot, *marker.leads_to));
        }
      }
    }
  }
  AreaMapCatalog catalog;
  catalog.areas_ = std::move(areas);
  return catalog;
}

const AreaMap* AreaMapCatalog::FindScene(std::uint32_t scene) const {
  const auto found =
      std::ranges::lower_bound(areas_, scene, {}, &AreaMap::scene);
  return found != areas_.end() && found->scene == scene ? &*found : nullptr;
}

const AreaMap* AreaMapCatalog::Find(std::string_view id) const {
  const auto found = std::ranges::find(areas_, id, &AreaMap::id);
  return found != areas_.end() ? &*found : nullptr;
}

std::expected<std::shared_ptr<const AreaMapCatalog>, std::string> LoadAreaMaps(
    const DataStore& store) {
  // The published maps do not change once the store is open; the rooms they
  // name follow the references, which reload when their tables change.
  struct Cached {
    const DataStore* store = nullptr;
    const ConversionManifest* conversions = nullptr;
    std::shared_ptr<const RoomReferences> references;
    std::shared_ptr<const AreaMapCatalog> catalog;
  };
  auto references = LoadEventReferences(store);
  if (!references) return std::unexpected(references.error());
  static std::mutex mutex;
  static Cached cached;
  const std::scoped_lock lock(mutex);
  if (cached.catalog != nullptr && cached.store == &store &&
      cached.conversions == store.Conversions() &&
      cached.references == *references) {
    return cached.catalog;
  }
  auto catalog = ReadAreaMaps(store, **references);
  if (!catalog) return std::unexpected(catalog.error());
  cached = {.store = &store,
            .conversions = store.Conversions(),
            .references = *std::move(references),
            .catalog = *std::move(catalog)};
  return cached.catalog;
}

}  // namespace VS::Content
