#include "Field/GimmickAnimationQueueLive.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <variant>

#include "Field/GimmickAnimationQueue.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomSwitchesLive.hpp"
#include "Items/ItemRecords.hpp"

namespace {

using VS::Field::ChestTarget;
using VS::Field::GimmickAnimationKind;
using VS::Field::GimmickAnimationTarget;
using VS::Field::RoomObjectTarget;

constexpr std::uint16_t kCountdownMask = 0xFF;

static_assert(std::size(VS::Field::gimmickAnimationQueue) ==
              VS::Field::kGimmickAnimationSlots);

std::array<std::uint64_t, VS::Field::kGimmickAnimationSlots> jobSerials{};

void InvalidateJobSerial(std::size_t slot) {
  if (++jobSerials[slot] == 0) {
    ++jobSerials[slot];
  }
}

VS::Field::GimmickAnimationOccupancy QueueOccupancy() {
  VS::Field::GimmickAnimationOccupancy occupied{};
  for (std::size_t slot = 0; slot < occupied.size(); ++slot) {
    occupied[slot] = VS::Field::gimmickAnimationQueue[slot].job_kind != 0;
  }
  return occupied;
}

VS::Field::LockTrigger* Door(const GimmickAnimationTarget& target) {
  const auto* door = std::get_if<RoomObjectTarget>(&target);
  return door != nullptr ? VS::Field::ResolveLiveRoomObjectTarget(*door)
                         : nullptr;
}

VS::Items::TreasureChest* Chest(const GimmickAnimationTarget& target) {
  const auto* chest = std::get_if<ChestTarget>(&target);
  return chest != nullptr ? VS::Field::ResolveLiveChestTarget(*chest) : nullptr;
}

bool Resolves(const GimmickAnimationTarget& target) {
  return Door(target) != nullptr || Chest(target) != nullptr;
}

class LiveAnimationQueueHost final
    : public VS::Field::GimmickAnimationQueueHost {
 public:
  explicit LiveAnimationQueueHost(GimmickAnimationTarget target)
      : target_(target) {}

  bool HasRequestedTarget() const override { return Resolves(target_); }
  VS::Field::GimmickAnimationOccupancy Occupancy() const override {
    return QueueOccupancy();
  }
  bool StoreRequestedJob(std::size_t slot, GimmickAnimationKind kind) override {
    if (slot >= std::size(VS::Field::gimmickAnimationQueue) ||
        VS::Field::gimmickAnimationQueue[slot].job_kind != 0 ||
        !HasRequestedTarget()) {
      return false;
    }
    VS::Field::gimmickAnimationQueue[slot] = {
        .job_kind = static_cast<std::int32_t>(kind), .target = target_};
    InvalidateJobSerial(slot);
    return true;
  }
  void SetPendingCount(std::size_t count) override {
    VS::Field::pendingGimmickAnimationCount = static_cast<std::int16_t>(count);
  }

 private:
  GimmickAnimationTarget target_;
};

class LiveAnimationDispatchHost final
    : public VS::Field::GimmickAnimationDispatchHost {
 public:
  std::int32_t PendingCount() const override {
    return VS::Field::pendingGimmickAnimationCount;
  }
  VS::Field::GimmickAnimationOccupancy Occupancy() const override {
    return QueueOccupancy();
  }
  // A door moves on the door kinds, a chest lid on the toggle; any other
  // pairing, or a target the room no longer holds, retires the job.
  std::optional<VS::Field::GimmickAnimationJobSnapshot> Job(
      std::size_t slot) const override {
    if (slot >= targets_.size() ||
        VS::Field::gimmickAnimationQueue[slot].job_kind == 0) {
      return std::nullopt;
    }
    const auto& entry = VS::Field::gimmickAnimationQueue[slot];
    targets_[slot] = entry.target;
    const auto kind = static_cast<GimmickAnimationKind>(entry.job_kind);
    const bool toggle = kind == GimmickAnimationKind::kToggleSwitch;
    std::uint8_t countdown = 0;
    bool valid = false;
    if (const auto* chest = Chest(entry.target)) {
      valid = toggle;
      if (valid) {
        countdown = static_cast<std::uint8_t>(chest->toggle_state);
      }
    } else if (const auto* door = Door(entry.target)) {
      valid = !toggle;
      if (kind == GimmickAnimationKind::kStartDoor) {
        countdown = door->delay;
      }
    }
    return VS::Field::GimmickAnimationJobSnapshot{kind, countdown,
                                                  jobSerials[slot], valid};
  }
  bool StoreCountdown(std::size_t slot,
                      const VS::Field::GimmickAnimationJobSnapshot& job,
                      std::uint8_t countdown) override {
    if (!Matches(slot, job)) {
      return false;
    }
    if (auto* chest = Chest(targets_[slot])) {
      const auto marker = static_cast<std::uint16_t>(chest->toggle_state) &
                          static_cast<std::uint16_t>(~kCountdownMask);
      chest->toggle_state = static_cast<std::int16_t>(marker | countdown);
      return true;
    }
    auto* door = Door(targets_[slot]);
    if (door == nullptr) {
      return false;
    }
    door->delay = countdown;
    return true;
  }
  bool FinishDoor(std::size_t slot,
                  const VS::Field::GimmickAnimationJobSnapshot& job) override {
    const auto* door = std::get_if<RoomObjectTarget>(&targets_[slot]);
    return Matches(slot, job) && door != nullptr &&
           VS::Field::FinishLiveDoorAnimation(*door);
  }
  void ToggleSwitch(
      std::size_t slot,
      const VS::Field::GimmickAnimationJobSnapshot& job) override {
    const auto* chest = std::get_if<ChestTarget>(&targets_[slot]);
    if (Matches(slot, job) && chest != nullptr) {
      static_cast<void>(VS::Field::ToggleLiveChestSwitch(*chest));
    }
  }
  void StartDoor(std::size_t slot,
                 const VS::Field::GimmickAnimationJobSnapshot& job) override {
    const auto* door = std::get_if<RoomObjectTarget>(&targets_[slot]);
    if (CapturedValid(slot, job) && door != nullptr) {
      static_cast<void>(VS::Field::StartLiveDoorAnimation(*door));
    }
  }
  bool RetireJob(std::size_t slot,
                 const VS::Field::GimmickAnimationJobSnapshot& job) override {
    if (slot >= targets_.size() || jobSerials[slot] != job.serial ||
        !Holds(slot, job)) {
      return false;
    }
    VS::Field::gimmickAnimationQueue[slot] = {};
    const auto occupied = QueueOccupancy();
    VS::Field::pendingGimmickAnimationCount =
        static_cast<std::int16_t>(std::ranges::count(occupied, true));
    return true;
  }

 private:
  // The slot still holds the job the snapshot captured.
  bool Holds(std::size_t slot,
             const VS::Field::GimmickAnimationJobSnapshot& job) const {
    const auto& entry = VS::Field::gimmickAnimationQueue[slot];
    return entry.job_kind == static_cast<std::int32_t>(job.kind) &&
           entry.target == targets_[slot];
  }
  bool CapturedValid(std::size_t slot,
                     const VS::Field::GimmickAnimationJobSnapshot& job) const {
    return slot < targets_.size() && jobSerials[slot] == job.serial &&
           Resolves(targets_[slot]);
  }
  bool Matches(std::size_t slot,
               const VS::Field::GimmickAnimationJobSnapshot& job) const {
    return CapturedValid(slot, job) && Holds(slot, job);
  }
  mutable std::array<GimmickAnimationTarget, VS::Field::kGimmickAnimationSlots>
      targets_{};
};

class LiveAnimationResetHost final
    : public VS::Field::GimmickAnimationResetHost {
 public:
  void ClearPendingCount() override {
    VS::Field::pendingGimmickAnimationCount = 0;
  }
  void ClearMarkerTicks() override { VS::Field::triggerMarkerFrameTicks = 0; }
  void ClearJob(std::size_t slot) override {
    VS::Field::gimmickAnimationQueue[slot] = {};
    InvalidateJobSerial(slot);
  }
};

}  // namespace

namespace VS::Field {
bool QueueLiveGimmickAnimation(int kind, ChestTarget target) {
  if (kind != static_cast<int>(GimmickAnimationKind::kToggleSwitch)) {
    return false;
  }
  LiveAnimationQueueHost host(target);
  return QueueGimmickAnimation(static_cast<GimmickAnimationKind>(kind), host);
}
bool QueueLiveGimmickAnimation(int kind, RoomObjectTarget target) {
  if (kind == static_cast<int>(GimmickAnimationKind::kToggleSwitch)) {
    return false;
  }
  LiveAnimationQueueHost host(target);
  return QueueGimmickAnimation(static_cast<GimmickAnimationKind>(kind), host);
}
}  // namespace VS::Field

// decomp: BATTLE.PRG func_8008C070 (src/BATTLE/BATTLE.PRG/146C.c:16209).
void VS::Field::QueueGimmickAnimationEntry(int queued_job_kind,
                                           VS::Field::LockTrigger* door) {
  const auto target = VS::Field::FindLiveRoomObjectTarget(door);
  if (target) {
    static_cast<void>(
        VS::Field::QueueLiveGimmickAnimation(queued_job_kind, *target));
  }
}

// decomp: BATTLE.PRG func_8008C0C0 (src/BATTLE/BATTLE.PRG/146C.c:16224).
void VS::Field::UpdateGimmickAnimationQueueEntry() {
  LiveAnimationDispatchHost host;
  static_cast<void>(VS::Field::UpdateGimmickAnimationQueue(host));
}

// decomp: BATTLE.PRG func_8008B6B4 (src/BATTLE/BATTLE.PRG/146C.c:15922).
void VS::Field::ResetGimmickAnimationQueueEntry() {
  LiveAnimationResetHost host;
  VS::Field::ResetGimmickAnimationQueue(host);
}
