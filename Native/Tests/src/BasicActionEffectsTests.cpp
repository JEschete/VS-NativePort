#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/ActionPreview.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Actor.hpp"
#include "Battle/BasicActionEffects.hpp"
#include "Battle/BasicActionEffectsLive.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamageRecoveryEffectsLive.hpp"
#include "Battle/Hit.hpp"
#include "Battle/HitCalculationsLive.hpp"
#include "Battle/StatValues.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Core/RandomLive.hpp"
#include "State/ScriptFlags.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"

using VS::Battle::ActionState;

namespace {
namespace battle = VS::Battle;
using Handler = VS::Battle::ActionEffectMediator;
using Field = battle::ActionResultField;
constexpr auto kHp = static_cast<std::size_t>(Field::kHp);
constexpr auto kArmor = static_cast<std::size_t>(Field::kArmorDp);
constexpr std::size_t kInstantDeathRule = 30;
constexpr std::size_t kMediatorOffset = 0x7FB78;
constexpr std::uint32_t kSourceMask = 0x0C000000;
constexpr std::uint32_t kSourceSuccess = 0x08000000;
constexpr int kUnusedIndex = -991;

template <typename T>
auto SnapshotValue(const T& value) {
  if constexpr (std::is_trivially_copyable_v<T>) {
    return std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
  } else {
    return value;
  }
}

// The hit's typed view; it compares fields, not padding.
battle::ActionHit Typed(const VS::Battle::HitResult& hit) {
  return battle::ReadLiveActionHit(hit);
}

// A halfword field seeded from `value`, wrapping as the test's setup.
std::int16_t Half(int value) {
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

battle::StatValue Sum(std::int64_t first, std::int64_t second) {
  return battle::SaturateStat(first + second);
}

VS::Battle::HitResult SeedHit() {
  constexpr std::uint32_t kWord = 0xD6A593EF;
  constexpr auto kAmount = std::bit_cast<std::int32_t>(kWord);
  battle::ActionHit value{.actor = 0xEF,
                          .limb = -109,
                          .threshold = 0xA5,
                          .impact = 0xD6,
                          .hp = kAmount,
                          .mp = kAmount,
                          .remove_statuses = kWord,
                          .inflict_statuses = kWord,
                          .effects = kWord,
                          .position_kind = kAmount};
  value.stat_changes.fill(kAmount);
  std::ranges::fill(value.limbs, battle::ActionHitLimb{kAmount, Half(kAmount)});
  value.equipment_changes = {Half(kAmount), Half(kWord >> 16), Half(kAmount),
                             Half(kWord >> 16)};
  VS::Battle::HitResult hit{};
  battle::WriteLiveActionHit(value, hit);
  return hit;
}

struct LiveFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::test_support::BattleCatalogRoot catalog;
  VS::Battle::ActorStats stats{};
  VS::Battle::Actor actor{};
  VS::Battle::HitResult hit = SeedHit();

  LiveFixture() {
    std::ranges::fill(VS::Battle::actors, nullptr);
    actor.stats = &stats;
    VS::Battle::actors[41] = &actor;
    hit.target.target_actor = 41;
    hit.target.target_limb = 5;
    stats.actor_id = 255;
  }
  ~LiveFixture() {
    std::ranges::copy(saved_actors, VS::Battle::actors.begin());
  }
};

void CheckSourceSuccess() {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  std::ranges::fill(VS::Battle::actors, nullptr);
  for (unsigned old = 0; old < 4; ++old) {
    auto outcome = static_cast<battle::SourceActionOutcome>(old);
    battle::MarkSourceActionSuccess(outcome);
    CHECK(outcome == battle::SourceActionOutcome::kSuccess);
    fixture.hit.source_result = old;
    auto expected = Typed(fixture.hit);
    expected.effects = (expected.effects & ~kSourceMask) | kSourceSuccess;
    battle::MarkLiveSourceActionSuccess(nullptr, &fixture.hit, nullptr,
                                        kUnusedIndex, -1, resolution);
    CHECK(Typed(fixture.hit) == expected);
  }
}

TEST_CASE("F00469 marks only the source outcome without looking up actors",
          "[basic-action-effects][F00469]") {
  CheckSourceSuccess();
}
TEST_CASE("F00472 shares the source outcome policy without target dependence",
          "[basic-action-effects][F00472]") {
  CheckSourceSuccess();
}
TEST_CASE("F00475 shares the source outcome policy preserving hit neighbors",
          "[basic-action-effects][F00475]") {
  CheckSourceSuccess();
}

struct DeathQueue final : battle::InstantDeathQueue {
  std::array<battle::StatusRule, battle::kStatusRuleCount> rules{};
  battle::StatusTarget target{};
  battle::QueuedStatuses statuses{};
  battle::ActionResultChange hp{};
  battle::StatValue current_hp = 1;
  std::optional<battle::StatValue> hp_after_removal;
  std::vector<int> calls;

  void RemoveStatuses(battle::StatusRuleId rule) override {
    calls.push_back(static_cast<int>(rule));
    battle::QueueStatusRemovalMask(rules.at(static_cast<std::size_t>(rule)),
                                   target, statuses);
    if (hp_after_removal) {
      current_hp = hp_after_removal.value();
    }
  }
  battle::StatValue CurrentHp() override {
    calls.push_back(-1);
    return current_hp;
  }
  void QueueHp(battle::ActionResultChange change) override {
    calls.push_back(-2);
    hp = change;
  }
};

TEST_CASE("Instant death removes rule thirty and then reads current HP",
          "[basic-action-effects][F00470]") {
  DeathQueue queue;
  queue.rules.at(kInstantDeathRule) = {0x80000005, 0x40, 0xFFFFFFFF};
  queue.target = {0x80000007, 0xFFFFFFFF, false};
  queue.statuses = {0x20, 0x10, battle::StatusFeedback::kNegative};
  queue.hp_after_removal.emplace(40000);
  battle::QueueInstantDeath(queue);
  CHECK(queue.calls == std::vector<int>{30, -1, -2});
  CHECK(queue.statuses ==
        battle::QueuedStatuses{0x20, 0x80000015,
                               battle::StatusFeedback::kNegative});
  CHECK(queue.hp == battle::ActionResultChange{40000, 1});
  CHECK(queue.current_hp == 40000);
}

TEST_CASE("Instant death queues HP even when exempt or without active statuses",
          "[basic-action-effects][F00470]") {
  for (const auto exempt : {false, true}) {
    for (const auto hp :
         {0, 1, 32767, 32768, 65535, std::numeric_limits<int>::max()}) {
      DeathQueue queue;
      queue.target = {.exempt = exempt};
      queue.rules.at(kInstantDeathRule).statuses = 0xFFFFFFFF;
      queue.statuses = {7, 9, battle::StatusFeedback::kPositive};
      queue.current_hp = hp;
      battle::QueueInstantDeath(queue);
      CHECK(queue.statuses ==
            battle::QueuedStatuses{7, 9, battle::StatusFeedback::kPositive});
      CHECK(queue.hp == battle::ActionResultChange{hp, 1});
      CHECK(queue.current_hp == hp);
    }
  }
}

TEST_CASE("Live instant death preserves all other hit and stats fields",
          "[basic-action-effects][F00470]") {
  VS::Battle::ResolutionContext resolution{};
  for (const auto identity : {0, 128, 255}) {
    for (const auto hp : {-65537, -1, 0, 32768, 65535, 65536}) {
      LiveFixture fixture;
      fixture.stats.actor_id = static_cast<unsigned char>(identity);
      fixture.stats.current_hp = hp;
      fixture.stats.statuses = 0x11;
      fixture.stats.status_immunities = -1;
      fixture.catalog.status.rules[kInstantDeathRule].statuses = 0x10;
      fixture.catalog.status.rules[kInstantDeathRule].blocking = UINT32_MAX;
      fixture.catalog.Publish();
      const auto stats = SnapshotValue(fixture.stats);
      auto expected = fixture.hit;
      expected.target.hp = hp;
      expected.hp_effect = 1;
      if (identity != 128) {
        expected.inflict_statuses |= 0x10;
      }
      battle::QueueLiveInstantDeath(nullptr, nullptr, &fixture.hit,
                                    kUnusedIndex, 0, resolution);
      CHECK(Typed(fixture.hit) == Typed(expected));
      CHECK(SnapshotValue(fixture.stats) == stats);
    }
  }
}

// Armor DP stays a halfword, so the doubled HP saturates there (#593); the
// original wrapped it.
TEST_CASE("Armor wear doubles signed HP saturating the halfword wear",
          "[basic-action-effects][F00471]") {
  for (std::int32_t limb = 0; limb < 6; ++limb) {
    for (const auto hp : {-32768, -16385, -7, 0, 16384, 32767, 40000}) {
      battle::ActorActionResult hit{};
      hit.target = 255;
      hit.limb = limb;
      hit.changes.fill({-13, 3});
      std::ranges::fill(hit.limbs, battle::ActionResultLimb{11, 23});
      hit.changes.at(kHp).amount = hp;
      auto expected = hit;
      const auto doubled = battle::ClampHalfword(std::int64_t{hp} * 2);
      expected.changes.at(kArmor) = {doubled, 1};
      expected.limbs.at(static_cast<std::size_t>(limb)).armor_dp = doubled;
      CHECK(battle::QueueDamageBasedArmorWear(hit));
      CHECK(hit == expected);
      CHECK(battle::QueueDamageBasedArmorWear(hit));
      CHECK(hit == expected);
    }
  }
}

TEST_CASE("Armor wear refuses invalid signed limbs without partial writes",
          "[basic-action-effects][F00471]") {
  for (const auto limb : {-128, -1, 6, 127}) {
    battle::ActorActionResult hit{};
    hit.limb = limb;
    hit.changes.fill({7, 3});
    std::ranges::fill(hit.limbs, battle::ActionResultLimb{11, 13});
    const auto before = hit;
    CHECK_FALSE(battle::QueueDamageBasedArmorWear(hit));
    CHECK(hit == before);
  }
}

TEST_CASE("Live armor wear changes only selected DP and its two effect bits",
          "[basic-action-effects][F00471]") {
  VS::Battle::ResolutionContext resolution{};
  LiveFixture fixture;
  std::ranges::fill(VS::Battle::actors, nullptr);
  fixture.hit.target.target_actor = 255;
  for (std::int32_t limb = 0; limb < 6; ++limb) {
    for (const auto hp : {-32768, -16385, -7, 0, 16384, 32767, 40000}) {
      fixture.hit.target.target_limb = limb;
      fixture.hit.target.hp = hp;
      auto expected = fixture.hit;
      const auto doubled = battle::ClampHalfword(std::int64_t{hp} * 2);
      expected.armor_dp_change = doubled;
      expected.limbs[limb].effects.armor_dp_change = doubled;
      expected.armor_dp_effect = 1;
      battle::QueueLiveDamageBasedArmorWear(nullptr, nullptr, &fixture.hit,
                                            kUnusedIndex, -1, resolution);
      CHECK(Typed(fixture.hit) == Typed(expected));
    }
  }
}

struct FlagRecorder final : battle::ActionScriptFlags,
                            VS::State::ScriptFlagObserver {
  std::array<std::byte, VS::State::kScriptFlagCount> bytes{};
  std::vector<VS::State::ScriptFlagWrite> writes;
  VS::State::ScriptFlags flags{bytes, this};

  void Set(battle::ActionScriptFlag flag, std::uint8_t value) override {
    REQUIRE(flags.Set(static_cast<int>(flag), value));
  }
  void FlagWritten(const VS::State::ScriptFlagWrite& write) override {
    writes.push_back(write);
  }
};

using FlagPolicy = void (*)(bool, battle::ActionScriptFlags&);
void CheckFlagPolicy(FlagPolicy policy, int index) {
  FlagRecorder flags;
  flags.bytes.fill(std::byte{0xA5});
  const auto before = flags.bytes;
  policy(false, flags);
  CHECK(flags.writes.empty());
  CHECK(flags.bytes == before);
  policy(true, flags);
  policy(true, flags);
  CHECK(flags.writes == std::vector<VS::State::ScriptFlagWrite>{
                            {index, 0xA5, 1}, {index, 1, 1}});
  auto expected = before;
  expected.at(static_cast<std::size_t>(index)) = std::byte{1};
  CHECK(flags.bytes == expected);
}

TEST_CASE("Action flag sixty four is an index written only on execution",
          "[basic-action-effects][F00473]") {
  CheckFlagPolicy(battle::SetActionFlag64, 64);
}
TEST_CASE("Action flag thirty two is an index written only on execution",
          "[basic-action-effects][F00474]") {
  CheckFlagPolicy(battle::SetActionFlag32, 32);
}

struct LiveFlags {
  std::array<std::byte, VS::State::kScriptFlagCount> saved{};
  LiveFlags() {
    for (std::size_t index = 0; index < saved.size(); ++index) {
      saved.at(index) = static_cast<std::byte>(
          VS::State::LiveScriptFlag(static_cast<int>(index)));
    }
  }
  ~LiveFlags() {
    for (std::size_t index = 0; index < saved.size(); ++index) {
      VS::State::SetLiveScriptFlag(static_cast<int>(index),
                                   std::to_integer<int>(saved.at(index)));
    }
  }
};

void CheckLiveFlag(Handler handler, int flag) {
  battle::ResolutionContext resolution{};
  LiveFlags saved;
  for (const auto execute : {0, 1, -1, -2147483647}) {
    VS::State::SetLiveScriptFlag(flag, 0xA5);
    handler(nullptr, nullptr, nullptr, kUnusedIndex, execute, resolution);
    for (std::size_t index = 0; index < saved.saved.size(); ++index) {
      const auto expected = static_cast<int>(index) == flag
                                ? (execute != 0 ? 1 : 0xA5)
                                : std::to_integer<int>(saved.saved.at(index));
      CHECK(VS::State::LiveScriptFlag(static_cast<int>(index)) == expected);
    }
  }
}

TEST_CASE(
    "Live flag sixty four ignores unused arguments and accepts negative "
    "execute",
    "[basic-action-effects][F00473]") {
  CheckLiveFlag(battle::SetLiveActionFlag64, 64);
}
TEST_CASE(
    "Live flag thirty two ignores unused arguments and accepts negative "
    "execute",
    "[basic-action-effects][F00474]") {
  CheckLiveFlag(battle::SetLiveActionFlag32, 32);
}

std::vector<std::uint8_t> ReadOriginalModule() {
  auto directory = std::filesystem::current_path();
  const auto manifest = std::filesystem::path("Native") / "data" /
                        VS::Content::DataStore::ManifestName;
  while (!std::filesystem::is_regular_file(directory / manifest)) {
    REQUIRE(directory != directory.parent_path());
    directory = directory.parent_path();
  }
  REQUIRE(
      VS::Content::DataStore::OpenShared((directory / manifest).parent_path()));
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* entry = store->Find("BATTLE/BATTLE.PRG");
  REQUIRE(entry != nullptr);
  auto image = store->ReadAll(*entry);
  REQUIRE(image.has_value());
  return std::move(image).value();
}

std::uint32_t OriginalAddress(std::span<const std::uint8_t> image,
                              std::size_t index) {
  std::array<std::uint8_t, 4> bytes{};
  const auto offset = kMediatorOffset + index * bytes.size();
  REQUIRE(offset + bytes.size() <= image.size());
  std::ranges::copy(image.subspan(offset, bytes.size()), bytes.begin());
  return std::bit_cast<std::uint32_t>(bytes);
}

TEST_CASE(
    "Every named hit effect matches the original handler without relocation",
    "[basic-action-effects][action-catalog][extract]") {
  const auto image = ReadOriginalModule();
  const auto symbols = VS::Content::ModuleSymbols();
  for (const auto& effect : VS::Content::HitEffects()) {
    CAPTURE(effect.name);
    const auto address =
        OriginalAddress(image, static_cast<std::size_t>(effect.code));
    const auto handler =
        battle::MediatorFor(static_cast<VS::Content::HitEffect>(effect.code));
    REQUIRE(handler != nullptr);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) ==
          reinterpret_cast<void*>(handler));
  }
}

Handler Relocated(std::uint32_t address, Handler expected) {
  const auto image = ReadOriginalModule();
  for (const auto& effect : VS::Content::HitEffects()) {
    if (OriginalAddress(image, static_cast<std::size_t>(effect.code)) !=
        address)
      continue;
    const auto handler =
        battle::MediatorFor(static_cast<VS::Content::HitEffect>(effect.code));
    REQUIRE(handler == expected);
    return handler;
  }
  FAIL("Original mediator address not found");
  return nullptr;
}

void CheckRelocatedSource(std::uint32_t address) {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  auto expected = fixture.hit;
  expected.source_result = 2;
  Relocated(address, battle::MarkLiveSourceActionSuccess)(
      nullptr, &fixture.hit, nullptr, kUnusedIndex, 0, resolution);
  CHECK(Typed(fixture.hit) == Typed(expected));
}

TEST_CASE(
    "F00469 original void mediator resolves and invokes its native policy",
    "[basic-action-effects][F00469]") {
  CheckRelocatedSource(0x80084228);
}
TEST_CASE("F00472 original void mediator resolves the shared native alias",
          "[basic-action-effects][F00472]") {
  CheckRelocatedSource(0x800842F0);
}
TEST_CASE("F00475 original void mediator resolves the shared native alias",
          "[basic-action-effects][F00475]") {
  CheckRelocatedSource(0x80084370);
}
TEST_CASE("Instant death original void mediator queues rather than kills",
          "[basic-action-effects][F00470]") {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.stats.current_hp = 997;
  Relocated(0x80084248, battle::QueueLiveInstantDeath)(
      nullptr, nullptr, &fixture.hit, kUnusedIndex, 0, resolution);
  CHECK(fixture.hit.target.hp == 997);
  CHECK(fixture.stats.current_hp == 997);
}
TEST_CASE("Armor wear original void mediator invokes the native policy",
          "[basic-action-effects][F00471]") {
  battle::ResolutionContext resolution{};
  LiveFixture fixture;
  fixture.hit.target.hp = -7;
  Relocated(0x800842AC, battle::QueueLiveDamageBasedArmorWear)(
      nullptr, nullptr, &fixture.hit, kUnusedIndex, 0, resolution);
  CHECK(fixture.hit.armor_dp_change == -14);
  CHECK(fixture.hit.limbs[5].effects.armor_dp_change == -14);
}
TEST_CASE("Flag sixty four original void mediator invokes the native policy",
          "[basic-action-effects][F00473]") {
  LiveFixture fixture;
  CheckLiveFlag(Relocated(0x80084310, battle::SetLiveActionFlag64), 64);
}
TEST_CASE("Flag thirty two original void mediator invokes the native policy",
          "[basic-action-effects][F00474]") {
  LiveFixture fixture;
  CheckLiveFlag(Relocated(0x80084340, battle::SetLiveActionFlag32), 32);
}

struct RandomQueue final : battle::RandomStatQueue {
  battle::ActorActionResult hit{};
  std::optional<battle::ActorActionResult> during_draw;
  int draw{};
  int bound{};
  std::vector<int> events;
  std::vector<Field> fields;

  std::int32_t DrawBounded(std::int32_t maximum) override {
    events.push_back(1);
    bound = maximum;
    if (during_draw) {
      hit = during_draw.value();
    }
    return draw;
  }
  battle::ActionResultChange ReadChange(Field field) override {
    events.push_back(2);
    fields.push_back(field);
    return hit.changes.at(static_cast<std::size_t>(field));
  }
  void WriteChange(Field field, battle::ActionResultChange change) override {
    events.push_back(3);
    fields.push_back(field);
    hit.changes.at(static_cast<std::size_t>(field)) = change;
  }
};

using RandomPolicy = void (*)(battle::RandomStatQueue&);
struct RandomEffect {
  RandomPolicy policy;
  Handler live;
  Field field;
  std::uint8_t mode;
  std::uint32_t address;
  std::size_t stat;  // The ActionHit::stat_changes index.
  unsigned shift;
};
constexpr std::array<RandomEffect, 8> kRandomEffects{{
    {battle::QueueRandomStrengthIncrease,
     battle::QueueLiveRandomStrengthIncrease, Field::kStrength, 2, 0x8008490C,
     1, 6},
    {battle::QueueRandomIntelligenceIncrease,
     battle::QueueLiveRandomIntelligenceIncrease, Field::kIntelligence, 2,
     0x80084958, 2, 8},
    {battle::QueueRandomAgilityIncrease, battle::QueueLiveRandomAgilityIncrease,
     Field::kAgility, 2, 0x800849A4, 3, 10},
    {battle::QueueRandomMaxHpIncrease, battle::QueueLiveRandomMaxHpIncrease,
     Field::kMaxHp, 2, 0x800849F0, 4, 12},
    {battle::QueueRandomMaxMpIncrease, battle::QueueLiveRandomMaxMpIncrease,
     Field::kMaxMp, 2, 0x80084A3C, 5, 14},
    {battle::QueueRandomStrengthDecrease,
     battle::QueueLiveRandomStrengthDecrease, Field::kStrength, 1, 0x80084A8C,
     1, 6},
    {battle::QueueRandomIntelligenceDecrease,
     battle::QueueLiveRandomIntelligenceDecrease, Field::kIntelligence, 1,
     0x80084AD8, 2, 8},
    {battle::QueueRandomAgilityDecrease, battle::QueueLiveRandomAgilityDecrease,
     Field::kAgility, 1, 0x80084B24, 3, 10},
}};
constexpr auto PendingAmounts() {
  return std::array{0,
                    19,
                    -17,
                    32767,
                    32768,
                    65535,
                    std::numeric_limits<int>::max() - 1,
                    std::numeric_limits<int>::min()};
}

battle::ActorActionResult SeedQueuedResult() {
  battle::ActorActionResult hit{};
  hit.target = 255;
  hit.limb = -128;
  hit.impact = 0xA5;
  hit.changes.fill({-299, 3});
  std::ranges::fill(hit.limbs, battle::ActionResultLimb{123, -456});
  hit.inflict_statuses = 0xDEADBEEF;
  hit.remove_statuses = 0x87654321;
  return hit;
}

struct RandomSample {
  int draw;
  int pending;
  std::uint8_t mode;
};

void CheckRandomPolicySample(const RandomEffect& effect, bool mutate,
                             RandomSample sample) {
  RandomQueue queue;
  queue.draw = sample.draw;
  queue.hit = SeedQueuedResult();
  auto expected = queue.hit;
  expected.changes.at(static_cast<std::size_t>(effect.field)) = {sample.pending,
                                                                 sample.mode};
  if (mutate) {
    expected.inflict_statuses ^= 0x76543210;
    expected.changes.at(kHp) = {-789, 1};
    queue.during_draw.emplace(expected);
  } else {
    queue.hit = expected;
  }
  expected.changes.at(static_cast<std::size_t>(effect.field)) = {
      Sum(sample.pending, sample.draw + 1), effect.mode};
  effect.policy(queue);
  CHECK(queue.hit == expected);
  CHECK(queue.bound == 4);
  CHECK(queue.events == std::vector<int>{1, 2, 3});
  CHECK(queue.fields == std::vector<Field>{effect.field, effect.field});
}

void CheckRandomPolicy(const RandomEffect& effect, bool mutate) {
  for (int draw = 0; draw < 4; ++draw) {
    for (const auto pending : PendingAmounts()) {
      for (std::uint8_t mode = 0; mode < 4; ++mode) {
        CheckRandomPolicySample(effect, mutate, {draw, pending, mode});
      }
    }
  }
}

struct RandomStateFixture {
  decltype(std::to_array(VS::Core::randomShuffleTable)) table =
      std::to_array(VS::Core::randomShuffleTable);
  int index = VS::Core::randomShuffleIndex;
  std::uint32_t bios = VS::Core::BiosRand().State();
  ~RandomStateFixture() {
    std::ranges::copy(table, VS::Core::randomShuffleTable);
    VS::Core::randomShuffleIndex = index;
    VS::Core::BiosRand().Seed(bios);
  }
};

void SetPending(VS::Battle::HitResult& hit, const RandomEffect& effect,
                battle::StatValue amount, unsigned mode) {
  auto typed = Typed(hit);
  typed.stat_changes.at(effect.stat) = amount;
  typed.effects =
      (typed.effects & ~(3U << effect.shift)) | (mode << effect.shift);
  battle::WriteLiveActionHit(typed, hit);
}

void CheckLiveRandomSample(Handler handler, const RandomEffect& effect,
                           RandomSample sample) {
  battle::ResolutionContext resolution{};
  constexpr std::array kUnusedValues{0, 1, -1, std::numeric_limits<int>::min(),
                                     std::numeric_limits<int>::max()};
  for (const auto unused : kUnusedValues) {
    auto hit = SeedHit();
    SetPending(hit, effect, sample.pending, sample.mode);
    auto expected = hit;
    SetPending(expected, effect, Sum(sample.pending, sample.draw + 1),
               effect.mode);
    std::ranges::fill(VS::Core::randomShuffleTable, 0);
    VS::Core::randomShuffleIndex = 96;
    VS::Core::randomShuffleTable[0] = 32767 - sample.draw * 8192;
    VS::Core::BiosRand().Seed(12345);
    VS::Core::Rand15 expected_bios(12345);
    auto expected_table = std::to_array(VS::Core::randomShuffleTable);
    expected_table.fill(0);
    expected_table.at(0) = expected_bios.Next();
    handler(nullptr, nullptr, &hit, unused, unused, resolution);
    CHECK(Typed(hit) == Typed(expected));
    CHECK(VS::Core::BiosRand().State() == expected_bios.State());
    CHECK(VS::Core::randomShuffleIndex == 0);
    CHECK(std::to_array(VS::Core::randomShuffleTable) == expected_table);
  }
}

void CheckLiveRandom(const RandomEffect& effect) {
  LiveFixture fixture;
  RandomStateFixture saved;
  const auto handler = Relocated(effect.address, effect.live);
  std::ranges::fill(VS::Battle::actors, nullptr);
  for (int draw = 0; draw < 4; ++draw) {
    for (const auto pending : PendingAmounts()) {
      for (std::uint8_t mode = 0; mode < 4; ++mode) {
        CheckLiveRandomSample(handler, effect, {draw, pending, mode});
      }
    }
  }
}

TEST_CASE("F00486 saturates all random strength increases at 32 bits",
          "[random-stat-effects][F00486]") {
  CheckRandomPolicy(kRandomEffects.at(0), false);
}
TEST_CASE("F00487 saturates all random intelligence increases at 32 bits",
          "[random-stat-effects][F00487]") {
  CheckRandomPolicy(kRandomEffects.at(1), false);
}
TEST_CASE("F00488 saturates all random agility increases at 32 bits",
          "[random-stat-effects][F00488]") {
  CheckRandomPolicy(kRandomEffects.at(2), false);
}
TEST_CASE("F00489 saturates all random maximum HP increases at 32 bits",
          "[random-stat-effects][F00489]") {
  CheckRandomPolicy(kRandomEffects.at(3), false);
}
TEST_CASE("F00490 saturates all random maximum MP increases at 32 bits",
          "[random-stat-effects][F00490]") {
  CheckRandomPolicy(kRandomEffects.at(4), false);
}
TEST_CASE("F00491 adds positive strength amounts with decrease mode",
          "[random-stat-effects][F00491]") {
  CheckRandomPolicy(kRandomEffects.at(5), false);
}
TEST_CASE("F00492 adds positive intelligence amounts with decrease mode",
          "[random-stat-effects][F00492]") {
  CheckRandomPolicy(kRandomEffects.at(6), false);
}
TEST_CASE("F00493 adds positive agility amounts with decrease mode",
          "[random-stat-effects][F00493]") {
  CheckRandomPolicy(kRandomEffects.at(7), false);
}
TEST_CASE("F00486 rereads the pending result after its random callback",
          "[random-stat-effects][F00486]") {
  CheckRandomPolicy(kRandomEffects.at(0), true);
}
TEST_CASE("F00487 rereads the pending result after its random callback",
          "[random-stat-effects][F00487]") {
  CheckRandomPolicy(kRandomEffects.at(1), true);
}
TEST_CASE("F00488 rereads the pending result after its random callback",
          "[random-stat-effects][F00488]") {
  CheckRandomPolicy(kRandomEffects.at(2), true);
}
TEST_CASE("F00489 rereads the pending result after its random callback",
          "[random-stat-effects][F00489]") {
  CheckRandomPolicy(kRandomEffects.at(3), true);
}
TEST_CASE("F00490 rereads the pending result after its random callback",
          "[random-stat-effects][F00490]") {
  CheckRandomPolicy(kRandomEffects.at(4), true);
}
TEST_CASE("F00491 rereads the pending result after its random callback",
          "[random-stat-effects][F00491]") {
  CheckRandomPolicy(kRandomEffects.at(5), true);
}
TEST_CASE("F00492 rereads the pending result after its random callback",
          "[random-stat-effects][F00492]") {
  CheckRandomPolicy(kRandomEffects.at(6), true);
}
TEST_CASE("F00493 rereads the pending result after its random callback",
          "[random-stat-effects][F00493]") {
  CheckRandomPolicy(kRandomEffects.at(7), true);
}
TEST_CASE("F00486 original void mediator draws once even in preview",
          "[random-stat-effects][F00486]") {
  CheckLiveRandom(kRandomEffects.at(0));
}
TEST_CASE("F00487 original void mediator draws once even in preview",
          "[random-stat-effects][F00487]") {
  CheckLiveRandom(kRandomEffects.at(1));
}
TEST_CASE("F00488 original void mediator draws once even in preview",
          "[random-stat-effects][F00488]") {
  CheckLiveRandom(kRandomEffects.at(2));
}
TEST_CASE("F00489 original void mediator draws once even in preview",
          "[random-stat-effects][F00489]") {
  CheckLiveRandom(kRandomEffects.at(3));
}
TEST_CASE("F00490 original void mediator draws once even in preview",
          "[random-stat-effects][F00490]") {
  CheckLiveRandom(kRandomEffects.at(4));
}
TEST_CASE("F00491 original void mediator draws once even in preview",
          "[random-stat-effects][F00491]") {
  CheckLiveRandom(kRandomEffects.at(5));
}
TEST_CASE("F00492 original void mediator draws once even in preview",
          "[random-stat-effects][F00492]") {
  CheckLiveRandom(kRandomEffects.at(6));
}
TEST_CASE("F00493 original void mediator draws once even in preview",
          "[random-stat-effects][F00493]") {
  CheckLiveRandom(kRandomEffects.at(7));
}

using RecoveryPolicy = void (*)(battle::TriggeredRecoveryQueue&);
struct RecoveryEffect {
  RecoveryPolicy policy;
  Handler live;
  std::uint32_t address;
};
constexpr std::array<RecoveryEffect, 9> kRecoveryEffects{{
    {battle::QueueSpellTriggeredRecovery,
     battle::QueueLiveSpellTriggeredRecovery, 0x80084390},
    {battle::QueueNonSpellTriggeredRecovery,
     battle::QueueLiveNonSpellTriggeredRecovery, 0x80084440},
    {battle::QueuePhysicalAffinityRecovery,
     battle::QueueLivePhysicalAffinityRecovery, 0x800844F0},
    {battle::QueueAirAffinityRecovery, battle::QueueLiveAirAffinityRecovery,
     0x80084570},
    {battle::QueueFireAffinityRecovery, battle::QueueLiveFireAffinityRecovery,
     0x800845F0},
    {battle::QueueEarthAffinityRecovery, battle::QueueLiveEarthAffinityRecovery,
     0x80084670},
    {battle::QueueWaterAffinityRecovery, battle::QueueLiveWaterAffinityRecovery,
     0x800846F0},
    {battle::QueueLightAffinityRecovery, battle::QueueLiveLightAffinityRecovery,
     0x80084770},
    {battle::QueueDarkAffinityRecovery, battle::QueueLiveDarkAffinityRecovery,
     0x800847F0},
}};

struct RecoveryQueue final : battle::TriggeredRecoveryQueue {
  battle::ActorActionResult target = SeedQueuedResult();
  std::optional<battle::ActorActionResult> during;
  battle::ActorActionResult observed{};
  std::uint8_t type{}, affinity{};
  battle::StatValue amount{}, recovered{};
  std::vector<int> events;
  std::uint8_t SelectedActionType() override {
    events.push_back(1);
    return type;
  }
  std::uint8_t SelectedAffinity() override {
    events.push_back(2);
    return affinity;
  }
  battle::StatValue Calculate() override {
    events.push_back(3);
    type ^= 1;
    affinity ^= 1;
    if (during) target = during.value();
    return amount;
  }
  battle::ActionResultChange ReadHp() override {
    events.push_back(4);
    return target.changes.at(kHp);
  }
  void WriteHp(battle::ActionResultChange change) override {
    events.push_back(5);
    target.changes.at(kHp) = change;
  }
  void RecoverLimbs(battle::StatValue value) override {
    events.push_back(6);
    recovered = value;
    observed = target;
  }
};

bool RecoveryMatches(std::size_t function, unsigned type, unsigned affinity) {
  if (function < 2) return (type == 1) == (function == 0);
  return affinity == function - 2;
}

void CheckRecoveryGates(std::size_t function) {
  for (unsigned type = 0; type < 8; ++type) {
    for (unsigned affinity = 0; affinity < 256; ++affinity) {
      RecoveryQueue queue;
      queue.type = static_cast<std::uint8_t>(type);
      queue.affinity = static_cast<std::uint8_t>(affinity);
      queue.amount = -7;
      const auto before = queue.target;
      const bool matches = RecoveryMatches(function, type, affinity);
      auto expected = before;
      if (matches) expected.changes.at(kHp) = {-306, 2};
      const int gate = function < 2 ? 1 : 2;
      kRecoveryEffects.at(function).policy(queue);
      CHECK(queue.target == expected);
      CHECK(queue.events == (matches ? std::vector<int>{gate, 3, 4, 5, 6}
                                     : std::vector<int>{gate}));
    }
  }
}

void CheckRecoveryCallbackSample(std::size_t function, int amount, int pending,
                                 std::uint8_t mode) {
  RecoveryQueue queue;
  queue.type = function == 0 ? 1 : 7;
  queue.affinity = static_cast<std::uint8_t>(function - 2);
  queue.amount = amount;
  auto changed = SeedQueuedResult();
  changed.changes.at(kHp) = {pending, mode};
  changed.inflict_statuses ^= 0xFEDCBA98;
  changed.limbs.at(3).armor_dp = 997;
  queue.during.emplace(changed);
  auto expected = changed;
  expected.changes.at(kHp) = {Sum(pending, amount), 2};
  kRecoveryEffects.at(function).policy(queue);
  CHECK(queue.target == expected);
  CHECK(queue.observed == expected);
  CHECK(queue.recovered == amount);
  CHECK(queue.events == std::vector<int>{function < 2 ? 1 : 2, 3, 4, 5, 6});
}

void CheckRecoveryCallback(std::size_t function) {
  constexpr std::array kAmounts{
      -32768, -19, -1, 0, 1, 32767, 40000, std::numeric_limits<int>::max()};
  for (const int amount : kAmounts) {
    for (const int pending : PendingAmounts()) {
      for (std::uint8_t mode = 0; mode < 4; ++mode) {
        CheckRecoveryCallbackSample(function, amount, pending, mode);
      }
    }
  }
}

struct RecoveryFixture;
RecoveryFixture* activeRecoveryFixture{};
struct RecoveryFixture : LiveFixture {
  ActionState* saved_state = VS::Battle::actionState;
  ActionState state{};
  decltype(VS::Battle::statCalculators) calculators =
      VS::Battle::statCalculators;
  VS::Content::ActionRule input{};
  VS::Battle::ActorStats replacement_stats{};
  VS::Battle::Actor replacement{};
  VS::Battle::HitResult source = SeedHit();
  VS::Battle::HitResult changed = SeedHit();
  VS::Battle::HitResult* expected_source{};
  battle::StatValue amount{};
  int index{}, execute{}, calls{};
  bool arguments_match{};

  RecoveryFixture() {
    VS::Battle::actionState = &state;
    activeRecoveryFixture = this;
    replacement.stats = &replacement_stats;
    replacement_stats.limbs[5].max_hp = 100;
    replacement_stats.current_hp = 321;
    stats.limbs[0].max_hp = 100;
    stats.current_hp = 123;
    changed.target.target_actor = 41;
    input.kind = 6;
    input.hits[0].emplace().stat_calculator = 1;
    input.hits[1].emplace().stat_calculator = 1;
  }
  ~RecoveryFixture() {
    activeRecoveryFixture = nullptr;
    VS::Battle::actionState = saved_state;
    std::ranges::copy(calculators, VS::Battle::statCalculators.begin());
  }
  void Select(std::size_t function, unsigned kind) {
    state.selection.action_id = function < 2 ? 255 : 65535;
    state.selection.affinity = static_cast<char>(function - 2);
    if (function >= 2) return;
    auto& rule = catalog.Action(255);
    const auto* active = battle::LiveActionRule(255);
    if (active && active->id == rule.id && active->kind == kind) return;
    rule.kind = static_cast<std::uint8_t>(kind);
    catalog.Publish();
  }
  void Prepare(std::size_t function, int value, int pending) {
    Select(function, function == 0 ? 1 : 7);
    amount = value;
    changed.target.hp = pending;
    changed.hp_effect = static_cast<unsigned>(pending) & 3U;
    hit = SeedHit();
    hit.target.target_actor = 41;
    hit.targets_position = pending & 1;
    expected_source = index == 0 ? &source : &hit;
    calls = 0;
    VS::Battle::actors[41] = &actor;
  }
};

battle::StatValue RecoveryCalculator(const VS::Content::ActionRule* action,
                                     VS::Battle::HitResult* source,
                                     VS::Battle::HitResult* target, int index,
                                     int execute,
                                     VS::Battle::ResolutionContext&) {
  auto& fixture = *activeRecoveryFixture;
  ++fixture.calls;
  fixture.arguments_match = action == &fixture.input &&
                            source == fixture.expected_source &&
                            target == &fixture.hit && index == fixture.index &&
                            execute == fixture.execute;
  *target = fixture.changed;
  VS::Battle::actors[41] = &fixture.replacement;
  fixture.state.selection.action_id = 65535;
  fixture.state.selection.affinity = 127;
  return fixture.amount;
}

void CheckLiveRecoverySample(RecoveryFixture& fixture, Handler handler,
                             std::size_t function, int amount, int pending) {
  battle::ResolutionContext resolution{};
  fixture.Prepare(function, amount, pending);
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  std::ranges::fill(resolution.limb_armor_dp_loss, 71);
  auto expected = fixture.changed;
  expected.target.hp = Sum(pending, amount);
  expected.hp_effect = 2;
  expected.limbs[5].effects.hp_change =
      Sum(expected.limbs[5].effects.hp_change, std::int64_t{amount} * 2);
  auto expected_armor = resolution.limb_armor_dp_loss;
  expected_armor.at(5) = battle::ClampHalfword(amount);
  const auto source = Typed(fixture.source);
  handler(&fixture.input, fixture.expected_source, &fixture.hit, fixture.index,
          fixture.execute, resolution);
  CHECK(fixture.arguments_match);
  CHECK(fixture.calls == 1);
  CHECK(Typed(fixture.hit) == Typed(expected));
  CHECK(Typed(fixture.source) == source);
  CHECK(resolution.limb_armor_dp_loss == expected_armor);
  CHECK(resolution.last_value == static_cast<std::uint32_t>(fixture.amount));
  CHECK(fixture.stats.current_hp == 123);
  CHECK(fixture.replacement_stats.current_hp == 321);
}

void CheckLiveRecovery(std::size_t function) {
  RecoveryFixture fixture;
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  const auto& effect = kRecoveryEffects.at(function);
  const auto handler = Relocated(effect.address, effect.live);
  for (const auto execute : {0, 1, -1}) {
    fixture.execute = execute;
    for (const auto index : {0, 1}) {
      fixture.index = index;
      for (const auto amount : {-32768, -19, 0, 1, 32767, 40000}) {
        for (const auto pending : PendingAmounts()) {
          CheckLiveRecoverySample(fixture, handler, function, amount, pending);
        }
      }
    }
  }
}

void CheckLiveRecoveryMiss(std::size_t function) {
  battle::ResolutionContext resolution{.last_value = 91};
  RecoveryFixture fixture;
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  std::ranges::fill(VS::Battle::actors, nullptr);
  for (unsigned selected = 0; selected < 256; ++selected) {
    const auto type = selected % 8;
    fixture.Select(function, type);
    fixture.state.selection.affinity = static_cast<char>(selected);
    if (RecoveryMatches(function, type, selected)) continue;
    resolution.action_queue = battle::CaptureLiveActionQueueInputs();
    kRecoveryEffects.at(function).live(nullptr, nullptr, nullptr,
                                       std::numeric_limits<int>::min(), -1,
                                       resolution);
    CHECK(fixture.calls == 0);
    CHECK(resolution.last_value == 91);
  }
}

TEST_CASE("F00476 selects spells from the selected action not the input",
          "[triggered-recovery][F00476]") {
  CheckRecoveryGates(0);
  CheckLiveRecoveryMiss(0);
}
TEST_CASE(
    "Triggered recovery retains captured type and affinity without live "
    "selection",
    "[triggered-recovery][resolution-inputs][issue-541]") {
  RecoveryFixture fixture;
  const auto function = GENERATE(0, 1, 2, 3, 8);
  fixture.Prepare(function, 30, 7);
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  battle::ResolutionContext resolution{
      .action_queue = battle::CaptureLiveActionQueueInputs()};
  VS::Battle::actionState = nullptr;
  kRecoveryEffects.at(function).live(&fixture.input, fixture.expected_source,
                                     &fixture.hit, fixture.index,
                                     fixture.execute, resolution);
  CHECK(fixture.arguments_match);
  CHECK(fixture.calls == 1);
  CHECK(fixture.hit.target.hp == 37);
  CHECK(fixture.hit.hp_effect == 2);
  CHECK(resolution.last_value == 30);
}
TEST_CASE("F00477 selects every nonspell type",
          "[triggered-recovery][F00477]") {
  CheckRecoveryGates(1);
  CheckLiveRecoveryMiss(1);
}
TEST_CASE("F00478 selects physical source affinity without definition lookup",
          "[triggered-recovery][F00478]") {
  CheckRecoveryGates(2);
  CheckLiveRecoveryMiss(2);
}
TEST_CASE("F00479 selects air source affinity without definition lookup",
          "[triggered-recovery][F00479]") {
  CheckRecoveryGates(3);
  CheckLiveRecoveryMiss(3);
}
TEST_CASE("F00480 selects fire source affinity without definition lookup",
          "[triggered-recovery][F00480]") {
  CheckRecoveryGates(4);
  CheckLiveRecoveryMiss(4);
}
TEST_CASE("F00481 selects earth source affinity without definition lookup",
          "[triggered-recovery][F00481]") {
  CheckRecoveryGates(5);
  CheckLiveRecoveryMiss(5);
}
TEST_CASE("F00482 selects water source affinity without definition lookup",
          "[triggered-recovery][F00482]") {
  CheckRecoveryGates(6);
  CheckLiveRecoveryMiss(6);
}
TEST_CASE("F00483 selects light source affinity without definition lookup",
          "[triggered-recovery][F00483]") {
  CheckRecoveryGates(7);
  CheckLiveRecoveryMiss(7);
}
TEST_CASE("F00476 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00476]") {
  CheckRecoveryCallback(0);
}
TEST_CASE("F00477 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00477]") {
  CheckRecoveryCallback(1);
}
TEST_CASE("F00478 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00478]") {
  CheckRecoveryCallback(2);
}
TEST_CASE("F00479 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00479]") {
  CheckRecoveryCallback(3);
}
TEST_CASE("F00480 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00480]") {
  CheckRecoveryCallback(4);
}
TEST_CASE("F00481 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00481]") {
  CheckRecoveryCallback(5);
}
TEST_CASE("F00482 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00482]") {
  CheckRecoveryCallback(6);
}
TEST_CASE("F00483 rereads pending HP and recovers even a zero amount",
          "[triggered-recovery][F00483]") {
  CheckRecoveryCallback(7);
}
TEST_CASE(
    "F00476 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00476]") {
  CheckLiveRecovery(0);
}
TEST_CASE(
    "F00477 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00477]") {
  CheckLiveRecovery(1);
}
TEST_CASE(
    "F00478 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00478]") {
  CheckLiveRecovery(2);
}
TEST_CASE(
    "F00479 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00479]") {
  CheckLiveRecovery(3);
}
TEST_CASE(
    "F00480 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00480]") {
  CheckLiveRecovery(4);
}
TEST_CASE(
    "F00481 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00481]") {
  CheckLiveRecovery(5);
}
TEST_CASE(
    "F00482 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00482]") {
  CheckLiveRecovery(6);
}
TEST_CASE(
    "F00483 original VOID5 mediator integrates stat and recovery policies",
    "[triggered-recovery][F00483]") {
  CheckLiveRecovery(7);
}
TEST_CASE("F00484 dark recovery preserves unused-input gates",
          "[damage-recovery][F00484]") {
  CheckRecoveryGates(8);
  CheckLiveRecoveryMiss(8);
}
TEST_CASE("F00484 dark recovery reads current pending HP and always recovers",
          "[damage-recovery][F00484]") {
  CheckRecoveryCallback(8);
  CheckLiveRecovery(8);
}
TEST_CASE("F00485 primary damage mode gates independently of input identity",
          "[damage-recovery][F00485]") {
  VS::Battle::ResolutionContext resolution{};
  RecoveryFixture fixture;
  for (std::uint8_t mode = 0; mode < 4; ++mode) {
    RecoveryQueue queue;
    queue.amount = -7;
    const auto before = queue.target;
    battle::QueueDamageTriggeredRecovery(mode, queue);
    if (mode == 1 || mode == 3) {
      CHECK(queue.target.changes.at(kHp) ==
            battle::ActionResultChange{-306, 2});
      CHECK(queue.events == std::vector<int>{3, 4, 5, 6});
    } else {
      CHECK(queue.target == before);
      fixture.state.selection.primary_target.hp_effect = mode;
      resolution.action_queue = battle::CaptureLiveActionQueueInputs();
      battle::QueueLiveDamageTriggeredRecovery(nullptr, nullptr, nullptr, -99,
                                               -1, resolution);
      CHECK(fixture.calls == 0);
    }
  }
}
TEST_CASE("F00485 original mediator recovers through real dispatch and limbs",
          "[damage-recovery][F00485]") {
  RecoveryFixture fixture;
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  const auto handler =
      Relocated(0x80084870, battle::QueueLiveDamageTriggeredRecovery);
  for (const auto mode : {1U, 3U}) {
    for (const auto amount : {-32768, 0, 32767}) {
      fixture.state.selection.primary_target.hp_effect = mode;
      fixture.index = 1;
      fixture.execute = -1;
      CheckLiveRecoverySample(fixture, handler, 8, amount, 32767);
    }
  }
}

struct DamageFixture;
DamageFixture* activeDamageFixture{};
struct DamageFixture : RecoveryFixture {
  int critical_before = VS::Battle::criticalHitOccurred;
  int critical_seen{};
  bool mutate_owner = true;
  DamageFixture() {
    activeDamageFixture = this;
    source.target.target_actor = 41;
    hit.target.target_actor = 41;
    hit.targets_position = 0;
    changed.target.target_actor = 40;
    changed.targets_position = 0;
    changed.target.target_limb = 5;
    changed.inflict_statuses = 0x10;
    VS::Battle::actors[40] = &replacement;
    stats.actor_id = 41;
    replacement_stats.actor_id = 40;
    input.category.policy =
        VS::Content::ActionCategoryPolicy::kDirectActorIncludingUser;
    stats.current_mp = 71;
    stats.weapon.current_dp = 100;
    stats.weapon.current_pp = 10;
    stats.weapon.max_pp = 500;
    stats.shield.current_dp = 100;
    stats.shield.current_pp = 10;
    stats.shield.max_pp = 500;
    actor.weapon_drawn = 1;
    amount = 30;
  }
  ~DamageFixture() {
    VS::Battle::criticalHitOccurred = critical_before;
    activeDamageFixture = nullptr;
  }
};
battle::StatValue DamageCalculator(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult* source,
                                   VS::Battle::HitResult* target, int hit,
                                   int execute,
                                   VS::Battle::ResolutionContext&) {
  auto& fixture = *activeDamageFixture;
  ++fixture.calls;
  fixture.arguments_match =
      action == &fixture.input && source == &fixture.source &&
      target == &fixture.hit && hit == 1 && execute == fixture.execute;
  fixture.critical_seen = VS::Battle::criticalHitOccurred;
  VS::Battle::criticalHitOccurred = -7;
  *target = fixture.changed;
  if (fixture.mutate_owner) fixture.actor.stats = &fixture.replacement_stats;
  fixture.stats.current_mp = -19;
  fixture.stats.statuses = 0x8000;
  return fixture.amount;
}
TEST_CASE("F00494 caches stats owners but distributes to the current hit actor",
          "[damage-recovery][F00494]") {
  battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  VS::Battle::criticalHitOccurred = 123;
  fixture.execute = -1;
  fixture.changed.target.hp = 32767;
  Relocated(0x80084B70, battle::QueueLiveHitDamageAndEquipmentWear)(
      &fixture.input, &fixture.source, &fixture.hit, 1, fixture.execute,
      resolution);
  CHECK(fixture.arguments_match);
  CHECK(fixture.critical_seen == 0);
  CHECK(fixture.hit.target.hp == 32767 + 30);
  CHECK(fixture.hit.hp_effect == 3);
  CHECK(fixture.hit.inflict_statuses == 0x8010);
  CHECK(fixture.stats.weapon.current_dp == 70);
  CHECK(fixture.stats.weapon.current_pp == 13);
  CHECK(fixture.stats.shield.current_dp == 70);
  CHECK(fixture.stats.shield.current_pp == 13);
}
TEST_CASE("F00494 preview removes damage status without consuming equipment",
          "[damage-recovery][F00494]") {
  VS::Battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  fixture.execute = 0;
  fixture.actor.stats = nullptr;
  fixture.source.target.target_actor = 41;
  fixture.hit.target.target_actor = 40;
  fixture.replacement_stats.statuses = 0x8000;
  battle::QueueLiveHitDamageAndEquipmentWear(&fixture.input, &fixture.source,
                                             &fixture.hit, 1, 0, resolution);
  CHECK(fixture.hit.inflict_statuses == 0x8010);
  CHECK(fixture.stats.weapon.current_dp == 100);
  CHECK(fixture.stats.current_hp == 123);
}
TEST_CASE("F00494 position damage permits unused null stats owners",
          "[damage-recovery][F00494]") {
  VS::Battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  fixture.actor.stats = nullptr;
  fixture.hit.targets_position = 1;
  fixture.changed.targets_position = -1;
  battle::QueueLiveHitDamageAndEquipmentWear(&fixture.input, &fixture.source,
                                             &fixture.hit, 1, 0, resolution);
  CHECK(fixture.hit.hp_effect == 3);
  CHECK(fixture.hit.inflict_statuses == 0x10);
  CHECK(fixture.calls == 1);
}
TEST_CASE("F00495 caps against current MP of the cached owner without flooring",
          "[damage-recovery][F00495]") {
  VS::Battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  fixture.changed.target.mp = -32768;
  Relocated(0x80084CAC, battle::QueueLiveMpDrain)(
      &fixture.input, &fixture.source, &fixture.hit, 1, 0, resolution);
  CHECK(fixture.hit.target.mp == -32768 - 19);
  CHECK(fixture.hit.mp_effect == 1);
  CHECK(resolution.last_value == static_cast<std::uint32_t>(-19));
  CHECK(fixture.stats.current_mp == -19);
  CHECK(fixture.replacement_stats.current_mp == 0);
}
TEST_CASE("F00495 uncapped negative amount leaves the calculator last value",
          "[damage-recovery][F00495]") {
  VS::Battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  fixture.amount = -30;
  fixture.changed.target.mp = 7;
  battle::QueueLiveMpDrain(&fixture.input, &fixture.source, &fixture.hit, 1, 0,
                           resolution);
  CHECK(fixture.hit.target.mp == -23);
  CHECK(resolution.last_value == static_cast<std::uint32_t>(-30));
}
TEST_CASE(
    "F00496 queues unsigned current weapon PP and preserves no-blade state",
    "[damage-recovery][F00496]") {
  battle::ResolutionContext resolution{};
  DamageFixture fixture;
  auto handler = Relocated(0x80084D44, battle::QueueLiveWeaponPpDrain);
  const auto before = Typed(fixture.hit);
  handler(nullptr, nullptr, &fixture.hit, -99, 0, resolution);
  CHECK(Typed(fixture.hit) == before);
  fixture.stats.weapon.blade.id = 65535;
  fixture.stats.weapon.current_pp = 65535;
  auto expected = fixture.hit;
  expected.weapon_pp_change =
      battle::ClampHalfword(expected.weapon_pp_change - 1);
  expected.weapon_pp_effect = 1;
  handler(nullptr, nullptr, &fixture.hit, -99, -1, resolution);
  CHECK(Typed(fixture.hit) == Typed(expected));
}
TEST_CASE(
    "F00497 shield gate permits unused null stats and preserves no shield",
    "[damage-recovery][F00497]") {
  battle::ResolutionContext resolution{};
  DamageFixture fixture;
  auto handler = Relocated(0x80084DA8, battle::QueueLiveShieldPpDrain);
  const auto before = Typed(fixture.hit);
  fixture.actor.stats = nullptr;
  for (auto mode : {0U, 2U}) {
    fixture.state.selection.primary_target.hp_effect = mode;
    resolution.action_queue = battle::CaptureLiveActionQueueInputs();
    handler(nullptr, nullptr, &fixture.hit, -99, 0, resolution);
    CHECK(Typed(fixture.hit) == before);
  }
  fixture.actor.stats = &fixture.stats;
  fixture.state.selection.primary_target.hp_effect = 3;
  resolution.action_queue = battle::CaptureLiveActionQueueInputs();
  handler(nullptr, nullptr, &fixture.hit, -99, -1, resolution);
  CHECK(Typed(fixture.hit) == before);
  fixture.stats.shield.base.id = 1;
  fixture.stats.shield.current_pp = 65535;
  auto expected = fixture.hit;
  expected.shield_pp_change =
      battle::ClampHalfword(expected.shield_pp_change - 1);
  expected.shield_pp_effect = 1;
  handler(nullptr, nullptr, &fixture.hit, -99, 0, resolution);
  CHECK(Typed(fixture.hit) == Typed(expected));
}
TEST_CASE("F00498 post-calculation position controls real limb recovery",
          "[damage-recovery][F00498]") {
  battle::ResolutionContext resolution{};
  RecoveryFixture fixture;
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  const auto handler = Relocated(0x80084E28, battle::QueueLiveHpRecovery);
  fixture.changed.targets_position = 0;
  CheckLiveRecoverySample(fixture, handler, 8, 30, 32767);
  fixture.Prepare(8, 0, -1);
  fixture.changed.targets_position = -1;
  const auto limbs = fixture.changed.limbs[5].effects.hp_change;
  handler(&fixture.input, &fixture.source, &fixture.hit, 0, 0, resolution);
  CHECK(fixture.hit.limbs[5].effects.hp_change == limbs);
  CHECK(fixture.hit.hp_effect == 2);
}
TEST_CASE("F00499 MP recovery adds to the current queue and keeps neighbors",
          "[damage-recovery][F00499]") {
  battle::ResolutionContext resolution{};
  DamageFixture fixture;
  VS::Battle::statCalculators[1] = DamageCalculator;
  fixture.changed.target.mp = 32767;
  auto expected = fixture.changed;
  expected.target.mp = 32767 + 30;
  expected.mp_effect = 2;
  Relocated(0x80084EA0, battle::QueueLiveMpRecovery)(
      &fixture.input, &fixture.source, &fixture.hit, 1, 0, resolution);
  CHECK(Typed(fixture.hit) == Typed(expected));
  CHECK(fixture.stats.current_mp == -19);
}

void CheckResourceRecoverySample(RecoveryFixture& fixture, Handler handler,
                                 unsigned resource, int amount, int pending) {
  battle::ResolutionContext resolution{};
  constexpr std::size_t kUnusedSelection = 8;
  fixture.Prepare(kUnusedSelection, amount, pending);
  fixture.changed.weapon_pp_change = Half(pending);
  fixture.changed.weapon_dp_change = Half(pending);
  fixture.changed.risk_change = pending;
  auto expected = fixture.changed;
  // Equipment PP and DP stay halfwords; risk is 32-bit.
  const auto value =
      battle::ClampHalfword(std::int64_t{Half(pending)} + amount);
  if (resource == 0) {
    expected.weapon_pp_change = value;
    expected.weapon_pp_effect = 2;
  } else if (resource == 1) {
    expected.weapon_dp_change = value;
    expected.weapon_dp_effect = 2;
  } else if (amount != 0) {
    expected.risk_change = Sum(pending, amount);
    expected.risk_effect = 2;
  }
  handler(&fixture.input, fixture.expected_source, &fixture.hit, 1,
          fixture.execute, resolution);
  CHECK(fixture.arguments_match);
  CHECK(fixture.calls == 1);
  CHECK(Typed(fixture.hit) == Typed(expected));
}

void CheckResourceRecovery(unsigned resource) {
  RecoveryFixture fixture;
  VS::Battle::statCalculators[1] = RecoveryCalculator;
  constexpr std::array<Handler, 3> kHandlers{battle::QueueLiveWeaponPpRecovery,
                                             battle::QueueLiveWeaponDpRecovery,
                                             battle::QueueLiveRiskRecovery};
  constexpr std::array<std::uint32_t, 3> kAddresses{0x80084EEC, 0x80084F40,
                                                    0x80084F94};
  const auto handler =
      Relocated(kAddresses.at(resource), kHandlers.at(resource));
  for (const auto amount : {-32768, -1, 0, 1, 32767}) {
    for (const auto pending : PendingAmounts()) {
      for (const int execute : {0, -1, 1}) {
        fixture.index = 1;
        fixture.execute = execute;
        CheckResourceRecoverySample(fixture, handler, resource, amount,
                                    pending);
      }
    }
  }
}
TEST_CASE("F00500 restores PP after calculation saturating the halfword",
          "[resource-dispatch][F00500]") {
  CheckResourceRecovery(0);
}
TEST_CASE("F00501 restores weapon DP without touching limb or PP neighbors",
          "[resource-dispatch][F00501]") {
  CheckResourceRecovery(1);
}
TEST_CASE("F00502 leaves zero risk recovery and its mode unchanged",
          "[resource-dispatch][F00502]") {
  CheckResourceRecovery(2);
}
TEST_CASE("F00503 reserved original selector relocates to VOID refusal",
          "[resource-dispatch][F00503]") {
  LiveFixture fixture;
  CHECK(Relocated(0x80084FF0, battle::RejectLiveEffectSelector) ==
        battle::RejectLiveEffectSelector);
}
TEST_CASE("F00504 reserved original selector relocates to VOID refusal",
          "[resource-dispatch][F00504]") {
  LiveFixture fixture;
  CHECK(Relocated(0x80084FF8, battle::RejectLiveEffectSelector) ==
        battle::RejectLiveEffectSelector);
}
TEST_CASE("F00505 reserved original selector relocates to VOID refusal",
          "[resource-dispatch][F00505]") {
  LiveFixture fixture;
  CHECK(Relocated(0x80085000, battle::RejectLiveEffectSelector) ==
        battle::RejectLiveEffectSelector);
}
}  // namespace
