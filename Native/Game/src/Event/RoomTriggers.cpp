#include "Event/RoomTriggers.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace VS::Event {
namespace {

using Operands = std::span<const std::uint8_t>;
using Image = std::vector<std::uint8_t>;
using EventIdLimits = std::numeric_limits<std::int16_t>;

constexpr std::uint16_t kDirectActorBit = 0x1000;
constexpr std::uint16_t kActorSlotMask = 0x1F;
constexpr std::uint32_t kPlayerTriggerBlockFlags = 0x104000;
constexpr int kWorldUnitsPerHeight = 128;
constexpr int kFacingQuarterShift = 2;
// Each condition's MPD size: its type byte and then its operands.
constexpr auto kConditionBytes = std::to_array<std::size_t>(
    {0, 3, 5, 4, 3, 4, 5, 5, 3, 1, 5, 6, 5, 5, 7, 4, 3});
constexpr std::size_t kFollowingHalfwordOperand = 2;
constexpr std::uint32_t kLargestEventId = EventIdLimits::max();

// The script VM's image of one event script (ScriptControl.cpp header).
constexpr std::size_t kScriptHeaderBytes = 0x10;
constexpr std::size_t kDialogAt = 2;
constexpr std::size_t kFrameStylesAt = 4;
constexpr std::size_t kVibrationsAt = 6;

enum class ConditionType : std::uint8_t {
  kPlayerTile = 1,
  kPlayerRectangle = 2,
  kFlagImmediate = 3,
  kActorPresence = 4,
  kDispositionCount = 5,
  kActorPair = 6,
  kActorHp = 7,
  kContextTile = 8,
  kPlayerState = 9,
  kInventoryCount = 10,
  kGimmickPosition = 11,
  kGimmickHeight = 12,
  kActorTile = 13,
  kActorRectangle = 14,
  kFlagPair = 15,
  kActorRetention = 16,
};

enum class Comparison : std::uint8_t {
  kLessOrEqual = 0x00,
  kGreaterOrEqual = 0x10,
  kEqual = 0x20,
  kNotEqual = 0x30,
  kLess = 0x40,
  kGreater = 0x50,
};

enum class ConditionResult {
  kNoMatch,
  kMatch,
  kUnresolvedActor,
  kRefused,
};

ConditionResult Result(bool matches) {
  return matches ? ConditionResult::kMatch : ConditionResult::kNoMatch;
}

bool AtTile(const TriggerPlacement& placement, Operands operands,
            std::size_t index) {
  return placement.tile.x == OperandByte(operands, index) &&
         placement.tile.z == OperandByte(operands, index + 1);
}

bool InRectangle(const TriggerPlacement& placement, Operands operands,
                 std::size_t index) {
  constexpr std::size_t kRectangleHeightOffset = 3;
  const int left = OperandByte(operands, index);
  const int top = OperandByte(operands, index + 1);
  return placement.tile.x >= left &&
         placement.tile.x < left + OperandByte(operands, index + 2) &&
         placement.tile.z >= top &&
         placement.tile.z <
             top + OperandByte(operands, index + kRectangleHeightOffset);
}

ConditionResult StoreOrTest(RoomTriggerHost& host, Operands operands,
                            std::size_t flag_index, int value) {
  const std::int16_t narrowed = static_cast<std::int16_t>(value);
  const std::int16_t flag = OperandHalf(operands, flag_index);
  if (flag != 0) {
    host.SetFlag(flag, narrowed);
    return ConditionResult::kMatch;
  }
  return Result(narrowed != 0);
}

ConditionResult CompareFlags(RoomTriggerHost& host, Operands operands,
                             bool flag_pair) {
  constexpr int kFlagHighMask = 0xF;
  constexpr int kFlagHighShift = 6;
  constexpr int kFlagLowShift = 2;
  constexpr int kSecondFlagHighMask = 3;
  constexpr int kByteBits = 8;
  constexpr int kComparisonMask = 0xF0;
  const int left_id =
      ((OperandByte(operands, 0) & kFlagHighMask) << kFlagHighShift) |
      (OperandByte(operands, 1) >> kFlagLowShift);
  const int left = host.Flag(left_id);
  const int right =
      flag_pair ? host.Flag(((OperandByte(operands, 1) & kSecondFlagHighMask)
                             << kByteBits) |
                            OperandByte(operands, 2))
                : OperandByte(operands, 2);
  switch (static_cast<Comparison>(OperandByte(operands, 0) & kComparisonMask)) {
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
                              Operands operands, std::size_t index,
                              bool rectangle, std::size_t location) {
  const auto placement = host.ActorPlacement(actor);
  if (!placement) {
    host.Refuse(RoomTriggerRefusal::kMissingPlacement, location);
    return ConditionResult::kRefused;
  }
  return Result(rectangle ? InRectangle(*placement, operands, index)
                          : AtTile(*placement, operands, index));
}

ConditionResult ReferencedActor(RoomTriggerHost& host, ConditionType type,
                                Operands operands, std::size_t location) {
  const auto actor =
      host.ResolveActor(static_cast<std::uint16_t>(OperandHalf(operands, 0)));
  if (!actor) {
    return ConditionResult::kUnresolvedActor;
  }
  constexpr std::size_t kActorPositionIndex = 2;
  switch (type) {
    case ConditionType::kActorHp:
      return StoreOrTest(host, operands, kActorPositionIndex,
                         host.ActorHpPercentage(*actor));
    case ConditionType::kActorTile:
      return ActorPosition(host, *actor, operands, kActorPositionIndex, false,
                           location);
    case ConditionType::kActorRectangle:
      return ActorPosition(host, *actor, operands, kActorPositionIndex, true,
                           location);
    case ConditionType::kActorRetention:
      return Result(host.ActorRetainedAfterDefeat(*actor));
    default:
      return ConditionResult::kNoMatch;
  }
}

ConditionResult ActorPair(RoomTriggerHost& host, Operands operands,
                          const RoomTriggerContext& context) {
  const auto* pair = std::get_if<TriggerActorPair>(&context);
  if (pair == nullptr) {
    return ConditionResult::kNoMatch;
  }
  const auto actor =
      host.ResolveActor(static_cast<std::uint16_t>(OperandHalf(operands, 0)));
  constexpr std::size_t kOtherActorIndex = 2;
  const auto other = host.ResolveActor(
      static_cast<std::uint16_t>(OperandHalf(operands, kOtherActorIndex)));
  return Result(actor && other && *actor == pair->actor &&
                *other == pair->other);
}

ConditionResult GimmickPosition(RoomTriggerHost& host, Operands operands) {
  const auto placement = host.GimmickPlacement(OperandByte(operands, 0));
  if (!placement) {
    return ConditionResult::kNoMatch;
  }
  constexpr std::size_t kTileIndex = 1;
  constexpr std::size_t kHeightIndex = 3;
  constexpr std::size_t kFacingIndex = 4;
  const int height = OperandByte(operands, kHeightIndex);
  const int facing = OperandByte(operands, kFacingIndex);
  return Result(AtTile(*placement, operands, kTileIndex) &&
                (height == 0 ||
                 -(placement->world_y / kWorldUnitsPerHeight) + 1 == height) &&
                (facing == 0 ||
                 (placement->facing >> kFacingQuarterShift) + 1 == facing));
}

// The condition's type and operand count were checked against
// kConditionBytes.
ConditionResult CheckCondition(RoomTriggerHost& host,
                               const Content::RoomTriggerCondition& condition,
                               const RoomTriggerContext& context,
                               std::size_t location) {
  const auto type = static_cast<ConditionType>(condition.type);
  const Operands operands = condition.operands;
  switch (type) {
    case ConditionType::kPlayerTile:
    case ConditionType::kPlayerRectangle:
      return ActorPosition(host, 0, operands, 0,
                           type == ConditionType::kPlayerRectangle, location);
    case ConditionType::kFlagImmediate:
    case ConditionType::kFlagPair:
      return CompareFlags(host, operands, type == ConditionType::kFlagPair);
    case ConditionType::kActorPresence: {
      const auto reference =
          static_cast<std::uint16_t>(OperandHalf(operands, 0));
      return Result(
          (reference & kDirectActorBit) != 0
              ? host.ActorPresent(reference & kActorSlotMask)
              : host.FindActorByModel(static_cast<std::int16_t>(reference))
                    .has_value());
    }
    case ConditionType::kDispositionCount:
      return StoreOrTest(
          host, operands, 1,
          host.CountActorsByDisposition(OperandByte(operands, 0)));
    case ConditionType::kActorPair:
      return ActorPair(host, operands, context);
    case ConditionType::kActorHp:
    case ConditionType::kActorTile:
    case ConditionType::kActorRectangle:
    case ConditionType::kActorRetention:
      return ReferencedActor(host, type, operands, location);
    case ConditionType::kContextTile: {
      const auto* tile = std::get_if<TriggerTile>(&context);
      return Result(tile != nullptr && tile->x == OperandByte(operands, 0) &&
                    tile->z == OperandByte(operands, 1));
    }
    case ConditionType::kPlayerState:
      return Result((host.ActorStateFlags(0) & kPlayerTriggerBlockFlags) == 0);
    case ConditionType::kInventoryCount:
      return StoreOrTest(host, operands, kFollowingHalfwordOperand,
                         host.CountInventoryItem(OperandHalf(operands, 0)));
    case ConditionType::kGimmickPosition:
      return GimmickPosition(host, operands);
    case ConditionType::kGimmickHeight:
      // Narrow only after division; negating INT_MIN directly is undefined.
      return StoreOrTest(
          host, operands, kFollowingHalfwordOperand,
          -(host.GimmickSupportHeight(
                {OperandByte(operands, 0), OperandByte(operands, 1)}) /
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
    if (condition.type == 0 || condition.type >= kConditionBytes.size()) {
      host.Refuse(RoomTriggerRefusal::kCondition, index);
      return RoomTriggerResult::kRefused;
    }
    if (condition.operands.size() + 1 != kConditionBytes[condition.type]) {
      host.Refuse(RoomTriggerRefusal::kConditionOperands, index);
      return RoomTriggerResult::kRefused;
    }
    const auto result = CheckCondition(host, condition, context, index);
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

std::size_t ScriptImageBytes(const Content::RoomEventScript& script) {
  return kScriptHeaderBytes + script.code.size() +
         script.dialog_strings.size() + script.frame_styles.size() +
         script.vibrations.size();
}

void PutHalf(Image& image, std::size_t at, std::size_t value) {
  constexpr std::size_t kByteMask = 0xFF;
  constexpr unsigned kByteBits = 8;
  image[at] = static_cast<std::uint8_t>(value & kByteMask);
  image[at + 1] = static_cast<std::uint8_t>((value >> kByteBits) & kByteMask);
}

// The script's image: its header and then its code, dialog strings, frame
// styles and vibrations.
Image ScriptImage(const Content::RoomEventScript& script) {
  const std::size_t dialog = kScriptHeaderBytes + script.code.size();
  const std::size_t styles = dialog + script.dialog_strings.size();
  const std::size_t vibrations = styles + script.frame_styles.size();
  Image image(kScriptHeaderBytes);
  image.reserve(ScriptImageBytes(script));
  PutHalf(image, 0, ScriptImageBytes(script));
  PutHalf(image, kDialogAt, dialog);
  PutHalf(image, kFrameStylesAt, styles);
  PutHalf(image, kVibrationsAt, vibrations);
  for (const auto* region : {&script.code, &script.dialog_strings,
                             &script.frame_styles, &script.vibrations}) {
    std::ranges::transform(
        *region, std::back_inserter(image),
        [](std::byte value) { return std::to_integer<std::uint8_t>(value); });
  }
  return image;
}

// The room's script image bytes, without allocating. Refuses an image over
// the VM's script buffer.
std::expected<std::size_t, RoomEventLoadError> ScriptImagesBytes(
    const RoomEventInput& input) {
  std::size_t total = 0;
  if (input.entry_script != nullptr) {
    const std::size_t bytes = ScriptImageBytes(*input.entry_script);
    if (bytes > kEventScriptBytes) {
      return std::unexpected(
          RoomEventLoadError{RoomEventRefusal::kEntryScriptExtent, bytes});
    }
    total += bytes;
  }
  for (const auto& script : input.door_scripts) {
    if (!script) {
      continue;
    }
    const std::size_t bytes = ScriptImageBytes(*script);
    if (bytes > kEventScriptBytes) {
      return std::unexpected(
          RoomEventLoadError{RoomEventRefusal::kDoorExtent, bytes});
    }
    total += bytes;
  }
  return total;
}

}  // namespace

RoomEventCopy RoomEventSections::Copy(const RoomEventInput& input) {
  const auto bytes = ScriptImagesBytes(input);
  if (!bytes) {
    return std::unexpected(bytes.error());
  }
  try {
    std::unique_ptr<RoomEventSections> sections(new RoomEventSections());
    sections->triggers_.assign(input.triggers.begin(), input.triggers.end());
    if (input.entry_script != nullptr) {
      sections->entry_script_ = ScriptImage(*input.entry_script);
    }
    std::ranges::transform(input.door_scripts,
                           std::back_inserter(sections->door_scripts_),
                           [](const auto& script) {
                             return script ? ScriptImage(*script) : Image{};
                           });
    return RoomEventLease(std::move(sections));
  } catch (const std::bad_alloc&) {
    return std::unexpected(
        RoomEventLoadError{RoomEventRefusal::kAllocation, *bytes});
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
