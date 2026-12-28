#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZndFile.hpp"
#include "Field/RoomRendering.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/RoomTextures.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

namespace {

namespace content = VS::Content;
namespace render = VS::Render;
namespace fs = std::filesystem;
using content::RoomPolygonKind;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedRoomFiles;
using VS::test_support::ExtractedRooms;
using VS::test_support::JsonFixture;
using VS::test_support::ParseGltf;
using VS::test_support::ReadModel;
using VS::test_support::Required;

// Palette words: row 224 at column 768, row 225 at column 784.
constexpr std::uint16_t kClutRow0 = 0x3830;
constexpr std::uint16_t kClutRow1 = 0x3871;
constexpr std::uint16_t kWholePage = 8;  // zone texture 0
constexpr std::uint16_t kHalfPage = 9;   // zone texture 2, 128 x 128 texels
constexpr std::uint16_t kBarePage = 10;  // no zone texture
constexpr std::uint16_t kAddBlend = 0x20;
constexpr std::uint8_t kWholeExtent = 255;
constexpr std::uint8_t kHalfExtent = 127;
constexpr std::uint32_t kPaletteImage = 1;

std::vector<content::RoomZoneTexture> Textures() {
  using content::RoomZoneTexture;
  using content::TimRect;
  return {
      RoomZoneTexture{
          .index = 0,
          .rect = TimRect{.x = 512, .y = 0, .width = 64, .height = 256}},
      RoomZoneTexture{
          .index = kPaletteImage,
          .rect = TimRect{.x = 768, .y = 224, .width = 256, .height = 3}},
      RoomZoneTexture{
          .index = 2,
          .rect = TimRect{.x = 576, .y = 0, .width = 32, .height = 128}},
  };
}

std::vector<content::TimBlock> CroppedZone() {
  return {{{516, 2, 3, 1}, {0x4321, 0x5678, 0xABCD}},
          {{784, 225, 16, 1}, std::vector<std::uint16_t>(16, 0x801F)}};
}

render::DrawPolygon CroppedTriangle() {
  render::DrawPolygon draw;
  draw.material = {.gouraud = true,
                   .textured = true,
                   .semi_transparent = true,
                   .page = {kWholePage | kAddBlend},
                   .palette = {kClutRow1}};
  draw.corners[0].u = 16;
  draw.corners[1].u = 19;
  draw.corners[2].u = 27;
  for (auto& corner : draw.corners) corner.v = 2;
  return draw;
}

TEST_CASE(
    "Room draws retain local texels and animated colors across zone "
    "replacement",
    "[room-textures]") {
  auto zone = Required(render::RoomTextures::Create(CroppedZone()));
  auto draw = CroppedTriangle();
  Required(zone.Bind(draw));
  if (!draw.material.native_texture) FAIL("missing image binding");
  const auto& material = *draw.material.native_texture;
  CHECK(material.blend == render::BlendMode::kAdd);
  CHECK((draw.corners[0].u == 0 && draw.corners[1].u == 3 &&
         draw.corners[2].u == 11 && draw.corners[0].v == 0));
  const auto& image = material.texture->Image();
  CHECK(image.indices ==
        std::vector<std::uint8_t>{1, 2, 3, 4, 8, 7, 6, 5, 13, 12, 11, 10});
  CHECK(image.palettes.at(material.palette_row).at(1) == 0x801F);
  std::array<render::ClutRowColors, render::kRoomClutRowCount> colors{};
  colors[1][17] = 0x03E0;
  Required(zone.Refresh(colors));
  Required(zone.Copy({516, 2, 2, 1}, 517, 2));
  zone = Required(render::RoomTextures::Create(CroppedZone()));
  CHECK(image.palettes.at(material.palette_row).at(1) == 0x03E0);
  CHECK(image.indices ==
        std::vector<std::uint8_t>{1, 2, 3, 4, 1, 2, 3, 4, 8, 7, 6, 5});
  auto fresh = CroppedTriangle();
  Required(zone.Bind(fresh));
  CHECK(fresh.material.native_texture != draw.material.native_texture);
}

TEST_CASE("Zone gimmicks share texels without sharing slot or pulse colors",
          "[room-textures][gimmick-override]") {
  std::array<std::uint16_t, content::kRoomPaletteColors> colors{};
  auto absent = Required(render::RoomTextures::Create(CroppedZone()));
  CHECK_FALSE(absent.BindGimmick(0, false, colors));
  const content::TimBlock image{{384, 0, 1, 1}, {0x1111}};
  auto zone = Required(render::RoomTextures::Create(std::span(&image, 1)));
  CHECK_FALSE(zone.BindGimmick(16, false, colors));
  colors[1] = 0x801F;
  const auto first = Required(zone.BindGimmick(0, false, colors));
  colors[1] = 0x83E0;
  const auto other = Required(zone.BindGimmick(15, false, colors));
  colors[1] = 0xFC00;
  const auto pulse = Required(zone.BindGimmick(0, true, colors));
  CHECK(first.texture == other.texture);
  CHECK(pulse.texture == first.texture);
  zone = {};
  const auto& retained = first.texture->Image().palettes;
  CHECK(retained.at(first.palette_row).at(1) == 0x801F);
  CHECK(retained.at(other.palette_row).at(1) == 0x83E0);
  CHECK(retained.at(pulse.palette_row).at(1) == 0xFC00);
}

TEST_CASE("Missing room sources cannot bind, partially copy or corrupt a draw",
          "[room-textures]") {
  auto images = CroppedZone();
  auto zone = Required(render::RoomTextures::Create(images));
  images[0].words.pop_back();
  CHECK_FALSE(render::RoomTextures::Create(images));
  CHECK_FALSE(zone.Copy({516, 2, 2, 1}, 518, 2));
  auto draw = CroppedTriangle();
  draw.corners[2].u = 28;
  const auto before = draw;
  CHECK_FALSE(zone.Bind(draw));
  CHECK(draw == before);
  draw = CroppedTriangle();
  draw.corners[0].u += 256;
  CHECK_FALSE(zone.Bind(draw));
  draw = CroppedTriangle();
  draw.material.palette.word = kClutRow0;
  CHECK_FALSE(zone.Bind(draw));
  draw = CroppedTriangle();
  Required(zone.Bind(draw));
  if (!draw.material.native_texture) FAIL("missing image binding");
  CHECK(content::PackedWords(draw.material.native_texture->texture->Image()) ==
        CroppedZone().front().words);
}

std::string ImageId(std::int64_t index) {
  return std::format("image.map.zone009.{:02}", index);
}

content::RoomReferences References(
    std::span<const content::RoomZoneTexture> textures) {
  content::RoomReferences references;
  for (const content::RoomZoneTexture& texture : textures) {
    Required(references.Add("image", texture.index, ImageId(texture.index)));
  }
  return references;
}

content::RoomPolygon Polygon(std::span<const content::RoomVector> corners,
                             std::uint16_t page, std::uint16_t clut,
                             std::uint8_t extent) {
  content::RoomPolygon polygon;
  for (std::size_t corner = 0; corner < corners.size(); ++corner) {
    polygon.corners.at(corner) = corners[corner];
    polygon.uvs.at(corner) =
        content::RoomUv{.u = (corner & 1U) != 0 ? extent : std::uint8_t{0},
                        .v = (corner & 2U) != 0 ? extent : std::uint8_t{3}};
    polygon.colors.at(corner) =
        content::RoomColor{.r = 128,
                           .g = static_cast<std::uint8_t>(64 * corner),
                           .b = static_cast<std::uint8_t>(255 - corner)};
  }
  polygon.texture_page = page;
  polygon.clut = clut;
  return polygon;
}

content::RoomGeometryGroup FirstGroup() {
  content::RoomGeometryGroup group;
  group.facing_mask = 0x0F;
  group.flags.camera_facing = true;
  group.flags.subdivision = 2;
  group.depth_bias = -5;
  group.origin = {100, -200, 300};
  group.angles = {0, 1024, 0};
  const std::array<content::RoomVector, 3> triangle{
      content::RoomVector{0, 0, 0}, {64, 0, 0}, {0, -64, 8}};
  group.triangles.push_back(
      Polygon(triangle, kWholePage, kClutRow0, kWholeExtent));
  group.triangles.back().double_sided = true;
  const std::array<content::RoomVector, 4> quad{content::RoomVector{-8, 0, 16},
                                                {1008, 0, 16},
                                                {-8, -1024, 16},
                                                {1008, -1024, 24}};
  group.quads.push_back(
      Polygon(quad, kWholePage | kAddBlend, kClutRow1, kWholeExtent));
  group.quads.back().semi_transparent = true;
  return group;
}

// Whole-unit corners at the ends of a halfword.
content::RoomGeometryGroup SecondGroup() {
  content::RoomGeometryGroup group;
  group.flags.hidden = true;
  group.flags.full_precision = true;
  group.flags.disabled = true;
  group.flags.third_person_only = true;
  group.depth_bias = 300;
  group.origin = {-32768, 32767, 0};
  group.angles = {-100, 200, 4095};
  const std::array<content::RoomVector, 3> triangle{
      content::RoomVector{1000, -2000, 3000},
      {1127, -2128, 3000},
      {1000, -2000, 2873}};
  group.triangles.push_back(
      Polygon(triangle, kHalfPage, kClutRow0, kHalfExtent));
  const std::array<content::RoomVector, 4> quad{
      content::RoomVector{-32768, 32767, 0},
      {-32641, 32767, 0},
      {-32768, 32640, 0},
      {-32641, 32640, 5}};
  group.quads.push_back(Polygon(quad, kBarePage, kClutRow1, kWholeExtent));
  return group;
}

content::RoomGeometry SampleGeometry() {
  content::RoomGeometry geometry;
  geometry.groups.push_back(FirstGroup());
  geometry.groups.push_back(SecondGroup());
  content::RoomGeometryGroup empty;
  empty.origin = {1, 2, 3};
  geometry.groups.push_back(empty);
  return geometry;
}

content::RoomGeometryImport SampleImport() {
  using content::RoomGroupViewInit;
  return {.groups = {{.flag_0200 = false, .view = RoomGroupViewInit::kIdentity},
                     {.flag_0200 = true, .view = RoomGroupViewInit::kIdentity},
                     {.flag_0200 = false, .view = RoomGroupViewInit::kZero}}};
}

content::MpdFile Encoded(const content::RoomGeometry& geometry,
                         const content::RoomGeometryImport* import) {
  content::MpdFile file;
  Required(content::EncodeRoomGeometry(geometry, import, file));
  return file;
}

std::span<std::byte> GeometrySection(content::MpdFile& file) {
  return VS::test_support::RoomSection(file,
                                       content::MpdRoomSection::kGeometry);
}

// The room fixture `name` in Native/Tests/data/rooms.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("rooms/{}", name));
}

content::RoomGeometryGltfSpec Spec(
    std::span<const content::RoomZoneTexture> textures) {
  return {.textures = textures,
          .image_uri = [](std::uint32_t image, std::uint16_t clut) {
            return std::format("../../images/map/zone009/{}",
                               content::RoomBoundImageName(image, clut));
          }};
}

content::ImageFile& FileNamed(std::vector<content::ImageFile>& files,
                              std::string_view name) {
  const auto found = std::ranges::find(files, name, &content::ImageFile::name);
  REQUIRE(found != files.end());
  return *found;
}

void PutGltf(std::vector<content::ImageFile>& files,
             const content::JsonDocument& gltf) {
  const std::string text = content::FormatJsonText(gltf);
  const auto bytes = std::as_bytes(std::span(text));
  FileNamed(files, content::kRoomGeometryGltf)
      .bytes.assign(bytes.begin(), bytes.end());
}

std::expected<content::RoomGeometry, std::string> ReadBack(
    const std::vector<content::ImageFile>& files,
    std::span<const content::RoomZoneTexture> textures) {
  const content::JsonDocument json{{"model", "geometry.gltf"}};
  return content::RoomGeometryOf(json, References(textures), "room.json",
                                 content::FileListReader(files), textures);
}

TEST_CASE("Room geometry encodes and decodes its groups and polygons",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometry geometry = SampleGeometry();
  const content::RoomGeometryImport import = SampleImport();
  content::MpdFile file = Encoded(geometry, &import);
  const auto decoded = Required(content::DecodeRoomGeometry(file));
  CHECK(decoded.records == geometry);
  CHECK(decoded.import == import);
  CHECK(content::RoomGeometryLayoutOf(geometry) ==
        Required(content::MeasureRoomGeometry(GeometrySection(file))));
  CHECK(
      content::FindRoomPolygon(
          geometry, {.group = 1, .kind = RoomPolygonKind::kQuad, .index = 0}) ==
      &geometry.groups[1].quads[0]);
  CHECK(content::FindRoomPolygon(geometry, {.group = 1,
                                            .kind = RoomPolygonKind::kQuad,
                                            .index = 1}) == nullptr);
  CHECK(content::FindRoomPolygon(geometry, {.group = 3,
                                            .kind = RoomPolygonKind::kTriangle,
                                            .index = 0}) == nullptr);
}

TEST_CASE("Room geometry without its import has identity views",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometry geometry = SampleGeometry();
  // Without the import: identity views and no flag 0x200.
  const content::MpdFile plain = Encoded(geometry, nullptr);
  const auto canonical = Required(content::DecodeRoomGeometry(plain));
  CHECK(canonical.records == geometry);
  const content::RoomGeometryImport defaults{
      .groups = std::vector(3, content::RoomGeometryGroupImport{})};
  CHECK(canonical.import == defaults);
}

TEST_CASE("Room geometry without groups leaves no section",
          "[content-tables][mpd][room-geom]") {
  // No groups: a placeholder stays one, a room's section empties.
  content::MpdFile placeholder;
  Required(content::EncodeRoomGeometry({}, nullptr, placeholder));
  CHECK_FALSE(placeholder.room.has_value());
  CHECK(Required(content::DecodeRoomGeometry(placeholder)) ==
        content::RoomGeometryDecoded{});
  const content::RoomGeometryImport import = SampleImport();
  content::MpdFile file = Encoded(SampleGeometry(), &import);
  Required(content::EncodeRoomGeometry({}, nullptr, file));
  CHECK(GeometrySection(file).empty());
  CHECK(Required(content::DecodeRoomGeometry(file)) ==
        content::RoomGeometryDecoded{});
}

// The group record and polygon record offsets in the sample's section.
struct SampleOffsets {
  std::size_t first_group = 0;
  std::size_t third_group = 0;
  std::size_t first_triangle = 0;
  std::size_t first_quad = 0;
  std::size_t second_quad = 0;
};

SampleOffsets OffsetsOf(const content::RoomGeometry& geometry) {
  const content::RoomGeometryLayout layout =
      content::RoomGeometryLayoutOf(geometry);
  const auto at = [&layout](std::uint32_t group, RoomPolygonKind kind) {
    return Required(content::RoomPolygonOffset(
        layout, {.group = group, .kind = kind, .index = 0}));
  };
  return {.first_group = content::RoomGeometryGroupOffset(0),
          .third_group = content::RoomGeometryGroupOffset(2),
          .first_triangle = at(0, RoomPolygonKind::kTriangle),
          .first_quad = at(0, RoomPolygonKind::kQuad),
          .second_quad = at(1, RoomPolygonKind::kQuad)};
}

TEST_CASE("The room geometry decoder names the record at fault",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometry geometry = SampleGeometry();
  const SampleOffsets at = OffsetsOf(geometry);
  struct Edit {
    std::size_t offset;
    std::vector<std::uint8_t> bytes;
    std::string error;
  };
  const std::vector<Edit> edits{
      {at.first_triangle + 15,
       {0x30},
       "geometry group 0 triangle 0: command 0x30 is not a textured, shaded "
       "polygon"},
      {at.first_quad + 15,
       {0x36},
       "geometry group 0 quad 0: command 0x36 draws a triangle"},
      {at.first_triangle + 30,
       {0x08, 0x01},
       "geometry group 0 triangle 0: texture page word 0x0108 is not a 4-bit "
       "page at y 0"},
      {at.first_triangle + 26,
       {0xF0, 0x38},
       "geometry group 0 triangle 0: palette word 0x38f0 is on VRAM row 227; "
       "room palettes are rows 224 to 226"},
      {at.third_group + 40,
       {0x01},
       "geometry group 2: the view bytes +32 to +63 are neither the identity "
       "nor zero"},
      {at.first_group + 6,
       {0x01, 0x00},
       "geometry group 0: origin x 0x00010064 is not a sign-extended "
       "halfword"},
      {at.second_quad + 6,
       {0xFF},
       "geometry group 1 quad 0: corner 1 x is -32769, which wraps past a "
       "halfword"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.error);
    content::MpdFile file = Encoded(geometry, nullptr);
    const std::span<std::byte> section = GeometrySection(file);
    for (std::size_t index = 0; index < edit.bytes.size(); ++index) {
      section[edit.offset + index] = std::byte{edit.bytes[index]};
    }
    CHECK(ErrorOf(content::DecodeRoomGeometry(file)) == edit.error);
  }
}

TEST_CASE("Room geometry refuses words the game does not draw",
          "[content-tables][mpd][room-geom]") {
  struct Edit {
    std::function<void(content::RoomGeometry&)> apply;
    std::string error;
  };
  const std::vector<Edit> edits{
      {[](auto& g) { g.groups[0].triangles[0].texture_page |= 0x40; },
       "geometry group 0 triangle 0: texture page word 0x0048 has a blend "
       "but the polygon is opaque"},
      {[](auto& g) { g.groups[0].triangles[0].clut |= 0x8000; },
       "geometry group 0 triangle 0: palette word 0xb830 sets bit 15"},
      {[](auto& g) { g.groups[0].triangles[0].clut = 0x382F; },
       "geometry group 0 triangle 0: palette word 0x382f is at VRAM column "
       "752; room palettes start at column 768"},
      {[](auto& g) { g.groups[0].triangles[0].corners[3] = {0, 0, 1}; },
       "geometry group 0 triangle 0: a triangle's fourth corner, UV and "
       "colour must be zero"},
      {[](auto& g) { g.groups[0].flags.subdivision = 4; },
       "geometry group 0: subdivision 4 is past 3"},
      {[](auto& g) { g.groups[1].quads[0].corners[0][0] = -32769; },
       "geometry group 1 quad 0: corner 0 x -32769 is past a halfword"},
      {[](auto& g) { g.groups[2].origin[0] = 40000; },
       "geometry group 2: origin x 40000 is past a halfword (-32768 to "
       "32767)"},
      {[](auto& g) { g.groups[2].angles[2] = -32769; },
       "geometry group 2: angle z -32769 is past a halfword (-32768 to "
       "32767)"},
      {[](auto& g) { g.groups[2].depth_bias = 32768; },
       "geometry group 2: depth bias 32768 is past a halfword"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.error);
    content::RoomGeometry geometry = SampleGeometry();
    edit.apply(geometry);
    CHECK(ErrorOf(content::ValidateRoomGeometry(geometry)) == edit.error);
    content::MpdFile file;
    CHECK(ErrorOf(content::EncodeRoomGeometry(geometry, nullptr, file)) ==
          edit.error);
    const auto textures = Textures();
    CHECK(ErrorOf(content::RoomGeometryFiles(geometry, References(textures),
                                             Spec(textures))) == edit.error);
  }
}

TEST_CASE("The room geometry encoder refuses what the room file cannot hold",
          "[content-tables][mpd][room-geom]") {
  struct Edit {
    std::function<void(content::RoomGeometry&)> apply;
    std::string error;
  };
  const std::vector<Edit> edits{
      {[](auto& g) { g.groups[0].triangles[0].corners[1][0] = 65; },
       "geometry group 0 triangle 0: corner 1 is 65 from corner 0 on x; "
       "outside full_precision groups that must be a multiple of 8"},
      {[](auto& g) { g.groups[0].quads[0].corners[3][1] = -1040; },
       "geometry group 0 quad 0: corner 3 is -1040 from corner 0 on y; the "
       "room file holds -1024 to 1016"},
      {[](auto& g) { g.groups[1].triangles[0].corners[1][0] = 1128; },
       "geometry group 1 triangle 0: corner 1 is 128 from corner 0 on x; the "
       "room file holds -128 to 127"},
      {[](auto& g) { g.groups.resize(content::kRoomGeometryGroupLimit + 1); },
       "geometry has 4097 groups; the room file holds at most 4096"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.error);
    content::RoomGeometry geometry = SampleGeometry();
    edit.apply(geometry);
    content::MpdFile file;
    CHECK(ErrorOf(content::EncodeRoomGeometry(geometry, nullptr, file)) ==
          edit.error);
  }
  content::RoomGeometryImport short_import = SampleImport();
  short_import.groups.pop_back();
  content::MpdFile file;
  CHECK(ErrorOf(content::EncodeRoomGeometry(SampleGeometry(), &short_import,
                                            file)) ==
        "geometry import has 2 groups; the geometry has 3");
}

TEST_CASE("Room polygons bind to the zone textures they sample",
          "[content-tables][mpd][room-geom]") {
  using content::RoomBoundPolygon;
  using content::RoomPaletteBinding;
  using content::RoomTextureBinding;
  const content::RoomGeometry geometry = SampleGeometry();
  const auto textures = Textures();
  const auto bound = Required(content::BindRoomGeometry(geometry, textures));
  const RoomPaletteBinding row0{.image = kPaletteImage, .row = 0, .first = 0};
  const RoomPaletteBinding row1{.image = kPaletteImage, .row = 1, .first = 16};
  const std::vector<RoomBoundPolygon> expected{
      {.polygon = {.group = 0, .kind = RoomPolygonKind::kTriangle, .index = 0},
       .binding = {.image = 0, .page = kWholePage, .palette = row0}},
      {.polygon = {.group = 0, .kind = RoomPolygonKind::kQuad, .index = 0},
       .binding = {.image = 0, .page = kWholePage, .palette = row1}},
      {.polygon = {.group = 1, .kind = RoomPolygonKind::kTriangle, .index = 0},
       .binding = {.image = 2, .page = kHalfPage, .palette = row0}},
      {.polygon = {.group = 1, .kind = RoomPolygonKind::kQuad, .index = 0},
       .binding = {.image = std::nullopt, .page = kBarePage, .palette = row1}},
  };
  CHECK(bound == expected);
  CHECK(content::RoomBoundImageName(1, 0x38B0) == "01-38B0.png");

  const content::RoomPolygon& half = geometry.groups[1].triangles[0];
  auto overlapping = textures;
  overlapping.push_back({.index = 3, .rect = textures[0].rect});
  CHECK(ErrorOf(content::BindRoomGeometry(geometry, overlapping)) ==
        "geometry group 0 triangle 0: zone textures 0 and 3 both hold its "
        "texels");
  const std::vector<content::RoomZoneTexture> straddling{
      textures[1],
      {.index = 5, .rect = {.x = 544, .y = 0, .width = 64, .height = 256}}};
  CHECK(ErrorOf(content::BindRoomPolygon(half, RoomPolygonKind::kTriangle,
                                         straddling)) ==
        "zone texture 5 at VRAM column 544 holds its texels but is not in "
        "texture page 9");
  const std::vector<content::RoomZoneTexture> no_palette{textures[0],
                                                         textures[2]};
  CHECK(ErrorOf(content::BindRoomPolygon(half, RoomPolygonKind::kTriangle,
                                         no_palette)) ==
        "palette word 0x3830 names VRAM (768, 224), which no zone texture "
        "holds");
}

TEST_CASE("The room geometry glTF model writes and reads the sample",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometry geometry = SampleGeometry();
  const auto textures = Textures();
  const content::RoomReferences references = References(textures);
  const auto files = Required(
      content::RoomGeometryFiles(geometry, references, Spec(textures)));
  REQUIRE(files.size() == 2);
  CHECK(files[0].name == content::kRoomGeometryGltf);
  CHECK(files[1].name == content::kRoomGeometryBuffer);
  const content::JsonDocument json =
      Required(content::RoomGeometryJson(geometry, references));
  CHECK(json == Fixture("room-geometry.json"));
  CHECK(ParseGltf(files[0].bytes) == Fixture("room-geometry.gltf"));
  CHECK(Required(ReadBack(files, textures)) == geometry);
}

// At an eighth's own yaw the game's facing mask is that eighth's bit alone, so
// a group culled there is the one whose model lists that yaw.
TEST_CASE("A culled camera yaw is the eighth the game tests at that yaw",
          "[content-tables][mpd][room-geom]") {
  constexpr int kEighthOfTurn = 512;
  const auto textures = Textures();
  const content::RoomReferences references = References(textures);
  for (std::uint32_t eighth = 0; eighth < content::kRoomCameraEighths;
       ++eighth) {
    CAPTURE(eighth);
    content::RoomGeometry geometry = SampleGeometry();
    geometry.groups.at(0).facing_mask = static_cast<std::uint8_t>(
        content::kRoomAllFacings ^
        VS::Field::RoomViewFacingMask(static_cast<int>(eighth) *
                                      kEighthOfTurn));
    const auto files = Required(
        content::RoomGeometryFiles(geometry, references, Spec(textures)));
    const content::JsonDocument gltf = ParseGltf(files[0].bytes);
    CHECK(gltf["nodes"][1]["extras"]["vs"]["culled_camera_yaws"] ==
          content::JsonDocument::array({content::RoomCameraYaw(eighth)}));
    CHECK(Required(ReadBack(files, textures)) == geometry);
  }
}

TEST_CASE("The room geometry import form writes and reads the sample",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometryImport import = SampleImport();
  const content::JsonDocument import_json =
      content::RoomGeometryImportJson(import);
  CHECK(import_json == Fixture("room-geometry-import.json"));
  CHECK(Required(content::RoomGeometryImportOf(import_json, "import.json")) ==
        import);
}

TEST_CASE("The room geometry glTF model without previews has no textures",
          "[content-tables][mpd][room-geom]") {
  const content::RoomGeometry geometry = SampleGeometry();
  const auto textures = Textures();
  const content::RoomReferences references = References(textures);
  // Without preview images the materials carry no texture.
  const auto bare = Required(content::RoomGeometryFiles(
      geometry, references, {.textures = textures, .image_uri = {}}));
  const content::JsonDocument bare_gltf = ParseGltf(bare[0].bytes);
  CHECK_FALSE(bare_gltf.contains("images"));
  CHECK_FALSE(bare_gltf.contains("textures"));
  CHECK(Required(ReadBack(bare, textures)) == geometry);
}

TEST_CASE("The room geometry glTF model of no groups is null",
          "[content-tables][mpd][room-geom]") {
  const auto textures = Textures();
  const content::RoomReferences references = References(textures);
  // No groups: no files and a null model.
  const content::RoomGeometry empty;
  CHECK(Required(content::RoomGeometryFiles(empty, references, Spec(textures)))
            .empty());
  const content::JsonDocument null_model =
      Required(content::RoomGeometryJson(empty, references));
  CHECK(null_model == content::JsonDocument{{"model", nullptr}});
  CHECK(Required(content::RoomGeometryOf(null_model, references, "room.json",
                                         content::FileListReader({}),
                                         textures)) == empty);
}

TEST_CASE("The room geometry glTF model holds geometry the room file cannot",
          "[content-tables][mpd][room-geom]") {
  const auto textures = Textures();
  const content::RoomReferences references = References(textures);
  content::RoomGeometry wide;
  wide.groups.resize(content::kRoomGeometryGroupLimit + 1);
  content::RoomGeometryGroup far = SecondGroup();
  far.quads.clear();
  // Corners a room's whole halfword range apart, past the room file's
  // signed-byte offsets from corner 0.
  far.triangles[0].corners = {content::RoomVector{-32768, 32767, 0},
                              {32767, -32768, 300},
                              {-32768, -32768, -300}};
  wide.groups[1] = far;
  CHECK(content::ValidateRoomGeometry(wide));
  const auto files =
      Required(content::RoomGeometryFiles(wide, references, Spec(textures)));
  CHECK(Required(ReadBack(files, textures)) == wide);
  content::MpdFile file;
  CHECK(ErrorOf(content::EncodeRoomGeometry(wide, nullptr, file)) ==
        "geometry has 4097 groups; the room file holds at most 4096");
  wide.groups.resize(2);
  CHECK(ErrorOf(content::EncodeRoomGeometry(wide, nullptr, file)) ==
        "geometry group 1 triangle 0: corner 1 is 65535 from corner 0 on x; "
        "the room file holds -128 to 127");
}

using JsonDocument = content::JsonDocument;
using GltfEdit = void (*)(JsonDocument&);

// An edit to the sample's glTF and the error reading it must give.
struct GltfRefusal {
  GltfEdit apply;
  std::string_view error;
};

constexpr std::array<GltfRefusal, 20> kGltfRefusals{{
    {[](JsonDocument& g) { g["asset"]["extras"]["vs"]["schema_version"] = 3; },
     "geometry.gltf is vs.room-geometry-gltf version 3; this build reads "
     "vs.room-geometry-gltf version 2"},
    // Version 1 numbered the facing mask.
    {[](JsonDocument& g) { g["asset"]["extras"]["vs"]["schema_version"] = 1; },
     "geometry.gltf is vs.room-geometry-gltf version 1; this build reads "
     "vs.room-geometry-gltf version 2"},
    {[](JsonDocument& g) { g["nodes"][0]["rotation"] = {0.0, 0.0, 0.0, 1.0}; },
     "geometry.gltf.nodes[0].rotation must turn the room 180 degrees about X "
     "([1, 0, 0, 0]) and list every group node in order"},
    {[](JsonDocument& g) { g["nodes"][1]["extras"]["vs"]["group"] = 5; },
     "geometry.gltf.nodes[1].extras.vs.group must be 0, the node's group"},
    {[](JsonDocument& g) { g["nodes"][1]["rotation"] = {0.0, 0.0, 0.0, 1.0}; },
     "geometry.gltf.nodes[1].rotation must be the rotation extras.vs.angles "
     "give (edit the angles)"},
    {[](JsonDocument& g) {
       for (auto& material : g["materials"]) {
         if (material["alphaMode"] == "MASK") {
           material["extras"]["vs"]["blend"] = "add";
         }
       }
     },
     "geometry.gltf.materials[0].extras.vs.blend must be opaque for "
     "alphaMode MASK"},
    {[](JsonDocument& g) {
       g["materials"][1]["extras"]["vs"]["image"] = ImageId(kPaletteImage);
     },
     "geometry.gltf.materials[1].extras.vs.image \"image.map.zone009.01\" "
     "is not a zone texture page image"},
    {[](JsonDocument& g) { g["materials"][0]["extras"]["vs"]["first"] = 8; },
     "geometry.gltf.materials[0].extras.vs.first 8 does not start a "
     "16-colour palette"},
    {[](JsonDocument& g) {
       g["materials"][2]["extras"]["vs"]["blend"] = "opaque";
     },
     "geometry.gltf.materials[2].extras.vs.blend must be average, add, "
     "subtract or add_quarter for alphaMode BLEND"},
    {[](JsonDocument& g) { g["materials"][1]["extras"]["vs"]["page"] = 8; },
     "geometry.gltf.materials[1].extras.vs.page is only for a material "
     "without an image"},
    {[](JsonDocument& g) { g["materials"][0]["extras"]["vs"].erase("page"); },
     "geometry.gltf.materials[0].extras.vs.page is missing"},
    {[](JsonDocument& g) { g["materials"][0]["extras"]["vs"]["page"] = 16; },
     "geometry.gltf.materials[0].extras.vs.page must be a whole number "
     "from 0 to 15"},
    {[](JsonDocument& g) {
       g["meshes"][0]["primitives"][0]["extras"]["vs"]["polygons"] =
           JsonDocument::array({JsonDocument::array({"pentagon", 0})});
     },
     "geometry.gltf.meshes[0].primitives[0].extras.vs.polygons[0] must "
     "be [\"triangle\" or \"quad\", index]"},
    {[](JsonDocument& g) { g["meshes"][0]["primitives"][0]["mode"] = 1; },
     "geometry.gltf.meshes[0].primitives[0].mode must be 4 (triangles)"},
    {[](JsonDocument& g) {
       g["meshes"][0]["primitives"][0]["attributes"].erase("COLOR_0");
     },
     "geometry.gltf.meshes[0].primitives[0].attributes.COLOR_0 is "
     "missing"},
    {[](JsonDocument& g) {
       g["nodes"][1]["extras"]["vs"]["culled_camera_yaws"] = {0, 30};
     },
     "geometry.gltf.nodes[1].extras.vs.culled_camera_yaws[1] must be a "
     "camera yaw: 0, 45, 90, 135, 180, 225, 270 or 315"},
    {[](JsonDocument& g) {
       g["nodes"][1]["extras"]["vs"]["culled_camera_yaws"] = {270, 0, 270};
     },
     "geometry.gltf.nodes[1].extras.vs.culled_camera_yaws[2] repeats camera "
     "yaw 270"},
    {[](JsonDocument& g) {
       auto& vs = g["nodes"][1]["extras"]["vs"];
       vs.erase("culled_camera_yaws");
       vs["facing_mask"] = 15;
     },
     "geometry.gltf.nodes[1].extras.vs has an unknown member 'facing_mask'"},
    {[](JsonDocument& g) { g["nodes"][1]["translation"] = {0.5, 0, 0}; },
     "geometry.gltf.nodes[1].translation must be 3 whole numbers"},
    {[](JsonDocument& g) { g["extra"] = 1; },
     "geometry.gltf has an unknown member 'extra'"},
}};

TEST_CASE("The room geometry glTF reader names the member at fault",
          "[content-tables][mpd][room-geom]") {
  const auto textures = Textures();
  const auto written = Required(content::RoomGeometryFiles(
      SampleGeometry(), References(textures), Spec(textures)));
  for (const GltfRefusal& edit : kGltfRefusals) {
    CAPTURE(edit.error);
    auto files = written;
    JsonDocument gltf = ParseGltf(FileNamed(files, "geometry.gltf").bytes);
    edit.apply(gltf);
    PutGltf(files, gltf);
    CHECK(ErrorOf(ReadBack(files, textures)) == edit.error);
  }

  // A corner between whole units.
  auto files = written;
  auto& buffer = FileNamed(files, content::kRoomGeometryBuffer).bytes;
  const auto half = std::bit_cast<std::array<std::byte, 4>>(0.5F);
  std::ranges::copy(half, buffer.begin());
  CHECK(ErrorOf(ReadBack(files, textures)) ==
        "geometry.gltf.meshes[0].primitives[0].extras polygon triangle 0: "
        "POSITION 0.5 is not a whole number");

  const auto references = References(textures);
  CHECK(ErrorOf(content::RoomGeometryOf(
            {{"model", "other.gltf"}}, references, "room.json",
            content::FileListReader(written), textures)) ==
        "room.json.model must be \"geometry.gltf\" or null");
  CHECK(ErrorOf(content::RoomGeometryImportOf(
            {{"groups", {{{"flag_0200", true}, {"view_init", "other"}}}}},
            "import.json")) ==
        "import.json.groups[0].view_init must be \"identity\" or \"zero\"");
}

// --- The extracted rooms.

constexpr std::size_t kCorpusGeometryRooms = 421;
constexpr std::size_t kCorpusGroups = 18168;
constexpr std::size_t kCorpusTriangles = 145988;
constexpr std::size_t kCorpusQuads = 337438;
constexpr std::size_t kCorpusFullPrecisionGroups = 1262;
constexpr std::size_t kCorpusFlag0200Groups = 15381;
constexpr std::size_t kCorpusZeroViewGroups = 6;
constexpr std::size_t kCorpusBoundPolygons = 483198;
// MAP073's polygons on page 11 (VRAM x 704), which ZONE023 has no texture
// for (issue #198 blocker B2).
constexpr std::size_t kCorpusUncoveredPolygons = 228;

struct CorpusCounts {
  std::size_t rooms = 0;
  std::size_t groups = 0;
  std::size_t triangles = 0;
  std::size_t quads = 0;
  std::size_t full_precision = 0;
  std::size_t flag_0200 = 0;
  std::size_t zero_views = 0;
  std::size_t bound = 0;
  std::size_t uncovered = 0;
  std::set<std::string> uncovered_rooms;
  std::size_t native_mismatches = 0;
};

// A corpus count and the value measured on the disc.
struct ExpectedCount {
  std::string_view name;
  std::size_t CorpusCounts::* field;
  std::size_t expected;
};

constexpr std::array<ExpectedCount, 10> kExpectedCounts{{
    {"rooms", &CorpusCounts::rooms, kCorpusGeometryRooms},
    {"groups", &CorpusCounts::groups, kCorpusGroups},
    {"triangles", &CorpusCounts::triangles, kCorpusTriangles},
    {"quads", &CorpusCounts::quads, kCorpusQuads},
    {"full_precision", &CorpusCounts::full_precision,
     kCorpusFullPrecisionGroups},
    {"flag_0200", &CorpusCounts::flag_0200, kCorpusFlag0200Groups},
    {"zero_views", &CorpusCounts::zero_views, kCorpusZeroViewGroups},
    {"bound", &CorpusCounts::bound, kCorpusBoundPolygons},
    {"uncovered", &CorpusCounts::uncovered, kCorpusUncoveredPolygons},
    {"native_mismatches", &CorpusCounts::native_mismatches, 0},
}};

// Each room file's zone number (MAP009 -> 9), from the zone-rooms catalog;
// a room in several zones takes the first.
std::map<std::string, int> ZoneOfRoom() {
  std::map<std::string, int, std::less<>> zone_of_id;
  constexpr std::size_t kRoomColumn = 3;
  const auto numbers = VS::test_support::ExtractedZoneNumbers();
  for (const auto& row :
       VS::test_support::ExtractedCatalogRows("world/zone-rooms.csv")) {
    REQUIRE(row.size() > kRoomColumn);
    const auto number = numbers.find(row[0]);
    REQUIRE(number != numbers.end());
    zone_of_id.emplace(row[kRoomColumn], static_cast<int>(number->second));
  }
  std::map<std::string, int> zones;
  for (const auto& [name, id] : VS::test_support::ExtractedRoomIds()) {
    const auto zone = zone_of_id.find(id);
    if (zone != zone_of_id.end()) zones.emplace(name, zone->second);
  }
  return zones;
}

std::vector<content::RoomZoneTexture> ZoneTextures(const fs::path& rooms,
                                                   int zone) {
  const std::vector<std::byte> bytes =
      ReadModel(rooms / std::format("ZONE{:03}.ZND", zone));
  const content::ZndFile file = Required(content::DecodeZndFile(bytes));
  return Required(content::RoomZoneTexturesOf(file));
}

render::RoomTextures RoomImages(const fs::path& rooms, int zone) {
  const auto bytes = ReadModel(rooms / std::format("ZONE{:03}.ZND", zone));
  const auto file = Required(content::DecodeZndFile(bytes));
  if (!file.textures) FAIL("no zone textures");
  std::vector<content::TimBlock> blocks;
  for (const auto& texture : *file.textures) {
    auto tim = content::DecodeTim(texture);
    if (!tim) FAIL(tim.error().message);
    blocks.push_back(std::move(tim->tim.image));
  }
  return Required(render::RoomTextures::Create(blocks));
}

render::DrawPolygon ProjectedMaterial(const content::RoomPolygon& record,
                                      std::uint8_t count) {
  render::DrawPolygon draw;
  draw.corner_count = count;
  draw.material = {.textured = true,
                   .page = {record.texture_page},
                   .palette = {record.clut}};
  for (std::size_t i = 0; i < count; ++i) {
    draw.corners.at(i).u = record.uvs.at(i).u;
    draw.corners.at(i).v = record.uvs.at(i).v;
  }
  return draw;
}

void CheckMaterials(const render::RoomTextures& images,
                    std::span<const content::RoomPolygon> records,
                    std::uint8_t count, CorpusCounts& counts) {
  for (const auto& record : records) {
    auto draw = ProjectedMaterial(record, count);
    auto bound = images.Bind(draw);
    if (bound) {
      ++counts.bound;
      continue;
    }
    REQUIRE(bound.error() == "no converted zone image covers the room texels");
    ++counts.uncovered;
  }
}

TEST_CASE(
    "Every covered room polygon resolves to a zone-owned image and palette",
    "[room-textures][extract]") {
  const auto directory = ExtractedRoomFiles();
  if (!directory) SKIP("Extracted Native/data is unavailable");
  const auto zones = ZoneOfRoom();
  std::map<int, render::RoomTextures> images;
  CorpusCounts counts;
  for (const auto& room : ExtractedRooms()) {
    CAPTURE(room.name);
    const auto geometry = Required(content::DecodeRoomGeometry(room.file));
    if (geometry.records.groups.empty()) continue;
    const int zone = zones.at(room.name);
    if (!images.contains(zone)) {
      images.emplace(zone, RoomImages(*directory, zone));
    }
    const auto uncovered = counts.uncovered;
    for (const auto& group : geometry.records.groups) {
      CheckMaterials(images.at(zone), group.triangles,
                     render::kDrawTriangleCorners, counts);
      CheckMaterials(images.at(zone), group.quads, render::kDrawQuadCorners,
                     counts);
    }
    if (counts.uncovered != uncovered) CHECK(room.name == "MAP073");
  }
  CHECK(counts.bound == kCorpusBoundPolygons);
  CHECK(counts.uncovered == kCorpusUncoveredPolygons);
}

// The original drawer read a group's facing mask, flags byte and depth bias
// from its record's first word, and its origin and angles from words at +4
// and +16; a polygon's first three corners as corner 0's halfwords plus
// signed byte offsets from it at +6 and +9, scaled by the group's coordinate
// shift. The typed draw must start from the same values in the converted
// records, also at the precision a flag swap (SwapRoomGeometryGroupFlags)
// gives a group.
constexpr std::size_t kRecordOriginAt = 4;
constexpr std::size_t kRecordAnglesAt = 16;
constexpr auto kRecordCornerAt = std::to_array<std::size_t>({0, 6, 9});
static_assert(kRecordCornerAt.size() == VS::Render::kRoomTriangleCorners);

bool NativeGroupMatches(std::span<const std::byte> section,
                        const content::RoomGeometryGroup& group,
                        std::size_t index) {
  namespace mpd = content::mpd;
  const auto record = section.subspan(
      content::RoomGeometryGroupOffset(static_cast<std::uint32_t>(index)),
      content::kRoomGeometryGroupBytes);
  const VS::Render::RoomGroupState state =
      VS::Render::InitialRoomGroupState(group);
  const std::uint32_t flags = mpd::U8(record, 1);
  bool same = mpd::U8(record, 0) == state.facing_mask &&
              ((flags & 0x01U) != 0) == state.flags.hidden &&
              ((flags & 0x04U) != 0) == state.flags.camera_facing &&
              ((flags & 0x08U) != 0) == state.flags.full_precision &&
              ((flags & 0x10U) != 0) == state.flags.disabled &&
              ((flags >> 5U) & 3U) == state.flags.subdivision &&
              ((flags & 0x80U) != 0) == state.flags.third_person_only &&
              mpd::S16(record, 2) == state.depth_bias;
  for (std::size_t axis = 0; axis < VS::Render::kRoomAxes; ++axis) {
    const std::size_t word = axis * sizeof(std::int32_t);
    same =
        same &&
        mpd::S32(record, kRecordOriginAt + word) == state.position.at(axis) &&
        mpd::S32(record, kRecordAnglesAt + word) == state.angles.at(axis);
  }
  return same;
}

// Corner `corner` of a polygon record as the original drawer read it at
// `shift`, each axis wrapping to a halfword.
VS::Render::RoomPosition RecordCorner(std::span<const std::byte> record,
                                      std::size_t corner, std::uint32_t shift) {
  std::array<std::int16_t, VS::Render::kRoomAxes> axes{};
  for (std::size_t axis = 0; axis < axes.size(); ++axis) {
    std::int32_t value = content::mpd::S16(record, axis * sizeof(std::int16_t));
    if (corner != 0) {
      const std::int8_t offset =
          content::mpd::S8(record, kRecordCornerAt.at(corner) + axis);
      value += offset * (std::int32_t{1} << shift);
    }
    axes.at(axis) =
        static_cast<std::int16_t>(static_cast<std::uint16_t>(value));
  }
  return {.x = axes[0], .y = axes[1], .z = axes[2]};
}

// The corners the typed draw reads from `polygon` that differ from the
// record's, at the group's authored precision and at the other one.
std::size_t CornerMismatches(std::span<const std::byte> record,
                             const content::RoomPolygon& polygon,
                             bool full_precision) {
  const std::uint32_t authored =
      VS::Render::RoomCoordinateShift(full_precision);
  std::size_t mismatches = 0;
  for (const std::uint32_t current :
       {authored, VS::Render::RoomCoordinateShift(!full_precision)}) {
    const auto positions = VS::Render::DecodeRoomPolygonVertices(
        polygon, {.authored = authored, .current = current});
    for (std::size_t corner = 0; corner < positions.size(); ++corner) {
      if (positions.at(corner) != RecordCorner(record, corner, current)) {
        ++mismatches;
      }
    }
  }
  return mismatches;
}

std::size_t NativeMismatches(std::span<const std::byte> section,
                             const content::RoomGeometry& geometry) {
  const content::RoomGeometryLayout layout =
      content::RoomGeometryLayoutOf(geometry);
  std::size_t mismatches = 0;
  for (std::size_t index = 0; index < geometry.groups.size(); ++index) {
    const content::RoomGeometryGroup& group = geometry.groups[index];
    if (!NativeGroupMatches(section, group, index)) ++mismatches;
    const auto check = [&](const content::RoomPolygon& polygon,
                           content::RoomPolygonRef ref) {
      const std::size_t offset =
          Required(content::RoomPolygonOffset(layout, ref));
      mismatches += CornerMismatches(section.subspan(offset), polygon,
                                     group.flags.full_precision);
    };
    const auto number = static_cast<std::uint32_t>(index);
    for (std::uint32_t at = 0; at < group.triangles.size(); ++at) {
      check(group.triangles[at],
            {.group = number, .kind = RoomPolygonKind::kTriangle, .index = at});
    }
    for (std::uint32_t at = 0; at < group.quads.size(); ++at) {
      check(group.quads[at],
            {.group = number, .kind = RoomPolygonKind::kQuad, .index = at});
    }
  }
  return mismatches;
}

void CountGroups(const content::RoomGeometryDecoded& decoded,
                 CorpusCounts& counts) {
  counts.groups += decoded.records.groups.size();
  for (const content::RoomGeometryGroup& group : decoded.records.groups) {
    counts.triangles += group.triangles.size();
    counts.quads += group.quads.size();
    if (group.flags.full_precision) ++counts.full_precision;
  }
  for (const content::RoomGeometryGroupImport& group : decoded.import.groups) {
    if (group.flag_0200) ++counts.flag_0200;
    if (group.view == content::RoomGroupViewInit::kZero) ++counts.zero_views;
  }
}

void CheckRebuilds(const VS::test_support::ExtractedRoom& room,
                   const content::RoomGeometryDecoded& decoded) {
  content::MpdFile rebuilt = room.file;
  Required(
      content::EncodeRoomGeometry(decoded.records, &decoded.import, rebuilt));
  CHECK(Required(content::EncodeMpdFile(rebuilt)) == room.bytes);
  content::MpdFile canonical = room.file;
  Required(content::EncodeRoomGeometry(decoded.records, nullptr, canonical));
  CHECK(Required(content::DecodeRoomGeometry(canonical)).records ==
        decoded.records);
  CHECK(Required(content::RoomGeometryImportOf(
            content::RoomGeometryImportJson(decoded.import), room.name)) ==
        decoded.import);
}

// The glTF round trip and its material count are checked with the whole room
// in "Every extracted room converts whole and rebuilds exactly".
void CountBindings(const VS::test_support::ExtractedRoom& room,
                   const content::RoomGeometry& geometry,
                   std::span<const content::RoomZoneTexture> textures,
                   CorpusCounts& counts) {
  const auto bound = Required(content::BindRoomGeometry(geometry, textures));
  for (const content::RoomBoundPolygon& entry : bound) {
    if (entry.binding.image) {
      ++counts.bound;
    } else {
      ++counts.uncovered;
      counts.uncovered_rooms.insert(room.name);
    }
  }
}

TEST_CASE("Every extracted room's geometry decodes, rebuilds and binds",
          "[content-tables][mpd][room-geom][extract]") {
  const auto directory = ExtractedRoomFiles();
  if (!directory) SKIP("Extracted Native/data is unavailable");
  const std::map<std::string, int> zones = ZoneOfRoom();
  std::map<int, std::vector<content::RoomZoneTexture>> zone_textures;
  CorpusCounts counts;
  for (const VS::test_support::ExtractedRoom& room : ExtractedRooms()) {
    CAPTURE(room.name);
    const auto decoded = Required(content::DecodeRoomGeometry(room.file));
    if (decoded.records.groups.empty()) continue;
    ++counts.rooms;
    CountGroups(decoded, counts);
    CheckRebuilds(room, decoded);
    counts.native_mismatches += NativeMismatches(
        content::MpdSection(room.file, content::MpdRoomSection::kGeometry),
        decoded.records);
    const auto zone = zones.find(room.name);
    REQUIRE(zone != zones.end());
    auto textures = zone_textures.find(zone->second);
    if (textures == zone_textures.end()) {
      textures =
          zone_textures
              .emplace(zone->second, ZoneTextures(*directory, zone->second))
              .first;
    }
    CountBindings(room, decoded.records, textures->second, counts);
  }
  for (const ExpectedCount& count : kExpectedCounts) {
    CAPTURE(count.name);
    CHECK(counts.*count.field == count.expected);
  }
  CHECK(counts.uncovered_rooms == std::set<std::string>{"MAP073"});
}

}  // namespace
