// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptActorCommands.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Event {
namespace {
using Actors::ActorPlacementView;
using Actors::MotionVector;
using Actors::PackedTile;

// Rates: 0xFF in a rate byte keeps the actor's own rate (-1); 0 is instant.
constexpr std::uint8_t kOwnRateByte = 0xFF;
constexpr int kOwnRate = -1;
constexpr int kInstant = 0;

// Script world targets: a tile's centre, and a w that keeps the facing.
constexpr int kTileShift = 7;
constexpr int kHalfTile = 0x40;
constexpr std::int16_t kKeepFacing = std::numeric_limits<std::int16_t>::min();
constexpr int kFacingUnitsPerByte = 16;

// Actor references: a slot reference, a group, and the non-actor references
// (0x2000 and up) the attachment and look-at commands treat specially.
constexpr std::uint16_t kSlotReference = 0x1000;
constexpr std::uint16_t kSlotMask = 0x1F;
constexpr int kModelNotFound = 1;
constexpr std::uint16_t kGroupSelector = 0x2000;
constexpr std::uint16_t kEnemyGroupSelector = 0x2003;
constexpr int kEnemyKind = 4;
constexpr int kNonActorReference = 0x2000;
constexpr int kAllActorsReference = 0x2001;
constexpr int kAllActors = -1;

// An animation index of 0xFF clears the travel animation.
constexpr std::uint8_t kNoAnimationByte = 0xFF;
constexpr int kNoAnimation = -1;

// Group display flags: the two equipment visibility bits and the active bit.
constexpr std::uint32_t kFirstEquipmentVisible = 0x800;
constexpr std::uint32_t kSecondEquipmentVisible = 0x1000;
constexpr std::uint32_t kActiveDisplayFlag = 1;

// Facing turns, in 4096ths of a revolution.
constexpr int kHalfTurn = 2048;
constexpr int kFullTurn = 4096;
constexpr std::int8_t kTurnNegative = -1;
constexpr std::int8_t kTurnPositive = 1;

// Waits: state bits that read as busy once flipped, and the path-wait bit.
constexpr std::uint32_t kSettledFlags = 0x81;
constexpr std::uint16_t kPathWaitBit = 1;

// Head tracking targets and the default tracking rate.
constexpr int kTrackAngles = -4;
constexpr int kTrackNothing = -2;
constexpr int kTrackPoint = -1;
constexpr int kDefaultTrackingRate = 0x1000;

// Shared object model load modes and release selectors.
constexpr unsigned kObjectSlotMask = 3;
constexpr int kFirstEffectTextureSlot = 0x1A;
constexpr int kLoadModel = 0;
constexpr int kLoadModelWithTextures = 1;
constexpr int kLoadEffectTextures = 2;
constexpr unsigned kReleaseEffectTextures = 4;
constexpr std::uint8_t kRefreshEquipment = 0xFE;

// Distance flags: a byte, 0xFF past it; bearings in 256ths of a turn.
constexpr int kByteRange = 0x100;
constexpr int kByteMask = 0xFF;
constexpr std::uint8_t kOutOfRange = 0xFF;
constexpr std::uint8_t kNoTile = 0xFF;
constexpr int kBearingShift = 4;
constexpr int kDistanceUnit = 128;

constexpr std::int16_t kDialogAnchorHeight = -1000;

// An argument as the byte, halfword or actor reference its field holds.
[[nodiscard]] std::uint8_t ByteAt(const ScriptCommand& command,
                                  std::size_t slot) {
  return static_cast<std::uint8_t>(command[slot]);
}
[[nodiscard]] std::int16_t HalfAt(const ScriptCommand& command,
                                  std::size_t slot) {
  return static_cast<std::int16_t>(command[slot]);
}
[[nodiscard]] std::uint16_t ActorAt(const ScriptCommand& command,
                                    std::size_t slot) {
  return static_cast<std::uint16_t>(command[slot]);
}

// The slots of the argument groups several operations name alike.
struct TileSlots {
  std::size_t x = 0;
  std::size_t layer = 0;
  std::size_t z = 0;
};
struct WorldTargetSlots {
  std::size_t relative = 0;
  std::size_t x = 0;
  std::size_t y = 0;
  std::size_t z = 0;
};
struct VectorSlots {
  std::size_t x = 0;
  std::size_t y = 0;
  std::size_t z = 0;
};
struct ColorSlots {
  std::size_t red = 0;
  std::size_t green = 0;
  std::size_t blue = 0;
};
struct AnimationSlots {
  std::size_t animation = 0;
  std::size_t bank = 0;
  std::size_t blend_frames = 0;
};

consteval TileSlots TileSlotsOf(std::string_view operation) {
  return {.x = EventArgumentSlot(operation, "tile_x"),
          .layer = EventArgumentSlot(operation, "layer"),
          .z = EventArgumentSlot(operation, "tile_z")};
}
consteval WorldTargetSlots WorldTargetSlotsOf(std::string_view operation) {
  return {.relative = EventArgumentSlot(operation, "relative"),
          .x = EventArgumentSlot(operation, "x"),
          .y = EventArgumentSlot(operation, "y"),
          .z = EventArgumentSlot(operation, "z")};
}
consteval ColorSlots ColorSlotsOf(std::string_view operation) {
  return {.red = EventArgumentSlot(operation, "red"),
          .green = EventArgumentSlot(operation, "green"),
          .blue = EventArgumentSlot(operation, "blue")};
}
consteval AnimationSlots AnimationSlotsOf(std::string_view operation) {
  return {.animation = EventArgumentSlot(operation, "animation"),
          .bank = EventArgumentSlot(operation, "animation_bank"),
          .blend_frames = EventArgumentSlot(operation, "blend_frames")};
}

[[nodiscard]] int Rate(std::uint8_t value) {
  return value != kOwnRateByte ? value : kOwnRate;
}

[[nodiscard]] std::int16_t Wrap16(int value) {
  return static_cast<std::int16_t>(value);
}

[[nodiscard]] std::int16_t TileCentre(std::uint8_t tile) {
  return Wrap16((tile << kTileShift) + kHalfTile);
}

void MarkControlled(ScriptActorHost& host, int actor) {
  // The original indexed its 17 marks with any resolved id (#305).
  if (actor < 0 || actor >= kScriptActorSlots) {
    host.Refuse(ScriptActorRefusal::kControlledSlot, actor);
    return;
  }
  host.MarkScriptControlled(actor);
}

void FinishScriptedMove(ScriptActorHost& host, int actor) {
  host.ClearMovementModes(actor);
  MarkControlled(host, actor);
}

// The original read an absent actor's placement from unset stack memory.
[[nodiscard]] ActorPlacementView PlacementOf(ScriptActorHost& host, int actor) {
  const std::optional<ActorPlacementView> placement =
      host.ActorPlacement(actor);
  if (placement.has_value()) return *placement;
  host.Refuse(ScriptActorRefusal::kMissingPlacement, actor);
  return {};
}

template <typename Visit>
void ForEachSelected(ScriptActorHost& host, std::uint16_t selector,
                     Visit visit) {
  ActorSelection selection = BuildScriptActorSelection(host, selector);
  for (int actor = NextScriptSelectedActor(host, selection);
       actor != kSelectionEnd;
       actor = NextScriptSelectedActor(host, selection)) {
    visit(actor);
  }
}

// The animation index offset by its bank's base, and the blend frames.
[[nodiscard]] AnimationRequest AnimationAt(const ScriptCommand& command,
                                           AnimationSlots slots,
                                           const ScriptActorHost& host) {
  return {.animation = host.AnimationBankBase(command[slots.bank]) +
                       ByteAt(command, slots.animation),
          .blend_frames = command[slots.blend_frames]};
}

[[nodiscard]] PackedTile TileAt(const ScriptCommand& command, TileSlots slots) {
  PackedTile tile;
  tile.x = ByteAt(command, slots.x);
  tile.layer = ByteAt(command, slots.layer);
  tile.z = ByteAt(command, slots.z);
  return tile;
}

// A relative target is an offset from the actor's position.
[[nodiscard]] MotionVector WorldTargetAt(const ScriptCommand& command,
                                         WorldTargetSlots slots,
                                         ScriptActorHost& host, int actor) {
  const int x = command[slots.x];
  const std::int16_t y = HalfAt(command, slots.y);
  const std::int16_t z = HalfAt(command, slots.z);
  if (command[slots.relative] == 0) {
    return {.x = Wrap16(x), .y = y, .z = z};
  }
  const MotionVector base = PlacementOf(host, actor).position;
  return {.x = Wrap16(base.x + x),
          .y = Wrap16(base.y + y),
          .z = Wrap16(base.z + z)};
}

[[nodiscard]] MotionVector VectorAt(const ScriptCommand& command,
                                    VectorSlots slots) {
  MotionVector vector;
  vector.x = HalfAt(command, slots.x);
  vector.y = HalfAt(command, slots.y);
  vector.z = HalfAt(command, slots.z);
  return vector;
}

[[nodiscard]] Render::ColorCode ColorAt(const ScriptCommand& command,
                                        ColorSlots slots) {
  Render::ColorCode color;
  color.red = ByteAt(command, slots.red);
  color.green = ByteAt(command, slots.green);
  color.blue = ByteAt(command, slots.blue);
  return color;
}

[[nodiscard]] bool IsBlack(Render::ColorCode color) {
  return (color.red | color.green | color.blue) == 0;
}

[[nodiscard]] int TrackingRate(std::uint8_t value) {
  return value != 0 ? value : kDefaultTrackingRate;
}

// The x and z offsets from the second actor to the first, in 16 bits.
struct PlanarDelta {
  std::int16_t x = 0;
  std::int16_t z = 0;
};

[[nodiscard]] PlanarDelta DeltaBetween(ScriptActorHost& host,
                                       std::uint16_t first,
                                       std::uint16_t second) {
  const MotionVector from =
      PlacementOf(host, host.ResolveActor(first)).position;
  const MotionVector to = PlacementOf(host, host.ResolveActor(second)).position;
  return {.x = Wrap16(from.x - to.x), .z = Wrap16(from.z - to.z)};
}

// The original summed the squares in 32 bits, so two extreme offsets wrap.
[[nodiscard]] int PlanarDistance(PlanarDelta delta) {
  const auto x = static_cast<std::uint32_t>(delta.x * delta.x);
  const auto z = static_cast<std::uint32_t>(delta.z * delta.z);
  return Core::Math::SquareRootInteger(static_cast<std::int32_t>(x + z));
}

[[nodiscard]] std::int16_t FacingDelta(std::uint8_t facing,
                                       std::int8_t direction, int current) {
  int delta = (facing * kFacingUnitsPerByte) - current;
  if (delta < -kHalfTurn) delta += kFullTurn;
  if (delta > kHalfTurn) delta -= kFullTurn;
  if (direction == kTurnNegative && delta > 0) delta -= kFullTurn;
  if (direction == kTurnPositive && delta < 0) delta += kFullTurn;
  return Wrap16(delta);
}
}  // namespace

ActorSelection BuildScriptActorSelection(ScriptActorHost& host,
                                         std::uint16_t selector) {
  ActorSelection selection;
  if ((selector & kGroupSelector) == 0) {
    selection.ids[0] = static_cast<std::uint8_t>(host.ResolveActor(selector));
    selection.remaining = 1;
    return selection;
  }
  const bool enemies_only = selector == kEnemyGroupSelector;
  for (int actor = 0; actor < kScriptActorSlots; ++actor) {
    const std::optional<int> kind = host.PresentActorKind(actor);
    if (!kind.has_value() || (enemies_only && *kind != kEnemyKind)) continue;
    selection.ids[selection.remaining] = static_cast<std::uint8_t>(actor);
    ++selection.remaining;
  }
  return selection;
}

int NextScriptSelectedActor(ScriptActorHost& host, ActorSelection& selection) {
  if (selection.remaining == 0) return kSelectionEnd;
  if (selection.cursor >= kSelectionCapacity) {
    host.Refuse(ScriptActorRefusal::kSelectionCursor, selection.cursor);
    selection.remaining = 0;
    return kSelectionEnd;
  }
  --selection.remaining;
  return selection.ids[selection.cursor++];
}

void SetEventActorActivity(ScriptActorHost& host, int enabled) {
  for (int actor = 1; actor < kScriptActorSlots; ++actor) {
    if (!host.PresentActorKind(actor).has_value()) continue;
    const std::uint32_t flags = host.StateFlags(actor);
    host.SetDisplayFlags(actor, enabled != 0 ? flags | kActiveDisplayFlag
                                             : flags & ~kActiveDisplayFlag);
  }
  host.SetOtherLogicEnabled(enabled);
}

int ActorDialogAnchor(ScriptActorHost& host, int actor, MotionVector& anchor) {
  anchor.x = 0;
  anchor.y = kDialogAnchorHeight;
  anchor.z = 0;
  const DialogAnchorProjection projection =
      host.ProjectDialogAnchor(actor, anchor);
  anchor = projection.anchor;
  anchor.z = Wrap16(Core::Math::Arctangent2(projection.screen_y - anchor.y,
                                            projection.screen_x - anchor.x));
  return anchor.z;
}

ScriptStep ScriptResetActorGroupState(const ScriptCommand& command,
                                      ScriptActorHost& host) {
  const std::uint16_t selector =
      ActorAt(command, EventArgumentSlot("reset_actor_group_state", "actors"));
  const int animate =
      command[EventArgumentSlot("reset_actor_group_state", "animate")];
  ForEachSelected(host, selector,
                  [&](int actor) { host.InterruptAction(actor, animate); });
  return ScriptStep::kAdvance;
}

ScriptStep ScriptStoreActorTile(const ScriptCommand& command,
                                ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("store_actor_tile", "actor"));
  const int flag =
      command[EventArgumentSlot("store_actor_tile", "destination_flag")];
  int actor = 0;
  if ((reference & kSlotReference) != 0) {
    actor = reference & kSlotMask;
    if (!host.PresentActorKind(actor).has_value()) {
      host.SetFlag(flag, kNoTile);
      return ScriptStep::kAdvance;
    }
  } else {
    actor = host.FindActorByModelId(reference);
    if (actor == kModelNotFound) {
      host.SetFlag(flag, kNoTile);
      return ScriptStep::kAdvance;
    }
  }
  const PackedTile tile = PlacementOf(host, actor).tile;
  host.SetFlag(flag, tile.x);
  host.SetFlag(flag + 1, tile.layer);
  host.SetFlag(flag + 2, tile.z);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSpawnActor(const ScriptCommand& command,
                            ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("spawn_actor", "actor"));
  const int model = command[EventArgumentSlot("spawn_actor", "model")];
  Actors::SpawnPlacement placement;
  placement.tile_x =
      ByteAt(command, EventArgumentSlot("spawn_actor", "tile_x"));
  placement.surface =
      ByteAt(command, EventArgumentSlot("spawn_actor", "surface"));
  placement.tile_z =
      ByteAt(command, EventArgumentSlot("spawn_actor", "tile_z"));
  placement.facing =
      ByteAt(command, EventArgumentSlot("spawn_actor", "facing"));
  host.QueueScriptedSpawn(host.ResolveActor(reference), model, placement);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptNavigateActorToTile(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("navigate_actor_to_tile", "actor")));
  const std::uint8_t tile_x =
      ByteAt(command, EventArgumentSlot("navigate_actor_to_tile", "tile_x"));
  const std::uint8_t tile_z =
      ByteAt(command, EventArgumentSlot("navigate_actor_to_tile", "tile_z"));
  const MotionVector target{
      .x = TileCentre(tile_x), .z = TileCentre(tile_z), .w = kKeepFacing};
  if (host.SkipActive()) {
    host.TranslateTo(actor, target, kInstant);
  } else {
    host.BeginScriptedPath(actor, target);
  }
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptPlayActorAnimation(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("play_actor_animation", "actor"));
  const AnimationRequest request =
      AnimationAt(command, AnimationSlotsOf("play_actor_animation"), host);
  host.PlayAnimation(host.ResolveActor(reference), request);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorGroupFlags(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const std::uint16_t selector =
      ActorAt(command, EventArgumentSlot("set_actor_group_flags", "actors"));
  const std::uint8_t display = ByteAt(
      command, EventArgumentSlot("set_actor_group_flags", "display_flags"));
  const bool show_first =
      command[EventArgumentSlot("set_actor_group_flags",
                                "show_first_equipment")] != 0;
  const bool keep_first =
      command[EventArgumentSlot("set_actor_group_flags",
                                "keep_first_equipment")] != 0;
  const bool show_second =
      command[EventArgumentSlot("set_actor_group_flags",
                                "show_second_equipment")] != 0;
  const bool keep_second =
      command[EventArgumentSlot("set_actor_group_flags",
                                "keep_second_equipment")] != 0;
  const bool detached =
      command[EventArgumentSlot("set_actor_group_flags", "detached")] != 0;
  ForEachSelected(host, selector, [&](int actor) {
    const std::uint32_t flags = host.StateFlags(actor);
    std::uint32_t first = flags & kFirstEquipmentVisible;
    std::uint32_t second = flags & kSecondEquipmentVisible;
    if (!keep_first) first = show_first ? kFirstEquipmentVisible : 0;
    if (!keep_second) second = show_second ? kSecondEquipmentVisible : 0;
    host.SetDetached(actor, detached);
    host.SetDisplayFlags(actor, first | second | display);
    host.ResetWeaponVisibilityBlend(actor);
  });
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorSoundMix(const ScriptCommand& command,
                                  ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("set_actor_sound_mix", "actor"));
  Actors::SoundEffectSlot slot;
  slot.kind =
      ByteAt(command, EventArgumentSlot("set_actor_sound_mix", "mix_kind"));
  slot.level =
      ByteAt(command, EventArgumentSlot("set_actor_sound_mix", "mix_level"));
  slot.flags =
      ByteAt(command, EventArgumentSlot("set_actor_sound_mix", "mix_flags"));
  slot.parameter = ByteAt(
      command, EventArgumentSlot("set_actor_sound_mix", "mix_parameter"));
  int actor = host.ResolveActor(reference);
  if (actor == kAllActorsReference) actor = kAllActors;
  host.SetSoundOverrides(actor, slot);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptWalkActorToTile(const ScriptCommand& command,
                                 ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("walk_actor_to_tile", "actor")));
  PackedTile tile = TileAt(command, TileSlotsOf("walk_actor_to_tile"));
  tile.spare =
      ByteAt(command, EventArgumentSlot("walk_actor_to_tile", "facing"));
  const std::uint8_t move_rate =
      ByteAt(command, EventArgumentSlot("walk_actor_to_tile", "move_rate"));
  const std::uint8_t turn_rate =
      ByteAt(command, EventArgumentSlot("walk_actor_to_tile", "turn_rate"));
  if (host.SkipActive()) {
    host.MoveToTile(actor, tile, kInstant, kInstant);
  } else {
    host.MoveToTile(actor, tile, Rate(move_rate), Rate(turn_rate));
  }
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptWalkActorToWorldPos(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const int actor = host.ResolveActor(ActorAt(
      command, EventArgumentSlot("walk_actor_to_world_position", "actor")));
  MotionVector target = WorldTargetAt(
      command, WorldTargetSlotsOf("walk_actor_to_world_position"), host, actor);
  const std::uint8_t facing = ByteAt(
      command, EventArgumentSlot("walk_actor_to_world_position", "facing"));
  const std::uint8_t move_rate = ByteAt(
      command, EventArgumentSlot("walk_actor_to_world_position", "move_rate"));
  const std::uint8_t turn_rate = ByteAt(
      command, EventArgumentSlot("walk_actor_to_world_position", "turn_rate"));
  target.w = facing != kOwnRateByte ? Wrap16(facing * kFacingUnitsPerByte)
                                    : kKeepFacing;
  if (host.SkipActive()) {
    host.MoveToPosition(actor, target, kInstant, kInstant);
  } else {
    host.MoveToPosition(actor, target, Rate(move_rate), Rate(turn_rate));
  }
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSlideActorToTile(const ScriptCommand& command,
                                  ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("slide_actor_to_tile", "actor")));
  PackedTile tile = TileAt(command, TileSlotsOf("slide_actor_to_tile"));
  tile.spare = kNoTile;
  const std::uint8_t move_rate =
      ByteAt(command, EventArgumentSlot("slide_actor_to_tile", "move_rate"));
  host.TranslateToTile(actor, tile,
                       host.SkipActive() ? kInstant : Rate(move_rate));
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSlideActorToWorldPos(const ScriptCommand& command,
                                      ScriptActorHost& host) {
  const int actor = host.ResolveActor(ActorAt(
      command, EventArgumentSlot("slide_actor_to_world_position", "actor")));
  MotionVector target = WorldTargetAt(
      command, WorldTargetSlotsOf("slide_actor_to_world_position"), host,
      actor);
  target.w = kKeepFacing;
  const std::uint8_t move_rate = ByteAt(
      command, EventArgumentSlot("slide_actor_to_world_position", "move_rate"));
  host.TranslateTo(actor, target,
                   host.SkipActive() ? kInstant : Rate(move_rate));
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorAttachment(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const std::uint16_t actor_reference =
      ActorAt(command, EventArgumentSlot("set_actor_attachment", "actor"));
  const std::uint16_t parent_reference =
      ActorAt(command, EventArgumentSlot("set_actor_attachment", "parent"));
  const int bone = command[EventArgumentSlot("set_actor_attachment", "bone")];
  const int actor = host.ResolveActor(actor_reference);
  const int parent = host.ResolveActor(parent_reference);
  if (parent >= kNonActorReference) {
    host.ReleaseAttachmentLock(actor);
  } else {
    host.AttachToParentBone(actor, {.parent = parent, .bone = bone});
  }
  return ScriptStep::kAdvance;
}

ScriptStep ScriptNavigateActorToWorldPos(const ScriptCommand& command,
                                         ScriptActorHost& host) {
  const int actor = host.ResolveActor(ActorAt(
      command, EventArgumentSlot("navigate_actor_to_world_position", "actor")));
  MotionVector target;
  target.x = HalfAt(command,
                    EventArgumentSlot("navigate_actor_to_world_position", "x"));
  target.z = HalfAt(command,
                    EventArgumentSlot("navigate_actor_to_world_position", "z"));
  target.w = kKeepFacing;
  if (host.SkipActive()) {
    host.TranslateTo(actor, target, kInstant);
  } else {
    host.BeginScriptedPath(actor, target);
  }
  FinishScriptedMove(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptTurnActorToFacing(const ScriptCommand& command,
                                   ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("turn_actor_to_facing", "actor")));
  const std::uint8_t facing =
      ByteAt(command, EventArgumentSlot("turn_actor_to_facing", "facing"));
  const auto direction = static_cast<std::int8_t>(
      command[EventArgumentSlot("turn_actor_to_facing", "direction")]);
  const int turn_rate = Rate(
      ByteAt(command, EventArgumentSlot("turn_actor_to_facing", "turn_rate")));
  if (direction != 0) {
    const int current = PlacementOf(host, actor).position.w;
    host.TurnBy(actor, FacingDelta(facing, direction, current), turn_rate);
  } else {
    host.TurnTo(actor, Wrap16(facing * kFacingUnitsPerByte), turn_rate);
  }
  MarkControlled(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptFaceOtherActor(const ScriptCommand& command,
                                ScriptActorHost& host) {
  const std::uint16_t actor_reference =
      ActorAt(command, EventArgumentSlot("face_other_actor", "actor"));
  const std::uint16_t target_reference =
      ActorAt(command, EventArgumentSlot("face_other_actor", "target_actor"));
  const int turn_rate =
      Rate(ByteAt(command, EventArgumentSlot("face_other_actor", "turn_rate")));
  const int actor = host.ResolveActor(actor_reference);
  const PackedTile tile =
      PlacementOf(host, host.ResolveActor(target_reference)).tile;
  host.TurnTowardTile(actor, tile, turn_rate);
  MarkControlled(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptFaceTile(const ScriptCommand& command, ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("face_tile", "actor")));
  // The original left the facing byte unset; a turn onto the actor's own tile
  // reads it, so it is zero here.
  const PackedTile tile = TileAt(command, TileSlotsOf("face_tile"));
  host.TurnTowardTile(
      actor, tile,
      Rate(ByteAt(command, EventArgumentSlot("face_tile", "turn_rate"))));
  MarkControlled(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptScaleActor(const ScriptCommand& command,
                            ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("scale_actor", "actor"));
  const MotionVector scale =
      VectorAt(command, {.x = EventArgumentSlot("scale_actor", "scale_x"),
                         .y = EventArgumentSlot("scale_actor", "scale_y"),
                         .z = EventArgumentSlot("scale_actor", "scale_z")});
  const int steps = command[EventArgumentSlot("scale_actor", "steps")];
  host.ScaleTo(host.ResolveActor(reference), scale, steps);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptRemoveActorGroup(const ScriptCommand& command,
                                  ScriptActorHost& host) {
  ForEachSelected(
      host, ActorAt(command, EventArgumentSlot("remove_actor_group", "actors")),
      [&](int actor) { host.RemoveScriptedActor(actor); });
  return ScriptStep::kAdvance;
}

ScriptStep ScriptWaitForActorFlags(const ScriptCommand& command,
                                   ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("wait_for_actor_flags", "actor")));
  const auto mask = static_cast<std::uint16_t>(
      command[EventArgumentSlot("wait_for_actor_flags", "state_mask")]);
  auto waiting =
      static_cast<std::uint16_t>(host.StateFlags(actor) ^ kSettledFlags);
  if ((mask & kPathWaitBit) != 0 && !host.ScriptedPathFinished(actor)) {
    waiting |= kPathWaitBit;
  }
  return (waiting & mask) != 0 ? ScriptStep::kHold : ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorColorOverride(const ScriptCommand& command,
                                       ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("set_actor_color_override", "actor"));
  const Render::ColorCode tint =
      ColorAt(command, ColorSlotsOf("set_actor_color_override"));
  const int actor = host.ResolveActor(reference);
  host.SetTint(actor, IsBlack(tint) ? std::nullopt
                                    : std::optional<Render::ColorCode>(tint));
  return ScriptStep::kAdvance;
}

ScriptStep ScriptQueueActorAnimation(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("queue_actor_animation", "actor"));
  const AnimationRequest request =
      AnimationAt(command, AnimationSlotsOf("queue_actor_animation"), host);
  host.QueueAnimation(host.ResolveActor(reference), request);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptRotateActorAxes(const ScriptCommand& command,
                                 ScriptActorHost& host) {
  const int actor = host.ResolveActor(
      ActorAt(command, EventArgumentSlot("rotate_actor_axes", "actor")));
  const bool relative =
      command[EventArgumentSlot("rotate_actor_axes", "relative")] != 0;
  const MotionVector rotation = VectorAt(
      command, {.x = EventArgumentSlot("rotate_actor_axes", "rotation_x"),
                .y = EventArgumentSlot("rotate_actor_axes", "rotation_y"),
                .z = EventArgumentSlot("rotate_actor_axes", "rotation_z")});
  const int turn_rate = Rate(
      ByteAt(command, EventArgumentSlot("rotate_actor_axes", "turn_rate")));
  if (relative) {
    host.RotateBy(actor, rotation, turn_rate);
  } else {
    host.RotateTo(actor, rotation, turn_rate);
  }
  MarkControlled(host, actor);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorHeadAngles(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("set_actor_head_angles", "actor"));
  MotionVector angles;
  angles.x =
      HalfAt(command, EventArgumentSlot("set_actor_head_angles", "pitch"));
  angles.y = HalfAt(command, EventArgumentSlot("set_actor_head_angles", "yaw"));
  const int rate = TrackingRate(ByteAt(
      command, EventArgumentSlot("set_actor_head_angles", "tracking_rate")));
  host.SetHeadTracking(host.ResolveActor(reference), kTrackAngles, angles,
                       rate);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptPlayActorAnimationAtFrame(const ScriptCommand& command,
                                           ScriptActorHost& host) {
  const std::uint16_t reference = ActorAt(
      command, EventArgumentSlot("play_actor_animation_at_frame", "actor"));
  AnimationRequest request = AnimationAt(
      command, AnimationSlotsOf("play_actor_animation_at_frame"), host);
  request.start_frame = command[EventArgumentSlot(
      "play_actor_animation_at_frame", "start_frame")];
  host.PlayAnimationAtFrame(host.ResolveActor(reference), request);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptQueueActorAnimationAtFrame(const ScriptCommand& command,
                                            ScriptActorHost& host) {
  const std::uint16_t reference = ActorAt(
      command, EventArgumentSlot("queue_actor_animation_at_frame", "actor"));
  AnimationRequest request = AnimationAt(
      command, AnimationSlotsOf("queue_actor_animation_at_frame"), host);
  request.start_frame = command[EventArgumentSlot(
      "queue_actor_animation_at_frame", "start_frame")];
  host.QueueAnimation(host.ResolveActor(reference), request);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorIdleAnimation(const ScriptCommand& command,
                                       ScriptActorHost& host) {
  const int actor = host.ResolveActor(ActorAt(
      command, EventArgumentSlot("set_actor_travel_animation", "actor")));
  const std::uint8_t bank =
      ByteAt(command,
             EventArgumentSlot("set_actor_travel_animation", "animation_bank"));
  const std::uint8_t index = ByteAt(
      command, EventArgumentSlot("set_actor_travel_animation", "animation"));
  host.SetTravelAnimation(actor, index == kNoAnimationByte
                                     ? kNoAnimation
                                     : host.AnimationBankBase(bank) + index);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptLookAtActor(const ScriptCommand& command,
                             ScriptActorHost& host) {
  const std::uint16_t actor_reference =
      ActorAt(command, EventArgumentSlot("look_at_actor", "actor"));
  const std::uint16_t target_reference =
      ActorAt(command, EventArgumentSlot("look_at_actor", "target_actor"));
  const int rate = TrackingRate(
      ByteAt(command, EventArgumentSlot("look_at_actor", "tracking_rate")));
  const int target = host.ResolveActor(target_reference);
  const int actor = host.ResolveActor(actor_reference);
  host.SetHeadTracking(actor,
                       target != kNonActorReference ? target : kTrackNothing,
                       std::nullopt, rate);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptLookAtWorldPos(const ScriptCommand& command,
                                ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("look_at_world_position", "actor"));
  const MotionVector point = VectorAt(
      command, {.x = EventArgumentSlot("look_at_world_position", "x"),
                .y = EventArgumentSlot("look_at_world_position", "y"),
                .z = EventArgumentSlot("look_at_world_position", "z")});
  const int rate = TrackingRate(ByteAt(
      command, EventArgumentSlot("look_at_world_position", "tracking_rate")));
  host.SetHeadTracking(host.ResolveActor(reference), kTrackPoint, point, rate);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptLoadObjectModel(const ScriptCommand& command,
                                 ScriptActorHost& host) {
  const int model = command[EventArgumentSlot("load_object_model", "model")];
  const ObjectModelRequest request{
      .slot = command[EventArgumentSlot("load_object_model", "slot")],
      .model = model,
      .texture_slot = command[EventArgumentSlot("load_object_model",
                                                "texture_slot_offset")] +
                      kFirstEffectTextureSlot};
  switch (command[EventArgumentSlot("load_object_model", "load_mode")]) {
    case kLoadModel:
      host.QueueSharedSequence(request.slot, model);
      break;
    case kLoadModelWithTextures:
      host.QueueSharedSequenceWithTextures(request);
      break;
    case kLoadEffectTextures:
      host.QueueSequenceEffectTextures(request);
      break;
    default:
      break;
  }
  return ScriptStep::kAdvance;
}

// The original held while the first free asset request was past slot 0, and
// went on once slot 0 was free or every request was busy.
ScriptStep ScriptWaitForObjectLoad(const ScriptCommand& /*command*/,
                                   ScriptActorHost& host) {
  return host.FindFreeAssetRequest() > 0 ? ScriptStep::kHold
                                         : ScriptStep::kAdvance;
}

ScriptStep ScriptReleaseObjectModel(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const auto selector = static_cast<unsigned>(
      command[EventArgumentSlot("release_object_model", "selector")]);
  if ((selector & kReleaseEffectTextures) != 0) {
    host.ReleaseSequenceEffectTextures(
        static_cast<int>(selector & kObjectSlotMask));
  } else if (host.UnloadSharedSequence(static_cast<int>(selector)) < 0) {
    return ScriptStep::kHold;
  }
  return host.SkipActive() ? ScriptStep::kAdvanceAndYield
                           : ScriptStep::kAdvance;
}

ScriptStep ScriptSelectObjectTextureBank(const ScriptCommand& command,
                                         ScriptActorHost& host) {
  host.SetSharedSequenceBank(
      command[EventArgumentSlot("select_object_texture_bank", "bank")]);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorOverlayPass(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("set_actor_overlay_pass", "actor"));
  Actors::CompanionStyle style;
  style.offset.x = static_cast<std::int8_t>(
      command[EventArgumentSlot("set_actor_overlay_pass", "offset_x")]);
  style.offset.y = static_cast<std::int8_t>(
      command[EventArgumentSlot("set_actor_overlay_pass", "offset_y")]);
  style.offset.z = static_cast<std::int8_t>(
      command[EventArgumentSlot("set_actor_overlay_pass", "offset_z")]);
  style.offset.depth_bias = ByteAt(
      command, EventArgumentSlot("set_actor_overlay_pass", "depth_bias"));
  style.color = ColorAt(command, ColorSlotsOf("set_actor_overlay_pass"));
  const int actor = host.ResolveActor(reference);
  host.SetCompanion(actor, IsBlack(style.color)
                               ? std::nullopt
                               : std::optional<Actors::CompanionStyle>(style));
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorWeaponDrawn(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const std::uint16_t selector =
      ActorAt(command, EventArgumentSlot("set_actor_weapon_drawn", "actors"));
  const std::uint8_t index = ByteAt(
      command, EventArgumentSlot("set_actor_weapon_drawn", "draw_state_index"));
  // The original read any byte index from its 121-entry table (#305).
  const std::optional<int> mode = host.WeaponDrawState(index);
  if (!mode.has_value()) {
    host.Refuse(ScriptActorRefusal::kWeaponDrawState, index);
    return ScriptStep::kAdvance;
  }
  ForEachSelected(host, selector,
                  [&](int actor) { host.SetBattleMode(actor, *mode); });
  return ScriptStep::kAdvance;
}

ScriptStep ScriptPlayActorAnimationSound(const ScriptCommand& command,
                                         ScriptActorHost& host) {
  const std::uint16_t reference = ActorAt(
      command, EventArgumentSlot("play_actor_weapon_draw_sound", "actor"));
  const int sound =
      command[EventArgumentSlot("play_actor_weapon_draw_sound", "sound")];
  host.PlayWeaponDrawSound(host.ResolveActor(reference), sound);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetNpcUpdatesEnabled(const ScriptCommand& command,
                                      ScriptActorHost& host) {
  host.SetOtherLogicEnabled(
      command[EventArgumentSlot("set_npc_updates_enabled", "enabled")]);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptRestoreActorVitals(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  host.RestoreVitals(host.ResolveActor(
      ActorAt(command, EventArgumentSlot("restore_actor_vitals", "actor"))));
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorEquipmentModels(const ScriptCommand& command,
                                         ScriptActorHost& host) {
  const int actor = host.ResolveActor(ActorAt(
      command, EventArgumentSlot("set_actor_equipment_models", "actor")));
  const std::uint8_t blade =
      ByteAt(command, EventArgumentSlot("set_actor_equipment_models", "blade"));
  const std::uint8_t shield = ByteAt(
      command, EventArgumentSlot("set_actor_equipment_models", "shield"));
  if (blade == kRefreshEquipment) {
    host.RefreshEquipmentModels(actor);
  } else {
    host.LoadEquipmentModels(actor, {.blade = blade, .shield = shield});
  }
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorYawOscillation(const ScriptCommand& command,
                                        ScriptActorHost& host) {
  const std::uint16_t reference =
      ActorAt(command, EventArgumentSlot("set_actor_yaw_oscillation", "actor"));
  const int rate =
      command[EventArgumentSlot("set_actor_yaw_oscillation", "rate")];
  host.SetRootSpin(host.ResolveActor(reference), rate);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptClearAshleyStatusEffects(const ScriptCommand& /*command*/,
                                          ScriptActorHost& host) {
  host.PreserveAshleyStatuses();
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetActorRenderMode(const ScriptCommand& command,
                                    ScriptActorHost& host) {
  const std::uint16_t reference = ActorAt(
      command, EventArgumentSlot("start_actor_appearance_transition", "actor"));
  const int mode =
      command[EventArgumentSlot("start_actor_appearance_transition", "mode")];
  host.StartAppearanceTransition(host.ResolveActor(reference), mode);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSetEnteredDoor(const ScriptCommand& command,
                                 ScriptActorHost& host) {
  host.MarkEnteredDoor(command[EventArgumentSlot("mark_entered_door", "door")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandStoreActorRangeBearing(const ScriptCommand& command,
                                         ScriptActorHost& host) {
  const std::uint16_t first = ActorAt(
      command,
      EventArgumentSlot("store_actor_range_and_bearing", "first_actor"));
  const std::uint16_t second = ActorAt(
      command,
      EventArgumentSlot("store_actor_range_and_bearing", "second_actor"));
  const std::uint8_t scale = ByteAt(
      command,
      EventArgumentSlot("store_actor_range_and_bearing", "distance_scale"));
  const int flag = command[EventArgumentSlot("store_actor_range_and_bearing",
                                             "destination_flag")];
  const PlanarDelta delta = DeltaBetween(host, first, second);
  std::uint8_t range = kOutOfRange;
  if (scale == 0) {
    // The original divided by the zero scale (#304).
    host.Refuse(ScriptActorRefusal::kZeroDistanceScale, flag);
  } else {
    const int scaled = PlanarDistance(delta) / scale;
    if (scaled < kByteRange) range = static_cast<std::uint8_t>(scaled);
  }
  host.SetFlag(flag, range);
  const int bearing = Core::Math::Arctangent2(delta.x, delta.z);
  host.SetFlag(flag + 1, static_cast<std::uint8_t>((bearing >> kBearingShift) &
                                                   kByteMask));
  return ScriptStep::kAdvance;
}

ScriptStep CommandSetActorActivity(const ScriptCommand& command,
                                   ScriptActorHost& host) {
  const std::uint16_t selector =
      ActorAt(command, EventArgumentSlot("set_actor_activity", "actors"));
  const int enabled =
      command[EventArgumentSlot("set_actor_activity", "enabled")];
  ForEachSelected(host, selector,
                  [&](int actor) { host.SetLogicEnabled(actor, enabled); });
  return ScriptStep::kAdvance;
}

ScriptStep CommandAwardMiscLoot(const ScriptCommand& command,
                                ScriptActorHost& host) {
  if (!host.MenuTransitionActive()) {
    ScriptLoot loot;
    loot.first_item =
        HalfAt(command, EventArgumentSlot("award_misc_loot", "first_item"));
    loot.first_count =
        ByteAt(command, EventArgumentSlot("award_misc_loot", "first_count"));
    loot.second_item =
        HalfAt(command, EventArgumentSlot("award_misc_loot", "second_item"));
    loot.second_count =
        ByteAt(command, EventArgumentSlot("award_misc_loot", "second_count"));
    host.PresentScriptedLoot(loot);
    host.SetMenuTransitionActive(true);
    return ScriptStep::kHold;
  }
  if (host.UpdateRewardSequence() == 0) {
    host.SetMenuTransitionActive(false);
    return ScriptStep::kAdvanceAndYield;
  }
  return ScriptStep::kHold;
}

ScriptStep CommandConsumeMiscItem(const ScriptCommand& command,
                                  ScriptActorHost& host) {
  host.ConsumeMiscItem(command[EventArgumentSlot("consume_misc_item", "item")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandStoreActorDistance(const ScriptCommand& command,
                                     ScriptActorHost& host) {
  const std::uint16_t first = ActorAt(
      command, EventArgumentSlot("store_actor_distance", "first_actor"));
  const std::uint16_t second = ActorAt(
      command, EventArgumentSlot("store_actor_distance", "second_actor"));
  const int flag =
      command[EventArgumentSlot("store_actor_distance", "destination_flag")];
  const int distance = PlanarDistance(DeltaBetween(host, first, second));
  host.SetFlag(
      flag, static_cast<std::uint8_t>((distance / kDistanceUnit) & kByteMask));
  return ScriptStep::kAdvance;
}

}  // namespace VS::Event
