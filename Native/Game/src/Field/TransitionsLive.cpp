// Hand-maintained (tools/port/owned.csv).
#include "Field/TransitionsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

#include "Actors/ActorPlacement.hpp"
#include "Actors/ActorRosterLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Core/Log.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/DoorRecordLive.hpp"
#include "Field/Doors.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Field/RoomState.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Render/FieldText.hpp"

// decomp: vs_battle_screenTransitionStep
// (vs_battle_screenTransitionStep@BATTLE/BATTLE.PRG)
unsigned int VS::Field::screenTransitionStep;
// decomp: vs_battle_screenTransitionEffect
// (vs_battle_screenTransitionEffect@BATTLE/BATTLE.PRG)
int VS::Field::screenTransitionEffect;
// decomp: vs_battle_screenTransitionAlpha
// (vs_battle_screenTransitionAlpha@BATTLE/BATTLE.PRG)
int VS::Field::screenTransitionAlpha;
// decomp: vs_battle_screenTransitionWipeAngle
// (vs_battle_screenTransitionWipeAngle@BATTLE/BATTLE.PRG)
int VS::Field::screenTransitionWipeAngle;
// decomp: vs_battle_screenTransitionSpeed
// (vs_battle_screenTransitionSpeed@BATTLE/BATTLE.PRG)
int VS::Field::screenTransitionSpeed;

namespace VS::Field {
namespace {
constexpr const char* kChannel = "field";
constexpr int kAshley = 0;
// SetLiveActorCollisionBypass's flag: Ashley walks through the doorway.
constexpr int kBypassCollision = 1;

class LiveTransitionHost final : public TransitionHost {
 public:
  explicit LiveTransitionHost(RoomTransitionState& state) : state_(state) {}

  [[nodiscard]] int CurrentZoneId() const override {
    return zoneContext.zone_id;
  }
  [[nodiscard]] std::optional<LocationDestination> Location(
      int location_id) const override {
    const auto* locations = LiveFieldLocations();
    if (locations == nullptr || location_id < 0) return std::nullopt;
    const Content::FieldLocation* location =
        locations->Find(static_cast<std::size_t>(location_id));
    if (location == nullptr) return std::nullopt;
    return LocationDestination{.zone_id = location->zone_number,
                               .room_id = location->room_slot};
  }
  [[nodiscard]] std::optional<Actors::ActorPlacementView> AshleyPlacement()
      const override {
    return Actors::LiveActorPlacementView(kAshley);
  }
  void QueueRoomLoad(int room_id) override {
    StoreLiveRoomTransition(state_);
    VS::Field::LiveQueueRoomLoad(room_id);
    state_ = LoadLiveRoomTransition();
  }
  void QueueZoneLoad(LocationDestination destination) override {
    StoreLiveRoomTransition(state_);
    VS::Field::LiveQueueZoneLoad(destination.zone_id, destination.room_id);
    state_ = LoadLiveRoomTransition();
  }
  void RestoreAshleyIdlePose() override {
    Actors::RestoreLiveActorIdlePose(kAshley);
  }
  void FreezeActorAnimations() override { Actors::FreezeLiveActorAnimations(); }
  void BypassAshleyCollision() override {
    SetLiveActorCollisionBypass(kAshley, kBypassCollision);
  }
  void ClearEntranceDoor() override { SetLiveEntranceDoor(std::nullopt); }
  void FindEntranceDoorNearTile(int tile_x, int tile_z,
                                int floor_layer) override {
    FindLiveEntranceDoorNearTile(tile_x, tile_z, floor_layer);
  }
  void ReportRefusedLocation(int location_id) override {
    VS::Core::LogWarn(kChannel,
                      "teleport to location {}, which names no field "
                      "location",
                      location_id);
  }

 private:
  RoomTransitionState& state_;
};

// Runs `rule` over the owned transition and pending door.
template <typename Rule>
void RunTransition(Rule&& rule) {
  RoomTransitionState state = LoadLiveRoomTransition();
  LiveTransitionHost host(state);
  rule(state, host);
  StoreLiveRoomTransition(state);
}

// Runs `rule` over the owned screen transition.
template <typename Rule>
void RunScreenTransition(Rule&& rule) {
  RoomTransitionState state = LoadLiveRoomTransition();
  rule(state.screen);
  StoreLiveRoomTransition(state);
}

}  // namespace

RoomTransitionState LoadLiveRoomTransition() {
  return RoomTransitionState{
      .screen =
          Render::ScreenTransition{
              .alpha = screenTransitionAlpha,
              .step = screenTransitionStep,
              .effect = screenTransitionEffect,
              .wipe_angle = screenTransitionWipeAngle,
              .speed = screenTransitionSpeed,
          },
      .pending_door = DoorRecordOf(VS::Field::pendingDestinationDoor),
  };
}

void StoreLiveRoomTransition(const RoomTransitionState& state) {
  screenTransitionAlpha = state.screen.alpha;
  screenTransitionStep = state.screen.step;
  screenTransitionEffect = state.screen.effect;
  screenTransitionWipeAngle = state.screen.wipe_angle;
  screenTransitionSpeed = state.screen.speed;
  StoreDoorRecord(state.pending_door, VS::Field::pendingDestinationDoor);
}

int LiveScreenTransitionPhase() {
  return static_cast<int>(
      ScreenTransitionPhase(static_cast<TransitionStep>(screenTransitionStep)));
}

void LiveConfigureScreenTransition(int effect, int speed, int wipe_angle) {
  RunScreenTransition([&](Render::ScreenTransition& screen) {
    ConfigureScreenTransition(
        screen, {.effect = effect, .speed = speed, .wipe_angle = wipe_angle});
  });
}

void LiveSetTransitionWipeAngle(int wipe_angle) {
  RunScreenTransition([&](Render::ScreenTransition& screen) {
    SetTransitionWipeAngle(screen, wipe_angle);
  });
}

void LiveBeginScreenFadeOut(int effect, int speed, int wipe_angle) {
  RunScreenTransition([&](Render::ScreenTransition& screen) {
    BeginScreenFadeOut(
        screen, {.effect = effect, .speed = speed, .wipe_angle = wipe_angle});
  });
}

void LiveBeginScreenFadeIn(int effect, int speed, int wipe_angle) {
  RunScreenTransition([&](Render::ScreenTransition& screen) {
    BeginScreenFadeIn(
        screen, {.effect = effect, .speed = speed, .wipe_angle = wipe_angle});
  });
}

int LiveBeginRoomTransition(const DoorRecord& door, int effect, int speed) {
  RunTransition([&](RoomTransitionState& state, TransitionHost& host) {
    BeginRoomTransition(state, host, door, effect, speed);
  });
  return 1;
}

void LiveBeginScriptedRoomTransition(const DoorRecord& door, int effect,
                                     int speed) {
  RunTransition([&](RoomTransitionState& state, TransitionHost& host) {
    BeginScriptedRoomTransition(state, host, door, effect, speed);
  });
}

int LiveBeginZoneTransition(const DoorRecord& door, int effect, int speed) {
  RunTransition([&](RoomTransitionState& state, TransitionHost& host) {
    BeginZoneTransition(state, host, door, effect, speed);
  });
  return 1;
}

void LiveBeginScriptedZoneTransition(const DoorRecord& door, int effect,
                                     int speed) {
  RunTransition([&](RoomTransitionState& state, TransitionHost& host) {
    BeginScriptedZoneTransition(state, host, door, effect, speed);
  });
}

int LiveTeleportToLocation(int location_id, int tile_x, int tile_z, int effect,
                           int speed) {
  bool moved = false;
  RunTransition([&](RoomTransitionState& state, TransitionHost& host) {
    moved = TeleportToLocation(state, host,
                               TeleportRequest{
                                   .location_id = location_id,
                                   .tile_x = tile_x,
                                   .tile_z = tile_z,
                                   .effect = effect,
                                   .speed = speed,
                               });
  });
  if (moved) {
    if (auto* field = Render::LiveFieldText()) field->DiscardMotion();
  }
  return moved ? 1 : 0;
}

void LiveInitializeRoomTransitionPrimitives() {
  RunScreenTransition(InitializeRoomTransitionPrimitives);
}
}  // namespace VS::Field
