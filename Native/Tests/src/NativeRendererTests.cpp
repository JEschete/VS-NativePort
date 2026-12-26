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
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Core/Sha256.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/GameFiber.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/PageSpace.hpp"
#include "Render/TextureInstance.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/TitleArtFixture.hpp"
#include "Title/TitleArt.hpp"
#include "Title/TitleLogos.hpp"
#include "Title/TitleMenuLive.hpp"

namespace {
namespace render = VS::Render;
namespace content = VS::Content;
namespace title = VS::Title;
namespace platform = VS::Platform;
using VS::test_support::Required;

struct Video {
  Video() {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
      throw std::runtime_error(SDL_GetError());
    }
  }
  ~Video() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
};

struct GpuFixture {
  Video video;
  std::unique_ptr<SDL_GPUDevice, decltype(&SDL_DestroyGPUDevice)> device{
      SDL_CreateGPUDevice(
          SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, true,
          nullptr),
      SDL_DestroyGPUDevice};
  render::NativeRenderer renderer;

  GpuFixture() {
    if (!device) throw std::runtime_error(SDL_GetError());
    const auto initialized = renderer.Init(device.get());
    if (!initialized) throw std::runtime_error(initialized.error());
  }
};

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

std::vector<std::uint32_t> ReferencePixels(const render::DrawPolygon& polygon,
                                           bool dither) {
  render::PageSpace reference;
  reference.Fill({0, 0, 32, 24}, 40, 56, 72);
  reference.SetDrawArea(0, 0, 31, 23);
  reference.SetDither(dither);
  REQUIRE(reference.Draw(polygon));
  reference.DisplayState() = {
      .area = {0, 0, 32, 24}, .screenH = 24, .enabled = true};
  std::vector<std::uint32_t> expected;
  int width = 0;
  int height = 0;
  REQUIRE(reference.Present(expected, width, height));
  expected.resize(std::size_t{32} * 24);
  return expected;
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
  const auto pixels = Required(renderer.Readback(target));
  CHECK(Pixel(pixels, 1, 1) == 0xFF000000U);
  CHECK(Pixel(pixels, 2, 1) == 0xFF0000FFU);
  CHECK(Pixel(pixels, 3, 2) == 0xFF00FF00U);
  CHECK(Pixel(pixels, 4, 1) == 0xFFFF0000U);
  CHECK(Pixel(pixels, 5, 1) == 0xFFFFFFFFU);
}

TEST_CASE("A scaled viewport samples only the requested atlas cell",
          "[native-renderer][gpu][native-ui-text]") {
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{12, 8}, {4, 2}}));
  const std::array colors{0xFF0000FFU, 0xFF00FF00U, 0xFFFF0000U};
  const auto texture = Required(renderer.CreateTexture({{3, 1}, colors, {}}));
  const std::array palettes{Required(
      renderer.CreateMaterial({.texture = texture, .raw_texture = true}))};
  render::TextLayout text;
  text.glyphs.push_back({{1, 0, 1, 1, 1}, 0, 0, 1, 1, 0});
  REQUIRE(renderer.BeginFrame(target,
                              {.viewport = render::NativeRect{2, 2, 8, 4}}));
  REQUIRE(renderer.SubmitText(text, 1, 0, palettes));
  REQUIRE(renderer.EndFrame());
  std::vector<std::uint32_t> expected(12 * 8, 0xFF000000U);
  for (const auto row : {2, 3}) {
    for (const auto column : {4, 5})
      expected.at(row * 12 + column) = 0xFF00FF00U;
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
}

TEST_CASE("An item name and help draw by text identity without a page surface",
          "[native-renderer][gpu][native-ui-text][extract]") {
  if (!std::filesystem::exists("Native\\data\\files.tsv"))
    SKIP("No extracted data");
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  if (!store || !store->Items() || !store->SaveText())
    FAIL("Missing native item text");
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
  const auto& name = window.layout;
  const auto help = layout(item->help, {304, 24, 1});
  GpuFixture fixture;
  auto& renderer = fixture.renderer;
  const auto target = Required(renderer.CreateTarget({{320, 224}, {320, 224}}));
  const auto atlas = Required(renderer.CreateTexture(assets.atlas.image));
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
  const auto pixels = Required(renderer.Readback(target));
  const auto visible = [&](std::size_t row) {
    return std::ranges::any_of(
        std::span(pixels.rgba).subspan(row * 320, 12 * 320),
        [](auto pixel) { return pixel != 0xFF5A3100U; });
  };
  CheckLootRowPixels(pixels);
  CHECK(visible(192));
  CHECK(visible(204));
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
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  auto& last = text.glyphs.back();
  last.palette = 0;
  last.source.x = 7;
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  last.source.x = 0;
  last.width = std::numeric_limits<double>::infinity();
  CHECK_FALSE(renderer.SubmitText(text, 0, 0, palettes));
  last.width = 2;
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
