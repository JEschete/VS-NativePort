// Hand-maintained (tools/port/owned.csv).
// Typed XA stream requests and effect stream slots (Stream.hpp).
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "Audio/Sfx.hpp"
#include "Audio/SoundBanks.hpp"
#include "Audio/SoundControl.hpp"
#include "Audio/Stream.hpp"
#include "Content/AudioStream.hpp"
#include "Content/CdDrive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscReader.hpp"

namespace VS::Audio {
namespace {
// Slot `slot`'s index when it holds a stream (the original's unsigned
// `slot - 1 < 3`).
std::optional<std::size_t> HeldStream(EffectStreamHost& host,
                                      std::uint32_t slot) {
  if (slot - 1U >= kEffectStreamSlotCount) return std::nullopt;
  const std::size_t index = slot - 1U;
  if (host.EffectStream(index) == BankBuffer::kNone) return std::nullopt;
  return index;
}
}  // namespace

// decomp: SLUS_010.40 vs_main_streamXa (src/SLUS_010.40/main.c:2324)
bool BeginXaStream(XaStreamDrive& drive, Content::DiscXaRequest request) {
  if (drive.state != Content::DiscDriveState::kIdle) return false;
  drive.request = std::move(request);
  drive.ring_read_index = 0;
  drive.ring_write_index = 0;
  drive.destination_sector = 0;
  drive.buffered_sectors = 0;
  drive.sectors_received = 0;
  drive.failure_count = 0;
  drive.ring_sectors_written = 0;
  drive.state = Content::DiscDriveState::kReadXaInit;
  return true;
}

// decomp: SLUS_010.40 vs_main_checkStreamXaEnd (src/SLUS_010.40/main.c:2341)
bool RequestXaStreamStop(XaStreamDrive& drive) {
  if (drive.state != Content::DiscDriveState::kStreamXa) return false;
  drive.state = Content::DiscDriveState::kStreamXaEnd;
  return true;
}

std::expected<void, std::string> BeginXaTrack(XaStreamDrive& drive,
                                              const Content::DataStore& store,
                                              const XaStreamRequest& request) {
  const auto source = Content::ResolveXaStream(store, request.stream);
  if (!source) return std::unexpected(source.error());
  if (request.volume < 0 || request.volume > kMaximumXaVolume) {
    return std::unexpected(std::format("XA track {}: volume {} is outside 0-{}",
                                       request.stream, request.volume,
                                       kMaximumXaVolume));
  }
  if (request.start.count() < 0) {
    return std::unexpected(std::format("XA track {}: start {} ms is negative",
                                       request.stream, request.start.count()));
  }
  if (!BeginXaStream(drive, {.stream = std::string(request.stream),
                             .volume = request.volume,
                             .start = request.start})) {
    return std::unexpected(std::format(
        "XA track {}: the drive is busy with another request", request.stream));
  }
  return {};
}

// decomp: SLUS_010.40 stopCutsceneStream (src/SLUS_010.40/main.c:3381; was
// func_800464DC)
void StopCutsceneStream(EffectStreamHost& host) { host.StopCutsceneStream(); }

// decomp: SLUS_010.40 startCutsceneStream (src/SLUS_010.40/main.c:3383; was
// func_800464FC)
bool PlayCutsceneStreamSlot(EffectStreamHost& host, std::uint32_t slot,
                            SfxMix mix) {
  const std::optional<std::size_t> index = HeldStream(host, slot);
  if (!index) return false;
  host.FadeCutsceneVolume({.ticks = 0, .target = mix.volume});
  host.StartCutsceneStream(host.EffectStream(*index), mix.pan,
                           kEffectStreamReverb);
  return true;
}

// decomp: SLUS_010.40 vs_main_startCutsceneStreamDefault
// (src/SLUS_010.40/main.c:3399; was func_80046578)
void PlayCutsceneStreamSlotCentered(EffectStreamHost& host,
                                    std::uint32_t slot) {
  PlayCutsceneStreamSlot(host, slot, SfxMix{});
}

// decomp: SLUS_010.40 freeCutsceneStream (src/SLUS_010.40/main.c:3404; was
// func_8004659C)
bool FreeCutsceneStreamSlot(EffectStreamHost& host, std::uint32_t slot) {
  const std::optional<std::size_t> index = HeldStream(host, slot);
  if (!index) return false;
  host.StopCutsceneStream();
  host.FreeBuffer(host.EffectStream(*index));
  host.StoreEffectStream(*index, BankBuffer::kNone);
  return true;
}

// decomp: SLUS_010.40 func_800468DC (src/SLUS_010.40/main.c:10450)
void SetXaVolumeMaximum(EffectStreamHost& host) {
  host.SetDiscVolume(kMaximumXaVolume);
}
}  // namespace VS::Audio
