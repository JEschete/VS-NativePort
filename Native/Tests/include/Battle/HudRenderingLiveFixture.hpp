#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <stdexcept>
#include <vector>

#include "Battle/Hud.hpp"
#include "Battle/HudRendering.hpp"
#include "Content/SystemImages.hpp"
#include "Render/Display.hpp"
#include "Render/FieldText.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/UiPrimitives.hpp"

namespace hud_rendering_fixture {
inline constexpr std::size_t kHudWordBytes = sizeof(std::uint32_t);
inline constexpr std::size_t kHudOrderingWords = 0x2088 / kHudWordBytes;
inline constexpr std::size_t kHudPrimitiveWords = 0x20000 / kHudWordBytes;
inline constexpr std::size_t kHudSceneHead = 18;
inline constexpr std::size_t kHudOverlayHead = 2;
inline constexpr std::uint32_t kEndLink = 0xFFFFFF;

inline VS::Content::BattleImages Artwork() {
  using enum VS::Content::SystemImage;
  VS::Content::BattleImages images;
  for (auto role : {kHud, kMenu, kPrimaryFont, kSecondaryFont, kDebugFont}) {
    auto& image = images.images.at(static_cast<std::size_t>(role));
    image.depth = VS::Content::ImageDepth::kIndexed4;
    image.width = 256;
    image.height = role == kHud ? 224 : 240;
    image.indices.assign(std::size_t{256} * image.height, role == kHud ? 1 : 2);
    image.palettes.assign(role == kHud || role == kMenu ? 1 : 16,
                          std::vector<std::uint16_t>(16, 0x8000));
  }
  return images;
}

struct InterfaceScene {
  VS::Render::NativeRenderer renderer;
  VS::Render::FieldText field;
  explicit InterfaceScene(VS::Render::NativeRenderer* gpu = nullptr)
      : field(gpu ? *gpu : renderer) {
    field.BindInterface(Artwork());
  }
  ~InterfaceScene() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
  }

  void Open(std::span<std::uint32_t> ordering,
            std::size_t origin = kHudSceneHead) {
    auto& list = VS::Render::GameFrameDrawList();
    if (list.IsOpen()) static_cast<void>(list.Abandon());
    if (!list.OpenField(origin, ordering.size())) {
      throw std::runtime_error("HUD fixture needs a field scene");
    }
  }
};

class LiveFrame {
 public:
  InterfaceScene scene;
  std::array<std::uint32_t, kHudOrderingWords> ordering{};
  std::array<std::uint32_t, kHudPrimitiveWords> primitives{};

  explicit LiveFrame(VS::Render::NativeRenderer* gpu = nullptr)
      : scene(gpu),
        saved_scratch_(VS::Render::FrameScratchpad()),
        saved_frame_(VS::Render::frameBuf),
        saved_ordering_(VS::Render::legacyOrderingTables[0]),
        saved_primitives_(VS::Render::legacyPrimitiveBuffers[0]),
        saved_slide_(VS::Battle::hudSlideOffset) {
    if (gpu) {
      const auto fonts = Artwork();
      scene.field.BindFont(fonts.Get(VS::Content::SystemImage::kPrimaryFont),
                           fonts.Get(VS::Content::SystemImage::kSecondaryFont));
    }
    CaptureLayout();
    ordering.fill(kEndLink);
    scene.Open(ordering);
    VS::Render::frameBuf = 0;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data();
    VS::Render::packetScratch.primitive_cursor = primitives.data();
    VS::Render::packetScratch.ordering_table = ordering.data() + kHudSceneHead;
    VS::Render::packetScratch.overlay_ordering_table =
        ordering.data() + kHudOverlayHead;
    VS::Battle::hudSlideOffset = 0;
    SeedLayout();
  }
  ~LiveFrame() {
    RestoreLayout();
    VS::Battle::hudSlideOffset = saved_slide_;
    VS::Render::FrameScratchpad() = saved_scratch_;
    VS::Render::frameBuf = saved_frame_;
    VS::Render::legacyOrderingTables[0] = saved_ordering_;
    VS::Render::legacyPrimitiveBuffers[0] = saved_primitives_;
  }
  LiveFrame(const LiveFrame&) = delete;
  LiveFrame& operator=(const LiveFrame&) = delete;
  LiveFrame(LiveFrame&&) = delete;
  LiveFrame& operator=(LiveFrame&&) = delete;

  [[nodiscard]] std::size_t UsedWords() const {
    return static_cast<std::uint32_t*>(
               VS::Render::packetScratch.primitive_cursor) -
           primitives.data();
  }
  void Disconnect() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    VS::Render::packetScratch.ordering_table = nullptr;
    VS::Render::packetScratch.overlay_ordering_table = nullptr;
  }
  void FillBuffer() {
    VS::Render::packetScratch.primitive_cursor =
        primitives.data() + primitives.size();
  }

 private:
  VS::Render::FrameScratch saved_scratch_;
  int saved_frame_;
  void* saved_ordering_;
  void* saved_primitives_;
  int saved_slide_;
  std::array<int, VS::Battle::kHudGaugeCount> positions_{}, labels_{},
      palette_{};
  std::array<char, VS::Battle::kHudGaugeCount> widths_{}, textures_{};
  std::array<std::uint16_t, VS::Battle::kHudStatusIconCount> icons_{};

  static void SeedLayout() {
    auto positions = std::span(VS::Battle::hudGaugePositions);
    auto labels = std::span(VS::Battle::hudGaugeLabelPositions);
    auto widths = std::span(VS::Battle::hudGaugeLabelWidths);
    auto textures = std::span(VS::Battle::hudGaugeLabelTexU);
    auto palette = std::span(VS::Render::kStatGaugeColors);
    for (std::size_t index = 0; index < VS::Battle::kHudGaugeCount; ++index) {
      positions[index] = 0x0012000A;
      labels[index] = 0x000A000A;
      widths[index] = static_cast<char>(0xFE);
      textures[index] = static_cast<char>(0xE1);
      palette[index] = 0x00123456;
    }
    std::ranges::fill(VS::Battle::statusIconTexOffsets, std::uint16_t{0x1080});
  }

  void CaptureLayout() {
    std::ranges::copy(VS::Battle::hudGaugePositions, positions_.begin());
    std::ranges::copy(VS::Battle::hudGaugeLabelPositions, labels_.begin());
    std::ranges::copy(VS::Render::kStatGaugeColors, palette_.begin());
    std::ranges::copy(VS::Battle::hudGaugeLabelWidths, widths_.begin());
    std::ranges::copy(std::span(VS::Battle::hudGaugeLabelTexU)
                          .first<VS::Battle::kHudGaugeCount>(),
                      textures_.begin());
    std::ranges::copy(VS::Battle::statusIconTexOffsets, icons_.begin());
  }
  void RestoreLayout() {
    std::ranges::copy(positions_, std::begin(VS::Battle::hudGaugePositions));
    std::ranges::copy(labels_, std::begin(VS::Battle::hudGaugeLabelPositions));
    std::ranges::copy(palette_, std::begin(VS::Render::kStatGaugeColors));
    std::ranges::copy(widths_, std::begin(VS::Battle::hudGaugeLabelWidths));
    std::ranges::copy(textures_, std::begin(VS::Battle::hudGaugeLabelTexU));
    std::ranges::copy(icons_, std::begin(VS::Battle::statusIconTexOffsets));
  }
};
}  // namespace hud_rendering_fixture
