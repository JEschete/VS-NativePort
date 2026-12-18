#pragma once

#include "Battle/ActionPreview.hpp"
#include "Core/Math/Records.hpp"

namespace VS::Field {
struct SegmentHit;
}  // namespace VS::Field

namespace VS::Battle {

struct ActionRequestRecord;
struct HitResult;
}  // namespace VS::Battle
namespace VS::Battle::Ai {
struct FrameContext;
}  // namespace VS::Battle::Ai

namespace VS::Battle {

[[nodiscard]] ActionHit ReadLiveActionHit(const HitResult& hit);
void WriteLiveActionHit(const ActionHit& value, HitResult& hit);
void ReadLiveActionRequest(const ActionRequestRecord& source,
                           ActionRequest& destination);
void WriteLiveActionRequest(const ActionRequest& source,
                            ActionRequestRecord& destination);

[[nodiscard]] ActionPoint ActionPointFromSegmentHit(
    const VS::Field::SegmentHit& hit);
void ClearLiveActionRequest(void* request);
void InitializeLiveActionHit(VS::Battle::HitResult* hit);
void FinalizeLiveActionHit(VS::Battle::HitResult* hit);
void ResolveLiveActionTargets(int action,
                              VS::Battle::ActionRequestRecord* result,
                              VS::Battle::ActionRequestRecord* source,
                              int execute);
// Nonmigrated actions and tests of the retained callback/alias contract.
void ResolveLiveCompatibilityActionTargets(int action,
                                           ActionRequestRecord* result,
                                           ActionRequestRecord* source,
                                           int execute);
int PreviewLiveActionAgainstLimb(int action, int source, int target, int limb,
                                 void* result);
int PreviewLiveActionAgainstLimb(const VS::Battle::Ai::FrameContext& frame,
                                 int action, int source, int target, int limb,
                                 void* result);
int PreviewLiveActionAgainstActor(int action, int source, int target, int limb,
                                  VS::Core::Math::SVECTOR* source_position,
                                  VS::Core::Math::SVECTOR* target_position,
                                  VS::Battle::ActionRequestRecord* result);
int PreviewLiveActionAgainstActor(const VS::Battle::Ai::FrameContext& frame,
                                  int action, int source, int target, int limb,
                                  VS::Core::Math::SVECTOR* source_position,
                                  VS::Core::Math::SVECTOR* target_position,
                                  VS::Battle::ActionRequestRecord* result);
}  // namespace VS::Battle
