// Hand-maintained (tools/port/owned.csv).
#include "Menu/AreaScene.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/AreaMapLoading.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"

namespace VS::Menu::map {
namespace {
constexpr std::int32_t kHalfMinimum = std::numeric_limits<std::int16_t>::min();
constexpr std::int32_t kHalfMaximum = std::numeric_limits<std::int16_t>::max();
constexpr std::uint32_t kHalfLimit = std::numeric_limits<std::int16_t>::max();

[[nodiscard]] bool FitsHalf(std::int32_t value) {
  return value >= kHalfMinimum && value <= kHalfMaximum;
}

[[nodiscard]] std::expected<std::vector<MapVertex>, std::string> VerticesOf(
    const Content::AreaMapRoom& room, std::string_view where) {
  std::vector<MapVertex> vertices;
  vertices.reserve(room.vertices.size());
  for (const Content::AreaMapVertex& vertex : room.vertices) {
    if (!FitsHalf(vertex.x) || !FitsHalf(vertex.y) || !FitsHalf(vertex.z)) {
      return std::unexpected(
          std::format("{}: a vertex lies outside 16 bits", where));
    }
    vertices.push_back({.x = static_cast<std::int16_t>(vertex.x),
                        .y = static_cast<std::int16_t>(vertex.y),
                        .z = static_cast<std::int16_t>(vertex.z)});
  }
  return vertices;
}

// An exit's label names its destination area's scene.
[[nodiscard]] std::expected<std::vector<RoomMarker>, std::string> MarkersOf(
    const Content::AreaMapCatalog& catalog, const Content::AreaMapRoom& room,
    std::string_view where) {
  std::vector<RoomMarker> markers;
  markers.reserve(room.markers.size());
  for (const Content::AreaMapMarker& marker : room.markers) {
    std::uint8_t label = kNoAreaLabel;
    if (marker.leads_to) {
      const Content::AreaMap* destination = catalog.Find(*marker.leads_to);
      if (destination == nullptr || destination->scene >= kNoAreaLabel) {
        return std::unexpected(std::format("{}: exit to {} has no label", where,
                                           *marker.leads_to));
      }
      label = static_cast<std::uint8_t>(destination->scene);
    }
    markers.push_back({.vertex = marker.vertex,
                       .label_id = label,
                       .flags = marker.kinds,
                       .door_state = marker.door_state});
  }
  return markers;
}

// BACK steps to the room whose NEXT is this one.
[[nodiscard]] std::vector<RoomLink> LinksOf(const Content::AreaMap& area) {
  std::vector<RoomLink> links(area.rooms.size());
  for (std::size_t index = 0; index < area.rooms.size(); ++index) {
    const auto& next = area.rooms[index].next;
    if (!next || *next >= links.size()) continue;
    links[index].next = static_cast<std::int16_t>(*next);
    links[*next].previous = static_cast<std::int16_t>(index);
  }
  return links;
}
}  // namespace

std::expected<AreaScene, std::string> AreaScene::Build(
    std::shared_ptr<const Content::AreaMapCatalog> catalog,
    std::uint32_t scene) {
  if (catalog == nullptr) return std::unexpected("area scene: no catalog");
  const Content::AreaMap* area = catalog->FindScene(scene);
  if (area == nullptr) {
    return std::unexpected(std::format("area scene: no area {}", scene));
  }
  if (area->rooms.size() > kHalfLimit) {
    return std::unexpected(std::format("{}: too many rooms", area->id));
  }
  AreaScene built;
  const std::size_t count = area->rooms.size();
  built.rooms_.reserve(count);
  built.vertices_.reserve(count);
  built.markers_.reserve(count);
  built.names_.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    const Content::AreaMapRoom& room = area->rooms[index];
    const std::string where = std::format("{} room {}", area->id, index);
    if (room.zone > kHalfLimit || room.slot >= kHalfLimit) {
      return std::unexpected(
          std::format("{}: zone or slot outside 16 bits", where));
    }
    built.rooms_.push_back(
        {.visited = 0,
         .zone_id = static_cast<std::int16_t>(room.zone),
         .map_id = static_cast<std::int16_t>(room.slot + 1)});
    auto vertices = VerticesOf(room, where);
    if (!vertices) return std::unexpected(vertices.error());
    built.vertices_.push_back(std::move(*vertices));
    auto markers = MarkersOf(*catalog, room, where);
    if (!markers) return std::unexpected(markers.error());
    built.markers_.push_back(std::move(*markers));
    if (!room.name) {
      built.names_.emplace_back();
      continue;
    }
    auto name = Content::ParseNativeText(*room.name, where);
    if (!name) return std::unexpected(name.error());
    for (std::size_t i = 0; i < name->size(); ++i) {
      const auto& token = (*name)[i];
      if (token.kind == Content::TextTokenKind::kNewline ||
          token.kind == Content::TextTokenKind::kArgument ||
          (token.kind == Content::TextTokenKind::kGlyph &&
           !Content::VariableFontCell(token.identity))) {
        return std::unexpected(std::format(
            "{}: invalid room name token {} '{}'", where, i, token.identity));
      }
    }
    built.names_.emplace_back(std::move(*name));
  }
  built.views_.reserve(count);
  for (std::vector<MapVertex>& vertices : built.vertices_) {
    built.views_.emplace_back(vertices);
  }
  built.links_ = LinksOf(*area);
  built.area_ = area;
  built.catalog_ = std::move(catalog);
  return built;
}

RoomPlan AreaScene::Plan(std::size_t room) const {
  const Content::AreaMapRoom& source = area_->rooms.at(room);
  return {.vertices = vertices_.at(room),
          .triangles = source.triangles,
          .quads = source.quads,
          .outlines = source.outlines,
          .dim_edges = source.dim_edges,
          .markers = markers_.at(room)};
}

const Content::NativeText* AreaScene::Name(std::size_t room) const {
  if (room >= names_.size() || !names_[room]) return nullptr;
  return &*names_[room];
}

}  // namespace VS::Menu::map
