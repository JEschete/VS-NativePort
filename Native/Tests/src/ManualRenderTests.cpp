#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/HelpPage.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualPageLive.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/ManualTopicsLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "TestSupport/CompactFontFixture.hpp"

namespace {
__declspec(noinline) void ReuseReturnedStack() {
  volatile unsigned char storage[4096];
  for (unsigned index = 0; index < sizeof(storage); ++index) {
    storage[index] = 0x55;
  }
}

struct ManualFrameFixture {
  hud_rendering_fixture::LiveFrame frame;
  menu_session_tests::SavedWorkspace workspace;
  int saved_scroll = VS::Menu::manual::scrollPosition;
  int saved_arrow = VS::Menu::manual::pageArrowAnimState;

  ManualFrameFixture() {
    VS::Menu::Framework::SessionWorkspace().backdrop =
        menu_session_tests::TestBackdrop();
    frame.primitives.fill(0xDEADBEEF);
    VS::Menu::manual::scrollPosition = 0;
    VS::Menu::manual::pageArrowAnimState = 0;
  }

  ~ManualFrameFixture() {
    VS::Menu::manual::scrollPosition = saved_scroll;
    VS::Menu::manual::pageArrowAnimState = saved_arrow;
  }

  void CheckDraws(std::size_t expected, std::size_t layer) const {
    const auto items = render_tests::ListedItems();
    CHECK(frame.UsedWords() == 0);
    CHECK(std::ranges::all_of(frame.primitives,
                              [](auto word) { return word == 0xDEADBEEF; }));
    CHECK(items.size() == expected);
    CHECK(std::ranges::all_of(
        items, [layer](const auto& item) { return item.slot == layer; }));
  }
};
}  // namespace

TEST_CASE(
    "Manual panels submit complete field layers without primitive storage",
    "[menu][manual][render]") {
  const int operation = GENERATE(0, 1, 2, 3, 4, 5);
  ManualFrameFixture fixture;
  std::size_t count = 1;
  switch (operation) {
    case 0:
      VS::Menu::manual::LiveDrawControlsBackground(16, 18, 96, 12);
      count = 12;
      break;
    case 1:
      VS::Menu::manual::LiveDrawPageBackground(8, 52, 310, 136, 0);
      break;
    case 2:
      VS::Menu::manual::LiveDrawUpperScrollFade();
      count = 65;
      break;
    case 3:
      VS::Menu::manual::LiveDrawLowerScrollFade();
      count = 65;
      break;
    default:
      VS::Menu::manual::LiveDrawPageArrow(
          operation == 4 ? VS::Menu::manual::PageArrow::kUp
                         : VS::Menu::manual::PageArrow::kDown);
      break;
  }
  fixture.CheckDraws(count, operation < 2 ? 25 : 11);
}

TEST_CASE("Manual page text remains alive until the textbox renders it",
          "[menu][manual][text]") {
  const int scroll = GENERATE(0, 10);
  const VS::Render::ScopedLiveVariableFont binding(
      VS::test_support::StockFonts().advances);
  VS::Menu::manual::LiveResources resources;
  VS::Content::HelpPage& page = resources.help_page.emplace();
  for (int index = 0; index < 12; ++index) {
    page.lines.push_back({{.identity = "A"}, {.identity = "B"}});
  }
  const auto saved_box = *VS::Menu::LiveTextBox(0);
  VS::Menu::LiveTextBox(0)->flags.speaker_texture = 32;
  VS::Menu::manual::LiveCopyOwnedPageText(resources, scroll);
  resources.help_page.reset();
  ReuseReturnedStack();
  const auto* layout = VS::Menu::LivePageText();
  if (!layout) FAIL("Manual layout missing");
  CHECK(layout->glyphs.size() == (scroll == 0 ? 20 : 4));
  CHECK(layout->glyphs.at(2).y == 13);
  CHECK(VS::Menu::LiveTextBox(0)->text == nullptr);
  VS::Menu::ClearLivePageText();
  *VS::Menu::LiveTextBox(0) = saved_box;
}
