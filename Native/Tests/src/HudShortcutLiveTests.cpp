#include <algorithm>
#include <cstdint>
#include <iterator>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingLive.hpp"
#include "Battle/HudShortcutLiveFixture.hpp"
#include "Content/LearningCatalog.hpp"

namespace {
namespace b = VS::Battle;
namespace f = hud_rendering_fixture;

void UnlockBreakArt(int category) {
  const auto runtime_index = b::LiveActionRuntimeIndex(
      VS::Content::BreakArtActionIdentity(category, 1));
  REQUIRE(runtime_index.has_value());
  b::SetLiveActionUnlocked(*runtime_index, true);
}
}  // namespace

TEST_CASE("F01358 Live permits unused null spell rows but hides their classes",
          "[hud-rendering-live][F01358]") {
  f::LiveShortcut state;
  CHECK(b::LiveShortcutIconBrightness(0) == 0);
  state.stats.current_mp = 0;
  CHECK(b::LiveShortcutIconBrightness(4) == 0x180);
  CHECK(VS::Battle::spellClassSpellIds[1] == nullptr);
  CHECK(VS::Battle::spellClassCounts[1] == 0);
}

TEST_CASE(
    "F01358 Live accepts an aliased last spell and leaves later rows unused",
    "[hud-rendering-live][F01358]") {
  f::LiveShortcut state;
  auto* last = std::end(VS::Menu::Magic::warlockSpellIds) - 1;
  *last = 255;
  f::LiveShortcut::SpellClass(1, last, 2);
  VS::Battle::SetLiveActionUnlocked(255, true);
  CHECK(b::LiveShortcutIconBrightness(0) == 0x180);
  state.stats.current_mp = 0;
  CHECK(b::LiveShortcutIconBrightness(0) == 0x140);
  CHECK(VS::Battle::spellClassSpellIds[0] == nullptr);
  CHECK(VS::Battle::spellClassCounts[1] == 2);
}

TEST_CASE(
    "F01358 Live distinguishes chain and defense and ignores padding entries",
    "[hud-rendering-live][F01358]") {
  f::LiveShortcut state;
  std::ranges::fill(VS::Battle::chainAbilityActionIds, char{100});
  std::ranges::fill(VS::Battle::defenseAbilityActionIds, char{101});
  VS::Battle::SetLiveActionUnlocked(202, true);
  VS::Battle::chainAbilityActionIds[14] = static_cast<char>(202);
  VS::Battle::defenseAbilityActionIds[13] = static_cast<char>(202);
  state.stats.current_mp = 0;
  CHECK(b::LiveShortcutIconBrightness(6) == 0);
  CHECK(b::LiveShortcutIconBrightness(5) == 0x180);
  VS::Battle::chainAbilityActionIds[13] = static_cast<char>(202);
  CHECK(b::LiveShortcutIconBrightness(6) == 0x180);
  CHECK(VS::Battle::chainAbilityActionIds[14] == static_cast<char>(202));
}

TEST_CASE("F01358 Live resamples the current weapon class on repeated queries",
          "[hud-rendering-live][F01358]") {
  f::LiveShortcut state;
  UnlockBreakArt(1);
  state.stats.current_hp = 0;
  CHECK(b::LiveShortcutIconBrightness(7) == 0x140);
  state.actor.equipped_weapon_category = 2;
  state.stats.current_hp = 1;
  CHECK(b::LiveShortcutIconBrightness(7) == 0);
  UnlockBreakArt(2);
  CHECK(b::LiveShortcutIconBrightness(7) == 0x180);
}

TEST_CASE(
    "F01358 Live defaults still sample restrictions but not unused unlocks",
    "[hud-rendering-live][F01358]") {
  f::LiveShortcut state;
  VS::Battle::spellClassCounts[0] = 255;
  state.stats.current_hp = 0;
  CHECK(b::LiveShortcutIconBrightness(-1) == 0x180);
  CHECK(b::LiveShortcutIconBrightness(8) == 0x180);
  CHECK(VS::Battle::spellClassSpellIds[0] == nullptr);
  CHECK(VS::Battle::spellClassCounts[0] == 255);
}
