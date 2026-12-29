// Hand-maintained (tools/port/owned.csv).
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <unordered_set>

#include "Core/Log.hpp"
#include "Legacy/Psx.hpp"
#include "Render/ComparisonList.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameWarp.hpp"
#include "Render/FrameWarpLive.hpp"
#include "Render/Render.hpp"

namespace VS::Render {
namespace {
constexpr unsigned kCommandGroupShift = 26;
constexpr unsigned kFirstDrawGroup = 8;
constexpr unsigned kEndDrawGroup = 56;
constexpr unsigned kPolygonGroups = 8;
constexpr unsigned kCoordinateBits = 16;
constexpr unsigned kTriangleVertices = 3;

ScreenVertex Position(std::uint32_t word) {
  return {.x = static_cast<std::int16_t>(static_cast<std::uint16_t>(word)),
          .y = static_cast<std::int16_t>(
              static_cast<std::uint16_t>(word >> kCoordinateBits))};
}

std::uint32_t PositionWord(ScreenVertex point) {
  return std::uint32_t{static_cast<std::uint16_t>(point.x)} |
         (std::uint32_t{static_cast<std::uint16_t>(point.y)}
          << kCoordinateBits);
}
}  // namespace

void WarpPacketPolygon(const ScreenPointWarp& warp,
                       PrimitivePacketCursor& packet) {
  const std::size_t words = packet.WordCount();
  std::size_t command = 0;
  unsigned group = 0;
  for (; command < words; ++command) {
    group = packet.Word(command) >> kCommandGroupShift;
    if (group >= kFirstDrawGroup && group < kEndDrawGroup) break;
  }
  if (command == words || group - kFirstDrawGroup >= kPolygonGroups) {
    return;
  }
  // Group bits: bit 0 textured, bit 1 quad, bit 2 shaded; a position follows
  // the colour of shaded corners and precedes the texture word.
  const unsigned kind = group - kFirstDrawGroup;
  const unsigned vertices = kTriangleVertices + ((kind >> 1) & 1);
  const std::size_t stride = 1 + (kind & 1) + ((kind >> 2) & 1);
  const std::size_t first = command + 1;
  if (first >= words || (vertices - 1) * stride >= words - first) {
    VS::Core::LogError(
        "render",
        "frame warp: polygon coordinates exceed the declared packet length");
    std::abort();
  }
  for (unsigned vertex = 0; vertex < vertices; ++vertex) {
    const std::size_t index = first + std::size_t{vertex} * stride;
    packet.SetWord(index,
                   PositionWord(warp.Warp(Position(packet.Word(index)))));
  }
}
}  // namespace VS::Render

using VS::Legacy::GpuPointer;
using VS::Legacy::kGpuLinkEnd;

namespace VS::Render::comparison {
namespace {
constexpr std::size_t kLastSceneBucket = 2046;
constexpr unsigned kLinkMask = 0xFFFFFF;
constexpr unsigned kTagLengthShift = 24;

[[noreturn]] void InvalidLiveWarp(const char* reason) {
  VS::Core::LogError("render", "frame warp: {}", reason);
  std::abort();
}

std::uint32_t* FrameOrderingTable() {
  auto* base = static_cast<std::uint32_t*>(packetScratch.ordering_table);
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
  items_.ForEachItemBefore(link, walked_, [this](DrawPolygon& polygon) {
    WarpPolygon(item_warp_, polygon);
  });
}
}  // namespace

void WarpFieldScene(const ScreenPointWarp& warp) {
  LiveScenePackets packets(warp);
  while (packets.Advance()) WarpPacketPolygon(warp, packets);
}
}  // namespace VS::Render::comparison
