#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelRenderingLiveState.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Content/ModuleData.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/Room.hpp"
#include "Field/SegmentCollision.hpp"
#include "Field/SegmentCollisionLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelWorkspace.hpp"

using VS::Core::Gte::MATRIX;
using VS::Core::Gte::SVECTOR;
using VS::Core::Gte::VECTOR;

using VS::Battle::ActionDefinition;
using VS::Battle::ActionRequestRecord;
using VS::Battle::ActionState;

static_assert(std::is_same_v<
              decltype(&VS::Field::TraceLiveActorAndTerrainCollision),
              SVECTOR* (*)(const SVECTOR*, const SVECTOR*, SVECTOR*, int)>);
static_assert(
    std::is_same_v<decltype(&VS::Field::IsLivePointOutsideSolidVolumes),
                   int (*)(const VECTOR*, const VS::Field::PlatformContact*,
                           size_t)>);

namespace {
struct SegmentFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(VS::Field::gimmickInstances) saved_gimmicks =
      VS::Field::gimmickInstances;
  VS::Field::RoomDataRecord saved_room = VS::Field::roomData;
  std::array<VS::Battle::Actor, 2> actors{};
  std::array<VS::Actors::ActorRecord, 2> models{};
  std::array<VS::Battle::ActorStats, 2> stats{};
  std::array<std::uint8_t, 1304> saved_bounce{};

  SegmentFixture() {
    std::copy_n(VS::Field::platformBounceFrames.begin(), saved_bounce.size(),
                saved_bounce.begin());
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_models.size(), nullptr);
    std::fill_n(VS::Field::gimmickInstances.begin(), saved_gimmicks.size(),
                nullptr);
    VS::Field::roomData = {};
    for (unsigned index = 0; index < actors.size(); ++index) {
      VS::Battle::actors[index] = &actors[index];
      VS::Actors::actorRecords[index] = &models[index];
      actors[index].id = static_cast<int>(index);
      actors[index].stats = &stats[index];
      stats[index].actor_id = static_cast<std::uint8_t>(index);
      models[index].instance.position = {static_cast<std::int16_t>(index * 128),
                                         0, 128, 0};
      models[index].collision_radius = 32;
      models[index].collision_height = 128;
    }
  }

  ~SegmentFixture() {
    std::copy(saved_bounce.begin(), saved_bounce.end(),
              VS::Field::platformBounceFrames.begin());
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_gimmicks.begin(), saved_gimmicks.end(),
              VS::Field::gimmickInstances.begin());
    VS::Field::roomData = saved_room;
  }
};

SVECTOR* TraceHorizontal(SVECTOR& output, int ignored_actor = 0) {
  const SVECTOR from{0, -64, 128, 77};
  const SVECTOR to{256, -64, 128, 88};
  return VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &output,
                                                      ignored_actor);
}

struct ActionTraceFixture : SegmentFixture {
  static constexpr int kAction = 255;
  ActionDefinition definition = VS::Battle::actionDefinitions[kAction];
  MATRIX bone_matrix = VS::Actors::boneMatrixScratch;
  VS::Render::ModelScratchpad workspace = *VS::Render::ModelWorkspace();
  std::uint32_t previous_hit = VS::Battle::previousHitResult;
  std::uint32_t prerequisite = VS::Battle::hitPrerequisiteResult;
  std::uint32_t last_stat = VS::Battle::lastActionStatValue;
  ActionState* action_state = VS::Battle::actionState;
  std::unique_ptr<ActionState> owned_state = std::make_unique<ActionState>();

  ActionTraceFixture() {
    VS::Battle::actionState = owned_state.get();
    VS::Battle::actionDefinitions[kAction] = {};
    VS::Battle::actionDefinitions[kAction].hits_first_obstruction = 1;
    VS::Battle::actionDefinitions[kAction].hits[0].prerequisite_function_id = 1;
    VS::Actors::boneMatrixScratch = {};
    for (int axis = 0; axis < 3; ++axis) {
      VS::Actors::boneMatrixScratch.m[axis][axis] = 4096;
      models[0].bone_matrices[0].m[axis][axis] = 4096;
    }
    VS::Core::Gte::Reset();
  }

  ~ActionTraceFixture() {
    VS::Battle::actionState = action_state;
    VS::Battle::actionDefinitions[kAction] = definition;
    VS::Actors::boneMatrixScratch = bone_matrix;
    *VS::Render::ModelWorkspace() = workspace;
    VS::Battle::previousHitResult = previous_hit;
    VS::Battle::hitPrerequisiteResult = prerequisite;
    VS::Battle::lastActionStatValue = last_stat;
    VS::Core::Gte::Reset();
  }
};

struct OwnedSegmentFixture : SegmentFixture {
  OwnedSegmentFixture() {
    VS::Actors::ResetLiveActorHandles();
    for (std::size_t slot = 0; slot < actors.size(); ++slot) {
      VS::Battle::actors[slot] = nullptr;
      actors.at(slot).model = &models.at(slot).instance;
      const auto identity = VS::Actors::InstallLiveActorInstance(
          slot, &actors.at(slot), VS::Actors::ActorShape::kEquipped);
      if (identity == VS::Actors::SpawnedActor::kNone) {
        FAIL("register combat collider");
      }
    }
  }
  ~OwnedSegmentFixture() {
    for (std::size_t slot = 0; slot < actors.size(); ++slot) {
      VS::Actors::InvalidateLiveActorHandle(slot, &actors.at(slot));
    }
  }
};

struct SegmentRoomMap {
  static constexpr std::size_t kPatterns = 8 + 4 * 2 * 2;
  std::array<std::byte, kPatterns + 16> bytes{};

  explicit SegmentRoomMap(std::uint8_t floor) {
    const std::array<std::int16_t, 4> header{2, 2, 0, 4};
    std::memcpy(bytes.data(), header.data(), sizeof(header));
    std::fill(bytes.begin() + kPatterns, bytes.end(),
              static_cast<std::byte>(floor));
    VS::Field::roomData.collision_map =
        reinterpret_cast<VS::Field::MpdCollisionHeader*>(bytes.data());
    VS::Field::roomData.header.collision_map_length = bytes.size();
  }
};

void CheckVolumePoint(const VS::Field::PlatformContact& volume,
                      const std::array<int, 3>& delta) {
  const VECTOR point{128 + delta[0], -64 + delta[1], 128 + delta[2], 0};
  const bool inside = delta[0] > -64 && delta[0] < 64 && delta[1] > -32 &&
                      delta[1] < 32 && delta[2] > -64 && delta[2] < 64;
  CHECK(VS::Field::IsLivePointOutsideSolidVolumes(&point, &volume, 1) ==
        !inside);
}
}  // namespace

TEST_CASE("Ranged segment tracing returns the first strict actor-bound sample",
          "[field][segment-collision]") {
  const SegmentFixture fixture;
  SVECTOR from{0, -64, 128, 77};
  SVECTOR to{256, -64, 128, 88};
  SVECTOR output{999, 998, 997, 996};
  CHECK(VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &output, 0) ==
        &output);
  CHECK(output.vx == 104);
  CHECK(output.vy == -64);
  CHECK(output.vz == 128);
  CHECK(output.pad == 2);
  CHECK(from.pad == 77);
  CHECK(to.pad == 88);
}

TEST_CASE("Combat segment queries use expected body ownership",
          "[field][segment-collision][combat-live][issue-56]") {
  OwnedSegmentFixture fixture;
  VS::Actors::ActorRecord foreign{};
  foreign.instance.position = {240, 0, 128, 0};
  foreign.collision_radius = 32;
  foreign.collision_height = 128;
  VS::Actors::actorRecords[1] = &foreign;
  const auto hit = VS::Field::TraceLiveOwnedActorAndTerrainCollision(
      {0, -64, 128}, {256, -64, 128}, 0);
  if (!hit) FAIL("owned actor must obstruct segment");
  CHECK(hit->actor_slot == 1);
  CHECK(hit->x == 104);
  SVECTOR compatibility{};
  CHECK(TraceHorizontal(compatibility) != nullptr);
  CHECK(compatibility.vx == 216);
  fixture.models.at(1).animation_locked = 1;
  CHECK_FALSE(VS::Field::TraceLiveOwnedActorAndTerrainCollision(
                  {0, -64, 128}, {256, -64, 128}, 0)
                  .has_value());
}

TEST_CASE(
    "Segment tracing preserves miss output and original actor eligibility",
    "[field][segment-collision]") {
  SegmentFixture fixture;
  for (unsigned kind = 0; kind <= UINT8_MAX; ++kind) {
    fixture.actors[1].kind = static_cast<std::uint16_t>(kind | 0xA500);
    SVECTOR output{9, 8, 7, 6};
    const auto* hit = TraceHorizontal(output);
    if ((kind & 0xEA) == 0) {
      CHECK(hit == &output);
      CHECK(output.pad == 2);
    } else {
      CHECK(hit == nullptr);
      CHECK(output.vx == 9);
      CHECK(output.vy == 8);
      CHECK(output.vz == 7);
      CHECK(output.pad == 6);
    }
  }
}

TEST_CASE("Segment tracing respects reactions animation lock and ignored actor",
          "[field][segment-collision]") {
  SegmentFixture fixture;
  for (unsigned reaction = 0; reaction < 16; ++reaction) {
    fixture.models[1].instance.reaction_state =
        static_cast<std::uint8_t>(reaction);
    SVECTOR output{};
    CHECK((TraceHorizontal(output) != nullptr) !=
          (reaction == 1 || reaction == 2));
  }
  fixture.models[1].instance.reaction_state = 0;
  fixture.models[1].animation_locked = 1;
  SVECTOR output{};
  CHECK(TraceHorizontal(output) == nullptr);
  fixture.models[1].animation_locked = 0;
  VS::Battle::actors[0] = nullptr;
  CHECK(TraceHorizontal(output, 1) == nullptr);
}

TEST_CASE("Segment tracing preserves Gimmick priority and source mode byte",
          "[field][segment-collision]") {
  const SegmentFixture fixture;
  VS::Field::GimmickInstance object{};
  object.parent = 1;
  object.position_x = object.position_z = 128;
  VS::Field::gimmickInstances[1] = &object;
  SVECTOR output{};
  const int mode = GENERATE(0, 1, 256, -256);
  object.mode = static_cast<std::int16_t>(mode);
  if ((mode & 255) == 0) {
    CHECK(TraceHorizontal(output) == &output);
    CHECK(output.vx == 72);
    CHECK(output.pad == 2);
  } else {
    CHECK(TraceHorizontal(output) == nullptr);
  }
  object.parent = 0;
  CHECK(TraceHorizontal(output) == nullptr);
}

TEST_CASE("Segment tracing retains source direction and unsigned actor Z",
          "[field][segment-collision]") {
  SegmentFixture fixture;
  fixture.models[1].instance.position.vx = -8;
  SVECTOR output{};
  CHECK(TraceHorizontal(output) == nullptr);
  fixture.models[1].instance.position.vx = 128;
  fixture.models[1].instance.position.vz = -1;
  const SVECTOR from{0, -64, -1, 0}, to{256, -64, -1, 0};
  CHECK(VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &output, 0) ==
        nullptr);
}

TEST_CASE(
    "Segment sampling uses signed floor steps and exactly thirty-two samples",
    "[field][segment-collision]") {
  SegmentFixture fixture;
  fixture.models[1].collision_radius = 1;
  fixture.models[1].instance.position.vx = -33;
  const SVECTOR from{-1, -64, 128, 5}, to{-32, -64, 128, 6};
  SVECTOR output{7, 8, 9, 10};
  CHECK(VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &output, 0) ==
        &output);
  CHECK(output.vx == -33);
  CHECK(output.pad == 2);
  fixture.models[1].instance.position.vx = -34;
  output = {7, 8, 9, 10};
  CHECK(VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &output, 0) ==
        nullptr);
  CHECK(output.pad == 10);
}

TEST_CASE(
    "Solid-volume predicates retain strict extents and source coordinate "
    "widths",
    "[field][segment-collision]") {
  const VS::Field::PlatformContact volume{128, -96, 128, 0};
  for (const int x : {-65, -64, -63, 0, 63, 64, 65}) {
    for (const int y : {-33, -32, -31, 0, 31, 32, 33}) {
      for (const int z : {-65, -64, -63, 0, 63, 64, 65}) {
        CheckVolumePoint(volume, {x, y, z});
      }
    }
  }
  const VS::Field::PlatformContact negative{-1, -96, -1, 0};
  VECTOR point{-1, -64, -1, 0};
  CHECK(VS::Field::IsLivePointOutsideSolidVolumes(&point, &negative, 1) == 1);
  point.vx = 65535;
  CHECK(VS::Field::IsLivePointOutsideSolidVolumes(&point, &negative, 1) == 0);
  CHECK(VS::Field::IsLivePointOutsideSolidVolumes(&point, nullptr, 0) == 1);
}

TEST_CASE("Segment tracing uses bounded native platform contact storage",
          "[field][segment-collision]") {
  const SegmentFixture fixture;
  VS::Battle::actors[1] = nullptr;
  std::array<VS::Field::MpdMovingPlatform, 5> platforms{};
  for (auto& platform : platforms) platform.is_hidden = 1;
  platforms.back().is_hidden = 0;
  platforms.back().position_x = platforms.back().position_z = 128 * 4096;
  platforms.back().position_y =
      (VS::Field::kPlatformBounceOffsets[0] + 96) * 4096;
  std::fill_n(VS::Field::platformBounceFrames.begin(), platforms.size(), 0);
  VS::Field::roomData.moving_platforms = platforms.data();
  VS::Field::roomData.header.moving_platforms_length = sizeof platforms;
  SVECTOR output{};
  CHECK(TraceHorizontal(output) == &output);
  CHECK(output.vx == 72);
  CHECK(output.vy == -64);
  CHECK(output.vz == 128);
  CHECK(output.pad == 0);
  platforms.back().is_hidden = 1;
  CHECK(TraceHorizontal(output) == nullptr);
}

TEST_CASE("Terrain segment hits preserve floor equality and aliased output",
          "[field][segment-collision]") {
  const SegmentFixture fixture;
  VS::Battle::actors[1] = nullptr;
  SVECTOR from{32767, 0, 128, 77};
  const SVECTOR to{-32768, 0, 128, 88};
  CHECK(VS::Field::TraceLiveActorAndTerrainCollision(&from, &to, &from, 0) ==
        &from);
  CHECK(from.vx == 30719);
  CHECK(from.vy == 0);
  CHECK(from.vz == 128);
  CHECK(from.pad == 0);
  CHECK(to.pad == 88);
}

TEST_CASE("Native segment and volume entries retain original typed bindings",
          "[field][segment-collision][redirect-binding]") {
  const SegmentFixture fixture;
  const auto symbols = VS::Content::ModuleSymbols();
  auto* address = VS::Content::ResolveModuleAddress(
      symbols, "BATTLE/BATTLE.PRG", 0x800E6C34u);
  REQUIRE(address != nullptr);
  const auto trace =
      reinterpret_cast<SVECTOR* (*)(const SVECTOR*, const SVECTOR*, SVECTOR*,
                                    int)>(address);
  CHECK(trace == VS::Field::TraceLiveActorAndTerrainCollision);
  const SVECTOR from{0, -64, 128, 0}, to{256, -64, 128, 0};
  SVECTOR output{};
  CHECK(trace(&from, &to, &output, 0) == &output);
  CHECK(output.pad == 2);
  address = VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                              0x800E6BA0u);
  REQUIRE(address != nullptr);
  using VolumePredicate =
      int (*)(const VECTOR*, const VS::Field::PlatformContact*, size_t);
  const auto outside = reinterpret_cast<VolumePredicate>(address);
  CHECK(outside == VS::Field::IsLivePointOutsideSolidVolumes);
  const VECTOR point{};
  CHECK(outside(&point, nullptr, 0) == 1);
}

TEST_CASE(
    "Production action resolution redirects a blocked positional projectile",
    "[field][segment-collision][battle]") {
  const ActionTraceFixture fixture;
  auto input = std::make_unique<ActionRequestRecord>();
  auto result = std::make_unique<ActionRequestRecord>();
  input->target_count = 1;
  input->targets[0].targets_position = 1;
  const SVECTOR target{256, 0, 96, 0};
  std::memcpy(&input->targets[0].target, &target, sizeof target);
  VS::Battle::ResolveLiveActionTargets(ActionTraceFixture::kAction,
                                       result.get(), input.get(), 1);
  CHECK(result->target_count == 1);
  CHECK(result->targets[0].targets_position == 1);
  CHECK(result->targets[0].target.mp == 0x80);
  CHECK(result->target_redirected == 1);
  SVECTOR impact{};
  std::memcpy(&impact, &result->targets[0].target, sizeof impact);
  CHECK(impact.vx == 8);
  CHECK(impact.vy == 0);
}

namespace {
class FakeTraceWorld final : public VS::Field::SegmentTraceWorld {
 public:
  std::array<std::optional<VS::Field::ActorTraceBounds>,
             VS::Field::kSegmentTraceActorSlots>
      actors{};
  std::vector<VS::Field::SolidVolume> volumes;
  std::uint16_t floor_word = 0x3FFF;
  mutable int bounds_queries = 0;
  int volume_collections = 0;

  [[nodiscard]] std::optional<VS::Field::ActorTraceBounds> ActorBounds(
      int slot) const override {
    ++bounds_queries;
    return actors.at(static_cast<std::size_t>(slot));
  }
  [[nodiscard]] std::vector<VS::Field::SolidVolume> CollectSolidVolumes()
      override {
    ++volume_collections;
    return volumes;
  }
  [[nodiscard]] std::uint16_t FloorHeightWord(
      std::int32_t /*x*/, std::int32_t /*z*/) const override {
    return floor_word;
  }
};

VS::Field::SegmentHit RequireHit(
    const std::optional<VS::Field::SegmentHit>& hit) {
  REQUIRE(hit.has_value());
  return hit.value_or(VS::Field::SegmentHit{});
}

constexpr VS::Field::SegmentEndpoint kTypedFrom{0, -64, 128};
constexpr VS::Field::SegmentEndpoint kTypedTo{256, -64, 128};
}  // namespace

TEST_CASE(
    "Production collision contexts interleave without reading actor mirrors",
    "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  auto first = VS::Field::CaptureLiveSegmentCollisionContext();
  fixture.models.at(1).instance.position.vx = 240;
  auto second = VS::Field::CaptureLiveSegmentCollisionContext();
  fixture.models.at(1).animation_locked = 1;
  const SegmentFixture restore_bindings;
  VS::Battle::actors.fill(nullptr);
  VS::Actors::actorRecords.fill(nullptr);
  const auto trace = [](VS::Field::SegmentCollisionContext& context) {
    return RequireHit(VS::Field::TraceActorAndTerrainCollision(
        kTypedFrom, kTypedTo, 0, context));
  };
  CHECK(trace(first).x == 104);
  CHECK(trace(second).x == 216);
  CHECK(trace(first).actor_slot == 1);
  CHECK(trace(second).actor_slot == 1);
}

TEST_CASE("Live collision query contexts lazily capture once",
          "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  std::optional<VS::Field::SegmentCollisionContext> first;
  std::optional<VS::Field::SegmentCollisionContext> second;
  CHECK_FALSE(first.has_value());
  const auto trace = [](auto& context) {
    return RequireHit(VS::Field::TraceLiveOwnedActorAndTerrainCollision(
        context, kTypedFrom, kTypedTo, 0));
  };
  CHECK(trace(first).x == 104);
  fixture.models.at(1).instance.position.vx = 240;
  CHECK(trace(first).x == 104);
  CHECK(trace(second).x == 216);
}

TEST_CASE(
    "Collision contexts own room heights across teardown and repeated entry",
    "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  fixture.models.at(1).animation_locked = 1;
  SegmentRoomMap source(0);
  auto first = VS::Field::CaptureLiveSegmentCollisionContext();
  std::fill(source.bytes.begin() + SegmentRoomMap::kPatterns,
            source.bytes.end(), std::byte{4});
  auto second = VS::Field::CaptureLiveSegmentCollisionContext();
  source.bytes.fill(std::byte{});
  VS::Field::roomData = {};
  CHECK_FALSE(
      VS::Field::TraceActorAndTerrainCollision(kTypedFrom, kTypedTo, 0, first));
  const auto hit = RequireHit(VS::Field::TraceActorAndTerrainCollision(
      kTypedFrom, kTypedTo, 0, second));
  CHECK(hit.x == 8);
  CHECK_FALSE(hit.actor_slot);
  auto empty_room = VS::Field::CaptureLiveSegmentCollisionContext();
  CHECK_FALSE(VS::Field::TraceActorAndTerrainCollision(kTypedFrom, kTypedTo, 0,
                                                       empty_room));
  CHECK(RequireHit(VS::Field::TraceActorAndTerrainCollision(
                       kTypedFrom, kTypedTo, 0, second))
            .x == 8);
}

TEST_CASE("Collision contexts retain platform poses and bounce inputs",
          "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  fixture.models.at(1).animation_locked = 1;
  VS::Field::MpdMovingPlatform platform{};
  platform.position_x = platform.position_z = 128 * 4096;
  platform.position_y = (VS::Field::kPlatformBounceOffsets[0] + 96) * 4096;
  VS::Field::roomData.moving_platforms = &platform;
  VS::Field::roomData.header.moving_platforms_length = sizeof(platform);
  VS::Field::platformBounceFrames[0] = 0;
  auto first = VS::Field::CaptureLiveSegmentCollisionContext();
  platform.is_hidden = 1;
  auto second = VS::Field::CaptureLiveSegmentCollisionContext();
  VS::Field::roomData = {};
  VS::Field::platformBounceFrames[0] = 255;
  CHECK(RequireHit(VS::Field::TraceActorAndTerrainCollision(kTypedFrom,
                                                            kTypedTo, 0, first))
            .x == 72);
  CHECK_FALSE(VS::Field::TraceActorAndTerrainCollision(kTypedFrom, kTypedTo, 0,
                                                       second));
  CHECK(RequireHit(VS::Field::TraceActorAndTerrainCollision(kTypedFrom,
                                                            kTypedTo, 0, first))
            .x == 72);
}

TEST_CASE("A captured collider cannot adopt a replacement generation",
          "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  auto first = VS::Field::CaptureLiveSegmentCollisionContext();
  const auto previous = first.ActorIdentity(1);
  VS::Actors::InvalidateLiveActorHandle(1, &fixture.actors.at(1));
  VS::Battle::actors[1] = nullptr;
  fixture.models.at(1).instance.position.vx = 240;
  const auto replacement = VS::Actors::InstallLiveActorInstance(
      1, &fixture.actors.at(1), VS::Actors::ActorShape::kEquipped);
  REQUIRE(replacement != VS::Actors::SpawnedActor::kNone);
  auto second = VS::Field::CaptureLiveSegmentCollisionContext();
  CHECK(first.ActorIdentity(1) == previous);
  CHECK(second.ActorIdentity(1) == replacement);
  CHECK(previous != replacement);
  CHECK(VS::Actors::ResolveLiveActorInstance(previous) == nullptr);
  CHECK(RequireHit(VS::Field::TraceActorAndTerrainCollision(kTypedFrom,
                                                            kTypedTo, 0, first))
            .x == 104);
  CHECK(RequireHit(VS::Field::TraceActorAndTerrainCollision(
                       kTypedFrom, kTypedTo, 0, second))
            .x == 216);
}

TEST_CASE("An immediate actor hit does not consume invalid later query inputs",
          "[field][segment-collision][query-context][issue-57]") {
  OwnedSegmentFixture fixture;
  fixture.models.at(1).instance.position.vx = 8;
  VS::Field::roomData.header.moving_platforms_length = 1;
  VS::Field::roomData.header.collision_map_length = 8;
  VS::Battle::Actor unpublished{};
  VS::Battle::actors[15] = &unpublished;
  auto context = VS::Field::CaptureLiveSegmentCollisionContext();
  const auto hit = RequireHit(VS::Field::TraceActorAndTerrainCollision(
      kTypedFrom, kTypedTo, 0, context));
  CHECK(hit.x == 8);
  CHECK(hit.actor_slot == 1);
}

TEST_CASE("Typed segment trace reports the first actor slot without globals",
          "[field][segment-collision][typed]") {
  FakeTraceWorld world;
  world.actors[3] = VS::Field::ActorTraceBounds{128, -64, 128, 32, 64};
  const auto hit = RequireHit(VS::Field::TraceActorAndTerrainCollision(
      kTypedFrom, kTypedTo, -1, world));
  CHECK(hit.x == 104);
  CHECK(hit.y == -64);
  CHECK(hit.z == 128);
  CHECK(hit.actor_slot == std::optional<int>{3});
  CHECK(world.volume_collections == 1);
  CHECK_FALSE(
      VS::Field::TraceActorAndTerrainCollision(kTypedFrom, kTypedTo, 3, world)
          .has_value());
}

TEST_CASE("Typed segment trace collects volumes once and decodes the floor",
          "[field][segment-collision][typed]") {
  FakeTraceWorld world;
  CHECK_FALSE(
      VS::Field::TraceActorAndTerrainCollision(kTypedFrom, kTypedTo, -1, world)
          .has_value());
  CHECK(world.volume_collections == 1);
  CHECK(world.bounds_queries ==
        VS::Field::kSegmentTraceActorSlots * VS::Field::kSegmentTraceSamples);
  world.floor_word = 0xFFC0;  // bit 15 ignored; signed 15-bit -64
  const auto hit = RequireHit(VS::Field::TraceActorAndTerrainCollision(
      kTypedFrom, kTypedTo, -1, world));
  CHECK(hit.x == 8);
  CHECK_FALSE(hit.actor_slot.has_value());
  CHECK(world.volume_collections == 2);
}

TEST_CASE("Typed segment trace stops at a typed solid volume",
          "[field][segment-collision][typed]") {
  FakeTraceWorld world;
  world.volumes = {{128, -96, 128}};
  const auto hit = RequireHit(VS::Field::TraceActorAndTerrainCollision(
      kTypedFrom, kTypedTo, -1, world));
  CHECK(hit.x == 72);
  CHECK_FALSE(hit.actor_slot.has_value());
  CHECK(world.volume_collections == 1);
}

TEST_CASE("Typed solid-volume predicate keeps unsigned X and strict extents",
          "[field][segment-collision][typed]") {
  const std::array<VS::Field::SolidVolume, 1> volume{{{65535, -96, -1}}};
  CHECK_FALSE(VS::Field::IsPointOutsideSolidVolumes({65535, -64, -1}, volume));
  CHECK(VS::Field::IsPointOutsideSolidVolumes({-1, -64, -1}, volume));
  CHECK(VS::Field::IsPointOutsideSolidVolumes({65535 + 64, -64, -1}, volume));
  CHECK(VS::Field::IsPointOutsideSolidVolumes({65535, -64, -1}, {}));
}
