#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "CombatLab/Canvas.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Core/FrameClock.hpp"
#include "Core/Sha256.hpp"
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Input/Pad.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/GameFiber.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/Device.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/FieldGeometry.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/FrameCaptureLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GameFont.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeScene.hpp"
#include "Render/NativeTextDraw.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/ScreenOverlay.hpp"
#include "Render/TextureInstance.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/NativeGpu.hpp"
#include "TestSupport/TitleArtFixture.hpp"
#include "Title/MenuScene.hpp"
#include "Title/TitleArt.hpp"
#include "Title/TitleLogos.hpp"
#include "Title/TitleMenuLive.hpp"

namespace {
namespace render = VS::Render;
namespace content = VS::Content;
namespace title = VS::Title;
namespace platform = VS::Platform;
using VS::test_support::Required;

using VS::test_support::GpuFixture;

struct PresentationProbe final : render::PresentationCommands {
  static constexpr auto kTarget =
      std::bit_cast<render::NativeTargetHandle>(std::uint64_t{1});
  std::vector<std::uint32_t> mapped;
  std::string calls;
  std::string_view failure;
  bool texture_available = true;
  VS::u32 vertical_inset = 0;

  ~PresentationProbe() override { SDL_ClearError(); }

  bool Step(const char* operation) {
    if (!calls.empty()) calls += ' ';
    calls += operation;
    return failure != operation ||
           SDL_SetError("injected %s failure", operation);
  }

  std::expected<void, std::string> PrepareImage(VS::i32, VS::i32,
                                                VS::u32 bytes) override {
    if (!Step("image")) return std::unexpected(SDL_GetError());
    mapped.resize(bytes / sizeof(VS::u32));
    return {};
  }

  std::expected<void, std::string> PrepareNative(
      render::NativeTargetHandle target, VS::u32 inset) override {
    vertical_inset = inset;
    if (target != kTarget) {
      return std::unexpected("missing target");
    }
    if (!Step("native")) return std::unexpected(SDL_GetError());
    return {};
  }

  void* MapUpload() override { return Step("map") ? mapped.data() : nullptr; }
  void UnmapUpload() override { Step("unmap"); }
  bool AcquireCommand() override { return Step("command"); }
  bool UploadImage() override { return Step("upload"); }
  bool AcquireSwapchain(bool& available) override {
    if (!Step("swapchain")) return false;
    available = texture_available;
    return true;
  }
  bool Blit(float) override { return Step("blit"); }
  bool Clear(const render::SwapchainClearColor&) override {
    return Step("clear");
  }
  bool Cancel() override {
    SDL_ClearError();  // The acquisition diagnostic must already be owned.
    return Step("cancel");
  }
  bool Submit() override { return Step("submit"); }
};

enum class FrameSource { kNative, kImage, kClear };

template <typename Show>
void CheckHostPresentation(PresentationProbe& probe, FrameSource source,
                           const Show& show) {
  const auto refuse = [&](std::string_view operation,
                          const std::string& calls) {
    probe.calls.clear();
    probe.failure = operation;
    CHECK_THROWS_WITH(show(),
                      Catch::Matchers::ContainsSubstring(
                          "injected " + std::string(operation) + " failure"));
    CHECK(probe.calls == calls);
  };
  const bool image = source == FrameSource::kImage;
  const std::string begin = image ? "image map unmap command"
                            : source == FrameSource::kNative ? "native command"
                                                             : "command";
  const auto acquire = begin + (image ? " upload swapchain" : " swapchain");
  const auto draw =
      acquire + (source == FrameSource::kClear ? " clear" : " blit");
  if (image) {
    refuse("image", "image");
    refuse("map", "image map");
    refuse("upload", begin + " upload cancel");
  } else if (source == FrameSource::kNative) {
    refuse("native", "native");
  }
  refuse("command", begin);
  refuse("swapchain", acquire + " cancel");
  refuse(source == FrameSource::kClear ? "clear" : "blit", draw + " submit");
  refuse("submit", draw + " submit");
  probe.texture_available = false;
  refuse("submit", acquire + " submit");

  probe.failure = {};
  probe.calls.clear();
  CHECK(show() == render::Presentation::kTemporarilyUnavailable);
  CHECK(probe.calls == acquire + " submit");
  probe.texture_available = true;
  probe.calls.clear();
  CHECK(show() == render::Presentation::kPresented);
  CHECK(probe.calls == draw + " submit");
}

std::array<render::NativeVertex, 4> Quad(float x, float y, float width,
                                         float height,
                                         render::NativeColor color = {128, 128,
                                                                      128}) {
  return {{{x, y, 0, 0, color},
           {x + width, y, width, 0, color},
           {x, y + height, 0, height, color},
           {x + width, y + height, width, height, color}}};
}

std::uint32_t Pixel(const render::NativePixels& image, std::size_t x,
                    std::size_t y) {
  return image.rgba.at(y * image.size.width + x);
}

void Paint(render::NativeRenderer& renderer, render::NativeTargetHandle target,
           render::NativeMaterialHandle material,
           std::span<const render::NativeVertex> vertices) {
  const auto begun = renderer.BeginFrame(target);
  if (!begun) FAIL(begun.error());
  const auto submitted = renderer.Submit(material, vertices);
  if (!submitted) FAIL(submitted.error());
  const auto ended = renderer.EndFrame();
  if (!ended) FAIL(ended.error());
}

content::NativeImage Pattern() {
  content::NativeImage image;
  image.depth = content::ImageDepth::kDirect16;
  image.width = image.height = 8;
  constexpr std::array<std::uint16_t, 8> kWords{0,      0x8000, 0x001F, 0x801F,
                                                0x03E0, 0x83E0, 0x7C00, 0xFFFF};
  for (int row = 0; row < 8; ++row) {
    image.texels.insert(image.texels.end(), kWords.begin(), kWords.end());
  }
  return image;
}

render::DrawPolygon ReferencePolygon(
    const std::shared_ptr<const render::TextureInstance>& texture,
    render::BlendMode blend, bool raw, bool gouraud) {
  render::DrawPolygon polygon;
  polygon.corner_count = 4;
  polygon.material = {
      .gouraud = gouraud,
      .textured = true,
      .semi_transparent = true,
      .raw_texture = raw,
      .native_texture = render::NativeTextureMaterial{texture, 0, blend}};
  polygon.corners = {{{3, 4, 128, 128, 128, 0, 0},
                      {11, 4, 200, 120, 180, 8, 0},
                      {3, 12, 80, 240, 128, 0, 8},
                      {11, 12, 180, 80, 220, 8, 8}}};
  return polygon;
}

std::array<render::NativeVertex, 4> NativeVertices(
    const render::DrawPolygon& polygon) {
  std::array<render::NativeVertex, 4> vertices{};
  for (std::size_t at = 0; at < vertices.size(); ++at) {
    const auto& corner = polygon.corners[at];
    vertices[at] = {static_cast<float>(corner.x),
                    static_cast<float>(corner.y),
                    static_cast<float>(corner.u),
                    static_cast<float>(corner.v),
                    {corner.red, corner.green, corner.blue}};
  }
  return vertices;
}

std::vector<std::uint32_t> VisibleReference(render::PageSpace& reference) {
  reference.DisplayState() = {
      .area = {0, 0, 32, 24}, .screen_height = 24, .enabled = true};
  std::vector<std::uint32_t> expected;
  int width = 0;
  int height = 0;
  REQUIRE(reference.Present(expected, width, height));
  expected.resize(std::size_t{32} * 24);
  return expected;
}

std::vector<std::uint32_t> ReferencePixels(const render::DrawPolygon& polygon,
                                           bool dither) {
  render::PageSpace reference;
  reference.Fill({0, 0, 32, 24}, 40, 56, 72);
  reference.SetDrawArea(0, 0, 31, 23);
  reference.SetDither(dither);
  REQUIRE(reference.Draw(polygon));
  return VisibleReference(reference);
}

struct LogoReference {
  render::PageSpace pages;

  explicit LogoReference(const title::TitleImageLoader& loader) {
    title::TitleArt art(loader);
    const auto upload = [&](title::Image image, render::ScreenRect area) {
      const auto words = Required(art.UploadWords(image, area));
      pages.Upload({area.x, area.y, area.width, area.height}, words.data());
    };
    upload(title::Image::kPublisherPalette, {320, 64, 16, 1});
    upload(title::Image::kPublisherPixels, {320, 0, 64, 48});
    upload(title::Image::kDeveloperLogo, {0, 240, 32, 14});
  }

  std::vector<std::uint32_t> Draw(title::Logo logo, std::uint8_t brightness) {
    pages.Fill({0, 0, 320, 240}, 0, 0, 0);
    pages.SetDrawArea(0, 0, 319, 239);
    const auto packet =
        VS::test_support::CompatibilityLogoSprite(logo, brightness);
    const auto words = render::BuildImmediateSpritePacket(packet);
    if (!words) throw std::logic_error("invalid comparison sprite");
    auto commands = std::span(*words).subspan(1);
    while (!commands.empty()) {
      const auto consumed = pages.Execute(commands);
      if (consumed == 0) {
        throw std::logic_error("comparison packet made no progress");
      }
      commands = commands.subspan(consumed);
    }
    pages.DisplayState() = {.area = {0, 0, 320, 240},
                            .screen_y = 8,
                            .screen_height = 224,
                            .enabled = true};
    std::vector<std::uint32_t> result;
    int width = 0;
    int height = 0;
    if (!pages.Present(result, width, height)) {
      throw std::logic_error("comparison did not present");
    }
    return result;
  }
};

void RequireSuccess(const std::expected<void, std::string>& result) {
  if (!result) FAIL(result.error());
}

constexpr platform::EnhancementFeature kNativeResizeProbe{
    .id = "native-resize-probe",
    .issue = 604,
    .category = platform::EnhancementCategory::kFixture,
    .availability = platform::EnhancementAvailability::kPreparation,
};

void AttachResize(platform::EnhancementSettings& settings,
                  render::NativeRenderer& renderer,
                  render::NativeTargetHandle& target) {
  RequireSuccess(settings.Attach(
      kNativeResizeProbe.id, {"off", "on", "broken"},
      [&renderer, &target](std::string_view, std::string_view to) {
        const std::uint32_t side = to == "off" ? 8 : (to == "on" ? 16 : 0);
        return renderer.Reconfigure(target, {{side, side}, {8, 8}});
      }));
}

void RunLiveLogos() {
  title::ShowPublisherAndDeveloper(title::LiveTitleHost());
}

void CheckReleased(const render::NativeRenderer& renderer) {
  const auto resources = renderer.Resources();
  CHECK(resources.targets == 0);
  CHECK(resources.textures == 0);
  CHECK(resources.materials == 0);
  CHECK_FALSE(renderer.Presentation());
}
}  // namespace

TEST_CASE(
    "Desktop fails presentation errors and resumes after a missing texture",
    "[native-renderer][presentation]") {
  const auto source =
      GENERATE(FrameSource::kNative, FrameSource::kImage, FrameSource::kClear);
  PresentationProbe probe;
  render::Device device(probe);
  render::PresentedFrame frame{
      .pixels = {1}, .width = 1, .height = 1, .native = std::nullopt};
  if (source != FrameSource::kImage) {
    frame.native = PresentationProbe::kTarget;
  }
  CheckHostPresentation(probe, source, [&] {
    return frame.Present(device, source != FrameSource::kClear);
  });
  if (source == FrameSource::kImage) CHECK(probe.mapped == frame.pixels);
}

TEST_CASE(
    "Every Combat Lab view rejects failed presentation and recovers from a "
    "skip",
    "[native-renderer][presentation][combat-lab]") {
  using VS::combat_lab::Canvas;
  using VS::combat_lab::LabPresentation;
  using VS::combat_lab::LabView;
  const auto view =
      GENERATE(LabView::kLoading, LabView::kEditor, LabView::kHelp,
               LabView::kInspector, LabView::kNative, LabView::kClear);
  const render::NativePresentation native{PresentationProbe::kTarget,
                                          view != LabView::kClear};
  const auto frame = view == LabView::kLoading
                         ? LabPresentation{LabView::kLoading}
                         : LabPresentation::Select(
                               view != LabView::kEditor, view == LabView::kHelp,
                               native, view == LabView::kInspector);
  REQUIRE(frame.view == view);
  const auto source = view == LabView::kClear    ? FrameSource::kClear
                      : view == LabView::kNative ? FrameSource::kNative
                                                 : FrameSource::kImage;
  const std::vector<std::uint32_t> canvas(
      std::size_t{Canvas::kWidth} * Canvas::kHeight, 1);
  PresentationProbe probe;
  render::Device device(probe);
  CheckHostPresentation(probe, source,
                        [&] { return frame.Present(device, canvas.data()); });
  if (source == FrameSource::kImage) CHECK(probe.mapped == canvas);
}

TEST_CASE("Presentation intervals account for repeats, samples and stalls",
          "[presentation][frame-stats]") {
  render::PresentationMeter meter;
  CHECK_FALSE(meter.Record(0, false));
  for (std::uint64_t i = 1; i <= 90; ++i) {
    CHECK_FALSE(meter.Record(i * 10'000'000, i % 2 == 0));
  }
  const auto stats = meter.Record(1'100'000'000, false);
  if (!stats) FAIL("No presentation sample after one second");
  CHECK(stats->elapsed_ns == 1'100'000'000);
  CHECK(stats->intervals == 91);
  CHECK(stats->interpolated == 45);
  CHECK(stats->longest_ns == 200'000'000);
}

TEST_CASE("Resetting the meter excludes a focus pause and old samples",
          "[presentation][frame-stats]") {
  render::PresentationMeter meter;
  CHECK_FALSE(meter.Record(0, false));
  CHECK_FALSE(meter.Record(500'000'000, true));
  meter = {};
  CHECK_FALSE(meter.Record(30'000'000'000, true));
  CHECK_FALSE(meter.Record(30'016'000'000, false));
  const auto stats = meter.Record(31'000'000'000, false);
  if (!stats) FAIL("No presentation sample after resume");
  CHECK(stats->intervals == 2);
  CHECK(stats->interpolated == 0);
}

TEST_CASE("Frame limits track absolute deadlines and recover from late frames",
          "[presentation][pacing]") {
  render::FramePacer pacer;
  CHECK(pacer.Delay(1) == 0);
  pacer.SetLimit(120);
  CHECK(pacer.Delay(0) == 0);
  CHECK(pacer.Delay(2'000'000) == 6'333'333);
  CHECK(pacer.Delay(17'000'000) == 0);
  CHECK(pacer.Delay(18'000'000) == 6'999'999);
  CHECK(pacer.Delay(500'000'000) == 0);
  CHECK(pacer.Delay(501'000'000) == 7'333'333);
  pacer.SetLimit(0);
  CHECK(pacer.Delay(501'000'001) == 0);
}

TEST_CASE("VRR caps follow display refresh and keep the last valid schedule",
          "[presentation][pacing]") {
  render::FramePacer pacer;
  CHECK(pacer.SetVariableLimit(119.88f) == 117U);
  CHECK(pacer.SetVariableLimit(144.0f) == 141U);
  CHECK(pacer.Delay(0) == 0);
  CHECK_FALSE(pacer.SetVariableLimit(0));
  CHECK(pacer.Delay(1'000'000) == 6'092'198);
  CHECK(pacer.SetVariableLimit(59.94f) == 57U);
  CHECK(pacer.Delay(1'000'001) == 0);
}

TEST_CASE("Auto filter uses the letterboxed image, not the window dimensions",
          "[presentation][image-filtering]") {
  render::Device device;
  auto prepare = [&](unsigned width, unsigned height) {
    return device.LayoutFor({320, 240}, {width, height},
                            render::Device::kDefaultDisplayAspect);
  };
  CHECK_FALSE(prepare(1920, 1080).linear);
  device.SetImageFilter(render::ImageFilter::kAuto);
  const auto integer = prepare(1600, 960);
  CHECK(integer.destination.x == 160);
  CHECK(integer.destination.width == 1280);
  CHECK_FALSE(integer.linear);
  CHECK(prepare(1920, 1080).linear);
  CHECK(prepare(160, 120).linear);
  device.SetImageFilter(render::ImageFilter::kLinear);
  CHECK(prepare(1280, 960).linear);
  device.SetImageFilter(render::ImageFilter::kNearest);
  CHECK_FALSE(prepare(1920, 1080).linear);
}

TEST_CASE("Unclaimed displays cannot accept an immediate swapchain",
          "[presentation][pacing]") {
  render::Device device;
  CHECK_FALSE(device.SetVSync(false));
}

namespace {
void CheckNoticeMargins(const render::NativePixels& pixels) {
  const auto background = pixels.rgba.front();
  CHECK(std::ranges::count_if(pixels.rgba, [background](auto color) {
          return color != background;
        }) > 100);
  for (std::size_t y = 0; y < pixels.size.height; ++y) {
    CHECK(Pixel(pixels, 0, y) == background);
    CHECK(Pixel(pixels, pixels.size.width - 1, y) == background);
  }
}
}  // namespace

TEST_CASE("Controller notices draw separate complete banners and release them",
          "[controller-notices][gpu][extract]") {
  content::DataStore::ScopedOverride restore;
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  VS::test_support::NativeVideo video;
  const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow("Notice test", 640, 480, SDL_WINDOW_HIDDEN),
      SDL_DestroyWindow);
  REQUIRE(window != nullptr);
  render::Device device;
  RequireSuccess(device.Init(window.get(), false));
  auto& gpu = device.Native();
  const auto before = gpu.Resources();
  for (const auto* message :
       {"CONTROLLER DISCONNECTED", "CONTROLLER RECONNECTED",
        "CONTROLLER SWITCHED"}) {
    device.SetNotice(message);
    CheckNoticeMargins(Required(gpu.Readback(device.NoticeTarget())));
  }
  device.SetNotice("120 FPS   8.3MS   MAX 16.7   I:60", true);
  const auto banner = device.NoticeTarget();
  device.SetNotice("144 FPS   16.7MS   MAX 123.4   I:128", true);
  CHECK(device.NoticeTarget() == banner);
  CheckNoticeMargins(Required(gpu.Readback(banner)));
  device.SetNotice({});
  CHECK(gpu.Resources().targets == before.targets);
  CHECK(gpu.Resources().materials == before.materials);
  CHECK(gpu.Resources().textures == before.textures);
}

TEST_CASE(
    "HD glyphs reconstruct scaled strokes without importing the next cell",
    "[native-renderer][gpu][hd-text]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto scale = GENERATE(1U, 4U);
  RequireSuccess(gpu.SetResolutionScale(scale));
  const auto target = Required(gpu.CreateTarget({{12, 12}, {12, 12}}));
  std::vector<std::uint32_t> pixels(std::size_t{24} * 12, 0xFF00FF00U);
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    if (i % 24 < 12) pixels.at(i) = i % 24 < 6 ? 0xFF000020U : 0xFF0000FFU;
  }
  const auto texture = Required(gpu.CreateTexture({{24, 12}, pixels, {}}));
  const auto text = Required(gpu.CreateMaterial(
      {.texture = texture, .raw_texture = true, .variable_glyph = true}));
  const auto art =
      Required(gpu.CreateMaterial({.texture = texture, .raw_texture = true}));
  const auto raster = [&](render::NativeMaterialHandle handle) {
    Paint(gpu, target, handle, Quad(0, 0, 12, 12));
    return Required(gpu.Readback(target)).rgba;
  };
  const auto off = raster(text);
  RequireSuccess(gpu.SetHdText(true));
  const auto hd = raster(text);
  CHECK((hd == off) == (scale == 1));
  CHECK(std::ranges::none_of(
      hd, [](auto pixel) { return (pixel & 0xFF00U) != 0; }));
  CHECK(raster(art) == off);
  RequireSuccess(gpu.SetHdText(false));
  CHECK(raster(text) == off);
}

TEST_CASE("HD dialogue silhouettes mix ink with paper, not transparent black",
          "[native-renderer][gpu][hd-text]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  RequireSuccess(gpu.SetResolutionScale(4));
  RequireSuccess(gpu.SetHdText(true));
  const auto target = Required(gpu.CreateTarget({{12, 12}, {12, 12}}));
  std::array<std::uint32_t, std::size_t{12} * 12> pixels{};
  std::fill_n(pixels.begin(), pixels.size() / 2, 0xFF808080U);
  const auto texture = Required(gpu.CreateTexture({{12, 12}, pixels, {}}));
  const auto glyph = Required(gpu.CreateMaterial(
      {.texture = texture, .raw_texture = true, .variable_glyph = true}));
  RequireSuccess(
      gpu.BeginFrame(target, {.clear = render::NativeColor{255, 255, 255}}));
  RequireSuccess(gpu.Submit(glyph, Quad(0, 0, 12, 12)));
  REQUIRE(gpu.EndFrame());
  const auto image = Required(gpu.Readback(target));
  const auto ink = Pixel(image, 8, 8);
  const auto paper = Pixel(image, 8, 32);
  CHECK(ink < Pixel(image, 8, 23));
  CHECK(Pixel(image, 8, 23) < Pixel(image, 8, 24));
  CHECK(Pixel(image, 8, 24) < paper);
}

TEST_CASE("CRT pipeline can be switched live without changing native targets",
          "[native-renderer][gpu][display-effects]") {
  VS::test_support::NativeVideo video;
  const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
      SDL_CreateWindow("CRT test", 640, 480, SDL_WINDOW_HIDDEN),
      SDL_DestroyWindow);
  REQUIRE(window != nullptr);
  render::Device device;
  CHECK_FALSE(device.SetCrt(true));
  RequireSuccess(device.Init(window.get(), false));
  auto& gpu = device.Native();
  const auto target = Required(gpu.CreateTarget({{32, 24}, {32, 24}}));
  auto material = Required(gpu.CreateMaterial({}));
  Paint(gpu, target, material, Quad(0, 0, 32, 24));
  const auto original = Required(gpu.Readback(target));
  for (bool enabled : {true, false, true}) {
    RequireSuccess(device.SetCrt(enabled));
    REQUIRE(device.PresentNative(target, 4.0f / 3.0f));
    CHECK(Required(gpu.Readback(target)).rgba == original.rgba);
  }
}

TEST_CASE("Edge smoothing affects diagonal geometry but not untagged artwork",
          "[native-renderer][gpu][display-effects]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{32, 24}, {32, 24}}));
  const auto material = Required(gpu.CreateMaterial({}));
  const std::array<render::NativeVertex, 3> triangle{
      {{2, 2, 0, 0, {255, 255, 255}}, {21, 2}, {2, 21}}};
  const auto draw = [&](render::NativeSurface surface) {
    RequireSuccess(gpu.BeginFrame(target));
    RequireSuccess(gpu.Submit(material, triangle, {}, {}, surface));
    REQUIRE(gpu.EndFrame());
    return Required(gpu.Readback(target)).rgba;
  };
  const auto before = draw(render::NativeSurface::kRoom);
  RequireSuccess(gpu.SetAntialiasing(true));
  CHECK(draw(render::NativeSurface::kArtwork) == before);
  const auto smooth = draw(render::NativeSurface::kModel);
  CHECK(smooth != before);
  CHECK(std::ranges::all_of(smooth, [](auto c) { return (c >> 24) == 255; }));
  RequireSuccess(gpu.SetAntialiasing(false));
  CHECK(draw(render::NativeSurface::kRoom) == before);
}

TEST_CASE("Edge resolve covers the whole scaled field after a clipped draw",
          "[native-renderer][gpu][display-effects][edge-coverage]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  RequireSuccess(gpu.SetResolutionScale(6));
  const bool smooth = GENERATE(false, true);
  const bool clipped = GENERATE(false, true);
  CAPTURE(smooth, clipped);
  RequireSuccess(gpu.SetAntialiasing(smooth));
  const auto target = Required(gpu.CreateTarget({{426, 240}, {426, 224}}));
  const auto solid = Required(gpu.CreateMaterial({}));
  const auto translucent = Required(gpu.CreateMaterial({.translucent = true}));
  const render::NativeRect view{0, 48, 2556, 1344};
  RequireSuccess(gpu.BeginFrame(target, {.viewport = view, .clip = view}));
  const auto field = Quad(0, 0, 426, 224, {255, 0, 0});
  RequireSuccess(
      gpu.Submit(solid, field, {}, {}, render::NativeSurface::kRoom));
  if (clipped) {
    RequireSuccess(gpu.Submit(translucent, field, {},
                              render::NativeRect{0, 48, 256, 128}));
  }
  REQUIRE(gpu.EndFrame());
  const auto result = Required(gpu.Readback(target));
  CHECK(Pixel(result, 1280, 720) == 0xFF0000FFU);
  CHECK(Pixel(result, 2200, 1330) == 0xFF0000FFU);
}

TEST_CASE("Oblique sampling is bounded to room faces and preserves mask holes",
          "[native-renderer][gpu][display-effects]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{16, 16}, {16, 16}}));
  std::vector<std::uint32_t> pixels(std::size_t{64} * 16, 0xFF0000FFU);
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    if ((i % 4) == 0) pixels.at(i) = 0xFF00FF00U;
    if ((i % 64) == 8) pixels.at(i) = 0;
  }
  const auto texture = Required(gpu.CreateTexture({{64, 16}, pixels, {}}));
  const auto material =
      Required(gpu.CreateMaterial({.texture = texture, .raw_texture = true}));
  auto quad = Quad(0, 0, 16, 16);
  for (auto& v : quad) v.u *= 4;
  const auto draw = [&](render::NativeSurface surface) {
    RequireSuccess(gpu.BeginFrame(target));
    RequireSuccess(gpu.Submit(material, quad, {}, {}, surface));
    REQUIRE(gpu.EndFrame());
    return Required(gpu.Readback(target));
  };
  const auto original = draw(render::NativeSurface::kRoom);
  for (auto taps : {2U, 4U}) {
    RequireSuccess(gpu.SetAnisotropy(taps));
    CHECK_FALSE(gpu.SetAnisotropy(3));
    const auto sampled = draw(render::NativeSurface::kRoom);
    CHECK(Pixel(sampled, 4, 5) != Pixel(original, 4, 5));
    CHECK(Pixel(sampled, 2, 5) == 0xFF000000U);
    CHECK(draw(render::NativeSurface::kModel).rgba == original.rgba);
  }
  RequireSuccess(gpu.SetAnisotropy(0));
  CHECK(draw(render::NativeSurface::kRoom).rgba == original.rgba);
}

TEST_CASE("Native GPU targets draw base pixels without a compatibility surface",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{32, 24}, {32, 24}}));
  const auto material = Required(renderer.CreateMaterial({}));
  Paint(renderer, target, material, Quad(3, 4, 8, 8, {255, 0, 0}));
  const auto image = Required(renderer.Readback(target));
  std::vector<std::uint32_t> expected(std::size_t{32} * 24, 0xFF000000U);
  for (std::size_t y = 4; y < 12; ++y) {
    for (std::size_t x = 3; x < 11; ++x) expected[y * 32 + x] = 0xFF0000FFU;
  }
  CHECK(image.size == render::NativeExtent{32, 24});
  CHECK(image.rgba == expected);
}

TEST_CASE(
    "Live scaling rerasterizes diagonal edges without changing game "
    "coordinates",
    "[native-renderer][gpu][resolution-scale]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  const auto triangle = Quad(0, 0, 8, 8, {255, 0, 0});
  const auto draw = [&] {
    Paint(renderer, target, material, std::span(triangle).first(3));
    return Required(renderer.Readback(target));
  };
  const auto base = draw();
  RequireSuccess(renderer.SelectPresentation(target));
  for (const unsigned factor : {2U, 3U, 4U, 6U, 9U, 1U, 2U}) {
    RequireSuccess(renderer.SetResolutionScale(factor));
    const auto image = draw();
    CHECK(image.size == render::NativeExtent{8 * factor, 8 * factor});
    CHECK(Required(renderer.Describe(target)).logical == base.size);
    if (factor == 1) {
      CHECK(image.rgba == base.rgba);
    } else {
      CHECK(Pixel(image, std::size_t{7} * factor, 0) !=
            Pixel(image, std::size_t{8} * factor - 1, factor - 1));
    }
  }
}

TEST_CASE(
    "A failed scale change preserves every target, snapshot and selected frame",
    "[native-renderer][gpu][resolution-scale]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto first = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto wide = Required(renderer.CreateTarget({{4096, 1}, {4096, 1}}));
  const auto material = Required(renderer.CreateMaterial({}));
  Paint(renderer, first, material, Quad(0, 0, 8, 8, {0, 255, 0}));
  RequireSuccess(renderer.SelectPresentation(first));
  const auto capture = Required(renderer.Capture(first, {0, 0, 8, 8}));
  const auto before = Required(renderer.Readback(first));
  CHECK_FALSE(renderer.SetResolutionScale(GENERATE(6U, 9U)));
  CHECK(renderer.ResolutionScale() == 1);
  CHECK(Required(renderer.Readback(first)).rgba == before.rgba);
  CHECK(Required(renderer.HistoryEpoch(wide)) == 1);
  CHECK(renderer.Resources().targets == 2);
  RequireSuccess(renderer.SetResolutionScale(2));
  CHECK(Required(renderer.HistoryEpoch(first)) == 2);
  CHECK(Required(renderer.HistoryEpoch(wide)) == 2);
  RequireSuccess(renderer.DestroyTexture(capture));
}

TEST_CASE("New scenes inherit the internal scale and refuse a mid-frame change",
          "[native-renderer][gpu][resolution-scale]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  RequireSuccess(renderer.SetResolutionScale(3));
  const auto target = Required(renderer.CreateTarget({{8, 10}, {8, 8}}));
  const auto view = renderer.PhysicalRect({0, 1, 8, 8});
  RequireSuccess(renderer.BeginFrame(target, {.viewport = view, .clip = view}));
  CHECK_FALSE(renderer.SetResolutionScale(1));
  const auto frame = Required(renderer.EndFrame());
  CHECK(frame.history_epoch == 1);
  CHECK(Required(renderer.Readback(target)).size ==
        render::NativeExtent{24, 30});
  CHECK(view == render::NativeRect{0, 3, 24, 24});
}

TEST_CASE("Projected textures weight both triangles by inverse view depth",
          "[native-renderer][gpu][texture-stability]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{8, 8}, {8, 8}}));
  constexpr std::uint32_t kNear = 0xFF0000FF, kFar = 0xFF00FF00;
  const std::array<std::uint32_t, 4> strip{kNear, kNear, kFar, kFar};
  const auto texture = Required(gpu.CreateTexture({{4, 1}, strip, {}}));
  const auto material =
      Required(gpu.CreateMaterial({.texture = texture, .raw_texture = true}));
  for (const unsigned scale : {1U, 3U, 6U}) {
    RequireSuccess(gpu.SetResolutionScale(scale));
    auto quad = Quad(0, 0, 8, 8);
    for (auto& v : quad) {
      v.u = v.x == 0 ? 0 : 3;
      v.v = 0;
      v.view_depth = 512;
    }
    Paint(gpu, target, material, quad);
    const auto flat = Required(gpu.Readback(target));
    quad[1].view_depth = quad[3].view_depth = 2048;
    Paint(gpu, target, material, quad);
    const auto projected = Required(gpu.Readback(target));
    const std::size_t stride = scale;
    for (const unsigned y : {1U, 6U}) {
      CHECK(Pixel(flat, 5 * stride, y * stride) == kFar);
      CHECK(Pixel(projected, 5 * stride, y * stride) == kNear);
      CHECK(Pixel(projected, 7 * stride, y * stride) == kFar);
    }
  }
}

TEST_CASE("Internal resolution never samples the adjacent cell of a sprite",
          "[native-renderer][gpu][resolution-scale]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{1, 1}, {1, 1}}));
  const std::array<std::uint32_t, 4> atlas{0xFF0000FF, 0xFF00FF00, 0xFFFF0000,
                                           0xFFFFFFFF};
  const auto texture = Required(renderer.CreateTexture({{2, 2}, atlas, {}}));
  const auto material = Required(
      renderer.CreateMaterial({.texture = texture, .raw_texture = true}));
  for (const unsigned scale : {1U, 2U, 3U, 4U, 6U}) {
    RequireSuccess(renderer.SetResolutionScale(scale));
    Paint(renderer, target, material, Quad(0, 0, 1, 1));
    const auto image = Required(renderer.Readback(target));
    CAPTURE(scale);
    CHECK(std::ranges::all_of(
        image.rgba, [&](auto pixel) { return pixel == atlas.front(); }));
  }
}

TEST_CASE("Fractional UI viewports never expose the row below a glyph",
          "[native-renderer][gpu][dialogue-sampling]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  constexpr std::uint32_t kInk = 0xFF0000FFU, kNeighbor = 0xFFFF0000U;
  constexpr std::size_t kPitch = 14;
  std::array<std::uint32_t, kPitch * kPitch> atlas;
  atlas.fill(kNeighbor);
  for (std::ptrdiff_t y = 1; y <= 12; ++y) {
    std::fill_n(atlas.begin() + 14 * y + 1, 12, kInk);
  }
  const auto texture = Required(gpu.CreateTexture({{14, 14}, atlas, {}}));
  const auto material =
      Required(gpu.CreateMaterial({.texture = texture, .raw_texture = true}));
  const auto target = Required(gpu.CreateTarget({{64, 64}, {64, 64}}));
  const auto scale = GENERATE(1U, 2U, 3U, 4U, 6U);
  const auto inset = GENERATE(2U, 4U);
  RequireSuccess(gpu.SetResolutionScale(scale));
  const auto size = 64U - 2 * inset;
  const auto view = gpu.PhysicalRect({inset, inset, size, size});
  RequireSuccess(gpu.BeginFrame(target, {.viewport = view, .clip = view}));
  const auto cell = render::SpriteVertices({1, 1, 12, 12}, 3, 43, 128);
  RequireSuccess(gpu.Submit(material, cell));
  auto flipped = render::SpriteVertices({1, 1, 12, 12}, 27, 18, 128);
  for (auto& vertex : flipped) {
    vertex.u = 13 - vertex.u;
    vertex.v = 13 - vertex.v;
  }
  RequireSuccess(gpu.Submit(material, flipped));
  REQUIRE(gpu.EndFrame());
  const auto image = Required(gpu.Readback(target));
  const std::size_t factor = scale;
  CHECK(Pixel(image, 11 * factor, 48 * factor) == kInk);
  CHECK(Pixel(image, 32 * factor, 24 * factor) == kInk);
  CHECK_FALSE(std::ranges::contains(image.rgba, kNeighbor));
}

TEST_CASE("A scaled diagonal follows the sloping face between logical pixels",
          "[native-renderer][gpu][dialogue-sampling][field-lines]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  RequireSuccess(gpu.SetResolutionScale(6));
  const auto target = Required(gpu.CreateTarget({{12, 8}, {12, 8}}));
  const auto material = Required(gpu.CreateMaterial({}));
  const std::array<render::NativeVertex, 2> edge{
      {{1, 1, 0, 0, {255, 0, 0}}, {9, 5, 0, 0, {255, 0, 0}}}};
  Paint(gpu, target, material, edge);
  const auto image = Required(gpu.Readback(target));
  CHECK(Pixel(image, 12, 11) == 0xFF0000FFU);
  CHECK(Pixel(image, 12, 16) == 0xFF000000U);
}

TEST_CASE("Fractional minimap lines follow both endpoints at internal scale",
          "[native-renderer][gpu][field-lines][minimap-stability]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  RequireSuccess(gpu.SetResolutionScale(6));
  const auto target = Required(gpu.CreateTarget({{12, 8}, {12, 8}}));
  const auto material = Required(gpu.CreateMaterial({}));
  const std::array<render::NativeVertex, 2> line{
      {{1.5f, 2.5f, 0, 0, {255, 0, 0}}, {9.5f, 2.5f, 0, 0, {255, 0, 0}}}};
  Paint(gpu, target, material, line);
  const auto image = Required(gpu.Readback(target));
  CHECK(Pixel(image, 9, 16) == 0xFF0000FFU);
  CHECK(Pixel(image, 57, 16) == 0xFF0000FFU);
  CHECK(Pixel(image, 28, 10) == 0xFF000000U);
}

void CheckOrderedPalette(const render::NativePixels& pixels) {
  CHECK(Pixel(pixels, 1, 1) == 0xFF000000U);
  CHECK(Pixel(pixels, 2, 1) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 3, 2) == 0xFF00FF00U);
  CHECK(Pixel(pixels, 4, 1) == 0xFFFF0000U);
  CHECK(Pixel(pixels, 5, 1) == 0xFFFFFFFFU);
}

TEST_CASE("Native text draws ordered palette runs clipped by the active target",
          "[native-renderer][gpu][native-ui-text]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 4}, {8, 4}}));
  const auto palette = [&](std::uint32_t color) {
    std::vector<std::uint32_t> atlas(300, 0);
    atlas.at(290) = color;
    const auto texture =
        Required(renderer.CreateTexture({{300, 1}, atlas, {}}));
    return Required(
        renderer.CreateMaterial({.texture = texture, .raw_texture = true}));
  };
  const std::array palettes{palette(0xFF0000FFU), palette(0xFF00FF00U)};
  const auto solid = Required(renderer.CreateMaterial({}));
  content::NativeFont font{"font.test", "image.test", 1, {}};
  font.glyphs.emplace("X", content::GlyphMetric{290, 0, 1, 1, 1});
  auto layout = Required(
      render::LayoutNativeText(Required(content::ParseNativeText(
                                   "X{palette:slot=1,bank=current}X", "test")),
                               font, {4, 2, 2}));
  REQUIRE(
      renderer.BeginFrame(target, {.clip = render::NativeRect{2, 0, 6, 4}}));
  REQUIRE(renderer.Submit(solid, Quad(4, 0, 1, 4, {0, 0, 255}), {3, 0, 0}));
  REQUIRE(renderer.SubmitText(layout, 1, 1, palettes, {2, 0, 0}));
  layout.glyphs.clear();
  REQUIRE(renderer.Submit(solid, Quad(0, 0, 8, 4, {255, 255, 255}), {1, 0, 0}));
  CHECK(Required(renderer.EndFrame()).draws == 4);
  CheckOrderedPalette(Required(renderer.Readback(target)));
}

namespace {
struct FieldFixture {
  GpuFixture gpu;
  render::PageSpace saved = std::move(render::GamePages());
  static constexpr std::size_t kBoundary = 1;
  FieldFixture() {
    render::GamePages() = render::PageSpace{};
    render::GamePages().DisplayState().enabled = true;
  }
  ~FieldFixture() { render::GamePages() = std::move(saved); }
  static content::NativeImage Font() {
    content::NativeImage font;
    font.depth = content::ImageDepth::kIndexed4;
    font.width = font.height = 12;
    font.indices.assign(144, 1);
    font.palettes.assign(12, std::vector<std::uint16_t>(16));
    font.palettes.at(8).at(1) = 0x001F;
    font.palettes.at(9).at(1) = 0x03E0;
    return font;
  }
  void Queue(render::FieldText& field) {
    field.Begin();
    render::TextLayout layout;
    layout.glyphs.push_back({{0, 0, 12, 12, 6}, 0, 0, 12, 12, 1});
    render::QueueInformationGlyphs(kBoundary, layout, 2, 4, {0, 4, 128});
  }
  static render::DrawPolygon TintPixel(std::int16_t x, std::uint32_t color) {
    auto draw = render::SolidRectangle({x, 4, 1, 1}, color);
    draw.material.semi_transparent = true;
    return draw;
  }
  void Present(render::FieldText& field, std::uint32_t background = 0) {
    render::ComposeFieldText(0, [background] {
      render::VisitFieldPolygon(
          render::SolidRectangle({0, 0, 320, 224}, background));
      render::VisitFieldLayersAbove(std::nullopt);
      render::VisitFieldPolygon(render::SolidRectangle({3, 4, 1, 1}, 0xff));
      render::VisitFieldPolygon(TintPixel(4, 0xff));
      auto copy = render::SolidRectangle({5, 4, 1, 1}, 0x808080);
      copy.material = {
          .gouraud = true,
          .textured = true,
          .dither = false,
          .picture = render::PictureSample{render::Picture::kActive}};
      for (auto& vertex : copy.corners) {
        vertex.u = static_cast<std::uint16_t>(vertex.x - 2);
        vertex.v = static_cast<std::uint16_t>(vertex.y);
      }
      render::VisitFieldPolygon(copy);
      render::VisitFieldPolygon(render::SolidRectangle({6, 4, 1, 1}, 0));
      render::VisitFieldPolygon(render::SolidRectangle({7, 4, 1, 1}, 0xff0000));
    });
    CHECK_FALSE(gpu.renderer.Presentation());
    field.Begin();
    render::ComposeFieldText(1, [] {});
  }
  render::NativePixels Displayed() {
    const auto selected = gpu.renderer.Presentation();
    if (!selected) FAIL("no displayed field target");
    return Required(gpu.renderer.Readback(selected->target));
  }

  static std::uint32_t LogicalPixel(const render::NativePixels& image,
                                    std::size_t x, std::size_t y) {
    const std::size_t scale = image.size.width / 320;
    return Pixel(image, x * scale, y * scale);
  }

  static void DrawClippedTriangle() {
    render::DrawPolygon triangle;
    triangle.corners[0] = {1, 1, 255, 0, 0};
    triangle.corners[1] = {17, 1};
    triangle.corners[2] = {1, 17};
    triangle.clip = render::ScreenRect{4, 3, 4, 5};
    render::VisitFieldPolygon(triangle);
    render::VisitFieldPolygon(render::SolidRectangle({6, 4, 1, 1}, 0xff00));
    for (int i = 0; i < 96; ++i) render::VisitFieldPolygon(TintPixel(10, 0xff));
    render::VisitFieldPolygon(TintPixel(10, 0xff0000));
  }
};
}  // namespace

namespace {
void QueuePose(render::FieldText& field, int index, std::int16_t x,
               int fields = 2, int room = 1) {
  field.Begin();
  field.FrameScene(true);
  field.TrackScene(1, room, 1, fields);
  render::ComposeFieldText(index, [&] {
    auto actor = render::SolidRectangle({x, 20, 4, 4}, 0xFF);
    actor.motion = {1, 2, 3, 4};
    auto marker = render::SolidRectangle({x, 32, 4, 4}, 0xFF00);
    if (index) render::VisitFieldPolygon(marker);
    render::VisitFieldPolygon(actor);
    if (!index) render::VisitFieldPolygon(marker);
  });
}

render::NativeTargetHandle MotionPair(render::FieldText& field,
                                      render::NativeRenderer& gpu,
                                      int fields = 2, int x = 32,
                                      int room = 1) {
  RequireSuccess(field.SetInterpolation(true));
  QueuePose(field, 0, 8, fields);
  QueuePose(field, 1, static_cast<std::int16_t>(x), fields, room);
  const auto shown = gpu.Presentation();
  if (!shown) FAIL("missing motion source");
  return shown->target;
}

void DrawClippedMenu(render::FieldText& field) {
  auto& list = render::GameFrameDrawList();
  field.Begin();
  REQUIRE(list.OpenField());
  REQUIRE(render::SubmitFieldDraw(
      render::SolidRectangle({0, 0, 320, 224}, 0xFF00), 0));
  auto ui = render::SolidRectangle({0, 0, 320, 224}, 0xFF);
  ui.clip = render::ScreenRect{160, 0, 160, 224};
  REQUIRE(render::SubmitFieldOverlay(render::OverlayLayer::kMenuRow,
                                     std::span(&ui, 1)));
  render::ComposeFieldText(0);
  REQUIRE(list.Close() == 0);
  field.Begin();
  render::ComposeFieldText(1, [] {});
}
}  // namespace

namespace {
void FrameEdges(render::FieldText& field, bool wide, int index) {
  field.Begin();
  field.FrameScene(wide);
  render::ComposeFieldText(index, [] {
    auto left = render::SolidRectangle({-24, 10, 20, 20}, 0xFF);
    left.clip = render::ScreenRect{-20, 18, 8, 8};
    render::VisitFieldPolygon(left);
    render::VisitFieldPolygon(render::SolidRectangle({336, 18, 8, 8}, 0xFF00));
    render::VisitFieldPolygon(
        render::SolidRectangle({156, 18, 8, 8}, 0xFF0000));
  });
}
}  // namespace

namespace {
void DrawMaskedField(render::FieldText& field) {
  auto& list = render::GameFrameDrawList();
  REQUIRE(list.OpenField());
  field.FrameScene(true);
  REQUIRE(render::SubmitFieldDraw(
      render::SolidRectangle({-120, 0, 560, 224}, 0xFF00), 0));
  REQUIRE(VS::Menu::Framework::DrawLiveMenuSides(-4));
  render::ComposeFieldText(0);
  REQUIRE(list.Close() == 0);
  FrameEdges(field, true, 1);
}
}  // namespace

TEST_CASE("Opaque menu sides hide the field without covering the center",
          "[native-renderer][gpu][menu-sides]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto mode =
      GENERATE(render::FieldAspect::k16x10, render::FieldAspect::k16x9,
               render::FieldAspect::k21x9);
  RequireSuccess(field.SetAspect(mode));
  RequireSuccess(gpu.SetInterfaceScale(render::InterfaceScale::kCompact));
  DrawMaskedField(field);
  const auto image = fixture.Displayed();
  const auto side = static_cast<std::size_t>(mode);
  REQUIRE(image.size.width == 320 + 2 * side);
  CHECK(Pixel(image, side - 1, 8) == 0xFF000000U);
  CHECK(Pixel(image, side, 8) == 0xFF00FF00U);
  CHECK(Pixel(image, side + 319, 231) == 0xFF00FF00U);
  CHECK(Pixel(image, side + 320, 231) == 0xFF000000U);
}

TEST_CASE(
    "Wide field exposes both sides without resizing the center or its clips",
    "[native-renderer][gpu][aspect]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto mode =
      GENERATE(render::FieldAspect::k16x10, render::FieldAspect::k16x9,
               render::FieldAspect::k21x9);
  const auto scale = GENERATE(1U, 2U);
  RequireSuccess(gpu.SetResolutionScale(scale));
  RequireSuccess(field.SetAspect(mode));
  FrameEdges(field, true, 0);
  FrameEdges(field, false, 1);
  const auto wide = fixture.Displayed();
  const auto side = static_cast<unsigned>(mode);
  REQUIRE(wide.size ==
          render::NativeExtent{(320 + 2 * side) * scale, 240 * scale});
  const std::size_t factor = scale;
  CHECK(Pixel(wide, (side - 21) * factor, 26 * factor) == 0xFF000000U);
  CHECK(Pixel(wide, (side - 20) * factor, 26 * factor) == 0xFF0000FFU);
  CHECK(Pixel(wide, (side + 336) * factor, 26 * factor) == 0xFF00FF00U);
  CHECK(std::ranges::count(wide.rgba, 0xFFFF0000U) ==
        std::ptrdiff_t{64} * scale * scale);
  FrameEdges(field, true, 0);
  CHECK(fixture.Displayed().size ==
        render::NativeExtent{320 * scale, 240 * scale});
}

TEST_CASE(
    "Wide motion and live aspect switches retain only the current picture",
    "[native-renderer][gpu][aspect][interpolation]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  const auto base = MotionPair(field, gpu);
  const auto image = Required(gpu.Readback(field.Sample(base, 0.5f)));
  CHECK(Pixel(image, 53 + 14, 28) == 0xFF0000FFU);
  RequireSuccess(gpu.BeginFrame(base));
  CHECK_FALSE(field.SetAspect(render::FieldAspect::kOriginal));
  gpu.AbortFrame();
  RequireSuccess(field.SetAspect(render::FieldAspect::kOriginal));
  CHECK(field.Sample(base, 0.5f) == base);
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  CHECK(fixture.Displayed().size == render::NativeExtent{320, 240});
  field.Reset();
  RequireSuccess(field.SetInterpolation(false));
  CheckReleased(gpu);
}

TEST_CASE(
    "Intermediate pictures move matched vertices but not the UI or field "
    "history",
    "[native-renderer][gpu][interpolation]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto fields = GENERATE(2, 3);
  const auto base = MotionPair(field, gpu, fields);
  const auto original = fixture.Displayed();
  CHECK(field.Sample(base, 0) == base);
  const auto early = Required(gpu.Readback(field.Sample(base, 0.5f)));
  CHECK(Pixel(early, fields == 2 ? 14 : 12, 28) == 0xFF0000FFU);
  for (int step = 1; step < fields; ++step) {
    VS::Platform::WaitTicks(1);
    const auto image = Required(gpu.Readback(field.Sample(base, 0)));
    const std::size_t x =
        8 + (fields == 2 ? 12U : 8U) * static_cast<std::size_t>(step);
    CHECK(Pixel(image, x, 28) == 0xFF0000FFU);
    CHECK(Pixel(image, 8, 28) == 0xFF000000U);
    CHECK(Pixel(image, 8, 40) == 0xFF00FF00U);
  }
  CHECK(fixture.Displayed().rgba == original.rgba);
}

namespace {
void QueueRoomTurn(render::FieldText& field, int index, bool moving_group,
                   bool missing_corner) {
  field.Begin();
  field.FrameScene(true);
  render::RoomCamera camera{};
  camera.view.rotation = VS::Core::Math::BuildRotationXyz({0, index * 144, 0});
  camera.view.translation = {8 + index * 72, 20, 512};
  std::array<render::RoomGroupState, 1> groups{};
  if (moving_group) groups.front().position[0] = index * 72;
  render::TrackRoomMotion(camera, groups);
  const auto saved = render::FrameScratchpad().camera;
  render::FrameScratchpad().camera.angles.vy = index * 144;
  field.TrackScene(1, 1, 1, 2);
  render::FrameScratchpad().camera = saved;
  render::ComposeFieldText(index, [&] {
    auto wall = render::SolidRectangle(
        {static_cast<std::int16_t>(8 + index * 72), 20, 8, 8}, 0xFF);
    wall.motion = {render::RoomMotionKey(1, {0, 0, 0}),
                   render::RoomMotionKey(1, {8, 0, 0}),
                   render::RoomMotionKey(1, {0, 8, 0}),
                   render::RoomMotionKey(1, {8, 8, 0})};
    if (index && missing_corner) wall.motion.front() = 0;
    render::VisitFieldPolygon(wall);
  });
}
}  // namespace

TEST_CASE("Fast turns interpolate stationary scenery, not a moving group jump",
          "[native-renderer][gpu][interpolation][camera-turn]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  RequireSuccess(field.SetInterpolation(true));
  const bool moving = GENERATE(false, true);
  const auto saved = render::LiveFrameProjection();
  render::LiveFrameProjection() = {.distance = 512};
  QueueRoomTurn(field, 0, moving, false);
  QueueRoomTurn(field, 1, moving, true);
  render::LiveFrameProjection() = saved;
  const auto shown = gpu.Presentation();
  if (!shown) FAIL("missing turn source");
  const auto sample = field.Sample(shown->target, 1.0f);
  const auto image = Required(gpu.Readback(sample));
  CHECK((sample == shown->target) == moving);
  CHECK(Pixel(image, moving ? 8 : 44, 28) == 0xFF0000FFU);
  CHECK(Pixel(image, moving ? 44 : 8, 28) == 0xFF000000U);
  CHECK(Pixel(image, 28, 28) == 0xFF000000U);
}

TEST_CASE("Fast turns compensate only camera travel at a stationary actor root",
          "[native-renderer][gpu][interpolation][camera-turn]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  RequireSuccess(field.SetInterpolation(true));
  const auto id = render::NewModelMotionId();
  const auto key = std::uint64_t{id} << 32;
  const bool moved = GENERATE(false, true);
  const bool jumped = GENERATE(false, true);
  for (int i = 0; i < 2; ++i) {
    field.Begin();
    field.FrameScene(true);
    render::RoomCamera camera{};
    camera.view.rotation = VS::Core::Math::BuildRotationXyz({0, i * 144, 0});
    camera.view.translation = {8 + i * 72, 20, 512};
    const auto projection = render::LiveFrameProjection();
    render::LiveFrameProjection() = {.distance = 512};
    render::TrackRoomMotion(camera, {});
    render::LiveFrameProjection() = projection;
    render::TrackActorMotion(id,
                             {static_cast<std::int16_t>(moved ? i : 0), 0, 0});
    const auto saved = render::FrameScratchpad().camera;
    render::FrameScratchpad().camera.angles.vy = i * 144;
    field.TrackScene(1, 1, 2, 2);
    render::FrameScratchpad().camera = saved;
    render::ComposeFieldText(i, [&] {
      const auto x = static_cast<std::int16_t>(8 + i * (jumped ? 144 : 72));
      auto actor = render::SolidRectangle({x, 20, 8, 8}, 0xFF);
      actor.motion = {key, key + 1, key + 2, key + 3};
      render::VisitFieldPolygon(actor);
    });
  }
  const auto shown = gpu.Presentation();
  if (!shown) FAIL("missing actor turn source");
  const auto sample = field.Sample(shown->target, 1.0f);
  const auto image = Required(gpu.Readback(sample));
  const bool cut = moved || jumped;
  CHECK((sample == shown->target) == cut);
  CHECK(Pixel(image, cut ? 8 : 44, 28) == 0xFF0000FFU);
}

TEST_CASE(
    "Projection history is invalid across cuts, teleports, resets and resizes",
    "[native-renderer][gpu][interpolation]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  SECTION("room cut") {
    const auto base = MotionPair(field, gpu, 2, 32, 2);
    CHECK(field.Sample(base, 0.5f) == base);
  }
  SECTION("teleport") {
    const auto base = MotionPair(field, gpu, 2, 160);
    CHECK(field.Sample(base, 0.5f) == base);
  }
  SECTION("target epoch") {
    const auto base = MotionPair(field, gpu);
    RequireSuccess(gpu.SetResolutionScale(2));
    CHECK(field.Sample(base, 0.5f) == base);
  }
  SECTION("held input or session discontinuity") {
    const auto base = MotionPair(field, gpu);
    field.DiscardMotion();
    CHECK(field.Sample(base, 0.5f) == base);
  }
}

TEST_CASE("Failed interpolation changes preserve the valid mode and pose",
          "[native-renderer][gpu][interpolation]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto base = MotionPair(field, gpu);
  const auto sample = field.Sample(base, 0.5f);
  REQUIRE(sample != base);
  RequireSuccess(gpu.BeginFrame(base));
  CHECK_FALSE(field.SetInterpolation(false));
  gpu.AbortFrame();
  CHECK(field.Sample(base, 0.5f) == sample);
  RequireSuccess(field.SetInterpolation(false));
  CHECK(field.Sample(base, 0.5f) == base);
  RequireSuccess(field.SetInterpolation(true));
  CHECK(field.Sample(base, 0.5f) == base);
}

TEST_CASE("Interface safe areas move overlay clips without cropping the world",
          "[native-renderer][gpu][interface-scale]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const unsigned scale = GENERATE(1U, 3U);
  RequireSuccess(gpu.SetResolutionScale(scale));
  RequireSuccess(gpu.SetInterfaceScale(render::InterfaceScale::kSafe));
  DrawClippedMenu(field);
  const auto image = fixture.Displayed();
  CHECK(FieldFixture::LogicalPixel(image, 159, 16) == 0xFF00FF00U);
  CHECK(FieldFixture::LogicalPixel(image, 160, 16) == 0xFF0000FFU);
  CHECK(FieldFixture::LogicalPixel(image, 309, 224) == 0xFF0000FFU);
  CHECK(FieldFixture::LogicalPixel(image, 310, 224) == 0xFF00FF00U);
  CHECK(FieldFixture::LogicalPixel(image, 309, 225) == 0xFF00FF00U);
}

TEST_CASE("The immediate save picker restores its full-size layout on Off",
          "[native-renderer][gpu][interface-scale]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  render::BeginImmediateDisplay();
  const auto panel = render::SolidRectangle({0, 0, 320, 224}, 0xFF);
  using Size = render::InterfaceScale;
  for (const auto mode :
       {Size::kOriginal, Size::kCompact, Size::kOriginal, Size::kSafe}) {
    RequireSuccess(gpu.SetInterfaceScale(mode));
    REQUIRE(render::DrawImmediate(std::span(&panel, 1)));
    render::SwapImmediateDisplay();
    const auto image = fixture.Displayed();
    CHECK((Pixel(image, 0, 8) == 0xFF0000FFU) == (mode == Size::kOriginal));
    CHECK((Pixel(image, 10, 15) == 0xFF0000FFU) == (mode != Size::kCompact));
    CHECK(Pixel(image, 20, 22) == 0xFF0000FFU);
  }
  render::EndImmediateDisplay();
}

TEST_CASE(
    "Immediate displays shade the active row and retain the last swapped "
    "picture",
    "[native-renderer][gpu][immediate-display]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  render::BeginImmediateDisplay();
  const auto red = render::SolidRectangle({0, 0, 320, 224}, 0x0000FF);
  auto shade = render::SolidRectangle({0, 186, 320, 1}, 0x404040);
  shade.material = {
      .gouraud = true,
      .textured = true,
      .dither = false,
      .picture = render::PictureSample{render::Picture::kShadeRow}};
  REQUIRE(render::DrawImmediate(std::array{red, shade}));
  CHECK_FALSE(fixture.gpu.renderer.Presentation());
  render::SwapImmediateDisplay();
  const auto shown = fixture.Displayed();
  CHECK(Pixel(shown, 150, 193) == 0xFF0000FFU);
  CHECK(Pixel(shown, 150, 194) == 0xFF00007BU);
  auto previous = render::SolidRectangle({0, 0, 320, 224}, 0x808080);
  previous.material = {
      .gouraud = true,
      .textured = true,
      .dither = false,
      .picture = render::PictureSample{render::Picture::kDisplayed}};
  for (auto& corner : previous.corners) {
    corner.u = static_cast<std::uint16_t>(corner.x);
    corner.v = static_cast<std::uint16_t>(corner.y);
  }
  REQUIRE(render::DrawImmediate(std::array{previous}));
  render::SwapImmediateDisplay();
  CHECK(fixture.Displayed().rgba == shown.rgba);
  render::EndImmediateDisplay();
  CheckReleased(fixture.gpu.renderer);
}

TEST_CASE(
    "Immediate display refuses a partial batch and discards an abandoned frame",
    "[native-renderer][gpu][immediate-display]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const auto green = render::SolidRectangle({0, 0, 320, 224}, 0x00FF00);
  CHECK_FALSE(render::DrawImmediate(std::array{green}));
  render::BeginImmediateDisplay();
  auto invalid = green;
  invalid.material.textured = true;
  CHECK_FALSE(render::DrawImmediate(std::array{green, invalid}));
  render::SwapImmediateDisplay();
  CHECK(Pixel(fixture.Displayed(), 20, 15) == 0xFF000000U);
  REQUIRE(render::DrawImmediate(std::array{green}));
  render::BeginImmediateDisplay();
  render::SwapImmediateDisplay();
  CHECK(Pixel(fixture.Displayed(), 20, 15) == 0xFF000000U);
  render::EndImmediateDisplay();
  CheckReleased(fixture.gpu.renderer);
}

TEST_CASE(
    "Ordinary room entry restores the owned loading strip through a heap reset",
    "[native-renderer][gpu][field-geometry][loading-strip]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const render::ScreenRect area{97, 102, 2, 1};
  std::array<std::uint16_t, 2> colors{0x001F, 0x03E0};
  render::BindLoadingPicture(area, colors);
  colors.fill(0);
  CHECK(Pixel(fixture.Displayed(), 97, 110) == 0xFF0000FFU);
  CHECK(Pixel(fixture.Displayed(), 98, 110) == 0xFF00FF00U);
  CHECK(Pixel(fixture.Displayed(), 97, 109) == 0xFF000000U);
  CHECK_THROWS_AS(render::BindLoadingPicture(area, std::span(colors).first(1)),
                  std::invalid_argument);
  field.Begin();
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 97, 224}, 0xff));
  });
  field.Begin();
  render::ComposeFieldText(1, [] {});
  CHECK(Pixel(fixture.Displayed(), 96, 110) == 0xFF0000FFU);
  CHECK(Pixel(fixture.Displayed(), 97, 110) == 0xFF000000U);
  render::ResetRoomPictures();
  CHECK(Pixel(fixture.Displayed(), 97, 110) == 0xFF0000FFU);
  field.Reset();
  CheckReleased(gpu);
}

TEST_CASE(
    "Empty transition frames retain painted pictures and never show a blank "
    "resize target",
    "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto swap = [&](int index, void (*paint)()) {
    field.Begin();
    render::ComposeFieldText(index, paint);
  };
  const auto empty = +[]() {};
  swap(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF));
  });
  swap(1, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF00));
  });
  CHECK(Pixel(fixture.Displayed(), 10, 10) == 0xFF0000FFU);
  swap(0, empty);
  CHECK(Pixel(fixture.Displayed(), 10, 10) == 0xFF00FF00U);
  swap(1, empty);
  CHECK(Pixel(fixture.Displayed(), 10, 10) == 0xFF0000FFU);
  REQUIRE(field.Reconfigure({640, 480}));
  swap(0, empty);
  CHECK(Pixel(fixture.Displayed(), 20, 20) == 0xFF0000FFU);
  field.Reset();
  CheckReleased(gpu);
}

TEST_CASE(
    "Native field triangles respect per-draw clipping and ordered overlays",
    "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  field.Begin();
  render::ComposeFieldText(0, FieldFixture::DrawClippedTriangle);
  CHECK(render::GamePages().At(4, 3) == 0);
  CHECK_FALSE(gpu.Presentation());
  field.Begin();
  render::ComposeFieldText(1, [] {});
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 3, 11) == 0xFF000000U);
  CHECK(Pixel(image, 4, 11) == 0xFF0000FFU);
  CHECK(Pixel(image, 7, 15) == 0xFF0000FFU);
  CHECK(Pixel(image, 8, 15) == 0xFF000000U);
  CHECK(Pixel(image, 6, 12) == 0xFF00FF00U);
  CHECK(Pixel(image, 10, 12) == 0xFF7B007BU);
  field.Reset();
  CheckReleased(gpu);
}

TEST_CASE(
    "Aspect changes during a logical wait take effect on the next draw list",
    "[native-renderer][gpu][aspect]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  field.Begin();
  field.FrameScene(true);
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  field.FrameScene(true);
  CHECK(render::LiveFieldSide() == 0);
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF));
  });
  FrameEdges(field, true, 1);
  CHECK(fixture.Displayed().size == render::NativeExtent{320, 240});
  FrameEdges(field, true, 0);
  CHECK(fixture.Displayed().size == render::NativeExtent{426, 240});
}

namespace {
void CheckSoftEdge(const render::NativePixels& closed) {
  REQUIRE(closed.size.width == 426);
  CHECK(Pixel(closed, 51, 60) == 0xFF000000U);
  CHECK(Pixel(closed, 60, 60) > Pixel(closed, 53, 60));
  CHECK(Pixel(closed, 60, 60) < Pixel(closed, 70, 60));
}
}  // namespace

TEST_CASE("Fixed art covers the sides on the first image after a wide shot",
          "[native-renderer][gpu][scene-framing]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  FrameEdges(field, true, 0);
  field.Begin();
  field.FrameFixedArt();
  render::ComposeFieldText(1, [] {
    render::VisitFieldPolygon(
        render::SolidRectangle({-53, 0, 426, 224}, 0xFFFFFF));
  });
  const auto wide = fixture.Displayed();
  CHECK(Pixel(wide, 33, 26) == 0xFF0000FFU);
  FrameEdges(field, true, 0);
  const auto art = fixture.Displayed();
  CheckSoftEdge(art);
  CHECK(Pixel(art, 33, 26) == 0xFF000000U);
  CHECK(Pixel(art, 392, 26) == 0xFF000000U);
}

TEST_CASE("Authored camera masks sweep on a stable wide canvas",
          "[native-renderer][gpu][aspect]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  int index = 0;
  const auto paint = [&](bool authored) {
    field.Begin();
    field.FrameScene(true, authored);
    render::ComposeFieldText(index, [] {
      render::VisitFieldPolygon(
          render::SolidRectangle({-53, 0, 426, 224}, 0xFFFFFF));
    });
    index = 1 - index;
  };
  paint(false);
  paint(true);
  const auto open = fixture.Displayed();
  REQUIRE(open.size.width == 426);
  for (int i = 0; i < 6; ++i) paint(true);
  const auto midway = fixture.Displayed();
  CHECK(Pixel(midway, 0, 60) != Pixel(open, 0, 60));
  CHECK(Pixel(midway, 51, 60) == Pixel(open, 51, 60));
  for (int i = 0; i < 7; ++i) paint(true);
  CheckSoftEdge(fixture.Displayed());
  for (int i = 0; i < 13; ++i) paint(false);
  CHECK(fixture.Displayed().rgba == open.rgba);
}

namespace {
void CheckSharpEdge(const render::NativePixels& closed,
                    const render::NativePixels& open, std::size_t side) {
  if (side) {
    CHECK(Pixel(closed, side - 1, 60) == 0xFF000000U);
    CHECK(Pixel(closed, side + 320, 60) == 0xFF000000U);
  }
  CHECK(Pixel(closed, side, 60) == Pixel(open, side, 60));
  CHECK(Pixel(closed, side + 319, 60) == Pixel(open, side + 319, 60));
}
}  // namespace

TEST_CASE("Sharp authored edges stop exactly at the original picture",
          "[native-renderer][gpu][aspect][scene-edges]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const auto aspect =
      GENERATE(render::FieldAspect::kOriginal, render::FieldAspect::k16x9,
               render::FieldAspect::k16x10, render::FieldAspect::k21x9);
  RequireSuccess(field.SetAspect(aspect));
  const auto side = static_cast<int>(aspect);
  int index = 0;
  const auto paint = [&](bool authored) {
    field.Begin();
    field.FrameScene(true, authored);
    render::ComposeFieldText(index, [] {
      const auto extra = render::LiveFieldSide();
      render::VisitFieldPolygon(render::SolidRectangle(
          {static_cast<std::int16_t>(-extra), 0,
           static_cast<std::int16_t>(320 + 2 * extra), 224},
          0xFFFFFF));
    });
    index = 1 - index;
  };
  field.SetSharpSceneEdges(true);
  paint(false);
  paint(true);
  const auto open = fixture.Displayed();
  for (int i = 0; i < 6; ++i) paint(true);
  const auto midway = fixture.Displayed();
  if (side) CHECK(Pixel(midway, 0, 60) == 0xFF000000U);
  CHECK(Pixel(midway, side, 60) == Pixel(open, side, 60));
  for (int i = 0; i < 6; ++i) paint(true);
  field.SetSharpSceneEdges(false);
  paint(true);
  CheckSharpEdge(fixture.Displayed(), open, side);
  paint(false);
  if (side) {
    CHECK(Pixel(fixture.Displayed(), side, 60) != Pixel(open, side, 60));
  }
  for (int i = 0; i < 12; ++i) paint(false);
  CHECK(fixture.Displayed().rgba == open.rgba);
}

TEST_CASE("Room reset drops a wide presentation but keeps the requested aspect",
          "[native-renderer][gpu][aspect][loading-strip]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  render::BindLoadingPicture({97, 102, 2, 1},
                             std::array<std::uint16_t, 2>{0x001F, 0x03E0});
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  REQUIRE(fixture.Displayed().size.width == 426);
  render::ResetRoomPictures();
  const auto loading = fixture.Displayed();
  REQUIRE(loading.size.width == 426);
  CHECK(Pixel(loading, 150, 110) == 0xFF0000FFU);
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  CHECK(fixture.Displayed().size.width == 426);
  field.Reset();
  CHECK_FALSE(gpu.Presentation());
  RequireSuccess(field.SetAspect(render::FieldAspect::kOriginal));
  CheckReleased(gpu);
}

namespace {
void CheckHiddenReset(render::FieldText& field, FieldFixture& fixture) {
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  const auto picture = fixture.Displayed();
  field.SetVisible(false);
  render::ResetRoomPictures();
  render::ResetRoomPictures();
  field.SetVisible(true);
  const auto loading = fixture.Displayed();
  CHECK(loading.size == picture.size);
  CHECK(std::ranges::all_of(loading.rgba,
                            [](auto p) { return p == 0xFF000000U; }));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  CHECK(fixture.Displayed().rgba == picture.rgba);
}
}  // namespace

TEST_CASE("Black room loading retains the boot picture and the next field",
          "[native-renderer][gpu][loading-strip][room-loading]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto aspect =
      GENERATE(render::FieldAspect::kOriginal, render::FieldAspect::k16x9);
  RequireSuccess(field.SetAspect(aspect));
  field.SetBlackRoomLoading(true);
  const auto x = 97 + static_cast<int>(aspect);
  const render::ScreenRect area{97, 102, 2, 1};
  const std::array<std::uint16_t, 2> colors{0x001F, 0x03E0};
  render::BindLoadingPicture(area, colors);
  render::ResetRoomPictures();
  CHECK(Pixel(fixture.Displayed(), x, 110) == 0xFF0000FFU);
  CheckHiddenReset(field, fixture);
  CHECK_THROWS_AS(render::BindLoadingPicture(area, std::span(colors).first(1)),
                  std::invalid_argument);
  field.SetBlackRoomLoading(false);
  render::ResetRoomPictures();
  CHECK(Pixel(fixture.Displayed(), x, 110) == 0xFF0000FFU);
  field.Reset();
  RequireSuccess(field.SetAspect(render::FieldAspect::kOriginal));
  CheckReleased(gpu);
}

namespace {
void CheckFittedBlit(const render::FieldWindow& view) {
  PresentationProbe probe;
  render::Device device(probe);
  const render::PresentedFrame frame{.pixels = {},
                                     .aspect = view.aspect,
                                     .native = PresentationProbe::kTarget,
                                     .vertical_inset = view.top * 6};
  CHECK(frame.Present(device, true) == render::Presentation::kPresented);
  CHECK(probe.vertical_inset == 48);
  for (const auto window :
       {render::NativeExtent{1920, 1080}, render::NativeExtent{3840, 2160}}) {
    const auto fitted =
        device.LayoutFor({view.width, view.height}, window, view.aspect);
    CHECK(fitted.destination ==
          render::NativeRect{0, 0, window.width, window.height});
  }
}
}  // namespace

TEST_CASE("16:9 Fill presents all active rows without losing either HUD edge",
          "[native-renderer][gpu][field-fit]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  RequireSuccess(field.SetAspect(render::FieldAspect::kFill16x9));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  const auto view = field.DisplayedWindow();
  const auto image = fixture.Displayed();
  CHECK(view.top == 8);
  CHECK(view.height + 2 * view.top == image.size.height);
  CHECK(view.width == image.size.width);
  CHECK(Pixel(image, 20, 26) == 0xFF0000FFU);
  CHECK(Pixel(image, 378, 26) == 0xFF00FF00U);
  CheckFittedBlit(view);
}

TEST_CASE("A live 2160-line field preserves wide logical layout and rolls back",
          "[resolution-scale][high-resolution][gpu]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  RequireSuccess(field.SetAspect(render::FieldAspect::k16x9));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  const auto base = fixture.Displayed();
  RequireSuccess(gpu.SetResolutionScale(9));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  const auto high = fixture.Displayed();
  REQUIRE(high.size == render::NativeExtent{3834, 2160});
  constexpr std::size_t kScale = 9;
  CHECK(Pixel(high, 33 * kScale, 26 * kScale) == 0xFF0000FFU);
  CHECK_FALSE(gpu.SetResolutionScale(10));
  CHECK(gpu.ResolutionScale() == 9);
  RequireSuccess(gpu.SetResolutionScale(1));
  FrameEdges(field, true, 0);
  FrameEdges(field, true, 1);
  CHECK(fixture.Displayed().rgba == base.rgba);
}

TEST_CASE(
    "Field history samples both outer bands across consecutive wide frames",
    "[native-renderer][gpu][aspect]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  RequireSuccess(field.SetAspect(render::FieldAspect::k21x9));
  FrameEdges(field, true, 0);
  field.Begin();
  field.FrameScene(true);
  render::FramebufferEffectFrame history;
  for (auto& strip : history.strips) {
    strip.origin.x = static_cast<std::int16_t>(strip.source_x);
  }
  render::QueueFieldHistory(FieldFixture::kBoundary, history);
  render::ComposeFieldText(1, [] {
    render::VisitFieldPolygon(
        render::SolidRectangle({-120, 0, 560, 224}, 0xFF0000));
    render::VisitFieldLayersAbove(std::nullopt);
  });
  FrameEdges(field, true, 0);
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 100, 26) == 0xFF7B007BU);
  CHECK(Pixel(image, 456, 26) == 0xFF7B7B00U);
}

TEST_CASE("Field feedback samples the shaded scene rather than the background",
          "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  field.Begin();
  render::QueueFieldShade(FieldFixture::kBoundary, 64);
  render::ComposeFieldText(0, [] {
    render::DrawPolygon triangle;
    triangle.corners[0] = {0, 0, 255, 0, 0};
    triangle.corners[1] = {100, 0};
    triangle.corners[2] = {0, 100};
    render::VisitFieldPolygon(triangle);
    render::VisitFieldLayersAbove(std::nullopt);
  });
  render::FramebufferEffectFrame sample;
  const bool transformed = GENERATE(false, true);
  if (transformed) {
    sample.layout = render::FramebufferEffectLayout::kTransformed;
  }
  for (std::size_t i = 0; i < sample.strips.size(); ++i) {
    auto& strip = sample.strips.at(i);
    const auto left = static_cast<std::int16_t>(
        4096 + i * render::kFramebufferEffectStripWidth);
    const auto right =
        static_cast<std::int16_t>(left + render::kFramebufferEffectStripWidth);
    strip.origin = {left, 4096};
    strip.corners = {
        {{left, 4096}, {right, 4096}, {left, 4319}, {right, 4319}}};
  }
  field.Begin();
  render::QueueFieldHistory(FieldFixture::kBoundary, sample);
  render::ComposeFieldText(1, [] {
    render::VisitFieldPolygon(
        render::SolidRectangle({0, 0, 320, 224}, 0xFF0000));
    render::VisitFieldLayersAbove(std::nullopt);
  });
  CHECK(Pixel(fixture.Displayed(), 2, 10) == 0xFF00007BU);
  const unsigned scale = GENERATE(1U, 2U);
  RequireSuccess(field.Reconfigure({320 * scale, 240 * scale}));
  field.SetVisible(false);
  const auto visible = gpu.Presentation();
  CHECK((visible && !visible->enabled));
  field.SetVisible(true);
  field.Begin();
  CHECK_FALSE(field.Reconfigure({320, 240}));
  render::ComposeFieldText(0, [] {});
  CHECK(FieldFixture::LogicalPixel(fixture.Displayed(), 2, 10) == 0xFF7B0039U);
  field.Reset();
  CheckReleased(gpu);
}

namespace {
render::NativeTargetHandle SelectedFieldTarget(
    const render::NativeRenderer& gpu) {
  const auto shown = gpu.Presentation();
  if (!shown) FAIL("lost field presentation");
  return shown->target;
}

void CheckRejectedResize(render::FieldText& field, FieldFixture& fixture) {
  auto& gpu = fixture.gpu.renderer;
  const auto before = SelectedFieldTarget(gpu);
  const auto image = fixture.Displayed();
  const auto counts = gpu.Resources();
  const auto epoch = Required(gpu.HistoryEpoch(before));
  CHECK_FALSE(field.Reconfigure({320, 480}));
  CHECK_FALSE(field.Reconfigure({320 * 52, 240 * 52}));
  CHECK(SelectedFieldTarget(gpu) == before);
  CHECK(Required(gpu.HistoryEpoch(before)) == epoch);
  CHECK(gpu.Resources().targets == counts.targets);
  CHECK(gpu.Resources().textures == counts.textures);
  CHECK(gpu.Resources().materials == counts.materials);
  CHECK(std::ranges::equal(fixture.Displayed().rgba, image.rgba));
}

void ResizeBetweenSwaps(render::FieldText& field, FieldFixture& fixture) {
  auto& gpu = fixture.gpu.renderer;
  CheckRejectedResize(field, fixture);
  auto previous = SelectedFieldTarget(gpu);
  for (const unsigned scale : {2U, 1U, 2U}) {
    const auto epoch = Required(gpu.HistoryEpoch(previous));
    REQUIRE(field.Reconfigure({320 * scale, 240 * scale}));
    CHECK_FALSE(gpu.Describe(previous));
    previous = SelectedFieldTarget(gpu);
    CHECK(Required(gpu.HistoryEpoch(previous)) == epoch + 1);
    CHECK(gpu.Resources().targets == 2);
    CHECK(FieldFixture::LogicalPixel(fixture.Displayed(), 66, 10) ==
          0xFF0000FFU);
  }
  CheckRejectedResize(field, fixture);
}
}  // namespace

TEST_CASE("Encyclopedia glyphs retain atlas rows and reject incomplete runs",
          "[native-text][gazette-overlay]") {
  auto image = std::make_shared<content::NativeImage>(FieldFixture::Font());
  image->palettes.resize(3);
  auto atlas = std::make_shared<render::TextureInstance>(
      Required(render::TextureInstance::Create(image)));
  render::TextLayout layout{
      {{content::GlyphMetric{2, 3, 10, 9, 6, true}, 0.5, 0, 15, 15, 2}},
      15,
      15};
  std::array draws{render::NativeTextDraw{&layout, -5, 4, false}};
  CHECK_FALSE(render::NativeTextGeometry(draws, atlas));
  draws[0].clip_to_viewport = true;
  const auto quads = Required(render::NativeTextGeometry(draws, atlas));
  REQUIRE(quads.size() == 1);
  const auto& quad = quads.front();
  CHECK(quad.material.native_texture ==
        render::NativeTextureMaterial{atlas, 2, render::BlendMode::kAdd});
  CHECK((quad.material.raw_texture && quad.material.semi_transparent));
  CHECK(quad.corners.front() ==
        render::DrawCorner{.x = -5, .y = 4, .u = 2, .v = 3});
  CHECK(quad.corners.back() ==
        render::DrawCorner{.x = 11, .y = 19, .u = 12, .v = 12});
  layout.glyphs.push_back(
      {content::GlyphMetric{2, 3, 10, 9, 6, true}, 0, 0, 12, 12, 3});
  CHECK_FALSE(render::NativeTextGeometry(draws, atlas));
  layout.glyphs.back().palette = 1;
  layout.glyphs.back().source.x = 5;
  CHECK_FALSE(render::NativeTextGeometry(draws, atlas));
}

TEST_CASE(
    "Encyclopedia text follows the frame and expires on reset or abandonment",
    "[native-renderer][gpu][field-geometry][gazette-overlay]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const int reset = GENERATE(0, 1, 2);
  field.Begin();
  {
    auto image = std::make_shared<content::NativeImage>(FieldFixture::Font());
    image->palettes.at(1).at(1) = 0x83E0;
    auto atlas = std::make_shared<render::TextureInstance>(
        Required(render::TextureInstance::Create(image)));
    const render::TextLayout layout{
        {{content::GlyphMetric{0, 0, 12, 12, 6, true}, 0, 0, 12, 12, 1}},
        12,
        12};
    std::array draws{render::NativeTextDraw{&layout, 14, 4, true}};
    render::QueueLiveNativeText(draws, atlas);
    draws[0].x = -10;
    render::QueueLiveNativeText(draws, atlas);
  }
  if (reset == 1) render::ResetQueuedNativeText();
  if (reset == 2) field.Begin();
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 32, 16}, 0x0000FF));
  });
  field.Begin();
  render::ComposeFieldText(1, [] {});
  const auto pixels = fixture.Displayed();
  CHECK(Pixel(pixels, 1, 12) == (reset == 0 ? 0xFF00FFFFU : 0xFF0000FFU));
  CHECK(Pixel(pixels, 2, 12) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 14, 12) == 0xFF0000FFU);
  CHECK(render::GamePages().At(1, 4) == 0);
}

TEST_CASE("An edge panel shades visible scanlines from one active picture",
          "[native-renderer][gpu][field-geometry][scroll-panel]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  field.Begin();
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 256, 4}, 0x0000FF));
    render::VisitFieldPolygon(
        render::SolidRectangle({256, 0, 64, 4}, 0xFF0000));
    auto shadow = render::SolidRectangle({254, 2, 4, 2}, 0);
    shadow.underlay =
        render::UnderlayShade{32, 8, render::ScreenRect{254, -1, 4, 3}, 256};
    render::VisitFieldPolygon(shadow);
  });
  field.Begin();
  render::ComposeFieldText(1, [] {});
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 253, 8) == 0xFF0000FFU);
  CHECK(Pixel(image, 255, 8) == 0xFF00004AU);
  CHECK(Pixel(image, 256, 8) == 0xFF00004AU);
  CHECK(Pixel(image, 257, 9) == 0xFF00005AU);
  CHECK(Pixel(image, 258, 9) == 0xFFFF0000U);
  CHECK(Pixel(image, 257, 10) == 0xFF000000U);
}

TEST_CASE(
    "Local field scissors intersect both buffers without clipping the next "
    "draw",
    "[native-renderer][gpu][field-geometry][minimap]") {
  const int index = GENERATE(0, 1);
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  field.Begin();
  render::ComposeFieldText(index, [] {
    auto quad = render::SolidRectangle({0, 0, 20, 20}, 0x0000FF);
    quad.clip = render::ScreenRect{5, 4, 3, 4};
    render::VisitFieldPolygon(quad);
    render::VisitFieldPolygon(render::SolidRectangle({9, 5, 1, 1}, 0x00FF00));
  });
  field.Begin();
  render::ComposeFieldText(1 - index, [] {});
  const auto pixels = fixture.Displayed();
  CHECK(Pixel(pixels, 4, 13) == 0xFF000000U);
  CHECK(Pixel(pixels, 5, 12) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 7, 15) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 8, 13) == 0xFF000000U);
  CHECK(Pixel(pixels, 7, 16) == 0xFF000000U);
  CHECK(Pixel(pixels, 9, 13) == 0xFF00FF00U);
}

TEST_CASE(
    "Distortion quads sample the displayed strip instead of the active buffer",
    "[native-renderer][gpu][field-geometry][bone-trail][field-history]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  field.Begin();
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(
        render::SolidRectangle({0, 0, 320, 224}, 0xFF0000));
    render::DrawPolygon red;
    red.corners = {{{64, 0, 255, 0, 0}, {120, 0}, {64, 60}, {}}};
    render::VisitFieldPolygon(red);
  });
  field.Begin();
  render::ComposeFieldText(1, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF00));
    render::DrawPolygon trail{
        .material = {.gouraud = true,
                     .textured = true,
                     .dither = false,
                     .picture =
                         render::PictureSample{render::Picture::kDisplayed,
                                               64}},
        .corner_count = 4,
        .corners = {{{10, 10, 128, 128, 128, 2, 2},
                     {18, 10, 128, 128, 128, 10, 2},
                     {10, 18, 128, 128, 128, 2, 10},
                     {18, 18, 128, 128, 128, 10, 10}}}};
    render::VisitFieldPolygon(trail);
    trail.material.picture = render::PictureSample{render::Picture::kDisplayed};
    for (auto& corner : trail.corners) corner.x += 10;
    render::VisitFieldPolygon(trail);
  });
  const unsigned scale = GENERATE(1U, 2U, 3U);
  if (scale == 2) ResizeBetweenSwaps(field, fixture);
  if (scale == 3) RequireSuccess(gpu.SetResolutionScale(scale));
  field.Begin();
  render::ComposeFieldText(0, [] {});
  const auto output = fixture.Displayed();
  CHECK(output.size == render::NativeExtent{320 * scale, 240 * scale});
  CHECK(FieldFixture::LogicalPixel(output, 11, 19) == 0xFF0000FFU);
  CHECK(FieldFixture::LogicalPixel(output, 21, 19) == 0xFFFF0000U);
  CHECK(FieldFixture::LogicalPixel(output, 19, 19) == 0xFF00FF00U);
  field.Reset();
  CheckReleased(gpu);
}

TEST_CASE("Missing field history refuses the sample, not the new picture",
          "[native-renderer][gpu][field-geometry][field-history]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  for (bool distortion : {false, true}) {
    CAPTURE(distortion);
    field.Begin();
    if (!distortion) render::QueueFieldHistory(FieldFixture::kBoundary, {});
    render::ComposeFieldText(0, [distortion] {
      render::VisitFieldPolygon(
          render::SolidRectangle({0, 0, 320, 224}, 0xFF00));
      if (!distortion) {
        render::VisitFieldLayersAbove(std::nullopt);
      } else {
        render::VisitFieldPolygon(
            {.material = {.gouraud = true,
                          .textured = true,
                          .dither = false,
                          .picture =
                              render::PictureSample{
                                  render::Picture::kDisplayed}},
             .corner_count = 4,
             .corners = {{{0, 0, 128, 128, 128},
                          {8, 0, 128, 128, 128},
                          {0, 8, 128, 128, 128},
                          {8, 8, 128, 128, 128}}}});
      }
    });
    field.Begin();
    render::ComposeFieldText(1, [] {});
    CHECK(Pixel(fixture.Displayed(), 2, 10) == 0xFF00FF00U);
    field.Reset();
    CheckReleased(gpu);
  }
}

TEST_CASE(
    "An isolated actor capture keeps empty pixels distinct from drawn black",
    "[native-renderer][gpu][field-geometry][frame-capture]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto scale = GENERATE(1U, 3U);
  RequireSuccess(gpu.SetResolutionScale(scale));
  const std::array composites{
      render::CaptureComposite{.destination = {20, 0, 16, 16}}};
  field.Begin();
  render::QueueFieldCapture(2, 1, composites);
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF00));
    render::VisitFieldLayersAbove(1);
    render::DrawPolygon triangle;
    triangle.corners[0] = {0, 0, 255, 0, 0};
    triangle.corners[1] = {10, 0};
    triangle.corners[2] = {0, 10};
    render::VisitFieldPolygon(triangle);
    render::VisitFieldPolygon(render::SolidRectangle({1, 1, 1, 1}, 0));
    render::VisitFieldLayersAbove(std::nullopt);
  });
  field.Begin();
  render::ComposeFieldText(1, [] {});
  const auto image = fixture.Displayed();
  CHECK(image.size == render::NativeExtent{320 * scale, 240 * scale});
  CHECK(FieldFixture::LogicalPixel(image, 2, 10) == 0xFF00FF00U);
  CHECK(FieldFixture::LogicalPixel(image, 22, 10) == 0xFF0000FFU);
  CHECK(FieldFixture::LogicalPixel(image, 21, 9) == 0xFF000000U);
  CHECK(FieldFixture::LogicalPixel(image, 34, 22) == 0xFF00FF00U);
  field.Reset();
  CheckReleased(gpu);
}

namespace {
struct FeedbackFrame {
  std::array<std::uint32_t, 160> slots{};
  VS::Effects::LiveScreenEffectOverlay controls{};
  void* saved_scene = render::packetScratch.ordering_table;
  VS::Effects::LiveScreenEffectOverlay* saved_overlay =
      VS::Effects::screenEffectOverlay;
  static constexpr std::size_t kScene = 18;

  FeedbackFrame() {
    VS::Legacy::ClearOTagR(slots.data(), static_cast<int>(slots.size()));
    render::packetScratch.ordering_table = slots.data() + kScene;
    VS::Effects::screenEffectOverlay = &controls;
  }
  ~FeedbackFrame() {
    static_cast<void>(render::GameFrameDrawList().Abandon());
    render::packetScratch.ordering_table = saved_scene;
    VS::Effects::screenEffectOverlay = saved_overlay;
  }
  void Submit() {
    auto& list = render::GameFrameDrawList();
    REQUIRE(list.OpenField(kScene, slots.size()));
    render::DrawPolygon source;
    source.corners[0] = {0, 0, 255, 0, 0};
    source.corners[1] = {48, 0};
    source.corners[2] = {0, 48};
    REQUIRE(list.SubmitField(source, kScene + 1));
    source.corners[0] = {0, 0, 0, 255, 0};
    source.corners[1] = {8, 0};
    source.corners[2] = {0, 8};
    REQUIRE(list.SubmitField(source, 12));
  }

  void Compose(render::FieldText& field, int index, int layer) {
    namespace sd = VS::Effects::ScreenDistortion;
    field.Begin();
    Submit();
    REQUIRE(render::GameFrameDrawList().SubmitField(
        render::SolidRectangle({0, 0, 320, 224}, 0xff0000), slots.size() - 1));
    sd::SetLiveFeedbackLayer(layer);
    if (layer < 3) {
      CHECK_FALSE(
          render::SubmitFieldCapture(layer - 3, sd::DrawFeedbackTiles()));
    }
    sd::DrawLiveFeedbackTiles();
    render::ComposeFieldText(index);
    CHECK(render::GameFrameDrawList().Close() == 0);
  }
};
}  // namespace

TEST_CASE(
    "Field feedback never captures foreground dialogue or inverts its "
    "boundaries",
    "[native-renderer][gpu][frame-capture][feedback]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  for (int index : {0, 1}) {
    for (int layer : {1, 2, 3, 110, 128}) {
      CAPTURE(index, layer);
      FeedbackFrame frame;
      frame.Compose(field, index, layer);
      field.Begin();
      render::ComposeFieldText(1 - index, [] {});
      const auto output = fixture.Displayed();
      CHECK(Pixel(output, 1, 9) == 0xFF00FF00U);
      CHECK(Pixel(output, 10, 18) == (layer > 3 ? 0xFF0000E7U : 0xFF0000FFU));
      CHECK(Pixel(output, 60, 68) == 0xFFFF0000U);
      field.Reset();
      CheckReleased(fixture.gpu.renderer);
    }
  }
}

TEST_CASE("An active picture strip samples earlier draws through its own clip",
          "[native-renderer][gpu][field-geometry][active-strip]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const int index = GENERATE(0, 1);
  field.Begin();
  render::ComposeFieldText(index, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 20, 20}, 0xFF));
    auto panel = render::SolidRectangle({4, 0, 8, 20}, 0);
    panel.material = {
        .gouraud = true,
        .textured = true,
        .dither = false,
        .picture = render::PictureSample{render::Picture::kActive}};
    panel.clip = render::ScreenRect{4, 0, 6, 20};
    for (auto& vertex : panel.corners) {
      vertex.u = static_cast<std::uint16_t>(vertex.x);
      vertex.v = static_cast<std::uint16_t>(vertex.y);
      if (vertex.x == 12) vertex.red = 128;
    }
    render::VisitFieldPolygon(panel);
    render::VisitFieldPolygon(render::SolidRectangle({7, 0, 1, 20}, 0xFF00));
  });
  field.Begin();
  render::ComposeFieldText(1 - index, [] {});
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 3, 10) == 0xFF0000FFU);
  CHECK(Pixel(image, 4, 10) == 0xFF000000U);
  CHECK(Pixel(image, 7, 10) == 0xFF00FF00U);
  CHECK(Pixel(image, 8, 10) == 0xFF00007BU);
  CHECK(Pixel(image, 10, 10) == 0xFF0000FFU);
  field.Reset();
  CheckReleased(fixture.gpu.renderer);
}

TEST_CASE("Model slide shading captures and modulates just the selected strip",
          "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  field.Begin();
  CHECK_THROWS_AS(
      render::QueueFieldGradient(FieldFixture::kBoundary, 310, 11, 0, 128),
      std::invalid_argument);
  render::QueueFieldGradient(FieldFixture::kBoundary, 4, 8, 0, 128);
  render::ComposeFieldText(0, [] {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF));
    render::VisitFieldLayersAbove(std::nullopt);
  });
  field.Begin();
  render::ComposeFieldText(1, [] {});
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 3, 10) == 0xFF0000FFU);
  CHECK(Pixel(image, 4, 10) == 0xFF000000U);
  CHECK(Pixel(image, 8, 10) == 0xFF00007BU);
  CHECK(Pixel(image, 12, 10) == 0xFF0000FFU);
  field.Reset();
  CheckReleased(gpu);
}

TEST_CASE("An invalid draw scissor cannot escape the enclosing frame",
          "[native-renderer][gpu][field-geometry]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(gpu.CreateMaterial({}));
  const auto vertices = Quad(0, 0, 8, 8, {255, 255, 255});
  RequireSuccess(
      gpu.BeginFrame(target, {.clip = render::NativeRect{2, 2, 4, 4}}));
  CHECK_FALSE(
      gpu.Submit(material, vertices, {}, render::NativeRect{1, 2, 1, 1}));
  CHECK_FALSE(
      gpu.Submit(material, vertices, {}, render::NativeRect{5, 4, 2, 1}));
  RequireSuccess(
      gpu.Submit(material, vertices, {}, render::NativeRect{2, 2, 1, 1}));
  CHECK(Required(gpu.EndFrame()).draws == 1);
  const auto image = Required(gpu.Readback(target));
  CHECK(Pixel(image, 2, 2) == 0xFFFFFFFFU);
  CHECK(Pixel(image, 3, 2) == 0xFF000000U);
}

TEST_CASE("Field text reaches the displayed target below later UI fragments",
          "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  {
    render::FieldText field(gpu);
    const auto font = fixture.Font();
    field.BindFont(font, font);
    fixture.Queue(field);
    fixture.Present(field);
    const auto image = fixture.Displayed();
    const std::array expected{0xFF00FF00U, 0xFF0000FFU, 0xFF007B7BU,
                              0xFF0000FFU, 0xFF000000U, 0xFFFF0000U};
    for (std::size_t i = 0; i < expected.size(); ++i) {
      CHECK(Pixel(image, 2 + i, 12) == expected.at(i));
    }
    CHECK(render::GamePages().At(2, 4) == 0);
    field.Reset();
    CHECK_FALSE(gpu.Presentation());
    CHECK(gpu.Resources().targets == 0);
  }
  CheckReleased(gpu);
}

namespace {
std::size_t PromptOffset(std::size_t cell, const content::NativeImage& font) {
  return (cell / 21 * font.width + cell % 21) * 12;
}

content::BattleImages PromptImages() {
  auto images = hud_rendering_fixture::Artwork();
  auto& font = images.images.at(
      static_cast<std::size_t>(content::SystemImage::kPrimaryFont));
  const auto key = content::VariableFontCell("C");
  if (!key) FAIL("missing C glyph");
  font.indices.at(PromptOffset(*key, font)) = 1;
  font.indices.at(PromptOffset(*key, font) + std::size_t{3} * font.width) = 12;
  font.palettes.at(9).at(1) = 0x03E0;
  font.palettes.at(9).at(2) = 0x001F;
  return images;
}
}  // namespace

TEST_CASE("Prompt cells follow the active binding in glyph and row draws",
          "[native-renderer][gpu][device-prompts]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const auto images = PromptImages();
  const auto& font = images.Get(content::SystemImage::kPrimaryFont);
  const auto circle = content::VariableFontCell("{btn:circle}");
  if (!circle) FAIL("missing Circle glyph");
  const auto offset = PromptOffset(*circle, font);
  field.BindInterface(images);
  field.BindFont(font, font);
  VS::Input::InputSystem input;
  const auto sample = render::VariableGlyphSample({}, *circle);
  if (!sample) FAIL("missing Circle sample");
  for (const bool active : {true, false, true}) {
    input.EnableDevicePrompts(active);
    field.Begin();
    const auto atlas = field.Art().Material(sample->sheet, sample->palette);
    CHECK(atlas.texture->Image().indices.at(offset + 3) == (active ? 1 : 2));
    const auto badges = field.Art().Material(render::InterfaceSheet::kHud,
                                             render::InterfacePalette::kBadge);
    constexpr std::size_t kInkOffset = 133 * 256 + 37;
    const auto& hud = images.Get(content::SystemImage::kHud);
    CHECK(badges.texture->Image().indices.at(kInkOffset) ==
          (active ? 12 : hud.indices.at(kInkOffset)));
    render::TextLayout layout;
    layout.glyphs.push_back(
        {{sample->uv & 255, sample->uv >> 8, 12, 12, 12}, 0, 0, 12, 12, 1});
    render::QueueInformationGlyphs(fixture.kBoundary, layout, 20, 4,
                                   {0, 4, 128});
    fixture.Present(field);
    CHECK(Pixel(fixture.Displayed(), 23, 12) ==
          (active ? 0xFF00FF00U : 0xFF0000FFU));
    field.Reset();
  }
  CHECK(font.indices.at(offset) == 2);
}

TEST_CASE("Immediate file overlays reach the field buffer awaiting display",
          "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const auto font = fixture.Font();
  field.BindFont(font, font);
  fixture.Queue(field);
  render::ComposeFieldText(0,
                           [] { render::VisitFieldLayersAbove(std::nullopt); });
  field.Begin();
  REQUIRE(render::DrawImmediate(
      std::array{render::SolidRectangle({20, 4, 1, 1}, 0xff0000),
                 render::SolidRectangle({3, 4, 1, 1}, 0),
                 FieldFixture::TintPixel(4, 0xff)}));
  render::ComposeFieldText(1, [] {});
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 2, 12) == 0xFF00FF00U);
  CHECK(Pixel(image, 3, 12) == 0xFF000000U);
  CHECK(Pixel(image, 4, 12) == 0xFF007B7BU);
  CHECK(Pixel(image, 20, 12) == 0xFFFF0000U);
  CHECK(render::GamePages().At(2, 4) == 0);
}

TEST_CASE("A pending field buffer retains its font but not across reset",
          "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  auto font = fixture.Font();
  field.BindFont(font, font);
  const auto prepare = [&] {
    fixture.Queue(field);
    render::ComposeFieldText(
        0, [] { render::VisitFieldLayersAbove(std::nullopt); });
  };
  const auto show = [&] {
    field.Begin();
    render::ComposeFieldText(1, [] {});
  };
  prepare();
  font.palettes.at(9).at(1) = 0x001F;
  field.BindFont(font, font);
  show();
  CHECK(Pixel(fixture.Displayed(), 2, 12) == 0xFF00FF00U);
  prepare();
  show();
  CHECK(Pixel(fixture.Displayed(), 2, 12) == 0xFF0000FFU);
  prepare();
  field.Reset();
  render::GamePages().Fill({2, 4, 1, 1}, 0, 0, 255);
  show();
  CHECK_FALSE(fixture.gpu.renderer.Presentation());
  CHECK(fixture.gpu.renderer.Resources().targets == 0);
}

TEST_CASE("Feathered row clipping preserves the original scanline intensities",
          "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  auto font = fixture.Font();
  font.palettes.at(8).at(1) = 0x801F;
  field.BindFont(font, font);
  field.Begin();
  render::TextLayout layout;
  layout.glyphs.push_back({{0, 0, 12, 12, 6}, 0, 0, 12, 12, 0});
  render::QueueRowGlyphs(FieldFixture::kBoundary, layout, 80, 20,
                         render::RowFade::kIn);
  render::QueueRowGlyphs(FieldFixture::kBoundary, layout, 100, 20,
                         render::RowFade::kOut);
  render::QueueRowGlyphs(FieldFixture::kBoundary, layout, 120, -3,
                         render::RowFade::kIn);
  render::QueueRowGlyphs(FieldFixture::kBoundary, layout, 140, 218,
                         render::RowFade::kOut);
  fixture.Present(field, 0xff0000);
  const auto image = fixture.Displayed();
  for (std::size_t i = 0; i < 12; ++i) {
    const auto red = (31U * (i + 1) * 8) >> 7;
    const auto color = 0xFFFF0000U | (red << 3) | (red >> 2);
    CHECK(Pixel(image, 80, 28 + i) == color);
    CHECK(Pixel(image, 100, 39 - i) == color);
    if (i >= 3) CHECK(Pixel(image, 120, 5 + i) == color);
    if (i >= 6) CHECK(Pixel(image, 140, 237 - i) == color);
  }
  CHECK(Pixel(image, 120, 7) == 0xFF000000U);
  CHECK(Pixel(image, 140, 232) == 0xFF000000U);
}

TEST_CASE(
    "Cancelled field runs and invalid font replacement leave no stale text",
    "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto font = fixture.Font();
  field.BindFont(font, font);
  fixture.Queue(field);
  field.Reset();
  auto broken = font;
  broken.palettes.resize(9);
  REQUIRE_THROWS_AS(field.BindFont(font, broken), std::runtime_error);
  CHECK(gpu.Resources().textures == 4);
  fixture.Queue(field);
  REQUIRE_THROWS_AS(render::ComposeFieldText(0, [] {}), std::runtime_error);
  CHECK_FALSE(gpu.FrameOpen());
  fixture.Queue(field);
  REQUIRE_THROWS_AS(
      render::ComposeFieldText(0,
                               [] {
                                 render::VisitFieldLayersAbove(std::nullopt);
                                 throw std::runtime_error("cancelled walk");
                               }),
      std::runtime_error);
  render::GamePages().Fill({2, 4, 1, 1}, 0, 0, 0);
  fixture.Queue(field);
  fixture.Present(field);
  CHECK(gpu.Presentation().has_value());
}

TEST_CASE("A scaled viewport samples only the requested atlas cell",
          "[native-renderer][gpu][native-ui-text]") {
  GpuFixture fixture;
  const bool blend = GENERATE(false, true);
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{12, 8}, {4, 2}}));
  const std::array colors{0xFF0000FFU, 0xFF00FF00U, 0xFFFF0000U};
  const auto texture = Required(renderer.CreateTexture({{3, 1}, colors, {}}));
  const std::array palettes{Required(renderer.CreateMaterial(
      {.texture = texture,
       .blend = render::BlendMode::kAdd,
       .blend_coverage = render::NativeBlendCoverage::kAll,
       .translucent = blend,
       .raw_texture = true}))};
  render::TextLayout text;
  text.glyphs.push_back({{1, 0, 1, 1, 1}, 0, 0, 1, 1, 0});
  const render::NativeColor clear{0, 0,
                                  static_cast<std::uint8_t>(blend ? 255 : 0)};
  REQUIRE(renderer.BeginFrame(
      target, {.clear = clear, .viewport = render::NativeRect{2, 2, 8, 4}}));
  REQUIRE(renderer.SubmitText(text, 1, 0, palettes));
  REQUIRE(renderer.EndFrame());
  std::vector<std::uint32_t> expected(std::size_t{12} * 8,
                                      blend ? 0xFFFF0000U : 0xFF000000U);
  for (const auto row : {2, 3}) {
    for (const auto column : {4, 5}) {
      expected.at(row * 12 + column) = blend ? 0xFFFFFF00U : 0xFF00FF00U;
    }
  }
  CHECK(Required(renderer.Readback(target)).rgba == expected);
}

void CheckLootRowPixels(const render::NativePixels& pixels) {
  // The stock row gradient has zero red, so the captured red channel isolates
  // the glyphs in both the selected and idle rows.
  std::vector<std::uint8_t> red;
  bool additive = true;
  for (std::size_t y = 98; y < 110; ++y) {
    for (std::size_t x = 30; x < 90; ++x) {
      const auto pixel = Pixel(pixels, x, y);
      red.push_back(static_cast<std::uint8_t>(pixel));
      const unsigned level = red.back() >> 3;
      additive = additive && ((pixel >> 11) & 31) == std::min(31U, 6 + level) &&
                 ((pixel >> 19) & 31) == std::min(31U, 11 + level);
    }
  }
  CHECK(VS::Core::Sha256Hex(std::as_bytes(std::span(red))) ==
        "ea950e9f96b7a33f05f49128da09e1b954f50b0fc2a0afd920cf3dd393b35860");
  CHECK(additive);
  const auto visible = [&](std::size_t row) {
    return std::ranges::any_of(
        std::span(pixels.rgba).subspan(row * 320, std::size_t{12} * 320),
        [](auto pixel) { return pixel != 0xFF5A3100U; });
  };
  CHECK(visible(192));
  CHECK(visible(204));
}

void DrawLootText(const content::NativeImage& image,
                  const render::TextLayout& name,
                  const render::TextLayout& help) {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{320, 224}, {320, 224}}));
  const auto atlas = Required(renderer.CreateTexture(image));
  const std::array palettes{
      Required(renderer.CreateMaterial({.texture = atlas,
                                        .blend = render::BlendMode::kAdd,
                                        .translucent = true}))};
  REQUIRE(
      renderer.BeginFrame(target, {.clear = render::NativeColor{0, 48, 88}}));
  REQUIRE(renderer.SubmitText(name, 30, 98, palettes, {0, 2, 0}));
  REQUIRE(renderer.SubmitText(help, 16, 192, palettes, {0, 0, 0}));
  CHECK(Required(renderer.EndFrame()).draws ==
        name.glyphs.size() + help.glyphs.size());
  CheckLootRowPixels(Required(renderer.Readback(target)));
}

TEST_CASE("An item name and help draw by text identity without a page surface",
          "[native-renderer][gpu][native-ui-text][extract]") {
  if (!std::filesystem::exists("Native\\data\\files.tsv")) {
    SKIP("No extracted data");
  }
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  if (!store || !store->Items() || !store->SaveText()) {
    FAIL("Missing native item text");
  }
  const auto& assets = *store->SaveText();
  const auto ref = store->Items()->Find("consumable.vera-bulb");
  const auto* item = ref ? store->Items()->Get(*ref) : nullptr;
  if (!item) FAIL("Missing stock loot definition");
  const auto layout = [&](const std::string& id, render::TextBox box) {
    return Required(render::LayoutNativeText(Required(assets.catalog.Find(id)),
                                             assets.font, box));
  };
  const auto window = Required(render::LayoutNativeTextRow(
      Required(assets.catalog.Find(item->name)), assets.font, 146, 0, 0));
  REQUIRE(window.next_token == 0);
  DrawLootText(assets.atlas.image, window.layout,
               layout(item->help, {304, 24, 1}));
}

void CheckInvalidSecondGlyph(
    render::NativeRenderer& renderer, render::TextLayout& text,
    std::span<const render::NativeMaterialHandle> palettes) {
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  auto& last = text.glyphs.back();
  last.palette = 0;
  last.source.x = 7;
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  last.source.x = 0;
  last.width = std::numeric_limits<double>::infinity();
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  last.width = 2;
}

TEST_CASE("A bad later glyph rolls back only its run, including on reentry",
          "[native-renderer][gpu][native-ui-text]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto texture = Required(renderer.CreateTexture(Pattern()));
  const auto material = Required(renderer.CreateMaterial({.texture = texture}));
  const std::array palettes{material};
  render::TextLayout text;
  text.glyphs = {{{0, 0, 2, 2, 2}, 0, 0, 2, 2, 0},
                 {{0, 0, 2, 2, 2}, 2, 0, 2, 2, 1}};
  REQUIRE(renderer.BeginFrame(target));
  REQUIRE(renderer.Submit(material, Quad(0, 0, 2, 2)));
  CheckInvalidSecondGlyph(renderer, text, palettes);
  REQUIRE(renderer.SubmitText(text, 0, 0, palettes));
  CHECK(Required(renderer.EndFrame()).draws == 3);
  REQUIRE(renderer.DestroyMaterial(material));
  REQUIRE(renderer.BeginFrame(target));
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  CHECK(Required(renderer.EndFrame()).draws == 0);
}

TEST_CASE(
    "Palette animation shares indices without recoloring the displayed plan",
    "[native-renderer][gpu][field-palette]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  render::FieldGeometry field(gpu);
  const auto target = Required(gpu.CreateTarget({{8, 8}, {8, 8}}));
  auto image = std::make_shared<content::NativeImage>();
  image->width = image->height = 8;
  image->depth = content::ImageDepth::kIndexed8;
  image->indices.assign(64, 255);
  image->palettes.emplace_back(256, 0x001F);
  auto source = std::make_shared<render::TextureInstance>(
      Required(render::TextureInstance::Create(image)));
  auto material =
      ReferencePolygon(source, render::BlendMode::kAdd, true, false).material;
  field.Begin(true);
  const auto red = field.Bind(material, false);
  REQUIRE(source->UpdatePalette(0, 255, std::array<std::uint16_t, 1>{0x83E0}));
  field.Begin(true);
  const auto green = field.Bind(material, false);
  CHECK(gpu.Resources().textures == 1);
  RequireSuccess(
      gpu.BeginFrame(target, {.clear = render::NativeColor{0, 0, 255}}));
  RequireSuccess(gpu.Submit(red, Quad(0, 0, 4, 8)));
  RequireSuccess(gpu.Submit(green, Quad(4, 0, 4, 8)));
  REQUIRE(gpu.EndFrame());
  const auto pixels = Required(gpu.Readback(target));
  CHECK(Pixel(pixels, 1, 1) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 6, 1) == 0xFFFFFF00U);
  field.Reset();
  CHECK(gpu.Resources().textures == 0);
}

TEST_CASE("Native GPU ordering uses layer depth sequence and stable ties",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  REQUIRE(renderer.BeginFrame(target));
  REQUIRE(renderer.Submit(material, Quad(0, 0, 8, 8, {255, 0, 0}), {1, 0, 0}));
  REQUIRE(renderer.Submit(material, Quad(0, 0, 8, 8, {0, 255, 0}), {0, 0, 9}));
  REQUIRE(renderer.Submit(material, Quad(0, 0, 8, 8, {0, 0, 255}), {1, 5, 9}));
  REQUIRE(
      renderer.Submit(material, Quad(0, 0, 8, 8, {255, 255, 0}), {1, 0, -1}));
  REQUIRE(
      renderer.Submit(material, Quad(0, 0, 8, 8, {0, 255, 255}), {1, 0, 0}));
  CHECK(Required(renderer.EndFrame()).draws == 5);
  CHECK(Pixel(Required(renderer.Readback(target)), 3, 3) == 0xFFFFFF00U);
}

TEST_CASE(
    "Native GPU blend and texel rules match the selected fidelity baseline",
    "[native-renderer][gpu]") {
  const auto blend =
      GENERATE(render::BlendMode::kAverage, render::BlendMode::kAdd,
               render::BlendMode::kSubtract, render::BlendMode::kAddQuarter);
  const bool raw = GENERATE(false, true);
  const bool gouraud = GENERATE(false, true);
  const bool folded = GENERATE(false, true);
  CAPTURE(blend, raw, gouraud, folded);
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto image = std::make_shared<content::NativeImage>(Pattern());
  const auto texture = Required(renderer.CreateTexture(*image));
  const auto material = Required(renderer.CreateMaterial(
      {.texture = texture,
       .blend = blend,
       .shading = gouraud ? render::NativeShading::kGouraud
                          : render::NativeShading::kFlat,
       .translucent = true,
       .raw_texture = raw,
       .dither = !raw}));
  const auto target = Required(renderer.CreateTarget({{32, 24}, {32, 24}}));
  const auto reference_texture = std::make_shared<render::TextureInstance>(
      Required(render::TextureInstance::Create(image)));
  auto polygon = ReferencePolygon(reference_texture, blend, raw, gouraud);
  if (folded) polygon.corners[3] = polygon.corners[0];
  REQUIRE(
      renderer.BeginFrame(target, {.clear = render::NativeColor{40, 56, 72}}));
  REQUIRE(renderer.Submit(material, NativeVertices(polygon)));
  REQUIRE(renderer.EndFrame());
  CHECK(Required(renderer.Readback(target)).rgba ==
        ReferencePixels(polygon, !raw));
}

TEST_CASE(
    "Projected quads round halfway texels and tints toward the next value",
    "[native-renderer][gpu][projected]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto image = std::make_shared<content::NativeImage>(Pattern());
  const auto texture = Required(renderer.CreateTexture(*image));
  const auto material = Required(
      renderer.CreateMaterial({.texture = texture,
                               .shading = render::NativeShading::kGouraud,
                               .translucent = true,
                               .dither = true}));
  const auto target = Required(renderer.CreateTarget({{32, 24}, {32, 24}}));
  const auto source = std::make_shared<render::TextureInstance>(
      Required(render::TextureInstance::Create(image)));
  auto polygon =
      ReferencePolygon(source, render::BlendMode::kAverage, false, true);
  polygon.corners = {{{1, 2, 255, 255, 255, 0, 0},
                      {23, 3, 0, 0, 0, 7, 0},
                      {1, 19, 255, 255, 255, 0, 7},
                      {29, 19, 0, 0, 0, 7, 7}}};
  for (int right = 20; right <= 31; ++right) {
    CAPTURE(right);
    polygon.corners[1].x = static_cast<std::int16_t>(right);
    RequireSuccess(renderer.BeginFrame(
        target, {.clear = render::NativeColor{40, 56, 72}}));
    RequireSuccess(renderer.Submit(material, NativeVertices(polygon)));
    REQUIRE(renderer.EndFrame());
    const auto actual = Required(renderer.Readback(target));
    CHECK(std::ranges::equal(actual.rgba, ReferencePixels(polygon, true)));
  }
}

TEST_CASE("Native lines keep both endpoints and the original signed gradient",
          "[native-renderer][gpu][field-lines]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto material = Required(
      renderer.CreateMaterial({.blend = render::BlendMode::kAddQuarter,
                               .shading = render::NativeShading::kGouraud,
                               .translucent = true,
                               .dither = true}));
  const auto target = Required(renderer.CreateTarget({{32, 24}, {32, 24}}));
  constexpr std::array<std::array<int, 2>, 9> kEnds{{{16, 12},
                                                     {16, 0},
                                                     {3, 12},
                                                     {26, 17},
                                                     {6, 17},
                                                     {11, 2},
                                                     {21, 2},
                                                     {-10, 25},
                                                     {44, -2}}};
  for (const auto& [x, y] : kEnds) {
    CAPTURE(x, y);
    const std::array<render::NativeVertex, 2> line{
        {{16, 12, 0, 0, {96, 96, 128}},
         {static_cast<float>(x), static_cast<float>(y), 0, 0, {32, 32, 100}}}};
    RequireSuccess(renderer.BeginFrame(
        target, {.clear = render::NativeColor{40, 56, 72}}));
    RequireSuccess(renderer.Submit(material, line));
    REQUIRE(renderer.EndFrame());
    render::PageSpace reference;
    reference.Fill({0, 0, 32, 24}, 40, 56, 72);
    reference.SetDrawArea(0, 0, 31, 23);
    reference.Execute(std::array{0xE1000260U});
    const auto end =
        static_cast<std::uint32_t>(y) << 16 | static_cast<std::uint16_t>(x);
    reference.Execute(std::array{0x52806060U, 0x000C0010U, 0x00642020U, end});
    const auto actual = Required(renderer.Readback(target));
    CHECK(std::ranges::equal(actual.rgba, VisibleReference(reference)));
  }
}

TEST_CASE("Native GPU images and targets exceed page-space coordinate widths",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  std::vector<std::uint32_t> colors(300, 0xFF0000FFU);
  colors.back() = 0xFFFF0000U;
  const auto texture = Required(renderer.CreateTexture({{300, 1}, colors, {}}));
  const auto material = Required(
      renderer.CreateMaterial({.texture = texture, .raw_texture = true}));
  const auto target = Required(renderer.CreateTarget({{1536, 16}, {1536, 16}}));
  Paint(renderer, target, material, Quad(1100, 3, 300, 1));
  const auto pixels = Required(renderer.Readback(target));
  CHECK(Pixel(pixels, 1100, 3) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 1399, 3) == 0xFFFF0000U);
  CHECK(Pixel(pixels, 1400, 3) == 0xFF000000U);
}

TEST_CASE("Native GPU bounds refuse changes without losing the current frame",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  CHECK_FALSE(renderer.CreateTarget({{0, 8}, {8, 8}}));
  CHECK_FALSE(
      renderer.BeginFrame(target, {.clip = render::NativeRect{7, 0, 2, 8}}));
  REQUIRE(renderer.BeginFrame(target));
  CHECK_FALSE(renderer.DestroyTarget(target));
  auto vertices = Quad(0, 0, 8, 8);
  vertices[0].x = std::numeric_limits<float>::quiet_NaN();
  CHECK_FALSE(renderer.Submit(material, vertices));
  CHECK_FALSE(renderer.Readback(target));
  renderer.AbortFrame();
  CHECK(Pixel(Required(renderer.Readback(target)), 0, 0) == 0xFF000000U);
}

TEST_CASE(
    "Native GPU capture owns pixels across target redraw and resource reuse",
    "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto plain = Required(renderer.CreateMaterial({}));
  Paint(renderer, target, plain, Quad(0, 0, 8, 8, {255, 0, 0}));
  const auto capture = Required(renderer.Capture(target, {2, 2, 4, 4}));
  const auto captured = Required(
      renderer.CreateMaterial({.texture = capture, .raw_texture = true}));
  Paint(renderer, target, plain, Quad(0, 0, 8, 8, {0, 255, 0}));
  Paint(renderer, target, captured, Quad(0, 0, 4, 4));
  CHECK(Pixel(Required(renderer.Readback(target)), 1, 1) == 0xFF0000FFU);
  REQUIRE(renderer.DestroyTexture(capture));
  REQUIRE(renderer.BeginFrame(target));
  CHECK_FALSE(renderer.Submit(captured, Quad(0, 0, 4, 4)));
  renderer.AbortFrame();
  REQUIRE(renderer.Reset());
  CHECK_FALSE(renderer.Describe(target));
  CHECK(Required(renderer.CreateTarget({{8, 8}, {8, 8}})) != target);
}

TEST_CASE("Native GPU target reconfiguration retains valid state on failure",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  Paint(renderer, target, material, Quad(0, 0, 8, 8, {0, 0, 255}));
  REQUIRE(renderer.SelectPresentation(target));
  const auto original = target;
  CHECK_FALSE(renderer.Reconfigure(target, {{0, 16}, {8, 8}}));
  CHECK(target == original);
  CHECK(Required(renderer.HistoryEpoch(target)) == 1);
  CHECK(Pixel(Required(renderer.Readback(target)), 7, 7) == 0xFFFF0000U);
  const auto presentation = renderer.Presentation();
  if (!presentation) FAIL("reconfiguration lost the selected presentation");
  CHECK(presentation->target == target);
  CHECK(renderer.Resources().targets == 1);
}

TEST_CASE(
    "Native GPU repeated reconfiguration invalidates old target histories",
    "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  Paint(renderer, target, material, Quad(0, 0, 8, 8, {0, 0, 255}));
  std::uint64_t epoch = 1;
  for (const std::uint32_t side : {16U, 8U, 16U}) {
    const auto old = target;
    REQUIRE(renderer.Reconfigure(target, {{side, side}, {8, 8}}));
    CHECK_FALSE(renderer.Describe(old));
    CHECK(Required(renderer.HistoryEpoch(target)) == ++epoch);
    CHECK(Pixel(Required(renderer.Readback(target)), side - 1, side - 1) ==
          0xFFFF0000U);
    CHECK(renderer.Resources().targets == 1);
  }
}

TEST_CASE("Native GPU logical coordinates respect viewport origin and clipping",
          "[native-renderer][gpu]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{32, 24}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  RequireSuccess(
      renderer.BeginFrame(target, {.viewport = render::NativeRect{4, 3, 16, 16},
                                   .clip = render::NativeRect{6, 5, 10, 10}}));
  RequireSuccess(renderer.Submit(material, Quad(0, 0, 8, 8, {255, 0, 0})));
  REQUIRE(renderer.EndFrame());
  const auto pixels = Required(renderer.Readback(target));
  CHECK(Pixel(pixels, 5, 5) == 0xFF000000U);
  CHECK(Pixel(pixels, 6, 5) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 15, 14) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 16, 14) == 0xFF000000U);
  CHECK(Pixel(pixels, 6, 15) == 0xFF000000U);
}

TEST_CASE("Disjoint blends stop sharing at any earlier hit or opaque draw",
          "[native-renderer][gpu][blend-footprint]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{32, 8}, {32, 8}}));
  const auto add = Required(gpu.CreateMaterial(
      {.blend = render::BlendMode::kAdd, .translucent = true}));
  const auto replace = Required(gpu.CreateMaterial({}));
  RequireSuccess(gpu.BeginFrame(target));
  RequireSuccess(gpu.Submit(add, Quad(1, 1, 6, 6, {255, 0, 0})));
  RequireSuccess(gpu.Submit(add, Quad(20, 1, 6, 6, {0, 255, 0})));
  RequireSuccess(gpu.Submit(add, Quad(4, 1, 6, 6, {0, 0, 255})));
  RequireSuccess(gpu.Submit(replace, Quad(20, 1, 4, 4, {255, 0, 0})));
  RequireSuccess(gpu.Submit(add, Quad(20, 1, 4, 4, {0, 255, 0})));
  REQUIRE(gpu.EndFrame());
  const auto pixels = Required(gpu.Readback(target));
  CHECK(Pixel(pixels, 5, 3) == 0xFFFF00FFU);
  CHECK(Pixel(pixels, 8, 3) == 0xFFFF0000U);
  CHECK(Pixel(pixels, 21, 3) == 0xFF00FFFFU);
  CHECK(Pixel(pixels, 25, 3) == 0xFF00FF00U);
}

TEST_CASE("Clipped translucent strips read the preceding scaled triangle",
          "[native-renderer][gpu][blend-footprint]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto target = Required(gpu.CreateTarget({{32, 24}, {8, 8}}));
  const auto add = Required(gpu.CreateMaterial(
      {.blend = render::BlendMode::kAdd, .translucent = true}));
  const render::NativeRect view{4, 3, 24, 16};
  const render::NativeRect clip{7, 6, 18, 10};
  const std::array<render::NativeVertex, 3> triangle{
      {{8, 8, 0, 0, {255, 0, 0}}, {8, -2}, {-2, 8}}};
  const std::array<render::NativeVertex, 4> strip{
      {{7.75f, 6.75f, 0, 0, {0, 255, 0}}, {0, -1}, {7.75f, 9}, {0, 1.25f}}};
  RequireSuccess(
      gpu.BeginFrame(target, {.clear = render::NativeColor{0, 0, 255},
                              .viewport = view,
                              .clip = clip}));
  RequireSuccess(gpu.Submit(add, triangle));
  RequireSuccess(gpu.Submit(add, strip));
  REQUIRE(gpu.EndFrame());
  const auto pixels = Required(gpu.Readback(target));
  CHECK(Pixel(pixels, 10, 7) == 0xFFFFFF00U);
  CHECK(Pixel(pixels, 20, 14) == 0xFFFFFFFFU);
  CHECK(Pixel(pixels, 24, 9) == 0xFFFF00FFU);
  CHECK(Pixel(pixels, 25, 15) == 0xFFFF0000U);
  CHECK(Pixel(pixels, 20, 16) == 0xFFFF0000U);
}

namespace {
title::TitleImageLoader MenuImages() {
  return [](std::string_view id)
             -> std::expected<content::NativeImage, std::string> {
    const auto* spec = content::TitleImageById(id);
    if (!spec) return std::unexpected("unknown title image");
    content::NativeImage image;
    image.depth = spec->depth;
    image.width = spec->width;
    image.height = spec->height;
    image.texels.resize(std::size_t{image.width} * image.height);
    if (id == "image.title.background") {
      image.texels.at(std::size_t{480} * image.width + 64) = 0x0021;
    } else {
      image.texels.at(192) = 0x7C00;
      image.texels.at(352) = 0x03E0;
    }
    return image;
  };
}

void CheckMenuSources(title::MenuScene& scene) {
  std::vector<std::uint16_t> pixels(std::size_t{160} * 64);
  scene.Read(title::MenuPlane::kUpperStrip, pixels);
  CHECK(pixels.front() == 0x7C00);
  scene.Read(title::MenuPlane::kLowerStrip, pixels);
  CHECK(pixels.front() == 0x03E0);
  pixels.assign(std::size_t{180} * 24, 0x1234);
  scene.Update(title::MenuPlane::kCopyright, pixels);
  pixels.resize(std::size_t{160} * 128);
  scene.Read(title::MenuPlane::kBackdrop, pixels);
  constexpr auto kOverlap = std::size_t{160} * 120;
  CHECK(pixels.at(kOverlap - 1) == 0);
  CHECK(pixels.at(kOverlap) == 0x1234);
  CHECK(pixels.back() == 0x1234);
}
}  // namespace

TEST_CASE(
    "Native title blends owned strip and copyright planes and recolors labels",
    "[native-renderer][gpu][title-scene]") {
  GpuFixture fixture;
  auto& gpu = fixture.renderer;
  const auto pages = render::GamePages().Pixels();
  const std::vector<std::uint16_t> original(pages.begin(), pages.end());
  for (int pass = 0; pass < 2; ++pass) {
    title::MenuScene scene(gpu, MenuImages());
    scene.Present(true);
    CheckMenuSources(scene);
    const auto shown = gpu.Presentation();
    if (!shown) FAIL("missing title menu target");
    scene.SetPalette(0, {0, 0x801F, 0x83E0});
    const title::MenuSprite row{
        title::MenuPart::kText, 0, 192, 304, 0, 0, 128, 1, 128};
    scene.Submit(row);
    scene.FinishField();
    const auto first = Required(gpu.Readback(shown->target));
    CHECK(Pixel(first, 192, 304) == 0xFF0000FFU);
    CHECK(Pixel(first, 193, 304) == 0xFF00FF00U);
    scene.SetPalette(0, {0, 0xFC00, 0x83E0});
    scene.Submit(row);
    scene.FinishField();
    CHECK(Pixel(Required(gpu.Readback(shown->target)), 192, 304) ==
          0xFFFF0000U);
    scene.Submit(row);
  }
  CHECK_FALSE(gpu.FrameOpen());
  CHECK(std::ranges::equal(original, render::GamePages().Pixels()));
  CheckReleased(gpu);
}

TEST_CASE("Native GPU logo pixels match the isolated compatibility renderer",
          "[native-renderer][gpu][title-logos]") {
  GpuFixture fixture;
  const auto art = VS::test_support::ConvertTitleArt(
      VS::test_support::SyntheticTitleModule());
  const auto loader =
      title::ManifestTitleImageLoader(art.manifest, art.Reader());
  LogoReference reference(loader);
  for (const auto logo : {title::Logo::kPublisher, title::Logo::kDeveloper}) {
    for (const auto brightness : {0, 4, 64, 92, 128}) {
      CAPTURE(logo, brightness);
      title::TitleLogos scene(fixture.renderer);
      RequireSuccess(scene.Load(loader));
      RequireSuccess(scene.Draw(logo, static_cast<std::uint8_t>(brightness)));
      RequireSuccess(scene.Present(0));
      const auto shown = fixture.renderer.Presentation();
      if (!shown) FAIL("logo target is not selected");
      CHECK(Required(fixture.renderer.Readback(shown->target)).rgba ==
            reference.Draw(logo, static_cast<std::uint8_t>(brightness)));
    }
  }
  CheckReleased(fixture.renderer);
}

TEST_CASE(
    "Native GPU logo release and reentry do not touch compatibility pages",
    "[native-renderer][gpu][title-logos]") {
  GpuFixture fixture;
  const auto art = VS::test_support::ConvertTitleArt(
      VS::test_support::SyntheticTitleModule());
  const auto loader =
      title::ManifestTitleImageLoader(art.manifest, art.Reader());
  const auto original_pages = render::GamePages().Pixels();
  const std::vector<std::uint16_t> saved(original_pages.begin(),
                                         original_pages.end());
  render::NativeTargetHandle previous{};
  for (int run = 0; run < 2; ++run) {
    title::TitleLogos scene(fixture.renderer);
    RequireSuccess(scene.Load(loader));
    RequireSuccess(scene.Draw(title::Logo::kPublisher, 128));
    RequireSuccess(scene.Present(0));
    const auto shown = fixture.renderer.Presentation();
    if (!shown) FAIL("logo target is not selected");
    CHECK(shown->target != previous);
    CHECK_FALSE(fixture.renderer.Describe(previous));
    previous = shown->target;
  }
  CHECK_FALSE(fixture.renderer.Presentation());
  CHECK(fixture.renderer.Resources().targets == 0);
  CHECK(std::ranges::equal(saved, render::GamePages().Pixels()));
}

TEST_CASE("Native GPU refused logo content releases partial resources",
          "[native-renderer][gpu][title-logos]") {
  GpuFixture fixture;
  auto art = VS::test_support::ConvertTitleArt(
      VS::test_support::SyntheticTitleModule());
  auto image = art.Load("image.title.developer");
  image.image.height = 12;
  image.image.indices.resize(std::size_t{128} * 12);
  art.Replace(image);
  {
    title::TitleLogos scene(fixture.renderer);
    const auto loaded =
        scene.Load(title::ManifestTitleImageLoader(art.manifest, art.Reader()));
    CHECK_FALSE(loaded);
    if (!loaded) CHECK(loaded.error().contains("image.title.developer"));
  }
  CHECK_FALSE(fixture.renderer.Presentation());
  CHECK(fixture.renderer.Resources().textures == 0);
  CHECK(fixture.renderer.Resources().materials == 0);
}

TEST_CASE("Native GPU live switches keep output and history on failed apply",
          "[native-renderer][gpu][enhancements]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  const auto material = Required(renderer.CreateMaterial({}));
  Paint(renderer, target, material, Quad(0, 0, 8, 8, {255, 0, 0}));
  platform::EnhancementSettings settings(true,
                                         std::span(&kNativeResizeProbe, 1));
  AttachResize(settings, renderer, target);
  for (const auto mode : {"on", "off", "on"}) {
    RequireSuccess(settings.Request(kNativeResizeProbe.id, mode,
                                    platform::EnhancementSource::kDevelopment));
    REQUIRE(settings.ApplyPending().size() == 1);
    CHECK(settings.Mode(kNativeResizeProbe.id) == mode);
    CHECK(Pixel(Required(renderer.Readback(target)), 0, 0) == 0xFF0000FFU);
  }
  const auto valid = target;
  RequireSuccess(settings.Request(kNativeResizeProbe.id, "broken",
                                  platform::EnhancementSource::kDevelopment));
  const auto refused = settings.ApplyPending();
  REQUIRE(refused.size() == 1);
  CHECK(refused[0].error.has_value());
  CHECK(target == valid);
  CHECK(settings.Mode(kNativeResizeProbe.id) == "on");
  CHECK(Required(renderer.HistoryEpoch(target)) == 4);
}

namespace {
void ApplyResizeAt(platform::EnhancementSettings& settings, unsigned tick) {
  if (tick < 19 || tick > 21) return;
  RequireSuccess(settings.Request(kNativeResizeProbe.id,
                                  tick == 20 ? "off" : "on",
                                  platform::EnhancementSource::kDevelopment));
  const auto changes = settings.ApplyPending();
  REQUIRE(changes.size() == 1);
  REQUIRE_FALSE(changes.front().error);
}

std::vector<unsigned> RepeatAcrossSwitches(
    platform::EnhancementSettings& settings) {
  VS::Core::FrameClock clock;
  VS::Input::InputSystem input;
  std::vector<unsigned> repeats;
  unsigned tick = 0;
  std::uint64_t now = 0;
  constexpr std::array<std::uint64_t, 10> kIntervals{5,  22, 8,  15, 25,
                                                     12, 13, 20, 9,  7};
  for (unsigned frame = 0; frame < 4 * kIntervals.size(); ++frame) {
    now += kIntervals.at(frame % kIntervals.size()) * 1'000'000;
    const auto count = clock.AdvanceTo(now);
    for (unsigned index = 0; index < count; ++index) {
      ApplyResizeAt(settings, ++tick);
      input.Step(VS::Input::Down, 1);
      if (input.State().repeat != 0) repeats.push_back(tick);
    }
  }
  CHECK(tick == 32);
  return repeats;
}
}  // namespace

TEST_CASE("Changing live targets across a pending repeat keeps logical time",
          "[native-renderer][gpu][cadence]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  auto target = Required(renderer.CreateTarget({{8, 8}, {8, 8}}));
  platform::EnhancementSettings settings(true,
                                         std::span(&kNativeResizeProbe, 1));
  AttachResize(settings, renderer, target);
  CHECK(RepeatAcrossSwitches(settings) ==
        std::vector<unsigned>{1, 20, 24, 28, 32});
  CHECK(Required(renderer.HistoryEpoch(target)) == 4);
}

TEST_CASE("Native GPU preparation is unavailable to players and preferences",
          "[native-renderer][gpu][enhancements]") {
  GpuFixture fixture;
  auto target = Required(fixture.renderer.CreateTarget({{8, 8}, {8, 8}}));
  platform::EnhancementSettings settings(true,
                                         std::span(&kNativeResizeProbe, 1));
  AttachResize(settings, fixture.renderer, target);
  CHECK_FALSE(settings.Request(kNativeResizeProbe.id, "on",
                               platform::EnhancementSource::kPlayer));
  CHECK_FALSE(settings.Request(kNativeResizeProbe.id, "on",
                               platform::EnhancementSource::kPreferences));
  CHECK(settings.ApplyPending().empty());
  CHECK(Required(fixture.renderer.HistoryEpoch(target)) == 1);
  platform::EnhancementSettings shipping(false,
                                         std::span(&kNativeResizeProbe, 1));
  CHECK_FALSE(shipping.Request(kNativeResizeProbe.id, "on",
                               platform::EnhancementSource::kDevelopment));
}

TEST_CASE("Native live logo cancellation unwinds resources before reentry",
          "[native-renderer][gpu][title-logos][extract]") {
  content::DataStore::ScopedOverride restore;
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const render::ScopedNativeRenderer live(renderer);
  const auto original_pages = render::GamePages().Pixels();
  const std::vector<std::uint16_t> saved(original_pages.begin(),
                                         original_pages.end());
  for (int run = 0; run < 2; ++run) {
    platform::GameFiber fiber(&RunLiveLogos);
    REQUIRE(fiber.Resume());
    REQUIRE(fiber.Resume());
    CHECK(renderer.Resources().targets == 2);
    fiber.Cancel();
    CheckReleased(renderer);
  }
  CHECK(std::ranges::equal(saved, render::GamePages().Pixels()));
}
