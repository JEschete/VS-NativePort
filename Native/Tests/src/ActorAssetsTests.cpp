#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/CharacterInit.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/EnemySource.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "TestSupport/ActionPresentationFixture.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace Content = VS::Content;
using Content::ActorAssetKind;
using Content::ActorAssetLoadState;
using Content::ActorAssetRecord;
using Content::ActorAssetRequest;
using Content::AssetAddress;
using Content::AssetFileTable;
using Content::AssetTextureSlot;
using Content::AssetTextureTable;
using Content::kAssetBusy;
using Content::kAssetDone;
using Content::kAssetPending;
using Content::kAssetRefused;
using Content::SharedSequenceBank;
using Content::WeaponAssetRecord;

// Fake heap blocks sit far above the shared record indices a request's data
// field can carry.
constexpr std::uintptr_t kFirstBlock = 0x1000000;
constexpr std::uintptr_t kBlockStride = 0x100000;

// AssetAddress is an opaque address handle; any address is valid.
constexpr AssetAddress Address(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<AssetAddress>(value);
}

constexpr std::uintptr_t Raw(AssetAddress address) {
  return static_cast<std::uintptr_t>(address);
}

constexpr std::size_t Index(int value) {
  return static_cast<std::size_t>(value);
}

void Put16(std::span<std::byte> bytes, std::size_t at, std::uint32_t value) {
  bytes[at] = static_cast<std::byte>(value & 0xFFU);
  bytes[at + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
}

struct ImageUpload {
  Content::VramRect rect;
  std::size_t bytes = 0;
  std::byte first{};
};

struct ClutUpload {
  std::uint32_t row = 0;
  std::uint32_t first = 0;
  std::uint32_t count = 0;
};

struct ActorPalettePublication {
  int slot = 0;
  Content::ActorPaletteRole role = Content::ActorPaletteRole::kNormal;
  std::size_t colors = 0;
  bool operator==(const ActorPalettePublication&) const = default;
};

struct ActorPlacement {
  int slot = 0;
  std::uint32_t placement = 0;
  int mode = 0;
};

struct PageRange {
  std::uint32_t first = 0;
  std::uint32_t count = 0;
};

struct SequenceRelease {
  int target = 0;
  Content::ActorSequenceKind kind = Content::ActorSequenceKind::kEmbedded;
};

// Records the loaders' requests, uploads, bindings and frees. Heap blocks are
// byte vectors at fake addresses; resources share native definitions.
class FakeAssetHost final : public Content::ActorAssetHost {
 public:
  AssetAddress AddBlock(std::size_t bytes) {
    const AssetAddress at = Address(next_block_);
    next_block_ += kBlockStride;
    blocks_.emplace(Raw(at), std::vector<std::byte>(bytes));
    return at;
  }

  std::span<std::byte> Block(AssetAddress address) {
    auto block = blocks_.upper_bound(Raw(address));
    if (block == blocks_.begin()) {
      return {};
    }
    --block;
    const std::uintptr_t at = Raw(address) - block->first;
    if (at > block->second.size()) {
      return {};
    }
    return std::span<std::byte>(block->second).subspan(at);
  }

  void SetTable(AssetFileTable table, std::size_t index, std::uint32_t value) {
    tables_[{table, index}] = value;
  }

  std::uint8_t RequestKind(int slot) const override {
    return requests.at(Index(slot)).kind;
  }
  void StoreRequest(int slot, const ActorAssetRequest& request,
                    const Content::ActorAssetIdentity& identity) override {
    requests.at(Index(slot)) = request;
    identities.at(Index(slot)) = identity;
  }
  Content::ActorAssetIdentity RequestIdentity(int slot) const override {
    if (RequestKind(slot) == 0) return {};
    return completions.Current(identities.at(Index(slot)));
  }
  // The live host binds an owned head request's record into its owner's
  // memory and an unowned request's into its destination.
  bool HasRecordMemory(const ActorAssetRequest& request) const {
    return RequestIdentity(0).owner != Content::kUnownedActorAssetOwner ||
           request.destination != AssetAddress::kNone;
  }
  Content::ActorAssetCompletions& Completions() override { return completions; }
  void OnRequestQueued(const ActorAssetRequest& request) override {
    queued.push_back(request);
  }
  void MoveRequest(int from, int to) override {
    requests.at(Index(to)) = requests.at(Index(from));
    identities.at(Index(to)) = identities.at(Index(from));
  }
  void ClearRequestKind(int slot) override {
    requests.at(Index(slot)).kind = 0;
    identities.at(Index(slot)) = {};
  }
  int ProcessHeadRequest(ActorAssetKind kind) override {
    processed.push_back(kind);
    return process_result;
  }
  void OnHeadRequestDone(int result) override { finished.push_back(result); }
  bool AbandonHeadRequest(ActorAssetKind kind) override {
    abandoned.push_back(kind);
    if (!abandon_head) return false;
    Content::AbandonActorAssetLoad(*this, load_state, requests.at(0));
    return true;
  }
  bool PrepareQueueClear() override {
    const auto& request = requests[0];
    return (!request.native_animation_set &&
            !Content::IsOwnableActorAssetRequest(request)) ||
           AbandonHeadRequest(static_cast<ActorAssetKind>(request.kind));
  }
  bool CanRetireTexturePages(std::uint32_t, std::uint32_t) const override {
    return retire_result != 0;
  }

  void FreeLow(AssetAddress block) override { low_frees.push_back(block); }

  std::optional<std::uint32_t> FileTableEntry(AssetFileTable table,
                                              std::size_t index) override {
    const auto entry = tables_.find({table, index});
    if (entry == tables_.end()) {
      return std::nullopt;
    }
    return entry->second;
  }

  AssetTextureSlot TextureSlot(AssetTextureTable table,
                               int index) const override {
    return table == AssetTextureTable::kActor
               ? actor_textures.at(Index(index))
               : weapon_textures.at(Index(index));
  }
  void SetTextureSlot(AssetTextureTable table, int index,
                      const AssetTextureSlot& slot) override {
    if (table == AssetTextureTable::kActor) {
      actor_textures.at(Index(index)) = slot;
    } else {
      weapon_textures.at(Index(index)) = slot;
    }
  }
  std::span<const std::uint8_t> TextureSlotOrigins() const override {
    return origins;
  }
  std::span<const std::uint8_t> TextureSlotRowOffsets() const override {
    return rows;
  }
  int ReserveTexturePages(std::uint32_t first, std::uint32_t count) override {
    reserved_pages.push_back({first, count});
    return reserve_result;
  }
  int RetireTexturePages(std::uint32_t first, std::uint32_t count) override {
    retired_pages.push_back({first, count});
    return retire_result;
  }
  void UploadImage(const Content::VramRect& rect,
                   std::span<const std::byte> pixels) override {
    images.push_back(
        {rect, pixels.size(), pixels.empty() ? std::byte{} : pixels.front()});
  }
  void UploadWeaponClut(std::span<const std::uint16_t> /*colors*/,
                        std::uint32_t row, std::uint32_t first,
                        std::uint32_t count) override {
    cluts.push_back({row, first, count});
  }
  void PublishActorPalette(int slot, Content::ActorPaletteRole role,
                           std::span<const std::uint16_t> colors) override {
    actor_palettes.push_back({slot, role, colors.size()});
  }

  Content::WeaponAssetSummary WeaponSummary(int slot) const override {
    const std::optional<WeaponAssetRecord>& model = weapons.at(Index(slot));
    if (!model) {
      return {};
    }
    return {.present = true,
            .actor_id = model->actor_id,
            .model_id = model->model_id,
            .bone_count = model->bone_count};
  }
  bool BindWeaponRecord(int slot, const ActorAssetRequest& request) override {
    if (!HasRecordMemory(request)) {
      return false;
    }
    WeaponAssetRecord model;
    model.texture_slot = Content::kNoAssetTextureSlot;
    weapons.at(Index(slot)) = model;
    return true;
  }
  WeaponAssetRecord LoadWeapon(int slot) const override {
    return weapons.at(Index(slot)).value_or(WeaponAssetRecord{});
  }
  void StoreWeapon(int slot, const WeaponAssetRecord& record) override {
    weapons.at(Index(slot)) = record;
  }
  // Publishes the weapon in `slot` as a resource with its own native
  // definition.
  Content::WeaponModelResourceRef RememberWeaponResource(int slot) {
    auto resource = std::make_shared<const Content::WeaponModelResource>(
        LoadWeapon(slot), std::make_shared<const Content::WepModelDocument>());
    weapon_resources.at(Index(slot)) = resource;
    native_weapons.emplace_back(resource);
    return resource;
  }
  Content::WeaponModelResourceRef FindNativeWeaponResource(
      const std::shared_ptr<const Content::WepModelDocument>& definition)
      const override {
    for (const auto& entry : native_weapons) {
      if (auto resource = entry.lock();
          resource && resource->NativeDefinition() == definition) {
        return resource;
      }
    }
    return nullptr;
  }
  bool BindWeaponResource(
      int target, const Content::WeaponModelResourceRef& resource) override {
    if (!resource || !resource->NativeDefinition() || refuse_binds) {
      return false;
    }
    StoreWeapon(target, resource->Definition());
    weapon_resources.at(Index(target)) = resource;
    return true;
  }
  void ClearWeaponSlot(int slot) override {
    weapons.at(Index(slot)).reset();
    weapon_resources.at(Index(slot)).reset();
    cleared_weapons.push_back(slot);
  }
  std::span<const std::uint8_t> WeaponMaterialPalettes() const override {
    return material_palettes;
  }
  int FindActorBoneTag(int actor, int tag) override {
    bone_tag_queries.emplace_back(actor, tag);
    return bone_tag;
  }

  Content::ActorAssetSummary ActorSummary(int slot) const override {
    const std::optional<ActorAssetRecord>& actor = actors.at(Index(slot));
    if (!actor) {
      return {};
    }
    return {.present = true,
            .model_id = actor->model_id,
            .sequence_model_id = actor->sequence_model_id};
  }
  bool BindActorRecord(int slot, const ActorAssetRequest& request) override {
    if (!HasRecordMemory(request)) {
      return false;
    }
    ActorAssetRecord record;
    // The live bind marks the record without a texture or parent.
    record.texture_slot = Content::kNoAssetTextureSlot;
    record.attach_parent = Content::kNoAssetTextureSlot;
    actors.at(Index(slot)) = record;
    return true;
  }
  ActorAssetRecord LoadActor(int slot) const override {
    return actors.at(Index(slot)).value_or(ActorAssetRecord{});
  }
  void StoreActor(int slot, const ActorAssetRecord& record) override {
    actors.at(Index(slot)) = record;
  }
  bool CanReloadNativeActorTexture(
      int slot, const Content::ShpModelDocument& texture) override {
    return native_reload_supported ||
           ActorAssetHost::CanReloadNativeActorTexture(slot, texture);
  }
  bool BindNativeActorTexture(
      int target,
      std::shared_ptr<const Content::ShpModelDocument> texture) override {
    bound_native_textures.emplace_back(target, std::move(texture));
    return true;
  }
  // Publishes the actor in `slot` as a resource with its own textured native
  // definition.
  Content::ActorModelResourceRef RememberActorResource(int slot) {
    auto definition = std::make_shared<Content::ShpModelDocument>();
    definition->shp.texture = Content::ShpTexture{
        .width_byte = 4,
        .height_byte = 32,
        .palette_words = 16,
        .palettes = std::vector<std::uint16_t>(32, 0x7FFF),
        .pixels = std::vector<std::uint8_t>(std::size_t{8} * 64, 1)};
    auto resource = std::make_shared<const Content::ActorModelResource>(
        LoadActor(slot), std::move(definition));
    actor_resources.at(Index(slot)) = resource;
    native_actors.emplace_back(resource);
    return resource;
  }
  Content::ActorModelResourceRef FindNativeActorResource(
      const std::shared_ptr<const Content::ShpModelDocument>& definition,
      const std::shared_ptr<const Content::ShpModelDocument>& texture)
      const override {
    for (const auto& entry : native_actors) {
      if (auto resource = entry.lock();
          resource && resource->NativeDefinition() == definition &&
          resource->NativeTextureDefinition() == texture) {
        return resource;
      }
    }
    return nullptr;
  }
  bool IsCurrentNativeActorResource(
      const Content::ActorModelResourceRef& resource) const override {
    return std::ranges::any_of(native_actors, [&](const auto& entry) {
      return entry.lock() == resource;
    });
  }
  bool BindActorResource(
      int target, const Content::ActorModelResourceRef& resource) override {
    if (!resource || refuse_binds) return false;
    StoreActor(target, resource->Definition());
    actor_resources.at(Index(target)) = resource;
    return true;
  }
  void ClearActorSlot(int slot) override {
    actors.at(Index(slot)).reset();
    actor_resources.at(Index(slot)).reset();
    actor_sequences.at(Index(slot)) = {};
    cleared_actors.push_back(slot);
  }
  std::int16_t RoomActorScale() const override { return room_scale; }
  void ResetActorMotion(int slot) override { motion_resets.push_back(slot); }
  void ClearActorPaletteFade(int slot) override { fade_clears.push_back(slot); }
  void PlaceActorInRoom(int slot, std::uint32_t placement, int mode) override {
    placements.push_back({slot, placement, mode});
  }
  void AttachActorToParentBone(int slot, int /*parent*/,
                               int /*bone*/) override {
    attached_actors.push_back(slot);
  }
  void StopNativeModelSounds(int slot) override {
    const auto& resource = actor_resources.at(Index(slot));
    if (resource && resource->NativeDefinition()) {
      stopped_native_sounds.push_back(slot);
    }
  }

  SharedSequenceBank LoadSequenceBank(int bank) const override {
    return banks.at(Index(bank));
  }
  void StoreSequenceBank(int bank, const SharedSequenceBank& value) override {
    banks.at(Index(bank)) = value;
  }
  bool BindNativeActorSequence(
      int target, Content::ActorSequenceKind kind,
      std::shared_ptr<const Content::SeqBank> bank) override {
    actor_sequences.at(Index(target)).at(static_cast<std::size_t>(kind)) =
        std::move(bank);
    return true;
  }
  void ReleaseActorSequenceResource(int target,
                                    Content::ActorSequenceKind kind) override {
    released_sequences.push_back({target, kind});
    actor_sequences.at(Index(target))
        .at(static_cast<std::size_t>(kind))
        .reset();
  }
  void ResetActorTextureFrames(int bank) override {
    texture_frame_resets.push_back(bank);
  }
  void Refuse(const char* what, std::int64_t /*value*/) override {
    refusals.emplace_back(what);
  }

  std::array<ActorAssetRequest, Content::kActorAssetRequestCount> requests{};
  std::array<Content::ActorAssetIdentity, Content::kActorAssetRequestCount>
      identities{};
  Content::ActorAssetCompletions completions;
  std::vector<ActorAssetRequest> queued;
  std::vector<ActorAssetKind> processed;
  std::vector<int> finished;
  int process_result = kAssetDone;
  bool abandon_head = true;
  std::vector<ActorAssetKind> abandoned;
  // The loader state AbandonHeadRequest abandons.
  Content::ActorAssetLoadState load_state;

  bool refuse_binds = false;
  bool native_reload_supported = false;
  std::vector<AssetAddress> low_frees;

  std::array<AssetTextureSlot, Content::kActorTextureSlots> actor_textures{};
  std::array<AssetTextureSlot, Content::kWeaponTextureSlots> weapon_textures{};
  std::vector<std::uint8_t> origins;
  std::vector<std::uint8_t> rows;
  int reserve_result = 1;
  int retire_result = 1;
  std::vector<PageRange> reserved_pages;
  std::vector<PageRange> retired_pages;
  std::vector<ImageUpload> images;
  std::vector<ClutUpload> cluts;
  std::vector<ActorPalettePublication> actor_palettes;

  std::array<std::optional<WeaponAssetRecord>, Content::kWeaponModelSlots>
      weapons{};
  std::vector<int> cleared_weapons;
  std::array<Content::WeaponModelResourceRef, Content::kWeaponModelSlots>
      weapon_resources;
  std::vector<std::weak_ptr<const Content::WeaponModelResource>> native_weapons;
  std::vector<std::uint8_t> material_palettes;
  int bone_tag = 0;
  std::vector<std::pair<int, int>> bone_tag_queries;

  std::array<std::optional<ActorAssetRecord>, Content::kActorRecordSlots>
      actors{};
  std::vector<int> cleared_actors;
  std::vector<int> motion_resets;
  std::vector<int> fade_clears;
  std::vector<int> attached_actors;
  std::vector<ActorPlacement> placements;
  std::vector<int> stopped_native_sounds;
  std::vector<std::pair<int, std::shared_ptr<const Content::ShpModelDocument>>>
      bound_native_textures;
  std::int16_t room_scale = 0;
  std::array<Content::ActorModelResourceRef, Content::kActorRecordSlots>
      actor_resources;
  std::vector<std::weak_ptr<const Content::ActorModelResource>> native_actors;
  std::array<std::array<std::shared_ptr<const Content::SeqBank>,
                        Content::kActorSequenceKindCount>,
             Content::kActorRecordSlots>
      actor_sequences;
  std::vector<SequenceRelease> released_sequences;

  std::array<SharedSequenceBank, Content::kSharedSequenceBanks> banks{};
  std::vector<int> texture_frame_resets;
  std::vector<std::string> refusals;

 private:
  std::uintptr_t next_block_ = kFirstBlock;
  std::map<std::uintptr_t, std::vector<std::byte>> blocks_;
  std::map<std::pair<AssetFileTable, std::size_t>, std::uint32_t> tables_;
};

ActorAssetRequest Request(ActorAssetKind kind, int target, int model) {
  ActorAssetRequest request;
  request.kind = static_cast<std::uint8_t>(kind);
  request.target_slot = static_cast<std::int8_t>(target);
  request.model_id = static_cast<std::int16_t>(model);
  return request;
}

constexpr int kWepModel = 12;

// Weapon slot 4 loads model 12 for actor 1 at tag 2 with material 0.
ActorAssetRequest WeaponRequest(FakeAssetHost& host) {
  ActorAssetRequest request =
      Request(ActorAssetKind::kWeaponModelLoad, 4, kWepModel);
  request.destination = host.AddBlock(16);
  request.sub_kind = 1;
  request.texture_slot = 2;
  host.material_palettes = {3, 0};
  host.bone_tag = 5;
  return request;
}

// Weapon slot 5 holds model 12 in texture slot 6; the request shares its
// native definition.
ActorAssetRequest SharedWeaponRequest(FakeAssetHost& host) {
  WeaponAssetRecord source;
  source.bone_count = 2;
  source.actor_id = 1;
  source.model_id = kWepModel;
  source.texture_slot = 6;
  host.weapons[5] = source;
  host.weapon_textures[6].references = 1;
  const auto resource = host.RememberWeaponResource(5);
  ActorAssetRequest request = WeaponRequest(host);
  request.native_weapon = resource->NativeDefinition();
  return request;
}

ActorAssetRequest EffectTextureRequest() {
  ActorAssetRequest request = Request(ActorAssetKind::kEffectTextureLoad, 2, 4);
  request.texture_slot = 0x13;
  return request;
}

ActorAssetRecord ActorWithModel(std::uint16_t model) {
  ActorAssetRecord actor;
  actor.model_id = model;
  return actor;
}

// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the accesses through it.
template <typename T>
T& Required(std::optional<T>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

bool SameClut(const ClutUpload& left, const ClutUpload& right) {
  return left.row == right.row && left.first == right.first &&
         left.count == right.count;
}

// Two colored polygons of 24 bytes: a triangle (0x34) and a quad (0x3C).
std::array<std::byte, 56> ColoredPolygons() {
  std::array<std::byte, 56> polygons{};
  polygons.fill(std::byte{1});
  polygons[11] = std::byte{0x34};
  polygons[24 + 11] = std::byte{0x3C};
  return polygons;
}

// Model 20 has no SHP file; model 0's is 2 sectors at offset 7.
void AddShpTables(FakeAssetHost& host) {
  host.SetTable(AssetFileTable::kShpSectors, 20, 0);
  host.SetTable(AssetFileTable::kShpSectors, 0, 2);
  host.SetTable(AssetFileTable::kShpOffsets, 0, 7);
}

ActorAssetRequest ModellessRequest(FakeAssetHost& host) {
  ActorAssetRequest request =
      Request(ActorAssetKind::kActorModelLoad, 4, Content::kModellessActorId);
  request.destination = host.AddBlock(8);
  request.placement = 0x01020304;
  return request;
}

// Actor 3 loads model 9, which actor 2 holds with texture slots 5 and 6 and a
// four-color palette.
ActorAssetRequest SharedModelRequest(FakeAssetHost& host) {
  ActorAssetRecord peer = ActorWithModel(9);
  peer.holds_texture_slots = true;
  peer.texture_slot = 5;
  peer.texture_slot_count_minus_one = 1;
  peer.palette_words = 4;
  host.actors[2] = peer;
  host.actor_textures[5].references = 1;
  host.actor_textures[6].references = 1;
  const auto resource = host.RememberActorResource(2);
  host.room_scale = 0x1234;
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 3, 9);
  request.native_model = resource->NativeDefinition();
  request.destination = host.AddBlock(8);
  request.sub_kind = 0xFF;
  request.material = 2;
  request.placement = 0xAABB;
  return request;
}

// Loads SharedModelRequest, which binds actors 2 and 3 to one resource, and
// drops the request's reference: the two actors are its only owners.
std::weak_ptr<const Content::ActorModelResource> SharedModelHeldByTwo(
    FakeAssetHost& host) {
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  REQUIRE(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  return host.actor_resources[2];
}

// Releases actor 3, which holds a model block and texture slot 20, and returns
// it as it was.
ActorAssetRecord ReleaseHeldModel(FakeAssetHost& host) {
  ActorAssetRecord actor = ActorWithModel(9);
  actor.model = host.AddBlock(0x40);
  actor.holds_texture_slots = true;
  actor.texture_slot = 20;
  host.actors[3] = actor;
  host.actor_textures[20].references = 1;
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  return actor;
}

// Material 6's sequence is 1 sector at offset 20; material model entry 7 has
// no file and entry 8 is 1 sector at offset 30.
void AddSequenceTables(FakeAssetHost& host) {
  host.SetTable(AssetFileTable::kMaterialSequenceSectors, 6, 1);
  host.SetTable(AssetFileTable::kMaterialSequenceOffsets, 6, 20);
  host.SetTable(AssetFileTable::kMaterialModelSequenceSectors, 7, 0);
  host.SetTable(AssetFileTable::kMaterialModelSequenceSectors, 8, 1);
  host.SetTable(AssetFileTable::kMaterialModelSequenceOffsets, 8, 30);
}

ActorAssetRecord BattleSequenceActor() {
  ActorAssetRecord actor = ActorWithModel(9);
  actor.sequence_model_id = 2;
  actor.common_animation_count = 3;
  return actor;
}
}  // namespace

TEST_CASE("Battle asset requests take the first free slot of the queue",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.requests[0].kind = 1;
  CHECK(Content::FindFreeActorAssetRequest(host) == 1);
  const ActorAssetRequest request =
      Request(ActorAssetKind::kWeaponModelLoad, 4, 9);
  CHECK(Content::QueueActorAssetRequest(host, request) == 1);
  CHECK(host.requests[1] == request);
  REQUIRE(host.queued.size() == 1);
  CHECK(host.queued[0] == request);
  for (ActorAssetRequest& slot : host.requests) {
    slot.kind = 1;
  }
  CHECK(Content::FindFreeActorAssetRequest(host) == -1);
  CHECK(Content::QueueActorAssetRequest(host, request) == -1);
  CHECK(host.queued.size() == 1);
}

TEST_CASE("Battle asset queue dispatch skips empty and undispatched requests",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK(Content::UpdateActorAssetQueue(host) == 0);
  host.requests[0].kind = 5;
  CHECK(Content::UpdateActorAssetQueue(host) == -1);
  host.requests[0].kind = 10;
  CHECK(Content::UpdateActorAssetQueue(host) == -1);
  CHECK(host.processed.empty());
  CHECK(host.finished.empty());
  CHECK(host.requests[0].kind == 10);
}

TEST_CASE("Battle asset queue keeps a pending head and shifts a finished one",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.requests[0] = Request(ActorAssetKind::kActorModelLoad, 0, 1);
  host.requests[1] = Request(ActorAssetKind::kWeaponModelLoad, 0, 2);
  host.requests[14] = Request(ActorAssetKind::kSequenceLoad, 0, 14);
  host.requests[15] = Request(ActorAssetKind::kEffectTextureLoad, 0, 15);
  host.process_result = kAssetPending;
  CHECK(Content::UpdateActorAssetQueue(host) == 1);
  CHECK(host.finished.empty());
  host.process_result = kAssetDone;
  CHECK(Content::UpdateActorAssetQueue(host) == 1);
  CHECK(host.finished == std::vector{0});
  CHECK(host.requests[0].model_id == 2);
  CHECK(host.requests[13].model_id == 14);
  CHECK(host.requests[14].kind == 0);
  CHECK(host.requests[15].model_id == 15);
}

TEST_CASE("Battle asset queue reports a head request the loader refuses",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.requests[0] = Request(ActorAssetKind::kWeaponModelLoad, 0, 2);
  host.process_result = kAssetRefused;
  CHECK(Content::UpdateActorAssetQueue(host) == -1);
  CHECK(host.processed == std::vector{ActorAssetKind::kWeaponModelLoad});
  CHECK(host.finished == std::vector{kAssetRefused});
}

namespace {
constexpr auto kPreviewOwner = Content::kEnemyPreviewActorAssetOwner;

ActorAssetRequest PartRequest(int model) {
  return Request(ActorAssetKind::kWeaponModelParse, 2, model);
}

Content::ActorAssetTicket Submit(FakeAssetHost& host, int model) {
  const std::optional<Content::ActorAssetTicket> ticket =
      Content::SubmitActorAssetRequest(host, PartRequest(model), kPreviewOwner);
  REQUIRE(ticket.has_value());
  if (!ticket) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *ticket;
}

Content::ActorAssetTicket IssueTicket(FakeAssetHost& host) {
  const std::optional<Content::ActorAssetTicket> ticket =
      host.completions.Issue(kPreviewOwner);
  REQUIRE(ticket.has_value());
  if (!ticket) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *ticket;
}

Content::ActorAssetOutcome Outcome(FakeAssetHost& host,
                                   Content::ActorAssetTicket ticket) {
  return Content::FindActorAssetCompletion(host, ticket).outcome;
}

// A ticket's outcome with the loader result it recorded.
std::pair<Content::ActorAssetOutcome, int> Completed(
    FakeAssetHost& host, Content::ActorAssetTicket ticket) {
  const Content::ActorAssetCompletion completion =
      Content::FindActorAssetCompletion(host, ticket);
  return {completion.outcome, completion.result};
}

// The model ids of the occupied request slots, in slot order.
std::vector<int> QueuedModels(const FakeAssetHost& host) {
  std::vector<int> models;
  for (const ActorAssetRequest& slot : host.requests) {
    if (slot.kind != 0) models.push_back(slot.model_id);
  }
  return models;
}

std::ptrdiff_t IssuedTickets(const FakeAssetHost& host) {
  return std::ranges::count_if(
      host.completions.Entries(), [](const Content::ActorAssetCompletion& e) {
        return e.identity.ticket != Content::ActorAssetTicket::kNone;
      });
}

constexpr Content::ActorAssetOwner kActorOwner{.value = 0x201};
}  // namespace

TEST_CASE("Owned asset requests carry their tickets through the queue",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetTicket first = Submit(host, 1);
  ActorAssetRequest second_request = PartRequest(2);
  second_request.shared_model =
      std::make_shared<const Content::ActorModelResource>(ActorWithModel(2),
                                                          nullptr);
  const std::optional<Content::ActorAssetTicket> submitted_second =
      Content::SubmitActorAssetRequest(host, second_request, kPreviewOwner);
  REQUIRE(submitted_second.has_value());
  const Content::ActorAssetTicket second = *submitted_second;
  CHECK(first != second);
  CHECK(host.queued.size() == 2);
  CHECK(host.RequestIdentity(1) ==
        Content::ActorAssetIdentity{.owner = kPreviewOwner, .ticket = second});
  host.process_result = kAssetDone;
  CHECK(Content::UpdateActorAssetQueue(host) == 1);
  // The shift carries the second request's identity to the head.
  CHECK(host.requests[0].model_id == 2);
  CHECK(host.requests[0].shared_model == second_request.shared_model);
  CHECK(host.RequestIdentity(0).ticket == second);
}

TEST_CASE("Owned asset requests complete their tickets with the result",
          "[content-slice][content][actor-assets][asset-ownership]") {
  using Content::ActorAssetOutcome;
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetTicket first = Submit(host, 1);
  const Content::ActorAssetTicket second = Submit(host, 2);
  host.process_result = kAssetPending;
  CHECK(Content::UpdateActorAssetQueue(host) == 1);
  CHECK(Outcome(host, first) == ActorAssetOutcome::kPending);
  host.process_result = kAssetDone;
  CHECK(Content::UpdateActorAssetQueue(host) == 1);
  CHECK(Completed(host, first) ==
        std::pair{ActorAssetOutcome::kLoaded, kAssetDone});
  host.process_result = kAssetRefused;
  CHECK(Content::UpdateActorAssetQueue(host) == -1);
  CHECK(Completed(host, second) ==
        std::pair{ActorAssetOutcome::kFailed, kAssetRefused});
  host.completions.Forget(first);
  CHECK(Outcome(host, first) == ActorAssetOutcome::kUnknown);
  CHECK(Outcome(host, second) == ActorAssetOutcome::kFailed);
}

TEST_CASE(
    "Asset submissions refuse unowned, unownable and unqueueable requests",
    "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK_FALSE(Content::SubmitActorAssetRequest(
      host, PartRequest(1), Content::kUnownedActorAssetOwner));
  ActorAssetRequest bank_load = Request(ActorAssetKind::kSequenceLoad, 1, 1);
  bank_load.sub_kind = 1;
  CHECK_FALSE(Content::SubmitActorAssetRequest(host, bank_load, kPreviewOwner));
  ActorAssetRequest common = Request(ActorAssetKind::kSequenceParse, 0, 1);
  common.sub_kind = 1;
  CHECK_FALSE(Content::SubmitActorAssetRequest(host, common, kPreviewOwner));
  // A material sequence binds into the shared work buffer, not an actor.
  ActorAssetRequest material = Request(ActorAssetKind::kSequenceLoad, 0, 1);
  material.sub_kind = 3;
  CHECK_FALSE(Content::SubmitActorAssetRequest(host, material, kPreviewOwner));
  CHECK(host.refusals ==
        std::vector<std::string>(4, "unownable asset request"));
  for (ActorAssetRequest& slot : host.requests) {
    slot.kind = 1;
  }
  CHECK_FALSE(
      Content::SubmitActorAssetRequest(host, PartRequest(2), kPreviewOwner));
  CHECK(host.queued.empty());
  CHECK(IssuedTickets(host) == 0);
}

TEST_CASE("Asset submissions refuse an owned request that names a destination",
          "[content-slice][content][actor-assets][asset-ownership]") {
  // #48: an owned request's owner provides its record memory.
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRequest addressed = PartRequest(1);
  addressed.destination = host.AddBlock(8);
  CHECK_FALSE(Content::SubmitActorAssetRequest(host, addressed, kPreviewOwner));
  CHECK(host.refusals ==
        std::vector<std::string>{"owned asset request names a destination"});
  CHECK(host.queued.empty());
  CHECK(IssuedTickets(host) == 0);
}

TEST_CASE("Asset submissions own common parses and special sequence loads",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRequest common = Request(ActorAssetKind::kSequenceParse, 0, 1);
  common.sub_kind = 0;
  ActorAssetRequest special = Request(ActorAssetKind::kSequenceLoad, 3, 1);
  special.sub_kind = 5;
  CHECK(Content::SubmitActorAssetRequest(host, common, kPreviewOwner));
  CHECK(Content::SubmitActorAssetRequest(host, special, kPreviewOwner));
  CHECK(host.queued == std::vector{common, special});
  CHECK(IssuedTickets(host) == 2);
  CHECK(host.refusals.empty());
}

TEST_CASE("A full ticket table cancels the tickets no request carries",
          "[content-slice][content][actor-assets][asset-ownership]") {
  using Content::ActorAssetOutcome;
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetTicket queued = Submit(host, 1);
  std::vector<Content::ActorAssetTicket> dropped;
  while (!host.completions.Full()) {
    dropped.push_back(IssueTicket(host));
  }
  // Every entry stays until its owner forgets it.
  CHECK_FALSE(
      Content::SubmitActorAssetRequest(host, PartRequest(2), kPreviewOwner));
  CHECK(host.refusals.back() == "asset ticket table full");
  CHECK(Outcome(host, queued) == ActorAssetOutcome::kPending);
  CHECK(std::ranges::all_of(dropped, [&](Content::ActorAssetTicket ticket) {
    return host.completions.Find(ticket).outcome ==
           ActorAssetOutcome::kCancelled;
  }));
  host.completions.Forget(dropped.front());
  const Content::ActorAssetTicket next = Submit(host, 2);
  CHECK(Outcome(host, next) == ActorAssetOutcome::kPending);
  // A pending ticket whose request a raw slot clear dropped reads cancelled.
  host.ClearRequestKind(0);
  CHECK(Outcome(host, queued) == ActorAssetOutcome::kCancelled);
  CHECK(Outcome(host, next) == ActorAssetOutcome::kPending);
}

TEST_CASE("Cancelling an owner's requests compacts the rest of the queue",
          "[content-slice][content][actor-assets][asset-ownership]") {
  using Content::ActorAssetOutcome;
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK(Content::QueueActorAssetRequest(
            host, Request(ActorAssetKind::kSequenceLoad, 0, 10)) == 0);
  const Content::ActorAssetTicket owned = Submit(host, 11);
  CHECK(Content::QueueActorAssetRequest(
            host, Request(ActorAssetKind::kSequenceLoad, 0, 12)) == 2);
  const Content::ActorAssetTicket last_ticket = IssueTicket(host);
  host.StoreRequest(15, PartRequest(15),
                    {.owner = kPreviewOwner, .ticket = last_ticket});
  CHECK_FALSE(Content::CancelActorAssetRequests(
      host, Content::kUnownedActorAssetOwner));
  CHECK(Content::CancelActorAssetRequests(host, kPreviewOwner));
  CHECK(host.abandoned.empty());
  CHECK(QueuedModels(host) == std::vector{10, 12});
  CHECK(Completed(host, owned) ==
        std::pair{ActorAssetOutcome::kCancelled, kAssetRefused});
  CHECK(Outcome(host, last_ticket) == ActorAssetOutcome::kCancelled);
}

TEST_CASE("Asset request cancellation is scoped to one owner identity",
          "[content-slice][content][actor-assets][asset-ownership]") {
  using Content::ActorAssetOutcome;
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetOwner first_owner{.value = 0x101};
  const Content::ActorAssetOwner second_owner{.value = 0x102};
  const auto first =
      Content::SubmitActorAssetRequest(host, PartRequest(1), first_owner);
  const auto second =
      Content::SubmitActorAssetRequest(host, PartRequest(2), second_owner);
  REQUIRE(first.has_value());
  REQUIRE(second.has_value());

  CHECK(Content::CancelActorAssetRequests(host, first_owner));
  CHECK(Outcome(host, *first) == ActorAssetOutcome::kCancelled);
  CHECK(Outcome(host, *second) == ActorAssetOutcome::kPending);
  CHECK(host.RequestIdentity(0) ==
        Content::ActorAssetIdentity{.owner = second_owner, .ticket = *second});
}

TEST_CASE("Cancelling an owned head abandons its loader or changes nothing",
          "[content-slice][content][actor-assets][asset-ownership]") {
  using Content::ActorAssetOutcome;
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetTicket head = Submit(host, 1);
  CHECK(Content::QueueActorAssetRequest(
            host, Request(ActorAssetKind::kSequenceLoad, 0, 2)) == 1);
  host.abandon_head = false;
  CHECK_FALSE(Content::CancelActorAssetRequests(host, kPreviewOwner));
  CHECK(host.abandoned == std::vector{ActorAssetKind::kWeaponModelParse});
  CHECK(QueuedModels(host) == std::vector{1, 2});
  CHECK(Outcome(host, head) == ActorAssetOutcome::kPending);
  host.abandon_head = true;
  CHECK(Content::CancelActorAssetRequests(host, kPreviewOwner));
  CHECK(QueuedModels(host) == std::vector{2});
  CHECK(host.RequestIdentity(0) == Content::ActorAssetIdentity{});
  CHECK(Outcome(host, head) == ActorAssetOutcome::kCancelled);
}

TEST_CASE("Clearing the asset queue cancels every owned request",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const Content::ActorAssetTicket head = Submit(host, 1);
  CHECK(Content::QueueActorAssetRequest(
            host, Request(ActorAssetKind::kSequenceLoad, 0, 2)) == 1);
  const Content::ActorAssetTicket tail = Submit(host, 3);
  Content::ClearActorAssetQueue(host);
  CHECK(std::ranges::all_of(host.requests, [](const ActorAssetRequest& slot) {
    return slot.kind == 0;
  }));
  CHECK(host.abandoned == std::vector{ActorAssetKind::kWeaponModelParse});
  CHECK(Outcome(host, head) == Content::ActorAssetOutcome::kCancelled);
  CHECK(Outcome(host, tail) == Content::ActorAssetOutcome::kCancelled);
}

TEST_CASE("Ashley auxiliary sequence requests preserve kind and selector",
          "[content-slice][content][actor-assets][semantic-names][sequence]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  Content::QueueAshleyWeaponSequence(host, 0);
  CHECK(host.requests[0].kind == 0);
  Content::QueueAshleyWeaponSequence(host, 9);
  const ActorAssetRequest& request = host.requests[0];
  CHECK(request.kind == 7);
  CHECK(request.target_slot == 0);
  CHECK(request.sub_kind == 3);
  CHECK(request.material == 9);
  CHECK(host.queued.empty());
}

TEST_CASE("Shared actor model lookups retain immutable resources",
          "[content-slice][content][actor-assets][semantic-names][sequence]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  for (std::size_t slot = 0; slot < 4; ++slot) {
    host.actors[slot] = ActorWithModel(7);
  }
  Required(host.actors[0]).model = host.AddBlock(4);
  const auto resource = host.RememberActorResource(0);
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 2, 7);
  request.native_model = resource->NativeDefinition();
  CHECK(Content::FindSharedActorModel(host, request) == 1);
  CHECK(request.shared_model == resource);
  CHECK(request.data == AssetAddress::kNone);
  // An equal copy of the definition is a different body: nothing is shared.
  request.shared_model.reset();
  request.native_model = std::make_shared<const Content::ShpModelDocument>(
      *resource->NativeDefinition());
  request.data = Address(99);
  CHECK(Content::FindSharedActorModel(host, request) == 0);
  CHECK(request.shared_model == nullptr);
  CHECK(request.data == Address(99));
}

TEST_CASE("Model texture offsets move flat polygon UVs and wrap each byte",
          "[content-slice][content][actor-assets]") {
  std::array<std::byte, 36> polygons{};
  polygons[0] = std::byte{0x24};
  std::ranges::fill(std::span(polygons).subspan(10, 6), std::byte{0xF0});
  polygons[16] = std::byte{0x2C};
  std::ranges::fill(std::span(polygons).subspan(28, 8), std::byte{0x05});
  CHECK(Content::OffsetModelTextureCoordinates(polygons, 2, false, 0x20, 1));
  CHECK(polygons[9] == std::byte{0});
  CHECK(polygons[10] == std::byte{0x10});
  CHECK(polygons[11] == std::byte{0xF1});
  CHECK(polygons[15] == std::byte{0xF1});
  CHECK(polygons[28] == std::byte{0x25});
  CHECK(polygons[35] == std::byte{0x06});
  CHECK_FALSE(Content::OffsetModelTextureCoordinates(
      std::span(polygons).first(35), 2, false, 1, 1));
}

TEST_CASE(
    "Model texture offsets move colored UVs and the triangle's first pair",
    "[content-slice][content][actor-assets]") {
  std::array<std::byte, 56> polygons = ColoredPolygons();
  CHECK(Content::OffsetModelTextureCoordinates(polygons, 2, true, 2, 3));
  CHECK(polygons[5] == std::byte{1});
  CHECK(polygons[6] == std::byte{3});
  CHECK(polygons[7] == std::byte{4});
  CHECK(polygons[20] == std::byte{3});
  CHECK(polygons[23] == std::byte{4});
}

TEST_CASE(
    "Model texture offsets move every colored quad UV and refuse a short "
    "buffer",
    "[content-slice][content][actor-assets]") {
  std::array<std::byte, 56> polygons = ColoredPolygons();
  REQUIRE(Content::OffsetModelTextureCoordinates(polygons, 2, true, 2, 3));
  CHECK(polygons[24 + 23] == std::byte{1});
  CHECK(polygons[24 + 24] == std::byte{3});
  CHECK(polygons[24 + 31] == std::byte{4});
  CHECK_FALSE(Content::OffsetModelTextureCoordinates(polygons, 3, true, 0, 0));
}

TEST_CASE("Shared weapon resources do not depend on the source actor slot",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  WeaponAssetRecord model;
  model.model_id = 12;
  host.weapons[5] = model;
  Required(host.weapons[5]).geometry = host.AddBlock(4);
  const auto resource = host.RememberWeaponResource(5);
  for (const std::uint8_t actor : {0, 3}) {
    Required(host.weapons[5]).actor_id = actor;
    for (const int target : {2, 6, 5}) {
      auto request = Request(ActorAssetKind::kWeaponModelLoad, target, 12);
      const auto data = target == 2 ? AssetAddress::kNone : Address(99);
      request.data = data;
      request.native_weapon = resource->NativeDefinition();
      CHECK(Content::FindSharedWeaponModel(host, request) == 1);
      CHECK(request.shared_weapon == resource);
      CHECK(request.data == data);
    }
  }
}

TEST_CASE("Weapon loads finish with the owner's attachment bone",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const int bone_tag = GENERATE(0, 5);
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedWeaponRequest(host);
  host.bone_tag = bone_tag;
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.actor_id == 1);
  CHECK(model.attachment_slot == 2);
  CHECK(model.attachment_bone == host.bone_tag);
  CHECK(model.reserved11 == 64);
  CHECK(host.bone_tag_queries == std::vector{std::pair{1, 2}});
  CHECK(host.refusals.empty());
}

TEST_CASE("Failed weapon attachment lookups never become bone indices",
          "[content-slice][content][actor-assets][weapon-attachment]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedWeaponRequest(host);
  host.bone_tag = -4;
  SECTION("Missing owner") { host.bone_tag = -1; }
  SECTION("Owner lacks the requested tag") {}
  VS::test_support::ChannelWarnings warnings("content");
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.attachment_bone == std::optional<std::uint32_t>{});
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "weapon 4 owner 1 attachment tag 2 refused: lookup status " +
            std::to_string(host.bone_tag)});
}

TEST_CASE("A named shared model selects its palette without an import index",
          "[actor-assets][native-item-appearance]") {
  auto host = std::make_unique<FakeAssetHost>();
  ActorAssetLoadState state;
  auto request = WeaponRequest(*host);
  request.model_id = 0;
  host->material_palettes.clear();
  auto document = std::make_shared<Content::WepModelDocument>();
  document->id = "model.weapon.practice";
  auto& texture = document->wep.texture;
  texture.handle.resize(texture.HandleWords());
  texture.materials[3].resize(texture.MaterialWords());
  WeaponAssetRecord source;
  source.palettes[3].fill(0x2345);
  source.texture_slot = Content::kNoAssetTextureSlot;
  request.shared_weapon =
      std::make_shared<const Content::WeaponModelResource>(source, document);
  request.appearance =
      Content::EquipmentAppearance{document->id, "material.silver"};
  SECTION("native material") {
    REQUIRE(Content::UpdateWeaponModelLoad(*host, state, request) ==
            kAssetDone);
    const auto& model = Required(host->weapons[4]);
    CHECK(model.working_palette.at(texture.HandleWords()) == 0x2345);
    CHECK(host->cluts.size() == 1);
  }
  SECTION("missing palette refuses instead of using an imported colour") {
    request.appearance->palette = "material.unknown";
    CHECK(Content::UpdateWeaponModelLoad(*host, state, request) ==
          kAssetRefused);
    CHECK(host->cluts.empty());
    CHECK_FALSE(host->weapons[4]);
  }
}

TEST_CASE("Weapon material palettes copy the palette and upload the CLUT",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  WeaponAssetRecord model;
  model.double_clut = true;
  model.palette_slot_offset = 5;
  model.palettes[1].fill(0x1234);
  host.weapons[3] = model;
  host.material_palettes = {1, 9};
  CHECK(Content::LoadWeaponMaterialPalette(host, 3, 0));
  const WeaponAssetRecord& loaded = Required(host.weapons[3]);
  CHECK(loaded.working_palette[31] == 0);
  CHECK(loaded.working_palette[32] == 0x1234);
  CHECK(loaded.upload_palette[95] == 0x1234);
  REQUIRE(host.cluts.size() == 1);
  CHECK(SameClut(host.cluts[0], {.row = 6, .first = 208, .count = 96}));
}

TEST_CASE("Weapon material palettes refuse materials without a palette",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.weapons[3] = WeaponAssetRecord{};
  host.material_palettes = {1, 9};
  CHECK_FALSE(Content::LoadWeaponMaterialPalette(host, 3, 1));
  CHECK(Required(host.weapons[3]).material == 1);
  CHECK_FALSE(Content::LoadWeaponMaterialPalette(host, 3, 0x12));
  CHECK(Required(host.weapons[3]).material == 2);
  CHECK_FALSE(Content::LoadWeaponMaterialPalette(host, 7, 0));
  CHECK(host.cluts.empty());
  CHECK(host.refusals == std::vector<std::string>{"weapon material palette",
                                                  "weapon material palette",
                                                  "weapon palette record"});
}

TEST_CASE("Weapon releases drop texture references",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  WeaponAssetRecord model;
  model.bone_count = 2;
  model.actor_id = 1;
  model.model_id = 12;
  model.texture_slot = 6;
  model.wide_texture = true;
  host.weapons[5] = model;
  host.weapon_textures[6].references = 2;
  host.weapon_textures[7].references = 1;
  CHECK(Content::ReleaseWeaponModel(host, 5) == 0);
  CHECK(host.low_frees.empty());
  CHECK(host.weapon_textures[6].references == 1);
  CHECK(host.weapon_textures[7].references == 0);
  CHECK(host.cleared_weapons == std::vector{5});
}

TEST_CASE("Weapon releases refuse an empty or out of range slot",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK(Content::ReleaseWeaponModel(host, 5) == -1);
  CHECK(Content::ReleaseWeaponModel(host, 25) == -1);
  CHECK(host.refusals == std::vector<std::string>{"weapon slot"});
  CHECK(host.cleared_weapons.empty());
}

TEST_CASE("Weapon releases retain shared definitions until the last owner",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedWeaponRequest(host);
  std::weak_ptr<const Content::WeaponModelResource> resource =
      host.weapon_resources[5];
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  request.shared_weapon.reset();
  CHECK(host.weapon_textures[6].references == 2);
  CHECK(Content::ReleaseWeaponModel(host, 5) == 0);
  CHECK_FALSE(resource.expired());
  CHECK(Content::ReleaseWeaponModel(host, 4) == 0);
  CHECK(resource.expired());
  CHECK(host.weapon_textures[6].references == 0);
  CHECK(host.low_frees.empty());
  CHECK(host.cleared_weapons == std::vector{5, 4});
}

TEST_CASE("Actor model loads fall back to model zero's SHP file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpTables(host);
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 3, 20);
  const auto source = Content::ResolveActorModelSource(host, request);
  CHECK(request.model_id == 0);
  REQUIRE(source.has_value());
  if (!source) return;
  CHECK(source->sector == 95007);
  CHECK(source->bytes == 4096);
}

namespace {

void ImportModelTables(FakeAssetHost& host,
                       const VS::Extract::SourceFile& battle) {
  if (battle.bytes.size() < 0x80161) FAIL("missing source SHP tables");
  for (std::size_t index = 0; index < 256; ++index) {
    host.SetTable(
        AssetFileTable::kShpOffsets, index,
        VS::Extract::source_bytes::Read(battle.bytes, 0x7FE60 + index * 2, 2));
  }
  for (std::size_t index = 0; index <= 256; ++index) {
    host.SetTable(
        AssetFileTable::kShpSectors, index,
        VS::Extract::source_bytes::Read(battle.bytes, 0x80060 + index, 1));
  }
}

void CheckImportedModelRead(
    FakeAssetHost& host, std::uint8_t model,
    const VS::Extract::ImportedEnemyActorBinding& imported,
    std::span<const Content::DataStore::Entry> files,
    const Content::ConversionManifest& manifest) {
  CAPTURE(model);
  if (!imported.secondary_source) FAIL("missing imported secondary source");
  const auto file = std::ranges::find(files, *imported.secondary_source,
                                      &Content::DataStore::Entry::path);
  if (file == files.end()) FAIL("imported source has no file entry");
  auto request = Request(ActorAssetKind::kActorModelLoad, 3, model + 1);
  const auto source = Content::ResolveActorModelSource(host, request);
  if (!source) FAIL("native model selection named no source file");
  CHECK(source->sector == static_cast<std::int32_t>(file->lba));
  CHECK(source->bytes ==
        static_cast<std::int32_t>(file->SectorCount() *
                                  Content::DataStore::kDataSectorBytes));
  const auto* output =
      manifest.FindSource(Content::kShpModelConverterName, file->path);
  if (output == nullptr) FAIL("imported source has no model output");
  CHECK(imported.actor.secondary_body == output->id);
}

std::size_t CheckImportedZoneBodies(
    FakeAssetHost& host, const Content::ZndFile& zone,
    const VS::Extract::SourceFile& battle,
    const VS::Extract::SourceFile& executable,
    std::span<const Content::DataStore::Entry> files,
    const Content::ConversionManifest& manifest) {
  if (executable.bytes.size() < 0x40788) FAIL("missing source actor policy");
  std::size_t secondary = 0;
  for (std::size_t slot = 0; slot < zone.enemies.size(); ++slot) {
    const auto& enemy = zone.enemies[slot];
    if (auto valid = Content::CheckZoneReservedBytes(enemy.data, slot);
        !valid) {
      FAIL(valid.error());
    }
    const auto model = std::to_integer<std::uint8_t>(enemy.data[2]);
    const auto imported =
        VS::test_support::Required(VS::Extract::ImportEnemyActorBinding(
            battle, executable, files, manifest, model));
    const bool expected =
        model != 0x7F && executable.bytes[0x40688 + model] != std::byte{0};
    CHECK(imported.actor.secondary_body.has_value() == expected);
    if (!expected) continue;
    ++secondary;
    CheckImportedModelRead(host, model, imported, files, manifest);
  }
  return secondary;
}

}  // namespace

TEST_CASE("Enemy body import follows native SHP selection without byte wrap",
          "[enemy-actor-import]") {
  const auto model =
      GENERATE(std::uint8_t{3}, std::uint8_t{0xFE}, std::uint8_t{0xFF});
  const bool fallback = GENERATE(false, true);
  VS::Extract::SourceFile battle{.path = "BATTLE/BATTLE.PRG",
                                 .bytes = std::vector<std::byte>(0x80161)};
  VS::Extract::SourceFile executable{.path = "SLUS_010.40",
                                     .bytes = std::vector<std::byte>(0x40788)};
  executable.bytes[0x40688 + model] = std::byte{0x80};
  battle.bytes[0x80060] = std::byte{2};
  Put16(battle.bytes, 0x7FE60, 7);
  const auto selected = std::size_t{model} + 1;
  battle.bytes[0x80060 + selected] = fallback ? std::byte{0} : std::byte{3};
  if (selected < 256) Put16(battle.bytes, 0x7FE60 + selected * 2, 31);
  const std::array files{
      Content::DataStore::Entry{
          .path = "OBJ/D0.SHP", .lba = 95007, .size = 4096, .form = "raw"},
      Content::DataStore::Entry{
          .path = "OBJ/A4.SHP", .lba = 95031, .size = 6144, .form = "raw"}};
  const auto owner = std::make_unique<FakeAssetHost>();
  ImportModelTables(*owner, battle);
  const auto manifest = VS::test_support::DiscPathModelManifest(files);
  const auto imported = VS::Extract::ImportEnemyActorBinding(
      battle, executable, files, manifest, model);
  if (selected == 256 && !fallback) {
    ActorAssetLoadState state;
    auto request = Request(ActorAssetKind::kActorModelLoad, 3, 256);
    CHECK(Content::UpdateActorModelLoad(*owner, state, request) ==
          kAssetRefused);
    CHECK_FALSE(imported.has_value());
    return;
  }
  if (!imported) FAIL(imported.error());
  CheckImportedModelRead(*owner, model, *imported, files, manifest);
  CHECK(imported->actor.legacy_model_id == model);
  CHECK(imported->actor.secondary_body ==
        (fallback ? "model.obj.d0" : "model.obj.a4"));
}

TEST_CASE("Every original enemy body binding resolves its native source read",
          "[enemy-actor-import][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto disc = models->parent_path();
  const auto files = VS::test_support::Required(
      Content::DataStore::LoadManifest(disc.parent_path()));
  const auto conversions = VS::test_support::Required(
      Content::LoadConversionManifest(disc.parent_path()));
  if (!conversions) FAIL("Missing conversion manifest");
  const VS::Extract::SourceFile battle{
      .path = "BATTLE/BATTLE.PRG",
      .bytes = VS::test_support::ReadModel(disc / "BATTLE" / "BATTLE.PRG")};
  const VS::Extract::SourceFile executable{
      .path = "SLUS_010.40",
      .bytes = VS::test_support::ReadModel(disc / "SLUS_010.40")};
  const auto owner = std::make_unique<FakeAssetHost>();
  ImportModelTables(*owner, battle);
  std::size_t zones = 0;
  std::size_t enemies = 0;
  std::size_t secondary = 0;
  for (const auto& entry : std::filesystem::directory_iterator(disc / "MAP")) {
    if (entry.path().extension() != ".ZND") continue;
    CAPTURE(entry.path().filename().string());
    const auto zone = VS::test_support::Required(
        Content::DecodeZndFile(VS::test_support::ReadModel(entry.path())));
    ++zones;
    enemies += zone.enemies.size();
    secondary += CheckImportedZoneBodies(*owner, zone, battle, executable,
                                         files, *conversions);
  }
  CHECK(zones == 256);
  CHECK(enemies == 455);
  CHECK(secondary > 0);
}

namespace {
void ImportSpecialTables(FakeAssetHost& host,
                         const VS::Extract::SourceFile& battle) {
  if (battle.bytes.size() < 0x80728) FAIL("missing special bank source tables");
  for (std::size_t index = 0; index < 44; ++index) {
    host.SetTable(
        AssetFileTable::kMaterialModelSequenceOffsets, index,
        VS::Extract::source_bytes::Read(battle.bytes, 0x806A8 + index * 2, 2));
    host.SetTable(
        AssetFileTable::kMaterialModelSequenceSectors, index,
        VS::Extract::source_bytes::Read(battle.bytes, 0x806FC + index, 1));
  }
}

void CheckImportedAnimationRead(
    FakeAssetHost& host,
    const VS::Extract::ImportedEnemyAnimationBinding& imported,
    std::span<const Content::DataStore::Entry> files,
    const Content::ConversionManifest& manifest, std::uint8_t category,
    std::uint8_t selected) {
  if (!imported.source || !imported.animation) {
    FAIL("Missing animation binding");
  }
  CHECK_FALSE(imported.refuse_animation);
  const auto file = std::ranges::find(files, *imported.source,
                                      &Content::DataStore::Entry::path);
  if (file == files.end()) FAIL("Missing bound animation source");
  auto request = Request(ActorAssetKind::kSequenceLoad, 3, selected & 15);
  request.sub_kind = 5;
  request.material = category;
  const auto source = Content::ResolveMaterialSequenceSource(host, request);
  if (!source) FAIL("No native special-animation source");
  CHECK(source->sector == static_cast<std::int32_t>(file->lba));
  CHECK(source->bytes ==
        static_cast<std::int32_t>(file->SectorCount() *
                                  Content::DataStore::kDataSectorBytes));
  const auto* output =
      manifest.FindSource(Content::kSeqAnimationConverterName, file->path);
  if (output == nullptr) FAIL("Missing bound animation output");
  CHECK(*imported.animation == output->id);
}

Content::ActorArchetypeDefinition SpecialAnimationFixture() {
  auto body = std::make_shared<Content::ShpModelDocument>();
  body->sequence_bank_ids.special[1] = "animation.obj.a4_sp2";
  body->sequences.push_back(
      {.id = "animation.obj.a4_sp2",
       .animation = {.source = "OBJ/A4_SP2.SEQ",
                     .source_sha256 = std::string(64, 'a'),
                     .file = {}}});
  Content::ActorArchetypeDefinition archetype;
  archetype.id = "archetype.fixture";
  archetype.header.model_id = 2;
  archetype.body = std::move(body);
  return archetype;
}

void CheckRefusedAnimationRead(FakeAssetHost& host, std::uint8_t category,
                               std::uint8_t selection) {
  const auto before = Required(host.actors[3]);
  for (int repeat = 0; repeat < 2; ++repeat) {
    ActorAssetLoadState state;
    auto request = Request(ActorAssetKind::kSequenceLoad, 3, selection & 15);
    request.sub_kind = 5;
    request.material = category;
    host.refusals.clear();
    CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
          kAssetRefused);
    CHECK(host.actors[3] == before);
    CHECK(host.refusals == std::vector<std::string>{
                               "special sequence slot with no source bank"});
  }
}
}  // namespace

TEST_CASE("Enemy animation import preserves zero as no replacement bank",
          "[enemy-animation-import]") {
  const auto selected =
      GENERATE(std::uint8_t{0}, std::uint8_t{0x10}, std::uint8_t{0xF0});
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, {}, {}, 2, 2, 141,
          selected));
  CHECK_FALSE(imported.animation);
  CHECK_FALSE(imported.source);
  CHECK_FALSE(imported.refuse_animation);
}

TEST_CASE("Enemy animation import follows body banks and copied selection bits",
          "[enemy-animation-import]") {
  const auto selected = GENERATE(std::uint8_t{2}, std::uint8_t{0x92});
  const auto action =
      GENERATE(std::uint16_t{0}, std::uint16_t{141}, std::uint16_t{183},
               std::uint16_t{184}, std::uint16_t{223});
  const auto archetype = SpecialAnimationFixture();
  const std::array files{Content::DataStore::Entry{
      .path = "OBJ/A4_SP2.SEQ", .lba = 7000, .size = 4096, .form = "raw"}};
  const auto manifest = VS::test_support::DiscPathModelManifest(files);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, files, manifest,
          archetype, 9, 7, action, selected));
  const auto host = std::make_unique<FakeAssetHost>();
  auto actor = ActorWithModel(9);
  actor.special_sequence_lbas[1] = 7000;
  actor.special_sequence_sizes[1] = 4096;
  host->actors[3] = actor;
  CheckImportedAnimationRead(*host, imported, files, manifest, 7, selected);
}

TEST_CASE("Model-two animation import uses weapon category and native fallback",
          "[enemy-animation-import]") {
  const bool fallback = GENERATE(false, true);
  VS::Extract::SourceFile battle{.path = "BATTLE/BATTLE.PRG",
                                 .bytes = std::vector<std::byte>(0x80728)};
  // Category 7 slot 2 differs from category 2's explicit fallback.
  battle.bytes[0x806FC + 7 * 4 + 2] = fallback ? std::byte{0} : std::byte{3};
  Put16(battle.bytes, 0x806A8 + (7 * 4 + 2) * 2, 7);
  battle.bytes[0x806FC + 2 * 4] = std::byte{2};
  Put16(battle.bytes, 0x806A8 + (2 * 4) * 2, 31);
  const std::array files{Content::DataStore::Entry{.path = "OBJ/A4_SP3.SEQ",
                                                   .lba = 0x1943E + 7,
                                                   .size = 6144,
                                                   .form = "raw"},
                         Content::DataStore::Entry{.path = "OBJ/A4_SP1.SEQ",
                                                   .lba = 0x1943E + 31,
                                                   .size = 4096,
                                                   .form = "raw"}};
  const auto manifest = VS::test_support::DiscPathModelManifest(files);
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          battle, files, manifest, {}, 2, 7, 141, 3));
  const auto host = std::make_unique<FakeAssetHost>();
  ImportSpecialTables(*host, battle);
  host->actors[3] = ActorWithModel(2);
  CheckImportedAnimationRead(*host, imported, files, manifest, 7, 3);
  CHECK(imported.source == (fallback ? "OBJ/A4_SP1.SEQ" : "OBJ/A4_SP3.SEQ"));
}

TEST_CASE("Enemy animation import refuses missing banks and source reads",
          "[enemy-animation-import]") {
  const auto failure = GENERATE("body", "slot", "bank", "action", "category",
                                "category-slot", "table", "fallback", "file");
  auto archetype = SpecialAnimationFixture();
  VS::Extract::SourceFile battle{.path = "BATTLE/BATTLE.PRG",
                                 .bytes = std::vector<std::byte>(0x80728)};
  std::uint8_t model = 9;
  std::uint8_t category = 2;
  std::uint8_t selection = 2;
  std::uint16_t action = 141;
  CAPTURE(failure);
  if (std::string_view(failure) == "body") {
    archetype.body.reset();
  } else if (std::string_view(failure) == "slot") {
    selection = 5;
  } else if (std::string_view(failure) == "bank") {
    auto body = std::make_shared<Content::ShpModelDocument>(*archetype.body);
    body->sequences.clear();
    archetype.body = std::move(body);
  } else {
    model = 2;
    if (std::string_view(failure) == "action") action = 256;
    if (std::string_view(failure) == "category") category = 11;
    if (std::string_view(failure) == "category-slot") selection = 5;
    if (std::string_view(failure) == "table") battle.bytes.clear();
    if (std::string_view(failure) == "file") {
      battle.bytes[0x806FC + 2 * 4] = std::byte{2};
    }
  }
  const auto refused = VS::Extract::ImportEnemyAnimationBinding(
      battle, {}, {}, archetype, model, category, action, selection);
  if (refused) FAIL("Invalid source animation accepted");
  CHECK_FALSE(refused.error().empty());
}

TEST_CASE(
    "Weapon-category animation import requires the exact source file read",
    "[enemy-animation-import]") {
  const auto mismatch = GENERATE("extent", "lba", "extension", "form");
  VS::Extract::SourceFile battle{.path = "BATTLE/BATTLE.PRG",
                                 .bytes = std::vector<std::byte>(0x80728)};
  battle.bytes[0x806FC + 2 * 4] = std::byte{2};
  Content::DataStore::Entry file{
      .path = "OBJ/A4_SP1.SEQ", .lba = 0x1943E, .size = 4096, .form = "raw"};
  if (std::string_view(mismatch) == "extent") file.size = 6144;
  if (std::string_view(mismatch) == "lba") ++file.lba;
  if (std::string_view(mismatch) == "extension") file.path = "OBJ/A4_SP1.SHP";
  if (std::string_view(mismatch) == "form") file.form = "mode2";
  const std::array files{file};
  const auto manifest = VS::test_support::DiscPathModelManifest(files);
  const auto refused = VS::Extract::ImportEnemyAnimationBinding(
      battle, files, manifest, {}, 2, 2, 141, 1);
  if (refused) FAIL("Unmatched special animation source was accepted");
  CHECK(refused.error().contains("no extracted .SEQ file's read"));
}

TEST_CASE("Enemy animation import excludes selectors unused by presentation",
          "[enemy-animation-import]") {
  const auto action = GENERATE(std::uint16_t{1}, std::uint16_t{140},
                               std::uint16_t{224}, std::uint16_t{255});
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, {}, {}, 9, 2, action,
          1));
  CHECK_FALSE(imported.animation);
  CHECK_FALSE(imported.source);
  CHECK_FALSE(imported.refuse_animation);
  auto world = std::make_unique<VS::test_support::presentation::World>();
  world->Current().queue.at(0).data.action = action;
  world->Current().queue.at(0).data.primary.actor = 3;
  world->models[3] = 1;
  world->presentation.at(action) = action != 1;
  REQUIRE(VS::Battle::StartActionPresentation(*world));
  CHECK(world->assets.empty());
}

TEST_CASE(
    "Empty source banks preserve refusal but missing references still fail",
    "[enemy-animation-import]") {
  const auto bytes =
      GENERATE(std::uint16_t{0}, std::uint16_t{2047}, std::uint16_t{2048});
  auto archetype = SpecialAnimationFixture();
  auto body = std::make_shared<Content::ShpModelDocument>(*archetype.body);
  body->sequence_bank_ids.special[1].reset();
  body->shp.layout.special_sequence_sizes[1] = bytes;
  archetype.body = std::move(body);
  const auto imported = VS::Extract::ImportEnemyAnimationBinding(
      {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, {}, archetype, 9, 2, 165,
      2);
  if (bytes >= 2048) {
    if (imported) FAIL("Missing declared special bank was accepted");
    CHECK(imported.error().contains("missing special-animation slot"));
    return;
  }
  if (!imported) FAIL(imported.error());
  CHECK(imported->refuse_animation);
  CHECK_FALSE(imported->animation);
  CHECK_FALSE(imported->source);
  const auto host = std::make_unique<FakeAssetHost>();
  auto actor = ActorWithModel(9);
  actor.special_sequence_sizes[1] = bytes;
  host->actors[3] = actor;
  CheckRefusedAnimationRead(*host, 2, 2);
}

namespace {
struct AnimationBindingCounts {
  std::size_t selected = 0;
  std::size_t empty_actions = 0;
  std::size_t refused = 0;
  std::size_t unused = 0;
};

const Content::DataStore& AnimationSourceStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  REQUIRE(Content::DataStore::OpenShared(models->parent_path().parent_path()));
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) FAIL("Missing source store");
  return *store;
}

void CheckUnboundSourceAnimation(
    FakeAssetHost& host, const Content::ZoneEnemyRecord& enemy,
    const VS::Actors::LimbActionInit& action, std::uint8_t category,
    const VS::Extract::ImportedEnemyAnimationBinding& imported) {
  CHECK_FALSE(imported.source);
  if (!imported.refuse_animation) {
    CHECK(action.action_id == 1);
    return;
  }
  CHECK(enemy.id == "enemy.map.zone097.02");
  CHECK(action.action_id == 165);
  CheckRefusedAnimationRead(host, category, action.effect_model);
}

void CheckImportedAnimationResource(
    const Content::DataStore& store,
    const Content::ActorArchetypeDefinition& archetype,
    const std::optional<std::string>& animation) {
  if (!animation) FAIL("Missing selected native bank");
  const auto bank = VS::test_support::Required(
      Content::LoadCharacterAnimationDefinition(store, *animation));
  const auto valid =
      Content::ValidateActorAnimationBinding(archetype, bank->animation.file);
  if (!valid) FAIL(valid.error());
}

ActorAssetRecord AnimationSourceActor(
    const Content::ActorArchetypeDefinition& archetype, std::uint8_t model) {
  if (!archetype.body) FAIL("Missing source body");
  auto actor = ActorWithModel(model);
  const auto layout = Content::ShpLayoutJson(archetype.body->shp.layout);
  for (std::size_t index = 0; index < actor.special_sequence_lbas.size();
       ++index) {
    actor.special_sequence_lbas[index] =
        layout.at("special_sequence_lbas").at(index).get<std::uint32_t>();
    actor.special_sequence_sizes[index] =
        layout.at("special_sequence_sizes").at(index).get<std::uint16_t>();
  }
  return actor;
}

void CheckEnemyAnimationBindings(FakeAssetHost& host,
                                 const VS::Extract::SourceFile& battle,
                                 const Content::DataStore& store,
                                 const Content::ZoneEnemyRecord& enemy,
                                 AnimationBindingCounts& counts) {
  const auto source = std::bit_cast<VS::Actors::CharacterInit>(enemy.data);
  const auto archetype = VS::test_support::Required(
      Content::LoadActorArchetypeDefinition(store, enemy.archetype));
  const auto model = static_cast<std::uint8_t>(source.model_id);
  const auto category =
      static_cast<std::uint8_t>(source.weapon.blade.weapon_model_id != 0
                                    ? source.weapon.blade.category
                                    : Content::kBareHandsWeaponCategory);
  host.actors[3] = AnimationSourceActor(*archetype, model);
  for (const auto& limb : source.limbs) {
    for (const auto& action : limb.actions) {
      if ((action.effect_model & 15) == 0) continue;
      ++counts.selected;
      if (action.action_id == 0) ++counts.empty_actions;
      const auto* manifest = store.Conversions();
      if (manifest == nullptr) FAIL("Missing conversion manifest");
      const auto imported =
          VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
              battle, store.Entries(), *manifest, *archetype, model, category,
              action.action_id, action.effect_model));
      if (!imported.animation) {
        if (imported.refuse_animation) {
          ++counts.refused;
        } else {
          ++counts.unused;
        }
        CheckUnboundSourceAnimation(host, enemy, action, category, imported);
        continue;
      }
      CheckImportedAnimationRead(host, imported, store.Entries(), *manifest,
                                 category, action.effect_model);
      CheckImportedAnimationResource(store, *archetype, imported.animation);
    }
  }
}

void CheckZoneAnimationBindings(FakeAssetHost& host,
                                const VS::Extract::SourceFile& battle,
                                const Content::DataStore& store,
                                const Content::ZoneRecord& zone,
                                AnimationBindingCounts& counts) {
  const std::string path = Content::ZoneFilePath(zone.legacy_zone);
  const auto* file = store.Find(path);
  if (file == nullptr) FAIL("Missing original zone");
  const auto original = VS::test_support::Required(
      Content::DecodeZndFile(VS::test_support::ReadModel(store.FileOf(*file))));
  REQUIRE(zone.enemies.size() == original.enemies.size());
  for (std::size_t index = 0; index < zone.enemies.size(); ++index) {
    const auto& enemy = zone.enemies.at(index);
    CAPTURE(enemy.id);
    CHECK(enemy.data == original.enemies.at(index).data);
    CheckEnemyAnimationBindings(host, battle, store, enemy, counts);
  }
}
}  // namespace

TEST_CASE(
    "Original enemy animation bindings match native reads and typed banks",
    "[enemy-animation-import][extract]") {
  Content::DataStore::ScopedOverride restore;
  const auto& store = AnimationSourceStore();
  // The templates are import-only (#199); read them from the zone files.
  const auto zones = VS::test_support::Required(
      VS::Extract::ReadSourceZoneTemplates(store.Root(), store.Entries()));
  const auto battle = VS::test_support::Required(
      VS::Extract::ReadSource(store.Root(), "BATTLE/BATTLE.PRG"));
  const auto host = std::make_unique<FakeAssetHost>();
  ImportSpecialTables(*host, battle);
  AnimationBindingCounts counts;
  for (const auto& zone : zones) {
    CheckZoneAnimationBindings(*host, battle, store, zone, counts);
  }
  CHECK(zones.size() == 256);
  CHECK(counts.selected == 211);
  CHECK(counts.empty_actions == 2);
  CHECK(counts.refused == 2);
  CHECK(counts.unused == 4);
}

TEST_CASE("Actor model loads refuse a model missing from the SHP table",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpTables(host);
  ActorAssetRequest missing = Request(ActorAssetKind::kActorModelLoad, 3, 30);
  CHECK_FALSE(Content::ResolveActorModelSource(host, missing).has_value());
  CHECK(host.refusals == std::vector<std::string>{"actor model file table"});
  // The loader reads no SHP file: a body without a definition is refused.
  ActorAssetLoadState state;
  CHECK(Content::UpdateActorModelLoad(host, state, missing) == kAssetRefused);
  CHECK(host.refusals.back() == "actor model needs a native definition");
}

namespace {
ActorAssetRequest PrepareNativeTextureReload(FakeAssetHost& host,
                                             bool fallback) {
  host.native_reload_supported = true;
  host.actors[0] = ActorWithModel(0);
  Required(host.actors[0]).texture_slot = 0;
  Required(host.actors[0]).holds_texture_slots = true;
  host.actor_textures[0].references = 2;
  host.origins.resize(std::size_t{Content::kActorTextureSlots} * 4);
  host.rows.resize(Content::kActorTextureSlots);
  if (fallback) {
    for (int slot = 1; slot < 12; ++slot) {
      host.actor_textures.at(Index(slot)).references = 1;
    }
  }
  auto definition = std::make_shared<Content::ShpModelDocument>();
  definition->shp.texture = Content::ShpTexture{
      .width_byte = 4,
      .height_byte = 32,
      .palette_words = 16,
      .palettes = std::vector<std::uint16_t>(32, 0x7FFF),
      .pixels = std::vector<std::uint8_t>(std::size_t{8} * 64, 1)};
  auto request = Request(ActorAssetKind::kActorModelLoad, 0, 6);
  request.native_model = std::move(definition);
  return request;
}
}  // namespace

TEST_CASE("Refused native texture commits release only their new reservation",
          "[actor-assets][native-texture-reload]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  const bool fallback = GENERATE(false, true);
  auto request = PrepareNativeTextureReload(host, fallback);
  ActorAssetLoadState state;
  REQUIRE(Content::UpdateActorModelLoad(host, state, request) == kAssetPending);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetRefused);
  CHECK(Required(host.actors[0]).texture_slot == 0);
  CHECK(host.actor_textures[0].references == 2);
  CHECK(host.actor_textures[fallback ? 20 : 1].references == 0);
  CHECK(host.images.empty());
  CHECK(host.cluts.empty());
  CHECK(host.retired_pages.size() == (fallback ? 1U : 0U));
  CHECK(host.refusals ==
        std::vector<std::string>{
            "native actor texture replacement is unsupported"});
}

TEST_CASE("Modelless actors are placed in the room without a model file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = ModellessRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  const ActorAssetRecord& actor = Required(host.actors[4]);
  CHECK(actor.model_id == 0x7F);
  CHECK(actor.slot == 4);
  CHECK(actor.occupancy_radius == 0x40);
  CHECK(actor.occupancy_height == 10000);
  CHECK(host.actor_resources[4] == nullptr);
}

TEST_CASE("Modelless actors reset their motion and take placement mode one",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = ModellessRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  CHECK(host.motion_resets == std::vector{4});
  REQUIRE(host.placements.size() == 1);
  CHECK(host.placements[0].placement == 0x01020304);
  CHECK(host.placements[0].mode == 1);
}

TEST_CASE("Shared actor models bind the immutable resource and retain textures",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  CHECK(host.refusals.empty());
  CHECK(request.shared_model == host.actor_resources[2]);
  CHECK(host.actor_resources[3] == host.actor_resources[2]);
  CHECK(request.data == AssetAddress::kNone);
  CHECK(host.actor_textures[5].references == 2);
  CHECK(host.actor_textures[6].references == 2);
}

TEST_CASE("Shared actor models bind the actor to the native model",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  const ActorAssetRecord& actor = Required(host.actors[3]);
  CHECK(actor.model == AssetAddress::kNone);
  CHECK(actor.native_model == request.native_model);
  REQUIRE(host.bound_native_textures.size() == 1);
  CHECK(host.bound_native_textures[0].first == 3);
  CHECK(actor.scale == 0x1234);
  CHECK(actor.attach_parent == 0xFF);
}

TEST_CASE("Shared actor models place the actor and publish its palettes",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  const int target = GENERATE(3, Content::kActorRecordSlots - 1);
  request.target_slot = static_cast<std::int8_t>(target);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  REQUIRE(host.placements.size() == 1);
  CHECK(host.placements[0].mode == 2);
  CHECK(host.cluts.empty());
  using enum Content::ActorPaletteRole;
  // The last slot publishes only into its companion's alternate palette.
  const auto expected =
      target == 3 ? std::vector<ActorPalettePublication>{{3, kNormal, 4},
                                                         {3, kAlternate, 4}}
                  : std::vector<ActorPalettePublication>{{1, kAlternate, 4}};
  CHECK(host.actor_palettes == expected);
}

TEST_CASE("Actor model releases free the model and texture slots",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const ActorAssetRecord actor = ReleaseHeldModel(host);
  CHECK(host.low_frees == std::vector{actor.model});
  CHECK(host.actor_textures[20].references == 0);
  REQUIRE(host.retired_pages.size() == 1);
  CHECK(host.retired_pages[0].first == 31);
  CHECK(host.cleared_actors == std::vector{3});
}

TEST_CASE("Actor model releases free the embedded, common and battle sequences",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  static_cast<void>(ReleaseHeldModel(host));
  using Content::ActorSequenceKind;
  REQUIRE(host.released_sequences.size() == 3);
  CHECK(host.released_sequences[0].kind == ActorSequenceKind::kEmbedded);
  CHECK(host.released_sequences[1].kind == ActorSequenceKind::kCommon);
  CHECK(host.released_sequences[2].kind == ActorSequenceKind::kBattle);
}

TEST_CASE("Typed actor model release stops its native sound bank once",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord first = ActorWithModel(9);
  ActorAssetRecord second = ActorWithModel(9);
  auto definition = std::make_shared<Content::ShpModelDocument>();
  definition->shp.sound = {std::byte{1}};
  const auto resource =
      std::make_shared<const Content::ActorModelResource>(first, definition);
  host.actors[3] = first;
  host.actors[4] = second;
  host.actor_resources[3] = resource;
  host.actor_resources[4] = resource;

  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(host.stopped_native_sounds.empty());
  CHECK(Content::ReleaseActorModel(host, 4) == 0);
  CHECK(host.stopped_native_sounds == std::vector{4});
}

TEST_CASE("Actor model releases refuse an empty or out of range slot",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK(Content::ReleaseActorModel(host, 3) == -1);
  CHECK(Content::ReleaseActorModel(host, 17) == -1);
  CHECK(host.refusals.empty());
  CHECK(host.cleared_actors.empty());
}

TEST_CASE(
    "Actor model releases retain immutable resources until their last owner",
    "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const std::weak_ptr<const Content::ActorModelResource> resource =
      SharedModelHeldByTwo(host);
  CHECK(Content::ReleaseActorModel(host, 2) == 0);
  CHECK(host.stopped_native_sounds.empty());
  CHECK_FALSE(resource.expired());
  ActorAssetRecord modelless = ActorWithModel(0x7F);
  host.actors[6] = modelless;
  CHECK(Content::ReleaseActorModel(host, 6) == 0);
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(host.stopped_native_sounds == std::vector{3});
  CHECK(resource.expired());
}

TEST_CASE("Actor model releases of a shared resource free no heap block",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  static_cast<void>(SharedModelHeldByTwo(host));
  CHECK(Content::ReleaseActorModel(host, 2) == 0);
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(host.low_frees.empty());
  CHECK(host.actor_textures[5].references == 0);
  CHECK(host.actor_textures[6].references == 0);
  CHECK(host.cleared_actors == std::vector{2, 3});
}

TEST_CASE("Battle sequence loads end at once without a sequence file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = ActorWithModel(9);
  actor.battle_sequence_sizes[3] = 0x7FF;
  host.actors[3] = actor;
  ActorAssetLoadState state;
  ActorAssetRequest empty = Request(ActorAssetKind::kSequenceLoad, 3, 3);
  CHECK(Content::UpdateActorSequenceLoad(host, state, empty) == kAssetDone);
  CHECK(host.refusals.empty());
  CHECK(Required(host.actors[3]) == actor);
}

TEST_CASE("Sequence files come from the table of each request sub kind",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddSequenceTables(host);
  ActorAssetRequest material = Request(ActorAssetKind::kSequenceLoad, 0, 0);
  material.sub_kind = 3;
  material.material = 6;
  const auto material_file =
      Content::ResolveMaterialSequenceSource(host, material);
  ActorAssetRequest pair = Request(ActorAssetKind::kSequenceLoad, 0, 3);
  pair.sub_kind = 4;
  pair.material = 1;
  const auto pair_file = Content::ResolveMaterialSequenceSource(host, pair);
  REQUIRE(material_file.has_value());
  REQUIRE(pair_file.has_value());
  if (!material_file || !pair_file) return;
  CHECK(material_file->sector == 20 + 0x18043);
  CHECK(material_file->bytes == 2048);
  CHECK(pair_file->sector == 30 + 0x1943E);
  CHECK(host.refusals.empty());
}

TEST_CASE("Material model sequence requests rewrite their material and model",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddSequenceTables(host);
  ActorAssetRequest pair = Request(ActorAssetKind::kSequenceLoad, 0, 3);
  pair.sub_kind = 4;
  pair.material = 1;
  const auto file = Content::ResolveMaterialSequenceSource(host, pair);
  CHECK(pair.material == 2);
  CHECK(pair.model_id == 0);
  REQUIRE(file.has_value());
  if (!file) return;
  CHECK(file->sector == 30 + 0x1943E);
}

TEST_CASE("Special sequence files come from the actor or end without one",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = ActorWithModel(9);
  actor.special_sequence_lbas[1] = 7000;
  actor.special_sequence_sizes[1] = 0x1000;
  host.actors[3] = actor;
  ActorAssetLoadState none_state;
  ActorAssetRequest none = Request(ActorAssetKind::kSequenceLoad, 3, 0);
  none.sub_kind = 5;
  CHECK(Content::UpdateActorSequenceLoad(host, none_state, none) == kAssetDone);
  ActorAssetRequest special = Request(ActorAssetKind::kSequenceLoad, 3, 2);
  special.sub_kind = 5;
  const auto file = Content::ResolveMaterialSequenceSource(host, special);
  REQUIRE(file.has_value());
  if (!file) return;
  CHECK(file->sector == 7000);
  CHECK(file->bytes == 4096);
  ActorAssetLoadState unknown_state;
  ActorAssetRequest unknown = Request(ActorAssetKind::kSequenceLoad, 3, 1);
  unknown.sub_kind = 6;
  CHECK(Content::UpdateActorSequenceLoad(host, unknown_state, unknown) ==
        kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"sequence sub kind"});
}

TEST_CASE("Packed shared sequence banks are refused without a definition",
          "[content-slice][content][actor-assets][native-shared-set]") {
  // #206: a shared set loads and binds only from its converted definition.
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddSequenceTables(host);
  host.actors[1] = ActorWithModel(9);
  const ActorAssetRecord before = Required(host.actors[1]);
  for (const std::uint8_t sub_kind : {1, 2}) {
    ActorAssetRequest load = Request(ActorAssetKind::kSequenceLoad, 2, 5);
    load.sub_kind = sub_kind;
    ActorAssetLoadState load_state;
    CHECK(Content::UpdateActorSequenceLoad(host, load_state, load) ==
          kAssetRefused);
    ActorAssetLoadState state;
    ActorAssetRequest parse = Request(ActorAssetKind::kSequenceParse, 2, 0);
    parse.sub_kind = sub_kind;
    parse.data = host.AddBlock(64);
    CHECK(Content::ParseActorSequence(host, state, parse) == kAssetRefused);
  }
  CHECK(host.low_frees.empty());
  CHECK_FALSE(host.banks[1].native_definition);
  CHECK(Required(host.actors[1]) == before);
  CHECK(host.refusals ==
        std::vector<std::string>(4, "shared set needs a native definition"));
}

std::shared_ptr<Content::AnimationSetDocument> NativeSharedSet() {
  auto set = std::make_shared<Content::AnimationSetDocument>();
  set->entries = {
      {.source_selector = 7,
       .source_texture_row = std::nullopt,
       .actor_models = {{.model_id = "model.seven", .legacy_model_id = 7},
                        {.model_id = "model.three", .legacy_model_id = 3}},
       .skeleton = {std::nullopt},
       .animation = {.bones = 1, .bank = {}}},
      {.source_selector = 4,
       .source_texture_row = 17,
       .actor_models = {{.model_id = "model.four", .legacy_model_id = 4}},
       .skeleton = {std::nullopt},
       .animation = {.bones = 1, .bank = {}}}};
  return set;
}

ActorAssetRecord NativeSharedActor(int model_id) {
  auto actor = ActorWithModel(model_id);
  auto model = std::make_shared<Content::ShpModelDocument>();
  model->shp.bones.resize(1);
  actor.native_model = std::move(model);
  actor.bone_count = 1;
  return actor;
}

TEST_CASE("Shared sequence binding needs a definition and a valid bank",
          "[content-slice][content][actor-assets][native-shared-set]") {
  SharedSequenceBank bank;
  ActorAssetRecord actor = NativeSharedActor(4);
  const ActorAssetRecord before = actor;
  CHECK_FALSE(Content::BindSharedActorSequence(bank, 0, actor));
  bank.native_definition = NativeSharedSet();
  CHECK_FALSE(Content::BindSharedActorSequence(bank, 4, actor));
  CHECK_FALSE(Content::BindSharedActorSequence(bank, -1, actor));
  CHECK(actor == before);
  CHECK(Content::BindSharedActorSequence(bank, 0, actor));
  CHECK(actor.native_shared_sequences[0]);
}

std::shared_ptr<const Content::AnimationSetTextures> NativeSharedTextures(
    const std::shared_ptr<Content::AnimationSetDocument>& set) {
  set->entries[1].actor_models[0].texture_region =
      Content::AnimationSetTextureBinding{.model_id = "model.shared",
                                          .origin_y = 1};
  auto model = std::make_shared<Content::ShpModelDocument>();
  model->id = "model.shared";
  auto image = std::make_shared<Content::ImageDocument>();
  image->image = {.depth = Content::ImageDepth::kIndexed4,
                  .width = 8,
                  .height = 257,
                  .indices = std::vector<std::uint8_t>(std::size_t{8} * 257, 1),
                  .texels = {},
                  .palettes = {std::vector<std::uint16_t>(16)}};
  auto texture = std::make_shared<Content::ActorTextureDefinition>();
  texture->regions = {{.model = model, .texture = model, .image = image}};
  return VS::test_support::Required(
      Content::ResolveAnimationSetTextures(set, texture));
}

ActorAssetRequest NativeSharedEffectRequest() {
  auto request = EffectTextureRequest();
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad);
  request.sub_kind = 2;
  request.native_animation_set = NativeSharedSet();
  return request;
}

void StageNativeSharedSet(FakeAssetHost& host, ActorAssetLoadState& state,
                          ActorAssetRequest& request) {
  REQUIRE(Content::UpdateActorSequenceLoad(host, state, request) ==
          kAssetPending);
  REQUIRE(Content::UpdateActorSequenceLoad(host, state, request) ==
          kAssetPending);
}

void CheckNativeEffectOwnership(const FakeAssetHost& host) {
  CHECK(host.images.empty());
  CHECK(host.reserved_pages.empty());
}

// The bank `actor` binds in shared slot 2 once its model is `model`.
const Content::SeqBank* BoundSharedBank(const SharedSequenceBank& bank,
                                        ActorAssetRecord& actor,
                                        std::uint16_t model) {
  actor.model_id = model;
  REQUIRE(Content::BindSharedActorSequence(bank, 2, actor));
  return actor.native_shared_sequences[2].get();
}

TEST_CASE("Native shared sets bind the entry that lists the actor model",
          "[actor-assets][native-shared-set][esq]") {
  const auto definition = NativeSharedSet();
  const SharedSequenceBank bank{.native_definition = definition};
  ActorAssetRecord actor = NativeSharedActor(4);
  CHECK(BoundSharedBank(bank, actor, 4) ==
        &definition->entries.back().animation.bank);
  CHECK(BoundSharedBank(bank, actor, 3) ==
        &definition->entries.front().animation.bank);
  CHECK(BoundSharedBank(bank, actor, 5) == nullptr);
  std::ranges::reverse(definition->entries);
  CHECK(BoundSharedBank(bank, actor, 4) ==
        &definition->entries.front().animation.bank);
  // Entries authored natively have no source selector; binding never read it.
  for (auto& entry : definition->entries) entry.source_selector.reset();
  CHECK(Content::ValidateAnimationSetDefinition(*definition).has_value());
  CHECK(BoundSharedBank(bank, actor, 3) ==
        &definition->entries.back().animation.bank);
}

TEST_CASE("Native shared textures bind through the actor model and its depth",
          "[actor-assets][native-shared-set][native-set-textures]") {
  const auto definition = NativeSharedSet();
  const SharedSequenceBank bank{
      .native_definition = definition,
      .native_textures = NativeSharedTextures(definition)};
  ActorAssetRecord actor = NativeSharedActor(4);
  REQUIRE(Content::BindSharedActorSequence(bank, 0, actor));
  CHECK(actor.native_shared_sequences[0].get() ==
        &definition->entries.back().animation.bank);
  REQUIRE(actor.native_shared_textures[0]);
  CHECK(actor.native_shared_textures[0]->origin_y == 1);
  actor.is_8bit_texture = true;
  const auto before = actor;
  CHECK_FALSE(Content::BindSharedActorSequence(bank, 0, actor));
  CHECK(actor == before);
  actor.model_id = 3;
  REQUIRE(Content::BindSharedActorSequence(bank, 0, actor));
  CHECK_FALSE(actor.native_shared_textures[0]);
}

TEST_CASE("Shared publication and retirement retain native texture owners",
          "[actor-assets][native-shared-set][native-set-textures]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest();
  const auto definition = NativeSharedSet();
  request.native_animation_set = definition;
  request.native_shared_textures = NativeSharedTextures(definition);
  auto actor = NativeSharedActor(4);
  host.actors[0] = actor;
  ActorAssetLoadState state;
  StageNativeSharedSet(host, state, request);
  CHECK_FALSE(Required(host.actors[0]).native_shared_textures[1]);
  REQUIRE(Content::UpdateActorSequenceLoad(host, state, request) == kAssetDone);
  const auto source = Required(host.actors[0]).native_shared_textures[1];
  REQUIRE(source);
  CHECK(source->image == request.native_shared_textures->bindings.at(4).image);
  CHECK(Content::ReleaseActorSequence(host, 2, 2) == 0);
  CHECK_FALSE(Required(host.actors[0]).native_shared_textures[1]);
  CHECK_FALSE(host.banks[1].native_textures);
  CHECK(host.texture_frame_resets == std::vector{1});
}

TEST_CASE("Native shared publication validates every actor before binding any",
          "[actor-assets][native-shared-set][esq]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto actor = NativeSharedActor(4);
  host.actors[1] = actor;
  actor.bone_count = 2;
  host.actors[4] = actor;
  const auto before = host.actors;
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kSequenceLoad, 2, 0);
  request.sub_kind = 1;
  request.native_animation_set = NativeSharedSet();
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetPending);
  CHECK_FALSE(host.banks[1].native_definition);
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetRefused);
  CHECK(host.actors == before);
  CHECK_FALSE(host.banks[1].native_definition);
}

TEST_CASE("Native shared requests refuse conflicting sources and special slots",
          "[actor-assets][native-shared-set][esq]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = Request(ActorAssetKind::kSequenceLoad, 1, 0);
  request.sub_kind = 1;
  request.native_animation_set = NativeSharedSet();
  SECTION("body source") {
    request.native_model = std::make_shared<Content::ShpModelDocument>();
  }
  SECTION("private bank source") {
    request.native_sequence = std::make_shared<Content::SeqFile>();
  }
  SECTION("missing paired texture") {
    request.sub_kind = 2;
    auto set = NativeSharedSet();
    set->entries[1].actor_models[0].texture_region =
        Content::AnimationSetTextureBinding{.model_id = "model.shared"};
    request.native_animation_set = set;
  }
  SECTION("texture from another set") {
    request.sub_kind = 2;
    request.native_shared_textures = NativeSharedTextures(NativeSharedSet());
  }
  SECTION("legacy source") { request.data = host.AddBlock(16); }
  SECTION("actor-local special slot") { request.target_slot = 4; }
  SECTION("wrong request kind") {
    request.kind = static_cast<std::uint8_t>(ActorAssetKind::kActorModelLoad);
  }
  ActorAssetLoadState state;
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetRefused);
  CHECK_FALSE(host.banks[0].native_definition);
  CHECK(host.low_frees.empty());
}

TEST_CASE("Shared publication refuses equal-size incompatible hierarchies",
          "[actor-assets][native-shared-set][shared-skeleton]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto definition = NativeSharedSet();
  definition->entries[1].animation.bones = 3;
  definition->entries[1].skeleton = {std::nullopt, 0, 0};
  auto actor = NativeSharedActor(4);
  auto model = std::make_shared<Content::ShpModelDocument>();
  model->shp.bones.resize(3);
  actor.native_model = model;
  actor.bone_count = 3;
  host.actors[1] = actor;
  auto different = std::make_shared<Content::ShpModelDocument>(*model);
  different->shp.bones[2].parent = 1;
  actor.native_model = different;
  host.actors[4] = actor;
  const auto before = host.actors;
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kSequenceLoad, 2, 0);
  request.sub_kind = 1;
  request.native_animation_set = definition;
  REQUIRE(Content::UpdateActorSequenceLoad(host, state, request) ==
          kAssetPending);
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetRefused);
  CHECK(host.actors == before);
  CHECK_FALSE(host.banks[1].native_definition);
}

TEST_CASE("Battle sequence releases free only sequences no peer shares",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.actors[3] = BattleSequenceActor();
  CHECK(Content::ReleaseActorSequence(host, 3, 0) == 0);
  // The bank is an immutable resource: the release drops the actor's
  // reference and frees no block, so a peer's reference keeps it alive.
  CHECK(host.low_frees.empty());
  REQUIRE(host.released_sequences.size() == 1);
  CHECK(host.released_sequences[0].target == 3);
  CHECK(host.released_sequences[0].kind == Content::ActorSequenceKind::kBattle);
  const ActorAssetRecord& released = Required(host.actors[3]);
  CHECK(released.sequence_model_id == 0);
  CHECK(released.common_animation_count == 0);
}

TEST_CASE("Malformed effect textures cannot publish native shared sets",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = EffectTextureRequest();
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad);
  request.sub_kind = 2;
  const auto definition = NativeSharedSet();
  const auto resolved = NativeSharedTextures(definition);
  auto malformed =
      std::make_shared<Content::ActorTextureDefinition>(*resolved->texture);
  auto image = std::make_shared<Content::ImageDocument>(
      *malformed->regions.front().image);
  image->image.indices.clear();
  malformed->regions.front().image = image;
  CHECK_FALSE(Content::ResolveAnimationSetTextures(definition, malformed));
  request.native_animation_set = definition;
  ActorAssetLoadState state;
  int result = kAssetPending;
  for (int step = 0; step < 3 && result == kAssetPending; ++step) {
    result = Content::UpdateActorSequenceLoad(host, state, request);
  }
  CHECK(result == kAssetRefused);
  CHECK_FALSE(host.banks[1].native_definition);
  CHECK(host.images.empty());
}

TEST_CASE("Clearing a shared set during its effect staging releases it",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest();
  REQUIRE(Content::QueueActorAssetRequest(host, request) == 0);
  StageNativeSharedSet(host, host.load_state, host.requests[0]);
  host.abandon_head = false;
  CHECK_FALSE(Content::ClearActorAssetQueue(host));
  CHECK(host.requests[0] == request);
  host.abandon_head = true;
  CHECK(Content::ClearActorAssetQueue(host));
  CHECK(host.load_state == ActorAssetLoadState{});
  CHECK_FALSE(host.banks[1].native_definition);
}

TEST_CASE("Shared effect staging acquires its page only on publication",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest();
  ActorAssetLoadState state;
  StageNativeSharedSet(host, state, request);
  CheckNativeEffectOwnership(host);
  const bool cancel = GENERATE(false, true);
  if (cancel) {
    Content::AbandonActorAssetLoad(host, state, request);
    CHECK_FALSE(host.banks[1].native_definition);
  } else {
    CHECK(Content::UpdateActorSequenceLoad(host, state, request) == kAssetDone);
    CHECK(host.banks[1].native_definition == request.native_animation_set);
  }
  CheckNativeEffectOwnership(host);
}

TEST_CASE("Native effect-only replacement publishes and retires source owners",
          "[actor-assets][native-set-textures][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  const auto definition = NativeSharedSet();
  auto request = EffectTextureRequest();
  request.native_animation_set = definition;
  request.native_shared_textures = NativeSharedTextures(definition);
  host.banks[1].native_definition = definition;
  auto actor = NativeSharedActor(4);
  host.actors[0] = actor;
  ActorAssetLoadState state;
  REQUIRE(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
          kAssetPending);
  CHECK_FALSE(Required(host.actors[0]).native_shared_textures[1]);
  REQUIRE(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
          kAssetDone);
  CHECK(Required(host.actors[0]).native_shared_textures[1]);
  REQUIRE(Content::ReleaseSequenceEffectTexture(host, 2) == 0);
  CHECK_FALSE(Required(host.actors[0]).native_shared_textures[1]);
  CHECK_FALSE(host.banks[1].native_textures);
  CHECK(host.banks[1].native_definition == definition);
  CheckNativeEffectOwnership(host);
}

TEST_CASE("Shared sequence bank releases clear every actor and free the bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.banks[1].native_definition = NativeSharedSet();
  ActorAssetRecord actor = NativeSharedActor(4);
  REQUIRE(Content::BindSharedActorSequence(host.banks[1], 1, actor));
  REQUIRE(actor.native_shared_sequences[1]);
  host.actors[0] = actor;
  host.actors[5] = actor;
  CHECK(Content::ReleaseActorSequence(host, 2, 1) == 0);
  CHECK_FALSE(Required(host.actors[0]).native_shared_sequences[1]);
  CHECK_FALSE(Required(host.actors[5]).native_shared_sequences[1]);
  CHECK(host.low_frees.empty());
  CHECK_FALSE(host.banks[1].native_definition);
}

TEST_CASE("Shared sequence bank releases never wait and refuse bank zero",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.banks[2].native_definition = NativeSharedSet();
  host.retire_result = 0;
  CHECK(Content::ReleaseActorSequence(host, 3, 2) == 0);
  CHECK_FALSE(host.banks[2].native_definition);
  CHECK(host.retired_pages.empty());
  CHECK(host.texture_frame_resets.empty());
  CHECK(Content::ReleaseActorSequence(host, 0, 1) == -1);
  CHECK(host.refusals == std::vector<std::string>{"shared sequence bank"});
}

TEST_CASE("Special sequence releases drop the actor's special bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor;
  actor.battle_animation_count = 4;
  host.actors[5] = actor;
  CHECK(Content::ReleaseActorSequence(host, 5, 4) == 0);
  REQUIRE(host.released_sequences.size() == 1);
  CHECK(host.released_sequences[0].target == 5);
  CHECK(host.released_sequences[0].kind ==
        Content::ActorSequenceKind::kSpecial);
  const ActorAssetRecord& released = Required(host.actors[5]);
  CHECK(released.battle_animation_count == 0);
  CHECK(host.low_frees.empty());
}

TEST_CASE("Sequence releases ignore an unknown kind and refuse an absent actor",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.actors[5] = ActorAssetRecord{};
  CHECK(Content::ReleaseActorSequence(host, 5, 3) == 0);
  CHECK(Content::ReleaseActorSequence(host, 6, 5) == -1);
  CHECK(host.released_sequences.empty());
  CHECK(host.low_frees.empty());
}

TEST_CASE(
    "Effect texture releases refuse a bad bank and skip a bank with no page",
    "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  CHECK(Content::ReleaseSequenceEffectTexture(host, 0) == -1);
  CHECK(Content::ReleaseSequenceEffectTexture(host, 4) == -1);
  CHECK(Content::ReleaseSequenceEffectTexture(host, 1) == 0);
  CHECK(host.retired_pages.empty());
  CHECK(host.texture_frame_resets.empty());
}

TEST_CASE("Effect texture loads need a native definition and an effect bank",
          "[content-slice][content][actor-assets][native-shared-set]") {
  // #206: the packed ETM read is retired; the page publishes from the set.
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  const ActorAssetRequest request = EffectTextureRequest();
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
        kAssetRefused);
  ActorAssetRequest outside = request;
  outside.target_slot = 0;
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, outside) ==
        kAssetRefused);
  CHECK(host.reserved_pages.empty());
  CHECK(host.images.empty());
  CHECK(state == ActorAssetLoadState{});
  CHECK(host.refusals ==
        std::vector<std::string>{"effect texture needs a native definition"});
}

TEST_CASE("Live battle asset entry points refuse bad slots",
          "[content-slice][content][actor-assets]") {
  const std::uint64_t before = Content::LiveActorAssetRefusals();
  CHECK(Content::ReleaseLiveWeaponModel(25) == -1);
  CHECK(Content::ReleaseLiveSequenceEffectTexture(0) == -1);
  CHECK(Content::LiveActorAssetRefusals() == before + 1);
}

TEST_CASE("Refused shared weapon copies drop the references they took",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedWeaponRequest(host);
  request.target_slot = 2;
  host.refuse_binds = true;
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"shared weapon resource"});
  CHECK_FALSE(host.weapons[2].has_value());
  CHECK(host.weapon_textures[6].references == 1);
  CHECK(host.cleared_weapons == std::vector{2});
  CHECK(Required(host.weapons[5]).texture_slot == 6);
}

TEST_CASE("A busy weapon slot keeps its record when a parse is refused",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  WeaponAssetRecord loaded;
  loaded.bone_count = 3;
  loaded.actor_id = 1;
  loaded.model_id = 9;
  loaded.texture_slot = 4;
  host.weapons[4] = loaded;
  host.weapon_textures[4].references = 1;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelParse);
  request.native_weapon = std::make_shared<const Content::WepModelDocument>();
  CHECK(Content::ParseWeaponModel(host, state, request) == kAssetBusy);
  CHECK(Required(host.weapons[4]).model_id == 9);
  CHECK(Required(host.weapons[4]).texture_slot == 4);
  CHECK(host.weapon_textures[4].references == 1);
  CHECK(host.cleared_weapons.empty());
  CHECK(host.refusals.empty());
}
