// Hand-maintained (tools/port/owned.csv).
// Live binding for VS::Battle::Ai::IssueActorCommand (ActorCommands.cpp).
#include "Battle/Ai/ActorCommandsLive.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCommands.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/TerrainHeight.hpp"

namespace VS::Battle::Ai {
namespace {
constexpr unsigned kTileMask = 0xFF;
constexpr int kTileZShift = 16;
constexpr int kDirectionZShift = 4;
constexpr int kComponentMask = 3;
constexpr int kComponentModulus = 4;
constexpr unsigned kTerrainLayerMask = 7;
constexpr int kTerrainLayerShift = 10;
constexpr unsigned kCommandPending = 0x80;
constexpr unsigned kLimbCount = 6;
constexpr unsigned kActionsPerLimb = 4;

int DirectionComponent(int value) {
  return value > 1 ? value - kComponentModulus : value;
}

unsigned DirectionForOffset(const FrameContext& frame, int dx, int dz) {
  for (unsigned index = 0; index < std::size(frame.directions); ++index) {
    const auto packed = frame.directions[index];
    if (DirectionComponent(packed & kComponentMask) == dx &&
        DirectionComponent((packed >> kDirectionZShift) & kComponentMask) ==
            dz) {
      return index;
    }
  }
  Core::Errorf("ai", "AI movement corner has unsupported offset (%d,%d)", dx,
               dz);
  std::abort();
}

class LiveActorCommandRoom final : public LiveFrameWorld<ActorCommandRoom> {
 public:
  LiveActorCommandRoom(FrameContext& frame,
                       const VS::Battle::Ai::ActorAiState& state,
                       const VS::Battle::Actor& actor)
      : LiveFrameWorld(frame), state_(state), actor_(actor) {}

  [[nodiscard]] Field::TerrainGrid Terrain() const override {
    return CurrentTerrain(Frame());
  }

  [[nodiscard]] bool IsCornerBlocked(std::uint32_t tile, int dx,
                                     int dz) const override {
    const auto& frame = Frame();
    if (dx == 0 && dz == 0) return false;
    if (!LiveHasRoomData(frame)) {
      if (std::abs(dx) > 1 || std::abs(dz) > 1) return true;
      const unsigned direction = DirectionForOffset(frame, dx, dz);
      return IsLiveAdjacentTileStepBlocked(Frame(), tile,
                                           static_cast<int>(direction));
    }
    const auto terrain = CurrentTerrain(Frame());
    Require(frame.terrainRegions.has_value() && !terrain.Empty(),
            "AI regional movement requires terrain grids");
    const int x = static_cast<int>(tile & kTileMask);
    const int z = static_cast<int>((tile >> kTileZShift) & kTileMask);
    const auto width = frame.roomBounds & kTileMask;
    Require(width > 0 && width <= kNavigationGridSide &&
                x < kNavigationGridSide && z < kNavigationGridSide,
            "AI regional movement coordinates are out of bounds");
    if (x + dx < 0 || z + dz < 0 || x + dx >= kNavigationGridSide ||
        z + dz >= kNavigationGridSide) {
      return true;
    }
    const int steps = std::max(std::abs(dx), std::abs(dz));
    int from_x = x;
    int from_z = z;
    for (int step = 1; step <= steps; ++step) {
      const int to_x =
          x + static_cast<int>((static_cast<std::int64_t>(dx) * step) / steps);
      const int to_z =
          z + static_cast<int>((static_cast<std::int64_t>(dz) * step) / steps);
      const int step_x = to_x - from_x;
      const int step_z = to_z - from_z;
      const unsigned direction = DirectionForOffset(frame, step_x, step_z);
      const auto current =
          (terrain.Cell(from_x, from_z) >> kTerrainLayerShift) &
          kTerrainLayerMask;
      const auto next =
          (terrain.Cell(to_x, to_z) >> kTerrainLayerShift) & kTerrainLayerMask;
      const std::uint8_t* cell = FindTerrainRegionCell(frame, from_x, from_z);
      Require(cell != nullptr,
              "AI regional movement leaves the terrain regions");
      if (((*cell >> direction) & 1u) != 0 || current < next) return true;
      from_x = to_x;
      from_z = to_z;
    }
    return false;
  }

  [[nodiscard]] ActorFacing Facing() const override {
    Require(actor_.model != nullptr, "AI turning requires an actor model");
    return ActorFacing{actor_.model->facing,
                       std::bit_cast<std::int16_t>(actor_.model->look_yaw)};
  }

  [[nodiscard]] AttackSelection SelectedAttack() const override {
    const auto* candidate = state_.current_candidate;
    Require(candidate != nullptr, "AI attack requires a selected candidate");
    const auto selected =
        Actors::LiveActorCandidateActionSlot(&actor_, candidate)
            .value_or(Actors::ActorActionSlotSelection{
                candidate->row, candidate->column, candidate->target_limb});
    const auto limb_count =
        actor_.stats != nullptr ? actor_.stats->limbs.size() : kLimbCount;
    Require(selected.limb < limb_count,
            "AI attack requires a valid selected body part");
    unsigned slot_kind = 0;
    if (selected.limb < kLimbCount && selected.index < kActionsPerLimb) {
      slot_kind = state_.action_slots[selected.limb][selected.index].kind;
    } else {
      const auto metadata = Actors::LiveActorLimbActionMetadata(
          &actor_, selected.limb, selected.index);
      Require(metadata.has_value(),
              "AI attack requires dynamic action metadata");
      slot_kind = metadata->kind;
    }
    selected_action_slot_ = selected;
    return AttackSelection{
        .row = static_cast<unsigned>(selected.limb),
        .column = candidate->column,
        .target_id = candidate->target_id,
        .target_limb = static_cast<unsigned>(selected.target_limb),
        .height_offset = static_cast<int>(candidate->height_offset),
        .slot_kind = slot_kind,
        .action_index = selected.index};
  }

  [[nodiscard]] std::optional<Actors::ActorActionSlotSelection>
  SelectedActionSlot() const {
    return selected_action_slot_;
  }

  [[nodiscard]] CommandPosition TargetPosition(
      unsigned target_id) const override {
    Require(target_id < Frame().models.size(),
            "AI positional attack target is out of bounds");
    const auto* target = Frame().Model(static_cast<int>(target_id));
    Require(target != nullptr, "AI positional attack requires a target model");
    return CommandPosition{target->position.x, target->position.y,
                           target->position.z};
  }

  void ReserveTile(int x, int z) override {
    const auto& room = BattleRoomAiRuntime();
    Require(Frame().RoomBindingIsCurrent() && (Frame().room_source == nullptr ||
                                               Frame().room_source == &room),
            "AI tile reservation requires the captured room");
    ReserveLiveAiDestinationTile(x, z);
    RefreshFrameTileFlags(Frame(), room);
  }

 private:
  const VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::Actor& actor_;
  mutable std::optional<Actors::ActorActionSlotSelection> selected_action_slot_;
};

ActorCommandState Snapshot(const VS::Battle::Ai::ActorAiState& state,
                           const VS::Battle::Actor& actor) {
  ActorCommandState snapshot{};
  snapshot.actor_id = actor.id;
  snapshot.tile = state.tile.word;
  snapshot.next_tile = state.next_tile.word;
  snapshot.destination = state.destination.word;
  snapshot.position_x = state.position.vx;
  snapshot.position_z = state.position.vz;
  snapshot.radius = state.radius;
  snapshot.heading = state.heading;
  snapshot.angle = static_cast<std::int16_t>(state.angle);
  snapshot.facing_delay = state.facing_turn_step;
  snapshot.turn_rate = state.turn_step;
  // PS1 `char` is unsigned; bit 0 marks a model whose upper body turns alone.
  snapshot.looks_with_upper_body =
      (static_cast<unsigned char>(state.has_tagged_bone3) & 1u) != 0;
  snapshot.move_x = state.move_x;
  snapshot.move_y = state.move_y;
  snapshot.move_z = state.move_z;
  snapshot.may_run = state.run_requested != 0;
  snapshot.locomotion_flags = state.locomotion_flags;
  snapshot.walk_step =
      actor.stats != nullptr ? actor.stats->walk_speed : state.walk_step;
  snapshot.run_step =
      actor.stats != nullptr ? actor.stats->run_speed : state.run_step;
  snapshot.movement_flags = state.movement_flags;
  std::memcpy(&snapshot.step_height, state.step_height_bytes.data(),
              sizeof(snapshot.step_height));
  snapshot.flight_height = state.flight_height;
  std::memcpy(&snapshot.last_slide_tile, state.last_slide_tile_bytes.data(),
              sizeof(snapshot.last_slide_tile));
  snapshot.next_position = CommandPosition{
      state.next_position.vx, state.next_position.vy, state.next_position.vz};
  return snapshot;
}

void StoreBack(const ActorCommandState& snapshot,
               VS::Battle::Ai::ActorAiState& state) {
  std::memcpy(state.last_slide_tile_bytes.data(), &snapshot.last_slide_tile,
              sizeof(snapshot.last_slide_tile));
  state.next_position.vx = snapshot.next_position.x;
  state.next_position.vy = snapshot.next_position.y;
  state.next_position.vz = snapshot.next_position.z;
}
}  // namespace

// decomp: func_800DEEFC (src/BATTLE/BATTLE.PRG/766FC.s:6); the typed
// dispatcher is VS::Battle::Ai::IssueActorCommand.
void IssueLiveActorCommand(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ActorAiState* state, int action) {
  Require(state != nullptr && action >= 0 && action < kCommandIntentCount,
          "AI actor command intent is out of bounds");
  const FrameActorBinding binding(frame, state);
  state = &binding.RequireCurrent();
  Require(state->actor_id < std::size(VS::Battle::actors),
          "AI actor command ID is out of bounds");
  auto* actor = VS::Battle::actors[state->actor_id];
  Require(actor != nullptr &&
              static_cast<void*>(actor) == static_cast<void*>(state->actor),
          "AI actor command identity does not match the actor table");
  const auto actor_identity = Actors::LiveActorIdentity(actor);
  frame.movementResult = action;
  actor->command_state = kCommandPending;
  actor->command_target = state->movement_target;
  ActorCommandPacket packet{static_cast<CommandOpcode>(actor->command_opcode),
                            actor->command_arg0, actor->command_arg1.word,
                            actor->command_arg2};
  ActorCommandState snapshot = Snapshot(*state, *actor);
  LiveActorCommandRoom room(frame, *state, *actor);
  IssueActorCommand(room, snapshot, packet, static_cast<CommandIntent>(action));
  if (action == static_cast<int>(CommandIntent::kAttack)) {
    const auto selected = room.SelectedActionSlot();
    Require(selected.has_value(),
            "AI attack command requires its selected action slot");
    const bool retained = Actors::SetLiveActorCommandActionSlot(
        actor, selected->limb, selected->index, selected->target_limb);
    Require(retained ||
                (selected->index <= std::numeric_limits<std::uint16_t>::max() &&
                 selected->limb <= std::numeric_limits<std::uint16_t>::max() &&
                 selected->target_limb <=
                     std::numeric_limits<std::uint16_t>::max()),
            "AI attack command could not retain its full action slot");
  } else {
    Actors::ClearLiveActorCommandActionSlot(actor);
  }
  Require(actor_identity == Actors::SpawnedActor::kNone ||
              Actors::ResolveLiveActorInstance(actor_identity) == actor,
          "AI actor command lost its battle actor");
  StoreBack(snapshot, binding.RequireCurrent());
  RefreshLiveFrameActorInputs(frame, state->actor_id);
  actor->command_opcode = static_cast<std::uint8_t>(packet.opcode);
  actor->command_arg0 = packet.arg0;
  actor->command_arg1.word = packet.arg1;
  actor->command_arg2 = packet.arg2;
}
}  // namespace VS::Battle::Ai
