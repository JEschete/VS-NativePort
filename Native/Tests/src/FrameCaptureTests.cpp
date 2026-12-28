#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Render/DisplayControl.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/UiPackets.hpp"
#include "TestSupport/FrameCaptureReference.hpp"

namespace {
using VS::Render::CaptureBlend;
using VS::Render::CaptureComposite;
using VS::Render::FrameCapturePass;
using VS::Render::ScreenRect;
using Packet = std::vector<std::uint32_t>;

constexpr std::uint32_t kLinkMask = 0xFFFFFF;
constexpr std::uint32_t kChainEnd = 0xFFFFFF;

// Links packets as a GPU chain; packet `i` has handle `base` + `i`. With
// `drop` set it refuses every packet.
class ChainQueue final : public VS::Render::PacketQueue {
 public:
  explicit ChainQueue(std::uint32_t base, bool drop = false)
      : base_(base), drop_(drop) {}

  [[nodiscard]] std::uint32_t ChainLink() const override { return head_; }
  bool Emit(std::span<const std::uint32_t> packet) override {
    if (drop_) return false;
    packets_.emplace_back(packet.begin(), packet.end());
    head_ = base_ + static_cast<std::uint32_t>(packets_.size() - 1);
    return true;
  }

  [[nodiscard]] std::size_t Size() const { return packets_.size(); }
  [[nodiscard]] std::uint32_t Handle(std::size_t index) const {
    return base_ + static_cast<std::uint32_t>(index);
  }

  // The packets as the GPU walks the chain from its head.
  [[nodiscard]] std::vector<Packet> DrawOrder() const {
    std::vector<Packet> order;
    std::uint32_t link = head_;
    while (link != kChainEnd && order.size() <= packets_.size()) {
      const Packet& packet = packets_.at(link - base_);
      order.push_back(packet);
      link = packet.front() & kLinkMask;
    }
    return order;
  }

 private:
  std::uint32_t head_ = kChainEnd;
  std::uint32_t base_;
  bool drop_;
  std::vector<Packet> packets_;
};

class ChainTarget final : public VS::Render::FrameCaptureTarget {
 public:
  ChainTarget(ChainQueue& capture, ChainQueue& scene, ScreenRect frame)
      : capture_(capture), scene_(scene), frame_(frame) {}

  VS::Render::PacketQueue& CaptureStart() override { return capture_; }
  VS::Render::PacketQueue& SceneEnd() override { return scene_; }
  [[nodiscard]] ScreenRect FrameArea() const override { return frame_; }

 private:
  ChainQueue& capture_;
  ChainQueue& scene_;
  ScreenRect frame_;
};

constexpr ScreenRect kCaptureArea{704, 256, 320, 224};
constexpr ScreenRect kFrame{320, 0, 320, 224};

constexpr std::array<CaptureComposite, 2> kComposites{{
    {.destination = {16, 8, 32, 24},
     .source_x = 64,
     .source_y = 32,
     .brightness = 0x80,
     .semi_transparent = true,
     .blend = CaptureBlend::kAdd},
    {.destination = {48, 8, 16, 24},
     .source_x = 0,
     .source_y = 0,
     .brightness = 0x60,
     .semi_transparent = false,
     .blend = CaptureBlend::kSubtract},
}};

std::uint32_t Tag(std::uint32_t link, std::size_t words) {
  return (link & kLinkMask) | (static_cast<std::uint32_t>(words - 1) << 24);
}
}  // namespace

TEST_CASE("A frame capture restores the frame then draws composites in order",
          "[render][frame-capture]") {
  ChainQueue capture(0x1000);
  ChainQueue scene(0x2000);
  ChainTarget target(capture, scene, kFrame);
  CHECK(VS::Render::SubmitFrameCapture({kCaptureArea, kComposites}, target));

  REQUIRE(capture.Size() == 1);
  CHECK(capture.DrawOrder().front() ==
        Packet{Tag(kChainEnd, 8), 0xE30402C0, 0xE4077FFF, 0xE50802C0,
               0x60000000, 0, 0x00E00140, 0xE6000001});

  REQUIRE(scene.Size() == 3);
  const std::vector<Packet> order = scene.DrawOrder();
  REQUIRE(order.size() == 3);
  CHECK(order[0] == Packet{Tag(scene.Handle(1), 5), 0xE3000140, 0xE4037E7F,
                           0xE5000140, 0xE6000000});
  // Source (768, 288): page column 12 of row 1, texel (0, 0x20).
  CHECK(order[1] == Packet{Tag(scene.Handle(0), 6), 0xE100033C, 0x66808080,
                           0x00080010, 0x2000, 0x00180020});
  // Source (704, 256): page column 11 of row 1, texel (0, 0).
  CHECK(order[2] == Packet{Tag(kChainEnd, 6), 0xE100035B, 0x64606060,
                           0x00080030, 0, 0x00180010});
}

TEST_CASE("A frame capture can share one chain for capture and scene end",
          "[render][frame-capture]") {
  ChainQueue chain(0x3000);
  ChainTarget target(chain, chain, {0, 0, 320, 224});
  CHECK(VS::Render::SubmitFrameCapture({kCaptureArea, kComposites}, target));

  const std::vector<Packet> order = chain.DrawOrder();
  REQUIRE(order.size() == 4);
  CHECK(order[0] == Packet{Tag(chain.Handle(2), 5), 0xE3000000, 0xE4037D3F,
                           0xE5000000, 0xE6000000});
  CHECK(order[1].at(1) == 0xE30402C0);
  CHECK(order[2].at(1) == 0xE100033C);
  CHECK(order[3].at(1) == 0xE100035B);
}

TEST_CASE("A frame capture reports a dropped capture and queues the scene end",
          "[render][frame-capture]") {
  ChainQueue capture(0x1000, true);
  ChainQueue scene(0x2000);
  ChainTarget target(capture, scene, kFrame);
  CHECK_FALSE(
      VS::Render::SubmitFrameCapture({kCaptureArea, kComposites}, target));
  CHECK(capture.Size() == 0);
  CHECK(scene.Size() == 3);
}

TEST_CASE("A frame capture reports a dropped scene end and queues the capture",
          "[render][frame-capture]") {
  ChainQueue capture(0x1000);
  ChainQueue scene(0x2000, true);
  ChainTarget target(capture, scene, kFrame);
  CHECK_FALSE(
      VS::Render::SubmitFrameCapture({kCaptureArea, kComposites}, target));
  CHECK(capture.Size() == 1);
  CHECK(scene.Size() == 0);
}

TEST_CASE("A frame capture with no composites only restores the frame",
          "[render][frame-capture]") {
  ChainQueue capture(0x1000);
  ChainQueue scene(0x2000);
  ChainTarget target(capture, scene, kFrame);
  CHECK(VS::Render::SubmitFrameCapture({kCaptureArea, {}}, target));
  CHECK(capture.Size() == 1);
  REQUIRE(scene.Size() == 1);
  CHECK(scene.DrawOrder().front().at(1) == 0xE3000140);
}
