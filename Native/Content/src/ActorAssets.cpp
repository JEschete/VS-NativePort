// Hand-maintained (tools/port/owned.csv).
#include "Content/ActorAssets.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Content/ActorAssetResources.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/EtmFile.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/WordCopy.hpp"

namespace VS::Content {
namespace {
// The loaders' phases.
constexpr std::uint8_t kPhaseStart = 0;
constexpr std::uint8_t kPhaseParsing = 2;
constexpr std::uint8_t kParseFixPrimitives = 1;
constexpr std::int32_t kSectorShift = 11;

// The slot byte's sign bit and the range of a byte.
constexpr unsigned kSlotSignBit = 0x80U;
constexpr int kByteRange = 0x100;

// The request's target slot as a signed int; lb sign-extends the slot byte.
int TargetSlot(const ActorAssetRequest& request) {
  const auto byte = std::bit_cast<std::uint8_t>(request.target_slot);
  return byte < kSlotSignBit ? static_cast<int>(byte)
                             : static_cast<int>(byte) - kByteRange;
}

// The disc sectors the file tables are relative to (DiscLayout).
constexpr std::int32_t kShpFirstSector = 95000;
constexpr std::int32_t kMaterialSequenceFirstSector = 0x18043;
constexpr std::int32_t kMaterialModelSequenceFirstSector = 0x1943E;

// Polygon records (func_80099E7C).
constexpr std::uint8_t kFlatTriangleCode = 0x24;
constexpr std::uint8_t kColoredTriangleCode = 0x34;
constexpr std::size_t kColoredCodeAt = 11;
constexpr std::size_t kFlatTriangleUvAt = 10;
constexpr std::size_t kFlatQuadUvAt = 12;
constexpr std::size_t kColoredTriangleFirstUvAt = 6;
constexpr std::size_t kColoredTriangleUvAt = 20;
constexpr std::size_t kColoredQuadUvAt = 24;
constexpr int kTriangleUvPairs = 3;
constexpr int kQuadUvPairs = 4;
constexpr int kColoredTriangleUvPairs = 2;
constexpr std::size_t kUvPairBytes = 2;

constexpr std::size_t kBitsPerByte = 8;

std::uint8_t ByteAt(std::span<const std::byte> bytes, std::size_t at) {
  return std::to_integer<std::uint8_t>(bytes[at]);
}

void AddToByte(std::byte& value, int offset) {
  value = static_cast<std::byte>(
      static_cast<std::uint8_t>(std::to_integer<std::uint32_t>(value) +
                                static_cast<std::uint32_t>(offset)));
}

// Bounded texture reference counts; the original's u8 counters wrap.
void AddTextureReference(ActorAssetHost& host, AssetTextureTable table,
                         int index, int delta) {
  const int count = table == AssetTextureTable::kActor ? kActorTextureSlots
                                                       : kWeaponTextureSlots;
  if (index < 0 || index >= count) {
    host.Refuse("texture slot", index);
    return;
  }
  AssetTextureSlot slot = host.TextureSlot(table, index);
  slot.references = static_cast<std::uint8_t>(slot.references + delta);
  host.SetTextureSlot(table, index, slot);
}

void SetTextureReferences(ActorAssetHost& host, AssetTextureTable table,
                          int index, std::uint8_t references) {
  const int count = table == AssetTextureTable::kActor ? kActorTextureSlots
                                                       : kWeaponTextureSlots;
  if (index < 0 || index >= count) {
    host.Refuse("texture slot", index);
    return;
  }
  AssetTextureSlot slot = host.TextureSlot(table, index);
  slot.references = references;
  host.SetTextureSlot(table, index, slot);
}

bool IsDispatchedKind(std::uint8_t kind) {
  switch (static_cast<ActorAssetKind>(kind)) {
    case ActorAssetKind::kActorModelLoad:
    case ActorAssetKind::kActorModelParse:
    case ActorAssetKind::kWeaponModelLoad:
    case ActorAssetKind::kWeaponModelParse:
    case ActorAssetKind::kGimmick:
    case ActorAssetKind::kSequenceLoad:
    case ActorAssetKind::kSequenceParse:
    case ActorAssetKind::kEffectTextureLoad:
      return true;
    default:
      return false;
  }
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_getEmptyObjectDataSlot
// (src/BATTLE/BATTLE.PRG/30DB0.c:124)
int FindFreeActorAssetRequest(const ActorAssetHost& host) {
  for (int i = 0; i < kActorAssetRequestCount; ++i) {
    if (host.RequestKind(i) == 0) {
      return i;
    }
  }
  return -1;
}

// decomp: BATTLE.PRG vs_battle_populateDataSlot
// (src/BATTLE/BATTLE.PRG/30DB0.c:137)
int QueueActorAssetRequest(ActorAssetHost& host,
                           const ActorAssetRequest& request) {
  const int slot = FindFreeActorAssetRequest(host);
  if (slot == -1) {
    return -1;
  }
  host.OnRequestQueued(request);
  host.StoreRequest(slot, request, {});
  return slot;
}

// decomp: BATTLE.PRG vs_battle_processObjectDataQueue
// (src/BATTLE/BATTLE.PRG/30DB0.c:176)
// The original also profiled each request in VSync(1) scanlines and kept the
// slowest one while a model parsed (D_800E8FC4, D_800F457C, D_800F4580,
// D_800F45D8). No caller read the record, and a native frame has no scanline
// clock, so the profile is not kept.
// Native (#48): a finished owned request completes its ticket.
int UpdateActorAssetQueue(ActorAssetHost& host) {
  const std::uint8_t kind = host.RequestKind(0);
  if (kind == 0) {
    return 0;
  }
  if (!IsDispatchedKind(kind)) {
    return -1;
  }
  const ActorAssetIdentity identity = host.RequestIdentity(0);
  const int result = host.ProcessHeadRequest(static_cast<ActorAssetKind>(kind));
  if (result == kAssetPending) {
    return 1;
  }
  host.OnHeadRequestDone(result);
  if (identity.ticket != ActorAssetTicket::kNone) {
    static_cast<void>(host.Completions().Complete(
        identity.ticket,
        result < 0 ? ActorAssetOutcome::kFailed : ActorAssetOutcome::kLoaded,
        result));
  }
  // The original shifts slots 1..14 down and clears slot 14; slot 15 never
  // moves.
  constexpr int kLastShifted = kActorAssetRequestCount - 2;
  for (int i = 1; i <= kLastShifted; ++i) {
    host.MoveRequest(i, i - 1);
  }
  host.ClearRequestKind(kLastShifted);
  return result < 0 ? -1 : 1;
}

// decomp: BATTLE.PRG func_80099854 (src/BATTLE/BATTLE.PRG/30DB0.c:239)
void QueueAshleyWeaponSequence(ActorAssetHost& host, int sequence_id) {
  constexpr std::uint8_t kMaterialSequence = 3;
  if (sequence_id == 0) {
    return;
  }
  // The original leaves the other fields as stack bytes; they are zero here.
  ActorAssetRequest request;
  request.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad);
  request.target_slot = 0;
  request.sub_kind = kMaterialSequence;
  request.material = static_cast<std::uint8_t>(sequence_id);
  const int slot = FindFreeActorAssetRequest(host);
  if (slot != -1) {
    host.StoreRequest(slot, request, {});
  }
}

std::optional<ActorAssetTicket> ActorAssetCompletions::Issue(
    ActorAssetOwner owner) {
  if (owner == kUnownedActorAssetOwner) return std::nullopt;
  const auto free = std::ranges::find(
      entries_, ActorAssetTicket::kNone,
      [](const ActorAssetCompletion& entry) { return entry.identity.ticket; });
  if (free == entries_.end()) return std::nullopt;
  // Skip 0 and any serial still held after the counter wraps.
  ActorAssetTicket ticket = ActorAssetTicket::kNone;
  while (ticket == ActorAssetTicket::kNone ||
         Find(ticket).outcome != ActorAssetOutcome::kUnknown) {
    ++serial_;
    // A ticket names any serial, not only kNone.
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    ticket = static_cast<ActorAssetTicket>(serial_);
  }
  *free = {.identity = {.owner = owner, .ticket = ticket},
           .outcome = ActorAssetOutcome::kPending,
           .result = kAssetPending};
  return ticket;
}

bool ActorAssetCompletions::Complete(ActorAssetTicket ticket,
                                     ActorAssetOutcome outcome, int result) {
  if (ticket == ActorAssetTicket::kNone) return false;
  for (ActorAssetCompletion& entry : entries_) {
    if (entry.identity.ticket == ticket &&
        entry.outcome == ActorAssetOutcome::kPending) {
      entry.outcome = outcome;
      entry.result = result;
      return true;
    }
  }
  return false;
}

ActorAssetCompletion ActorAssetCompletions::Find(
    ActorAssetTicket ticket) const {
  if (ticket == ActorAssetTicket::kNone) return {};
  for (const ActorAssetCompletion& entry : entries_) {
    if (entry.identity.ticket == ticket) return entry;
  }
  return {};
}

void ActorAssetCompletions::Forget(ActorAssetTicket ticket) {
  if (ticket == ActorAssetTicket::kNone) return;
  for (ActorAssetCompletion& entry : entries_) {
    if (entry.identity.ticket == ticket) entry = {};
  }
}

bool ActorAssetCompletions::Pending(const ActorAssetIdentity& identity) const {
  if (identity.ticket == ActorAssetTicket::kNone) return false;
  const ActorAssetCompletion entry = Find(identity.ticket);
  return entry.identity == identity &&
         entry.outcome == ActorAssetOutcome::kPending;
}

ActorAssetIdentity ActorAssetCompletions::Current(
    const ActorAssetIdentity& stored) const {
  return Pending(stored) ? stored : ActorAssetIdentity{};
}

bool ActorAssetCompletions::Full() const {
  return std::ranges::none_of(entries_, [](const ActorAssetCompletion& entry) {
    return entry.identity.ticket == ActorAssetTicket::kNone;
  });
}

namespace {
// The sequence sub kinds the loaders switch on (func_8009BE5C, loadSeq).
constexpr std::uint8_t kBattleSequence = 0;
constexpr std::uint8_t kCommonBankSequence = 1;
constexpr std::uint8_t kEffectBankSequence = 2;
constexpr std::uint8_t kMaterialSequence = 3;
constexpr std::uint8_t kMaterialModelSequence = 4;
constexpr std::uint8_t kSpecialSequence = 5;

// The owner of the request in `slot`, when it is owned and queued.
std::optional<ActorAssetIdentity> OwnedRequest(const ActorAssetHost& host,
                                               int slot) {
  if (host.RequestKind(slot) == 0) return std::nullopt;
  const ActorAssetIdentity identity = host.RequestIdentity(slot);
  if (identity.owner == kUnownedActorAssetOwner) return std::nullopt;
  return identity;
}

void CancelTicket(ActorAssetHost& host, ActorAssetTicket ticket) {
  static_cast<void>(host.Completions().Complete(
      ticket, ActorAssetOutcome::kCancelled, kAssetRefused));
}

// Cancels the pending tickets no queued request carries (a request removed
// by a path that skipped CancelActorAssetRequests or ClearActorAssetQueue).
void CancelOrphanedTickets(ActorAssetHost& host) {
  std::array<ActorAssetIdentity, kActorAssetRequestCount> queued{};
  for (int slot = 0; slot < kActorAssetRequestCount; ++slot) {
    queued[static_cast<std::size_t>(slot)] =
        OwnedRequest(host, slot).value_or(ActorAssetIdentity{});
  }
  std::array<ActorAssetTicket, ActorAssetCompletions::kCapacity> orphans{};
  std::size_t count = 0;
  for (const ActorAssetCompletion& entry : host.Completions().Entries()) {
    if (entry.outcome == ActorAssetOutcome::kPending &&
        std::ranges::find(queued, entry.identity) == queued.end()) {
      orphans[count++] = entry.identity.ticket;
    }
  }
  for (std::size_t i = 0; i < count; ++i) CancelTicket(host, orphans[i]);
}
}  // namespace

bool IsOwnableActorAssetRequest(const ActorAssetRequest& request) {
  switch (static_cast<ActorAssetKind>(request.kind)) {
    case ActorAssetKind::kActorModelLoad:
    case ActorAssetKind::kActorModelParse:
    case ActorAssetKind::kWeaponModelLoad:
    case ActorAssetKind::kWeaponModelParse:
    case ActorAssetKind::kGimmick:
      return true;
    case ActorAssetKind::kSequenceParse:
      return request.sub_kind == kBattleSequence;
    // Native (#48): the sequences bound into their target actor. Banks bind
    // into every actor and a material sequence into the shared work buffer.
    case ActorAssetKind::kSequenceLoad:
      return request.sub_kind == kBattleSequence ||
             request.sub_kind == kMaterialModelSequence ||
             request.sub_kind == kSpecialSequence;
    default:
      return false;
  }
}

std::optional<ActorAssetTicket> SubmitActorAssetRequest(
    ActorAssetHost& host, const ActorAssetRequest& request,
    ActorAssetOwner owner) {
  const auto kind = static_cast<ActorAssetKind>(request.kind);
  if ((request.native_texture_lender || request.native_texture) &&
      (!request.native_model || (kind != ActorAssetKind::kActorModelLoad &&
                                 kind != ActorAssetKind::kActorModelParse))) {
    host.Refuse("texture lender requires a native body request", request.kind);
    return std::nullopt;
  }
  if (owner == kUnownedActorAssetOwner ||
      !IsOwnableActorAssetRequest(request)) {
    host.Refuse("unownable asset request", request.kind);
    return std::nullopt;
  }
  if (request.destination != AssetAddress::kNone) {
    host.Refuse("owned asset request names a destination", request.kind);
    return std::nullopt;
  }
  const int slot = FindFreeActorAssetRequest(host);
  if (slot == -1) return std::nullopt;
  ActorAssetCompletions& completions = host.Completions();
  if (completions.Full()) CancelOrphanedTickets(host);
  const std::optional<ActorAssetTicket> ticket = completions.Issue(owner);
  if (!ticket) {
    host.Refuse("asset ticket table full",
                static_cast<std::int64_t>(owner.value));
    return std::nullopt;
  }
  host.OnRequestQueued(request);
  host.StoreRequest(slot, request, {.owner = owner, .ticket = *ticket});
  return ticket;
}

bool HasActorAssetRequests(const ActorAssetHost& host, ActorAssetOwner owner) {
  if (owner == kUnownedActorAssetOwner) return false;
  for (int slot = 0; slot < kActorAssetRequestCount; ++slot) {
    const std::optional<ActorAssetIdentity> identity = OwnedRequest(host, slot);
    if (identity && identity->owner == owner) return true;
  }
  return false;
}

bool CancelActorAssetRequests(ActorAssetHost& host, ActorAssetOwner owner) {
  if (owner == kUnownedActorAssetOwner) return false;
  const auto owns = [&](int slot) {
    const std::optional<ActorAssetIdentity> identity = OwnedRequest(host, slot);
    return identity && identity->owner == owner;
  };
  if (owns(0) && !host.AbandonHeadRequest(
                     static_cast<ActorAssetKind>(host.RequestKind(0)))) {
    return false;
  }
  // As the queue's shift, slot 15 never moves.
  constexpr int kImmobile = kActorAssetRequestCount - 1;
  int destination = 0;
  for (int source = 0; source < kImmobile; ++source) {
    if (owns(source)) {
      CancelTicket(host, host.RequestIdentity(source).ticket);
      continue;
    }
    if (destination != source) host.MoveRequest(source, destination);
    ++destination;
  }
  while (destination < kImmobile) host.ClearRequestKind(destination++);
  if (owns(kImmobile)) {
    CancelTicket(host, host.RequestIdentity(kImmobile).ticket);
    host.ClearRequestKind(kImmobile);
  }
  return true;
}

bool ClearActorAssetQueue(ActorAssetHost& host) {
  if (!host.PrepareQueueClear()) {
    host.Refuse("asset queue cancellation", host.RequestKind(0));
    return false;
  }
  for (int slot = 0; slot < kActorAssetRequestCount; ++slot) {
    host.ClearRequestKind(slot);
  }
  CancelOrphanedTickets(host);
  return true;
}

ActorAssetCompletion FindActorAssetCompletion(ActorAssetHost& host,
                                              ActorAssetTicket ticket) {
  if (host.Completions().Find(ticket).outcome == ActorAssetOutcome::kPending) {
    CancelOrphanedTickets(host);
  }
  return host.Completions().Find(ticket);
}

// decomp: BATTLE.PRG func_80099E7C (src/BATTLE/BATTLE.PRG/30DB0.c:445)
bool OffsetModelTextureCoordinates(std::span<std::byte> polygons, int count,
                                   bool colored, int u_offset, int v_offset) {
  std::size_t at = 0;
  for (int polygon = 0; polygon < count; ++polygon) {
    std::size_t uv_at = 0;
    std::size_t record_bytes = 0;
    int pairs = 0;
    const std::size_t code_at = colored ? kColoredCodeAt : 0;
    if (polygons.size() <= at + code_at) {
      return false;
    }
    const std::uint8_t code = ByteAt(polygons, at + code_at);
    if (!colored) {
      const bool triangle = code == kFlatTriangleCode;
      uv_at = triangle ? kFlatTriangleUvAt : kFlatQuadUvAt;
      pairs = triangle ? kTriangleUvPairs : kQuadUvPairs;
    } else {
      const bool triangle = code == kColoredTriangleCode;
      uv_at = triangle ? kColoredTriangleUvAt : kColoredQuadUvAt;
      pairs = triangle ? kColoredTriangleUvPairs : kQuadUvPairs;
    }
    record_bytes = uv_at + static_cast<std::size_t>(pairs) * kUvPairBytes;
    if (polygons.size() - at < record_bytes) {
      return false;
    }
    if (colored && code == kColoredTriangleCode) {
      AddToByte(polygons[at + kColoredTriangleFirstUvAt], u_offset);
      AddToByte(polygons[at + kColoredTriangleFirstUvAt + 1], v_offset);
    }
    for (int uv_pair = 0; uv_pair < pairs; ++uv_pair) {
      const std::size_t uv =
          at + uv_at + static_cast<std::size_t>(uv_pair) * kUvPairBytes;
      AddToByte(polygons[uv], u_offset);
      AddToByte(polygons[uv + 1], v_offset);
    }
    at += record_bytes;
  }
  return true;
}

// decomp: BATTLE.PRG func_80099FA8 (src/BATTLE/BATTLE.PRG/30DB0.c:489)
// A clone of a bound weapon names its native definition; a request without
// one finds no resource to share.
int FindSharedWeaponModel(const ActorAssetHost& host,
                          ActorAssetRequest& request) {
  if (!request.native_weapon && request.shared_weapon) {
    request.native_weapon = request.shared_weapon->NativeDefinition();
  }
  if (!request.native_weapon) {
    request.shared_weapon.reset();
    return 0;
  }
  if (!request.shared_weapon ||
      request.shared_weapon->NativeDefinition() != request.native_weapon) {
    request.shared_weapon =
        host.FindNativeWeaponResource(request.native_weapon);
  }
  return request.shared_weapon ? 1 : 0;
}

namespace {
constexpr std::int16_t kFirstInvalidWeaponModel = 0x80;
constexpr std::uint32_t kWideWeaponTextureWidth = 64;
constexpr int kWeaponPalettes = 7;
constexpr std::size_t kDoubleClutWorkingColors = 32;
constexpr std::size_t kSingleClutWorkingColors = 16;
constexpr std::size_t kDoubleClutColors = 64;
constexpr std::size_t kSingleClutColors = 32;
constexpr std::int16_t kWeaponTextureY = 0xE0;
constexpr std::int16_t kWeaponTextureHeight = 32;
constexpr int kWeaponTexturePairWidth = 64;
constexpr int kWeaponTextureHalfWidth = 32;
constexpr int kWeaponPaletteSlotBase = 16;
constexpr std::uint8_t kWeaponReserved11 = 64;
constexpr std::uint8_t kActorIdMask = 0xF;
constexpr std::uint8_t kMaterialMask = 0xF;
constexpr std::uint32_t kWeaponClutFirstRow = 4;
constexpr std::uint32_t kWeaponClutFirstColumn = 160;
constexpr std::uint32_t kWeaponClutHalfColumns = 48;

std::uint8_t WeaponPaletteSlotOffset(const ActorAssetRequest& request) {
  return static_cast<std::uint8_t>(
      request.texture_slot + (request.sub_kind << 1U) + kWeaponPaletteSlotBase);
}

bool ValidWeaponSlot(ActorAssetHost& host, int slot) {
  if (slot < 0 || slot >= kWeaponModelSlots) {
    host.Refuse("weapon slot", slot);
    return false;
  }
  return true;
}

// The fields every parsed or copied weapon ends with (30DB0.c:840-852).
int FinishWeaponModel(ActorAssetHost& host, ActorAssetLoadState& state,
                      const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  std::optional<std::size_t> row;
  if (request.appearance) {
    if (!request.native_weapon ||
        request.appearance->model != request.native_weapon->id) {
      host.Refuse("equipment appearance does not match its model", target);
      return kAssetRefused;
    }
    const auto palette = ResolveWeaponMaterialPalette(
        *request.native_weapon, request.appearance->palette);
    if (!palette) {
      host.Refuse(palette.error().c_str(), target);
      return kAssetRefused;
    }
    row = *palette;
  }
  const bool palette_loaded =
      LoadWeaponMaterialPalette(host, target, request.material, row);
  if (!palette_loaded) return kAssetRefused;
  WeaponAssetRecord model = host.LoadWeapon(target);
  model.reserved11 = kWeaponReserved11;
  model.reserved08_bit4 = false;
  model.reserved08_bit6 = false;
  model.reserved13 = 0;
  model.actor_id = request.sub_kind & kActorIdMask;
  model.attachment_slot = request.texture_slot;
  host.StoreWeapon(target, model);
  const int bone =
      host.FindActorBoneTag(request.sub_kind, request.texture_slot);
  model = host.LoadWeapon(target);
  if (bone < 0) {
    model.attachment_bone.reset();
    Core::LogWarn(
        "content",
        "weapon {} owner {} attachment tag {} refused: lookup status {}",
        target, model.actor_id, request.texture_slot, bone);
  } else {
    model.attachment_bone = static_cast<std::uint32_t>(bone);
  }
  host.StoreWeapon(target, model);
  state.parse_phase = 0;
  return kAssetDone;
}

int CopySharedWeapon(ActorAssetHost& host, ActorAssetLoadState& state,
                     const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  if (!host.BindWeaponResource(target, request.shared_weapon)) {
    host.Refuse("shared weapon resource", target);
    return kAssetRefused;
  }
  WeaponAssetRecord model = host.LoadWeapon(target);
  if (model.texture_slot != kNoAssetTextureSlot) {
    AddTextureReference(host, AssetTextureTable::kWeapon, model.texture_slot,
                        1);
    if (model.wide_texture) {
      AddTextureReference(host, AssetTextureTable::kWeapon,
                          model.texture_slot + 1, 1);
    }
  }
  model.palette_slot_offset = WeaponPaletteSlotOffset(request);
  host.StoreWeapon(target, model);
  return FinishWeaponModel(host, state, request);
}

// The first free weapon texture slot, or the first free pair for a wide
// texture, marked used.
std::optional<int> ReserveWeaponTextureSlots(ActorAssetHost& host, bool wide) {
  const int step = wide ? 2 : 1;
  for (int i = 0; i + step <= kWeaponTextureSlots; i += step) {
    bool free = true;
    for (int j = 0; j < step; ++j) {
      free =
          free &&
          host.TextureSlot(AssetTextureTable::kWeapon, i + j).references == 0;
    }
    if (free) {
      for (int j = 0; j < step; ++j) {
        SetTextureReferences(host, AssetTextureTable::kWeapon, i + j, 1);
      }
      return i;
    }
  }
  return std::nullopt;
}

int ParseNativeWeapon(ActorAssetHost& host, ActorAssetLoadState& state,
                      const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  const auto& wep = request.native_weapon->wep;
  if (auto valid = ValidateWep(wep); !valid) {
    host.Refuse(valid.error().c_str(), target);
    return kAssetRefused;
  }
  if (!request.appearance) {
    const auto palette_indices = host.WeaponMaterialPalettes();
    if (request.material >= palette_indices.size() ||
        palette_indices[request.material] >= kWeaponPalettes) {
      host.Refuse("native weapon material", request.material);
      return kAssetRefused;
    }
  }
  const std::array counts{wep.bones.size(), wep.groups.size(),
                          wep.parts[0].size(), wep.parts[1].size(),
                          wep.parts[2].size()};
  if (std::ranges::any_of(counts, [](std::size_t count) {
        return !std::in_range<std::uint32_t>(count);
      })) {
    host.Refuse("native weapon count", target);
    return kAssetRefused;
  }
  WeaponAssetRecord model = host.LoadWeapon(target);
  model.bone_count = static_cast<std::uint32_t>(wep.bones.size());
  model.vertex_group_count = static_cast<std::uint32_t>(wep.groups.size());
  model.triangle_count = static_cast<std::uint32_t>(wep.parts.front().size());
  model.quad_count = static_cast<std::uint32_t>(wep.parts[1].size());
  model.other_primitive_count =
      static_cast<std::uint32_t>(wep.parts.back().size());
  model.model_id = static_cast<std::uint8_t>(request.model_id);
  model.geometry = AssetAddress::kNone;
  model.wide_texture = wep.texture.Width() > kWideWeaponTextureWidth;
  const auto slot = ReserveWeaponTextureSlots(host, model.wide_texture);
  if (!slot) {
    host.Refuse("native weapon texture slots exhausted", target);
    return kAssetRefused;
  }
  model.texture_slot = static_cast<std::uint8_t>(*slot);
  model.palette_slot_offset = WeaponPaletteSlotOffset(request);
  model.double_clut = wep.texture.palette_words == kWepDoublePaletteWords;
  model.palette_color_count = wep.texture.palette_words;
  std::ranges::copy(wep.texture.handle, model.working_palette.begin());
  for (std::size_t material = 0; material < wep.texture.materials.size();
       ++material) {
    std::ranges::copy(wep.texture.materials[material],
                      model.palettes[material].begin());
  }
  host.StoreWeapon(target, model);
  if (!host.BindNativeWeaponGeometry(target, request.native_weapon,
                                     model.texture_slot)) {
    return kAssetRefused;
  }
  host.UploadImage(
      {.x = static_cast<std::int16_t>((*slot / 2) * kWeaponTexturePairWidth +
                                      (*slot & 1) * kWeaponTextureHalfWidth),
       .y = kWeaponTextureY,
       .w = static_cast<std::int16_t>(wep.texture.Width() / 2U),
       .h = kWeaponTextureHeight},
      std::as_bytes(std::span(wep.texture.pixels)));
  state.parse_phase = kParseFixPrimitives;
  return kAssetPending;
}

// Native (#491): the original's parse could not fail. A refused parse
// discards the record it bound.
int DiscardRefusedWeapon(ActorAssetHost& host, int slot, int result) {
  if (result == kAssetRefused) DiscardWeaponRecord(host, slot);
  return result;
}
}  // namespace

// decomp: BATTLE.PRG loadWep (src/BATTLE/BATTLE.PRG/30DB0.c:511; was _loadWep)
// Native (#204): a weapon loads from its native definition; the WEP file
// read and parse are retired.
int UpdateWeaponModelLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                          ActorAssetRequest& request) {
  if (state.model_phase == kPhaseStart) {
    const int shared = FindSharedWeaponModel(host, request);
    if (!request.native_weapon) {
      if (!request.appearance &&
          (request.model_id == 0 ||
           request.model_id >= kFirstInvalidWeaponModel)) {
        return kAssetDone;
      }
      host.Refuse("weapon model needs a native definition", request.model_id);
      return kAssetRefused;
    }
    if (shared == 0) {
      state.model_phase = kPhaseParsing;
      return kAssetPending;
    }
  }
  const int result = ParseWeaponModel(host, state, request);
  if (result != kAssetPending) state.model_phase = kPhaseStart;
  return result;
}

// decomp: BATTLE.PRG parseWep (src/BATTLE/BATTLE.PRG/30DB0.c:586; was
// _parseWep)
int ParseWeaponModel(ActorAssetHost& host, ActorAssetLoadState& state,
                     ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  if (!ValidWeaponSlot(host, target)) {
    return kAssetRefused;
  }
  if (state.parse_phase == kParseFixPrimitives) {
    if (!host.WeaponSummary(target).present) {
      host.Refuse("weapon record", target);
      return kAssetRefused;
    }
    return DiscardRefusedWeapon(host, target,
                                FinishWeaponModel(host, state, request));
  }
  if (state.parse_phase != 0) {
    host.Refuse("weapon parse phase", state.parse_phase);
    return kAssetRefused;
  }
  const bool shared = FindSharedWeaponModel(host, request) != 0;
  if (!request.native_weapon) {
    host.Refuse("weapon model needs a native definition", request.model_id);
    return kAssetRefused;
  }
  if (!host.WeaponSummary(target).present &&
      !host.BindWeaponRecord(target, request)) {
    return kAssetRefused;
  }
  if (const WeaponAssetRecord model = host.LoadWeapon(target);
      model.bone_count != 0 || model.texture_slot != kNoAssetTextureSlot) {
    return kAssetBusy;
  }
  return DiscardRefusedWeapon(host, target,
                              shared ? CopySharedWeapon(host, state, request)
                                     : ParseNativeWeapon(host, state, request));
}

// decomp: BATTLE.PRG loadMaterialPalette (src/BATTLE/BATTLE.PRG/30DB0.c:843;
// was _loadMaterialPalette)
bool LoadWeaponMaterialPalette(ActorAssetHost& host, int slot, int material,
                               std::optional<std::size_t> native_row) {
  if (!ValidWeaponSlot(host, slot) || !host.WeaponSummary(slot).present) {
    host.Refuse("weapon palette record", slot);
    return false;
  }
  WeaponAssetRecord model = host.LoadWeapon(slot);
  model.material = static_cast<std::uint8_t>(material) & kMaterialMask;
  if (!native_row) {
    const auto palettes = host.WeaponMaterialPalettes();
    if (material >= 0 && static_cast<std::size_t>(material) < palettes.size()) {
      native_row = palettes[static_cast<std::size_t>(material)];
    }
  }
  if (!native_row || *native_row >= kWeaponPalettes) {
    host.StoreWeapon(slot, model);
    host.Refuse("weapon material palette", material);
    return false;
  }
  const std::size_t palette = *native_row;
  const std::size_t offset =
      model.double_clut ? kDoubleClutWorkingColors : kSingleClutWorkingColors;
  const std::size_t count =
      model.double_clut ? kDoubleClutColors : kSingleClutColors;
  std::copy_n(
      model.palettes[palette].begin(), count,
      model.working_palette.begin() + static_cast<std::ptrdiff_t>(offset));
  model.upload_palette = model.working_palette;
  host.StoreWeapon(slot, model);
  host.UploadWeaponClut(
      model.upload_palette,
      (model.palette_slot_offset >> 1U) + kWeaponClutFirstRow,
      ((model.palette_slot_offset & 1U) * kWeaponClutHalfColumns) +
          kWeaponClutFirstColumn,
      static_cast<std::uint32_t>(offset + count));
  return true;
}

// decomp: BATTLE.PRG func_8009AA84 (src/BATTLE/BATTLE.PRG/30DB0.c:882)
int ReleaseWeaponModel(ActorAssetHost& host, int slot) {
  if (!ValidWeaponSlot(host, slot)) {
    return -1;
  }
  const WeaponAssetSummary summary = host.WeaponSummary(slot);
  if (!summary.present) {
    return -1;
  }
  const WeaponAssetRecord model = host.LoadWeapon(slot);
  if (summary.bone_count == 0 && model.texture_slot == kNoAssetTextureSlot) {
    return -1;
  }
  AddTextureReference(host, AssetTextureTable::kWeapon, model.texture_slot, -1);
  if (model.wide_texture) {
    AddTextureReference(host, AssetTextureTable::kWeapon,
                        model.texture_slot + 1, -1);
  }
  host.ClearWeaponSlot(slot);
  return 0;
}

void DiscardWeaponRecord(ActorAssetHost& host, int slot) {
  if (!ValidWeaponSlot(host, slot) || !host.WeaponSummary(slot).present) return;
  const WeaponAssetRecord model = host.LoadWeapon(slot);
  if (model.texture_slot != kNoAssetTextureSlot) {
    AddTextureReference(host, AssetTextureTable::kWeapon, model.texture_slot,
                        -1);
    if (model.wide_texture) {
      AddTextureReference(host, AssetTextureTable::kWeapon,
                          model.texture_slot + 1, -1);
    }
  }
  host.ClearWeaponSlot(slot);
}

namespace {
constexpr std::uint16_t kModellessRadius = 0x40;
constexpr std::uint16_t kModellessHeight = 10000;
constexpr int kModellessPlacementMode = 1;
constexpr std::uint32_t kWideActorTextureWidth = 0x100;
constexpr std::uint32_t kActorTextureSlotHeight = 64;
constexpr int kWideActorTextureSlots = 8;
constexpr int kCompanionTextureSlotsFirst = 12;
constexpr int kCompanionTextureSlotsEnd = 20;
constexpr int kWideTextureSlotsFirst = 4;
constexpr int kActorTextureSlotsEnd = 12;
constexpr int kSmallTextureLimit = 3;
constexpr std::uint32_t kFallbackTexturePage = 31;
constexpr int kFallbackTextureSlot = 20;
constexpr int kTextureSlotGroupMask = 3;
constexpr std::uint16_t kTexturePageHeaderBit = 0x80;
constexpr std::uint16_t kTexturePageClearBits = 0x180;
constexpr std::size_t kTextureOriginBytes = 4;
constexpr int kTextureOriginXScale = 64;
constexpr int kTextureOriginYScale = 256;
constexpr int kTextureRowScale = 64;
constexpr std::size_t kPaletteWordBytes = 4;
constexpr std::size_t kPaletteVariantBytes = 0x140;
constexpr std::size_t kBasePaletteCopyAt = 0x140;
constexpr int kCompanionSourceSlot = 1;
constexpr int kLastActorSlot = kActorRecordSlots - 1;
constexpr std::uint8_t kInitialTravelAnimation = 13;
constexpr std::uint16_t kInitialMoveRate = 8;
constexpr std::uint16_t kInitialTurnRate = 0x20;
constexpr std::int16_t kUnitScale = 4096;
constexpr std::uint16_t kInitialReserved648 = 800;
constexpr std::uint32_t kInitialBaseColor = 0x808080;
constexpr std::uint32_t kInitialTint = 0x404040;
constexpr std::uint8_t kFirstJointTag = 3;
constexpr std::uint8_t kJointTagEnd = 7;
constexpr int kBoundSharedBanks = 3;
constexpr std::uint8_t kPlaceInRoom = 0xFF;
constexpr std::uint8_t kCompanionAttachment = 0xFC;
constexpr std::uint8_t kNoAttachParent = 0xFF;
constexpr std::uint8_t kCompanionDepthBias = 8;
constexpr int kWeaponOwnerSlots = 10;
constexpr std::uint8_t kEmbeddedSequenceModel = 0xFF;

bool ValidActorSlot(ActorAssetHost& host, int slot) {
  if (slot < 0 || slot >= kActorRecordSlots) {
    host.Refuse("actor slot", slot);
    return false;
  }
  return true;
}

int RefuseActor(ActorAssetHost& host, const char* what, std::int64_t value) {
  host.Refuse(what, value);
  return kAssetRefused;
}

// The VRAM rectangle of actor texture slot `slot` (D_800E8F30, D_800E8F90).
std::optional<VramRect> ActorTextureRect(const ActorAssetHost& host, int slot,
                                         std::int32_t width,
                                         std::int32_t height) {
  const std::span<const std::uint8_t> origins = host.TextureSlotOrigins();
  const std::span<const std::uint8_t> rows = host.TextureSlotRowOffsets();
  const auto at = static_cast<std::size_t>(slot) * kTextureOriginBytes;
  if (slot < 0 || at + kTextureOriginBytes > origins.size() ||
      static_cast<std::size_t>(slot) >= rows.size()) {
    return std::nullopt;
  }
  const auto read_short = [&](std::size_t offset) {
    return static_cast<std::int16_t>(origins[offset] |
                                     (origins[offset + 1] << kBitsPerByte));
  };
  const int x = read_short(at) * kTextureOriginXScale;
  const int y = (read_short(at + 2) * kTextureOriginYScale) +
                (rows[static_cast<std::size_t>(slot)] * kTextureRowScale);
  return VramRect{.x = static_cast<std::int16_t>(x),
                  .y = static_cast<std::int16_t>(y),
                  .w = static_cast<std::int16_t>(width / 2),
                  .h = static_cast<std::int16_t>(height)};
}

// The joint slots each tagged bone starts (30DB0.c:1352-1360).
void ResetActorJoints(ActorAssetRecord& actor,
                      const ActorAssetRequest& request) {
  if (!request.native_model) return;
  for (const auto& bone : request.native_model->shp.bones) {
    if (bone.tag >= kFirstJointTag && bone.tag < kJointTagEnd) {
      const auto joint =
          static_cast<std::size_t>(bone.tag - kFirstJointTag) * 2U;
      actor.joint_slots[joint] = bone.joint_init;
      actor.joint_slots[joint + 1] = 0;
    }
  }
}

// The record fields a newly parsed actor starts with (30DB0.c:1318-1373).
bool ResetActorRecordFields(ActorAssetHost& host, ActorAssetRecord& actor,
                            const ActorAssetRequest& request) {
  actor.slot = static_cast<std::uint8_t>(request.target_slot);
  actor.native_model = request.native_model;
  actor.variant = request.variant;
  actor.is_parsed = true;
  actor.action_animation_state = 0;
  actor.travel_animation = kInitialTravelAnimation;
  actor.common_entry_count = 0;
  actor.common_animation_count = 0;
  actor.battle_animation_count = 0;
  actor.idle_ticks = 0;
  actor.sequence_model_id = 0;
  actor.animation_length = 0;
  actor.opaque6dc = 0;
  actor.weapon_drawn = false;
  actor.advance_requested = false;
  actor.custom_tint = false;
  actor.move_rate = kInitialMoveRate;
  actor.turn_rate = kInitialTurnRate;
  actor.scale_x = kUnitScale;
  actor.scale_y = kUnitScale;
  actor.scale_z = kUnitScale;
  actor.frames_per_step = 1;
  actor.support_layer = 0;
  actor.placement_layer = 0;
  actor.ignored_by_collision = false;
  actor.sound_enabled = true;
  actor.fade = 0;
  actor.reserved648 = kInitialReserved648;
  actor.base_color = kInitialBaseColor;
  actor.tint = kInitialTint;
  actor.scale = host.RoomActorScale();
  ResetActorJoints(actor, request);
  for (std::size_t i = 0; i < actor.texture_scroll.size(); ++i) {
    const ActorTextureScrollBounds& bounds = actor.texture_scroll_bounds[i];
    actor.texture_scroll[i] = {
        .x = bounds.x,
        .y = bounds.y,
        .step_x = static_cast<std::int8_t>(bounds.initial_step_x),
        .step_y = static_cast<std::int8_t>(bounds.initial_step_y),
        .interval = bounds.interval,
        .timer = 0};
  }
  actor.native_shared_sequences.fill(nullptr);
  for (int bank = 0; bank < kBoundSharedBanks; ++bank) {
    const SharedSequenceBank value = host.LoadSequenceBank(bank);
    if (value.native_definition) {
      if (!BindSharedActorSequence(value, bank, actor)) {
        host.Refuse("shared sequence binding", actor.model_id);
        return false;
      }
    }
  }
  return true;
}

// Places the actor in the room, makes it a companion or attaches it to its
// parent's bone (30DB0.c:1381-1400).
int AttachLoadedActor(ActorAssetHost& host, ActorAssetLoadState& state,
                      const ActorAssetRequest& request,
                      ActorAssetRecord& actor) {
  const int target = TargetSlot(request);
  state.parse_phase = 0;
  if (request.sub_kind == kPlaceInRoom) {
    host.StoreActor(target, actor);
    host.PlaceActorInRoom(target, request.placement, request.material);
    actor = host.LoadActor(target);
    actor.attach_parent = kNoAttachParent;
    host.StoreActor(target, actor);
    return kAssetDone;
  }
  if (request.texture_slot == kCompanionAttachment) {
    actor.attach_parent = request.sub_kind;
    actor.attach_bone = kCompanionAttachment;
    host.StoreActor(target, actor);
    const int parent = request.sub_kind;
    if (parent >= kActorRecordSlots || !host.ActorSummary(parent).present) {
      return RefuseActor(host, "companion parent", parent);
    }
    ActorAssetRecord owner = host.LoadActor(parent);
    owner.companion_slot = static_cast<std::uint8_t>(target);
    owner.companion = {
        .x = 0, .y = 0, .z = 0, .depth_bias = kCompanionDepthBias};
    host.StoreActor(parent, owner);
    return kAssetDone;
  }
  actor.attach_parent = kNoAttachParent;
  host.StoreActor(target, actor);
  host.AttachActorToParentBone(target, request.sub_kind, request.texture_slot);
  return kAssetDone;
}

int InitializeActorRecord(ActorAssetHost& host, ActorAssetLoadState& state,
                          const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  ActorAssetRecord actor = host.LoadActor(target);
  if (!ResetActorRecordFields(host, actor, request)) return kAssetRefused;
  host.StoreActor(target, actor);
  if (request.native_model &&
      !host.BindNativeActorTexture(target,
                                   NativeActorTextureDefinition(request))) {
    return kAssetRefused;
  }
  host.ClearActorPaletteFade(target);
  host.ResetActorMotion(target);
  actor = host.LoadActor(target);
  actor.attach_bone = 0;
  actor.is_attached = false;
  return AttachLoadedActor(host, state, request, actor);
}

bool PrepareActorPalettes(ActorAssetHost& host,
                          const ActorAssetLoadState& state,
                          const ActorAssetRequest& request,
                          ActorAssetRecord& actor) {
  const int target = TargetSlot(request);
  const auto bytes = static_cast<std::uint32_t>(state.model_palette_words * 2U);
  const std::size_t wanted = Core::Memory::AlignedWordBytes(bytes);
  const std::span<const std::byte> palettes(actor.palettes);
  const std::size_t variant_at = request.variant * kPaletteVariantBytes;
  const std::span<const std::byte> variant = variant_at < palettes.size()
                                                 ? palettes.subspan(variant_at)
                                                 : std::span<const std::byte>{};
  const std::span<std::byte> base =
      std::as_writable_bytes(std::span<std::uint16_t>(actor.base_palette));
  bool copied = Core::Memory::CopyAlignedWords(base, variant, bytes) == wanted;
  copied = Core::Memory::CopyAlignedWords(base.subspan(kBasePaletteCopyAt),
                                          base, bytes) == wanted &&
           copied;
  copied = Core::Memory::CopyAlignedWords(
               std::as_writable_bytes(
                   std::span<std::uint16_t>(actor.current_palette)),
               base, bytes) == wanted &&
           copied;
  if (!copied) {
    host.Refuse("actor palette words", state.model_palette_words);
  }
  if (target == kLastActorSlot) {
    const std::int16_t clut =
        host.TextureSlot(AssetTextureTable::kActor, kCompanionSourceSlot)
            .alternate_palette;
    actor.clut_a = clut;
    actor.clut_b = clut;
  } else {
    const AssetTextureSlot slot =
        host.TextureSlot(AssetTextureTable::kActor, target);
    actor.clut_a = slot.palette;
    actor.clut_b = slot.alternate_palette;
  }
  return copied;
}

void UploadActorPalettes(ActorAssetHost& host, const ActorAssetRecord& actor,
                         std::uint32_t words, int target) {
  if (words > actor.base_palette.size()) {
    host.Refuse("actor palette publication words", words);
    return;
  }
  const auto colors = std::span(actor.base_palette).first(words);
  if (target == kLastActorSlot) {
    // The last slot has no palette rows of its own: it draws with, and
    // publishes into, its companion's alternate palette.
    host.PublishActorPalette(kCompanionSourceSlot, ActorPaletteRole::kAlternate,
                             colors);
  } else {
    host.PublishActorPalette(target, ActorPaletteRole::kNormal, colors);
    host.PublishActorPalette(target, ActorPaletteRole::kAlternate, colors);
  }
}

// Copies the palette variant into the base and current palettes and
// uploads the CLUTs (30DB0.c:1290-1310).
void SetupActorPalettes(ActorAssetHost& host, const ActorAssetLoadState& state,
                        const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  auto actor = host.LoadActor(target);
  static_cast<void>(PrepareActorPalettes(host, state, request, actor));
  UploadActorPalettes(host, actor, state.model_palette_words, target);
  host.StoreActor(target, actor);
}

int CompleteActorModel(ActorAssetHost& host, ActorAssetLoadState& state,
                       const ActorAssetRequest& request) {
  SetupActorPalettes(host, state, request);
  if (request.target_slot == 0 && request.model_id == kAshleyTextureModelId) {
    return kAssetDone;
  }
  return InitializeActorRecord(host, state, request);
}

int PlaceModellessActor(ActorAssetHost& host, ActorAssetLoadState& state,
                        const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  ActorAssetRecord actor = host.LoadActor(target);
  actor.model_id = static_cast<std::uint16_t>(kModellessActorId);
  actor.slot = static_cast<std::uint8_t>(target);
  actor.occupancy_radius = kModellessRadius;
  actor.occupancy_height = kModellessHeight;
  host.StoreActor(target, actor);
  host.ResetActorMotion(target);
  actor = host.LoadActor(target);
  actor.is_skipped = false;
  host.StoreActor(target, actor);
  host.PlaceActorInRoom(target, request.placement, kModellessPlacementMode);
  state.parse_phase = 0;
  return kAssetDone;
}

bool CanReferenceNativeActorTexture(ActorAssetHost& host,
                                    const ActorAssetRecord& definition,
                                    int target, int additional_references) {
  const int first = definition.texture_slot;
  const int count = definition.texture_slot_count_minus_one + 1;
  if (!definition.holds_texture_slots || first + count > kActorTextureSlots) {
    host.Refuse("native actor texture lease", target);
    return false;
  }
  for (int index = first; index < first + count; ++index) {
    const auto references =
        host.TextureSlot(AssetTextureTable::kActor, index).references;
    if (references == 0 || references >= kByteRange - additional_references) {
      host.Refuse("native actor texture reference capacity", target);
      return false;
    }
  }
  return true;
}

int CopySharedActorModel(ActorAssetHost& host, ActorAssetLoadState& state,
                         const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  if (!CanReferenceNativeActorTexture(host, request.shared_model->Definition(),
                                      target, 1)) {
    return kAssetRefused;
  }
  if (!host.BindActorResource(target, request.shared_model)) {
    return RefuseActor(host, "shared actor resource", target);
  }
  ActorAssetRecord actor = host.LoadActor(target);
  if (actor.holds_texture_slots && actor.texture_slot != kNoAssetTextureSlot) {
    for (int i = 0; i <= actor.texture_slot_count_minus_one; ++i) {
      AddTextureReference(host, AssetTextureTable::kActor,
                          actor.texture_slot + i, 1);
    }
  }
  actor.placement = request.placement;
  actor.model_id = static_cast<std::uint16_t>(request.model_id);
  state.model_palette_words = actor.palette_words;
  host.StoreActor(target, actor);
  const int result = CompleteActorModel(host, state, request);
  if (result == kAssetDone) {
    // Reused models start at the queued-animation boundary, without inheriting
    // a mutable peer pose or waiting for the new instance's bind pose.
    actor = host.LoadActor(target);
    actor.animation_length = 0;
    host.StoreActor(target, actor);
  }
  return result;
}
}  // namespace

namespace {
void ResolveSharedNativeActorRequest(ActorAssetRequest& request) {
  if (request.native_model || !request.shared_model ||
      !request.shared_model->NativeDefinition()) {
    return;
  }
  request.native_model = request.shared_model->NativeDefinition();
  const auto& texture = request.shared_model->NativeTextureDefinition();
  if (!request.native_texture && !request.native_texture_lender &&
      texture != request.native_model) {
    request.native_texture = texture;
  }
}

bool HasCurrentNativeActorResource(const ActorAssetHost& host,
                                   const ActorAssetRequest& request) {
  return request.shared_model &&
         host.IsCurrentNativeActorResource(request.shared_model) &&
         request.shared_model->NativeDefinition() == request.native_model &&
         request.shared_model->NativeTextureDefinition() ==
             NativeActorTextureDefinition(request);
}

bool ValidateNativeTextureLender(ActorAssetHost& host,
                                 ActorAssetRequest& request) {
  const auto& model = *request.native_model;
  auto& lender = request.native_texture_lender;
  if (model.shp.texture) {
    if (!lender && (!request.native_texture ||
                    HasCurrentNativeActorResource(host, request))) {
      return true;
    }
    host.Refuse("native actor with own texture names a lender",
                request.target_slot);
    return false;
  }
  if (request.native_texture) {
    if (auto valid = ValidateShp(request.native_texture->shp); !valid) {
      host.Refuse(valid.error().c_str(), request.target_slot);
      return false;
    }
    if (!lender) {
      lender = host.FindNativeActorTextureResource(request.native_texture);
    } else if (!lender->NativeTextureDefinition() ||
               *lender->NativeTextureDefinition() != *request.native_texture) {
      host.Refuse("native actor texture source conflicts with lender",
                  request.target_slot);
      return false;
    }
  }
  if ((lender && !host.IsCurrentNativeActorResource(lender)) ||
      (!lender && !request.native_texture)) {
    host.Refuse("native actor texture lender is missing or retired",
                request.target_slot);
    return false;
  }
  const auto& definition = NativeActorTextureDefinition(request);
  const auto& texture = definition->shp.texture;
  if (!texture || !model.lender_texture ||
      model.lender_texture->width != texture->Width() ||
      model.lender_texture->height != texture->Height() ||
      model.shp.colored != definition->shp.colored) {
    host.Refuse("native actor texture lender dimensions or layout",
                request.target_slot);
    return false;
  }
  return true;
}

bool ValidateNativeActorRequest(ActorAssetHost& host,
                                ActorAssetRequest& request) {
  const auto& shp = request.native_model->shp;
  const auto& sound = request.native_model->sound_sequence;
  if (!shp.sound.empty() ||
      (sound && (!sound->sequence || sound->sequence->program.music ||
                 sound->id != sound->sequence->id))) {
    host.Refuse("unbound native body sound", request.target_slot);
    return false;
  }
  if (request.data != AssetAddress::kNone || !shp.sequence.empty() ||
      request.model_id < 0 || request.native_weapon ||
      request.native_sequence || request.shared_weapon ||
      request.native_animation_set || request.native_shared_textures) {
    host.Refuse("native actor request source", request.target_slot);
    return false;
  }
  const bool reload =
      request.target_slot == 0 && request.model_id == kAshleyTextureModelId;
  if (auto valid = ValidateShp(shp); !valid) {
    host.Refuse(valid.error().c_str(), request.target_slot);
    return false;
  }
  if (reload) {
    if (request.native_texture_lender || request.native_texture ||
        !shp.texture) {
      host.Refuse("native texture reload requires its own texture",
                  request.target_slot);
      return false;
    }
    return host.CanReloadNativeActorTexture(request.target_slot,
                                            *request.native_model);
  }
  if (!std::in_range<std::uint8_t>(shp.bones.size())) {
    host.Refuse("native actor bone count", request.target_slot);
    return false;
  }
  return ValidateNativeTextureLender(host, request);
}

// The first free run of `count` actor texture slots in [first, end)
// (30DB0.c:1180-1222); nullopt when the original falls back.
std::optional<int> FindFreeActorTextureSlots(const ActorAssetHost& host,
                                             int count, int first, int end) {
  const auto references = [&](int index) {
    return host.TextureSlot(AssetTextureTable::kActor, index).references;
  };
  if (count == kWideActorTextureSlots) {
    for (int i = first; i < end; ++i) {
      if (references(i) != 0) {
        return std::nullopt;
      }
    }
    return first;
  }
  if (count < kSmallTextureLimit) {
    for (int i = first; i < end; i += count) {
      if (references(i) == 0 && (count == 1 || references(i + 1) == 0)) {
        return i;
      }
    }
    return std::nullopt;
  }
  for (int i = first; i < end; ++i) {
    int free = 0;
    while (free < count && references(i + free) == 0) {
      ++free;
    }
    if (free == count) {
      return i;
    }
    if (((i + count) & kTextureSlotGroupMask) == 0) {
      i += count - 1;
    }
  }
  return std::nullopt;
}

int BorrowNativeActorTexture(ActorAssetHost& host, ActorAssetLoadState& state,
                             const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  const auto& other = request.native_texture_lender->Definition();
  const int first = other.texture_slot;
  const int count = other.texture_slot_count_minus_one + 1;
  const auto rows = host.TextureSlotRowOffsets();
  const std::size_t bytes =
      std::size_t{other.palette_words} * kPaletteWordBytes;
  if (static_cast<std::size_t>(first) >= rows.size() ||
      bytes > other.palettes.size()) {
    return RefuseActor(host, "native actor texture lender lease", target);
  }
  if (!CanReferenceNativeActorTexture(host, other, target, 2)) {
    return kAssetRefused;
  }
  ActorAssetRecord actor = host.LoadActor(target);
  actor.palette_words = other.palette_words;
  state.model_palette_words = other.palette_words;
  std::copy_n(other.palettes.begin(), bytes, actor.palettes.begin());
  actor.texture_slot = other.texture_slot;
  actor.texture_slot_count_minus_one = other.texture_slot_count_minus_one;
  actor.holds_texture_slots = true;
  actor.uv_layout = other.uv_layout;
  actor.is_8bit_texture = other.is_8bit_texture;
  for (int index = first; index < first + count; ++index) {
    AddTextureReference(host, AssetTextureTable::kActor, index, 1);
  }
  host.StoreActor(target, actor);
  if (!host.BindNativeActorGeometry(
          target, request.native_model,
          static_cast<std::uint8_t>(rows[first] * kTextureRowScale))) {
    return RefuseActor(host, "native borrowed actor geometry", target);
  }
  return CompleteActorModel(host, state, request);
}

struct NativeActorTexturePlacement {
  ActorAssetRecord record;
  VramRect bounds;
  std::span<const std::byte> pixels;
  std::uint8_t texture_v = 0;
};

std::optional<NativeActorTexturePlacement> PrepareNativeActorTexture(
    ActorAssetHost& host, ActorAssetLoadState& state,
    const ActorAssetRequest& request, bool reuse = false) {
  const int target = TargetSlot(request);
  const auto& texture = NativeActorTextureDefinition(request)->shp.texture;
  if (!texture) {
    host.Refuse("native actor texture", target);
    return std::nullopt;
  }
  ActorAssetRecord actor = host.LoadActor(target);
  const auto palette = std::as_bytes(std::span(texture->palettes));
  const int count =
      texture->RowBytes() == kWideActorTextureWidth
          ? kWideActorTextureSlots
          : static_cast<int>(texture->Height() / kActorTextureSlotHeight);
  const bool companion = target == 1 || target == kLastActorSlot;
  const int first = companion                     ? kCompanionTextureSlotsFirst
                    : count >= kSmallTextureLimit ? kWideTextureSlotsFirst
                                                  : 0;
  const int end = companion ? kCompanionTextureSlotsEnd : kActorTextureSlotsEnd;
  if (count == 0 ||
      (count > kSmallTextureLimit + 1 && count != kWideActorTextureSlots) ||
      palette.size() > actor.palettes.size()) {
    host.Refuse("native actor texture capacity", target);
    return std::nullopt;
  }
  auto slot = reuse ? std::optional<int>{actor.texture_slot}
                    : FindFreeActorTextureSlots(host, count, first, end);
  if (!slot) {
    if (kFallbackTextureSlot + count > kActorTextureSlots) {
      host.Refuse("native actor texture slots exhausted", target);
      return std::nullopt;
    }
    for (int index = kFallbackTextureSlot; index < kFallbackTextureSlot + count;
         ++index) {
      if (host.TextureSlot(AssetTextureTable::kActor, index).references != 0) {
        host.Refuse("native actor fallback texture is occupied", target);
        return std::nullopt;
      }
    }
    slot = kFallbackTextureSlot;
  }
  const auto rect = ActorTextureRect(
      host, *slot, static_cast<std::int32_t>(texture->RowBytes()),
      static_cast<std::int32_t>(texture->Height()));
  const auto rows = host.TextureSlotRowOffsets();
  if (!rect || static_cast<std::size_t>(*slot) >= rows.size()) {
    host.Refuse("native actor texture placement", target);
    return std::nullopt;
  }
  if (!reuse && *slot == kFallbackTextureSlot &&
      host.ReserveTexturePages(kFallbackTexturePage, 1) == 0) {
    host.Refuse("native actor texture slots exhausted", target);
    return std::nullopt;
  }
  actor.texture_slot = static_cast<std::uint8_t>(*slot);
  actor.texture_slot_count_minus_one = static_cast<std::uint8_t>(count - 1);
  actor.holds_texture_slots = true;
  actor.is_8bit_texture = texture->Is8Bit();
  actor.uv_layout = request.native_model->shp.colored;
  actor.palette_words = texture->palette_words;
  state.model_palette_words = texture->palette_words;
  std::ranges::copy(palette, actor.palettes.begin());
  if (!reuse) {
    for (int i = 0; i < count; ++i) {
      SetTextureReferences(host, AssetTextureTable::kActor, *slot + i, 1);
    }
  }
  auto page = host.TextureSlot(AssetTextureTable::kActor, *slot);
  page.texture_page = static_cast<std::int16_t>(
      actor.is_8bit_texture ? page.texture_page | kTexturePageHeaderBit
                            : page.texture_page & ~kTexturePageClearBits);
  host.SetTextureSlot(AssetTextureTable::kActor, *slot, page);
  return NativeActorTexturePlacement{
      .record = actor,
      .bounds = *rect,
      .pixels = std::as_bytes(std::span(texture->pixels)),
      .texture_v = static_cast<std::uint8_t>(rows[*slot] * kTextureRowScale)};
}

int PlaceNativeActorTexture(ActorAssetHost& host, ActorAssetLoadState& state,
                            const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  const auto placement = PrepareNativeActorTexture(host, state, request);
  if (!placement) return kAssetRefused;
  host.StoreActor(target, placement->record);
  if (!host.BindNativeActorGeometry(target, request.native_model,
                                    placement->texture_v)) {
    return RefuseActor(host, "native actor texture placement", target);
  }
  host.UploadImage(placement->bounds, placement->pixels);
  state.parse_phase = kParseFixPrimitives;
  return kAssetPending;
}

void ReleaseActorTextureReferences(ActorAssetHost& host,
                                   const ActorAssetRecord& actor) {
  if (!actor.holds_texture_slots || actor.texture_slot == kNoAssetTextureSlot) {
    return;
  }
  for (int index = 0; index <= actor.texture_slot_count_minus_one &&
                      actor.texture_slot + index < kActorTextureSlots;
       ++index) {
    AddTextureReference(host, AssetTextureTable::kActor,
                        actor.texture_slot + index, -1);
  }
  if (actor.texture_slot == kFallbackTextureSlot &&
      host.TextureSlot(AssetTextureTable::kActor, actor.texture_slot)
              .references == 0) {
    static_cast<void>(host.RetireTexturePages(kFallbackTexturePage, 1));
  }
}

int ReloadNativeActorTexture(ActorAssetHost& host, ActorAssetLoadState& state,
                             ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  const auto previous = host.LoadActor(target);
  const bool reuse =
      host.CanReuseNativeActorTexture(target, *request.native_model);
  auto placement = PrepareNativeActorTexture(host, state, request, reuse);
  if (!placement) return kAssetRefused;
  auto palette_request = request;
  palette_request.variant = 0;
  if (!PrepareActorPalettes(host, state, palette_request, placement->record) ||
      !host.CommitNativeActorTexture(target, placement->record,
                                     request.native_model,
                                     placement->texture_v)) {
    if (!reuse) ReleaseActorTextureReferences(host, placement->record);
    return kAssetRefused;
  }
  if (!reuse) ReleaseActorTextureReferences(host, previous);
  host.UploadImage(placement->bounds, placement->pixels);
  UploadActorPalettes(host, placement->record, state.model_palette_words,
                      target);
  request.variant = 0;
  return kAssetDone;
}

int ParseNativeActorModel(ActorAssetHost& host, ActorAssetLoadState& state,
                          const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  const auto& definition = request.native_model;
  ActorAssetRecord actor = host.LoadActor(target);
  actor.model_id = static_cast<std::uint16_t>(request.model_id);
  actor.slot = static_cast<std::uint8_t>(target);
  actor.placement = request.placement;
  actor.is_skipped = true;
  actor.bone_count = static_cast<std::uint8_t>(definition->shp.bones.size());
  // Native mesh counts live in the owned geometry, not these source mirrors.
  actor.vertex_group_count = 0;
  actor.triangle_count = 0;
  actor.quad_count = 0;
  actor.other_polygon_count = 0;
  host.StoreActor(target, actor);
  if (!host.WriteNativeActorLayout(target, definition->shp.layout)) {
    return kAssetRefused;
  }
  if (definition->embedded_sequence &&
      !host.BindNativeActorSequence(
          target, ActorSequenceKind::kEmbedded,
          std::shared_ptr<const SeqBank>(definition,
                                         &*definition->embedded_sequence))) {
    return kAssetRefused;
  }
  return request.native_texture_lender
             ? BorrowNativeActorTexture(host, state, request)
             : PlaceNativeActorTexture(host, state, request);
}

}  // namespace

std::optional<DiscFileExtent> ResolveActorModelSource(
    ActorAssetHost& host, ActorAssetRequest& request) {
  auto sectors = host.FileTableEntry(
      AssetFileTable::kShpSectors, static_cast<std::size_t>(request.model_id));
  if (sectors && *sectors == 0) {
    request.model_id = 0;
    sectors = host.FileTableEntry(AssetFileTable::kShpSectors, 0);
  }
  const auto offset = host.FileTableEntry(
      AssetFileTable::kShpOffsets, static_cast<std::size_t>(request.model_id));
  if (!sectors || !offset) {
    host.Refuse("actor model file table", request.model_id);
    return std::nullopt;
  }
  return DiscFileExtent{
      .sector = static_cast<std::int32_t>(*offset) + kShpFirstSector,
      .bytes = static_cast<std::int32_t>(*sectors << kSectorShift)};
}

const std::shared_ptr<const ShpModelDocument>& NativeActorTextureDefinition(
    const ActorAssetRequest& request) {
  if (request.native_texture) return request.native_texture;
  return request.native_texture_lender
             ? request.native_texture_lender->NativeTextureDefinition()
             : request.native_model;
}

// decomp: BATTLE.PRG func_8009AC24 (src/BATTLE/BATTLE.PRG/30DB0.c:930)
int FindSharedActorModel(const ActorAssetHost& host,
                         ActorAssetRequest& request) {
  ResolveSharedNativeActorRequest(request);
  if (!request.native_model) {
    request.shared_model.reset();
    return 0;
  }
  if (!HasCurrentNativeActorResource(host, request)) {
    request.shared_model = host.FindNativeActorResource(
        request.native_model, NativeActorTextureDefinition(request));
  }
  return request.shared_model ? 1 : 0;
}

// decomp: BATTLE.PRG loadShp (src/BATTLE/BATTLE.PRG/30DB0.c:932; was _loadShp)
int UpdateActorModelLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                         ActorAssetRequest& request) {
  ResolveSharedNativeActorRequest(request);
  if ((request.native_texture_lender || request.native_texture) &&
      !request.native_model) {
    return RefuseActor(host, "texture lender requires a native body",
                       request.target_slot);
  }
  if (request.native_model) {
    if (!ValidateNativeActorRequest(host, request)) return kAssetRefused;
    if (state.model_phase == kPhaseStart &&
        ((request.target_slot == 0 &&
          request.model_id == kAshleyTextureModelId) ||
         FindSharedActorModel(host, request) == 0)) {
      state.model_phase = kPhaseParsing;
      return kAssetPending;
    }
  } else if (request.model_id != kModellessActorId) {
    // Native (#203): the SHP file read and parse are retired.
    return RefuseActor(host, "actor model needs a native definition",
                       request.model_id);
  }
  const int result = ParseActorModel(host, state, request);
  if (result != kAssetPending) state.model_phase = kPhaseStart;
  return result;
}

namespace {
// Native (#492): discards an actor record a refused parse bound, with what
// the parse acquired: its private model, immutable sequence references,
// texture references and fallback page. No frame has run
// the model, so it plays no sounds, and the parse sets no battle or common
// sequence (ResetActorRecordFields clears them).
void DiscardActorRecord(ActorAssetHost& host, int slot) {
  if (!host.ActorSummary(slot).present) return;
  const ActorAssetRecord actor = host.LoadActor(slot);
  if (actor.model != AssetAddress::kNone) host.FreeLow(actor.model);
  host.ReleaseActorSequenceResource(slot, ActorSequenceKind::kEmbedded);
  ReleaseActorTextureReferences(host, actor);
  host.ClearActorSlot(slot);
}

// Native (#492): the original's parse could not fail. A parse that ends,
// refused or not, leaves no second frame pending, and a refused one discards
// the record it bound; a record present before the parse stays.
int FinishActorParse(ActorAssetHost& host, ActorAssetLoadState& state,
                     int target, int result) {
  if (result == kAssetPending) return result;
  state.parse_phase = 0;
  if (result == kAssetRefused && state.model_record_bound) {
    DiscardActorRecord(host, target);
  }
  state.model_record_bound = false;
  return result;
}

int ParseBoundActorModel(ActorAssetHost& host, ActorAssetLoadState& state,
                         ActorAssetRequest& request) {
  if (request.model_id == kModellessActorId) {
    return PlaceModellessActor(host, state, request);
  }
  if (FindSharedActorModel(host, request) != 0) {
    return CopySharedActorModel(host, state, request);
  }
  if (request.native_model) return ParseNativeActorModel(host, state, request);
  return RefuseActor(host, "actor model needs a native definition",
                     request.model_id);
}
}  // namespace

// decomp: BATTLE.PRG parseShp (src/BATTLE/BATTLE.PRG/30DB0.c:1014; was
// _parseShp)
int ParseActorModel(ActorAssetHost& host, ActorAssetLoadState& state,
                    ActorAssetRequest& request) {
  ResolveSharedNativeActorRequest(request);
  const int target = TargetSlot(request);
  if ((request.native_texture_lender || request.native_texture) &&
      !request.native_model) {
    return RefuseActor(host, "texture lender requires a native body", target);
  }
  if (!ValidActorSlot(host, target)) {
    return kAssetRefused;
  }
  if (request.native_model && !ValidateNativeActorRequest(host, request)) {
    return kAssetRefused;
  }
  if (state.parse_phase == kParseFixPrimitives) {
    const int result = host.ActorSummary(target).present
                           ? CompleteActorModel(host, state, request)
                           : RefuseActor(host, "actor record", target);
    return FinishActorParse(host, state, target, result);
  }
  if (state.parse_phase != 0) {
    return RefuseActor(host, "actor parse phase", state.parse_phase);
  }
  if (target == 0 && request.model_id == kAshleyTextureModelId) {
    return request.native_model
               ? ReloadNativeActorTexture(host, state, request)
               : RefuseActor(host, "actor model needs a native definition",
                             request.model_id);
  }
  // Replacement releases the previous instance before submitting its load.
  if (host.ActorSummary(target).present &&
      (request.native_model ||
       host.LoadActor(target).model != AssetAddress::kNone ||
       host.LoadActor(target).holds_texture_slots)) {
    host.Refuse("actor model already bound", target);
    return kAssetBusy;
  }
  state.model_record_bound = !host.ActorSummary(target).present;
  if (state.model_record_bound && !host.BindActorRecord(target, request)) {
    state.model_record_bound = false;
    return kAssetRefused;
  }
  return FinishActorParse(host, state, target,
                          ParseBoundActorModel(host, state, request));
}

// decomp: BATTLE.PRG func_8009CFB0 (src/BATTLE/BATTLE.PRG/30DB0.c:1980)
int ReleaseActorModel(ActorAssetHost& host, int slot,
                      bool release_attached_weapons) {
  if (slot < 0 || slot >= kActorRecordSlots ||
      !host.ActorSummary(slot).present) {
    return -1;
  }
  const ActorAssetRecord actor = host.LoadActor(slot);
  if (actor.model_id != static_cast<std::uint16_t>(kModellessActorId)) {
    // Bank SFX select a shared sound group, not an instance's private geometry.
    bool other_sound_user = false;
    for (int other = 0; other < kActorRecordSlots; ++other) {
      const auto summary = host.ActorSummary(other);
      other_sound_user |= other != slot && summary.present &&
                          summary.model_id == actor.model_id;
    }
    if (!other_sound_user) host.StopNativeModelSounds(slot);
    if (actor.model != AssetAddress::kNone) host.FreeLow(actor.model);
    host.ReleaseActorSequenceResource(slot, ActorSequenceKind::kEmbedded);
    host.ReleaseActorSequenceResource(slot, ActorSequenceKind::kCommon);
    static_cast<void>(ReleaseActorSequence(host, slot, 0));
    if (release_attached_weapons && slot < kWeaponOwnerSlots) {
      static_cast<void>(ReleaseWeaponModel(host, slot * 2));
      static_cast<void>(ReleaseWeaponModel(host, (slot * 2) | 1));
    }
    if (actor.holds_texture_slots) {
      for (int i = 0; i <= actor.texture_slot_count_minus_one; ++i) {
        AddTextureReference(host, AssetTextureTable::kActor,
                            actor.texture_slot + i, -1);
      }
      if (actor.texture_slot == kFallbackTextureSlot &&
          host.TextureSlot(AssetTextureTable::kActor, actor.texture_slot)
                  .references == 0) {
        static_cast<void>(host.RetireTexturePages(kFallbackTexturePage, 1));
      }
    }
  }
  host.ClearActorSlot(slot);
  return 0;
}

// Native (#48, #492): the original never abandoned a request. An owner's
// cancellation abandons its head between frames: a parse waiting to fix its
// primitives has placed its texture and allocated its model, so the record
// it bound is discarded with them.
void AbandonActorAssetLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                           const ActorAssetRequest& request) {
  if (request.native_animation_set) {
    state = {};
    return;
  }
  if (!IsOwnableActorAssetRequest(request)) return;
  const bool mid_parse = state.parse_phase == kParseFixPrimitives;
  const int target = TargetSlot(request);
  const auto kind = static_cast<ActorAssetKind>(request.kind);
  switch (kind) {
    case ActorAssetKind::kActorModelLoad:
    case ActorAssetKind::kActorModelParse:
      if (mid_parse && state.model_record_bound && target >= 0 &&
          target < kActorRecordSlots) {
        DiscardActorRecord(host, target);
      }
      state.model_record_bound = false;
      state.model_phase = kPhaseStart;
      state.parse_phase = 0;
      state.model_palette_words = 0;
      break;
    case ActorAssetKind::kWeaponModelLoad:
    case ActorAssetKind::kWeaponModelParse:
      if (mid_parse && target >= 0 && target < kWeaponModelSlots) {
        DiscardWeaponRecord(host, target);
      }
      state.parse_phase = 0;
      if (kind == ActorAssetKind::kWeaponModelLoad) {
        state.model_phase = kPhaseStart;
      }
      break;
    case ActorAssetKind::kSequenceLoad:
      state.model_phase = kPhaseStart;
      break;
    default:
      break;
  }
}

namespace {
constexpr std::size_t kMaterialModelColumns = 4;
constexpr std::uint8_t kFallbackSequenceMaterial = 2;
constexpr std::uint16_t kMaterialModelActorId = 2;
constexpr int kSequenceSizeShift = 11;
constexpr int kFirstEffectBank = 1;
constexpr int kLastEffectBank = 3;

// A sequence file to read, or the loader's result when there is none
// (30DB0.c:1500-1580).
struct SequenceFileExtent {
  int result = kAssetPending;
  std::uint32_t sectors = 0;
  std::int32_t sector = 0;
};

SequenceFileExtent SequenceResult(int result) {
  SequenceFileExtent extent;
  extent.result = result;
  return extent;
}

SequenceFileExtent RefuseSequenceFile(ActorAssetHost& host, const char* what,
                                      std::int64_t value) {
  host.Refuse(what, value);
  return SequenceResult(kAssetRefused);
}

std::optional<ActorAssetRecord> SequenceActor(ActorAssetHost& host,
                                              int target) {
  if (target < 0 || target >= kActorRecordSlots ||
      !host.ActorSummary(target).present) {
    host.Refuse("sequence actor", target);
    return std::nullopt;
  }
  return host.LoadActor(target);
}

SequenceFileExtent BattleSequenceFile(ActorAssetHost& host,
                                      const ActorAssetRequest& request) {
  const std::optional<ActorAssetRecord> actor =
      SequenceActor(host, request.target_slot);
  if (!actor) {
    return SequenceResult(kAssetRefused);
  }
  const int model = request.model_id;
  if (model < 0 ||
      static_cast<std::size_t>(model) >= actor->battle_sequence_lbas.size()) {
    return RefuseSequenceFile(host, "battle sequence", model);
  }
  const auto index = static_cast<std::size_t>(model);
  const std::uint32_t sectors =
      std::uint32_t{actor->battle_sequence_sizes[index]} >> kSequenceSizeShift;
  if (sectors == 0) {
    return SequenceResult(kAssetDone);
  }
  return {
      .result = kAssetPending,
      .sectors = sectors,
      .sector = static_cast<std::int32_t>(actor->battle_sequence_lbas[index])};
}

SequenceFileExtent TableSequenceFile(ActorAssetHost& host,
                                     AssetFileTable sectors_table,
                                     AssetFileTable offsets_table, int index,
                                     std::int32_t first_sector) {
  const std::optional<std::uint32_t> sectors =
      index < 0
          ? std::nullopt
          : host.FileTableEntry(sectors_table, static_cast<std::size_t>(index));
  const std::optional<std::uint32_t> offset =
      index < 0
          ? std::nullopt
          : host.FileTableEntry(offsets_table, static_cast<std::size_t>(index));
  if (!sectors || !offset) {
    return RefuseSequenceFile(host, "sequence file table", index);
  }
  return {.result = kAssetPending,
          .sectors = *sectors,
          .sector = static_cast<std::int32_t>(*offset) + first_sector};
}

// Falls back to material 2's first model when the pair has no file.
SequenceFileExtent MaterialModelSequenceFile(ActorAssetHost& host,
                                             ActorAssetRequest& request) {
  const int index =
      (request.material * static_cast<int>(kMaterialModelColumns)) +
      request.model_id;
  const std::optional<std::uint32_t> sectors =
      index < 0
          ? std::nullopt
          : host.FileTableEntry(AssetFileTable::kMaterialModelSequenceSectors,
                                static_cast<std::size_t>(index));
  if (sectors && *sectors == 0) {
    request.material = kFallbackSequenceMaterial;
    request.model_id = 0;
  }
  const int file =
      (request.material * static_cast<int>(kMaterialModelColumns)) +
      request.model_id;
  return TableSequenceFile(host, AssetFileTable::kMaterialModelSequenceSectors,
                           AssetFileTable::kMaterialModelSequenceOffsets, file,
                           kMaterialModelSequenceFirstSector);
}

SequenceFileExtent SpecialSequenceFile(ActorAssetHost& host,
                                       ActorAssetRequest& request) {
  if (request.model_id == 0) {
    return SequenceResult(kAssetDone);
  }
  --request.model_id;
  const std::optional<ActorAssetRecord> actor =
      SequenceActor(host, request.target_slot);
  if (!actor) {
    return SequenceResult(kAssetRefused);
  }
  if (actor->model_id == kMaterialModelActorId) {
    return MaterialModelSequenceFile(host, request);
  }
  const int model = request.model_id;
  if (model < 0 ||
      static_cast<std::size_t>(model) >= actor->special_sequence_sizes.size()) {
    return RefuseSequenceFile(host, "special sequence", model);
  }
  const auto index = static_cast<std::size_t>(model);
  const std::uint32_t sectors =
      std::uint32_t{actor->special_sequence_sizes[index]} >> kSequenceSizeShift;
  if (sectors == 0) {
    // The source body has no bank for this slot (#573): the request fails and
    // the current bank stays.
    return RefuseSequenceFile(host, "special sequence slot with no source bank",
                              model + 1);
  }
  return {
      .result = kAssetPending,
      .sectors = sectors,
      .sector = static_cast<std::int32_t>(actor->special_sequence_lbas[index])};
}

SequenceFileExtent SequenceFile(ActorAssetHost& host,
                                ActorAssetRequest& request) {
  switch (request.sub_kind) {
    case kBattleSequence:
      return BattleSequenceFile(host, request);
    case kCommonBankSequence:
    case kEffectBankSequence:
      // Native (#206): a shared set loads from its converted definition.
      return RefuseSequenceFile(host, "shared set needs a native definition",
                                request.model_id);
    case kMaterialSequence:
      return TableSequenceFile(host, AssetFileTable::kMaterialSequenceSectors,
                               AssetFileTable::kMaterialSequenceOffsets,
                               request.material, kMaterialSequenceFirstSector);
    case kMaterialModelSequence:
      return MaterialModelSequenceFile(host, request);
    case kSpecialSequence:
      return SpecialSequenceFile(host, request);
    default:
      // The original reads an uninitialized sector count.
      return RefuseSequenceFile(host, "sequence sub kind", request.sub_kind);
  }
}

void QueueActorMaterialSequence(ActorAssetHost& host,
                                const ActorAssetRequest& request) {
  if (request.sub_kind != kBattleSequence || request.target_slot != 0 ||
      request.model_id == 0) {
    return;
  }
  ActorAssetRequest weapon;
  weapon.kind = static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad);
  weapon.sub_kind = kMaterialSequence;
  weapon.material = static_cast<std::uint8_t>(request.model_id);
  static_cast<void>(QueueActorAssetRequest(host, weapon));
}

int UpdateNativeSequenceLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                             ActorAssetRequest& request);
int UpdateNativeAnimationSetLoad(ActorAssetHost& host,
                                 ActorAssetLoadState& state,
                                 ActorAssetRequest& request);

}  // namespace

std::optional<DiscFileExtent> ResolveMaterialSequenceSource(
    ActorAssetHost& host, ActorAssetRequest& request) {
  if (request.sub_kind != kMaterialSequence &&
      request.sub_kind != kMaterialModelSequence &&
      request.sub_kind != kSpecialSequence) {
    host.Refuse("material sequence source kind", request.sub_kind);
    return std::nullopt;
  }
  const auto file = SequenceFile(host, request);
  if (file.result != kAssetPending) return std::nullopt;
  if (file.sectors == 0) {
    host.Refuse("material sequence without a source bank", request.material);
    return std::nullopt;
  }
  return DiscFileExtent{
      file.sector, static_cast<std::int32_t>(file.sectors << kSectorShift)};
}

// decomp: BATTLE.PRG func_8009BE5C (src/BATTLE/BATTLE.PRG/30DB0.c:1474)
int UpdateActorSequenceLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                            ActorAssetRequest& request) {
  if (request.native_animation_set) {
    return UpdateNativeAnimationSetLoad(host, state, request);
  }
  if (request.native_sequence) {
    return UpdateNativeSequenceLoad(host, state, request);
  }
  // Native (#205): the SEQ file read and parse are retired. A request with no
  // bank to load (an empty battle slot or special slot 0) still completes.
  if (const int result = SequenceFile(host, request).result;
      result != kAssetPending) {
    return result;
  }
  return RefuseActor(host, "sequence needs a native definition",
                     request.model_id);
}

namespace {
bool ValidateNativeSequenceSource(ActorAssetHost& host,
                                  const ActorAssetRequest& request) {
  const int target = TargetSlot(request);
  if (request.data != AssetAddress::kNone || request.model_id < 0 ||
      request.model_id > kEmbeddedSequenceModel) {
    host.Refuse("native sequence request source", target);
    return false;
  }
  const auto& file = request.native_sequence;
  const auto valid = ValidateSeqBank(file->bank, file->bones);
  if (!valid) {
    host.Refuse(valid.error().c_str(), target);
    return false;
  }
  return true;
}

std::optional<ActorSequenceKind> NativeSequenceKind(
    ActorAssetHost& host, const ActorAssetRequest& request) {
  if (!ValidateNativeSequenceSource(host, request)) {
    return std::nullopt;
  }
  ActorSequenceKind kind{};
  if (request.sub_kind == kBattleSequence) {
    kind = request.model_id == 0 ? ActorSequenceKind::kCommon
           : request.model_id == kEmbeddedSequenceModel
               ? ActorSequenceKind::kEmbedded
               : ActorSequenceKind::kBattle;
  } else if (request.sub_kind == kMaterialModelSequence ||
             request.sub_kind == kSpecialSequence) {
    kind = ActorSequenceKind::kSpecial;
  } else {
    host.Refuse("native sequence request kind", request.sub_kind);
    return std::nullopt;
  }
  return kind;
}

int ParseNativeSequence(ActorAssetHost& host,
                        const ActorAssetRequest& request) {
  const auto& file = request.native_sequence;
  if (request.sub_kind == kMaterialSequence) {
    if (!ValidateNativeSequenceSource(host, request)) return kAssetRefused;
    return host.BindNativeMaterialSequence(
               std::shared_ptr<const SeqBank>(file, &file->bank))
               ? kAssetDone
               : kAssetRefused;
  }
  const int target = TargetSlot(request);
  const auto actor = SequenceActor(host, target);
  const auto kind = NativeSequenceKind(host, request);
  if (!actor || !kind) return kAssetRefused;
  if (*kind == ActorSequenceKind::kBattle && file->bones != 0 &&
      file->bones != actor->bone_count) {
    // The original binds no battle bank of another skeleton (Z027U04's).
    Core::LogWarn("content",
                  "actor {} battle bank of {} bones skipped: the body has {}",
                  target, file->bones, actor->bone_count);
    return kAssetDone;
  }
  if (!host.BindNativeActorSequence(
          target, *kind, std::shared_ptr<const SeqBank>(file, &file->bank))) {
    return kAssetRefused;
  }
  if (*kind == ActorSequenceKind::kBattle) {
    // Reload after binding: the host has retired the compatibility address.
    auto bound = host.LoadActor(target);
    bound.sequence_model_id = static_cast<std::uint8_t>(request.model_id);
    host.StoreActor(target, bound);
  }
  return kAssetDone;
}

int UpdateNativeSequenceLoad(ActorAssetHost& host, ActorAssetLoadState& state,
                             ActorAssetRequest& request) {
  if (state.model_phase == kPhaseStart) {
    const bool valid =
        request.sub_kind == kMaterialSequence
            ? ValidateNativeSequenceSource(host, request)
            : SequenceActor(host, TargetSlot(request)).has_value() &&
                  NativeSequenceKind(host, request).has_value();
    if (!valid) {
      return kAssetRefused;
    }
    const bool resident = request.sub_kind == kBattleSequence &&
                          request.target_slot != 0 &&
                          host.NativeSequenceResident(request.native_sequence);
    if (!resident) {
      if (request.model_id != kEmbeddedSequenceModel) {
        QueueActorMaterialSequence(host, request);
      }
      state.model_phase = kPhaseParsing;
      return kAssetPending;
    }
  }
  const int result = ParseNativeSequence(host, request);
  state.model_phase = kPhaseStart;
  return result;
}

// Whether any model the set lists draws a texture region.
bool HasTextureRegions(const AnimationSetDocument& definition) {
  return std::ranges::any_of(
      definition.entries, [](const AnimationSetEntry& entry) {
        return std::ranges::any_of(entry.actor_models,
                                   [](const AnimationSetActorModel& model) {
                                     return model.texture_region.has_value();
                                   });
      });
}

// A native set binds the entry that lists the actor's model; no kind table
// or entry order takes part.
bool BindNativeSharedSequence(const AnimationSetDocument& definition,
                              const SharedSequenceBank& bank,
                              std::size_t bank_index, ActorAssetRecord& actor) {
  std::shared_ptr<const SeqBank> animation;
  if (const AnimationSetEntry* entry =
          FindAnimationSetEntry(definition, actor.model_id);
      entry != nullptr) {
    const auto index =
        static_cast<std::size_t>(entry - definition.entries.data());
    if (entry->animation.bones != actor.bone_count) {
      Core::LogError(
          "content",
          "shared set {} entry {} has {} bones, actor model {} requires {}",
          definition.source, index, entry->animation.bones, actor.model_id,
          actor.bone_count);
      return false;
    }
    if (!actor.native_model ||
        entry->skeleton != AnimationSkeletonOf(actor.native_model->shp.bones)) {
      Core::LogError("content",
                     "shared set {} entry {} actor model {} skeleton mismatch",
                     definition.source, index, actor.model_id);
      return false;
    }
    animation = std::shared_ptr<const SeqBank>(bank.native_definition,
                                               &entry->animation.bank);
  }
  std::shared_ptr<const AnimationSetTextureSource> texture;
  if (bank.native_textures) {
    const auto found = bank.native_textures->bindings.find(actor.model_id);
    if (found != bank.native_textures->bindings.end()) {
      const auto depth =
          actor.is_8bit_texture ? ImageDepth::kIndexed8 : ImageDepth::kIndexed4;
      if (!found->second.image || found->second.image->image.depth != depth) {
        Core::LogError("content",
                       "shared set {} actor {} texture depth mismatch",
                       definition.source, actor.model_id);
        return false;
      }
      texture = std::shared_ptr<const AnimationSetTextureSource>(
          bank.native_textures, &found->second);
    }
  }
  actor.native_shared_sequences[bank_index] = std::move(animation);
  actor.native_shared_textures[bank_index] = std::move(texture);
  return true;
}

int UpdateNativeSetEffectTexture(ActorAssetLoadState& state);

int ParseNativeAnimationSet(ActorAssetHost& host, ActorAssetLoadState& state,
                            const ActorAssetRequest& request) {
  const int bank = request.target_slot - 1;
  const SharedSequenceBank definition{
      .native_definition = request.native_animation_set,
      .native_textures = request.native_shared_textures};
  std::vector<std::pair<int, ActorAssetRecord>> actors;
  for (int slot = 0; slot < kActorRecordSlots; ++slot) {
    if (!host.ActorSummary(slot).present) continue;
    auto actor = host.LoadActor(slot);
    if (!BindSharedActorSequence(definition, bank, actor)) {
      return RefuseActor(host, "shared sequence binding", actor.model_id);
    }
    actors.emplace_back(slot, std::move(actor));
  }
  if (request.sub_kind == kEffectBankSequence) {
    const int texture = UpdateNativeSetEffectTexture(state);
    if (texture != kAssetDone) return texture;
  }
  host.StoreSequenceBank(bank, definition);
  for (const auto& [slot, actor] : actors) host.StoreActor(slot, actor);
  return kAssetDone;
}

int UpdateNativeAnimationSetLoad(ActorAssetHost& host,
                                 ActorAssetLoadState& state,
                                 ActorAssetRequest& request) {
  const int bank = request.target_slot - 1;
  if ((request.kind !=
           static_cast<std::uint8_t>(ActorAssetKind::kSequenceLoad) &&
       request.kind !=
           static_cast<std::uint8_t>(ActorAssetKind::kSequenceParse)) ||
      bank < 0 || bank >= kBoundSharedBanks ||
      (request.sub_kind != kCommonBankSequence &&
       request.sub_kind != kEffectBankSequence) ||
      request.data != AssetAddress::kNone || request.native_sequence ||
      request.native_model || request.shared_model || request.native_weapon ||
      request.shared_weapon || request.native_texture ||
      request.native_texture_lender) {
    return RefuseActor(host, "native shared set request", request.target_slot);
  }
  if (request.native_shared_textures &&
      request.native_shared_textures->animation_set !=
          request.native_animation_set) {
    return RefuseActor(host, "native shared texture binding", request.model_id);
  }
  if (request.sub_kind == kEffectBankSequence &&
      HasTextureRegions(*request.native_animation_set) &&
      !request.native_shared_textures) {
    return RefuseActor(host, "native shared texture source missing",
                       request.model_id);
  }
  const auto previous = host.LoadSequenceBank(bank);
  if (previous.native_definition) {
    return RefuseActor(host, "shared set slot is not retired", bank);
  }
  if (state.model_phase == kPhaseStart) {
    const auto valid =
        ValidateAnimationSetDefinition(*request.native_animation_set);
    if (!valid) {
      host.Refuse(valid.error().c_str(), request.model_id);
      return kAssetRefused;
    }
    state.model_phase = kPhaseParsing;
    return kAssetPending;
  }
  const int result = ParseNativeAnimationSet(host, state, request);
  if (result != kAssetPending) state.model_phase = kPhaseStart;
  return result;
}
}  // namespace

// decomp: BATTLE.PRG loadSeq (src/BATTLE/BATTLE.PRG/30DB0.c:1630; was _loadSeq)
int ParseActorSequence(ActorAssetHost& host, ActorAssetLoadState& state,
                       ActorAssetRequest& request) {
  if (request.native_animation_set) {
    return UpdateNativeAnimationSetLoad(host, state, request);
  }
  if (request.native_sequence) return ParseNativeSequence(host, request);
  // Native (#205, #206): the packed bank and SEQ parses are retired; a
  // sequence binds from its converted definition.
  return RefuseActor(host,
                     request.sub_kind == kCommonBankSequence ||
                             request.sub_kind == kEffectBankSequence
                         ? "shared set needs a native definition"
                         : "sequence needs a native definition",
                     request.model_id);
}

// decomp: BATTLE.PRG func_8009CAEC (src/BATTLE/BATTLE.PRG/30DB0.c:1841)
bool BindSharedActorSequence(const SharedSequenceBank& bank, int bank_index,
                             ActorAssetRecord& actor) {
  if (bank_index < 0 || bank_index >= kSharedSequenceBanks ||
      !bank.native_definition) {
    return false;
  }
  return BindNativeSharedSequence(*bank.native_definition, bank,
                                  static_cast<std::size_t>(bank_index), actor);
}

namespace {
int ReleaseBattleSequence(ActorAssetHost& host, int target) {
  if (target < 0 || target >= kActorRecordSlots ||
      !host.ActorSummary(target).present) {
    return -1;
  }
  ActorAssetRecord actor = host.LoadActor(target);
  host.ReleaseActorSequenceResource(target, ActorSequenceKind::kBattle);
  actor.sequence_model_id = 0;
  actor.common_animation_count = 0;
  host.StoreActor(target, actor);
  return 0;
}

int ReleaseSequenceBank(ActorAssetHost& host, int target) {
  const int bank = target - 1;
  if (bank < 0 || bank >= kSharedSequenceBanks) {
    // The original clears shared[-1] (the battle sequence) for a bank 0.
    host.Refuse("shared sequence bank", target);
    return -1;
  }
  if (const int result = ReleaseSequenceEffectTexture(host, target);
      result < 0) {
    return result;
  }
  for (int i = 0; i < kActorRecordSlots; ++i) {
    if (host.ActorSummary(i).present) {
      ActorAssetRecord actor = host.LoadActor(i);
      actor.native_shared_sequences[static_cast<std::size_t>(bank)].reset();
      actor.native_shared_textures[static_cast<std::size_t>(bank)].reset();
      host.StoreActor(i, actor);
    }
  }
  SharedSequenceBank value = host.LoadSequenceBank(bank);
  value.native_definition.reset();
  value.native_textures.reset();
  host.StoreSequenceBank(bank, value);
  return 0;
}

int ReleaseSpecialSequence(ActorAssetHost& host, int target) {
  if (target < 0 || target >= kActorRecordSlots ||
      !host.ActorSummary(target).present) {
    return -1;
  }
  ActorAssetRecord actor = host.LoadActor(target);
  host.ReleaseActorSequenceResource(target, ActorSequenceKind::kSpecial);
  actor.battle_animation_count = 0;
  host.StoreActor(target, actor);
  return 0;
}
}  // namespace

// decomp: BATTLE.PRG func_8009CC20 (src/BATTLE/BATTLE.PRG/30DB0.c:1874)
int ReleaseActorSequence(ActorAssetHost& host, int target, int kind) {
  switch (kind) {
    case kBattleSequence:
      return ReleaseBattleSequence(host, target);
    case kCommonBankSequence:
    case kEffectBankSequence:
      return ReleaseSequenceBank(host, target);
    case kMaterialModelSequence:
    case kSpecialSequence:
      return ReleaseSpecialSequence(host, target);
    default:
      return 0;
  }
}

bool CanReleaseSequenceEffectTexture(int bank) {
  return bank >= kFirstEffectBank && bank <= kLastEffectBank;
}

// decomp: BATTLE.PRG func_8009D208 (src/BATTLE/BATTLE.PRG/30DB0.c:2056)
int ReleaseSequenceEffectTexture(ActorAssetHost& host, int bank) {
  if (bank < kFirstEffectBank || bank > kLastEffectBank) {
    return -1;
  }
  auto definition = host.LoadSequenceBank(bank - 1);
  if (definition.native_textures) {
    host.ResetActorTextureFrames(bank - 1);
    for (int slot = 0; slot < kActorRecordSlots; ++slot) {
      if (!host.ActorSummary(slot).present) continue;
      auto actor = host.LoadActor(slot);
      actor.native_shared_textures[bank - 1].reset();
      host.StoreActor(slot, actor);
    }
    definition.native_textures.reset();
    host.StoreSequenceBank(bank - 1, definition);
  }
  return 0;
}

namespace {
int UpdateNativeSetEffectTexture(ActorAssetLoadState& state) {
  // Retain the publication tick without reconstructing a packed sheet.
  if (state.effect_texture_phase == kPhaseStart) {
    state.effect_texture_phase = kPhaseParsing;
    return kAssetPending;
  }
  state.effect_texture_phase = kPhaseStart;
  return kAssetDone;
}

int PublishNativeEffectTexture(ActorAssetHost& host, ActorAssetLoadState& state,
                               const ActorAssetRequest& request) {
  const int bank = request.target_slot - 1;
  auto definition = host.LoadSequenceBank(bank);
  if (definition.native_definition != request.native_animation_set ||
      !request.native_shared_textures ||
      request.native_shared_textures->animation_set !=
          definition.native_definition) {
    return RefuseActor(host, "native effect texture needs its loaded set",
                       request.target_slot);
  }
  definition.native_textures = request.native_shared_textures;
  std::vector<std::pair<int, ActorAssetRecord>> actors;
  for (int slot = 0; slot < kActorRecordSlots; ++slot) {
    if (!host.ActorSummary(slot).present) continue;
    auto actor = host.LoadActor(slot);
    if (!BindSharedActorSequence(definition, bank, actor)) {
      return RefuseActor(host, "native effect texture binding", actor.model_id);
    }
    actors.emplace_back(slot, std::move(actor));
  }
  if (state.effect_texture_phase == kPhaseStart) {
    state.effect_texture_phase = kPhaseParsing;
    return kAssetPending;
  }
  const int retired = ReleaseSequenceEffectTexture(host, request.target_slot);
  if (retired != 0) return retired;
  host.StoreSequenceBank(bank, definition);
  for (const auto& [slot, actor] : actors) host.StoreActor(slot, actor);
  state.effect_texture_phase = kPhaseStart;
  return kAssetDone;
}
}  // namespace

// decomp: BATTLE.PRG loadEtm (src/BATTLE/BATTLE.PRG/30DB0.c:2068; was _loadEtm)
int UpdateSequenceEffectTextureLoad(ActorAssetHost& host,
                                    ActorAssetLoadState& state,
                                    const ActorAssetRequest& request) {
  if (request.target_slot < kFirstEffectBank ||
      request.target_slot > kLastEffectBank) {
    return kAssetRefused;
  }
  if (!request.native_animation_set) {
    // Native (#206): the ETM read and upload are retired; an effect texture
    // publishes from its converted definition.
    host.Refuse("effect texture needs a native definition", request.model_id);
    return kAssetRefused;
  }
  return PublishNativeEffectTexture(host, state, request);
}
}  // namespace VS::Content
