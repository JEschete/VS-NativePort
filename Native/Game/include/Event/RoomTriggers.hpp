#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "Content/RoomGameplay.hpp"
#include "Event/ScriptProgram.hpp"
#include "Event/ScriptVm.hpp"

namespace VS::Event {

// The room's trigger and script records (Content::RoomGameplay), borrowed
// while the room's events load.
struct RoomEventInput {
  std::span<const Content::RoomTrigger> triggers = {};
  const Content::RoomEventScript* entry_script = nullptr;
  std::span<const std::optional<Content::RoomEventScript>> door_scripts = {};
  bool first_entry = false;
};

enum class RoomEventRefusal : std::uint8_t {
  // The entry script, or the door script at entry `detail`, is not a program
  // the VM can run.
  kEntryScript,
  kDoorScript,
  kAllocation,
  kSourcePreparation,
};

struct RoomEventLoadError {
  RoomEventRefusal reason;
  // The refused door script's entry; otherwise unused.
  std::size_t detail = 0;
  friend bool operator==(const RoomEventLoadError&,
                         const RoomEventLoadError&) = default;
};

class RoomEventSections;
using RoomEventLease = std::shared_ptr<const RoomEventSections>;
using RoomEventCopy = std::expected<RoomEventLease, RoomEventLoadError>;

// A loaded room's immutable events: its triggers, and its entry and door
// scripts as the programs the script VM runs. The current room and an
// executing door script can retain independent leases, including while the
// next room replaces them.
class RoomEventSections {
 public:
  // A lease even for a room without events; a null lease is no loaded room.
  // Refuses a script which is not a valid program.
  [[nodiscard]] static RoomEventCopy Copy(const RoomEventInput& input);
  RoomEventSections(const RoomEventSections&) = delete;
  RoomEventSections& operator=(const RoomEventSections&) = delete;
  RoomEventSections(RoomEventSections&&) = delete;
  RoomEventSections& operator=(RoomEventSections&&) = delete;
  ~RoomEventSections() = default;

  [[nodiscard]] std::span<const Content::RoomTrigger> Triggers() const {
    return triggers_;
  }
  [[nodiscard]] bool HasDoorScript(std::size_t entry) const {
    return DoorProgram(entry) != nullptr;
  }
  // The entry script's program; null without an entry script.
  [[nodiscard]] const ScriptProgram* EntryProgram() const {
    return entry_program_.get();
  }
  // The program of the door script at a door event's entry; null for an
  // entry without a script.
  [[nodiscard]] const ScriptProgram* DoorProgram(std::size_t entry) const {
    return entry < door_programs_.size() ? door_programs_[entry].get()
                                         : nullptr;
  }

 private:
  RoomEventSections() = default;
  std::vector<Content::RoomTrigger> triggers_;
  std::shared_ptr<const ScriptProgram> entry_program_;
  std::vector<std::shared_ptr<const ScriptProgram>> door_programs_;
};

enum class RoomEventLoadResult : std::uint8_t {
  kReady,
  kContinuingEvent,
};
using RoomEventLoad = std::expected<RoomEventLoadResult, RoomEventLoadError>;

class RoomEventSectionHost {
 public:
  RoomEventSectionHost() = default;
  RoomEventSectionHost(const RoomEventSectionHost&) = delete;
  RoomEventSectionHost& operator=(const RoomEventSectionHost&) = delete;
  RoomEventSectionHost(RoomEventSectionHost&&) = delete;
  RoomEventSectionHost& operator=(RoomEventSectionHost&&) = delete;
  virtual ~RoomEventSectionHost() = default;

  virtual void Refuse(RoomEventLoadError error) = 0;
  [[nodiscard]] virtual RoomEventCopy CopySections(
      const RoomEventInput& input) = 0;
  // Publication only retains prepared owners; it must not allocate or fail.
  virtual void PublishSections(RoomEventLease sections) = 0;
  virtual void BindEntryScript(RoomEventLease sections) = 0;
  [[nodiscard]] virtual std::int16_t RoomChangeState() = 0;
  virtual void SetRoomChangeState(std::int16_t state) = 0;
  virtual void SetPlaybackPhase(PlaybackPhase phase) = 0;
  virtual void SetStartConfirmed(bool confirmed) = 0;
  virtual void SetRoomEntryPending(bool pending) = 0;
  virtual void SetFlag(int flag, std::int16_t value) = 0;
  virtual void ReleaseScriptActorControl() = 0;
};

// decomp: loadMpdClearedScriptDoorSections (src/BATTLE/BATTLE.PRG/4DEA8.c:4850;
// was _loadMpdClearedScriptDoorSections). Allocation/extent failure leaves the
// previously published state unchanged.
[[nodiscard]] RoomEventLoad LoadRoomEventSections(RoomEventInput input,
                                                  RoomEventSectionHost& host);
// decomp: func_800BEB34 (src/BATTLE/BATTLE.PRG/4DEA8.c:4899).
void FreeRoomEventSections(RoomEventSectionHost& host);
// decomp: func_800BEBEC (src/BATTLE/BATTLE.PRG/4DEA8.c:4922), an original
// no-op.
void ReleaseZoneEventResources();

enum class RoomTriggerRequest : std::uint16_t {
  kRoomEntry = 1,
  kPlayerTile = 2,
  kInteraction = 4,
  kActorState = 8,
  kFollowOn = 0xA,
  kActionResult = 0xC,
  kSceneTimer = 0x10,
  kDirectEvent = 0x40,
  kPlaybackStatus = 0xFF,
};

enum class RoomTriggerResult : std::uint8_t {
  kNoMatch,
  kStarted,
  kBusy,
  kRefused,
};

struct TriggerActorPair {
  int actor = 0;
  int other = 0;
};

struct TriggerTile {
  int x = 0;
  int z = 0;
};

// clang-format's alias continuation disagrees with cpplint.
using RoomTriggerContext =  // NOLINTNEXTLINE(whitespace/indent_namespace)
    std::variant<std::monostate, TriggerActorPair, TriggerTile>;

struct RoomTriggerQuery {
  RoomTriggerRequest request = RoomTriggerRequest::kRoomEntry;
  std::int16_t event_id = 0;
  // Original mode zero with zero arguments names the player/player pair.
  RoomTriggerContext context = TriggerActorPair{};
};

struct TriggerPlacement {
  TriggerTile tile;
  int world_y = 0;
  std::uint8_t facing = 0;
};

enum class RoomTriggerRefusal : std::uint8_t {
  kMissingSection,
  kCondition,
  kConditionOperands,
  kTarget,
  kMissingPlacement,
};

class RoomTriggerHost {
 public:
  RoomTriggerHost() = default;
  RoomTriggerHost(const RoomTriggerHost&) = delete;
  RoomTriggerHost& operator=(const RoomTriggerHost&) = delete;
  RoomTriggerHost(RoomTriggerHost&&) = delete;
  RoomTriggerHost& operator=(RoomTriggerHost&&) = delete;
  virtual ~RoomTriggerHost() = default;

  virtual void Refuse(RoomTriggerRefusal reason, std::size_t location) = 0;
  [[nodiscard]] virtual PlaybackPhase Phase() = 0;
  [[nodiscard]] virtual bool DirectRequest() = 0;
  [[nodiscard]] virtual bool RoomEntryPending() = 0;
  [[nodiscard]] virtual std::int16_t CurrentEventId() = 0;
  virtual void ConsumeRoomEntry() = 0;
  virtual void QueueEvent(EventSource source, std::int16_t event_id,
                          bool direct) = 0;

  [[nodiscard]] virtual std::uint8_t Flag(int flag) = 0;
  virtual void SetFlag(int flag, std::int16_t value) = 0;
  [[nodiscard]] virtual bool ActorPresent(int actor) = 0;
  [[nodiscard]] virtual std::optional<int> FindActorByModel(int model) = 0;
  // Nullopt replaces sentinel 1; resolved IDs retain signed-halfword semantics.
  [[nodiscard]] virtual std::optional<int> ResolveActor(
      std::uint16_t reference) = 0;
  [[nodiscard]] virtual std::optional<TriggerPlacement> ActorPlacement(
      int actor) = 0;
  [[nodiscard]] virtual int CountActorsByDisposition(int disposition) = 0;
  [[nodiscard]] virtual int ActorHpPercentage(int actor) = 0;
  [[nodiscard]] virtual std::uint32_t ActorStateFlags(int actor) = 0;
  [[nodiscard]] virtual bool ActorRetainedAfterDefeat(int actor) = 0;
  [[nodiscard]] virtual int CountInventoryItem(int item) = 0;
  [[nodiscard]] virtual std::optional<TriggerPlacement> GimmickPlacement(
      int gimmick) = 0;
  [[nodiscard]] virtual int GimmickSupportHeight(TriggerTile tile) = 0;
};

// decomp: BATTLE.PRG func_800BEC58 (src/BATTLE/BATTLE.PRG/4DEA8.c:4945)
// Starts the first trigger answering the request whose conditions all hold,
// in the room's order and without the MPD table's sixteen-record limit.
// `triggers` is nothing without a loaded room. Refuses a trigger, once its
// conditions hold, whose target exceeds the signed event id.
[[nodiscard]] RoomTriggerResult EvaluateRoomEventTriggers(
    const RoomTriggerQuery& query,
    std::optional<std::span<const Content::RoomTrigger>> triggers,
    RoomTriggerHost& host);

}  // namespace VS::Event
