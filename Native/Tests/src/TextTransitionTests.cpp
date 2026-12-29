#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/Display.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/Text/VariableFont.hpp"
#include "TestSupport/NativeGpu.hpp"

namespace {
namespace r = VS::Render;
constexpr std::uint16_t kBackground = 0x1234;
constexpr int kWidth = 58;
constexpr int kHeight = 30;

struct TextTransitionFixture {
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 1024> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Content::VariableFontAdvances widths{};
  VS::Render::ScopedLiveVariableFont variable{widths};
  VS::Render::GlyphExpansion expansion = VS::Render::kGlyphPixelExpansion;
  VS::Render::FontStyle font_style = VS::Render::LiveFontStyle();
  VS::test_support::GpuFixture gpu;
  r::PageSpace saved = std::move(r::GamePages());
  r::FieldText field{gpu.renderer};
  decltype(VS::Input::LiveControllerState().buttons.pressed) buttons =
      VS::Input::LiveControllerState().buttons.pressed;
  VS::Menu::TextBoxState box{};

  TextTransitionFixture() {
    r::GamePages() = r::PageSpace{};
    r::GamePages().DisplayState().enabled = true;
    r::GamePages().SetDrawArea(0, 0, 319, 223);
    widths.fill(6);
    VS::Render::kGlyphPixelExpansion[1] = 0x7FFF;
    VS::Render::kGlyphPixelExpansion[2] = 0x001F;
    VS::Render::kGlyphPixelExpansion[3] = 0x03E0;
    VS::Render::kGlyphPixelExpansion[4] = 0x7C00;
    auto font = hud_rendering_fixture::Artwork().Get(
        VS::Content::SystemImage::kPrimaryFont);
    std::ranges::fill(font.indices, 0);
    Glyph(font, 0, 1);
    Glyph(font, 10, 2);
    Glyph(font, 11, 3);
    Glyph(font, 12, 4);
    field.BindFont(font, font);
    VS::Input::LiveControllerState().buttons.pressed = 0;
    box.x = box.x_indent = 32;
    box.y = box.y_indent = 32;
    box.chars_per_line = 4;
    box.line_count = 2;
    box.speed = 1;
  }

  ~TextTransitionFixture() {
    field.Reset();
    r::GamePages() = std::move(saved);
    std::copy(expansion.begin(), expansion.end(),
              std::begin(VS::Render::kGlyphPixelExpansion));
    VS::Render::LiveFontStyle() = font_style;
    VS::Input::LiveControllerState().buttons.pressed = buttons;
  }

  static void Glyph(VS::Content::NativeImage& font, unsigned code,
                    std::uint8_t index) {
    const auto glyph = code + r::kVariableFontGlyphsPerTable;
    const auto x =
        (glyph % r::kVariableFontGlyphsPerRow) * r::kVariableFontCellSize;
    const auto y =
        (glyph / r::kVariableFontGlyphsPerRow) * r::kVariableFontCellSize;
    for (std::size_t row = 0; row < 12; ++row) {
      for (std::size_t i = 0; i < 6; ++i) {
        font.indices.at((row + y) * font.width + x + i) = index;
      }
    }
  }

  template <std::size_t Size>
  std::vector<std::uint16_t> Draw(std::array<std::uint8_t, Size>& text,
                                  int alpha = 0x10000) {
    INFO(std::string("Encoded transition bytes: ") + std::to_string(Size));
    box.text = reinterpret_cast<char*>(text.data());
    field.Begin();
    r::ComposeFieldText(
        0, {0, 0, 320, 224},
        [](std::uint32_t*) {
          r::VisitFieldPolygon(
              r::SolidRectangle({32, 32, kWidth, kHeight}, 0x2088A0));
        },
        nullptr);
    field.Begin();
    VS::Menu::BlendLiveTextBoxIntoFramebuffer(&box, alpha);
    r::ComposeFieldText(1, {320, 0, 320, 224}, [](std::uint32_t*) {}, nullptr);
    const auto presentation = gpu.renderer.Presentation();
    if (!presentation) FAIL("text target was not displayed");
    const auto image = gpu.renderer.Readback(presentation->target);
    if (!image) FAIL(image.error());
    std::vector<std::uint16_t> pixels(std::size_t{kWidth} * kHeight);
    for (std::size_t y = 0; y < kHeight; ++y) {
      for (std::size_t x = 0; x < kWidth; ++x) {
        const auto rgba = image->rgba.at((y + 40) * image->size.width + x + 32);
        pixels.at(y * kWidth + x) = static_cast<std::uint16_t>(
            ((rgba >> 3) & 31U) | ((rgba >> 6) & 0x3E0U) |
            ((rgba >> 9) & 0x7C00U));
      }
    }
    return pixels;
  }
};
}  // namespace

namespace {
void CheckBoundCoverage(TextTransitionFixture& fixture) {
  std::array<std::uint8_t, 3> text{10, 0xE7, 0x0E};
  CHECK(fixture.Draw(text).front() == 0x001F);
  CHECK(fixture.gpu.renderer.Resources().textures == 5);
}
}  // namespace

TEST_CASE(
    "A font allocates its coverage only for visible fades and releases it on "
    "replacement",
    "[text-transition][gpu]") {
  TextTransitionFixture fixture;
  const auto& gpu = fixture.gpu.renderer;
  std::array<std::uint8_t, 3> text{10, 0xE7, 0x0E};
  CHECK(gpu.Resources().textures == 4);
  CHECK(fixture.Draw(text, 0).front() == kBackground);
  CHECK(gpu.Resources().textures == 4);
  r::kGlyphPixelExpansion[2] = 0x7C00;
  CheckBoundCoverage(fixture);
  const auto font = hud_rendering_fixture::Artwork().Get(
      VS::Content::SystemImage::kPrimaryFont);
  auto broken = font;
  broken.palettes.resize(9);
  REQUIRE_THROWS_AS(fixture.field.BindFont(font, broken), std::runtime_error);
  CheckBoundCoverage(fixture);
  fixture.field.BindFont(font, font);
  CHECK(gpu.Resources().textures == 4);
}

TEST_CASE("Control-only transition text stops before zero padding",
          "[text-transition]") {
  TextTransitionFixture fixture;
  // The final byte bounds the legacy ASCII-control bug in the red regression.
  std::array<std::uint8_t, 8> text{0xFC, 4, 0xE7, 0, 0, 0, 0, 0x0E};
  const auto pixels = fixture.Draw(text);
  CHECK(std::all_of(pixels.begin(), pixels.end(),
                    [](std::uint16_t pixel) { return pixel == kBackground; }));
  const auto repeated = fixture.Draw(text);
  CHECK(std::equal(pixels.begin(), pixels.end(), repeated.begin()));
}

TEST_CASE("Framebuffer transitions draw encoded letters beyond ASCII controls",
          "[text-transition]") {
  TextTransitionFixture fixture;
  std::array<std::uint8_t, 3> text{12, 0xE7, 0x0E};
  const auto pixels = fixture.Draw(text);
  CHECK(pixels[0] == 0x7C00);
  CHECK(pixels[6] == kBackground);
}

TEST_CASE("Framebuffer transitions advance encoded spaces without a glyph",
          "[text-transition]") {
  TextTransitionFixture fixture;
  std::array<std::uint8_t, 5> text{10, 0x8F, 11, 0xE7, 0x0E};
  const auto pixels = fixture.Draw(text);
  CHECK(pixels[0] == 0x001F);
  CHECK(pixels[6] == kBackground);
  CHECK(pixels[12] == 0x03E0);
}

TEST_CASE("Framebuffer transition newlines use the encoded control range",
          "[text-transition]") {
  TextTransitionFixture fixture;
  std::array<std::uint8_t, 5> text{10, 0xE8, 11, 0xE7, 0x0E};
  const auto pixels = fixture.Draw(text);
  CHECK(pixels[0] == 0x001F);
  CHECK(pixels[6] == kBackground);
  CHECK(pixels[std::size_t{13} * kWidth] == 0x03E0);
}

TEST_CASE(
    "Waiting text blends at exact 16.16 coverage and preserves zero indices",
    "[text-transition][gpu]") {
  TextTransitionFixture fixture;
  std::array<std::uint8_t, 3> text{10, 0xE7, 0x0E};
  for (int alpha : {0, 1, 0x3456, 0x8000, 0xFFFF, 0x10000, -1}) {
    const auto pixels = fixture.Draw(text, alpha);
    std::array<std::uint16_t, 1> expected{kBackground};
    std::array<std::uint16_t, r::kGlyphCellPixels> cell{};
    cell[0] = 2;
    r::BlendGlyphIntoPixels(expected, 12, cell, r::kGlyphPixelExpansion,
                            static_cast<std::uint32_t>(alpha));
    CHECK(pixels.front() == expected.front());
    CHECK(pixels.at(6) == kBackground);
  }
}
