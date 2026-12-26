// Hand-maintained tests for the typed AI condition snapshot (#247).
#include <array>
#include <cstring>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Actor.hpp"
#include "Battle/Ai/ConditionSnapshot.hpp"
#include "Battle/Ai/ConditionSnapshotBinding.hpp"
#include "Battle/Damage.hpp"
#include "Content/ModuleData.hpp"
#include "Legacy/Psx.hpp"

namespace {
struct StoredCondition {
  int actor_id;
  VS::Battle::Ai::ActorCondition condition;
};

class RecordingTable final : public VS::Battle::Ai::ActorConditionTable {
 public:
  bool StoreActorCondition(
      int actor_id, const VS::Battle::Ai::ActorCondition& condition) override {
    stored.push_back({actor_id, condition});
    return true;
  }
  std::vector<StoredCondition> stored;
};
}  // namespace

TEST_CASE("Condition snapshots store each reading in list order",
          "[ai][condition][condition-snapshot]") {
  using VS::Battle::Ai::ActorCondition;
  const ActorCondition wounded{20, 100, 15, 60, 0x1040u, 10, 40, 30, 60};
  const ActorCondition fresh{120, 120, 0, 0, 0x1001u, 0, 0, 0, 0};
  const std::array<VS::Battle::Ai::ActorConditionReading, 2> readings{{
      {5, fresh},
      {2, wounded},
  }};
  RecordingTable table;
  VS::Battle::Ai::CaptureActorConditionTable(readings, table);
  REQUIRE(table.stored.size() == 2);
  CHECK(table.stored[0].actor_id == 5);
  CHECK(table.stored[0].condition == fresh);
  CHECK(table.stored[1].actor_id == 2);
  CHECK(table.stored[1].condition == wounded);
}

TEST_CASE("An empty actor list leaves the condition table untouched",
          "[ai][condition][condition-snapshot]") {
  RecordingTable table;
  VS::Battle::Ai::CaptureActorConditionTable({}, table);
  CHECK(table.stored.empty());
}

TEST_CASE("The promoted condition snapshot has no original module address",
          "[ai][condition][condition-snapshot]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800DC424u) == nullptr);
}

TEST_CASE("The planner-row binding writes only listed actors' rows",
          "[ai][condition][condition-snapshot]") {
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  actor.id = VS::Battle::Ai::kBattleActorSlotCount - 1;
  actor.stats = &stats;
  stats.current_hp = 7;
  stats.max_hp = 9;
  stats.statuses = 1 << 3;
  stats.weapon.current_dp = 40000;
  stats.weapon.max_dp = 65535;
  stats.shield.max_dp = 50;
  std::array<VS::Battle::Ai::ActionTiming,
             VS::Battle::Ai::kBattleActorSlotCount>
      rows{};
  std::memset(rows.data(), 0xA5, sizeof rows);
  VS::Battle::Actor* saved = VS::Battle::actors[0];
  VS::Battle::actors[0] = &actor;
  VS::Battle::Ai::CaptureBattleActorConditions(rows);
  VS::Battle::actors[0] = saved;
  const VS::Battle::Ai::ActionTiming& row = rows.back();
  CHECK(row.actor_id == 15u);
  CHECK(row.reserved0_bit4 == 0u);
  CHECK(row.hp == 7);
  CHECK(row.max_hp == 9);
  CHECK(row.statuses == 8u);
  CHECK(row.weapon_dp == 40000);
  CHECK(row.weapon_max_dp == 65535);
  CHECK(row.shield_max_dp == 50);
  CHECK(rows[0].statuses == 0xA5A5A5A5u);
}
