#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/NativeImage.hpp"
#include "Ending/ClearResultsCore.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Ending/EndingScene.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/PageSpace.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"
#include "TestSupport/NativeGpu.hpp"
#include "TestSupport/StaffRollImages.hpp"

namespace {
namespace ending = VS::Ending;
namespace render = VS::Render;
using Recorder = VS::test_support::EndingDisplayRecorder<ending::DisplayHost>;
constexpr std::size_t kWidth = 320;
constexpr std::size_t kHeight = 224;
constexpr std::uint32_t kBlack = 0xFF000000;
constexpr int kDepth = 0x7FE;

void Open(ending::EndingScene& scene) {
  scene.Configure({.width = kWidth,
                   .viewport_height = kHeight,
                   .screen = {0, 8, 256, 224}});
  scene.Environment(0, ending::Credits::ConfigureDrawEnvironment());
  scene.Environment(1, ending::Credits::ConfigureDrawEnvironment());
  scene.SetVisible(true);
  scene.Show(0);
  scene.Begin(0);
}

render::NativePixels Shown(render::NativeRenderer& gpu) {
  const auto shown = gpu.Presentation();
  if (!shown || !shown->enabled) FAIL("ending target not visible");
  auto pixels = gpu.Readback(shown->target);
  if (!pixels) FAIL(pixels.error());
  return std::move(*pixels);
}

void BindRank(ending::EndingScene& scene) {
  VS::Content::NativeImage image;
  image.depth = VS::Content::ImageDepth::kDirect16;
  image.width = kWidth;
  image.height = kHeight;
  for (std::size_t y = 0; y < kHeight; ++y) {
    for (std::size_t x = 0; x < kWidth; ++x) {
      image.texels.push_back(static_cast<std::uint16_t>(31 - x / 64));
    }
  }
  scene.Bind({ending::ImageRole::kRank, "test.rank"}, image);
}

void CheckRankStrip(const render::NativePixels& frame, int brightness) {
  REQUIRE(frame.size == render::NativeExtent{kWidth, 240});
  for (std::size_t x = 0; x < kWidth; ++x) {
    const auto red = static_cast<std::uint32_t>(31 - x / 64) *
                     static_cast<std::uint32_t>(brightness) / 128;
    const auto pixel = kBlack | (red << 3) | (red >> 2);
    for (const std::size_t y : {16, 17, 63, 127, 128, 191, 230, 231}) {
      CHECK(frame.rgba.at(y * kWidth + x) == pixel);
    }
    CHECK(frame.rgba.at(15 * kWidth + x) == kBlack);
    CHECK(frame.rgba.at(232 * kWidth + x) == kBlack);
  }
}
}  // namespace

TEST_CASE("Clear results retain five strips in the native penultimate bucket",
          "[ending][render][ending-results][ending-scene][gpu]") {
  const int fade = GENERATE(1, 32, 64, 100);
  VS::test_support::GpuFixture fixture;
  ending::EndingScene scene(fixture.renderer);
  Open(scene);
  BindRank(scene);
  Recorder recorder;
  ending::DrawRankBackground(fade, recorder);
  REQUIRE(recorder.textured_quads.size() == 5);
  for (const auto& strip : recorder.textured_quads) {
    CHECK(strip.ordering_slot == kDepth);
    CHECK(strip.brightness == std::clamp(fade, 0, 64) * 2);
    scene.Submit(strip);
  }
  scene.Show(1);
  scene.Finish(ending::Credits::kFrameOrderingSlot);
  CHECK(Shown(fixture.renderer).rgba.at(16 * kWidth) == kBlack);
  scene.Show(0);
  CheckRankStrip(Shown(fixture.renderer), std::clamp(fade, 0, 64) * 2);
}

TEST_CASE(
    "Invisible clear-results backgrounds leave the native frame untouched",
    "[ending][render][ending-results]") {
  const int fade = GENERATE(-1, 0);
  Recorder host;
  ending::DrawRankBackground(fade, host);
  CHECK(host.textured_quads.empty());
  CHECK(host.loaded_areas.empty());
}

TEST_CASE("Ending GPU depth and reverse ties survive handoff and cancellation",
          "[ending-scene][gpu]") {
  VS::test_support::GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto pages = render::GamePages().Pixels();
  const std::vector<std::uint16_t> original(pages.begin(), pages.end());
  for (int run = 0; run < 2; ++run) {
    ending::EndingScene scene(gpu);
    Open(scene);
    scene.Submit(ending::TileDraw{
        .ordering_slot = 2, .width = 1, .height = 1, .brightness = 64});
    scene.Submit(ending::TileDraw{
        .ordering_slot = 2, .width = 2, .height = 1, .brightness = 128});
    scene.Submit(ending::TileDraw{
        .ordering_slot = 4, .width = 2, .height = 1, .brightness = 255});
    scene.Show(1);
    scene.Finish(ending::Credits::kFrameOrderingSlot);
    scene.Show(0);
    const auto frame = Shown(gpu);
    CHECK(frame.rgba.at(8 * kWidth) == 0xFF424242U);
    CHECK(frame.rgba.at(8 * kWidth + 1) == 0xFF848484U);
    scene.Begin(0);
  }
  CHECK_FALSE(gpu.Presentation());
  CHECK(gpu.Resources().targets == 0);
  CHECK(gpu.Resources().materials == 0);
  CHECK(std::ranges::equal(original, render::GamePages().Pixels()));
}

TEST_CASE("Ending illustration replacement keeps previously submitted pixels",
          "[ending-scene][gpu]") {
  VS::test_support::GpuFixture fixture;
  auto& gpu = fixture.renderer;
  {
    ending::EndingScene scene(gpu);
    Open(scene);
    const auto draw = [&](std::size_t index, std::int16_t x,
                          std::uint16_t color) {
      const auto* art = VS::Content::EndingIllustration(index);
      if (!art || !art->origin.clut) FAIL("missing illustration binding");
      scene.Bind({ending::ImageRole::kStaffRoll, art->id},
                 VS::test_support::BlankStaffRollImage(*art, 1, color));
      scene.Submit(ending::SpriteDraw{
          .ordering_slot = 4,
          .position = {x, 0},
          .width = 1,
          .height = 1,
          .palette = ending::PaletteBits(0, art->origin.clut->y),
          .brightness = 128});
      scene.Select(
          {4, ending::TexturePageBits(ending::TextureDepth::k8Bit,
                                      ending::BlendMode::kSubtract, 0, 256)});
    };
    draw(0, 0, 0x001F);
    draw(VS::Content::kEndingEmbeddedIllustrationCount, 1, 0x03E0);
    scene.Show(1);
    scene.Finish(ending::Credits::kFrameOrderingSlot);
    scene.Show(0);
    const auto shown = Shown(gpu);
    CHECK(shown.rgba.at(8 * kWidth) == 0xFF0000FFU);
    CHECK(shown.rgba.at(8 * kWidth + 1) == 0xFF00FF00U);
  }
  CHECK(gpu.Resources().textures == 0);
}
