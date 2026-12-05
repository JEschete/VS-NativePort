#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Ai/FrameUpdate.hpp"

namespace {
using VS::Battle::Ai::ActorAiFrame;
using VS::Battle::Ai::FrameUpdateResult;

class RecordingFrame final : public ActorAiFrame {
 public:
  bool tile_flags = true;
  bool room_and_actors = true;
  std::uint32_t mask = 0;
  std::uint32_t target = 0;
  std::vector<std::string> calls;

  [[nodiscard]] bool HasTileFlags() const override { return tile_flags; }
  [[nodiscard]] bool HasRoomAndActors() const override {
    return room_and_actors;
  }
  void CacheWorkingState() override { calls.emplace_back("cache"); }
  [[nodiscard]] std::uint32_t AttributeActorMask() const override {
    return mask;
  }
  [[nodiscard]] std::uint32_t PerceptionTarget() const override {
    return target;
  }
  void SetPerceptionTarget(std::uint32_t value) override {
    calls.push_back("target=" + std::to_string(value));
    target = value;
  }
  void UpdatePerception() override { calls.emplace_back("perception"); }
  void UpdateDecisions() override { calls.emplace_back("decisions"); }
  void AnimateEngagement() override { calls.emplace_back("engagement"); }
  void SaveRandomState() override { calls.emplace_back("random"); }
};
}  // namespace

TEST_CASE("Frame update ticks decision timers down to zero",
          "[ai][frame-update]") {
  VS::Battle::Ai::DecisionTimers timers{2, 0};
  VS::Battle::Ai::TickActorDecisionTimers(timers);
  CHECK(timers.decision_delay == 1);
  CHECK(timers.min_action_delay == 0);
  timers = {0, 1};
  VS::Battle::Ai::TickActorDecisionTimers(timers);
  CHECK(timers.decision_delay == 0);
  CHECK(timers.min_action_delay == 0);
}

TEST_CASE("Frame update selects locomotion from the folded flags",
          "[ai][frame-update]") {
  const auto mode = [](std::uint16_t flags) {
    VS::Battle::Ai::LocomotionState state{flags, 0xFFFF, 9};
    VS::Battle::Ai::InitializeActorLocomotionMode(state);
    return state;
  };
  CHECK(mode(0x0000).mode == 0);
  CHECK(mode(0x0000).movement_flags == 0);
  CHECK(mode(0x0010).mode == 1);
  CHECK(mode(0x2000).mode == 1);
  CHECK(mode(0x0800).mode == 2);
  CHECK(mode(0x0838).mode == 1);
  const auto folded = mode(0x1203);
  CHECK(folded.movement_flags == (0x1203 | 0x12));
  CHECK(folded.locomotion_flags == 0x1203);
  CHECK(folded.mode == 1);
}

TEST_CASE("Frame update packs vertical steps as the original byte pair",
          "[ai][frame-update]") {
  const auto steps = [](int walk, int run) {
    VS::Battle::Ai::VerticalMovementSteps result;
    VS::Battle::Ai::SetActorVerticalMovementSteps(result, walk, run);
    return result;
  };
  auto packed = steps(8, 12);
  CHECK(packed.walk_step == 8);
  CHECK(packed.run_step == 12);
  CHECK(packed.max_range == 12);
  packed = steps(16, 6);
  CHECK(packed.max_range == 16);
  // A walk step above a byte carries into the run byte, as the packed store.
  packed = steps(0x1FF, 2);
  CHECK(packed.walk_step == 0xFF);
  CHECK(packed.run_step == 3);
  CHECK(packed.max_range == 0xFF);
  packed = steps(-1, 4);
  CHECK(packed.max_range == 4);
}

TEST_CASE("Frame update rotates the second perception target",
          "[ai][frame-update]") {
  using VS::Battle::Ai::NextPerceptionTarget;
  CHECK(NextPerceptionTarget(0, 7) == 0);
  CHECK(NextPerceptionTarget(0x10000, 7) == 0);
  CHECK(NextPerceptionTarget(0b1010, 1) == 3);
  CHECK(NextPerceptionTarget(0b1010, 3) == 1);
  CHECK(NextPerceptionTarget(0b0100, 2) == 2);
  CHECK(NextPerceptionTarget(0x8001, 0x2F) == 0);
}

TEST_CASE("Frame update packs the room extent little-endian",
          "[ai][frame-update]") {
  CHECK(VS::Battle::Ai::PackRoomBounds({0x20, 0x18, 0x00, 0x00}) == 0x1820u);
  CHECK(VS::Battle::Ai::PackRoomBounds({1, 2, 3, 4}) == 0x04030201u);
}

TEST_CASE("Frame update caches the room working-state window",
          "[ai][frame-update]") {
  using VS::Battle::Ai::CacheActorAiWorkingState;
  using VS::Battle::Ai::kTerrainRegionCells;
  using VS::Battle::Ai::WorkingStateSource;
  const auto bare = CacheActorAiWorkingState(WorkingStateSource{});
  CHECK_FALSE(bare.terrain_regions.has_value());
  CHECK(bare.room_bounds == 0);

  const std::vector<std::uint8_t> directions(0x40, 0x13);
  WorkingStateSource source{
      .blocked_directions = std::span(directions),
      .room_extent = std::array<std::uint8_t, 4>{0x20, 0x18, 0, 0}};
  const auto room = CacheActorAiWorkingState(source);
  CHECK(room.terrain_regions == directions);
  CHECK(room.room_bounds == 0x1820u);

  // A bitmap past the 32x32 grid keeps its first kTerrainRegionCells cells.
  std::vector<std::uint8_t> long_directions(kTerrainRegionCells + 1, 0x40);
  long_directions.back() = 0x01;
  source.blocked_directions = std::span<const std::uint8_t>(long_directions);
  CHECK(CacheActorAiWorkingState(source).terrain_regions ==
        std::vector<std::uint8_t>(kTerrainRegionCells, 0x40));
}

TEST_CASE("Frame update runs the AI stages in order", "[ai][frame-update]") {
  RecordingFrame frame;
  frame.mask = 0b1000'0010;
  frame.target = 1;
  CHECK(VS::Battle::Ai::RunActorAiUpdateStages(frame) ==
        FrameUpdateResult::kUpdated);
  CHECK(frame.calls == std::vector<std::string>{"cache", "target=7",
                                                "perception", "decisions",
                                                "engagement", "random"});
}

TEST_CASE(
    "Frame update skips a frame without a room map and refuses one "
    "without a room or actors",
    "[ai][frame-update]") {
  RecordingFrame frame;
  frame.tile_flags = false;
  frame.room_and_actors = false;
  CHECK(VS::Battle::Ai::RunActorAiUpdateStages(frame) ==
        FrameUpdateResult::kNoRoomMap);
  CHECK(frame.calls.empty());
  frame.tile_flags = true;
  CHECK(VS::Battle::Ai::RunActorAiUpdateStages(frame) ==
        FrameUpdateResult::kMissingRoomOrActors);
  CHECK(frame.calls.empty());
}
