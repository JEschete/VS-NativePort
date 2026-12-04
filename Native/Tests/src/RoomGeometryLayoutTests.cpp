#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

namespace {

namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using content::RoomGeometryGroupCounts;
using content::RoomGeometryLayout;
using content::RoomPolygonKind;
using content::RoomPolygonRef;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedRooms;
using VS::test_support::Required;

// Measured on the configured disc (ASSET_PIPELINE.md §6.3).
constexpr std::size_t kExtractedGeometrySections = 421;
constexpr std::size_t kExtractedGroups = 18'168;
constexpr std::size_t kExtractedTriangles = 145'988;
constexpr std::size_t kExtractedQuads = 337'438;

// Group 0: a triangle and two quads at 0x84; group 1: one quad at 0xFC.
constexpr std::size_t kSampleSize = 0x12C;
constexpr std::size_t kSecondBlock = 0xFC;

RoomGeometryLayout SampleLayout() {
  return RoomGeometryLayout{
      .groups = {{.triangles = 1, .quads = 2}, {.triangles = 0, .quads = 1}}};
}

// The canonical section `layout` describes, its polygons zero.
Bytes Section(const RoomGeometryLayout& layout) {
  Bytes bytes(content::RoomGeometryBytes(layout));
  if (bytes.empty()) return bytes;
  content::mpd::PutU32(bytes, 0,
                       static_cast<std::uint32_t>(layout.groups.size()));
  for (std::uint32_t group = 0; group < layout.groups.size(); ++group) {
    const std::size_t block =
        Required(content::RoomGeometryBlockOffset(layout, group));
    content::mpd::PutU32(bytes,
                         content::RoomGeometryGroupOffset(group) +
                             content::kRoomGeometryBlockOffsetAt,
                         static_cast<std::uint32_t>(block));
    content::mpd::PutU32(bytes, block, layout.groups[group].triangles);
    content::mpd::PutU32(bytes, block + 4, layout.groups[group].quads);
  }
  return bytes;
}

std::string MeasureError(const Bytes& bytes) {
  return ErrorOf(content::MeasureRoomGeometry(bytes));
}

// What the extracted geometry sections hold.
struct GeometryCounts {
  std::size_t sections = 0;
  std::size_t groups = 0;
  std::size_t triangles = 0;
  std::size_t quads = 0;
  std::size_t unmatched = 0;  // polygons whose offset does not map back
};

// Counts `layout`'s polygons and checks each offset maps back to it.
void CountPolygons(const RoomGeometryLayout& layout, GeometryCounts& counts) {
  for (std::uint32_t group = 0; group < layout.groups.size(); ++group) {
    const RoomGeometryGroupCounts& polygons = layout.groups[group];
    counts.triangles += polygons.triangles;
    counts.quads += polygons.quads;
    for (const auto kind :
         {RoomPolygonKind::kTriangle, RoomPolygonKind::kQuad}) {
      const std::uint32_t total = kind == RoomPolygonKind::kTriangle
                                      ? polygons.triangles
                                      : polygons.quads;
      for (std::uint32_t index = 0; index < total; ++index) {
        const RoomPolygonRef polygon{
            .group = group, .kind = kind, .index = index};
        const auto offset = content::RoomPolygonOffset(layout, polygon);
        if (!offset || content::RoomPolygonAt(layout, *offset) != polygon) {
          ++counts.unmatched;
        }
      }
    }
  }
}

}  // namespace

TEST_CASE("Room geometry layouts measure groups and address their polygons",
          "[content-tables][mpd]") {
  const RoomGeometryLayout layout = SampleLayout();
  const Bytes bytes = Section(layout);
  REQUIRE(bytes.size() == kSampleSize);
  CHECK(Required(content::MeasureRoomGeometry(bytes)) == layout);
  CHECK(content::MeasureRoomGeometry({})->groups.empty());
  CHECK(content::RoomGeometryBytes({}) == 0);

  constexpr std::size_t kFirstQuad = 0x84 + 8 + 32;
  constexpr RoomPolygonRef kSecondQuad{
      .group = 0, .kind = RoomPolygonKind::kQuad, .index = 1};
  CHECK(content::RoomPolygonOffset(layout, kSecondQuad) == kFirstQuad + 40);
  CHECK(content::RoomPolygonAt(layout, kFirstQuad + 40) == kSecondQuad);
  CHECK(content::RoomPolygonAt(layout, kSecondBlock + 8) ==
        RoomPolygonRef{.group = 1, .kind = RoomPolygonKind::kQuad, .index = 0});
  CHECK(content::RoomGeometryGroupOffset(1) == 0x44);
  CHECK(content::RoomGeometryGroupAt(layout, 0x44) == 1U);
}

TEST_CASE("Room geometry layouts refuse offsets that are not records",
          "[content-tables][mpd]") {
  const RoomGeometryLayout layout = SampleLayout();
  CHECK(ErrorOf(content::RoomPolygonAt(layout, kSecondBlock)) ==
        "geometry offset 0xfc is not the start of a polygon");
  CHECK(ErrorOf(content::RoomPolygonAt(layout, 0x84 + 8 + 4)) ==
        "geometry offset 0x90 is not the start of a polygon");
  CHECK(ErrorOf(content::RoomGeometryGroupAt(layout, 0x84)) ==
        "geometry offset 0x84 is not the start of a group record");
  CHECK(ErrorOf(content::RoomPolygonOffset(
            layout, {.group = 1, .kind = RoomPolygonKind::kTriangle})) ==
        "geometry group 1 has no triangle 0 (it has 0)");
  CHECK(ErrorOf(content::RoomGeometryBlockOffset(layout, 2)) ==
        "geometry group 2 is past the 2 groups");
}

TEST_CASE("Room geometry sections without the canonical layout are refused",
          "[content-tables][mpd]") {
  const Bytes sample = Section(SampleLayout());
  CHECK(MeasureError(Bytes(2)) ==
        "geometry section is shorter than its group count");
  CHECK(MeasureError(Bytes(4)) == "geometry section has no groups");
  Bytes many = sample;
  content::mpd::PutU32(many, 0, 5);
  CHECK(MeasureError(many) ==
        "geometry section's 5 group records pass its end");
  Bytes moved = sample;
  content::mpd::PutU32(moved, 0x44 + 28, kSecondBlock + 4);
  CHECK(MeasureError(moved) ==
        "geometry group 1 polygon block is at 0x100, not 0xfc where the one "
        "before it ends");
  Bytes grown = sample;
  content::mpd::PutU32(grown, kSecondBlock + 4, 2);
  CHECK(MeasureError(grown) ==
        "geometry group 1's 0 triangles and 2 quads pass the section end");
  Bytes trailing = sample;
  trailing.resize(trailing.size() + 4);
  CHECK(MeasureError(trailing) ==
        "geometry section has 4 bytes after its last polygon block");
}

TEST_CASE("Extracted room geometry sections have the canonical layout",
          "[content-tables][mpd][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("Extracted Native/data is unavailable");
  GeometryCounts counts;
  for (const auto& room : rooms) {
    CAPTURE(room.name);
    const auto geometry =
        content::MpdSection(room.file, content::MpdRoomSection::kGeometry);
    const auto layout = Required(content::MeasureRoomGeometry(geometry));
    CHECK(content::RoomGeometryBytes(layout) == geometry.size());
    counts.sections += layout.groups.empty() ? 0 : 1;
    counts.groups += layout.groups.size();
    CountPolygons(layout, counts);
  }
  CHECK(counts.sections == kExtractedGeometrySections);
  CHECK(counts.groups == kExtractedGroups);
  CHECK(counts.triangles == kExtractedTriangles);
  CHECK(counts.quads == kExtractedQuads);
  CHECK(counts.unmatched == 0);
}
