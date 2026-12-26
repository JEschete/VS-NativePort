#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Actors/ActorInstances.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ConditionSnapshot.hpp"
#include "Battle/Targeting.hpp"

// The battle AI action planner's candidate list: the 20-byte candidate record,
// the ranking the planner sorts, the simulated stat snapshot it plans against,
// and the per-slot usability and targeting checks. The battle runtime owns the
// actor AI state and the stat records; these routines see them only through
// the value records and hosts below.
namespace VS::Battle::Ai {
// Entries in an actor's candidate list and its ranking (AI state 0x2F0/0x430).
inline constexpr std::size_t kCandidateCapacity = 16;
// Actor slots a candidate can target: its 4-bit target ID indexes the relation,
// distance and AI state tables.
inline constexpr int kCandidateTargetSlots = 16;
// Default extents of the compatibility mirrors; native hosts supply counts.
inline constexpr int kLimbActionRows = 6;
inline constexpr int kLimbActionColumns = 4;
inline constexpr std::uint16_t kTargetMemoryFrames = 900;
// The previous-tile word of a forgotten target (AI state 0x38). It is negative,
// so readers take no remembered target ID from its high byte.
inline constexpr std::uint32_t kForgottenTargetTile = 0xFFFFFFFF;

// The option bits of a candidate's fifth word.
enum class CandidateOption : std::uint8_t {
  // The producer sets this for harmful actions in long-range slots.
  kLongRangeHarmful = 0,
  // The range is a minimum distance the target must keep.
  kMinimumRange = 1,
  kIgnoresSight = 2,
  kIgnoresObstruction = 3,
  kHarmful = 4,
  kBeneficial = 5,
};

// One planned action, the BATTLE.PRG candidate record (func_800DCAA0_t), kept
// as its five words so a copy carries every bit the planner does not name.
class ActionCandidate {
 public:
  static constexpr std::size_t kWordCount = 5;
  using Words = std::array<std::uint32_t, kWordCount>;

  constexpr ActionCandidate() = default;
  constexpr explicit ActionCandidate(const Words& words) : words_(words) {}

  [[nodiscard]] constexpr const Words& RawWords() const { return words_; }
  [[nodiscard]] std::int32_t Score() const;
  [[nodiscard]] unsigned Row() const;
  [[nodiscard]] unsigned Column() const;
  [[nodiscard]] std::size_t LimbIndex() const;
  [[nodiscard]] std::size_t ActionIndex() const;
  [[nodiscard]] std::size_t TargetLimbIndex() const;
  [[nodiscard]] Actors::ActorActionSlotSelection Selection() const;
  void SetSelection(Actors::ActorActionSlotSelection selection);
  [[nodiscard]] unsigned Action() const;
  [[nodiscard]] unsigned Threshold() const;
  [[nodiscard]] std::int32_t DistanceSquared() const;
  [[nodiscard]] unsigned TargetId() const;
  [[nodiscard]] unsigned TargetLimb() const;
  [[nodiscard]] unsigned HeightOffset() const;
  [[nodiscard]] unsigned Weight() const;
  [[nodiscard]] bool Option(CandidateOption option) const;
  [[nodiscard]] unsigned Range() const;

  // RawWords preserves the packed layout. Selection also carries native
  // indices that do not fit the corresponding fields.
  void SetScore(std::int32_t score);
  void SetSlot(unsigned row, unsigned column);
  void SetActionIndex(std::size_t index);
  void SetAction(unsigned action);
  void SetThreshold(unsigned threshold);
  void SetDistanceSquared(std::int32_t distance_squared);
  void SetTargetId(unsigned target_id);
  void SetTargetLimb(unsigned limb);
  void SetHeightOffset(unsigned height);
  void SetWeight(unsigned weight);
  void SetOption(CandidateOption option, bool enabled);
  void SetRange(unsigned range);

 private:
  Words words_{};
  std::optional<Actors::ActorActionSlotSelection> selection_{};
};

// A ranking entry: the candidate fields the ranking reads and the binding's
// handle for the candidate it refers to.
struct RankedCandidate {
  std::int32_t score = 0;
  unsigned action = 0;
  unsigned weight = 0;
  std::size_t handle = 0;
};

// An actor's candidate storage, ranking and count, and the planner's
// target/action exclusion table.
class CandidateList {
 public:
  virtual ~CandidateList() = default;
  [[nodiscard]] virtual int Count() const = 0;
  // Stores the candidate in storage slot `slot` and ranks it at that position.
  virtual void Store(std::size_t slot, const ActionCandidate& candidate) = 0;
  virtual void SetCount(int count) = 0;
  // False when the exclusion table is not allocated.
  [[nodiscard]] virtual bool ExcludeTargetAction(unsigned target,
                                                 unsigned action) = 0;
};

class CandidateReadinessHost {
 public:
  virtual ~CandidateReadinessHost() = default;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual int Count() const = 0;
  [[nodiscard]] virtual std::optional<std::size_t> RankedHandle(
      std::size_t rank) const = 0;
  [[nodiscard]] virtual std::optional<ActionCandidate> Candidate(
      std::size_t handle) const = 0;
  [[nodiscard]] virtual std::uint16_t ReadinessLevel() const = 0;
  [[nodiscard]] virtual std::size_t SlotCount(unsigned) const {
    return kLimbActionColumns;
  }
  virtual std::optional<bool> CanAffect(std::size_t handle,
                                        unsigned target) = 0;
  virtual std::optional<bool> RefreshUsability(unsigned row,
                                               unsigned column) = 0;
  virtual std::optional<bool> RefreshUsabilityAt(unsigned row,
                                                 std::size_t column) {
    if (column >= kLimbActionColumns) return std::nullopt;
    return RefreshUsability(row, static_cast<unsigned>(column));
  }
  virtual bool ClearWeight(std::size_t handle) = 0;
  virtual bool SetFirstRank(std::size_t handle) = 0;
  virtual bool ClearCount() = 0;
  virtual bool SelectMovementMode() = 0;
  [[nodiscard]] virtual std::optional<bool> HasHostileActor() const = 0;
  virtual bool StoreActionStatus(std::uint8_t status) = 0;
};

std::optional<bool> RefreshActionCandidateReadiness(
    CandidateReadinessHost& host);

// An actor's target memory fields (AI state 0x38, 0x3C and 0x40).
struct TargetMemory {
  std::uint32_t previous_tile = 0;
  std::uint32_t remembered_target_tile = 0;
  std::uint16_t frames = 0;
};

// The AI state and model placements the target memory reads.
class TargetMemoryHost {
 public:
  virtual ~TargetMemoryHost() = default;
  [[nodiscard]] virtual int CandidateCount() const = 0;
  // The actor's settings disable target memory (AI state byte 0x19).
  [[nodiscard]] virtual bool MemoryDisabled() const = 0;
  // The target of the candidate ranked first; nothing for an empty ranking.
  [[nodiscard]] virtual std::optional<unsigned> FirstRankedTarget() const = 0;
  // The actor's own packed tile (AI state 0x34).
  [[nodiscard]] virtual std::uint32_t OwnTile() const = 0;
  // The target model's packed tile; nothing when it has no placement.
  [[nodiscard]] virtual std::optional<std::uint32_t> TargetTile(
      unsigned target) const = 0;
  virtual void Remember(const TargetMemory& memory) = 0;
  // Writes only the previous-tile word (AI state 0x38).
  virtual void SetPreviousTile(std::uint32_t tile) = 0;
};

// An actor's HP, MP, weapon PP and status words as its stats store them.
struct ActorResources {
  std::int32_t hp = 0;
  std::int32_t max_hp = 0;
  std::int32_t mp = 0;
  std::int32_t max_mp = 0;
  std::uint16_t weapon_pp = 0;
  std::uint32_t statuses = 0;
};

// The resource restrictions an actor's AI state records (bytes 0x10-0x12).
struct ActorResourceConditions {
  bool status_restricted = false;
  bool low_mp = false;
  bool low_hp = false;
};

// The type and cost of an action definition.
struct ActionCost {
  unsigned type = 0;
  unsigned cost = 0;
};

struct SimulatedStatChange {
  std::int32_t delta = 0;
  std::uint8_t operation = 1;
};

struct SimulatedActorEffect {
  std::uint8_t actor_id = 0;
  bool ignored = false;
  SimulatedStatChange hp{};
  SimulatedStatChange mp{};
  SimulatedStatChange weapon_dp{};
  SimulatedStatChange shield_dp{};
  std::uint32_t statuses_set = 0;
  std::uint32_t statuses_clear = 0;
  std::uint8_t hit_threshold = 0;
};

bool ApplySimulatedActionResults(std::span<ActorCondition> conditions,
                                 const ActionCost& action,
                                 const SimulatedActorEffect& performer,
                                 std::span<const SimulatedActorEffect> targets);

enum class CandidateSimulationMode { kLimb, kAimed };

class CandidateSimulationHost {
 public:
  virtual ~CandidateSimulationHost() = default;
  [[nodiscard]] virtual std::optional<TargetPoint> TargetPosition(
      unsigned target) const = 0;
  virtual std::optional<bool> PreviewLimb(const ActionCandidate& candidate) = 0;
  virtual std::optional<bool> PreviewAimed(const ActionCandidate& candidate,
                                           const TargetPoint& source,
                                           const TargetPoint& target) = 0;
  virtual bool ApplyResults() = 0;
};

struct CandidateCondition {
  ActorCondition condition{};
  unsigned classification = 0;
  bool action_cost_enabled = false;
};

struct CandidateEvaluationOptions {
  bool rarely_chosen = false;
  bool special_action = false;
  std::optional<CandidateSimulationMode> simulation{};
};

class CandidateEvaluationHost {
 public:
  virtual ~CandidateEvaluationHost() = default;
  virtual int Random() = 0;
  virtual bool Capture(ActionCandidate& candidate) = 0;
  [[nodiscard]] virtual bool SpecialMode() const = 0;
  virtual bool Simulate(ActionCandidate& candidate,
                        CandidateSimulationMode mode) = 0;
  virtual std::optional<std::span<const SimulatedActorEffect>> Hits() = 0;
  virtual std::optional<std::span<const CandidateCondition>> Conditions() = 0;
};

// decomp: BATTLE.PRG func_800DCAA0 (src/BATTLE/BATTLE.PRG/74088.c:58;
// 0x800DCAA0-0x800DCBD4). Aimed previews wrap their coordinate arithmetic to
// signed halfwords. Unavailable actions leave the snapshot alone; false refuses
// invalid inputs.
bool SimulateActionCandidate(CandidateSimulationHost& host,
                             const ActionCandidate& candidate,
                             CandidateSimulationMode mode);

// decomp: BATTLE.PRG func_800DCBD8 (src/BATTLE/BATTLE.PRG/74088.c:84;
// 0x800DCBD8-0x800DCC90). The first nonignored matching target supplies a byte
// threshold. The scaled weight wraps to eight bits, rather than saturating.
void UpdateCandidateHitWeight(ActionCandidate& candidate,
                              std::span<const SimulatedActorEffect> targets);

// decomp: BATTLE.PRG func_800DCC94 (src/BATTLE/BATTLE.PRG/74088.c:164;
// 0x800DCC94-0x800DCFFC). Rejection changes only the score. Otherwise capture
// precedes the optional simulation, then condition scores accumulate with the
// original word wrapping.
bool EvaluateActionCandidate(ActionCandidate& candidate,
                             const CandidateEvaluationOptions& options,
                             CandidateEvaluationHost& host);

// The terms of an actor's condition the planner scores a candidate with
// (func_800DCC94, BATTLE.PRG 74088.c:620). The original inlines the four
// helpers (74088.c:565-619) into one run of 99 instructions
// (0x800DCDD4-0x800DCF5C), so they have no symbol or address of their own.
// Ratios are not narrowed here; the scoring narrows them to halfwords.

// decomp: BATTLE.PRG getStatusScore (src/BATTLE/BATTLE.PRG/74088.c:105; was
// _getStatusScore), inlined in func_800DCC94. The weights of the actor's set
// status bits (bit 12 only when the actor's AI state enables action costs),
// less 128 at zero HP and a further 84 below 44/128 of maximum HP.
[[nodiscard]] std::int32_t ActorStatusConditionScore(
    const ActorCondition& condition, bool action_cost_enabled);

// decomp: BATTLE.PRG getHpRatio (src/BATTLE/BATTLE.PRG/74088.c:131; was
// _getHpRatio), inlined in func_800DCC94. HP scaled to 128 at the maximum and
// truncated toward zero; zero without a maximum.
[[nodiscard]] std::int32_t ActorHpRatio(const ActorCondition& condition);

// decomp: BATTLE.PRG getMpRatio (src/BATTLE/BATTLE.PRG/74088.c:140; was
// _getMpRatio), inlined in func_800DCC94. MP scaled like the HP ratio.
[[nodiscard]] std::int32_t ActorMpRatio(const ActorCondition& condition);

// decomp: BATTLE.PRG getExtraRatio (src/BATTLE/BATTLE.PRG/74088.c:149; was
// _getExtraRatio), inlined in func_800DCC94. The weapon's and the shield's DP,
// each scaled like the HP ratio, summed.
[[nodiscard]] std::int32_t ActorEquipmentDpRatio(
    const ActorCondition& condition);

// The actor stats, action table and AI state the usability refresh reads.
class ActionUsabilityHost {
 public:
  virtual ~ActionUsabilityHost() = default;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual std::size_t SlotCount(int) const {
    return kLimbActionColumns;
  }
  // The action ID a limb action slot holds.
  [[nodiscard]] virtual unsigned SlotAction(int row, int column) const = 0;
  [[nodiscard]] virtual unsigned SlotActionAt(int row,
                                              std::size_t column) const {
    return column < kLimbActionColumns
               ? SlotAction(row, static_cast<int>(column))
               : 0;
  }
  [[nodiscard]] virtual bool HasAction(unsigned action_id) const = 0;
  [[nodiscard]] virtual ActionCost Action(unsigned action_id) const = 0;
  [[nodiscard]] virtual std::int32_t LimbHp(int row) const = 0;
  [[nodiscard]] virtual ActorResources Resources() const = 0;
  virtual void SetSlotUsable(int row, int column, bool usable) = 0;
  virtual void SetSlotUsableAt(int row, std::size_t column, bool usable) {
    if (column < kLimbActionColumns) {
      SetSlotUsable(row, static_cast<int>(column), usable);
    }
  }
};

struct FallbackActionSlot {
  unsigned action = 0;
  std::uint32_t range_squared = 0;
  bool eligible = false;
};

class FallbackActionHost {
 public:
  virtual ~FallbackActionHost() = default;
  [[nodiscard]] virtual bool HasAction(unsigned action_id) const = 0;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual std::size_t SlotCount(int) const {
    return kLimbActionColumns;
  }
  // Capture the action before refreshing usability; read eligibility and
  // range afterwards. Nothing refuses an unreadable slot.
  virtual std::optional<FallbackActionSlot> RefreshSlot(int row,
                                                        int column) = 0;
  virtual std::optional<FallbackActionSlot> RefreshSlotAt(int row,
                                                          std::size_t column) {
    if (column >= kLimbActionColumns) return std::nullopt;
    return RefreshSlot(row, static_cast<int>(column));
  }
  [[nodiscard]] virtual bool IgnoresSight(unsigned action) const = 0;
};

// decomp: func_800DD604 (src/BATTLE/BATTLE.PRG/74088.c:368), 114MIPS at
// 800DD604-800DD7C8. Refresh all 24 slots and keep the first greatest positive
// unsigned range. No eligible slot clears only the action; false refuses
// invalid host data.
bool SelectFallbackAction(ActionCandidate& choice, FallbackActionHost& host);

struct PlanningVital {
  std::int32_t value = 0;
  std::int32_t maximum = 0;
};

inline constexpr std::size_t kPlanningTimedStatuses = 5;

struct PlanningSimulationStats {
  PlanningVital hp{}, mp{};
  std::vector<PlanningVital> limbs =
      std::vector<PlanningVital>(kLimbActionRows);
  std::array<unsigned, 2> mobility_limbs{};
  std::uint32_t statuses = 0;
  std::array<std::uint8_t, kPlanningTimedStatuses> status_timers{};
};

struct PlanningSimulationRules {
  std::uint16_t poison_interval = 0;
  std::uint16_t regeneration_interval = 0;
  std::array<std::uint32_t, kPlanningTimedStatuses> timed_status_masks{};
};

class PlanningSimulationHost {
 public:
  virtual ~PlanningSimulationHost() = default;
  [[nodiscard]] virtual std::uint16_t Readiness() const = 0;
  virtual void SetReadiness(std::uint16_t value) = 0;
  [[nodiscard]] virtual std::size_t ActorCount() const = 0;
  [[nodiscard]] virtual std::optional<PlanningSimulationStats> ReadActor(
      std::size_t index) const = 0;
  virtual void WriteActor(std::size_t index,
                          const PlanningSimulationStats& stats) = 0;
  virtual bool RefreshRestrictions(std::size_t index) = 0;
  virtual bool RefreshSlot(std::size_t index, int row, int column) = 0;
  [[nodiscard]] virtual std::size_t SlotCount(std::size_t, int) const {
    return kLimbActionColumns;
  }
  virtual bool RefreshSlotAt(std::size_t index, int row, std::size_t column) {
    return column < kLimbActionColumns &&
           RefreshSlot(index, row, static_cast<int>(column));
  }
};

// decomp: func_800DE030 (src/BATTLE/BATTLE.PRG/74088.c:591), 237MIPS at
// 800DE030-800DE3E0. Advance the wrapping readiness clock, recover
// limbs/resources and expire statuses, then refresh each actor's restrictions
// and all 24 action slots. False diagnoses invalid host data; earlier
// clock/actor writes remain visible.
bool AdvancePlanningSimulation(std::int32_t time_step,
                               const PlanningSimulationRules& rules,
                               PlanningSimulationHost& host);

enum class CandidateEnumerationKind {
  kNone = 0,
  kDirect = 1,
  kLimb = 2,
  kAimed = 3
};

struct EnumerationSlot {
  unsigned action = 0;
  bool usable = false;
  bool minimum_range = false;
  bool ignores_sight = false;
  bool ignores_obstruction = false;
  std::uint16_t radius = 0;
  std::uint32_t range_squared = 0;
};

struct EnumerationTarget {
  unsigned id = 0;
  bool dead = false;
};

class CandidateEnumerationHost {
 public:
  virtual ~CandidateEnumerationHost() = default;
  [[nodiscard]] virtual bool HasAction(unsigned action_id) const = 0;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual std::size_t TargetLimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual std::size_t SlotCount(int) const {
    return kLimbActionColumns;
  }
  virtual std::optional<EnumerationSlot> ReadSlot(int row, int column) = 0;
  virtual std::optional<EnumerationSlot> ReadSlotAt(int row,
                                                    std::size_t column) {
    if (column >= kLimbActionColumns) return std::nullopt;
    return ReadSlot(row, static_cast<int>(column));
  }
  // Restart the live actor traversal for each usable slot. Nothing from
  // NextTarget means the end of the list, never an unreadable actor.
  virtual void BeginTargets() = 0;
  virtual std::optional<EnumerationTarget> NextTarget() = 0;
  virtual bool Harmful(unsigned action, unsigned target) = 0;
  virtual bool Beneficial(unsigned action, unsigned target) = 0;
  [[nodiscard]] virtual bool LongRange(int row, int column) const = 0;
  [[nodiscard]] virtual bool LongRangeAt(int row, std::size_t column) const {
    return column < kLimbActionColumns &&
           LongRange(row, static_cast<int>(column));
  }
  virtual bool CanAffect(const ActionCandidate& candidate, unsigned target) = 0;
  [[nodiscard]] virtual bool Excluded(unsigned target,
                                      unsigned action) const = 0;
  [[nodiscard]] virtual CandidateEnumerationKind Kind(int row,
                                                      int column) const = 0;
  [[nodiscard]] virtual CandidateEnumerationKind KindAt(
      int row, std::size_t column) const {
    return column < kLimbActionColumns ? Kind(row, static_cast<int>(column))
                                       : CandidateEnumerationKind::kNone;
  }
  [[nodiscard]] virtual std::int32_t LimbMaximum(unsigned limb) const = 0;
  [[nodiscard]] virtual std::int16_t TargetHeight() const = 0;
  // kNone without an action is the baseline. Direct and limb passes both
  // use the limb preview, but retain their original distinct mode arguments.
  virtual bool Evaluate(ActionCandidate& candidate,
                        CandidateEnumerationKind kind,
                        std::optional<unsigned> action) = 0;
  virtual void Cache(const ActionCandidate& candidate, unsigned action) = 0;
  virtual void Append(const ActionCandidate& candidate) = 0;
  virtual int Random() = 0;
};

// decomp: func_800DD918 (src/BATTLE/BATTLE.PRG/74088.c:442), 454MIPS at
// 800DD918-800DE02C. Evaluate the baseline, then enumerate each slot's live
// targets. Cache before appending strict score improvements; limb/aimed passes
// retain first winners and the original draw order. Invalid slots, actor IDs or
// evaluations fail explicitly without undoing earlier callback effects.
bool EnumerateActionCandidates(std::uint16_t readiness_threshold,
                               CandidateEnumerationHost& host);

// The deciding actor's relations, its peers' restrictions and the action
// catalog the target eligibility check reads. Actor IDs are below
// kCandidateTargetSlots; actions are published runtime indices.
class ActionTargetingHost {
 public:
  virtual ~ActionTargetingHost() = default;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual std::size_t SlotCount(int) const {
    return kLimbActionColumns;
  }
  [[nodiscard]] virtual int ActorId() const = 0;
  [[nodiscard]] virtual unsigned Classification(int actor_id) const = 0;
  // Nothing when the actor slot holds no AI state.
  [[nodiscard]] virtual std::optional<ActorResourceConditions> PeerConditions(
      int actor_id) const = 0;
  [[nodiscard]] virtual std::uint16_t ActionAiFlags(unsigned action) const = 0;
  // The limb action slot never targets its own actor (slot bit 1).
  [[nodiscard]] virtual bool SlotExcludesSelf(int row, int column) const = 0;
  [[nodiscard]] virtual bool SlotExcludesSelfAt(int row,
                                                std::size_t column) const {
    return column < kLimbActionColumns &&
           SlotExcludesSelf(row, static_cast<int>(column));
  }
};

// decomp: func_800E4C8C (src/BATTLE/BATTLE.PRG/6E4CCShared.h:494).
// Remembers the first-ranked target and the actor's tile for 900 frames. False
// when the ranking is empty or memory is disabled; nothing refuses a count
// past the ranking, an empty first entry or a target without a placement.
std::optional<bool> RememberAiActionTarget(TargetMemoryHost& host);

// decomp: func_800E4CE8 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:495).
// Forgets the remembered target by marking the previous-tile word; the
// remembered target tile and its frames stay as they were.
void ForgetAiActionTarget(TargetMemoryHost& host);

// decomp: func_800DC2E0 (src/BATTLE/BATTLE.PRG/7399C.s:97).
void CopyActionCandidate(ActionCandidate& destination,
                         const ActionCandidate& source);

// decomp: func_800DC30C (src/BATTLE/BATTLE.PRG/7399C.s:111).
// Restores (adds) or spends (subtracts) a simulated stat clamped to
// [0, maximum]; a negative maximum is stored when the result is not negative.
// The subtraction is always evaluated, as the original's trapping `sub` is;
// nothing refuses a result outside the signed 32-bit range.
[[nodiscard]] std::optional<std::int32_t> ApplySimulatedStatDelta(
    std::int32_t value, std::int32_t maximum, std::int32_t delta,
    bool restores);

// decomp: func_800DC344 (src/BATTLE/BATTLE.PRG/7399C.s:130).
// Appends a weighted candidate and excludes its target/action pair from
// further planning. False for a zero weight or a full list; nothing refuses a
// count outside the list or a missing exclusion table.
std::optional<bool> AppendActionCandidate(CandidateList& list,
                                          const ActionCandidate& candidate);

// decomp: func_800DC3CC (src/BATTLE/BATTLE.PRG/7399C.s:167);
// partition: func_800E6974 / L800E6958 (src/BATTLE/BATTLE.PRG/7E05C.s:114).
// Orders the ranking by descending score with the original partition's tie
// order. False refuses more than kCandidateCapacity entries.
[[nodiscard]] bool SortActionCandidates(std::span<RankedCandidate> ranking);

// decomp: func_800DC3E8 (src/BATTLE/BATTLE.PRG/7399C.s:177).
// Copies vitals, current movement, limbs and statuses, not equipment or
// actions.
void CopyPlanningActorStats(const ActorStats& source, ActorStats& destination);

struct PlanningActorStats {
  std::size_t slot = 0;
  ActorStats* stats = nullptr;
};

struct PlanningStatsRow {
  std::int32_t current_hp = 0;
  std::int32_t max_hp = 0;
  std::int32_t current_mp = 0;
  std::int32_t max_mp = 0;
  std::uint32_t walk_speed = 0;
  std::uint32_t run_speed = 0;
  std::int8_t movement_class = 0;
  std::int8_t gait_class = 0;
  std::vector<LimbStats> limbs{};
  std::int32_t statuses = 0;

  bool operator==(const PlanningStatsRow&) const = default;
};

// The stats a plan rebuild projects against, saved per actor slot. The
// planning workspace owns it as a value.
struct PlanningStatsSnapshot {
  std::array<PlanningStatsRow, kBattleActorSlotCount> rows{};
  std::array<bool, kBattleActorSlotCount> captured_slots{};

  bool operator==(const PlanningStatsSnapshot&) const = default;
};

// decomp: snapshotActorStats (src/BATTLE/BATTLE.PRG/74088.c:690), inlined at
// 800DE4EC-800DE558. Saves only the original stat-copy ranges.
bool SnapshotPlanningActorStats(PlanningStatsSnapshot& snapshot,
                                std::span<const PlanningActorStats> actors);

// decomp: restoreActorStats (src/BATTLE/BATTLE.PRG/74088.c:707), inlined at
// 800DE898-800DE8F8. Restore the current actor list; refuse uncaptured slots
// before any writes.
bool RestorePlanningActorStats(const PlanningStatsSnapshot& snapshot,
                               std::span<const PlanningActorStats> actors);

// decomp: func_800E4CF4 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:496).
// Whether the candidate's action may target the actor: an allied or hostile
// actor with AI state, a beneficial action only on a non-hostile actor whose
// restrictions the action addresses, a harmful one only on a hostile actor,
// and never the actor itself from a self-excluding slot. Nothing refuses an
// actor or slot outside its table.
[[nodiscard]] std::optional<bool> CanAiActionAffectActor(
    const ActionTargetingHost& host, const ActionCandidate& candidate,
    int actor_id);

// decomp: func_800E4DF8 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:497).
// Records whether a limb action slot is usable: the limb has at least 2 HP,
// statuses allow it, and the actor can pay its MP, HP or weapon PP cost.
// Nothing refuses a slot or action ID outside its table.
std::optional<bool> RefreshAiActionUsability(ActionUsabilityHost& host, int row,
                                             std::size_t column);

// decomp: func_800E4F14 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:498).
// The actor's resource restrictions; a zero threshold disables the MP and
// spell-blocking checks.
[[nodiscard]] ActorResourceConditions RefreshAiResourceRestrictions(
    const ActorResources& resources, std::uint32_t action_cost_threshold);

// The action definition fields the slot metadata reads.
struct MetadataAction {
  unsigned type = 0;
  Content::ActionCategoryPolicy category{};
  std::uint32_t cost = 0;
  bool radial_area = false;
};

// An AI actor's metadata for one limb action slot; the usable bit and the
// reserved bits of the record are not part of it.
struct ActionSlotMetadata {
  bool excludes_self = false;
  bool ignores_obstruction = false;
  CandidateEnumerationKind kind = CandidateEnumerationKind::kNone;
  bool long_range = false;
  bool fallback_eligible = false;
  std::uint16_t radius = 0;
  std::uint32_t range_squared = 0;
};

// The actor AI state, its stats, the action table, the room AI state and the
// action range calculations the slot metadata build reads.
class ActionMetadataHost {
 public:
  virtual ~ActionMetadataHost() = default;
  [[nodiscard]] virtual std::size_t LimbCount() const {
    return kLimbActionRows;
  }
  [[nodiscard]] virtual unsigned ActorId() const = 0;
  [[nodiscard]] virtual std::size_t SlotCount(int) const {
    return kLimbActionColumns;
  }
  [[nodiscard]] virtual unsigned SlotAction(int row, int column) const = 0;
  [[nodiscard]] virtual unsigned SlotActionAt(int row,
                                              std::size_t column) const {
    return column < kLimbActionColumns
               ? SlotAction(row, static_cast<int>(column))
               : 0;
  }
  [[nodiscard]] virtual bool HasAction(unsigned action_id) const = 0;
  [[nodiscard]] virtual MetadataAction Action(unsigned action_id) const = 0;
  // The actor's squared reach for the action (func_800E5698).
  [[nodiscard]] virtual std::uint32_t RangeSquared(unsigned action_id) = 0;
  // The action's area reach when it is below the maximum (func_800E5600).
  [[nodiscard]] virtual std::int32_t AreaReach(unsigned action_id,
                                               std::uint32_t maximum_reach) = 0;
  // Read again for each slot, as the original does.
  [[nodiscard]] virtual bool RoomAllowsNonSpellActions() const = 0;
  [[nodiscard]] virtual ActionSlotMetadata Slot(int row, int column) const = 0;
  [[nodiscard]] virtual ActionSlotMetadata SlotAt(int row,
                                                  std::size_t column) const {
    return column < kLimbActionColumns ? Slot(row, static_cast<int>(column))
                                       : ActionSlotMetadata{};
  }
  virtual void SetSlot(int row, int column, const ActionSlotMetadata& slot) = 0;
  virtual void SetSlotAt(int row, std::size_t column,
                         const ActionSlotMetadata& slot) {
    if (column < kLimbActionColumns) {
      SetSlot(row, static_cast<int>(column), slot);
    }
  }
  [[nodiscard]] virtual std::uint32_t ActionCostThreshold() const = 0;
  virtual void SetActionCostThreshold(std::uint32_t threshold) = 0;
};

// decomp: func_800E5710 (src/BATTLE/BATTLE.PRG/7CD68.c:131), 162 instructions
// at 800E5710-800E5994. The player (actor 0) only sets threshold 1. Otherwise
// each slot's range, 16-bit area reach, long-range and fallback flags are
// rebuilt; the self-exclusion and obstruction flags are only ever set, the
// kind changes only for a category that has one, and the threshold rises to
// the highest spell cost. False refuses an action outside the table; earlier
// slots stay written.
bool BuildAiActionMetadata(ActionMetadataHost& host);
}  // namespace VS::Battle::Ai
