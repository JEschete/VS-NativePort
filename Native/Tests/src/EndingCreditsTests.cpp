#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ConvertedImages.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingArt.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Gte.hpp"
#include "Core/Math/Interpolation.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Ending/EndingLive.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/CreditsFontConversion.hpp"
#include "Extract/CreditsTimelineConversion.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"
#include "TestSupport/StaffRollImages.hpp"

namespace {
namespace Credits = VS::Ending::Credits;
namespace Ending = VS::Ending;
namespace Math = VS::Core::Math;
namespace Render = VS::Render;
using VS::test_support::BlankStaffRollImage;
using VS::test_support::ChannelWarnings;
using VS::test_support::EndingDisplayRecorder;
using VS::test_support::FrameBufferAllocation;
using DisplayRecorder = EndingDisplayRecorder<Ending::DisplayHost>;

constexpr std::int16_t kScrollSpeed = -128;
using EventKind = VS::Content::CreditsEventKind;
using VS::Content::CreditsEvent;
using VS::Content::CreditsFace;
// The text palette (960, 480) and texture page.
constexpr std::uint16_t kTextPalette = 30780;
constexpr std::uint16_t kTextPage = 31;

// The staff roll's host: the display recorder plus its timeline, font
// metrics, images and music, logged in `calls` beside the display calls.
class FakeCreditsHost final
    : public EndingDisplayRecorder<Credits::StaffRollHost> {
 public:
  VS::Content::CreditsTimeline timeline;
  bool has_timeline = true;
  // No glyphs: every character is refused until a test sets its widths.
  VS::Content::CreditsFont font;
  bool has_font = true;
  // What LoadStaffRollImages loads; every staff-roll image by default.
  VS::test_support::StaffRollImageMap stored_images =
      VS::test_support::BlankStaffRollImages();
  std::vector<int> projection_depths;
  std::vector<std::array<Credits::ModelVertex, Ending::kQuadCorners>> projected;
  bool clear_committed = true;

  void BeginRippleProjection(int depth) override {
    projection_depths.push_back(depth);
  }
  // Projects each vertex straight onto its x and y.
  [[nodiscard]] std::array<Ending::ScreenPoint, Ending::kQuadCorners>
  ProjectQuad(const std::array<Credits::ModelVertex, Ending::kQuadCorners>&
                  vertices) override {
    projected.push_back(vertices);
    std::array<Ending::ScreenPoint, Ending::kQuadCorners> corners{};
    std::ranges::transform(vertices, corners.begin(),
                           [](const Credits::ModelVertex& vertex) {
                             return Ending::ScreenPoint{vertex.x, vertex.y};
                           });
    return corners;
  }
  void StartEndingMusic(const VS::Audio::XaStreamRequest& music) override {
    calls.push_back(std::format("music {} {}", music.stream, music.volume));
  }
  void StopMusic() override { calls.emplace_back("stop music"); }
  void LoadStaffRollImages() override {
    calls.emplace_back("load images");
    images_ = stored_images;
  }
  [[nodiscard]] const VS::Content::NativeImage* StaffRollImage(
      std::string_view id) const override {
    const auto found = images_.find(id);
    return found != images_.end() ? &found->second : nullptr;
  }
  void ReleaseStaffRollImages() override {
    calls.emplace_back("release images");
    images_.clear();
  }
  [[nodiscard]] const VS::Content::CreditsTimeline* Timeline() override {
    return has_timeline ? &timeline : nullptr;
  }
  [[nodiscard]] const VS::Content::CreditsFont* Font() override {
    return has_font ? &font : nullptr;
  }
  [[nodiscard]] bool UpdateClearProgress() override {
    calls.emplace_back("update progress");
    return clear_committed;
  }
  void ShowClearResults() override { calls.emplace_back("show results"); }

 private:
  VS::test_support::StaffRollImageMap images_;
};

std::vector<std::uint8_t> Script(std::initializer_list<int> values) {
  std::vector<std::uint8_t> script;
  std::ranges::transform(values, std::back_inserter(script), [](int value) {
    return static_cast<std::uint8_t>(value);
  });
  return script;
}

CreditsEvent Event(EventKind kind, std::uint32_t frames = 0,
                   std::size_t illustration = 0) {
  return {.kind = kind, .frames = frames, .illustration = illustration};
}

CreditsEvent Line(std::string text, CreditsFace face = CreditsFace::kFirst,
                  bool underline = false, std::vector<std::size_t> kern = {}) {
  return {.kind = EventKind::kText,
          .line = {.text = std::move(text),
                   .face = face,
                   .underline = underline,
                   .kern = std::move(kern)}};
}

// The first count cells; glyph n is 5 + n % 4 pixels wide.
VS::Content::CreditsFont TestFont(std::size_t count) {
  VS::Content::CreditsFont font;
  for (std::size_t glyph = 0; glyph < count; ++glyph) {
    const auto bank = static_cast<VS::Content::CreditsFontBank>(
        glyph / VS::Content::kCreditsFontBankCells);
    const auto code =
        static_cast<std::uint8_t>(VS::Content::kCreditsFontFirstCode +
                                  (glyph % VS::Content::kCreditsFontBankCells));
    font.glyphs.push_back(
        {.id = VS::Content::CreditsGlyphIdentity(bank, code),
         .bank = bank,
         .code = code,
         .advance = static_cast<std::uint8_t>(5 + (glyph % 4))});
  }
  return font;
}

std::int16_t Width(std::initializer_list<int> text, std::size_t glyphs = 224) {
  const auto bytes = Script(text);
  return Credits::MeasureTextWidth(bytes, TestFont(glyphs));
}

std::vector<int> SpriteBrightness(
    const std::vector<Ending::SpriteDraw>& sprites) {
  std::vector<int> levels;
  std::ranges::transform(sprites, std::back_inserter(levels),
                         &Ending::SpriteDraw::brightness);
  return levels;
}

std::vector<Credits::ElementKind> Kinds(const Credits::State& state,
                                        std::size_t count) {
  std::vector<Credits::ElementKind> kinds;
  std::ranges::transform(std::span(state.elements).first(count),
                         std::back_inserter(kinds), &Credits::Element::kind);
  return kinds;
}

Ending::SpriteDraw TextSprite(Ending::ScreenPoint position,
                              Ending::TexelPoint texel, std::int16_t width) {
  return {.ordering_slot = 3,
          .position = position,
          .texel = texel,
          .width = width,
          .height = 16,
          .palette = kTextPalette,
          .brightness = 100};
}

// An underline cap: the left one at u 0 and the right one at u 168.
Ending::SpriteDraw UnderlineCap(Ending::ScreenPoint position, std::uint8_t u) {
  return {.ordering_slot = 3,
          .position = position,
          .texel = {u, 208},
          .width = 16,
          .height = 3,
          .palette = kTextPalette,
          .brightness = 100};
}
}  // namespace

TEST_CASE("AddElement starts the first free slot after the main one",
          "[ending][ending-results-credits]") {
  Credits::State state;
  state.elements[1] = {.phase = 2};
  state.elements[2].animation_frame = 9;
  Credits::Element* element =
      Credits::AddElement(state, Credits::ElementKind::kBackground);
  CHECK(element == &state.elements[2]);
  CHECK(element->kind == Credits::ElementKind::kBackground);
  CHECK((element->phase == 1 && element->animation_frame == 0));
  CHECK(state.elements[0].phase == 0);
  Credits::ResetElements(state);
  CHECK(std::ranges::all_of(state.elements, [](const Credits::Element& slot) {
    return slot.phase == 0;
  }));
}

TEST_CASE("AddElement refuses a new element when every slot is in use",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  Credits::State state;
  for (Credits::Element& element : state.elements) element.phase = 1;
  state.elements[0].phase = 0;
  CHECK(Credits::AddElement(state, Credits::ElementKind::kFinCaption) ==
        nullptr);
  CHECK(state.elements[0].kind == Credits::ElementKind::kNone);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits element refused: all 31 slots are in use"});
}

TEST_CASE("ReserveMainElement starts the main slot only while it is free",
          "[ending][ending-results-credits]") {
  Credits::State state;
  Credits::Element* main = Credits::ReserveMainElement(
      state, Credits::ElementKind::kFadeInBackground);
  CHECK(main == &state.elements[0]);
  CHECK(main->phase == 1);
  CHECK(Credits::ReserveMainElement(
            state, Credits::ElementKind::kFadeOutBackground) == nullptr);
  CHECK(state.elements[0].kind == Credits::ElementKind::kFadeInBackground);
}

TEST_CASE("DrawElements frees finished slots and draws the active ones",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  Credits::State state;
  state.elements[0] = {.kind = Credits::ElementKind::kBackground, .phase = -1};
  state.elements[1] = {.phase = 1};
  state.elements[2] = {.kind = Credits::ElementKind::kBackground, .phase = 1};
  state.elements[3] = {.kind = Credits::ElementKind::kScrollingCopyright,
                       .phase = 1};
  FakeCreditsHost host;
  CHECK(Credits::DrawElements(state, host) == 3);
  CHECK((state.elements[0].phase == 0 && state.elements[1].phase == 0));
  CHECK(host.sprites.size() == 3);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits element refused: phase 1 has no renderer; freeing it"});
}

TEST_CASE("ExecuteScript starts each timeline element until a wait",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Line("HI"),
                          Event(EventKind::kIllustrations),
                          Event(EventKind::kCopyright),
                          Event(EventKind::kTitleLogo),
                          Event(EventKind::kFinCaption),
                          Event(EventKind::kRipple),
                          Event(EventKind::kFadeIn),
                          Event(EventKind::kFreezeScroll),
                          Event(EventKind::kHold, 140, 2),
                          Event(EventKind::kWait, 6),
                          Event(EventKind::kEnd)};
  Credits::State state;
  state.scroll_speed_fixed8 = kScrollSpeed;
  Credits::ExecuteScript(state, host);
  using Kind = Credits::ElementKind;
  CHECK(Kinds(state, 8) ==
        std::vector<Kind>{Kind::kFadeInBackground, Kind::kScrollingText,
                          Kind::kIllustration, Kind::kScrollingCopyright,
                          Kind::kScrollingTitleLogo, Kind::kFinCaption,
                          Kind::kPhantomPainRipple, Kind::kNone});
  CHECK(state.elements[1].text_event == 0);
  CHECK(state.scroll_speed_fixed8 == 0);
  CHECK(state.illustration.hold_frames[2] == 140);
  CHECK((state.event_cursor == 10 && state.event_delay_frames == 6));
  CHECK_FALSE(state.has_finished);
}

TEST_CASE("ExecuteScript counts down a wait and then reaches the end",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kWait, 2), Event(EventKind::kEnd)};
  Credits::State state;
  Credits::ExecuteScript(state, host);
  CHECK(state.event_delay_frames == 2);
  Credits::ExecuteScript(state, host);
  Credits::ExecuteScript(state, host);
  CHECK((state.event_delay_frames == 0 && !state.has_finished));
  Credits::ExecuteScript(state, host);
  CHECK(state.has_finished);
  CHECK(state.event_cursor == 2);
}

TEST_CASE("ExecuteScript fades out once and refuses a second fade-out",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kFadeOut),
                          Event(EventKind::kFadeOut), Event(EventKind::kEnd)};
  Credits::State state;
  Credits::ExecuteScript(state, host);
  CHECK(state.elements[0].kind == Credits::ElementKind::kFadeOutBackground);
  CHECK(state.elements[0].width == 0);
  CHECK((state.event_cursor == 3 && state.has_finished));
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits fade-out refused: the main element is in use"});
}

TEST_CASE(
    "ExecuteScript ends the staff roll without an end event or a "
    "timeline",
    "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  Credits::State state;
  host.timeline.events = {Event(EventKind::kFreezeScroll)};
  Credits::ExecuteScript(state, host);
  CHECK(state.has_finished);
  host.timeline.events = {Event(EventKind::kHold, 9, 16)};
  state = {};
  Credits::ExecuteScript(state, host);
  CHECK(state.has_finished);
  CHECK(state.illustration.hold_frames ==
        decltype(state.illustration.hold_frames){});
  host.has_timeline = false;
  state = {};
  Credits::ExecuteScript(state, host);
  CHECK(state.has_finished);
  const std::string no_end =
      "Credits timeline refused: it has 1 events and no end event; ending the "
      "staff roll";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            no_end,
            "Credits hold time refused: illustration 16 is past the 16 timers",
            no_end,
            "Credits timeline refused: none is loaded; ending the staff roll"});
}

TEST_CASE("MeasureTextWidth overlaps glyphs and follows the table codes",
          "[ending][ending-results-credits]") {
  // 'A' (glyph 33) is 6 wide and 'B' (34) 7; after code 2 'A' is glyph 145.
  CHECK(Width({5, 'A', 'B', 2, 'A', 31}) == 15);
  CHECK(Width({3, 2, 1, 'A'}) == 5);
  CHECK(Width({2, ' ', 3}) == 4);
}

TEST_CASE("MeasureTextWidth clamps the text and skips unknown glyphs",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  CHECK(Width({9, 'A', 'B'}) == 11);
  CHECK(Width({}) == 0);
  CHECK(Width({1, 'z'}, 40) == 0);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits text of 9 characters runs past its line; using 2",
            "Credits text refused: the timeline holds no line",
            "Credits glyph 90 refused: the width table has 40 entries"});
}

TEST_CASE("DrawScrollingText centres its glyphs and underlines the line",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Line("AB", CreditsFace::kFirst, true)};
  host.font = TestFont(224);
  Credits::State state{.scroll_speed_fixed8 = kScrollSpeed,
                       .background_brightness = 100};
  Credits::Element element{.phase = 1, .text_event = 0};
  Credits::DrawScrollingText(element, state, host);
  CHECK((element.width == 11 && element.phase == 2));
  CHECK(host.sprites ==
        std::vector<Ending::SpriteDraw>{TextSprite({154, 223}, {16, 32}, 6),
                                        TextSprite({159, 223}, {32, 32}, 7),
                                        UnderlineCap({139, 240}, 0),
                                        UnderlineCap({166, 240}, 168)});
  CHECK(host.textured_quads ==
        std::vector<Ending::TexturedQuadDraw>{
            {.ordering_slot = 3,
             .corners = {{{155, 240}, {166, 240}, {155, 243}, {166, 243}}},
             .texels = {{{8, 208}, {16, 208}, {8, 211}, {16, 211}}},
             .palette = kTextPalette,
             .texture_page = kTextPage,
             .brightness = 100}});
  CHECK(host.page_changes ==
        std::vector<Ending::TexturePageChange>{{3, kTextPage}});
}

TEST_CASE(
    "DrawScrollingText fixes the cap heights and frees the line above "
    "the screen",
    "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Line("A", CreditsFace::kSecond, true, {0})};
  host.font = TestFont(224);
  const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed};
  Credits::Element element{
      .phase = 2, .x_fixed8 = 50 << 8, .y_fixed8 = 100 << 8, .text_event = 0};
  Credits::DrawScrollingText(element, state, host);
  // The second table's underline sits 18 below the line, and the backspace
  // pulls 'A' (glyph 145) back a pixel.
  CHECK(host.sprites.at(0).position == Ending::ScreenPoint{49, 99});
  CHECK(host.sprites.at(0).texel == Ending::TexelPoint{16, 144});
  CHECK(host.sprites.at(1).position.y == 117);
  host.sprites.clear();
  element.y_fixed8 = -(12 << 8);
  Credits::DrawScrollingText(element, state, host);
  CHECK(element.phase == -1);
  CHECK(host.sprites.empty());
}

TEST_CASE(
    "Credits text past the font table measures nothing and draws like the "
    "original",
    "[ending][ending-results-credits][credits-font]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  // Second-bank 0x90 is cell 224, one past the table; 0xB0 is cell 256,
  // which the drawn glyph's byte wraps to cell 0.
  host.timeline.events = {Line("\x90\xB0", CreditsFace::kSecond)};
  host.font = TestFont(224);
  const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed,
                             .background_brightness = 100};
  Credits::Element element{.phase = 1, .text_event = 0};
  Credits::DrawScrollingText(element, state, host);
  CHECK(element.width == 0);
  REQUIRE(host.sprites.size() == 2);
  CHECK(host.sprites[0] == TextSprite({160, 223}, {0, 224}, 0));
  CHECK(host.sprites[1] == TextSprite({159, 223}, {0, 0}, 5));
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits glyph 224 refused: the width table has 224 entries",
            "Credits glyph 256 refused: the width table has 224 entries",
            "Credits glyph 224 refused: the width table has 224 entries"});
}

TEST_CASE("Credits text refuses to draw without font metrics",
          "[ending][ending-results-credits][credits-font]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  host.timeline.events = {Line("A")};
  host.has_font = false;
  const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed};
  Credits::Element element{.phase = 1, .text_event = 0};
  Credits::DrawScrollingText(element, state, host);
  CHECK(element.phase == -1);
  CHECK(host.sprites.empty());
  CHECK(warnings.messages ==
        std::vector<std::string>{"Credits text refused: no font metrics"});
}

TEST_CASE("An authored credits font width moves the centred staff roll text",
          "[ending][ending-results-credits][credits-font]") {
  // The table as authored: 'A' (first bank 65) widened from 6 to 12.
  auto csv = VS::Content::FormatCreditsFont(TestFont(224));
  const std::string row = "credits-glyph.first.capital-a,A,first,65,";
  const auto at = csv.find(row + "6\n");
  REQUIRE(at != std::string::npos);
  csv.replace(at, row.size() + 2, row + "12\n");
  const auto authored = VS::Content::ParseCreditsFont(csv);
  REQUIRE(authored);
  const auto layout = [](const VS::Content::CreditsFont& font) {
    FakeCreditsHost host;
    host.timeline.events = {Line("ABC")};
    host.font = font;
    const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed,
                               .background_brightness = 100};
    Credits::Element element{.phase = 1, .text_event = 0};
    Credits::DrawScrollingText(element, state, host);
    return std::pair{element, host.sprites};
  };
  const auto [original, original_sprites] = layout(TestFont(224));
  const auto [edited, edited_sprites] = layout(*authored);
  // 6 + 7 + 8 overlapping by one is 18 wide, centred at 151; 12 + 7 + 8 is
  // 24, centred at 148.
  CHECK((original.width == 18 && original.x_fixed8 == 151 << 8));
  CHECK((edited.width == 24 && edited.x_fixed8 == 148 << 8));
  REQUIRE(edited_sprites.size() == 3);
  CHECK(edited_sprites[0] == TextSprite({148, 223}, {16, 32}, 12));
  CHECK(edited_sprites[1] == TextSprite({159, 223}, {32, 32}, 7));
  CHECK(edited_sprites[2] == TextSprite({165, 223}, {48, 32}, 8));
}

namespace {
// The module span the original measured and drew from: past the 224 widths
// it ran into the embedded TIMs; the longest second-bank code reaches 335.
constexpr std::size_t kLegacyWidthBytes = 336;

// The configured extracted ENDING.PRG; empty when the disc is not extracted.
std::vector<std::byte> ConfiguredEnding() {
  const std::filesystem::path module{"Native\\data\\disc\\ENDING\\ENDING.PRG"};
  if (!std::filesystem::is_regular_file(module)) return {};
  auto bytes = VS::Extract::ReadFileBytes(module);
  REQUIRE(bytes);
  if (!bytes) return {};
  REQUIRE(bytes->size() >=
          VS::Extract::kCreditsFontSourceOffset + kLegacyWidthBytes);
  REQUIRE(bytes->size() >= VS::Extract::kCreditsHoldFramesOffset +
                               VS::Extract::kCreditsHoldFramesBytes);
  return std::move(*bytes);
}

// The font the original measured with: every byte of the legacy span as a
// glyph advance.
VS::Content::CreditsFont LegacyFont(std::span<const std::byte> module) {
  VS::Content::CreditsFont legacy;
  for (const auto byte : module.subspan(VS::Extract::kCreditsFontSourceOffset,
                                        kLegacyWidthBytes)) {
    legacy.glyphs.push_back({.id = {},
                             .bank = VS::Content::CreditsFontBank::kFirst,
                             .code = VS::Content::kCreditsFontFirstCode,
                             .advance = std::to_integer<std::uint8_t>(byte)});
  }
  return legacy;
}

// The credits timeline imported from `module`'s byte script and hold table.
auto DecodeConfiguredTimeline(std::span<const std::byte> module) {
  return VS::Extract::DecodeCreditsTimeline(
      module.subspan(VS::Extract::kCreditsScriptOffset,
                     VS::Extract::kCreditsScriptBytes),
      module.subspan(VS::Extract::kCreditsHoldFramesOffset,
                     VS::Extract::kCreditsHoldFramesBytes));
}

// The indices of `timeline`'s credit lines.
std::vector<std::size_t> CreditLines(
    const VS::Content::CreditsTimeline& timeline) {
  std::vector<std::size_t> texts;
  for (std::size_t index = 0; index < timeline.events.size(); ++index) {
    if (timeline.events[index].kind == EventKind::kText) {
      texts.push_back(index);
    }
  }
  return texts;
}

// The width, position and draws of `timeline`'s credit line `text` laid out
// with `font`.
auto LaidOut(const VS::Content::CreditsTimeline& timeline,
             const VS::Content::CreditsFont& font, std::size_t text) {
  FakeCreditsHost host;
  host.timeline = timeline;
  host.font = font;
  const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed,
                             .background_brightness = 100};
  Credits::Element element{.phase = 1, .text_event = text};
  Credits::DrawScrollingText(element, state, host);
  return std::tuple{element.width, element.x_fixed8, host.sprites,
                    host.textured_quads};
}
}  // namespace

TEST_CASE(
    "The imported credits font lays out the configured staff roll exactly as "
    "the original widths",
    "[ending][ending-results-credits][credits-font][extract]") {
  const auto bytes = ConfiguredEnding();
  if (bytes.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = VS::Extract::DecodeCreditsFont(
      std::span(bytes).subspan(VS::Extract::kCreditsFontSourceOffset,
                               VS::Extract::kCreditsFontSourceBytes));
  REQUIRE(imported);
  const auto legacy = LegacyFont(bytes);
  const auto timeline = DecodeConfiguredTimeline(bytes);
  REQUIRE(timeline);
  const ChannelWarnings warnings("ending");
  for (const auto text : CreditLines(timeline->timeline)) {
    INFO("text at timeline event " << text);
    CHECK(LaidOut(timeline->timeline, imported->definitions, text) ==
          LaidOut(timeline->timeline, legacy, text));
  }
  // No line reaches past the 224 widths, so neither font refuses a glyph.
  CHECK(warnings.messages.empty());
}

TEST_CASE("The configured credits timeline holds 300 credit lines",
          "[ending][ending-results-credits][credits-font][extract]") {
  const auto bytes = ConfiguredEnding();
  if (bytes.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto timeline = DecodeConfiguredTimeline(bytes);
  REQUIRE(timeline);
  CHECK(CreditLines(timeline->timeline).size() == 300);
}

TEST_CASE("DrawScrollingCopyright scrolls its sprite up from the bottom",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  const Credits::State state{.scroll_speed_fixed8 = kScrollSpeed,
                             .background_brightness = 90};
  Credits::Element element{.phase = 1};
  Credits::DrawScrollingCopyright(element, state, host);
  CHECK(host.sprites == std::vector<Ending::SpriteDraw>{{.ordering_slot = 3,
                                                         .position = {100, 223},
                                                         .texel = {0, 0x30},
                                                         .width = 0x78,
                                                         .height = 0x10,
                                                         .palette = 4156,
                                                         .brightness = 90}});
  CHECK(host.page_changes == std::vector<Ending::TexturePageChange>{{3, 47}});
  element.y_fixed8 = -(12 << 8);
  Credits::DrawScrollingCopyright(element, state, host);
  CHECK(element.phase == -1);
  CHECK(host.sprites.size() == 1);
}

TEST_CASE("DrawBackground draws the two halves, shades and borders",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  const Credits::State state{.background_brightness = 77};
  Credits::DrawBackground(state, host);
  CHECK(host.sprites.at(0) == Ending::SpriteDraw{.ordering_slot = 0x7FF,
                                                 .position = {0, 10},
                                                 .texel = {0, 10},
                                                 .width = 256,
                                                 .height = 204,
                                                 .palette = 16368,
                                                 .brightness = 77});
  CHECK(host.sprites.at(1).position == Ending::ScreenPoint{256, 10});
  CHECK(host.sprites.at(1).width == 64);
  CHECK(host.gradient_quads.at(1) ==
        Ending::GradientQuadDraw{
            .ordering_slot = 2,
            .corners = {{{0, 194}, {320, 194}, {0, 214}, {320, 214}}},
            .brightness = {0, 0, 255, 255},
            .semi_transparent = true});
  // The top border is queued twice, as in the original.
  CHECK(host.tiles == std::vector<Ending::TileDraw>{
                          {.ordering_slot = 2, .width = 320, .height = 10},
                          {.ordering_slot = 2, .width = 320, .height = 10},
                          {.ordering_slot = 2,
                           .position = {0, 214},
                           .width = 320,
                           .height = 10}});
  CHECK(host.page_changes == std::vector<Ending::TexturePageChange>{
                                 {0x7FF, 44}, {0x7FF, 45}, {2, 192}});
}

TEST_CASE("FadeInBackground eases the brightness up over 128 frames",
          "[ending][ending-results-credits]") {
  Credits::State state{.is_background_fading = true};
  Credits::Element element{.phase = 1};
  for (int frame = 0; frame < 64; ++frame) {
    Credits::FadeInBackground(element, state);
  }
  CHECK(state.background_brightness == 64);
  CHECK(element.phase == 2);
  for (int frame = 64; frame < 128; ++frame) {
    Credits::FadeInBackground(element, state);
  }
  CHECK(state.background_brightness == 128);
  CHECK(element.phase == -1);
  CHECK_FALSE(state.is_background_fading);
}

TEST_CASE("FadeOutBackground eases the brightness down and may end the roll",
          "[ending][ending-results-credits]") {
  Credits::State state;
  Credits::Element element{.phase = 1};
  for (int frame = 0; frame < 64; ++frame) {
    Credits::FadeOutBackground(element, state);
  }
  CHECK(state.is_background_fading);
  CHECK(state.background_brightness == 64);
  for (int frame = 64; frame < 128; ++frame) {
    Credits::FadeOutBackground(element, state);
  }
  CHECK((state.background_brightness == 0 && element.phase == -1));
  CHECK_FALSE(state.has_finished);
  Credits::Element last{.phase = 2, .animation_frame = 127, .width = 1};
  Credits::FadeOutBackground(last, state);
  CHECK(state.has_finished);
}

TEST_CASE("FadeOutForSkip darkens the screen and ends the roll",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  Credits::State state;
  Credits::Element element{.phase = 1};
  Credits::FadeOutForSkip(element, state, host);
  const int first =
      (Math::EvaluateEase(Math::EaseCurve::kEaseOut, {1, 128}) * 255) >> 12;
  CHECK(host.tiles.at(0) ==
        Ending::TileDraw{.width = 320,
                         .height = 240,
                         .brightness = static_cast<std::uint8_t>(first),
                         .semi_transparent = true});
  CHECK(host.page_changes == std::vector<Ending::TexturePageChange>{{0, 64}});
  for (int frame = 1; frame < 128; ++frame) {
    Credits::FadeOutForSkip(element, state, host);
  }
  CHECK(host.tiles.back().brightness == 255);
  CHECK(state.has_finished);
}

TEST_CASE("DrawFinCaption fades in, holds and fades out the caption",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  Credits::Element element{.phase = 1};
  for (int frame = 0; frame < 360; ++frame) {
    Credits::DrawFinCaption(element, host);
  }
  const auto levels = SpriteBrightness(host.sprites);
  CHECK(std::vector<int>{levels[0], levels[1], levels[59], levels[60]} ==
        std::vector<int>{0, 2, 125, 128});
  CHECK(std::vector<int>{levels[299], levels[300], levels[359]} ==
        std::vector<int>{128, 128, 2});
  CHECK(element.phase == -1);
  CHECK(host.sprites.at(0) == Ending::SpriteDraw{.ordering_slot = 1,
                                                 .position = {248, 184},
                                                 .texel = {0, 160},
                                                 .width = 36,
                                                 .height = 17,
                                                 .palette = 5304});
  CHECK(host.page_changes.at(0) == Ending::TexturePageChange{1, 46});
}

TEST_CASE("Credits elements in an undefined phase draw at brightness 0",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  Credits::Element fin{.phase = 7};
  Credits::DrawFinCaption(fin, host);
  Credits::Element logo{.phase = 6};
  Credits::DrawScrollingTitleLogo(logo, {.background_brightness = 99}, host);
  Credits::Element ripple{.phase = 6};
  Credits::RippleState grid;
  Credits::DrawPhantomPainRipple(ripple, grid, host);
  CHECK(SpriteBrightness(host.sprites) == std::vector<int>{0, 0, 0});
  CHECK(host.textured_quads.at(0).brightness == 0);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Credits fin caption phase 7 sets no brightness; drawing it at 0",
            "Credits title logo phase 6 sets no brightness; drawing it at 0",
            "Credits phantom pain ripple phase 6 sets no brightness; drawing "
            "it at 0"});
}

TEST_CASE(
    "DrawScrollingTitleLogo fades in with the background and its "
    "shadow",
    "[ending][ending-results-credits]") {
  DisplayRecorder host;
  const Credits::State state{.background_brightness = 120};
  Credits::Element element{.phase = 1};
  Credits::DrawScrollingTitleLogo(element, state, host);
  const Ending::SpriteDraw logo{.ordering_slot = 3,
                                .position = {61, 80},
                                .texel = {0, 96},
                                .width = 208,
                                .height = 48,
                                .palette = 5176,
                                .brightness = 2,
                                .semi_transparent = true};
  Ending::SpriteDraw shadow = logo;
  shadow.palette = 5240;
  CHECK(host.sprites == std::vector<Ending::SpriteDraw>{logo, shadow});
  CHECK(host.page_changes ==
        std::vector<Ending::TexturePageChange>{{3, 0x2E}, {3, 0x4E}});
  for (int frame = 1; frame < 120; ++frame) {
    Credits::DrawScrollingTitleLogo(element, state, host);
  }
  CHECK(host.sprites.at(118).brightness == 120);
  CHECK(element.phase == 4);
}

TEST_CASE("DrawScrollingTitleLogo scrolls out and frees itself",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  Credits::State state{.scroll_speed_fixed8 = -256,
                       .background_brightness = 50};
  Credits::Element element{.phase = 4, .x_fixed8 = 61 << 8};
  Credits::DrawScrollingTitleLogo(element, state, host);
  CHECK(host.sprites.at(0).position == Ending::ScreenPoint{61, -1});
  CHECK(host.sprites.at(0).brightness == 50);
  state.scroll_speed_fixed8 = -0x4000;
  Credits::DrawScrollingTitleLogo(element, state, host);
  CHECK(element.phase == -1);
  CHECK(host.sprites.size() == 2);
}

TEST_CASE("FillRippleGrid stores each cell's distance from the grid centre",
          "[ending][ending-results-credits]") {
  Credits::RippleState ripple;
  Credits::FillRippleGrid(ripple);
  const auto root = [](int dx, int dy) {
    return Math::SquareRootInteger((dx * dx) + (dy * dy));
  };
  const auto& grid = ripple.distance_grid;
  // Columns are 18 apart and rows 4, centred on row 2, column 8.
  CHECK(grid[40] == 0);
  CHECK(grid[41] == root(18, 0));
  CHECK(grid[72] == root(0, 8));
  CHECK(grid[0] == root(144, 8));
  CHECK(grid[15] == root(126, 8));
  // The row past the grid and the entry after it.
  CHECK(grid[79] == root(126, 8));
  CHECK(grid[80] == root(144, 12));
}

TEST_CASE("DrawPhantomPainRipple starts a 4x16 grid of projected quads",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  Credits::Element element{.phase = 1};
  Credits::RippleState ripple;
  Credits::DrawPhantomPainRipple(element, ripple, host);
  CHECK((element.phase == 2 && element.animation_frame == 1));
  CHECK((ripple.phase_angle == 200 && ripple.scale_frame == 1));
  CHECK(host.projection_depths == std::vector<int>{512});
  REQUIRE(host.textured_quads.size() == 64);
  CHECK(host.textured_quads.back() ==
        Ending::TexturedQuadDraw{
            .ordering_slot = 3,
            .corners = {{{63, 4}, {72, 4}, {63, 8}, {72, 8}}},
            .texels = {{{135, 192}, {144, 192}, {135, 196}, {144, 196}}},
            .palette = 5368,
            .texture_page = 46,
            .semi_transparent = true});
  const int scale =
      (Math::EvaluateEase(Math::EaseCurve::kEaseIn, {89, 90}) * 65) >> 10;
  CHECK(host.projected.at(0)[0].z ==
        ((Math::Sine(200 + (ripple.distance_grid[0] * 400)) * scale) >> 12));
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Phantom pain ripple: the last quad row reads 17 distance entries "
            "past the 4x16 grid; using the extended grid"});
}

TEST_CASE("DrawPhantomPainRipple holds flat and fades out",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  Credits::RippleState ripple{.scale_frame = 90};
  Credits::FillRippleGrid(ripple);
  Credits::Element element{.phase = 3, .animation_frame = 119};
  Credits::DrawPhantomPainRipple(element, ripple, host);
  CHECK(host.textured_quads.at(0).brightness == 128);
  CHECK(std::ranges::all_of(host.projected, [](const auto& quad) {
    return std::ranges::all_of(
        quad, [](const Credits::ModelVertex& vertex) { return vertex.z == 0; });
  }));
  CHECK((element.phase == 4 && element.animation_frame == 0));
  host.textured_quads.clear();
  element.animation_frame = 89;
  Credits::DrawPhantomPainRipple(element, ripple, host);
  CHECK(host.textured_quads.at(0).brightness == 1);
  CHECK(element.phase == -1);
}

TEST_CASE("DistanceFromScreenCenter measures from (160, 112)",
          "[ending][ending-results-credits]") {
  CHECK(Credits::DistanceFromScreenCenter(160, 112) == 0);
  CHECK(Credits::DistanceFromScreenCenter(163, 116) == 5);
  CHECK(Credits::DistanceFromScreenCenter(0, 0) ==
        Math::SquareRootInteger((160 * 160) + (112 * 112)));
}

namespace {
using Corners = std::array<Ending::ScreenPoint, Ending::kQuadCorners>;
// Corners at the centre, the origin and about 400 and 300 from the centre.
constexpr Corners kRadialCorners{{
    {160, 112},
    {0, 0},
    {480, 352},
    {460, 112},
}};

std::vector<int> FadedBrightness(std::int16_t step, bool fade_out) {
  std::array<Credits::ShadedVertex, Ending::kQuadCorners> quad{};
  std::ranges::transform(kRadialCorners, quad.begin(),
                         [](Ending::ScreenPoint corner) {
                           return Credits::ShadedVertex{.position = corner};
                         });
  Credits::ApplyRadialVertexFade(quad, step, fade_out);
  std::vector<int> levels;
  std::ranges::transform(quad, std::back_inserter(levels),
                         &Credits::ShadedVertex::brightness);
  return levels;
}

// Each corner's falloff: positive within 200 pixels of the screen centre.
std::array<int, Ending::kQuadCorners> RadialFalloff() {
  std::array<int, Ending::kQuadCorners> falloff{};
  std::ranges::transform(
      kRadialCorners, falloff.begin(), [](Ending::ScreenPoint corner) {
        return ((200 - Credits::DistanceFromScreenCenter(corner.x, corner.y))
                << 7) /
               400;
      });
  return falloff;
}
}  // namespace

TEST_CASE("ApplyRadialVertexFade brightens the centre first when fading in",
          "[ending][ending-results-credits]") {
  const auto falloff = RadialFalloff();
  CHECK(falloff[0] == 64);
  CHECK((falloff[1] == 1 && falloff[2] < -60 && falloff[3] < -30));
  // Step 40 of 80 adds the falloff to 64; the centre's 128 is kept.
  CHECK(FadedBrightness(40, false) == std::vector<int>{128, 64 + falloff[1],
                                                       64 + falloff[2],
                                                       64 + falloff[3]});
  // Past 128 a corner is drawn at full brightness.
  CHECK(FadedBrightness(80, false) ==
        std::vector<int>{128, 128, 128 + falloff[2], 128 + falloff[3]});
}

TEST_CASE("ApplyRadialVertexFade darkens the centre first when fading out",
          "[ending][ending-results-credits]") {
  const auto falloff = RadialFalloff();
  CHECK(FadedBrightness(40, true) ==
        std::vector<int>{0, 64 - falloff[1], 64 - falloff[2], 64 - falloff[3]});
  // Below 0 a corner is drawn black.
  CHECK(FadedBrightness(80, true) ==
        std::vector<int>{0, 0, -falloff[2], -falloff[3]});
}

TEST_CASE("DrawIllustration starts the image's fade-in",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  Credits::State state{.background_brightness = 128};
  Credits::Element element{.phase = 1, .illustration_index = 4};
  Credits::DrawIllustration(element, state, host);
  CHECK((element.phase == 2 && element.animation_frame == 1));
  CHECK(host.loaded_areas.empty());
  const Ending::SpriteDraw left{.ordering_slot = 4,
                                .width = 0xA0,
                                .height = 0xE0,
                                .palette = 30976,
                                .semi_transparent = true};
  Ending::SpriteDraw right = left;
  right.position.x = 0xA0;
  right.texel.u = 0x20;
  CHECK(host.sprites == std::vector<Ending::SpriteDraw>{left, right});
  // 8-bit subtractive pages at (768, 256) and (832, 256).
  CHECK(host.page_changes ==
        std::vector<Ending::TexturePageChange>{{4, 220}, {4, 221}});
}

TEST_CASE("DrawIllustration holds the last illustration after its fade-in",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  Credits::State state{.background_brightness = 128};
  Credits::Element element{.phase = 1, .illustration_index = 15};
  for (int frame = 0; frame < 81; ++frame) {
    Credits::DrawIllustration(element, state, host);
  }
  CHECK(element.phase == 5);
  CHECK(SpriteBrightness(host.sprites).at(std::size_t{2} * 79) == 126);
  CHECK(state.illustration.brightness == 128);
}

TEST_CASE("DrawIllustration holds, fades out and uploads the next image",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.LoadStaffRollImages();
  Credits::State state{.background_brightness = 64};
  state.illustration.hold_frames[4] = 2;
  Credits::Element element{.phase = 3, .illustration_index = 4};
  Credits::DrawIllustration(element, state, host);
  Credits::DrawIllustration(element, state, host);
  CHECK((element.phase == 4 && state.illustration.brightness == 128));
  for (int frame = 0; frame < 80; ++frame) {
    Credits::DrawIllustration(element, state, host);
  }
  CHECK(SpriteBrightness(host.sprites).at(4) == 64);
  CHECK((element.phase == 1 && element.illustration_index == 5));
  // ILLUST06.BIN's CLUT and image go to slot 0, on the fade-out's last frame.
  CHECK(host.loaded_areas ==
        std::vector<Render::ScreenRect>{{0, 480, 256, 1}, {0, 256, 160, 224}});
}

TEST_CASE("DrawIllustration uploads nothing before the first disc image",
          "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  Credits::State state;
  Credits::Element element{
      .phase = 4, .animation_frame = 79, .illustration_index = 3};
  Credits::DrawIllustration(element, state, host);
  CHECK((element.phase == 1 && element.illustration_index == 4));
  CHECK(host.loaded_areas.empty());
  Credits::Element unknown{.phase = 3, .illustration_index = 16};
  Credits::DrawIllustration(unknown, state, host);
  CHECK(unknown.phase == 3);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Illustration 16 hold refused: past the 16 timers; holding"});
}

TEST_CASE("UploadTexture uploads an image's palettes and then its pixels",
          "[ending][ending-results-credits][ending-art]") {
  FakeCreditsHost host;
  const auto& art = *VS::Content::EndingArtById("image.ending.title-logo");
  auto image = BlankStaffRollImage(art, 0);
  image.indices.at(1) = 0xA;
  image.indices.at(2) = 0x3;
  image.palettes.at(1).at(15) = 0x7FFF;
  host.stored_images.insert_or_assign(art.id, image);
  host.LoadStaffRollImages();
  CHECK(Credits::UploadTexture(art.id, host));
  CHECK(host.loaded_areas ==
        std::vector<Render::ScreenRect>{{896, 80, 16, 2}, {896, 96, 52, 48}});
  REQUIRE(host.loaded_pixels.size() == 2);
  std::vector<std::byte> colors(64, std::byte{0x34});
  for (std::size_t at = 1; at < colors.size(); at += 2) {
    colors[at] = std::byte{0x12};
  }
  colors[62] = std::byte{0xFF};
  colors[63] = std::byte{0x7F};
  CHECK(host.loaded_pixels[0] == colors);
  // Four 4-bit pixels to a halfword, the first in the low nibble.
  const auto& pixels = host.loaded_pixels[1];
  CHECK(pixels.size() == std::size_t{52} * 48 * 2);
  CHECK((pixels[0] == std::byte{0xA0} && pixels[1] == std::byte{0x03}));
}

TEST_CASE("UploadTexture refuses absent, unknown and mis-shaped images",
          "[ending][ending-results-credits][ending-art]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  const auto& font = *VS::Content::EndingArtById("image.ending.credits-font");
  auto narrow = BlankStaffRollImage(font);
  narrow.width -= 4;
  narrow.indices.resize(std::size_t{narrow.width} * narrow.height);
  host.stored_images.insert_or_assign(font.id, narrow);
  auto eight_bit = BlankStaffRollImage(
      *VS::Content::EndingArtById("image.ending.illustration-01"));
  host.stored_images.insert_or_assign("image.ending.copyright", eight_bit);
  host.stored_images.erase("image.ending.fin-caption");
  host.stored_images.at("image.ending.title-logo").palettes.pop_back();
  host.LoadStaffRollImages();
  CHECK_FALSE(Credits::UploadTexture("image.ending.fin-caption", host));
  CHECK_FALSE(Credits::UploadTexture("image.results.end", host));
  CHECK_FALSE(Credits::UploadTexture(font.id, host));
  CHECK_FALSE(Credits::UploadTexture("image.ending.copyright", host));
  CHECK_FALSE(Credits::UploadTexture("image.ending.title-logo", host));
  CHECK(host.loaded_areas.empty());
  const std::string not_loaded =
      "Texture upload refused: image image.ending.fin-caption is not loaded";
  const std::string not_staff_roll =
      "Texture upload refused: image.results.end is not a staff-roll image";
  const std::string narrow_font =
      "Texture upload refused: image image.ending.credits-font is 4-bit "
      "and 252x224 with 1 palettes of 16 colors; its VRAM rectangles "
      "take 4-bit and 256x224 with 1 palettes of 16 colors";
  const std::string eight_bit_copyright =
      "Texture upload refused: image image.ending.copyright is 8-bit "
      "and 320x224 with 1 palettes of 256 colors; its VRAM rectangles "
      "take 4-bit and 120x16 with 1 palettes of 16 colors";
  const std::string one_palette_logo =
      "Texture upload refused: image image.ending.title-logo is 4-bit "
      "and 208x48 with 1 palettes of 16 colors; its VRAM rectangles "
      "take 4-bit and 208x48 with 2 palettes of 16 colors";
  CHECK(warnings.messages ==
        std::vector<std::string>{not_loaded, not_staff_roll, narrow_font,
                                 eight_bit_copyright, one_palette_logo});
}

TEST_CASE("DrawSmallText draws printable glyphs seven pixels apart",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  const auto text = Script({'A', ' ', 'a', '\\', 200, 0, 'A'});
  Credits::DrawSmallText({10, 20}, 2, text, host);
  // 'a' folds onto 'A' and '\' onto glyph 15; the palette is (960, 34).
  CHECK(host.glyphs ==
        std::vector<Ending::GlyphDraw>{
            {.position = {10, 20}, .texel = {8, 16}, .palette = 2236},
            {.position = {24, 20}, .texel = {8, 16}, .palette = 2236},
            {.position = {31, 20}, .texel = {120, 0}, .palette = 2236}});
  CHECK(host.page_changes == std::vector<Ending::TexturePageChange>{{0, 0xF}});
}

TEST_CASE("InitializeDisplay lays out both buffers and clears VRAM",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  host.frame_buffer = 1;
  Credits::InitializeDisplay({.width = 320,
                              .height = 240,
                              .projection_distance = 512,
                              .background = {1, 2, 3}},
                             host);
  CHECK(host.calls == std::vector<std::string>{"display off", "offset 160 120",
                                               "projection 512", "layout",
                                               "show 1"});
  CHECK(host.cleared_areas ==
        std::vector<Render::ScreenRect>{{0, 0, 1024, 512}});
  CHECK((host.layout.width == 320 && host.layout.viewport_height == 224));
  CHECK(host.layout.draw_origins ==
        std::array<Ending::ScreenPoint, 2>{{{0, 0}, {320, 0}}});
  CHECK(host.layout.display_origins ==
        std::array<Ending::ScreenPoint, 2>{{{320, 0}, {0, 0}}});
  CHECK(host.layout.screen == Render::ScreenRect{0, 8, 256, 224});
  CHECK(host.layout.background == Render::ClearColor{1, 2, 3});
}

TEST_CASE("PresentFrame flips the buffer and draws the ordering table",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  Credits::PresentFrame(0x7FF, host);
  CHECK(host.frame_buffer == 1);
  Credits::PresentFrame(5, host);
  CHECK(host.frame_buffer == 0);
  CHECK(host.advanced_frames == 2);
  CHECK(host.calls == std::vector<std::string>{"show 1", "show 0"});
  CHECK(host.drawn_slots == std::vector<int>{0x7FF, 5});
  CHECK(host.presented_frames == 2);
}

TEST_CASE("AllocateRenderBuffers sets up the display and both frames' buffers",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  Credits::AllocateRenderBuffers(host);
  using Kind = Ending::FrameBufferKind;
  CHECK(host.allocations ==
        std::vector<FrameBufferAllocation>{{Kind::kPrimitives, 0, 0x20000},
                                           {Kind::kPrimitives, 1, 0x20000},
                                           {Kind::kOrderingTable, 0, 0x2088},
                                           {Kind::kOrderingTable, 1, 0x2088}});
  CHECK(host.calls.back() == "reset heap");
  CHECK(host.calls.at(1) == "offset 160 120");
  CHECK((host.layout.width == 320 && host.layout.viewport_height == 224));
}

TEST_CASE("BeginFrame reads the controllers and clears the frame's tables",
          "[ending][ending-results-credits]") {
  DisplayRecorder host;
  host.frame_buffer = 1;
  Credits::BeginFrame(host);
  CHECK(host.controller_updates == 1);
  REQUIRE(host.ordering_layouts.size() == 1);
  const Ending::OrderingTableLayout& layout = host.ordering_layouts[0];
  CHECK((layout.buffer == 1 && layout.entries == 0x822));
  CHECK((layout.overlay_offset == 2 && layout.scene_offset == 0x12));
}

TEST_CASE("Staff roll music starts the XA stream and stops it",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  Credits::StartMusic(host);
  Credits::WaitForMusicEnd(host);
  CHECK(host.calls ==
        std::vector<std::string>{"music audio.xa.ending 32767", "stop music"});
}

TEST_CASE("ConfigureDrawEnvironment clears to black on texture page 0x20",
          "[ending][ending-results-credits]") {
  const Ending::DrawEnvironment environment =
      Credits::ConfigureDrawEnvironment();
  CHECK(environment.clear_background);
  CHECK_FALSE(environment.dither);
  CHECK_FALSE(environment.draw_on_display);
  CHECK(environment.background == Render::ClearColor{0, 0, 0});
  CHECK(environment.texture_page == 0x20);
}

TEST_CASE("RunFrames runs the timeline until it ends and fades a skip",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kWait, 4), Event(EventKind::kEnd)};
  host.buttons = Credits::kStartButton;
  Credits::State state;
  Credits::RunFrames(state, host);
  CHECK(state.elapsed_frames == 6);
  CHECK(host.presented_frames == 6);
  CHECK(host.controller_updates == 6);
  CHECK(state.was_skip_requested);
  CHECK(state.elements[1].kind == Credits::ElementKind::kFadeOutForSkip);
  // The skip fade starts drawing on the frame after the button.
  CHECK(host.tiles.size() == 5);
}

namespace {
// RunStaffRoll's host and display calls for a timeline that ends at once.
std::vector<std::string> StaffRollCalls() {
  std::vector<std::string> calls{
      "display off",     "offset 160 120", "projection 512",
      "layout",          "show 0",         "reset heap",
      "load images",     "offset 160 112", "projection 512",
      "environment 0",   "environment 1",  "interlace 1 off",
      "interlace 0 off", "display on",     "music audio.xa.ending 32767",
      "show 1",          "stop music",     "display off",
      "stop music",      "release images", "update progress",
      "show results"};
  return calls;
}
}  // namespace

TEST_CASE(
    "RunStaffRoll loads the images, uploads ENDING.PRG's art and runs the "
    "roll",
    "[ending][ending-results-credits][ending-art]") {
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kEnd)};
  for (std::size_t index = 0; index < host.timeline.hold_frames.size();
       ++index) {
    host.timeline.hold_frames.at(index) =
        static_cast<std::uint16_t>(100 + index);
  }
  Credits::State state{.has_finished = true, .elapsed_frames = 9};
  CHECK(Credits::RunStaffRoll(state, host));
  CHECK(host.calls == StaffRollCalls());
  // Each of ENDING.PRG's twelve images: its CLUT, then its pixels, in
  // registry order (the title logo's CLUT replaces the Japanese caption's).
  std::vector<Render::ScreenRect> areas;
  for (const auto& art : VS::Content::EndingArtImages().first(12)) {
    const auto& clut = *art.origin.clut;
    const auto& image = art.origin.image;
    areas.push_back({clut.x, clut.y, static_cast<std::int16_t>(clut.width),
                     static_cast<std::int16_t>(clut.height)});
    areas.push_back({image.x, image.y, static_cast<std::int16_t>(image.width),
                     static_cast<std::int16_t>(image.height)});
  }
  CHECK(host.loaded_areas == areas);
  // The images arrive decoded, so no frame waits on a disc read: the roll's
  // one frame is the only clock tick.
  CHECK(host.advanced_frames == 1);
  CHECK((state.elapsed_frames == 1 && state.has_finished));
  CHECK(state.scroll_speed_fixed8 == kScrollSpeed);
  CHECK(state.elements[1].kind == Credits::ElementKind::kBackground);
  CHECK(state.illustration.hold_frames == host.timeline.hold_frames);
}

TEST_CASE(
    "RunStaffRoll stops the music when Start skips the roll and still "
    "shows the results",
    "[ending][ending-results-credits][ending-music]") {
  FakeCreditsHost host;
  // A long wait keeps the roll running until the skip fade ends it.
  host.timeline.events = {Event(EventKind::kWait, 255), Event(EventKind::kEnd)};
  host.buttons = Credits::kStartButton;
  Credits::State state;
  CHECK(Credits::RunStaffRoll(state, host));
  CHECK(state.was_skip_requested);
  CHECK(state.has_finished);
  // The skip fade ends the roll on its 128th frame, after the button's frame.
  // Every frame's clock tick serves the disc commands, so the XA drive has
  // left its read-init state long before the stop below.
  CHECK(state.elapsed_frames == 129);
  CHECK(host.advanced_frames == 129);
  CHECK(std::ranges::count(host.calls, "music audio.xa.ending 32767") == 1);
  const auto music =
      std::ranges::find(host.calls, "music audio.xa.ending 32767");
  const auto stop = std::ranges::find(music, host.calls.end(), "stop music");
  REQUIRE(stop != host.calls.end());
  const std::vector<std::string> tail{"stop music",      "display off",
                                      "stop music",      "release images",
                                      "update progress", "show results"};
  CHECK(std::vector<std::string>(stop, host.calls.end()) == tail);
}

TEST_CASE("RunStaffRoll starts every run from a clean music request",
          "[ending][ending-results-credits][ending-music]") {
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kWait, 3), Event(EventKind::kEnd)};
  Credits::State state;
  CHECK(Credits::RunStaffRoll(state, host));
  const std::vector<std::string> first = host.calls;
  const int first_frames = state.elapsed_frames;
  host.calls.clear();
  host.buttons = Credits::kStartButton;
  CHECK(Credits::RunStaffRoll(state, host));
  host.calls.clear();
  host.buttons = 0;
  // A skipped run leaves no skip or stream state behind for the next one.
  CHECK(Credits::RunStaffRoll(state, host));
  CHECK(host.calls == first);
  CHECK(state.elapsed_frames == first_frames);
  CHECK_FALSE(state.was_skip_requested);
}
TEST_CASE("RunStaffRoll shows no results when the clear is refused",
          "[ending][ending-results-credits]") {
  FakeCreditsHost host;
  host.timeline.events = {Event(EventKind::kEnd)};
  host.clear_committed = false;
  Credits::State state;
  CHECK_FALSE(Credits::RunStaffRoll(state, host));
  std::vector<std::string> calls = StaffRollCalls();
  calls.pop_back();
  CHECK(host.calls == calls);
}

TEST_CASE(
    "RunStaffRoll skips the roll but commits the clear when an image is "
    "missing",
    "[ending][ending-results-credits][ending-art]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  host.stored_images.erase("image.ending.illustration-11");
  Credits::State state;
  CHECK(Credits::RunStaffRoll(state, host));
  const std::vector<std::string> tail{"load images", "release images",
                                      "update progress", "show results"};
  REQUIRE(host.calls.size() >= tail.size());
  CHECK(std::ranges::equal(std::span(host.calls).last(tail.size()), tail));
  CHECK(host.allocations.size() == 4);
  CHECK(host.loaded_areas.empty());
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Staff roll skipped: image image.ending.illustration-11 is not "
            "loaded"});
}

namespace {
constexpr std::size_t kTimClutOffset = 20;  // the header and CLUT block header
constexpr std::size_t kTimBlockHeaderBytes = 12;

std::vector<std::byte> FileBytes(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> chars((std::istreambuf_iterator<char>(file)),
                                std::istreambuf_iterator<char>());
  const auto bytes = std::as_bytes(std::span(chars));
  return {bytes.begin(), bytes.end()};
}

std::uint64_t Fnv1a64(std::span<const std::byte> bytes) {
  std::uint64_t hash = 0xCBF29CE484222325;
  for (const std::byte value : bytes) {
    hash = (hash ^ std::to_integer<std::uint64_t>(value)) * 0x100000001B3;
  }
  return hash;
}

// ILLUST06-16.BIN decoded, hashed with FNV-1a over all 72224 bytes; the
// digests come from an independent decoder written from the codec's
// description (ASSET_PIPELINE.md ?6.4.2).
constexpr auto kDecodedIllustrationDigests = std::to_array<std::uint64_t>({
    0x1774B351358D4D7F,
    0x2F4DDE71F9CCAD2D,
    0xAEE282A5449FA25B,
    0xAE59D5EB3D5C10FD,
    0xB3BD1D8A7B463761,
    0x5F0C3E8B8C8B73D2,
    0x27104F1B4E13FFF4,
    0xE240A54232E0364B,
    0xECDA5537104C2B10,
    0x0A74ADC4C9D9E5E6,
    0x086B9986AC81FD2C,
});

// The bytes from the TIM the original staff roll uploaded for `art` on: the
// rest of ENDING.PRG from its offset, or an ILLUST file decoded.
std::vector<std::byte> OriginalTim(const std::filesystem::path& root,
                                   const VS::Content::EndingArtIdentity& art,
                                   const std::vector<std::byte>& program) {
  if (art.source == VS::Content::kEndingArtSource) {
    REQUIRE(art.offset < program.size());
    return {program.begin() + static_cast<std::ptrdiff_t>(art.offset),
            program.end()};
  }
  auto decoded = VS::Content::DecodeEndingIllustration(
      FileBytes(root / "disc" / std::filesystem::path(art.source)));
  if (!decoded) FAIL(decoded.error());
  return std::move(decoded->bytes);
}

// The CLUT and pixel words of `tim`, as the original loadTim uploaded them.
std::vector<std::vector<std::byte>> TimUploads(
    std::span<const std::byte> tim, const VS::Content::TimOrigin& origin) {
  const VS::Content::TimRect& clut = *origin.clut;
  const std::size_t clut_bytes = std::size_t{clut.width} * clut.height * 2;
  const std::size_t pixels_at =
      kTimClutOffset + clut_bytes + kTimBlockHeaderBytes;
  const std::size_t pixel_bytes =
      std::size_t{origin.image.width} * origin.image.height * 2;
  REQUIRE(pixels_at + pixel_bytes <= tim.size());
  const auto palette = tim.subspan(kTimClutOffset, clut_bytes);
  const auto pixels = tim.subspan(pixels_at, pixel_bytes);
  return {{palette.begin(), palette.end()}, {pixels.begin(), pixels.end()}};
}

// Stores the converted image `id` from `store` as one of `host`'s staff-roll
// images.
void StoreConvertedImage(FakeCreditsHost& host,
                         const VS::Content::DataStore& store,
                         const VS::Content::ConversionManifest& manifest,
                         const std::string& id) {
  auto document =
      VS::Content::LoadConvertedImageById(store.Root(), manifest, id);
  if (!document) FAIL(document.error());
  host.stored_images.insert_or_assign(id, std::move(document->image));
}
}  // namespace

TEST_CASE("UploadTexture uploads the extracted staff-roll images unchanged",
          "[ending][ending-results-credits][ending-art][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* manifest = store->Conversions();
  REQUIRE(manifest != nullptr);
  const auto program =
      FileBytes(store->Root() / "disc" / "ENDING" / "ENDING.PRG");
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  for (const auto& art : VS::Content::EndingArtImages()) {
    INFO(art.id);
    StoreConvertedImage(host, *store, *manifest, art.id);
    const auto tim = OriginalTim(store->Root(), art, program);
    host.LoadStaffRollImages();
    host.loaded_pixels.clear();
    CHECK(Credits::UploadTexture(art.id, host));
    CHECK(host.loaded_pixels == TimUploads(tim, art.origin));
  }
  CHECK(warnings.messages.empty());
}

TEST_CASE(
    "Extracted staff-roll illustrations decode to the independent digests",
    "[ending][ending-results-credits][ending-art][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  std::size_t illustration_file = 0;
  for (const auto& art : VS::Content::EndingArtImages()) {
    if (art.source == VS::Content::kEndingArtSource) continue;
    INFO(art.id);
    const auto tim = OriginalTim(store->Root(), art, {});
    CHECK(tim.size() == VS::Content::kEndingIllustrationBytes);
    CHECK(Fnv1a64(tim) == kDecodedIllustrationDigests.at(illustration_file++));
  }
  CHECK(illustration_file == kDecodedIllustrationDigests.size());
}

TEST_CASE(
    "RunStaffRoll skips the roll but commits the clear without a credits "
    "timeline",
    "[ending][ending-results-credits]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  host.has_timeline = false;
  Credits::State state;
  CHECK(Credits::RunStaffRoll(state, host));
  const std::vector<std::string> tail{"update progress", "show results"};
  REQUIRE(host.calls.size() >= tail.size());
  CHECK(std::ranges::equal(std::span(host.calls).last(tail.size()), tail));
  CHECK(host.loaded_areas.empty());
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Staff roll skipped: no credits timeline is loaded"});
}

TEST_CASE(
    "RunStaffRoll skips the roll but commits the clear without font metrics",
    "[ending][ending-results-credits][credits-font]") {
  const ChannelWarnings warnings("ending");
  FakeCreditsHost host;
  host.has_font = false;
  Credits::State state;
  CHECK(Credits::RunStaffRoll(state, host));
  CHECK(host.loaded_areas.empty());
  CHECK(std::ranges::find(host.calls,
                          std::string("music audio.xa.ending 32767")) ==
        host.calls.end());
  const std::vector<std::string> tail{"update progress", "show results"};
  REQUIRE(host.calls.size() >= tail.size());
  CHECK(std::ranges::equal(std::span(host.calls).last(tail.size()), tail));
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "Staff roll skipped: there are no credits font metrics"});
}

TEST_CASE("Promoted staff roll functions leave no module address bindings",
          "[ending][ending-results-credits]") {
  // No module image stores these ENDING.PRG addresses, so their entries are
  // retired with the generated code.
  constexpr auto kAddresses = std::to_array<unsigned>(
      {0x80068938, 0x80068EBC, 0x80069088, 0x8006934C, 0x80069388, 0x80069730,
       0x80069AEC, 0x80069BC0, 0x80069F9C, 0x8006A0D8, 0x8006A3BC, 0x8006A438,
       0x8006A4D8, 0x8006A5C0, 0x8006A860, 0x8006A888, 0x8006A9C0, 0x8006AA6C,
       0x8006AAA0, 0x8006AB44, 0x8006ABBC, 0x8006ABF0, 0x8006AF44, 0x8006AF64,
       0x8006B324, 0x8006B450, 0x8006B6A4, 0x8006B884, 0x8006B930, 0x8006B9B4,
       0x8006B9DC});
  const auto symbols = VS::Content::ModuleSymbols();
  for (const unsigned address : kAddresses) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "ENDING/ENDING.PRG",
                                            address) == nullptr);
  }
}

namespace {
namespace Gte = VS::Core::Gte;
using RippleQuad = std::array<Credits::ModelVertex, Ending::kQuadCorners>;
using RippleCorners = std::array<Ending::ScreenPoint, Ending::kQuadCorners>;

// The libgte bridge's ripple projection: the unrotated view `depth` in front
// of the eye loaded into the registers, then RotTransPers4.
RippleCorners BridgeRippleQuad(int depth, const RippleQuad& quad) {
  const Gte::SVECTOR rotation{};
  Gte::MATRIX matrix{};
  Math::BuildLiveRotationXyz(&rotation, &matrix);
  matrix.t[2] = depth;
  Gte::SetRotMatrix(&matrix);
  Gte::SetTransMatrix(&matrix);
  std::array<Gte::SVECTOR, Ending::kQuadCorners> model{};
  std::ranges::transform(quad, model.begin(),
                         [](const Credits::ModelVertex& vertex) {
                           return Gte::SVECTOR{vertex.x, vertex.y, vertex.z, 0};
                         });
  std::array<Gte::Word, Ending::kQuadCorners> screen{};
  Gte::Word interpolation = 0;
  Gte::Word flags = 0;
  auto& [model0, model1, model2, model3] = model;
  auto& [screen0, screen1, screen2, screen3] = screen;
  static_cast<void>(Gte::RotTransPers4(&model0, &model1, &model2, &model3,
                                       &screen0, &screen1, &screen2, &screen3,
                                       &interpolation, &flags));
  RippleCorners corners{};
  std::ranges::transform(screen, corners.begin(), [](Gte::Word packed) {
    const auto word = static_cast<std::uint32_t>(packed);
    return Ending::ScreenPoint{static_cast<std::int16_t>(word & 0xFFFFU),
                               static_cast<std::int16_t>(word >> 16U)};
  });
  return corners;
}

// Independent registers the ripple projection must neither read nor
// overwrite.
struct RippleRegisterProbe {
  Gte::Word screen{};
  Math::PerspectiveProjection projection = Gte::SharedProjection();

  RippleRegisterProbe() {
    const Gte::MATRIX transform{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                                {12, 17, 641}};
    const Gte::SVECTOR point{2, 5, 9, 0};
    Gte::SetRotMatrix(&transform);
    Gte::SetTransMatrix(&transform);
    Gte::LoadV0(&point);
    Gte::Rtps();
    Gte::StoreSxy2(&screen);
  }

  void Check() const {
    Gte::Word current_screen{};
    Gte::StoreSxy2(&current_screen);
    CHECK(current_screen == screen);
    CHECK(Gte::SharedProjection() == projection);
    for (int repeat = 0; repeat < 2; ++repeat) {
      Gte::VECTOR current{};
      Gte::StoreLvnl(&current);
      CHECK(current.vx == 14);
      CHECK(current.vy == 22);
      CHECK(current.vz == 650);
      Gte::Rtv0Tr();
    }
  }
};

// Ripple cells around the grid's corners, then halfword extremes and points
// at, behind and far beyond the eye.
std::vector<RippleQuad> RippleQuads() {
  return {
      {{{-72, -8, 0}, {-63, -8, 12}, {-72, -4, -7}, {-63, -4, 65}}},
      {{{72, 8, -65}, {81, 8, 0}, {72, 12, 33}, {81, 12, -1}}},
      {{{-32768, 32767, -32768},
        {32767, -32768, 32767},
        {0, 0, -512},
        {1, 1, -511}}},
      {{{0, 0, 0}, {-1, -1, -1}, {300, -200, -600}, {-300, 200, 4000}}},
  };
}

void CheckRippleQuad(int depth, const RippleQuad& quad) {
  const RippleCorners expected = BridgeRippleQuad(depth, quad);
  const RippleRegisterProbe probe;
  Ending::LiveRippleProjection ripple;
  ripple.Begin(depth);
  CHECK(ripple.Project(quad) == expected);
  CHECK(ripple.Project(quad) == expected);
  probe.Check();
}
}  // namespace

TEST_CASE("Staff-roll ripple projection captures its view and the projection",
          "[ending][ending-results-credits][ripple-explicit]") {
  const int distance = GENERATE(0x200, 0x80, 10000);
  const int offset_x = GENERATE(0xA0, 0, 320);
  const int offset_y = GENERATE(0x70, 240);
  const int depth = GENERATE(512, 0, 4096);
  const Math::PerspectiveProjection saved = Gte::SharedProjection();
  Gte::SetGeomOffset(offset_x, offset_y);
  Gte::SetGeomScreen(distance);
  for (const RippleQuad& quad : RippleQuads()) {
    CheckRippleQuad(depth, quad);
  }
  Gte::SetSharedProjection(saved);
}
