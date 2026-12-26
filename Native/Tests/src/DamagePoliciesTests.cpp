#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamagePolicies.hpp"
#include "Battle/DamagePoliciesLive.hpp"
#include "Battle/Hit.hpp"
#include "Battle/StatValues.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Items/EquipmentLive.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"

using VS::Battle::ActionState;

namespace {
namespace b = VS::Battle;
using Category = VS::Content::ActionCategoryPolicy;
using Vitals = std::array<b::StatFactorVital, 6>;
using Amounts = std::array<b::StatValue, 6>;
using Loss = std::array<std::int16_t, 8>;
using Gems = std::array<VS::Items::EquipmentPart, 3>;
constexpr b::StatValue kStaleHp = 32767;
constexpr std::int16_t kStaleDp = -13570;
std::int16_t LowHalf(int value) {
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}
struct Fixture {
  b::ResolutionContext resolution{};
  decltype(VS::Battle::actors) saved = VS::Battle::actors;
  decltype(VS::Battle::statCalculators) saved_callbacks =
      VS::Battle::statCalculators;
  ActionState* saved_state = VS::Battle::actionState;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  VS::Content::ActionRule action;
  VS::Battle::HitResult hit{};
  Fixture() {
    std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
              nullptr);
    VS::Battle::actors[40] = &actor;
    actor.stats = &stats;
    stats.actor_id = 255;
    hit.target.target_actor = 40;
    hit.targets_position = 1;
    VS::Battle::actionState = nullptr;
    resolution.limb_armor_dp_loss.resize(8);
    for (int i = 0; i < 8; ++i) {
      resolution.limb_armor_dp_loss[i] = static_cast<std::int16_t>(200 + i);
    }
    for (auto& limb : hit.limbs) limb.effects = {kStaleHp, kStaleDp};
  }
  ~Fixture() {
    std::copy(saved.begin(), saved.end(), VS::Battle::actors.begin());
    std::copy(saved_callbacks.begin(), saved_callbacks.end(),
              VS::Battle::statCalculators.begin());
    VS::Battle::actionState = saved_state;
  }
};
void CheckBinding(std::uint32_t address, void* function) {
  const auto symbols = VS::Content::ModuleSymbols();
  const auto entry =
      std::ranges::find(symbols, address, &VS::Content::ModuleSymbol::address);
  REQUIRE(entry != symbols.end());
  CHECK(entry->target == function);
}
void RelocateTable() {
  const auto tables = VS::Content::ModulePointerTables();
  const auto table = std::ranges::find(
      tables, reinterpret_cast<void**>(VS::Battle::statCalculators.data()),
      &VS::Content::ModulePointerTable::target);
  REQUIRE(table != tables.end());
  const std::filesystem::path root = "Native\\data";
  if (!VS::Content::DataStore::OpenShared(root)) {
    SKIP("Extracted Native/data is unavailable");
  }
  auto& store = *VS::Content::DataStore::Get();
  const auto* module = store.Find("BATTLE/BATTLE.PRG");
  REQUIRE(module != nullptr);
  const auto image = store.ReadAll(*module);
  REQUIRE(image.has_value());
  REQUIRE(VS::Content::RelocateModulePointerTable(
      *table, image.value(), VS::Content::ModuleSymbols()));
}
}  // namespace

TEST_CASE("F00394 scans all three slots without stacking or equipment IDs",
          "[damage-policies][F00394]") {
  Gems weapon{}, shield{};
  const auto type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const auto slot = GENERATE(0, 1, 2);
  weapon.at(slot).gem_effects = type == 1 ? 4 : 3;
  CHECK(b::ApplyDamageGemMultiplier(type, 100, weapon, shield) == 105);
  shield.at(slot).gem_effects = type == 1 ? 8 : 7;
  CHECK(b::ApplyDamageGemMultiplier(type, 100, weapon, shield) == 100);
  weapon.fill(weapon.at(slot));
  shield.fill(shield.at(slot));
  CHECK(b::ApplyDamageGemMultiplier(type, 100, weapon, shield) == 100);
  weapon = {};
  CHECK(b::ApplyDamageGemMultiplier(type, 100, weapon, shield) == 95);
}
// The original wrapped the scaled damage at 16 bits; it saturates at 32 (#593).
TEST_CASE("F00394 wrong codes negative truncation and 32-bit range",
          "[damage-policies][F00394]") {
  Gems weapon{}, shield{};
  weapon.at(0).gem_effects = 4;
  shield.at(0).gem_effects = 8;
  CHECK(b::ApplyDamageGemMultiplier(0, -101, weapon, shield) == -101);
  shield = {};
  CHECK(b::ApplyDamageGemMultiplier(1, -101, weapon, shield) == -106);
  CHECK(b::ApplyDamageGemMultiplier(1, 32767, weapon, shield) == 34405);
  CHECK(b::ApplyDamageGemMultiplier(1, -32768, weapon, shield) == -34406);
  CHECK(b::ApplyDamageGemMultiplier(1, 40000, weapon, shield) == 42000);
  CHECK(b::ApplyDamageGemMultiplier(1, std::numeric_limits<int>::max(), weapon,
                                    shield) == std::numeric_limits<int>::max());
  weapon.at(0).gem_effects = 9;
  CHECK(b::ApplyDamageGemMultiplier(1, 100, weapon, shield) == 100);
}
TEST_CASE("F00394 live uses passed stats without actor table or drawn state",
          "[damage-policies][F00394]") {
  Fixture f;
  VS::Battle::ActorStats target{};
  VS::Battle::actors[40] = nullptr;
  f.action.kind = 1;
  f.stats.weapon.gems[2].gem_effects = 4;
  target.shield.gems[2].gem_effects = 8;
  CHECK(b::LiveApplyDamageGemMultiplier(&f.action, 100, &f.stats, &target) ==
        100);
  target.shield.gems[2].gem_effects = 0;
  target.weapon.gems[0].gem_effects = 8;
  CHECK(b::LiveApplyDamageGemMultiplier(&f.action, 100, &f.stats, &target) ==
        105);
  CheckBinding(0x8007FE5C,
               reinterpret_cast<void*>(b::LiveApplyDamageGemMultiplier));
}

TEST_CASE("F00396 all categories and active signed maximum masks",
          "[damage-policies][F00396]") {
  const auto category = GENERATE(Catch::Generators::range(0, 16));
  const auto mask = GENERATE(Catch::Generators::range(0, 64));
  Vitals vitals{};
  Amounts hp{};
  hp.fill(32760);
  Loss dp{};
  dp.fill(-123);
  std::array<std::uint8_t, 6> splash{0, 100, 128, 255, 50, 1};
  int active = 0;
  for (int i = 0; i < 6; ++i) {
    if ((mask & (1 << i)) != 0) {
      vitals.at(i).maximum = (i & 1) != 0 ? -1 : 1;
      ++active;
    }
  }
  REQUIRE(b::DistributeHitLimbDamage(static_cast<Category>(category), 3, -101,
                                     vitals, splash, hp, dp));
  for (int i = 0; i < 6; ++i) {
    int share = 0;
    if (category <= 4 && vitals.at(i).maximum != 0) share = -101 / active;
    if (category == 5 || category == 7 || category == 14) {
      share = -101 * splash.at(i) / 100;
    }
    if ((category == 6 || category == 8 || category == 11 || category == 12) &&
        i == 3) {
      share = -101;
    }
    CHECK(dp.at(i) == share);
    CHECK(hp.at(i) == 32760 + share);
  }
  CHECK(dp.at(6) == -123);
  CHECK(dp.at(7) == -123);
}
// Armor DP stays 16-bit and saturates; limb HP is 32-bit (#593).
TEST_CASE("F00396 splash unsigned percentages saturate the selected limb DP",
          "[damage-policies][F00396]") {
  const auto limb = GENERATE(0, 1, 2, 3, 4, 5);
  const auto percent = GENERATE(0, 100, 128, 255);
  const auto amount = GENERATE(-32768, -101, 32767, 40000);
  std::array<std::uint8_t, 6> splash{};
  splash.fill(static_cast<std::uint8_t>(percent));
  Amounts hp{};
  hp.fill(32767);
  Loss dp{};
  REQUIRE(b::DistributeHitLimbDamage(Category::kDirectLimbIncludingUser, limb,
                                     amount, {}, splash, hp, dp));
  const auto share = amount * percent / 100;
  CHECK(dp.at(limb) == b::ClampHalfword(share));
  CHECK(hp.at(limb) == 32767 + share);
  REQUIRE(b::DistributeHitLimbDamage(Category::kGroundAreaLimbIncludingUser,
                                     limb, amount, {}, {}, hp, dp));
  CHECK(dp.at(limb) == b::ClampHalfword(amount));
}
TEST_CASE("F00396 only used indices and stats are required",
          "[damage-policies][F00396]") {
  Amounts hp{};
  Loss dp{};
  Vitals vitals{};
  const auto limb = GENERATE(-128, -1, 6, 127);
  CHECK(b::DistributeHitLimbDamage(Category::kEnvironment, limb, 100, vitals,
                                   {}, hp, dp));
  CHECK(
      b::DistributeHitLimbDamage(Category::kUnused, limb, 100, {}, {}, hp, dp));
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kEnvironment, 0, 100, {}, {},
                                         hp, dp));
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kDirectLimbIncludingUser,
                                         limb, 100, {}, {}, hp, dp));
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kGroundAreaLimbIncludingUser,
                                         limb, 100, {}, {}, hp, dp));
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kDirectLimbIncludingUser, 0,
                                         100, {}, {}, hp, dp));
}
TEST_CASE("F00396 live unused stats stay null and neighboring DP stays intact",
          "[damage-policies][F00396]") {
  Fixture f;
  const auto category = GENERATE(6, 8, 9, 10, 11, 12, 13, 15);
  f.action.category.policy = static_cast<Category>(category);
  f.actor.stats = nullptr;
  const bool selected =
      category == 6 || category == 8 || category == 11 || category == 12;
  f.hit.target.target_limb = selected ? 5 : -128;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 2, f.resolution);
  for (int i = 0; i < 6; ++i) {
    CHECK(f.hit.limbs[i].effects.hp_change ==
          (selected && i == 5 ? kStaleHp + 2 : kStaleHp));
    CHECK(f.hit.limbs[i].effects.armor_dp_change == kStaleDp);
    CHECK(f.resolution.limb_armor_dp_loss[i] == (selected && i == 5 ? 2 : 0));
  }
  CHECK(f.resolution.limb_armor_dp_loss[6] == 206);
  CHECK(f.resolution.limb_armor_dp_loss[7] == 207);
  CheckBinding(0x80080000,
               reinterpret_cast<void*>(b::LiveDistributeHitLimbDamage));
}
TEST_CASE("F00396 live splash selects each unsigned row ignoring position",
          "[damage-policies][F00396]") {
  Fixture f;
  const auto limb = GENERATE(0, 1, 2, 3, 4, 5);
  f.action.category.policy = Category::kDirectLimbOrObject;
  f.hit.target.target_limb = limb;
  f.stats.dp_splash[limb][2] = static_cast<char>(255);
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 32767, f.resolution);
  CHECK(f.resolution.limb_armor_dp_loss[2] == 32767);
  CHECK(f.hit.limbs[2].effects.hp_change == kStaleHp + 32767 * 255 / 100);
  CHECK(f.hit.limbs[2].effects.armor_dp_change == kStaleDp);
  CHECK(f.resolution.limb_armor_dp_loss[7] == 207);
}
TEST_CASE("F00396 live even shares count signed maxima and ignore limb",
          "[damage-policies][F00396]") {
  Fixture f;
  f.action.category.policy = Category::kGroundArea;
  f.hit.target.target_limb = -128;
  f.stats.limbs[0].max_hp = -100;
  f.stats.limbs[4].max_hp = 100;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 101, f.resolution);
  CHECK(f.resolution.limb_armor_dp_loss[0] == 50);
  CHECK(f.resolution.limb_armor_dp_loss[4] == 50);
  CHECK(f.resolution.limb_armor_dp_loss[2] == 0);
  CHECK(f.hit.limbs[0].effects.hp_change == kStaleHp + 50);
  CHECK(f.hit.limbs[2].effects.hp_change == kStaleHp);
  f.stats.limbs[0].max_hp = 0;
  f.stats.limbs[4].max_hp = 0;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 101, f.resolution);
  CHECK(f.resolution.limb_armor_dp_loss[0] == 0);
  CHECK(f.hit.limbs[0].effects.hp_change == kStaleHp + 50);
}

TEST_CASE("F00397 zero and cancelling totals preserve every stale amount",
          "[damage-policies][F00397]") {
  const auto cancellation = GENERATE(false, true);
  Vitals vitals{};
  if (cancellation) {
    vitals.at(0) = {0, 100};
    vitals.at(1) = {200, 100};
  }
  Amounts hp{1, 2, 3, 4, 5, 6};
  Loss dp{10, 20, 30, 40, 50, 60, 70, 80};
  b::DistributeLimbRecovery(-32768, vitals, hp, dp);
  CHECK(hp == Amounts{1, 2, 3, 4, 5, 6});
  CHECK(dp == Loss{10, 20, 30, 40, 50, 60, 70, 80});
}
TEST_CASE("F00397 negative totals include nonzero negative maxima",
          "[damage-policies][F00397]") {
  Vitals vitals{};
  vitals.at(0) = {100, -1};
  vitals.at(2) = {1, 0};
  vitals.at(5) = {50, 49};
  Amounts hp{32767, 2, 3, 4, 5, -32768};
  Loss dp{10, 20, 30, 40, 50, 60, 70, 80};
  b::DistributeLimbRecovery(-101, vitals, hp, dp);
  CHECK(dp == Loss{-100, 20, 30, 40, 50, 0, 70, 80});
  CHECK(hp == Amounts{32567, 2, 3, 4, 5, -32768});
}
// The original wrapped the quotient at 16 bits; DP saturates there and the
// doubled HP share saturates at 32 bits (#593).
TEST_CASE("F00397 saturates large signed quotients and doubled HP shares",
          "[damage-policies][F00397]") {
  Vitals vitals{};
  vitals.at(0) = {-32768, 32767};
  vitals.at(1) = {32767, -32767};
  Amounts hp{};
  Loss dp{};
  const auto amount = GENERATE(-32768, -1, 1, 32767);
  b::DistributeLimbRecovery(amount, vitals, hp, dp);
  const auto first = std::int64_t{amount} * 65535;
  const auto second = std::int64_t{amount} * -65534;
  CHECK(dp.at(0) == b::ClampHalfword(first));
  CHECK(dp.at(1) == b::ClampHalfword(second));
  CHECK(hp.at(0) == b::SaturateStat(first * 2));
  CHECK(hp.at(1) == b::SaturateStat(second * 2));
}
TEST_CASE("F00397 live ignores action and preserves inactive hit neighbors",
          "[damage-policies][F00397]") {
  Fixture f;
  f.hit.target.target_limb = -128;
  f.stats.limbs[2].max_hp = 100;
  f.stats.limbs[2].hp = 50;
  b::LiveDistributeLimbRecovery(nullptr, &f.hit, 32767, f.resolution);
  CHECK(f.resolution.limb_armor_dp_loss[2] == 32767);
  CHECK(f.resolution.limb_armor_dp_loss[0] == 200);
  CHECK(f.resolution.limb_armor_dp_loss[7] == 207);
  CHECK(f.hit.limbs[2].effects.hp_change == kStaleHp + 32767 * 2);
  CHECK(f.hit.limbs[2].effects.armor_dp_change == kStaleDp);
  CHECK(f.hit.limbs[0].effects.hp_change == kStaleHp);
  CheckBinding(0x800801E0,
               reinterpret_cast<void*>(b::LiveDistributeLimbRecovery));
}
TEST_CASE("F00396 equipment wear consumes only the current first six DP losses",
          "[damage-policies][F00396][items]") {
  Fixture f;
  f.stats.actor_id = 40;
  f.actor.weapon_drawn = 1;
  f.stats.weapon.current_dp = 1000;
  f.stats.shield.current_dp = 500;
  for (auto& limb : f.stats.limbs) limb.armor.current_dp = 500;
  f.action.category.policy = Category::kGroundAreaLimbIncludingUser;
  f.hit.target.target_limb = 2;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 100, f.resolution);
  VS::Items::ConsumeLiveHitEquipmentDp(&f.action, &f.stats, &f.stats, 100,
                                       f.resolution);
  CHECK(f.stats.weapon.current_dp == 900);
  CHECK(f.stats.shield.current_dp == 400);
  CHECK(f.stats.limbs[2].armor.current_dp == 400);
  CHECK(f.stats.limbs[0].armor.current_dp == 500);
  CHECK(f.resolution.limb_armor_dp_loss[6] == 206);
}
TEST_CASE(
    "F00397 equipment consumer sees preserved inactive DP from prior damage",
    "[damage-policies][F00397][items]") {
  Fixture f;
  f.stats.actor_id = 40;
  f.actor.weapon_drawn = 1;
  for (auto& limb : f.stats.limbs) limb.armor.current_dp = 500;
  f.action.category.policy = Category::kGroundAreaLimbIncludingUser;
  f.hit.target.target_limb = 2;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 100, f.resolution);
  f.stats.limbs[0].max_hp = 100;
  b::LiveDistributeLimbRecovery(nullptr, &f.hit, 25, f.resolution);
  VS::Items::ConsumeLiveHitEquipmentDp(&f.action, &f.stats, &f.stats, 0,
                                       f.resolution);
  CHECK(f.stats.limbs[0].armor.current_dp == 475);
  CHECK(f.stats.limbs[2].armor.current_dp == 400);
  CHECK(f.stats.limbs[1].armor.current_dp == 500);
  CHECK(f.resolution.limb_armor_dp_loss[7] == 207);
}

TEST_CASE("Native damage and equipment wear reach additional body parts",
          "[damage-policies][dynamic-body-plans][items]") {
  Fixture f;
  const auto count = GENERATE(std::size_t{9}, std::size_t{300});
  f.stats.ResizeBodyParts(count);
  f.stats.actor_id = 40;
  f.actor.weapon_drawn = 1;
  f.stats.limbs.back().armor.current_dp = 500;
  f.action.category.policy = Category::kGroundAreaLimbIncludingUser;
  f.hit.target.target_limb = static_cast<std::int32_t>(count - 1);
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 90, f.resolution);
  REQUIRE(f.hit.limbs.size() == count);
  CHECK(f.hit.limbs.back().effects.hp_change == 90);
  CHECK(f.hit.limbs.front().effects.hp_change == kStaleHp);
  CHECK(f.resolution.limb_armor_dp_loss.back() == 90);
  VS::Items::ConsumeLiveHitEquipmentDp(&f.action, &f.stats, &f.stats, 90,
                                       f.resolution);
  CHECK(f.stats.limbs.back().armor.current_dp == 410);
}

TEST_CASE("Native splash and recovery retain all body-plan shares",
          "[damage-policies][dynamic-body-plans]") {
  Fixture f;
  f.stats.ResizeBodyParts(9);
  f.action.category.policy = Category::kDirectLimbIncludingUser;
  f.hit.target.target_limb = 8;
  f.stats.dp_splash[8][6] = 25;
  f.stats.dp_splash[8][8] = 75;
  b::LiveDistributeHitLimbDamage(&f.action, &f.hit, 100, f.resolution);
  CHECK(f.hit.limbs.at(6).effects.hp_change == 25);
  CHECK(f.hit.limbs.at(8).effects.hp_change == 75);
  f.stats.limbs[8].hp = 80;
  f.stats.limbs[8].max_hp = 100;
  b::LiveDistributeLimbRecovery(nullptr, &f.hit, 10, f.resolution);
  CHECK(f.hit.limbs.at(8).effects.hp_change == 95);
  CHECK(f.resolution.limb_armor_dp_loss.at(6) == 25);
  CHECK(f.resolution.limb_armor_dp_loss.at(8) == 10);
}

TEST_CASE("Body-plan distribution refuses mismatched damage rows",
          "[damage-policies][dynamic-body-plans]") {
  std::vector<b::StatFactorVital> vitals(9, {100, 100});
  std::vector<b::StatValue> hp(9);
  std::vector<std::int16_t> loss(9);
  REQUIRE(b::DistributeHitLimbDamage(Category::kEnvironment, 8, 90, vitals, {},
                                     hp, loss));
  CHECK(hp == std::vector<b::StatValue>(9, 10));
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kDirectLimbIncludingUser, 8,
                                         90, {}, {}, hp, loss));
  loss.resize(6);
  CHECK_FALSE(b::DistributeHitLimbDamage(Category::kGroundAreaLimbIncludingUser,
                                         8, 90, {}, {}, hp, loss));
  CHECK_FALSE(b::DistributeLimbRecovery(90, vitals, hp, loss));
}

// The original read the low halfword; stat values are 32-bit (#593).
TEST_CASE("F00408 last value keeps the full word and ignores callback inputs",
          "[damage-policies][F00408]") {
  VS::Battle::ResolutionContext resolution{};
  Fixture f;
  const auto high = GENERATE(0U, 0x12340000U, 0xFFFF0000U);
  const auto low = GENERATE(0U, 1U, 0x7FFFU, 0x8000U, 0xFFFFU);
  resolution.last_value = high | low;
  const auto expected = std::bit_cast<b::StatValue>(high | low);
  CHECK(b::LastActionStatValue(high | low) == expected);
  CHECK(b::LiveLastActionStatValue(nullptr, nullptr, nullptr, -1, -1,
                                   resolution) == expected);
  CheckBinding(0x80081138, reinterpret_cast<void*>(b::LiveLastActionStatValue));
}
TEST_CASE("F00432 full unsigned last value wraps product before division",
          "[damage-policies][F00432]") {
  VS::Battle::ResolutionContext resolution{};
  Fixture f;
  resolution.last_value = 0x80000001U;
  VS::test_support::AuthorHit(f.action, 0).stat_factor = 2;
  VS::test_support::AuthorHit(f.action, 1).stat_factor = 31;
  CHECK(b::ScaleLastActionStatValue(0x80000001U, 2) == 0);
  CHECK(b::ScaleLastActionStatValue(0xFFFFFFFFU, 31) == -26218);
  CHECK(b::ScaleLastActionStatValue(40000U, 31) == 124000);
  CHECK(b::ScaleLastActionStatValue(0x7FFFFFFFU, 31) ==
        std::numeric_limits<int>::max());
  CHECK(b::LiveScaleLastActionStatValue(&f.action, nullptr, nullptr, 0, -1,
                                        resolution) == 0);
  CHECK(b::LiveScaleLastActionStatValue(&f.action, nullptr, nullptr, 1, -1,
                                        resolution) == -13105);
  CheckBinding(0x8008384C,
               reinterpret_cast<void*>(b::LiveScaleLastActionStatValue));
}
TEST_CASE(
    "F00432 each five bit factor scales both live hit slots independently",
    "[damage-policies][F00432]") {
  VS::Battle::ResolutionContext resolution{};
  Fixture f;
  const auto factor = GENERATE(Catch::Generators::range(0, 32));
  const auto slot = GENERATE(0, 1);
  VS::test_support::AuthorHit(f.action, slot).stat_factor = factor;
  VS::test_support::AuthorHit(f.action, 1 - slot).stat_factor = 31 - factor;
  resolution.last_value = 0xFFFF8000U;
  const std::uint32_t product = 0xFFFF8000U * factor;
  CHECK(b::LiveScaleLastActionStatValue(&f.action, nullptr, nullptr, slot, 0,
                                        resolution) == LowHalf(product / 10));
}
TEST_CASE("F00434 risk uses target slot and signed half without caps or gates",
          "[damage-policies][F00434]") {
  VS::Battle::ResolutionContext resolution{};
  Fixture f;
  const auto risk = GENERATE(0, 100, 255, 256, 32767, 32768, 65535);
  f.stats.risk = static_cast<std::uint16_t>(risk);
  f.hit.target.target_limb = -128;
  VS::Battle::HitResult source{};
  source.target.target_actor = 255;
  CHECK(b::TargetRisk(risk) == LowHalf(risk));
  CHECK(b::LiveTargetRisk(nullptr, &source, &f.hit, -1, -1, resolution) ==
        LowHalf(risk));
  CheckBinding(0x800838BC, reinterpret_cast<void*>(b::LiveTargetRisk));
}
TEST_CASE("C6 stat callbacks keep the 32-bit ABI in the relocated table",
          "[damage-policies][F00408][F00432][F00434]") {
  VS::Battle::ResolutionContext resolution{};
  Fixture f;
  RelocateTable();
  const std::array callbacks{b::LiveLastActionStatValue,
                             b::LiveScaleLastActionStatValue,
                             b::LiveTargetRisk};
  resolution.last_value = 0xFFFF8000U;
  VS::test_support::AuthorHit(f.action, 1).stat_factor = 3;
  f.stats.risk = 65535;
  constexpr std::array kExpected{-32768, 29491, -1};
  for (std::size_t i = 0; i < callbacks.size(); ++i) {
    const auto slot =
        std::find(std::begin(VS::Battle::statCalculators),
                  std::end(VS::Battle::statCalculators), callbacks.at(i));
    REQUIRE(slot != std::end(VS::Battle::statCalculators));
    CHECK((*slot)(&f.action, nullptr, &f.hit, 1, -1, resolution) ==
          kExpected.at(i));
  }
}
