#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Hud.hpp"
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
#include "Menu/TextBoxUpdate.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Menu/TextBoxUpdateLiveRestore.hpp"
#include "State/Timers.hpp"

using VS::Legacy::GpuHandle;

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
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kSceneEntry;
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
  const auto active = ordering.Active();
  REQUIRE(active.size() == menu::kTextBoxOrderingTags);
  CHECK(active.data() ==
        ordering.Tables().subspan(next * menu::kTextBoxOrderingTags).data());
  CHECK(active.back() == kTerminator);
}
}  // namespace

TEST_CASE(
    "F01392 Live submits the original scene slot and rotates three buffers",
    "[text-box-update-live][F01392]") {
  const auto buffer = static_cast<std::uint8_t>(GENERATE(0, 1, 2));
  LiveUpdateFixture fixture(buffer);
  const auto submitted = menu::SessionTextBoxOrdering().Active();
  REQUIRE(submitted.size() == menu::kTextBoxOrderingTags);
  const auto next = static_cast<std::uint8_t>((buffer + 1) % 3);
  auto expected_random = kRandomSeed;
  VS::Core::Random::NextInterfaceRandomBits(expected_random, 0);
  menu::UpdateLiveTextBoxes();
  CHECK(menu::textBoxes[0].state == 3);
  CHECK(menu::textBoxes[0].frame_x == 40);
  CHECK(fixture.ordering[kTextEntry] == GpuHandle(submitted.data()));
  CHECK(submitted.back() == kTerminator);
  CheckRotatedTo(next);
  CHECK(VS::Core::interfaceRandomState == expected_random);
}

TEST_CASE(
    "F01392 Live refuses invalid ordering bindings without updating boxes",
    "[text-box-update-live][F01392]") {
  LiveUpdateFixture fixture;
  if (GENERATE(false, true)) {
    VS::Render::FrameScratchpad().ordering_table = nullptr;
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

TEST_CASE("Text-box ordering refuses a fourth buffer and keeps the bound one",
          "[text-box-update-live][F01392]") {
  constexpr std::uint32_t kMarker = 0x123456;
  LiveUpdateFixture fixture(1);
  auto& ordering = menu::SessionTextBoxOrdering();
  const auto bound = ordering.Active();
  REQUIRE_FALSE(bound.empty());
  bound.front() = kMarker;
  CHECK_FALSE(ordering.Begin(menu::kTextBoxOrderingBufferCount));
  CHECK(ordering.Buffer() == 1);
  CHECK(ordering.Active().data() == bound.data());
  CHECK(bound.front() == kMarker);
}

TEST_CASE("Original text-box update module entry advances the production frame",
          "[scene-notification-integration][text-box-update-live][F01392]") {
  LiveUpdateFixture fixture;
  auto* const submitted = menu::SessionTextBoxOrdering().Active().data();
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "BATTLE/BATTLE.PRG", 0x800CB83C);
  REQUIRE(resolved == reinterpret_cast<void*>(&menu::UpdateLiveTextBoxes));
  reinterpret_cast<decltype(&menu::UpdateLiveTextBoxes)>(resolved)();
  CHECK(menu::textBoxes[0].state == 3);
  CHECK(menu::SessionTextBoxOrdering().Buffer() == 1);
  CHECK(fixture.ordering[kTextEntry] == GpuHandle(submitted));
}

namespace {
template <typename Fixture>
void CheckContainerFrameAfterRotation() {
  LiveUpdateFixture prior(2);
  auto* const prior_ordering = menu::SessionTextBoxOrdering().Active().data();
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
  CHECK(menu::SessionTextBoxOrdering().Active().data() == prior_ordering);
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
