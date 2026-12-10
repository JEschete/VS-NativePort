#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorPerceptionLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Damage.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"

using VS::Core::Gte::SVECTOR;

namespace {
static_assert(offsetof(VS::Actors::ModelInstance, position) ==
              offsetof(VS::Field::GimmickInstance, position_x));
static_assert(offsetof(VS::Battle::Ai::PerceivedObjectView, position) ==
              offsetof(VS::Actors::ModelInstance, position));

struct AuxiliaryPerceptionFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) saved_records = VS::Actors::actorRecords;
  decltype(VS::Field::gimmickInstances) saved_gimmicks =
      VS::Field::gimmickInstances;
  decltype(VS::Battle::Ai::actorAiStates) saved_states =
      VS::Battle::Ai::actorAiStates;
  VS::Battle::Ai::FrameContext frame{};
  std::array<VS::Actors::ActorRecord, 2> records{};
  std::array<VS::Battle::Actor, 3> actors{};
  VS::Battle::Ai::ActorAiState* owner = nullptr;
  VS::Battle::Ai::ActorAiState* target = nullptr;
  VS::Field::GimmickInstance auxiliary{};
  VS::Field::TerrainCells& flags = frame.tileFlags.emplace();

  explicit AuxiliaryPerceptionFixture(bool auxiliary_target,
                                      bool target_ai = true) {
    VS::Actors::ResetLiveActorHandles();
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_records.size(),
                nullptr);
    std::fill_n(VS::Field::gimmickInstances.begin(), saved_gimmicks.size(),
                nullptr);
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_states.size(),
                nullptr);
    records[0].instance.position = {16, 0, 16, 0};
    records[1].instance.position = {16, 0, 112, 0};
    VS::Actors::actorRecords[0] = &records[0];
    VS::Actors::actorRecords[2] = &records[1];
    actors[0].id = 0;
    actors[0].model = &records[0].instance;
    actors[1].id = 2;
    actors[1].model = &records[1].instance;
    if (auxiliary_target) {
      SetAuxiliary(2, records[1].instance.position);
      actors[1].model =
          reinterpret_cast<VS::Actors::ModelInstance*>(&auxiliary);
      actors[1].kind = 0x10;
      actors[1].model_id = 0xFE;
      VS::Actors::actorRecords[2] = nullptr;
    }
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &actors[0], VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    actors[0].next = VS::Actors::InstallLiveActorInstance(
        2, &actors[1],
        auxiliary_target ? VS::Actors::ActorShape::kAuxiliary
                         : VS::Actors::ActorShape::kEquipped);
    REQUIRE(actors[0].next != VS::Actors::SpawnedActor::kNone);
    owner = CreateState(VS::Actors::LiveActorIdentity(&actors[0]));
    frame.actors[0] = owner;
    owner->actor_id = 0;
    View().model =
        reinterpret_cast<VS::Battle::Ai::PerceivedObjectView*>(&records[0]);
    View().position = records[0].instance.position;
    View().point_height = -32;
    View().near_distance_squared = View().far_distance_squared = 768 * 768;
    View().view_cosine = -4096;
    if (target_ai) {
      target = CreateState(actors[0].next);
      frame.actors[2] = target;
      target->point_height = -96;
      target->body_height = 128;
      target->radius = 16;
      target->actor_id = 2;
    }
  }

  static VS::Battle::Ai::ActorAiState* CreateState(
      VS::Actors::SpawnedActor identity) {
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    if (!created) throw std::runtime_error(created.error());
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
    return *created;
  }

  ~AuxiliaryPerceptionFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_records.begin(), saved_records.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_gimmicks.begin(), saved_gimmicks.end(),
              VS::Field::gimmickInstances.begin());
    std::copy(saved_states.begin(), saved_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    VS::Core::Gte::Reset();
  }

  VS::Battle::Ai::PerceptionView& View() {
    return *reinterpret_cast<VS::Battle::Ai::PerceptionView*>(owner);
  }
  void SetAuxiliary(int id, SVECTOR position) {
    auxiliary.slot = static_cast<std::uint8_t>(id);
    auxiliary.position_x = position.vx;
    auxiliary.position_y = position.vy;
    auxiliary.position_z = position.vz;
    VS::Field::gimmickInstances[id] = &auxiliary;
  }
  void AddAuxiliaryBlocker(bool blocking) {
    SetAuxiliary(3, {static_cast<std::int16_t>(blocking ? 16 : 112), 0, 64, 0});
    actors[2].id = 3;
    actors[2].kind = 0x10;
    actors[2].model = reinterpret_cast<VS::Actors::ModelInstance*>(&auxiliary);
    actors[1].next = VS::Actors::InstallLiveActorInstance(
        3, &actors[2], VS::Actors::ActorShape::kAuxiliary);
    REQUIRE(actors[1].next != VS::Actors::SpawnedActor::kNone);
    View().distances_squared[3] = blocking ? 48 * 48 : 96 * 96 + 48 * 48;
  }
  void Update() {
    VS::Battle::Ai::UpdateLiveTargetPerception(frame, &View(), 2);
  }
};
}  // namespace

TEST_CASE(
    "Perception uses valid auxiliary target models without actor-table aliases",
    "[ai][perception][auxiliary-target]") {
  for (bool with_ai : {false, true}) {
    AuxiliaryPerceptionFixture fixture(true, with_ai);
    REQUIRE(VS::Actors::actorRecords[2] == nullptr);
    REQUIRE(VS::Battle::actors[2]->model != nullptr);
    fixture.Update();
    CHECK(fixture.View().distances_squared[2] == (with_ai ? 13312 : 10240));
    CHECK(VS::Field::gimmickInstances[2] == &fixture.auxiliary);
    CHECK((VS::Battle::Ai::LiveActorStateStore().Find(fixture.actors[0].next) !=
           nullptr) == with_ai);
  }
}

TEST_CASE(
    "Perception retains ordinary actor model distance and height controls",
    "[ai][perception][auxiliary-target]") {
  AuxiliaryPerceptionFixture fixture(false);
  fixture.Update();
  CHECK(fixture.View().distances_squared[2] == 13312);
  CHECK(VS::Actors::actorRecords[2] == &fixture.records[1]);
}

TEST_CASE("Perception evaluates valid auxiliary occluders through their owners",
          "[ai][perception][auxiliary-occluder]") {
  for (bool blocking : {false, true}) {
    AuxiliaryPerceptionFixture fixture(false);
    fixture.AddAuxiliaryBlocker(blocking);
    REQUIRE(VS::Actors::actorRecords[3] == nullptr);
    fixture.Update();
    CHECK(fixture.View().relations[2].bits.blocked == blocking);
    CHECK(VS::Battle::actors[3] == &fixture.actors[2]);
  }
}
