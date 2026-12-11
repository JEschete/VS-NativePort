#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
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
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Actors/ShpModel.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/DataStore.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

using VS::Actors::AnimationClip;
using VS::Actors::ApplyPoseTracks;
using VS::Actors::BlendActorPose;
using VS::Actors::DecodeAnimationTrack;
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
    VS::Actors::sharedSequenceBankTexturePages = bank_pages_;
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
    REQUIRE(
        VS::Actors::BindLiveActorGeometry(actor.instance.slot, definition, 0));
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
  decltype(VS::Actors::sharedSequenceBankTexturePages) bank_pages_ =
      VS::Actors::sharedSequenceBankTexturePages;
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
    definition->file.entries.push_back(
        {.selector = static_cast<std::uint16_t>(0x100 + index),
         .texture_row = std::nullopt,
         .animation = {.bones = 1, .bank = LiveNativeBank()}});
  }
  definition->file.entries.back().selector = 0;
  return definition;
}

void QueueNativeSharedSet(
    std::shared_ptr<const VS::Content::AnimationSetDocument> definition) {
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kSequenceLoad),
               .target_slot = 1,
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
  CHECK_FALSE(VS::Content::LiveActorAssetFileReadPending());
  VS::Content::UpdateLiveActorAssetQueue();
  REQUIRE(VS::Actors::PlayLiveActorAnimation(LiveNativeWorld::kSlot, 220, 0,
                                             0) == 0);
  CHECK(world.State().pose.bank.get() ==
        &definition->file.entries.at(19).animation.bank);
  CHECK(world.actor.shared_sequences[0] == nullptr);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(world.actor, 0);
  CHECK(world.actor.pose.bone_keys[kRootPoseKey].vx == 4);
  CHECK_FALSE(VS::Content::EncodeEsqFile(definition->file, {}).has_value());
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
  definition->file.entries[0].animation.bank.motion[3] =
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
  decltype(VS::Content::legacyEtmSectorCounts) sectors =
      VS::Content::legacyEtmSectorCounts;
  decltype(VS::Content::legacyEtmDiscOffsets) offsets =
      VS::Content::legacyEtmDiscOffsets;
  VS::Content::DataStore::ScopedOverride store;
  std::vector<std::byte> arena = std::vector<std::byte>(65536);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  LiveNativeWorld world;

  ~LiveSharedEffectWorld() {
    VS::Content::ClearLiveActorAssetQueue();
    VS::Content::legacyEtmSectorCounts = sectors;
    VS::Content::legacyEtmDiscOffsets = offsets;
  }

  void Stage(const std::filesystem::path& root) {
    REQUIRE(VS::Content::DataStore::OpenShared(root).has_value());
    const auto* data = VS::Content::DataStore::Get();
    if (data == nullptr) throw std::logic_error("missing shared-effect data");
    const auto* entry = data->Find("OBJ/E001.ETM");
    if (entry == nullptr) throw std::logic_error("missing E001 effect texture");
    REQUIRE(std::in_range<std::uint8_t>(entry->SectorCount()));
    REQUIRE(entry->lba >= 104351);
    REQUIRE(std::in_range<std::uint16_t>(entry->lba - 104351));
    VS::Content::legacyEtmSectorCounts[1] =
        static_cast<std::uint8_t>(entry->SectorCount());
    VS::Content::legacyEtmDiscOffsets[1] =
        static_cast<std::uint16_t>(entry->lba - 104351);
    VS::Actors::sharedSequenceBankTexturePages[0] = 0;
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

  void Retire() {
    CHECK(VS::Actors::sharedSequenceBankTexturePages[0] == 25);
    CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  }
};
}  // namespace

TEST_CASE("Live shared effect reads clean up cancellation and changed actors",
          "[native-shared-effects-live][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) {
    SKIP("extracted character models are unavailable");
    return;
  }
  const auto finish =
      GENERATE(SharedEffectFinish::kCancel, SharedEffectFinish::kActorChanged,
               SharedEffectFinish::kPublish);
  LiveSharedEffectWorld fixture;
  fixture.Stage(models->parent_path().parent_path());
  const auto* buffer = VS::Content::legacyEtmFileBuffer;
  REQUIRE(VS::Core::Memory::LivePayloadCapacity(buffer).has_value());
  CHECK(VS::Actors::sharedSequenceBankTexturePages[0] == 0);
  if (finish == SharedEffectFinish::kCancel) {
    CHECK(VS::Content::ClearLiveActorAssetQueue());
  } else {
    if (finish == SharedEffectFinish::kActorChanged) {
      fixture.world.actor.instance.bone_count = 2;
    }
    VS::Content::UpdateLiveActorAssetQueue();
  }
  CHECK_FALSE(VS::Core::Memory::LivePayloadCapacity(buffer).has_value());
  CHECK((VS::Actors::LiveNativeAnimation(fixture.world.actor) != nullptr) ==
        (finish == SharedEffectFinish::kPublish));
  if (finish == SharedEffectFinish::kPublish) {
    fixture.Retire();
  }
  CHECK(VS::Actors::sharedSequenceBankTexturePages[0] == 0);
}

TEST_CASE("Native shared retirement preserves displaced vertices on refusal",
          "[native-shared-set][native-sequence-live][shared-set-lifecycle]") {
  LiveNativeWorld world;
  DisplaceSharedActor(world);
  const auto selected = world.State().pose.bank;
  const bool busy_texture = GENERATE(false, true);
  if (busy_texture) {
    VS::Actors::sharedSequenceBankTexturePages[0] = 25;
    VS::Render::LiveTexturePages()[25] = {};
  } else {
    world.State().pose.clip = 99;
  }
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) < 0);
  CHECK(world.VertexX() == 12);
  CHECK(world.State().pose.bank == selected);
  VS::Actors::sharedSequenceBankTexturePages[0] = 0;
  world.State().pose.clip = 0;
  CHECK(VS::Actors::UnloadLiveSharedSequence(1) == 0);
  CHECK(world.VertexX() == 10);
  CHECK_FALSE(world.State().pose.bank);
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
  CHECK_FALSE(VS::Content::LiveActorAssetFileReadPending());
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
  CHECK_FALSE(VS::Content::LiveActorAssetFileReadPending());
  VS::Content::UpdateLiveActorAssetQueue();
  CHECK(VS::Content::LiveActorAssetCompletion(ticket).outcome ==
        VS::Content::ActorAssetOutcome::kLoaded);
  CHECK_FALSE(retained.expired());
  CHECK(world.actor.battle_sequence == nullptr);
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
  CHECK_FALSE(VS::Content::LiveActorAssetFileReadPending());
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
  CHECK(world.actor.battle_sequence == nullptr);
  CHECK(world.actor.pose.event_script == nullptr);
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
  CHECK(world.actor.pose.event_script == nullptr);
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
  CHECK(world.actor.shared_sequences[3] == nullptr);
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
  CHECK(world.actor.pose.event_script == nullptr);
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

// A clip header of little-endian words.
std::vector<std::uint8_t> Header(const std::vector<std::uint16_t>& words) {
  std::vector<std::uint8_t> bytes;
  for (const std::uint16_t word : words) {
    bytes.push_back(static_cast<std::uint8_t>(word & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>(word >> 8));
  }
  return bytes;
}

}  // namespace

namespace {
const PoseVector kStartValue{5, 6, 7, 0};
const PoseVector kStartDelta{1, 1, 1, 0};

TrackDecode DecodeFirstFrame(std::span<const std::uint8_t> track,
                             PoseVector& value, PoseVector& delta) {
  return DecodeAnimationTrack(track, {.first = 1, .last = 1}, value, delta,
                              TrackKind::kLinear);
}
}  // namespace

TEST_CASE("SEQ commands cut short by the bank end are not applied",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0xE0, 1};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ packed commands cut short by the bank end are not applied",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0x07, 0x00, 0x0C, 0x00};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ track cursors past the bank end are not followed",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0xE0, 1, 1, 1};
  PoseVector value{0, 0, 0, 200};
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(value.word == 200);
}

TEST_CASE("SEQ track terminators leave the cursors unchanged",
          "[actors][sequence]") {
  const std::uint8_t track[] = {0};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kEnded);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ clips report header words and tracks outside their bank",
          "[actors][sequence][bounds]") {
  const std::uint8_t motion[] = {0xE0, 1, 2, 3};
  SkeletalPose pose;
  SECTION("a header too short for its track words") {
    const auto header = Header({0, 0, 0});
    const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 1,
                                        {.first = 1, .last = 1}, pose);
    CHECK(result.overrun);
    CHECK_FALSE(result.moved);
  }
  SECTION("one track outside the motion data") {
    const auto header = Header({0, 0, 0, 0, 0, 90});
    const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 1,
                                        {.first = 1, .last = 1}, pose);
    CHECK(result.overrun);
    CHECK(pose.keys.rotations[kRootPoseKey].x == 1);
    CHECK(pose.keys.rotations[kRootPoseKey].z == 3);
    CHECK(pose.keys.rotations[0].x == 0);
  }
}

TEST_CASE("SEQ root translation moves the actor by a quarter of its key",
          "[actors][sequence]") {
  const std::uint8_t motion[] = {0, 0xE0, 8, 12, 0xFC, 0};
  const auto header = Header({0, 0, 0, 0, 1});
  SkeletalPose pose;
  const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 0,
                                      {.first = 1, .last = 1}, pose);
  CHECK_FALSE(result.overrun);
  CHECK(result.moved);
  CHECK(result.step.x == 2);
  CHECK(result.step.y == 3);
  CHECK(result.step.z == -1);
}

TEST_CASE("SEQ playback clamps header bone counts to the pose arrays",
          "[actors][sequence][bounds]") {
  constexpr int kHeaderBones = 200;
  std::vector<std::uint16_t> words(5 + kHeaderBones * 2, 0);
  const std::uint8_t motion[] = {0xE0, 1, 1, 1, 0};
  auto header = Header(words);
  header[3] = 2;
  SkeletalPose pose;
  const auto result =
      ApplyPoseTracks({.header = header, .motion = motion}, kHeaderBones,
                      {.first = 1, .last = 1}, pose);
  CHECK_FALSE(result.overrun);
  CHECK(pose.keys.rotations[kMaxPoseBones - 1].x == 1);
  CHECK(pose.keys.scales[kMaxPoseBones - 1].y == 1);
  CHECK(VS::Actors::PoseBoneCount(kHeaderBones) == kMaxPoseBones);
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

namespace {
// Memory a registry test registers banks in, forgotten when the test ends.
struct RegistryMemory {
  std::array<std::uint32_t, 64> words{};
  std::uint8_t* bytes = reinterpret_cast<std::uint8_t*>(words.data());

  RegistryMemory() = default;
  RegistryMemory(const RegistryMemory&) = delete;
  RegistryMemory& operator=(const RegistryMemory&) = delete;
  ~RegistryMemory() { VS::Actors::ForgetSequenceBanks(bytes, sizeof words); }
};
}  // namespace

TEST_CASE("Registered SEQ banks report their extent",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  VS::Actors::RegisterSequenceBank(memory.bytes, 128);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).size() == 128);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 4).empty());
  VS::Actors::ForgetSequenceBanks(memory.bytes, 4);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).empty());
}

TEST_CASE("An overlapping SEQ bank registration replaces the older bank",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  VS::Actors::RegisterSequenceBank(memory.bytes, 128);
  VS::Actors::RegisterSequenceBank(memory.bytes + 64, 64);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).empty());
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 64).size() == 64);
}

TEST_CASE("SEQ bank copies keep the source extent within their capacity",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  std::uint8_t* copy = memory.bytes + 220;
  VS::Actors::RegisterSequenceBank(memory.bytes, 200);
  VS::Actors::RegisterSequenceBankCopy(copy, memory.bytes, 16);
  CHECK(VS::Actors::SequenceBankBytes(copy).size() == 16);
  VS::Actors::ForgetSequenceBanks(memory.bytes, 200);
  CHECK(VS::Actors::SequenceBankBytes(copy).size() == 16);
  VS::Actors::ForgetSequenceBanks(copy, 16);
  VS::Actors::RegisterSequenceBankCopy(copy, memory.bytes, 16);
  CHECK(VS::Actors::SequenceBankBytes(copy).empty());
}

TEST_CASE("Embedded SEQ files carry their bank extent at file+4",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  memory.words[1] = 96;
  VS::Actors::RegisterEmbeddedSequenceBank(memory.bytes);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 8).size() == 96);
}

namespace {

// One actor playing animation 0 from a 256-byte bank whose root rotation and
// bone 0 tracks start at motion bytes 4 and 8.
struct LivePlayback {
  std::array<std::uint32_t, 64> file{};
  VS::Actors::ActorRecord actor{};
  char saved_resolved = VS::Actors::lastResolvedSequenceIndex;

  LivePlayback() {
    auto* bank = Bank();
    bank->animation_data = 64;
    bank->animation_map = 48;
    bank->headers[3] = 4;
    bank->headers[5] = 8;
    const std::uint8_t tracks[] = {0xE0, 1, 2, 3, 0xE0, 1, 1, 1};
    std::memcpy(reinterpret_cast<std::uint8_t*>(file.data()) + 68, tracks,
                sizeof tracks);
    actor.owned_sequence = bank;
    actor.instance.bone_count = 1;
    actor.frames_per_step = 1;
    actor.animation_length = 10;
    actor.pose.frame = 1;
  }
  LivePlayback(const LivePlayback&) = delete;
  LivePlayback& operator=(const LivePlayback&) = delete;

  ~LivePlayback() {
    VS::Actors::ForgetSequenceBanks(file.data(), sizeof file);
    VS::Actors::lastResolvedSequenceIndex = saved_resolved;
  }

  VS::Actors::SeqAnimationBank* Bank() {
    return reinterpret_cast<VS::Actors::SeqAnimationBank*>(file.data());
  }
};

}  // namespace

TEST_CASE("Live playback decodes registered banks",
          "[actors][sequence][bounds]") {
  LivePlayback playback;
  VS::Actors::RegisterSequenceBank(playback.Bank(), sizeof playback.file);
  VS::Actors::AdvanceLiveSkeletalAnimation(playback.actor, 0);
  CHECK(playback.actor.pose.frame == 2);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vx == 1);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vz == 3);
  CHECK(playback.actor.pose.bone_keys[0].vy == 1);
}

TEST_CASE("Live playback skips banks it cannot bound",
          "[actors][sequence][bounds]") {
  LivePlayback playback;
  SECTION("an unregistered bank") {}
  SECTION("a bank too short for its motion data") {
    VS::Actors::RegisterSequenceBank(playback.Bank(), 60);
  }
  SECTION("a bank that ends inside its tracks") {
    VS::Actors::RegisterSequenceBank(playback.Bank(), 70);
  }
  VS::Actors::AdvanceLiveSkeletalAnimation(playback.actor, 0);
  CHECK(playback.actor.pose.frame == 2);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vx == 0);
  CHECK(playback.actor.pose.bone_keys[0].vy == 0);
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
void CheckNativeTrackParity(TrackKind kind, bool one_frame) {
  const std::uint8_t bytes[] = {0xE2, 1, 254, 3, 0x82, 4, 0x10, 0xFF, 0xF4, 0};
  const VS::Content::SeqTrack track{
      .commands = {{.frames = 3, .axes = {1, -2, 3}},
                   {.frames = 3, .axes = {4, std::nullopt, std::nullopt}},
                   {.frames = 1, .axes = {-2, std::nullopt, std::nullopt}}}};
  PoseVector packed_value{32766, -32767, 8191, 0};
  PoseVector packed_delta{};
  PoseVector native_value = packed_value;
  PoseVector native_delta{};
  VS::Actors::NativeTrackCursor cursor;
  const int step = one_frame ? 1 : 7;
  for (int first = 1; first <= 7; first += step) {
    const VS::Actors::TrackFrames frames{first, first + step - 1};
    CHECK(
        VS::Actors::AdvanceNativeAnimationTrack(track, frames, native_value,
                                                native_delta, cursor, kind) ==
        DecodeAnimationTrack(bytes, frames, packed_value, packed_delta, kind));
    CHECK(native_value.x == packed_value.x);
    CHECK(native_value.y == packed_value.y);
    CHECK(native_value.z == packed_value.z);
  }
  CHECK(cursor.command == 3);
  CHECK(cursor.next_frame == 7);
}
}  // namespace

TEST_CASE("Native track commands preserve packed playback arithmetic",
          "[actors][sequence][native-sequence]") {
  CheckNativeTrackParity(GENERATE(TrackKind::kLinear, TrackKind::kRotation),
                         GENERATE(false, true));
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

void CheckNativePoseKeys(const SkeletalPose& native,
                         const SkeletalPose& packed) {
  for (const std::size_t key : {std::size_t{0}, kRootPoseKey}) {
    CHECK(
        SameComponents(native.keys.rotations[key], packed.keys.rotations[key]));
    CHECK(SameComponents(native.keys.scales[key], packed.keys.scales[key]));
    CHECK(SameComponents(native.rotation_deltas[key],
                         packed.rotation_deltas[key]));
    CHECK(SameComponents(native.scale_deltas[key], packed.scale_deltas[key]));
  }
}

void CheckNativePoseFrames(const VS::Content::SeqBank& bank, std::size_t index,
                           const AnimationClip& clip, SkeletalPose& native,
                           SkeletalPose& packed,
                           VS::Actors::NativePoseTracks& cursors) {
  for (int frame = 1; frame <= 3; ++frame) {
    const VS::Actors::TrackFrames frames{frame, frame};
    const auto original = ApplyPoseTracks(clip, 1, frames, packed);
    const auto result = VS::Actors::ApplyNativePoseTracks(
        bank, index, 1, frames, native, cursors);
    CHECK_FALSE(result.overrun);
    CHECK(result.moved == original.moved);
    CHECK(result.step.x == original.step.x);
    CHECK(result.step.y == original.step.y);
    CHECK(result.step.z == original.step.z);
    CheckNativePoseKeys(native, packed);
  }
}

void CheckNativePoseParity(const VS::Content::SeqBank& bank,
                           std::size_t index) {
  const auto encoded = VS::Content::EncodeSeqBank(bank, 1, {});
  REQUIRE(encoded.has_value());
  if (!encoded) return;
  const auto* data = reinterpret_cast<const std::uint8_t*>(encoded->data());
  const std::span<const std::uint8_t> bytes(data, encoded->size());
  const auto lookup =
      VS::Actors::LookupAnimationClip(bytes, static_cast<int>(index), 1);
  VS::Actors::AnimationPoseState packed;
  packed.pose.rotation_deltas[0] = {13, 14, 15, 16};
  packed.pose.scale_deltas[0] = {17, 18, 19, 20};
  SkeletalPose native = packed.pose;
  REQUIRE(VS::Actors::InitializeActorAnimationPose(
              VS::Actors::AnimationClipRef{bytes, lookup.header_offset, 1}, 1,
              packed) == VS::Actors::PoseStart::kInitialized);
  auto cursors = VS::Actors::StartNativePoseTracks(bank, index, 1, native);
  REQUIRE(cursors.has_value());
  if (!cursors) return;
  CheckNativePoseKeys(native, packed.pose);
  const std::size_t motion = bytes[0] | (std::size_t{bytes[1]} << 8);
  const AnimationClip clip{bytes.subspan(lookup.header_offset),
                           bytes.subspan(motion)};
  CheckNativePoseFrames(bank, index, clip, native, packed.pose, *cursors);
}
}  // namespace

TEST_CASE("Native poses retain base keys travel and scale semantics",
          "[actors][sequence][native-sequence]") {
  auto bank = NativePoseBank();
  const auto index = GENERATE(std::size_t{0}, std::size_t{1});
  SECTION("raw initial scales") {}
  SECTION("packed initial scales") {
    auto& scale = std::get<VS::Content::SeqTrack>(bank.motion[2]);
    scale.start = VS::Content::SeqStart::kPackedScale;
    scale.initial = {-30, 64, 128};
  }
  SECTION("default scales without scale commands") {
    for (auto& clip : bank.clips) {
      clip.flags = 0;
      clip.scales.reset();
    }
  }
  SECTION("default scales with commands") {
    bank.clips[0].flags = VS::Content::kSeqHasScaleTracks;
    bank.clips[0].scales =
        std::vector<VS::Content::SeqRef>{VS::Content::SeqEntry{2, 0}};
  }
  SECTION("initial scales without commands") {
    bank.clips[0].flags = VS::Content::kSeqHasInitialScales;
  }
  SECTION("an empty inherited root track") {
    bank.clips[1].root = VS::Content::SeqEmpty{};
  }
  CheckNativePoseParity(bank, index);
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
