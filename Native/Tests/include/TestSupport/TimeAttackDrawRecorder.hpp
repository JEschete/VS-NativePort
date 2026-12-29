#pragma once
// Recording host, live frame fixture and replay shared by the MENUF.PRG
// time-attack drawing tests (TimeAttackHeadingTests.cpp,
// TimeAttackRatingTests.cpp).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawing.hpp"
#include "Menu/Results/ResultsDrawingLive.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttackHeading.hpp"
#include "Menu/Results/TimeAttackRating.hpp"
#include "Render/Display.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/Images.hpp"
#include "Render/Render.hpp"
#include "Render/TextureRegionDrawLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/CompactFontFixture.hpp"

namespace VS::test_support::time_attack {
namespace results = VS::Menu::Results;

enum class Kind : std::uint8_t { kFlash, kFade, kFadeClut, kTime, kWipe };

struct Call {
  Kind kind = Kind::kFlash;
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::size_t index = 0;
  std::int32_t brightness = 0;
  std::int32_t clut = 0;
  std::int32_t time = 0;
  bool record = false;
  std::int32_t edge = 0;
  results::TimeAttackColors colors{};

  [[nodiscard]] bool At(std::int32_t at_x, std::int32_t at_y,
                        std::size_t at_index) const {
    return x == at_x && y == at_y && index == at_index;
  }
};

// Records every time-attack draw in order.
class RecordHost final : public results::TimeAttackResultsDrawHost {
 public:
  std::vector<Call> calls;

  void DrawFlashFade(results::ResultsPoint origin, std::size_t texture_index,
                     const results::TimeAttackColors& colors) override {
    calls.push_back({.kind = Kind::kFlash,
                     .x = origin.x,
                     .y = origin.y,
                     .index = texture_index,
                     .colors = colors});
  }
  void DrawFade(results::ResultsPoint origin, std::size_t texture_index,
                std::int32_t brightness) override {
    calls.push_back({.kind = Kind::kFade,
                     .x = origin.x,
                     .y = origin.y,
                     .index = texture_index,
                     .brightness = brightness});
  }
  void DrawFadeClut(results::ResultsPoint origin, std::size_t texture_index,
                    std::int32_t brightness, std::int32_t clut) override {
    calls.push_back({.kind = Kind::kFadeClut,
                     .x = origin.x,
                     .y = origin.y,
                     .index = texture_index,
                     .brightness = brightness,
                     .clut = clut});
  }
  void DrawTime(results::ResultsPoint origin, std::int32_t timer,
                std::int32_t time) override {
    DrawRankedTime(origin, timer, time, false);
  }
  void DrawWipe(results::ResultsPoint origin, std::size_t texture_index,
                const results::TimeAttackColors& colors,
                std::int32_t wipe_edge_x) override {
    calls.push_back({.kind = Kind::kWipe,
                     .x = origin.x,
                     .y = origin.y,
                     .index = texture_index,
                     .edge = wipe_edge_x,
                     .colors = colors});
  }
  void DrawRankedTime(results::ResultsPoint origin, std::int32_t timer,
                      std::int32_t time, bool is_new_record) override {
    calls.push_back({.kind = Kind::kTime,
                     .x = origin.x,
                     .y = origin.y,
                     .brightness = timer,
                     .time = time,
                     .record = is_new_record});
  }
};

inline constexpr std::size_t kLiveWordBytes = sizeof(std::uint32_t);
inline constexpr std::size_t kLivePrimitiveWords = 0x20000 / kLiveWordBytes;
inline constexpr std::size_t kLiveOrderingWords = 0x2088 / kLiveWordBytes;
inline constexpr std::size_t kLiveSceneHead = 16;
inline constexpr std::size_t kLiveOverlayHead = 2;
inline constexpr std::uint32_t kLiveEnd = 0xFFFFFF;

inline results::ResultsArtwork Artwork() {
  Content::NativeImage image;
  image.width = image.height = 256;
  image.depth = Content::ImageDepth::kIndexed4;
  image.indices.assign(std::size_t{256} * 256, 2);
  image.palettes.assign(10, std::vector<std::uint16_t>(16, 0x801F));
  results::ResultsArtwork art;
  if (auto result = art.Bind(std::array{image, image, image}, 160); !result) {
    throw std::runtime_error(result.error());
  }
  return art;
}

struct LiveTimeAttackFixture {
  std::optional<hud_rendering_fixture::InterfaceScene> scene;
  CompactFontFixture font;
  results::ResultsArtwork art = Artwork();
  Render::ScopedRegionImages images{art};
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  VS::Render::PacketScratch saved_packets = VS::Render::packetScratch;
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  std::uint8_t saved_course = VS::State::stateFlags.time_attack_boss;
  VS::State::ScoreData saved_scores = VS::State::scoreData;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(kLivePrimitiveWords, 0);
  std::vector<std::uint32_t> ordering =
      std::vector<std::uint32_t>(kLiveOrderingWords, kLiveEnd);

  LiveTimeAttackFixture() {
    if (!Render::LiveFieldText()) scene.emplace();
    Reset();
  }
  ~LiveTimeAttackFixture() {
    static_cast<void>(Render::GameFrameDrawList().Abandon());
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::packetScratch = saved_packets;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_ordering;
    VS::Render::frameBuf = saved_framebuffer;
    VS::State::stateFlags.time_attack_boss = saved_course;
    VS::State::scoreData = saved_scores;
  }
  LiveTimeAttackFixture(const LiveTimeAttackFixture&) = delete;
  LiveTimeAttackFixture& operator=(const LiveTimeAttackFixture&) = delete;
  LiveTimeAttackFixture(LiveTimeAttackFixture&&) = delete;
  LiveTimeAttackFixture& operator=(LiveTimeAttackFixture&&) = delete;

  void Reset(std::size_t origin = kLiveSceneHead) {
    std::ranges::fill(storage, 0);
    std::ranges::fill(ordering, kLiveEnd);
    VS::Render::frameBuf = 0;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::FrameScratchpad() = {};
    VS::Render::packetScratch.primitive_cursor = storage.data();
    VS::Render::packetScratch.ordering_table = ordering.data() + origin;
    VS::Render::packetScratch.overlay_ordering_table =
        ordering.data() + kLiveOverlayHead;
    auto& list = Render::GameFrameDrawList();
    if (list.IsOpen()) static_cast<void>(list.Abandon());
    if (!list.OpenField(origin, ordering.size())) {
      throw std::runtime_error("Results field unavailable");
    }
  }
  [[nodiscard]] auto Frame() const { return render_tests::ListedItems(); }
  [[nodiscard]] bool Empty() const { return Render::FieldDrawCount() == 0; }
};

inline std::array<VS::Core::Math::CVECTOR, 2> Cvectors(
    const results::TimeAttackColors& colors) {
  return {{{colors[0].r, colors[0].g, colors[0].b, colors[0].step},
           {colors[1].r, colors[1].g, colors[1].b, colors[1].step}}};
}

// Draws a host's recorded calls with the shared live atlas draws.
inline void Replay(const RecordHost& host) {
  for (const auto& call : host.calls) {
    const auto index = static_cast<int>(call.index);
    switch (call.kind) {
      case Kind::kFlash:
        VS::Render::DrawLiveTextureFlashFade(results::kDisMap, call.x, call.y,
                                             index, Cvectors(call.colors));
        break;
      case Kind::kFade:
        results::LiveDrawFadingTexture(call.x, call.y, index, call.brightness);
        break;
      case Kind::kFadeClut:
        results::LiveDrawFadingTextureClut(call.x, call.y, index,
                                           call.brightness, call.clut);
        break;
      case Kind::kTime:
        results::LiveDrawTime(call.x, call.y, call.brightness, call.time,
                              call.record ? 1 : 0);
        break;
      case Kind::kWipe:
        VS::Render::DrawLiveTextureWipe(results::kDisMap, call.x, call.y, index,
                                        Cvectors(call.colors), call.edge);
        break;
    }
  }
}
}  // namespace VS::test_support::time_attack
