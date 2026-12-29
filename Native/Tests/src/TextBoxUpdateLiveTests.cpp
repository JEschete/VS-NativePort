#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Hud.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Random.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Menu/ContainerMenuDialogsLiveFixture.hpp"
#include "Menu/ContainerPendingRowsLiveFixture.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/TextBoxUpdate.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Menu/TextBoxUpdateLiveRestore.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/NativeTextLayout.hpp"
#include "State/Timers.hpp"

namespace {
namespace menu = VS::Menu;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
constexpr std::size_t kFrameEntries = 32;
constexpr std::size_t kSceneEntry = 18;
constexpr std::size_t kTextEntry = 12;
constexpr std::uint32_t kTerminator = 0xFFFFFF;
constexpr std::uint32_t kRandomSeed = 0x12345678;

struct LiveUpdateFixture {
  ArrayRestore<menu::TextBoxState, menu::kTextBoxCount> saved_boxes{
      menu::textBoxes};
  ValueRestore<decltype(VS::Render::FrameScratchpad())> saved_frame{
      VS::Render::FrameScratchpad()};
  ValueRestore<void*> saved_ordering{VS::Render::legacyOrderingTables[0]};
  ValueRestore<int> saved_framebuffer{VS::Render::frameBuf};
  text_box_tests::LiveUpdateRestore saved_update;
  std::array<std::uint32_t, kFrameEntries> ordering{};

  explicit LiveUpdateFixture(std::uint8_t buffer = 0) {
    std::ranges::fill(menu::textBoxes, menu::TextBoxState{});
    std::ranges::fill(ordering, kTerminator);
    REQUIRE(menu::SessionTextBoxOrdering().Begin(buffer));
    VS::Render::frameBuf = 0;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::packetScratch.ordering_table = ordering.data() + kSceneEntry;
    VS::State::tickSpeed = 2;
    VS::Battle::lowerScreenUiState = 0;
    VS::Core::interfaceRandomState = kRandomSeed;
    VS::Effects::screenEffectOverlay = nullptr;
    VS::Effects::screenEffectDefaults = {};
    auto& box = menu::textBoxes[0];
    box.flags.kind = static_cast<unsigned>(menu::TextBoxKind::kHidden);
    box.flags.open_style = 2;
    box.state = 2;
    box.open_duration = 4;
    box.x = 40;
    box.y = 60;
  }
};

void CheckRotatedTo(std::uint8_t next) {
  auto& ordering = menu::SessionTextBoxOrdering();
  CHECK(ordering.Buffer() == next);
  CHECK(ordering.Bound());
  CHECK(ordering.Box(0).frame.empty());
  CHECK(ordering.Box(0).backdrop.empty());
  CHECK(ordering.Box(0).glyphs.empty());
}
}  // namespace

TEST_CASE(
    "F01392 Live submits the original scene slot and rotates three buffers",
    "[text-box-update-live][F01392]") {
  const auto buffer = static_cast<std::uint8_t>(GENERATE(0, 1, 2));
  LiveUpdateFixture fixture(buffer);
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  auto& box = menu::SessionTextBoxOrdering().Box(0);
  box.frame.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 0x4080C0));
  const auto expected = box.frame.front();
  const auto next = static_cast<std::uint8_t>((buffer + 1) % 3);
  auto expected_random = kRandomSeed;
  VS::Core::Random::NextInterfaceRandomBits(expected_random, 0);
  menu::UpdateLiveTextBoxes();
  CHECK(menu::textBoxes[0].state == 3);
  CHECK(menu::textBoxes[0].frame_x == 40);
  CHECK(fixture.ordering[kTextEntry] == kTerminator);
  CHECK(render_tests::ListedItemAt(0) ==
        render_tests::ListedItem{expected, kTextEntry});
  CheckRotatedTo(next);
  CHECK(VS::Core::interfaceRandomState == expected_random);
}

TEST_CASE(
    "F01392 Live refuses invalid ordering bindings without updating boxes",
    "[text-box-update-live][F01392]") {
  LiveUpdateFixture fixture;
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  if (GENERATE(false, true)) {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
  } else {
    menu::SessionTextBoxOrdering() = {};
  }
  const auto box = menu::ReadLiveTextBox(0);
  const auto ordering = fixture.ordering;
  menu::UpdateLiveTextBoxes();
  CHECK(menu::ReadLiveTextBox(0) == box);
  CHECK(fixture.ordering == ordering);
  CHECK(VS::Core::interfaceRandomState == kRandomSeed);
}

TEST_CASE(
    "Dismissing a native page advances the box without fading released text",
    "[text-box-update-live][text-transition]") {
  LiveUpdateFixture fixture;
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  menu::InitLiveTextBox(0, 0, 60, 224, 16, 1, 60, 224);
  menu::StartLivePageText({}, menu::PageTextSource::kMapRoom);
  REQUIRE(menu::LivePageText() != nullptr);
  REQUIRE(menu::DismissLiveTextBox(0) == -1);
  CHECK(menu::LivePageText() == nullptr);
  const auto refused = VS::Render::RefusedLiveTextCount();
  menu::UpdateLiveTextBoxes();
  CHECK(menu::textBoxes[0].state == -2);
  CHECK(VS::Render::RefusedLiveTextCount() == refused);
  CHECK(render_tests::ListedItems().empty());
}

TEST_CASE("Text-box ordering refuses a fourth buffer and keeps the bound one",
          "[text-box-update-live][F01392]") {
  constexpr std::uint32_t kMarker = 0x123456;
  LiveUpdateFixture fixture(1);
  auto& ordering = menu::SessionTextBoxOrdering();
  const auto marker = VS::Render::SolidRectangle({0, 0, 1, 1}, kMarker);
  ordering.Box(0).glyphs.push_back(marker);
  CHECK_FALSE(ordering.Begin(menu::kTextBoxOrderingBufferCount));
  CHECK(ordering.Buffer() == 1);
  REQUIRE(ordering.Box(0).glyphs.size() == 1);
  CHECK(ordering.Box(0).glyphs.front() == marker);
}

TEST_CASE("Text boxes preserve independent backdrop frame and glyph order",
          "[text-box-update-live][F01392]") {
  LiveUpdateFixture fixture;
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  auto& ordering = menu::SessionTextBoxOrdering();
  auto& first = ordering.Box(0);
  auto& last = ordering.Box(7);
  first.backdrop.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 1));
  first.frame.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 2));
  first.glyphs.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 3));
  first.glyphs.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 4));
  last.backdrop.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 5));
  last.glyphs.push_back(VS::Render::SolidRectangle({0, 0, 8, 8}, 6));
  menu::UpdateLiveTextBoxes();
  const auto draws = render_tests::ListedItems();
  constexpr std::array<int, 6> kSubmission{6, 5, 3, 4, 2, 1};
  REQUIRE(draws.size() == kSubmission.size());
  for (std::size_t i = 0; i < draws.size(); ++i) {
    CHECK(draws.at(i).slot == kTextEntry);
    CHECK(draws.at(i).polygon.corners.front().red == kSubmission.at(i));
  }
  CHECK(first.glyphs.empty());
  CHECK(last.backdrop.empty());
}

TEST_CASE("Original text-box update module entry advances the production frame",
          "[scene-notification-integration][text-box-update-live][F01392]") {
  LiveUpdateFixture fixture;
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  menu::SessionTextBoxOrdering().Box(1).backdrop.push_back(
      VS::Render::SolidRectangle({0, 0, 8, 8}, 0));
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "BATTLE/BATTLE.PRG", 0x800CB83C);
  REQUIRE(resolved == reinterpret_cast<void*>(&menu::UpdateLiveTextBoxes));
  reinterpret_cast<decltype(&menu::UpdateLiveTextBoxes)>(resolved)();
  CHECK(menu::textBoxes[0].state == 3);
  CHECK(menu::SessionTextBoxOrdering().Buffer() == 1);
  CHECK(render_tests::ListedItemAt(0).slot == kTextEntry);
  CHECK(fixture.ordering[kTextEntry] == kTerminator);
}

namespace {
template <typename Fixture>
void CheckContainerFrameAfterRotation() {
  LiveUpdateFixture prior(2);
  const auto marker = VS::Render::SolidRectangle({1, 2, 3, 4}, 0);
  menu::SessionTextBoxOrdering().Box(7).glyphs.push_back(marker);
  {
    Fixture fixture;
    auto& box = menu::textBoxes[0];
    box = {};
    box.flags.kind = static_cast<unsigned>(menu::TextBoxKind::kHidden);
    box.state = 1;
    box.open_duration = 4;
    menu::UpdateLiveTextBoxes();
    CHECK(box.state == 2);
  }
  CHECK(menu::SessionTextBoxOrdering().Buffer() == 2);
  const auto& glyphs = menu::SessionTextBoxOrdering().Box(7).glyphs;
  REQUIRE(glyphs.size() == 1);
  CHECK(glyphs.front() == marker);
}
}  // namespace

TEST_CASE("Container fixtures preserve text progression across buffer rotation",
          "[text-box-update-live][text-box-update-fixtures][F01392]") {
  if (GENERATE(false, true)) {
    CheckContainerFrameAfterRotation<
        container_pending_rows_live_tests::PendingRowsLiveFixture>();
  } else {
    CheckContainerFrameAfterRotation<
        container_dialog_live_tests::DialogLiveFixture>();
  }
}
