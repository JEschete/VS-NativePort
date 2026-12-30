#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorGeometry.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/AnimationPose.hpp"
#include "Actors/AnimationPoseLive.hpp"
#include "Actors/ModelRendering.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Actors/ShpModel.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelWorkspace.hpp"
#include "Render/TexturePagesLive.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

using VS::Actors::BlendActorPose;
using VS::Actors::kMaxPoseBones;
using VS::Actors::kRootPoseKey;
using VS::Actors::PoseBlend;
using VS::Actors::PoseKeys;
using VS::Actors::PoseVector;
using VS::Actors::SkeletalPose;
using VS::Actors::TrackDecode;
using VS::Actors::TrackKind;

bool Same(const PoseVector& left, const PoseVector& right) {
  return left.x == right.x && left.y == right.y && left.z == right.z &&
         left.word == right.word;
}

namespace {
VS::Content::SeqBank LiveNativeBank() {
  VS::Content::SeqBank bank;
  bank.motion = {
      VS::Content::SeqUnread{std::vector<std::byte>(65536)},
      VS::Content::SeqTrack{.start = VS::Content::SeqStart::kVector,
                            .initial = {2, 4, 6},
                            .commands = {{.frames = 7, .axes = {2, 0, 0}}}},
      VS::Content::SeqTrack{.start = VS::Content::SeqStart::kVector,
                            .initial = {8, 0, 0},
                            .commands = {{.frames = 7, .axes = {2, 0, 0}}}},
      VS::Content::SeqEvents{
          {{0, 62, {}}, {2, 61, {}}, {7, 2, {}}, {8, 0, {}}}}};
  bank.clips = {{.length = 8,
                 .base = std::nullopt,
                 .events = 3,
                 .root = VS::Content::SeqOwn{1},
                 .travel = std::nullopt,
                 .rotations = {VS::Content::SeqOwn{2}},
                 .scales = std::nullopt}};
  bank.map = {0};
  return bank;
}

class LiveNativeWorld {
 public:
  static constexpr int kSlot = 2;
  struct Geometry {
    VS::Actors::ShpModel header{};
    VS::Actors::ShpBone bone{};
    std::array<std::uint16_t, 2> group{0, 1};
    VS::Core::Math::SVECTOR vertex{10, 22, 33, 0};
  } geometry;
  VS::Actors::ActorRecord actor{};

  explicit LiveNativeWorld(std::uint8_t slot = kSlot)
      : previous_(VS::Actors::actorRecords[slot]),
        resolved_(VS::Actors::lastResolvedSequenceIndex),
        shared_bank_(VS::Actors::sharedSequenceBankIndex),
        previous_active_(active) {
    VS::Content::ClearLiveActorAssetQueue();
    active = this;
    actor.instance.slot = slot;
    actor.instance.bone_count = 1;
    actor.instance.vertex_group_count = 1;
    actor.instance.is_frozen = -1;
    geometry.header.group_section = offsetof(Geometry, group);
    geometry.header.vertex_section = offsetof(Geometry, vertex);
    geometry.header.polygon_section = sizeof(Geometry);
    actor.instance.model = &geometry.header;
    actor.model_data_size = sizeof geometry;
    actor.frames_per_step = 1;
    VS::Actors::actorRecords[slot] = &actor;
  }
  ~LiveNativeWorld() {
    VS::Content::ClearLiveActorAssetQueue();
    for (const auto ticket : tickets_) {
      VS::Content::ForgetLiveActorAsset(ticket);
    }
    VS::Content::ResetLiveActorAssetResources();
    VS::Actors::actorRecords[actor.instance.slot] = previous_;
    VS::Actors::lastResolvedSequenceIndex = resolved_;
    VS::Actors::sharedSequenceBankIndex = shared_bank_;
    VS::Render::LiveTexturePages() = texture_pages_;
    active = previous_active_;
  }
  LiveNativeWorld(const LiveNativeWorld&) = delete;
  LiveNativeWorld& operator=(const LiveNativeWorld&) = delete;
  LiveNativeWorld(LiveNativeWorld&&) = delete;
  LiveNativeWorld& operator=(LiveNativeWorld&&) = delete;

  void Bind(std::shared_ptr<const VS::Content::SeqBank> bank) {
    REQUIRE(VS::Actors::BindLiveNativeSequence(
        actor.instance.slot, VS::Content::ActorSequenceKind::kBattle,
        std::move(bank)));
    REQUIRE(VS::Actors::PlayLiveActorAnimation(actor.instance.slot, 100, 0,
                                               0) == 0);
  }

  VS::Actors::NativeAnimationInstance& State() {
    auto* state = VS::Actors::LiveNativeAnimation(actor);
    REQUIRE(state != nullptr);
    if (state == nullptr) throw std::logic_error("native animation missing");
    return *state;
  }

  void UseNativeBody() {
    auto definition = std::make_shared<VS::Content::ShpModelDocument>();
    definition->shp.bones.resize(1);
    definition->shp.groups = {{.bone = 0, .end = 1}};
    definition->shp.vertices = {{10, 22, 33}};
    REQUIRE(VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition));
    actor.instance.model = nullptr;
    actor.model_data_size = 0;
  }

  std::int16_t VertexX() const {
    const auto* native = VS::Actors::LiveActorGeometry(actor);
    return native ? native->vertices.front().x : geometry.vertex.vx;
  }

  VS::Content::ActorAssetOwner Owner() const {
    return {0x19900U + actor.instance.slot};
  }

  VS::Content::ActorAssetTicket Submit(VS::Content::ActorAssetRequest request) {
    REQUIRE(active == this);
    request.target_slot = static_cast<std::int8_t>(actor.instance.slot);
    if (request.kind == 0) {
      request.kind =
          static_cast<std::uint8_t>(VS::Content::ActorAssetKind::kSequenceLoad);
    }
    const auto ticket =
        VS::Content::SubmitLiveActorAsset(request, Owner(), &Memory);
    REQUIRE(ticket.has_value());
    if (!ticket) throw std::logic_error("native sequence submission refused");
    tickets_.push_back(*ticket);
    return *ticket;
  }

 private:
  static VS::Content::AssetAddress Memory(VS::Content::ActorAssetOwner owner,
                                          VS::Content::ActorRecordTable table,
                                          int slot) {
    if (active == nullptr || owner != active->Owner() ||
        table != VS::Content::ActorRecordTable::kActor ||
        slot != active->actor.instance.slot) {
      return VS::Content::AssetAddress::kNone;
    }
    // The existing record-memory resolver returns an address, not an identity.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<VS::Content::AssetAddress>(
        reinterpret_cast<std::uintptr_t>(&active->actor));
  }
  inline static LiveNativeWorld* active = nullptr;
  VS::Actors::ActorRecord* previous_;
  char resolved_;
  std::uint8_t shared_bank_;
  VS::Render::TexturePageTable texture_pages_ = VS::Render::LiveTexturePages();
  LiveNativeWorld* previous_active_;
  std::vector<VS::Content::ActorAssetTicket> tickets_;
};

std::shared_ptr<const VS::Content::SeqFile> LiveNativeFile() {
  return std::make_shared<const VS::Content::SeqFile>(
      VS::Content::SeqFile{.bones = 1, .bank = LiveNativeBank()});
}

void QueueNativeMaterial(std::shared_ptr<const VS::Content::SeqFile> file) {
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .native_sequence = std::move(file),
               .sub_kind = 3}) == 0);
}

std::shared_ptr<const VS::Content::AnimationSetDocument> LiveNativeSharedSet(
    std::size_t entries = 20) {
  auto definition = std::make_shared<VS::Content::AnimationSetDocument>();
  for (std::size_t index = 0; index < entries; ++index) {
    const auto model = index + 1 == entries
                           ? std::uint16_t{0}
                           : static_cast<std::uint16_t>(0x100 + index);
    definition->entries.push_back(
        {.source_selector = model,
         .source_texture_row = std::nullopt,
         .actor_models = {{.model_id = std::format("model.test.{:x}", model),
                           .legacy_model_id = model}},
         .skeleton = VS::Content::AnimationSkeleton{std::nullopt},
         .animation = {.bones = 1, .bank = LiveNativeBank()}});
  }
  return definition;
}

void QueueNativeSharedSet(
    std::shared_ptr<const VS::Content::AnimationSetDocument> definition,
    std::int8_t bank = 1) {
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .target_slot = bank,
               .native_animation_set = std::move(definition),
               .sub_kind = 1}) == 0);
}
}  // namespace

TEST_CASE("Native shared sets stage and play entries beyond the ESQ table",
          "[native-shared-set][native-sequence-live][esq]") {
  LiveNativeWorld world;
  world.UseNativeBody();
  VS::Actors::sharedSequenceBankIndex = 0;
  const auto definition = LiveNativeSharedSet();
  QueueNativeSharedSet(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  CHECK(world.State().pose.bank.get() ==
        &definition->entries.at(19).animation.bank);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 4);
  const auto source = VS::Content::AnimationSetSourceFileOf(*definition);
  REQUIRE(source.has_value());
  if (source) CHECK_FALSE(VS::Content::EncodeEsqFile(*source, {}).has_value());
}

TEST_CASE("Shared native actors own independent playback cursors",
          "[native-shared-set][native-sequence-live][esq]") {
  LiveNativeWorld source;
  LiveNativeWorld target(3);
  source.UseNativeBody();
  target.UseNativeBody();
  VS::Actors::sharedSequenceBankIndex = 0;
  QueueNativeSharedSet(LiveNativeSharedSet(1));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  REQUIRE(VS::Actors::PlayLiveActorAnimation(3, 220, 0, 0) == 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  CHECK(source.State().pose.bank == target.State().pose.bank);
  CHECK(source.actor.pose.bone_keys[kRootPoseKey].vx == 4);
  CHECK(target.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  CHECK(source.State().pose.tracks.rotations[kRootPoseKey].command == 1);
  CHECK(target.State().pose.tracks.rotations[kRootPoseKey].command == 0);
}

TEST_CASE("Shared native retirement releases selected and blended snapshots",
          "[native-shared-set][native-sequence-live][esq]") {
  LiveNativeWorld world;
  world.UseNativeBody();
  VS::Actors::sharedSequenceBankIndex = 0;
  auto definition = LiveNativeSharedSet(1);
  const std::weak_ptr<const VS::Content::AnimationSetDocument> retained =
      definition;
  QueueNativeSharedSet(std::move(definition));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  VS::Actors::CopyLiveActorPose(world.actor, world.actor.blend_pose,
                                world.actor.pose);
  REQUIRE(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  CHECK_FALSE(world.State().pose.bank);
  CHECK_FALSE(world.State().blend_pose.bank);
  CHECK_FALSE(world.State().shared_banks[0]);
  CHECK(retained.expired());
  CHECK_FALSE(VS::Actors::LookupLiveActorAnimation(world.actor, 220).has_entry);
}

TEST_CASE("Clearing a staged native shared set does not publish it",
          "[native-shared-set][native-sequence-live][esq]") {
  LiveNativeWorld world;
  auto definition = LiveNativeSharedSet(1);
  const std::weak_ptr<const VS::Content::AnimationSetDocument> retained =
      definition;
  QueueNativeSharedSet(std::move(definition));
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK_FALSE(retained.expired());
  VS::Content::ClearLiveActorAssetQueue();
  CHECK(retained.expired());
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
}

TEST_CASE("Native shared sets reenter after cancellation and retirement",
          "[native-shared-set][native-sequence-live][shared-set-lifecycle]") {
  LiveNativeWorld world;
  world.UseNativeBody();
  VS::Actors::sharedSequenceBankIndex = 0;
  const auto definition = LiveNativeSharedSet(1);
  QueueNativeSharedSet(definition);
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::ClearLiveActorAssetQueue());
  for (int entry = 0; entry < 2; ++entry) {
    QueueNativeSharedSet(definition);
    VS::Content::UpdateLiveActorAssetQueue();
    VS::Content::UpdateLiveActorAssetQueue();
    REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                               0) == 0);
    VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
    VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
    CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 4);
    REQUIRE(VS::Actors::UnloadLiveSharedSequence(1) == 0);
    CHECK_FALSE(world.State().pose.bank);
  }
}

namespace {
void DisplaceSharedActor(LiveNativeWorld& world) {
  world.UseNativeBody();
  VS::Actors::sharedSequenceBankIndex = 0;
  auto definition = std::make_shared<VS::Content::AnimationSetDocument>(
      *LiveNativeSharedSet(1));
  definition->entries[0].animation.bank.motion[3] =
      VS::Content::SeqEvents{{{0, 36, {2, 0}}, {6, 36, {2, 0}}, {8, 0, {}}}};
  QueueNativeSharedSet(std::move(definition));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  world.actor.pose.frame = 6;
  VS::Actors::RunLiveAnimationEvents(world.actor, world.actor.pose, 0);
  REQUIRE(world.VertexX() == 12);
}

enum class SharedEffectFinish { kCancel, kActorChanged, kPublish };

struct LiveSharedEffectWorld {
  LiveSharedEffectWorld() = default;
  LiveSharedEffectWorld(const LiveSharedEffectWorld&) = delete;
  LiveSharedEffectWorld& operator=(const LiveSharedEffectWorld&) = delete;
  LiveSharedEffectWorld(LiveSharedEffectWorld&&) = delete;
  LiveSharedEffectWorld& operator=(LiveSharedEffectWorld&&) = delete;
  std::vector<std::byte> arena = std::vector<std::byte>(65536);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  LiveNativeWorld world;

  ~LiveSharedEffectWorld() { VS::Content::ClearLiveActorAssetQueue(); }

  void Stage() {
    world.UseNativeBody();
    VS::Render::LiveTexturePages()[25] = {};
    REQUIRE(VS::Content::QueueLiveActorAsset(
                {.kind = static_cast<std::uint8_t>(
                     VS::Content::ActorAssetKind::kSequenceLoad),
                 .target_slot = 1,
                 .model_id = 1,
                 .native_animation_set = LiveNativeSharedSet(1),
                 .sub_kind = 2,
                 .texture_slot = 25}) == 0);
    VS::Content::UpdateLiveActorAssetQueue();
    VS::Content::UpdateLiveActorAssetQueue();
  }

  void Retire() { CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0); }
};
}  // namespace

TEST_CASE("Live shared effect reads clean up cancellation and changed actors",
          "[native-shared-effects-live][native-shared-set]") {
  const auto finish =
      GENERATE(SharedEffectFinish::kCancel, SharedEffectFinish::kActorChanged,
               SharedEffectFinish::kPublish);
  LiveSharedEffectWorld fixture;
  fixture.Stage();
  if (finish == SharedEffectFinish::kCancel) {
    CHECK(VS::Content::ClearLiveActorAssetQueue());
  } else {
    if (finish == SharedEffectFinish::kActorChanged) {
      fixture.world.actor.instance.bone_count = 2;
    }
    VS::Content::UpdateLiveActorAssetQueue();
  }
  CHECK((VS::Actors::LiveNativeAnimation(fixture.world.actor) != nullptr) ==
        (finish == SharedEffectFinish::kPublish));
  if (finish == SharedEffectFinish::kPublish) {
    fixture.Retire();
  }
}

TEST_CASE("Native shared retirement preserves displaced vertices on refusal",
          "[native-shared-set][native-sequence-live][shared-set-lifecycle]") {
  LiveNativeWorld world;
  DisplaceSharedActor(world);
  const auto selected = world.State().pose.bank;
  world.State().pose.clip = 99;
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) < 0);
  CHECK(world.VertexX() == 12);
  CHECK(world.State().pose.bank == selected);
  world.State().pose.clip = 0;
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  CHECK(world.VertexX() == 10);
  CHECK_FALSE(world.State().pose.bank);
}

TEST_CASE("Native shared retirement unwinds the bound bank after reselection",
          "[native-shared-set][native-sequence-live][shared-set-lifecycle]") {
  LiveNativeWorld world;
  DisplaceSharedActor(world);
  VS::Actors::sharedSequenceBankIndex = 1;
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  CHECK(world.VertexX() == 10);
  CHECK_FALSE(world.State().pose.bank);
}

TEST_CASE("Native shared retirement keeps actors posed from another bank",
          "[native-shared-set][native-sequence-live][shared-set-lifecycle]") {
  LiveNativeWorld world;
  LiveNativeWorld other(3);
  other.UseNativeBody();
  DisplaceSharedActor(world);
  VS::Actors::sharedSequenceBankIndex = 1;
  QueueNativeSharedSet(LiveNativeSharedSet(1), 2);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(3, 220, 0, 0) == 0);
  const auto other_bank = other.State().pose.bank;
  REQUIRE(other_bank);
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  CHECK(world.VertexX() == 10);
  CHECK(other.State().pose.bank == other_bank);
  CHECK(other.State().shared_banks[1]);
}

TEST_CASE("Native material banks stage and play without a work buffer",
          "[sequence][native-material-sequence][asset-ownership]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  auto file = LiveNativeFile();
  const std::weak_ptr<const VS::Content::SeqFile> retained = file;
  QueueNativeMaterial(std::move(file));
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK_FALSE(VS::Actors::LiveNativeMaterialSequence());
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 202, 0,
                                             0) == 0);
  CHECK(world.State().pose.bank == VS::Actors::LiveNativeMaterialSequence());
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  CHECK_FALSE(retained.expired());
  VS::Content::ResetLiveActorAssetResources();
  CHECK_FALSE(VS::Actors::LiveNativeMaterialSequence());
  CHECK(retained.expired());
}

TEST_CASE("Material replacement preserves the bound native pose snapshot",
          "[sequence][native-material-sequence]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  const auto original = LiveNativeFile();
  QueueNativeMaterial(original);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 202, 0,
                                             0) == 0);
  auto replacement = std::make_shared<VS::Content::SeqFile>(*original);
  replacement->bank.motion[1] =
      VS::Content::SeqTrack{.start = VS::Content::SeqStart::kVector,
                            .initial = {42, 4, 6},
                            .commands = {{.frames = 7, .axes = {2, 0, 0}}}};
  QueueNativeMaterial(replacement);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(world.State().pose.bank.get() == &original->bank);
  CHECK(VS::Actors::LookupLiveActorAnimation(world.actor, 202)
            .native_bank.get() == &replacement->bank);
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 202, 0,
                                             0) == 0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 42);
}

TEST_CASE(
    "Material refusal and queue clearing retain the published native bank",
    "[sequence][native-material-sequence][asset-ownership]") {
  LiveNativeWorld world;
  const auto original = LiveNativeFile();
  QueueNativeMaterial(original);
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::UpdateLiveActorAssetQueue();
  auto invalid = std::make_shared<VS::Content::SeqFile>(*original);
  invalid->bank.clips[0].root = VS::Content::SeqOwn{99};
  QueueNativeMaterial(std::move(invalid));
  CHECK(VS::Content::UpdateLiveActorAssetQueue() == -1);
  CHECK(VS::Actors::LiveNativeMaterialSequence().get() == &original->bank);
  auto pending = LiveNativeFile();
  const std::weak_ptr<const VS::Content::SeqFile> retained = pending;
  QueueNativeMaterial(std::move(pending));
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Content::ClearLiveActorAssetQueue();
  CHECK(retained.expired());
  CHECK(VS::Actors::LiveNativeMaterialSequence().get() == &original->bank);
}

TEST_CASE(
    "Native sequence requests retain definitions through cold publication",
    "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  auto file = LiveNativeFile();
  const std::weak_ptr<const VS::Content::SeqFile> retained = file;
  const auto ticket = world.Submit({.model_id = 1, .native_sequence = file});
  file.reset();
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  CHECK_FALSE(retained.expired());
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 100, 0,
                                             0) == 0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(retained.expired());
}

TEST_CASE("Native sequence requests select actor bank roles",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  const int role = GENERATE(0, 1, 255, 4, 5);
  const bool special = role == 4 || role == 5;
  const auto file = LiveNativeFile();
  const auto ticket =
      world.Submit({.kind = static_cast<std::uint8_t>(
                        special ? VS::Content::ActorAssetKind::kSequenceLoad
                                : VS::Content::ActorAssetKind::kSequenceParse),
                    .model_id = static_cast<std::int16_t>(special ? 1 : role),
                    .native_sequence = file,
                    .sub_kind = static_cast<std::uint8_t>(special ? role : 0)});
  VS::Content::UpdateLiveActorAssetQueue();
  if (special) {
    CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
          VS::Content::ActorAssetOutcome::kPending);
    VS::Content::UpdateLiveActorAssetQueue();
  }
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  const auto kind = special       ? VS::Content::ActorSequenceKind::kSpecial
                    : role == 0   ? VS::Content::ActorSequenceKind::kCommon
                    : role == 255 ? VS::Content::ActorSequenceKind::kEmbedded
                                  : VS::Content::ActorSequenceKind::kBattle;
  CHECK(world.State().banks[static_cast<std::size_t>(kind)].get() ==
        &file->bank);
}

TEST_CASE("Native sequence resident loads share definitions not playback",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld source;
  const auto file = LiveNativeFile();
  source.Bind(std::shared_ptr<const VS::Content::SeqBank>(file, &file->bank));
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  LiveNativeWorld target(3);
  const auto ticket = target.Submit({.model_id = 1, .native_sequence = file});
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  REQUIRE(VS::Actors::PlayLiveActorAnimation(3, 100, 0, 0) == 0);
  CHECK(source.State().pose.bank == target.State().pose.bank);
  CHECK(source.State().pose.tracks.rotations[kRootPoseKey].command == 1);
  CHECK(target.State().pose.tracks.rotations[kRootPoseKey].command == 0);
}

TEST_CASE("Native sequence cancellation abandons ownership and resets staging",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  const bool started = GENERATE(false, true);
  auto file = LiveNativeFile();
  const std::weak_ptr<const VS::Content::SeqFile> retained = file;
  const auto ticket = world.Submit({.model_id = 1, .native_sequence = file});
  file.reset();
  if (started) VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Content::CancelLiveActorAssetRequests(world.Owner()));
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kCancelled);
  CHECK(retained.expired());
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
  const auto next_file = LiveNativeFile();
  const auto next = world.Submit({.model_id = 1, .native_sequence = next_file});
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(next).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(next).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
}

TEST_CASE("Native sequence refusal preserves the previously bound bank",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  const auto original =
      std::make_shared<const VS::Content::SeqBank>(LiveNativeBank());
  world.Bind(original);
  const int fault = GENERATE(0, 1, 2, 4);
  auto file = std::make_shared<VS::Content::SeqFile>(
      VS::Content::SeqFile{.bones = 1, .bank = LiveNativeBank()});
  VS::Content::ActorAssetRequest request{.model_id = 1,
                                         .native_sequence = file};
  if (fault == 0) file->bank.clips[0].root = VS::Content::SeqOwn{99};
  if (fault == 1) file->bones = 2;
  if (fault == 2) {
    request.data =
        VS::Content::AdvanceAddress(VS::Content::AssetAddress::kNone, 1);
  }
  if (fault == 4) request.model_id = 256;
  const auto ticket = world.Submit(request);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(world.State().pose.bank == original);
  CHECK(world.State().banks[static_cast<std::size_t>(
            VS::Content::ActorSequenceKind::kBattle)] == original);
}

TEST_CASE("Native actor banks cannot replace shared sequence banks",
          "[sequence][native-sequence-queue]") {
  LiveNativeWorld world;
  const auto sub_kind = GENERATE(1U, 2U);
  const auto file = LiveNativeFile();
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceParse),
               .target_slot = LiveNativeWorld::kSlot,
               .native_sequence = file,
               .sub_kind = static_cast<std::uint8_t>(sub_kind)}) == 0);
  CHECK(VS::Content::UpdateLiveActorAssetQueue() == -1);
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
}

TEST_CASE("Native mismatched battle banks preserve the deliberate skip",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  const auto original =
      std::make_shared<const VS::Content::SeqBank>(LiveNativeBank());
  world.Bind(original);
  auto file = std::make_shared<VS::Content::SeqFile>(
      VS::Content::SeqFile{.bones = 2, .bank = LiveNativeBank()});
  file->bank.clips[0].rotations.push_back(VS::Content::SeqOwn{2});
  const auto ticket =
      world.Submit({.kind = static_cast<std::uint8_t>(
                        VS::Content::ActorAssetKind::kSequenceParse),
                    .model_id = 1,
                    .native_sequence = file});
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  CHECK(world.State().banks[static_cast<std::size_t>(
            VS::Content::ActorSequenceKind::kBattle)] == original);
  CHECK(world.State().pose.bank == original);
}

TEST_CASE("Native Ashley battle loads retain the material-work follow-up",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world(0);
  const auto file = LiveNativeFile();
  const auto ticket = world.Submit({.model_id = 2, .native_sequence = file});
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kPending);
  const auto& followup = VS::Content::legacyActorAssetRequests[1];
  CHECK(followup.asset_kind ==
        static_cast<std::uint8_t>(VS::Content::ActorAssetKind::kSequenceLoad));
  CHECK(followup.sub_kind == 3);
  CHECK(followup.material == 2);
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
}

TEST_CASE("Native sequence staging refuses a replaced owner record",
          "[sequence][native-sequence-queue][asset-ownership]") {
  LiveNativeWorld world;
  const auto file = LiveNativeFile();
  const auto ticket = world.Submit({.model_id = 1, .native_sequence = file});
  VS::Content::UpdateLiveActorAssetQueue();
  VS::Actors::ActorRecord replacement{};
  replacement.instance.slot = LiveNativeWorld::kSlot;
  replacement.instance.bone_count = 1;
  VS::Actors::actorRecords[LiveNativeWorld::kSlot] = &replacement;
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::LiveNativeAnimation(replacement) == nullptr);
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
}

TEST_CASE("Live native banks play beyond legacy motion offsets",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  CHECK(world.actor.fast_animation != 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 4);
  CHECK(world.actor.pose.bone_keys[0].vx == 10);
  CHECK(world.State().pose.tracks.rotations[kRootPoseKey].command == 1);
}

TEST_CASE("Live native battle-window searches restore owned event cursors",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  const auto cursor = world.State().pose.events;
  CHECK(VS::Actors::LiveAnimationBattleWindowFrame(LiveNativeWorld::kSlot) ==
        7);
  CHECK(world.State().pose.events == cursor);
  CHECK(world.actor.pose.next_event_frame == 0);
}

TEST_CASE("Live native full pose copies keep independent track cursors",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  VS::Actors::CopyLiveActorPose(world.actor, world.actor.blend_pose,
                                world.actor.pose);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  CHECK(world.State().blend_pose.bank == world.State().pose.bank);
  CHECK(world.State().blend_pose.tracks.rotations[kRootPoseKey].command == 0);
  CHECK(world.State().pose.tracks.rotations[kRootPoseKey].command == 1);
  VS::Actors::BlendLiveActorPose(world.actor.blend_pose, world.actor.pose, 1, 4,
                                 4, &world.actor);
  CHECK(world.State().blend_pose.tracks.rotations[kRootPoseKey].command == 1);
  CHECK(world.State().blend_pose.events == world.State().pose.events);
}

TEST_CASE("Live native banks refuse invalid replacements transactionally",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  const auto original =
      std::make_shared<const VS::Content::SeqBank>(LiveNativeBank());
  world.Bind(original);
  auto invalid = LiveNativeBank();
  invalid.clips[0].root = VS::Content::SeqOwn{99};
  CHECK_FALSE(VS::Actors::BindLiveNativeSequence(
      LiveNativeWorld::kSlot, VS::Content::ActorSequenceKind::kBattle,
      std::make_shared<const VS::Content::SeqBank>(std::move(invalid))));
  CHECK(world.State().pose.bank == original);
  CHECK(VS::Actors::LookupLiveActorAnimation(world.actor, 100).native_bank ==
        original);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
}

namespace {
using Key = std::array<std::int16_t, 3>;

// One bone. Clip 0 restarts at frame 4 and travels; clip 1 starts from clip
// 0's initial keys, plays their second commands and holds its last frame.
VS::Content::SeqBank TimingBank() {
  using VS::Content::SeqStart;
  using VS::Content::SeqTrack;
  VS::Content::SeqBank bank;
  bank.motion = {SeqTrack{.start = SeqStart::kVector,
                          .initial = {0, 0, 0},
                          .commands = {{.frames = 4, .axes = {8, 0, 0}},
                                       {.frames = 6, .axes = {0, 6, 0}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {100, 0, 0},
                          .commands = {{.frames = 4, .axes = {16, 0, 0}},
                                       {.frames = 6, .axes = {0, 0, 32}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {40, 0, 0},
                          .commands = {{.frames = 4, .axes = {4, 0, 0}}}},
                 VS::Content::SeqEvents{{{4, 1, {}}, {4, 0, {}}}},
                 VS::Content::SeqEvents{{{6, 0, {}}}}};
  bank.clips = {{.length = 4,
                 .base = std::nullopt,
                 .events = 3,
                 .root = VS::Content::SeqOwn{0},
                 .travel = 2,
                 .rotations = {VS::Content::SeqOwn{1}},
                 .scales = std::nullopt},
                {.length = 6,
                 .base = 0,
                 .events = 4,
                 .root = VS::Content::SeqEntry{0, 1},
                 .travel = std::nullopt,
                 .rotations = {VS::Content::SeqEntry{1, 1}},
                 .scales = std::nullopt}};
  bank.map = {0, 1};
  return bank;
}

// The state after one production tick: the playing pose, the shown (blend)
// pose, the position and the root offset the skeleton is placed from.
struct TimingTick {
  int frame;
  Key pose_root;
  Key pose_bone;
  Key shown_root;
  Key shown_bone;
  std::int16_t position_x;
  Key root_offset;
  bool reached_end;
};

Key KeyOf(const VS::Core::Math::SVECTOR& key) {
  return {key.vx, key.vy, key.vz};
}

class TimingWorld {
 public:
  TimingWorld() {
    auto& instance = world.actor.instance;
    instance.scale_x = VS::Actors::kUnitActorScale;
    instance.scale_y = VS::Actors::kUnitActorScale;
    instance.scale_z = VS::Actors::kUnitActorScale;
    world.actor.scale = VS::Actors::kUnitActorScale;
    world.actor.head_track_target =
        static_cast<std::int8_t>(VS::Actors::kNoHeadTrack);
    world.Bind(std::make_shared<const VS::Content::SeqBank>(TimingBank()));
  }
  ~TimingWorld() { *VS::Render::ModelWorkspace() = workspace_; }
  TimingWorld(const TimingWorld&) = delete;
  TimingWorld& operator=(const TimingWorld&) = delete;
  TimingWorld(TimingWorld&&) = delete;
  TimingWorld& operator=(TimingWorld&&) = delete;

  void Tick(int tick, const TimingTick& expected) {
    VS::Actors::UpdateLiveActorAnimationBlend(&world.actor);
    const auto& actor = world.actor;
    INFO("tick " << tick);
    CHECK(actor.pose.frame == expected.frame);
    CHECK(KeyOf(actor.pose.bone_keys[kRootPoseKey]) == expected.pose_root);
    CHECK(KeyOf(actor.pose.bone_keys[0]) == expected.pose_bone);
    CHECK(KeyOf(actor.blend_pose.bone_keys[kRootPoseKey]) ==
          expected.shown_root);
    CHECK(KeyOf(actor.blend_pose.bone_keys[0]) == expected.shown_bone);
    CHECK(actor.instance.position.vx == expected.position_x);
    CHECK(KeyOf(VS::Render::ModelWorkspace()->root_offset) ==
          expected.root_offset);
    CHECK((actor.pose.reached_end != 0) == expected.reached_end);
  }

  LiveNativeWorld world;

 private:
  VS::Render::ModelScratchpad workspace_ = *VS::Render::ModelWorkspace();
};
}  // namespace

TEST_CASE("Live native loops restart at their last frame with root travel",
          "[sequence][native-sequence][native-sequence-live][seq-timing]") {
  TimingWorld timing;
  // Frame 1 applies nothing; frames 2-4 add one root, bone and travel step
  // each (travel 44, 48 and 52 move 11, 12 and 13); at frame 4 event 1
  // restarts the keys and travel at frame 1, so frame 4's step never shows.
  const auto ticks = std::to_array<TimingTick>({
      {1, {0, 0, 0}, {100, 0, 0}, {0, 0, 0}, {100, 0, 0}, 0, {0, 0, 0}, false},
      {2,
       {8, 0, 0},
       {116, 0, 0},
       {8, 0, 0},
       {116, 0, 0},
       11,
       {15, 0, 0},
       false},
      {3,
       {16, 0, 0},
       {132, 0, 0},
       {16, 0, 0},
       {132, 0, 0},
       23,
       {31, 0, 0},
       false},
      {4,
       {24, 0, 0},
       {148, 0, 0},
       {24, 0, 0},
       {148, 0, 0},
       36,
       {48, 0, 0},
       false},
      {1, {0, 0, 0}, {100, 0, 0}, {0, 0, 0}, {100, 0, 0}, 36, {36, 0, 0}, true},
      {2,
       {8, 0, 0},
       {116, 0, 0},
       {8, 0, 0},
       {116, 0, 0},
       47,
       {51, 0, 0},
       false},
      {3,
       {16, 0, 0},
       {132, 0, 0},
       {16, 0, 0},
       {132, 0, 0},
       59,
       {67, 0, 0},
       false},
      {4,
       {24, 0, 0},
       {148, 0, 0},
       {24, 0, 0},
       {148, 0, 0},
       72,
       {84, 0, 0},
       false},
      {1, {0, 0, 0}, {100, 0, 0}, {0, 0, 0}, {100, 0, 0}, 72, {72, 0, 0}, true},
  });
  for (std::size_t tick = 0; tick < ticks.size(); ++tick) {
    timing.Tick(static_cast<int>(tick + 1), ticks[tick]);
  }
}

TEST_CASE("A looping shared pose keeps its own bank after a scene switch",
          "[native-sequence-live][shared-set-lifecycle][seq-timing]") {
  TimingWorld timing;
  auto& world = timing.world;
  const auto bank = std::make_shared<const VS::Content::SeqBank>(TimingBank());
  world.State().shared_banks[1] = bank;
  VS::Actors::sharedSequenceBankIndex = 1;
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  VS::Actors::sharedSequenceBankIndex = 2;
  for (int tick = 0; tick < 6; ++tick) {
    VS::Actors::UpdateLiveActorAnimationBlend(&world.actor);
  }
  CHECK(world.State().pose.bank == bank);
  CHECK(world.State().pose.events.has_value());
  CHECK(world.actor.pose.next_event_frame == 4);
  CHECK(world.actor.pose.frame == 2);
  CHECK(world.actor.pose.bone_keys[0].vx == 116);
}

TEST_CASE("Live native transitions blend an interrupted pose into a based clip",
          "[sequence][native-sequence][native-sequence-live][seq-timing]") {
  TimingWorld timing;
  for (int tick = 0; tick < 3; ++tick) {
    VS::Actors::UpdateLiveActorAnimationBlend(&timing.world.actor);
  }
  REQUIRE(timing.world.actor.pose.frame == 3);
  REQUIRE(timing.world.actor.instance.position.vx == 23);
  // Clip 1 restarts from clip 0's initial keys, not the interrupted pose,
  // and the shown pose blends from root 16, bone 132 over four ticks: a
  // quarter (16 - 4, 132 - 8), halfway averages, then three quarters
  // (6 + (-6 * 3072 >> 12), 3 + (9 * 3072 >> 12), ...).
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 101, 0,
                                             4) == 0);
  CHECK(timing.world.actor.blend_frame == 1);
  CHECK(timing.world.actor.blend_frames == 4);
  CHECK(timing.world.actor.animation_length == 6);
  const auto ticks = std::to_array<TimingTick>({
      {1,
       {0, 0, 0},
       {100, 0, 0},
       {12, 0, 0},
       {124, 0, 0},
       23,
       {29, 0, 0},
       false},
      {2,
       {0, 6, 0},
       {100, 0, 32},
       {6, 3, 0},
       {112, 0, 16},
       23,
       {26, 1, 0},
       false},
      {3,
       {0, 12, 0},
       {100, 0, 64},
       {1, 9, 0},
       {103, 0, 52},
       23,
       {23, 4, 0},
       false},
      {4,
       {0, 18, 0},
       {100, 0, 96},
       {0, 18, 0},
       {100, 0, 96},
       23,
       {23, 9, 0},
       false},
      {5,
       {0, 24, 0},
       {100, 0, 128},
       {0, 24, 0},
       {100, 0, 128},
       23,
       {23, 12, 0},
       false},
      {6,
       {0, 30, 0},
       {100, 0, 160},
       {0, 30, 0},
       {100, 0, 160},
       23,
       {23, 15, 0},
       false},
      // Event 0 ends the script and the clip holds its last frame.
      {6,
       {0, 30, 0},
       {100, 0, 160},
       {0, 30, 0},
       {100, 0, 160},
       23,
       {23, 15, 0},
       true},
      {6,
       {0, 30, 0},
       {100, 0, 160},
       {0, 30, 0},
       {100, 0, 160},
       23,
       {23, 15, 0},
       true},
  });
  for (std::size_t tick = 0; tick < ticks.size(); ++tick) {
    timing.Tick(static_cast<int>(tick + 4), ticks[tick]);
  }
  CHECK(timing.world.actor.pose.holding_last_frame != 0);
  CHECK(timing.world.actor.blend_frame == 0);
}

TEST_CASE("Native special animation maps are not narrowed to a byte count",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  auto bank = LiveNativeBank();
  bank.map.resize(329);
  bank.map[328] = 0;
  world.actor.sequence_model_id = 100;
  REQUIRE(VS::Actors::BindLiveNativeSequence(
      LiveNativeWorld::kSlot, VS::Content::ActorSequenceKind::kSpecial,
      std::make_shared<const VS::Content::SeqBank>(std::move(bank))));
  CHECK(VS::Actors::LookupLiveActorAnimation(world.actor, 254).has_entry);
  CHECK(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 254, 0, 0) ==
        0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
}

TEST_CASE("Live native unavailable mappings refuse selection without fallback",
          "[sequence][native-sequence][native-sequence-live][esq]") {
  LiveNativeWorld world;
  auto bank = LiveNativeBank();
  bank.map.emplace_back(VS::Content::SeqUnavailable{.source_clip = 1});
  const auto definition =
      std::make_shared<const VS::Content::SeqBank>(std::move(bank));
  world.Bind(definition);
  const auto refused = VS::Actors::LookupLiveActorAnimation(world.actor, 101);
  CHECK_FALSE(refused.has_entry);
  CHECK(refused.length == 0);
  CHECK(refused.native_bank == definition);
  CHECK(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 101, 0, 0) ==
        -1);
  CHECK(world.State().pose.bank == definition);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  CHECK(VS::Actors::LookupLiveActorAnimation(world.actor, 100).has_entry);
}

TEST_CASE("Native pose snapshots outlive replacement and release on reset",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  const std::weak_ptr<const VS::Content::SeqBank> previous =
      world.State().pose.bank;
  VS::Actors::CopyLiveActorPose(world.actor, world.actor.blend_pose,
                                world.actor.pose);
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  CHECK_FALSE(previous.expired());
  VS::Actors::CopyLiveActorPose(world.actor, world.actor.blend_pose,
                                world.actor.pose);
  CHECK(previous.expired());
  const std::weak_ptr<const VS::Content::SeqBank> current =
      world.State().pose.bank;
  auto saved = world.State().pose.events;
  VS::Content::ResetLiveActorAssetResources();
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
  CHECK_FALSE(current.expired());
  saved.reset();
  CHECK(current.expired());
}

TEST_CASE("Native event unwind uses the old bound bank after replacement",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  const bool native_body = GENERATE(false, true);
  if (native_body) world.UseNativeBody();
  auto bank = LiveNativeBank();
  bank.motion[3] =
      VS::Content::SeqEvents{{{0, 36, {2, 0}}, {6, 36, {2, 0}}, {8, 0, {}}}};
  world.Bind(std::make_shared<const VS::Content::SeqBank>(std::move(bank)));
  world.actor.pose.frame = 6;
  VS::Actors::RunLiveAnimationEvents(world.actor, world.actor.pose, 0);
  CHECK(world.VertexX() == 12);
  if (native_body) CHECK(world.geometry.vertex.vx == 10);
  auto replacement = LiveNativeBank();
  replacement.clips[0].length = 2;
  replacement.motion[3] = VS::Content::SeqEvents{{{0, 0, {}}}};
  REQUIRE(VS::Actors::BindLiveNativeSequence(
      LiveNativeWorld::kSlot, VS::Content::ActorSequenceKind::kBattle,
      std::make_shared<const VS::Content::SeqBank>(std::move(replacement))));
  world.actor.animation_length = 2;
  CHECK(VS::Actors::RestartLiveAnimationEvents(world.actor) == 0);
  CHECK(world.VertexX() == 10);
  CHECK(world.actor.blend_pose.next_event_frame == VS::Actors::kNoEventFrame);
}

TEST_CASE("Live native event callbacks reload the selected clip and owner",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  auto bank = LiveNativeBank();
  bank.motion[3] = VS::Content::SeqEvents{{{0, 21, {101}}, {8, 0, {}}}};
  bank.motion.emplace_back(VS::Content::SeqEvents{{{0, 62, {}}, {8, 0, {}}}});
  bank.clips.push_back(bank.clips[0]);
  bank.clips[1].events = 4;
  bank.map.push_back(1);
  world.Bind(std::make_shared<const VS::Content::SeqBank>(std::move(bank)));
  VS::Actors::RunLiveAnimationEvents(world.actor, world.actor.pose, 0);
  CHECK(world.actor.animation_id == 101);
  CHECK(world.actor.animation_set == 1);
  CHECK(world.State().pose.clip == 1);
  CHECK(world.actor.fast_animation != 0);
  CHECK(world.actor.pose.next_event_frame == 8);
}

TEST_CASE("Actor sequence resource copies preserve native banks not cursors",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld source;
  LiveNativeWorld target(3);
  source.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  const auto resources =
      VS::Content::LiveActorSequenceResources(source.actor.instance.slot);
  REQUIRE(VS::Content::BindLiveActorSequenceResources(
      target.actor.instance.slot, resources));
  REQUIRE(VS::Actors::PlayLiveActorAnimation(target.actor.instance.slot, 100, 0,
                                             0) == 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(source.actor, 0);
  CHECK(source.State().pose.bank == target.State().pose.bank);
  CHECK(source.actor.pose.bone_keys[kRootPoseKey].vx == 4);
  CHECK(target.actor.pose.bone_keys[kRootPoseKey].vx == 2);
  CHECK(target.State().pose.tracks.rotations[kRootPoseKey].command == 0);
}

TEST_CASE("Native animation ownership refuses a displaced actor record",
          "[sequence][native-sequence][native-sequence-live]") {
  LiveNativeWorld world;
  world.Bind(std::make_shared<const VS::Content::SeqBank>(LiveNativeBank()));
  const std::weak_ptr<const VS::Content::SeqBank> owner =
      world.State().pose.bank;
  VS::Actors::ActorRecord replacement{};
  replacement.instance.slot = LiveNativeWorld::kSlot;
  VS::Actors::actorRecords[LiveNativeWorld::kSlot] = &replacement;
  CHECK(VS::Actors::LiveNativeAnimation(world.actor) == nullptr);
  CHECK(VS::Actors::LiveNativeAnimation(replacement) == nullptr);
  VS::Content::ResetLiveActorAssetResources();
  CHECK(owner.expired());
  VS::Actors::actorRecords[LiveNativeWorld::kSlot] = &world.actor;
}

}  // namespace

namespace {
const PoseVector kStartValue{5, 6, 7, 0};
const PoseVector kStartDelta{1, 1, 1, 0};
}  // namespace

TEST_CASE("SEQ playback clamps bone counts to the pose arrays",
          "[actors][sequence][bounds]") {
  CHECK(VS::Actors::PoseBoneCount(200) == kMaxPoseBones);
  CHECK(VS::Actors::PoseBoneCount(-3) == 0);
}

TEST_CASE("Pose blends never divide by a zero frame count",
          "[actors][sequence][bounds]") {
  PoseKeys destination;
  PoseKeys source;
  destination.rotations[0].x = 10;
  source.rotations[0].x = 50;
  CHECK(BlendActorPose(destination, source, 1, 0, 0) == PoseBlend::kCopySource);
  CHECK(BlendActorPose(destination, source, 1, 3, 0) == PoseBlend::kSkipped);
  CHECK(destination.rotations[0].x == 10);
  CHECK(BlendActorPose(destination, source, 1, 2, 4) == PoseBlend::kHalfway);
  CHECK(BlendActorPose(destination, source, 255, 1, 4) == PoseBlend::kWeighted);
  CHECK(destination.rotations[0].x == 20);
}

TEST_CASE("Shadow blends step their remaining deltas once per frame",
          "[actors][sequence]") {
  VS::Actors::ShadowBlend shadow{.level_frames = 2,
                                 .radius_frames = 1,
                                 .level = 0xFFE,
                                 .level_delta = 100,
                                 .radius_expand_rate = 10,
                                 .radius_shrink_rate = 20,
                                 .radius_expand_delta = 7,
                                 .radius_shrink_delta = -4};
  VS::Actors::AdvanceShadowBlend(shadow);
  CHECK(shadow.level_frames == 1);
  CHECK(shadow.level_delta == 50);
  CHECK(shadow.level == ((0xFFE + 50) & 0xFFF));
  CHECK(shadow.radius_frames == 0);
  CHECK(shadow.radius_expand_rate == 17);
  CHECK(shadow.radius_shrink_rate == 16);
  CHECK(shadow.radius_expand_delta == 0);
  CHECK(shadow.radius_shrink_delta == 0);
}

TEST_CASE("Live pose blends clamp bones and skip zero-length blends",
          "[actors][sequence][bounds]") {
  VS::Actors::AnimationPose destination{};
  VS::Actors::AnimationPose source{};
  destination.bone_keys[0].vx = 10;
  source.bone_keys[0].vx = 50;
  VS::Actors::BlendLiveActorPose(destination, source, 1, 5, 0);
  CHECK(destination.bone_keys[0].vx == 10);
  VS::Actors::BlendLiveActorPose(destination, source, 255, 1, 4);
  CHECK(destination.bone_keys[0].vx == 20);
  VS::Actors::BlendLiveActorPose(destination, source, 255, 4, 4);
  CHECK(std::memcmp(destination.bone_keys, source.bone_keys,
                    sizeof source.bone_keys) == 0);
  CHECK(std::memcmp(destination.scale_keys, source.scale_keys,
                    sizeof source.scale_keys) == 0);
}

namespace {
// Plays seven frames of a track whose later commands keep the earlier y and z
// deltas, in one range or one frame at a time.
PoseVector PlayNativeTrack(TrackKind kind, bool one_frame) {
  const VS::Content::SeqTrack track{
      .commands = {{.frames = 3, .axes = {1, -2, 3}},
                   {.frames = 3, .axes = {4, std::nullopt, std::nullopt}},
                   {.frames = 1, .axes = {-2, std::nullopt, std::nullopt}}}};
  PoseVector value{32766, -32767, 8191, 0};
  PoseVector delta{};
  VS::Actors::NativeTrackCursor cursor;
  const int step = one_frame ? 1 : 7;
  for (int first = 1; first <= 7; first += step) {
    CHECK(VS::Actors::AdvanceNativeAnimationTrack(
              track, {.first = first, .last = first + step - 1}, value, delta,
              cursor, kind) == TrackDecode::kComplete);
  }
  CHECK(cursor.command == 3);
  CHECK(cursor.next_frame == 7);
  CHECK(Same(delta, {-2, -2, 3, 0}));
  return value;
}
}  // namespace

TEST_CASE("Native track commands wrap linear keys and mask rotations",
          "[actors][sequence][native-sequence]") {
  const bool one_frame = GENERATE(false, true);
  // Linear keys wrap at 16 bits; rotations wrap to 13 bits after every step.
  CHECK(Same(PlayNativeTrack(TrackKind::kLinear, one_frame),
             {-32757, 32755, 8212, 0}));
  CHECK(Same(PlayNativeTrack(TrackKind::kRotation, one_frame),
             {11, 8179, 20, 0}));
}

TEST_CASE("Native playback does not narrow command or frame cursors",
          "[actors][sequence][native-sequence]") {
  VS::Content::SeqTrack track;
  track.commands.resize(65537);
  track.commands.back() = {.frames = 65535, .axes = {2, -3, 4}};
  VS::Actors::NativeTrackCursor cursor{.command = 65536, .next_frame = 65536};
  PoseVector value{.word = 123};
  PoseVector delta{.word = 456};
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(
            track, {.first = 65537, .last = 65538}, value, delta, cursor,
            TrackKind::kLinear) == TrackDecode::kComplete);
  CHECK(cursor.command == 65537);
  CHECK(cursor.next_frame == 131071);
  CHECK(Same(value, {4, -6, 8, 123}));
  CHECK(Same(delta, {2, -3, 4, 456}));
}

TEST_CASE("Native track endings retain cursors after partial application",
          "[actors][sequence][native-sequence]") {
  const bool terminated = GENERATE(false, true);
  const VS::Content::SeqTrack track{
      .commands = {{.frames = 1, .axes = {1, 2, 3}}}, .terminated = terminated};
  VS::Actors::NativeTrackCursor cursor;
  PoseVector value{};
  PoseVector delta{};
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(track, {.first = 1, .last = 2},
                                                value, delta, cursor,
                                                TrackKind::kLinear) ==
        (terminated ? TrackDecode::kEnded : TrackDecode::kOverrun));
  CHECK(Same(value, {1, 2, 3, 0}));
  CHECK(Same(delta, {1, 2, 3, 0}));
  CHECK(cursor.command == 0);
  CHECK(cursor.next_frame == 0);
}

TEST_CASE("Native track refusals leave unapplied commands and values intact",
          "[actors][sequence][native-sequence][bounds]") {
  VS::Content::SeqTrack track{.commands = {{.frames = 1, .axes = {1, 2, 3}}}};
  VS::Actors::NativeTrackCursor cursor;
  VS::Actors::TrackFrames frames{1, 1};
  SECTION("a command index outside the track") { cursor.command = 2; }
  SECTION("a command with no duration") { track.commands[0].frames = 0; }
  SECTION("a negative frame") { frames.first = -1; }
  const auto original_cursor = cursor;
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(track, frames, value, delta,
                                                cursor, TrackKind::kLinear) ==
        TrackDecode::kOverrun);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
  CHECK(cursor.command == original_cursor.command);
  CHECK(cursor.next_frame == original_cursor.next_frame);
}

namespace {
VS::Content::SeqBank NativePoseBank() {
  using VS::Content::SeqBank;
  using VS::Content::SeqClip;
  using VS::Content::SeqEntry;
  using VS::Content::SeqOwn;
  using VS::Content::SeqRef;
  using VS::Content::SeqStart;
  using VS::Content::SeqTrack;
  SeqBank bank;
  bank.motion = {SeqTrack{.start = SeqStart::kVector,
                          .initial = {2, 4, 6},
                          .commands = {{.frames = 3, .axes = {2, -4, 6}},
                                       {.frames = 3, .axes = {8, 10, 12}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {8190, -2, 8},
                          .commands = {{.frames = 3, .axes = {4, 6, -8}}}},
                 SeqTrack{.start = SeqStart::kRawScale,
                          .initial = {64, 32, 64},
                          .commands = {{.frames = 3, .axes = {1, 2, 3}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {-8, 4, 12},
                          .commands = {{.frames = 3, .axes = {-4, 8, 12}}}}};
  bank.clips = {SeqClip{.length = 4,
                        .base = std::nullopt,
                        .flags = VS::Content::kSeqHasInitialScales |
                                 VS::Content::kSeqHasScaleTracks,
                        .events = std::nullopt,
                        .root = SeqOwn{0},
                        .travel = 3,
                        .rotations = {SeqOwn{1}},
                        .scales = std::vector<SeqRef>{SeqOwn{2}}},
                SeqClip{.length = 4,
                        .base = 0,
                        .flags = VS::Content::kSeqHasScaleTracks,
                        .events = std::nullopt,
                        .root = SeqEntry{0, 1},
                        .travel = std::nullopt,
                        .rotations = {SeqEntry{1, 0}},
                        .scales = std::vector<SeqRef>{SeqEntry{2, 0}}}};
  bank.map = {0, 1};
  return bank;
}

bool SameComponents(const PoseVector& first, const PoseVector& second) {
  return first.x == second.x && first.y == second.y && first.z == second.z;
}

// The root, bone 0 and bone 0 scale keys of a one-bone pose.
struct ExpectedPose {
  PoseVector root;
  PoseVector bone;
  PoseVector scale;
};

void CheckPoseKeys(const SkeletalPose& pose, const ExpectedPose& expected) {
  CHECK(SameComponents(pose.keys.rotations[kRootPoseKey], expected.root));
  CHECK(SameComponents(pose.keys.rotations[0], expected.bone));
  CHECK(SameComponents(pose.keys.scales[0], expected.scale));
}

// Starts clip `index`, then plays its first three frames one at a time.
void CheckNativePosePlayback(const VS::Content::SeqBank& bank,
                             std::size_t index, const ExpectedPose& start,
                             const ExpectedPose& third) {
  SkeletalPose pose;
  auto cursors = VS::Actors::StartNativePoseTracks(bank, index, 1, pose);
  REQUIRE(cursors.has_value());
  if (!cursors) return;
  CheckPoseKeys(pose, start);
  VS::Actors::PoseTrackResult result;
  for (int frame = 1; frame <= 3; ++frame) {
    result = VS::Actors::ApplyNativePoseTracks(
        bank, index, 1, {.first = frame, .last = frame}, pose, *cursors);
    CHECK_FALSE(result.overrun);
  }
  CheckPoseKeys(pose, third);
  // Only clip 0 has a travel track; its root moves by a quarter of the key.
  CHECK(result.moved == (index == 0));
  if (index == 0) {
    CHECK(SameComponents(pose.keys.scales[kRootPoseKey], {-20, 28, 48, 0}));
    CHECK(result.step.x == -5);
    CHECK(result.step.y == 7);
    CHECK(result.step.z == 12);
  } else {
    CHECK(SameComponents(pose.keys.scales[kRootPoseKey], {}));
  }
}
}  // namespace

TEST_CASE("Native poses retain base keys travel and scale semantics",
          "[actors][sequence][native-sequence]") {
  auto bank = NativePoseBank();
  const auto index = GENERATE(std::size_t{0}, std::size_t{1});
  // Clip 1 starts from clip 0's initial keys but plays its root from the
  // second command.
  const PoseVector root_start{2, 4, 6, 0};
  PoseVector root_third =
      index == 0 ? PoseVector{8, -8, 24, 0} : PoseVector{26, 34, 42, 0};
  const PoseVector bone_start{8190, -2, 8, 0};
  const PoseVector bone_third{10, 16, 8176, 0};
  PoseVector scale_start{64, 32, 64, 0};
  PoseVector scale_third{67, 38, 73, 0};
  const PoseVector unit{VS::Actors::kUnitBoneScale, VS::Actors::kUnitBoneScale,
                        VS::Actors::kUnitBoneScale, 0};
  SECTION("raw initial scales") {}
  SECTION("packed initial scales") {
    auto& scale = std::get<VS::Content::SeqTrack>(bank.motion[2]);
    scale.start = VS::Content::SeqStart::kPackedScale;
    scale.initial = {-30, 64, 128};
    scale_start = {-30, 64, 128, 0};
    scale_third = {-27, 70, 137, 0};
  }
  SECTION("default scales without scale commands") {
    for (auto& clip : bank.clips) {
      clip.flags = 0;
      clip.scales.reset();
    }
    scale_start = unit;
    scale_third = unit;
  }
  SECTION("default scales with commands") {
    bank.clips[0].flags = VS::Content::kSeqHasScaleTracks;
    bank.clips[0].scales =
        std::vector<VS::Content::SeqRef>{VS::Content::SeqEntry{2, 0}};
    scale_start = unit;
    scale_third = {67, 70, 73, 0};
  }
  SECTION("initial scales without commands") {
    bank.clips[0].flags = VS::Content::kSeqHasInitialScales;
    if (index == 0) scale_third = scale_start;
  }
  SECTION("an empty inherited root track") {
    bank.clips[1].root = VS::Content::SeqEmpty{};
    if (index == 1) root_third = root_start;
  }
  CheckNativePosePlayback(bank, index, {root_start, bone_start, scale_start},
                          {root_third, bone_third, scale_third});
}

TEST_CASE("Native clip start refuses invalid bindings without partial keys",
          "[actors][sequence][native-sequence][bounds]") {
  auto bank = NativePoseBank();
  std::size_t index = 1;
  SECTION("missing clip") { index = 9; }
  SECTION("missing base") { bank.clips[1].base = 9; }
  SECTION("recursive base") { bank.clips[0].base = 1; }
  SECTION("bone mismatch") { bank.clips[1].rotations.clear(); }
  SECTION("invalid late initial scale") {
    bank.clips[0].scales = std::vector<VS::Content::SeqRef>{};
  }
  SECTION("command cursor past a track") {
    bank.clips[1].rotations[0] = VS::Content::SeqEntry{1, 9};
  }
  SkeletalPose pose;
  pose.keys.rotations[kRootPoseKey] = {90, 80, 70, 60};
  pose.keys.scales[kRootPoseKey] = {50, 40, 30, 20};
  CHECK_FALSE(VS::Actors::StartNativePoseTracks(bank, index, 1, pose));
  CHECK(Same(pose.keys.rotations[kRootPoseKey], {90, 80, 70, 60}));
  CHECK(Same(pose.keys.scales[kRootPoseKey], {50, 40, 30, 20}));
}

TEST_CASE("Native clip playback does not require legacy motion offsets",
          "[actors][sequence][native-sequence]") {
  auto bank = NativePoseBank();
  bank.motion.push_back(VS::Content::SeqUnread{std::vector<std::byte>(65536)});
  const auto root = bank.motion.front();
  bank.motion.push_back(root);
  bank.clips[0].root = VS::Content::SeqOwn{5};
  bank.clips[1].root = VS::Content::SeqEntry{5, 1};
  REQUIRE(VS::Content::ValidateSeqBank(bank, 1));
  CHECK_FALSE(VS::Content::EncodeSeqBank(bank, 1, {}));
  SkeletalPose pose;
  auto cursors = VS::Actors::StartNativePoseTracks(bank, 0, 1, pose);
  REQUIRE(cursors.has_value());
  if (!cursors) return;
  const auto result = VS::Actors::ApplyNativePoseTracks(
      bank, 0, 1, {.first = 1, .last = 2}, pose, *cursors);
  CHECK_FALSE(result.overrun);
  CHECK(SameComponents(pose.keys.rotations[kRootPoseKey], {6, -4, 18, 0}));
  CHECK(cursors->rotations[kRootPoseKey].command == 1);
  CHECK(cursors->rotations[kRootPoseKey].next_frame == 3);
}
