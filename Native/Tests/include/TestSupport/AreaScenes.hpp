#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/AreaMapLoading.hpp"
#include "Menu/AreaScene.hpp"

// Authored area maps for the map terminal tests (#201): a catalog of areas and
// the open area the terminal builds from one of them; and the disc files the
// area converter reads, for fixtures that convert their own area map.
namespace VS::test_support {

// Area `scene`, id area.test<scene>, holding `rooms`.
[[nodiscard]] inline Content::AreaMap TestArea(
    std::uint32_t scene, std::vector<Content::AreaMapRoom> rooms) {
  Content::AreaMap area;
  area.id = std::format("area.test{}", scene);
  area.scene = scene;
  area.rooms = std::move(rooms);
  return area;
}

// A room in `zone` at `slot` (map number slot + 1) with `vertices`.
[[nodiscard]] inline Content::AreaMapRoom TestAreaRoom(
    std::uint32_t zone, std::uint32_t slot,
    std::vector<Content::AreaMapVertex> vertices = {}) {
  Content::AreaMapRoom room;
  room.zone = zone;
  room.slot = slot;
  room.vertices = std::move(vertices);
  return room;
}

// Throws std::runtime_error when the catalog refuses `areas`.
[[nodiscard]] inline std::shared_ptr<const Content::AreaMapCatalog>
AreaCatalogOf(std::vector<Content::AreaMap> areas) {
  auto catalog = Content::AreaMapCatalog::Build(std::move(areas));
  if (!catalog) throw std::runtime_error(catalog.error());
  return std::make_shared<const Content::AreaMapCatalog>(*std::move(catalog));
}

// Area `scene` of `catalog` as the terminal opens it; throws
// std::runtime_error when the scene refuses it.
[[nodiscard]] inline Menu::map::AreaScene OpenArea(
    std::shared_ptr<const Content::AreaMapCatalog> catalog,
    std::uint32_t scene) {
  auto built = Menu::map::AreaScene::Build(std::move(catalog), scene);
  if (!built) throw std::runtime_error(built.error());
  return *std::move(built);
}

[[nodiscard]] inline Menu::map::AreaScene OpenArea(Content::AreaMap area) {
  const std::uint32_t scene = area.scene;
  return OpenArea(AreaCatalogOf({std::move(area)}), scene);
}

// MENU/MENU5.PRG as the area converter reads it: only mapNames (G01228, at
// 0x5BFC), which names no area, so every area converts as a placeholder and
// names no zone.
[[nodiscard]] inline std::vector<std::byte> AreaNamesProgram() {
  constexpr std::size_t kAreaNamesAt = 0x5BFC;
  constexpr std::size_t kAreaNamesBytes = 564;
  std::vector<std::byte> program(kAreaNamesAt + kAreaNamesBytes);
  // One scene: its name's halfword offset, which is also the count, then an
  // empty name.
  program[kAreaNamesAt] = std::byte{1};
  program[kAreaNamesAt + 2] = std::byte{0xE7};
  return program;
}

// `markup` as an area map room's 32-byte name slot holds it, layout controls
// first; throws std::runtime_error when the codec refuses it.
[[nodiscard]] inline std::vector<std::byte> AreaRoomNameBytes(
    std::string_view markup) {
  auto name = Content::EncodeAreaRoomName(markup, "test room name");
  if (!name) throw std::runtime_error(name.error());
  return *std::move(name);
}

// The bytes of an area map (SMALL/SCENnnn.ARM) holding one room, zone `zone`'s
// slot `slot`, with no plan or markers, whose name record holds `name`;
// without a name there is no name table.
[[nodiscard]] inline std::vector<std::byte> OneRoomAreaFile(
    std::int16_t zone, std::int16_t slot,
    std::optional<std::span<const std::byte>> name) {
  constexpr std::size_t kNameBytes = 32;
  std::vector<std::byte> bytes;
  const auto put = [&bytes](auto value) {
    const auto raw = std::bit_cast<std::array<std::byte, sizeof(value)>>(value);
    bytes.insert(bytes.end(), raw.begin(), raw.end());
  };
  put(std::uint32_t{1});  // rooms
  // The room record: visited, its payload's size, zone and map number.
  put(std::int32_t{0});
  put(std::uint32_t{24});
  put(zone);
  put(static_cast<std::int16_t>(slot + 1));
  // The payload: no vertices and no primitives of any of the five kinds.
  for (int count = 0; count < 6; ++count) put(std::uint32_t{0});
  if (!name) return bytes;
  if (name->size() > kNameBytes) {
    throw std::runtime_error("the room name exceeds its 32-byte slot");
  }
  std::array<std::byte, kNameBytes> slot_bytes{};
  std::ranges::copy(*name, slot_bytes.begin());
  bytes.insert(bytes.end(), slot_bytes.begin(), slot_bytes.end());
  // The room is its own previous and next room.
  put(std::int16_t{0});
  put(std::int16_t{0});
  return bytes;
}

}  // namespace VS::test_support
