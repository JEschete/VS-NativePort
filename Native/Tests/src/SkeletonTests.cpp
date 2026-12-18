#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Appearance.hpp"
#include "Actors/ModelDrawing.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/Skeleton.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponModel.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Event/ScriptActorCommandsLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/LiveProjection.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

namespace actors = VS::Actors;
using actors::BoneLabels;
using actors::BoneTagKind;
using VS::Core::Math::Mat3;
using VS::Core::Math::Transform3;
using VS::Core::Math::Vec3;
using VS::test_support::Refused;

namespace {
constexpr std::int16_t kOne = 4096;
constexpr std::size_t kTestBones = 4;
constexpr int kTagKind = static_cast<int>(BoneTagKind::kTag);
constexpr int kHighLimbKind = static_cast<int>(BoneTagKind::kHighLimb);
constexpr int kAuxiliaryKind = static_cast<int>(BoneTagKind::kAuxiliary);

// An SHP model header followed by its bone table, as the loaders place it.
struct TestModel {
  VS::Actors::ShpModel header{};
  std::array<VS::Actors::ShpBone, kTestBones> bones{};
};
static_assert(offsetof(TestModel, bones) == sizeof(VS::Actors::ShpModel));

// Bone 0 is the root; bone 1 the head (auxiliary tag 2) in limb groups 1 and
// 0; bone 2 has tag 7 in limb groups 0 and 1; bone 3 repeats tag 5.
constexpr std::array<BoneLabels, kTestBones> kLabels{{
    {.tag = 1, .limb_ids = 0x00, .auxiliary_tag = 0},
    {.tag = 5, .limb_ids = 0x21, .auxiliary_tag = 2},
    {.tag = 7, .limb_ids = 0x12, .auxiliary_tag = 9},
    {.tag = 5, .limb_ids = 0x30, .auxiliary_tag = 0},
}};

[[nodiscard]] MATRIX TranslationMatrix(Vec3 translation) {
  MATRIX matrix{};
  matrix.m[0][0] = kOne;
  matrix.m[1][1] = kOne;
  matrix.m[2][2] = kOne;
  matrix.t[0] = translation.x;
  matrix.t[1] = translation.y;
  matrix.t[2] = translation.z;
  return matrix;
}

[[nodiscard]] Mat3 QuarterTurnAboutZ() {
  Mat3 rotation;
  rotation.m = {
      {{0, static_cast<std::int16_t>(-kOne), 0}, {kOne, 0, 0}, {0, 0, kOne}}};
  return rotation;
}

[[nodiscard]] Vec3 PointOf(const SVECTOR& vector) {
  return {vector.vx, vector.vy, vector.vz};
}

[[nodiscard]] Vec3 TranslationOf(const MATRIX& matrix) {
  return {matrix.t[0], matrix.t[1], matrix.t[2]};
}

// The actor, gimmick and weapon tables and the bone camera, emptied for one
// test and then restored. The bone camera sits at (10, 20, 30) unrotated.
struct LiveSkeletonState {
  decltype(VS::Battle::actors) saved_battle_actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) saved_actors = VS::Actors::actorRecords;
  decltype(std::to_array(VS::Actors::weaponModels)) saved_weapons =
      std::to_array(VS::Actors::weaponModels);
  decltype(VS::Field::gimmickInstances) saved_gimmicks =
      VS::Field::gimmickInstances;
  MATRIX saved_camera = VS::Actors::boneMatrixScratch;
  VS::Core::Math::PerspectiveProjection saved_projection =
      VS::Render::LiveFrameProjection();
  std::vector<std::unique_ptr<VS::Actors::ActorRecord>> records;
  std::vector<std::unique_ptr<VS::Field::GimmickInstance>> gimmicks;
  std::vector<std::unique_ptr<VS::Actors::WeaponModel>> weapons;
  std::vector<std::unique_ptr<TestModel>> models;

  LiveSkeletonState() {
    VS::Battle::actors.fill(nullptr);
    std::fill(std::begin(VS::Actors::actorRecords),
              std::end(VS::Actors::actorRecords), nullptr);
    std::fill(std::begin(VS::Actors::weaponModels),
              std::end(VS::Actors::weaponModels), nullptr);
    std::fill(std::begin(VS::Field::gimmickInstances),
              std::end(VS::Field::gimmickInstances), nullptr);
    VS::Actors::boneMatrixScratch = TranslationMatrix({10, 20, 30});
  }
  LiveSkeletonState(const LiveSkeletonState&) = delete;
  LiveSkeletonState& operator=(const LiveSkeletonState&) = delete;
  LiveSkeletonState(LiveSkeletonState&&) = delete;
  LiveSkeletonState& operator=(LiveSkeletonState&&) = delete;
  ~LiveSkeletonState() {
    VS::Battle::actors = saved_battle_actors;
    std::ranges::copy(saved_actors, std::begin(VS::Actors::actorRecords));
    std::ranges::copy(saved_weapons, std::begin(VS::Actors::weaponModels));
    std::ranges::copy(saved_gimmicks, std::begin(VS::Field::gimmickInstances));
    VS::Actors::boneMatrixScratch = saved_camera;
    VS::test_support::SetProjection(saved_projection);
    for (const auto& model : models) {
      VS::Render::ForgetLiveModelExtent(model.get());
    }
  }

  // A model with the test labels whose extent the loader recorded.
  TestModel& AddModel() {
    models.push_back(std::make_unique<TestModel>());
    TestModel& model = *models.back();
    for (std::size_t bone = 0; bone < kTestBones; ++bone) {
      model.bones.at(bone).tag = kLabels.at(bone).tag;
      model.bones.at(bone).limb_ids = kLabels.at(bone).limb_ids;
      model.bones.at(bone).auxiliary_tag = kLabels.at(bone).auxiliary_tag;
    }
    VS::Render::RecordLiveModelExtent(&model, sizeof model);
    return model;
  }

  VS::Actors::ActorRecord& AddActor(int actor_id, TestModel& model) {
    records.push_back(std::make_unique<VS::Actors::ActorRecord>());
    VS::Actors::ActorRecord& actor = *records.back();
    actor.instance.slot = static_cast<std::uint8_t>(actor_id);
    actor.instance.model = &model.header;
    actor.instance.bone_count = static_cast<std::uint8_t>(kTestBones);
    actor.model_data_size = static_cast<unsigned>(sizeof model);
    actor.scale = kOne;
    VS::Actors::actorRecords[actor_id] = &actor;
    return actor;
  }

  VS::Field::GimmickInstance& AddGimmick(int actor_id, TestModel& model) {
    gimmicks.push_back(std::make_unique<VS::Field::GimmickInstance>());
    VS::Field::GimmickInstance& gimmick = *gimmicks.back();
    gimmick.model = &model.header;
    gimmick.bone_count = static_cast<char>(kTestBones);
    VS::Field::gimmickInstances[actor_id] = &gimmick;
    return gimmick;
  }

  VS::Actors::WeaponModel& AddFirstWeapon(int actor_id, TestModel& model) {
    weapons.push_back(std::make_unique<VS::Actors::WeaponModel>());
    VS::Actors::WeaponModel& weapon = *weapons.back();
    weapon.section_offsets =
        reinterpret_cast<VS::Actors::WeaponModelData*>(&model);
    VS::Actors::weaponModels[static_cast<std::size_t>(actor_id) *
                             actors::kWeaponsPerActor] = &weapon;
    return weapon;
  }
};

// Actor 2 with bones 1 and 2 posed in front of the bone camera.
VS::Actors::ActorRecord& AddPosedActor(LiveSkeletonState& state) {
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.bone_matrices[1] = TranslationMatrix({10, 20, 130});
  actor.bone_matrices[2] = TranslationMatrix({110, 220, 330});
  model.bones[2].length = 64;
  return actor;
}

SVECTOR ReferenceDialogAnchor(const MATRIX& matrix, int length) {
  const auto screen = VS::test_support::ProjectThrough(
      matrix, VS::Core::Math::Position3{0, -1000, 0});
  SVECTOR anchor{};
  REQUIRE(actors::ProjectLiveActorTaggedBone(2, 1, &anchor, length) == 0);
  anchor.vz = static_cast<std::int16_t>(VS::Core::Math::Arctangent2(
      screen.screen_y - anchor.vy, screen.screen_x - anchor.vx));
  return anchor;
}
}  // namespace

TEST_CASE("Live dialog anchors preserve independent projection state",
          "[actors-animation-skeleton][event-script-actors]"
          "[camera-dialog-projection]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  auto& actor = state.AddActor(2, model);
  model.bones[0].length = 64;
  const auto distance = GENERATE(0, 256, 65535);
  VS::test_support::SetProjectionDistance(distance);
  for (const int translation : {-500, 1000}) {
    auto& bone = actor.bone_matrices[0];
    bone = {{{0, -4096, 0}, {4096, 0, 0}, {0, 0, 4096}},
            {translation, 70, 2048}};
    VS::test_support::SetScreenOffset(160 + translation / 10, 120);
    const auto expected = ReferenceDialogAnchor(bone, 64);
    const VS::test_support::FrameViewProbe before;
    SVECTOR anchor{};
    CHECK(VS::Event::LiveActorDialogAnchor(2, &anchor) == expected.vz);
    CHECK(PointOf(anchor) == PointOf(expected));
    CHECK(anchor.pad == expected.pad);
    before.Check();
  }
}

TEST_CASE("Live dialog projection refusals retain independent state",
          "[actors-animation-skeleton][event-script-actors]"
          "[camera-dialog-projection]") {
  LiveSkeletonState state;
  const bool missing_actor = GENERATE(false, true);
  if (!missing_actor) {
    auto& model = state.AddModel();
    model.bones[0].tag = 0;
    static_cast<void>(state.AddActor(2, model));
  }
  const VS::test_support::FrameViewProbe before;
  SVECTOR anchor{11, 22, 33, 44};
  const auto heading =
      static_cast<std::int16_t>(VS::Core::Math::Arctangent2(1000, 0));
  CHECK(VS::Event::LiveActorDialogAnchor(2, &anchor) == heading);
  CHECK(PointOf(anchor) == Vec3{0, -1000, heading});
  CHECK(anchor.pad == 44);
  CHECK(VS::Event::LiveActorDialogAnchor(2, nullptr) == 0);
  before.Check();
}

TEST_CASE("Bone tag searches match each label kind and the root at once",
          "[actors-animation-skeleton][actors]") {
  CHECK(actors::FindBoneTag(kLabels, 5, BoneTagKind::kTag) == 1U);
  // Only the tag's low byte is compared.
  CHECK(actors::FindBoneTag(kLabels, 0x107, BoneTagKind::kTag) == 2U);
  // A limb group matches its nibble less one.
  CHECK(actors::FindBoneTag(kLabels, 1, BoneTagKind::kHighLimb) == 1U);
  CHECK(actors::FindBoneTag(kLabels, 2, BoneTagKind::kHighLimb) == 3U);
  CHECK(actors::FindBoneTag(kLabels, 0, BoneTagKind::kLowLimb) == 1U);
  CHECK(actors::FindBoneTag(kLabels, 1, BoneTagKind::kLowLimb) == 2U);
  CHECK(actors::FindBoneTag(kLabels, 9, BoneTagKind::kAuxiliary) == 2U);
  CHECK_FALSE(actors::FindBoneTag(kLabels, 6, BoneTagKind::kTag));
  CHECK(actors::FindBoneTag({}, actors::kRootSelector, BoneTagKind::kTag) ==
        0U);
}

TEST_CASE("Bone tag kinds accept only the four original label kinds",
          "[actors-animation-skeleton][actors]") {
  CHECK(actors::ClassifyBoneTagKind(0) == BoneTagKind::kTag);
  CHECK(actors::ClassifyBoneTagKind(1) == BoneTagKind::kHighLimb);
  CHECK(actors::ClassifyBoneTagKind(2) == BoneTagKind::kLowLimb);
  CHECK(actors::ClassifyBoneTagKind(3) == BoneTagKind::kAuxiliary);
  CHECK_FALSE(actors::ClassifyBoneTagKind(4));
  CHECK_FALSE(actors::ClassifyBoneTagKind(-1));
}

TEST_CASE("Bone tag values read a label, with no limb group for nibble 0",
          "[actors-animation-skeleton][actors]") {
  CHECK(actors::BoneTagValue(kLabels[1], BoneTagKind::kTag) == 5);
  CHECK(actors::BoneTagValue(kLabels[1], BoneTagKind::kHighLimb) == 2);
  CHECK(actors::BoneTagValue(kLabels[1], BoneTagKind::kLowLimb) == 1);
  CHECK(actors::BoneTagValue(kLabels[2], BoneTagKind::kAuxiliary) == 9);
  CHECK_FALSE(actors::BoneTagValue(kLabels[0], BoneTagKind::kHighLimb));
  CHECK_FALSE(actors::BoneTagValue(kLabels[3], BoneTagKind::kLowLimb));
  CHECK(actors::IsWeaponBoneSelector(0x40));
  CHECK(actors::IsWeaponBoneSelector(0x4F));
  CHECK_FALSE(actors::IsWeaponBoneSelector(0x50));
  CHECK(actors::WeaponBoneIndex(0x40) == 1);
}

TEST_CASE("Head tracking takes the aim and step a request gives",
          "[actors-animation-skeleton][actors]") {
  CHECK(actors::HeadTrackingSpeed(128) == 30);
  CHECK(actors::HeadTrackingSpeed(129) == 20);
  const actors::HeadTracking current{
      .target = 1, .aim_x = 11, .aim_y = 22, .aim_z = 33, .speed = 4};
  const actors::ActorLook look{
      .pitch = 0x123, .yaw = 0xF456, .collision_radius = 200};

  const actors::HeadTracking aimed = actors::StartHeadTracking(
      current, {.target = 3, .aim = Vec3{0x12345, -2, 7}, .step = 9}, look);
  CHECK(aimed.target == 3);
  CHECK(aimed.aim_x == 0x2345);
  CHECK(aimed.aim_y == -2);
  CHECK(aimed.aim_z == 7);
  CHECK(aimed.speed == 9);
}

TEST_CASE("Head tracking without an aim follows the look angles",
          "[actors-animation-skeleton][actors]") {
  const actors::HeadTracking current{
      .target = 1, .aim_x = 11, .aim_y = 22, .aim_z = 33, .speed = 4};
  const actors::ActorLook look{
      .pitch = 0x123, .yaw = 0xF456, .collision_radius = 200};
  const actors::HeadTracking looking =
      actors::StartHeadTracking(current,
                                {.target = 2,
                                 .aim = std::nullopt,
                                 .step = actors::kHeadTrackingUsesRadiusStep},
                                look);
  CHECK(looking.target == 2);
  CHECK(looking.aim_x == 0x123);
  CHECK(looking.aim_y == static_cast<std::int16_t>(0xF456));
  CHECK(looking.aim_z == 33);
  CHECK(looking.speed == 20);
}

TEST_CASE("Pitch to a point measures the wrapped horizontal distance",
          "[actors-animation-skeleton][actors]") {
  using VS::Core::Math::Arctangent2;
  using VS::Core::Math::SquareRootInteger;
  CHECK(actors::PitchToPoint({}, {300, 600, 400}, 100) ==
        Arctangent2(500, SquareRootInteger((300 * 300) + (400 * 400))));
  // 50000 squared wraps negative and the original negated it.
  CHECK(actors::PitchToPoint({}, {50000, 0, 0}, 0) ==
        Arctangent2(0, SquareRootInteger(1794967296)));
}

TEST_CASE("Bone view transforms rotate the bone's offset into camera space",
          "[actors-animation-skeleton][actors]") {
  const Transform3 camera{QuarterTurnAboutZ(), {10, 20, 30}};
  const Transform3 bone{QuarterTurnAboutZ(), {110, 20, 30}};
  const Transform3 view = actors::BoneViewTransform(camera, bone);
  CHECK(view.translation == Vec3{0, 100, 0});
  Mat3 half_turn;
  half_turn.m = {{{static_cast<std::int16_t>(-kOne), 0, 0},
                  {0, static_cast<std::int16_t>(-kOne), 0},
                  {0, 0, kOne}}};
  CHECK(view.rotation == half_turn);

  // MulMatrix saturates each element.
  Mat3 large;
  for (auto& row : large.m) row.fill(INT16_MAX);
  const Transform3 saturated =
      actors::BoneViewTransform({large, {}}, {large, {}});
  CHECK(saturated.rotation.m[0][0] == INT16_MAX);
}

TEST_CASE("The root selector halves and scales the root key at the actor",
          "[actors-animation-skeleton][actors]") {
  const Transform3 unit = actors::RootSelectorTransform(
      {}, {100, 200, 300}, kOne, {1000, 2000, 3000});
  CHECK(unit.rotation == VS::Core::Math::IdentityRotation());
  CHECK(unit.translation == Vec3{1050, 2100, 3150});
  const Transform3 half = actors::RootSelectorTransform(
      {}, {100, 200, 300}, kOne / 2, {1000, 2000, 3000});
  CHECK(half.translation == Vec3{1025, 2050, 3075});
}

TEST_CASE("Bone endpoints and the selector points truncate to halfwords",
          "[actors-animation-skeleton][actors]") {
  const Transform3 placed{VS::Core::Math::IdentityRotation(),
                          {0x12345, 20, 30}};
  CHECK(actors::BoneEndpointPoint(placed, 100, actors::BoneEndpoint::kBase) ==
        Vec3{0x2345, 20, 30});
  CHECK(actors::BoneEndpointPoint(placed, 100, actors::BoneEndpoint::kTip) ==
        Vec3{0x2345 - 100, 20, 30});
  CHECK(actors::BoneEndpointPoint(placed, 100, actors::BoneEndpoint::kMiddle) ==
        Vec3{0x2345 - 50, 20, 30});

  CHECK(actors::TargetPoint({1, 100, 3}, 40) == Vec3{1, 60, 3});
  CHECK(actors::TargetPoint({1, -32760, 3}, 100) == Vec3{1, 32676, 3});
  // C division truncates the scaled anchor height toward zero.
  CHECK(actors::AnchorPoint({0, 10, 0}, -3, kOne + 1) == Vec3{0, 7, 0});
  CHECK(actors::AnchorPoint({0, 10, 0}, 0x100, 2 * kOne) == Vec3{0, 522, 0});
  CHECK(actors::SplitWord(static_cast<std::int32_t>(0xFFFE0010U)) ==
        actors::WordHalves{.low = 16, .high = -2});
}

TEST_CASE("Live bone tags search the actor's bones, else the gimmick's",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  state.AddActor(2, model);
  state.AddGimmick(4, model);
  VS::test_support::ChannelWarnings warnings{"actors"};

  CHECK(actors::FindLiveActorBoneTag(2, 7, kTagKind) == 2);
  CHECK(actors::FindLiveActorBoneTag(2, 1, kHighLimbKind) == 1);
  CHECK(actors::FindLiveActorBoneTag(2, 9, kAuxiliaryKind) == 2);
  CHECK(actors::FindLiveActorBoneTag(2, 6, kTagKind) ==
        actors::kSkeletonTagNotFound);
  // Another kind matches no bone, but the root is still found.
  CHECK(actors::FindLiveActorBoneTag(2, 5, 5) == actors::kSkeletonTagNotFound);
  CHECK(actors::FindLiveActorBoneTag(2, actors::kRootSelector, 5) == 0);
  CHECK(actors::FindLiveActorBoneTag(4, 5, kTagKind) == 1);
  CHECK(actors::FindLiveActorBoneTag(6, 5, kTagKind) ==
        actors::kSkeletonNoOwner);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Native parts use authored anchors instead of packed limb tags",
          "[actors-animation-skeleton][dynamic-body-plans]") {
  VS::Battle::ActorStats stats{};
  stats.ResizeBodyParts(300);
  stats.limbs.back().anchor_bone = 1;
  stats.limbs.back().authored_anchor = true;
  VS::Battle::Actor actor{};
  actor.stats = &stats;
  LiveSkeletonState state;
  AddPosedActor(state);
  VS::Battle::actors[2] = &actor;
  CHECK(actors::FindLiveActorBoneTag(2, 299,
                                     static_cast<int>(BoneTagKind::kLowLimb)) ==
        actors::kSkeletonTagNotFound);
  CHECK(actors::FindLiveActorBodyPartBone(2, 299) == 1);
  CHECK(actors::FindLiveActorTargetPartBone(2, 299) ==
        actors::kSkeletonTagNotFound);
  CHECK(actors::LiveActorBodyPartPaletteGroup(2, 299) == 0);
  stats.limbs.back().display_name = std::string("\x21\x22\xE7", 3);
  CHECK(actors::FindLiveActorTargetPartBone(2, 299) == 1);
}

TEST_CASE("Live bone labels read the actor's or the gimmick's bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  state.AddActor(2, model);
  state.AddGimmick(4, model);
  VS::test_support::ChannelWarnings warnings{"actors"};

  CHECK(actors::LiveActorBoneTag(2, 1, kTagKind) == 5);
  CHECK(actors::LiveActorBoneTag(2, 1, kHighLimbKind) == 2);
  CHECK(actors::LiveActorBoneTag(2, 0, kHighLimbKind) ==
        actors::kSkeletonNoLimbGroup);
  CHECK(actors::LiveActorBoneTag(4, 2, kAuxiliaryKind) == 9);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone tags refuse bad kinds and bones past the loaded table",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.instance.bone_count = static_cast<std::uint8_t>(kTestBones + 2);
  VS::test_support::ChannelWarnings warnings{"actors"};

  CHECK(actors::FindLiveActorBoneTag(2, 6, kTagKind) ==
        actors::kSkeletonTagNotFound);
  CHECK(actors::LiveActorBoneTag(2, 1, 4) == actors::kSkeletonNoOwner);
  CHECK(actors::LiveActorBoneTag(2, 4, kTagKind) == actors::kSkeletonNoOwner);
  CHECK(actors::FindLiveActorBoneTag(17, 5, kTagKind) ==
        actors::kSkeletonNoOwner);
  CHECK(
      warnings.messages ==
      std::vector<std::string>{
          Refused("FindActorBoneTag",
                  "bone 4 of 6 lies past the loaded bone table"),
          Refused("ActorBoneTag", "kind 4 names no bone label"),
          Refused("ActorBoneTag", "bone 4 lies past the loaded bone table"),
          Refused("FindActorBoneTag", "actor id 17 is outside the actor table"),
      });
}

TEST_CASE("Live head tracking aims the actor with a head bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.collision_radius = 200;
  actor.instance.look_pitch = 0x123;
  actor.instance.look_yaw = 0x456;
  actor.head_tracking = {11, 22, 33, 4};
  VS::test_support::ChannelWarnings warnings{"actors"};

  CHECK(actors::SetLiveActorHeadTracking(
            2, 3, nullptr, actors::kHeadTrackingUsesRadiusStep) == 0);
  CHECK(actor.head_track_target == 3);
  CHECK(PointOf(actor.head_tracking) == Vec3{0x123, 0x456, 33});
  CHECK(actor.head_tracking.pad == 20);

  const SVECTOR aim{7, 8, 9, 10};
  CHECK(actors::SetLiveActorHeadTracking(2, 1, &aim, 12) == 0);
  CHECK(PointOf(actor.head_tracking) == Vec3{7, 8, 9});
  CHECK(actor.head_tracking.pad == 12);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live head tracking resets its step and needs a head bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.head_tracking = {11, 22, 33, 4};
  VS::test_support::ChannelWarnings warnings{"actors"};

  actor.collision_radius = 100;
  actors::ResetLiveActorHeadTrackingSpeed(&actor);
  CHECK(actor.head_tracking.pad == 30);

  const SVECTOR aim{7, 8, 9, 10};
  model.bones[1].auxiliary_tag = 0;
  CHECK(actors::SetLiveActorHeadTracking(2, 3, &aim, 12) ==
        actors::kSkeletonNoHeadBone);
  CHECK(PointOf(actor.head_tracking) == Vec3{11, 22, 33});
  CHECK(actors::SetLiveActorHeadTracking(5, 3, &aim, 12) ==
        actors::kSkeletonNoOwner);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone matrices copy the stored matrix and bone length",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.bone_matrices[2] = TranslationMatrix({1, 2, 3});
  model.bones[2].length = 77;
  VS::test_support::ChannelWarnings warnings{"actors"};

  MATRIX matrix{};
  std::uint32_t length = 0;
  CHECK(actors::LiveActorTaggedBoneMatrix(2, 7, &matrix, &length) == 0);
  CHECK(TranslationOf(matrix) == Vec3{1, 2, 3});
  CHECK(length == 77);
  CHECK(actors::LiveActorTaggedBoneMatrix(2, 6, &matrix, &length) ==
        actors::kSkeletonTagNotFound);
  CHECK(warnings.messages.empty());

  constexpr auto kMatrices =
      std::extent_v<decltype(VS::Actors::ActorRecord::bone_matrices)>;
  length = 5;
  actors::LiveActorBoneMatrix(2, kMatrices, &matrix, &length);
  CHECK(length == 5);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("ActorBoneMatrix",
                    "bone " + std::to_string(kMatrices) + " lies past the " +
                        std::to_string(kMatrices) + " bone matrices")});
}

TEST_CASE("Live bone positions view the actor's bones from the bone camera",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  AddPosedActor(state);
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR position{0, 0, 0, 99};
  CHECK(actors::LiveActorBonePosition(2, 2, &position, 0) == 0);
  CHECK(PointOf(position) == Vec3{100, 200, 300});
  CHECK(position.pad == 99);
  CHECK(actors::LiveActorBonePosition(2, 2, &position, 1) == 0);
  CHECK(PointOf(position) == Vec3{36, 200, 300});
  CHECK(actors::LiveActorTaggedBonePosition(2, 7, &position, 2) == 0);
  CHECK(PointOf(position) == Vec3{68, 200, 300});
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live limb group positions view the group's bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  AddPosedActor(state);
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR position{};
  CHECK(actors::LiveActorHighGroupBonePosition(2, 0, &position, 0) == 0);
  CHECK(PointOf(position) == Vec3{100, 200, 300});
  CHECK(actors::LiveActorLowGroupBonePosition(2, 0, &position, 0) == 0);
  CHECK(PointOf(position) == Vec3{0, 0, 100});
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone world matrices view the bone and give its length",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  AddPosedActor(state);
  VS::test_support::ChannelWarnings warnings{"actors"};

  MATRIX matrix{};
  int length = 0;
  CHECK(actors::LiveActorBoneWorldMatrix(2, 2, &matrix, &length) == 0);
  CHECK(TranslationOf(matrix) == Vec3{100, 200, 300});
  CHECK(matrix.m[1][1] == kOne);
  CHECK(length == 64);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone positions read the actor root at its position",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(1, model);
  actor.blend_pose.bone_keys[std::size(actor.blend_pose.bone_keys) - 1] = {
      100, 200, 300, 0};
  actor.instance.position = {1000, 2000, 3000, 0};
  VS::test_support::ChannelWarnings warnings{"actors"};

  MATRIX matrix{};
  int length = -1;
  CHECK(actors::LiveActorBoneWorldMatrix(1, actors::kRootSelector, &matrix,
                                         &length) == 0);
  CHECK(TranslationOf(matrix) == Vec3{1050, 2100, 3150});
  CHECK(length == 0);
  SVECTOR position{};
  CHECK(actors::LiveActorBoneEndpointPosition(1, actors::kRootSelector,
                                              &position, 1) == 0);
  CHECK(PointOf(position) == Vec3{1050, 2100, 3150});
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone positions read the actor's first weapon",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  TestModel& weapon_model = state.AddModel();
  state.AddActor(1, model);
  VS::Actors::WeaponModel& weapon = state.AddFirstWeapon(1, weapon_model);
  weapon.bone_world_matrices[1] = TranslationMatrix({10, 20, 80});
  weapon_model.bones[1].length = 40;
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR position{};
  CHECK(actors::LiveActorBoneEndpointPosition(1, 0x40, &position, 1) == 0);
  CHECK(PointOf(position) == Vec3{-40, 0, 50});
  CHECK(actors::LiveActorTaggedBonePosition(1, 0x40, &position, 0) == 0);
  CHECK(PointOf(position) == Vec3{0, 0, 50});
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live bone positions read a gimmick's bone matrices",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Field::GimmickInstance& gimmick = state.AddGimmick(4, model);
  gimmick.matrices[1] = TranslationMatrix({10, 20, 230});
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR position{};
  CHECK(actors::LiveActorBonePosition(4, 1, &position, 0) == 0);
  CHECK(PointOf(position) == Vec3{0, 0, 200});
  CHECK(actors::LiveActorBoneViewTransform(4, 1).has_value());
  CHECK_FALSE(actors::LiveActorBoneViewTransform(6, 1).has_value());
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live weapon bone queries refuse a missing weapon or bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  state.AddActor(1, model);
  state.AddActor(12, model);
  state.AddFirstWeapon(1, model);
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR position{1, 2, 3, 4};
  // An empty weapon slot is the original's missing weapon, without a report.
  state.AddActor(3, model);
  CHECK(actors::LiveActorBonePosition(3, 0x40, &position, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(warnings.messages.empty());

  CHECK(actors::LiveActorBonePosition(12, 0x40, &position, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(actors::LiveActorBonePosition(1, 0x43, &position, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(PointOf(position) == Vec3{1, 2, 3});
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("ActorBoneEndpointPosition", "actor 12 has no weapon slot"),
            Refused("ActorBoneEndpointPosition",
                    "weapon bone selector 0x43 lies past the 4 weapon bone "
                    "matrices"),
        });
}

namespace {
constexpr std::array kTagKinds{
    BoneTagKind::kTag,
    BoneTagKind::kHighLimb,
    BoneTagKind::kLowLimb,
    BoneTagKind::kAuxiliary,
};
constexpr std::array kEndpoints{
    actors::BoneEndpoint::kBase,
    actors::BoneEndpoint::kTip,
    actors::BoneEndpoint::kMiddle,
};

// A query's answer and the warnings it logged on the actors channel.
template <typename Answer>
struct Observed {
  Answer answer;
  std::vector<std::string> warnings;
};

template <typename Query>
[[nodiscard]] auto Observe(const Query& query) {
  VS::test_support::ChannelWarnings warnings{"actors"};
  auto answer = query();
  return Observed<decltype(answer)>{std::move(answer),
                                    std::move(warnings.messages)};
}

[[nodiscard]] std::optional<std::size_t> LiveBone(int status) {
  if (status < 0) return std::nullopt;
  return static_cast<std::size_t>(status);
}

[[nodiscard]] std::optional<Vec3> LivePoint(int status,
                                            const SVECTOR& position) {
  if (status < 0) return std::nullopt;
  return PointOf(position);
}

// A captured point as the live queries store it, in halfwords.
[[nodiscard]] std::optional<Vec3> Halfwords(const std::optional<Vec3>& point) {
  if (!point) return std::nullopt;
  return Vec3{static_cast<std::int16_t>(point->x),
              static_cast<std::int16_t>(point->y),
              static_cast<std::int16_t>(point->z)};
}

// The posed actor 2, actor 1 with a weapon, actor 3 counting bones past its
// loaded table, actor 12 without a weapon slot and gimmick 4.
void AddSnapshotSkeletons(LiveSkeletonState& state) {
  AddPosedActor(state);
  TestModel& model = state.AddModel();
  TestModel& weapon_model = state.AddModel();
  state.AddActor(1, model);
  VS::Actors::WeaponModel& weapon = state.AddFirstWeapon(1, weapon_model);
  weapon.bone_world_matrices[1] = TranslationMatrix({10, 20, 80});
  weapon_model.bones[1].length = 40;
  state.AddActor(3, model).instance.bone_count =
      static_cast<std::uint8_t>(kTestBones + 2);
  state.AddActor(12, model);
  state.AddGimmick(4, model).matrices[1] = TranslationMatrix({10, 20, 230});
}

// Each comparison checks the snapshot against the live query for the same
// inputs and counts the snapshot answers that found a bone.
int CompareTagSearches(const actors::SkeletonSnapshot& snapshot, int actor_id) {
  int answered = 0;
  for (const BoneTagKind kind : kTagKinds) {
    for (const int tag :
         {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, actors::kRootSelector}) {
      CAPTURE(static_cast<int>(kind), tag);
      const auto live = Observe([&] {
        return LiveBone(actors::FindLiveActorBoneTag(actor_id, tag,
                                                     static_cast<int>(kind)));
      });
      const auto copy =
          Observe([&] { return snapshot.FindBoneTag(tag, kind); });
      CHECK(live.answer == copy.answer);
      CHECK(live.warnings == copy.warnings);
      answered += copy.answer.has_value() ? 1 : 0;
    }
  }
  return answered;
}

int CompareEndpoints(const actors::SkeletonSnapshot& snapshot, int actor_id,
                     actors::BoneEndpoint endpoint) {
  const int raw_endpoint = static_cast<int>(endpoint);
  int answered = 0;
  for (const int selector :
       {-1, 0, 1, 2, 3, 4, 5, actors::kRootSelector, 0x40, 0x41, 0x43}) {
    CAPTURE(raw_endpoint, selector);
    const auto live = Observe([&] {
      SVECTOR position{};
      return LivePoint(actors::LiveActorBoneEndpointPosition(
                           actor_id, selector, &position, raw_endpoint),
                       position);
    });
    const auto copy = Observe([&] {
      return Halfwords(snapshot.BoneEndpointPosition(selector, endpoint));
    });
    CHECK(live.answer == copy.answer);
    CHECK(live.warnings == copy.warnings);
    answered += copy.answer.has_value() ? 1 : 0;
  }
  return answered;
}

int CompareLowGroups(const actors::SkeletonSnapshot& snapshot, int actor_id,
                     actors::BoneEndpoint endpoint) {
  const int raw_endpoint = static_cast<int>(endpoint);
  int answered = 0;
  for (int limb = -1; limb <= 6; ++limb) {
    CAPTURE(raw_endpoint, limb);
    const auto live = Observe([&] {
      SVECTOR position{};
      return LivePoint(actors::LiveActorLowGroupBonePosition(
                           actor_id, limb, &position, raw_endpoint),
                       position);
    });
    const auto copy = Observe([&] {
      return Halfwords(snapshot.LowGroupBonePosition(limb, endpoint));
    });
    CHECK(live.answer == copy.answer);
    CHECK(live.warnings == copy.warnings);
    answered += copy.answer.has_value() ? 1 : 0;
  }
  return answered;
}
}  // namespace

TEST_CASE("Skeleton snapshots answer as the live queries did at capture",
          "[actors-animation-skeleton][actors][issue-57]") {
  LiveSkeletonState state;
  AddSnapshotSkeletons(state);
  const int actor_id = GENERATE(-1, 1, 2, 3, 4, 6, 12, 17);
  CAPTURE(actor_id);
  const auto captured = Observe(
      [actor_id] { return actors::SkeletonSnapshot::CaptureLive(actor_id); });
  CHECK(captured.warnings.empty());
  const actors::SkeletonSnapshot& snapshot = captured.answer;

  int answered = CompareTagSearches(snapshot, actor_id);
  for (const actors::BoneEndpoint endpoint : kEndpoints) {
    answered += CompareEndpoints(snapshot, actor_id, endpoint);
    answered += CompareLowGroups(snapshot, actor_id, endpoint);
  }
  const bool present = actor_id == 1 || actor_id == 2 || actor_id == 3 ||
                       actor_id == 4 || actor_id == 12;
  CHECK((answered > 0) == present);
}

TEST_CASE("Skeleton snapshots keep the pose they captured",
          "[actors-animation-skeleton][actors][issue-57]") {
  LiveSkeletonState state;
  VS::Actors::ActorRecord& actor = AddPosedActor(state);
  const auto snapshot = actors::SkeletonSnapshot::CaptureLive(2);
  // The live pose, bone lengths and bone camera move on and the actor leaves
  // its slot.
  actor.bone_matrices[1] = TranslationMatrix({0, 0, 0});
  actor.bone_matrices[2] = TranslationMatrix({0, 0, 0});
  state.models.back()->bones[2].length = 1;
  VS::Actors::boneMatrixScratch = TranslationMatrix({500, 500, 500});
  VS::Actors::actorRecords[2] = nullptr;
  VS::test_support::ChannelWarnings warnings{"actors"};

  CHECK(snapshot.BoneEndpointPosition(2, actors::BoneEndpoint::kBase) ==
        Vec3{100, 200, 300});
  CHECK(snapshot.BoneEndpointPosition(2, actors::BoneEndpoint::kTip) ==
        Vec3{36, 200, 300});
  CHECK(snapshot.FindBoneTag(7, BoneTagKind::kTag) == std::size_t{2});
  CHECK(snapshot.LowGroupBonePosition(0, actors::BoneEndpoint::kBase) ==
        Vec3{0, 0, 100});
  SVECTOR position{};
  CHECK(actors::LiveActorBonePosition(2, 2, &position, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live target, ground and anchor points read the actor's position",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.instance.position = {100, -50, 300, 9};
  actor.target_point_height = 40;
  actor.anchor_height = 0x100;
  actor.scale = 2 * kOne;
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR point{};
  CHECK(actors::LiveActorTaggedBonePosition(2, actors::kTargetPointSelector,
                                            &point, 0) == 0);
  CHECK(PointOf(point) == Vec3{100, -90, 300});
  CHECK(point.pad == 9);
  CHECK(actors::LiveActorTaggedBonePosition(2, actors::kGroundAnchorSelector,
                                            &point, 0) == 0);
  CHECK(PointOf(point) == Vec3{100, -50, 300});
  CHECK(actors::LiveActorTaggedBonePosition(2, actors::kAnchorHeightSelector,
                                            &point, 0) == 0);
  CHECK(PointOf(point) == Vec3{100, 462, 300});
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live gimmick target points and the ground anchor matrix",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.instance.position = {100, -50, 300, 9};
  VS::Field::GimmickInstance& gimmick = state.AddGimmick(4, model);
  gimmick.position_x = 5;
  gimmick.position_y = 6;
  gimmick.position_z = 7;
  gimmick.position_pad = 0x55;
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR point{};
  CHECK(actors::LiveActorTaggedBonePosition(4, actors::kTargetPointSelector,
                                            &point, 0) == 0);
  CHECK(PointOf(point) == Vec3{5, 6 - actors::kGimmickTargetHeight, 7});
  CHECK(point.pad == 0x55);

  actor.bone_matrices[0] = TranslationMatrix({110, 220, 330});
  model.bones[0].length = 12;
  MATRIX matrix{};
  int length = 0;
  CHECK(actors::LiveActorAnchorMatrix(2, actors::kGroundAnchorSelector, &matrix,
                                      &length) == 0);
  CHECK(TranslationOf(matrix) == Vec3{100, -50, 300});
  CHECK(length == 12);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live ground and anchor points refuse a gimmick and null outputs",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  state.AddActor(2, model);
  state.AddGimmick(4, model);
  VS::test_support::ChannelWarnings warnings{"actors"};

  SVECTOR point{};
  MATRIX matrix{};
  int length = 0;
  CHECK(actors::LiveActorTaggedBonePosition(4, actors::kGroundAnchorSelector,
                                            &point,
                                            0) == actors::kSkeletonNoOwner);
  CHECK(actors::LiveActorAnchorMatrix(4, actors::kGroundAnchorSelector, &matrix,
                                      &length) == actors::kSkeletonNoOwner);
  CHECK(actors::LiveActorTaggedBonePosition(2, 7, nullptr, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(actors::LiveActorBoneWorldMatrix(2, 0, nullptr, &length) ==
        actors::kSkeletonNoOwner);
  CHECK(actors::ProjectLiveActorTaggedBone(2, 7, nullptr, 0) ==
        actors::kSkeletonNoOwner);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("ActorTaggedBonePosition",
                    "the ground and anchor points need an actor"),
            Refused("ActorAnchorMatrix", "the ground anchor needs an actor"),
            Refused("ActorTaggedBonePosition", "no position output"),
            Refused("ActorBoneWorldMatrix", "no matrix or length output"),
            Refused("ProjectActorTaggedBone", "no screen output"),
        });
}

TEST_CASE("Live pitch measures from the actor's root bone",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  LiveSkeletonState state;
  TestModel& model = state.AddModel();
  VS::Actors::ActorRecord& actor = state.AddActor(2, model);
  actor.bone_matrices[0] = TranslationMatrix({10, 120, 30});
  actor.instance.reaction_state = 1;
  VS::test_support::ChannelWarnings warnings{"actors"};

  const SVECTOR target{300, 600, 400, 0};
  CHECK(actors::LiveActorPitchToPoint(&actor, &target) ==
        actors::PitchToPoint({}, {300, 600, 400}, 100));
  CHECK(actors::LiveActorPitchToPoint(&actor, nullptr) == 0);
  // An actor taking a reaction has no target point to project.
  SVECTOR screen{1, 2, 3, 4};
  CHECK(actors::ProjectLiveActorTaggedBone(2, actors::kTargetPointSelector,
                                           &screen,
                                           0) == actors::kSkeletonNoOwner);
  CHECK(PointOf(screen) == Vec3{1, 2, 3});
  CHECK(warnings.messages.empty());

  CHECK(actors::LiveActorPitchToPoint(nullptr, &target) == 0);
  CHECK(warnings.messages == std::vector<std::string>{Refused(
                                 "ActorPitchToPoint", "no actor record")});
}

TEST_CASE("Skeleton bindings retire the module entries they replace",
          "[actors-animation-skeleton][actors][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  const auto resolve = [&](unsigned address) {
    return VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                             address);
  };
  // The skeleton queries are typed C++ now; no BATTLE.PRG image or table
  // stores these addresses.
  constexpr std::array<unsigned, 18> kRetired{
      0x8009E228u, 0x8009FC60u, 0x8009FD38u, 0x800A1178u, 0x800A11D8u,
      0x800A1280u, 0x800A13ECu, 0x800A152Cu, 0x800A1648u, 0x800A1720u,
      0x800A17BCu, 0x800A190Cu, 0x800A1AF8u, 0x800A1B28u, 0x800A1B9Cu,
      0x800A1C10u, 0x800A1DE8u, 0x800A4828u};
  for (const auto address : kRetired) {
    INFO("address " << address);
    CHECK(resolve(address) == nullptr);
  }
  CHECK(resolve(0x800F3C58u) == static_cast<void*>(&VS::Actors::skeletonPose));
  CHECK(resolve(0x800F3C78u) ==
        static_cast<void*>(&VS::Actors::skeletonRootMatrix));
  CHECK(resolve(0x800F4588u) == static_cast<void*>(&VS::Actors::weaponModels));
  CHECK(resolve(0x800F49B8u) ==
        static_cast<void*>(&VS::Actors::boneMatrixScratch));
}
