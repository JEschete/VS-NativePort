#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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

#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Core/Sha256.hpp"
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/GameFiber.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/FrameCapture.hpp"
#include "Render/FrameCaptureLive.hpp"
#include "Render/GameFont.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeTextDraw.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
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
      .area = {0, 0, 32, 24}, .screenH = 24, .enabled = true};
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
                            .screenY = 8,
                            .screenH = 224,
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
  std::uint32_t boundary = 0;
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
    render::QueueInformationGlyphs(&boundary, layout, 2, 4, {0, 4, 128});
  }
  void Present(render::FieldText& field) {
    render::ComposeFieldText(
        0, {0, 0, 320, 224},
        [](std::uint32_t* next) {
          auto& source = render::GamePages();
          render::VisitFieldTextBoundary(next);
          // A foreground cursor and a translucent red overlay cover the name.
          source.Execute(std::array{0x600000FFU, 0x40003U, 0x10001U});
          source.Execute(std::array{0x620000FFU, 0x40004U, 0x10001U});
          source.Copy({3, 4, 1, 1}, 5, 4);
          source.Fill({6, 4, 1, 1}, 0, 0, 0);
          const std::uint16_t blue = 0xFC00;
          source.Upload({7, 4, 1, 1}, &blue);
          source.SetMask(false, true);
          source.Copy({3, 4, 1, 1}, 7, 4);
          source.SetMask(false, false);
          auto snapshot = source;
          snapshot.Fill({2, 4, 1, 1}, 0, 0, 0);
        },
        &boundary);
    CHECK_FALSE(gpu.renderer.Presentation());
    field.Begin();
    render::ComposeFieldText(
        1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &boundary);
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

  static void DrawClippedTriangle(std::uint32_t*) {
    auto& source = render::GamePages();
    source.SetDrawOffset(1, 1);
    source.SetDither(false);
    source.SetDrawArea(4, 3, 7, 7);
    render::DrawPolygon triangle;
    triangle.corners[0] = {0, 0, 255, 0, 0};
    triangle.corners[1] = {16, 0};
    triangle.corners[2] = {0, 16};
    render::VisitFieldPolygon(triangle);
    source.SetDrawArea(0, 0, 319, 223);
    source.SetDrawOffset(0, 0);
    source.Fill({6, 4, 1, 1}, 0, 255, 0);
    for (int i = 0; i < 96; ++i) {
      source.Execute(std::array{0x620000FFU, 0x4000AU, 0x10001U});
    }
    source.Execute(std::array{0x62FF0000U, 0x4000AU, 0x10001U});
  }
};
}  // namespace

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
    "Empty transition frames retain painted pictures and never show a blank "
    "resize target",
    "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  const auto swap = [&](int index, void (*paint)(std::uint32_t*)) {
    field.Begin();
    render::ComposeFieldText(index, {0, 0, 320, 224}, paint, nullptr);
  };
  const auto empty = +[](std::uint32_t*) {};
  swap(0, [](std::uint32_t*) {
    render::VisitFieldPolygon(render::SolidRectangle({0, 0, 320, 224}, 0xFF));
  });
  swap(1, [](std::uint32_t*) {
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
  render::ComposeFieldText(0, {0, 0, 320, 224},
                           FieldFixture::DrawClippedTriangle,
                           &fixture.boundary);
  CHECK(render::GamePages().At(4, 3) == 0);
  CHECK_FALSE(gpu.Presentation());
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
    "Field feedback samples the shaded scene rather than the software underlay",
    "[native-renderer][gpu][field-geometry]") {
  FieldFixture fixture;
  auto& gpu = fixture.gpu.renderer;
  render::FieldText field(gpu);
  field.Begin();
  render::QueueFieldShade(&fixture.boundary, 64);
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t* next) {
        auto& pages = render::GamePages();
        pages.SetDrawArea(0, 0, 319, 223);
        pages.SetDither(false);
        render::DrawPolygon triangle;
        triangle.corners[0] = {0, 0, 255, 0, 0};
        triangle.corners[1] = {100, 0};
        triangle.corners[2] = {0, 100};
        render::VisitFieldPolygon(triangle);
        render::VisitFieldTextBoundary(next);
      },
      &fixture.boundary);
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
  render::QueueFieldHistory(&fixture.boundary, sample);
  render::ComposeFieldText(
      1, {320, 0, 320, 224},
      [](std::uint32_t* next) {
        render::GamePages().Fill({320, 0, 320, 224}, 0, 0, 255);
        render::VisitFieldTextBoundary(next);
      },
      &fixture.boundary);
  CHECK(Pixel(fixture.Displayed(), 2, 10) == 0xFF00007BU);
  const unsigned scale = GENERATE(1U, 2U);
  RequireSuccess(field.Reconfigure({320 * scale, 240 * scale}));
  field.SetVisible(false);
  const auto visible = gpu.Presentation();
  CHECK((visible && !visible->enabled));
  field.SetVisible(true);
  field.Begin();
  CHECK_FALSE(field.Reconfigure({320, 240}));
  render::ComposeFieldText(
      0, {0, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t*) {
        render::GamePages().SetDrawArea(0, 0, 319, 223);
        render::VisitFieldPolygon(
            render::SolidRectangle({0, 0, 32, 16}, 0x0000FF));
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t*) {
        render::GamePages().SetDrawArea(0, 0, 319, 223);
        render::VisitFieldPolygon(
            render::SolidRectangle({0, 0, 256, 4}, 0x0000FF));
        render::VisitFieldPolygon(
            render::SolidRectangle({256, 0, 64, 4}, 0xFF0000));
        auto shadow = render::SolidRectangle({254, 2, 4, 2}, 0);
        shadow.underlay = render::UnderlayShade{
            32, 8, render::ScreenRect{254, -1, 4, 3}, 256};
        render::VisitFieldPolygon(shadow);
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
  const std::array<render::ScreenRect, 2> targets{
      {{0, 0, 320, 224}, {320, 0, 320, 224}}};
  const auto area = targets.at(index);
  const auto x = area.x;
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  auto& pages = render::GamePages();
  pages.SetDrawOffset(x, 0);
  pages.SetDrawArea(x + 5, 0, x + 319, 223);
  field.Begin();
  render::ComposeFieldText(
      index, area,
      [](std::uint32_t*) {
        auto quad = render::SolidRectangle({0, 0, 20, 20}, 0x0000FF);
        quad.clip = render::ScreenRect{3, 4, 5, 4};
        render::VisitFieldPolygon(quad);
        render::VisitFieldPolygon(
            render::SolidRectangle({9, 5, 1, 1}, 0x00FF00));
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1 - index, targets.at(1 - index), [](std::uint32_t*) {},
      &fixture.boundary);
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
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t*) {
        auto& pages = render::GamePages();
        pages.SetDrawArea(0, 0, 319, 223);
        pages.Fill({0, 0, 320, 224}, 0, 0, 255);
        render::DrawPolygon red;
        red.corners = {{{64, 0, 255, 0, 0}, {120, 0}, {64, 60}, {}}};
        render::VisitFieldPolygon(red);
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224},
      [](std::uint32_t*) {
        auto& pages = render::GamePages();
        pages.SetDrawOffset(320, 0);
        pages.SetDrawArea(320, 0, 639, 223);
        pages.Fill({320, 0, 320, 224}, 0, 255, 0);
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
        trail.material.picture =
            render::PictureSample{render::Picture::kDisplayed};
        for (auto& corner : trail.corners) corner.x += 10;
        render::VisitFieldPolygon(trail);
      },
      &fixture.boundary);
  const unsigned scale = GENERATE(1U, 2U);
  if (scale == 2) ResizeBetweenSwaps(field, fixture);
  field.Begin();
  render::ComposeFieldText(
      0, {0, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
    if (!distortion) render::QueueFieldHistory(&fixture.boundary, {});
    fixture.boundary = distortion ? 1 : 0;
    render::ComposeFieldText(
        0, {0, 0, 320, 224},
        [](std::uint32_t* next) {
          auto& pages = render::GamePages();
          pages.SetDrawArea(0, 0, 319, 223);
          pages.Fill({0, 0, 320, 224}, 0, 255, 0);
          if (*next == 0) {
            render::VisitFieldTextBoundary(next);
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
        },
        &fixture.boundary);
    field.Begin();
    render::ComposeFieldText(
        1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
  std::array<std::uint32_t, 2> boundaries{};
  const std::array composites{
      render::CaptureComposite{.destination = {20, 0, 16, 16}}};
  field.Begin();
  render::QueueFieldCapture(&boundaries[0], &boundaries[1], composites);
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t* next) {
        auto& pages = render::GamePages();
        pages.SetDrawArea(0, 0, 319, 223);
        pages.Fill({0, 0, 320, 224}, 0, 255, 0);
        render::VisitFieldTextBoundary(next);
        render::DrawPolygon triangle;
        triangle.corners[0] = {0, 0, 255, 0, 0};
        triangle.corners[1] = {10, 0};
        triangle.corners[2] = {0, 10};
        render::VisitFieldPolygon(triangle);
        pages.Fill({1, 1, 1, 1}, 0, 0, 0);
        render::VisitFieldTextBoundary(next + 1);
      },
      boundaries.data());
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 2, 10) == 0xFF00FF00U);
  CHECK(Pixel(image, 22, 10) == 0xFF0000FFU);
  CHECK(Pixel(image, 21, 9) == 0xFF000000U);
  CHECK(Pixel(image, 34, 22) == 0xFF00FF00U);
  field.Reset();
  CheckReleased(gpu);
}

namespace {
struct FeedbackFrame {
  std::array<std::uint32_t, 160> slots{};
  VS::Effects::LiveScreenEffectOverlay controls{};
  void* saved_scene = render::FrameScratchpad().ordering_table;
  VS::Effects::LiveScreenEffectOverlay* saved_overlay =
      VS::Effects::screenEffectOverlay;
  static constexpr std::size_t kScene = 18;

  FeedbackFrame() {
    VS::Legacy::ClearOTagR(slots.data(), static_cast<int>(slots.size()));
    render::FrameScratchpad().ordering_table = slots.data() + kScene;
    VS::Effects::screenEffectOverlay = &controls;
  }
  ~FeedbackFrame() {
    static_cast<void>(render::GameFrameDrawList().Abandon());
    render::FrameScratchpad().ordering_table = saved_scene;
    VS::Effects::screenEffectOverlay = saved_overlay;
  }
  void Submit() {
    auto& list = render::GameFrameDrawList();
    REQUIRE(list.Open(slots, {.surface = &render::GamePages(),
                              .geometry = render::VisitFieldPolygon}));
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
    auto& pages = render::GamePages();
    pages.SetDrawOffset(0, 0);
    pages.SetDrawArea(0, 0, 319, 223);
    pages.Fill({0, 0, 320, 224}, 0, 0, 255);
    field.Begin();
    Submit();
    sd::SetLiveFeedbackLayer(layer);
    if (layer < 3) {
      CHECK_FALSE(
          render::SubmitFieldCapture(layer - 3, sd::DrawFeedbackTiles()));
    }
    sd::DrawLiveFeedbackTiles();
    render::ComposeFieldText(index, {0, 0, 320, 224}, VS::Legacy::DrawOTag,
                             &slots.back());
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
      render::ComposeFieldText(
          1 - index, {320, 0, 320, 224}, [](std::uint32_t*) {},
          &fixture.boundary);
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
  const std::array<render::ScreenRect, 2> targets{
      {{0, 0, 320, 224}, {320, 0, 320, 224}}};
  const auto area = targets.at(index);
  auto& pages = render::GamePages();
  pages.SetDrawOffset(area.x, 0);
  pages.SetDrawArea(area.x, 0, area.x + 319, 223);
  field.Begin();
  render::ComposeFieldText(
      index, area,
      [](std::uint32_t*) {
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
        render::VisitFieldPolygon(
            render::SolidRectangle({7, 0, 1, 20}, 0xFF00));
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1 - index, targets.at(1 - index), [](std::uint32_t*) {},
      &fixture.boundary);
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
      render::QueueFieldGradient(&fixture.boundary, 310, 11, 0, 128),
      std::invalid_argument);
  render::QueueFieldGradient(&fixture.boundary, 4, 8, 0, 128);
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t* next) {
        render::GamePages().Fill({0, 0, 320, 224}, 255, 0, 0);
        render::VisitFieldTextBoundary(next);
      },
      &fixture.boundary);
  field.Begin();
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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

TEST_CASE("Immediate file overlays reach the field buffer awaiting display",
          "[native-renderer][gpu][ordered-field-text]") {
  FieldFixture fixture;
  render::FieldText field(fixture.gpu.renderer);
  const auto font = fixture.Font();
  field.BindFont(font, font);
  fixture.Queue(field);
  render::ComposeFieldText(
      0, {0, 0, 320, 224},
      [](std::uint32_t* next) { render::VisitFieldTextBoundary(next); },
      &fixture.boundary);
  field.Begin();
  auto& pages = render::GamePages();
  // Immediate picker draws on the old draw area before the next buffer swap.
  pages.Fill({20, 4, 1, 1}, 0, 0, 255);
  pages.Fill({3, 4, 1, 1}, 0, 0, 0);
  pages.Execute(std::array{0x620000FFU, 0x40004U, 0x10001U});
  render::ComposeFieldText(
      1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
  const auto image = fixture.Displayed();
  CHECK(Pixel(image, 2, 12) == 0xFF00FF00U);
  CHECK(Pixel(image, 3, 12) == 0xFF000000U);
  CHECK(Pixel(image, 4, 12) == 0xFF007B7BU);
  CHECK(Pixel(image, 20, 12) == 0xFFFF0000U);
  CHECK(pages.At(2, 4) == 0);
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
        0, {0, 0, 320, 224},
        [](std::uint32_t* next) { render::VisitFieldTextBoundary(next); },
        &fixture.boundary);
  };
  const auto show = [&] {
    field.Begin();
    render::ComposeFieldText(
        1, {320, 0, 320, 224}, [](std::uint32_t*) {}, &fixture.boundary);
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
  render::GamePages().Fill({0, 0, 320, 224}, 0, 0, 255);
  field.Begin();
  render::TextLayout layout;
  layout.glyphs.push_back({{0, 0, 12, 12, 6}, 0, 0, 12, 12, 0});
  render::QueueRowGlyphs(&fixture.boundary, layout, 80, 20,
                         render::RowFade::kIn);
  render::QueueRowGlyphs(&fixture.boundary, layout, 100, 20,
                         render::RowFade::kOut);
  render::QueueRowGlyphs(&fixture.boundary, layout, 120, -3,
                         render::RowFade::kIn);
  render::QueueRowGlyphs(&fixture.boundary, layout, 140, 218,
                         render::RowFade::kOut);
  fixture.Present(field);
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
  REQUIRE_THROWS_AS(render::ComposeFieldText(
                        0, {0, 0, 320, 224}, [](std::uint32_t*) {}, nullptr),
                    std::runtime_error);
  CHECK_FALSE(gpu.FrameOpen());
  fixture.Queue(field);
  REQUIRE_THROWS_AS(render::ComposeFieldText(
                        0, {0, 0, 320, 224},
                        [](std::uint32_t* next) {
                          render::VisitFieldTextBoundary(next);
                          throw std::runtime_error("cancelled walk");
                        },
                        &fixture.boundary),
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
