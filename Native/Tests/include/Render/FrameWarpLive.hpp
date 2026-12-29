#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>

#include "Render/FrameWarp.hpp"

// Original packet formats, used only for comparison.
namespace VS::Render {
class PrimitivePacketCursor {
 public:
  PrimitivePacketCursor() = default;
  PrimitivePacketCursor(const PrimitivePacketCursor&) = delete;
  PrimitivePacketCursor& operator=(const PrimitivePacketCursor&) = delete;
  PrimitivePacketCursor(PrimitivePacketCursor&&) = delete;
  PrimitivePacketCursor& operator=(PrimitivePacketCursor&&) = delete;
  virtual ~PrimitivePacketCursor() = default;

  [[nodiscard]] virtual bool Advance() = 0;
  [[nodiscard]] virtual std::size_t WordCount() const = 0;
  [[nodiscard]] virtual std::uint32_t Word(std::size_t index) const = 0;
  virtual void SetWord(std::size_t index, std::uint32_t value) = 0;
};

void WarpPacketPolygon(const ScreenPointWarp& warp,
                       PrimitivePacketCursor& packet);
namespace comparison {
void WarpFieldScene(const ScreenPointWarp& warp);
}
}  // namespace VS::Render
