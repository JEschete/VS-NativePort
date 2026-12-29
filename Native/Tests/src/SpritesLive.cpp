// Test-only reference for historical frame-buffer comparisons.
// Live binding for the sprite packets (Sprites.cpp): the current frame's
// primitive buffer and ordering chains.
#include "Render/SpritesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>

#include "Core/Diagnostics.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Legacy::GpuHandle;

namespace VS::Render {
namespace {
std::array<std::uint32_t, kSpritePacketWords> discardPacket{};
std::uint64_t droppedSprites = 0;

class LiveSpriteQueue final : public SpriteQueue {
 public:
  explicit LiveSpriteQueue(std::uint32_t* chain) : chain_(chain) {}

  [[nodiscard]] std::uint32_t ChainLink() const override {
    return chain_ != nullptr ? static_cast<std::uint32_t>(*chain_) : 0;
  }

  void Emit(const SpritePacket& packet) override {
    std::uint32_t* slot = chain_ != nullptr
                              ? ReserveLivePrimitiveWords(kSpritePacketWords)
                              : nullptr;
    if (slot == nullptr) {
      Drop();
      return;
    }
    std::ranges::copy(packet, slot);
    *chain_ = GpuHandle(slot);
    FrameScratchpad().primitive_cursor = slot + kSpritePacketWords;
    packet_ = slot;
  }

  [[nodiscard]] std::uint32_t* Packet() const { return packet_; }

 private:
  void Drop() {
    discardPacket.fill(0);
    packet_ = discardPacket.data();
    ++droppedSprites;
    // Logged at powers of two so a full buffer cannot flood the log.
    if (std::has_single_bit(droppedSprites)) {
      VS::Core::Errorf("render",
                       "sprite packet dropped: no room in the frame primitive "
                       "buffer or no chain (%" PRIu64 " dropped)",
                       droppedSprites);
    }
  }

  std::uint32_t* chain_;
  std::uint32_t* packet_ = nullptr;
};
}  // namespace

std::uint32_t* QueueLiveDefaultSprite(int wh, int xy) {
  LiveSpriteQueue queue(
      static_cast<std::uint32_t*>(FrameScratchpad().overlay_ordering_table));
  QueueDefaultSprite(queue, wh, xy);
  return queue.Packet();
}

std::uint32_t* QueueLiveSpriteWithTexturePage(int brightness_transparency,
                                              int xy, int wh,
                                              std::uint32_t* next_prim) {
  LiveSpriteQueue queue(next_prim);
  QueueSpriteWithTexturePage(queue, brightness_transparency, xy, wh);
  return queue.Packet();
}

std::uint32_t* QueueLiveSprite(int brightness_transparency, int xy, int wh,
                               std::uint32_t* next_prim) {
  LiveSpriteQueue queue(next_prim);
  QueueSprite(queue, brightness_transparency, xy, wh);
  return queue.Packet();
}

std::uint64_t DroppedLiveSpriteCount() { return droppedSprites; }
}  // namespace VS::Render
