#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ModelRenderingLiveState.hpp"
#include "Actors/WeaponModel.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ConvertedModels.hpp"
#include "Field/Gimmicks.hpp"
#include "Render/ModelGeometry.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/ModelMesh.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace Render = VS::Render;

constexpr std::size_t kGroupsAt = 0x50;
constexpr std::size_t kVerticesAt = 0x54;
constexpr std::size_t kPolygonsAt = 0x6C;
constexpr std::size_t kModelBytes = kPolygonsAt + 16;
constexpr std::int32_t kDepth = 100;

template <typename T>
void Put(std::vector<std::byte>& bytes, std::size_t offset, T value) {
  std::memcpy(&bytes.at(offset), &value, sizeof value);
}

// One bone, one vertex group of three vertices and one flat triangle that
// faces the camera inside the viewport.
std::vector<std::byte> FlatTriangleModel(std::uint16_t group_bone = 0) {
  std::vector<std::byte> model(kModelBytes);
  Put<std::uint32_t>(model, 0x34, kGroupsAt);
  Put<std::uint32_t>(model, 0x38, kVerticesAt);
  Put<std::uint32_t>(model, 0x3C, kPolygonsAt);
  Put<std::uint16_t>(model, kGroupsAt, group_bone);
  Put<std::uint16_t>(model, kGroupsAt + 2, 3);
  const std::array<std::array<std::int16_t, 2>, 3> points{
      {{10, 10}, {50, 10}, {10, 50}}};
  for (std::size_t vertex = 0; vertex < points.size(); ++vertex) {
    const std::size_t at = kVerticesAt + vertex * 8;
    Put<std::int16_t>(model, at, points.at(vertex)[0]);
    Put<std::int16_t>(model, at + 2, points.at(vertex)[1]);
    Put<std::int16_t>(model, at + 4, static_cast<std::int16_t>(kDepth));
  }
  model.at(kPolygonsAt) = std::byte{0x24};
  model.at(kPolygonsAt + 1) = std::byte{16};
  Put<std::uint16_t>(model, kPolygonsAt + 4, 0);
  Put<std::uint16_t>(model, kPolygonsAt + 6, 4);
  Put<std::uint16_t>(model, kPolygonsAt + 8, 8);
  return model;
}

using Counts = Render::ModelCounts;
constexpr Counts kTriangleCounts{.bones = 1, .groups = 1, .triangles = 1};

std::int32_t Pack(std::int32_t x, std::int32_t y) {
  return static_cast<std::int32_t>((static_cast<std::uint32_t>(y) << 16) |
                                   (static_cast<std::uint32_t>(x) & 0xFFFFU));
}

// Projects x/y straight to the screen and z to the depth.
class FakeTransformer final : public Render::ModelTransformer {
 public:
  void LoadBone(std::size_t bone) override { bones.push_back(bone); }
  void LoadTransform(const Render::ModelTransform& /*transform*/) override {
    ++transforms;
  }
  VS::Core::Math::Vec3 Transform(const Render::ModelVertex& vertex) override {
    return {vertex.x, vertex.y, vertex.z};
  }
  Render::ProjectedPoint Project(const Render::ModelVertex& vertex) override {
    return {Pack(vertex.x, vertex.y), vertex_depth};
  }

  std::vector<std::size_t> bones;
  int transforms = 0;
  std::int32_t vertex_depth = kDepth;
};

class FakeQueue final : public Render::ModelPacketQueue {
 public:
  bool Emit(std::span<const std::uint32_t> packet,
            std::uint32_t depth) override {
    if (!accept) {
      return false;
    }
    packets.emplace_back(packet.begin(), packet.end());
    depths.push_back(depth);
    return true;
  }

  bool accept = true;
  std::vector<std::vector<std::uint32_t>> packets;
  std::vector<std::uint32_t> depths;
};

class FlatGround final : public Render::ShadowGround {
 public:
  std::int32_t SupportHeight(std::int32_t /*dx*/,
                             std::int32_t /*dz*/) override {
    return 0;
  }
  [[nodiscard]] bool OnPlatform() const override { return false; }
};

struct Projected {
  std::array<std::int32_t, Render::kModelVertexCapacity> screens{};
  std::array<std::int32_t, Render::kModelVertexCapacity> depths{};
  Render::ModelProjectionResult result;

  [[nodiscard]] Render::ModelProjectionView View() const {
    return {std::span(screens).first(result.vertex_count),
            std::span(depths).first(result.vertex_count)};
  }
};

Projected ProjectTriangle(const std::vector<std::byte>& model,
                          std::size_t matrix_count,
                          FakeTransformer& transformer) {
  Projected projected;
  projected.result = Render::ProjectModelVertices(
      kTriangleCounts, model, matrix_count, transformer, projected.screens,
      projected.depths);
  return projected;
}
}  // namespace

TEST_CASE("Model projection loads each group bone and clamps depths",
          "[render][model-geometry]") {
  const auto model = FlatTriangleModel();
  FakeTransformer transformer;
  const Projected projected = ProjectTriangle(model, 1, transformer);
  CHECK(projected.result.vertex_count == 3);
  CHECK(projected.result.combined_depth == kDepth);
  CHECK(transformer.bones == std::vector<std::size_t>{0});
  CHECK(projected.screens[1] == Pack(50, 10));

  FakeTransformer far;
  far.vertex_depth = 0x12345;
  CHECK(ProjectTriangle(model, 1, far).depths[0] == 0xFFFF);
}

TEST_CASE("Model projection refuses bones beyond the caller's matrices",
          "[render][model-geometry]") {
  FakeTransformer none;
  CHECK(ProjectTriangle(FlatTriangleModel(), 0, none).result.vertex_count == 0);
  CHECK(none.bones.empty());

  // The header claims two bones but the group names one past the matrices.
  FakeTransformer one;
  Projected projected;
  auto model = FlatTriangleModel(1);
  Put<std::uint32_t>(model, 0x34, kGroupsAt);
  projected.result = Render::ProjectModelVertices(
      {.bones = 2, .groups = 1, .triangles = 1}, model, 1, one,
      projected.screens, projected.depths);
  CHECK(projected.result.vertex_count == 0);
  CHECK(one.bones.empty());
}

TEST_CASE("Model projection and validation refuse truncated sections",
          "[render][model-geometry]") {
  const auto model = FlatTriangleModel();
  REQUIRE(Render::ValidateModelData(kTriangleCounts, false, model));

  FakeTransformer transformer;
  Projected projected;
  const std::span<const std::byte> short_model =
      std::span(model).first(kPolygonsAt - 4);
  projected.result =
      Render::ProjectModelVertices(kTriangleCounts, short_model, 1, transformer,
                                   projected.screens, projected.depths);
  CHECK(projected.result.vertex_count == 0);
  CHECK(transformer.bones.empty());

  CHECK_FALSE(Render::ValidateModelData(
      kTriangleCounts, false, std::span(model).first(kModelBytes - 4)));
  CHECK_FALSE(Render::ValidateModelData(kTriangleCounts, true, model));
  CHECK_FALSE(Render::ValidateModelData(
      {.bones = 1, .groups = 1, .triangles = 2}, false, model));

  // A vertex group that ends past the vertex section is refused.
  auto overlong = model;
  Put<std::uint16_t>(overlong, kGroupsAt + 2, 4);
  CHECK(ProjectTriangle(overlong, 1, transformer).result.vertex_count == 0);
}

TEST_CASE("Model flat polygons queue one packet at the averaged depth",
          "[render][model-geometry]") {
  const auto model = FlatTriangleModel();
  FakeTransformer transformer;
  const Projected projected = ProjectTriangle(model, 1, transformer);
  FakeQueue queue;
  const Render::ModelSurface surface{.palette = 0x1234, .texture_page = 0x56};
  REQUIRE(
      Render::DrawModelFlatPolygons({kTriangleCounts, model, projected.View()},
                                    Render::kNeutralModelTint, surface,
                                    queue) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 1);
  // (3 * 100 * 341) >> 12, less the normal group's one-step bias.
  CHECK(queue.depths[0] == 23);
  CHECK(queue.packets[0].size() <= Render::kModelPacketWords);

  FakeQueue full;
  full.accept = false;
  CHECK(Render::DrawModelFlatPolygons(
            {kTriangleCounts, model, projected.View()},
            Render::kNeutralModelTint, surface,
            full) == Render::ModelDrawStatus::kBufferFull);
}

TEST_CASE("Model polygons refuse invalid data instead of reading past it",
          "[render][model-geometry]") {
  auto model = FlatTriangleModel();
  FakeTransformer transformer;
  const Projected projected = ProjectTriangle(model, 1, transformer);
  const Render::ModelSurface surface;
  FakeQueue queue;
  const auto draw = [&](const std::vector<std::byte>& data,
                        Render::ModelProjectionView view,
                        Render::ModelCounts counts = kTriangleCounts) {
    return Render::DrawModelFlatPolygons(
        {counts, data, view}, Render::kNeutralModelTint, surface, queue);
  };

  CHECK(draw(model, {}) == Render::ModelDrawStatus::kNoVertices);
  CHECK(draw(model, projected.View(),
             {.bones = 1, .groups = 1, .triangles = 2}) ==
        Render::ModelDrawStatus::kTruncatedModel);

  auto wrong_command = model;
  wrong_command.at(kPolygonsAt) = std::byte{0x2C};
  CHECK(draw(wrong_command, projected.View()) ==
        Render::ModelDrawStatus::kInvalidPolygon);

  auto far_index = model;
  Put<std::uint16_t>(far_index, kPolygonsAt + 8, 12);
  CHECK(draw(far_index, projected.View()) ==
        Render::ModelDrawStatus::kInvalidVertexIndex);
  auto odd_index = model;
  Put<std::uint16_t>(odd_index, kPolygonsAt + 8, 2);
  CHECK(draw(odd_index, projected.View()) ==
        Render::ModelDrawStatus::kInvalidVertexIndex);

  // Pulsed limb palettes need limb ranges that fit the polygon counts.
  auto ranges = model;
  Put<std::uint16_t>(ranges, 0, 2);
  CHECK(Render::DrawModelFlatPolygonsWithOverrides(
            {kTriangleCounts, ranges, projected.View()},
            Render::kNeutralModelTint, surface, {.pulse_mask = 0x80},
            queue) == Render::ModelDrawStatus::kInvalidLimbRanges);
  // Only the truncated model's first, complete triangle was queued.
  CHECK(queue.packets.size() == 1);
}

namespace {

VS::Content::ShpModel NativeTriangleModel(std::uint16_t groups = 1) {
  VS::Content::ShpModel model;
  model.bones.resize(2);
  for (std::uint16_t group = 0; group < groups; ++group) {
    const auto first = static_cast<std::uint16_t>(group * 3);
    model.groups.push_back({.bone = static_cast<std::uint16_t>(group % 2),
                            .end = static_cast<std::uint16_t>(first + 3)});
    model.vertices.insert(model.vertices.end(),
                          {{10, 10, 100}, {50, 10, 100}, {10, 50, 100}});
    model.parts.front().push_back(
        {.corners = 3,
         .vertices = {first, static_cast<std::uint16_t>(first + 1),
                      static_cast<std::uint16_t>(first + 2), 0},
         .uvs = {0x303, 0x101, 0x202, 0}});
  }
  return model;
}

Render::ModelMesh CompileMesh(const VS::Content::ShpModel& model) {
  auto mesh = Render::BuildModelMesh(model);
  INFO((mesh ? "" : mesh.error()));
  REQUIRE(mesh.has_value());
  return *std::move(mesh);
}

void ComparePolygonPackets(const VS::Content::ShpModel& model,
                           const Render::ModelProjectionView& projection,
                           const Render::ModelOverrides& overrides) {
  const auto encoded = VS::Content::EncodeShpModel(model);
  REQUIRE(encoded.has_value());
  if (!encoded) return;
  const Counts counts{.bones = static_cast<std::uint8_t>(model.bones.size()),
                      .groups = static_cast<std::uint8_t>(model.groups.size()),
                      .other = 1};
  const Render::ModelSurface surface{.palette = 0x1234, .texture_page = 0x56};
  FakeQueue legacy;
  const Render::ModelPolygonSource source{counts, encoded->model, projection};
  const auto draw = model.colored
                        ? Render::DrawModelGouraudPolygonsWithOverrides
                        : Render::DrawModelFlatPolygonsWithOverrides;
  REQUIRE(draw(source, Render::kNeutralModelTint, surface, overrides, legacy) ==
          Render::ModelDrawStatus::kDrawn);
  const auto mesh = CompileMesh(model);
  FakeQueue native;
  CHECK(Render::DrawModelMesh({mesh, projection}, Render::kNeutralModelTint,
                              surface, overrides,
                              native) == Render::ModelDrawStatus::kDrawn);
  CHECK(native.packets == legacy.packets);
  CHECK(native.depths == legacy.depths);
  CHECK_FALSE(native.packets.empty());
}

}  // namespace

TEST_CASE("Typed meshes project and draw past source and scratchpad capacities",
          "[render][model-geometry][native-model-rendering]") {
  const auto definition = NativeTriangleModel(257);
  CHECK_FALSE(VS::Content::EncodeShpModel(definition).has_value());
  const auto mesh = CompileMesh(definition);
  std::vector<std::int32_t> screens(mesh.vertices.size());
  std::vector<std::int32_t> depths(mesh.vertices.size());
  FakeTransformer transformer;
  const auto projected =
      Render::ProjectModelMesh(mesh, 2, transformer, screens, depths);
  REQUIRE(projected.has_value());
  if (!projected) return;
  CHECK(projected->vertex_count == 771);
  CHECK(transformer.bones.size() == 257);
  FakeQueue queue;
  CHECK(Render::DrawModelMesh({mesh, {screens, depths}},
                              Render::kNeutralModelTint, {}, {},
                              queue) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 257);
  CHECK(queue.packets.front() ==
        std::vector<std::uint32_t>{0, 0x24808080, 0x000A000A, 0x101, 0x000A0032,
                                   0x202, 0x0032000A, 0x303});
  CHECK(queue.depths.front() == 23);
}

TEST_CASE("Typed mesh projection refuses invalid input before touching outputs",
          "[render][model-geometry][native-model-rendering]") {
  auto mesh = CompileMesh(NativeTriangleModel(2));
  std::vector<std::int32_t> screens(6, -1);
  std::vector<std::int32_t> depths(6, -1);
  Render::ModelProjectionError expected{};
  SECTION("short workspace") {
    screens.resize(5);
    expected = Render::ModelProjectionError::kOutputCapacity;
  }
  SECTION("invalid late bone") {
    mesh.groups.back().bone = 2;
    expected = Render::ModelProjectionError::kInvalidGroup;
  }
  SECTION("uncovered vertices") {
    mesh.groups.pop_back();
    expected = Render::ModelProjectionError::kIncompleteVertices;
  }
  FakeTransformer transformer;
  const auto projected =
      Render::ProjectModelMesh(mesh, 2, transformer, screens, depths);
  REQUIRE_FALSE(projected.has_value());
  CHECK(projected.error() == expected);
  CHECK(transformer.bones.empty());
  CHECK(screens == std::vector<std::int32_t>(screens.size(), -1));
  CHECK(depths == std::vector<std::int32_t>(6, -1));
}

TEST_CASE(
    "Typed polygon packets preserve source styles and appearance overrides",
    "[render][model-geometry][native-model-rendering]") {
  const bool colored = GENERATE(false, true);
  const bool quad = GENERATE(false, true);
  const std::uint8_t flags = GENERATE(0, 1, 3, 0x71);
  const std::uint32_t appearance = GENERATE(0, 1, 7);
  auto model = NativeTriangleModel();
  model.colored = colored;
  auto face = model.parts.front().front();
  model.parts.front().clear();
  face.flags = flags;
  if (quad) {
    model.vertices.push_back({50, 50, 100});
    model.groups.front().end = 4;
    face.corners = 4;
    face.vertices.back() = 3;
    face.uvs = {0x101, 0x202, 0x303, 0x404};
  }
  if (colored) {
    face.colors = {0x102030, 0x405060, 0x708090, quad ? 0xA0B0C0U : 0U};
  }
  model.parts.back().push_back(face);
  model.limb_ranges.at(16) = 1;
  const std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50),
                           Pack(50, 50)};
  const std::array depths{100, 100, 100, 100};
  ComparePolygonPackets(model, {screens, depths},
                        {.pulse_mask = 0x80, .appearance_state = appearance});
}

TEST_CASE(
    "Native polygon preflight rejects a late invalid face without packets",
    "[render][model-geometry][native-model-rendering]") {
  auto mesh = CompileMesh(NativeTriangleModel(2));
  auto& invalid = mesh.parts.front().back();
  Render::ModelDrawStatus expected{};
  SECTION("out of range vertex") {
    invalid.vertices.front() = 6;
    expected = Render::ModelDrawStatus::kInvalidVertexIndex;
  }
  SECTION("wrong topology") {
    invalid.corners = 4;
    expected = Render::ModelDrawStatus::kInvalidPolygon;
  }
  SECTION("overflowing limb range") {
    mesh.limb_ranges.front().front() = UINT32_MAX;
    expected = Render::ModelDrawStatus::kInvalidLimbRanges;
  }
  const std::array<std::int32_t, 6> screens{};
  const std::array<std::int32_t, 6> depths{};
  FakeQueue queue;
  CHECK(Render::DrawModelMesh({mesh, {screens, depths}},
                              Render::kNeutralModelTint, {},
                              {.pulse_mask = 0x80}, queue) == expected);
  CHECK(queue.packets.empty());
}

TEST_CASE("Typed Gouraud packets retain corner colours and UVs",
          "[render][model-geometry][native-model-rendering]") {
  auto model = NativeTriangleModel();
  model.colored = true;
  model.parts.front().front().colors = {0x102030, 0x405060, 0x708090, 0};
  const auto mesh = CompileMesh(model);
  const std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50)};
  const std::array depths{100, 100, 100};
  FakeQueue queue;
  REQUIRE(Render::DrawModelMesh({mesh, {screens, depths}},
                                Render::kNeutralModelTint,
                                {.palette = 0x1234, .texture_page = 0x56}, {},
                                queue) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 1);
  CHECK(queue.packets.front() ==
        std::vector<std::uint32_t>{0, 0x34102030, 0x000A000A, 0x12340101,
                                   0x405060, 0x000A0032, 0x00560202, 0x708090,
                                   0x0032000A, 0x303});
  queue.accept = false;
  CHECK(Render::DrawModelMesh({mesh, {screens, depths}},
                              Render::kNeutralModelTint, {}, {},
                              queue) == Render::ModelDrawStatus::kBufferFull);
}

TEST_CASE("Adaptive native quads retain wide vertex indices on both diagonals",
          "[render][model-geometry][native-model-rendering]") {
  const auto far_depth = GENERATE(90, 110);
  auto model = NativeTriangleModel();
  model.vertices.resize(20001);
  model.vertices.back() = {50, 50, 100};
  model.groups.front().end = 20001;
  model.parts.front().clear();
  model.parts.back().push_back({.corners = 4,
                                .flags = 3,
                                .vertices = {0, 1, 2, 20000},
                                .uvs = {0x101, 0x202, 0x303, 0x404}});
  CHECK_FALSE(VS::Content::EncodeShpModel(model).has_value());
  const auto mesh = CompileMesh(model);
  std::vector<std::int32_t> screens(mesh.vertices.size());
  std::vector<std::int32_t> depths(mesh.vertices.size());
  FakeTransformer transformer;
  REQUIRE(Render::ProjectModelMesh(mesh, 2, transformer, screens, depths)
              .has_value());
  depths.back() = far_depth;
  FakeQueue queue;
  REQUIRE(Render::DrawModelMesh({mesh, {screens, depths}},
                                Render::kNeutralModelTint, {}, {},
                                queue) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 2);
  CHECK(queue.packets[0].at(7) == (far_depth > 100 ? 0x303 : 0x404));
  CHECK(queue.packets[1].at(4) == static_cast<std::uint32_t>(Pack(50, 50)));
  CHECK(queue.packets[1].at(5) == 0x404);
}

TEST_CASE("Native mesh compilation rejects invalid limb ownership",
          "[render][model-geometry][native-model-rendering]") {
  auto model = NativeTriangleModel();
  model.limb_ranges.front() = 2;
  const auto refused = Render::BuildModelMesh(model);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error() == "part 0 limb ranges exceed its polygon count");
}

namespace {

void CompareCorpusPackets(const VS::Content::ShpModel& model,
                          const Render::ModelMesh& mesh,
                          const VS::Content::ShpModelBytes& encoded,
                          const Counts& counts,
                          Render::ModelProjectionView projection) {
  const Render::ModelSurface surface{.palette = 0x1234, .texture_page = 0x56};
  for (const auto overrides :
       {Render::ModelOverrides{},
        Render::ModelOverrides{.pulse_mask = 0xFF, .appearance_state = 7}}) {
    FakeQueue legacy;
    FakeQueue native;
    const auto draw = model.colored
                          ? Render::DrawModelGouraudPolygonsWithOverrides
                          : Render::DrawModelFlatPolygonsWithOverrides;
    const auto expected =
        draw({counts, encoded.model, projection}, Render::kNeutralModelTint,
             surface, overrides, legacy);
    CHECK(Render::DrawModelMesh({mesh, projection}, Render::kNeutralModelTint,
                                surface, overrides, native) == expected);
    CHECK(native.packets == legacy.packets);
    CHECK(native.depths == legacy.depths);
  }
}

void CompareCorpusMesh(const VS::Content::ShpModel& model) {
  const auto encoded =
      VS::test_support::Required(VS::Content::EncodeShpModel(model));
  const auto mesh = CompileMesh(model);
  const Counts counts{
      .bones = static_cast<std::uint8_t>(model.bones.size()),
      .groups = static_cast<std::uint8_t>(model.groups.size()),
      .triangles = static_cast<std::uint16_t>(model.parts.at(0).size()),
      .quads = static_cast<std::uint16_t>(model.parts.at(1).size()),
      .other = static_cast<std::uint16_t>(model.parts.at(2).size())};
  std::vector<std::int32_t> screens(model.vertices.size());
  std::vector<std::int32_t> depths(model.vertices.size());
  auto legacy_screens = screens;
  auto legacy_depths = depths;
  FakeTransformer transformer;
  FakeTransformer legacy_transformer;
  const auto projected = Render::ProjectModelMesh(mesh, model.bones.size(),
                                                  transformer, screens, depths);
  REQUIRE(projected.has_value());
  if (!projected) return;
  const auto legacy = Render::ProjectModelVertices(
      counts, encoded.model, model.bones.size(), legacy_transformer,
      legacy_screens, legacy_depths);
  CHECK(projected->vertex_count == legacy.vertex_count);
  CHECK(projected->combined_depth == legacy.combined_depth);
  CHECK(transformer.bones == legacy_transformer.bones);
  CHECK(screens == legacy_screens);
  CHECK(depths == legacy_depths);
  CompareCorpusPackets(model, mesh, encoded, counts, {screens, depths});
}

void CheckRegisteredMesh(const VS::Content::DataStore& store,
                         const VS::Content::ConversionOutput& output) {
  namespace Content = VS::Content;
  CAPTURE(output.id);
  if (output.converter == Content::kShpModelConverterName) {
    const auto model = VS::test_support::Required(
        Content::LoadCharacterModelDefinition(store, output.id));
    CompareCorpusMesh(model->shp);
  } else if (output.converter == Content::kWepModelConverterName) {
    const auto model = VS::test_support::Required(
        Content::LoadWeaponModelDefinition(store, output.id));
    CompareCorpusMesh(model->wep);
  } else {
    const auto archetype = VS::test_support::Required(
        Content::LoadActorArchetypeDefinition(store, output.id));
    REQUIRE(archetype->body != nullptr);
    if (!archetype->body) return;
    CompareCorpusMesh(archetype->body->shp);
    if (archetype->weapon) CompareCorpusMesh(archetype->weapon->wep);
    if (archetype->shield) CompareCorpusMesh(archetype->shield->wep);
  }
}

}  // namespace

TEST_CASE(
    "Registered character weapon and archetype meshes retain render packets",
    "[render][model-geometry][native-model-rendering][extract]") {
  namespace Content = VS::Content;
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = Content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("missing model conversion manifest");
    return;
  }
  std::size_t count = 0;
  for (const auto& output : store->Conversions()->outputs) {
    if (output.converter != Content::kShpModelConverterName &&
        output.converter != Content::kWepModelConverterName &&
        output.converter != Content::kZudArchetypeConverterName) {
      continue;
    }
    CheckRegisteredMesh(*store, output);
    ++count;
  }
  REQUIRE(count > 0);
  CHECK(count == std::ranges::count_if(store->Entries(), [](const auto& entry) {
          return entry.form == "raw" &&
                 (entry.path.ends_with(".SHP") ||
                  entry.path.ends_with(".WEP") || entry.path.ends_with(".ZUD"));
        }));
}

namespace {
std::int16_t GetInt16(const std::vector<std::byte>& bytes, std::size_t offset) {
  std::int16_t value = 0;
  std::memcpy(&value, &bytes.at(offset), sizeof value);
  return value;
}
}  // namespace

TEST_CASE("Model vertex moves wrap each component within the vertex section",
          "[render][model-geometry]") {
  auto model = FlatTriangleModel();
  CHECK(Render::FindModelVertexSection(kTriangleCounts, model) ==
        Render::ModelVertexSection{.offset = kVerticesAt, .count = 3});

  REQUIRE(Render::MoveModelVertex(kTriangleCounts, model, 2,
                                  {.x = 5, .y = -20, .z = 0x7FFF}));
  const std::size_t moved = kVerticesAt + (std::size_t{2} * 8);
  CHECK(GetInt16(model, moved) == 15);
  CHECK(GetInt16(model, moved + 2) == 30);
  // 100 + 0x7FFF wraps to a negative halfword.
  CHECK(GetInt16(model, moved + 4) == -32669);
  CHECK(GetInt16(model, kVerticesAt) == 10);
}

TEST_CASE("Model vertex moves refuse vertices outside the vertex section",
          "[render][model-geometry]") {
  auto model = FlatTriangleModel();
  const auto before = model;
  CHECK_FALSE(
      Render::MoveModelVertex(kTriangleCounts, model, 3, {.x = 1, .y = 1}));
  CHECK(model == before);

  auto misaligned = FlatTriangleModel();
  Put<std::uint32_t>(misaligned, 0x38, kVerticesAt + 2);
  CHECK_FALSE(
      Render::FindModelVertexSection(kTriangleCounts, misaligned).has_value());
  CHECK_FALSE(
      Render::MoveModelVertex(kTriangleCounts, misaligned, 0, {.x = 1}));

  auto truncated = FlatTriangleModel();
  CHECK_FALSE(Render::MoveModelVertex(
      kTriangleCounts, std::span(truncated).first(kPolygonsAt - 4), 0,
      {.x = 1}));
  CHECK(truncated == FlatTriangleModel());
}

namespace {
struct ShadowFixture {
  ShadowFixture() {
    vertices[0] = static_cast<std::uint32_t>(Pack(10, 10));
    vertices[1] = static_cast<std::uint32_t>(Pack(10, 50));
    vertices[2] = static_cast<std::uint32_t>(Pack(50, 10));
    faces.fill(0x080400);
  }

  Render::ActorShadowStatus Draw(
      Render::ModelPacketQueue& queue,
      std::span<const std::uint32_t> mesh_faces,
      std::size_t vertex_count = Render::kShadowVertexCount) {
    const Render::ActorShadowResult result = Render::DrawActorGroundShadow(
        actor, {}, {}, {std::span(vertices).first(vertex_count), mesh_faces},
        ground, transformer, queue);
    anchor = result.anchor;
    return result.status;
  }

  std::array<std::uint32_t, Render::kShadowVertexCount> vertices{};
  std::array<std::uint32_t, Render::kShadowFaceCount> faces{};
  Render::ActorShadowSource actor{
      .radius = 64, .scale_x = 0x1000, .scale_y = 0x1000, .scale_z = 0x1000};
  FlatGround ground;
  FakeTransformer transformer;
  std::array<std::int16_t, 3> anchor{};
};
}  // namespace

TEST_CASE("Actor ground shadow queues every face and reports the anchor",
          "[render][model-geometry][shadow]") {
  ShadowFixture shadow;
  FakeQueue queue;
  CHECK(shadow.Draw(queue, shadow.faces) == Render::ActorShadowStatus::kDrawn);
  // The fake projection drops the shadow's zero height into screen y.
  CHECK(shadow.anchor == std::array<std::int16_t, 3>{10, 0, kDepth});
  CHECK(queue.packets.size() == Render::kShadowFaceCount);
  // The camera places the anchor, then the shadow transform projects.
  CHECK(shadow.transformer.transforms == 2);

  FakeQueue full;
  full.accept = false;
  CHECK(shadow.Draw(full, shadow.faces) ==
        Render::ActorShadowStatus::kBufferFull);
}

TEST_CASE("Actor ground shadow refuses meshes it would read past",
          "[render][model-geometry][shadow]") {
  ShadowFixture shadow;
  FakeQueue untouched;
  auto bad_faces = shadow.faces;
  bad_faces[5] = 0x480400;  // Corner 2 names vertex 18 of 18.
  CHECK(shadow.Draw(untouched, bad_faces) ==
        Render::ActorShadowStatus::kInvalidMesh);
  bad_faces[5] = 0x080402;  // Corner 0 is not word aligned.
  CHECK(shadow.Draw(untouched, bad_faces) ==
        Render::ActorShadowStatus::kInvalidMesh);
  CHECK(shadow.Draw(untouched, shadow.faces, Render::kShadowVertexCount - 1) ==
        Render::ActorShadowStatus::kInvalidMesh);
  CHECK(untouched.packets.empty());
}

TEST_CASE("Live model extents follow loads, copies and releases",
          "[render][model-geometry][live]") {
  std::array<std::byte, 0x100> loaded{};
  std::array<std::byte, 0x40> copy{};
  CHECK(Render::LiveModelBytes(loaded.data()).empty());

  Render::RecordLiveModelExtent(loaded.data(), 0x80);
  CHECK(Render::LiveModelBytes(loaded.data()).size() == 0x80);
  // Only the exact start of a recorded model resolves.
  CHECK(Render::LiveModelBytes(loaded.data() + 4).empty());

  Render::RecordLiveModelCopy(copy.data(), loaded.data(), copy.size());
  CHECK(Render::LiveModelBytes(copy.data()).size() == copy.size());

  // A new extent that overlaps an old one replaces it.
  Render::RecordLiveModelExtent(loaded.data() + 0x40, 0x40);
  CHECK(Render::LiveModelBytes(loaded.data()).empty());
  CHECK(Render::LiveModelBytes(loaded.data() + 0x40).size() == 0x40);

  Render::ForgetLiveModelExtent(loaded.data() + 0x40);
  CHECK(Render::LiveModelBytes(loaded.data() + 0x40).empty());
  // A copy of an unrecorded model loses its own extent.
  Render::RecordLiveModelCopy(copy.data(), loaded.data(), copy.size());
  CHECK(Render::LiveModelBytes(copy.data()).empty());
}

TEST_CASE("Live gimmick and weapon projection refuse unrecorded models",
          "[render][model-geometry][live]") {
  auto model = FlatTriangleModel();
  VS::Field::GimmickInstance object{};
  std::memcpy(&object, &kTriangleCounts, sizeof kTriangleCounts);
  object.model = reinterpret_cast<VS::Actors::ShpModel*>(model.data());
  VS::Actors::modelRenderContext.projected_vertex_count = 7;
  CHECK_FALSE(Render::ProjectLiveGimmickModel(object));
  CHECK(VS::Actors::modelRenderContext.projected_vertex_count == 0);

  VS::Actors::WeaponModel weapon{};
  weapon.bone_count = kTriangleCounts.bones;
  weapon.vertex_group_count = kTriangleCounts.groups;
  weapon.triangle_count = kTriangleCounts.triangles;
  weapon.quad_count = kTriangleCounts.quads;
  weapon.other_primitive_count = kTriangleCounts.other;
  weapon.section_offsets =
      reinterpret_cast<VS::Actors::WeaponModelData*>(model.data());
  VS::Actors::modelRenderContext.projected_vertex_count = 7;
  CHECK_FALSE(Render::ProjectLiveWeaponModel(weapon));
  CHECK(VS::Actors::modelRenderContext.projected_vertex_count == 0);
}
