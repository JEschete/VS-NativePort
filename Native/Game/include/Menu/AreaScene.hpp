#pragma once
// Hand-maintained (tools/port/owned.csv).
// The map terminal's open area (#201): one area map of the content catalog
// (Content/AreaMapLoading.hpp) with what the terminal changes while it is
// open, the rooms' visit marks and their scaled and centred vertices, and
// the encoded room names its text box shows. The terminal restores the visit
// marks from the save state and scales the vertices after building it.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/AreaMapLoading.hpp"
#include "Menu/MapDrawing.hpp"
#include "Menu/MapNavigation.hpp"

namespace VS::Menu::map {

// The label an exit shows when it leads nowhere.
inline constexpr std::uint8_t kNoAreaLabel = 0xFF;

class AreaScene {
 public:
  // Refuses a scene the catalog lacks, a vertex coordinate, zone or slot
  // outside 16 bits and a room name the text codec cannot encode.
  [[nodiscard]] static std::expected<AreaScene, std::string> Build(
      std::shared_ptr<const Content::AreaMapCatalog> catalog,
      std::uint32_t scene);

  AreaScene(const AreaScene&) = delete;
  AreaScene& operator=(const AreaScene&) = delete;
  AreaScene(AreaScene&&) noexcept = default;
  AreaScene& operator=(AreaScene&&) noexcept = default;
  ~AreaScene() = default;

  [[nodiscard]] const Content::AreaMap& Area() const { return *area_; }
  [[nodiscard]] std::uint32_t Scene() const { return area_->scene; }
  // Each room's visit mark, zone and map number (its slot + 1); visits start
  // cleared.
  [[nodiscard]] std::span<MapRoom> Rooms() { return rooms_; }
  [[nodiscard]] std::span<const MapRoom> Rooms() const { return rooms_; }
  // Each room's vertices, which centering and scaling move in place.
  [[nodiscard]] std::span<const RoomVertices> Vertices() const {
    return views_;
  }
  // The NEXT and BACK order; every link is 0 in an area without one.
  [[nodiscard]] std::span<const RoomLink> Links() const { return links_; }
  // Room `room`'s plan for drawing; `room` must be one of Rooms().
  [[nodiscard]] RoomPlan Plan(std::size_t room) const;
  // Room `room`'s encoded name, E7-terminated; null for a room without one
  // or outside Rooms().
  [[nodiscard]] char* Name(std::size_t room);
  // Every encoded name, for releasing a text box that still shows one.
  [[nodiscard]] std::span<const std::byte> NameBytes() const { return names_; }

 private:
  AreaScene() = default;

  std::shared_ptr<const Content::AreaMapCatalog> catalog_;
  const Content::AreaMap* area_ = nullptr;
  std::vector<MapRoom> rooms_;
  std::vector<std::vector<MapVertex>> vertices_;
  std::vector<RoomVertices> views_;
  std::vector<RoomLink> links_;
  std::vector<std::vector<RoomMarker>> markers_;
  std::vector<std::byte> names_;
  std::vector<std::optional<std::size_t>> name_offsets_;
};

}  // namespace VS::Menu::map
