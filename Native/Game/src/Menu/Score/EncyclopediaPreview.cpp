// Hand-maintained (tools/port/owned.csv).
#include "Menu/Score/EncyclopediaPreview.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/WepModelFiles.hpp"

namespace VS::Menu::Score {
namespace {
using Content::ActorAssetKind;
using Content::ActorAssetOutcome;
using Content::ActorAssetRequest;
using Content::ActorAssetTicket;

// The requests' sub-kinds and the attachments' texture slots
// (592C.c:220-275).
constexpr std::uint8_t kEnemySubKind = 0xFF;
constexpr std::uint8_t kAttachmentSubKind = 1;
constexpr std::uint8_t kSequenceSubKind = 0;
constexpr std::uint8_t kCompanionTextureSlot = 0xFC;
constexpr std::uint8_t kWeaponTextureSlot = 0xF0;
constexpr std::uint8_t kShieldTextureSlot = 0xF1;
// The animation the posed preview plays (57BC.c:33).
constexpr int kPreviewAnimation = 1;

[[nodiscard]] std::uint8_t Kind(ActorAssetKind kind) {
  return static_cast<std::uint8_t>(kind);
}

[[nodiscard]] constexpr std::uint8_t Step(EnemyPreviewStep step) {
  return static_cast<std::uint8_t>(step);
}

// One part of the preview. The original reused one request for every part,
// so a part's fields left unset carry over from the part queued before it.
struct PartQueue {
  EnemyPreviewHost& host;
  EnemyPreviewState& state;
  ActorAssetRequest request{};
};

// Native (#48): the original dropped a part the full queue refused. The part
// is submitted under the preview's owner and its ticket kept; a part the
// queue refuses fails the whole load.
bool Submit(PartQueue& queue) {
  auto& tickets = queue.state.tickets;
  const auto free = std::ranges::find(tickets, ActorAssetTicket::kNone);
  if (free == tickets.end()) {
    queue.host.Refuse("more preview parts than preview tickets");
    return false;
  }
  const std::optional<ActorAssetTicket> ticket =
      queue.host.SubmitAsset(queue.request);
  if (!ticket) {
    queue.host.Refuse("the asset queue refused a preview part");
    return false;
  }
  *free = *ticket;
  return true;
}

bool QueueNativeAttachments(PartQueue& queue,
                            const EnemyPreviewAssets& assets) {
  auto& request = queue.request;
  const auto& archetype = *assets.archetype;
  const auto& header = archetype.header;
  if (queue.state.variant != 0) {
    request.kind = Kind(ActorAssetKind::kActorModelLoad);
    request.target_slot = kEnemyPreviewCompanionSlot;
    request.model_id = kCompanionModels[queue.state.variant];
    request.sub_kind = kAttachmentSubKind;
    request.texture_slot = kCompanionTextureSlot;
    request.variant = 0;
    request.native_model = assets.companion;
    request.native_texture = assets.companion_texture;
    if (!Submit(queue)) return false;
  }
  request.native_model.reset();
  request.native_texture.reset();
  if (queue.state.variant == 0) {
    request.kind = Kind(ActorAssetKind::kWeaponModelParse);
    request.sub_kind = kAttachmentSubKind;
    request.model_id = 0;
    if (header.blade) {
      request.target_slot = kEnemyPreviewWeaponSlot;
      request.texture_slot = kWeaponTextureSlot;
      request.material = header.weapon_material;
      request.native_weapon = archetype.weapon;
      request.appearance = Content::EquipmentAppearance{
          archetype.weapon->id,
          std::string(Content::kMaterialIds.at(header.weapon_material))};
      if (!Submit(queue)) return false;
    }
    if (header.shield) {
      request.target_slot = kEnemyPreviewShieldSlot;
      request.texture_slot = kShieldTextureSlot;
      request.material = header.shield_material;
      request.native_weapon = archetype.shield;
      request.appearance = Content::EquipmentAppearance{
          archetype.shield->id,
          std::string(Content::kMaterialIds.at(header.shield_material))};
      if (!Submit(queue)) return false;
    }
  }
  request.native_weapon.reset();
  request.appearance.reset();
  return true;
}

// decomp: MENU9.PRG vs_menu9_parseZudFile (F02840,
// src/MENU/MENU9.PRG/592C.c:215-277, 0x80108278-0x80108480)
// The enemy, its companion or weapon and shield, then its battle and common
// sequences, in the original's order. False at the first part that cannot be
// queued; the caller abandons the parts already queued.
bool QueueNativeEnemyParts(EnemyPreviewHost& host, EnemyPreviewState& state) {
  const auto& assets = *state.native_assets;
  if (!assets.archetype || !assets.archetype->body ||
      state.model_buffer == AssetAddress::kNone) {
    host.Refuse("native preview has no body or model buffer");
    return false;
  }
  const auto& archetype = *assets.archetype;
  const auto& header = archetype.header;
  if (state.variant >= kCompanionModels.size() ||
      (state.variant != 0 && !assets.companion)) {
    host.Refuse("native preview has no companion definition");
    return false;
  }
  if (state.variant == 0 &&
      ((header.blade &&
        (!archetype.weapon || archetype.weapon->id.empty() ||
         header.weapon_material >= Content::kMaterialIds.size())) ||
       (header.shield &&
        (!archetype.shield || archetype.shield->id.empty() ||
         header.shield_material >= Content::kMaterialIds.size())))) {
    host.Refuse("native preview has no equipped appearance definition");
    return false;
  }
  PartQueue queue{.host = host, .state = state};
  auto& request = queue.request;
  request.kind = Kind(ActorAssetKind::kActorModelParse);
  request.target_slot = kEnemyPreviewActorSlot;
  request.model_id = header.model_id;
  request.sub_kind = kEnemySubKind;
  request.variant = state.palette_flag & 1U;
  request.material = header.movement_class;
  request.native_model = archetype.body;
  request.native_texture = assets.body_texture;
  if (!Submit(queue) || !QueueNativeAttachments(queue, assets)) return false;
  request.kind = Kind(ActorAssetKind::kSequenceParse);
  request.target_slot = kEnemyPreviewActorSlot;
  request.sub_kind = kSequenceSubKind;
  request.model_id = header.weapon_category;
  request.native_sequence = archetype.battle_animation;
  if (request.native_sequence && !Submit(queue)) return false;
  request.model_id = 0;
  request.native_sequence = archetype.common_animation;
  return !request.native_sequence || Submit(queue);
}

// The queued parts' outcome: kFailed once any part has failed, been
// cancelled or lost its ticket, kLoaded once every part has loaded.
ActorAssetOutcome PartsOutcome(EnemyPreviewHost& host,
                               const EnemyPreviewState& state) {
  bool pending = false;
  for (const ActorAssetTicket ticket : state.tickets) {
    if (ticket == ActorAssetTicket::kNone) continue;
    const ActorAssetOutcome outcome = host.AssetOutcome(ticket);
    if (outcome == ActorAssetOutcome::kPending) {
      pending = true;
    } else if (outcome != ActorAssetOutcome::kLoaded) {
      return ActorAssetOutcome::kFailed;
    }
  }
  return pending ? ActorAssetOutcome::kPending : ActorAssetOutcome::kLoaded;
}

void ForgetTickets(EnemyPreviewHost& host, EnemyPreviewState& state) {
  for (ActorAssetTicket& ticket : state.tickets) {
    if (ticket != ActorAssetTicket::kNone) host.ForgetAsset(ticket);
    ticket = ActorAssetTicket::kNone;
  }
}

// Cancels and forgets the queued parts; false, keeping them, when the
// queue's head cannot be abandoned.
bool CancelParts(EnemyPreviewHost& host, EnemyPreviewState& state) {
  if (std::ranges::all_of(state.tickets, [](ActorAssetTicket ticket) {
        return ticket == ActorAssetTicket::kNone;
      })) {
    return true;
  }
  if (!host.CancelAssets()) {
    host.Refuse("the preview parts could not be cancelled");
    return false;
  }
  ForgetTickets(host, state);
  return true;
}

// Releases the records bound in the model buffer: the enemy (with the
// weapons it owns), its companion, weapon and shield.
bool ReleaseParts(EnemyPreviewHost& host, const EnemyPreviewState& state) {
  if (state.model_buffer == AssetAddress::kNone) return true;
  bool released = true;
  for (const EnemyPreviewPart part :
       {EnemyPreviewPart::kEnemy, EnemyPreviewPart::kCompanion,
        EnemyPreviewPart::kWeapon, EnemyPreviewPart::kShield}) {
    released = host.ReleasePart(state.model_buffer, part) && released;
  }
  if (!released) {
    host.Refuse("a preview record stays bound: the model buffer is kept");
  }
  return released;
}

void ForgetDefinitions(EnemyPreviewState& state) {
  state.native_assets.reset();
  state.native_parts_queued = false;
}

// Native (#48): abandons a load. The parts are cancelled before the buffer
// they bind is freed, and the records bound in the model buffer are released
// before it is.
int AbandonEnemyPreview(EnemyPreviewHost& host, EnemyPreviewState& state) {
  if (!CancelParts(host, state)) return kEnemyPreviewFailed;
  const bool released = ReleaseParts(host, state);
  ForgetDefinitions(state);
  if (released) FreeEnemyModelBuffer(host, state);
  return kEnemyPreviewFailed;
}
}  // namespace

// decomp: MENU9.PRG vs_menu9_loadZudFile (F02839,
// src/MENU/MENU9.PRG/592C.c:189-194, 0x801081CC-0x801081EC)
std::uint8_t CompanionVariant(int preview_code) {
  const auto found = std::ranges::find(kCompanionEnemies, preview_code);
  if (found == kCompanionEnemies.end()) return 0;
  return static_cast<std::uint8_t>(found - kCompanionEnemies.begin());
}

// decomp: MENU9.PRG vs_menu9_loadZud (F02836,
// src/MENU/MENU9.PRG/57BC.c:10-40, 0x80107FBC-0x80108094)
int LoadEnemyPreview(EnemyPreviewHost& host, EnemyPreviewState& state,
                     int preview_code) {
  switch (host.LoadStep()) {
    case Step(EnemyPreviewStep::kQueueRead):
      // Native (#48): a failed load whose parts could not yet be cancelled
      // keeps its definitions and buffer; the next load retries the
      // cancellation first.
      if (state.native_assets) {
        static_cast<void>(AbandonEnemyPreview(host, state));
      }
      // Native (#48): the original advanced past a read it never queued.
      if (!QueueEnemyModelRead(host, state, preview_code)) {
        return kEnemyPreviewFailed;
      }
      host.SetLoadStep(static_cast<std::uint8_t>(host.LoadStep() + 1));
      break;
    case Step(EnemyPreviewStep::kLoadParts): {
      const int loaded = LoadEnemyModelParts(host, state);
      if (loaded == kEnemyPreviewFailed) {
        host.SetLoadStep(Step(EnemyPreviewStep::kQueueRead));
        return kEnemyPreviewFailed;
      }
      if (loaded != 1) {
        host.SetLoadStep(static_cast<std::uint8_t>(host.LoadStep() + 1));
      }
      break;
    }
    case Step(EnemyPreviewStep::kPose):
      host.ResetPreviewPose();
      host.SetWeaponDrawn(kEnemyPreviewActorSlot, true);
      host.PlayAnimation(kEnemyPreviewActorSlot, kPreviewAnimation, 0);
      host.SetLoadStep(Step(EnemyPreviewStep::kQueueRead));
      return 0;
    default:
      break;
  }
  return 1;
}

// decomp: MENU9.PRG vs_menu9_freeZud (F02837,
// src/MENU/MENU9.PRG/57BC.c:44-49, 0x80108098-0x801080C4)
void FreeEnemyPreview(EnemyPreviewHost& host, EnemyPreviewState& state) {
  // Native (#48): the original released actors 1 and 16 whatever they held
  // and freed the buffer under any part still queued. Queued parts are
  // cancelled first, only the records bound in this preview's buffer are
  // released, and the buffer is kept while one of them stays bound.
  const bool loading = state.native_assets != nullptr;
  if (!CancelParts(host, state) || !ReleaseParts(host, state)) return;
  ForgetDefinitions(state);
  FreeEnemyModelBuffer(host, state);
  if (loading) host.SetLoadStep(Step(EnemyPreviewStep::kQueueRead));
}

// decomp: MENU9.PRG func_801080C8 (F02838,
// src/MENU/MENU9.PRG/57BC.c:53-63, 0x801080C8-0x80108128)
void InitializeAshleyPreviewPose(EnemyPreviewHost& host) {
  host.SetAnimation(kEnemyPreviewActorSlot, kAshleyPreviewAnimation);
  host.SetWeaponDrawn(kEnemyPreviewActorSlot, false);
  host.InitializeAnimationPose(kEnemyPreviewActorSlot);
  host.SetDisplayFlags(kEnemyPreviewActorSlot, kAshleyPreviewDisplayFlags);
  host.ClearCompanion(kEnemyPreviewActorSlot);
}

// decomp: MENU9.PRG vs_menu9_loadZudFile (F02839,
// src/MENU/MENU9.PRG/592C.c:172-202, 0x8010812C-0x80108238)
bool QueueEnemyModelRead(EnemyPreviewHost& host, EnemyPreviewState& state,
                         int preview_code) {
  // The original indexed its 256-entry tables unchecked.
  if (preview_code < 0 || preview_code >= kEnemyPreviewFiles) {
    host.Refuse("preview code past the preview table: nothing loaded");
    return false;
  }
  // The original overwrote the handles, leaking the earlier blocks and
  // request; the encyclopedia frees and consumes them before a new load.
  if (state.model_buffer != AssetAddress::kNone || state.native_assets) {
    host.Refuse("an earlier preview still holds its definitions or buffer");
    return false;
  }
  const auto resolved = host.File(preview_code);
  if (!resolved) {
    host.Refuse(resolved.error());
    return false;
  }
  const EnemyPreviewFile& file = *resolved;
  if (!file.native_assets) {
    host.Refuse("enemy preview without native definitions: nothing loaded");
    return false;
  }
  const std::uint8_t variant = CompanionVariant(preview_code);
  const auto buffer =
      host.AllocateModelBuffer(variant != 0 ? EnemyPreviewLayout::kCompanion
                                            : EnemyPreviewLayout::kEquipped);
  if (buffer == AssetAddress::kNone) {
    host.Refuse("no heap block for the preview models");
    return false;
  }
  state.preview_code = preview_code;
  state.palette_flag = file.palette_flag;
  state.variant = variant;
  state.model_buffer = buffer;
  state.native_assets = file.native_assets;
  state.native_parts_queued = false;
  state.tickets = {};
  return true;
}

// decomp: MENU9.PRG vs_menu9_parseZudFile (F02840,
// src/MENU/MENU9.PRG/592C.c:206-296, 0x8010823C-0x801084E0)
int LoadEnemyModelParts(EnemyPreviewHost& host, EnemyPreviewState& state) {
  if (state.native_assets && !state.native_parts_queued) {
    state.native_parts_queued = true;
    if (!QueueNativeEnemyParts(host, state)) {
      return AbandonEnemyPreview(host, state);
    }
    return 1;
  }
  if (!state.native_assets) return 0;
  host.UpdateAssetQueue();
  // Native (#48): the original freed the file block once the whole queue
  // drained, whoever's requests filled it, and never saw a failed part. The
  // preview's own tickets decide: the definitions are released once every
  // part has loaded, and a failed part abandons the load.
  switch (PartsOutcome(host, state)) {
    case ActorAssetOutcome::kPending:
      return 1;
    case ActorAssetOutcome::kLoaded:
      ForgetTickets(host, state);
      ForgetDefinitions(state);
      return 1;
    default:
      host.Refuse("a preview part failed to load");
      return AbandonEnemyPreview(host, state);
  }
}

// decomp: MENU9.PRG vs_menu9_freeZudFile (F02841,
// src/MENU/MENU9.PRG/592C.c:300-304, 0x801084E4-0x80108510)
void FreeEnemyModelBuffer(EnemyPreviewHost& host, EnemyPreviewState& state) {
  // The original freed a null buffer as well; there is nothing to release.
  if (state.model_buffer != AssetAddress::kNone) {
    host.FreeModelBuffer(state.model_buffer);
  }
  state.model_buffer = AssetAddress::kNone;
}

std::optional<EnemyPreviewPart> EnemyPreviewPartAt(
    Content::ActorRecordTable table, int slot, std::uint8_t variant) {
  if (table == Content::ActorRecordTable::kActor) {
    if (slot == kEnemyPreviewActorSlot) return EnemyPreviewPart::kEnemy;
    if (variant != 0 && slot == kEnemyPreviewCompanionSlot) {
      return EnemyPreviewPart::kCompanion;
    }
    return std::nullopt;
  }
  if (table != Content::ActorRecordTable::kWeapon || variant != 0) {
    return std::nullopt;
  }
  if (slot == kEnemyPreviewWeaponSlot) return EnemyPreviewPart::kWeapon;
  if (slot == kEnemyPreviewShieldSlot) return EnemyPreviewPart::kShield;
  return std::nullopt;
}

AssetAddress EnemyPreviewRecordMemory(const EnemyPreviewHost& host,
                                      const EnemyPreviewState& state,
                                      Content::ActorRecordTable table,
                                      int slot) {
  const std::optional<EnemyPreviewPart> part =
      EnemyPreviewPartAt(table, slot, state.variant);
  if (!part || state.model_buffer == AssetAddress::kNone) {
    return AssetAddress::kNone;
  }
  return host.ModelPart(state.model_buffer, *part);
}
}  // namespace VS::Menu::Score
