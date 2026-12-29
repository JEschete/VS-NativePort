#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingFixture.hpp"
#include "Content/CompactFont.hpp"
#include "Content/DialogText.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Core/String/DialogText.hpp"
#include "Menu/VariableText.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFont.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/ScaledFont.hpp"
#include "Render/Sprites.hpp"
#include "Render/TextBoxText.hpp"
#include "Render/UiPackets.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/ModelFixtures.hpp"

// Contracts of the #276 row 6 font slice: game-encoded text, the variable
// width and compact fonts and the dialogue text box drawers (BATTLE.PRG
// 5BF94.c:1345-2330).
namespace {
namespace Render = VS::Render;
using Bytes = std::vector<std::uint8_t>;
using Packet = std::vector<std::uint32_t>;

constexpr std::uint32_t kChainEnd = 0x123456;
constexpr std::uint32_t kFirstHandle = 0x1000;

// Links each packet in front of the last, as the frame's chain does, so a
// walk from the head gives the draw order.
class ChainQueue final : public Render::PacketQueue,
                         public Render::VariableGlyphTarget {
 public:
  std::vector<Packet> packets;
  bool full = false;

  [[nodiscard]] std::uint32_t ChainLink() const override { return head_; }

  void DrawGlyph(Render::InterfaceSample sample,
                 const Render::InterfaceSprite& sprite) override {
    auto words =
        Render::BuildSpritePacket({0xE100002DU, sprite.brightness_transparency,
                                   sprite.packed_position, sprite.packed_size},
                                  ChainLink());
    words[Render::kSpriteTextureWord] =
        hud_rendering_fixture::TextureWord(sample);
    Emit(words);
  }

  bool Emit(std::span<const std::uint32_t> packet) override {
    if (full) {
      return false;
    }
    packets.emplace_back(packet.begin(), packet.end());
    head_ = kFirstHandle + static_cast<std::uint32_t>(packets.size() - 1);
    return true;
  }

  // The packets from the chain head to kChainEnd.
  [[nodiscard]] std::vector<Packet> DrawOrder() const {
    std::vector<Packet> order;
    std::uint32_t link = head_;
    while (link != kChainEnd && order.size() <= packets.size()) {
      const Packet& packet = packets.at(link - kFirstHandle);
      order.push_back(packet);
      link = packet.front() & Render::kPacketLinkMask;
    }
    return order;
  }

 private:
  std::uint32_t head_ = kChainEnd;
};

class QuadTarget final : public Render::ScaledGlyphTarget {
 public:
  std::vector<Render::ScaledGlyphQuad> quads;

  [[nodiscard]] bool CanDraw() const override { return true; }
  void Draw(const Render::ScaledGlyphQuad& quad) override {
    quads.push_back(quad);
  }
};

constexpr std::uint32_t Position(int x, int y) {
  return static_cast<std::uint32_t>(static_cast<std::uint16_t>(x)) |
         (static_cast<std::uint32_t>(y) << 16);
}

constexpr std::int32_t Packed(int x, int y) {
  return static_cast<std::int32_t>(Position(x, y));
}

constexpr std::uint32_t Tag(std::uint32_t link, std::size_t words) {
  return link | (static_cast<std::uint32_t>(words - 1) << 24);
}

std::optional<std::size_t> Format(Bytes& out, const Bytes& source,
                                  const Render::EncodedTextArguments& args) {
  return Render::FormatEncodedText(out, source, args);
}

Bytes Digits(std::uint8_t code, std::uint8_t parameter, std::int32_t value) {
  const auto encoded = Render::EncodeTextInteger(code, parameter, value);
  const auto view = encoded.View();
  return {view.begin(), view.end()};
}

// A width table with every glyph six pixels wide.
std::array<std::uint16_t, Render::kVariableFontGlyphCount> SixPixelWidths() {
  std::array<std::uint16_t, Render::kVariableFontGlyphCount> widths{};
  widths.fill(6);
  return widths;
}

// The glyph id a variable-width packet's texture word selects.
std::uint32_t GlyphOf(const Packet& packet) {
  const std::uint32_t texture = packet.at(Render::kSpriteTextureWord);
  return ((texture & 0xFF) / 12) + (((texture >> 8) & 0xFF) / 12 * 21);
}

std::int16_t XOf(const Packet& packet) {
  return static_cast<std::int16_t>(packet.at(Render::kSpritePositionWord));
}
}  // namespace

TEST_CASE("Encoded integers print the original digit glyphs", "[render-font]") {
  using Render::kTextPrintDecimal;
  using Render::kTextPrintHex;
  CHECK(Digits(kTextPrintDecimal, 0, 1234) == Bytes{1, 2, 3, 4});
  CHECK(Digits(kTextPrintDecimal, 3, 0) == Bytes{0});
  CHECK(Digits(kTextPrintDecimal, 0, -5) == Bytes{Render::kTextMinusGlyph, 5});
  CHECK(Digits(kTextPrintHex, 0, 0x1F) == Bytes{1, 15});
  // From parameter 10 the tens digit is the digit count.
  CHECK(Digits(kTextPrintDecimal, 30, 7) == Bytes{0, 0, 7});
  CHECK(Digits(kTextPrintDecimal, 20, 1234) == Bytes{3, 4});
  // Sixteen to the eighth wraps to zero, so nothing is printed.
  CHECK(Digits(kTextPrintHex, 90, 0x1234).empty());
  // INT_MIN negates to itself rather than trapping.
  CHECK(Digits(kTextPrintDecimal, 0, INT32_MIN).front() ==
        Render::kTextMinusGlyph);
}

namespace {
// Text printing integer 2 (42) and string 1 (glyph 9) between glyph 1 and a
// sound code. The arguments view `name`, so a fixture is never copied.
struct FormatFixture {
  Render::EncodedTextArguments args;
  Bytes name{9, Render::kTextTerminator};
  Bytes source{1, Render::kTextPrintDecimal, 2, Render::kTextPrintString,
               1, Render::kTextSoundEffect,  7, Render::kTextTerminator};
  Bytes expected{
      1, 4, 2, 9, Render::kTextSoundEffect, 7, Render::kTextTerminator};
  Bytes out = Bytes(16, 0xAA);

  FormatFixture() {
    args.integers[2] = 42;
    args.strings[1] = name;
  }
};
}  // namespace

TEST_CASE("Encoded text formatting expands integer and string references",
          "[render-font]") {
  FormatFixture fixture;
  CHECK(Render::EncodedTextBytes(fixture.source, fixture.args) ==
        fixture.expected.size());
  CHECK(Format(fixture.out, fixture.source, fixture.args) ==
        fixture.expected.size() - 1);
  CHECK(std::equal(fixture.expected.begin(), fixture.expected.end(),
                   fixture.out.begin()));
  CHECK(fixture.out[fixture.expected.size()] == 0xAA);
}

TEST_CASE("Encoded text formatting leaves a short destination unchanged",
          "[render-font]") {
  FormatFixture fixture;
  Bytes small(fixture.expected.size() - 1, 0xAA);
  CHECK_FALSE(Format(small, fixture.source, fixture.args).has_value());
  CHECK(std::ranges::all_of(small,
                            [](std::uint8_t byte) { return byte == 0xAA; }));
}

TEST_CASE("Encoded text formatting refuses unterminated sources",
          "[render-font]") {
  FormatFixture fixture;
  const Bytes open{1, 2, 3};
  CHECK_FALSE(Format(fixture.out, open, fixture.args).has_value());
  const Bytes cut{1, Render::kTextSpacing};
  CHECK_FALSE(Format(fixture.out, cut, fixture.args).has_value());
}

TEST_CASE("Encoded text formatting refuses unset and out-of-range strings",
          "[render-font]") {
  FormatFixture fixture;
  const Bytes unset{Render::kTextPrintString, 4, Render::kTextTerminator};
  CHECK_FALSE(Format(fixture.out, unset, fixture.args).has_value());
  const Bytes past{Render::kTextPrintString, 10, Render::kTextTerminator};
  CHECK_FALSE(Format(fixture.out, past, fixture.args).has_value());
}

TEST_CASE("Encoded text formatting stops self-references at the nesting limit",
          "[render-font]") {
  FormatFixture fixture;
  const Bytes loop{Render::kTextPrintString, 0, Render::kTextTerminator};
  fixture.args.strings[0] = loop;
  CHECK_FALSE(Format(fixture.out, loop, fixture.args).has_value());
}

TEST_CASE("Encoded line measurement stops at the line's end", "[render-font]") {
  std::array<std::uint16_t, 4> widths{0, 6, 12, 0};
  const Bytes text{1,
                   2,
                   Render::kTextSpacing,
                   6,
                   Render::kTextPrintDecimal,
                   20,
                   Render::kTextChunkSize,
                   3,
                   1,
                   0xE0,
                   Render::kTextNewline,
                   2};
  // 6 + 12 + 6 + two digits (12) + 6, and glyph 0xE0 is past the table.
  CHECK(Render::MeasureEncodedTextLine(text, widths) == 7);
  const Bytes paged{2, Render::kTextPageBreak, 2};
  CHECK(Render::MeasureEncodedTextLine(paged, widths) == 2);
  const Bytes cut{2, Render::kTextSpacing};
  CHECK(Render::MeasureEncodedTextLine(cut, widths) == 2);
}

TEST_CASE("Variable glyph offsets cannot wrap or advance into expansion data",
          "[render-font][font-bounds]") {
  auto widths = SixPixelWidths();
  widths.at(377) = 0;
  const Render::FontStyle alternate{.table_select = 1};
  ChainQueue queue;
  for (auto code :
       {0xBDU, 0xC1U, 0xDFU, std::numeric_limits<std::uint32_t>::max()}) {
    CHECK(Render::VariableWidthGlyphAdvance(alternate, widths, code) == 0);
    CHECK(Render::DrawVariableWidthGlyph(queue, alternate, widths, code, 8,
                                         0) == 8);
  }
  CHECK(queue.packets.empty());
  CHECK(Render::DrawVariableWidthGlyph(queue, alternate, widths, 0xBC, 8, 0) ==
        8);
  REQUIRE(queue.packets.size() == 1);
  CHECK(GlyphOf(queue.packets.front()) == 377);
}

TEST_CASE("Variable-width glyphs build the original sprite packet",
          "[render-font]") {
  auto widths = SixPixelWidths();
  widths[Render::kVariableFontGlyphsPerTable + 5] = 7;
  Render::FontStyle style{.table_select = 1, .palette_offset = 4, .color = 384};
  ChainQueue queue;

  CHECK(Render::DrawVariableWidthGlyph(queue, style, widths, 5, 10, 20) == 17);
  REQUIRE(queue.packets.size() == 1);
  // Glyph 194 is cell (5, 9); CLUT (832 + 16 * 4, 222); brightness 384 is
  // the semi-transparent sprite.
  const Packet expected{Tag(kChainEnd, 6),
                        0xE100002D,
                        0x66808080,
                        Position(10, 20),
                        60U | (108U << 8) | (0x37B8U << 16),
                        12U | (12U << 16)};
  CHECK(queue.packets[0] == expected);

  CHECK(Render::DrawVariableWidthGlyph(queue, style, widths,
                                       Render::kTextSpaceGlyph, 10, 20) == 16);
  CHECK(Render::DrawVariableWidthGlyph(
            queue, style, std::span(widths).first(100), 5, 10, 20) == 10);
  CHECK(queue.packets.size() == 1);

  Render::SetMenuFontStyle(style, 3);
  CHECK(style.table_select == 0);
  CHECK(style.palette_offset == 3);
  CHECK(style.color == Render::kMenuFontColor);
}

namespace {
constexpr std::uint32_t kCompactClut = 0x37F6U << 16;
constexpr std::uint32_t kCompactColor = 0x64000000U | Render::kCompactTextGray;

struct CompactFixture {
  VS::Content::CompactFont font;

  CompactFixture() {
    font.glyphs.at('A' - ' ') = {20, 86, 5, 10, 5, true};
    font.glyphs.at('B' - ' ') = {32, 76, 6, 10, 6, true};
    font.glyphs.at('*' - ' ') = {232, 75, 4, 11, 4, true};
    font.trims.at('B' - 'A') = 1;
  }

  bool Draw(ChainQueue& queue, const char* text, std::int32_t xy) const {
    return Render::DrawCompactText(queue, font, text, xy,
                                   Render::kCompactTextGray);
  }
};
}  // namespace

TEST_CASE("Compact text draws its glyphs in order after its draw mode",
          "[render-font]") {
  const CompactFixture font;
  ChainQueue queue;
  REQUIRE(font.Draw(queue, "AB", Packed(10, 20)));
  const auto order = queue.DrawOrder();
  REQUIRE(order.size() == 3);
  CHECK(order[0] == Packet{Tag(kFirstHandle + 1, 2), 0xE100000C});
  CHECK(order[1] == Packet{Tag(kFirstHandle, 5), kCompactColor,
                           Position(10, 20), 0x14U | (86U << 8) | kCompactClut,
                           5U | (10U << 16)});
  CHECK(order[2] == Packet{Tag(kChainEnd, 5), kCompactColor, Position(14, 20),
                           0x20U | (76U << 8) | kCompactClut,
                           6U | (10U << 16)});
}

TEST_CASE("Compact text right-aligns on '#' and centres on '$'",
          "[render-font]") {
  const CompactFixture font;
  ChainQueue right;
  REQUIRE(font.Draw(right, "#AB", Packed(30, 0)));
  CHECK(right.DrawOrder()[1][2] == Position(20, 0));
  ChainQueue centre;
  REQUIRE(font.Draw(centre, "$AB", Packed(30, 0)));
  CHECK(centre.DrawOrder()[1][2] == Position(25, 0));
}

TEST_CASE("Compact text steps back on '[', skips lower case and draws '*'",
          "[render-font]") {
  const CompactFixture font;
  ChainQueue marks;
  REQUIRE(font.Draw(marks, "[a*", Packed(10, 5)));
  const auto star = marks.DrawOrder();
  REQUIRE(star.size() == 2);
  CHECK(star[1] == Packet{Tag(kChainEnd, 5), kCompactColor, Position(8, 4),
                          232U | (75U << 8) | kCompactClut, 4U | (11U << 16)});
}

TEST_CASE("Compact text reports a packet the full queue dropped",
          "[render-font]") {
  const CompactFixture font;
  ChainQueue full;
  full.full = true;
  CHECK_FALSE(font.Draw(full, "AB", 0));
}

TEST_CASE("Compact alignment uses authored advances independent of visible ink",
          "[compact-font][render-font]") {
  CompactFixture fixture;
  fixture.font.glyphs.at('A' - ' ') = {21, 81, 7, 13, 21, true};
  fixture.font.glyphs.at('B' - ' ').visible = false;
  fixture.font.trims.at('B' - 'A') = 5;
  ChainQueue queue;
  REQUIRE(fixture.Draw(queue, "#ABA", Packed(64, 10)));
  const auto packets = queue.DrawOrder();
  REQUIRE(packets.size() == 3);
  CHECK(packets[1][2] == Position(21, 10));
  CHECK(packets[1][3] == (21U | (81U << 8) | kCompactClut));
  CHECK(packets[1][4] == (7U | (13U << 16)));
  CHECK(packets[2][2] == Position(43, 10));
}

namespace {
struct ProgressiveFixture {
  std::array<std::uint16_t, Render::kVariableFontGlyphCount> widths =
      SixPixelWidths();
  Render::EncodedTextArguments args;
  Render::FontStyle style;
  Render::TextBoxInput input{.confirm_pressed = false, .tick_speed = 2};
  ChainQueue queue;
  Bytes text;
  Render::TextBoxText box;

  ProgressiveFixture() {
    box.kind = 2;
    box.speed = 10;
    box.brightness = 0x80;
    box.x_indent = 40;
    box.y_indent = 50;
    box.speaker_texture = 0x20;
  }

  Render::ProgressiveTextResult Draw(Bytes encoded) {
    text = std::move(encoded);
    box.text = text;
    return Render::DrawProgressiveTextBoxText(box, input, style, widths, args,
                                              queue);
  }

  [[nodiscard]] std::vector<std::uint32_t> Glyphs() const {
    std::vector<std::uint32_t> glyphs;
    for (const Packet& packet : queue.packets) {
      glyphs.push_back(GlyphOf(packet));
    }
    return glyphs;
  }
};
}  // namespace

TEST_CASE(
    "The original blocker field neither paints nor advances the target line",
    "[render-font][target-text]") {
  ProgressiveFixture fixture;
  const auto result = fixture.Draw(
      {0xF6, 0xEF, 0xF6, 0xEF, 0xF6, 0xEF, 1, Render::kTextTerminator});
  CHECK_FALSE(result.overran);
  CHECK(fixture.box.done);
  CHECK(Render::MeasureEncodedTextLine(fixture.text, fixture.widths) == 1);
  REQUIRE(fixture.Glyphs() == std::vector<std::uint32_t>{1});
  CHECK(XOf(fixture.queue.packets.front()) == fixture.box.x_indent);
}

TEST_CASE("Progressive text reveals the page and finishes on its terminator",
          "[render-font]") {
  ProgressiveFixture fixture;
  const auto result = fixture.Draw({1, 2, Render::kTextTerminator});
  CHECK(fixture.box.done);
  CHECK(fixture.box.previous_chunks == 2);
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1, 2});
  CHECK(XOf(fixture.queue.packets[1]) == 46);
  CHECK(fixture.style.table_select == 0);
  CHECK(fixture.style.color == 0x80);
  CHECK_FALSE(result.next_page.has_value());
  CHECK_FALSE(result.overran);
}

TEST_CASE("Progressive text in a box of speed 0 draws nothing",
          "[render-font]") {
  ProgressiveFixture idle;
  idle.box.speed = 0;
  idle.Draw({1, Render::kTextTerminator});
  CHECK(idle.queue.packets.empty());
  CHECK_FALSE(idle.box.done);
}

TEST_CASE("Progressive text's glyph budget grows by half the tick speed",
          "[render-font]") {
  ProgressiveFixture slow;
  slow.box.speed = 1;
  slow.Draw({1, 2, Render::kTextTerminator});
  CHECK(slow.Glyphs() == std::vector<std::uint32_t>{1});
  CHECK_FALSE(slow.box.done);
  CHECK(slow.box.speed == 2);
}

TEST_CASE("Progressive text records where the page after a break starts",
          "[render-font]") {
  ProgressiveFixture fixture;
  const auto result =
      fixture.Draw({1, Render::kTextPageBreak, 2, Render::kTextTerminator});
  REQUIRE(result.next_page.has_value());
  const Render::TextPosition page =
      result.next_page.value_or(Render::TextPosition{.source = -2});
  CHECK(page.source == Render::kTextBoxString);
  CHECK(page.offset == 2);
  CHECK(fixture.box.speed == 1);
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1});
}

TEST_CASE("Progressive text animates the arrow on the frame's last glyph",
          "[render-font]") {
  ProgressiveFixture fixture;
  fixture.box.speed = 2;
  fixture.box.arrow_frame = 7;
  fixture.Draw({1, Render::kTextConfirm, 2, Render::kTextTerminator});
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1, 0xBB});
  CHECK(fixture.box.arrow_frame == 9);
}

TEST_CASE(
    "Raw event glyphs respect the active bank and preserve following text",
    "[render-font][font-bounds]") {
  ProgressiveFixture shaped;
  shaped.box.kind = 7;
  shaped.Draw({0xC1, 5, Render::kTextTerminator});
  REQUIRE(shaped.Glyphs() == std::vector<std::uint32_t>{194});
  CHECK(XOf(shaped.queue.packets.front()) == 40);
  CHECK(shaped.box.previous_chunks == 2);
  ProgressiveFixture information;
  information.box.kind = 4;
  information.Draw({0xC1, 5, Render::kTextTerminator});
  CHECK(information.Glyphs() == std::vector<std::uint32_t>{193, 5});
}

TEST_CASE("Progressive text skips the arrow on confirm", "[render-font]") {
  ProgressiveFixture fixture;
  fixture.box.speed = 2;
  fixture.input.confirm_pressed = true;
  fixture.Draw({1, Render::kTextConfirm, 2, Render::kTextTerminator});
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1});
  CHECK(fixture.box.speed == 3);
}

TEST_CASE("Progressive text follows integer and string references",
          "[render-font]") {
  ProgressiveFixture fixture;
  fixture.args.integers[3] = 42;
  const Bytes name{7, Render::kTextTerminator};
  fixture.args.strings[1] = name;
  const auto result =
      fixture.Draw({Render::kTextPrintDecimal, 3, Render::kTextPrintString, 1,
                    Render::kTextSoundEffect, 5, 8, Render::kTextTerminator});
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{4, 2, 7, 8});
  CHECK(fixture.box.done);
  CHECK(result.missing_strings == 0);
  CHECK(result.sound == 5);
}

TEST_CASE("Instant item prompts draw typed names without reading the old slot",
          "[render-font][native-loot-policy]") {
  ProgressiveFixture fixture;
  fixture.box.kind = 4;
  fixture.box.speed = 1;
  fixture.box.chars_per_line = 24;
  const Bytes stale{8, Render::kTextTerminator};
  fixture.args.strings[0] = stale;
  const std::array name{Render::InlineTextGlyph{.cell = 2},
                        Render::InlineTextGlyph{.spacing = 17},
                        Render::InlineTextGlyph{.cell = 3, .palette = 2}};
  fixture.box.item_name = name;
  const auto result =
      fixture.Draw({Render::kTextChunkSize, 0, 1, Render::kTextPrintString, 0,
                    4, Render::kTextTerminator});
  CHECK(result.missing_strings == 0);
  CHECK(fixture.box.done);
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1, 2, 3, 4});
  CHECK(XOf(fixture.queue.packets.at(2)) == 69);
  CHECK(XOf(fixture.queue.packets.at(3)) == 75);
  CHECK(fixture.style.palette_offset == 4);
}

TEST_CASE("Item prompts wrap wide native names and refuse oversized spacing",
          "[render-font][native-loot-policy]") {
  ProgressiveFixture fixture;
  fixture.box.kind = 4;
  fixture.box.speed = 1;
  fixture.box.chars_per_line = 24;
  std::array<Render::InlineTextGlyph, 50> name{};
  name.fill({.cell = 3});
  fixture.box.item_name = name;
  const Bytes prompt{Render::kTextChunkSize, 0, Render::kTextPrintString, 0,
                     Render::kTextTerminator};
  CHECK_FALSE(fixture.Draw(prompt).overran);
  CHECK(fixture.Glyphs().size() == name.size());
  CHECK(fixture.queue.packets.at(47).at(Render::kSpritePositionWord) ==
        Position(40, 63));
  name.front() = {.spacing = std::numeric_limits<std::uint32_t>::max()};
  fixture.queue.packets.clear();
  CHECK(fixture.Draw(prompt).overran);
  CHECK(fixture.queue.packets.empty());
}

TEST_CASE("An inline native name wraps between the surrounding prompt glyphs",
          "[render-font][ordered-field-text]") {
  struct Prompt final : Render::InformationTextTarget {
    Render::TextLayout layout;
    void Draw(const Render::TextLayout& text, int, int,
              const Render::FontStyle&) override {
      layout = text;
    }
  } prompt;
  ProgressiveFixture fixture;
  auto& box = fixture.box;
  box.kind = 4;
  box.chars_per_line = 2;
  const std::array name{Render::InlineTextGlyph{.cell = 2},
                        Render::InlineTextGlyph{.spacing = 6},
                        Render::InlineTextGlyph{.cell = 3, .palette = 2}};
  box.item_name = name;
  const Bytes encoded{Render::kTextChunkSize,   0, 1,
                      Render::kTextPrintString, 0, 4,
                      Render::kTextTerminator};
  box.text = encoded;
  const auto result = Render::DrawProgressiveTextBoxText(
      box, fixture.input, fixture.style, fixture.widths, fixture.args,
      fixture.queue, &prompt);
  CHECK_FALSE(result.overran);
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{1, 4});
  CHECK(box.previous_chunks == 4);
  const auto& glyphs = prompt.layout.glyphs;
  REQUIRE(glyphs.size() == 2);
  const std::array positions{glyphs.front().x, glyphs.back().x,
                             glyphs.back().y};
  CHECK(positions == std::array{46.0, 40.0, 63.0});
  CHECK(glyphs.back().palette == 2);
  CHECK(XOf(fixture.queue.packets.at(1)) == 46);
}

namespace {
Render::TextLayout ItemHelpLayout(const ProgressiveFixture& fixture) {
  const auto help =
      VS::Content::ParseNativeText("A{spacing:8}B\nA", "text.help");
  if (!help) FAIL(help.error());
  const auto font =
      VS::Menu::VariableTextFont("text.help", *help, fixture.widths, true);
  if (!font) FAIL(font.error());
  const auto layout = Render::LayoutNativeText(*help, *font, {304, 26, 1});
  if (!layout) FAIL(layout.error());
  return *layout;
}
}  // namespace

TEST_CASE("Native item help draws both lines and retires on text replacement",
          "[native-loot-labels][render-font]") {
  ProgressiveFixture fixture;
  fixture.box.kind = 4;
  fixture.box.speed = 1;
  const auto layout = ItemHelpLayout(fixture);
  fixture.box.instant_text = &layout;
  CHECK_FALSE(fixture.Draw({}).overran);
  REQUIRE(fixture.queue.packets.size() == 3);
  CHECK(fixture.box.done);
  CHECK(fixture.queue.packets.at(1).at(Render::kSpritePositionWord) ==
        Position(54, 50));
  CHECK(fixture.queue.packets.at(2).at(Render::kSpritePositionWord) ==
        Position(40, 63));
  fixture.queue.packets.clear();
  fixture.box.instant_text = nullptr;
  fixture.Draw({3, Render::kTextTerminator});
  CHECK(fixture.Glyphs() == std::vector<std::uint32_t>{3});
}

TEST_CASE("Instant notice confirmation waits for input before advancing once",
          "[render-font][notification-items]") {
  ProgressiveFixture fixture;
  const auto layout = ItemHelpLayout(fixture);
  fixture.box.kind = 4;
  fixture.box.speed = 1;
  fixture.box.instant_text = &layout;
  fixture.box.wait_for_page = true;
  CHECK_FALSE(fixture.Draw({}).advance_instant_page);
  CHECK_FALSE(fixture.box.done);
  CHECK(fixture.queue.packets.at(3).at(Render::kSpritePositionWord) ==
        Position(46, 63));
  fixture.input.confirm_pressed = true;
  CHECK_FALSE(fixture.Draw({}).advance_instant_page);
  fixture.input.confirm_pressed = false;
  CHECK(fixture.Draw({}).advance_instant_page);
  CHECK(fixture.box.speed == 1);
  fixture.box.wait_for_page = false;
  CHECK_FALSE(fixture.Draw({}).advance_instant_page);
  CHECK(fixture.box.done);
}

TEST_CASE("Progressive text prints unset and out-of-range strings empty",
          "[render-font]") {
  ProgressiveFixture missing;
  const auto counted =
      missing.Draw({Render::kTextPrintString, 4, 1, Render::kTextPrintString,
                    12, 2, Render::kTextTerminator});
  CHECK(missing.Glyphs() == std::vector<std::uint32_t>{1, 2});
  CHECK(counted.missing_strings == 2);
  CHECK(missing.box.done);
}

TEST_CASE("Progressive text stops a self-referencing string at the step cap",
          "[render-font]") {
  ProgressiveFixture loop;
  const Bytes self{Render::kTextPrintString, 0, Render::kTextTerminator};
  loop.args.strings[0] = self;
  const auto capped = loop.Draw(self);
  CHECK(capped.overran);
  CHECK(loop.queue.packets.empty());
  CHECK_FALSE(loop.box.done);
}

TEST_CASE("Progressive text font codes select the table and reset the speaker",
          "[render-font]") {
  ProgressiveFixture styled;
  styled.box.speaker_texture = 0;
  const auto reset =
      styled.Draw({Render::kTextFontControl, 5, 1, Render::kTextTerminator});
  CHECK(styled.Glyphs() ==
        std::vector<std::uint32_t>{1 + Render::kVariableFontGlyphsPerTable});
  CHECK(styled.style.table_select == 1);
  CHECK(reset.reset_speaker);
}

TEST_CASE("Scaled text box text lays out lines about the box frame",
          "[render-font]") {
  auto widths = SixPixelWidths();
  const Bytes text{5, Render::kTextNewline, 5, Render::kTextTerminator};
  Render::TextBoxText box;
  box.text = text;
  box.kind = 2;
  box.speed = 1;
  box.brightness = 0x80;
  box.frame_x = 10;
  box.x_indent = 4;
  box.frame_y = 20;
  box.y_indent = 2;
  Render::FontStyle style;
  QuadTarget target;

  Render::DrawScaledTextBoxText(box, 1 << 16, style, widths, target);
  REQUIRE(target.quads.size() == 2);
  CHECK(target.quads[0].left == target.quads[1].left);
  CHECK(target.quads[1].top - target.quads[0].top == 13);
  CHECK(style.color == 0x2C808080);

  box.speed = 0;
  QuadTarget idle;
  Render::DrawScaledTextBoxText(box, 1 << 16, style, widths, idle);
  CHECK(idle.quads.empty());
}

TEST_CASE("Glyph blending mixes the cell's colours into the pixels",
          "[render-font]") {
  std::array<std::uint16_t, Render::kGlyphCellPixels> cell{};
  cell.fill(0x1111);
  cell[0] = 0x0011;  // Pixels 2 and 3 of the first row are clear.
  std::array<std::uint16_t, Render::kGlyphPixelExpansionCount> expansion{};
  expansion[1] = 0x7FFF;
  std::vector<std::uint16_t> pixels(std::size_t{12} * 12, 0);

  Render::BlendGlyphIntoPixels(pixels, 12, cell, expansion,
                               Render::kFullGlyphAlpha);
  CHECK(pixels[0] == 0x7FFF);
  CHECK(pixels[2] == 0);
  CHECK(pixels[143] == 0x7FFF);

  std::ranges::fill(pixels, 0);
  Render::BlendGlyphIntoPixels(pixels, 12, cell, expansion, 0x8000);
  CHECK(pixels[0] == 0x3DEF);

  std::vector<std::uint16_t> short_span(20, 0);
  Render::BlendGlyphIntoPixels(short_span, 12, cell, expansion,
                               Render::kFullGlyphAlpha);
  CHECK(short_span[19] == 0x7FFF);
}

namespace {
class FakeVram final : public Render::VramPixelTarget {
 public:
  std::vector<Render::ScreenRect> reads;
  std::vector<Render::ScreenRect> uploads;
  std::vector<std::uint16_t> uploaded;

  void Read(const Render::ScreenRect& area,
            std::span<std::uint16_t> pixels) override {
    reads.push_back(area);
    std::ranges::fill(pixels, area.width == 3 ? 0x1111 : 0x1234);
  }
  void Upload(const Render::ScreenRect& area,
              std::span<const std::uint16_t> pixels) override {
    uploads.push_back(area);
    uploaded.assign(pixels.begin(), pixels.end());
  }
};

// One table-one glyph in a 4x2 box at (32, 32); the reads return 0x1111 for
// a glyph cell and 0x1234 for the framebuffer. The tables and the box view
// the fixture's members, so a fixture is never copied.
struct BlendFixture {
  std::array<std::uint16_t, Render::kVariableFontGlyphCount> widths =
      SixPixelWidths();
  std::array<std::uint16_t, Render::kGlyphPixelExpansionCount> expansion{};
  Render::VariableFontTables font{widths, expansion};
  Bytes text{0, Render::kTextTerminator};
  Render::TextBoxText box;
  Render::FontStyle style;
  FakeVram vram;

  BlendFixture() {
    expansion[1] = 0x7C00;
    box.text = text;
    box.x = box.x_indent = 32;
    box.y = box.y_indent = 32;
    box.chars_per_line = 4;
    box.line_count = 2;
    box.speed = 1;
  }

  bool Blend() {
    return Render::BlendTextBoxIntoFramebuffer(
        box, {.alpha = 0x10000, .framebuffer_x = 320, .skip_pressed = true},
        style, font, vram);
  }
};
}  // namespace

TEST_CASE("Framebuffer text uploads the box once and finishes it on skip",
          "[render-font]") {
  BlendFixture fixture;
  REQUIRE(fixture.Blend());
  REQUIRE(fixture.vram.uploads.size() == 1);
  CHECK(fixture.vram.uploads[0].x == 352);
  CHECK(fixture.vram.uploads[0].width == 58);
  CHECK(fixture.vram.uploads[0].height == 30);
  CHECK(fixture.style.table_select == 1);
  CHECK(fixture.box.speed == Render::kTextBoxSkipSpeed);
}

TEST_CASE(
    "Framebuffer text skips invalid alternate cells before reading pixels",
    "[render-font][font-bounds]") {
  BlendFixture fixture;
  const Bytes line{0xC1, 0, Render::kTextTerminator};
  fixture.box.text = line;
  REQUIRE(fixture.Blend());
  REQUIRE(fixture.vram.reads.size() == 2);
  CHECK(fixture.vram.reads.back().x == 832);
  CHECK(fixture.vram.reads.back().y == 108);
  CHECK(fixture.vram.uploaded.front() == 0x7C00);
}

TEST_CASE("Framebuffer text blends table-one glyph cells into the box",
          "[render-font]") {
  BlendFixture fixture;
  REQUIRE(fixture.Blend());
  // Glyph 189 is the first cell of table one.
  REQUIRE(fixture.vram.reads.size() == 2);
  CHECK(fixture.vram.reads[1].x == 832);
  CHECK(fixture.vram.reads[1].y == 108);
  CHECK(fixture.vram.uploaded[0] == 0x7C00);
  CHECK(fixture.vram.uploaded[12] == 0x1234);
}

TEST_CASE("Framebuffer text refuses a box off the screen", "[render-font]") {
  BlendFixture fixture;
  fixture.box.x = -1;
  CHECK_FALSE(Render::BlendTextBoxIntoFramebuffer(
      fixture.box, {.alpha = 0x10000}, fixture.style, fixture.font,
      fixture.vram));
  CHECK(fixture.vram.uploads.empty());
}

namespace {
auto VisibleGlyphs(const ChainQueue& queue) {
  std::vector<std::pair<std::uint32_t, std::uint32_t>> result;
  for (const auto& packet : queue.packets) {
    const auto cell = GlyphOf(packet);
    constexpr auto kBank = VS::Content::kVariableFontBankSize;
    if ((cell >= kBank + VS::Content::kVariableFontFirstBlank &&
         cell <= kBank + VS::Content::kVariableFontLastBlank) ||
        cell == kBank + VS::Content::kVariableFontFirstArrow + 1) {
      continue;
    }
    result.emplace_back(packet.at(Render::kSpritePositionWord),
                        packet.at(Render::kSpriteTextureWord));
  }
  return result;
}

void CompareDialogLine(const VS::Content::EventLine& line,
                       const VS::Content::EventScriptImport& provenance) {
  using VS::test_support::Required;
  CAPTURE(line.id);
  const auto restored = Required(
      VS::Content::OriginalDialogLine(line.markup, line.id, provenance));
  const auto bytes = Required(VS::Content::EncodeEventText(restored, line.id));
  Bytes original;
  for (const auto byte : bytes) {
    original.push_back(std::to_integer<std::uint8_t>(byte));
  }
  const auto tokens =
      Required(VS::Content::ParseDialogText(line.markup, line.id));
  for (const auto speed : {1, 8, 65535}) {
    CAPTURE(speed);
    ProgressiveFixture typed;
    ProgressiveFixture encoded;
    typed.box.kind = 7;
    typed.box.chars_per_line = 24;
    typed.box.speed = static_cast<std::uint16_t>(speed);
    typed.widths = VS::test_support::StockFonts().advances;
    typed.args.integers = {12, 34, 56};
    encoded.box = typed.box;
    encoded.widths = typed.widths;
    encoded.args = typed.args;
    typed.box.dialog = tokens;
    const auto expected = encoded.Draw(original);
    const auto actual = typed.Draw({});
    CHECK_FALSE(actual.overran);
    CHECK(typed.box.speed == encoded.box.speed);
    CHECK(typed.box.previous_chunks == encoded.box.previous_chunks);
    CHECK(typed.box.done == encoded.box.done);
    CHECK(actual.sound == expected.sound);
    CHECK(VisibleGlyphs(typed.queue) == VisibleGlyphs(encoded.queue));
  }
}
}  // namespace

TEST_CASE(
    "Every imported dialog matches original visible glyphs and reveal budgets",
    "[dialog-text][extract]") {
  namespace content = VS::Content;
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted native events unavailable");
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  const auto files = content::DirectoryFileReader(store.Root());
  const auto* manifest = store.Conversions();
  if (!manifest) FAIL("missing converted events");
  std::size_t count = 0;
  for (const auto& output : manifest->outputs) {
    if (output.converter != content::kEventScriptConverter.name ||
        !output.source.starts_with("EVENT/")) {
      continue;
    }
    const auto id = output.id.substr(output.id.find('.') + 1);
    const auto script =
        VS::test_support::Required(content::LoadEventScript(store, id));
    const auto bytes = files(content::EventImportPath(id));
    if (!bytes) FAIL("missing event import");
    const auto provenance =
        VS::test_support::Required(content::ParseEventImport(*bytes, id, id));
    for (const auto& line : script->text) {
      CompareDialogLine(line, provenance);
      ++count;
    }
  }
  CHECK(count == 761);
}

namespace {
void CheckRevealFrame(const ProgressiveFixture& typed,
                      const ProgressiveFixture& encoded,
                      const Render::ProgressiveTextResult& actual,
                      const Render::ProgressiveTextResult& expected) {
  CHECK(typed.queue.packets == encoded.queue.packets);
  CHECK(typed.box.previous_chunks == 3);
  CHECK(typed.box.speed == encoded.box.speed);
  CHECK(typed.box.speaker_pause == encoded.box.speaker_pause);
  CHECK(typed.box.arrow_frame == encoded.box.arrow_frame);
  CHECK(actual.sound == expected.sound);
  CHECK(actual.next_page.has_value() == expected.next_page.has_value());
  CHECK_FALSE(typed.box.done);
}

void CheckContinuation(const ProgressiveFixture& typed,
                       const Render::ProgressiveTextResult& actual) {
  REQUIRE(actual.next_page.has_value());
  const auto next = actual.next_page.value_or(Render::TextPosition{});
  CHECK(next.source == Render::kTextBoxString);
  CHECK(next.offset == 9);
  CHECK(typed.box.speed == 1);
}
}  // namespace

TEST_CASE("Dialog reveal costs and continuation match the original frames",
          "[render-font][dialog-text]") {
  using Op = VS::Core::String::DialogOp;
  const VS::Core::String::DialogText dialog{
      {Op::kSound, 7},        {Op::kSpeakerPause, 5}, {Op::kGlyphCost, 0},
      {Op::kGlyph, 1},        {Op::kRevealGap, 6, 6}, {Op::kGlyphCost, 1},
      {Op::kRevealGap, 6, 6}, {Op::kConfirm},         {Op::kPage},
      {Op::kGlyph, 2}};
  const Bytes original{0xF9, 7,    0xFC, 5,    0xF8, 0,    1,
                       0x8F, 0xF8, 1,    0x8F, 0xE6, 0xE5, 2};
  ProgressiveFixture typed;
  ProgressiveFixture encoded;
  typed.box.speed = 1;
  typed.box.arrow_frame = 7;
  typed.box.speaker_texture = 0;
  typed.box.speaker_pause = 1;
  encoded.box = typed.box;
  typed.box.dialog = dialog;
  for (int frame = 0; frame < 4; ++frame) {
    CAPTURE(frame);
    typed.input.confirm_pressed = encoded.input.confirm_pressed = frame == 2;
    const auto expected = encoded.Draw(original);
    const auto actual = typed.Draw({9});
    CheckRevealFrame(typed, encoded, actual, expected);
    if (frame == 0) {
      CHECK(actual.sound == 7);
      CHECK(typed.box.speaker_pause == -4);
      CHECK(typed.box.speed == 2);
    } else if (frame == 1) {
      REQUIRE_FALSE(typed.queue.packets.empty());
      CHECK(GlyphOf(typed.queue.packets.back()) == 0xBB);
      CHECK(XOf(typed.queue.packets.back()) == 58);
    } else if (frame == 3) {
      CheckContinuation(typed, actual);
    }
  }
}

namespace {
void CompareScaledDialog(ProgressiveFixture& typed,
                         ProgressiveFixture& encoded) {
  QuadTarget expected;
  QuadTarget actual;
  Render::DrawScaledTextBoxText(encoded.box, 1 << 16, encoded.style,
                                encoded.widths, expected);
  Render::DrawScaledTextBoxText(typed.box, 1 << 16, typed.style, typed.widths,
                                actual);
  REQUIRE(actual.quads.size() == 3);
  REQUIRE(expected.quads.size() == actual.quads.size());
  for (std::size_t i = 0; i < actual.quads.size(); ++i) {
    const auto& a = actual.quads.at(i);
    const auto& b = expected.quads.at(i);
    CHECK(std::array{a.left, a.top} == std::array{b.left, b.top});
    CHECK(std::array{a.u, a.v} == std::array{b.u, b.v});
    CHECK(a.palette_offset == b.palette_offset);
  }
  // 298 measured pixels / 6 = 49 units; draw with the alternate advance.
  CHECK(actual.quads.front().left == 3);
  CHECK(actual.quads.at(1).left == 20);
  CHECK(actual.quads.back().left == 147);
}

void CompareBlendedDialog(const ProgressiveFixture& typed,
                          const ProgressiveFixture& encoded) {
  BlendFixture pixels;
  BlendFixture reference;
  pixels.box = typed.box;
  reference.box = encoded.box;
  pixels.widths = reference.widths = typed.widths;
  REQUIRE(reference.Blend());
  REQUIRE(pixels.Blend());
  CHECK(pixels.vram.uploaded == reference.vram.uploaded);
  REQUIRE(pixels.vram.reads.size() == 4);
  CHECK(pixels.vram.reads.at(1).y == 108);
  CHECK(pixels.vram.reads.back().y == 0);
  CHECK(pixels.style.palette_offset == 0);
  CHECK(pixels.box.speed == Render::kTextBoxSkipSpeed);
}
}  // namespace

TEST_CASE("Dialog justification and integer fields match all three readers",
          "[render-font][dialog-text]") {
  using Op = VS::Core::String::DialogOp;
  const VS::Core::String::DialogText dialog{
      {Op::kJustify},          {Op::kAlternateFont}, {Op::kPalette, 2},
      {Op::kGlyph, 1},         {Op::kMeasure, 0, 6}, {Op::kRevealGap, 6, 6},
      {Op::kSpacing, -6, 250}, {Op::kDown, 2},       {Op::kDecimal, 9, 0, 3},
      {Op::kHex, 8, 0, 2},     {Op::kGlyph, 2},      {Op::kNewline},
      {Op::kBaseFont},         {Op::kDecimal, 0},    {Op::kHex, 1},
      {Op::kGlyph, 3}};
  // The unused 0xF6 command's parameter contributes glyph 4 to measurement.
  const Bytes original{0xFB, 4,    0xFB, 5,    0xFB, 2,    1,    0xF6, 4,
                       0x8F, 0xFA, 250,  0xFB, 16,   0xFE, 39,   0xFD, 28,
                       2,    0xE8, 0xFB, 6,    0xFE, 0,    0xFD, 1,    3};
  ProgressiveFixture typed;
  ProgressiveFixture encoded;
  typed.box.kind = 4;
  typed.box.speed = 20;
  typed.box.chars_per_line = 25;
  typed.box.line_count = 2;
  typed.box.x_indent = typed.box.y_indent = 0;
  typed.widths[1] = 12;
  typed.widths[190] = 17;
  typed.args.integers[9] = -7;
  typed.args.integers[8] = 0x1F;
  typed.args.integers[0] = 42;
  encoded.box = typed.box;
  encoded.widths = typed.widths;
  encoded.args = typed.args;
  typed.box.dialog = dialog;
  encoded.Draw(original);
  typed.Draw({9});
  CHECK(typed.box.done);
  CHECK(typed.box.previous_chunks == 13);
  CHECK(typed.queue.packets == encoded.queue.packets);
  CHECK(typed.Glyphs() == std::vector<std::uint32_t>{190, 356, 189, 189, 196,
                                                     190, 204, 191, 4, 2, 0,
                                                     3});
  CHECK(typed.style.palette_offset == 6);

  CompareScaledDialog(typed, encoded);
  CompareBlendedDialog(typed, encoded);
}

namespace {
void CheckWideDialogLayout(ProgressiveFixture& fixture) {
  QuadTarget target;
  Render::DrawScaledTextBoxText(fixture.box, 1 << 15, fixture.style,
                                fixture.widths, target);
  REQUIRE(target.quads.size() == 3);
  CHECK(target.quads.at(1).left == 133);
  CHECK(target.quads.back().left == 74);
  BlendFixture pixels;
  pixels.box = fixture.box;
  REQUIRE(pixels.Blend());
  REQUIRE(pixels.vram.reads.size() == 3);
  CHECK(pixels.vram.uploaded.at(266) == 0x7C00);
}
}  // namespace

TEST_CASE("Dialog spacing exceeds a byte without wrapping framebuffer bounds",
          "[render-font][dialog-text]") {
  using Op = VS::Core::String::DialogOp;
  const VS::Core::String::DialogText dialog{
      {Op::kJustify},
      {Op::kGlyph, -1},
      {Op::kGlyph, Render::kVariableFontGlyphCount},
      {Op::kDecimal, 10, 0, 2},
      {Op::kGlyph, 1},
      {Op::kSpacing, 256},
      {Op::kSpacing, -6},
      {Op::kMeasure, 78, 12},
      {Op::kRevealGap, 4, 18},
      {Op::kGlyph, 188},
      {Op::kNewline},
      {Op::kSpacing, 1 << 30},
      {Op::kSpacing, 1 << 30},
      {Op::kSpacing, 1 << 30},
      {Op::kSpacing, 1 << 30},
      {Op::kGlyph, 3}};
  ProgressiveFixture fixture;
  fixture.box.dialog = dialog;
  fixture.box.chars_per_line = 25;
  fixture.box.line_count = 2;
  fixture.box.x_indent = fixture.box.y_indent = 0;
  fixture.Draw({});
  CHECK(fixture.box.previous_chunks == 4);
  REQUIRE(fixture.queue.packets.size() == 3);
  CHECK(XOf(fixture.queue.packets.front()) == 6);
  CHECK(XOf(fixture.queue.packets.at(1)) == 266);
  CHECK(XOf(fixture.queue.packets.back()) == 149);
  CheckWideDialogLayout(fixture);
}

TEST_CASE("Room dialog spends a reveal step even when the bank hides a cell",
          "[render-font][dialog-text][font-bounds]") {
  const auto line = VS::test_support::Required(
      VS::Content::ParseDialogText("{glyph:BD}5", "room.line"));
  ProgressiveFixture plain;
  plain.box.kind = 4;
  plain.box.dialog = line;
  plain.Draw({});
  CHECK(plain.Glyphs() == std::vector<std::uint32_t>{189, 5});
  ProgressiveFixture shaped;
  shaped.box.kind = 7;
  shaped.box.dialog = line;
  shaped.Draw({});
  REQUIRE(shaped.Glyphs() == std::vector<std::uint32_t>{194});
  CHECK(XOf(shaped.queue.packets.front()) == 40);
  CHECK(shaped.box.previous_chunks == 2);
}

TEST_CASE("An empty dialog suppresses stale text in all three readers",
          "[render-font][dialog-text]") {
  ProgressiveFixture fixture;
  fixture.box.dialog.emplace();
  fixture.Draw({1});
  CHECK(fixture.box.done);
  CHECK(fixture.queue.packets.empty());
  QuadTarget target;
  Render::DrawScaledTextBoxText(fixture.box, 1 << 16, fixture.style,
                                fixture.widths, target);
  CHECK(target.quads.empty());
  BlendFixture pixels;
  pixels.box.dialog.emplace();
  REQUIRE(pixels.Blend());
  CHECK(pixels.vram.reads.size() == 1);
  CHECK(pixels.box.speed == Render::kTextBoxSkipSpeed);
}
