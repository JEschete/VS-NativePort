#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/DataStore.hpp"

// The area maps the map terminal shows (#201): areas/<slug>.json, as the
// conversion manifest publishes them. The data store verified the outputs'
// sources when it opened; a load checks the registrations, each document and
// that every exit leads to a loaded area.
namespace VS::Content {

class AreaMapCatalog {
 public:
  // Refuses two areas with one id or one scene and an exit to an area the
  // catalog lacks.
  [[nodiscard]] static std::expected<AreaMapCatalog, std::string> Build(
      std::vector<AreaMap> areas);

  // By scene.
  [[nodiscard]] std::span<const AreaMap> Areas() const { return areas_; }
  [[nodiscard]] const AreaMap* FindScene(std::uint32_t scene) const;
  [[nodiscard]] const AreaMap* Find(std::string_view id) const;

 private:
  std::vector<AreaMap> areas_;
};

[[nodiscard]] std::expected<std::shared_ptr<const AreaMapCatalog>, std::string>
LoadAreaMaps(const DataStore& store);

}  // namespace VS::Content
