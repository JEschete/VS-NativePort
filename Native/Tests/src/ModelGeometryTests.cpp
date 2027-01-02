#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/ActorTexture.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/AnimationPoseLive.hpp"
#include "Actors/AppearanceLive.hpp"
#include "Actors/AppearanceLiveState.hpp"
#include "Actors/AppearanceTransitionLive.hpp"
#include "Actors/ModelDrawingLive.hpp"
#include "Actors/ModelRenderingLiveState.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/TextureAnimation.hpp"
#include "Actors/TextureAnimationLive.hpp"
#include "Actors/Textures.hpp"
#include "Actors/WeaponModel.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundSlotsLive.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Diagnostics/CharacterInspection.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelGeometry.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/ModelMesh.hpp"
#include "Render/ModelReference.hpp"
#include "Render/ModelWorkspace.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomTextures.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/Textures.hpp"
#include "State/Timers.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/NativeGpu.hpp"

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

class NativePolygonQueue final : public Render::ModelPolygonQueue {
 public:
  bool Emit(const Render::DrawPolygon& polygon, std::uint32_t depth) override {
    if (!accept) return false;
    polygons.push_back(polygon);
    depths.push_back(depth);
    return true;
  }

  bool accept = true;
  std::vector<Render::DrawPolygon> polygons;
  std::vector<std::uint32_t> depths;
};

std::shared_ptr<const Render::TextureInstance> NativeModelTexture() {
  auto image = std::make_shared<VS::Content::NativeImage>();
  image->depth = VS::Content::ImageDepth::kIndexed8;
  image->width = 32;
  image->height = 16;
  image->indices.resize(std::size_t{image->width} * image->height);
  image->palettes.resize(4, std::vector<std::uint16_t>(256));
  constexpr std::array<std::uint16_t, 5> kColors{0, 0x8000, 0x001F, 0x83E0,
                                                 0x7C00};
  constexpr std::array<std::uint8_t, 5> kIndices{0, 1, 2, 128, 255};
  for (std::size_t i = 0; i < kIndices.size(); ++i) {
    image->palettes[1][kIndices[i]] = kColors[i];
    image->palettes[3][kIndices[i]] = kColors[(i + 1) % kColors.size()];
  }
  for (std::size_t i = 0; i < image->indices.size(); ++i) {
    image->indices[i] = kIndices[i % kIndices.size()];
  }
  return std::make_shared<Render::TextureInstance>(
      VS::test_support::Required(Render::TextureInstance::Create(image)));
}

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
  REQUIRE(Render::DrawModelFlatPolygons(
              {kTriangleCounts, model, projected.View()},
              Render::kNeutralModelTint, queue.Bind(surface),
              queue) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.packets.size() == 1);
  // (3 * 100 * 341) >> 12, less the normal group's one-step bias.
  CHECK(queue.depths[0] == 23);
  CHECK(queue.packets[0].size() <= Render::kModelPacketWords);

  FakeQueue full;
  full.accept = false;
  CHECK(Render::DrawModelFlatPolygons(
            {kTriangleCounts, model, projected.View()},
            Render::kNeutralModelTint, full.Bind(surface),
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
    return Render::DrawModelFlatPolygons({counts, data, view},
                                         Render::kNeutralModelTint,
                                         queue.Bind(surface), queue);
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
            Render::kNeutralModelTint, queue.Bind(surface),
            {.pulse_mask = 0x80},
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
  REQUIRE(draw(source, Render::kNeutralModelTint, legacy.Bind(surface),
               overrides, legacy) == Render::ModelDrawStatus::kDrawn);
  const auto mesh = CompileMesh(model);
  FakeQueue native;
  CHECK(Render::DrawModelMesh({mesh, projection}, Render::kNeutralModelTint,
                              native.Bind(surface), overrides,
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

TEST_CASE("Typed projection uses independent instance positions",
          "[render][model-geometry][native-model-rendering]") {
  const auto mesh = CompileMesh(NativeTriangleModel());
  auto vertices = mesh.vertices;
  vertices.front() = {20, 30, 100};
  std::array<std::int32_t, 3> screens{};
  std::array<std::int32_t, 3> depths{};
  FakeTransformer transformer;
  REQUIRE(
      Render::ProjectModelMesh(mesh, vertices, 2, transformer, screens, depths)
          .has_value());
  CHECK(screens.front() == Pack(20, 30));
  CHECK(mesh.vertices.front().x == 10);
  REQUIRE(Render::ProjectModelMesh(mesh, 2, transformer, screens, depths)
              .has_value());
  CHECK(screens.front() == Pack(10, 10));
}

TEST_CASE("Typed projection rejects mismatched instance vertex counts",
          "[render][model-geometry][native-model-rendering]") {
  const auto mesh = CompileMesh(NativeTriangleModel());
  auto vertices = mesh.vertices;
  vertices.resize(GENERATE(2U, 4U));
  std::array<std::int32_t, 4> screens{-1, -1, -1, -1};
  std::array<std::int32_t, 4> depths{-1, -1, -1, -1};
  FakeTransformer transformer;
  const auto result =
      Render::ProjectModelMesh(mesh, vertices, 2, transformer, screens, depths);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error() == Render::ModelProjectionError::kIncompleteVertices);
  CHECK(transformer.bones.empty());
  CHECK(screens == std::array<std::int32_t, 4>{-1, -1, -1, -1});
  CHECK(depths == screens);
}

TEST_CASE("Native actor layout applies values without source bank addresses",
          "[model-geometry][native-actor-geometry][native-shp-layout]") {
  VS::Actors::ActorRecord actor{};
  VS::Content::ShpLayout layout;
  layout.texture_overlays[7] = {3, 7, 11, 15};
  layout.texture_scroll_bounds[3].bounces = true;
  layout.texture_scroll_bounds[3].initial_step_x = 255;
  layout.collision_radius = 60000;
  layout.anchor_height = -180;
  layout.floor_lit = true;
  layout.special_sequence_lbas[0] = 95000;
  actor.special_sequence_lbas[0] = 100;
  REQUIRE(VS::Actors::ApplyActorModelLayout(actor, layout));
  CHECK(actor.texture_overlays[7].height == 15);
  CHECK(actor.texture_scroll_bounds[3].bounces == 1);
  CHECK(actor.texture_scroll_bounds[3].initial_step_x == 255);
  CHECK(actor.collision_radius == 60000);
  CHECK(actor.anchor_height == -180);
  CHECK(actor.floor_lit == 1);
  CHECK(actor.special_sequence_lbas[0] == 0);
}

TEST_CASE("Invalid native actor layouts preserve the existing record",
          "[model-geometry][native-actor-geometry][native-shp-layout]") {
  VS::Actors::ActorRecord actor{};
  actor.collision_radius = 777;
  actor.special_sequence_lbas[0] = 100;
  VS::Content::ShpLayout layout;
  SECTION("top-level reserved bits") { layout.reserved648_bits17 = 0x8000; }
  SECTION("scroll reserved bits") {
    layout.texture_scroll_bounds[3].reserved_bits1 = 128;
  }
  CHECK_FALSE(VS::Actors::ApplyActorModelLayout(actor, layout));
  CHECK(actor.collision_radius == 777);
  CHECK(actor.special_sequence_lbas[0] == 100);
}

TEST_CASE("Native body geometry owns independent vertices and pose locks",
          "[model-geometry][native-actor-geometry]") {
  auto definition = std::make_shared<VS::Content::ShpModelDocument>();
  static_cast<VS::Content::ShpModel&>(definition->shp) =
      NativeTriangleModel(257);
  definition->shp.bones[1].pose_lock_slot = 2;
  const auto built = VS::Actors::BuildActorGeometry(definition);
  REQUIRE(built.has_value());
  if (!built) return;
  VS::Actors::ActorGeometryInstance first(*built);
  VS::Actors::ActorGeometryInstance second(*built);
  first.vertices.front().x = 32767;
  first.pose_lock_slots[1] = 0;
  first.projected = true;
  REQUIRE(VS::Actors::MoveActorGeometryVertex(first, 0, {1, -30, 0}));
  CHECK(first.vertices.front().x == -32768);
  CHECK(first.vertices.front().y == -20);
  CHECK_FALSE(first.projected);
  CHECK(second.vertices.front().x == 10);
  CHECK(second.pose_lock_slots[1] == 2);
}

TEST_CASE("Native body geometry refuses unusable skeletons before publication",
          "[model-geometry][native-actor-geometry]") {
  auto definition = std::make_shared<VS::Content::ShpModelDocument>();
  static_cast<VS::Content::ShpModel&>(definition->shp) = NativeTriangleModel();
  SECTION("parent is not earlier") { definition->shp.bones[1].parent = 1; }
  SECTION("invalid pose lock") { definition->shp.bones[1].pose_lock_slot = 3; }
  SECTION("pose capacity") {
    definition->shp.bones.resize(VS::Actors::kMaxPoseBones + 1);
  }
  CHECK_FALSE(VS::Actors::BuildActorGeometry(definition).has_value());
}

namespace {
class LiveBodyGeometryWorld {
 public:
  static constexpr int kFirstSlot = 2;
  std::array<VS::Actors::ActorRecord, 2> actors{};
  VS::Core::Math::MATRIX camera{};
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(0x20000 / sizeof(std::uint32_t));
  std::array<std::uint32_t, 2048> ordering{};

  LiveBodyGeometryWorld() {
    for (std::size_t index = 0; index < actors.size(); ++index) {
      auto& actor = actors[index];
      const auto slot = kFirstSlot + index;
      saved_actors_[index] = VS::Actors::actorRecords[slot];
      VS::Actors::actorRecords[slot] = &actor;
      actor.instance.slot = static_cast<std::uint8_t>(slot);
      actor.instance.bone_count = 2;
      actor.instance.scale_x = actor.instance.scale_y = actor.instance.scale_z =
          actor.scale = 4096;
      for (auto& scale : actor.blend_pose.scale_keys) scale = {64, 64, 64, 0};
    }
    camera.m[0][0] = camera.m[1][1] = camera.m[2][2] = 4096;
    VS::Actors::boneMatrixScratch = camera;
    Render::FrameScratchpad() = {};
    Render::packetScratch.primitive_cursor = primitives.data();
    Render::packetScratch.ordering_table = ordering.data();
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    REQUIRE(Render::GameFrameDrawList().OpenField(0, ordering.size()));
    Render::frameBuf = 0;
    Render::legacyPrimitiveBuffers[0] = primitives.data();
    *Render::ModelWorkspace() = {};
    Render::ModelWorkspace()->root_offset.vz = 512;
    VS::test_support::SetProjectionDistance(256);
    VS::test_support::SetScreenOffset(160, 120);
  }
  ~LiveBodyGeometryWorld() {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    VS::Content::ResetLiveActorAssetResources();
    for (std::size_t index = 0; index < actors.size(); ++index) {
      VS::Actors::actorRecords[kFirstSlot + index] = saved_actors_[index];
    }
    Render::FrameScratchpad() = saved_frame_;
    Render::frameBuf = saved_frame_index_;
    Render::legacyPrimitiveBuffers[0] = saved_buffer_;
    *Render::ModelWorkspace() = saved_workspace_;
    VS::Actors::skeletonPose = saved_pose_;
    VS::Actors::boneMatrixScratch = saved_camera_;
    VS::test_support::SetProjection(saved_projection_);
  }
  LiveBodyGeometryWorld(const LiveBodyGeometryWorld&) = delete;
  LiveBodyGeometryWorld& operator=(const LiveBodyGeometryWorld&) = delete;
  LiveBodyGeometryWorld(LiveBodyGeometryWorld&&) = delete;
  LiveBodyGeometryWorld& operator=(LiveBodyGeometryWorld&&) = delete;

  static std::shared_ptr<VS::Content::ShpModelDocument> Definition(
      std::uint16_t groups = 1) {
    auto definition = std::make_shared<VS::Content::ShpModelDocument>();
    static_cast<VS::Content::ShpModel&>(definition->shp) =
        NativeTriangleModel(groups);
    definition->id = "model.test-body";
    definition->shp.bones[0].length = 120;
    definition->shp.bones[1].length = 80;
    definition->shp.bones[1].tag = 0xF0;
    return definition;
  }
  VS::Actors::ActorGeometryInstance& State(std::size_t index = 0) {
    auto* state = VS::Actors::LiveActorGeometry(actors.at(index));
    REQUIRE(state != nullptr);
    if (state == nullptr) {
      throw std::logic_error("native body geometry missing");
    }
    return *state;
  }

 private:
  std::array<VS::Actors::ActorRecord*, 2> saved_actors_{};
  Render::FrameScratch saved_frame_ = Render::FrameScratchpad();
  int saved_frame_index_ = Render::frameBuf;
  void* saved_buffer_ = Render::legacyPrimitiveBuffers[0];
  Render::ModelScratchpad saved_workspace_ = *Render::ModelWorkspace();
  VS::Actors::SkeletonPose saved_pose_ = VS::Actors::skeletonPose;
  VS::Core::Math::MATRIX saved_camera_ = VS::Actors::boneMatrixScratch;
  VS::Core::Math::PerspectiveProjection saved_projection_ =
      VS::Render::LiveFrameProjection();
};

class LiveBodyQueueWorld : public LiveBodyGeometryWorld {
 public:
  static constexpr VS::Content::ActorAssetOwner kOwner{.value = 199};
  explicit LiveBodyQueueWorld(int first_slot = kFirstSlot,
                              int second_slot = kFirstSlot + 1)
      : first_slot_(first_slot),
        second_slot_(second_slot),
        saved_first_(VS::Actors::actorRecords[first_slot]),
        saved_second_(VS::Actors::actorRecords[second_slot]) {
    VS::Content::ClearLiveActorAssetQueue();
    VS::Content::ResetLiveActorAssetResources();
    active = this;
    for (std::size_t index = 0; index < actors.size(); ++index) {
      VS::Actors::actorRecords[kFirstSlot + index] = nullptr;
    }
    VS::Actors::actorRecords[first_slot_] = nullptr;
    VS::Actors::actorRecords[second_slot_] = nullptr;
    std::ranges::fill(Render::legacyActorTextureSlots, Render::TextureSlot{});
    VS::Actors::textureSlotOrigins.fill(0);
    Render::InitializeLiveClutAnimation();
    for (std::size_t slot = 0; slot < VS::Content::kActorTextureSlots; ++slot) {
      VS::Actors::textureSlotRowOffsets[slot] =
          static_cast<std::uint8_t>(slot % 4);
    }
    VS::Actors::roomActorScale.vx = 4096;
  }
  ~LiveBodyQueueWorld() {
    VS::Content::ClearLiveActorAssetQueue();
    for (const auto ticket : tickets_) {
      VS::Content::ForgetLiveActorAsset(ticket);
    }
    for (std::size_t index = 0; index < actors.size(); ++index) {
      VS::Content::DiscardLiveActorModel(
          index == 0 ? first_slot_ : second_slot_, &actors[index]);
    }
    VS::Actors::actorRecords[first_slot_] = saved_first_;
    VS::Actors::actorRecords[second_slot_] = saved_second_;
    VS::Content::ResetLiveActorAssetResources();
    std::ranges::copy(saved_textures_, Render::legacyActorTextureSlots);
    VS::Actors::textureSlotRowOffsets = saved_rows_;
    VS::Actors::textureSlotOrigins = saved_origins_;
    Render::InitializeLiveClutAnimation();
    Render::GamePages().Upload(
        {0, 0, Render::PageSpace::kWidth, Render::PageSpace::kHeight},
        saved_pixels_.data());
    VS::Actors::roomActorScale = saved_room_scale_;
    active = nullptr;
  }
  LiveBodyQueueWorld(const LiveBodyQueueWorld&) = delete;
  LiveBodyQueueWorld& operator=(const LiveBodyQueueWorld&) = delete;
  LiveBodyQueueWorld(LiveBodyQueueWorld&&) = delete;
  LiveBodyQueueWorld& operator=(LiveBodyQueueWorld&&) = delete;

  static VS::Content::AssetAddress Memory(VS::Content::ActorAssetOwner owner,
                                          VS::Content::ActorRecordTable table,
                                          int slot) {
    if (active == nullptr || owner != kOwner ||
        table != VS::Content::ActorRecordTable::kActor) {
      return VS::Content::AssetAddress::kNone;
    }
    const int index = slot == active->first_slot_    ? 0
                      : slot == active->second_slot_ ? 1
                                                     : -1;
    if (index < 0) return VS::Content::AssetAddress::kNone;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<VS::Content::AssetAddress>(
        reinterpret_cast<std::uintptr_t>(&active->actors[index]));
  }
  VS::Content::ActorAssetTicket Submit(
      std::shared_ptr<const VS::Content::ShpModelDocument> definition,
      std::int8_t slot = -1, std::int16_t model = 9,
      VS::Content::ActorModelResourceRef lender = {}, std::uint8_t variant = 0,
      std::shared_ptr<const VS::Content::ShpModelDocument> texture = {}) {
    const VS::Content::ActorAssetRequest request{
        .kind = static_cast<std::uint8_t>(
            VS::Content::ActorAssetKind::kActorModelLoad),
        .target_slot =
            slot == -1 ? static_cast<std::int8_t>(first_slot_) : slot,
        .model_id = model,
        .native_model = std::move(definition),
        .native_texture_lender = std::move(lender),
        .native_texture = std::move(texture),
        .variant = variant};
    return SubmitRequest(request);
  }
  VS::Content::ActorAssetTicket SubmitSequence(std::int8_t slot,
                                               std::int16_t model,
                                               std::uint8_t kind = 0) {
    return SubmitRequest({.kind = static_cast<std::uint8_t>(
                              VS::Content::ActorAssetKind::kSequenceLoad),
                          .target_slot = slot,
                          .model_id = model,
                          .sub_kind = kind});
  }
  VS::Content::ActorAssetTicket SubmitRequest(
      const VS::Content::ActorAssetRequest& request) {
    const auto ticket =
        VS::Content::SubmitLiveActorAsset(request, kOwner, &Memory);
    if (!ticket) throw std::logic_error("native body asset request refused");
    tickets_.push_back(*ticket);
    return *ticket;
  }
  void Complete(VS::Content::ActorAssetTicket ticket) {
    for (int tick = 0; tick < 4; ++tick) {
      VS::Content::UpdateLiveActorAssetQueue();
    }
    REQUIRE(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
            VS::Content::ActorAssetOutcome::kLoaded);
  }
  std::shared_ptr<VS::Actors::ActorTextureInstance> Texture(
      std::size_t index = 0) const {
    auto texture = VS::Actors::LiveActorTexture(actors.at(index));
    if (!texture) throw std::logic_error("fixture actor has no native texture");
    return texture;
  }
  void PrepareDrawing() {
    auto& actor = actors.front();
    actor.instance.scale_x = actor.instance.scale_y = actor.instance.scale_z =
        actor.scale = 4096;
    for (auto& scale : actor.blend_pose.scale_keys) scale = {64, 64, 64, 0};
  }
  // The fixture face samples texel (1, 1) of the 8-pixel-wide fixture texture.
  static constexpr std::size_t kSampledPixel = 9;
  static std::shared_ptr<VS::Content::ShpModelDocument> Model() {
    auto definition = Definition(257);
    auto& shp = definition->shp;
    shp.bones[1].tag = 3;
    shp.bones[1].joint_init = 123;
    shp.layout.collision_radius = 55;
    shp.layout.texture_scroll_bounds[0].initial_step_x = 255;
    VS::Content::ShpTexture texture;
    texture.width_byte = 4;
    texture.height_byte = 32;
    texture.palette_words = 16;
    texture.palettes.resize(32, 0x7FFF);
    texture.pixels.resize(std::size_t{texture.RowBytes()} * texture.Height(),
                          1);
    shp.texture = std::move(texture);
    return definition;
  }
  static std::shared_ptr<VS::Content::ShpModelDocument> Borrower(
      const VS::Content::ShpModelDocument& lender) {
    const auto& texture = lender.shp.texture;
    if (!texture) throw std::logic_error("fixture lender needs a texture");
    auto definition = Model();
    definition->shp.texture.reset();
    definition->shp.lender = 77;
    definition->shp.colored = lender.shp.colored;
    definition->lender_texture =
        VS::Content::ShpTextureSize{texture->Width(), texture->Height()};
    return definition;
  }
  static std::shared_ptr<VS::Content::ShpModelDocument> AnimatedModel() {
    auto definition = Model();
    VS::Content::SeqBank bank;
    bank.motion = {
        VS::Content::SeqUnread{std::vector<std::byte>(65536)},
        VS::Content::SeqTrack{.start = VS::Content::SeqStart::kVector,
                              .initial = {2, 4, 6},
                              .commands = {{.frames = 7, .axes = {2, 0, 0}}}}};
    bank.clips = {
        {.length = 8,
         .base = std::nullopt,
         .events = std::nullopt,
         .root = VS::Content::SeqOwn{1},
         .travel = std::nullopt,
         .rotations = {VS::Content::SeqOwn{1}, VS::Content::SeqOwn{1}},
         .scales = std::nullopt}};
    bank.map = {0};
    definition->embedded_sequence = std::move(bank);
    return definition;
  }
  static std::shared_ptr<VS::Content::ShpModelDocument> ReloadTexture() {
    auto definition = Model();
    definition->id = "model.texture-reload";
    definition->shp.layout.collision_radius = 777;
    auto& texture = definition->shp.texture;
    if (!texture) throw std::logic_error("reload fixture needs a texture");
    texture->palettes[0] = 0x1234;
    texture->pixels[0] = 2;
    return definition;
  }

 private:
  static inline LiveBodyQueueWorld* active = nullptr;
  int first_slot_ = kFirstSlot;
  int second_slot_ = kFirstSlot + 1;
  VS::Actors::ActorRecord* saved_first_ = nullptr;
  VS::Actors::ActorRecord* saved_second_ = nullptr;
  std::array<Render::TextureSlot, VS::Content::kActorTextureSlots>
      saved_textures_ = std::to_array(Render::legacyActorTextureSlots);
  VS::Actors::TextureSlotRows saved_rows_ = VS::Actors::textureSlotRowOffsets;
  VS::Actors::TextureSlotOrigins saved_origins_ =
      VS::Actors::textureSlotOrigins;
  std::vector<std::uint16_t> saved_pixels_{Render::GamePages().Pixels().begin(),
                                           Render::GamePages().Pixels().end()};
  std::vector<VS::Content::ActorAssetTicket> tickets_;
  VS::Core::Math::VECTOR saved_room_scale_ = VS::Actors::roomActorScale;
};

class LiveModelSourceWorld : public LiveBodyQueueWorld {
 public:
  explicit LiveModelSourceWorld(int slot = kFirstSlot)
      : LiveBodyQueueWorld(slot) {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) throw std::runtime_error(opened.error());
    VS::Content::legacyShpDiscOffsets.fill(0);
    VS::Content::legacyShpSectorCounts.fill(0);
    Source(0, "OBJ/00.SHP");
    Source(2, "OBJ/02.SHP");
    Source(6, "OBJ/06.SHP");
    Source(13, "OBJ/0D.SHP");
    Source(27, "OBJ/1B.SHP");
  }
  ~LiveModelSourceWorld() {
    VS::Content::legacyShpDiscOffsets = saved_offsets_;
    VS::Content::legacyShpSectorCounts = saved_sectors_;
  }
  LiveModelSourceWorld(const LiveModelSourceWorld&) = delete;
  LiveModelSourceWorld& operator=(const LiveModelSourceWorld&) = delete;
  LiveModelSourceWorld(LiveModelSourceWorld&&) = delete;
  LiveModelSourceWorld& operator=(LiveModelSourceWorld&&) = delete;

 private:
  static void Source(std::size_t model, std::string_view path) {
    const auto* store = VS::Content::DataStore::Get();
    if (store == nullptr) throw std::logic_error("fixture needs a data store");
    const auto* file = store->Find(path);
    const auto* base = store->Find("OBJ/00.SHP");
    if (file == nullptr || base == nullptr) {
      throw std::logic_error("fixture SHP source is missing");
    }
    const auto offset = file->lba - base->lba;
    const auto sectors = file->SectorCount();
    if (!std::in_range<std::uint16_t>(offset) ||
        !std::in_range<std::uint8_t>(sectors)) {
      throw std::logic_error("fixture SHP source is outside the import table");
    }
    VS::Content::legacyShpDiscOffsets.at(model) =
        static_cast<std::uint16_t>(offset);
    VS::Content::legacyShpSectorCounts.at(model) =
        static_cast<std::uint8_t>(sectors);
  }
  VS::Content::DataStore::ScopedOverride store_;
  VS::Content::legacy_files::ShpOffsets saved_offsets_ =
      VS::Content::legacyShpDiscOffsets;
  VS::Content::legacy_files::ShpSectors saved_sectors_ =
      VS::Content::legacyShpSectorCounts;
};

class LiveMaterialSourceWorld : public LiveModelSourceWorld {
 public:
  LiveMaterialSourceWorld() {
    VS::Content::legacyMaterialSequenceDiscOffsets.fill(0);
    VS::Content::legacyMaterialSequenceSectorCounts.fill(0);
    for (auto& row : VS::Content::legacyMaterialModelSequenceDiscOffsets) {
      row.fill(0);
    }
    for (auto& row : VS::Content::legacyMaterialModelSequenceSectorCounts) {
      row.fill(0);
    }
    const auto work = Source("OBJ/00CCBT1.SEQ", 0x18043);
    VS::Content::legacyMaterialSequenceDiscOffsets[1] = work.first;
    VS::Content::legacyMaterialSequenceSectorCounts[1] = work.second;
    const auto special = Source("OBJ/00BT2B00.SEQ", 0x1943E);
    VS::Content::legacyMaterialModelSequenceDiscOffsets[2][0] = special.first;
    VS::Content::legacyMaterialModelSequenceSectorCounts[2][0] = special.second;
  }
  ~LiveMaterialSourceWorld() {
    VS::Content::legacyMaterialSequenceDiscOffsets = work_offsets_;
    VS::Content::legacyMaterialSequenceSectorCounts = work_sectors_;
    VS::Content::legacyMaterialModelSequenceDiscOffsets = model_offsets_;
    VS::Content::legacyMaterialModelSequenceSectorCounts = model_sectors_;
  }
  LiveMaterialSourceWorld(const LiveMaterialSourceWorld&) = delete;
  LiveMaterialSourceWorld& operator=(const LiveMaterialSourceWorld&) = delete;
  LiveMaterialSourceWorld(LiveMaterialSourceWorld&&) = delete;
  LiveMaterialSourceWorld& operator=(LiveMaterialSourceWorld&&) = delete;

 private:
  static std::pair<std::uint16_t, std::uint8_t> Source(
      std::string_view path, std::uint32_t first_sector) {
    const auto* store = VS::Content::DataStore::Get();
    if (store == nullptr) throw std::logic_error("fixture needs a data store");
    const auto* file = store->Find(path);
    if (file == nullptr || file->lba < first_sector ||
        !std::in_range<std::uint16_t>(file->lba - first_sector) ||
        !std::in_range<std::uint8_t>(file->SectorCount())) {
      throw std::logic_error("fixture material source is outside its table");
    }
    return {static_cast<std::uint16_t>(file->lba - first_sector),
            static_cast<std::uint8_t>(file->SectorCount())};
  }
  VS::Content::legacy_files::MaterialOffsets work_offsets_ =
      VS::Content::legacyMaterialSequenceDiscOffsets;
  VS::Content::legacy_files::MaterialSectors work_sectors_ =
      VS::Content::legacyMaterialSequenceSectorCounts;
  VS::Content::legacy_files::ModelOffsets model_offsets_ =
      VS::Content::legacyMaterialModelSequenceDiscOffsets;
  VS::Content::legacy_files::ModelSectors model_sectors_ =
      VS::Content::legacyMaterialModelSequenceSectorCounts;
};

void CheckQueuedBodyDrawing(LiveBodyQueueWorld& world) {
  auto& actor = world.actors[0];
  CHECK(actor.pose.bone_keys[VS::Actors::kRootPoseKey].vx == 2);
  VS::Actors::UpdateLiveActorAnimationBlend(&actor);
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  REQUIRE(Render::ProjectLiveActorModel(actor, actor.bone_matrices));
  Render::DrawLiveActorPolygons(actor, {128, 128, 128, 0});
  CHECK(Render::FieldDrawCount() == 257);
  CHECK(Render::packetScratch.primitive_cursor == world.primitives.data());
}
}  // namespace

TEST_CASE("Ordinary live SHP requests resolve native geometry without file IO",
          "[native-body-queue][native-model-source]") {
  const int model = GENERATE(0, 13, 27, 254);
  LiveModelSourceWorld world;
  const auto ticket = world.Submit({}, -1, static_cast<std::int16_t>(model));
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  world.Complete(ticket);
  const auto resource = VS::Content::LiveActorModelResource(world.kFirstSlot);
  if (!resource) FAIL("ordinary model load did not publish a resource");
  CHECK(resource->NativeDefinition() != nullptr);
  CHECK(world.actors[0].instance.model == nullptr);
  CHECK(world.actors[0].model_id == (model == 254 ? 0 : model));
}

TEST_CASE(
    "Ordinary SHP resolution fails without fallback and remains retryable",
    "[native-body-queue][native-model-source]") {
  LiveModelSourceWorld world;
  {
    const VS::Content::DataStore::ScopedOverride missing_store;
    const auto refused = world.Submit({}, -1, 13);
    VS::Content::UpdateLiveActorAssetQueue();
    CHECK(VS::Content::LiveActorAssetCompletion(refused).outcome ==
          VS::Content::ActorAssetOutcome::kFailed);
    CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  }
  world.Complete(world.Submit({}, -1, 13));
  CHECK(VS::Content::LiveNativeActorModelDefinition(world.kFirstSlot) !=
        nullptr);
}

TEST_CASE("Ordinary SHP source mismatches refuse before binding records",
          "[native-body-queue][native-model-source]") {
  LiveModelSourceWorld world;
  ++VS::Content::legacyShpDiscOffsets[13];
  const auto ticket = world.Submit({}, -1, 13);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
}

TEST_CASE("Ordinary Ashley texture loads preserve the native body instance",
          "[native-body-queue][native-model-source][native-texture-reload]") {
  LiveModelSourceWorld world(0);
  world.Complete(world.Submit({}, 0, 0));
  auto* geometry = VS::Actors::LiveActorGeometry(world.actors[0]);
  if (geometry == nullptr) FAIL("initial Ashley geometry is missing");
  const auto body = VS::Content::LiveNativeActorModelDefinition(0);
  world.Complete(world.Submit({}, 0, VS::Content::kAshleyTextureModelId));
  CHECK(VS::Actors::LiveActorGeometry(world.actors[0]) == geometry);
  CHECK(VS::Content::LiveNativeActorModelDefinition(0) == body);
}

TEST_CASE("Ordinary common banks load from the resident native body",
          "[native-body-queue][native-model-source]") {
  LiveModelSourceWorld world;
  world.Complete(world.Submit({}, -1, 0));
  const auto ticket = world.SubmitSequence(world.kFirstSlot, 0);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  CHECK_FALSE(
      VS::Content::LiveActorSequenceResources(world.kFirstSlot).native_common);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(
      VS::Content::LiveActorSequenceResources(world.kFirstSlot).native_common);
}

TEST_CASE("Ordinary native battle banks preserve Ashley material follow-up",
          "[native-body-queue][native-model-source]") {
  LiveModelSourceWorld world(0);
  world.Complete(world.Submit({}, 0, 0));
  const auto ticket = world.SubmitSequence(0, 9);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(VS::Content::LiveActorSequenceResources(0).native_battle);
  CHECK(world.actors[0].sequence_model_id == 9);
  CHECK(VS::Content::legacyActorAssetRequests[0].asset_kind ==
        static_cast<std::uint8_t>(VS::Content::ActorAssetKind::kSequenceLoad));
  CHECK(VS::Content::legacyActorAssetRequests[0].sub_kind == 3);
  CHECK(VS::Content::legacyActorAssetRequests[0].material == 9);
}

TEST_CASE("Native body special slots retain banks when an absent slot refuses",
          "[native-body-queue][native-model-source]") {
  LiveBodyQueueWorld world;
  auto body = LiveBodyQueueWorld::AnimatedModel();
  if (!body->embedded_sequence) FAIL("fixture needs an animation bank");
  body->sequence_bank_ids.special[2] = "animation.special";
  body->sequences.push_back(
      {.id = "animation.special",
       .animation = {.source = {},
                     .source_sha256 = {},
                     .file = {.bones = 2, .bank = *body->embedded_sequence}}});
  world.Complete(world.Submit(body));
  world.Complete(world.SubmitSequence(world.kFirstSlot, 3, 5));
  const auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  if (animation == nullptr) FAIL("native animation instance is missing");
  const auto bank =
      static_cast<std::size_t>(VS::Content::ActorSequenceKind::kSpecial);
  CHECK(animation->banks[bank].get() ==
        &body->sequences[0].animation.file.bank);
  const auto missing = world.SubmitSequence(world.kFirstSlot, 1, 5);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(missing).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(animation->banks[bank].get() ==
        &body->sequences[0].animation.file.bank);
}

TEST_CASE("Ordinary material requests publish the native work bank",
          "[native-material-sequence][native-model-source]") {
  LiveMaterialSourceWorld world;
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .sub_kind = 3,
               .material = 1}) == 0);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK_FALSE(VS::Actors::LiveNativeMaterialSequence());
  REQUIRE(VS::Content::UpdateLiveActorAssetQueue() == 1);
  CHECK(VS::Actors::LiveNativeMaterialSequence());
  CHECK(VS::Content::legacyActorAssetRequests[0].asset_kind == 0);
}

TEST_CASE("Category special requests retain the native fallback selection",
          "[native-material-sequence][native-model-source]") {
  LiveMaterialSourceWorld world;
  world.Complete(world.Submit({}, -1, 2));
  const auto kind = GENERATE(4U, 5U);
  const auto ticket =
      world.SubmitRequest({.kind = static_cast<std::uint8_t>(
                               VS::Content::ActorAssetKind::kSequenceLoad),
                           .target_slot = world.kFirstSlot,
                           .model_id = 3,
                           .sub_kind = static_cast<std::uint8_t>(kind),
                           .material = 1});
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::legacyActorAssetRequests[0].material == 2);
  CHECK(VS::Content::legacyActorAssetRequests[0].model_id == 0);
  world.Complete(ticket);
  const auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  if (animation == nullptr) FAIL("native animation instance is missing");
  CHECK(animation->banks[static_cast<std::size_t>(
      VS::Content::ActorSequenceKind::kSpecial)]);
}

TEST_CASE("Native body bank selection preserves empty and invalid slot policy",
          "[native-body-queue][native-model-source]") {
  const auto [kind, slot, expected] =
      GENERATE(std::tuple{0, 0, VS::Content::ActorAssetOutcome::kLoaded},
               std::tuple{5, 0, VS::Content::ActorAssetOutcome::kLoaded},
               std::tuple{0, 12, VS::Content::ActorAssetOutcome::kFailed},
               std::tuple{5, 5, VS::Content::ActorAssetOutcome::kFailed});
  LiveBodyQueueWorld world;
  world.Complete(world.Submit(LiveBodyQueueWorld::Model()));
  const auto ticket =
      world.SubmitSequence(world.kFirstSlot, static_cast<std::int16_t>(slot),
                           static_cast<std::uint8_t>(kind));
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome == expected);
}

TEST_CASE("Native body queues publish geometry layout and tagged joints",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  CHECK_FALSE(VS::Content::EncodeShp(definition->shp).has_value());
  const auto ticket = world.Submit(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  world.Complete(ticket);
  CHECK(world.actors[0].instance.model == nullptr);
  CHECK(world.State().resource->mesh.groups.size() == 257);
  CHECK(world.actors[0].collision_radius == 55);
  std::array<std::uint16_t, VS::Content::kActorJointSlots> joints{};
  std::memcpy(joints.data(), world.actors[0].joint_slots, sizeof joints);
  CHECK(joints[0] == 123);
  CHECK(joints[1] == 0);
}

TEST_CASE("Native body queue resources share leases but not mutable geometry",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto texture = world.actors[0].texture_slot;
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  const auto peer = world.Submit(definition, world.kFirstSlot + 1);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::LiveActorAssetCompletion(peer).outcome ==
          VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 3);
  CHECK(world.State().resource == world.State(1).resource);
  world.State().vertices[0].x += 1;
  CHECK(world.State().vertices[0].x != world.State(1).vertices[0].x);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot + 1, false) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
}

TEST_CASE("Shared native body resources clone without a legacy parse source",
          "[native-body-queue][native-model-source][menu-actor-preview]") {
  LiveBodyQueueWorld world;
  world.Complete(world.Submit(LiveBodyQueueWorld::Model()));
  const auto resource = VS::Content::LiveActorModelResource(world.kFirstSlot);
  const auto clone =
      world.SubmitRequest({.kind = static_cast<std::uint8_t>(
                               VS::Content::ActorAssetKind::kActorModelParse),
                           .target_slot = world.kFirstSlot + 1,
                           .model_id = 14,
                           .shared_model = resource,
                           .sub_kind = 0xFF});
  world.Complete(clone);
  CHECK(VS::Content::LiveActorModelResource(world.kFirstSlot + 1) == resource);
  CHECK(world.actors[1].model_id == 14);
  CHECK(world.State().resource == world.State(1).resource);
  world.State().vertices[0].x += 1;
  CHECK(world.State().vertices[0].x != world.State(1).vertices[0].x);
}

TEST_CASE("Shared Ashley clones retain a texture-only reload snapshot",
          "[native-body-queue][native-model-source][menu-actor-preview]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  const auto texture = LiveBodyQueueWorld::ReloadTexture();
  world.Complete(world.Submit(body, 0, 0));
  world.Complete(world.Submit(texture, 0, VS::Content::kAshleyTextureModelId));
  const auto resource = VS::Content::LiveActorModelResource(0);
  world.Complete(
      world.SubmitRequest({.kind = static_cast<std::uint8_t>(
                               VS::Content::ActorAssetKind::kActorModelParse),
                           .target_slot = world.kFirstSlot + 1,
                           .model_id = 0,
                           .shared_model = resource,
                           .sub_kind = 0xFF}));
  const auto clone = VS::Content::LiveActorModelResource(world.kFirstSlot + 1);
  if (!clone) FAIL("native clone resource is missing");
  CHECK(clone == resource);
  CHECK(clone->NativeDefinition() == body);
  CHECK(clone->NativeTextureDefinition() == texture);
  CHECK(world.actors[1].texture_slot == world.actors[0].texture_slot);
}

TEST_CASE("Native actor textures reserve an entirely free slot run",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  world.Complete(world.Submit(LiveBodyQueueWorld::Model()));
  auto resident = LiveBodyQueueWorld::Model();
  REQUIRE(resident->shp.texture.has_value());
  if (!resident->shp.texture) return;
  resident->shp.texture->pixels[0] = 2;
  world.Complete(world.Submit(resident, world.kFirstSlot + 1));
  const auto occupied = world.actors[1].texture_slot;
  const auto resident_geometry = world.State(1).resource;
  REQUIRE(occupied == 1);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  auto larger = LiveBodyQueueWorld::Model();
  REQUIRE(larger->shp.texture.has_value());
  if (!larger->shp.texture) return;
  auto& texture = *larger->shp.texture;
  texture.height_byte = 64;
  texture.pixels.resize(std::size_t{texture.RowBytes()} * texture.Height(), 3);
  world.Complete(world.Submit(larger));
  CHECK(world.actors[0].texture_slot == 2);
  CHECK(world.State(1).resource == resident_geometry);
  CHECK(Render::legacyActorTextureSlots[occupied].reference_count == 2);
  if (world.actors[0].texture_slot == 0) {
    // Keep teardown balanced even when reproducing the overlapping allocator.
    Render::legacyActorTextureSlots[occupied].reference_count += 2;
  }
}

TEST_CASE("Native body refusal unwinds a reserved texture and owned record",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  auto definition = LiveBodyQueueWorld::Model();
  definition->shp.bones[1].parent = 1;
  const auto ticket = world.Submit(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  CHECK(std::ranges::all_of(
      Render::legacyActorTextureSlots,
      [](const auto& slot) { return slot.reference_count == 0; }));
}

TEST_CASE("Native borrowers bind the resolved texture in two updates",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  auto lender = VS::Content::LiveActorModelResource(world.kFirstSlot);
  const auto texture = world.actors[0].texture_slot;
  const auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  const auto ticket = world.Submit(borrower, world.kFirstSlot + 1, 13, lender);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
          VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(world.actors[1].texture_slot == texture);
  CHECK(world.actors[1].model_id == 13);
  CHECK(world.actors[1].is_8bit_texture);
  CHECK(std::memcmp(world.actors[0].palettes, world.actors[1].palettes,
                    sizeof world.actors[0].palettes) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 4);
}

TEST_CASE("Native borrowers retain and share leases after lender unload",
          "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  world.Complete(
      world.Submit(borrower, world.kFirstSlot + 1, 13,
                   VS::Content::LiveActorModelResource(world.kFirstSlot)));
  const auto texture = world.actors[0].texture_slot;
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  const auto peer =
      world.Submit(borrower, world.kFirstSlot, 14,
                   VS::Content::LiveActorModelResource(world.kFirstSlot + 1));
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::LiveActorAssetCompletion(peer).outcome ==
          VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(world.actors[0].model_id == 14);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 3);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot + 1, false) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
}

TEST_CASE(
    "Staged native borrowers keep lenders alive until completion or cancel",
    "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto texture = world.actors[0].texture_slot;
  const auto ticket = world.Submit(
      LiveBodyQueueWorld::Borrower(*definition), world.kFirstSlot + 1, 13,
      VS::Content::LiveActorModelResource(world.kFirstSlot));
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 1);
  SECTION("complete") {
    world.Complete(ticket);
    CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  }
  SECTION("cancel") {
    REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
    CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
          VS::Content::ActorAssetOutcome::kCancelled);
    CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
  }
}

TEST_CASE("Native borrowers retain the lender's indexed texture depth",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  auto lender = LiveBodyQueueWorld::Model();
  const bool four_bit = GENERATE(false, true);
  lender->shp.colored = four_bit;
  if (!lender->shp.texture) {
    throw std::logic_error("fixture lender needs a texture");
  }
  lender->shp.texture->flags =
      four_bit ? VS::Content::kShp4BitTexture : VS::Content::kShp8BitTexture;
  world.Complete(world.Submit(lender));
  const auto borrower = LiveBodyQueueWorld::Borrower(*lender);
  world.Complete(world.Submit(
      borrower, 3, 13, VS::Content::LiveActorModelResource(world.kFirstSlot)));
  CHECK(world.actors[0].is_8bit_texture == (four_bit ? 0 : 1));
  CHECK(world.actors[1].is_8bit_texture == (four_bit ? 0 : 1));
  CHECK(world.actors[1].texture_slot == world.actors[0].texture_slot);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  world.Complete(world.Submit(borrower, world.kFirstSlot, 14,
                              VS::Content::LiveActorModelResource(3)));
  CHECK(world.actors[0].is_8bit_texture == (four_bit ? 0 : 1));
}

TEST_CASE("Native borrowers load a texture without a lender actor",
          "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto texture = LiveBodyQueueWorld::Model();
  auto first = LiveBodyQueueWorld::Borrower(*texture);
  auto second = LiveBodyQueueWorld::Borrower(*texture);
  second->shp.layout.collision_radius = 99;
  const auto first_ticket =
      world.Submit(first, world.kFirstSlot, 13, {}, 0, texture);
  const auto second_ticket =
      world.Submit(second, world.kFirstSlot + 1, 14, {}, 0, texture);
  world.Complete(first_ticket);
  world.Complete(second_ticket);
  const auto slot = world.actors[0].texture_slot;
  CHECK(world.actors[1].texture_slot == slot);
  CHECK(VS::Content::LiveActorModelResource(world.kFirstSlot + 1)
            ->NativeTextureDefinition() == texture);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 4);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot + 1, false) == 0);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 0);
  world.Complete(world.Submit(first, world.kFirstSlot, 13, {}, 0, texture));
  CHECK(world.actors[0].texture_slot == slot);
}

TEST_CASE("Standalone native texture sources reject invalid bindings",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  auto texture = LiveBodyQueueWorld::Model();
  auto borrower = LiveBodyQueueWorld::Borrower(*texture);
  SECTION("missing source") { texture.reset(); }
  SECTION("dimensions") {
    borrower->lender_texture = VS::Content::ShpTextureSize{1, 1};
  }
  SECTION("invalid pixels") {
    if (!texture->shp.texture) FAIL("fixture texture is missing");
    texture->shp.texture->pixels.clear();
  }
  SECTION("own texture conflict") { borrower = LiveBodyQueueWorld::Model(); }
  const auto ticket =
      world.Submit(borrower, world.kFirstSlot, 13, {}, 0, texture);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  CHECK(Render::legacyActorTextureSlots[0].reference_count == 0);
}

TEST_CASE("Edited standalone texture snapshots do not reuse resident pixels",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  const auto texture = LiveBodyQueueWorld::Model();
  const auto borrower = LiveBodyQueueWorld::Borrower(*texture);
  world.Complete(world.Submit(borrower, world.kFirstSlot, 13, {}, 0, texture));
  auto edited = std::make_shared<VS::Content::ShpModelDocument>(*texture);
  if (!edited->shp.texture) FAIL("fixture texture is missing");
  edited->shp.texture->palettes[0] = 0x1234;
  edited->shp.texture->pixels[0] = 2;
  world.Complete(
      world.Submit(borrower, world.kFirstSlot + 1, 13, {}, 0, edited));
  CHECK(world.actors[0].texture_slot != world.actors[1].texture_slot);
  const auto first = VS::Content::LiveActorModelResource(world.kFirstSlot);
  const auto second = VS::Content::LiveActorModelResource(world.kFirstSlot + 1);
  REQUIRE(first != nullptr);
  REQUIRE(second != nullptr);
  CHECK(first->NativeTextureDefinition() == texture);
  CHECK(second->NativeTextureDefinition() == edited);
  CHECK(first != second);
}

TEST_CASE("Cancelling a standalone borrowed texture releases its slots",
          "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto texture = LiveBodyQueueWorld::Model();
  const auto borrower = LiveBodyQueueWorld::Borrower(*texture);
  const auto ticket =
      world.Submit(borrower, world.kFirstSlot, 13, {}, 0, texture);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  const auto slot = world.actors[0].texture_slot;
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 1);
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 0);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  world.Complete(world.Submit(borrower, world.kFirstSlot, 13, {}, 0, texture));
  CHECK(world.actors[0].texture_slot == slot);
}

TEST_CASE("Cold native borrowers reserve instance and resource references",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  auto& references =
      Render::legacyActorTextureSlots[world.actors[0].texture_slot]
          .reference_count;
  const auto initial = GENERATE(253, 254, 255);
  references = static_cast<std::uint8_t>(initial);
  const auto ticket = world.Submit(
      LiveBodyQueueWorld::Borrower(*definition), world.kFirstSlot + 1, 13,
      VS::Content::LiveActorModelResource(world.kFirstSlot));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  const bool fits = initial == 253;
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        (fits ? VS::Content::ActorAssetOutcome::kLoaded
              : VS::Content::ActorAssetOutcome::kFailed));
  CHECK(references == (fits ? initial + 2 : initial));
  references = VS::Actors::actorRecords[world.kFirstSlot + 1] ? 4 : 2;
}

TEST_CASE("Resident native borrowers check available texture references",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  world.Complete(
      world.Submit(borrower, world.kFirstSlot + 1, 13,
                   VS::Content::LiveActorModelResource(world.kFirstSlot)));
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  auto& references =
      Render::legacyActorTextureSlots[world.actors[1].texture_slot]
          .reference_count;
  const bool fits = GENERATE(true, false);
  references = fits ? 254 : 255;
  const auto ticket =
      world.Submit(borrower, world.kFirstSlot, 14,
                   VS::Content::LiveActorModelResource(world.kFirstSlot + 1));
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        (fits ? VS::Content::ActorAssetOutcome::kLoaded
              : VS::Content::ActorAssetOutcome::kFailed));
  CHECK(references == 255);
  references = VS::Actors::actorRecords[world.kFirstSlot] ? 3 : 2;
}

TEST_CASE("Native borrower resource reuse compares the resolved texture",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  world.Complete(
      world.Submit(borrower, world.kFirstSlot + 1, 13,
                   VS::Content::LiveActorModelResource(world.kFirstSlot)));
  const auto previous =
      VS::Content::LiveActorModelResource(world.kFirstSlot + 1);
  REQUIRE(previous != nullptr);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot + 1, false) == 0);
  auto edited = std::make_shared<VS::Content::ShpModelDocument>(*definition);
  REQUIRE(edited->shp.texture.has_value());
  if (!edited->shp.texture) return;
  edited->shp.texture->palettes[0] = 0x1234;
  world.Complete(world.Submit(edited, world.kFirstSlot + 1));
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  world.Complete(
      world.Submit(borrower, world.kFirstSlot, 13,
                   VS::Content::LiveActorModelResource(world.kFirstSlot + 1)));
  CHECK(world.actors[0].texture_slot == world.actors[1].texture_slot);
  CHECK(world.actors[0].texture_slot != previous->Definition().texture_slot);
  CHECK(std::memcmp(world.actors[0].palettes, world.actors[1].palettes,
                    sizeof world.actors[0].palettes) == 0);
}

TEST_CASE("Native borrowers reject mismatched or retired lender resources",
          "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  const auto lender = VS::Content::LiveActorModelResource(world.kFirstSlot);
  auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  SECTION("dimensions") {
    borrower->lender_texture = VS::Content::ShpTextureSize{1, 1};
  }
  SECTION("own texture conflict") { borrower = LiveBodyQueueWorld::Model(); }
  SECTION("retired resource epoch") {
    VS::Content::DiscardLiveActorModel(world.kFirstSlot, &world.actors[0]);
    VS::Content::ResetLiveActorAssetResources();
  }
  const auto ticket = world.Submit(borrower, world.kFirstSlot + 1, 13, lender);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot + 1] == nullptr);
}

TEST_CASE("Native borrowed geometry refusal preserves lender references",
          "[native-body-queue][native-body-textures][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  auto borrower = LiveBodyQueueWorld::Borrower(*definition);
  borrower->shp.bones[1].parent = 1;
  const auto texture = world.actors[0].texture_slot;
  const auto ticket =
      world.Submit(borrower, world.kFirstSlot + 1, 13,
                   VS::Content::LiveActorModelResource(world.kFirstSlot));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot + 1] == nullptr);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  CHECK(VS::Actors::LiveActorGeometry(world.actors[0]) != nullptr);
}

TEST_CASE("Native texture lenders cannot silently enter source body loading",
          "[native-body-queue][native-body-textures]") {
  LiveBodyQueueWorld world;
  world.Complete(world.Submit(LiveBodyQueueWorld::Model()));
  const VS::Content::ActorAssetRequest request{
      .kind = static_cast<std::uint8_t>(
          VS::Content::ActorAssetKind::kActorModelLoad),
      .target_slot = world.kFirstSlot + 1,
      .model_id = 13,
      .native_texture_lender =
          VS::Content::LiveActorModelResource(world.kFirstSlot)};
  CHECK_FALSE(VS::Content::SubmitLiveActorAsset(request, world.kOwner,
                                                &LiveBodyQueueWorld::Memory)
                  .has_value());
}

TEST_CASE(
    "Native body cancellation releases its staged texture and can reenter",
    "[native-body-queue][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  const auto ticket = world.Submit(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  const auto texture = world.actors[0].texture_slot;
  REQUIRE(Render::legacyActorTextureSlots[texture].reference_count == 1);
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
  world.Complete(world.Submit(definition));
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
}

TEST_CASE("Native body staging cannot publish to a displaced owner",
          "[native-body-queue][asset-ownership]") {
  VS::Actors::ActorRecord replacement{};
  LiveBodyQueueWorld world;
  const auto ticket = world.Submit(LiveBodyQueueWorld::Model());
  const int updates = GENERATE(1, 2);
  for (int tick = 0; tick < updates; ++tick) {
    VS::Content::UpdateLiveActorAssetQueue();
  }
  const auto texture = world.actors[0].texture_slot;
  VS::Actors::actorRecords[world.kFirstSlot] = &replacement;
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == &replacement);
  CHECK(VS::Actors::LiveActorGeometry(replacement) == nullptr);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
}

TEST_CASE(
    "Native body reset retires leases without later releasing a new epoch",
    "[native-body-queue][asset-ownership]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(definition));
  auto retained = VS::Content::LiveActorModelResource(world.kFirstSlot);
  const auto texture = world.actors[0].texture_slot;
  REQUIRE(retained != nullptr);
  VS::Content::DiscardLiveActorModel(world.kFirstSlot, &world.actors[0]);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
  world.Complete(world.Submit(definition, world.kFirstSlot + 1));
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
  retained.reset();
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
}

TEST_CASE("Cancelling a displaced native body leaves the foreign actor intact",
          "[native-body-queue][asset-ownership]") {
  VS::Actors::ActorRecord replacement{};
  LiveBodyQueueWorld world;
  const auto ticket = world.Submit(LiveBodyQueueWorld::Model());
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  const auto texture = world.actors[0].texture_slot;
  VS::Actors::actorRecords[world.kFirstSlot] = &replacement;
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == &replacement);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 0);
}

TEST_CASE("Native body queue reports unsupported source components",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  auto definition = LiveBodyQueueWorld::Model();
  SECTION("borrowed source texture") {
    definition->shp.texture.reset();
    definition->shp.lender = 9;
  }

  SECTION("model sound program bytes") {
    definition->shp.sound = {std::byte{1}};
  }
  SECTION("unresolved sound bank") {
    definition->sound_sequence = VS::Content::EmbeddedAudio{
        .id = "sequence.sfx.unknown", .sequence = {}};
  }
  SECTION("raw embedded sequence") {
    definition->shp.sequence = {std::byte{1}};
  }
  const auto ticket = world.Submit(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
}

TEST_CASE("Later native actors must match the published shared hierarchy",
          "[native-body-queue][native-shared-set][shared-skeleton]") {
  LiveBodyQueueWorld world;
  auto model = LiveBodyQueueWorld::Model();
  model->shp.bones.resize(3);
  auto set = std::make_shared<VS::Content::AnimationSetDocument>();
  set->entries = {
      {.source_selector = 9,
       .source_texture_row = std::nullopt,
       .actor_models = {{.model_id = "model.nine", .legacy_model_id = 9}},
       .skeleton = VS::Content::AnimationSkeletonOf(model->shp.bones),
       .animation = {.bones = 3, .bank = {}}}};
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .target_slot = 1,
               .native_animation_set = set,
               .sub_kind = 1}) == 0);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  const bool compatible = GENERATE(false, true);
  model->shp.bones[0].parent = 47;
  model->shp.bones[2].parent = compatible ? 0 : 1;
  const auto ticket = world.Submit(model);
  for (int tick = 0; tick < 4; ++tick) {
    VS::Content::UpdateLiveActorAssetQueue();
  }
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        (compatible ? VS::Content::ActorAssetOutcome::kLoaded
                    : VS::Content::ActorAssetOutcome::kFailed));
  const auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  if (compatible) {
    REQUIRE(animation != nullptr);
    if (animation != nullptr) {
      CHECK(animation->shared_banks[0].get() ==
            &set->entries[0].animation.bank);
    }
  } else {
    CHECK(VS::Actors::actorRecords[world.kFirstSlot] == nullptr);
    CHECK(animation == nullptr);
  }
}

namespace {
VS::Audio::Playback::DataRef AttachSound(
    VS::Content::ShpModelDocument& definition, std::uint16_t ticks = 512) {
  auto bank = std::make_shared<VS::Content::AudioSequence>();
  bank->id = "sequence.sfx.model.character.test";
  bank->program.sounds.emplace_back(
      VS::Core::SequenceSound{.sample_bank = 200, .pairs = {{.first = 0}}});
  bank->program.events = {{.op = VS::Core::SequenceOp::kRest, .ticks = ticks},
                          {}};
  definition.sound_sequence = VS::Content::EmbeddedAudio{bank->id, bank};
  return static_cast<VS::Audio::Playback::DataRef>(
      VS::Audio::LiveBankBuffer(bank.get()));
}
}  // namespace

TEST_CASE("Native actor sounds remain readable while another actor shares them",
          "[native-body-queue][audio][asset-ownership]") {
  LiveBodyQueueWorld world;
  auto definition = LiveBodyQueueWorld::Model();
  const auto bank = AttachSound(*definition);
  CHECK_FALSE(VS::Audio::SoundInBank(bank, 0));
  world.Complete(world.Submit(definition));
  world.Complete(world.Submit(definition, world.kFirstSlot + 1));
  const auto sound = VS::Audio::SoundInBank(bank, 0);
  if (!sound) FAIL("missing registered sound");
  const auto program = VS::Audio::BoundSound(*sound);
  REQUIRE(program.owner);
  CHECK(program.owner->program.events.front().ticks == 512);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  CHECK(VS::Audio::SoundInBank(bank, 0) == sound);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot + 1, false) == 0);
  CHECK_FALSE(VS::Audio::SoundInBank(bank, 0));
}

TEST_CASE("Retained actor sound resources stay readable across reset",
          "[native-body-queue][audio][asset-ownership]") {
  LiveBodyQueueWorld world;
  auto definition = LiveBodyQueueWorld::Model();
  const auto bank = AttachSound(*definition);
  world.Complete(world.Submit(definition));
  auto retained = VS::Content::LiveActorModelResource(world.kFirstSlot);
  REQUIRE(retained != nullptr);
  REQUIRE(VS::Content::ReleaseLiveActorModel(world.kFirstSlot, false) == 0);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(VS::Audio::SoundInBank(bank, 0).has_value());
  retained.reset();
  CHECK_FALSE(VS::Audio::SoundInBank(bank, 0));
}

TEST_CASE("An edited cue with the same actor and sound IDs gets a fresh bank",
          "[native-body-queue][audio][asset-ownership]") {
  LiveBodyQueueWorld world;
  auto original = LiveBodyQueueWorld::Model();
  const auto first = AttachSound(*original);
  world.Complete(world.Submit(original));
  auto edited = LiveBodyQueueWorld::Model();
  const auto second = AttachSound(*edited, 960);
  world.Complete(world.Submit(edited, world.kFirstSlot + 1));
  CHECK(world.State().resource != world.State(1).resource);
  CHECK(VS::Audio::SoundInBank(first, 0).has_value());
  const auto sound = VS::Audio::SoundInBank(second, 0);
  if (!sound) FAIL("missing edited model sound");
  const auto program = VS::Audio::BoundSound(*sound);
  REQUIRE(program.owner);
  CHECK(program.owner->program.events.front().ticks == 960);
}

TEST_CASE("Native body reuse retains template identity and observes edits",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  const auto first = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(first));
  SECTION("same body different template") {
    world.Complete(world.Submit(first, world.kFirstSlot + 1, 10));
    CHECK(world.State().resource == world.State(1).resource);
    CHECK(world.actors[0].model_id == 9);
    CHECK(world.actors[1].model_id == 10);
  }
  SECTION("changed body same ID") {
    auto second = std::make_shared<VS::Content::ShpModelDocument>(*first);
    second->shp.bones[0].length += 10;
    world.Complete(world.Submit(second, world.kFirstSlot + 1));
    CHECK(world.State().resource != world.State(1).resource);
    CHECK(world.State(1).resource->definition->shp.bones[0].length == 130);
  }
}

TEST_CASE("Native body initialization retains its owned embedded bank",
          "[native-body-queue]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::AnimatedModel();
  world.Complete(world.Submit(definition));
  const auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  REQUIRE(animation != nullptr);
  if (animation == nullptr) return;
  const auto& embedded = animation->banks[static_cast<std::size_t>(
      VS::Content::ActorSequenceKind::kEmbedded)];
  CHECK(embedded.get() == &*definition->embedded_sequence);
  CheckQueuedBodyDrawing(world);
  world.Complete(world.Submit(definition, world.kFirstSlot + 1));
  CHECK(VS::Actors::LiveNativeAnimation(world.actors[1]) != animation);
}

TEST_CASE("Native texture reload preserves mutable geometry and animation",
          "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::AnimatedModel(), 0, 0));
  auto& actor = world.actors[0];
  auto* geometry = &world.State();
  const auto* animation = VS::Actors::LiveNativeAnimation(actor);
  REQUIRE(animation != nullptr);
  geometry->vertices[0].x = 42;
  geometry->pose_lock_slots[1] = 1;
  const auto texture = actor.texture_slot;
  world.Complete(world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6));
  CHECK(&world.State() == geometry);
  CHECK(geometry->vertices[0].x == 42);
  CHECK(geometry->pose_lock_slots[1] == 1);
  CHECK(VS::Actors::LiveNativeAnimation(actor) == animation);
  CHECK(actor.pose.bone_keys[VS::Actors::kRootPoseKey].vx == 2);
  CHECK(actor.texture_slot == texture);
  CHECK(Render::legacyActorTextureSlots[texture].reference_count == 2);
}

TEST_CASE("Native texture reload replaces palettes but not the body definition",
          "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  const auto texture = LiveBodyQueueWorld::ReloadTexture();
  world.Complete(world.Submit(body, 0, 0));
  world.Complete(world.Submit(texture, 0, 6, {}, 1));
  const auto resource = VS::Content::LiveActorModelResource(0);
  REQUIRE(resource != nullptr);
  if (!resource) return;
  CHECK(resource->NativeDefinition() == body);
  CHECK(resource->NativeTextureDefinition() == texture);
  CHECK(world.actors[0].model_id == 0);
  CHECK(world.actors[0].collision_radius == 55);
  CHECK(world.actors[0].base_palette[0] == 0x1234);
  CHECK(world.actors[0].current_palette[0] == 0x1234);
}

TEST_CASE("Native texture reload does not overwrite borrowed textures",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0, 0));
  world.Complete(world.Submit(LiveBodyQueueWorld::Borrower(*body), 3, 13,
                              VS::Content::LiveActorModelResource(0)));
  const auto old_slot = world.actors[0].texture_slot;
  const auto geometry = world.State().resource;
  world.State().vertices[0].x = 42;
  world.Complete(world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6));
  const auto new_slot = world.actors[0].texture_slot;
  CHECK(new_slot != old_slot);
  CHECK(world.actors[1].texture_slot == old_slot);
  CHECK(world.actors[1].current_palette[0] == 0x7FFF);
  CHECK(Render::legacyActorTextureSlots[old_slot].reference_count == 2);
  CHECK(Render::legacyActorTextureSlots[new_slot].reference_count == 2);
  CHECK(world.State().resource == geometry);
  CHECK(world.State().vertices[0].x == 42);
}

TEST_CASE("Loaded actor textures share definitions but retain palette variants",
          "[native-body-queue][actor-texture-binding]") {
  LiveBodyQueueWorld world;
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.texture->palette_words = 160;
  body->shp.texture->palettes.resize(320, 0x7FFF);
  std::fill(body->shp.texture->palettes.begin() + 160,
            body->shp.texture->palettes.end(), 0x1234);
  world.Complete(world.Submit(body));
  world.Complete(world.Submit(body, 3, 9, {}, 1));
  const auto first = world.Texture();
  const auto second = world.Texture(1);
  CHECK(&first->Resource() == &second->Resource());
  CHECK(first->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK(second->Texture().Image().palettes[0][0] == 0x1234);
  const std::array<std::uint16_t, 1> changed{0x8000};
  REQUIRE(first->UpdatePalette(VS::Actors::ActorTexturePalette::kNormal, 0,
                               changed));
  CHECK(second->Texture().Image().palettes[0][0] == 0x1234);
  CHECK(body->shp.texture->palettes[0] == 0x7FFF);
}

TEST_CASE("Companion texture initialization preserves its shared pulse palette",
          "[native-body-queue][actor-texture-binding]") {
  const bool secondary_first = GENERATE(false, true);
  LiveBodyQueueWorld world(1, 16);
  const auto primary = LiveBodyQueueWorld::Model();
  const auto secondary = LiveBodyQueueWorld::Model();
  if (!primary->shp.texture || !secondary->shp.texture) {
    throw std::logic_error("fixture needs a texture");
  }
  primary->shp.texture->palette_words = 160;
  primary->shp.texture->palettes.resize(320, 0x7FFF);
  secondary->shp.colored = true;
  secondary->shp.texture->flags = VS::Content::kShp4BitTexture;
  secondary->shp.texture->palettes[0] = 0x1234;
  world.Complete(world.Submit(secondary_first ? secondary : primary,
                              secondary_first ? 16 : 1));
  world.Complete(world.Submit(secondary_first ? primary : secondary,
                              secondary_first ? 1 : 16));
  const auto first = world.Texture();
  const auto second = world.Texture(1);
  const auto color = secondary_first ? 0x7FFF : 0x1234;
  CHECK(first->Texture().Image().palettes[1][0] == color);
  CHECK(second->Texture().Image().palettes[0][0] == color);
  CHECK(first->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK_FALSE(
      second->ValidatePalette(VS::Actors::ActorTexturePalette::kPulsed));
}

TEST_CASE("Native texture reload replaces only its exact actor image",
          "[native-body-queue][native-texture-reload][actor-texture-binding]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0, 0));
  world.Complete(world.Submit(LiveBodyQueueWorld::Borrower(*body), 3, 13,
                              VS::Content::LiveActorModelResource(0)));
  const auto retained = world.Texture();
  const auto borrower = world.Texture(1);
  world.Complete(world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6));
  const auto replacement = world.Texture();
  CHECK(replacement != retained);
  CHECK(replacement->Texture().Image().indices[0] == 2);
  CHECK(replacement->Texture().Image().palettes[0][0] == 0x1234);
  CHECK(retained->Texture().Image().indices[0] == 1);
  CHECK(retained->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK(world.Texture(1) == borrower);
  CHECK(&borrower->Resource() == &retained->Resource());
}

namespace {
std::uint16_t ActorColor(int slot, VS::Actors::ActorTexturePalette palette,
                         std::size_t index) {
  const auto row = VS::Actors::LiveActorPalette({slot, palette});
  if (!row) FAIL(row.error());
  if (index >= row->colors.size()) FAIL("color outside actor row");
  return row->colors[index];
}
}  // namespace

TEST_CASE("Companion textures retain palette entries supplied by their peer",
          "[native-body-queue][actor-texture-binding]") {
  LiveBodyQueueWorld world(1, 16);
  const auto primary = LiveBodyQueueWorld::Model();
  const auto secondary = LiveBodyQueueWorld::Model();
  if (!primary->shp.texture || !secondary->shp.texture) {
    throw std::logic_error("fixture needs a texture");
  }
  primary->shp.texture->palette_words = 160;
  primary->shp.texture->palettes.resize(320, 0x7FFF);
  primary->shp.texture->palettes[100] = 0x83E0;
  secondary->shp.texture->pixels[LiveBodyQueueWorld::kSampledPixel] = 100;
  world.Complete(world.Submit(primary, 1));
  world.Complete(world.Submit(secondary, 16));
  const auto texture = world.Texture(1);
  CHECK(texture->Texture().Image().palettes[0][100] == 0x83E0);
  CHECK(texture->Texture().Image().palettes[0][100] ==
        ActorColor(1, VS::Actors::ActorTexturePalette::kPulsed, 100));
  CHECK(texture->ValidatePalette(VS::Actors::ActorTexturePalette::kNormal));
}

TEST_CASE("An empty body palette stays unbound instead of inventing colors",
          "[native-body-queue][actor-texture-binding]") {
  LiveBodyQueueWorld world;
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.texture->palette_words = 0;
  body->shp.texture->palettes.clear();
  world.Complete(world.Submit(body));
  CHECK_FALSE(VS::Actors::BindActorTextureSurface(world.Texture(), false,
                                                  Render::BlendMode::kAverage));
}

TEST_CASE("Shared-palette actor slots do not assume their own body colors",
          "[native-body-queue][actor-texture-binding]") {
  LiveBodyQueueWorld world(12);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 12));
  const auto texture = world.Texture();
  CHECK_FALSE(
      texture->ValidatePalette(VS::Actors::ActorTexturePalette::kNormal));
  CHECK_FALSE(
      texture->ValidatePalette(VS::Actors::ActorTexturePalette::kPulsed));
}

TEST_CASE("Malformed native image bindings refuse before actor publication",
          "[native-body-queue][actor-texture-binding]") {
  LiveBodyQueueWorld world(16);
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.colored = true;
  body->shp.texture->flags = VS::Content::kShp4BitTexture;
  body->shp.texture->palette_words = 32;
  body->shp.texture->palettes.resize(64, 0x1234);
  const auto before =
      ActorColor(1, VS::Actors::ActorTexturePalette::kPulsed, 0);
  const auto ticket = world.Submit(body, 16);
  for (int tick = 0; tick < 4; ++tick) {
    VS::Content::UpdateLiveActorAssetQueue();
  }
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[16] == nullptr);
  CHECK(ActorColor(1, VS::Actors::ActorTexturePalette::kPulsed, 0) == before);
}

TEST_CASE("Actor texture bindings retire without invalidating retained images",
          "[native-body-queue][actor-texture-binding][asset-ownership]") {
  VS::Actors::ActorRecord replacement{};
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = world.Texture();
  const auto before = retained->Texture().Image();
  SECTION("exact record replacement") {
    replacement.instance.slot = 0;
    VS::Actors::actorRecords[0] = &replacement;
    CHECK_FALSE(VS::Actors::LiveActorTexture(replacement));
  }
  SECTION("resource reset") { VS::Content::ResetLiveActorAssetResources(); }
  SECTION("actor release") {
    REQUIRE(VS::Content::ReleaseLiveActorModel(0, false) == 0);
  }
  CHECK_FALSE(VS::Actors::LiveActorTexture(world.actors[0]));
  CHECK(retained->Texture().Image() == before);
  CHECK(VS::Actors::BindActorTextureSurface(retained, true,
                                            Render::BlendMode::kAverage));
  const std::array<std::uint16_t, 1> colors{0x1234};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {0, VS::Actors::ActorTexturePalette::kNormal}, 0, colors));
  Render::CommitLiveClutRows();
  CHECK(retained->Texture().Image() == before);
}

TEST_CASE("Cancelled texture reload preserves the native texture instance",
          "[native-body-queue][native-texture-reload][actor-texture-binding]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = world.Texture();
  const auto before = retained->Texture().Image();
  const auto ticket = world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(world.Texture() == retained);
  CHECK(retained->Texture().Image() == before);
}

namespace {
class LiveNativeScrollWorld : public LiveBodyQueueWorld {
 public:
  explicit LiveNativeScrollWorld(
      std::shared_ptr<VS::Content::ShpModelDocument> body = Model()) {
    // Fresh pages: an earlier test can leave dithering or a draw area set.
    Render::GamePages() = Render::PageSpace{};
    Render::legacyCurrentOrderingTable = table_.data();
    VS::State::tickSpeed = 2;
    VS::Legacy::ClearOTagR(table_.data(), static_cast<int>(table_.size()));
    Render::GameFrameTextureCopies().Open();
    if (!body->shp.texture) throw std::logic_error("scroll fixture texture");
    for (std::size_t index = 0; index < kRowWidth; ++index) {
      body->shp.texture->pixels[index] = static_cast<std::uint8_t>(index + 1);
    }
    Complete(Submit(body));
    Complete(Submit(body, kFirstSlot + 1));
    auto& actor = actors[0];
    for (std::size_t layer = 0; layer < 2; ++layer) {
      actor.texture_scroll_bounds[layer] = {};
      actor.texture_scroll_bounds[layer].width = kRowWidth;
      actor.texture_scroll_bounds[layer].height = 64;
      actor.texture_scroll[layer] = {};
    }
    actor.texture_overlays[0] = {.x = 4, .y = 0, .width = 4, .height = 1};
    actor.texture_overlays[1] = {.x = 2, .y = 0, .width = 2, .height = 1};
    actor.texture_scroll[1].x = 4;
  }
  ~LiveNativeScrollWorld() {
    static_cast<void>(Render::GameFrameTextureCopies().Abandon());
    Render::legacyCurrentOrderingTable = saved_table_;
    VS::State::tickSpeed = saved_speed_;
    Render::GamePages() = std::move(saved_pages_);
  }
  LiveNativeScrollWorld(const LiveNativeScrollWorld&) = delete;
  LiveNativeScrollWorld& operator=(const LiveNativeScrollWorld&) = delete;
  LiveNativeScrollWorld(LiveNativeScrollWorld&&) = delete;
  LiveNativeScrollWorld& operator=(LiveNativeScrollWorld&&) = delete;

  void Present() { Render::GameFrameTextureCopies().Apply(); }

  void EnableDrawing() {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    REQUIRE(Render::GameFrameDrawList().OpenField(0, table_.size()));
    Render::packetScratch.ordering_table = table_.data();
  }

  std::vector<std::uint8_t> Pixels(std::size_t actor = 0) const {
    const auto& pixels = Texture(actor)->Texture().Image().indices;
    return {pixels.begin(), pixels.begin() + kRowWidth};
  }

 private:
  static constexpr std::uint8_t kRowWidth = 8;
  std::array<std::uint32_t, 0x822> table_{};
  void* saved_table_ = Render::legacyCurrentOrderingTable;
  decltype(VS::State::tickSpeed) saved_speed_ = VS::State::tickSpeed;
  Render::PageSpace saved_pages_ = Render::GamePages();
};
}  // namespace

TEST_CASE("Live scrolling queues isolated native copies in layer order",
          "[actor-texture-binding][native-texture-scroll]") {
  const bool no_legacy_slot = GENERATE(false, true);
  LiveNativeScrollWorld world;
  if (no_legacy_slot) world.actors[0].texture_slot = 0xFF;
  const auto original = world.Pixels();
  const auto palettes = world.Texture()->Texture().Image().palettes;
  VS::Actors::UpdateLiveActorTextureScrolling(&world.actors[0]);
  CHECK(Render::GameFrameTextureCopies().Count() == 2);
  CHECK(world.Pixels() == original);
  world.Present();
  CHECK(world.Pixels() == std::vector<std::uint8_t>{1, 2, 1, 2, 1, 2, 3, 4});
  CHECK(world.Pixels(1) == original);
  CHECK(world.Texture()->Texture().Image().palettes == palettes);
}

TEST_CASE("Abandoning native scrolling drops copies but not controller time",
          "[actor-texture-binding][native-texture-scroll]") {
  LiveNativeScrollWorld world;
  const auto original = world.Pixels();
  world.actors[0].texture_scroll[0].step_x = 1;
  VS::Actors::UpdateLiveActorTextureScrolling(&world.actors[0]);
  CHECK(world.actors[0].texture_scroll[0].x == 1);
  CHECK(Render::GameFrameTextureCopies().Abandon() == 2);
  world.Present();
  CHECK(world.Pixels() == original);
}

TEST_CASE("Queued native scrolling retains a retired actor texture owner",
          "[actor-texture-binding][native-texture-scroll]") {
  LiveNativeScrollWorld world;
  const auto texture = world.Texture();
  VS::Actors::UpdateLiveActorTextureScrolling(&world.actors[0]);
  VS::Content::ResetLiveActorAssetResources();
  CHECK_FALSE(VS::Actors::LiveActorTexture(world.actors[0]));
  world.Present();
  const auto& pixels = texture->Texture().Image().indices;
  CHECK(std::vector<std::uint8_t>(pixels.begin(), pixels.begin() + 8) ==
        std::vector<std::uint8_t>{1, 2, 1, 2, 1, 2, 3, 4});
}

TEST_CASE("Live native scrolling refuses a rectangle outside its own image",
          "[actor-texture-binding][native-texture-scroll]") {
  LiveNativeScrollWorld world;
  world.actors[0].texture_overlays[0].x = 7;
  world.actors[0].texture_scroll_bounds[1].width = 0;
  const auto original = world.Pixels();
  VS::Actors::UpdateLiveActorTextureScrolling(&world.actors[0]);
  CHECK(Render::GameFrameTextureCopies().Count() == 0);
  CHECK(Render::GameFrameTextureCopies().RefusedCount() == 1);
  world.Present();
  CHECK(world.Pixels() == original);
  CHECK(world.Pixels(1) == original);
}

namespace {
class LiveNativeFaceWorld : public LiveNativeScrollWorld {
 public:
  // The face samples texture row 0, where the expression overlays land.
  static std::shared_ptr<VS::Content::ShpModelDocument> FaceModel() {
    auto definition = Model();
    for (auto& face : definition->shp.parts.front()) {
      face.uvs = {0x0000, 0x0008, 0x0108, 0};
    }
    return definition;
  }
  explicit LiveNativeFaceWorld(
      std::shared_ptr<VS::Content::ShpModelDocument> body = FaceModel())
      : LiveNativeScrollWorld(std::move(body)) {
    VS::Actors::sharedSequenceBankIndex = 0;
    VS::Actors::sheathedWeaponAnimationBases[56] = 2;
    VS::Actors::sheathedWeaponAnimationBases[57] = 9;
    // Module data loaded by an earlier test would key the second channel.
    VS::Actors::secondarySlotSequences = {};
    auto image = std::make_shared<VS::Content::ImageDocument>();
    image->image = Texture()->Texture().Image();
    std::ranges::fill(image->image.indices, 7);
    image->image.indices[image->image.width + 4] = 9;
    source = std::make_shared<VS::Content::AnimationSetTextureSource>(
        VS::Content::AnimationSetTextureSource{.image = image, .origin_y = 1});
    for (auto& actor : actors) {
      REQUIRE(VS::Actors::BindLiveNativeSequence(
          actor.instance.slot, VS::Content::ActorSequenceKind::kCommon,
          std::make_shared<VS::Content::SeqBank>()));
      auto* animation = VS::Actors::LiveNativeAnimation(actor);
      if (!animation) throw std::logic_error("missing face test animation");
      animation->shared_textures[0] = source;
      actor.texture_animation_frames[0] = {
          .overlay_index = 1, .source_x = 0, .source_y = 0, .columns = 2};
      actor.texture_animation_frames[1] = {
          .overlay_index = 2, .source_x = 0, .source_y = 0, .columns = 2};
      actor.texture_overlays[0] = {.x = 0, .y = 0, .width = 4, .height = 1};
      actor.texture_overlays[1] = {.x = 4, .y = 0, .width = 4, .height = 1};
    }
  }
  ~LiveNativeFaceWorld() {
    VS::Actors::sharedSequenceBankIndex = saved_bank_;
    VS::Actors::sheathedWeaponAnimationBases[56] = saved_key_[0];
    VS::Actors::sheathedWeaponAnimationBases[57] = saved_key_[1];
    VS::Actors::secondarySlotSequences = saved_secondary_;
  }
  LiveNativeFaceWorld(const LiveNativeFaceWorld&) = delete;
  LiveNativeFaceWorld& operator=(const LiveNativeFaceWorld&) = delete;
  LiveNativeFaceWorld(LiveNativeFaceWorld&&) = delete;
  LiveNativeFaceWorld& operator=(LiveNativeFaceWorld&&) = delete;

  std::shared_ptr<const VS::Content::AnimationSetTextureSource> source;

 private:
  decltype(VS::Actors::sharedSequenceBankIndex) saved_bank_ =
      VS::Actors::sharedSequenceBankIndex;
  std::array<std::uint8_t, 2> saved_key_{
      VS::Actors::sheathedWeaponAnimationBases[56],
      VS::Actors::sheathedWeaponAnimationBases[57]};
  VS::Actors::SecondarySlotTimelines saved_secondary_ =
      VS::Actors::secondarySlotSequences;
};

void CheckBankPeerSnapshot(const VS::Game::CharacterBankPeer& peer,
                           int actor_slot, bool playing) {
  CHECK(peer.actor_slot == actor_slot);
  CHECK(peer.shared_slots == std::vector<std::size_t>{1});
  CHECK(peer.playing == playing);
  CHECK(peer.clip == (playing ? std::optional<std::size_t>{1} : std::nullopt));
  CHECK(peer.pose_frame == (playing ? std::optional<int>{7} : std::nullopt));
  CHECK(peer.shares_texture_instance == std::optional<bool>{false});
}
}  // namespace

TEST_CASE(
    "Character inspection freezes pixels while retaining expression sources",
    "[character-inspection][native-set-textures]") {
  LiveNativeFaceWorld world;
  const auto snapshot = VS::test_support::Required(
      VS::Game::InspectLiveCharacter(world.actors[0].instance.slot));
  const auto before = snapshot.texture.Image();
  VS::Actors::UploadLiveActorTextureFrame(&world.actors[0], 0, 1);
  world.Present();
  CHECK(world.Pixels()[0] == 9);
  CHECK(snapshot.texture.Image() == before);
  VS::Content::ResetLiveActorAssetResources();
  world.source.reset();
  const auto expression =
      VS::test_support::Required(VS::Game::InspectCharacterExpression(
          snapshot, {.channel = 0, .frame = 1}, 0));
  CHECK(expression.indices == std::vector<std::uint8_t>{9, 7, 7, 7});
  CHECK_FALSE(VS::Game::InspectLiveCharacter(world.actors[0].instance.slot));
}

TEST_CASE("Character inspection exposes retained unresolved bank associations",
          "[character-inspection][native-set-textures]") {
  LiveNativeFaceWorld world;
  auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  if (!animation) throw std::logic_error("missing inspection test animation");
  animation->shared_banks[0] = std::make_shared<VS::Content::SeqBank>();
  animation->pose.bank = animation->shared_banks[0];
  const auto snapshot = VS::test_support::Required(
      VS::Game::InspectLiveCharacter(world.actors[0].instance.slot));
  REQUIRE(snapshot.shared_banks.size() == 1);
  CHECK(snapshot.shared_banks.front().source.empty());
  CHECK_FALSE(snapshot.shared_banks.front().entry);
  CHECK_FALSE(snapshot.shared_banks.front().source_selector);
  CHECK(snapshot.shared_banks.front().playing);
}

namespace {
std::shared_ptr<VS::Content::ShpModelDocument> InspectedOwnBankModel() {
  auto body = LiveBodyQueueWorld::AnimatedModel();
  body->id = "model.character.inspection";
  body->source = "OBJ/7F.SHP";
  if (!body->embedded_sequence) throw std::logic_error("missing own bank");
  body->sequences = {
      {.id = "animation.character.inspection.bt1",
       .animation = {
           .source = "OBJ/7F_BT1.SEQ",
           .source_sha256 = {},
           .file = {.bones = static_cast<std::uint16_t>(body->shp.bones.size()),
                    .bank = *body->embedded_sequence}}}};
  return body;
}

void CheckSequenceEntry(const VS::Game::CharacterSequenceInspection& entry,
                        VS::Content::ActorSequenceKind kind,
                        std::string_view id, std::string_view source,
                        bool playing) {
  CHECK(entry.kind == kind);
  CHECK(entry.id == id);
  CHECK(entry.source == source);
  CHECK(entry.playing == playing);
}

void CheckOwnSequenceSnapshot(const VS::Game::CharacterInspection& snapshot) {
  using Kind = VS::Content::ActorSequenceKind;
  REQUIRE(snapshot.sequences.size() == 4);
  CheckSequenceEntry(snapshot.sequences[0], Kind::kEmbedded,
                     "model.character.inspection", "OBJ/7F.SHP", false);
  CHECK(snapshot.sequences[0].clips == 1);
  CheckSequenceEntry(snapshot.sequences[1], Kind::kCommon, "", "", false);
  CheckSequenceEntry(snapshot.sequences[2], Kind::kBattle,
                     "animation.character.inspection.bt1", "OBJ/7F_BT1.SEQ",
                     true);
  CheckSequenceEntry(snapshot.sequences[3], Kind::kSpecial, "", "", false);
  CHECK(snapshot.clip == std::optional<std::size_t>{0});
  CHECK(snapshot.clip_length == std::optional<std::uint16_t>{8});
}
}  // namespace

TEST_CASE("Character inspection names the actor's own sequence banks",
          "[character-inspection][native-set-textures]") {
  const auto body = InspectedOwnBankModel();
  LiveNativeFaceWorld world(body);
  const auto slot = world.actors[0].instance.slot;
  const auto battle = std::shared_ptr<const VS::Content::SeqBank>(
      body, &body->sequences.front().animation.file.bank);
  REQUIRE(VS::Actors::BindLiveNativeSequence(
      slot, VS::Content::ActorSequenceKind::kBattle, battle));
  // Equal values are not the owned bank.
  REQUIRE(VS::Actors::BindLiveNativeSequence(
      slot, VS::Content::ActorSequenceKind::kSpecial,
      std::make_shared<VS::Content::SeqBank>(*battle)));
  auto* animation = VS::Actors::LiveNativeAnimation(world.actors[0]);
  if (!animation) throw std::logic_error("missing inspection animation");
  animation->pose.bank = battle;
  animation->pose.clip = 0;
  CheckOwnSequenceSnapshot(
      VS::test_support::Required(VS::Game::InspectLiveCharacter(slot)));
}

TEST_CASE("Character inspection distinguishes shared banks from shared owners",
          "[character-inspection][native-set-textures]") {
  const std::string_view mode = GENERATE(
      "shared entry", "same owner", "equal values", "inactive", "unloaded");
  CAPTURE(mode);
  LiveNativeFaceWorld world;
  auto* first = VS::Actors::LiveNativeAnimation(world.actors[0]);
  auto* second = VS::Actors::LiveNativeAnimation(world.actors[1]);
  if (first == nullptr || second == nullptr) {
    throw std::logic_error("missing peer inspection animation");
  }
  auto owner = std::make_shared<std::array<VS::Content::SeqBank, 2>>();
  owner->front().clips.resize(2);
  const auto bank =
      std::shared_ptr<const VS::Content::SeqBank>(owner, &owner->front());
  const auto other =
      std::shared_ptr<const VS::Content::SeqBank>(owner, &owner->back());
  first->shared_banks[0] = bank;
  first->pose.bank = bank;
  first->pose.clip = 0;
  world.actors[0].pose.frame = 3;
  second->shared_banks[1] = bank;
  second->pose.bank = bank;
  second->pose.clip = 1;
  world.actors[1].pose.frame = 7;
  bool expected_peer = true;
  bool expected_playing = true;
  if (mode == "same owner") {
    second->shared_banks[1] = other;
    expected_peer = false;
  } else if (mode == "equal values") {
    second->shared_banks[1] = std::make_shared<VS::Content::SeqBank>(*bank);
    expected_peer = false;
  } else if (mode == "inactive") {
    second->pose.bank = other;
    expected_playing = false;
  } else if (mode == "unloaded") {
    VS::Actors::actorRecords[world.actors[1].instance.slot] = nullptr;
    expected_peer = false;
  }
  const auto snapshot = VS::test_support::Required(
      VS::Game::InspectLiveCharacter(world.actors[0].instance.slot));
  REQUIRE(snapshot.shared_banks.size() == 1);
  const auto& peers = snapshot.shared_banks.front().peers;
  REQUIRE(peers.size() == (expected_peer ? 1 : 0));
  if (expected_peer) {
    CheckBankPeerSnapshot(peers.front(), world.actors[1].instance.slot,
                          expected_playing);
  }
}

TEST_CASE("Character expression inspection refuses bounds and unbound colors",
          "[character-inspection][native-set-textures]") {
  LiveNativeFaceWorld world;
  auto snapshot = VS::test_support::Required(
      VS::Game::InspectLiveCharacter(world.actors[0].instance.slot));
  REQUIRE(snapshot.texture.ResetPalettes(2));
  std::array<std::uint16_t, 9> colors{};
  colors.fill(0x1F);
  REQUIRE(snapshot.texture.UpdatePalette(0, 0, colors));
  REQUIRE(snapshot.texture.ValidatePalette(0));
  CHECK_FALSE(VS::Game::InspectCharacterExpression(
      snapshot, {.channel = 0, .frame = 1}, 0));
  CHECK_FALSE(VS::Game::InspectCharacterExpression(
      snapshot, {.channel = 0, .frame = SIZE_MAX}, 0));
  CHECK_FALSE(VS::Game::InspectCharacterExpression(
      snapshot, {.channel = 2, .frame = 0}, 0));
  CHECK_FALSE(VS::Game::InspectLiveCharacter(-1));
}

TEST_CASE("Both native facial channels present isolated retained source pixels",
          "[actor-texture-binding][native-set-textures]") {
  LiveNativeFaceWorld world;
  world.actors[0].texture_slot = 0xFF;
  const auto before = world.Pixels();
  const auto palettes = world.Texture()->Texture().Image().palettes;
  VS::Actors::UploadLiveActorTextureFrame(&world.actors[0], 0, 1);
  VS::Actors::UploadLiveActorTextureFrame(&world.actors[0], 1, 0);
  CHECK(Render::GameFrameTextureCopies().Count() == 2);
  CHECK(world.Pixels() == before);
  world.Present();
  CHECK(world.Pixels() == std::vector<std::uint8_t>{9, 7, 7, 7, 7, 7, 7, 7});
  CHECK(world.Pixels(1) == before);
  CHECK(world.Texture()->Texture().Image().palettes == palettes);
}

TEST_CASE(
    "Native facial frames read regions wider and taller than an ETM sheet",
    "[actor-texture-binding][native-set-textures]") {
  LiveNativeFaceWorld world;
  // An ETM sheet is 128 texels wide at 8 bits and at most 256 lines; a
  // native region has neither limit, and its origin row may lie past both.
  constexpr std::uint32_t kWidth = 320;
  constexpr std::uint32_t kHeight = 300;
  constexpr std::uint32_t kOriginY = 280;
  auto image = std::make_shared<VS::Content::ImageDocument>();
  image->image = world.Texture()->Texture().Image();
  image->image.width = kWidth;
  image->image.height = kHeight;
  image->image.indices.assign(std::size_t{kWidth} * kHeight, 7);
  image->image.indices[(std::size_t{kOriginY} * kWidth) + 4] = 9;
  const auto tall = std::make_shared<VS::Content::AnimationSetTextureSource>(
      VS::Content::AnimationSetTextureSource{.image = image,
                                             .origin_y = kOriginY});
  for (auto& actor : world.actors) {
    VS::Actors::LiveNativeAnimation(actor)->shared_textures[0] = tall;
  }
  VS::Actors::UploadLiveActorTextureFrame(&world.actors[0], 0, 1);
  CHECK(Render::GameFrameTextureCopies().Count() == 1);
  world.Present();
  CHECK(Render::GameFrameTextureCopies().RefusedCount() == 0);
  const auto pixels = world.Pixels();
  CHECK(std::vector<std::uint8_t>(pixels.begin(), pixels.begin() + 4) ==
        std::vector<std::uint8_t>{9, 7, 7, 7});
}

namespace {
void ProjectTestFace(LiveNativeFaceWorld& world, bool thin) {
  world.EnableDrawing();
  auto& geometry = world.State();
  const std::array screens =
      thin ? std::array{Pack(10, 10), Pack(15, 15), Pack(50, 50)}
           : std::array{Pack(10, 10), Pack(50, 10), Pack(10, 50)};
  const std::array<Render::ProjectionDetail, 3> offsets{
      {{0, 0.5f, 100}, {0.75f, 0, 100}, {0, 0.5f, 100}}};
  for (std::size_t vertex = 0; vertex < geometry.screens.size(); ++vertex) {
    geometry.screens[vertex] = screens[vertex % screens.size()];
    geometry.depths[vertex] = 100;
    geometry.details.at(vertex) = offsets.at(vertex % offsets.size());
  }
  geometry.projected = true;
}
}  // namespace

TEST_CASE(
    "Live native model presentation sees queued facial pixels and owners",
    "[native-model-draw][native-set-textures][native-model-presentation]") {
  VS::test_support::GpuFixture gpu;
  Render::FieldText field(gpu.renderer);
  const bool stable = GENERATE(false, true);
  field.SetTextureStability(stable);
  auto definition = LiveBodyQueueWorld::Model();
  for (auto& part : definition->shp.parts) {
    for (auto& face : part) face.uvs.fill(0);
  }
  LiveNativeFaceWorld world(definition);
  ProjectTestFace(world, stable);
  auto& actor = world.actors[0];
  const std::array<std::uint16_t, 16> colors{0, 0x1F, 0, 0, 0,
                                             0, 0,    0, 0, 0x7C00};
  REQUIRE(world.Texture()->UpdatePalette(
      VS::Actors::ActorTexturePalette::kNormal, 0, colors));
  VS::Actors::UploadLiveActorTextureFrame(&actor, 0, 1);
  Render::DrawLiveActorPolygons(actor, {128, 128, 128, 0});
  CHECK_FALSE(gpu.renderer.Presentation());
  const std::weak_ptr retained = world.Texture();
  VS::Content::ResetLiveActorAssetResources();
  CHECK_FALSE(retained.expired());
  Render::ComposeFieldText(0, Render::Dithering::kOff);
  field.Begin();
  Render::ComposeFieldText(1, [] {});
  const auto shown = gpu.renderer.Presentation();
  if (!shown) FAIL("missing actor frame");
  const auto image =
      VS::test_support::Required(gpu.renderer.Readback(shown->target));
  CHECK(image.rgba.at(23 * image.size.width + 15) == 0xFFFF0000U);
  CHECK(Render::GameFrameDrawList().RefusedCount() == 0);
}

TEST_CASE("Native scripted copies and resets share frame FIFO ordering",
          "[actor-texture-binding][native-set-textures]") {
  LiveNativeFaceWorld world;
  VS::Actors::UploadLiveActorTextureOverlay(
      world.actors[0].instance.slot,
      {.overlay = 0, .source_x = 4, .source_y = 0});
  VS::Actors::ResetLiveActorTextureFrames(1);
  CHECK(Render::GameFrameTextureCopies().Count() == 1);
  world.Present();
  CHECK(world.Pixels()[0] == 9);
  VS::Actors::ResetLiveActorTextureFrames(0);
  CHECK(Render::GameFrameTextureCopies().Count() == 5);
  world.Present();
  CHECK(world.Pixels() == std::vector<std::uint8_t>(8, 7));
  CHECK(world.Pixels(1) == world.Pixels());
}

TEST_CASE("Queued facial sources survive resource retirement until abandonment",
          "[actor-texture-binding][native-set-textures]") {
  LiveNativeFaceWorld world;
  const auto texture = world.Texture();
  const std::weak_ptr source = world.source;
  VS::Actors::UploadLiveActorTextureFrame(&world.actors[0], 0, 1);
  world.source.reset();
  VS::Content::ResetLiveActorAssetResources();
  CHECK_FALSE(source.expired());
  world.Present();
  CHECK(texture->Texture().Image().indices[0] == 9);
  CHECK(Render::GameFrameTextureCopies().Abandon() == 1);
  CHECK(source.expired());
}

TEST_CASE("Native facial clocks advance without compatibility page placement",
          "[actor-texture-binding][native-set-textures]") {
  LiveNativeFaceWorld world;
  auto& slot = world.actors[0].texture_animation_slots[0];
  slot.timeline = 1;
  slot.mode =
      static_cast<std::uint8_t>(VS::Actors::TextureAnimationMode::kPlaying);
  slot.ticks = 0;
  VS::Actors::UpdateLiveActorTextureAnimations(&world.actors[0]);
  CHECK(slot.ticks == 1);
  CHECK(world.actors[1].texture_animation_slots[0].ticks == 0);
  CHECK(Render::GameFrameTextureCopies().Count() == 1);
  world.Present();
  CHECK(world.Pixels()[0] == 9);
}

TEST_CASE("Motion reset restores native faces without compatibility pages",
          "[actor-texture-binding][native-set-textures][native-face-reset]") {
  LiveNativeFaceWorld world;
  const auto before = world.Pixels();
  VS::Actors::ResetLiveActorMotionState(world.actors[0].instance.slot, 0);
  CHECK(Render::GameFrameTextureCopies().Count() == 2);
  CHECK(world.Pixels() == before);
  world.Present();
  CHECK(world.Pixels() == std::vector<std::uint8_t>(8, 7));
  CHECK(world.Pixels(1) == before);
}

TEST_CASE("Shared bank switches restore only disappearing native face sources",
          "[actor-texture-binding][native-set-textures][native-face-reset]") {
  LiveNativeFaceWorld world;
  const bool keep_source = GENERATE(false, true);
  auto& actor = world.actors[0];
  auto* animation = VS::Actors::LiveNativeAnimation(actor);
  if (animation == nullptr) FAIL("missing native face animation");
  if (keep_source) animation->shared_textures[1] = world.source;
  actor.texture_animation_slots[0].current_frame = 2;
  actor.texture_animation_slots[1].current_frame = 1;
  const auto before = world.Pixels();
  auto expected = before;
  if (!keep_source) std::fill_n(expected.begin(), 4, 7);
  CHECK(VS::Actors::SelectLiveSharedSequenceBank(2) == 0);
  CHECK(Render::GameFrameTextureCopies().Count() == (keep_source ? 0 : 1));
  CHECK(world.Pixels() == before);
  world.Present();
  CHECK(world.Pixels() == expected);
  CHECK(world.Pixels(1) == before);
  CHECK(VS::Actors::sharedSequenceBankIndex == 1);
}

TEST_CASE(
    "Actor initialization queues native facial resets after target binding",
    "[actor-texture-binding][native-set-textures][native-face-init]") {
  LiveNativeFaceWorld world;
  auto model = LiveBodyQueueWorld::Model();
  model->shp.layout.texture_cell_origins[0].columns = 1;
  model->shp.layout.texture_cell_origins[1].columns = 1;
  model->shp.layout
      .texture_overlays[VS::Actors::kFallbackSheetOverlays[0] - 1] = {
      .x = 0, .y = 0, .width = 4, .height = 1};
  model->shp.layout
      .texture_overlays[VS::Actors::kFallbackSheetOverlays[1] - 1] = {
      .x = 4, .y = 0, .width = 4, .height = 1};
  auto set = std::make_shared<VS::Content::AnimationSetDocument>();
  set->entries = {
      {.source_selector = 9,
       .source_texture_row = std::nullopt,
       .actor_models = {{.model_id = model->id,
                         .legacy_model_id = 9,
                         .texture_region =
                             VS::Content::AnimationSetTextureBinding{
                                 .model_id = model->id, .origin_y = 1}}},
       .skeleton = VS::Content::AnimationSkeletonOf(model->shp.bones),
       .animation = {.bones = world.actors[0].instance.bone_count,
                     .bank = {}}}};
  auto texture = std::make_shared<VS::Content::ActorTextureDefinition>();
  texture->regions = {
      {.model = model, .texture = model, .image = world.source->image}};
  const auto bound = VS::test_support::Required(
      VS::Content::ResolveAnimationSetTextures(set, texture));
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .target_slot = 1,
               .native_animation_set = set,
               .native_shared_textures = bound,
               .sub_kind = 1}) == 0);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::DiscardLiveActorModel(world.kFirstSlot + 1, &world.actors[1]);
  world.Complete(world.Submit(model, world.kFirstSlot + 1));
  CHECK(Render::GameFrameTextureCopies().Count() == 2);
  world.Present();
  CHECK(world.Pixels(1) == std::vector<std::uint8_t>(8, 7));
}

namespace {
VS::Actors::TextureScrolling ModelScrolling(
    const VS::Content::ShpModelDocument& model) {
  VS::Actors::TextureScrolling scrolling;
  for (std::size_t layer = 0; layer < scrolling.bounds.size(); ++layer) {
    const auto& bounds = model.shp.layout.texture_scroll_bounds[layer];
    const auto& overlay = model.shp.layout.texture_overlays[layer];
    scrolling.bounds[layer] = {.x = bounds.x,
                               .y = bounds.y,
                               .width = bounds.width,
                               .height = bounds.height,
                               .bounces = bounds.bounces};
    scrolling.states[layer] = {
        .x = bounds.x,
        .y = bounds.y,
        .step_x = static_cast<std::int8_t>(bounds.initial_step_x),
        .step_y = static_cast<std::int8_t>(bounds.initial_step_y),
        .interval = bounds.interval};
    scrolling.overlays[layer] = {.x = overlay.x,
                                 .y = overlay.y,
                                 .width = overlay.width,
                                 .height = overlay.height};
  }
  return scrolling;
}

void CompareNativeScrollPixels(
    const VS::Content::ShpModelDocument& model,
    const std::shared_ptr<const VS::Actors::ActorTextureResource>& resource) {
  const auto texture =
      std::make_shared<Render::TextureInstance>(VS::test_support::Required(
          Render::TextureInstance::Create(resource->image)));
  const auto source = std::shared_ptr<const VS::Content::NativeImage>(
      texture, &texture->Image());
  const auto depth = source->depth == VS::Content::ImageDepth::kIndexed8
                         ? VS::Actors::TextureDepth::k8Bit
                         : VS::Actors::TextureDepth::k4Bit;
  auto native_state = ModelScrolling(model);
  auto legacy_state = native_state;
  const Render::PageSpace::Rect area{
      0, 0,
      static_cast<int>(source->width /
                       VS::Content::PixelsPerHalfword(source->depth)),
      static_cast<int>(source->height)};
  Render::PageSpace reference;
  auto words = VS::Content::PackedWords(*source);
  reference.Upload(area, words.data());
  std::size_t applied = 0;
  for (int tick = 0; tick < 512; ++tick) {
    CAPTURE(tick);
    const auto legacy =
        VS::Actors::StepTextureScrolling(legacy_state, {.depth = depth}, 2, -1);
    for (const auto& move : legacy) {
      if (!move) continue;
      reference.Copy({move->source.x, move->source.y, move->source.width,
                      move->source.height},
                     move->x, move->y);
    }
    const auto native =
        VS::Actors::StepTextureScrollingPixels(native_state, depth, 2, -1);
    for (const auto& move : native) {
      if (!move) continue;
      REQUIRE(texture->CopyPixels(
          {.source = source,
           .source_x = static_cast<std::uint32_t>(move->source_x),
           .source_y = static_cast<std::uint32_t>(move->source_y),
           .width = static_cast<std::uint32_t>(move->width),
           .height = static_cast<std::uint32_t>(move->height),
           .target_x = static_cast<std::uint32_t>(move->target_x),
           .target_y = static_cast<std::uint32_t>(move->target_y)}));
      ++applied;
    }
    reference.Download(area, words.data());
    CHECK(
        std::ranges::equal(VS::Content::PackedWords(texture->Image()), words));
  }
  CHECK(applied > 0);
}
}  // namespace

TEST_CASE("Native scrolling matches page-space pixels for scrolling characters",
          "[extract][native-texture-scroll-data]") {
  namespace Content = VS::Content;
  const auto models = VS::test_support::ExtractedModels();
  if (!models) {
    SKIP("Extracted Native/data is unavailable");
    return;
  }
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(models->parent_path().parent_path()));
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return;
  const auto id =
      GENERATE("model.character.ghost-secondary-body", "model.character.shadow",
               "model.character.slime", "model.character.dark-eye",
               "model.character.wraith-secondary-body");
  CAPTURE(id);
  const auto model = VS::test_support::Required(
      Content::LoadCharacterModelDefinition(*store, id));
  const auto lender = VS::test_support::Required(
      Content::LoadCharacterTextureDefinition(*store, *model));
  const auto resource = VS::test_support::Required(
      VS::Actors::BuildActorTexture(lender ? lender : model));
  CompareNativeScrollPixels(*model, resource);
}

namespace {
// The triangle (1,0)-(6,0)-(1,1) reaches its closed corners' texels but not
// the texel left of its u=1 edge or right of its u=6 corner.
std::shared_ptr<const Render::TextureFootprint> TriangleFootprint() {
  Render::ModelMesh mesh;
  Render::ModelPolygon face;
  face.uvs = {0x0001, 0x0006, 0x0101};
  mesh.parts[0].push_back(face);
  return std::make_shared<const Render::TextureFootprint>(
      Render::ModelTextureFootprint(mesh, 8, 2));
}

// Indices 200 and 201 lie outside the triangle.
std::shared_ptr<const VS::Content::NativeImage> StrayIndexImage() {
  auto image = std::make_shared<VS::Content::NativeImage>();
  image->depth = VS::Content::ImageDepth::kIndexed8;
  image->width = 8;
  image->height = 2;
  image->indices = {201, 1, 2, 3, 0, 1, 2, 200, 0, 1, 2, 3, 0, 1, 2, 3};
  image->palettes = {std::vector<std::uint16_t>(256)};
  return image;
}

Render::TextureInstance FourColorTexture(
    std::shared_ptr<const VS::Content::NativeImage> image) {
  auto texture = VS::test_support::Required(
      Render::TextureInstance::Create(std::move(image)));
  REQUIRE(texture.ResetPalettes(1));
  const std::array<std::uint16_t, 4> colors{0x8000, 0x001F, 0x03E0, 0x7C00};
  REQUIRE(texture.UpdatePalette(0, 0, colors));
  return texture;
}

// Binds the character's own palette entries and checks that every texel its
// faces sample is bound; returns whether its image holds indices beyond them.
bool BindsSampledTexels(const VS::Content::DataStore& store,
                        const std::string& id) {
  CAPTURE(id);
  const auto model = VS::test_support::Required(
      VS::Content::LoadCharacterModelDefinition(store, id));
  const auto lender = VS::test_support::Required(
      VS::Content::LoadCharacterTextureDefinition(store, *model));
  const auto resource = VS::test_support::Required(
      VS::Actors::BuildActorTexture(lender ? lender : model));
  const auto mesh =
      VS::test_support::Required(Render::BuildModelMesh(model->shp));
  const auto& image = *resource->image;
  auto texture =
      VS::test_support::Required(VS::Actors::ActorTextureInstance::Create(
          resource,
          std::make_shared<const Render::TextureFootprint>(
              Render::ModelTextureFootprint(mesh, image.width, image.height))));
  const auto& source = resource->definition->shp.texture;
  REQUIRE(source.has_value());
  if (!source) return false;
  if (source->palette_words != 0) {
    REQUIRE(texture.UpdatePalette(
        VS::Actors::ActorTexturePalette::kNormal, 0,
        std::span(source->palettes).first(source->palette_words)));
  }
  const auto valid =
      texture.ValidatePalette(VS::Actors::ActorTexturePalette::kNormal);
  INFO((valid ? std::string{} : valid.error()));
  CHECK(valid.has_value());
  return std::ranges::any_of(image.indices, [&](std::uint8_t index) {
    return index >= source->palette_words;
  });
}
}  // namespace

TEST_CASE("Model texture footprints mark only texels a face reaches",
          "[texture-footprint]") {
  CHECK(TriangleFootprint()->sampled ==
        std::vector<std::uint8_t>{0, 1, 1, 1, 1, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0,
                                  0});
}

TEST_CASE("Actor palette validation counts only texels faces can sample",
          "[actor-texture-binding][texture-footprint]") {
  auto texture = FourColorTexture(StrayIndexImage());
  CHECK_FALSE(texture.ValidatePalette(0));
  auto mismatched =
      std::make_shared<Render::TextureFootprint>(*TriangleFootprint());
  mismatched->width = 4;
  CHECK_FALSE(texture.RestrictToFootprint(mismatched));
  REQUIRE(texture.RestrictToFootprint(TriangleFootprint()));
  CHECK(texture.ValidatePalette(0));
}

TEST_CASE("A stray index copied under a face needs a palette binding again",
          "[actor-texture-binding][texture-footprint]") {
  const auto image = StrayIndexImage();
  auto texture = FourColorTexture(image);
  REQUIRE(texture.RestrictToFootprint(TriangleFootprint()));
  REQUIRE(texture.CopyPixels({.source = image,
                              .source_x = 7,
                              .width = 1,
                              .height = 1,
                              .target_x = 2}));
  const auto refused = texture.ValidatePalette(0);
  REQUIRE_FALSE(refused);
  if (refused) return;
  CHECK(refused.error() == "texture palette 0 has no binding for index 200");
}

TEST_CASE("Every extracted character texture binds the texels its faces sample",
          "[extract][actor-texture-binding][texture-footprint]") {
  namespace Content = VS::Content;
  const auto models = VS::test_support::ExtractedModels();
  if (!models) {
    SKIP("Extracted Native/data is unavailable");
    return;
  }
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::OpenShared(models->parent_path().parent_path()));
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr || store->Conversions() == nullptr) return;
  std::size_t checked = 0;
  std::vector<std::string> unsampled_strays;
  for (const auto& output : store->Conversions()->outputs) {
    if (!output.alias_of.empty() ||
        output.converter != Content::kShpModelConverterName) {
      continue;
    }
    if (BindsSampledTexels(*store, output.id)) {
      unsampled_strays.push_back(output.id);
    }
    ++checked;
  }
  CHECK(checked > 0);
  std::ranges::sort(unsampled_strays);
  CHECK(unsampled_strays ==
        std::vector<std::string>{"model.character.golem",
                                 "model.character.orc-leader",
                                 "model.character.zombie-fighter"});
}

TEST_CASE("Native actor palette writes publish at the presentation boundary",
          "[actor-texture-binding][actor-palette-producers]") {
  const auto palette = GENERATE(VS::Actors::ActorTexturePalette::kNormal,
                                VS::Actors::ActorTexturePalette::kPulsed);
  const int slot = GENERATE(0, 9, 10, 11);
  LiveBodyQueueWorld world(slot);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(),
                              static_cast<std::int8_t>(slot)));
  Render::CommitLiveClutRows();
  const auto texture = world.Texture();
  const std::size_t row =
      palette == VS::Actors::ActorTexturePalette::kNormal ? 0 : 1;
  const std::array<std::uint16_t, 1> colors{0x1234};
  REQUIRE(VS::Actors::LoadLiveActorPalette({slot, palette}, 0, colors));
  CHECK(texture->Texture().Image().palettes[row][0] == 0x7FFF);
  Render::CommitLiveClutRows();
  CHECK(texture->Texture().Image().palettes[row][0] == 0x1234);
  const auto native = VS::Actors::LiveActorPalette({slot, palette});
  REQUIRE(native.has_value());
  if (!native) return;
  CHECK(native->supplied.none());
}

TEST_CASE("Scene palette transforms reach only the selected owned actor",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0, 3);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0));
  world.Complete(world.Submit(body, 3));
  Render::CommitLiveClutRows();
  Render::TransformLiveActorColors(
      static_cast<int>(Render::ColorTransform::kOffsetCurrent), 0, 0, -8, 0, 0);
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x7FF7);
  CHECK(world.Texture()->Texture().Image().palettes[1][0] == 0x7FFF);
  CHECK(world.Texture(1)->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK(ActorColor(0, VS::Actors::ActorTexturePalette::kNormal, 0) == 0x7FF7);
}

TEST_CASE("Locked actor palette loads cannot change or authorize colors",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.texture->pixels[LiveBodyQueueWorld::kSampledPixel] = 200;
  world.Complete(world.Submit(body, 0));
  Render::CommitLiveClutRows();
  auto& animation =
      const_cast<Render::PaletteAnimation&>(Render::LivePaletteAnimation());
  animation.palettes[4].state.locked = true;
  const std::array<std::uint16_t, 1> colors{0x1234};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {0, VS::Actors::ActorTexturePalette::kNormal}, 200, colors));
  Render::CommitLiveClutRows();
  CHECK_FALSE(world.Texture()->ValidatePalette(
      VS::Actors::ActorTexturePalette::kNormal));
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x7FFF);
}

TEST_CASE("Palette initialization delays staged native colors until upload",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0, 3);
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.texture->pixels[LiveBodyQueueWorld::kSampledPixel] = 200;
  world.Complete(world.Submit(body, 0));
  Render::CommitLiveClutRows();
  const std::array<std::uint16_t, 1> colors{0x1234};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {0, VS::Actors::ActorTexturePalette::kNormal}, 200, colors));
  Render::InitializeLiveClutAnimation();
  Render::CommitLiveClutRows();
  CHECK_FALSE(world.Texture()->ValidatePalette(
      VS::Actors::ActorTexturePalette::kNormal));
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {3, VS::Actors::ActorTexturePalette::kNormal}, 0, colors));
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->ValidatePalette(
      VS::Actors::ActorTexturePalette::kNormal));
  CHECK(world.Texture()->Texture().Image().palettes[0][200] == 0x1234);
}

TEST_CASE("Shared actor selectors use the primary actor's palette sources",
          "[actor-texture-binding][actor-palette-producers]") {
  const int shared_slot = GENERATE(12, 13, 14, 15);
  LiveBodyQueueWorld world(1, shared_slot);
  const auto shared = LiveBodyQueueWorld::Model();
  if (!shared->shp.texture) throw std::logic_error("fixture needs a texture");
  std::ranges::fill(shared->shp.texture->palettes, 0x1234);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 1));
  Render::CommitLiveClutRows();
  world.Complete(world.Submit(shared, static_cast<std::int8_t>(shared_slot)));
  Render::CommitLiveClutRows();
  CHECK(world.Texture(1)->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK(world.Texture(1)->Texture().Image().palettes[1][0] == 0x7FFF);
  CHECK(world.Texture(1)->ValidatePalette(
      VS::Actors::ActorTexturePalette::kNormal));
}

TEST_CASE("Companion normal colors follow the primary pulse producer",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(1, 16);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 1));
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 16));
  Render::CommitLiveClutRows();
  const std::array<std::uint16_t, 1> colors{0x1234};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {1, VS::Actors::ActorTexturePalette::kPulsed}, 0, colors));
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->Texture().Image().palettes[1][0] == 0x1234);
  CHECK(world.Texture(1)->Texture().Image().palettes[0][0] == 0x1234);
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x7FFF);
  CHECK_FALSE(world.Texture(1)->ValidatePalette(
      VS::Actors::ActorTexturePalette::kPulsed));
}

TEST_CASE("Live pulse restart restores only the owned pulse palette",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0));
  Render::CommitLiveClutRows();
  world.actors[0].base_palette[0] = 0x1234;
  REQUIRE(VS::Actors::EnableLiveModelPalettePulse(0, 0, 0) == 0);
  CHECK(world.Texture()->Texture().Image().palettes[1][0] == 0x7FFF);
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->Texture().Image().palettes[1][0] == 0x1234);
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x7FFF);
}

TEST_CASE("Live pulse updates reach owned colors at presentation",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0));
  Render::CommitLiveClutRows();
  auto& actor = world.actors[0];
  actor.base_palette[0] = 0x1234;
  actor.instance.palette_pulse.level = 16;
  VS::Actors::UpdateLiveActorPalettePulse(actor);
  CHECK(actor.current_palette[0] != actor.base_palette[0]);
  CHECK(world.Texture()->Texture().Image().palettes[1][0] == 0x7FFF);
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->Texture().Image().palettes[1][0] ==
        actor.current_palette[0]);
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x7FFF);
}

TEST_CASE("Shared gimmick palette writes bind only their supplied actor colors",
          "[actor-texture-binding][actor-palette-producers]") {
  const bool pulsed = GENERATE(false, true);
  LiveBodyQueueWorld world(9);
  const auto body = LiveBodyQueueWorld::Model();
  if (!body->shp.texture) throw std::logic_error("fixture needs a texture");
  body->shp.texture->pixels[LiveBodyQueueWorld::kSampledPixel] = 32;
  world.Complete(world.Submit(body, 9));
  Render::CommitLiveClutRows();
  const auto palette = pulsed ? VS::Actors::ActorTexturePalette::kPulsed
                              : VS::Actors::ActorTexturePalette::kNormal;
  CHECK_FALSE(world.Texture()->ValidatePalette(palette));
  const std::array<std::uint16_t, 1> colors{0};
  REQUIRE(Render::LoadLiveClutRow(pulsed ? 31 : 13, 32, colors));
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->ValidatePalette(palette));
  CHECK_FALSE(world.Texture()->ValidatePalette(
      pulsed ? VS::Actors::ActorTexturePalette::kNormal
             : VS::Actors::ActorTexturePalette::kPulsed));
}

TEST_CASE("Actor palette producers reject invalid identities and wide offsets",
          "[actor-texture-binding][actor-palette-producers]") {
  const std::array<std::uint16_t, 1> colors{0x1234};
  const auto normal = VS::Actors::ActorTexturePalette::kNormal;
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto invalid = static_cast<VS::Actors::ActorTexturePalette>(2);
  const auto refused = Render::RefusedLivePaletteRequestCount();
  CHECK_FALSE(VS::Actors::LoadLiveActorPalette({-1, normal}, 0, colors));
  CHECK_FALSE(VS::Actors::LoadLiveActorPalette({17, normal}, 0, colors));
  CHECK_FALSE(VS::Actors::LoadLiveActorPalette({0, invalid}, 0, colors));
  CHECK_FALSE(VS::Actors::LoadLiveActorPalette(
      {0, normal}, std::numeric_limits<std::size_t>::max(), colors));
  CHECK(Render::RefusedLivePaletteRequestCount() == refused + 4);
  CHECK_FALSE(VS::Actors::LiveActorPalette({17, normal}));
}

TEST_CASE("Native texture reload retains supplied external palette bindings",
          "[actor-texture-binding][actor-palette-producers]"
          "[native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const std::array<std::uint16_t, 1> colors{0x4567};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {0, VS::Actors::ActorTexturePalette::kNormal}, 200, colors));
  Render::CommitLiveClutRows();
  const auto previous = world.Texture();
  const auto replacement = LiveBodyQueueWorld::ReloadTexture();
  if (!replacement->shp.texture) {
    throw std::logic_error("fixture needs a texture");
  }
  replacement->shp.texture->pixels[LiveBodyQueueWorld::kSampledPixel] = 200;
  world.Complete(world.Submit(replacement, 0, 6));
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->ValidatePalette(
      VS::Actors::ActorTexturePalette::kNormal));
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x1234);
  CHECK(world.Texture()->Texture().Image().palettes[0][200] == 0x4567);
  CHECK(ActorColor(0, VS::Actors::ActorTexturePalette::kNormal, 200) == 0x4567);
  CHECK(previous->Texture().Image().palettes[0][0] == 0x7FFF);
}

TEST_CASE("Actor palette publication ignores a foreign table alias",
          "[actor-texture-binding][actor-palette-producers]") {
  LiveBodyQueueWorld world(0, 3);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0));
  VS::Actors::actorRecords[3] = &world.actors[0];
  const std::array<std::uint16_t, 1> own{0x1234};
  const std::array<std::uint16_t, 1> foreign{0x4567};
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {0, VS::Actors::ActorTexturePalette::kNormal}, 0, own));
  REQUIRE(VS::Actors::LoadLiveActorPalette(
      {3, VS::Actors::ActorTexturePalette::kNormal}, 0, foreign));
  Render::CommitLiveClutRows();
  CHECK(world.Texture()->Texture().Image().palettes[0][0] == 0x1234);
}

TEST_CASE("Retained native snapshots survive texture reload and unload",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0, 0));
  auto retained = VS::Content::LiveActorModelResource(0);
  const auto old_slot = world.actors[0].texture_slot;
  world.Complete(world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6));
  CHECK(world.actors[0].texture_slot != old_slot);
  CHECK(Render::legacyActorTextureSlots[old_slot].reference_count == 1);
  REQUIRE(retained != nullptr);
  if (!retained) return;
  CHECK(retained->NativeTextureDefinition() == body);
  REQUIRE(VS::Content::ReleaseLiveActorModel(0, false) == 0);
  CHECK(Render::legacyActorTextureSlots[old_slot].reference_count == 1);
  retained.reset();
  CHECK(Render::legacyActorTextureSlots[old_slot].reference_count == 0);
}

TEST_CASE(
    "Native texture reload changes owned pixels without changing borrowers",
    "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0, 0));
  world.Complete(world.Submit(LiveBodyQueueWorld::Borrower(*body), 3, 13,
                              VS::Content::LiveActorModelResource(0)));
  const auto previous = Render::GamePages().At(0, 0);
  const auto adjacent = Render::GamePages().At(0, 64);
  CHECK(world.Texture(0)->Texture().Image().indices.at(0) == 1);
  CHECK(ActorColor(0, VS::Actors::ActorTexturePalette::kPulsed, 0) == 0x7FFF);
  world.Complete(world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6));
  CHECK(world.Texture(0)->Texture().Image().indices.at(0) == 2);
  CHECK(world.Texture(1)->Texture().Image().indices.at(0) == 1);
  CHECK(Render::GamePages().At(0, 64) == adjacent);
  CHECK(Render::GamePages().At(0, 0) == previous);
  CHECK(ActorColor(0, VS::Actors::ActorTexturePalette::kPulsed, 0) == 0x1234);
  Render::CommitLiveClutRows();
  CHECK(ActorColor(0, VS::Actors::ActorTexturePalette::kNormal, 0) == 0x1234);
  CHECK(ActorColor(3, VS::Actors::ActorTexturePalette::kNormal, 0) == 0x7FFF);
}

TEST_CASE("Unchanged shared native texture reloads reuse their resource",
          "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  const auto body = LiveBodyQueueWorld::Model();
  world.Complete(world.Submit(body, 0, 0));
  const auto retained = VS::Content::LiveActorModelResource(0);
  const auto slot = world.actors[0].texture_slot;
  for (int repeat = 0; repeat < 3; ++repeat) {
    world.Complete(world.Submit(body, 0, 6));
    CHECK(VS::Content::LiveActorModelResource(0) == retained);
    CHECK(world.actors[0].texture_slot == slot);
    CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
  }
}

TEST_CASE("Cancelled native texture reload preserves the resident actor",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = VS::Content::LiveActorModelResource(0);
  const auto slot = world.actors[0].texture_slot;
  const auto ticket = world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.kOwner));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(VS::Actors::actorRecords[0] == &world.actors[0]);
  CHECK(VS::Content::LiveActorModelResource(0) == retained);
  CHECK(world.actors[0].current_palette[0] == 0x7FFF);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
}

TEST_CASE("Displaced native texture reload leaves both actor owners intact",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  VS::Actors::ActorRecord replacement{};
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = VS::Content::LiveActorModelResource(0);
  const auto slot = world.actors[0].texture_slot;
  const auto ticket = world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Actors::actorRecords[0] = &replacement;
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::actorRecords[0] == &replacement);
  CHECK(world.actors[0].holds_texture_slots == 1);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
  VS::Actors::actorRecords[0] = &world.actors[0];
  CHECK(VS::Content::LiveActorModelResource(0) == retained);
}

TEST_CASE("Incompatible native texture reload leaves the body unchanged",
          "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = VS::Content::LiveActorModelResource(0);
  const auto slot = world.actors[0].texture_slot;
  auto replacement = LiveBodyQueueWorld::ReloadTexture();
  auto& texture = replacement->shp.texture;
  if (!texture) throw std::logic_error("reload fixture needs a texture");
  SECTION("dimensions") {
    texture->height_byte *= 2;
    texture->pixels.resize(std::size_t{texture->RowBytes()} * texture->Height(),
                           1);
  }
  SECTION("depth and color layout") {
    texture->flags = VS::Content::kShp4BitTexture;
    replacement->shp.colored = true;
    texture->width_byte /= 2;
    texture->pixels.resize(std::size_t{texture->RowBytes()} * texture->Height(),
                           1);
  }
  SECTION("palettes") {
    texture->palette_words = 32;
    texture->palettes.resize(64, 0x7FFF);
  }
  const auto ticket = world.Submit(replacement, 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Content::LiveActorModelResource(0) == retained);
  CHECK(world.actors[0].current_palette[0] == 0x7FFF);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
}

TEST_CASE("Native texture reload refuses exhausted slots without losing leases",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  const auto retained = VS::Content::LiveActorModelResource(0);
  const auto old_slots = std::to_array(Render::legacyActorTextureSlots);
  for (auto& slot : Render::legacyActorTextureSlots) {
    if (slot.reference_count == 0) slot.reference_count = 1;
  }
  const auto ticket = world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Content::LiveActorModelResource(0) == retained);
  CHECK(world.actors[0].current_palette[0] == 0x7FFF);
  CHECK(Render::legacyActorTextureSlots[0].reference_count == 2);
  CHECK(Render::legacyActorTextureSlots[20].reference_count == 1);
  std::ranges::copy(old_slots, Render::legacyActorTextureSlots);
}

TEST_CASE("Full Ashley palette reloads repeat without leaking texture slots",
          "[native-body-queue][native-texture-reload]") {
  LiveBodyQueueWorld world(0);
  auto body = LiveBodyQueueWorld::Model();
  auto& texture = body->shp.texture;
  if (!texture) throw std::logic_error("reload fixture needs a texture");
  texture->width_byte = 64;
  texture->height_byte = 64;
  texture->palette_words = 160;
  texture->palettes.resize(320, 0x7FFF);
  texture->pixels.resize(std::size_t{128} * 128, 1);
  world.Complete(world.Submit(body, 0, 0));
  const auto slot = world.actors[0].texture_slot;
  for (std::uint16_t repeat = 1; repeat <= 3; ++repeat) {
    auto replacement = std::make_shared<VS::Content::ShpModelDocument>(*body);
    if (!replacement->shp.texture) {
      throw std::logic_error("reload fixture needs a texture");
    }
    replacement->shp.texture->palettes[159] = repeat;
    world.Complete(world.Submit(replacement, 0, 6));
    CHECK(world.actors[0].texture_slot == slot);
    CHECK(world.actors[0].base_palette[159] == repeat);
    CHECK(world.actors[0].current_palette[159] == repeat);
    CHECK(Render::legacyActorTextureSlots[slot].reference_count == 2);
    CHECK(Render::legacyActorTextureSlots[slot + 1].reference_count == 2);
  }
}

TEST_CASE("Reset during native texture staging retires only resource leases",
          "[native-body-queue][native-texture-reload][asset-ownership]") {
  LiveBodyQueueWorld world(0);
  world.Complete(world.Submit(LiveBodyQueueWorld::Model(), 0, 0));
  auto retained = VS::Content::LiveActorModelResource(0);
  const auto slot = world.actors[0].texture_slot;
  const auto ticket = world.Submit(LiveBodyQueueWorld::ReloadTexture(), 0, 6);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::ResetLiveActorAssetResources();
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 1);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  retained.reset();
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 1);
  CHECK(world.actors[0].current_palette[0] == 0x7FFF);
  REQUIRE(VS::Content::ReleaseLiveActorModel(0, false) == 0);
  CHECK(Render::legacyActorTextureSlots[slot].reference_count == 0);
}

TEST_CASE(
    "Live native body geometry draws past source counts without model bytes",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  definition->shp.bones[1].tag = 0xF0;
  world.Complete(world.Submit(definition));
  world.PrepareDrawing();
  auto& actor = world.actors.front();
  CHECK(actor.instance.model == nullptr);
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  REQUIRE(Render::ProjectLiveActorModel(actor, actor.bone_matrices));
  Render::DrawLiveActorPolygons(actor, {128, 128, 128, 0});
  CHECK(Render::packetScratch.primitive_cursor == world.primitives.data());
  CHECK(VS::Actors::FindLiveActorBoneTag(actor.instance.slot, 0xF0, 0) == 1);
  CHECK(actor.bone_matrices[1].t[0] == -120);
  CHECK(Render::GameFrameDrawList().ItemCount() == 257);
}

TEST_CASE(
    "Live native model drawing uses the owned color layout",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  const bool colored = GENERATE(false, true);
  definition->shp.colored = colored;
  if (!definition->shp.texture) FAIL("missing test texture");
  definition->shp.texture->flags =
      colored ? VS::Content::kShp4BitTexture : VS::Content::kShp8BitTexture;
  definition->shp.texture->pixels.resize(
      std::size_t{definition->shp.texture->RowBytes()} *
      definition->shp.texture->Height());
  world.Complete(world.Submit(definition));
  world.PrepareDrawing();
  auto& actor = world.actors.front();
  actor.instance.is_visible = -1;
  actor.instance.uv_layout = static_cast<std::int8_t>(!colored);
  actor.instance.tint = {7, 7, 7, 0};
  CHECK(VS::Actors::DrawLiveActorModel(actor, world.camera, 0) ==
        VS::Actors::ModelDrawResult::kDrawn);
  CHECK(actor.instance.tint.red == (colored ? 7 : 128));
  CHECK((actor.shadow_blend.color & 0xFF) >= 64);
}

TEST_CASE(
    "Live native body sharing isolates locks and vertex events",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  for (auto& actor : world.actors) {
    REQUIRE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition));
  }
  CHECK(world.State().resource == world.State(1).resource);
  REQUIRE(Render::MoveLiveActorModelVertex(world.actors[0], 0, {4, 5, 6}));
  REQUIRE(VS::Actors::SetLiveActorBonePoseLock(world.actors[0], 1, 2));
  CHECK(world.State().vertices[0].x == 14);
  CHECK(world.State(1).vertices[0].x == 10);
  CHECK(world.State().pose_lock_slots[1] == 2);
  CHECK(world.State(1).pose_lock_slots[1] == 0);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(VS::Actors::LiveActorGeometry(world.actors[0]) == nullptr);
}

TEST_CASE(
    "Live native pose locks retain and release the captured bone transform",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  auto& actor = world.actors.front();
  REQUIRE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition));
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  VS::Actors::SetLiveActorBonePoseLock(&actor, 1, 1);
  CHECK(world.State().pose_lock_slots[1] == 1);
  actor.blend_pose.bone_keys[1].vy = 1024;
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  CHECK(actor.bone_matrices[1].m[0][0] == 4096);
  VS::Actors::ClearLiveActorBonePoseLocks(&actor);
  CHECK(world.State().pose_lock_slots[1] == 0);
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  CHECK(actor.bone_matrices[1].m[0][0] != 4096);
}

TEST_CASE(
    "Live native body refuses invalid replacements transactionally",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  auto& actor = world.actors.front();
  REQUIRE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition));
  const auto original = world.State().resource;
  auto invalid = std::make_shared<VS::Content::ShpModelDocument>(*definition);
  invalid->shp.bones[1].parent = 1;
  CHECK_FALSE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, invalid));
  CHECK(world.State().resource == original);
  CHECK_FALSE(VS::Actors::SetLiveActorBonePoseLock(actor, 2, 1));
  CHECK_FALSE(Render::MoveLiveActorModelVertex(actor, 3, {1, 2, 3}));
  CHECK(world.State().vertices.front().x == 10);
}

TEST_CASE(
    "Live native body bindings cannot outlive their exact record",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  auto& actor = world.actors.front();
  REQUIRE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition));
  VS::Actors::ActorRecord replacement{};
  replacement.instance.slot = actor.instance.slot;
  VS::Actors::actorRecords[actor.instance.slot] = &replacement;
  CHECK(VS::Actors::LiveActorGeometry(actor) == nullptr);
  CHECK(VS::Actors::LiveActorGeometry(replacement) == nullptr);
  CHECK_FALSE(Render::ValidateLiveActorModel(replacement));
}

TEST_CASE(
    "Live native body sharing compares definitions independently of leases",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  auto copy = std::make_shared<VS::Content::ShpModelDocument>(*definition);
  const bool edited = GENERATE(false, true);
  if (edited) copy->shp.vertices.front().x = 25;
  REQUIRE(VS::Actors::BindLiveActorGeometry(world.actors[0].instance.slot,
                                            definition));
  REQUIRE(
      VS::Actors::BindLiveActorGeometry(world.actors[1].instance.slot, copy));
  const auto& first = world.State();
  const auto& second = world.State(1);
  CHECK((first.resource == second.resource) == !edited);
  CHECK(second.resource->mesh.parts.front().front().uvs.front() == 0x0101);
  CHECK(second.vertices.front().x == (edited ? 25 : 10));
}

namespace {
Render::DrawPolygon FirstActorPolygonAtBias(int bias) {
  std::optional<Render::DrawPolygon> first;
  Render::GameFrameDrawList().ForEachItem(
      0, 1, [&](const auto& polygon, std::size_t depth) {
        first = polygon;
        constexpr int kBaseDepth = (512 + kDepth) / 4 - 2;
        CHECK(depth == static_cast<std::size_t>(kBaseDepth + bias));
      });
  if (!first) FAIL("missing native polygon");
  return *first;
}
}  // namespace

TEST_CASE("Live body mesh UVs stay image-local at every depth bias",
          "[model-geometry][native-actor-geometry-live][native-model-draw]") {
  LiveBodyQueueWorld world;
  const auto definition = LiveBodyQueueWorld::Model();
  auto& uv = definition->shp.parts.front().front().uvs[1];
  uv = 0xFE01;
  world.Complete(world.Submit(definition));
  world.PrepareDrawing();
  auto& actor = world.actors.front();
  const int bias = GENERATE(0, 32, 192);
  REQUIRE(VS::Actors::BuildLiveActorModelPose(actor, world.camera));
  REQUIRE(Render::ProjectLiveActorModel(actor, actor.bone_matrices));
  Render::DrawLiveActorPolygons(actor, {128, 128, 128, 0}, {}, bias);
  CHECK(world.State().resource->mesh.parts.front().front().uvs.front() ==
        0xFE01);
  const auto first = FirstActorPolygonAtBias(bias);
  CHECK(first.projection.front() == Render::ProjectionDetail{});
  CHECK(first.corners.front().v == 254);
  if (!first.material.native_texture) FAIL("missing native material");
  CHECK(first.material.native_texture->texture.get() ==
        &world.Texture()->Texture());
}

TEST_CASE(
    "Live native body supplies attachment and endpoint queries",
    "[model-geometry][native-actor-geometry][native-actor-geometry-live]") {
  LiveBodyGeometryWorld world;
  const auto definition = LiveBodyGeometryWorld::Definition();
  auto& parent = world.actors.front();
  auto& child = world.actors.back();
  REQUIRE(VS::Actors::BindLiveActorGeometry(parent.instance.slot, definition));
  REQUIRE(VS::Actors::BuildLiveActorModelPose(parent, world.camera));
  child.instance.attach_parent = parent.instance.slot;
  child.instance.attach_bone = 1;
  CHECK(VS::Actors::ResolveLiveAttachmentParentMatrix(&child) ==
        &parent.bone_matrices[1]);
  int output[2]{};
  REQUIRE(VS::Actors::ProjectLiveActorBoneEndpoint(parent.instance.slot, 1,
                                                   output, 1) == 0);
  CHECK(output[0] == Pack(60, 120));
  CHECK(output[1] == 512);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(VS::Actors::ResolveLiveAttachmentParentMatrix(&child) == nullptr);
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
    "[render][model-geometry][native-model-rendering][native-model-draw]") {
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
  NativePolygonQueue native;
  CHECK(Render::DrawNativeModelMesh(
            {mesh, {screens, depths}}, Render::kNeutralModelTint,
            {.texture = {.texture = NativeModelTexture(), .palette_row = 1},
             .pulsed_palette_row = 3},
            {.pulse_mask = 0x80}, native) == expected);
  CHECK(native.polygons.empty());
}

namespace {

std::vector<std::uint16_t> ModelDrawPixels(const Render::PageSpace& pages) {
  std::vector<std::uint16_t> pixels(std::size_t{64} * 64);
  pages.Download({0, 0, 64, 64}, pixels.data());
  return pixels;
}

void CompareNativeModelDrawing(const FakeQueue& packets,
                               const NativePolygonQueue& native,
                               const Render::NativeModelSurface& surface,
                               std::uint8_t texture_v) {
  CHECK(native.depths == packets.depths);
  REQUIRE(native.polygons.size() == packets.packets.size());
  REQUIRE_FALSE(native.polygons.empty());
  Render::PageSpace reference;
  Render::PageSpace actual;
  for (auto* pages : {&reference, &actual}) {
    pages->Fill({0, 0, 64, 64}, 0x30, 0x60, 0x90);
    pages->SetDither(true);
  }
  const auto unchanged = ModelDrawPixels(actual);
  const auto& image = surface.texture.texture->Image();
  const auto words = VS::Content::PackedWords(image);
  reference.Upload({640, 256 + texture_v, 16, 16}, words.data());
  reference.Upload({768, 2, 256, 1}, image.palettes[1].data());
  reference.Upload({768, 20, 256, 1}, image.palettes[3].data());
  for (std::size_t i = 0; i < packets.packets.size(); ++i) {
    const auto command = std::span(packets.packets[i]).subspan(1);
    REQUIRE(reference.Execute(command) == command.size());
    REQUIRE(actual.Draw(native.polygons[i]));
  }
  CHECK(
      std::ranges::equal(ModelDrawPixels(actual), ModelDrawPixels(reference)));
  CHECK_FALSE(std::ranges::equal(ModelDrawPixels(actual), unchanged));
}

Render::ModelMesh StyledNativeMesh(bool colored, bool quad,
                                   std::uint32_t flags) {
  auto mesh = CompileMesh(NativeTriangleModel());
  mesh.colored = colored;
  auto face = mesh.parts.front().front();
  mesh.parts.front().clear();
  face.flags = flags;
  face.colors = {0x102030, 0x405060, 0x708090, 0xA0B0C0};
  if (quad) {
    mesh.vertices.push_back({50, 50, 100});
    mesh.groups.front().end = 4;
    face.corners = 4;
    face.vertices.back() = 3;
    face.uvs.back() = 0x404;
  }
  mesh.parts.back().push_back(face);
  mesh.limb_ranges.back().front() = 1;
  return mesh;
}

}  // namespace

TEST_CASE("Owned model materials preserve styles splitting depth and raster",
          "[render][model-geometry][native-model-draw]") {
  const bool colored = GENERATE(false, true);
  const bool quad = GENERATE(false, true);
  const std::uint32_t flags = GENERATE(0U, 1U, 3U, 0x71U);
  const std::uint32_t appearance = GENERATE(0U, 1U, 7U);
  const std::uint32_t pulse = GENERATE(0U, 0x80U);
  const std::uint8_t texture_v = GENERATE(0, 192);
  const auto blend =
      GENERATE(Render::BlendMode::kAverage, Render::BlendMode::kAdd);
  CAPTURE(colored, quad, flags, appearance, pulse, texture_v, blend);
  const auto mesh = StyledNativeMesh(colored, quad, flags);
  const std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50),
                           Pack(50, 50)};
  const std::array depths{100, 100, 100, 110};
  const Render::ModelOverrides overrides{.pulse_mask = pulse,
                                         .appearance_state = appearance};
  const Render::NativeModelSurface surface{
      .texture = {.texture = NativeModelTexture(),
                  .palette_row = 1,
                  .blend = blend},
      .pulsed_palette_row = 3};
  FakeQueue reference;
  NativePolygonQueue native;
  REQUIRE(
      Render::DrawModelMesh(
          {mesh, {screens, depths}}, 0x908070,
          reference.Bind(
              {.palette = 0xB0,
               .texture_page = 0x9A | (static_cast<std::uint32_t>(blend) << 5),
               .texture_v = texture_v}),
          overrides, reference) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(Render::DrawNativeModelMesh({mesh, {screens, depths}}, 0x908070,
                                      surface, overrides, native) ==
          Render::ModelDrawStatus::kDrawn);
  CompareNativeModelDrawing(reference, native, surface, texture_v);
}

TEST_CASE("Owned model material failures publish no polygons",
          "[render][model-geometry][native-model-draw]") {
  const auto mesh = CompileMesh(NativeTriangleModel());
  const std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50)};
  const std::array depths{100, 100, 100};
  Render::NativeModelSurface surface{
      .texture = {.texture = NativeModelTexture(), .palette_row = 1},
      .pulsed_palette_row = 3};
  SECTION("missing owner") { surface.texture.texture.reset(); }
  SECTION("missing base palette") { surface.texture.palette_row = 4; }
  SECTION("missing pulse palette") { surface.pulsed_palette_row = 4; }
  NativePolygonQueue queue;
  CHECK(Render::DrawNativeModelMesh({mesh, {screens, depths}},
                                    Render::kNeutralModelTint, surface,
                                    {.pulse_mask = 0x80}, queue) ==
        Render::ModelDrawStatus::kInvalidMaterial);
  CHECK(queue.polygons.empty());
}

TEST_CASE(
    "Model visibility uses the same fractional corners as the textured face",
    "[render][model-geometry][texture-stability]") {
  const auto mesh = CompileMesh(NativeTriangleModel());
  const std::array screens{Pack(85, 74), Pack(84, 77), Pack(82, 83)};
  const std::array depths{500, 510, 515};
  std::array<Render::ProjectionDetail, 3> details{
      {{0.26f, 0.07f, 500}, {0.97f, 0.79f, 510}, {0.26f, 0.12f, 515}}};
  NativePolygonQueue queue;
  const Render::NativeModelSurface surface{
      .texture = {.texture = NativeModelTexture()}};
  const auto draw = [&](std::span<const Render::ProjectionDetail> offsets) {
    return Render::DrawNativeModelMesh({mesh, {screens, depths, offsets}},
                                       Render::kNeutralModelTint, surface, {},
                                       queue);
  };
  REQUIRE(draw({}) == Render::ModelDrawStatus::kDrawn);
  CHECK(queue.polygons.empty());
  REQUIRE(draw(details) == Render::ModelDrawStatus::kDrawn);
  REQUIRE(queue.polygons.size() == 1);
  CHECK(queue.polygons.front().projection[1] == details[1]);
  details[1].dx = 0;
  REQUIRE(draw(details) == Render::ModelDrawStatus::kDrawn);
  CHECK(queue.polygons.size() == 1);
}

TEST_CASE("A stable model quad retains its visible second triangle",
          "[render][model-geometry][texture-stability]") {
  Render::ModelMesh mesh;
  mesh.vertices.resize(4);
  mesh.parts.at(1).push_back({.corners = 4, .vertices = {0, 1, 2, 3}});
  const std::array screens{Pack(20, 10), Pack(30, 10), Pack(10, 10),
                           Pack(30, 30)};
  const std::array depths{100, 100, 100, 100};
  std::array<Render::ProjectionDetail, 4> details;
  details.fill({0.25f, 0.5f, 100});
  NativePolygonQueue queue;
  const Render::NativeModelSurface surface{
      .texture = {.texture = NativeModelTexture()}};
  const auto draw = [&](std::span<const Render::ProjectionDetail> projection) {
    return Render::DrawNativeModelMesh({mesh, {screens, depths, projection}},
                                       Render::kNeutralModelTint, surface, {},
                                       queue);
  };
  CHECK(draw(std::span(details).first<3>()) ==
        Render::ModelDrawStatus::kInvalidVertexIndex);
  CHECK(queue.polygons.empty());
  REQUIRE(draw(details) == Render::ModelDrawStatus::kDrawn);
  CHECK(queue.polygons.size() == 1);
}

TEST_CASE("Owned model submission preserves culling and queue refusal",
          "[render][model-geometry][native-model-draw]") {
  auto mesh = CompileMesh(NativeTriangleModel());
  std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50)};
  std::array depths{100, 100, 100};
  NativePolygonQueue queue;
  auto expected = Render::ModelDrawStatus::kDrawn;
  SECTION("backface") { std::swap(screens[1], screens[2]); }
  SECTION("outside viewport") { screens.fill(Pack(320, 240)); }
  SECTION("near depth") { depths.fill(0); }
  SECTION("far depth") { depths.fill(65535); }
  SECTION("full queue") {
    queue.accept = false;
    expected = Render::ModelDrawStatus::kBufferFull;
  }
  CHECK(Render::DrawNativeModelMesh(
            {mesh, {screens, depths}}, Render::kNeutralModelTint,
            {.texture = {.texture = NativeModelTexture()}}, {},
            queue) == expected);
  CHECK(queue.polygons.empty());
}

TEST_CASE("Owned model pulse selection leaves unowned tail faces unchanged",
          "[render][model-geometry][native-model-draw]") {
  auto mesh = CompileMesh(NativeTriangleModel(3));
  mesh.limb_ranges.front()[0] = 1;
  mesh.limb_ranges.front()[1] = 1;
  std::vector<std::int32_t> screens(mesh.vertices.size());
  std::vector<std::int32_t> depths(mesh.vertices.size());
  FakeTransformer transformer;
  REQUIRE(Render::ProjectModelMesh(mesh, 2, transformer, screens, depths)
              .has_value());
  NativePolygonQueue queue;
  REQUIRE(Render::DrawNativeModelMesh(
              {mesh, {screens, depths}}, Render::kNeutralModelTint,
              {.texture = {.texture = NativeModelTexture(), .palette_row = 1},
               .pulsed_palette_row = 3},
              {.pulse_mask = 0x40}, queue) == Render::ModelDrawStatus::kDrawn);
  std::vector<std::uint32_t> rows;
  for (const auto& polygon : queue.polygons) {
    if (!polygon.material.native_texture) FAIL("owned material is missing");
    rows.push_back(polygon.material.native_texture->palette_row);
  }
  CHECK(rows == std::vector<std::uint32_t>{1, 3, 1});
}

namespace {

void CheckNativeAdaptiveMesh(const Render::ModelMesh& mesh,
                             Render::ModelProjectionView projection,
                             const FakeQueue& reference, int far_depth) {
  NativePolygonQueue queue;
  REQUIRE(Render::DrawNativeModelMesh(
              {mesh, projection}, Render::kNeutralModelTint,
              {.texture = {.texture = NativeModelTexture()}}, {},
              queue) == Render::ModelDrawStatus::kDrawn);
  CHECK(queue.depths == reference.depths);
  REQUIRE(queue.polygons.size() == 2);
  CHECK(queue.polygons[0].corners[2].u == (far_depth > 100 ? 3 : 4));
  CHECK(queue.polygons[1].corners[1].u == 4);
}

}  // namespace

TEST_CASE("Typed Gouraud packets retain corner colours and UVs",
          "[render][model-geometry][native-model-rendering]") {
  auto model = NativeTriangleModel();
  model.colored = true;
  model.parts.front().front().colors = {0x102030, 0x405060, 0x708090, 0};
  const auto mesh = CompileMesh(model);
  const std::array screens{Pack(10, 10), Pack(50, 10), Pack(10, 50)};
  const std::array depths{100, 100, 100};
  FakeQueue queue;
  REQUIRE(Render::DrawModelMesh(
              {mesh, {screens, depths}}, Render::kNeutralModelTint,
              queue.Bind({.palette = 0x1234, .texture_page = 0x56}), {},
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

TEST_CASE(
    "Adaptive native quads retain wide vertex indices on both diagonals",
    "[render][model-geometry][native-model-rendering][native-model-draw]") {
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
  CheckNativeAdaptiveMesh(mesh, {screens, depths}, queue, far_depth);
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
             legacy.Bind(surface), overrides, legacy);
    CHECK(Render::DrawModelMesh({mesh, projection}, Render::kNeutralModelTint,
                                native.Bind(surface), overrides,
                                native) == expected);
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
    if (!output.alias_of.empty() ||
        (output.converter != Content::kShpModelConverterName &&
         output.converter != Content::kWepModelConverterName &&
         output.converter != Content::kZudArchetypeConverterName)) {
      continue;
    }
    CheckRegisteredMesh(*store, output);
    ++count;
  }
  REQUIRE(count > 0);
  CHECK(std::cmp_equal(
      count, std::ranges::count_if(store->Entries(), [](const auto& entry) {
        return entry.form == "raw" &&
               (entry.path.ends_with(".SHP") || entry.path.ends_with(".WEP") ||
                entry.path.ends_with(".ZUD"));
      })));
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
      Render::ModelPolygonQueue& queue,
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
  NativePolygonQueue queue;
  CHECK(shadow.Draw(queue, shadow.faces) == Render::ActorShadowStatus::kDrawn);
  // The fake projection drops the shadow's zero height into screen y.
  CHECK(shadow.anchor == std::array<std::int16_t, 3>{10, 0, kDepth});
  CHECK(queue.polygons.size() == Render::kShadowFaceCount);
  // The camera places the anchor, then the shadow transform projects.
  CHECK(shadow.transformer.transforms == 2);

  NativePolygonQueue full;
  full.accept = false;
  CHECK(shadow.Draw(full, shadow.faces) ==
        Render::ActorShadowStatus::kBufferFull);
}

TEST_CASE("Actor ground shadow refuses meshes it would read past",
          "[render][model-geometry][shadow]") {
  ShadowFixture shadow;
  NativePolygonQueue untouched;
  auto bad_faces = shadow.faces;
  bad_faces[5] = 0x480400;  // Corner 2 names vertex 18 of 18.
  CHECK(shadow.Draw(untouched, bad_faces) ==
        Render::ActorShadowStatus::kInvalidMesh);
  bad_faces[5] = 0x080402;  // Corner 0 is not word aligned.
  CHECK(shadow.Draw(untouched, bad_faces) ==
        Render::ActorShadowStatus::kInvalidMesh);
  CHECK(shadow.Draw(untouched, shadow.faces, Render::kShadowVertexCount - 1) ==
        Render::ActorShadowStatus::kInvalidMesh);
  CHECK(untouched.polygons.empty());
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

TEST_CASE(
    "A moving box keeps its vertex identities until its model is replaced",
    "[model-geometry][gimmick-motion]") {
  LiveBodyGeometryWorld world;
  auto model = NativeTriangleModel();
  model.colored = true;
  auto encoded = VS::test_support::Required(VS::Content::EncodeShpModel(model));
  VS::Field::GimmickInstance object{};
  const Counts counts{.bones = 2, .groups = 1, .triangles = 1};
  std::memcpy(&object, &counts, sizeof(counts));
  object.model = reinterpret_cast<VS::Actors::ShpModel*>(encoded.model.data());
  const VS::Content::TimBlock image{
      {384, 0, 16, 64},
      std::vector<std::uint16_t>(std::size_t{16} * 64, 0x1111)};
  auto textures = VS::test_support::Required(
      Render::RoomTextures::Create(std::span(&image, 1)));
  std::swap(textures, VS::Field::LiveRoomTextures());
  auto& context = VS::Actors::modelRenderContext;
  const auto saved = context;
  context.projected_vertex_count = 3;
  std::fill_n(context.vertex_depths.begin(), 3, 1024);
  for (int offset : {0, 8, 16}) {
    if (offset != 8) {
      Render::RecordLiveModelExtent(object.model, encoded.model.size());
    }
    context.projected_vertices[0] = Pack(10 + offset, 10);
    context.projected_vertices[1] = Pack(50 + offset, 10);
    context.projected_vertices[2] = Pack(10 + offset, 50);
    Render::DrawLiveGimmickGouraudPolygons(object, 0);
  }
  Render::ForgetLiveModelExtent(object.model);
  context = saved;
  std::swap(textures, VS::Field::LiveRoomTextures());
  std::vector<Render::DrawPolygon> draws;
  Render::GameFrameDrawList().ForEachItem(
      0, 3, [&](const auto& draw, auto) { draws.push_back(draw); });
  REQUIRE(draws.size() == 3);
  CHECK(draws[0].motion[0] != 0);
  CHECK(draws[0].motion[0] != draws[0].motion[1]);
  CHECK(draws[0].motion == draws[1].motion);
  CHECK(draws[0].motion != draws[2].motion);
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
