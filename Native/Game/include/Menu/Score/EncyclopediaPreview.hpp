#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "Content/ActorAssets.hpp"

namespace VS::Content {
struct ActorArchetypeDefinition;
struct ShpModelDocument;
}  // namespace VS::Content

// MENU9.PRG's encyclopedia preview (57BC.c:10-59, 592C.c:171-299): the
// enemy model beside the encyclopedia entry. The live host resolves native
// archetype, equipment, companion and animation definitions, then submits
// owned requests into the preview's model buffer. Native (#200): the ZUD file
// read and section parse are retired; an entry without native definitions is
// refused.
namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
using Content::AssetAddress;

// The preview table's extent (_paletteFlags and the preview codes of
// Content::kEnemyPreviewArchetypes).
inline constexpr int kEnemyPreviewFiles = 256;
// The actor slots the preview occupies: the enemy and its companion, and the
// weapon model slots of the enemy's weapon and shield.
inline constexpr int kEnemyPreviewActorSlot = 1;
inline constexpr int kEnemyPreviewCompanionSlot = 16;
inline constexpr int kEnemyPreviewWeaponSlot = 2;
inline constexpr int kEnemyPreviewShieldSlot = 3;
// The enemies drawn with a companion record (_modelVariants) and the
// companion model of each (_variantMap, indexed by the variant). Variant 0
// means no companion, so the first listed enemy (30) loads without one.
template <std::size_t N>
using IdTable = std::array<std::uint8_t, N>;
inline constexpr IdTable<6> kCompanionEnemies{30, 31, 32, 33, 172, 173};
inline constexpr IdTable<8> kCompanionModels{27, 27, 72, 72, 80, 80, 72, 52};
// The animation of Ashley's encyclopedia pose and the display flags of the
// preview (57BC.c:53-57).
inline constexpr std::uint8_t kAshleyPreviewAnimation = 33;
inline constexpr int kAshleyPreviewDisplayFlags = 3;
// The most parts one preview queues: the enemy, its weapon and shield (or
// companion) and its two sequences.
inline constexpr std::size_t kEnemyPreviewParts = 5;
// Native (#48): LoadEnemyPreview's result when the load failed. The preview
// has cancelled its requests, released its records and freed its blocks.
inline constexpr int kEnemyPreviewFailed = -1;

// The load steps LoadEnemyPreview advances (vs_battle_loadObjectDataState):
// resolve the definitions, queue the parts until loaded, pose the preview.
enum class EnemyPreviewStep : std::uint8_t {
  kQueueRead = 0,
  kLoadParts = 1,
  kPose = 2,
};

struct EnemyPreviewAssets {
  std::shared_ptr<const Content::ActorArchetypeDefinition> archetype{};
  std::shared_ptr<const Content::ShpModelDocument> body_texture{};
  std::shared_ptr<const Content::ShpModelDocument> companion{};
  std::shared_ptr<const Content::ShpModelDocument> companion_texture{};
};

// The preview table entry of an enemy and its native definitions, resolved
// before any request is published. `archetype` is the semantic id the
// definitions were loaded by (Content::EnemyPreviewArchetype).
struct EnemyPreviewFile {
  std::string_view archetype{};
  std::uint8_t palette_flag = 0;
  std::shared_ptr<const EnemyPreviewAssets> native_assets{};

  friend bool operator==(const EnemyPreviewFile&,
                         const EnemyPreviewFile&) = default;
};

// The companion variant of enemy `preview_code`: its index in
// kCompanionEnemies, or 0 when it has none (592C.c:187-194).
[[nodiscard]] std::uint8_t CompanionVariant(int preview_code);

// The model buffer's layouts: an enemy with its weapon and shield models, or
// an enemy with a companion record.
enum class EnemyPreviewLayout : std::uint8_t {
  kEquipped,
  kCompanion,
};

// The parts of a model buffer: the enemy's record, and the companion record
// (kCompanion) or the weapon and shield models (kEquipped) after it.
enum class EnemyPreviewPart : std::uint8_t {
  kEnemy,
  kCompanion,
  kWeapon,
  kShield,
};

// The preview's state (592C.c's statics, zeroed when MENU9.PRG loads).
struct EnemyPreviewState {
  // The enemy loaded last (written only, as the original's static).
  int preview_code = 0;
  // The model buffer, until FreeEnemyModelBuffer.
  AssetAddress model_buffer = AssetAddress::kNone;
  std::uint8_t variant = 0;
  std::uint8_t palette_flag = 0;
  // The native definitions of the load, until every part has loaded or the
  // load is abandoned.
  std::shared_ptr<const EnemyPreviewAssets> native_assets{};
  bool native_parts_queued = false;
  // Native (#48): the tickets of the queued parts in submission order, kNone
  // past the last, until every part has loaded or the load is abandoned.
  std::array<Content::ActorAssetTicket, kEnemyPreviewParts> tickets{};

  friend bool operator==(const EnemyPreviewState&,
                         const EnemyPreviewState&) = default;
};

class EnemyPreviewHost {
 public:
  EnemyPreviewHost() = default;
  EnemyPreviewHost(const EnemyPreviewHost&) = delete;
  EnemyPreviewHost& operator=(const EnemyPreviewHost&) = delete;
  EnemyPreviewHost(EnemyPreviewHost&&) = delete;
  EnemyPreviewHost& operator=(EnemyPreviewHost&&) = delete;
  virtual ~EnemyPreviewHost() = default;

  // The shared model load step (vs_battle_loadObjectDataState).
  [[nodiscard]] virtual std::uint8_t LoadStep() const = 0;
  virtual void SetLoadStep(std::uint8_t step) = 0;

  // The preview table entry of `preview_code` (below kEnemyPreviewFiles).
  [[nodiscard]] virtual std::expected<EnemyPreviewFile, std::string> File(
      int preview_code) const = 0;

  // The game heap: the model buffer from the low end and its release
  // (through freeHeapR).
  [[nodiscard]] virtual AssetAddress AllocateModelBuffer(
      EnemyPreviewLayout layout) = 0;
  virtual void FreeModelBuffer(AssetAddress buffer) = 0;
  // The address of `part` in a model buffer, or kNone when the buffer cannot
  // hold it.
  [[nodiscard]] virtual AssetAddress ModelPart(AssetAddress buffer,
                                               EnemyPreviewPart part) const = 0;

  // The battle asset queue (#48): a part submitted under the preview's owner
  // (none when the queue or its ticket table is full or the request is
  // refused), one queue step, a part's outcome, forgetting a settled ticket,
  // and the cancellation of every preview request (false, changing nothing,
  // when the queue's head cannot be abandoned).
  [[nodiscard]] virtual std::optional<Content::ActorAssetTicket> SubmitAsset(
      const Content::ActorAssetRequest& request) = 0;
  virtual void UpdateAssetQueue() = 0;
  [[nodiscard]] virtual Content::ActorAssetOutcome AssetOutcome(
      Content::ActorAssetTicket ticket) = 0;
  virtual void ForgetAsset(Content::ActorAssetTicket ticket) = 0;
  [[nodiscard]] virtual bool CancelAssets() = 0;
  // Releases the record bound at `part` of `buffer`, if one is bound there.
  // False when the record stays bound or releasing it would release a
  // record outside the buffer; the buffer must then be kept.
  [[nodiscard]] virtual bool ReleasePart(AssetAddress buffer,
                                         EnemyPreviewPart part) = 0;

  // The actor systems (ActorPreviewLive.hpp, AnimationControlLive.hpp,
  // AnimationPoseLive.hpp, ActorStateLive.hpp) and the record writes.
  virtual void ResetPreviewPose() = 0;
  virtual void SetWeaponDrawn(int slot, bool drawn) = 0;
  virtual void SetAnimation(int slot, std::uint8_t animation) = 0;
  virtual void PlayAnimation(int slot, int animation, int blend_frames) = 0;
  virtual void InitializeAnimationPose(int slot) = 0;
  virtual void SetDisplayFlags(int slot, int flags) = 0;
  virtual void ClearCompanion(int slot) = 0;

  virtual void Refuse(std::string_view what) = 0;
};

// decomp: MENU9.PRG vs_menu9_loadZud (F02836, src/MENU/MENU9.PRG/57BC.c:10)
// One load step: 1 while loading, 0 once the preview is posed, and
// kEnemyPreviewFailed (resetting the step) when the load failed.
int LoadEnemyPreview(EnemyPreviewHost& host, EnemyPreviewState& state,
                     int preview_code);
// decomp: MENU9.PRG vs_menu9_freeZud (F02837, src/MENU/MENU9.PRG/57BC.c:44)
// Cancels any queued part and releases the records bound in the model
// buffer before freeing it; a record that cannot be released keeps it.
void FreeEnemyPreview(EnemyPreviewHost& host, EnemyPreviewState& state);
// decomp: MENU9.PRG func_801080C8 (F02838, src/MENU/MENU9.PRG/57BC.c:53)
void InitializeAshleyPreviewPose(EnemyPreviewHost& host);
// decomp: MENU9.PRG vs_menu9_loadZudFile (F02839,
// src/MENU/MENU9.PRG/592C.c:172): false, holding nothing new, when the
// entry's native definitions or the model buffer are unavailable.
[[nodiscard]] bool QueueEnemyModelRead(EnemyPreviewHost& host,
                                       EnemyPreviewState& state,
                                       int preview_code);
// decomp: MENU9.PRG vs_menu9_parseZudFile (F02840,
// src/MENU/MENU9.PRG/592C.c:206): 1 while the parts are pending or after
// they are queued or loaded, 0 once the load holds no definitions, and
// kEnemyPreviewFailed once a failed part or submission has abandoned the
// load.
int LoadEnemyModelParts(EnemyPreviewHost& host, EnemyPreviewState& state);
// decomp: MENU9.PRG vs_menu9_freeZudFile (F02841,
// src/MENU/MENU9.PRG/592C.c:300)
void FreeEnemyModelBuffer(EnemyPreviewHost& host, EnemyPreviewState& state);
// Native (#48): the part of a preview of `variant` whose record is `slot` of
// `table`: the enemy's actor record, then the companion's actor record (a
// companion layout) or the weapon and shield records (the equipped layout).
// None for any other record.
[[nodiscard]] std::optional<EnemyPreviewPart> EnemyPreviewPartAt(
    Content::ActorRecordTable table, int slot, std::uint8_t variant);
// Native (#48): the memory in the model buffer where the preview's owned
// request binds `slot` of `table`. The parts name no memory; kNone without a
// model buffer or for a record that is not one of the preview's parts.
[[nodiscard]] AssetAddress EnemyPreviewRecordMemory(
    const EnemyPreviewHost& host, const EnemyPreviewState& state,
    Content::ActorRecordTable table, int slot);
}  // namespace VS::Menu::Score
