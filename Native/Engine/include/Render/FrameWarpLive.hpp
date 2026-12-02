#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>

#include "Render/DrawList.hpp"
#include "Render/FrameWarp.hpp"

// The packets of the frame being built, for a warp pass
// (FrameWarpLive.cpp).
namespace VS::Render {
// Walks the frame's scene ordering table from its last scene bucket, checking
// for a cyclic list with a second cursor that advances two links per step.
// The frame's typed draw items (DrawList.hpp) are moved through `item_warp`
// as the walk follows the link their slot entry held, where their equivalent
// packets would have been visited. Items at slot 0 are anchored at the table
// base, which the walk never passes, so they stay unwarped like the packets
// linked there. Aborts with a diagnostic when the frame has no ordering
// table, a link has no registered packet or the list is cyclic.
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
}  // namespace VS::Render
