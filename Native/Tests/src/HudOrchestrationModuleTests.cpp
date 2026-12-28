#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudOrchestrationLiveFixture.hpp"
#include "Content/ModuleData.hpp"
#include "State/StateFlags.hpp"

namespace {
namespace b = VS::Battle;
namespace f = hud_orchestration_live_fixture;

template <typename Function>
Function Entry(unsigned address, Function expected) {
  const auto symbols = VS::Content::ModuleSymbols();
  void* const entry =
      VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG", address);
  if (entry == nullptr || entry != reinterpret_cast<void*>(expected)) {
    FAIL("HUD orchestration entry has the wrong native binding or signature");
    return nullptr;
  }
  return reinterpret_cast<Function>(entry);
}

static_assert(
    std::is_same_v<decltype(&b::SetLiveActorMarkersHidden), void (*)(int)>);
static_assert(
    std::is_same_v<decltype(&b::SetLiveActorMarker), void (*)(int, int)>);
static_assert(
    std::is_same_v<decltype(&b::SuppressLiveAshleyStatusLabels), void (*)()>);
static_assert(std::is_same_v<decltype(&b::DrawLiveShortcutHud), void (*)()>);
static_assert(std::is_same_v<decltype(&b::DrawLiveBattleHud), void (*)()>);
static_assert(std::is_same_v<decltype(&b::DrawLivePuzzleTimer),
                             void (*)(const VS::State::SceneTimer*)>);
}  // namespace

TEST_CASE("F00729 production module preserves the complete visibility command",
          "[hud-orchestration-module][F00729]") {
  const auto hide = Entry(0x80095B70, &b::SetLiveActorMarkersHidden);
  if (hide == nullptr) return;
  f::SavedValue<VS::Battle::actorMarkersHidden> saved;
  hide(0x12348001);
  CHECK(VS::Battle::actorMarkersHidden == -32767);
}

TEST_CASE("F00730 production module keeps marker command priority",
          "[hud-orchestration-module][F00730]") {
  const auto set = Entry(0x80095B7C, &b::SetLiveActorMarker);
  if (set == nullptr) return;
  f::SavedArray<VS::Battle::actorMarkers> saved;
  VS::Battle::actorMarkers[15] = 7;
  set(15, 0xC0);
  CHECK(static_cast<std::uint8_t>(VS::Battle::actorMarkers[15]) == 0x87);
}

TEST_CASE("F00743 production module suppression is independently owned",
          "[hud-orchestration-module][F00743]") {
  const auto suppress = Entry(0x8009722C, &b::SuppressLiveAshleyStatusLabels);
  if (suppress == nullptr) return;
  f::SavedValue<VS::Battle::ashleyStatusLabelsSuppressed> saved;
  VS::Battle::ashleyStatusLabelsSuppressed = -1;
  suppress();
  CHECK(VS::Battle::ashleyStatusLabelsSuppressed == 1);
}

TEST_CASE("F01361 production module consumes the final shortcut request",
          "[hud-orchestration-module][F01361]") {
  const auto draw = Entry(0x800C9FE8, &b::DrawLiveShortcutHud);
  if (draw == nullptr) return;
  f::LiveState fixture;
  VS::Battle::shortcutHudRequested = static_cast<char>(255);
  VS::Battle::shortcutHudAnimationStep = 11;
  fixture.frame.Disconnect();
  draw();
  CHECK(VS::Battle::shortcutHudAnimationStep == 10);
  CHECK(VS::Battle::shortcutHudRequested == 0);
}

TEST_CASE("F01362 production module preserves the fully hidden no-draw gate",
          "[hud-orchestration-module][F01362]") {
  const auto draw = Entry(0x800CA2DC, &b::DrawLiveBattleHud);
  if (draw == nullptr) return;
  f::LiveState fixture;
  VS::Battle::hudHidden = 2;
  VS::Battle::hudSlideOffset = 0x200000;
  fixture.frame.Disconnect();
  draw();
  CHECK(fixture.frame.UsedWords() == 0);
}

TEST_CASE("F01384 production module receives the authoritative typed timer",
          "[hud-orchestration-module][F01384]") {
  const auto draw = Entry(0x800CB56C, &b::DrawLivePuzzleTimer);
  if (draw == nullptr) return;
  f::LiveState fixture;
  VS::State::SceneTimer timer{};
  timer.time.minutes = 12;
  timer.time.seconds = 34;
  VS::State::stateFlags.puzzle_timer_hundredths = 56;
  draw(&timer);
  CHECK(VS::Render::FieldDrawCount() == 8);
  CHECK(fixture.frame.UsedWords() == 0);
  CHECK(VS::Battle::puzzleTimerText[0] == '1');
  CHECK(VS::Battle::puzzleTimerText[7] == '6');
}
