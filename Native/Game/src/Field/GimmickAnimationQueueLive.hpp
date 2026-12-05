#pragma once

#include "Field/InteractionTarget.hpp"

namespace VS::Field {
struct LockTrigger;
}  // namespace VS::Field

namespace VS::Field {

void QueueGimmickAnimationEntry(int queued_job_kind,
                                VS::Field::LockTrigger* door);
void UpdateGimmickAnimationQueueEntry();
void ResetGimmickAnimationQueueEntry();

// Queues a chest lid's toggle (kind 2) or a locked door's start (3) or finish
// (1); any other pairing is refused.
bool QueueLiveGimmickAnimation(int kind, ChestTarget target);
bool QueueLiveGimmickAnimation(int kind, RoomObjectTarget target);

}  // namespace VS::Field
