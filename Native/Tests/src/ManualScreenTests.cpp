#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Hud.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Field/Manual.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/HelpArtStore.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustrationLive.hpp"
#include "Menu/ManualPage.hpp"
#include "Menu/ManualPageLive.hpp"
#include "Menu/ManualScreen.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/ManualTopics.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/Render.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/CompactFontFixture.hpp"

using VS::Legacy::ClearOTagR;
using VS::Legacy::DRAWENV;
using VS::Legacy::nextPrim;
using VS::Legacy::setRECT;

// Contracts of the manual screen's lifecycle and help pages (MENUE.PRG
// 494.c:132-448): the unused menu wrappers, the screen's open, wait, show and
// close steps, the help state's reset, and the help page loop's topic choice,
// asset and text loads, paging, drawing and release.
namespace {
namespace manual = VS::Menu::manual;
namespace fw = VS::Menu::Framework;
using manual::HelpPagesState;
using manual::ScreenState;

using Events = std::vector<std::string>;

// --- Screen -----------------------------------------------------------------

class FakeScreenHost final : public manual::ScreenHost {
 public:
  Events events;
  std::int32_t idle_result = 0;
  std::int32_t init_result = 1;
  std::int32_t pages_result = 0;
  std::int32_t fade_step = 0;

  void ClearMenuExcept(std::int32_t row) override {
    events.push_back(std::format("clear:{}", row));
  }
  [[nodiscard]] std::int32_t MenuRowsIdle() override {
    events.emplace_back("idle");
    return idle_result;
  }
  void SetBackgroundFade(std::int32_t fade) override {
    events.push_back(std::format("fade:{}", fade));
  }
  [[nodiscard]] std::int32_t InitializeHelp() override {
    events.emplace_back("init");
    return init_result;
  }
  [[nodiscard]] std::int32_t UpdateHelpPages() override {
    events.emplace_back("pages");
    return pages_result;
  }
  void SetFieldRenderingEnabled(std::int32_t enabled) override {
    events.push_back(std::format("field:{}", enabled));
  }
  void SetHudHidden(std::int32_t hidden) override {
    events.push_back(std::format("hud:{}", hidden));
  }
  void SetHudSlideOffset(std::int32_t offset) override {
    events.push_back(std::format("slide:{:X}", offset));
  }
  void SetBackgroundPriority(std::int32_t layer,
                             std::int32_t brightness) override {
    events.push_back(std::format("priority:{},{}", layer, brightness));
  }
  void SetMenuCommand(fw::MenuCommand command) override {
    events.push_back(std::format("command:{}", std::to_underlying(command)));
  }
  [[nodiscard]] std::int32_t BackgroundFadeStep() const override {
    return fade_step;
  }
  void SetCurrentMenu(std::int32_t menu) override {
    events.push_back(std::format("menu:{}", menu));
  }
  void RevealMenu() override { events.emplace_back("reveal"); }
};

// One UpdateScreen call: its return, the step after it and its host calls.
struct ScreenFrame {
  std::int32_t result = 0;
  std::uint8_t step = 0;
  Events events;

  friend bool operator==(const ScreenFrame&, const ScreenFrame&) = default;
  friend std::ostream& operator<<(std::ostream& out, const ScreenFrame& frame) {
    out << "result " << frame.result << ", step " << int{frame.step}
        << ", events";
    for (const std::string& event : frame.events) {
      out << ' ' << event;
    }
    return out;
  }
};

ScreenFrame RunScreen(FakeScreenHost& host, std::uint8_t& step,
                      ScreenState& state) {
  host.events.clear();
  const std::int32_t result = manual::UpdateScreen(host, step, state);
  return {.result = result, .step = step, .events = std::move(host.events)};
}

TEST_CASE("F04159 ClearMenuExceptRow8 clears every menu row but row 8",
          "[manual-screen]") {
  FakeScreenHost host;
  manual::ClearMenuExceptRow8(host);
  CHECK(host.events == Events{"clear:8"});
}

TEST_CASE("F04159 ClearMenuExceptRow8 repeats the same clear on reentry",
          "[manual-screen]") {
  FakeScreenHost host;
  manual::ClearMenuExceptRow8(host);
  manual::ClearMenuExceptRow8(host);
  CHECK(host.events == Events{"clear:8", "clear:8"});
}

TEST_CASE("F04160 PollMenuReady polls once and drops a busy or idle answer",
          "[manual-screen]") {
  FakeScreenHost host;
  host.idle_result = GENERATE(0, 1, -1);
  manual::PollMenuReady(host);
  CHECK(host.events == Events{"idle"});
}

TEST_CASE("F04160 PollMenuReady makes no other menu call on reentry",
          "[manual-screen]") {
  FakeScreenHost host;
  manual::PollMenuReady(host);
  manual::PollMenuReady(host);
  CHECK(host.events == Events{"idle", "idle"});
}

TEST_CASE("F04161 UpdateScreen fades in then waits eight frames to open",
          "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state{.open_delay = 3, .initialized = 9, .help_result = 5};
  std::uint8_t step = manual::kScreenOpen;
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenInitialize, .events = {"fade:1"}});
  CHECK(state ==
        ScreenState{.open_delay = 8, .initialized = 0, .help_result = 5});

  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenInitialize, .events = {"init"}});
  CHECK(state.open_delay == 7);
  std::vector<ScreenFrame> waits;
  for (int frame = 0; frame < 7; ++frame) {
    waits.push_back(RunScreen(host, step, state));
  }
  CHECK(waits ==
        std::vector<ScreenFrame>(
            7, ScreenFrame{.step = manual::kScreenInitialize, .events = {}}));
  CHECK(state.open_delay == 0);
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenWaitReady,
                    .events = {"field:0", "hud:1", "slide:200000"}});
}

TEST_CASE("F04161 UpdateScreen retries initialization and keeps its low byte",
          "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state{.open_delay = 0, .initialized = 0, .help_result = 0};
  std::uint8_t step = manual::kScreenInitialize;
  host.init_result = 0;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  host.init_result = 0x100;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(host.events == Events{"init", "init"});
  CHECK(state.initialized == 0);
  CHECK(step == manual::kScreenInitialize);

  host.init_result = 0x102;
  host.events.clear();
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(state.initialized == 2);
  CHECK(host.events == Events{"init", "field:0", "hud:1", "slide:200000"});
  CHECK(step == manual::kScreenWaitReady);
}

TEST_CASE("F04161 UpdateScreen adds the menu ready answer to its step byte",
          "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state;
  std::uint8_t step = manual::kScreenWaitReady;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(step == manual::kScreenWaitReady);
  host.idle_result = 1;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(step == manual::kScreenShow);
  step = manual::kScreenWaitReady;
  host.idle_result = -5;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(step == manual::kScreenClosed);
  CHECK(host.events == Events{"idle", "idle", "idle"});
}

TEST_CASE("F04161 UpdateScreen closes the help and restores the HUD",
          "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state;
  std::uint8_t step = manual::kScreenShow;
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenShow, .events = {"pages"}});

  host.pages_result = manual::kHelpExitToMenu;
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenShutDown,
                    .events = {"pages", "priority:-4,128", "hud:0", "slide:0",
                               "field:1", "command:0", "clear:40"}});
  CHECK(state.help_result == manual::kHelpExitToMenu);
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenExit, .events = {"fade:0"}});

  host.fade_step = 3;
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{.step = manual::kScreenExit, .events = {}});
  host.fade_step = 0;
  CHECK(RunScreen(host, step, state) ==
        ScreenFrame{
            .result = 1, .step = manual::kScreenClosed, .events = {"reveal"}});
}

TEST_CASE("F04161 UpdateScreen returns to the game menu after a game exit",
          "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state{.open_delay = 0,
                    .initialized = 1,
                    .help_result = manual::kHelpExitToGame};
  std::uint8_t step = manual::kScreenExit;
  CHECK(manual::UpdateScreen(host, step, state) == 1);
  CHECK(host.events == Events{"menu:10", "reveal"});
  CHECK(step == manual::kScreenClosed);
}

TEST_CASE("F04161 UpdateScreen ignores idle steps", "[manual-screen]") {
  FakeScreenHost host;
  ScreenState state{.open_delay = 4, .initialized = 1, .help_result = 2};
  const std::uint8_t idle =
      GENERATE(std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2},
               std::uint8_t{9}, std::uint8_t{255});
  std::uint8_t step = idle;
  CHECK(manual::UpdateScreen(host, step, state) == 0);
  CHECK(step == idle);
  CHECK(host.events.empty());
  CHECK(state ==
        ScreenState{.open_delay = 4, .initialized = 1, .help_result = 2});
}

// --- Help pages -------------------------------------------------------------

class FakeHelpHost final : public manual::HelpPagesHost {
 public:
  Events events;
  std::vector<std::string> refusals;
  std::uint8_t setting = 0;
  manual::TopicCursor cursor{.row = 2, .scroll = 1};
  std::int32_t topic_row = manual::kNoTopicSelected;
  std::uint16_t current_manual = 0;
  std::array<std::uint16_t, manual::kTopicCount> memories{};
  bool page_loaded = false;
  bool page_loads = true;
  bool art_loaded = false;
  bool art_uploads = true;
  std::int32_t last_line = 0;
  std::uint32_t pressed = 0;
  std::uint32_t previous = 0;
  std::uint32_t repeated = 0;
  std::vector<manual::TextBoxPlacement> placements;

  [[nodiscard]] std::uint8_t CursorMemorySetting() const override {
    return setting;
  }
  void ClearDisplayState() override { events.emplace_back("clear-display"); }
  void ReserveTexturePages(std::uint32_t first, std::uint32_t count,
                           std::int32_t owner) override {
    events.push_back(std::format("reserve:{},{},{}", first, count, owner));
  }
  void RetireTexturePages(std::uint32_t first, std::uint32_t count,
                          std::int32_t owner) override {
    events.push_back(std::format("retire:{},{},{}", first, count, owner));
  }
  void SetBackgroundPriority(std::int32_t layer,
                             std::int32_t brightness) override {
    events.push_back(std::format("priority:{},{}", layer, brightness));
  }
  void InitializeInformationBox() override { events.emplace_back("info"); }
  void DismissInformationBox() override { events.emplace_back("dismiss"); }
  [[nodiscard]] std::int32_t UpdateTopicMenu(std::int32_t init) override {
    events.push_back(std::format("topics:{}", init));
    return topic_row;
  }
  [[nodiscard]] manual::TopicCursor TopicMenuCursor() const override {
    return cursor;
  }
  [[nodiscard]] std::uint16_t CurrentManual() const override {
    return current_manual;
  }
  void SetCurrentManual(std::uint16_t manual) override {
    events.push_back(std::format("manual:{}", manual));
    current_manual = manual;
  }
  [[nodiscard]] std::uint16_t ScrollMemory(std::size_t topic) const override {
    return memories.at(topic);
  }
  void SetScrollMemory(std::size_t topic, std::uint16_t scroll) override {
    events.push_back(std::format("memory:{}={}", topic, scroll));
    memories.at(topic) = scroll;
  }
  void LoadHelpPage(std::int32_t topic) override {
    events.push_back(std::format("page:{}", topic));
    page_loaded = page_loads;
  }
  [[nodiscard]] bool HelpPageLoaded() const override { return page_loaded; }
  void ReleaseHelpPage() override {
    events.emplace_back("release-page");
    page_loaded = false;
  }
  void LoadHelpArt(std::int32_t topic) override {
    events.push_back(std::format("art:{}", topic));
    art_loaded = true;
  }
  [[nodiscard]] bool UploadHelpArt() override {
    events.emplace_back("upload-art");
    const bool uploaded = art_loaded && art_uploads;
    art_loaded = false;
    return uploaded;
  }
  void InitTextBox(const manual::TextBoxPlacement& placement) override {
    events.emplace_back("textbox");
    placements.push_back(placement);
  }
  void HideTextBox(std::int32_t id) override {
    events.push_back(std::format("hide:{}", id));
  }
  [[nodiscard]] std::int32_t LastPageLineOffset() override {
    events.emplace_back("last-line");
    return last_line;
  }
  [[nodiscard]] std::uint32_t PressedButtons() const override {
    return pressed;
  }
  [[nodiscard]] std::uint32_t PreviousButtons() const override {
    return previous;
  }
  [[nodiscard]] std::uint32_t RepeatedButtons() const override {
    return repeated;
  }
  void PlaySfx(std::int32_t group, std::int32_t effect) override {
    events.push_back(std::format("sfx:{},{}", group, effect));
  }
  void DrawButtonIcon(fw::ButtonIcon button, std::int32_t x, std::int32_t y,
                      std::int32_t layer) override {
    events.push_back(std::format("button:{},{},{},{}",
                                 std::to_underlying(button), x, y, layer));
  }
  void DrawText(std::string_view text, std::int32_t xy, std::int32_t color,
                std::int32_t layer) override {
    events.push_back(
        std::format("text:{}@{:X}/{:X}/{}", text, xy, color, layer));
  }
  void DrawControlsBackground(const manual::ScreenRect& rect) override {
    events.push_back(
        std::format("controls:{},{},{},{}", rect.x, rect.y, rect.w, rect.h));
  }
  void DrawPageBackground(const manual::ScreenRect& rect,
                          std::int32_t color) override {
    events.push_back(std::format("page-bg:{},{},{},{},{}", rect.x, rect.y,
                                 rect.w, rect.h, color));
  }
  void DrawUpperScrollFade() override { events.emplace_back("fade-up"); }
  void DrawLowerScrollFade() override { events.emplace_back("fade-down"); }
  void DrawPageContent() override { events.emplace_back("content"); }
  void CopyPageText() override { events.emplace_back("copy"); }
  void Refuse(std::string_view reason) override {
    refusals.emplace_back(reason);
  }
};

// The control hints and page number one shown frame draws.
Events Controls(int page, int last_page) {
  return {"button:1,8,16,6",
          "text:TURN    PAGE@12001C/808080/6",
          "controls:16,18,96,12",
          "button:2,8,34,6",
          "text:MENU@24001C/808080/6",
          "controls:16,36,64,12",
          "text:PAGE@C400D8/808080/7",
          std::format("text:#{}/@C40118/808080/7", page),
          std::format("text:#{}@C40130/808080/7", last_page)};
}

Events Concat(Events first, const Events& second) {
  first.insert(first.end(), second.begin(), second.end());
  return first;
}

HelpPagesState ShownPage(std::int32_t scroll, std::int32_t line_count) {
  return {.step = manual::kHelpShowPage,
          .scroll = scroll,
          .line_count = line_count,
          .arrow_frame = 0,
          .load_counter = 0};
}

TEST_CASE("F04162 InitHelpState forgets the topics with cursor memory off",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = 5,
                       .scroll = 30,
                       .line_count = 40,
                       .arrow_frame = 7,
                       .load_counter = 8};
  CHECK(manual::InitHelpState(host, state) == 1);
  CHECK(host.events == Events{"clear-display", "reserve:29,3,5"});
  CHECK(state == HelpPagesState{.step = 0,
                                .scroll = 0,
                                .line_count = 0,
                                .arrow_frame = 7,
                                .load_counter = 8});
}

TEST_CASE("F04162 InitHelpState keeps the remembered topics with memory on",
          "[manual-screen]") {
  FakeHelpHost host;
  host.setting = GENERATE(std::uint8_t{1}, std::uint8_t{0x80});
  HelpPagesState state = ShownPage(12, 20);
  CHECK(manual::InitHelpState(host, state) == 1);
  CHECK(host.events == Events{"reserve:29,3,5"});
  CHECK(state.step == manual::kHelpStart);
}

TEST_CASE("F04163 UpdateHelpPages raises the background then lists topics",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"priority:2046,128"});
  CHECK(state.step == manual::kHelpListTopics);
  host.events.clear();
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"info", "topics:1"});
  CHECK(state.step == manual::kHelpSelectTopic);
}

TEST_CASE("F04163 UpdateHelpPages waits on the topics and leaves on a cancel",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"topics:0"});
  CHECK(state.step == manual::kHelpSelectTopic);

  const auto [row, step] = GENERATE(std::pair{-2, manual::kHelpLeaveToMenu},
                                    std::pair{-4, manual::kHelpLeaveToMenu},
                                    std::pair{-3, manual::kHelpLeaveToGame});
  host.events.clear();
  host.topic_row = row;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"topics:0", "manual:3", "dismiss"});
  CHECK(state.step == step);
}

TEST_CASE("F04163 UpdateHelpPages loads the chosen topic's art and page",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  host.topic_row = 13;
  host.cursor = {.row = 5, .scroll = 8};
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events ==
        Events{"topics:0", "art:13", "page:13", "manual:13", "dismiss"});
  CHECK(state.step == manual::kHelpLoadAssets);
  CHECK(host.page_loaded);

  host.events.clear();
  host.topic_row = 0;
  state.step = manual::kHelpSelectTopic;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events ==
        Events{"topics:0", "art:0", "page:0", "manual:13", "dismiss"});
}

TEST_CASE("F04163 UpdateHelpPages refuses a topic row past the help files",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  host.topic_row = GENERATE(14, 0x7FFFFFFF);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"topics:0", "manual:3", "dismiss"});
  CHECK(host.refusals ==
        std::vector<std::string>{"Manual topic row past the help files"});
  CHECK(state.step == manual::kHelpLeaveToMenu);
}

TEST_CASE("F04163 UpdateHelpPages uploads the loaded art without waiting",
          "[manual-screen]") {
  // The art replaces the HF1 read, so the step uploads on its first frame.
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  host.topic_row = 9;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  host.events.clear();
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"upload-art"});
  CHECK(state.step == manual::kHelpLoadText);
  CHECK(host.page_loaded);
  CHECK(host.refusals.empty());
}

TEST_CASE("F04163 UpdateHelpPages returns to the topics when the art fails",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  host.topic_row = 2;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  host.events.clear();
  host.art_uploads = false;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"upload-art", "release-page"});
  CHECK(host.refusals ==
        std::vector<std::string>{"Manual help art failed to load"});
  CHECK(state.step == manual::kHelpListTopics);
  CHECK_FALSE(host.page_loaded);
}

TEST_CASE("F04163 UpdateHelpPages returns to the topics when the page fails",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpSelectTopic};
  host.topic_row = 4;
  host.page_loads = false;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  host.events.clear();
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"release-page"});
  CHECK(host.refusals ==
        std::vector<std::string>{"Manual help page failed to load"});
  CHECK(state.step == manual::kHelpListTopics);
  CHECK(host.placements.empty());
}

TEST_CASE("F04163 UpdateHelpPages opens the text at its remembered position",
          "[manual-screen]") {
  // The page replaces the HF0 read, so the text opens on the step's first
  // frame.
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpLoadText,
                       .scroll = 99,
                       .line_count = 99,
                       .arrow_frame = 5,
                       .load_counter = 6};
  host.page_loaded = true;
  host.current_manual = 6;
  host.memories[6] = 17;
  host.last_line = 30;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events == Events{"textbox", "last-line"});
  CHECK(host.placements ==
        std::vector<manual::TextBoxPlacement>{manual::kPageTextPlacement});
  CHECK(state == HelpPagesState{.step = manual::kHelpShowPage,
                                .scroll = 17,
                                .line_count = 30,
                                .arrow_frame = 5,
                                .load_counter = 0});
  CHECK(host.page_loaded);
}

TEST_CASE("F04163 UpdateHelpPages refuses a topic past the scroll memories",
          "[manual-screen]") {
  FakeHelpHost host;
  HelpPagesState state{.step = manual::kHelpLoadText, .scroll = 99};
  host.page_loaded = true;
  host.current_manual = GENERATE(std::uint16_t{14}, std::uint16_t{0xFFFF});
  host.last_line = 10;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.scroll == 0);
  CHECK(state.step == manual::kHelpShowPage);

  host.events.clear();
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(std::ranges::none_of(host.events, [](const std::string& event) {
    return event.starts_with("memory");
  }));
  CHECK(host.refusals ==
        std::vector<std::string>{"Manual topic past the scroll memories",
                                 "Manual topic past the scroll memories"});
}

TEST_CASE("F04163 UpdateHelpPages draws the controls page numbers and page",
          "[manual-screen]") {
  FakeHelpHost host;
  host.current_manual = 3;
  HelpPagesState state = ShownPage(12, 20);
  state.arrow_frame = 15;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events ==
        Concat(Controls(2, 3), {"memory:3=12", "page-bg:8,52,310,136,0",
                                "fade-up", "fade-down", "copy"}));
  CHECK(state == HelpPagesState{.step = manual::kHelpShowPage,
                                .scroll = 12,
                                .line_count = 20,
                                .arrow_frame = 0,
                                .load_counter = 1});

  // The first page has no upper fade, the last no lower; after eight frames
  // the illustrations are drawn.
  host.events.clear();
  state = ShownPage(0, 0);
  state.load_counter = manual::kPageContentDelay;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events ==
        Concat(Controls(1, 1),
               {"memory:3=0", "page-bg:8,52,310,136,0", "content", "copy"}));
  CHECK(state.load_counter == manual::kPageContentDelay);
  CHECK(state.arrow_frame == 1);
}

TEST_CASE("F04163 UpdateHelpPages turns whole pages while Square is held",
          "[manual-screen]") {
  FakeHelpHost host;
  host.previous = manual::kButtonSquare;
  struct Turn {
    std::uint32_t pressed;
    std::uint32_t repeated;
    std::int32_t scroll;
    std::int32_t line_count;
    std::int32_t turned;
    int page;
  };
  const Turn turn = GENERATE(Turn{.pressed = manual::kButtonUp,
                                  .repeated = 0,
                                  .scroll = 4,
                                  .line_count = 20,
                                  .turned = 20,
                                  .page = 3},
                             Turn{.pressed = manual::kButtonDown,
                                  .repeated = 0,
                                  .scroll = 25,
                                  .line_count = 20,
                                  .turned = 0,
                                  .page = 1},
                             Turn{.pressed = 0,
                                  .repeated = manual::kButtonDown,
                                  .scroll = 5,
                                  .line_count = 20,
                                  .turned = 10,
                                  .page = 2},
                             Turn{.pressed = 0,
                                  .repeated = manual::kButtonUp,
                                  .scroll = 15,
                                  .line_count = 20,
                                  .turned = 0,
                                  .page = 1});
  host.pressed = turn.pressed;
  host.repeated = turn.repeated;
  HelpPagesState state = ShownPage(turn.scroll, turn.line_count);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.scroll == turn.turned);
  REQUIRE(host.events.size() > 10);
  CHECK(host.events.front() == "sfx:126,4");
  CHECK(host.events[8] == std::format("text:#{}/@C40118/808080/7", turn.page));
}

TEST_CASE("F04163 UpdateHelpPages keeps a page without a turn silently",
          "[manual-screen]") {
  FakeHelpHost host;
  host.previous = manual::kButtonSquare;
  host.pressed = manual::kButtonUp;
  host.repeated = manual::kButtonUp | manual::kButtonDown;
  HelpPagesState state = ShownPage(7, 9);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.scroll == 7);
  CHECK(host.events.front() == "button:1,8,16,6");
}

TEST_CASE("F04163 UpdateHelpPages scrolls lines and draws the frame's page",
          "[manual-screen]") {
  FakeHelpHost host;
  struct Scroll {
    std::uint32_t pressed;
    std::uint32_t repeated;
    std::int32_t scroll;
    std::int32_t scrolled;
  };
  const Scroll scroll = GENERATE(Scroll{.pressed = 0,
                                        .repeated = manual::kButtonDown,
                                        .scroll = 9,
                                        .scrolled = 10},
                                 Scroll{.pressed = 0,
                                        .repeated = manual::kButtonUp,
                                        .scroll = 10,
                                        .scrolled = 9},
                                 Scroll{.pressed = manual::kButtonUp,
                                        .repeated = 0,
                                        .scroll = 0,
                                        .scrolled = 20},
                                 Scroll{.pressed = manual::kButtonDown,
                                        .repeated = 0,
                                        .scroll = 20,
                                        .scrolled = 0});
  host.pressed = scroll.pressed;
  host.repeated = scroll.repeated;
  HelpPagesState state = ShownPage(scroll.scroll, 20);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.scroll == scroll.scrolled);
  REQUIRE(host.events.size() > 10);
  CHECK(host.events.front() == "sfx:126,4");
  // The drawn page is the frame's first one; the memory is the new position.
  CHECK(host.events[8] ==
        std::format("text:#{}/@C40118/808080/7", (scroll.scroll / 10) + 1));
  CHECK(host.events[10] == std::format("memory:0={}", scroll.scrolled));
}

TEST_CASE("F04163 UpdateHelpPages Start returns to the first page silently",
          "[manual-screen]") {
  FakeHelpHost host;
  host.pressed = manual::kButtonStart | manual::kButtonDown;
  host.previous = GENERATE(0U, manual::kButtonSquare);
  host.repeated = manual::kButtonDown;
  HelpPagesState state = ShownPage(15, 20);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.scroll == 0);
  CHECK(host.events ==
        Concat(Controls(1, 3),
               {"memory:0=0", "page-bg:8,52,310,136,0", "fade-down", "copy"}));
}

TEST_CASE("F04163 UpdateHelpPages leaves the page on Circle Cross or Triangle",
          "[manual-screen]") {
  FakeHelpHost host;
  struct Leave {
    std::uint32_t pressed;
    std::int32_t step;
    std::int32_t sfx;
  };
  const Leave leave =
      GENERATE(Leave{.pressed = manual::kButtonCircle,
                     .step = manual::kHelpListTopics,
                     .sfx = manual::kSfxSelect},
               Leave{.pressed = manual::kButtonCross,
                     .step = manual::kHelpListTopics,
                     .sfx = manual::kSfxLeave},
               Leave{.pressed = manual::kButtonTriangle,
                     .step = manual::kHelpLeaveToGame,
                     .sfx = manual::kSfxLeave},
               Leave{.pressed = manual::kButtonTriangle | manual::kButtonCircle,
                     .step = manual::kHelpLeaveToGame,
                     .sfx = manual::kSfxSelect});
  host.pressed = leave.pressed;
  host.page_loaded = true;
  host.current_manual = 4;
  HelpPagesState state = ShownPage(10, 20);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(state.step == leave.step);
  CHECK(host.events ==
        Concat(Controls(2, 3),
               {"memory:4=10", std::format("sfx:126,{}", leave.sfx), "hide:0",
                "release-page"}));
  CHECK_FALSE(host.page_loaded);
  CHECK(state.arrow_frame == 0);
  CHECK(state.load_counter == 0);
}

TEST_CASE("F04163 UpdateHelpPages keeps the scroll memory's low halfword",
          "[manual-screen]") {
  FakeHelpHost host;
  host.current_manual = 13;
  HelpPagesState state = ShownPage(0x10005, 0x10005);
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.memories[13] == 5);
  CHECK(host.events[7] == "text:#6555/@C40118/808080/7");
}

TEST_CASE("F04163 UpdateHelpPages leaves with the help page released",
          "[manual-screen]") {
  FakeHelpHost host;
  host.page_loaded = true;
  HelpPagesState state{.step = manual::kHelpLeaveToMenu};
  CHECK(manual::UpdateHelpPages(host, state) == manual::kHelpExitToMenu);
  CHECK(host.events == Events{"release-page", "retire:29,3,5"});
  CHECK_FALSE(host.page_loaded);
  CHECK(state.step == manual::kHelpLeaveToMenu);

  host.events.clear();
  state.step = manual::kHelpLeaveToGame;
  CHECK(manual::UpdateHelpPages(host, state) == manual::kHelpExitToGame);
  CHECK(host.events == Events{"release-page", "retire:29,3,5"});
}

TEST_CASE("F04163 UpdateHelpPages ignores idle steps", "[manual-screen]") {
  FakeHelpHost host;
  const std::int32_t idle = GENERATE(-1, 8, 0x7FFFFFFF);
  HelpPagesState state{.step = idle};
  const HelpPagesState before = state;
  CHECK(manual::UpdateHelpPages(host, state) == 0);
  CHECK(host.events.empty());
  CHECK(state == before);
}

// --- Live bindings ----------------------------------------------------------

constexpr std::size_t kPacketWords = 0x8000;
constexpr std::size_t kTableWords = 0x822;
constexpr std::size_t kFrameSlotBase = 18;
// The main menu's information box (FrameworkLive.cpp).
constexpr int kInformationBox = 7;

// Every global the screen and help bindings read or write, a menu row table,
// a game heap, the disc requests and a frame's primitive buffer and
// ordering table; all are restored afterwards.
struct LiveManualFixture {
  VS::Render::ScopedLiveVariableFont variable{
      VS::test_support::StockFonts().advances};
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 1024> arena{};
  std::span<VS::Menu::Framework::MenuRow> saved_rows =
      VS::Menu::Framework::SessionWorkspace().rows;
  void* saved_primitives = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_ordering = VS::Render::legacyOrderingTables[0];
  menu_session_tests::SavedMenuControl saved_menu_state;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(kPacketWords, 0xDEADBEEF);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(kTableWords);
  VS::Menu::TextBoxState saved_box =
      *VS::Menu::LiveTextBox(manual::kPageTextBox);
  VS::Menu::TextBoxState saved_information_box =
      *VS::Menu::LiveTextBox(kInformationBox);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  std::array<VS::Content::DiscQueueSlot, 32> saved_requests =
      VS::Content::discRequestSlots;
  std::array<fw::MenuRow, 40> rows{};
  manual::Screen screen{};
  manual::LiveResources resources{};
  int saved_hud_slide = VS::Battle::hudSlideOffset;
  int saved_field_rendering = VS::Field::isFieldRenderingEnabled;
  int saved_fade_step =
      VS::Menu::Framework::SessionState().main_menu.background_fade_step;
  int saved_selected =
      VS::Menu::Framework::SessionState().main_menu.selected_row;
  std::uint32_t saved_pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  std::uint32_t saved_previous =
      VS::Input::LiveControllerState().buttons.previous;
  std::uint32_t saved_repeat = VS::Input::LiveControllerState().buttons.repeat;
  int saved_step = manual::showMenuState;
  int saved_scroll = manual::scrollPosition;
  int saved_line_count = manual::totalLineCount;
  int saved_arrow = manual::pageArrowAnimState;
  int saved_load_counter = manual::helpPageLoadCounter;
  int saved_topic_step = manual::topMenuState;
  int saved_topic_row = manual::menuSelectedRow;
  int saved_frame_index = VS::Render::frameBuf;
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  DRAWENV saved_back_env = VS::Render::legacyDrawEnvironments[1];
  VS::Content::DiscRequestCounts saved_request_counts =
      VS::Content::discRequestCounts;
  VS::Field::ManualDisplayState saved_display = VS::Field::manualDisplayState;
  VS::Menu::Framework::MenuMemory saved_memory =
      VS::Menu::Framework::SessionMenuMemory();
  char saved_hud_hidden = VS::Battle::hudHidden;
  char saved_lower_screen = VS::Battle::lowerScreenUiState;
  std::uint8_t saved_hide_menu =
      VS::Menu::Framework::SessionState().main_menu.hide_menu;
  VS::Render::TexturePageTable saved_pages = VS::Render::LiveTexturePages();

  LiveManualFixture() {
    std::ranges::fill(VS::Content::discRequestSlots,
                      VS::Content::DiscQueueSlot{});
    VS::Content::discRequestCounts = VS::Content::DiscRequestCounts{};
    VS::Menu::Framework::SessionWorkspace().rows = rows;
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Input::LiveControllerState().buttons.previous = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
    manual::showMenuState = manual::kHelpStart;
    manual::scrollPosition = 0;
    manual::totalLineCount = 0;
    manual::pageArrowAnimState = 0;
    manual::helpPageLoadCounter = 0;
    VS::Field::manualDisplayState = VS::Field::ManualDisplayState{};
    // The page text box as the manual opens it (ManualTopicsTests).
    VS::Menu::LiveTextBox(manual::kPageTextBox)->flags.speaker_texture = 32;
    VS::Render::InitializeLiveTexturePages();
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    VS::Render::frameBuf = 0;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kFrameSlotBase;
    VS::Render::FrameScratchpad().primitive_cursor = storage.data();
  }
  LiveManualFixture(const LiveManualFixture&) = delete;
  LiveManualFixture& operator=(const LiveManualFixture&) = delete;
  LiveManualFixture(LiveManualFixture&&) = delete;
  LiveManualFixture& operator=(LiveManualFixture&&) = delete;
  ~LiveManualFixture() {
    VS::Menu::ClearLiveManualText();
    fw::ResetLiveMainMenuStatics();
    VS::Battle::hudHidden = saved_hud_hidden;
    VS::Battle::hudSlideOffset = saved_hud_slide;
    VS::Battle::lowerScreenUiState = saved_lower_screen;
    VS::Field::isFieldRenderingEnabled = saved_field_rendering;
    VS::Menu::Framework::SessionState().main_menu.hide_menu = saved_hide_menu;
    VS::Menu::Framework::SessionState().main_menu.background_fade_step =
        saved_fade_step;
    VS::Menu::Framework::SessionMenuMemory() = saved_memory;
    VS::Menu::Framework::SessionWorkspace().rows = saved_rows;
    VS::Menu::Framework::SessionState().main_menu.selected_row = saved_selected;
    VS::Input::LiveSettings() = saved_settings;
    VS::Input::LiveControllerState().buttons.pressed = saved_pressed;
    VS::Input::LiveControllerState().buttons.previous = saved_previous;
    VS::Input::LiveControllerState().buttons.repeat = saved_repeat;
    VS::Field::manualDisplayState = saved_display;
    manual::showMenuState = saved_step;
    manual::scrollPosition = saved_scroll;
    manual::totalLineCount = saved_line_count;
    manual::pageArrowAnimState = saved_arrow;
    manual::helpPageLoadCounter = saved_load_counter;
    manual::topMenuState = saved_topic_step;
    manual::menuSelectedRow = saved_topic_row;
    std::ranges::copy(saved_requests,
                      std::begin(VS::Content::discRequestSlots));
    VS::Content::discRequestCounts = saved_request_counts;
    *VS::Menu::LiveTextBox(manual::kPageTextBox) = saved_box;
    *VS::Menu::LiveTextBox(kInformationBox) = saved_information_box;
    VS::Render::LiveTexturePages() = saved_pages;
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyDrawEnvironments[1] = saved_back_env;
    VS::Render::legacyPrimitiveBuffers[0] = saved_primitives;
    VS::Render::legacyOrderingTables[0] = saved_ordering;
    VS::Render::frameBuf = saved_frame_index;
  }

  [[nodiscard]] bool Linked(std::int32_t slot) {
    std::uint32_t* const entry =
        ordering.data() + kFrameSlotBase + static_cast<std::size_t>(slot);
    const auto* const next = static_cast<const std::uint32_t*>(nextPrim(entry));
    return next >= storage.data() && next < storage.data() + storage.size();
  }
};

// The VRAM words of a rectangle `width` halfwords wide, an even count.
[[nodiscard]] std::vector<std::uint32_t> ReadVram(std::int16_t x,
                                                  std::int16_t y,
                                                  std::int16_t width,
                                                  std::int16_t height) {
  VS::Legacy::RECT area{};
  setRECT(&area, x, y, width, height);
  std::vector<std::uint32_t> words(static_cast<std::size_t>(width) *
                                   static_cast<std::size_t>(height) / 2);
  VS::Legacy::StoreImage(&area, words.data());
  return words;
}

// A VRAM rectangle, restored when the test ends.
class SavedVram {
 public:
  SavedVram(std::int16_t x, std::int16_t y, std::int16_t width,
            std::int16_t height)
      : words_(ReadVram(x, y, width, height)) {
    setRECT(&area_, x, y, width, height);
  }
  ~SavedVram() { VS::Legacy::LoadImage(&area_, words_.data()); }
  SavedVram(const SavedVram&) = delete;
  SavedVram& operator=(const SavedVram&) = delete;
  SavedVram(SavedVram&&) = delete;
  SavedVram& operator=(SavedVram&&) = delete;

 private:
  std::vector<std::uint32_t> words_;
  VS::Legacy::RECT area_{};
};

// The HUD and field rendering the screen hides and restores.
struct LiveHud {
  int hidden = 0;
  int slide = 0;
  int field_rendering = 0;

  friend bool operator==(const LiveHud&, const LiveHud&) = default;
  friend std::ostream& operator<<(std::ostream& out, const LiveHud& hud) {
    return out << "hidden " << hud.hidden << ", slide " << hud.slide
               << ", field rendering " << hud.field_rendering;
  }
};

LiveHud CurrentHud() {
  return {.hidden = VS::Battle::hudHidden,
          .slide = VS::Battle::hudSlideOffset,
          .field_rendering = VS::Field::isFieldRenderingEnabled};
}

// The help page statics as the typed state.
HelpPagesState CurrentHelpPages() {
  return {.step = manual::showMenuState,
          .scroll = manual::scrollPosition,
          .line_count = manual::totalLineCount,
          .arrow_frame = manual::pageArrowAnimState,
          .load_counter = manual::helpPageLoadCounter};
}

// 15 rows of the tile grid, past every disc HF1 (topic 10's 208 tiles is the
// largest) and clear of the CLUT rows below them.
constexpr std::uint32_t kGrownHelpTiles = 720;

void GrowBasicControls(VS::Content::HelpAtlasAssets& atlas) {
  help_art_tests::GrowAtlas(atlas, kGrownHelpTiles, 1);
}

constexpr std::array<std::string_view, 3> kBasicLines{"Move", "", "Look"};

// Opens a store whose basic-controls atlas holds kGrownHelpTiles tiles and
// whose page holds kBasicLines.
std::expected<void, std::string> OpenGrownBasicControls(
    help_art_tests::HelpArtStore& store) {
  const auto [assets, page] = help_art_tests::TextTopic(kBasicLines);
  store.AddTopic(1, assets, page);
  const auto opened = store.OpenWithPages();
  if (!opened) return opened;
  return store.EditAtlas(1, VS::Content::ImageDepth::kIndexed8,
                         GrowBasicControls);
}

// Puts the owned screen on the topic list with its first topic chosen.
void ChooseFirstTopic(LiveManualFixture& fixture) {
  fixture.screen.help_pages.step = manual::kHelpSelectTopic;
  fixture.screen.topic_menu.step = manual::kTopicStepSelectRow;
  VS::Menu::Framework::SessionState().main_menu.selected_row = 0;
}

// Chooses the first topic and runs the update that loads its art.
bool ChooseAndLoadFirstTopic(LiveManualFixture& fixture) {
  ChooseFirstTopic(fixture);
  return manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
             0 &&
         fixture.screen.help_pages.step == manual::kHelpLoadAssets;
}

// Whether the grown atlas's last tile is in VRAM: its texels are its index,
// 719 = 0xCF.
bool LastGrownTileUploaded() {
  const std::vector<std::uint32_t> words = ReadVram(1020, 480, 4, 16);
  return std::ranges::all_of(
      words, [](std::uint32_t word) { return word == 0xCFCFCFCFU; });
}

using ArtCounts = std::pair<std::size_t, std::size_t>;

// The tile and CLUT counts of the loaded art, if any is loaded.
std::optional<ArtCounts> LoadedArtCounts(
    const manual::LiveResources& resources) {
  if (!resources.help_art) return std::nullopt;
  return ArtCounts{resources.help_art->tiles.size(),
                   resources.help_art->cluts.size()};
}

// The row fields a menu row animation moves.
bool SameRowMotion(const fw::MenuRow& left, const fw::MenuRow& right) {
  return left.state == right.state &&
         left.animation_step == right.animation_step && left.x == right.x &&
         left.y == right.y && left.target0 == right.target0 &&
         left.target1 == right.target1;
}

// A help page of `lines` two-glyph lines and nothing else.
VS::Content::HelpPage PageOfLines(int lines) {
  VS::Content::HelpPage page;
  for (int line = 0; line < lines; ++line) {
    page.lines.push_back(
        {{.identity = std::string(1, static_cast<char>('A' + line))},
         {.identity = "!"}});
  }
  return page;
}

// `resources` holding `page` with fresh blinks, as the help pages load it.
void HoldPage(manual::LiveResources& resources, VS::Content::HelpPage page) {
  resources.illustration_blinks.assign(page.illustrations.size(),
                                       manual::BlinkState{});
  resources.line_blinks.assign(page.diagram_lines.size(), manual::BlinkState{});
  resources.help_page = std::move(page);
}

[[nodiscard]] bool HoldsNoPage(const manual::LiveResources& resources) {
  return !resources.help_page.has_value() &&
         resources.illustration_blinks.empty() && resources.line_blinks.empty();
}

TEST_CASE("F04159 LiveClearMenuExceptRow8 flies out every row but row 8",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.rows[7].state = fw::RowState::kIdle;
  fixture.rows[8].state = fw::RowState::kIdle;
  fixture.rows[31].state = fw::RowState::kIdle;
  manual::LiveClearMenuExceptRow8();
  CHECK(fixture.rows[7].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[31].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[8].state == fw::RowState::kIdle);
}

TEST_CASE("F04159 LiveClearMenuExceptRow8 keeps the action rows",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.rows[fw::kActionRowBase].state = fw::RowState::kIdle;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  manual::LiveClearMenuExceptRow8();
  CHECK(fixture.rows[fw::kActionRowBase].state == fw::RowState::kIdle);
  CHECK(fixture.rows[20].state == fw::RowState::kInactive);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04160 LivePollMenuReady only reads the rows",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.rows[3].state = fw::RowState::kSlideX;
  const auto before = fixture.rows;
  const ScreenState screen = fixture.screen.state;
  manual::LivePollMenuReady();
  CHECK(std::ranges::equal(before, fixture.rows, SameRowMotion));
  CHECK(fixture.screen.state == screen);
}

TEST_CASE("F04161 LiveUpdateScreen refuses a null step",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateScreen(nullptr) == 0);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 1);
  CHECK(fixture.screen.state == ScreenState{});
}

TEST_CASE("F04161 LiveUpdateScreen advances an owned screen",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.screen.step = manual::kScreenOpen;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(fixture.screen.step == manual::kScreenInitialize);
  CHECK(fixture.screen.state ==
        ScreenState{.open_delay = 8, .initialized = 0, .help_result = 0});
}

TEST_CASE("F04161 LiveUpdateScreen fades in and arms the open delay",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
  fixture.screen.step = manual::kScreenOpen;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(fixture.screen.step == manual::kScreenInitialize);
  CHECK(fixture.screen.state ==
        ScreenState{.open_delay = 8, .initialized = 0, .help_result = 0});
}

TEST_CASE("F04161 LiveUpdateScreen initializes the help and hides the HUD",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  VS::Input::LiveSettings().cursor_memory = 1;
  manual::showMenuState = 5;
  VS::Battle::hudHidden = 0;
  VS::Field::isFieldRenderingEnabled = 1;
  fixture.screen.step = manual::kScreenInitialize;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(fixture.screen.state.initialized == 1);
  CHECK(manual::showMenuState == manual::kHelpStart);
  CHECK(VS::Render::LiveTexturePages()[0x1D].state ==
        VS::Render::TexturePageState::kOwned);
  CHECK(fixture.screen.step == manual::kScreenWaitReady);
  CHECK(CurrentHud() == LiveHud{.hidden = 1,
                                .slide = manual::kHudSlideHidden,
                                .field_rendering = 0});
}

TEST_CASE("F04161 LiveUpdateScreen keeps topic navigation in its owned screen",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.screen.step = manual::kScreenShow;
  fixture.screen.help_pages.step = manual::kHelpSelectTopic;
  fixture.screen.topic_menu.step = manual::kTopicStepSelectRow;
  fixture.screen.topic_menu.selected_row = 7;
  VS::Menu::Framework::SessionState().main_menu.selected_row = -1;
  manual::topMenuState = manual::kTopicStepListRows;
  manual::menuSelectedRow = 9;

  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);

  CHECK(fixture.screen.help_pages.step == manual::kHelpSelectTopic);
  CHECK(fixture.screen.topic_menu.step == manual::kTopicStepSelectRow);
  CHECK(fixture.screen.topic_menu.selected_row == -1);
  CHECK(manual::topMenuState == manual::kTopicStepListRows);
  CHECK(manual::menuSelectedRow == 9);
}

TEST_CASE("F04161 LiveCleanupOwnedResources releases the page and art",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  VS::Content::HelpPage page = PageOfLines(3);
  page.illustrations.push_back(help_art_tests::TextTopicSprite());
  HoldPage(fixture.resources, std::move(page));
  fixture.resources.help_art =
      VS::Content::HelpArt{.tiles = {{.slot = 3, .words = {}}}, .cluts = {}};
  VS::Menu::StartLiveManualText({});
  REQUIRE(VS::Menu::LiveManualText() != nullptr);
  fixture.screen.step = manual::kScreenShow;
  VS::Menu::LiveTextBox(manual::kPageTextBox)->state = 1;

  CHECK(manual::LiveCleanupOwnedResources(fixture.screen, fixture.resources));

  CHECK(HoldsNoPage(fixture.resources));
  CHECK_FALSE(fixture.resources.help_art.has_value());
  CHECK(VS::Menu::LiveManualText() == nullptr);
  CHECK(VS::Menu::LiveTextBox(manual::kPageTextBox)->state == 0);
}

TEST_CASE("F04161 a MENUE.PRG reload releases compatibility resources",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto opened = OpenGrownBasicControls(store);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  manual::showMenuState = manual::kHelpSelectTopic;
  manual::topMenuState = manual::kTopicStepSelectRow;
  VS::Menu::Framework::SessionState().main_menu.selected_row = 0;
  REQUIRE(manual::LiveUpdateHelpPages() == 0);
  REQUIRE(manual::showMenuState == manual::kHelpLoadAssets);

  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuE);

  // The page went with the reload, so its text step abandons the topic.
  manual::showMenuState = manual::kHelpLoadText;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateHelpPages() == 0);
  CHECK(manual::showMenuState == manual::kHelpListTopics);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 1);
}

TEST_CASE("F04161 LiveUpdateScreen leaves the help for the game",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  REQUIRE(VS::Render::ReserveLiveTexturePageRange(0x1D, 3, 5) == 0x1D);
  manual::showMenuState = manual::kHelpLeaveToGame;
  fixture.screen.help_pages.step = manual::kHelpLeaveToGame;
  VS::Battle::hudHidden = 1;
  VS::Battle::hudSlideOffset = manual::kHudSlideHidden;
  VS::Field::isFieldRenderingEnabled = 0;
  fixture.screen.step = manual::kScreenShow;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(fixture.screen.step == manual::kScreenShutDown);
  CHECK(fixture.screen.state.help_result == manual::kHelpExitToGame);
  CHECK(VS::Render::LiveTexturePages()[0x1D].state ==
        VS::Render::TexturePageState::kRetiring);
  CHECK(CurrentHud() == LiveHud{.hidden = 0, .slide = 0, .field_rendering = 1});
}

TEST_CASE("F04161 LiveUpdateScreen waits for the fade to reach the game menu",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.screen.state.help_result = manual::kHelpExitToGame;
  VS::Menu::Framework::SessionState().main_menu.hide_menu = 1;
  VS::Menu::Framework::SessionState().control.current_menu = 0;
  fixture.screen.step = manual::kScreenShutDown;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(fixture.screen.step == manual::kScreenExit);
  VS::Menu::Framework::SessionState().main_menu.background_fade_step = 2;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.hide_menu == 1);
  VS::Menu::Framework::SessionState().main_menu.background_fade_step = 0;
  CHECK(manual::LiveUpdateOwnedScreen(fixture.screen, fixture.resources) == 1);
  CHECK(fixture.screen.step == manual::kScreenClosed);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu ==
        manual::kGameMenu);
  CHECK(VS::Menu::Framework::SessionState().main_menu.hide_menu == 0);
}

// The owned screen runs on the framework State: its exit reveals the menu
// through the State, which the framework entry stores last.
TEST_CASE("Manual framework path leaves through the framework State",
          "[manual-screen-live][menu-screen]") {
  LiveManualFixture fixture;
  constexpr int kStateIndex = 0;
  struct ScreenCleanup {
    std::uint8_t saved = fw::SessionState().submenu_states[kStateIndex];
    ScreenCleanup() = default;
    ScreenCleanup(const ScreenCleanup&) = delete;
    ScreenCleanup& operator=(const ScreenCleanup&) = delete;
    ScreenCleanup(ScreenCleanup&&) = delete;
    ScreenCleanup& operator=(ScreenCleanup&&) = delete;
    ~ScreenCleanup() {
      fw::DestroyLiveMenuScreens();
      fw::SessionState().submenu_states[kStateIndex] = saved;
    }
  } cleanup;
  const auto run = [] {
    return fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kManual),
                              kStateIndex);
  };
  fw::SessionState().main_menu.hide_menu = 1;
  fw::SessionState().submenu_states[kStateIndex] =
      static_cast<char>(manual::kScreenShutDown);

  REQUIRE(run() == 0);
  REQUIRE(fw::SessionState().submenu_states[kStateIndex] ==
          static_cast<char>(manual::kScreenExit));
  fw::SessionState().main_menu.background_fade_step = 2;
  REQUIRE(run() == 0);
  CHECK(fw::SessionState().main_menu.hide_menu == 1);
  fw::SessionState().main_menu.background_fade_step = 0;
  CHECK(run() == 1);
  CHECK(fw::SessionState().main_menu.hide_menu == 0);
  CHECK(fw::SessionState().submenu_states[kStateIndex] ==
        static_cast<char>(manual::kScreenClosed));
}

TEST_CASE("F04162 LiveInitHelpState resets the statics and lends the pages",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  VS::Input::LiveSettings().cursor_memory = 0;
  VS::Field::manualDisplayState.current_manual = 3;
  VS::Field::manualDisplayState.scroll_positions[3] = 20;
  manual::showMenuState = 5;
  manual::scrollPosition = 20;
  manual::totalLineCount = 30;
  manual::pageArrowAnimState = 6;
  manual::helpPageLoadCounter = 8;
  CHECK(manual::LiveInitHelpState() == 1);
  CHECK(VS::Field::manualDisplayState.current_manual == 0);
  CHECK(VS::Field::manualDisplayState.scroll_positions[3] == 0);
  CHECK(CurrentHelpPages() == HelpPagesState{.step = 0,
                                             .scroll = 0,
                                             .line_count = 0,
                                             .arrow_frame = 6,
                                             .load_counter = 8});
  const auto pages = std::span(VS::Render::LiveTexturePages()).subspan(0x1D, 3);
  CHECK(std::ranges::all_of(pages, [](const auto& page) {
    return page.state == VS::Render::TexturePageState::kOwned &&
           page.owner == 5;
  }));
}

TEST_CASE("F04162 LiveInitHelpState keeps the display state with memory on",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  VS::Input::LiveSettings().cursor_memory = 1;
  VS::Field::manualDisplayState.current_manual = 3;
  VS::Field::manualDisplayState.scroll_positions[3] = 20;
  CHECK(manual::LiveInitHelpState() == 1);
  CHECK(VS::Field::manualDisplayState.current_manual == 3);
  CHECK(VS::Field::manualDisplayState.scroll_positions[3] == 20);
}

TEST_CASE("F04163 LiveUpdateHelpPages chooses a cancel from the topic rows",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  manual::showMenuState = manual::kHelpSelectTopic;
  manual::topMenuState = 1;
  const auto [selected, step] = GENERATE(
      std::pair{-2, manual::kHelpLeaveToMenu},
      std::pair{manual::kTopicMenuExitToGame, manual::kHelpLeaveToGame});
  VS::Menu::Framework::SessionState().main_menu.selected_row = selected;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[4] = 4;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[5] = 6;
  CHECK(manual::LiveUpdateHelpPages() == 0);
  CHECK(manual::showMenuState == step);
  CHECK(VS::Field::manualDisplayState.current_manual == 10);
  CHECK(VS::Content::discRequestSlots[0].state ==
        VS::Content::DiscRequestState::kFree);
}

TEST_CASE("F04163 LiveUpdateHelpPages loads the topic's native art and page",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto opened = OpenGrownBasicControls(store);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  ChooseFirstTopic(fixture);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();

  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpLoadAssets);
  CHECK(LoadedArtCounts(fixture.resources) == ArtCounts{kGrownHelpTiles, 16});
  REQUIRE(fixture.resources.help_page.has_value());
  const VS::Content::HelpPage& page = *fixture.resources.help_page;
  CHECK(page.lines ==
        std::vector<VS::Content::NativeText>{help_art_tests::HelpLine("Move"),
                                             help_art_tests::HelpLine(""),
                                             help_art_tests::HelpLine("Look")});
  CHECK(page.illustrations == std::vector{help_art_tests::TextTopicSprite()});
  CHECK(fixture.resources.illustration_blinks.size() == 1);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04163 LiveUpdateHelpPages uploads the topic's native help art",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto opened = OpenGrownBasicControls(store);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  SavedVram tiles(832, 256, 192, 240);
  SavedVram cluts(768, 496, 256, 1);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  REQUIRE(ChooseAndLoadFirstTopic(fixture));

  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpLoadText);
  CHECK_FALSE(fixture.resources.help_art.has_value());
  CHECK(LastGrownTileUploaded());
  // CLUT 0 starts with the HF1's first colours.
  CHECK(ReadVram(768, 496, 16, 1).front() == 0x80018000U);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04163 LiveUpdateHelpPages opens an uploaded topic's text next",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto opened = OpenGrownBasicControls(store);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  SavedVram tiles(832, 256, 192, 240);
  SavedVram cluts(768, 496, 256, 1);
  REQUIRE(ChooseAndLoadFirstTopic(fixture));
  REQUIRE(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
          0);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();

  // The page is loaded already, so the text opens on the next frame.
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpShowPage);
  CHECK(fixture.screen.help_pages.line_count == 0);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04163 LiveUpdateHelpPages abandons a topic whose art is missing",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  fixture.screen.help_pages.step = manual::kHelpLoadAssets;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpListTopics);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 1);
}

TEST_CASE("F04163 LiveUpdateHelpPages refuses art and pages it cannot load",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto [assets, page] = help_art_tests::TextTopic(kBasicLines);
  store.AddTopic(1, assets, page);
  REQUIRE(store.OpenSourcesOnly());
  ChooseFirstTopic(fixture);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpLoadAssets);
  CHECK_FALSE(fixture.resources.help_art.has_value());
  CHECK(HoldsNoPage(fixture.resources));
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 2);
}

TEST_CASE(
    "F04163 LiveUpdateHelpPages releases the page of a topic whose art "
    "failed",
    "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto opened = OpenGrownBasicControls(store);
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  REQUIRE(ChooseAndLoadFirstTopic(fixture));
  REQUIRE(fixture.resources.help_page.has_value());
  fixture.resources.help_art.reset();
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();

  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpListTopics);
  CHECK(HoldsNoPage(fixture.resources));
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 1);
}

TEST_CASE("F04163 LiveUpdateHelpPages opens the loaded page where it was left",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(23));
  fixture.screen.help_pages = {.step = manual::kHelpLoadText,
                               .scroll = 0,
                               .line_count = 0,
                               .arrow_frame = 0,
                               .load_counter = 5};
  VS::Field::manualDisplayState.current_manual = 2;
  VS::Field::manualDisplayState.scroll_positions[2] = 10;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages ==
        HelpPagesState{.step = manual::kHelpShowPage,
                       .scroll = 10,
                       .line_count = 20,
                       .arrow_frame = 0,
                       .load_counter = 0});
  CHECK(CurrentHelpPages() == fixture.screen.help_pages);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04163 LiveUpdateHelpPages draws a page into the frame",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(23));
  fixture.screen.help_pages = {.step = manual::kHelpShowPage,
                               .scroll = 10,
                               .line_count = 20,
                               .arrow_frame = 15,
                               .load_counter = 0};
  VS::Field::manualDisplayState.current_manual = 2;
  VS::Input::LiveControllerState().buttons.repeat =
      static_cast<int>(manual::kButtonDown);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.scroll == 11);
  CHECK(VS::Field::manualDisplayState.scroll_positions[2] == 11);
  CHECK(fixture.screen.help_pages.arrow_frame == 0);
  CHECK(fixture.screen.help_pages.load_counter == 1);
  CHECK(fixture.Linked(manual::kControlsLayer));
  CHECK(fixture.Linked(manual::kPageNumberLayer));
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
}

TEST_CASE("F04163 LiveUpdateHelpPages composes the text from the new line",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(23));
  fixture.screen.help_pages = {.step = manual::kHelpShowPage,
                               .scroll = 10,
                               .line_count = 20,
                               .arrow_frame = 15,
                               .load_counter = 0};
  VS::Field::manualDisplayState.current_manual = 2;
  VS::Input::LiveControllerState().buttons.repeat =
      static_cast<int>(manual::kButtonDown);
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  // Lines 11 to 20: the page text is composed from the new position.
  const auto* layout = VS::Menu::LiveManualText();
  if (!layout) FAIL("Manual layout missing");
  REQUIRE(layout->glyphs.size() == 20);
  CHECK(VS::Render::VariableLayoutCell(layout->glyphs.front()) ==
        VS::Content::VariableFontCell("L"));
  CHECK(layout->glyphs.back().y == 9 * 13);
  VS::Menu::ClearLiveManualText();
}

// #550: an owned screen draws its page content from its own resources.
TEST_CASE("F04163 owned help pages draw their content from the owned page",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(3));
  fixture.screen.help_pages = {.step = manual::kHelpShowPage,
                               .scroll = 0,
                               .line_count = 0,
                               .arrow_frame = 0,
                               .load_counter = manual::kPageContentDelay};
  setRECT(&VS::Render::legacyDrawEnvironments[1].clip, 320, 0, 320, 240);
  const std::uint64_t page_refusals = manual::LivePageRefusalCount();
  const std::uint64_t illustration_refusals =
      manual::LiveIllustrationRefusalCount();
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(manual::LivePageRefusalCount() == page_refusals);
  CHECK(manual::LiveIllustrationRefusalCount() == illustration_refusals);
  CHECK(manual::LiveManualScreenRefusalCount() == refusals);
  CHECK(fixture.Linked(manual::kPageContentSlot));
}

TEST_CASE("F04163 LiveUpdateHelpPages refuses drawing without a frame table",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(3));
  fixture.screen.help_pages.step = manual::kHelpShowPage;
  VS::Render::legacyOrderingTables[0] = nullptr;
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  // Two button icons and five texts.
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 7);
  CHECK(fixture.screen.help_pages.load_counter == 1);
}

TEST_CASE("F04163 LiveUpdateHelpPages leaves the page and releases it",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  HoldPage(fixture.resources, PageOfLines(3));
  fixture.screen.help_pages = {.step = manual::kHelpShowPage,
                               .scroll = 0,
                               .line_count = 0,
                               .arrow_frame = 0,
                               .load_counter = 3};
  VS::Input::LiveControllerState().buttons.pressed = manual::kButtonCircle;
  VS::Menu::LiveTextBox(manual::kPageTextBox)->state = 3;
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpListTopics);
  CHECK(VS::Menu::LiveTextBox(manual::kPageTextBox)->state == 0);
  CHECK(HoldsNoPage(fixture.resources));
  CHECK(fixture.screen.help_pages.load_counter == 3);
}

TEST_CASE("F04163 LiveUpdateHelpPages releases the page when leaving the help",
          "[manual-screen-live]") {
  LiveManualFixture fixture;
  REQUIRE(VS::Render::ReserveLiveTexturePageRange(0x1D, 3, 5) == 0x1D);
  HoldPage(fixture.resources, PageOfLines(3));
  fixture.screen.help_pages.step = manual::kHelpLeaveToMenu;
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        manual::kHelpExitToMenu);
  CHECK(HoldsNoPage(fixture.resources));
  CHECK(VS::Render::LiveTexturePages()[0x1F].state ==
        VS::Render::TexturePageState::kRetiring);
}

// #408: the original waits on a failed help read forever (494.c:322-325).
// Native lists the topics again when the topic's page did not load.
TEST_CASE(
    "F04163 LiveUpdateHelpPages returns to the topics when a help page is "
    "missing",
    "[manual-screen-live]") {
  LiveManualFixture fixture;
  help_art_tests::HelpArtStore store;
  const auto [assets, page] = help_art_tests::TextTopic(kBasicLines);
  store.AddTopic(1, assets, page);
  // The art is converted and the page is not.
  REQUIRE(store.Open());
  SavedVram tiles(832, 256, 192, 240);
  SavedVram cluts(768, 496, 256, 1);
  ChooseFirstTopic(fixture);
  const std::uint64_t refusals = manual::LiveManualScreenRefusalCount();
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  REQUIRE(fixture.screen.help_pages.step == manual::kHelpLoadAssets);
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  REQUIRE(fixture.screen.help_pages.step == manual::kHelpLoadText);
  CHECK(manual::LiveUpdateOwnedHelpPages(fixture.screen, fixture.resources) ==
        0);
  CHECK(fixture.screen.help_pages.step == manual::kHelpListTopics);
  CHECK(HoldsNoPage(fixture.resources));
  // The failed load and the abandoned topic.
  CHECK(manual::LiveManualScreenRefusalCount() == refusals + 2);
}
}  // namespace
