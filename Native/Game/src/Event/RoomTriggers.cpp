#include "Event/RoomTriggers.hpp"

#include <limits>
#include <memory>
#include <new>
#include <span>
#include <utility>
#include <vector>

#include "Event/ScriptProgram.hpp"

namespace VS::Event {
namespace {

using ConditionType = Content::TriggerTest;
using Content::TriggerArguments;
using EventIdLimits = std::numeric_limits<std::int16_t>;

constexpr std::uint16_t kDirectActorBit = 0x1000;
constexpr std::uint16_t kActorSlotMask = 0x1F;
constexpr std::uint32_t kPlayerTriggerBlockFlags = 0x104000;
constexpr int kWorldUnitsPerHeight = 128;
constexpr int kFacingQuarterShift = 2;
constexpr std::uint32_t kLargestEventId = EventIdLimits::max();

enum class ConditionResult {
  kNoMatch,
  kMatch,
  kUnresolvedActor,
  kRefused,
};

ConditionResult Result(bool matches) {
  return matches ? ConditionResult::kMatch : ConditionResult::kNoMatch;
}

bool AtTile(const TriggerPlacement& placement, const TriggerArguments& args) {
  return placement.tile.x == args.tile_x && placement.tile.z == args.tile_z;
}

bool InRectangle(const TriggerPlacement& placement,
                 const TriggerArguments& args) {
  return placement.tile.x >= args.tile_x &&
         placement.tile.x < args.tile_x + args.width &&
         placement.tile.z >= args.tile_z &&
         placement.tile.z < args.tile_z + args.height;
}

ConditionResult StoreOrTest(RoomTriggerHost& host, const TriggerArguments& args,
                            int value) {
  const std::int16_t narrowed = static_cast<std::int16_t>(value);
  if (args.store_flag != 0) {
    host.SetFlag(args.store_flag, narrowed);
    return ConditionResult::kMatch;
  }
  return Result(narrowed != 0);
}

ConditionResult CompareFlags(RoomTriggerHost& host,
                             const TriggerArguments& args, bool flag_pair) {
  using Comparison = Content::TriggerComparison;
  const int left = host.Flag(args.flag);
  const int right = flag_pair ? host.Flag(args.other_flag) : args.immediate;
  switch (static_cast<Comparison>(args.comparison)) {
    case Comparison::kLessOrEqual:
      return Result(left <= right);
    case Comparison::kGreaterOrEqual:
      return Result(left >= right);
    case Comparison::kEqual:
      return Result(left == right);
    case Comparison::kNotEqual:
      return Result(left != right);
    case Comparison::kLess:
      return Result(left < right);
    case Comparison::kGreater:
      return Result(left > right);
    default:
      return ConditionResult::kNoMatch;
  }
}

ConditionResult ActorPosition(RoomTriggerHost& host, int actor,
                              const TriggerArguments& args, bool rectangle,
                              std::size_t location) {
  const auto placement = host.ActorPlacement(actor);
  if (!placement) {
    host.Refuse(RoomTriggerRefusal::kMissingPlacement, location);
    return ConditionResult::kRefused;
  }
  return Result(rectangle ? InRectangle(*placement, args)
                          : AtTile(*placement, args));
}

ConditionResult ReferencedActor(RoomTriggerHost& host, ConditionType type,
                                const TriggerArguments& args,
                                std::size_t location) {
  const auto actor = host.ResolveActor(static_cast<std::uint16_t>(args.actor));
  if (!actor) {
    return ConditionResult::kUnresolvedActor;
  }
  switch (type) {
    case ConditionType::kActorHp:
      return StoreOrTest(host, args, host.ActorHpPercentage(*actor));
    case ConditionType::kActorTile:
    case ConditionType::kActorRectangle:
      return ActorPosition(host, *actor, args,
                           type == ConditionType::kActorRectangle, location);
    case ConditionType::kActorRetention:
      return Result(host.ActorRetainedAfterDefeat(*actor));
    default:
      return ConditionResult::kNoMatch;
  }
}

ConditionResult ActorPair(RoomTriggerHost& host, const TriggerArguments& args,
                          const RoomTriggerContext& context) {
  const auto* pair = std::get_if<TriggerActorPair>(&context);
  if (pair == nullptr) {
    return ConditionResult::kNoMatch;
  }
  const auto actor = host.ResolveActor(static_cast<std::uint16_t>(args.actor));
  const auto other =
      host.ResolveActor(static_cast<std::uint16_t>(args.other_actor));
  return Result(actor && other && *actor == pair->actor &&
                *other == pair->other);
}

ConditionResult GimmickPosition(RoomTriggerHost& host,
                                const TriggerArguments& args) {
  const auto placement = host.GimmickPlacement(args.gimmick);
  if (!placement) {
    return ConditionResult::kNoMatch;
  }
  return Result(
      AtTile(*placement, args) &&
      (args.level == 0 ||
       -(placement->world_y / kWorldUnitsPerHeight) + 1 == args.level) &&
      (args.facing == 0 ||
       (placement->facing >> kFacingQuarterShift) + 1 == args.facing));
}

ConditionResult CheckCondition(RoomTriggerHost& host, ConditionType type,
                               const TriggerArguments& args,
                               const RoomTriggerContext& context,
                               std::size_t location) {
  switch (type) {
    case ConditionType::kPlayerTile:
    case ConditionType::kPlayerRectangle:
      return ActorPosition(host, 0, args,
                           type == ConditionType::kPlayerRectangle, location);
    case ConditionType::kFlagImmediate:
    case ConditionType::kFlagPair:
      return CompareFlags(host, args, type == ConditionType::kFlagPair);
    case ConditionType::kActorPresence: {
      const auto reference = static_cast<std::uint16_t>(args.actor);
      return Result(
          (reference & kDirectActorBit) != 0
              ? host.ActorPresent(reference & kActorSlotMask)
              : host.FindActorByModel(static_cast<std::int16_t>(reference))
                    .has_value());
    }
    case ConditionType::kDispositionCount:
      return StoreOrTest(host, args,
                         host.CountActorsByDisposition(args.disposition));
    case ConditionType::kActorPair:
      return ActorPair(host, args, context);
    case ConditionType::kActorHp:
    case ConditionType::kActorTile:
    case ConditionType::kActorRectangle:
    case ConditionType::kActorRetention:
      return ReferencedActor(host, type, args, location);
    case ConditionType::kContextTile: {
      const auto* tile = std::get_if<TriggerTile>(&context);
      return Result(tile != nullptr && tile->x == args.tile_x &&
                    tile->z == args.tile_z);
    }
    case ConditionType::kPlayerState:
      return Result((host.ActorStateFlags(0) & kPlayerTriggerBlockFlags) == 0);
    case ConditionType::kInventoryCount:
      return StoreOrTest(host, args, host.CountInventoryItem(args.item));
    case ConditionType::kGimmickPosition:
      return GimmickPosition(host, args);
    case ConditionType::kGimmickHeight:
      // Narrow only after division; negating INT_MIN directly is undefined.
      return StoreOrTest(
          host, args,
          -(host.GimmickSupportHeight({args.tile_x, args.tile_z}) /
            kWorldUnitsPerHeight));
    default:
      host.Refuse(RoomTriggerRefusal::kCondition, location);
      return ConditionResult::kRefused;
  }
}

RoomTriggerResult StartTriggerEvent(RoomTriggerHost& host,
                                    const Content::RoomTrigger& trigger,
                                    std::size_t index) {
  if (trigger.target > kLargestEventId) {
    host.Refuse(RoomTriggerRefusal::kTarget, index);
    return RoomTriggerResult::kRefused;
  }
  host.QueueEvent(trigger.run == Content::RoomTriggerRun::kDoorScript
                      ? EventSource::kDoorScript
                      : EventSource::kEventFile,
                  static_cast<std::int16_t>(trigger.target), false);
  return RoomTriggerResult::kStarted;
}

RoomTriggerResult EvaluateTrigger(RoomTriggerHost& host,
                                  const Content::RoomTrigger& trigger,
                                  std::size_t index,
                                  const RoomTriggerContext& context) {
  for (const auto& condition : trigger.conditions) {
    if (condition.type == 0 ||
        condition.type > Content::kTriggerConditionTypes) {
      host.Refuse(RoomTriggerRefusal::kCondition, index);
      return RoomTriggerResult::kRefused;
    }
    if (!condition.arguments || !Content::room_gameplay::ValidTriggerArguments(
                                    condition.type, *condition.arguments)) {
      host.Refuse(RoomTriggerRefusal::kConditionOperands, index);
      return RoomTriggerResult::kRefused;
    }
    const auto result =
        CheckCondition(host, static_cast<ConditionType>(condition.type),
                       *condition.arguments, context, index);
    if (result == ConditionResult::kRefused) {
      return RoomTriggerResult::kRefused;
    }
    if (result == ConditionResult::kUnresolvedActor ||
        (result == ConditionResult::kMatch) == condition.negated) {
      return RoomTriggerResult::kNoMatch;
    }
  }
  return StartTriggerEvent(host, trigger, index);
}

}  // namespace

RoomEventCopy RoomEventSections::Copy(const RoomEventInput& input) {
  try {
    std::unique_ptr<RoomEventSections> sections(new RoomEventSections());
    sections->triggers_.assign(input.triggers.begin(), input.triggers.end());
    if (input.entry_script != nullptr) {
      auto program = MakeScriptProgram(*input.entry_script, "entry script");
      if (!program) {
        return std::unexpected(
            RoomEventLoadError{RoomEventRefusal::kEntryScript});
      }
      sections->entry_program_ = std::move(*program);
    }
    sections->door_programs_.reserve(input.door_scripts.size());
    for (std::size_t entry = 0; entry < input.door_scripts.size(); ++entry) {
      const auto& script = input.door_scripts[entry];
      if (!script) {
        sections->door_programs_.emplace_back();
        continue;
      }
      auto program = MakeScriptProgram(*script, "door script");
      if (!program) {
        return std::unexpected(
            RoomEventLoadError{RoomEventRefusal::kDoorScript, entry});
      }
      sections->door_programs_.push_back(std::move(*program));
    }
    return RoomEventLease(std::move(sections));
  } catch (const std::bad_alloc&) {
    return std::unexpected(RoomEventLoadError{RoomEventRefusal::kAllocation});
  }
}

// decomp: BATTLE.PRG loadMpdClearedScriptDoorSections
// (src/BATTLE/BATTLE.PRG/4DEA8.c:4850; was _loadMpdClearedScriptDoorSections).
RoomEventLoad LoadRoomEventSections(RoomEventInput input,
                                    RoomEventSectionHost& host) {
  constexpr std::int16_t kWaitingForRoom = 1;
  constexpr std::int16_t kRoomReady = 2;
  constexpr std::int16_t kStopForRoom = 3;
  constexpr int kRoomLoadFlag = 0xA9;
  constexpr int kRoomFlagFirst = 32;
  constexpr int kRoomFlagEnd = 64;
  const std::int16_t transition = host.RoomChangeState();
  if (transition == kWaitingForRoom) {
    input.entry_script = nullptr;
  }
  const auto prepared = host.CopySections(input);
  if (!prepared) {
    host.Refuse(prepared.error());
    return std::unexpected(prepared.error());
  }
  host.SetFlag(kRoomLoadFlag, 0);
  if (!input.first_entry) {
    for (int flag = kRoomFlagFirst; flag < kRoomFlagEnd; ++flag) {
      host.SetFlag(flag, 0);
    }
  }
  host.PublishSections(*prepared);
  if (transition == kWaitingForRoom) {
    host.SetRoomChangeState(kRoomReady);
    return RoomEventLoadResult::kContinuingEvent;
  }
  if (transition == kStopForRoom) {
    host.SetPlaybackPhase(PlaybackPhase::kIdle);
    host.SetRoomChangeState(0);
    host.SetStartConfirmed(false);
  }
  host.SetRoomEntryPending(input.entry_script != nullptr);
  if (input.entry_script != nullptr) {
    host.BindEntryScript(*prepared);
  }
  return RoomEventLoadResult::kReady;
}

// decomp: BATTLE.PRG func_800BEB34 (src/BATTLE/BATTLE.PRG/4DEA8.c:4899).
void FreeRoomEventSections(RoomEventSectionHost& host) {
  constexpr std::int16_t kStopForRoom = 3;
  if (host.RoomChangeState() == kStopForRoom) {
    host.ReleaseScriptActorControl();
  }
  host.PublishSections({});
}

// decomp: BATTLE.PRG func_800BEBEC (src/BATTLE/BATTLE.PRG/4DEA8.c:4922).
void ReleaseZoneEventResources() {}

// decomp: BATTLE.PRG func_800BEC58 (src/BATTLE/BATTLE.PRG/4DEA8.c:4945)
RoomTriggerResult EvaluateRoomEventTriggers(
    const RoomTriggerQuery& query,
    std::optional<std::span<const Content::RoomTrigger>> triggers,
    RoomTriggerHost& host) {
  if (query.request == RoomTriggerRequest::kPlaybackStatus) {
    return host.Phase() == PlaybackPhase::kIdle ? RoomTriggerResult::kNoMatch
                                                : RoomTriggerResult::kBusy;
  }
  if (query.request == RoomTriggerRequest::kRoomEntry &&
      host.RoomEntryPending()) {
    host.ConsumeRoomEntry();
    host.QueueEvent(EventSource::kRoomEntryScript, host.CurrentEventId(), true);
    return RoomTriggerResult::kStarted;
  }
  if (query.request == RoomTriggerRequest::kDirectEvent) {
    host.QueueEvent(EventSource::kEventFile, query.event_id, true);
    return RoomTriggerResult::kStarted;
  }
  if (host.Phase() != PlaybackPhase::kIdle && host.DirectRequest()) {
    return RoomTriggerResult::kBusy;
  }
  if (!triggers) {
    host.Refuse(RoomTriggerRefusal::kMissingSection, 0);
    return RoomTriggerResult::kRefused;
  }
  const auto request = static_cast<std::uint16_t>(query.request);
  for (std::size_t index = 0; index < triggers->size(); ++index) {
    const Content::RoomTrigger& trigger = (*triggers)[index];
    if ((trigger.requests & request) == 0) {
      continue;
    }
    const auto result = EvaluateTrigger(host, trigger, index, query.context);
    if (result != RoomTriggerResult::kNoMatch) {
      return result;
    }
  }
  return RoomTriggerResult::kNoMatch;
}

}  // namespace VS::Event
