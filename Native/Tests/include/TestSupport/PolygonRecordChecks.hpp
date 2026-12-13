#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Content/JsonText.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Render/ModelGeometry.hpp"
#include "TestSupport/ModelFixtures.hpp"

// The polygon record check the character and weapon cold reads share
// (ShpColdReadTests.cpp, WepColdReadTests.cpp): an edited polygon entry is
// what the game's mesh draws.
namespace VS::test_support {

struct PolygonPlace {
  std::size_t part = 0;
  std::size_t index = 0;
};

[[nodiscard]] inline PolygonPlace PlaceOf(
    std::size_t order, const Content::ShpPolygonCounts& counts) {
  const auto part = Content::ShpPartOf(order, counts);
  REQUIRE(part.has_value());
  PolygonPlace place{.part = static_cast<std::size_t>(*part), .index = order};
  for (std::size_t before = 0; before < place.part; ++before) {
    place.index -= counts.at(before);
  }
  return place;
}

// The polygon's entry from what `mesh`, built from `model`, draws.
[[nodiscard]] inline Content::JsonDocument MeshPolygon(
    const Content::ShpModel& model, const Render::ModelMesh& mesh,
    std::size_t order) {
  const auto counts = Content::ShpPolygonCountsOf(model);
  const PolygonPlace place = PlaceOf(order, counts);
  const auto& face = mesh.parts.at(place.part).at(place.index);
  const Content::ShpPolygonEntry entry{
      .order = order,
      .corners = face.corners,
      .flags = static_cast<std::uint8_t>(face.flags),
      .extra = model.parts.at(place.part).at(place.index).extra};
  return Required(Content::ShpPolygonEntryJson(entry, counts, mesh.colored));
}

// The edited mesh draws the record's polygon entry, the original mesh does
// not, and the polygon's drawn flags change.
inline void CheckPolygonRecord(const Content::JsonDocument& record,
                               const Content::JsonDocument& edited_json,
                               const Content::ShpModel& original,
                               const Render::ModelMesh& before,
                               const Content::ShpModel& edited,
                               const Render::ModelMesh& after) {
  const auto pointer = record.at("record").get<std::string>();
  const Content::JsonDocument& entry =
      edited_json.at(Content::JsonDocument::json_pointer(pointer));
  const auto order = entry.at("order").get<std::size_t>();
  CHECK(MeshPolygon(edited, after, order) == entry);
  CHECK(MeshPolygon(original, before, order) != entry);
  const PolygonPlace place =
      PlaceOf(order, Content::ShpPolygonCountsOf(edited));
  const auto part = static_cast<Content::ShpPart>(place.part);
  CHECK(Content::ShpDrawnFlags(
            static_cast<std::uint8_t>(
                after.parts.at(place.part).at(place.index).flags),
            part) !=
        Content::ShpDrawnFlags(
            static_cast<std::uint8_t>(
                before.parts.at(place.part).at(place.index).flags),
            part));
}

}  // namespace VS::test_support
