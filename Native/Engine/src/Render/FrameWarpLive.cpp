// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameWarpLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <unordered_set>

#include "Core/Log.hpp"
#include "Legacy/Psx.hpp"
#include "Render/DrawList.hpp"
#include "Render/Render.hpp"

using VS::Legacy::GpuPointer;
using VS::Legacy::kGpuLinkEnd;

namespace VS::Render {
namespace {
constexpr std::size_t kLastSceneBucket = 2046;
constexpr unsigned kLinkMask = 0xFFFFFF;
constexpr unsigned kTagLengthShift = 24;

[[noreturn]] void InvalidLiveWarp(const char* reason) {
  VS::Core::LogError("render", "frame warp: {}", reason);
  std::abort();
}

std::uint32_t* FrameOrderingTable() {
  auto* base = static_cast<std::uint32_t*>(FrameScratchpad().ordering_table);
  if (base == nullptr) InvalidLiveWarp("the frame has no ordering table");
  return base;
}

std::uint32_t TagWord(const std::uint32_t* packet) { return *packet; }

// Follows the ordering-table link after `packet`. The terminal entry and the
// table base end the walk without being visited, as in the original.
std::uint32_t* NextPacket(std::uint32_t* packet, const std::uint32_t* base) {
  if (packet == nullptr || packet == base) return nullptr;
  const auto link = TagWord(packet) & kLinkMask;
  if (link == kGpuLinkEnd) return nullptr;
  auto* next = static_cast<std::uint32_t*>(GpuPointer(link));
  if (next == nullptr) {
    InvalidLiveWarp("ordering link has no registered native packet");
  }
  if (next == base || (TagWord(next) & kLinkMask) == kGpuLinkEnd) {
    return nullptr;
  }
  return next;
}
class LiveScenePackets final : public PrimitivePacketCursor {
 public:
  explicit LiveScenePackets(const ScreenPointWarp& item_warp);
  [[nodiscard]] bool Advance() override;
  [[nodiscard]] std::size_t WordCount() const override;
  [[nodiscard]] std::uint32_t Word(std::size_t index) const override;
  void SetWord(std::size_t index, std::uint32_t value) override;

 private:
  [[nodiscard]] std::span<std::uint32_t> Payload() const;
  void WarpItemsBefore(std::uint32_t link);
  std::uint32_t* base_;
  std::uint32_t* packet_{};
  std::uint32_t* fast_{};
  const ScreenPointWarp& item_warp_;
  FrameDrawList& items_;
  std::unordered_set<const void*> walked_;
  bool started_{};
};

LiveScenePackets::LiveScenePackets(const ScreenPointWarp& item_warp)
    : base_(FrameOrderingTable()),
      item_warp_(item_warp),
      items_(GameFrameDrawList()) {
  fast_ = base_ + kLastSceneBucket;
}

bool LiveScenePackets::Advance() {
  if (!started_) {
    started_ = true;
    packet_ = base_ + kLastSceneBucket;
    walked_.insert(packet_);
    return true;
  }
  WarpItemsBefore(TagWord(packet_) & kLinkMask);
  packet_ = NextPacket(packet_, base_);
  fast_ = NextPacket(NextPacket(fast_, base_), base_);
  if (packet_ != nullptr && packet_ == fast_) {
    InvalidLiveWarp("cyclic ordering list");
  }
  if (packet_ == nullptr) return false;
  walked_.insert(packet_);
  return true;
}

std::size_t LiveScenePackets::WordCount() const {
  return static_cast<std::size_t>(TagWord(packet_) >> kTagLengthShift);
}

std::uint32_t LiveScenePackets::Word(std::size_t index) const {
  return Payload()[index];
}

void LiveScenePackets::SetWord(std::size_t index, std::uint32_t value) {
  Payload()[index] = value;
}

std::span<std::uint32_t> LiveScenePackets::Payload() const {
  return {packet_ + 1, WordCount()};
}

void LiveScenePackets::WarpItemsBefore(std::uint32_t link) {
  items_.ForEachItemBefore(
      link, walked_,
      [this](DrawPolygon& polygon, std::size_t /*slot*/, bool field) {
        if (!field) WarpPolygon(item_warp_, polygon);
      });
}
}  // namespace

void FrameDrawList::WarpFieldItems(const ScreenPointWarp& warp,
                                   std::size_t origin) {
  for (auto& item : items_) {
    if (item.live && item.field && item.slot > origin &&
        item.slot - origin <= kLastSceneBucket) {
      WarpPolygon(warp, item.polygon);
    }
  }
}

void WarpFieldScene(const ScreenPointWarp& warp) {
  auto& list = GameFrameDrawList();
  if (const auto origin = list.SlotOf(FrameOrderingTable())) {
    list.WarpFieldItems(warp, *origin);
  }
  // Unmigrated UI still shares this pass. Never warp a native draw twice.
  LiveScenePackets packets(warp);
  while (packets.Advance()) WarpPacketPolygon(warp, packets);
}
}  // namespace VS::Render
