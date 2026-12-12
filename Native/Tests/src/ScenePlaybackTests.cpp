#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "CombatLab/Trace.hpp"

namespace {
using VS::combat_lab::SceneExpectation;
using VS::combat_lab::SceneTrial;

nlohmann::json ExpectedScene() {
  return {{"events", {80, 82, 81}},
          {"return_zone", 12},
          {"return_room", 0},
          {"preconditions",
           "Source-backed component; boss victory not established"},
          {"confirm_dialogue", true}};
}

nlohmann::json ExpectedEnding() {
  auto value = ExpectedScene();
  value.erase("return_zone");
  value.erase("return_room");
  value["terminal"] = "ending_to_title";
  return value;
}

VS::Game::EncounterState ReadyState() {
  VS::Game::EncounterState state;
  state.ready = true;
  state.zone = 12;
  state.room = 0;
  state.control_mode = 1;
  return state;
}

nlohmann::json Event(int id, int phase = 4) {
  return {{"available", true},
          {"event",
           {{"id", id},
            {"source", 0},
            {"phase", phase},
            {"skip_state", 0},
            {"forced_skip", false},
            {"dialogue_waits", {false}}}}};
}

SceneTrial Trial() {
  return SceneTrial(VS::combat_lab::DecodeSceneExpectation(ExpectedScene()));
}

void PlayExpectedEvents(SceneTrial& trial) {
  const auto state = ReadyState();
  trial.Observe(state, Event(80), 1);
  trial.Observe(state, Event(82), 2);
  trial.Observe(state, Event(81), 3);
}
}  // namespace

namespace {
void BreakSceneExpectation(nlohmann::json& value) {
  SECTION("empty events") { value["events"] = nlohmann::json::array(); }
  SECTION("unknown option") { value["force_flags"] = true; }
  SECTION("boolean ID") { value["events"] = {true}; }
  SECTION("out of range ID") { value["events"] = {32768}; }
  SECTION("invalid source") { value["event_source"] = 3; }
  SECTION("negative external ID") { value["events"] = {-1}; }
  SECTION("overflowing room") { value["return_room"] = 2147483648LL; }
  SECTION("negative room") { value["return_room"] = -1; }
  SECTION("boolean zone") { value["return_zone"] = true; }
  SECTION("undocumented conditions") { value["preconditions"] = ""; }
  SECTION("unpaired event room") { value["event_room"] = 3; }
  SECTION("negative event zone") {
    value["event_zone"] = -1;
    value["event_room"] = 0;
  }
}
}  // namespace

TEST_CASE(
    "Scene expectations require explicit source conditions and native IDs",
    "[scenes][playback]") {
  auto value = ExpectedScene();
  SECTION("valid") {
    const auto decoded = VS::combat_lab::DecodeSceneExpectation(value);
    CHECK(decoded.events == std::vector<int>{80, 82, 81});
    CHECK(decoded.confirm_dialogue);
  }
  SECTION("invalid") {
    BreakSceneExpectation(value);
    CHECK_THROWS_AS(VS::combat_lab::DecodeSceneExpectation(value),
                    std::runtime_error);
  }
}

TEST_CASE(
    "Scene acceptance requires ordered events and the full control interval",
    "[scenes][playback]") {
  auto trial = Trial();
  PlayExpectedEvents(trial);
  trial.Observe(ReadyState(), Event(81, 0), 4);
  trial.Observe(ReadyState(), Event(81, 0), 123);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Input(124) == 0);
  trial.Observe(ReadyState(), Event(81, 0), 124);
  CHECK(trial.Result().at("status") == "passed");
  CHECK(trial.Result().at("observed_events") == nlohmann::json({80, 82, 81}));
  CHECK(trial.Result().at("control_tick") == 4);
  CHECK(trial.Result().at("passed_tick") == 124);
  CHECK(trial.Result().at("campaign_progression") == "not_established");
  CHECK_FALSE(trial.Result().contains("control_probe"));
}

namespace {
SceneTrial InterruptedTrial(std::uint64_t tick) {
  auto value = ExpectedScene();
  value["interrupt_tick"] = tick;
  return SceneTrial(VS::combat_lab::DecodeSceneExpectation(value));
}
}  // namespace

TEST_CASE("Scene interruptions are positive ticks on room-return scenes",
          "[scenes][playback][scene-interrupt]") {
  auto value = ExpectedScene();
  SECTION("valid") {
    value["interrupt_tick"] = 3000;
    const auto decoded = VS::combat_lab::DecodeSceneExpectation(value);
    CHECK(decoded.interrupt_tick == 3000U);
  }
  SECTION("invalid") {
    SECTION("zero") { value["interrupt_tick"] = 0; }
    SECTION("negative") { value["interrupt_tick"] = -1; }
    SECTION("boolean") { value["interrupt_tick"] = true; }
    SECTION("terminal scene") {
      value = ExpectedEnding();
      value["interrupt_tick"] = 3000;
    }
    CHECK_THROWS_AS(VS::combat_lab::DecodeSceneExpectation(value),
                    std::runtime_error);
  }
}

TEST_CASE("Scheduled interruptions stop a started scene",
          "[scenes][playback][scene-interrupt]") {
  auto trial = InterruptedTrial(10);
  PlayExpectedEvents(trial);
  CHECK_FALSE(trial.Finished());
  trial.Observe(ReadyState(), Event(81, 0), 10);
  const auto result = trial.Result();
  CHECK(result.at("status") == "interrupted");
  CHECK(result.at("interrupted_tick") == 10);
  CHECK(result.at("coverage") == "scene_playback_interruption");
  CHECK(trial.Input(11) == 0);
}

TEST_CASE("Scheduled interruptions never pass a scene outside its playback",
          "[scenes][playback][scene-interrupt]") {
  SECTION("before the starting event") {
    auto trial = InterruptedTrial(2);
    trial.Observe(ReadyState(), Event(80, 3), 2);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("after the scene completed") {
    auto trial = InterruptedTrial(500);
    PlayExpectedEvents(trial);
    trial.Observe(ReadyState(), Event(81, 0), 4);
    trial.Observe(ReadyState(), Event(81, 0), 124);
    CHECK(trial.Result().at("status") == "failed");
    CHECK(trial.Result().at("interrupted_tick").is_null());
  }
}

TEST_CASE("Scene endings accept only an explicit terminal contract",
          "[scenes][playback][ending-goal]") {
  auto value = ExpectedEnding();
  SECTION("valid") {
    const auto expected = VS::combat_lab::DecodeSceneExpectation(value);
    CHECK(expected.ending_to_title);
  }
  SECTION("invalid") {
    SECTION("unknown terminal") { value["terminal"] = "any_exit"; }
    SECTION("boolean terminal") { value["terminal"] = true; }
    SECTION("mixed room goal") { value["return_room"] = 0; }
    SECTION("mixed zone goal") { value["return_zone"] = 0; }
    CHECK_THROWS_AS(VS::combat_lab::DecodeSceneExpectation(value),
                    std::runtime_error);
  }
}

TEST_CASE("Ending goals never substitute a field-control interval",
          "[scenes][playback][ending-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedEnding()));
  PlayExpectedEvents(trial);
  trial.Observe(ReadyState(), Event(81, 0), 4);
  trial.Observe(ReadyState(), Event(81, 0), 124);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Result().at("control_tick").is_null());
  trial.ObserveEndingReturn(true, false, true, 140);
  CHECK(trial.Result().at("status") == "passed");
  CHECK(trial.Result().at("coverage") == "scene_playback_ending_to_title");
  CHECK(trial.Result().at("passed_tick") == 140);
  CHECK_FALSE(trial.Result().contains("return_zone"));
}

TEST_CASE("Ending acceptance requires completed unskipped native credits",
          "[scenes][playback][ending-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedEnding()));
  PlayExpectedEvents(trial);
  bool credits_finished = true;
  bool credits_skipped = false;
  bool clear_save_pending = true;
  SECTION("credits not finished") { credits_finished = false; }
  SECTION("credits skipped") { credits_skipped = true; }
  SECTION("no clear-save handoff") { clear_save_pending = false; }
  trial.ObserveEndingReturn(credits_finished, credits_skipped,
                            clear_save_pending, 140);
  CHECK(trial.Result().at("status") == "failed");
  CHECK_FALSE(trial.Result().at("reason").get<std::string>().empty());
  CHECK(trial.Result().at("passed_tick") == 0);
}

TEST_CASE("Ending flags cannot replace the expected source events",
          "[scenes][playback][ending-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedEnding()));
  trial.Observe(ReadyState(), Event(80), 1);
  trial.ObserveEndingReturn(true, false, true, 140);
  CHECK(trial.Result().at("status") == "failed");
  CHECK(trial.Result().at("matched_events") == 1);
}

TEST_CASE("Failed or timed-out endings cannot be upgraded by later flags",
          "[scenes][playback][ending-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedEnding()));
  PlayExpectedEvents(trial);
  SECTION("timeout") { trial.Timeout(); }
  SECTION("cancelled") { trial.Fail("cancelled"); }
  SECTION("skipped") {
    auto skipped = Event(81);
    skipped["event"]["forced_skip"] = true;
    trial.Observe(ReadyState(), skipped, 4);
  }
  const auto status = trial.Result().at("status");
  trial.ObserveEndingReturn(true, false, true, 140);
  CHECK(trial.Result().at("status") == status);
  CHECK(trial.Result().at("passed_tick") == 0);
}

TEST_CASE("Ordinary scene goals ignore terminal ending flags",
          "[scenes][playback][ending-goal]") {
  auto trial = Trial();
  PlayExpectedEvents(trial);
  trial.ObserveEndingReturn(true, false, true, 140);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Result().at("coverage") == "scene_playback_control");
  CHECK_FALSE(trial.Result().contains("terminal"));
}

namespace {
nlohmann::json ExpectedAttract() {
  auto value = ExpectedEnding();
  value["terminal"] = "attract_to_title";
  value["confirm_dialogue"] = false;
  return value;
}

nlohmann::json AttractSetup() {
  return {{"version", 1},
          {"zone", 20},
          {"room", 0},
          {"seed", 1},
          {"player", {{"x", 4}, {"z", 2}, {"facing", 2}, {"surface", 0}}},
          {"enemies", nlohmann::json::array()},
          {"room_events", "production"},
          {"attract_demo", 3}};
}
}  // namespace

namespace {
void BreakAttractSetup(nlohmann::json& setup) {
  SECTION("unknown cause") { setup["attract_demo"] = 0; }
  SECTION("boolean cause") { setup["attract_demo"] = true; }
  SECTION("wrong door") { setup["zone"] = 21; }
  SECTION("other cause door") { setup["attract_demo"] = 4; }
  SECTION("moved entry") { setup["player"]["x"] = 0; }
  SECTION("turned entry") { setup["player"]["facing"] = 0; }
  SECTION("other surface") { setup["player"]["surface"] = 1; }
  SECTION("isolated room") { setup["room_events"] = "isolated"; }
  SECTION("granted kit") { setup["ashley_profile"] = "post-prologue"; }
  SECTION("stat assist") { setup["ashley_stats"] = {{"max_hp", 999}}; }
  SECTION("direct event") { setup["external_event"] = 20; }
  SECTION("story progress") { setup["story_progress"] = 1; }
  SECTION("clear count") { setup["clear_count"] = 1; }
  SECTION("crossed puzzles") { setup["crossed_puzzles"] = {223}; }
  SECTION("inherited music") { setup["inherited_music"] = 16; }
}
}  // namespace

TEST_CASE("Attract demos accept only the original title-timeout start",
          "[scenes][playback][attract-goal]") {
  auto setup = AttractSetup();
  SECTION("valid cutscene 1") {
    const auto decoded = VS::combat_lab::DecodeSetup(setup);
    CHECK(decoded.attract_demo == 3);
    CHECK(VS::combat_lab::EncodeSetup(decoded).at("attract_demo") == 3);
  }
  SECTION("valid cutscene 2") {
    setup["attract_demo"] = 4;
    setup["zone"] = 2;
    setup["room"] = 1;
    CHECK(VS::combat_lab::DecodeSetup(setup).attract_demo == 4);
  }
  SECTION("legacy position keys") {
    setup["player"] = {{"x", 4}, {"z", 2}, {"elevation", 2}, {"direction", 0}};
    CHECK(VS::combat_lab::DecodeSetup(setup).attract_demo == 3);
  }
  SECTION("invalid") {
    BreakAttractSetup(setup);
    CHECK_THROWS_AS(VS::combat_lab::DecodeSetup(setup), std::runtime_error);
  }
}

TEST_CASE("Attract terminals reject dialogue confirmation",
          "[scenes][playback][attract-goal]") {
  auto value = ExpectedAttract();
  CHECK(VS::combat_lab::DecodeSceneExpectation(value).attract_to_title);
  value["confirm_dialogue"] = true;
  CHECK_THROWS_AS(VS::combat_lab::DecodeSceneExpectation(value),
                  std::runtime_error);
}

namespace {
void CheckAttractReturnFailures(SceneTrial& trial) {
  SECTION("ending handoff") {
    trial.ObserveAttractReturn(3, true, true, 140);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("ordinary entry mode") {
    trial.ObserveAttractReturn(0, false, false, 140);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("button interrupt") {
    auto pressed = ReadyState();
    pressed.native_pressed = 0x20;
    trial.Observe(pressed, Event(81, 0), 130);
    CHECK(trial.Result().at("status") == "failed");
    trial.ObserveAttractReturn(3, false, false, 140);
    CHECK(trial.Result().at("status") == "failed");
  }
}
}  // namespace

TEST_CASE("Attract demos pass only on an unpressed native title return",
          "[scenes][playback][attract-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedAttract()));
  PlayExpectedEvents(trial);
  trial.Observe(ReadyState(), Event(81, 0), 124);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Input(120) == 0);
  SECTION("passes") {
    trial.ObserveAttractReturn(3, false, false, 140);
    CHECK(trial.Result().at("status") == "passed");
    CHECK(trial.Result().at("coverage") == "scene_playback_attract_to_title");
    CHECK(trial.Result().at("terminal").at("entry_mode") == 3);
    CHECK(trial.Result().at("passed_tick") == 140);
  }
  CheckAttractReturnFailures(trial);
  SECTION("ending observer ignored") {
    trial.ObserveEndingReturn(true, false, true, 140);
    CHECK_FALSE(trial.Finished());
  }
}

TEST_CASE("Attract returns cannot replace the expected source events",
          "[scenes][playback][attract-goal]") {
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(ExpectedAttract()));
  trial.Observe(ReadyState(), Event(80), 1);
  trial.ObserveAttractReturn(3, false, false, 140);
  CHECK(trial.Result().at("status") == "failed");
  CHECK(trial.Result().at("matched_events") == 1);
}

TEST_CASE("Field-control goals ignore attract returns",
          "[scenes][playback][attract-goal]") {
  auto trial = Trial();
  PlayExpectedEvents(trial);
  trial.ObserveAttractReturn(3, false, false, 140);
  CHECK_FALSE(trial.Finished());
}

TEST_CASE(
    "Frame budgets and missing handoffs never constitute scene completion",
    "[scenes][playback]") {
  auto trial = Trial();
  SECTION("no scene started") { trial.Observe(ReadyState(), Event(80, 0), 1); }
  SECTION("wrong order") {
    trial.Observe(ReadyState(), Event(82), 1);
    trial.Observe(ReadyState(), Event(80), 2);
    trial.Observe(ReadyState(), Event(81), 3);
  }
  SECTION("scene still active") { PlayExpectedEvents(trial); }
  trial.Timeout();
  CHECK(trial.Result().at("status") == "blocked");
  CHECK_FALSE(trial.Result().at("reason").get<std::string>().empty());
  CHECK(trial.Result().at("passed_tick") == 0);
}

TEST_CASE(
    "Interrupted scene control observation resets the acceptance interval",
    "[scenes][playback]") {
  auto trial = Trial();
  PlayExpectedEvents(trial);
  auto state = ReadyState();
  auto scene = Event(81, 0);
  trial.Observe(state, scene, 4);
  SECTION("loading") { state.ready = false; }
  SECTION("transition") { state.transition = 1; }
  SECTION("control") { state.control_mode = 2; }
  SECTION("wrong room") { state.room = 1; }
  SECTION("wrong zone") { state.zone = 19; }
  SECTION("event") { scene["event"]["phase"] = 4; }
  SECTION("dialogue") { scene["event"]["dialogue_waits"] = {true}; }
  trial.Observe(state, scene, 123);
  CHECK(trial.Result().at("control_tick").is_null());
  trial.Observe(ReadyState(), Event(81, 0), 124);
  trial.Observe(ReadyState(), Event(81, 0), 243);
  CHECK_FALSE(trial.Finished());
  trial.Observe(ReadyState(), Event(81, 0), 244);
  CHECK(trial.Result().at("status") == "passed");
}

namespace {
constexpr int kAshleyX = 100;
constexpr int kAshleyZ = 200;
constexpr unsigned kBattleActionMode = 2;
constexpr unsigned kPostActionMovementMode = 12;
constexpr int kEnemySlot = 2;

VS::Game::EncounterState FieldState(int x = kAshleyX) {
  auto state = ReadyState();
  VS::Game::EncounterActorState ashley;
  ashley.x = x;
  ashley.z = kAshleyZ;
  state.actors.push_back(ashley);
  return state;
}

VS::Game::EncounterState EnemyAction(unsigned mode = kBattleActionMode) {
  auto state = FieldState();
  state.control_mode = mode;
  state.source_actor = kEnemySlot;
  return state;
}

// The hold starts at 4; an enemy acts at 70 and 80; Ashley stands still on
// the unpressed control ticks 81 and 82, which arms the probe.
void InterruptHold(SceneTrial& trial) {
  PlayExpectedEvents(trial);
  trial.Observe(FieldState(), Event(81, 0), 4);
  trial.Observe(EnemyAction(), Event(81, 0), 70);
  trial.Observe(EnemyAction(kPostActionMovementMode), Event(81, 0), 80);
  CHECK(trial.Input(81) == 0);
  trial.Observe(FieldState(), Event(81, 0), 81);
  CHECK(trial.Input(82) == 0);
  trial.Observe(FieldState(), Event(81, 0), 82);
}

// An interruption at 90 clears the hold and its probe; a later non-player
// action cannot reopen the hold, only field control can.
void CheckHoldRestarts(SceneTrial& trial, const VS::Game::EncounterState& state,
                       const nlohmann::json& scene) {
  trial.Observe(state, scene, 90);
  CHECK(trial.Result().at("control_tick").is_null());
  CHECK_FALSE(trial.Result().contains("control_probe"));
  CHECK(trial.Input(95) == 0);
  trial.Observe(EnemyAction(), Event(81, 0), 96);
  CHECK(trial.Result().at("control_tick").is_null());
  trial.Observe(FieldState(), Event(81, 0), 100);
  trial.Observe(FieldState(), Event(81, 0), 220);
  CHECK(trial.Result().at("status") == "passed");
  CHECK(trial.Result().at("control_tick") == 100);
}
}  // namespace

TEST_CASE(
    "Non-player actions require a moved control probe to confirm returned "
    "control",
    "[scenes][playback]") {
  auto trial = Trial();
  InterruptHold(trial);
  CHECK(trial.Result().at("control_tick") == 4);
  CHECK(trial.Input(83) == VS::Input::Up);
  trial.Observe(FieldState(), Event(81, 0), 83);
  // The full interval alone no longer proves player control.
  trial.Observe(FieldState(), Event(81, 0), 124);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Input(125) == VS::Input::Up);
  trial.Observe(FieldState(kAshleyX + 12), Event(81, 0), 125);
  CHECK(trial.Result().at("status") == "passed");
  CHECK(trial.Result().at("passed_tick") == 125);
  CHECK(trial.Result().at("control_probe") ==
        nlohmann::json{{"non_player_action_ticks", 2},
                       {"presses", 2},
                       {"origin", {kAshleyX, 0, kAshleyZ}},
                       {"moved_tick", 125},
                       {"moved_to", {kAshleyX + 12, 0, kAshleyZ}}});
}

TEST_CASE("Control probe tries each direction and fails if Ashley never moves",
          "[scenes][playback]") {
  auto trial = Trial();
  InterruptHold(trial);
  std::vector<std::uint32_t> pressed;
  for (std::uint64_t tick = 83; !trial.Finished(); ++tick) {
    pressed.push_back(trial.Input(tick));
    trial.Observe(FieldState(), Event(81, 0), tick);
  }
  CHECK(trial.Result().at("status") == "failed");
  CHECK(trial.Result().at("reason").get<std::string>().contains("probe"));
  REQUIRE(pressed.size() == SceneTrial::kProbeTicks);
  const auto step = SceneTrial::kProbeDirectionTicks;
  CHECK(pressed[0] == VS::Input::Up);
  CHECK(pressed[step] == VS::Input::Right);
  CHECK(pressed[2 * step] == VS::Input::Down);
  CHECK(pressed[3 * step] == VS::Input::Left);
  CHECK(trial.Input(200) == 0);
}

TEST_CASE("Knockback and settling motion are not control probe movement",
          "[scenes][playback]") {
  auto trial = Trial();
  PlayExpectedEvents(trial);
  trial.Observe(FieldState(), Event(81, 0), 4);
  auto knocked = EnemyAction(kPostActionMovementMode);
  knocked.actors.front().x = kAshleyX + 60;
  trial.Observe(EnemyAction(), Event(81, 0), 70);
  trial.Observe(knocked, Event(81, 0), 80);
  trial.Observe(FieldState(kAshleyX + 60), Event(81, 0), 81);
  trial.Observe(FieldState(kAshleyX + 70), Event(81, 0), 82);
  CHECK(trial.Input(83) == 0);
  trial.Observe(FieldState(kAshleyX + 70), Event(81, 0), 83);
  CHECK(trial.Input(84) == VS::Input::Up);
  trial.Observe(FieldState(kAshleyX + 70), Event(81, 0), 124);
  CHECK_FALSE(trial.Finished());
  CHECK(trial.Result().at("control_probe").at("origin") ==
        nlohmann::json({kAshleyX + 70, 0, kAshleyZ}));
  trial.Observe(FieldState(kAshleyX + 75), Event(81, 0), 125);
  CHECK(trial.Result().at("status") == "passed");
}

TEST_CASE("Non-player actions do not bypass event interruptions",
          "[scenes][playback]") {
  auto trial = Trial();
  InterruptHold(trial);
  auto scene = Event(81, 0);
  SECTION("event") { scene["event"]["phase"] = 4; }
  SECTION("new event") { scene = Event(90); }
  SECTION("dialogue") { scene["event"]["dialogue_waits"] = {true}; }
  CheckHoldRestarts(trial, FieldState(), scene);
}

TEST_CASE("Non-player actions do not bypass field interruptions",
          "[scenes][playback]") {
  auto trial = Trial();
  InterruptHold(trial);
  auto state = FieldState();
  SECTION("wrong room") { state.room = 1; }
  SECTION("transition") { state.transition = 1; }
  SECTION("Ashley acts") { state.control_mode = kBattleActionMode; }
  SECTION("event control") { state = EnemyAction(3); }
  SECTION("enemy action in another room") {
    state = EnemyAction();
    state.room = 1;
  }
  CheckHoldRestarts(trial, state, Event(81, 0));
}

TEST_CASE("Defeat during the control probe fails the scene",
          "[scenes][playback]") {
  auto trial = Trial();
  InterruptHold(trial);
  auto state = EnemyAction();
  state.game_over = true;
  trial.Observe(state, Event(81, 0), 90);
  CHECK(trial.Result().at("status") == "failed");
  CHECK(trial.Result().at("reason") == "fixture defeated");
  CHECK(trial.Input(91) == 0);
}

TEST_CASE("Scene event room binds room-local IDs to the target room",
          "[scenes][playback]") {
  auto value = ExpectedScene();
  value["events"] = {0};
  value["event_source"] = 2;
  value["event_zone"] = 12;
  value["event_room"] = 1;
  SceneTrial trial(VS::combat_lab::DecodeSceneExpectation(value));
  auto local = Event(0);
  local["event"]["source"] = 2;
  // The same local ID executing in a route room does not match.
  trial.Observe(ReadyState(), local, 1);
  CHECK(trial.Result().at("matched_events") == 0);
  trial.Observe(ReadyState(), Event(0, 0), 2);
  auto target = ReadyState();
  target.room = 1;
  trial.Observe(target, local, 3);
  CHECK(trial.Result().at("matched_events") == 1);
  CHECK(trial.Result().at("event_room") == 1);
}

TEST_CASE("Repeated event IDs require an actual end and reentry",
          "[scenes][playback]") {
  auto expected = VS::combat_lab::DecodeSceneExpectation(ExpectedScene());
  expected.events = {80, 80};
  SceneTrial trial(expected);
  trial.Observe(ReadyState(), Event(80), 1);
  trial.Observe(ReadyState(), Event(80), 2);
  trial.Observe(ReadyState(), {{"available", false}}, 2);
  trial.Observe(ReadyState(), Event(80), 2);
  CHECK(trial.Result().at("matched_events") == 1);
  trial.Observe(ReadyState(), Event(80, 0), 3);
  trial.Observe(ReadyState(), Event(80), 4);
  CHECK(trial.Result().at("matched_events") == 2);
}

TEST_CASE(
    "Scene start requires executing the declared source not preparation or "
    "stale IDs",
    "[scenes][playback]") {
  auto trial = Trial();
  for (int phase = 1; phase <= 3; ++phase) {
    trial.Observe(ReadyState(), Event(80, phase), phase);
  }
  auto handoff = Event(80);
  handoff["event"]["source"] = 1;
  trial.Observe(ReadyState(), handoff, 4);
  CHECK(trial.Result().at("matched_events") == 0);
  trial.Observe(ReadyState(), Event(80), 5);
  CHECK(trial.Result().at("matched_events") == 1);
}

TEST_CASE("Skipped scenes and defeated fixtures cannot pass playback",
          "[scenes][playback]") {
  auto trial = Trial();
  auto state = ReadyState();
  auto scene = Event(80);
  SECTION("ordinary Start") { state.native_pressed = VS::Input::Start; }
  SECTION("forced skip") { scene["event"]["forced_skip"] = true; }
  SECTION("active skip") { scene["event"]["skip_state"] = 2; }
  SECTION("defeat") { state.game_over = true; }
  trial.Observe(state, scene, 1);
  CHECK(trial.Result().at("status") == "failed");
  CHECK(trial.Input(30) == 0);
}

TEST_CASE(
    "Scene dialogue assistance uses normal visible-wait Circle pulses only",
    "[scenes][playback]") {
  auto trial = Trial();
  auto scene = Event(80);
  CHECK(trial.Input(30) == 0);
  scene["event"]["dialogue_waits"] = {true};
  trial.Observe(ReadyState(), scene, 29);
  CHECK(trial.Input(30) == VS::Input::Circle);
  CHECK(trial.Input(31) == VS::Input::Circle);
  CHECK(trial.Input(32) == 0);
  CHECK(trial.Result().at("dialogue_confirm_pulses") == 1);
  scene["event"]["dialogue_waits"] = {false};
  trial.Observe(ReadyState(), scene, 59);
  CHECK(trial.Input(60) == 0);
  auto interactive = VS::combat_lab::DecodeSceneExpectation(ExpectedScene());
  interactive.confirm_dialogue = false;
  SceneTrial manual(interactive);
  scene["event"]["dialogue_waits"] = {true};
  manual.Observe(ReadyState(), scene, 29);
  CHECK(manual.Input(30) == 0);
}

TEST_CASE("Scene dialogue assistance confirms an active text-box choice",
          "[scenes][playback]") {
  auto trial = Trial();
  auto scene = Event(80);
  scene["event"]["choice_active"] = true;
  trial.Observe(ReadyState(), scene, 29);
  CHECK(trial.Input(30) == VS::Input::Circle);
  scene["event"]["choice_active"] = false;
  trial.Observe(ReadyState(), scene, 59);
  CHECK(trial.Input(60) == 0);
}

TEST_CASE(
    "Scene dialogue assistance leaves producer choices before the expected "
    "event to scripted setup",
    "[scenes][playback]") {
  auto trial = Trial();
  auto producer = Event(507);
  producer["event"]["choice_active"] = true;
  trial.Observe(ReadyState(), producer, 29);
  CHECK(trial.Input(30) == 0);
  CHECK(trial.Result().at("dialogue_confirm_pulses") == 0);
  producer["event"]["choice_active"] = false;
  producer["event"]["dialogue_waits"] = {true};
  trial.Observe(ReadyState(), producer, 59);
  CHECK(trial.Input(60) == VS::Input::Circle);
}

TEST_CASE("Scene dialogue assistance confirms cube-puzzle result screens only",
          "[scenes][playback]") {
  auto trial = Trial();
  auto state = ReadyState();
  state.menu_state = 15;
  const nlohmann::json idle = {{"available", false}};
  for (const int screen : {4, 5, 6}) {
    state.results_screen = screen;
    trial.Observe(state, idle, 29);
    CHECK(trial.Input(30) == VS::Input::Circle);
    CHECK(trial.Input(32) == 0);
  }
  SECTION("reward roulette") { state.results_screen = 0; }
  SECTION("closed results menu") {
    state.menu_state = 63;
    state.results_screen = -1;
  }
  trial.Observe(state, idle, 59);
  CHECK(trial.Input(60) == 0);
}

namespace {
nlohmann::json ExpectedGameOver() {
  return {{"events", {0}},
          {"event_source", 0},
          {"terminal", "game_over_to_title"},
          {"preconditions", "Ashley defeated by original enemies in play"}};
}

VS::Game::EncounterState GameOverState(int ashley_hp) {
  auto state = ReadyState();
  state.control_mode = 3;
  state.game_over = true;
  state.menu_state = 7;
  VS::Game::EncounterActorState ashley;
  ashley.slot = 0;
  ashley.hp = ashley_hp;
  state.actors.push_back(ashley);
  return state;
}

SceneTrial GameOverTrial() {
  return SceneTrial(VS::combat_lab::DecodeSceneExpectation(ExpectedGameOver()));
}
}  // namespace

TEST_CASE("Game-over scenes accept only external defeat event 0",
          "[scenes][playback][game-over-goal]") {
  auto value = ExpectedGameOver();
  SECTION("valid") {
    CHECK(VS::combat_lab::DecodeSceneExpectation(value).game_over_to_title);
  }
  SECTION("invalid") {
    SECTION("room-local source") { value["event_source"] = 2; }
    SECTION("other external event") { value["events"] = {1}; }
    SECTION("mixed room goal") { value["return_room"] = 0; }
    CHECK_THROWS_AS(VS::combat_lab::DecodeSceneExpectation(value),
                    std::runtime_error);
  }
}

namespace {
void CheckGameOverChoosesTitle(SceneTrial& trial) {
  CHECK(trial.Input(279) == 0);
  CHECK(trial.Input(280) == VS::Input::Down);
  CHECK(trial.Input(281) == VS::Input::Down);
  CHECK(trial.Input(282) == 0);
  CHECK(trial.Input(340) == VS::Input::Circle);
  CHECK(trial.Input(342) == 0);
}
}  // namespace

TEST_CASE("Game-over scenes choose Title after the observed defeat menu",
          "[scenes][playback][game-over-goal]") {
  auto trial = GameOverTrial();
  trial.Observe(ReadyState(), Event(0), 10);
  CHECK(trial.Input(20) == 0);
  trial.Observe(GameOverState(0), Event(0), 100);
  CHECK_FALSE(trial.Finished());
  CheckGameOverChoosesTitle(trial);
  trial.ObserveGameOverReturn(false, false, 400);
  CHECK(trial.Result().at("status") == "passed");
  CHECK(trial.Result().at("coverage") == "scene_playback_game_over_to_title");
  CHECK(trial.Result().at("terminal").at("game_over_menu_tick") == 100);
}

TEST_CASE("Game-over scenes reject unproven defeats and other returns",
          "[scenes][playback][game-over-goal]") {
  auto trial = GameOverTrial();
  SECTION("menu before event 0") {
    trial.Observe(GameOverState(0), Event(0, 0), 100);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("Ashley alive") {
    trial.Observe(ReadyState(), Event(0), 10);
    trial.Observe(GameOverState(5), Event(0), 100);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("return without Title choice") {
    trial.Observe(ReadyState(), Event(0), 10);
    trial.Observe(GameOverState(0), Event(0), 100);
    trial.ObserveGameOverReturn(false, false, 120);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("ending handoff") {
    trial.Observe(ReadyState(), Event(0), 10);
    trial.Observe(GameOverState(0), Event(0), 100);
    (void)trial.Input(340);
    trial.ObserveGameOverReturn(true, true, 400);
    CHECK(trial.Result().at("status") == "failed");
  }
  SECTION("ordinary scenes still fail on defeat") {
    auto ordinary = Trial();
    ordinary.Observe(GameOverState(0), Event(80), 1);
    CHECK(ordinary.Result().at("status") == "failed");
    ordinary.ObserveGameOverReturn(false, false, 400);
    CHECK(ordinary.Result().at("reason") == "fixture defeated");
  }
}
