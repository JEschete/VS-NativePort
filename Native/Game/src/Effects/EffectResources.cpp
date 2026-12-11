// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectResources.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Core/Math/Interpolation.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Effects/PackageExtents.hpp"

namespace VS::Effects {
namespace {
namespace Math = VS::Core::Math;
constexpr int kByteBits = 8;
constexpr std::size_t kHalfwordBytes = 2;
constexpr std::size_t kWordBytes = 4;
// p_file_t (6F014.c:303): the size in the low halfword, the type above it.
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr int kBlockTypeShift = 16;
// pFileCurveBlock (5BF94.h:203): {u16 count, u16 data offset, u8 sizes[]}.
constexpr std::size_t kCurveDataOffsetAt = 2;
constexpr std::size_t kCurveSizesAt = 4;
// pFileBlock2 (6F014.c:298): {s32 count, u16 offsets[count]}.
constexpr std::size_t kAnimationOffsetsAt = 4;
// pFileBlock9 (5BF94.h:177) field offsets.
constexpr std::size_t kGravityRangeAt = 0x0;
constexpr std::size_t kDragRangeAt = 0xC;
constexpr std::size_t kGravityCurveAt = 0x12;
constexpr std::size_t kDragCurveAt = 0x13;
constexpr std::size_t kTrackCountAt = 0x14;
constexpr std::size_t kTransformCountAt = 0x15;
constexpr std::size_t kTimelineIdsAt = 0x16;
// One past the last effect texture page.
constexpr auto kPageEnd = kEffectTexturePageBase + kEffectTexturePageCount;

[[nodiscard]] std::uint32_t ReadLittleEndian(std::span<const std::byte> bytes,
                                             std::size_t offset,
                                             std::size_t width) noexcept {
  std::uint32_t value = 0;
  for (std::size_t i = 0; i < width; ++i) {
    value |= std::to_integer<std::uint32_t>(bytes[offset + i])
             << (i * kByteBits);
  }
  return value;
}

[[nodiscard]] std::uint16_t ReadHalfword(std::span<const std::byte> bytes,
                                         std::size_t offset) noexcept {
  return static_cast<std::uint16_t>(
      ReadLittleEndian(bytes, offset, kHalfwordBytes));
}

[[nodiscard]] std::uint32_t ReadWord(std::span<const std::byte> bytes,
                                     std::size_t offset) noexcept {
  return ReadLittleEndian(bytes, offset, kWordBytes);
}

[[nodiscard]] std::uint8_t ReadByte(std::span<const std::byte> bytes,
                                    std::size_t offset) noexcept {
  return std::to_integer<std::uint8_t>(bytes[offset]);
}

template <typename T>
[[nodiscard]] std::optional<T> TableEntry(std::span<const T> table,
                                          std::int64_t index) noexcept {
  if (index < 0 || static_cast<std::uint64_t>(index) >= table.size()) {
    return std::nullopt;
  }
  return table[static_cast<std::size_t>(index)];
}

[[nodiscard]] Math::ScalarSpan RangeAt(std::span<const std::int16_t> range,
                                       std::size_t pair) noexcept {
  return {range[pair * 2], range[(pair * 2) + 1]};
}

// The VRAM rectangle of an effect texture or CLUT in `slot`, or nullopt for
// a slot past pages 24-31 or CLUT rows 240-244.
[[nodiscard]] std::optional<VramRect> TextureArea(
    const TextureAsset& asset) noexcept {
  if (asset.is_clut) {
    if (asset.slot > static_cast<std::uint16_t>(kEffectClutRows)) {
      return std::nullopt;
    }
    return VramRect{
        .x = kEffectClutX,
        .y = static_cast<std::int16_t>(kEffectClutFirstRow + asset.slot),
        .w = kEffectClutWidth,
        .h = static_cast<std::int16_t>(kEffectClutRows - asset.slot)};
  }
  if (asset.slot >= kEffectTexturePageCount) return std::nullopt;
  const auto page =
      static_cast<std::int32_t>(kEffectTexturePageBase + asset.slot);
  return VramRect{.x = static_cast<std::int16_t>((page % kTexturePagesPerRow) *
                                                 kTexturePageWidth),
                  .y = static_cast<std::int16_t>((page / kTexturePagesPerRow) *
                                                 kTexturePageHeight),
                  .w = kTexturePageWidth,
                  .h = kTexturePageHeight};
}

// Uploads a texture page from its converted image, reserving and recording
// it.
ResourceRefusal UploadTexture(EffectResourceState& state,
                              EffectResourceHost& host,
                              const TextureAsset& asset, DiscRead source) {
  const auto area = TextureArea(asset);
  if (!area) return ResourceRefusal::kTextureSlot;
  const auto words = host.LoadTexturePage(source);
  if (!words) return ResourceRefusal::kTextureMissing;
  if (words->size() !=
      static_cast<std::size_t>(area->w) * static_cast<std::size_t>(area->h)) {
    return ResourceRefusal::kTextureSize;
  }
  const std::uint32_t page = kEffectTexturePageBase + asset.slot;
  host.ReserveTexturePage(page);
  state.loaded_texture_pages |= 1U << page;
  host.UploadImage(*area, *words);
  return ResourceRefusal::kNone;
}

// Uploads a CLUT from its converted palette: the file's rows, then 0x0000
// (never drawn) through the rest of the slot. The original uploaded the slot
// from its one-sector FBC read, whose bytes past the file are the sector's
// zero padding; only slot 0's last row lay past that read, in stale staging
// bytes, and is zero here too.
ResourceRefusal UploadPalette(EffectResourceHost& host,
                              const TextureAsset& asset, DiscRead source) {
  const auto area = TextureArea(asset);
  if (!area) return ResourceRefusal::kTextureSlot;
  const auto palette = host.LoadPalette(source);
  if (!palette) return ResourceRefusal::kPaletteMissing;
  constexpr auto kRowWords = static_cast<std::size_t>(kEffectClutWidth);
  const std::size_t slot_words = kRowWords * static_cast<std::size_t>(area->h);
  if (palette->empty() || palette->size() % kRowWords != 0) {
    return ResourceRefusal::kPaletteRows;
  }
  if (palette->size() > slot_words) return ResourceRefusal::kPaletteSlot;
  std::vector<std::uint16_t> words(slot_words, std::uint16_t{0});
  std::ranges::copy(*palette, words.begin());
  host.UploadPalette(*area, words);
  return ResourceRefusal::kNone;
}

// func_800D7CFC's state 1: uploads the current asset and moves to the next.
// Each asset is its converted image, ready at once, where the original read a
// texture page from the disc over several polls.
ResourcePoll LoadNextTexture(EffectResourceState& state,
                             EffectResourceHost& host) {
  const auto index = state.texture_index;
  if (index < 0 ||
      static_cast<std::size_t>(index) >= state.textures.assets.size()) {
    state.texture_state = TextureLoadState::kLoaded;
    return {.pending = true, .refusal = ResourceRefusal::kAssetIndex};
  }
  const auto layout = host.DiscLayout();
  // Allocated at the first asset, as the original did for its texture reads,
  // so the high heap sees the same allocations.
  if (state.texture_buffer.id == EffectBufferId::kNone) {
    state.texture_buffer = host.AllocateBuffer(layout.texture_staging_bytes);
  }
  const auto& asset = state.textures.assets[static_cast<std::size_t>(index)];
  const DiscRead read{.lba = asset.file.lba + layout.package_base_lba,
                      .size = asset.file.size};
  const ResourceRefusal refusal = asset.is_clut
                                      ? UploadPalette(host, asset, read)
                                      : UploadTexture(state, host, asset, read);
  ++state.texture_index;
  if (state.textures.asset_count == state.texture_index) {
    SetEffectTextureLoadState(state, TextureLoadState::kLoaded);
  }
  return {.pending = true, .refusal = refusal};
}

void RefusePluginLoad(EffectResourceState& state) noexcept {
  ConfigureEffectPluginLoad(state, {}, 0);
  SetEffectPluginLoadState(state, PluginLoadState::kIdle);
}
}  // namespace

// decomp: BATTLE.PRG func_800D7814 (src/BATTLE/BATTLE.PRG/6E4CC.c:75)
void InitializeEffectResources(EffectResourceState& state,
                               EffectResourceContext& context,
                               EffectLifecycleHost& host) {
  state.read = DiscReadId::kNone;
  state.package_buffer = {};
  state.texture_buffer = {};
  state.purge_buffer = {};
  state.loaded_texture_pages = 0;
  state.purge_overlay_loaded = false;
  host.ResetPackageRequests();
  SelectEffectResourceContext(context, 0);
  host.BindEmptyPackage(context.current);
}

// decomp: BATTLE.PRG func_800D7890 (src/BATTLE/BATTLE.PRG/6E4CC.c:89)
void SelectEffectResourceContext(EffectResourceContext& context,
                                 std::int32_t use_action_package) noexcept {
  context.current =
      use_action_package == 0 ? context.secondary : context.action;
}

// decomp: BATTLE.PRG func_800D78B8 (src/BATTLE/BATTLE.PRG/6E4CC.c:100)
void SaveEffectResourceContext(EffectResourceContext& context) noexcept {
  context.saved = context.current;
}

// decomp: BATTLE.PRG func_800D78CC (src/BATTLE/BATTLE.PRG/6E4CC.c:102)
void RestoreEffectResourceContext(EffectResourceContext& context) noexcept {
  context.current = context.saved;
}

// decomp: BATTLE.PRG parsePfileBlock5 (src/BATTLE/BATTLE.PRG/6E4CC.c:104; was
// _parsePfileBlock5)
void BindParticleDefinitions(EffectPackageBlocks& blocks,
                             std::span<std::byte> block) noexcept {
  blocks.particle_definitions = block;
}

// decomp: BATTLE.PRG parsePfileBlock3 (src/BATTLE/BATTLE.PRG/6E4CC.c:119; was
// _parsePfileBlock3)
void BindEffectTimelines(EffectPackageBlocks& blocks,
                         std::span<std::byte> block) noexcept {
  blocks.timelines = block;
}

// decomp: BATTLE.PRG parsePfileCurveBlock (src/BATTLE/BATTLE.PRG/6E4CC.c:121;
// was _parsePfileCurveBlock)
CurveBinding BindEffectCurves(EffectPackageBlocks& blocks,
                              std::span<std::byte> block) noexcept {
  blocks.curve_block = block;
  if (block.size() < kCurveSizesAt) return {.refused = 1};
  const std::span<const std::byte> bytes = block;
  const std::size_t count = ReadHalfword(bytes, 0);
  CurveBinding binding{.header_count = static_cast<std::int32_t>(count)};
  std::size_t offset = ReadHalfword(bytes, kCurveDataOffsetAt);
  for (std::size_t i = 0; i < count; ++i) {
    // Curves past the capacity overran the package record in the original.
    if (i >= blocks.curves.size()) {
      binding.refused += static_cast<std::int32_t>(count - i);
      break;
    }
    // A size byte past the block leaves its curve and the rest empty, so no
    // view of a previous package survives.
    const std::size_t size_at = kCurveSizesAt + i;
    if (size_at >= block.size()) {
      blocks.curves.at(i) = {};
      ++binding.refused;
      continue;
    }
    const std::size_t size = ReadByte(bytes, size_at);
    if (offset > block.size() || size > block.size() - offset) {
      blocks.curves.at(i) = {};
      ++binding.refused;
    } else {
      blocks.curves.at(i) = block.subspan(offset, size);
      ++binding.bound;
    }
    offset += size;
  }
  return binding;
}

// decomp: BATTLE.PRG parsePfileBlock8 (src/BATTLE/BATTLE.PRG/6E4CC.c:135; was
// _parsePfileBlock8)
void BindEffectPrograms(EffectPackageBlocks& blocks,
                        std::span<std::byte> block) noexcept {
  blocks.programs = block;
}

// decomp: BATTLE.PRG parsePfileBlock9 (src/BATTLE/BATTLE.PRG/6E4CC.c:137; was
// _parsePfileBlock9)
void BindEffectPackageParameters(EffectPackageBlocks& blocks,
                                 std::span<std::byte> block) noexcept {
  blocks.parameters = block;
}

// decomp: BATTLE.PRG parsePfileBlock10 (src/BATTLE/BATTLE.PRG/6E4CC.c:139; was
// _parsePfileBlock10)
void BindEffectTransformDefinitions(EffectPackageBlocks& blocks,
                                    std::span<std::byte> block) noexcept {
  blocks.transform_definitions = block;
}

// decomp: BATTLE.PRG parsePfileBlock2 (src/BATTLE/BATTLE.PRG/6E4CC.c:153; was
// _parsePfileBlock2)
void BindParticleAnimationTable(EffectPackageBlocks& blocks,
                                std::span<std::byte> block) noexcept {
  blocks.animation_table = block;
  blocks.animation_count = block.size() < kWordBytes
                               ? 0
                               : static_cast<std::int32_t>(ReadWord(
                                     std::span<const std::byte>(block), 0));
}

// decomp: BATTLE.PRG func_800D7A90 (src/BATTLE/BATTLE.PRG/6E4CC.c:159)
std::optional<std::span<std::byte>> ParticleAnimationData(
    const EffectPackageBlocks& blocks, std::int32_t index) noexcept {
  const auto table = blocks.animation_table;
  if (index < 0 || index >= blocks.animation_count) return std::nullopt;
  const std::size_t entry =
      kAnimationOffsetsAt + (static_cast<std::size_t>(index) * kHalfwordBytes);
  if (entry > table.size() || table.size() - entry < kHalfwordBytes) {
    return std::nullopt;
  }
  const std::size_t offset =
      ReadHalfword(std::span<const std::byte>(table), entry);
  if (offset > table.size()) return std::nullopt;
  return table.subspan(offset);
}

// decomp: BATTLE.PRG parsePfileBlock11 (src/BATTLE/BATTLE.PRG/6E4CC.c:164; was
// _parsePfileBlock11)
void BindEffectSoundSequences(EffectPackageBlocks& blocks,
                              std::span<std::byte> block) noexcept {
  blocks.sound_sequences = block;
}

// decomp: BATTLE.PRG parsePfileBlock12 (src/BATTLE/BATTLE.PRG/6E4CC.c:166; was
// _parsePfileBlock12)
void BindEffectSoundBank(EffectPackageBlocks& blocks,
                         std::span<std::byte> block, EffectPackageHost& host) {
  blocks.sound_bank = block;
  host.BindSoundBank(block);
}

// decomp: BATTLE.PRG parsePfileBlock13 (src/BATTLE/BATTLE.PRG/6E4CC.c:172; was
// _parsePfileBlock13)
void BindEffectAuxiliarySoundBank(EffectPackageBlocks& blocks,
                                  std::span<std::byte> block,
                                  EffectPackageHost& host) {
  blocks.auxiliary_sound = block;
  blocks.auxiliary_sound_handle = host.BindAuxiliarySound(block);
}

// decomp: BATTLE.PRG func_800D8060 (src/BATTLE/BATTLE.PRG/6E4CC.c:375)
PackageWalk BindEffectPackageBlocks(std::span<std::byte> package,
                                    EffectPackageBlocks& blocks,
                                    EffectPackageHost& host) {
  PackageWalk walk{};
  std::size_t offset = 0;
  while (true) {
    if (package.size() - offset < kPackageBlockHeaderBytes) {
      walk.status = PackageWalkStatus::kNoTerminator;
      return walk;
    }
    const std::uint32_t meta =
        ReadWord(std::span<const std::byte>(package), offset);
    const std::uint32_t type = meta >> kBlockTypeShift;
    const std::size_t size = meta & kBlockSizeMask;
    if (type == 0) {
      walk.status = PackageWalkStatus::kEnded;
      return walk;
    }
    if (size < kPackageBlockHeaderBytes) {
      walk.status = PackageWalkStatus::kShortBlock;
      return walk;
    }
    if (size > package.size() - offset) {
      walk.status = PackageWalkStatus::kLeavesPackage;
      return walk;
    }
    const auto payload = package.subspan(offset + kPackageBlockHeaderBytes,
                                         size - kPackageBlockHeaderBytes);
    bool bound = true;
    switch (static_cast<PackageBlockType>(type)) {
      case PackageBlockType::kTextureTables:
        host.BindTextureTables(payload);
        break;
      case PackageBlockType::kAnimationTable:
        BindParticleAnimationTable(blocks, payload);
        break;
      case PackageBlockType::kTimelines:
        BindEffectTimelines(blocks, payload);
        break;
      case PackageBlockType::kCurves:
        walk.curves = BindEffectCurves(blocks, payload);
        break;
      case PackageBlockType::kParticleDefinitions:
        BindParticleDefinitions(blocks, payload);
        break;
      case PackageBlockType::kPrograms:
        BindEffectPrograms(blocks, payload);
        break;
      case PackageBlockType::kParameters:
        BindEffectPackageParameters(blocks, payload);
        break;
      case PackageBlockType::kTransformDefinitions:
        BindEffectTransformDefinitions(blocks, payload);
        break;
      case PackageBlockType::kSoundSequences:
        BindEffectSoundSequences(blocks, payload);
        break;
      case PackageBlockType::kSoundBank:
        BindEffectSoundBank(blocks, payload, host);
        break;
      case PackageBlockType::kAuxiliarySound:
        BindEffectAuxiliarySoundBank(blocks, payload, host);
        break;
      default:
        bound = false;
        break;
    }
    if (bound) walk.bound_types |= 1U << type;
    ++walk.blocks;
    offset += size;
  }
}

std::optional<PackageParameters> ReadPackageParameters(
    std::span<const std::byte> block) noexcept {
  if (block.size() < kPackageParametersRequiredBytes) return std::nullopt;
  PackageParameters parameters{};
  for (std::size_t i = 0; i < parameters.gravity_range.size(); ++i) {
    parameters.gravity_range.at(i) = static_cast<std::int16_t>(
        ReadHalfword(block, kGravityRangeAt + (i * kHalfwordBytes)));
  }
  for (std::size_t i = 0; i < parameters.drag_range.size(); ++i) {
    parameters.drag_range.at(i) = static_cast<std::int16_t>(
        ReadHalfword(block, kDragRangeAt + (i * kHalfwordBytes)));
  }
  parameters.gravity_curve = ReadByte(block, kGravityCurveAt);
  parameters.drag_curve = ReadByte(block, kDragCurveAt);
  parameters.track_count = ReadByte(block, kTrackCountAt);
  parameters.transform_count = ReadByte(block, kTransformCountAt);
  for (std::size_t i = 0;
       i < parameters.timeline_ids.size() && kTimelineIdsAt + i < block.size();
       ++i) {
    parameters.timeline_ids.at(i) = ReadByte(block, kTimelineIdsAt + i);
  }
  return parameters;
}

// decomp: BATTLE.PRG func_800D78F0 (src/BATTLE/BATTLE.PRG/6E4CC.c:106)
ParticleForceStatus UpdateParticleGravityAndDrag(
    std::span<const std::byte> parameters,
    std::span<const std::int32_t> curve_samples, ParticleForceHost& host) {
  const auto block = ReadPackageParameters(parameters);
  if (!block) return ParticleForceStatus::kNoParameters;
  const auto gravity_weight =
      TableEntry(curve_samples, std::int64_t{block->gravity_curve});
  const auto drag_weight =
      TableEntry(curve_samples, std::int64_t{block->drag_curve});
  if (!gravity_weight || !drag_weight) return ParticleForceStatus::kCurveIndex;
  const std::span<const std::int16_t> gravity = block->gravity_range;
  host.SetParticleGravity(Math::InterpolateSevenBitVector(
      {RangeAt(gravity, 0), RangeAt(gravity, 1), RangeAt(gravity, 2)},
      *gravity_weight));
  host.SetParticleDrag(Math::InterpolateSevenBitScalar(
      RangeAt(block->drag_range, 0), *drag_weight));
  return ParticleForceStatus::kApplied;
}

LoadProgress ProgressOf(const ResourcePoll& poll) noexcept {
  if (poll.pending) return LoadProgress::kPending;
  switch (poll.refusal) {
    case ResourceRefusal::kNoBuffer:
    case ResourceRefusal::kReadTooLarge:
    case ResourceRefusal::kReadFailed:
    case ResourceRefusal::kUnknownState:
      return LoadProgress::kFailed;
    default:
      return LoadProgress::kDone;
  }
}

// decomp: BATTLE.PRG loadfile (src/BATTLE/BATTLE.PRG/6E4CC.c:178; was
// _loadfile)
ResourcePoll PollEffectResourceRead(EffectResourceState& state,
                                    EffectResourceHost& host, DiscRead read,
                                    EffectBuffer destination) {
  if (state.read == DiscReadId::kNone) {
    if (destination.id == EffectBufferId::kNone) {
      return {.pending = false, .refusal = ResourceRefusal::kNoBuffer};
    }
    if (read.size < 0 ||
        static_cast<std::size_t>(read.size) > destination.capacity) {
      return {.pending = false, .refusal = ResourceRefusal::kReadTooLarge};
    }
    state.read = host.AllocateRead(read);
    if (state.read != DiscReadId::kNone) {
      if (!host.EnqueueRead(state.read, destination.id)) {
        host.ReleaseRead(state.read);
        state.read = DiscReadId::kNone;
      }
    } else {
      state.read = host.CompleteRefusedRead(read, destination.id);
    }
    if (state.read == DiscReadId::kNone) {
      return {.pending = false, .refusal = ResourceRefusal::kReadFailed};
    }
    return {.pending = true};
  }
  switch (host.ReadStatus(state.read)) {
    case DiscReadStatus::kPending:
      return {.pending = true};
    case DiscReadStatus::kLoaded:
      host.ReleaseRead(state.read);
      state.read = DiscReadId::kNone;
      return {.pending = false};
    case DiscReadStatus::kFailed:
      host.ReleaseRead(state.read);
      state.read = DiscReadId::kNone;
      return {.pending = false, .refusal = ResourceRefusal::kReadFailed};
  }
  return {.pending = true};
}

namespace {
ResourcePoll PollPurgeRead(EffectResourceState& state, EffectResourceHost& host,
                           DiscRead read) {
  if (read.size < 0) {
    return {.pending = false, .refusal = ResourceRefusal::kReadTooLarge};
  }
  if (state.read == DiscReadId::kNone) {
    state.purge_buffer =
        host.AllocatePurgeBuffer(static_cast<std::size_t>(read.size));
  }
  return PollEffectResourceRead(state, host, read, state.purge_buffer);
}
}  // namespace

// decomp: BATTLE.PRG loadEffPurge (src/BATTLE/BATTLE.PRG/6E4CC.c:199; was
// vs_battle_loadEffPurge)
ResourcePoll LoadEffectPurgeOverlay(EffectResourceState& state,
                                    EffectResourceHost& host) {
  if (!state.purge_overlay_loaded) {
    host.AcquirePurgeOverlayWorkspace();
    state.purge_overlay_loaded = true;
  }
  return PollPurgeRead(state, host, host.DiscLayout().purge_overlay);
}

// decomp: BATTLE.PRG func_800D7BF8 (src/BATTLE/BATTLE.PRG/6E4CC.c:209)
ResourcePoll LoadEffectPackage(EffectResourceState& state,
                               EffectResourceHost& host) {
  if (state.package_buffer.id == EffectBufferId::kNone) {
    state.package_buffer = host.AllocateBuffer(state.package_file.size);
  }
  const DiscRead read{
      .lba = state.package_file.lba + host.DiscLayout().package_base_lba,
      .size = state.package_file.size};
  return PollEffectResourceRead(state, host, read, state.package_buffer);
}

// decomp: BATTLE.PRG func_800D7C5C (src/BATTLE/BATTLE.PRG/6E4CC.c:221)
void ReleaseEffectPackageResources(EffectResourceState& state,
                                   EffectResourceHost& host) {
  for (std::uint32_t page = kEffectTexturePageBase; page < kPageEnd; ++page) {
    const std::uint32_t bit = 1U << page;
    if ((state.loaded_texture_pages & bit) != 0) {
      host.RetireTexturePage(page);
      state.loaded_texture_pages &= ~bit;
    }
  }
  if (state.package_buffer.id != EffectBufferId::kNone) {
    host.FreeBuffer(state.package_buffer.id);
    state.package_buffer = {};
  }
}

void AbandonEffectResourceLoads(EffectResourceState& state,
                                EffectResourceHost& host) {
  host.AbandonRead(state.read);
  state.read = DiscReadId::kNone;
  if (state.texture_buffer.id != EffectBufferId::kNone) {
    host.FreeBuffer(state.texture_buffer.id);
    state.texture_buffer = {};
  }
  state.texture_index = 0;
  SetEffectTextureLoadState(state, TextureLoadState::kIdle);
  SetEffectPluginLoadState(state, PluginLoadState::kIdle);
  ReleaseEffectPackageResources(state, host);
  if (state.purge_overlay_loaded) {
    host.ReleasePurgeOverlayWorkspace();
    state.purge_overlay_loaded = false;
  }
  state.purge_buffer = {};
}

// decomp: BATTLE.PRG func_800D7CFC (src/BATTLE/BATTLE.PRG/6E4CC.c:241)
ResourcePoll UpdateEffectTextureLoading(EffectResourceState& state,
                                        EffectResourceHost& host) {
  if (state.texture_state == TextureLoadState::kIdle &&
      state.textures.asset_count != 0) {
    state.texture_index = 0;
    SetEffectTextureLoadState(state, TextureLoadState::kLoading);
  }
  switch (state.texture_state) {
    case TextureLoadState::kLoading:
      return LoadNextTexture(state, host);
    case TextureLoadState::kLoaded:
      if (state.texture_buffer.id != EffectBufferId::kNone) {
        host.FreeBuffer(state.texture_buffer.id);
        state.texture_buffer = {};
      }
      return {.pending = false};
    case TextureLoadState::kIdle:
      return {.pending = false};
  }
  return {.pending = false, .refusal = ResourceRefusal::kUnknownState};
}

// decomp: BATTLE.PRG func_800D7EF4 (src/BATTLE/BATTLE.PRG/6E4CC.c:310)
ResourcePoll UpdateEffectPluginLoading(EffectResourceState& state,
                                       EffectResourceHost& host) {
  switch (state.plugin_state) {
    case PluginLoadState::kAcquireOverlay:
      if (!state.purge_overlay_loaded) {
        host.AcquirePurgeOverlayWorkspace();
        state.purge_overlay_loaded = true;
      }
      [[fallthrough]];
    case PluginLoadState::kLoading: {
      const DiscRead read{
          .lba = state.plugin_file.lba + host.DiscLayout().package_base_lba,
          .size = state.plugin_file.size};
      const auto poll = PollPurgeRead(state, host, read);
      if (!poll.pending) {
        if (ProgressOf(poll) == LoadProgress::kFailed) {
          RefusePluginLoad(state);
        } else {
          SetEffectPluginLoadState(state, PluginLoadState::kLoaded);
        }
      }
      return poll;
    }
    case PluginLoadState::kIdle:
    case PluginLoadState::kLoaded:
      return {.pending = false};
  }
  return {.pending = false, .refusal = ResourceRefusal::kUnknownState};
}

// decomp: BATTLE.PRG func_800D7FB4 (src/BATTLE/BATTLE.PRG/6E4CC.c:341)
void ConfigureEffectPackageLoad(EffectResourceState& state,
                                EffectFileExtent file) noexcept {
  state.package_file = file;
}

// decomp: BATTLE.PRG vs_battle_configurePlg (src/BATTLE/BATTLE.PRG/6E4CC.c:347)
void ConfigureEffectPluginLoad(EffectResourceState& state,
                               EffectFileExtent file,
                               std::int32_t entry_count) noexcept {
  state.plugin_file = file;
  state.plugin_entry_count = entry_count;
}

// decomp: BATTLE.PRG vs_battle_setEffectExec
// (src/BATTLE/BATTLE.PRG/6E4CC.c:354)
bool SetEffectRenderer(EffectRendererTable& renderers, PluginEntry entry,
                       std::int32_t index) noexcept {
  if (index < 0 || static_cast<std::size_t>(index) >= renderers.size()) {
    return false;
  }
  renderers.at(static_cast<std::size_t>(index)) = entry;
  return true;
}

// decomp: BATTLE.PRG func_800D7FFC (src/BATTLE/BATTLE.PRG/6E4CC.c:359)
void SetEffectTextureAssetCount(EffectResourceState& state,
                                std::int32_t asset_count) noexcept {
  state.textures.asset_count = asset_count;
}

// decomp: BATTLE.PRG vs_battle_configureEffectFbLoad
// (src/BATTLE/BATTLE.PRG/6E4CC.c:361)
bool ConfigureEffectTextureAsset(EffectResourceState& state,
                                 const TextureAsset& asset,
                                 std::int32_t index) noexcept {
  if (index < 0 ||
      static_cast<std::size_t>(index) >= state.textures.assets.size()) {
    return false;
  }
  state.textures.assets.at(static_cast<std::size_t>(index)) = asset;
  return true;
}

// decomp: BATTLE.PRG func_800D8038 (src/BATTLE/BATTLE.PRG/6E4CC.c:369)
void SetEffectTextureLoadState(EffectResourceState& state,
                               TextureLoadState load_state) noexcept {
  state.texture_state = load_state;
}

// decomp: BATTLE.PRG func_800D8044 (src/BATTLE/BATTLE.PRG/6E4CC.c:371)
TextureLoadState EffectTextureLoadState(
    const EffectResourceState& state) noexcept {
  return state.texture_state;
}

// decomp: BATTLE.PRG vs_battle_setPlgLoadState
// (src/BATTLE/BATTLE.PRG/6E4CC.c:373)
void SetEffectPluginLoadState(EffectResourceState& state,
                              PluginLoadState load_state) noexcept {
  state.plugin_state = load_state;
}

// decomp: EFFPURGE.BIN func_800F9800 (src/EFFECT/EFFPURGE.BIN/0.c:609)
PluginUpdateSweep InvokeAllPluginUpdates(PluginUpdateHost& host) {
  PluginUpdateSweep sweep{};
  const std::size_t count = host.EntryCount();
  for (std::size_t entry = 0; entry < count; ++entry) {
    if (!host.HasPluginEntry(entry)) continue;
    sweep.result = host.UpdatePlugin(entry);
    ++sweep.updated;
  }
  return sweep;
}

// decomp: EFFPURGE.BIN vs_effpurge_exec (src/EFFECT/EFFPURGE.BIN/0.c:930)
EffectPurgeConfiguration ConfigureEffectResources(
    EffectResourceState& state, EffectRendererTable& renderers,
    const EffectPurgeTables& tables, std::int32_t effect_id,
    EffectLifecycleHost& host) {
  EffectPurgeConfiguration configuration{};
  SetEffectTextureLoadState(state, TextureLoadState::kIdle);
  configuration.textures = ConfigureTextureLoads(state, tables, effect_id);
  configuration.plugins =
      ConfigurePluginLoad(state, renderers, tables, effect_id);
  const auto package = TableEntry(tables.package_files, effect_id);
  ConfigureEffectPackageLoad(state, package.value_or(EffectFileExtent{}));
  if (!package) configuration.package = PurgeTableRefusal::kEffectId;
  host.AcquireParticlePool(kEffectParticlePoolSize);
  host.ClearReloadedBlocks();
  return configuration;
}

// decomp: EFFPURGE.BIN configureFb (src/EFFECT/EFFPURGE.BIN/0.c:944)
PurgeTableRefusal ConfigureTextureLoads(EffectResourceState& state,
                                        const EffectPurgeTables& tables,
                                        std::int32_t effect_id) noexcept {
  const auto clut_rows = TableEntry(tables.clut_rows, effect_id);
  const auto count = TableEntry(tables.texture_counts, effect_id);
  const auto clut_file = TableEntry(tables.clut_files, effect_id);
  const auto clut_slot = TableEntry(tables.clut_slots, effect_id);
  if (!clut_rows || !count || !clut_file || !clut_slot) {
    SetEffectTextureAssetCount(state, 0);
    return PurgeTableRefusal::kEffectId;
  }
  std::size_t first = 0;
  for (std::size_t id = 0; id < static_cast<std::size_t>(effect_id); ++id) {
    first += tables.texture_counts[id];
  }
  const std::size_t texture_count = *count;
  // The CLUT and the FBTs take indices 0..count of the load list.
  if (texture_count >= kTextureAssetCapacity ||
      first + texture_count > tables.texture_files.size() ||
      first + texture_count > tables.texture_slots.size()) {
    SetEffectTextureAssetCount(state, 0);
    return PurgeTableRefusal::kTextureRange;
  }
  SetEffectTextureAssetCount(state, static_cast<std::int32_t>(texture_count) +
                                        (*clut_rows != 0 ? 1 : 0));
  ConfigureEffectTextureAsset(
      state, {.file = *clut_file, .slot = *clut_slot, .is_clut = true}, 0);
  for (std::size_t i = 0; i < texture_count; ++i) {
    ConfigureEffectTextureAsset(state,
                                {.file = tables.texture_files[first + i],
                                 .slot = tables.texture_slots[first + i],
                                 .is_clut = false},
                                static_cast<std::int32_t>(i + 1));
  }
  return PurgeTableRefusal::kNone;
}

EffectPaletteRows BoundEffectPaletteRows(
    const TextureLoadList& textures) noexcept {
  const TextureAsset& clut = textures.assets[0];
  if (textures.asset_count <= 0 || !clut.is_clut ||
      clut.slot >= static_cast<std::uint16_t>(kEffectClutRows)) {
    return kSystemPaletteRows;
  }
  const unsigned below_slot = (1U << clut.slot) - 1U;
  return static_cast<EffectPaletteRows>(kSystemPaletteRows |
                                        (kAllEffectPaletteRows & ~below_slot));
}

// decomp: EFFPURGE.BIN configurePlg (src/EFFECT/EFFPURGE.BIN/0.c:972)
PurgeTableRefusal ConfigurePluginLoad(EffectResourceState& state,
                                      EffectRendererTable& renderers,
                                      const EffectPurgeTables& tables,
                                      std::int32_t effect_id) noexcept {
  const auto first = TableEntry(tables.entry_point_indices, effect_id);
  const auto next =
      TableEntry(tables.entry_point_indices, std::int64_t{effect_id} + 1);
  if (!first || !next) {
    RefusePluginLoad(state);
    return PurgeTableRefusal::kEffectId;
  }
  const std::int32_t count = *next - *first;
  // An effect without plugins never reads its plugin file, whose entry the
  // table may lack.
  const auto file = count == 0 ? TableEntry(tables.plugin_files, effect_id)
                                     .value_or(EffectFileExtent{})
                               : TableEntry(tables.plugin_files, effect_id);
  if (count < 0 || static_cast<std::size_t>(count) > renderers.size() ||
      std::size_t{*first} + static_cast<std::size_t>(count) >
          tables.entry_point_count ||
      !file) {
    RefusePluginLoad(state);
    return PurgeTableRefusal::kPluginRange;
  }
  ConfigureEffectPluginLoad(state, *file, count);
  for (std::int32_t i = 0; i < count; ++i) {
    SetEffectRenderer(renderers, static_cast<PluginEntry>(*first + i), i);
  }
  SetEffectPluginLoadState(state, count != 0 ? PluginLoadState::kAcquireOverlay
                                             : PluginLoadState::kIdle);
  return PurgeTableRefusal::kNone;
}
}  // namespace VS::Effects
