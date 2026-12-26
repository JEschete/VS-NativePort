#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hit.hpp"
#include "Battle/HitCalculationsLive.hpp"
#include "Battle/StatFactors.hpp"
#include "Battle/StatFactorsLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"

using VS::Battle::ActionState;

namespace {
namespace battle = VS::Battle;
struct World final : battle::StatFactorWorld {
  std::optional<std::uint16_t> queue = 1;
  std::array<std::optional<std::uint8_t>, 2> factors{3, 31};
  std::optional<battle::StatFactorHit> previous;
  std::optional<battle::StatFactorVital> hp;
  std::optional<battle::StatFactorVital> mp;
  std::optional<battle::StatValue> target = -101;
  std::optional<std::uint16_t> pp = 65535;
  std::optional<std::uint8_t> type = 1;
  std::optional<std::uint8_t> effect = 1;
  std::optional<battle::StatFactorHit> primary;
  std::optional<battle::StatFactorVital> target_hp;
  std::optional<battle::StatFactorVital> target_mp;
  std::optional<std::uint16_t> shield_pp = 65535;
  std::optional<std::uint8_t> cost = 255;
  std::vector<int> reads;
  World() {
    previous.emplace(-101, 50);
    primary.emplace(50, -101);
    hp.emplace(201, 100);
    mp.emplace(301, 200);
    target_hp.emplace(201, 100);
    target_mp.emplace(302, 200);
  }
  std::optional<std::uint16_t> QueueIndex() override {
    reads.push_back(0);
    return queue;
  }
  std::optional<std::uint8_t> Factor(int hit) override {
    reads.push_back(1);
    return hit >= 0 && hit < 2 ? factors.at(hit) : std::nullopt;
  }
  std::optional<battle::StatFactorHit> PreviousTarget() override {
    reads.push_back(2);
    return previous;
  }
  std::optional<battle::StatFactorVital> SourceVital(
      battle::StatFactorResource resource) override {
    reads.push_back(3);
    return resource == battle::StatFactorResource::kHp ? hp : mp;
  }
  std::optional<battle::StatValue> TargetHp() override {
    reads.push_back(4);
    return target;
  }
  std::optional<std::uint16_t> WeaponPp() override {
    reads.push_back(5);
    return pp;
  }
  std::optional<std::uint8_t> SelectedActionType() override {
    reads.push_back(6);
    return type;
  }
  std::optional<std::uint8_t> PrimaryHpEffect() override {
    reads.push_back(7);
    return effect;
  }
  std::optional<battle::StatFactorHit> PrimaryHit() override {
    reads.push_back(8);
    return primary;
  }
  std::optional<battle::StatFactorVital> TargetVital(
      battle::StatFactorResource resource) override {
    reads.push_back(9);
    return resource == battle::StatFactorResource::kHp ? target_hp : target_mp;
  }
  std::optional<std::uint16_t> ShieldPp() override {
    reads.push_back(10);
    return shield_pp;
  }
  std::optional<std::uint8_t> SelectedActionCost() override {
    reads.push_back(11);
    return cost;
  }
};
struct LiveFixture {
  decltype(VS::Battle::actors) actors_saved = VS::Battle::actors;
  decltype(VS::Battle::statCalculators) callbacks_saved =
      VS::Battle::statCalculators;
  ActionState* saved_state = VS::Battle::actionState;
  std::unique_ptr<ActionState> state = std::make_unique<ActionState>();
  VS::test_support::BattleCatalogRoot catalogs;
  VS::Content::ActionRule action;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  VS::Battle::HitResult source{};
  VS::Battle::HitResult target{};
  LiveFixture() {
    std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
              nullptr);
    VS::Battle::actionState = state.get();
    VS::Battle::actors[40] = &actor;
    actor.stats = &stats;
    source.target.target_actor = 40;
    target.target.target_actor = 40;
    stats.actor_id = 255;
    state->queue_index = 0xABCD0001;
    state->selection.action_id = 255;
    state->selection.primary_target.hp_effect = 1;
    state->selection.primary_target.target.hp = -101;
    state->selection.primary_target.target.mp = 50;
    state->selection.targets[0].target.hp = -101;
    state->selection.targets[0].target.mp = 50;
    VS::test_support::AuthorHit(action, 0).stat_factor = 3;
    VS::test_support::AuthorHit(action, 1).stat_factor = 31;
    catalogs.Action(255).kind = 1;
    catalogs.Publish();
  }
  ~LiveFixture() {
    std::copy(actors_saved.begin(), actors_saved.end(),
              VS::Battle::actors.begin());
    std::copy(callbacks_saved.begin(), callbacks_saved.end(),
              VS::Battle::statCalculators.begin());
    VS::Battle::actionState = saved_state;
  }
};
void CheckPrevious() {
  World world;
  CHECK(battle::ScalePreviousTargetHit(0, world) == -15);
  CHECK(battle::ScalePreviousTargetHit(1, world) == -158);
  world.previous.emplace(-32768, -32768);
  CHECK(battle::ScalePreviousTargetHit(1, world) == -203161);
  world.previous.emplace(32767, 32767);
  CHECK(battle::ScalePreviousTargetHit(1, world) == 203155);
  world.factors.at(0) = 0;
  const auto queue = GENERATE(0, 1, 32768, 65535);
  world.queue = static_cast<std::uint16_t>(queue);
  CHECK(battle::ScalePreviousTargetHit(0, world) == queue - 1);
}
void CheckPreviousRefusals() {
  World world;
  world.factors.at(0) = 0;
  world.previous.reset();
  CHECK_FALSE(battle::ScalePreviousTargetHit(0, world));
  world.previous.emplace();
  world.queue.reset();
  CHECK_FALSE(battle::ScalePreviousTargetHit(0, world));
  CHECK_FALSE(battle::ScalePreviousTargetHit(-1, world));
  CHECK_FALSE(battle::ScalePreviousTargetHit(2, world));
  world.factors.at(1).reset();
  CHECK_FALSE(battle::ScalePreviousTargetHit(1, world));
}
void CheckAlias(std::uint32_t address) {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  const auto symbols = VS::Content::ModuleSymbols();
  const auto entry =
      std::ranges::find(symbols, address, &VS::Content::ModuleSymbol::address);
  REQUIRE(entry != symbols.end());
  CHECK(entry->target ==
        reinterpret_cast<void*>(&battle::LiveScalePreviousTargetHit));
  fixture.state->selection.target_count = 0;
  fixture.state->selection.action_id = 65535;
  const auto hit = GENERATE(0, 1);
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScalePreviousTargetHit(&fixture.action, nullptr, nullptr,
                                           hit, -1, resolution) ==
        (hit == 0 ? -15 : -158));
  CHECK(fixture.state->queue_index == 0xABCD0001);
  CHECK(fixture.state->selection.targets[0].target.hp == -101);
}
using Calculator = decltype(&battle::ScaleSourceMissingHp);
void CheckMissing(Calculator calculator, battle::StatFactorResource resource) {
  World world;
  auto& vital =
      resource == battle::StatFactorResource::kHp ? world.hp : world.mp;
  CHECK(calculator(0, world) == -30);
  CHECK(calculator(1, world) == -313);
  vital.emplace(-32768, 32767);
  CHECK(calculator(1, world) == 203158);
  vital.emplace(32767, -32768);
  CHECK(calculator(1, world) == -203158);
  world.factors.at(0) = 0;
  world.queue = 0;
  CHECK(calculator(0, world) == -1);
  vital.reset();
  CHECK_FALSE(calculator(0, world));
}
void CheckMissingRefusals(Calculator calculator) {
  World world;
  CHECK_FALSE(calculator(-1, world));
  CHECK_FALSE(calculator(2, world));
  world.factors.at(0).reset();
  CHECK_FALSE(calculator(0, world));
  world.queue.reset();
  CHECK_FALSE(calculator(1, world));
  world.queue = 1;
  world.type.reset();
  world.effect.reset();
  world.primary.reset();
  CHECK(calculator(1, world) == -313);
}
}  // namespace

TEST_CASE("F00412 previous hit signed scaling", "[stat-factors][F00412]") {
  CheckPrevious();
}
TEST_CASE("F00414 previous hit signed scaling", "[stat-factors][F00414]") {
  CheckPrevious();
}
TEST_CASE("F00426 previous hit signed scaling", "[stat-factors][F00426]") {
  CheckPrevious();
}
TEST_CASE("F00412 required reads survive zero factor",
          "[stat-factors][F00412]") {
  CheckPreviousRefusals();
}
TEST_CASE("F00414 required reads survive zero factor",
          "[stat-factors][F00414]") {
  CheckPreviousRefusals();
}
TEST_CASE("F00426 required reads survive zero factor",
          "[stat-factors][F00426]") {
  CheckPreviousRefusals();
}
TEST_CASE("F00412 original address binds shared kernel",
          "[stat-factors][F00412]") {
  CheckAlias(0x80082144);
}
TEST_CASE("F00414 original address binds shared kernel",
          "[stat-factors][F00414]") {
  CheckAlias(0x80082234);
}
TEST_CASE("F00426 original address binds shared kernel",
          "[stat-factors][F00426]") {
  CheckAlias(0x80083524);
}
TEST_CASE("Missing source HP preserves overfull and signed extrema",
          "[stat-factors][F00413]") {
  CheckMissing(battle::ScaleSourceMissingHp, battle::StatFactorResource::kHp);
}
TEST_CASE("Missing source MP preserves overfull and signed extrema",
          "[stat-factors][F00419]") {
  CheckMissing(battle::ScaleSourceMissingMp, battle::StatFactorResource::kMp);
}
TEST_CASE("Missing HP refuses required inputs but not selected action",
          "[stat-factors][F00413]") {
  CheckMissingRefusals(battle::ScaleSourceMissingHp);
}
TEST_CASE("Missing MP refuses required inputs but not selected action",
          "[stat-factors][F00419]") {
  CheckMissingRefusals(battle::ScaleSourceMissingMp);
}
TEST_CASE("Target HP uses percentage signed truncation and 32-bit queue offset",
          "[stat-factors][F00415]") {
  World world;
  CHECK(battle::ScaleTargetCurrentHp(0, world) == -3);
  CHECK(battle::ScaleTargetCurrentHp(1, world) == -31);
  world.target = -32768;
  CHECK(battle::ScaleTargetCurrentHp(1, world) == -10158);
  world.target = 32767;
  world.queue = 65535;
  CHECK(battle::ScaleTargetCurrentHp(1, world) == 75691);
  world.factors.at(0) = 0;
  CHECK(battle::ScaleTargetCurrentHp(0, world) == 65534);
  world.target.reset();
  CHECK_FALSE(battle::ScaleTargetCurrentHp(0, world));
}
TEST_CASE("Target HP refuses only its used inputs", "[stat-factors][F00415]") {
  World world;
  CHECK_FALSE(battle::ScaleTargetCurrentHp(-1, world));
  CHECK_FALSE(battle::ScaleTargetCurrentHp(2, world));
  world.queue.reset();
  CHECK_FALSE(battle::ScaleTargetCurrentHp(0, world));
  world.queue = 1;
  world.type.reset();
  world.hp.reset();
  world.mp.reset();
  CHECK(battle::ScaleTargetCurrentHp(0, world) == -3);
}
TEST_CASE("Weapon PP keeps unsigned value and only queue offset",
          "[stat-factors][F00416]") {
  World world;
  CHECK(battle::WeaponPpWithChainOffset(world) == 65535);
  world.queue = 0;
  CHECK(battle::WeaponPpWithChainOffset(world) == 65534);
  world.queue = 32768;
  CHECK(battle::WeaponPpWithChainOffset(world) == 98302);
  world.queue = 65535;
  CHECK(battle::WeaponPpWithChainOffset(world) == 131069);
  CHECK(world.reads == std::vector<int>{5, 0, 5, 0, 5, 0, 5, 0});
}
TEST_CASE("Weapon PP refuses missing stats value and state only",
          "[stat-factors][F00416]") {
  World world;
  world.pp.reset();
  CHECK_FALSE(battle::WeaponPpWithChainOffset(world));
  world.pp = 0;
  world.queue.reset();
  CHECK_FALSE(battle::WeaponPpWithChainOffset(world));
}
TEST_CASE("Incoming spell gates every action type and HP effect lazily",
          "[stat-factors][F00417]") {
  World world;
  const auto type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const auto effect = GENERATE(0, 1, 2, 3);
  world.type = static_cast<std::uint8_t>(type);
  world.effect = static_cast<std::uint8_t>(effect);
  world.queue.reset();
  const bool active = type == 1 && (effect == 1 || effect == 3);
  CHECK(battle::ScaleIncomingSpellDamage(active ? 1 : -1, world) ==
        (active ? -158 : 0));
  const std::vector<int> expected =
      type != 1
          ? std::vector<int>{6}
          : (active ? std::vector<int>{6, 7, 8, 1} : std::vector<int>{6, 7});
  CHECK(world.reads == expected);
}
TEST_CASE("Incoming spell keeps a widened signed sum through division",
          "[stat-factors][F00417]") {
  World world;
  CHECK(battle::ScaleIncomingSpellDamage(0, world) == -15);
  world.primary.emplace(-32768, -32768);
  CHECK(battle::ScaleIncomingSpellDamage(1, world) == -203161);
  world.primary.emplace(32767, 32767);
  CHECK(battle::ScaleIncomingSpellDamage(1, world) == 203155);
  world.factors.at(0) = 0;
  CHECK(battle::ScaleIncomingSpellDamage(0, world) == 0);
  world.primary.reset();
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(0, world));
}
TEST_CASE("Incoming spell refuses only values past reached gates",
          "[stat-factors][F00417]") {
  World world;
  world.type.reset();
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(0, world));
  world.type = 1;
  world.effect.reset();
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(0, world));
  world.effect = 3;
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(-1, world));
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(2, world));
  world.factors.at(0).reset();
  CHECK_FALSE(battle::ScaleIncomingSpellDamage(0, world));
  world.type = 7;
  CHECK(battle::ScaleIncomingSpellDamage(-1, world) == 0);
}
TEST_CASE("Live missing HP uses hit slot not stats identity",
          "[stat-factors][F00413]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.current_hp = 201;
  fixture.stats.max_hp = 100;
  fixture.state->selection.action_id = 65535;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleSourceMissingHp(&fixture.action, &fixture.source,
                                         nullptr, 0, -1, resolution) == -30);
  CHECK(battle::LiveScaleSourceMissingHp(&fixture.action, &fixture.source,
                                         nullptr, 1, 0, resolution) == -313);
}
TEST_CASE("Live missing MP uses independent signed MP fields",
          "[stat-factors][F00419]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.current_mp = 301;
  fixture.stats.max_mp = 200;
  fixture.state->selection.action_id = 65535;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleSourceMissingMp(&fixture.action, &fixture.source,
                                         nullptr, 0, -1, resolution) == -30);
  CHECK(battle::LiveScaleSourceMissingMp(&fixture.action, &fixture.source,
                                         nullptr, 1, 0, resolution) == -313);
}
TEST_CASE("Live target HP needs no source or selected definition",
          "[stat-factors][F00415]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.current_hp = -101;
  fixture.state->selection.action_id = 65535;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleTargetCurrentHp(
            &fixture.action, nullptr, &fixture.target, 0, 0, resolution) == -3);
  CHECK(battle::LiveScaleTargetCurrentHp(&fixture.action, nullptr,
                                         &fixture.target, 1, -1,
                                         resolution) == -31);
}
TEST_CASE("Live weapon PP ignores equipment presence action and hit index",
          "[stat-factors][F00416]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.weapon.current_pp = 65535;
  fixture.state->selection.action_id = 65535;
  const auto index = GENERATE(-1, 0, 1, 2);
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveWeaponPpWithChainOffset(nullptr, &fixture.source, nullptr,
                                            index, -1, resolution) == 65535);
  fixture.state->queue_index = 0xFFFF0000;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveWeaponPpWithChainOffset(nullptr, &fixture.source, nullptr,
                                            index, 0, resolution) == 65534);
}
TEST_CASE("Live spell selected and input actions are independent owners",
          "[stat-factors][F00417]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.action.kind = 7;
  fixture.state->queue_index = 0xFFFFFFFF;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleIncomingSpellDamage(&fixture.action, nullptr, nullptr,
                                             0, -1, resolution) == -15);
  CHECK(battle::LiveScaleIncomingSpellDamage(&fixture.action, nullptr, nullptr,
                                             1, 0, resolution) == -158);
  fixture.catalogs.Action(255).kind = 7;
  fixture.catalogs.Publish();
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleIncomingSpellDamage(nullptr, nullptr, nullptr, -1, -1,
                                             resolution) == 0);
  fixture.catalogs.Action(255).kind = 1;
  fixture.catalogs.Publish();
  fixture.state->selection.primary_target.hp_effect = 2;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleIncomingSpellDamage(nullptr, nullptr, nullptr, 2, -1,
                                             resolution) == 0);
}
namespace {
void RelocateStatTable() {
  const VS::Content::DataStore::ScopedOverride restore;
  const std::filesystem::path root = "Native\\data";
  if (!std::filesystem::exists(root / VS::Content::DataStore::ManifestName)) {
    SKIP("Extracted Native/data is unavailable");
  }
  REQUIRE(VS::Content::DataStore::OpenShared(root));
  auto& store = *VS::Content::DataStore::Get();
  const auto* module = store.Find("BATTLE/BATTLE.PRG");
  REQUIRE(module != nullptr);
  const auto image = store.ReadAll(*module);
  REQUIRE(image.has_value());
  const auto tables = VS::Content::ModulePointerTables();
  const auto table = std::ranges::find(
      tables, reinterpret_cast<void**>(VS::Battle::statCalculators.data()),
      &VS::Content::ModulePointerTable::target);
  REQUIRE(table != tables.end());
  REQUIRE(VS::Content::RelocateModulePointerTable(
      *table, image.value(), VS::Content::ModuleSymbols()));
}
}  // namespace
TEST_CASE("Original SHORT table relocates and dispatches all eight factors",
          "[stat-factors][battle][action][typed]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  RelocateStatTable();
  const auto selector = GENERATE(4, 5, 7, 6, 8, 9, 11, 18);
  VS::test_support::AuthorHit(fixture.action, 1).stat_calculator = selector;
  fixture.stats.current_hp = 201;
  fixture.stats.max_hp = 100;
  fixture.stats.current_mp = 301;
  fixture.stats.max_mp = 200;
  fixture.stats.weapon.current_pp = 65535;
  constexpr std::array<int, 19> kExpected{0,  0,     0,    0, -158, -313, -158,
                                          62, 65535, -158, 0, -313, 0,    0,
                                          0,  0,     0,    0, -158};
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveCalculateActionStatChange(
            &fixture.action, &fixture.source, &fixture.target, 1, -1,
            resolution) == kExpected.at(selector));
  CHECK(resolution.last_value ==
        static_cast<std::uint32_t>(kExpected.at(selector)));
}

namespace {
enum class IncomingGate { kPhysical, kSpell, kAny };
bool Accepts(IncomingGate gate, int type) {
  return gate == IncomingGate::kAny ||
         ((type == 1) == (gate == IncomingGate::kSpell));
}
void CheckIncomingGates(Calculator calculator, IncomingGate gate) {
  World world;
  const auto type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const auto effect = GENERATE(0, 1, 2, 3);
  const auto hit = GENERATE(0, 1);
  const auto factor = GENERATE(0, 31);
  world.type = static_cast<std::uint8_t>(type);
  world.effect = static_cast<std::uint8_t>(effect);
  world.factors.at(hit) = static_cast<std::uint8_t>(factor);
  world.queue.reset();
  const bool active = Accepts(gate, type) && (effect == 1 || effect == 3);
  CHECK(calculator(hit, world) == (active ? (-51 * factor) / 10 : 0));
  CHECK(std::ranges::find(world.reads, 0) == world.reads.end());
  if (gate == IncomingGate::kAny) {
    CHECK(std::ranges::find(world.reads, 6) == world.reads.end());
  }
  if (!active) {
    world.factors = {};
    world.primary.reset();
    CHECK(calculator(-1, world) == 0);
    CHECK(calculator(2, world) == 0);
  }
}
void CheckIncomingArithmetic(Calculator calculator, IncomingGate gate) {
  World world;
  world.type = gate == IncomingGate::kSpell ? 1 : 7;
  CHECK(calculator(0, world) == -15);
  world.primary.emplace(-32768, -32768);
  CHECK(calculator(1, world) == -203161);
  world.primary.emplace(32767, 32767);
  CHECK(calculator(1, world) == 203155);
  world.factors.at(0) = 0;
  CHECK(calculator(0, world) == 0);
  world.primary.reset();
  CHECK_FALSE(calculator(0, world));
}
void CheckIncomingRefusals(Calculator calculator, IncomingGate gate) {
  World world;
  world.type = gate == IncomingGate::kSpell ? 1 : 7;
  CHECK_FALSE(calculator(-1, world));
  CHECK_FALSE(calculator(2, world));
  world.factors.at(0).reset();
  CHECK_FALSE(calculator(0, world));
  world.effect.reset();
  CHECK_FALSE(calculator(1, world));
  world.effect = 3;
  world.type.reset();
  if (gate == IncomingGate::kAny) {
    CHECK(calculator(1, world) == -158);
  } else {
    CHECK_FALSE(calculator(1, world));
  }
}
using LiveCalculator = decltype(&battle::LiveScaleIncomingDamage);
void CheckIncomingLive(LiveCalculator calculator, IncomingGate gate,
                       std::uint32_t address) {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  const auto symbols = VS::Content::ModuleSymbols();
  const auto entry =
      std::ranges::find(symbols, address, &VS::Content::ModuleSymbol::address);
  REQUIRE(entry != symbols.end());
  CHECK(entry->target == reinterpret_cast<void*>(calculator));
  fixture.catalogs.Action(255).kind = gate == IncomingGate::kSpell ? 1 : 7;
  fixture.catalogs.Publish();
  fixture.action.kind = gate == IncomingGate::kSpell ? 7 : 1;
  fixture.state->queue_index = 65535;
  if (gate == IncomingGate::kAny) fixture.state->selection.action_id = 65535;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(calculator(&fixture.action, nullptr, nullptr, 0, -1, resolution) ==
        -15);
  CHECK(calculator(&fixture.action, nullptr, nullptr, 1, 0, resolution) ==
        -158);
  fixture.state->selection.primary_target.hp_effect = 2;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(calculator(nullptr, nullptr, nullptr, -1, -1, resolution) == 0);
  CHECK(calculator(nullptr, nullptr, nullptr, 2, 0, resolution) == 0);
}
using VitalCalculator = decltype(&battle::TargetMissingHp);
void CheckTargetMissing(VitalCalculator calculator,
                        battle::StatFactorResource resource) {
  World world;
  auto& vital = resource == battle::StatFactorResource::kHp ? world.target_hp
                                                            : world.target_mp;
  world.queue.reset();
  world.hp.reset();
  world.mp.reset();
  world.factors = {};
  vital.emplace(201, 100);
  CHECK(calculator(world) == -101);
  vital.emplace(-32768, 32767);
  CHECK(calculator(world) == 65535);
  vital.emplace(32767, -32768);
  CHECK(calculator(world) == -65535);
  vital.emplace(0, 0);
  CHECK(calculator(world) == 0);
  CHECK(world.reads == std::vector<int>{9, 9, 9, 9});
  vital.reset();
  CHECK_FALSE(calculator(world));
}
void CheckTargetLive(LiveCalculator calculator) {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.current_hp = 201;
  fixture.stats.max_hp = 100;
  fixture.stats.current_mp = 302;
  fixture.stats.max_mp = 200;
  fixture.target.targets_position = GENERATE(0, 1);
  fixture.state->selection.action_id = 65535;
  VS::Battle::actionState = nullptr;
  const auto hit = GENERATE(-1, 0, 1, 2);
  CHECK(calculator(nullptr, nullptr, &fixture.target, hit, -1, resolution) ==
        (calculator == battle::LiveTargetMissingHp ? -101 : -102));
}
}  // namespace

TEST_CASE("F00418 physical type effect hit and factor lattice",
          "[stat-factors][stat-factors-b8][F00418]") {
  CheckIncomingGates(battle::ScaleIncomingPhysicalDamage,
                     IncomingGate::kPhysical);
}
TEST_CASE("F00428 physical type effect hit and factor lattice",
          "[stat-factors][stat-factors-b8][F00428]") {
  CheckIncomingGates(battle::ScaleIncomingPhysicalDamage,
                     IncomingGate::kPhysical);
}
TEST_CASE("F00427 spell alias type effect hit and factor lattice",
          "[stat-factors][stat-factors-b8][F00427]") {
  CheckIncomingGates(battle::ScaleIncomingSpellDamage, IncomingGate::kSpell);
}
TEST_CASE("F00430 only primary effect gates the hit and factor lattice",
          "[stat-factors][stat-factors-b8][F00430]") {
  CheckIncomingGates(battle::ScaleIncomingDamage, IncomingGate::kAny);
}
TEST_CASE("F00418 signed sum truncation with widened results",
          "[stat-factors][stat-factors-b8][F00418]") {
  CheckIncomingArithmetic(battle::ScaleIncomingPhysicalDamage,
                          IncomingGate::kPhysical);
}
TEST_CASE("F00428 signed sum truncation with widened results",
          "[stat-factors][stat-factors-b8][F00428]") {
  CheckIncomingArithmetic(battle::ScaleIncomingPhysicalDamage,
                          IncomingGate::kPhysical);
}
TEST_CASE("F00427 signed sum truncation with widened results",
          "[stat-factors][stat-factors-b8][F00427]") {
  CheckIncomingArithmetic(battle::ScaleIncomingSpellDamage,
                          IncomingGate::kSpell);
}
TEST_CASE("F00430 signed sum truncation with widened results",
          "[stat-factors][stat-factors-b8][F00430]") {
  CheckIncomingArithmetic(battle::ScaleIncomingDamage, IncomingGate::kAny);
}
TEST_CASE("F00418 required inputs fail only after their gates",
          "[stat-factors][stat-factors-b8][F00418]") {
  CheckIncomingRefusals(battle::ScaleIncomingPhysicalDamage,
                        IncomingGate::kPhysical);
}
TEST_CASE("F00428 required inputs fail only after their gates",
          "[stat-factors][stat-factors-b8][F00428]") {
  CheckIncomingRefusals(battle::ScaleIncomingPhysicalDamage,
                        IncomingGate::kPhysical);
}
TEST_CASE("F00427 required inputs fail only after their gates",
          "[stat-factors][stat-factors-b8][F00427]") {
  CheckIncomingRefusals(battle::ScaleIncomingSpellDamage, IncomingGate::kSpell);
}
TEST_CASE("F00430 never requires a selected action",
          "[stat-factors][stat-factors-b8][F00430]") {
  CheckIncomingRefusals(battle::ScaleIncomingDamage, IncomingGate::kAny);
}
TEST_CASE("F00418 live physical original entry and independent action owners",
          "[stat-factors][stat-factors-b8][F00418]") {
  CheckIncomingLive(battle::LiveScaleIncomingPhysicalDamage,
                    IncomingGate::kPhysical, 0x8008241C);
}
TEST_CASE(
    "F00428 live physical alias original entry and independent action owners",
    "[stat-factors][stat-factors-b8][F00428]") {
  CheckIncomingLive(battle::LiveScaleIncomingPhysicalDamage,
                    IncomingGate::kPhysical, 0x8008364C);
}
TEST_CASE("F00427 live spell alias reuses F00417 binding",
          "[stat-factors][stat-factors-b8][F00427]") {
  CheckIncomingLive(battle::LiveScaleIncomingSpellDamage, IncomingGate::kSpell,
                    0x80083590);
}
TEST_CASE("F00430 live damage ignores invalid selection ID",
          "[stat-factors][stat-factors-b8][F00430]") {
  CheckIncomingLive(battle::LiveScaleIncomingDamage, IncomingGate::kAny,
                    0x8008379C);
}
TEST_CASE(
    "F00424 target missing HP preserves low16 subtraction without scaling",
    "[stat-factors][stat-factors-b8][F00424]") {
  CheckTargetMissing(battle::TargetMissingHp, battle::StatFactorResource::kHp);
}
TEST_CASE(
    "F00425 target missing MP preserves low16 subtraction without scaling",
    "[stat-factors][stat-factors-b8][F00425]") {
  CheckTargetMissing(battle::TargetMissingMp, battle::StatFactorResource::kMp);
}
TEST_CASE("F00424 live HP still reads the target actor for position hits",
          "[stat-factors][stat-factors-b8][F00424]") {
  CheckTargetLive(battle::LiveTargetMissingHp);
}
TEST_CASE("F00425 live MP still reads the target actor for position hits",
          "[stat-factors][stat-factors-b8][F00425]") {
  CheckTargetLive(battle::LiveTargetMissingMp);
}
TEST_CASE("F00429 selected spell cost has no HP effect or queue dependencies",
          "[stat-factors][stat-factors-b8][F00429]") {
  World world;
  const auto type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const auto hit = GENERATE(0, 1);
  const auto factor = GENERATE(0, 31);
  const auto cost = GENERATE(0, 255);
  world.type = static_cast<std::uint8_t>(type);
  world.factors.at(hit) = static_cast<std::uint8_t>(factor);
  world.cost = static_cast<std::uint8_t>(cost);
  world.effect.reset();
  world.primary.reset();
  world.queue.reset();
  CHECK(battle::ScaleIncomingSpellCost(hit, world) ==
        (type == 1 ? (cost * factor) / 10 : 0));
  CHECK(world.reads ==
        (type == 1 ? std::vector<int>{6, 11, 1} : std::vector<int>{6}));
}
TEST_CASE("F00429 refuses reached inputs even when cost is zero",
          "[stat-factors][stat-factors-b8][F00429]") {
  World world;
  world.cost = 0;
  CHECK_FALSE(battle::ScaleIncomingSpellCost(-1, world));
  CHECK_FALSE(battle::ScaleIncomingSpellCost(2, world));
  world.factors.at(0).reset();
  CHECK_FALSE(battle::ScaleIncomingSpellCost(0, world));
  world.cost.reset();
  CHECK_FALSE(battle::ScaleIncomingSpellCost(1, world));
  world.type.reset();
  CHECK_FALSE(battle::ScaleIncomingSpellCost(1, world));
  world.type = 7;
  CHECK(battle::ScaleIncomingSpellCost(-1, world) == 0);
}
TEST_CASE("F00429 live cost and factor have different action owners",
          "[stat-factors][stat-factors-b8][F00429]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.catalogs.Action(255).cost = 255;
  VS::test_support::AuthorHit(fixture.catalogs.Action(255), 1).stat_factor = 0;
  fixture.catalogs.Publish();
  fixture.action.kind = 7;
  fixture.action.cost = 0;
  fixture.state->selection.primary_target.hp_effect = GENERATE(0, 1, 2, 3);
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleIncomingSpellCost(&fixture.action, nullptr, nullptr, 0,
                                           -1, resolution) == 76);
  CHECK(battle::LiveScaleIncomingSpellCost(&fixture.action, nullptr, nullptr, 1,
                                           0, resolution) == 790);
  fixture.catalogs.Action(255).kind = 7;
  fixture.catalogs.Publish();
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveScaleIncomingSpellCost(nullptr, nullptr, nullptr, -1, -1,
                                           resolution) == 0);
}
TEST_CASE("F00431 shield PP preserves signed return and reads nothing else",
          "[stat-factors][stat-factors-b8][F00431]") {
  World world;
  const auto pp = GENERATE(0, 32767, 32768, 65535);
  world.shield_pp = static_cast<std::uint16_t>(pp);
  world.queue.reset();
  CHECK(battle::SourceShieldPp(world) ==
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(pp)));
  CHECK(world.reads == std::vector<int>{10});
  world.shield_pp.reset();
  CHECK_FALSE(battle::SourceShieldPp(world));
}
TEST_CASE("F00431 live shield PP ignores equipment and position flags",
          "[stat-factors][stat-factors-b8][F00431]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  VS::Battle::actionState = nullptr;
  fixture.source.targets_position = GENERATE(0, 1);
  const auto pp = GENERATE(0, 32767, 32768, 65535);
  fixture.stats.shield.current_pp = static_cast<std::uint16_t>(pp);
  fixture.stats.weapon.current_pp = 123;
  CHECK(battle::LiveSourceShieldPp(nullptr, &fixture.source, nullptr, -1, -1,
                                   resolution) ==
        std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(pp)));
}
TEST_CASE("Original SHORT table relocates and dispatches all B8 factors",
          "[stat-factors][stat-factors-b8][battle][action][typed]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  RelocateStatTable();
  const auto selector = GENERATE(10, 16, 17, 19, 20, 21, 22, 23);
  VS::test_support::AuthorHit(fixture.action, 1).stat_calculator = selector;
  fixture.catalogs.Action(255).kind = selector == 10 || selector == 20 ? 7 : 1;
  fixture.catalogs.Action(255).cost = 255;
  fixture.catalogs.Publish();
  fixture.stats.current_hp = 201;
  fixture.stats.max_hp = 100;
  fixture.stats.current_mp = 302;
  fixture.stats.max_mp = 200;
  fixture.stats.shield.current_pp = 65535;
  const int expected = selector == 16   ? -101
                       : selector == 17 ? -102
                       : selector == 21 ? 790
                       : selector == 23 ? -1
                                        : -158;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  CHECK(battle::LiveCalculateActionStatChange(&fixture.action, &fixture.source,
                                              &fixture.target, 1, -1,
                                              resolution) == expected);
  CHECK(resolution.last_value == static_cast<std::uint32_t>(expected));
}
