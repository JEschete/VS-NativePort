// Hand-maintained (tools/port/owned.csv).
#include "Battle/StatusQueueLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>

#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hit.hpp"
#include "Battle/StatusCatalogLive.hpp"
#include "Battle/StatusQueue.hpp"
#include "Content/ActionCatalog.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Battle {
namespace {
constexpr unsigned kExemptActorId = 128;
using StatusHandler = std::optional<StatusFeedback> (*)(
    std::span<const StatusRule>, const StatusTarget&, QueuedStatuses&);

void Require(bool valid, const char* message) {
  if (!valid) {
    VS::Core::Errorf("battle", "%s", message);
    std::abort();
  }
}

VS::Battle::HitResult& HitOf(VS::Battle::HitResult* hit) {
  Require(hit != nullptr, "Status queue requires a hit result");
  return *hit;
}

VS::Battle::ActorStats& StatsOf(const VS::Battle::HitResult& hit,
                                ResolutionContext& resolution) {
  auto* stats = resolution.StatsAt(hit.target.target_actor);
  Require(stats != nullptr, "Status queue requires the target actor's stats");
  return *stats;
}

StatusTarget TargetOf(const VS::Battle::HitResult& hit,
                      ResolutionContext& resolution) {
  const auto& stats = StatsOf(hit, resolution);
  return {.active = std::bit_cast<std::uint32_t>(stats.statuses),
          .immunities = std::bit_cast<std::uint32_t>(stats.status_immunities),
          .exempt = stats.actor_id == kExemptActorId};
}

StatusRule RuleAt(int index) { return RequireLiveStatusRule(index); }

QueuedStatuses Load(const VS::Battle::HitResult& hit) {
  // The legacy member names are reversed: remove_statuses adds statuses.
  return {.added = std::bit_cast<std::uint32_t>(hit.remove_statuses),
          .removed = std::bit_cast<std::uint32_t>(hit.inflict_statuses),
          .feedback = static_cast<StatusFeedback>(hit.stat_status_effect)};
}

void Store(const QueuedStatuses& queued, VS::Battle::HitResult& hit) {
  hit.remove_statuses = std::bit_cast<std::int32_t>(queued.added);
  hit.inflict_statuses = std::bit_cast<std::int32_t>(queued.removed);
  hit.stat_status_effect = static_cast<std::uint8_t>(queued.feedback);
}

template <typename Handler, typename... Args>
auto ApplyHandler(VS::Battle::HitResult* target, ResolutionContext& resolution,
                  Handler handler, Args... args) {
  auto& hit = HitOf(target);
  const auto actor = TargetOf(hit, resolution);
  const auto& rules = RequireLiveStatusCatalog().rules;
  auto queued = Load(hit);
  const auto result = handler(rules, actor, queued, args...);
  if (!result) {
    VS::Core::Errorf("battle", "Status handler refused its rule table");
    std::abort();
  }
  Store(queued, hit);
  return result.value();
}

void QueueHandler(VS::Battle::HitResult* target, ResolutionContext& resolution,
                  StatusHandler handler) {
  ApplyHandler(target, resolution, handler);
}
}  // namespace

int QueueLiveApplicableStatusChanges(int status_id,
                                     VS::Battle::HitResult* target,
                                     ResolutionContext& resolution) {
  auto& hit = HitOf(target);
  const auto rule = RuleAt(status_id);
  const auto actor = TargetOf(hit, resolution);
  auto queued = Load(hit);
  const auto result = QueueApplicableStatusChanges(rule, actor, queued);
  Store(queued, hit);
  return std::bit_cast<std::int32_t>(result);
}

int QueueLiveStatusRemovalMask(int status_id, VS::Battle::HitResult* target,
                               ResolutionContext& resolution) {
  auto& hit = HitOf(target);
  const auto rule = RuleAt(status_id);
  const auto actor = TargetOf(hit, resolution);
  auto queued = Load(hit);
  const auto result = QueueStatusRemovalMask(rule, actor, queued);
  Store(queued, hit);
  return std::bit_cast<std::int32_t>(result);
}

void QueueLiveStrengthDown(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueStrengthDown);
}
void QueueLiveIntelligenceDown(const VS::Content::ActionRule*,
                               VS::Battle::HitResult*,
                               VS::Battle::HitResult* target, int, int,
                               VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueIntelligenceDown);
}
void QueueLiveAgilityDown(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueAgilityDown);
}
void QueueLiveEquipmentDown(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueEquipmentDown);
}
void QueueLiveHalfMovement(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueHalfMovement);
}
void QueueLiveStrengthUp(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueStrengthUp);
}

// decomp: func_80083B78 (src/BATTLE/BATTLE.PRG/146C.c:12233).
void QueueLiveIntelligenceUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueIntelligenceUp);
}
// decomp: func_80083BC8 (src/BATTLE/BATTLE.PRG/146C.c:12241).
void QueueLiveAgilityUp(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueAgilityUp);
}
// decomp: func_80083C18 (src/BATTLE/BATTLE.PRG/146C.c:12249).
void QueueLiveEquipmentUp(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueEquipmentUp);
}
// decomp: func_80083C68 (src/BATTLE/BATTLE.PRG/146C.c:12257).
void QueueLiveQuicken(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueQuicken);
}
// decomp: func_80083CB8 (src/BATTLE/BATTLE.PRG/146C.c:12265).
void QueueLiveSilence(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueSilence);
}
// decomp: func_80083D08 (src/BATTLE/BATTLE.PRG/146C.c:12273).
void QueueLiveMagicWard(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueMagicWard);
}
// decomp: func_80083D2C (src/BATTLE/BATTLE.PRG/146C.c:12279).
void QueueLiveRegeneration(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueRegeneration);
}
// decomp: func_80083D7C (src/BATTLE/BATTLE.PRG/146C.c:12287).
void QueueLiveBanish(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int execute_action,
                     VS::Battle::ResolutionContext& resolution) {
  const auto outcome =
      ApplyHandler(target, resolution, QueueBanish, execute_action != 0);
  if (outcome.analyze_requested) {
    StatsOf(HitOf(target), resolution).is_analyzed = 1;
  }
}
void QueueLiveParalysis(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueParalysis);
}
void QueueLivePoison(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueuePoison);
}
void QueueLiveNumbness(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                       VS::Battle::HitResult* target, int, int,
                       VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueNumbness);
}
void QueueLiveCurse(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                    VS::Battle::HitResult* target, int, int,
                    VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueCurse);
}
void QueueLiveAirAttackUp(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueAirAttackUp);
}
void QueueLiveFireAttackUp(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueFireAttackUp);
}
void QueueLiveEarthAttackUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueEarthAttackUp);
}
void QueueLiveWaterAttackUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueWaterAttackUp);
}
// decomp: func_80083FBC (src/BATTLE/BATTLE.PRG/146C.c:12352).
void QueueLiveAirDefenseUp(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueAirDefenseUp);
}
// decomp: func_80083FE0 (src/BATTLE/BATTLE.PRG/146C.c:12358).
void QueueLiveFireDefenseUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueFireDefenseUp);
}
// decomp: func_80084004 (src/BATTLE/BATTLE.PRG/146C.c:12364).
void QueueLiveEarthDefenseUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueEarthDefenseUp);
}
// decomp: func_80084028 (src/BATTLE/BATTLE.PRG/146C.c:12370).
void QueueLiveWaterDefenseUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution) {
  ApplyHandler(target, resolution, QueueWaterDefenseUp);
}
// decomp: func_8008404C (src/BATTLE/BATTLE.PRG/146C.c:12376).
void QueueLiveParalysisCure(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueParalysisCure);
}
// decomp: func_8008409C (src/BATTLE/BATTLE.PRG/146C.c:12384).
void QueueLivePoisonCure(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueuePoisonCure);
}
// decomp: func_800840EC (src/BATTLE/BATTLE.PRG/146C.c:12392).
void QueueLiveCurseCure(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueCurseCure);
}
// decomp: func_8008413C (src/BATTLE/BATTLE.PRG/146C.c:12400).
void QueueLiveNumbnessCure(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  QueueHandler(target, resolution, QueueNumbnessCure);
}
// decomp: func_8008418C (src/BATTLE/BATTLE.PRG/146C.c:12408).
void QueueLiveDispel(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution) {
  auto& hit = HitOf(target);
  auto queued = Load(hit);
  QueueDispel(std::bit_cast<std::uint32_t>(StatsOf(hit, resolution).statuses),
              queued);
  Store(queued, hit);
}

// decomp: func_800841C8 (src/BATTLE/BATTLE.PRG/146C.c:12415).
void QueueLiveNegativeStatusCure(const VS::Content::ActionRule*,
                                 VS::Battle::HitResult*,
                                 VS::Battle::HitResult* target, int, int,
                                 VS::Battle::ResolutionContext& resolution) {
  auto& hit = HitOf(target);
  auto queued = Load(hit);
  QueueNegativeStatusCure(
      std::bit_cast<std::uint32_t>(StatsOf(hit, resolution).statuses), queued);
  Store(queued, hit);
}
}  // namespace VS::Battle
