#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>

#include "Render/DisplayControl.hpp"
#include "Render/DrawPolygon.hpp"

// Screen-space warp post-processing: every polygon corner queued for a frame
// is moved through a caller's point mapping before the frame is drawn. The
// packet decoding and the frame walk stay here, so a warp effect supplies only
// the mapping and reaches no packet word or ordering table (FrameWarpLive.hpp
// walks the frame being built).
namespace VS::Render {
class ScreenPointWarp {
 public:
  ScreenPointWarp() = default;
  ScreenPointWarp(const ScreenPointWarp&) = delete;
  ScreenPointWarp& operator=(const ScreenPointWarp&) = delete;
  ScreenPointWarp(ScreenPointWarp&&) = delete;
  ScreenPointWarp& operator=(ScreenPointWarp&&) = delete;
  virtual ~ScreenPointWarp() = default;

  [[nodiscard]] virtual ScreenVertex Warp(ScreenVertex point) const = 0;
};

// Moves every corner of the polygon; nothing for an invalid corner count.
void WarpPolygon(const ScreenPointWarp& warp, DrawPolygon& polygon);

// A frame's primitive packets in drawing order. Words are a packet's payload
// after its ordering tag.
class PrimitivePacketCursor {
 public:
  PrimitivePacketCursor() = default;
  PrimitivePacketCursor(const PrimitivePacketCursor&) = delete;
  PrimitivePacketCursor& operator=(const PrimitivePacketCursor&) = delete;
  PrimitivePacketCursor(PrimitivePacketCursor&&) = delete;
  PrimitivePacketCursor& operator=(PrimitivePacketCursor&&) = delete;
  virtual ~PrimitivePacketCursor() = default;

  // Moves to the next packet (the first on the first call); false at the end.
  [[nodiscard]] virtual bool Advance() = 0;
  [[nodiscard]] virtual std::size_t WordCount() const = 0;
  [[nodiscard]] virtual std::uint32_t Word(std::size_t index) const = 0;
  virtual void SetWord(std::size_t index, std::uint32_t value) = 0;
};

// Moves the position words of the packet's first draw command (commands
// 0x20-0xDF; others such as draw-mode settings are skipped) when it is a
// polygon; a line, rectangle or copy is left alone. Aborts with a diagnostic
// when the polygon's positions run past the packet.
void WarpPacketPolygon(const ScreenPointWarp& warp,
                       PrimitivePacketCursor& packet);
}  // namespace VS::Render
