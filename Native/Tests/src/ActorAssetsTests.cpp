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
using Content::AssetFileStream;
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
constexpr std::size_t kSectorBytes = 2048;

// AssetAddress is an opaque address handle; any address is valid.
constexpr AssetAddress Address(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<AssetAddress>(value);
}

constexpr std::uintptr_t Raw(AssetAddress address) {
  return static_cast<std::uintptr_t>(address);
}

constexpr AssetAddress Offset(AssetAddress address, std::uintptr_t bytes) {
  return Address(Raw(address) + bytes);
}

constexpr std::size_t Index(int value) {
  return static_cast<std::size_t>(value);
}

void Put16(std::span<std::byte> bytes, std::size_t at, std::uint32_t value) {
  bytes[at] = static_cast<std::byte>(value & 0xFFU);
  bytes[at + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
}

void Put32(std::span<std::byte> bytes, std::size_t at, std::uint32_t value) {
  Put16(bytes, at, value & 0xFFFFU);
  Put16(bytes, at + 2, value >> 16U);
}

bool SameRect(const Content::VramRect& left, const Content::VramRect& right) {
  return left.x == right.x && left.y == right.y && left.w == right.w &&
         left.h == right.h;
}

struct FileRead {
  AssetFileStream stream = AssetFileStream::kWeapon;
  Content::DiscFileExtent file;
  AssetAddress destination = AssetAddress::kNone;
};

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

struct ActorPlacement {
  int slot = 0;
  std::uint32_t placement = 0;
  int mode = 0;
};

struct PageRange {
  std::uint32_t first = 0;
  std::uint32_t count = 0;
};

struct BlockRecord {
  AssetAddress destination = AssetAddress::kNone;
  AssetAddress source = AssetAddress::kNone;
  std::size_t bytes = 0;
};

// Records the loaders' requests, reads, uploads and frees. Heap blocks are
// byte vectors at fake addresses; a read the queue accepts or refuses copies
// the disc file at its sector into the destination block at once.
class FakeAssetHost final : public Content::ActorAssetHost {
 public:
  FakeAssetHost() {
    weapon_buffers = {AddBlock(Content::kWeaponGeometryBytes),
                      AddBlock(Content::kWeaponGeometryBytes)};
    primary_sequence = AddBlock(Content::kWeaponSequenceBytes);
    work_sequence = AddBlock(Content::kSequenceWorkBufferBytes);
  }

  AssetAddress AddBlock(std::size_t bytes) {
    const AssetAddress at = Address(next_block_);
    next_block_ += kBlockStride;
    blocks_.emplace(Raw(at), std::vector<std::byte>(bytes));
    return at;
  }

  std::span<std::byte> Block(AssetAddress at) { return Bytes(at, 0); }

  void SetTable(AssetFileTable table, std::size_t index, std::uint32_t value) {
    tables_[{table, index}] = value;
  }

  void AddDiscFile(std::int32_t sector, std::vector<std::byte> bytes) {
    disc_[sector] = std::move(bytes);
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

  AssetAddress AllocateHigh(std::size_t bytes) override {
    return Allocate(bytes, high_blocks);
  }
  AssetAddress AllocateLow(std::size_t bytes) override {
    return Allocate(bytes, low_blocks);
  }
  void FreeHigh(AssetAddress block) override { high_frees.push_back(block); }
  void FreeLow(AssetAddress block) override { low_frees.push_back(block); }
  std::span<std::byte> Bytes(AssetAddress address,
                             std::size_t /*wanted*/) override {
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
  std::span<const std::byte> ReadBytes(AssetAddress address,
                                       std::size_t wanted) override {
    for (const auto& entry : immutable_sequences) {
      if (const auto resource = entry.lock()) {
        const auto bytes = resource->Bytes();
        const auto base = reinterpret_cast<std::uintptr_t>(bytes.data());
        if (Raw(address) >= base && Raw(address) - base <= bytes.size()) {
          return bytes.subspan(Raw(address) - base);
        }
      }
    }
    return Bytes(address, wanted);
  }

  std::optional<std::uint32_t> FileTableEntry(AssetFileTable table,
                                              std::size_t index) override {
    const auto entry = tables_.find({table, index});
    if (entry == tables_.end()) {
      return std::nullopt;
    }
    return entry->second;
  }
  Content::AssetFileReadStart BeginFileRead(AssetFileStream stream,
                                            Content::DiscFileExtent file,
                                            AssetAddress destination) override {
    reads.push_back({stream, file, destination});
    if (fail_reads) return Content::AssetFileReadStart::kFailed;
    if (accept_reads) {
      Deliver(file, destination);
    }
    return accept_reads ? Content::AssetFileReadStart::kStarted
                        : Content::AssetFileReadStart::kQueueFull;
  }
  bool ReadRefusedFile(Content::DiscFileExtent file,
                       AssetAddress destination) override {
    refused_reads.push_back({AssetFileStream::kWeapon, file, destination});
    if (fail_fallback_reads) return false;
    Deliver(file, destination);
    return true;
  }
  bool FileReadFinished(AssetFileStream /*stream*/) override {
    return read_finished;
  }
  void ReleaseFileRead(AssetFileStream stream) override {
    released_reads.push_back(stream);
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
  void UploadClut(std::span<const std::uint16_t> /*colors*/, std::uint32_t row,
                  std::uint32_t first, std::uint32_t count) override {
    cluts.push_back({row, first, count});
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
  Content::WeaponModelResourceRef RememberWeaponResource(int slot) {
    const auto definition = LoadWeapon(slot);
    auto resource = std::make_shared<const Content::WeaponModelResource>(
        definition, Block(definition.geometry), weapon_bones.at(Index(slot)));
    weapon_resources.at(Index(slot)) = resource;
    weapon_resource_cache[definition.model_id] = resource;
    return resource;
  }
  Content::WeaponModelResourceRef FindWeaponResource(int model) const override {
    const auto found = weapon_resource_cache.find(model);
    return found == weapon_resource_cache.end() ? nullptr
                                                : found->second.lock();
  }
  bool BindWeaponResource(
      int target, const Content::WeaponModelResourceRef& resource) override {
    if (!resource) return false;
    const auto bytes = resource->Geometry();
    const auto geometry =
        target < 2 ? WeaponGeometryBuffer(target) : AllocateLow(bytes.size());
    if (geometry == AssetAddress::kNone) return false;
    std::ranges::copy(bytes, Block(geometry).begin());
    auto definition = resource->Definition();
    definition.geometry = geometry;
    StoreWeapon(target, definition);
    WriteWeaponBones(target, resource->Bones());
    weapon_resources.at(Index(target)) = resource;
    RecordModelGeometry(geometry, bytes.size());
    return true;
  }
  void WriteWeaponBones(int slot, std::span<const std::byte> bones) override {
    weapon_bones.at(Index(slot)).assign(bones.begin(), bones.end());
  }
  void ClearWeaponSlot(int slot) override {
    weapons.at(Index(slot)).reset();
    weapon_resources.at(Index(slot)).reset();
    cleared_weapons.push_back(slot);
  }
  AssetAddress WeaponGeometryBuffer(int slot) const override {
    return weapon_buffers.at(Index(slot));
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
            .sequence_model_id = actor->sequence_model_id,
            .common_sequence = actor->common_sequence};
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
  Content::ActorModelResourceRef RememberActorResource(int slot) {
    auto definition = LoadActor(slot);
    const auto geometry = Block(definition.model);
    definition.model_data_size = static_cast<std::uint32_t>(geometry.size());
    const std::array<std::byte, Content::kActorTextureLayoutBytes> layout{};
    auto resource = std::make_shared<const Content::ActorModelResource>(
        definition, geometry, layout, actor_sequences.at(Index(slot))[0]);
    actor_resources.at(Index(slot)) = resource;
    actor_resource_cache[definition.model_id] = resource;
    return resource;
  }
  Content::ActorModelResourceRef FindActorResource(int model) const override {
    const auto found = actor_resource_cache.find(model);
    return found == actor_resource_cache.end() ? nullptr : found->second.lock();
  }
  bool BindActorResource(
      int target, const Content::ActorModelResourceRef& resource) override {
    if (!resource) return false;
    const auto bytes = resource->Geometry();
    const auto geometry = AllocateLow(bytes.size());
    if (geometry == AssetAddress::kNone) return false;
    std::ranges::copy(bytes, Block(geometry).begin());
    auto definition = resource->Definition();
    definition.model = geometry;
    const auto sequence =
        BindActorSequence(target, Content::ActorSequenceKind::kEmbedded,
                          resource->EmbeddedSequence());
    if (!sequence) {
      FreeLow(geometry);
      return false;
    }
    definition.owned_sequence = *sequence;
    StoreActor(target, definition);
    WriteActorTextureLayout(target, resource->Layout());
    actor_resources.at(Index(target)) = resource;
    return true;
  }
  void WriteActorTextureLayout(int /*slot*/,
                               std::span<const std::byte> /*layout*/) override {
    ++texture_layout_writes;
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
  void StopModelSounds(AssetAddress sound_bank) override {
    stopped_sounds.push_back(sound_bank);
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
  std::uint8_t BankTexturePage(int bank) const override {
    return bank_pages.at(Index(bank));
  }
  void SetBankTexturePage(int bank, std::uint8_t page) override {
    bank_pages.at(Index(bank)) = page;
  }
  std::span<const std::uint8_t> SharedSequenceIdsByKind() const override {
    return ids_by_kind;
  }
  AssetAddress PrimarySequenceBuffer() const override {
    return primary_sequence;
  }
  AssetAddress SequenceWorkBuffer() const override { return work_sequence; }
  std::optional<std::size_t> SequenceBankSize(
      AssetAddress bank) const override {
    for (auto entry = sequence_banks.rbegin(); entry != sequence_banks.rend();
         ++entry) {
      if (entry->destination == bank) {
        return entry->bytes;
      }
    }
    return std::nullopt;
  }
  Content::ActorSequenceResourceRef FindSequenceResource(
      int model, int sequence) const override {
    const auto found = sequence_resource_cache.find({model, sequence});
    return found == sequence_resource_cache.end() ? nullptr
                                                  : found->second.lock();
  }
  Content::ActorSequenceResourceRef MakeSequenceResource(
      std::span<const std::byte> bytes, std::uint8_t count) override {
    auto resource =
        std::make_shared<const Content::ActorSequenceResource>(bytes, count);
    immutable_sequences.emplace_back(resource);
    const auto address =
        Address(reinterpret_cast<std::uintptr_t>(resource->Bytes().data()));
    RecordSequenceBank(address, bytes.size());
    return resource;
  }
  std::optional<AssetAddress> BindActorSequence(
      int target, Content::ActorSequenceKind kind,
      const Content::ActorSequenceResourceRef& resource) override {
    actor_sequences.at(Index(target)).at(static_cast<std::size_t>(kind)) =
        resource;
    return resource ? Address(reinterpret_cast<std::uintptr_t>(
                          resource->Bytes().data()))
                    : AssetAddress::kNone;
  }
  void ReleaseActorSequenceResource(int target,
                                    Content::ActorSequenceKind kind) override {
    auto& resource =
        actor_sequences.at(Index(target)).at(static_cast<std::size_t>(kind));
    if (resource) {
      resource.reset();
      return;
    }
    const auto actor = LoadActor(target);
    const auto address =
        kind == Content::ActorSequenceKind::kEmbedded ? actor.owned_sequence
        : kind == Content::ActorSequenceKind::kCommon ? actor.common_sequence
        : kind == Content::ActorSequenceKind::kBattle
            ? actor.battle_sequence
            : actor.shared_sequences[3];
    if (address != AssetAddress::kNone && address != primary_sequence) {
      FreeLow(address);
    }
  }
  void ResetActorTextureFrames(int bank) override {
    texture_frame_resets.push_back(bank);
  }

  void RecordModelGeometry(AssetAddress model, std::size_t bytes) override {
    geometry_records.push_back({model, AssetAddress::kNone, bytes});
  }
  void RecordModelCopy(AssetAddress destination, AssetAddress source,
                       std::size_t bytes) override {
    model_copies.push_back({destination, source, bytes});
  }
  void ForgetModelGeometry(AssetAddress model) override {
    forgotten_geometry.push_back(model);
  }
  void RecordSequenceBank(AssetAddress bank, std::size_t bytes) override {
    sequence_banks.push_back({bank, AssetAddress::kNone, bytes});
  }
  void RecordEmbeddedSequenceBank(AssetAddress file) override {
    embedded_banks.push_back(file);
  }
  void RecordSequenceCopy(AssetAddress destination, AssetAddress source,
                          std::size_t bytes) override {
    sequence_copies.push_back({destination, source, bytes});
    sequence_banks.push_back({destination, source, bytes});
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

  bool refuse_allocations = false;
  bool native_reload_supported = false;
  std::vector<AssetAddress> high_blocks;
  std::vector<AssetAddress> low_blocks;
  std::vector<AssetAddress> high_frees;
  std::vector<AssetAddress> low_frees;

  bool accept_reads = true;
  bool fail_reads = false;
  bool fail_fallback_reads = false;
  bool read_finished = true;
  std::vector<FileRead> reads;
  std::vector<FileRead> refused_reads;
  std::vector<AssetFileStream> released_reads;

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

  std::array<std::optional<WeaponAssetRecord>, Content::kWeaponModelSlots>
      weapons{};
  std::array<std::vector<std::byte>, Content::kWeaponModelSlots> weapon_bones{};
  std::vector<int> cleared_weapons;
  std::array<AssetAddress, 2> weapon_buffers{};
  std::array<Content::WeaponModelResourceRef, Content::kWeaponModelSlots>
      weapon_resources;
  std::map<int, std::weak_ptr<const Content::WeaponModelResource>>
      weapon_resource_cache;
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
  std::vector<AssetAddress> stopped_sounds;
  std::vector<int> stopped_native_sounds;
  std::int16_t room_scale = 0;
  int texture_layout_writes = 0;
  std::array<Content::ActorModelResourceRef, Content::kActorRecordSlots>
      actor_resources;
  std::map<int, std::weak_ptr<const Content::ActorModelResource>>
      actor_resource_cache;
  std::array<std::array<Content::ActorSequenceResourceRef, 4>,
             Content::kActorRecordSlots>
      actor_sequences;
  std::map<std::pair<int, int>,
           std::weak_ptr<const Content::ActorSequenceResource>>
      sequence_resource_cache;
  std::vector<std::weak_ptr<const Content::ActorSequenceResource>>
      immutable_sequences;

  std::array<SharedSequenceBank, Content::kSharedSequenceBanks> banks{};
  std::array<std::uint8_t, Content::kSharedSequenceBanks> bank_pages{};
  std::vector<int> texture_frame_resets;
  std::vector<std::uint8_t> ids_by_kind;
  AssetAddress primary_sequence = AssetAddress::kNone;
  AssetAddress work_sequence = AssetAddress::kNone;

  std::vector<BlockRecord> geometry_records;
  std::vector<BlockRecord> model_copies;
  std::vector<BlockRecord> sequence_banks;
  std::vector<BlockRecord> sequence_copies;
  std::vector<AssetAddress> forgotten_geometry;
  std::vector<AssetAddress> embedded_banks;
  std::vector<std::string> refusals;

 private:
  AssetAddress Allocate(std::size_t bytes, std::vector<AssetAddress>& log) {
    if (refuse_allocations) {
      return AssetAddress::kNone;
    }
    const AssetAddress at = AddBlock(bytes);
    log.push_back(at);
    return at;
  }

  void Deliver(const Content::DiscFileExtent& file, AssetAddress destination) {
    const auto disc_file = disc_.find(file.sector);
    if (disc_file == disc_.end()) {
      return;
    }
    const std::span<std::byte> to = Bytes(destination, 0);
    std::copy_n(disc_file->second.begin(),
                std::min(to.size(), disc_file->second.size()), to.begin());
  }

  std::uintptr_t next_block_ = kFirstBlock;
  std::map<std::uintptr_t, std::vector<std::byte>> blocks_;
  std::map<std::pair<AssetFileTable, std::size_t>, std::uint32_t> tables_;
  std::map<std::int32_t, std::vector<std::byte>> disc_;
};

ActorAssetRequest Request(ActorAssetKind kind, int target, int model) {
  ActorAssetRequest request;
  request.kind = static_cast<std::uint8_t>(kind);
  request.target_slot = static_cast<std::int8_t>(target);
  request.model_id = static_cast<std::int16_t>(model);
  return request;
}

// A WEP file (30DB0.c:640-800): two bones, one flat triangle, a 32-pixel wide
// texture with one CLUT, then the bones.
constexpr int kWepModel = 12;
constexpr std::uint32_t kWepTableOffset = 40;
constexpr std::int32_t kWepSector = 40 + 104024;
constexpr std::size_t kWepGeometryAt = 0x10;
constexpr std::uint32_t kWepGeometryBytes = 0x50;
constexpr std::size_t kWepPolygonAt = 0x40;
constexpr std::size_t kWepTextureBytes = 1024;
constexpr std::size_t kTriangleUvAt = 10;

std::size_t PutWeaponPalettes(std::span<std::byte> bytes, std::size_t at) {
  for (std::uint32_t color = 0; color < 16; ++color, at += 2) {
    Put16(bytes, at, 0x1000 + color);
  }
  for (std::uint32_t palette = 0; palette < 7; ++palette) {
    for (std::uint32_t color = 0; color < 32; ++color, at += 2) {
      Put16(bytes, at, 0x2000 + (palette << 8U) + color);
    }
  }
  return at;
}

std::vector<std::byte> WeaponFile() {
  std::vector<std::byte> file(kSectorBytes);
  const std::span<std::byte> bytes(file);
  bytes[4] = std::byte{2};
  bytes[5] = std::byte{1};
  Put16(bytes, 6, 1);
  Put32(bytes, 0xC, kWepGeometryBytes);
  const std::span<std::byte> geometry =
      bytes.subspan(kWepGeometryAt, kWepGeometryBytes);
  Put32(geometry, 0x3C, static_cast<std::uint32_t>(kWepPolygonAt));
  geometry[kWepPolygonAt] = std::byte{0x24};
  std::ranges::fill(geometry.subspan(kWepPolygonAt + kTriangleUvAt, 6),
                    std::byte{0x08});
  std::size_t at = kWepGeometryAt + kWepGeometryBytes + 5;
  bytes[at] = std::byte{16};
  at = PutWeaponPalettes(bytes, at + 3);
  bytes[at] = std::byte{0x77};
  at += kWepTextureBytes;
  for (std::size_t bone = 0; bone < 16; ++bone) {
    bytes[at + bone] = static_cast<std::byte>(0xB0 + bone);
  }
  return file;
}

void AddWeaponFile(FakeAssetHost& host) {
  host.SetTable(AssetFileTable::kWepSectors, Index(kWepModel), 1);
  host.SetTable(AssetFileTable::kWepOffsets, Index(kWepModel), kWepTableOffset);
  host.AddDiscFile(kWepSector, WeaponFile());
  host.material_palettes = {3, 0};
  host.bone_tag = 5;
}

ActorAssetRequest WeaponRequest(FakeAssetHost& host) {
  ActorAssetRequest request =
      Request(ActorAssetKind::kWeaponModelLoad, 4, kWepModel);
  request.destination = host.AddBlock(16);
  request.sub_kind = 1;
  request.texture_slot = 2;
  return request;
}

// An ETM file: the image height at +2 and the pixels after the header.
constexpr std::int32_t kEtmSector = 6 + 104351;

void AddEffectTextureFile(FakeAssetHost& host) {
  host.SetTable(AssetFileTable::kEtmSectors, 4, 1);
  host.SetTable(AssetFileTable::kEtmOffsets, 4, 6);
  std::vector<std::byte> file(kSectorBytes);
  file[2] = std::byte{8};
  file[4] = std::byte{0x5A};
  host.AddDiscFile(kEtmSector, std::move(file));
}

ActorAssetRequest EffectTextureRequest() {
  ActorAssetRequest request = Request(ActorAssetKind::kEffectTextureLoad, 2, 4);
  request.texture_slot = 0x13;
  return request;
}

// A shared sequence bank file with two entries: ids 10 and 9, parameters
// 0x30 and 0x41, animations at offsets 0 and 0x10 past the offset table.
AssetAddress AddSequenceBankFile(FakeAssetHost& host, std::uint32_t count) {
  const AssetAddress file = host.AddBlock(64);
  const std::span<std::byte> bytes = host.Block(file);
  Put32(bytes, 0, count);
  Put16(bytes, 4, 10);
  Put16(bytes, 8, 9);
  Put16(bytes, 12, 0x30);
  Put16(bytes, 16, 0x41);
  Put32(bytes, 24, 0x10);
  return file;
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

bool SameRead(const FileRead& read, AssetFileStream stream, std::int32_t sector,
              std::int32_t bytes) {
  return read.stream == stream && read.file.sector == sector &&
         read.file.bytes == bytes;
}

bool SameClut(const ClutUpload& left, const ClutUpload& right) {
  return left.row == right.row && left.first == right.first &&
         left.count == right.count;
}

std::vector<std::int32_t> ReadSectors(const FakeAssetHost& host) {
  std::vector<std::int32_t> sectors;
  for (const FileRead& read : host.reads) {
    sectors.push_back(read.file.sector);
  }
  return sectors;
}

// Runs load steps whose results the test checks elsewhere.
void StepWeaponLoad(FakeAssetHost& host, ActorAssetLoadState& state,
                    ActorAssetRequest& request, int steps) {
  for (int i = 0; i < steps; ++i) {
    static_cast<void>(Content::UpdateWeaponModelLoad(host, state, request));
  }
}

void StepEffectTextureLoad(FakeAssetHost& host, ActorAssetLoadState& state,
                           const ActorAssetRequest& request, int steps) {
  for (int i = 0; i < steps; ++i) {
    static_cast<void>(
        Content::UpdateSequenceEffectTextureLoad(host, state, request));
    host.read_finished = true;
  }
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

// Actor 3 loads model 9, which actor 2 holds with texture slots 5 and 6.
ActorAssetRequest SharedModelRequest(FakeAssetHost& host) {
  ActorAssetRecord peer = ActorWithModel(9);
  peer.holds_texture_slots = true;
  peer.texture_slot = 5;
  peer.texture_slot_count_minus_one = 1;
  peer.model = host.AddBlock(0x40);
  host.actors[2] = peer;
  static_cast<void>(host.RememberActorResource(2));
  host.room_scale = 0x1234;
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 3, 9);
  request.destination = host.AddBlock(8);
  request.sub_kind = 0xFF;
  request.material = 2;
  request.placement = 0xAABB;
  return request;
}

void CheckPrivateModelCopy(FakeAssetHost& host, int source, int target) {
  const auto original = Required(host.actors[Index(source)]).model;
  const auto copy = Required(host.actors[Index(target)]).model;
  CHECK(copy != original);
  CHECK(std::ranges::equal(host.Block(copy), host.Block(original)));
}

struct SharedWeaponPair {
  AssetAddress original{};
  AssetAddress copy{};
  std::weak_ptr<const Content::WeaponModelResource> resource;
};

SharedWeaponPair MakeSharedWeapons(FakeAssetHost& host) {
  WeaponAssetRecord model;
  model.bone_count = 1;
  model.actor_id = 1;
  model.model_id = 12;
  model.geometry = host.AddBlock(16);
  model.texture_slot = 3;
  host.weapons[4] = model;
  const auto resource = host.RememberWeaponResource(4);
  host.weapon_textures[3].references = 1;
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kWeaponModelLoad, 6, 12);
  request.destination = host.AddBlock(8);
  request.shared_weapon = resource;
  request.sub_kind = 1;
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  return {model.geometry, Required(host.weapons[6]).geometry, resource};
}

struct SharedActorPair {
  AssetAddress original{};
  AssetAddress copy{};
  std::weak_ptr<const Content::ActorModelResource> model;
  std::weak_ptr<const Content::ActorSequenceResource> common;
};

SharedActorPair MakeSharedActors(FakeAssetHost& host) {
  ActorAssetRecord actor = ActorWithModel(9);
  actor.model = host.AddBlock(0x40);
  actor.model_data_size = 0x40;
  host.actors[3] = actor;
  const auto model = host.RememberActorResource(3);
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kActorModelLoad, 5, 9);
  request.destination = host.AddBlock(8);
  request.shared_model = model;
  request.sub_kind = 0xFF;
  REQUIRE(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  CheckPrivateModelCopy(host, 3, 5);
  const std::array<std::byte, 4> bytes{};
  const auto sequence = host.MakeSequenceResource(bytes, 1);
  for (const int slot : {3, 5}) {
    auto address = host.BindActorSequence(
        slot, Content::ActorSequenceKind::kCommon, sequence);
    Required(host.actors[Index(slot)]).common_sequence = Required(address);
  }
  return {actor.model, Required(host.actors[5]).model, model, sequence};
}

void ReleaseLastSharedActor(FakeAssetHost& host, const SharedActorPair& pair) {
  CHECK(Content::ReleaseActorModel(host, 5) == 0);
  CHECK(host.stopped_sounds == std::vector{pair.copy});
  CHECK(host.low_frees == std::vector{pair.original, pair.copy});
  CHECK(pair.model.expired());
  CHECK(pair.common.expired());
  CHECK(host.cleared_actors == std::vector{3, 6, 5});
}

// Actor 3's battle sequence 2 is at sector 5000; sequence 3 has no file.
void AddBattleSequenceActor(FakeAssetHost& host) {
  ActorAssetRecord actor = ActorWithModel(9);
  actor.battle_sequence_lbas[2] = 5000;
  actor.battle_sequence_sizes[2] = 0x1800;
  actor.battle_sequence_sizes[3] = 0x7FF;
  host.actors[3] = actor;
  host.read_finished = false;
}

void AddSequenceTables(FakeAssetHost& host) {
  host.SetTable(AssetFileTable::kSequenceSectors, 5, 2);
  host.SetTable(AssetFileTable::kSequenceOffsets, 5, 10);
  host.SetTable(AssetFileTable::kMaterialSequenceSectors, 6, 1);
  host.SetTable(AssetFileTable::kMaterialSequenceOffsets, 6, 20);
  host.SetTable(AssetFileTable::kMaterialModelSequenceSectors, 7, 0);
  host.SetTable(AssetFileTable::kMaterialModelSequenceSectors, 8, 1);
  host.SetTable(AssetFileTable::kMaterialModelSequenceOffsets, 8, 30);
  host.read_finished = false;
}

int StartSequenceLoad(FakeAssetHost& host, ActorAssetRequest& request) {
  ActorAssetLoadState state;
  return Content::UpdateActorSequenceLoad(host, state, request);
}

// Actors 2-4 hold model 9; actor 2's common sequence has flags 5.
AssetAddress AddCommonSequencePeers(FakeAssetHost& host) {
  ActorAssetRecord peer = ActorWithModel(9);
  peer.common_entry_count = 5;
  const std::array<std::byte, 8> bytes{};
  const auto resource = host.MakeSequenceResource(bytes, 5);
  auto address =
      host.BindActorSequence(2, Content::ActorSequenceKind::kCommon, resource);
  peer.common_sequence = Required(address);
  host.sequence_resource_cache[{9, 0}] = resource;
  host.actors[2] = peer;
  host.actors[3] = ActorWithModel(9);
  host.actors[4] = ActorWithModel(9);
  return peer.common_sequence;
}

// A common sequence file with flags 7 and 6 bytes of data ending in 0xC7.
AssetAddress OwnCommonSequenceFile(FakeAssetHost& host) {
  const AssetAddress file = host.AddBlock(16);
  host.Block(file)[0] = std::byte{7};
  Put32(host.Block(file), 4, 6);
  host.Block(file)[15] = std::byte{0xC7};
  return file;
}

// Parses a two-entry bank into shared bank 1 with actors 1 (model 9) and 4
// (model 10) present.
AssetAddress ParseSequenceBank(FakeAssetHost& host) {
  host.actors[1] = ActorWithModel(9);
  host.actors[4] = ActorWithModel(10);
  host.ids_by_kind.assign(16, 0);
  host.ids_by_kind[9] = 77;
  const AssetAddress file = AddSequenceBankFile(host, 2);
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kSequenceParse, 2, 0);
  request.sub_kind = 1;
  request.data = file;
  REQUIRE(Content::ParseActorSequence(host, state, request) == kAssetDone);
  return file;
}

ActorAssetRecord BattleSequenceActor(FakeAssetHost& host) {
  ActorAssetRecord actor = ActorWithModel(9);
  actor.sequence_model_id = 2;
  actor.common_animation_count = 3;
  actor.battle_sequence = host.AddBlock(4);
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
  const std::array<std::byte, 4> geometry{};
  const std::array<std::byte, Content::kActorTextureLayoutBytes> layout{};
  second_request.shared_model =
      std::make_shared<const Content::ActorModelResource>(
          ActorWithModel(2), geometry, layout, nullptr);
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

TEST_CASE("Cancelling an owner's weapon load mid-read frees its file",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.read_finished = false;
  ActorAssetRequest request = WeaponRequest(host);
  request.destination = AssetAddress::kNone;
  REQUIRE(Content::SubmitActorAssetRequest(host, request, kActorOwner));
  REQUIRE(Content::UpdateWeaponModelLoad(host, host.load_state,
                                         host.requests[0]) == kAssetPending);
  REQUIRE(host.high_blocks.size() == 1);
  CHECK(Content::CancelActorAssetRequests(host, kActorOwner));
  CHECK(host.abandoned == std::vector{ActorAssetKind::kWeaponModelLoad});
  CHECK(host.high_frees == host.high_blocks);
  CHECK_FALSE(host.load_state.weapon_file_loaded);
  CHECK_FALSE(Content::HasActorAssetRequests(host, kActorOwner));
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

namespace {
// A weapon parse stopped waiting on its primitives with its record bound;
// returns the parse request the queue head would hold.
ActorAssetRequest WeaponParseAwaitingPrimitives(FakeAssetHost& host,
                                                ActorAssetLoadState& state) {
  AddWeaponFile(host);
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 2);
  REQUIRE(state.parse_phase == 1);
  REQUIRE(host.weapons[4].has_value());
  REQUIRE(host.low_blocks.size() == 1);
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelParse);
  return request;
}

// Runs a fresh weapon load from its first step until it stops pending.
int LoadWeaponAfresh(FakeAssetHost& host) {
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  int result = kAssetPending;
  for (int step = 0; step < 4 && result == kAssetPending; ++step) {
    result = Content::UpdateWeaponModelLoad(host, state, request);
  }
  return result;
}
}  // namespace

TEST_CASE("Abandoning a weapon parse waiting on its primitives discards it",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  const ActorAssetRequest request = WeaponParseAwaitingPrimitives(host, state);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK(state.parse_phase == 0);
  CHECK_FALSE(host.weapons[4].has_value());
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.forgotten_geometry == host.low_blocks);
  CHECK(std::ranges::all_of(host.weapon_textures, [](const auto& slot) {
    return slot.references == 0;
  }));
  // The slot parses again from the start.
  CHECK(LoadWeaponAfresh(host) == kAssetDone);
  CHECK(Required(host.weapons[4]).bone_count == 2);
}

TEST_CASE("Abandoning a weapon model load mid-read frees its file block",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) ==
          kAssetPending);
  REQUIRE(host.high_blocks.size() == 1);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(state.model_phase == 0);
  CHECK_FALSE(state.weapon_file_loaded);
  CHECK(state.weapon_file == AssetAddress::kNone);
  CHECK_FALSE(host.weapons[4].has_value());
  host.read_finished = true;
  CHECK(LoadWeaponAfresh(host) == kAssetDone);
}

TEST_CASE("Abandoning a weapon model load mid-parse discards its record",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponParseAwaitingPrimitives(host, state);
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelLoad);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK_FALSE(host.weapons[4].has_value());
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(state.parse_phase == 0);
  CHECK(state.model_phase == 0);
  CHECK(state.weapon_cursor == AssetAddress::kNone);
}

TEST_CASE("Abandoning an unstarted weapon model load frees nothing",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.refuse_allocations = true;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  // The refused read leaves the loader at its start with its file unread.
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) ==
          kAssetRefused);
  REQUIRE(state.weapon_file_loaded);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK(host.high_frees.empty());
  CHECK_FALSE(state.weapon_file_loaded);
}

namespace {
// Queues actor 3's battle sequence for kActorOwner and starts its read.
void StartOwnedBattleSequence(FakeAssetHost& host) {
  AddBattleSequenceActor(host);
  REQUIRE(Content::SubmitActorAssetRequest(
      host, Request(ActorAssetKind::kSequenceLoad, 3, 2), kActorOwner));
  REQUIRE(Content::UpdateActorSequenceLoad(host, host.load_state,
                                           host.requests[0]) == kAssetPending);
  REQUIRE(host.high_blocks.size() == 1);
}
}  // namespace

TEST_CASE("Cancelling an owner's sequence load mid-read frees its file",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  StartOwnedBattleSequence(host);
  CHECK(Content::CancelActorAssetRequests(host, kActorOwner));
  CHECK(host.abandoned == std::vector{ActorAssetKind::kSequenceLoad});
  CHECK(host.high_frees == host.high_blocks);
  CHECK_FALSE(host.load_state.sequence_file_owned);
  CHECK(host.load_state.sequence_file == AssetAddress::kNone);
  CHECK_FALSE(Content::HasActorAssetRequests(host, kActorOwner));
}

TEST_CASE("A sequence load cancelled before its parse leaves nothing to parse",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  StartOwnedBattleSequence(host);
  host.read_finished = true;
  REQUIRE(Content::UpdateActorSequenceLoad(host, host.load_state,
                                           host.requests[0]) == kAssetPending);
  CHECK(Content::CancelActorAssetRequests(host, kActorOwner));
  CHECK(host.high_frees == host.high_blocks);
  // The next sequence load reads its own file, not the freed one.
  host.read_finished = false;
  ActorAssetRequest next = Request(ActorAssetKind::kSequenceLoad, 3, 2);
  CHECK(Content::UpdateActorSequenceLoad(host, host.load_state, next) ==
        kAssetPending);
  CHECK(host.reads.size() == 2);
  CHECK(host.high_blocks.size() == 2);
}

TEST_CASE("Abandoning an unstarted sequence load frees no earlier file",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddBattleSequenceActor(host);
  ActorAssetLoadState state;
  // An earlier load's file, freed when that load finished.
  const AssetAddress earlier = host.AllocateHigh(2048);
  host.FreeHigh(earlier);
  state.sequence_file = earlier;
  // A battle sequence without a file ends at its start with its flag set.
  ActorAssetRequest empty = Request(ActorAssetKind::kSequenceLoad, 3, 3);
  REQUIRE(Content::UpdateActorSequenceLoad(host, state, empty) == kAssetDone);
  REQUIRE(state.sequence_file_owned);
  Content::AbandonActorAssetLoad(host, state,
                                 Request(ActorAssetKind::kSequenceLoad, 3, 2));
  CHECK(host.high_frees == std::vector{earlier});
  CHECK_FALSE(state.sequence_file_owned);
  CHECK(state.sequence_file == AssetAddress::kNone);
}

TEST_CASE("Abandoning an actor model load frees its file block",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpTables(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 3, 20);
  REQUIRE(Content::UpdateActorModelLoad(host, state, request) == kAssetPending);
  REQUIRE(host.high_blocks.size() == 1);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(state.model_phase == 0);
  CHECK(state.model_file == AssetAddress::kNone);
  CHECK_FALSE(host.actors[3].has_value());
  // Unownable requests leave the loader alone: an effect bank still waits on
  // its texture.
  ActorAssetLoadState sequence_state;
  sequence_state.sequence_parse_phase = 1;
  ActorAssetRequest effect_bank = Request(ActorAssetKind::kSequenceLoad, 1, 1);
  effect_bank.sub_kind = 2;
  Content::AbandonActorAssetLoad(host, sequence_state, effect_bank);
  CHECK(sequence_state.sequence_parse_phase == 1);
}

TEST_CASE("Idle loaders release their parse cursors",
          "[content-slice][content][actor-assets][asset-ownership]") {
  ActorAssetLoadState state;
  state.weapon_cursor = Address(0x100);
  state.model_cursor = Address(0x200);
  state.sequence_cursor = Address(0x300);
  state.parse_phase = 1;
  state.sequence_parse_phase = 2;
  ActorAssetLoadState busy = state;
  Content::ReleaseIdleActorAssetCursors(busy);
  CHECK(busy == state);
  state.parse_phase = 0;
  state.sequence_parse_phase = 0;
  Content::ReleaseIdleActorAssetCursors(state);
  CHECK(state.weapon_cursor == AssetAddress::kNone);
  CHECK(state.model_cursor == AssetAddress::kNone);
  CHECK(state.sequence_cursor == AssetAddress::kNone);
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
  CHECK(Content::FindSharedActorModel(host, request) == 1);
  CHECK(request.shared_model == resource);
  CHECK(request.data == AssetAddress::kNone);
  request.model_id = 8;
  request.data = Address(99);
  CHECK(Content::FindSharedActorModel(host, request) == 0);
  CHECK(request.data == Address(99));
}

TEST_CASE("Shared actor sequence searches use model and sequence identities",
          "[content-slice][content][actor-assets][semantic-names][sequence]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  for (std::size_t slot = 0; slot < 4; ++slot) {
    host.actors[slot] = ActorWithModel(7);
  }
  const std::array bytes{std::byte{1}, std::byte{2}};
  const auto common = host.MakeSequenceResource(bytes, 2);
  const auto battle = host.MakeSequenceResource(bytes, 1);
  host.sequence_resource_cache[{7, 0}] = common;
  host.sequence_resource_cache[{7, 4}] = battle;
  for (const int sequence : {0, 4}) {
    Required(host.actors[2]).model_id = 7;
    auto request = Request(ActorAssetKind::kSequenceLoad, 2, sequence);
    CHECK(Content::FindSharedActorSequence(host, request) == 1);
    CHECK(request.shared_sequence == (sequence == 0 ? common : battle));
    CHECK(request.data == AssetAddress::kNone);
    Required(host.actors[2]).model_id = 8;
    request.shared_sequence.reset();
    request.data = Address(99);
    CHECK(Content::FindSharedActorSequence(host, request) == 0);
    CHECK(request.data == Address(99));
  }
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

TEST_CASE("Model geometry copies allocate a low block and refuse bad sizes",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress source = host.AddBlock(16);
  std::ranges::generate(host.Block(source), [value = 1]() mutable {
    return static_cast<std::byte>(value++);
  });
  const AssetAddress copy =
      Content::CopyModelGeometry(host, AssetAddress::kNone, source, 16);
  REQUIRE(host.low_blocks.size() == 1);
  CHECK(copy == host.low_blocks[0]);
  CHECK(std::ranges::equal(host.Block(copy), host.Block(source)));
  const AssetAddress small = host.AddBlock(8);
  CHECK(Content::CopyModelGeometry(host, small, source, 16) == small);
  CHECK(host.Block(small)[7] == std::byte{8});
  CHECK(Content::CopyModelGeometry(host, AssetAddress::kNone, source, -1) ==
        AssetAddress::kNone);
  host.refuse_allocations = true;
  CHECK(Content::CopyModelGeometry(host, AssetAddress::kNone, source, 16) ==
        AssetAddress::kNone);
  CHECK(host.refusals == std::vector<std::string>{"model geometry copy",
                                                  "model geometry size",
                                                  "model geometry block"});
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
      CHECK(Content::FindSharedWeaponModel(host, request) == 1);
      CHECK(request.shared_weapon == resource);
      CHECK(request.data == data);
    }
  }
}

TEST_CASE("Weapon loads read their WEP file at the table's disc sector",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], AssetFileStream::kWeapon, kWepSector, 2048));
  REQUIRE(host.high_blocks.size() == 1);
  CHECK(host.reads[0].destination == host.high_blocks[0]);
  CHECK(state.model_phase == 1);
}

TEST_CASE("Weapon loads wait for the WEP read before releasing it",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 1);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(host.released_reads.empty());
  host.read_finished = true;
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(state.model_phase == 2);
  CHECK(host.released_reads == std::vector{AssetFileStream::kWeapon});
}

TEST_CASE("Weapon loads read a file the disc queue refuses before waiting",
          "[content-slice][content][actor-assets][disc-queue]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.accept_reads = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(host.reads.size() == 1);
  REQUIRE(host.refused_reads.size() == 1);
  CHECK(host.refused_reads[0].file.sector == kWepSector);
  CHECK(host.refused_reads[0].destination == host.high_blocks.at(0));
  CHECK(state.model_phase == 2);
}

TEST_CASE("Weapon loads parse a WEP file the disc queue refused",
          "[content-slice][content][actor-assets][disc-queue]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.accept_reads = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 1);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.bone_count == 2);
  CHECK(host.refusals.empty());
}

TEST_CASE("Failed weapon reads free their file without parsing or fallback",
          "[content][actor-assets][asset-read-failure]") {
  const bool fallback = GENERATE(false, true);
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.fail_reads = !fallback;
  host.accept_reads = !fallback;
  host.fail_fallback_reads = fallback;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(host.low_blocks.empty());
  CHECK_FALSE(host.weapons[4].has_value());
  CHECK(request.data == AssetAddress::kNone);
  CHECK(host.refused_reads.size() == (fallback ? 1 : 0));
  CHECK(host.refusals == std::vector<std::string>{"asset file read"});
  host.fail_reads = host.fail_fallback_reads = false;
  host.accept_reads = true;
  CHECK(LoadWeaponAfresh(host) == kAssetDone);
}

TEST_CASE("Weapon files parse the header, geometry and palettes",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  CHECK(state.parse_phase == 1);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.bone_count == 2);
  CHECK(model.triangle_count == 1);
  CHECK(model.model_id == kWepModel);
}

TEST_CASE("Weapon files keep their geometry block and every palette",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 2);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  REQUIRE(host.low_blocks.size() == 1);
  CHECK(model.geometry == host.low_blocks[0]);
  CHECK(model.palette_color_count == 48);
  CHECK(model.working_palette[15] == 0x100F);
  CHECK(model.palettes[6][31] == 0x261F);
}

TEST_CASE("Weapon files upload their texture into the first free slot",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.weapon_textures[0].references = 1;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  static_cast<void>(Content::UpdateWeaponModelLoad(host, state, request));
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetPending);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.texture_slot == 1);
  CHECK(model.palette_slot_offset == 20);
  CHECK(host.weapon_textures[1].references == 1);
  REQUIRE(host.images.size() == 1);
  CHECK(SameRect(host.images[0].rect, {.x = 32, .y = 0xE0, .w = 16, .h = 32}));
  CHECK(host.images[0].bytes == kWepTextureBytes);
  CHECK(host.images[0].first == std::byte{0x77});
}

TEST_CASE("Weapon primitives move UVs into the texture rows and copy the bones",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  static_cast<void>(Content::UpdateWeaponModelLoad(host, state, request));
  static_cast<void>(Content::UpdateWeaponModelLoad(host, state, request));
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  const std::span<std::byte> triangle =
      host.Block(host.low_blocks.at(0)).subspan(kWepPolygonAt);
  CHECK(triangle[kTriangleUvAt] == std::byte{0x08});
  CHECK(triangle[kTriangleUvAt + 1] == std::byte{0xE8});
  CHECK(triangle[kTriangleUvAt + 5] == std::byte{0xE8});
  REQUIRE(host.weapon_bones[4].size() == 16);
  CHECK(host.weapon_bones[4][0] == std::byte{0xB0});
  REQUIRE(host.geometry_records.size() == 1);
  CHECK(host.geometry_records[0].bytes == kWepGeometryBytes);
}

TEST_CASE("Weapon loads finish with the owner's attachment bone",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  host.bone_tag = GENERATE(0, 5);
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 2);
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
  AddWeaponFile(host);
  host.bone_tag = -4;
  SECTION("Missing owner") { host.bone_tag = -1; }
  SECTION("Owner lacks the requested tag") {}
  VS::test_support::ChannelWarnings warnings("content");
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 2);
  REQUIRE(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.attachment_bone == std::optional<std::uint32_t>{});
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "weapon 4 owner 1 attachment tag 2 refused: lookup status " +
            std::to_string(host.bone_tag)});
}

TEST_CASE("Weapon loads finish with the material palette and free the WEP file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  StepWeaponLoad(host, state, request, 3);
  const WeaponAssetRecord& model = Required(host.weapons[4]);
  CHECK(model.working_palette[16] == 0x2300);
  REQUIRE(host.cluts.size() == 1);
  CHECK(SameClut(host.cluts[0], {.row = 14, .first = 160, .count = 48}));
  CHECK(host.high_frees == host.high_blocks);
  CHECK(state.model_phase == 0);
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

TEST_CASE("Weapon releases free unshared geometry and drop texture references",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  WeaponAssetRecord model;
  model.bone_count = 2;
  model.actor_id = 1;
  model.model_id = 12;
  model.geometry = host.AddBlock(16);
  model.texture_slot = 6;
  model.wide_texture = true;
  host.weapons[5] = model;
  host.weapon_textures[6].references = 2;
  host.weapon_textures[7].references = 1;
  CHECK(Content::ReleaseWeaponModel(host, 5) == 0);
  CHECK(host.forgotten_geometry == std::vector{model.geometry});
  CHECK(host.low_frees == std::vector{model.geometry});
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

TEST_CASE("Weapon releases free private geometry and retain shared definitions",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const auto pair = MakeSharedWeapons(host);
  CHECK(pair.copy != pair.original);
  CHECK(Content::ReleaseWeaponModel(host, 4) == 0);
  CHECK(host.low_frees == std::vector{pair.original});
  CHECK_FALSE(pair.resource.expired());
  CHECK(Content::ReleaseWeaponModel(host, 6) == 0);
  CHECK(host.low_frees == std::vector{pair.original, pair.copy});
  CHECK(pair.resource.expired());
  CHECK(host.weapon_textures[3].references == 0);
  CHECK(host.cleared_weapons == std::vector{4, 6});
}

TEST_CASE("Actor model loads fall back to model zero's SHP file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpTables(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kActorModelLoad, 3, 20);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetPending);
  CHECK(request.model_id == 0);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], AssetFileStream::kActorModel, 95007, 4096));
  CHECK(state.model_phase == 1);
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
  host.read_finished = false;
}

void CheckImportedModelRead(
    FakeAssetHost& host, std::uint8_t model,
    const VS::Extract::ImportedEnemyActorBinding& imported,
    std::span<const Content::DataStore::Entry> files) {
  CAPTURE(model);
  if (!imported.secondary_source) FAIL("missing imported secondary source");
  const auto file = std::ranges::find(files, *imported.secondary_source,
                                      &Content::DataStore::Entry::path);
  if (file == files.end()) FAIL("imported source has no file entry");
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kActorModelLoad, 3, model + 1);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetPending);
  if (host.reads.empty()) FAIL("native model loader made no source read");
  CHECK(SameRead(
      host.reads.back(), AssetFileStream::kActorModel,
      static_cast<std::int32_t>(file->lba),
      static_cast<std::int32_t>(file->SectorCount() *
                                Content::DataStore::kDataSectorBytes)));
  CHECK(imported.actor.secondary_body ==
        VS::test_support::Required(
            VS::Extract::ShpModelIdForDiscPath(file->path)));
}

std::size_t CheckImportedZoneBodies(
    FakeAssetHost& host, const Content::ZndFile& zone,
    const VS::Extract::SourceFile& battle,
    const VS::Extract::SourceFile& executable,
    std::span<const Content::DataStore::Entry> files) {
  if (executable.bytes.size() < 0x40788) FAIL("missing source actor policy");
  std::size_t secondary = 0;
  for (std::size_t slot = 0; slot < zone.enemies.size(); ++slot) {
    const auto& enemy = zone.enemies[slot];
    if (auto valid = Content::CheckZoneReservedBytes(enemy.data, slot);
        !valid) {
      FAIL(valid.error());
    }
    const auto model = std::to_integer<std::uint8_t>(enemy.data[2]);
    const auto imported = VS::test_support::Required(
        VS::Extract::ImportEnemyActorBinding(battle, executable, files, model));
    const bool expected =
        model != 0x7F && executable.bytes[0x40688 + model] != std::byte{0};
    CHECK(imported.actor.secondary_body.has_value() == expected);
    if (!expected) continue;
    ++secondary;
    CheckImportedModelRead(host, model, imported, files);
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
  const auto imported =
      VS::Extract::ImportEnemyActorBinding(battle, executable, files, model);
  if (selected == 256 && !fallback) {
    ActorAssetLoadState state;
    auto request = Request(ActorAssetKind::kActorModelLoad, 3, 256);
    CHECK(Content::UpdateActorModelLoad(*owner, state, request) ==
          kAssetRefused);
    CHECK_FALSE(imported.has_value());
    return;
  }
  if (!imported) FAIL(imported.error());
  CheckImportedModelRead(*owner, model, *imported, files);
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
    secondary +=
        CheckImportedZoneBodies(*owner, zone, battle, executable, files);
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
  host.read_finished = false;
}

void CheckImportedAnimationRead(
    FakeAssetHost& host,
    const VS::Extract::ImportedEnemyAnimationBinding& imported,
    std::span<const Content::DataStore::Entry> files, std::uint8_t category,
    std::uint8_t selected) {
  if (!imported.source || !imported.animation) {
    FAIL("Missing animation binding");
  }
  CHECK_FALSE(imported.refuse_animation);
  const auto file = std::ranges::find(files, *imported.source,
                                      &Content::DataStore::Entry::path);
  if (file == files.end()) FAIL("Missing bound animation source");
  ActorAssetLoadState state;
  auto request = Request(ActorAssetKind::kSequenceLoad, 3, selected & 15);
  request.sub_kind = 5;
  request.material = category;
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetPending);
  if (host.reads.empty()) FAIL("No native special-animation read");
  CHECK(
      SameRead(host.reads.back(), AssetFileStream::kSequence,
               static_cast<std::int32_t>(file->lba),
               static_cast<std::int32_t>(file->SectorCount() * kSectorBytes)));
  CHECK(*imported.animation ==
        VS::test_support::Required(
            VS::Extract::SeqAnimationIdForDiscPath(file->path)));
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
  auto before = Required(host.actors[3]);
  before.battle_sequence = host.AddBlock(32);
  host.actors[3] = before;
  const auto reads = host.reads.size();
  for (int repeat = 0; repeat < 2; ++repeat) {
    ActorAssetLoadState state;
    auto request = Request(ActorAssetKind::kSequenceLoad, 3, selection & 15);
    request.sub_kind = 5;
    request.material = category;
    host.refusals.clear();
    CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
          kAssetRefused);
    CHECK(host.actors[3] == before);
    CHECK(host.reads.size() == reads);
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
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, {}, 2, 2, 141,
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
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, files, archetype, 9, 7,
          action, selected));
  const auto host = std::make_unique<FakeAssetHost>();
  auto actor = ActorWithModel(9);
  actor.special_sequence_lbas[1] = 7000;
  actor.special_sequence_sizes[1] = 4096;
  host->actors[3] = actor;
  host->read_finished = false;
  CheckImportedAnimationRead(*host, imported, files, 7, selected);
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
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          battle, files, {}, 2, 7, 141, 3));
  const auto host = std::make_unique<FakeAssetHost>();
  ImportSpecialTables(*host, battle);
  host->actors[3] = ActorWithModel(2);
  CheckImportedAnimationRead(*host, imported, files, 7, 3);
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
      battle, {}, archetype, model, category, action, selection);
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
  const auto refused =
      VS::Extract::ImportEnemyAnimationBinding(battle, files, {}, 2, 2, 141, 1);
  if (refused) FAIL("Unmatched special animation source was accepted");
  CHECK(refused.error().contains("no extracted .SEQ file's read"));
}

TEST_CASE("Enemy animation import excludes selectors unused by presentation",
          "[enemy-animation-import]") {
  const auto action = GENERATE(std::uint16_t{1}, std::uint16_t{140},
                               std::uint16_t{224}, std::uint16_t{255});
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, {}, 9, 2, action, 1));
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
      {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, {}, archetype, 9, 2, 165, 2);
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
      const auto imported =
          VS::test_support::Required(VS::Extract::ImportEnemyAnimationBinding(
              battle, store.Entries(), *archetype, model, category,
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
      CheckImportedAnimationRead(host, imported, store.Entries(), category,
                                 action.effect_model);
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

TEST_CASE(
    "A cached Ashley model still reloads her resident texture from the file",
    "[content-slice][content][actor-assets][asset-immutable-sharing]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  host.SetTable(AssetFileTable::kShpSectors, Content::kAshleyTextureModelId, 2);
  host.SetTable(AssetFileTable::kShpOffsets, Content::kAshleyTextureModelId, 7);
  host.read_finished = false;
  host.actors[0] = ActorWithModel(Content::kAshleyTextureModelId);
  const auto geometry = host.AddBlock(0x40);
  Required(host.actors[0]).model = geometry;
  static_cast<void>(host.RememberActorResource(0));
  auto request = Request(ActorAssetKind::kActorModelLoad, 0,
                         Content::kAshleyTextureModelId);
  ActorAssetLoadState state;
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetPending);
  REQUIRE(host.reads.size() == 1);
  CHECK(host.reads[0].stream == AssetFileStream::kActorModel);
  CHECK(state.model_file_allocated);
  CHECK(request.data != AssetAddress::kNone);
  CHECK(Required(host.actors[0]).model == geometry);
}

TEST_CASE("Actor model loads refuse a model missing from the SHP table",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpTables(host);
  ActorAssetLoadState state;
  ActorAssetRequest missing = Request(ActorAssetKind::kActorModelLoad, 3, 30);
  CHECK(Content::UpdateActorModelLoad(host, state, missing) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"actor model file table"});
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

namespace {
// Model 9's SHP file, 2 sectors at offset 7 (30DB0.c:1100-1235): `quads`
// quads its 0x40-byte model's empty polygon section cannot hold, an 8-byte
// embedded sequence and a 16x64 texture with 16 palette words, one slot.
constexpr int kShpModel = 9;
constexpr std::int32_t kShpSector = 7 + 95000;
constexpr std::size_t kShpModelAt = 0xF8;
constexpr std::uint32_t kShpModelBytes = 0x40;

std::vector<std::byte> ShpFile(std::uint32_t quads) {
  std::vector<std::byte> file(2 * kSectorBytes);
  const std::span<std::byte> bytes(file);
  Put32(bytes, 8, quads);
  Put32(bytes, kShpModelAt - 4, kShpModelBytes);
  Put32(bytes, kShpModelAt + 0x3C, kShpModelBytes);
  std::size_t at = kShpModelAt + kShpModelBytes;
  Put32(bytes, at + 4, 8);
  at += 16;
  Put32(bytes, at, 0x500);
  bytes[at + 5] = std::byte{8};
  bytes[at + 6] = std::byte{32};
  bytes[at + 7] = std::byte{16};
  return file;
}

// The SHP tables name model 9's file; `quads` adds it to the disc, without
// which its read delivers zeros.
void AddShpFile(FakeAssetHost& host, std::optional<std::uint32_t> quads) {
  host.SetTable(AssetFileTable::kShpSectors, Index(kShpModel), 2);
  host.SetTable(AssetFileTable::kShpOffsets, Index(kShpModel), 7);
  if (quads) {
    host.AddDiscFile(kShpSector, ShpFile(*quads));
  }
  host.origins.assign(4 * Index(Content::kActorTextureSlots), 0);
  host.rows.assign(Content::kActorTextureSlots, 0);
}

ActorAssetRequest ShpRequest(FakeAssetHost& host, int slot) {
  ActorAssetRequest request =
      Request(ActorAssetKind::kActorModelLoad, slot, kShpModel);
  request.destination = host.AddBlock(8);
  request.sub_kind = 0xFF;
  return request;
}

// Runs `steps` load steps, or until the load stops pending.
int LoadActorModel(FakeAssetHost& host, ActorAssetLoadState& state,
                   ActorAssetRequest& request, int steps = 4) {
  int result = kAssetPending;
  for (int step = 0; step < steps && result == kAssetPending; ++step) {
    result = Content::UpdateActorModelLoad(host, state, request);
  }
  return result;
}

int LoadActorModel(FakeAssetHost& host, int slot) {
  ActorAssetLoadState state;
  ActorAssetRequest request = ShpRequest(host, slot);
  return LoadActorModel(host, state, request);
}

bool HoldsNoActorTextures(const FakeAssetHost& host) {
  return std::ranges::all_of(host.actor_textures, [](const auto& slot) {
    return slot.references == 0;
  });
}

// `slot` is empty and its texture references and low blocks are returned.
bool DiscardedActor(const FakeAssetHost& host, int slot) {
  return !host.actors.at(Index(slot)).has_value() &&
         HoldsNoActorTextures(host) && host.low_frees == host.low_blocks;
}

void CheckImmutableModelStorage(FakeAssetHost& host,
                                const ActorAssetRecord& actor) {
  CHECK(host.low_blocks == std::vector{actor.model});
  CHECK_FALSE(host.ReadBytes(actor.owned_sequence, 1).empty());
  CHECK(host.Bytes(actor.owned_sequence, 1).empty());
}
}  // namespace

TEST_CASE("Actor model files load and fix their primitives to place the actor",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  CHECK(LoadActorModel(host, 3) == kAssetDone);
  CHECK(host.refusals.empty());
  const ActorAssetRecord& actor = Required(host.actors[3]);
  CHECK(actor.model_id == kShpModel);
  CHECK(actor.holds_texture_slots);
  CHECK(actor.texture_slot == 0);
  CHECK(host.actor_textures[0].references == 1);
  CheckImmutableModelStorage(host, actor);
  CHECK(host.placements.size() == 1);
}

TEST_CASE("A refused actor model parse discards the record it bound",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, std::nullopt);
  CHECK(LoadActorModel(host, 3) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"actor model size"});
  CHECK_FALSE(host.actors[3].has_value());
  // A later load of the model reads its file rather than sharing the
  // discarded record.
  CHECK(LoadActorModel(host, 4) == kAssetRefused);
  CHECK(host.reads.size() == 2);
  CHECK_FALSE(host.actors[4].has_value());
  CHECK(host.high_frees == host.high_blocks);
}

TEST_CASE("A refused actor texture releases its slots and blocks",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  host.origins.clear();
  CHECK(LoadActorModel(host, 3) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"actor texture"});
  CHECK_FALSE(host.actors[3].has_value());
  CHECK(HoldsNoActorTextures(host));
  CHECK(host.low_blocks.size() == 1);
  CHECK_FALSE(host.actor_sequences[3][0]);
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.retired_pages.empty());
}

TEST_CASE("A refused actor texture in the fallback slot retires its page",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  host.origins.clear();
  for (int slot = 0; slot < 12; ++slot) {
    host.actor_textures.at(Index(slot)).references = 1;
  }
  CHECK(LoadActorModel(host, 3) == kAssetRefused);
  REQUIRE(host.reserved_pages.size() == 1);
  CHECK(host.actor_textures[20].references == 0);
  REQUIRE(host.retired_pages.size() == 1);
  CHECK(host.retired_pages[0].first == 31);
  CHECK(host.retired_pages[0].count == 1);
  CHECK_FALSE(host.actors[3].has_value());
}

TEST_CASE("A refused primitives pass discards the actor on its second frame",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 1);
  ActorAssetLoadState state;
  ActorAssetRequest request = ShpRequest(host, 3);
  CHECK(LoadActorModel(host, state, request, 2) == kAssetPending);
  REQUIRE(state.parse_phase == 1);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"actor primitives"});
  CHECK(DiscardedActor(host, 3));
}

TEST_CASE("A refused companion link discards the copied record",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  request.sub_kind = 9;
  request.texture_slot = 0xFC;
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"companion parent"});
  CHECK_FALSE(host.actors[3].has_value());
  CHECK(host.actors[2].has_value());
  CHECK(HoldsNoActorTextures(host));
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.low_blocks.size() == 1);
}

TEST_CASE("Abandoning an actor parse waiting on its primitives discards it",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  ActorAssetLoadState state;
  ActorAssetRequest request = ShpRequest(host, 3);
  CHECK(LoadActorModel(host, state, request, 2) == kAssetPending);
  REQUIRE(state.parse_phase == 1);
  Content::AbandonActorAssetLoad(host, state, request);
  CHECK(state.model_phase == 0);
  CHECK(state.parse_phase == 0);
  CHECK(DiscardedActor(host, 3));
  CHECK(host.high_frees == host.high_blocks);
  // The slot loads again from the start.
  CHECK(LoadActorModel(host, 3) == kAssetDone);
  CHECK(host.reads.size() == 2);
}

TEST_CASE("Abandoning an unstarted model load frees no earlier file",
          "[content-slice][content][actor-assets][asset-ownership]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  ActorAssetLoadState state;
  ActorAssetRequest loaded = ShpRequest(host, 3);
  REQUIRE(LoadActorModel(host, state, loaded) == kAssetDone);
  REQUIRE(host.high_frees == host.high_blocks);
  // A refused file read leaves the loader at its start, still naming the
  // file the finished load freed.
  ActorAssetRequest refused = Request(ActorAssetKind::kActorModelLoad, 2, 30);
  refused.destination = host.AddBlock(8);
  REQUIRE(Content::UpdateActorModelLoad(host, state, refused) == kAssetRefused);
  Content::AbandonActorAssetLoad(host, state, ShpRequest(host, 4));
  CHECK(host.high_frees == host.high_blocks);
  CHECK_FALSE(state.model_file_allocated);
  CHECK(state.model_file == AssetAddress::kNone);
}

TEST_CASE("A second frame whose actor was released ends the parse",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  ActorAssetLoadState state;
  ActorAssetRequest request = ShpRequest(host, 3);
  CHECK(LoadActorModel(host, state, request, 2) == kAssetPending);
  REQUIRE(state.parse_phase == 1);
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"actor record"});
  CHECK(state.parse_phase == 0);
  // The next parse starts from its file instead of a stale second frame.
  ActorAssetRequest next = ShpRequest(host, 4);
  CHECK(LoadActorModel(host, state, next) == kAssetDone);
  CHECK(Required(host.actors[4]).model_id == kShpModel);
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
  CHECK(host.reads.empty());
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

TEST_CASE("Shared actor models copy immutable geometry and retain textures",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  CHECK(request.shared_model == host.actor_resources[2]);
  CHECK(request.data == AssetAddress::kNone);
  CHECK(host.actor_textures[5].references == 1);
  CHECK(host.actor_textures[6].references == 1);
  const ActorAssetRecord& actor = Required(host.actors[3]);
  CheckPrivateModelCopy(host, 2, 3);
  CHECK(actor.scale == 0x1234);
  CHECK(actor.attach_parent == 0xFF);
}

TEST_CASE("Shared actor models place the actor and upload both palettes",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = SharedModelRequest(host);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetDone);
  REQUIRE(host.placements.size() == 1);
  CHECK(host.placements[0].mode == 2);
  REQUIRE(host.cluts.size() == 2);
  CHECK(host.cluts[0].row == 7);
  CHECK(host.cluts[1].row == 0x19);
}

TEST_CASE("Actor model releases stop sounds and free files and texture slots",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = ActorWithModel(9);
  actor.model = host.AddBlock(0x40);
  Put32(host.Block(actor.model), 0x30, 0x20);
  actor.owned_sequence = host.AddBlock(4);
  actor.common_sequence = host.AddBlock(4);
  actor.holds_texture_slots = true;
  actor.texture_slot = 20;
  host.actors[3] = actor;
  host.actor_textures[20].references = 1;
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(host.stopped_sounds == std::vector{Offset(actor.model, 0x20)});
  CHECK(host.low_frees ==
        std::vector{actor.model, actor.owned_sequence, actor.common_sequence});
  CHECK(host.actor_textures[20].references == 0);
  REQUIRE(host.retired_pages.size() == 1);
  CHECK(host.retired_pages[0].first == 31);
  CHECK(host.cleared_actors == std::vector{3});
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
  const auto pair = MakeSharedActors(host);
  CHECK(Content::ReleaseActorModel(host, 3) == 0);
  CHECK(host.stopped_sounds.empty());
  CHECK(host.low_frees == std::vector{pair.original});
  CHECK_FALSE(pair.model.expired());
  CHECK_FALSE(pair.common.expired());
  CHECK(host.actors[5].has_value());
  ActorAssetRecord modelless = ActorWithModel(0x7F);
  host.actors[6] = modelless;
  CHECK(Content::ReleaseActorModel(host, 6) == 0);
  CHECK(host.low_frees == std::vector{pair.original});
  ReleaseLastSharedActor(host, pair);
}

TEST_CASE("Battle sequence loads read the actor's own sequence table",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddBattleSequenceActor(host);
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kSequenceLoad, 3, 2);
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetPending);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], AssetFileStream::kSequence, 5000, 6144));
  CHECK(request.data == host.high_blocks.at(0));
  CHECK(state.sequence_file_owned);
  CHECK(host.queued.empty());
}

TEST_CASE("Battle sequence loads end at once without a sequence file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddBattleSequenceActor(host);
  ActorAssetLoadState state;
  ActorAssetRequest empty = Request(ActorAssetKind::kSequenceLoad, 3, 3);
  CHECK(Content::UpdateActorSequenceLoad(host, state, empty) == kAssetDone);
  CHECK(host.reads.empty());
}

TEST_CASE("Player battle sequence loads also queue the material sequence",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = ActorWithModel(0);
  actor.battle_sequence_lbas[4] = 6000;
  actor.battle_sequence_sizes[4] = 0x0800;
  host.actors[0] = actor;
  host.read_finished = false;
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kSequenceLoad, 0, 4);
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetPending);
  REQUIRE(host.queued.size() == 1);
  CHECK(host.queued[0].kind == 7);
  CHECK(host.queued[0].sub_kind == 3);
  CHECK(host.queued[0].material == 4);
  CHECK(host.requests[0] == host.queued[0]);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], AssetFileStream::kSequence, 6000, 2048));
}

TEST_CASE("Sequence files come from the table of each request sub kind",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddSequenceTables(host);
  ActorAssetRequest bank = Request(ActorAssetKind::kSequenceLoad, 2, 5);
  bank.sub_kind = 1;
  CHECK(StartSequenceLoad(host, bank) == kAssetPending);
  ActorAssetRequest material = Request(ActorAssetKind::kSequenceLoad, 0, 0);
  material.sub_kind = 3;
  material.material = 6;
  CHECK(StartSequenceLoad(host, material) == kAssetPending);
  ActorAssetRequest pair = Request(ActorAssetKind::kSequenceLoad, 0, 3);
  pair.sub_kind = 4;
  pair.material = 1;
  CHECK(StartSequenceLoad(host, pair) == kAssetPending);
  CHECK(ReadSectors(host) ==
        std::vector<std::int32_t>{10 + 0x19797, 20 + 0x18043, 30 + 0x1943E});
  CHECK(host.low_blocks.size() == 1);
  CHECK(host.high_blocks.size() == 2);
}

TEST_CASE("Material model sequence requests rewrite their material and model",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddSequenceTables(host);
  ActorAssetRequest pair = Request(ActorAssetKind::kSequenceLoad, 0, 3);
  pair.sub_kind = 4;
  pair.material = 1;
  CHECK(StartSequenceLoad(host, pair) == kAssetPending);
  CHECK(pair.material == 2);
  CHECK(pair.model_id == 0);
  CHECK(ReadSectors(host) == std::vector<std::int32_t>{30 + 0x1943E});
}

TEST_CASE("Special sequence files come from the actor or end without one",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = ActorWithModel(9);
  actor.special_sequence_lbas[1] = 7000;
  actor.special_sequence_sizes[1] = 0x1000;
  host.actors[3] = actor;
  host.read_finished = false;
  ActorAssetLoadState none_state;
  ActorAssetRequest none = Request(ActorAssetKind::kSequenceLoad, 3, 0);
  none.sub_kind = 5;
  CHECK(Content::UpdateActorSequenceLoad(host, none_state, none) == kAssetDone);
  ActorAssetLoadState special_state;
  ActorAssetRequest special = Request(ActorAssetKind::kSequenceLoad, 3, 2);
  special.sub_kind = 5;
  CHECK(Content::UpdateActorSequenceLoad(host, special_state, special) ==
        kAssetPending);
  REQUIRE(host.reads.size() == 1);
  CHECK(host.reads[0].file.sector == 7000);
  CHECK(host.reads[0].file.bytes == 4096);
  ActorAssetLoadState unknown_state;
  ActorAssetRequest unknown = Request(ActorAssetKind::kSequenceLoad, 3, 1);
  unknown.sub_kind = 6;
  CHECK(Content::UpdateActorSequenceLoad(host, unknown_state, unknown) ==
        kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"sequence sub kind"});
}

TEST_CASE("Common sequences share a peer's sequence",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress peer_sequence = AddCommonSequencePeers(host);
  ActorAssetLoadState state;
  ActorAssetRequest shared = Request(ActorAssetKind::kSequenceParse, 3, 0);
  shared.shared_sequence = host.actor_sequences[2][1];
  CHECK(Content::ParseActorSequence(host, state, shared) == kAssetDone);
  const ActorAssetRecord& actor = Required(host.actors[3]);
  CHECK(actor.common_sequence == peer_sequence);
  CHECK(actor.common_entry_count == 5);
}

TEST_CASE("Common sequences copy an actor's own sequence file",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  static_cast<void>(AddCommonSequencePeers(host));
  ActorAssetLoadState state;
  ActorAssetRequest shared = Request(ActorAssetKind::kSequenceParse, 3, 0);
  shared.shared_sequence = host.actor_sequences[2][1];
  static_cast<void>(Content::ParseActorSequence(host, state, shared));
  ActorAssetRequest own = Request(ActorAssetKind::kSequenceParse, 4, 0);
  own.data = OwnCommonSequenceFile(host);
  CHECK(Content::ParseActorSequence(host, state, own) == kAssetDone);
  CHECK(host.low_blocks.empty());
  const ActorAssetRecord& actor = Required(host.actors[4]);
  CHECK(actor.common_sequence != Required(host.actors[3]).common_sequence);
  CHECK(actor.common_entry_count == 7);
  const auto bytes = host.ReadBytes(actor.common_sequence, 8);
  REQUIRE(bytes.size() == 8);
  CHECK(bytes[7] == std::byte{0xC7});
  REQUIRE(host.sequence_banks.size() == 2);
  CHECK(host.sequence_banks[1].bytes == 8);
}

TEST_CASE("Shared sequence banks parse their entries",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress file = ParseSequenceBank(host);
  const SharedSequenceBank& bank = host.banks[1];
  CHECK(bank.data == file);
  CHECK(bank.animation_ids[1] == 9);
  CHECK(bank.animation_ids[2] == -1);
  CHECK(bank.entry_params[1] == 0x41);
  CHECK(bank.animation_data[0] == Offset(file, 28));
  CHECK(bank.animation_data[1] == Offset(file, 44));
  CHECK(host.embedded_banks.size() == 2);
}

TEST_CASE("Shared sequence banks bind every present actor",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress file = ParseSequenceBank(host);
  const ActorAssetRecord& first = Required(host.actors[1]);
  const ActorAssetRecord& second = Required(host.actors[4]);
  CHECK(first.shared_sequences[1] == Offset(file, 52));
  CHECK(first.texture_row_offsets[1] == 0x41);
  CHECK(second.shared_sequences[1] == Offset(file, 36));
  CHECK(second.texture_row_offsets[1] == 0x30);
}

TEST_CASE("Shared sequence banks refuse a loaded bank, a bad count or bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetLoadState state;
  ActorAssetRequest request = Request(ActorAssetKind::kSequenceParse, 2, 0);
  request.sub_kind = 1;
  request.data = AddSequenceBankFile(host, 2);
  host.banks[1].data = host.AddBlock(4);
  CHECK(Content::ParseActorSequence(host, state, request) == kAssetRefused);
  CHECK(host.refusals.empty());
  host.banks[1] = SharedSequenceBank{};
  request.data = AddSequenceBankFile(host, 16);
  CHECK(Content::ParseActorSequence(host, state, request) == kAssetRefused);
  CHECK(host.banks[1].data == AssetAddress::kNone);
  request.target_slot = 5;
  CHECK(Content::ParseActorSequence(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"shared sequence count",
                                                  "shared sequence bank"});
}

TEST_CASE("Shared sequence binding prefers the kind's id and marks no row",
          "[content-slice][content][actor-assets]") {
  SharedSequenceBank bank;
  bank.animation_ids = {4, 7, -1};
  bank.entry_params = {0x11, 0x22};
  bank.animation_data[0] = Address(0x1000);
  bank.animation_data[1] = Address(0x2000);
  const std::array<std::uint8_t, 8> ids_by_kind{0, 0, 0, 7, 0, 0, 0, 0};
  ActorAssetRecord actor = ActorWithModel(3);
  CHECK(Content::BindSharedActorSequence(bank, 2, ids_by_kind, actor));
  CHECK(actor.shared_sequences[2] == Address(0x2008));
  CHECK(actor.texture_row_offsets[2] == 0xFF);
  actor.model_id = 4;
  CHECK(Content::BindSharedActorSequence(bank, 0, ids_by_kind, actor));
  CHECK(actor.shared_sequences[0] == Address(0x1008));
  CHECK(actor.texture_row_offsets[0] == 0x11);
  const ActorAssetRecord before = actor;
  CHECK_FALSE(Content::BindSharedActorSequence(bank, 4, ids_by_kind, actor));
  CHECK(actor == before);
}

std::shared_ptr<Content::AnimationSetDocument> NativeSharedSet() {
  auto set = std::make_shared<Content::AnimationSetDocument>();
  set->file.entries = {{.selector = 7,
                        .texture_row = std::nullopt,
                        .animation = {.bones = 1, .bank = {}}},
                       {.selector = 4,
                        .texture_row = 17,
                        .animation = {.bones = 1, .bank = {}}}};
  set->actor_models = {{7,
                        {{.model_id = "model.seven", .legacy_model_id = 7},
                         {.model_id = "model.three", .legacy_model_id = 3}}},
                       {4, {{.model_id = "model.four", .legacy_model_id = 4}}}};
  set->skeletons = {{7, {std::nullopt}}, {4, {std::nullopt}}};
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

std::shared_ptr<const Content::AnimationSetTextures> NativeSharedTextures(
    const std::shared_ptr<Content::AnimationSetDocument>& set) {
  set->texture_bindings[4] = {.model_id = "model.shared", .origin_y = 1};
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

ActorAssetRequest NativeSharedEffectRequest(FakeAssetHost& host) {
  AddEffectTextureFile(host);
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
  CHECK(host.reads.empty());
  CHECK(host.images.empty());
  CHECK(host.reserved_pages.empty());
  CHECK(host.high_blocks.empty());
}

// The bank `actor` binds in shared slot 2 once its model is `model`.
const Content::SeqBank* BoundSharedBank(const SharedSequenceBank& bank,
                                        ActorAssetRecord& actor,
                                        std::uint16_t model) {
  // The kind table sends models 3 and 4 to entry 7; a native set ignores it.
  constexpr std::array<std::uint8_t, 8> kIdsByKind{0, 0, 0, 7, 7, 0, 0, 0};
  actor.model_id = model;
  REQUIRE(Content::BindSharedActorSequence(bank, 2, kIdsByKind, actor));
  CHECK(actor.shared_sequences[2] == AssetAddress::kNone);
  CHECK(actor.texture_row_offsets[2] == 0xFF);
  return actor.native_shared_sequences[2].get();
}

TEST_CASE("Native shared sets bind the entry that lists the actor model",
          "[actor-assets][native-shared-set][esq]") {
  const auto definition = NativeSharedSet();
  const SharedSequenceBank bank{.native_definition = definition};
  ActorAssetRecord actor = NativeSharedActor(4);
  CHECK(BoundSharedBank(bank, actor, 4) ==
        &definition->file.entries.back().animation.bank);
  CHECK(BoundSharedBank(bank, actor, 3) ==
        &definition->file.entries.front().animation.bank);
  CHECK(BoundSharedBank(bank, actor, 5) == nullptr);
  std::ranges::reverse(definition->file.entries);
  CHECK(BoundSharedBank(bank, actor, 4) ==
        &definition->file.entries.front().animation.bank);
}

TEST_CASE("Native shared textures bind through the actor model and its depth",
          "[actor-assets][native-shared-set][native-set-textures]") {
  const auto definition = NativeSharedSet();
  const SharedSequenceBank bank{
      .native_definition = definition,
      .native_textures = NativeSharedTextures(definition)};
  const std::array<std::uint8_t, 8> kinds{0, 0, 0, 7, 7, 0, 0, 0};
  ActorAssetRecord actor = NativeSharedActor(4);
  REQUIRE(Content::BindSharedActorSequence(bank, 0, kinds, actor));
  CHECK(actor.native_shared_sequences[0].get() ==
        &definition->file.entries.back().animation.bank);
  REQUIRE(actor.native_shared_textures[0]);
  CHECK(actor.native_shared_textures[0]->origin_y == 1);
  actor.is_8bit_texture = true;
  const auto before = actor;
  CHECK_FALSE(Content::BindSharedActorSequence(bank, 0, kinds, actor));
  CHECK(actor == before);
  actor.model_id = 3;
  REQUIRE(Content::BindSharedActorSequence(bank, 0, kinds, actor));
  CHECK_FALSE(actor.native_shared_textures[0]);
}

TEST_CASE("Shared publication and retirement retain native texture owners",
          "[actor-assets][native-shared-set][native-set-textures]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest(host);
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
  const bool busy = GENERATE(false, true);
  host.bank_pages[1] = 9;
  host.retire_result = busy ? 0 : 1;
  CHECK(Content::ReleaseActorSequence(host, 2, 2) == (busy ? kAssetBusy : 0));
  CHECK(Required(host.actors[0]).native_shared_textures[1] ==
        (busy ? source : nullptr));
  CHECK(host.banks[1].native_textures ==
        (busy ? request.native_shared_textures : nullptr));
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
  CHECK(host.reads.empty());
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
    set->texture_bindings[4] = {.model_id = "model.shared"};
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
  CHECK(host.reads.empty());
  CHECK(host.low_blocks.empty());
}

TEST_CASE("Shared publication refuses equal-size incompatible hierarchies",
          "[actor-assets][native-shared-set][shared-skeleton]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto definition = NativeSharedSet();
  definition->file.entries[1].animation.bones = 3;
  definition->skeletons[4] = {std::nullopt, 0, 0};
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
  const ActorAssetRecord actor = BattleSequenceActor(host);
  host.actors[3] = actor;
  CHECK(Content::ReleaseActorSequence(host, 3, 0) == 0);
  CHECK(host.low_frees == std::vector{actor.battle_sequence});
  const ActorAssetRecord& released = Required(host.actors[3]);
  CHECK(released.battle_sequence == AssetAddress::kNone);
  CHECK(released.sequence_model_id == 0);
  CHECK(released.common_animation_count == 0);
}

TEST_CASE("Busy shared retirement preserves native actor bindings",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  host.banks[2].native_definition = NativeSharedSet();
  auto actor = NativeSharedActor(4);
  REQUIRE(Content::BindSharedActorSequence(
      host.banks[2], 2, host.SharedSequenceIdsByKind(), actor));
  host.actors[0] = actor;
  host.bank_pages[2] = 9;
  host.retire_result = 0;
  CHECK(Content::ReleaseActorSequence(host, 3, 2) == kAssetBusy);
  CHECK(host.actors[0] == actor);
  CHECK(host.banks[2].native_definition);
  CHECK(host.bank_pages[2] == 9);
  CHECK(host.texture_frame_resets.empty());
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
  CHECK(host.bank_pages[1] == 0);
  CHECK(host.images.empty());
  CHECK(host.reads.empty());
}

TEST_CASE("Clearing a shared set during its effect read releases staging",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest(host);
  host.read_finished = false;
  REQUIRE(Content::QueueActorAssetRequest(host, request) == 0);
  StageNativeSharedSet(host, host.load_state, host.requests[0]);
  REQUIRE(host.high_blocks.empty());
  host.abandon_head = false;
  CHECK_FALSE(Content::ClearActorAssetQueue(host));
  CHECK(host.requests[0] == request);
  host.abandon_head = true;
  CHECK(Content::ClearActorAssetQueue(host));
  CHECK(host.high_frees == host.high_blocks);
  CHECK(host.load_state.effect_texture_file == AssetAddress::kNone);
  CHECK_FALSE(host.banks[1].native_definition);
}

TEST_CASE("Shared effect staging acquires its page only on publication",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  auto request = NativeSharedEffectRequest(host);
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
    CHECK(host.bank_pages[1] == 0);
  }
  CHECK(host.high_frees == host.high_blocks);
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

TEST_CASE("Later legacy actor initialization refuses unproven shared skeletons",
          "[actor-assets][native-shared-set][shared-set-lifecycle]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  auto& host = *owner;
  AddShpFile(host, 0);
  auto definition =
      std::make_shared<Content::AnimationSetDocument>(*NativeSharedSet());
  auto& entry = definition->file.entries[1];
  entry.selector = kShpModel;
  entry.animation.bones = 0;
  definition->skeletons.erase(4);
  definition->skeletons[kShpModel] = {};
  definition->actor_models.erase(4);
  definition->actor_models[kShpModel] = {
      {.model_id = "model.nine", .legacy_model_id = kShpModel}};
  host.banks[0].native_definition = definition;
  ActorAssetLoadState state;
  auto request = ShpRequest(host, 3);
  const int result = LoadActorModel(host, state, request);
  CHECK(result == kAssetRefused);
  CHECK_FALSE(host.actors[3]);
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.high_frees == host.high_blocks);
}

TEST_CASE("Battle sequence releases keep a sequence a peer shares",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = BattleSequenceActor(host);
  auto sequence =
      host.MakeSequenceResource(host.Block(actor.battle_sequence), 1);
  std::weak_ptr retained = sequence;
  auto address =
      host.BindActorSequence(3, Content::ActorSequenceKind::kBattle, sequence);
  actor.battle_sequence = Required(address);
  REQUIRE(
      host.BindActorSequence(5, Content::ActorSequenceKind::kBattle, sequence));
  sequence.reset();
  host.actors[3] = actor;
  host.actors[5] = actor;
  CHECK(Content::ReleaseActorSequence(host, 3, 0) == 0);
  CHECK(host.low_frees.empty());
  CHECK_FALSE(retained.expired());
  CHECK(Required(host.actors[3]).battle_sequence == AssetAddress::kNone);
  CHECK(Content::ReleaseActorSequence(host, 5, 0) == 0);
  CHECK(retained.expired());
}

TEST_CASE("Player battle sequences have the same immutable ownership as peers",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor = BattleSequenceActor(host);
  actor.model_id = 0;
  auto sequence =
      host.MakeSequenceResource(host.Block(actor.battle_sequence), 1);
  std::weak_ptr retained = sequence;
  auto address =
      host.BindActorSequence(0, Content::ActorSequenceKind::kBattle, sequence);
  actor.battle_sequence = Required(address);
  REQUIRE(
      host.BindActorSequence(1, Content::ActorSequenceKind::kBattle, sequence));
  sequence.reset();
  host.actors[0] = actor;
  host.actors[1] = actor;
  CHECK(Content::ReleaseActorSequence(host, 1, 0) == 0);
  CHECK_FALSE(retained.expired());
  CHECK(Content::ReleaseActorSequence(host, 0, 0) == 0);
  CHECK(retained.expired());
  CHECK(host.low_frees.empty());
}

TEST_CASE("Shared sequence bank releases clear every actor and free the bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress data = host.AddBlock(8);
  host.banks[1].data = data;
  ActorAssetRecord actor;
  actor.shared_sequences[1] = Address(0x5000);
  host.actors[0] = actor;
  host.actors[5] = actor;
  CHECK(Content::ReleaseActorSequence(host, 2, 1) == 0);
  CHECK(Required(host.actors[0]).shared_sequences[1] == AssetAddress::kNone);
  CHECK(Required(host.actors[5]).shared_sequences[1] == AssetAddress::kNone);
  CHECK(host.low_frees == std::vector{data});
  CHECK(host.banks[1].data == AssetAddress::kNone);
}

TEST_CASE(
    "Shared sequence bank releases wait on a busy page and refuse bank zero",
    "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.banks[2].data = host.AddBlock(8);
  host.bank_pages[2] = 9;
  host.retire_result = 0;
  CHECK(Content::ReleaseActorSequence(host, 3, 2) == kAssetBusy);
  CHECK(host.banks[2].data != AssetAddress::kNone);
  CHECK(host.texture_frame_resets.empty());
  CHECK(Content::ReleaseActorSequence(host, 0, 1) == -1);
  CHECK(host.refusals == std::vector<std::string>{"shared sequence bank"});
}

TEST_CASE("Special sequence releases free the actor's work sequence",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  ActorAssetRecord actor;
  actor.shared_sequences[3] = host.AddBlock(8);
  actor.battle_animation_count = 4;
  host.actors[5] = actor;
  CHECK(Content::ReleaseActorSequence(host, 5, 4) == 0);
  CHECK(host.low_frees == std::vector{actor.shared_sequences[3]});
  const ActorAssetRecord& released = Required(host.actors[5]);
  CHECK(released.shared_sequences[3] == AssetAddress::kNone);
  CHECK(released.battle_animation_count == 0);
  CHECK(Content::ReleaseActorSequence(host, 5, 3) == 0);
  CHECK(Content::ReleaseActorSequence(host, 6, 5) == -1);
  CHECK(host.low_frees.size() == 1);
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

TEST_CASE("Effect texture releases retire the bank's page",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  host.bank_pages[2] = 12;
  CHECK(Content::ReleaseSequenceEffectTexture(host, 3) == 0);
  REQUIRE(host.retired_pages.size() == 1);
  CHECK(host.retired_pages[0].first == 12);
  CHECK(host.retired_pages[0].count == 1);
  CHECK(host.bank_pages[2] == 0);
  CHECK(host.texture_frame_resets == std::vector{2});
}

TEST_CASE("Effect texture loads read the ETM file at the table's disc sector",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddEffectTextureFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  const ActorAssetRequest request = EffectTextureRequest();
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
        kAssetPending);
  REQUIRE(host.reads.size() == 1);
  CHECK(host.reads[0].stream == AssetFileStream::kEffectTexture);
  CHECK(host.reads[0].file.sector == kEtmSector);
  CHECK(host.images.empty());
}

TEST_CASE("Effect texture loads upload the ETM image into the bank's page",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddEffectTextureFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  const ActorAssetRequest request = EffectTextureRequest();
  StepEffectTextureLoad(host, state, request, 1);
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
        kAssetPending);
  CHECK(host.bank_pages[1] == 0x13);
  REQUIRE(host.images.size() == 1);
  CHECK(SameRect(host.images[0].rect, {.x = 192, .y = 256, .w = 64, .h = 8}));
  CHECK(host.images[0].first == std::byte{0x5A});
}

TEST_CASE("Effect texture loads free the ETM file when they finish",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddEffectTextureFile(host);
  host.read_finished = false;
  ActorAssetLoadState state;
  const ActorAssetRequest request = EffectTextureRequest();
  StepEffectTextureLoad(host, state, request, 2);
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
        kAssetDone);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(state.effect_texture_phase == 0);
}

TEST_CASE("Effect texture loads refuse a busy page, full VRAM or a bad bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddEffectTextureFile(host);
  host.bank_pages[1] = 7;
  host.retire_result = 0;
  const ActorAssetRequest request = EffectTextureRequest();
  ActorAssetLoadState busy;
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, busy, request) ==
        kAssetBusy);
  host.retire_result = 1;
  host.reserve_result = 0;
  ActorAssetLoadState full;
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, full, request) ==
        kAssetRefused);
  CHECK(host.bank_pages[1] == 0);
  CHECK(host.images.empty());
  ActorAssetRequest outside = request;
  outside.target_slot = 0;
  ActorAssetLoadState unused;
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, unused, outside) ==
        kAssetRefused);
  CHECK(host.reads.size() == 2);
}

TEST_CASE("Weapon sequence copies move the fixed block into the destination",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress source = host.AddBlock(Content::kWeaponSequenceBytes);
  const AssetAddress destination =
      host.AddBlock(Content::kWeaponSequenceBytes + 4);
  std::ranges::generate(host.Block(source), [value = 0U]() mutable {
    return static_cast<std::byte>(value++ & 0xFFU);
  });
  host.RecordSequenceBank(source, Content::kWeaponSequenceBytes);
  std::ranges::fill(host.Block(destination), std::byte{0x6B});
  REQUIRE(Content::CopyWeaponSequence(host, destination, source));
  const std::span<std::byte> copied = host.Block(destination);
  CHECK(std::ranges::equal(copied.first(Content::kWeaponSequenceBytes),
                           host.Block(source)));
  CHECK(copied[Content::kWeaponSequenceBytes] == std::byte{0x6B});
  REQUIRE(host.sequence_copies.size() == 1);
  CHECK(host.sequence_copies[0].bytes == Content::kWeaponSequenceBytes);
  CHECK_FALSE(Content::CopyWeaponSequence(host, host.AddBlock(0x100), source));
  CHECK(host.refusals == std::vector<std::string>{"weapon sequence copy"});
  CHECK(host.sequence_copies.size() == 1);
}

TEST_CASE("Weapon sequence copies do not read beyond a short source bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  constexpr std::size_t kSourceBytes = 0x7608;
  const AssetAddress source = host.AddBlock(kSourceBytes);
  const AssetAddress destination = host.AddBlock(Content::kWeaponSequenceBytes);
  std::ranges::generate(host.Block(source), [value = 0U]() mutable {
    return static_cast<std::byte>(value++ & 0xFFU);
  });
  std::ranges::fill(host.Block(destination), std::byte{0x6B});
  host.RecordSequenceBank(source, kSourceBytes);

  REQUIRE(Content::CopyWeaponSequence(host, destination, source));

  const std::span<std::byte> copied = host.Block(destination);
  CHECK(std::ranges::equal(copied.first(kSourceBytes), host.Block(source)));
  CHECK(std::ranges::all_of(copied.subspan(kSourceBytes), [](std::byte value) {
    return value == std::byte{0x6B};
  }));
  REQUIRE(host.sequence_copies.size() == 1);
  CHECK(host.sequence_copies[0].bytes == kSourceBytes);
  CHECK(host.SequenceBankSize(destination) == kSourceBytes);
}

TEST_CASE("Weapon sequence copies refuse an unknown or oversized bank",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  const AssetAddress unknown = host.AddBlock(Content::kWeaponSequenceBytes);
  const AssetAddress oversized =
      host.AddBlock(Content::kWeaponSequenceBytes + 4);
  const AssetAddress destination = host.AddBlock(Content::kWeaponSequenceBytes);
  std::ranges::fill(host.Block(destination), std::byte{0x6B});
  std::ranges::generate(host.Block(oversized), [value = 0U]() mutable {
    return static_cast<std::byte>(value++ & 0xFFU);
  });
  host.RecordSequenceBank(oversized, Content::kWeaponSequenceBytes + 4);

  CHECK_FALSE(Content::CopyWeaponSequence(host, destination, unknown));
  CHECK_FALSE(Content::CopyWeaponSequence(host, destination, oversized));
  CHECK(host.refusals ==
        std::vector<std::string>{"weapon sequence source bank",
                                 "weapon sequence source size"});
  CHECK(host.sequence_copies.empty());
  CHECK(std::ranges::all_of(host.Block(destination), [](std::byte value) {
    return value == std::byte{0x6B};
  }));
}

TEST_CASE("Sequence parser refuses a material bank larger than its work buffer",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  constexpr std::uint8_t kMaterialSequenceSubKind = 3;
  constexpr std::uint32_t kOversizedBytes =
      static_cast<std::uint32_t>(Content::kSequenceWorkBufferBytes + 4);
  const AssetAddress file = host.AddBlock(8 + kOversizedBytes);
  std::span<std::byte> file_bytes = host.Block(file);
  std::memcpy(file_bytes.data() + 4, &kOversizedBytes, sizeof(kOversizedBytes));
  std::ranges::fill(host.Block(host.work_sequence), std::byte{0x6B});
  ActorAssetLoadState state;
  ActorAssetRequest request;
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad);
  request.sub_kind = kMaterialSequenceSubKind;
  request.data = file;

  CHECK(Content::ParseActorSequence(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"sequence copy destination"});
  CHECK(host.sequence_banks.empty());
  CHECK(std::ranges::all_of(
      host.Block(host.work_sequence),
      [](std::byte value) { return value == std::byte{0x6B}; }));
}

TEST_CASE("Failed actor reads leave no file or partially bound record",
          "[content][actor-assets][asset-read-failure]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddShpFile(host, 0);
  host.fail_reads = true;
  ActorAssetLoadState state;
  ActorAssetRequest request = ShpRequest(host, 3);
  CHECK(Content::UpdateActorModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(host.low_blocks.empty());
  CHECK_FALSE(host.actors[3].has_value());
  CHECK(state == ActorAssetLoadState{});
  CHECK(host.refused_reads.empty());
  host.fail_reads = false;
  CHECK(LoadActorModel(host, state, request) == kAssetDone);
}

TEST_CASE("Failed sequence reads release high and low files without binding",
          "[content][actor-assets][asset-read-failure]") {
  const bool bank = GENERATE(false, true);
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddBattleSequenceActor(host);
  AddSequenceTables(host);
  host.fail_reads = true;
  ActorAssetLoadState state;
  ActorAssetRequest request =
      Request(ActorAssetKind::kSequenceLoad, bank ? 2 : 3, bank ? 5 : 2);
  request.sub_kind = bank ? 1 : 0;
  CHECK(Content::UpdateActorSequenceLoad(host, state, request) ==
        kAssetRefused);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(host.low_frees == host.low_blocks);
  CHECK(state == ActorAssetLoadState{});
  CHECK(host.sequence_banks.empty());
  CHECK(host.queued.empty());
  CHECK(host.refused_reads.empty());
}

TEST_CASE("Failed effect texture reads neither reserve nor upload a page",
          "[content][actor-assets][asset-read-failure]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddEffectTextureFile(host);
  host.fail_reads = true;
  ActorAssetLoadState state;
  const ActorAssetRequest request = EffectTextureRequest();
  CHECK(Content::UpdateSequenceEffectTextureLoad(host, state, request) ==
        kAssetRefused);
  CHECK(host.high_frees == host.high_blocks);
  CHECK(host.reserved_pages.empty());
  CHECK(host.images.empty());
  CHECK(state == ActorAssetLoadState{});
  host.fail_reads = false;
  StepEffectTextureLoad(host, state, request, 2);
  CHECK(host.images.size() == 1);
  CHECK(host.high_frees == host.high_blocks);
}

TEST_CASE("Live battle asset entry points refuse bad slots",
          "[content-slice][content][actor-assets]") {
  const std::uint64_t before = Content::LiveActorAssetRefusals();
  CHECK(Content::ReleaseLiveWeaponModel(25) == -1);
  CHECK(Content::ReleaseLiveSequenceEffectTexture(0) == -1);
  CHECK(Content::LiveActorAssetRefusals() == before + 1);
}

namespace {
// Loads a WEP whose header declares `bones` bones into weapon slot 4.
int LoadWeaponWithBones(FakeAssetHost& host, std::uint8_t bones) {
  std::vector<std::byte> file = WeaponFile();
  file[4] = std::byte{bones};
  AddWeaponFile(host);
  host.AddDiscFile(kWepSector, std::move(file));
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  int result = kAssetPending;
  for (int step = 0; step < 4 && result == kAssetPending; ++step) {
    result = Content::UpdateWeaponModelLoad(host, state, request);
  }
  return result;
}
}  // namespace

TEST_CASE("Weapon files load four bones",
          "[content-slice][content][actor-assets]") {
  const auto four_owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& four = *four_owner;
  CHECK(LoadWeaponWithBones(four, 4) == kAssetDone);
  CHECK(four.refusals.empty());
  CHECK(four.weapon_bones[4].size() == 32);
}

TEST_CASE("Weapon files refuse a fifth bone and discard the bound record",
          "[content-slice][content][actor-assets]") {
  const auto five_owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& five = *five_owner;
  CHECK(LoadWeaponWithBones(five, 5) == kAssetRefused);
  CHECK(five.refusals == std::vector<std::string>{"weapon bone count"});
  CHECK(five.low_blocks.empty());
  CHECK(five.weapon_bones[4].empty());
  CHECK_FALSE(five.weapons[4].has_value());
  CHECK(five.cleared_weapons == std::vector{4});
  CHECK(five.high_frees == five.high_blocks);
}

TEST_CASE("Weapon files refuse geometry larger than a fixed slot buffer",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  constexpr auto kOversizedGeometry =
      static_cast<std::uint32_t>(Content::kWeaponGeometryBytes + 0x100);
  std::vector<std::byte> file = WeaponFile();
  file.resize(2 * kSectorBytes);
  Put32(file, 0xC, kOversizedGeometry);
  AddWeaponFile(host);
  host.SetTable(AssetFileTable::kWepSectors, Index(kWepModel), 2);
  host.AddDiscFile(kWepSector, std::move(file));
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  request.target_slot = 0;
  StepWeaponLoad(host, state, request, 1);
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"weapon geometry copy"});
  CHECK(host.low_blocks.empty());
  REQUIRE(host.geometry_records.size() == 1);
  CHECK(host.geometry_records[0].destination == host.weapon_buffers[0]);
  CHECK(host.geometry_records[0].bytes == Content::kWeaponGeometryBytes);
}

TEST_CASE("Refused weapon parses discard the record, geometry and texture",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  std::vector<std::byte> file = WeaponFile();
  // The polygon section runs past the geometry: the second frame refuses
  // after the first allocated the geometry and reserved a texture slot.
  Put32(std::span<std::byte>(file).subspan(kWepGeometryAt), 0x3C, 0xFFFF);
  AddWeaponFile(host);
  host.AddDiscFile(kWepSector, std::move(file));
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  int result = kAssetPending;
  for (int step = 0; step < 4 && result == kAssetPending; ++step) {
    result = Content::UpdateWeaponModelLoad(host, state, request);
  }
  CHECK(result == kAssetRefused);
  CHECK(host.refusals == std::vector<std::string>{"weapon primitives"});
  REQUIRE(host.low_blocks.size() == 1);
  CHECK(host.low_frees == host.low_blocks);
  CHECK(host.forgotten_geometry == host.low_blocks);
  CHECK(host.high_frees == host.high_blocks);
  CHECK_FALSE(host.weapons[4].has_value());
  CHECK(std::ranges::all_of(host.weapon_textures, [](const auto& slot) {
    return slot.references == 0;
  }));
}

TEST_CASE("Refused shared weapon copies drop the references they took",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  WeaponAssetRecord source;
  source.bone_count = 2;
  source.actor_id = 1;
  source.model_id = kWepModel;
  source.texture_slot = 6;
  source.geometry = host.AddBlock(0x100);
  host.weapons[5] = source;
  static_cast<void>(host.RememberWeaponResource(5));
  host.weapon_textures[6].references = 1;
  host.refuse_allocations = true;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  request.target_slot = 2;
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetRefused);
  CHECK_FALSE(host.weapons[2].has_value());
  CHECK(host.weapon_textures[6].references == 1);
  CHECK(host.low_frees.empty());
  CHECK(Required(host.weapons[5]).geometry == source.geometry);
}

TEST_CASE("A busy weapon slot keeps its record when a parse is refused",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  WeaponAssetRecord loaded;
  loaded.bone_count = 3;
  loaded.actor_id = 1;
  loaded.model_id = 9;
  loaded.texture_slot = 4;
  loaded.geometry = host.AddBlock(0x100);
  host.weapons[4] = loaded;
  host.weapon_textures[4].references = 1;
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kWeaponModelParse);
  request.data = host.AddBlock(kSectorBytes);
  CHECK(Content::ParseWeaponModel(host, state, request) == kAssetBusy);
  CHECK(Required(host.weapons[4]).geometry == loaded.geometry);
  CHECK(host.weapon_textures[4].references == 1);
  CHECK(host.cleared_weapons.empty());
  CHECK(host.low_frees.empty());
}

TEST_CASE("Shared weapon copies into a fixed slot read only the source model",
          "[content-slice][content][actor-assets]") {
  const auto owner = std::make_unique<FakeAssetHost>();
  FakeAssetHost& host = *owner;
  AddWeaponFile(host);
  constexpr std::size_t kSourceBytes = 0x100;
  WeaponAssetRecord source;
  source.bone_count = 2;
  source.actor_id = 1;
  source.model_id = kWepModel;
  source.texture_slot = Content::kNoAssetTextureSlot;
  source.geometry = host.AddBlock(kSourceBytes);
  std::ranges::fill(host.Block(source.geometry), std::byte{0x5A});
  host.weapons[5] = source;
  static_cast<void>(host.RememberWeaponResource(5));
  const std::span<std::byte> fixed = host.Block(host.weapon_buffers[0]);
  std::ranges::fill(fixed, std::byte{0xEE});
  ActorAssetLoadState state;
  ActorAssetRequest request = WeaponRequest(host);
  request.target_slot = 0;
  CHECK(Content::UpdateWeaponModelLoad(host, state, request) == kAssetDone);
  CHECK(host.refusals.empty());
  CHECK(host.reads.empty());
  CHECK(Required(host.weapons[0]).geometry == host.weapon_buffers[0]);
  CHECK(fixed[kSourceBytes - 1] == std::byte{0x5A});
  CHECK(fixed[kSourceBytes] == std::byte{0xEE});
}
