#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorGeometry.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/StatusTerminalLiveFixture.hpp"
#include "Render/Frame.hpp"

namespace {
using status_terminal_live_tests::Fixture;
constexpr VS::Content::ActorAssetOwner kResourceTestOwner{3};
VS::Actors::ActorRecord* resourceTarget = nullptr;

VS::Content::AssetAddress ResourceTargetMemory(
    VS::Content::ActorAssetOwner owner, VS::Content::ActorRecordTable table,
    int slot) {
  return owner == kResourceTestOwner &&
                 table == VS::Content::ActorRecordTable::kActor && slot == 2
             ? Fixture::Address(resourceTarget)
             : VS::Content::AssetAddress::kNone;
}

namespace st = VS::Menu::Status;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
namespace content = VS::Content;

struct QueuedResourceOwner {
  equipment_detail_tests::ValueRestore<VS::Actors::ActorRecord*> saved_target{
      resourceTarget};
  VS::Actors::ActorRecord* target = nullptr;
  std::vector<content::ActorAssetTicket> tickets;

  QueuedResourceOwner() {
    target = static_cast<VS::Actors::ActorRecord*>(
        memory::AllocateLiveFromLowEnd(sizeof(VS::Actors::ActorRecord)));
    REQUIRE(target != nullptr);
    resourceTarget = target;
  }
  ~QueuedResourceOwner() { Release(); }

  void Submit(const content::ActorAssetRequest& request) {
    const auto ticket = content::SubmitLiveActorAsset(
        request, kResourceTestOwner, ResourceTargetMemory);
    REQUIRE(ticket.has_value());
    if (ticket) tickets.push_back(*ticket);
  }
  void Finish() const {
    for (std::size_t step = 0; step < tickets.size(); ++step) {
      INFO(step);
      REQUIRE(content::UpdateLiveActorAssetQueue() == 1);
    }
    for (const auto ticket : tickets) {
      CHECK(content::LiveActorAssetCompletion(ticket).outcome ==
            content::ActorAssetOutcome::kLoaded);
    }
  }
  void Release() {
    if (target == nullptr) return;
    const bool cancelled =
        content::CancelLiveActorAssetRequests(kResourceTestOwner);
    CHECK(cancelled);
    if (!cancelled) return;
    for (const auto ticket : tickets) content::ForgetLiveActorAsset(ticket);
    tickets.clear();
    if (VS::Actors::actorRecords[2] == target) {
      CHECK(content::ReleaseLiveActorModel(2, false) == 0);
    }
    memory::FreeLiveFromLowEnd(target);
    target = nullptr;
    resourceTarget = nullptr;
  }
};

content::ActorAssetRequest SharedBodyRequest(
    const content::ActorModelResourceRef& model) {
  REQUIRE(model != nullptr);
  return {.kind = static_cast<std::uint8_t>(
              content::ActorAssetKind::kActorModelParse),
          .target_slot = 2,
          .model_id = static_cast<std::int16_t>(model->Definition().model_id),
          .shared_model = model,
          .sub_kind = 0xFF};
}

struct RetainedResources {
  std::weak_ptr<const content::ActorModelResource> model;
  std::shared_ptr<const content::SeqFile> common;
  std::shared_ptr<const content::SeqFile> battle;
  std::uint8_t texture = 0;

  void CheckLoaded(const QueuedResourceOwner& owner) const {
    REQUIRE(VS::Actors::actorRecords[2] == owner.target);
    CHECK(content::LiveActorModelResource(2) == model.lock());
    const auto sequences = content::LiveActorSequenceResources(2);
    CHECK(sequences.native_common.get() == &common->bank);
    CHECK(sequences.native_battle.get() == &battle->bank);
  }
  void CheckReleased() const {
    CHECK(model.expired());
    CHECK(VS::Render::legacyActorTextureSlots[texture].reference_count == 0);
  }
};

RetainedResources QueueSourceResources(QueuedResourceOwner& owner,
                                       const VS::Actors::ActorRecord& source) {
  const auto sequences = content::LiveActorSequenceResources(0);
  RetainedResources retained{
      .model = content::LiveActorModelResource(0),
      .common = Fixture::NativeSequence("OBJ/01_COM.SEQ"),
      .battle = Fixture::NativeSequence("OBJ/01_BT2.SEQ"),
      .texture = source.texture_slot};
  REQUIRE(sequences.native_common.get() == &retained.common->bank);
  REQUIRE(sequences.native_battle.get() == &retained.battle->bank);
  auto request = SharedBodyRequest(retained.model.lock());
  owner.Submit(request);
  request.shared_model.reset();
  request.kind =
      static_cast<std::uint8_t>(content::ActorAssetKind::kSequenceParse);
  request.sub_kind = 0;
  request.model_id = 0;
  request.native_sequence = retained.common;
  owner.Submit(request);
  request.model_id = sequences.battle_model;
  request.native_sequence = retained.battle;
  owner.Submit(request);
  return retained;
}

bool SameVertices(std::span<const VS::Render::ModelVertex> left,
                  std::span<const VS::Render::ModelVertex> right) {
  return std::ranges::equal(left, right, [](const auto& a, const auto& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
  });
}

void LoadWolfSource(Fixture& fixture) {
  fw::ReleaseLiveActorPreview();
  REQUIRE(content::ReleaseLiveActorModel(0, false) == 0);
  Fixture::LoadAsset(
      "OBJ/7E.SHP",
      {.kind =
           static_cast<std::uint8_t>(content::ActorAssetKind::kActorModelParse),
       .target_slot = 0,
       .model_id = 0x7E,
       .destination = Fixture::Address(fixture.preview_owner.source),
       .sub_kind = 0xFF});
  Fixture::LoadAsset("OBJ/7E_BTA.SEQ",
                     {.kind = static_cast<std::uint8_t>(
                          content::ActorAssetKind::kSequenceParse),
                      .target_slot = 0,
                      .model_id = 10});
  VS::Actors::AdvanceLiveSkeletalAnimation(*fixture.preview_owner.source, 0);
}

struct ModuleBindingSnapshot {
  const VS::Content::ModuleSymbol* symbol;
  std::vector<std::byte> bytes;
};

std::vector<ModuleBindingSnapshot> SnapshotModuleBindings() {
  std::vector<ModuleBindingSnapshot> snapshots;
  for (const auto& symbol : VS::Content::ModuleSymbols()) {
    if (symbol.target == nullptr || symbol.nativeSize == 0) continue;
    const auto* begin = static_cast<const std::byte*>(symbol.target);
    snapshots.push_back(
        {.symbol = &symbol, .bytes = {begin, begin + symbol.nativeSize}});
  }
  return snapshots;
}

std::vector<std::string> ChangedModuleBindings(
    const std::vector<ModuleBindingSnapshot>& snapshots) {
  std::vector<std::string> changed;
  for (const auto& snapshot : snapshots) {
    if (std::memcmp(snapshot.bytes.data(), snapshot.symbol->target,
                    snapshot.bytes.size()) != 0) {
      changed.push_back(std::string(snapshot.symbol->module) + ":" +
                        std::to_string(snapshot.symbol->address));
    }
  }
  return changed;
}
}  // namespace

TEST_CASE("Terminal fixture owns production model resources",
          "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  const auto* source = VS::Actors::actorRecords[0];
  const auto* preview = VS::Actors::actorRecords[1];
  REQUIRE(source != nullptr);
  REQUIRE(preview != nullptr);
  CHECK(preview != source);
  CHECK(memory::LivePayloadCapacity(source).has_value());
  CHECK(memory::LivePayloadCapacity(preview).has_value());
  CHECK(preview->instance.bone_count > 0);
  CHECK(VS::Render::ValidateLiveActorModel(*preview));
  CHECK(VS::Actors::LiveActorGeometry(*preview) !=
        VS::Actors::LiveActorGeometry(*source));
  CHECK(VS::Content::LiveActorModelResource(0) ==
        VS::Content::LiveActorModelResource(1));
}

TEST_CASE("Terminal fixture loads production sequence font and queue resources",
          "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  const auto* source = VS::Actors::actorRecords[0];
  const auto* preview = VS::Actors::actorRecords[1];
  REQUIRE(source != nullptr);
  REQUIRE(preview != nullptr);
  const auto preview_sequences = VS::Content::LiveActorSequenceResources(1);
  CHECK(preview_sequences.native_common != nullptr);
  CHECK(preview_sequences.native_battle != nullptr);
  CHECK(VS::Content::LiveActorSequenceResources(0).native_battle ==
        preview_sequences.native_battle);
  CHECK(std::ranges::all_of(
      VS::Content::legacyActorAssetRequests,
      [](const auto& request) { return request.asset_kind == 0; }));
  const auto* font = VS::Render::LiveCompactFont();
  if (!font) FAIL("missing terminal compact font");
  CHECK(std::ranges::any_of(
      font->glyphs, [](const auto& cell) { return cell.advance != 0; }));
}

TEST_CASE("A preview's vertex displacement does not change its source model",
          "[status-terminal-live][asset-immutable-sharing]") {
  Fixture fixture;
  const auto* source = VS::Actors::actorRecords[0];
  auto* preview = VS::Actors::actorRecords[1];
  REQUIRE(source != nullptr);
  REQUIRE(preview != nullptr);
  const auto* source_geometry = VS::Actors::LiveActorGeometry(*source);
  const auto* preview_geometry = VS::Actors::LiveActorGeometry(*preview);
  REQUIRE(source_geometry != nullptr);
  REQUIRE(preview_geometry != nullptr);
  REQUIRE_FALSE(source_geometry->vertices.empty());
  const auto original = source_geometry->vertices;
  REQUIRE(VS::Render::MoveLiveActorModelVertex(*preview, 0, {1, 2, 3}));
  CHECK(SameVertices(source_geometry->vertices, original));
  CHECK_FALSE(SameVertices(preview_geometry->vertices, original));
}

TEST_CASE("Live preview replacement keeps one owner and releases it once",
          "[status-terminal-live][menu-actor-preview][asset-ownership]") {
  Fixture fixture;
  const auto* source = VS::Actors::actorRecords[0];
  const auto free_units = memory::GameHeap().FreeUnits();
  for (int replacement = 0; replacement < 3; ++replacement) {
    fw::CloneLiveActorPreview(0);
    REQUIRE(VS::Actors::actorRecords[1] != nullptr);
    CHECK(memory::GameHeap().FreeUnits() == free_units);
    CHECK(VS::Actors::actorRecords[0] == source);
  }
  REQUIRE(fw::CleanupLiveActorPreviewOwnedState());
  const auto released_units = memory::GameHeap().FreeUnits();
  REQUIRE(fw::CleanupLiveActorPreviewOwnedState());
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(memory::GameHeap().FreeUnits() == released_units);
  CHECK(VS::Actors::actorRecords[0] == source);
}

TEST_CASE(
    "Queued immutable assets outlive their source and ignore legacy snapshots",
    "[status-terminal-live][asset-immutable-sharing][asset-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  auto* source = VS::Actors::actorRecords[0];
  REQUIRE(source != nullptr);
  QueuedResourceOwner owner;
  const auto resources = QueueSourceResources(owner, *source);
  REQUIRE(content::ReleaseLiveActorModel(0, false) == 0);
  CHECK_FALSE(resources.model.expired());
  CHECK(
      VS::Render::legacyActorTextureSlots[resources.texture].reference_count ==
      1);
  content::legacyActorAssetRequests[0] = {};
  owner.Finish();
  resources.CheckLoaded(owner);
  owner.Release();
  resources.CheckReleased();
}

TEST_CASE("A loaded actor is preserved until replacement releases its instance",
          "[status-terminal-live][asset-immutable-sharing][asset-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  QueuedResourceOwner owner;
  const auto request = SharedBodyRequest(content::LiveActorModelResource(0));
  owner.Submit(request);
  owner.Finish();
  const auto free_units = memory::GameHeap().FreeUnits();
  const auto* geometry = VS::Actors::LiveActorGeometry(*owner.target);
  REQUIRE(geometry != nullptr);
  owner.Submit(request);
  CHECK(content::UpdateLiveActorAssetQueue() == -1);
  CHECK(content::LiveActorAssetCompletion(owner.tickets.back()).outcome ==
        content::ActorAssetOutcome::kFailed);
  CHECK(VS::Actors::LiveActorGeometry(*owner.target) == geometry);
  CHECK(memory::GameHeap().FreeUnits() == free_units);
}

TEST_CASE("A released actor instance loads its replacement in the same heap",
          "[status-terminal-live][asset-immutable-sharing][asset-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  QueuedResourceOwner owner;
  const auto request = SharedBodyRequest(content::LiveActorModelResource(0));
  owner.Submit(request);
  owner.Finish();
  const auto free_units = memory::GameHeap().FreeUnits();
  REQUIRE(content::ReleaseLiveActorModel(2, false) == 0);
  owner.Submit(request);
  REQUIRE(content::UpdateLiveActorAssetQueue() == 1);
  CHECK(content::LiveActorAssetCompletion(owner.tickets.back()).outcome ==
        content::ActorAssetOutcome::kLoaded);
  CHECK(memory::GameHeap().FreeUnits() == free_units);
}

TEST_CASE(
    "Resource reset reloads stale shared bodies without double retiring leases",
    "[status-terminal-live][asset-immutable-sharing][session-reset]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  auto model = content::LiveActorModelResource(0);
  REQUIRE(model != nullptr);
  const auto texture = model->Definition().texture_slot;
  content::ResetLiveActorAssetResources();
  const auto references =
      VS::Render::legacyActorTextureSlots[texture].reference_count;
  QueuedResourceOwner owner;
  owner.Submit(SharedBodyRequest(model));
  // The fresh body parses over two frames: it is not the stale resource.
  for (int step = 0;
       step < 4 &&
       content::LiveActorAssetCompletion(owner.tickets.back()).outcome ==
           content::ActorAssetOutcome::kPending;
       ++step) {
    static_cast<void>(content::UpdateLiveActorAssetQueue());
  }
  REQUIRE(content::LiveActorAssetCompletion(owner.tickets.back()).outcome ==
          content::ActorAssetOutcome::kLoaded);
  const auto fresh = content::LiveActorModelResource(2);
  REQUIRE(fresh != nullptr);
  CHECK(fresh != model);
  CHECK(fresh->NativeDefinition() == model->NativeDefinition());
  owner.Release();
  model.reset();
  CHECK(VS::Render::legacyActorTextureSlots[texture].reference_count ==
        references);
  REQUIRE(content::ReleaseLiveActorModel(0, false) == 0);
  CHECK(VS::Render::legacyActorTextureSlots[texture].reference_count == 0);
}

TEST_CASE("Resident texture reload publishes fresh immutable preview defaults",
          "[status-terminal-live][asset-immutable-sharing]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  const auto previous = content::LiveActorModelResource(0);
  const auto* geometry =
      VS::Actors::LiveActorGeometry(*VS::Actors::actorRecords[0]);
  Fixture::LoadAsset("OBJ/06.SHP",
                     {.kind = static_cast<std::uint8_t>(
                          content::ActorAssetKind::kActorModelParse),
                      .target_slot = 0,
                      .model_id = content::kAshleyTextureModelId});
  const auto refreshed = content::LiveActorModelResource(0);
  REQUIRE(previous != nullptr);
  REQUIRE(refreshed != nullptr);
  CHECK(refreshed != previous);
  CHECK(refreshed->NativeDefinition() == previous->NativeDefinition());
  CHECK(VS::Actors::LiveActorGeometry(*VS::Actors::actorRecords[0]) ==
        geometry);
  fw::CloneLiveActorPreview(0);
  CHECK(content::LiveActorModelResource(1) == refreshed);
}

TEST_CASE(
    "Shared enemy instances enter queued animation without replaying the bind "
    "pose",
    "[status-terminal-live][asset-immutable-sharing][actor-shared-animation]") {
  Fixture fixture;
  LoadWolfSource(fixture);
  const auto sequences = content::LiveActorSequenceResources(0);
  REQUIRE(sequences.native_battle != nullptr);
  QueuedResourceOwner owner;
  owner.Submit(SharedBodyRequest(content::LiveActorModelResource(0)));
  owner.Finish();
  Fixture::LoadAsset("OBJ/7E_BTA.SEQ",
                     {.kind = static_cast<std::uint8_t>(
                          content::ActorAssetKind::kSequenceParse),
                      .target_slot = 2,
                      .model_id = 10});
  CHECK(content::LiveActorSequenceResources(2).native_battle ==
        sequences.native_battle);
  CHECK(owner.target->sequence_model_id == 10);
  const auto lookup = VS::Actors::LookupLiveActorAnimation(*owner.target, 101);
  CHECK(lookup.has_entry);
  CHECK(lookup.native_bank == sequences.native_battle);
  VS::Actors::SetLiveActorWeaponDrawn(2, 1, 2);
  VS::Actors::QueueLiveActorAnimation(2, 1, 0, 0);
  VS::Actors::AdvanceLiveSkeletalAnimation(*owner.target, 0);
  CHECK(owner.target->animation_id == 101);
  CHECK(owner.target->animation_length == 60);
  CHECK(owner.target->queued_animation == 0);
}

TEST_CASE("A full queue abandons partially submitted live preview records",
          "[status-terminal-live][menu-actor-preview][asset-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  auto* source = VS::Actors::actorRecords[0];
  REQUIRE(source != nullptr);
  QueuedResourceOwner companion;
  equipment_detail_tests::ValueRestore saved_companion{source->companion_slot};
  source->companion_slot = 2;
  companion.Submit(SharedBodyRequest(content::LiveActorModelResource(0)));
  companion.Finish();
  const auto free_units = memory::GameHeap().FreeUnits();
  VS::Content::ActorAssetRequest foreign{
      .kind = static_cast<std::uint8_t>(
          VS::Content::ActorAssetKind::kActorModelParse),
      .target_slot = 3,
      .model_id = VS::Content::kModellessActorId};
  for (int slot = 0; slot < VS::Content::kActorAssetRequestCount - 1; ++slot) {
    REQUIRE(VS::Content::QueueLiveActorAsset(foreign) == slot);
  }
  fw::CloneLiveActorPreview(0);
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(VS::Content::FindLiveFreeActorAssetRequest() == 15);
  CHECK(memory::GameHeap().FreeUnits() == free_units);
  CHECK(VS::Actors::actorRecords[0] == source);
  VS::Content::ClearLiveActorAssetQueue();
}

TEST_CASE("Preview cleanup preserves weapon records it does not own",
          "[status-terminal-live][menu-actor-preview][asset-ownership]") {
  Fixture fixture;
  VS::Actors::WeaponModel foreign{};
  foreign.bone_count = 1;
  equipment_detail_tests::ValueRestore saved_record{
      VS::Actors::weaponModels[2]};
  VS::Actors::weaponModels[2] = &foreign;
  REQUIRE(fw::CleanupLiveActorPreviewOwnedState());
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(VS::Actors::weaponModels[2] == &foreign);
  CHECK(foreign.bone_count == 1);
}

TEST_CASE("Preview sequence binding does not read a changed source record",
          "[status-terminal-live][menu-actor-preview][asset-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  const auto free_units = memory::GameHeap().FreeUnits();
  auto* source = VS::Actors::actorRecords[0];
  REQUIRE(source != nullptr);
  constexpr std::size_t kBattleBankSlot = 2;
  std::array<std::byte, 8> invalid_sequence{};
  equipment_detail_tests::ValueRestore saved_sequence{
      source->reserved_sequence_banks[kBattleBankSlot]};
  source->reserved_sequence_banks[kBattleBankSlot] = invalid_sequence.data();
  const auto refused = VS::Content::LiveActorAssetRefusals();
  fw::CloneLiveActorPreview(0);
  REQUIRE(VS::Actors::actorRecords[1] != nullptr);
  CHECK(VS::Actors::actorRecords[1]->reserved_sequence_banks[kBattleBankSlot] !=
        invalid_sequence.data());
  const auto cloned = VS::Content::LiveActorSequenceResources(1);
  CHECK(cloned.native_battle != nullptr);
  CHECK(cloned.native_battle ==
        VS::Content::LiveActorSequenceResources(0).native_battle);
  fw::ReleaseLiveActorPreview();
  CHECK(memory::GameHeap().FreeUnits() == free_units);
  CHECK(VS::Content::FindLiveFreeActorAssetRequest() == 0);
  CHECK(VS::Content::LiveActorAssetRefusals() == refused);
}

TEST_CASE(
    "A queued preview never overwrites a different owner's record",
    "[status-terminal-live][menu-actor-preview][asset-target-ownership]") {
  Fixture fixture;
  fw::ReleaseLiveActorPreview();
  const auto free_units = memory::GameHeap().FreeUnits();
  auto* foreign = static_cast<VS::Actors::ActorRecord*>(
      memory::AllocateLiveFromLowEnd(sizeof(VS::Actors::ActorRecord)));
  REQUIRE(foreign != nullptr);
  REQUIRE(VS::Content::QueueLiveActorAsset(
              {.kind = static_cast<std::uint8_t>(
                   VS::Content::ActorAssetKind::kActorModelParse),
               .target_slot = 1,
               .model_id = VS::Content::kModellessActorId,
               .destination = Fixture::Address(foreign)}) == 0);
  fw::CloneLiveActorPreview(0);
  CHECK(VS::Actors::actorRecords[1] == foreign);
  CHECK(foreign->model_id == VS::Content::kModellessActorId);
  REQUIRE(fw::CleanupLiveActorPreviewOwnedState());
  CHECK(VS::Actors::actorRecords[1] == foreign);
  static_cast<void>(VS::Content::ReleaseLiveActorModel(1));
  memory::FreeLiveFromLowEnd(foreign);
  CHECK(memory::GameHeap().FreeUnits() == free_units);
}

TEST_CASE(
    "Terminal Live rejects forged expired and mismatched workspace borrows",
    "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  std::array<fw::MenuRow, fw::kRowCount> forged{};
  VS::Menu::Framework::SessionWorkspace().rows = forged;
  CHECK(st::LiveUpdateEquipmentList(-1) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
  fw::Workspace& workspace = fw::SessionWorkspace();
  workspace.rows = {static_cast<fw::MenuRow*>(fixture.workspace),
                    fw::kRowCount};
  const std::span<int> row_types = workspace.row_types;
  workspace.row_types = row_types.subspan(1);
  CHECK(st::LiveUpdateEquipmentDetails(1) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 2);
  workspace.row_types = row_types;
  memory::FreeLiveFromHighEnd(fixture.workspace);
  CHECK(st::LiveUpdateEquipmentList(-1) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 3);
}

TEST_CASE("F02675 Live uses real transition rows and diagnoses missing actors",
          "[status-terminal][status-terminal-live][F02675]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(st::LiveUpdateEquipmentDetails(2) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  CHECK(st::LiveEquipmentDetailControllerState().selected_row == 1);
  CHECK(fw::LiveMenuRow(11).selected == 1);
  CHECK(fw::LiveMenuRow(11).target0 == 155);
  fixture.IdleRows();
  REQUIRE(st::LiveUpdateEquipmentDetails(0) == 0);
  CHECK(st::LiveEquipmentDetailControllerState().phase == 1);
  st::StatusScreen().selected_actor = std::numeric_limits<std::int32_t>::min();
  CHECK(st::LiveUpdateEquipmentDetails(0) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
}

namespace {
void OpenEquipmentList() {
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(st::LiveUpdateEquipmentList(0) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  CHECK(st::LiveEquipmentListControllerState().phase == 1);
}

void EquipNamedBlade(Fixture& fixture, char letter) {
  const auto& catalog = VS::Items::LiveInventory().Items();
  const auto ref = catalog.FindLegacy(1);
  REQUIRE(ref);
  const auto* item = catalog.Get(*ref);
  REQUIRE(item != nullptr);
  REQUIRE(item->kind == content::ItemKind::kBlade);
  auto& blade = fixture.stats.weapon.blade;
  blade.id = 1;
  blade.definition = item->id;
  blade.kind = item->kind;
  blade.category = 1;
  blade.material = 1;
  blade.material_id = "material.wood";
  blade.damage_type = 1;
  std::ranges::fill(fixture.stats.weapon.name, static_cast<char>(0xE7));
  fixture.stats.weapon.name[0] = letter;
}
}  // namespace

TEST_CASE("F02676 Live enters real list phase and resets before repeated entry",
          "[status-terminal][status-terminal-live][F02676]") {
  Fixture fixture;
  VS::Input::LiveSettings().cursor_memory = static_cast<char>(0xA7);
  OpenEquipmentList();
  const auto& labels = fw::SessionState().main_menu.list_text;
  REQUIRE_FALSE(labels.empty());
  CHECK(labels.front().name == "text.menu.status.equipment.none");
  CHECK(labels.front().help == "text.menu.status.equipment.nothing-equipped");
  CHECK(static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory) ==
        0xA7);
  st::StatusScreen().selected_stat_row = 250;
  fw::EndProgramState(fw::MenuProgram::kMenu4);
  CHECK(st::LiveEquipmentListControllerState() == st::EquipmentListState{});
  CHECK(st::StatusScreen().selected_stat_row == 0);
  st::StatusScreen().selected_actor = 1;
  REQUIRE(st::LiveUpdateEquipmentList(257) == 0);
  CHECK(VS::Menu::Framework::SessionState().equipment_row == 258);
}

TEST_CASE("Live equipment list names an equipped weapon from the actor",
          "[status-terminal][status-terminal-live][F02676]") {
  Fixture fixture;
  constexpr char kWeaponLetter = 0x52;
  EquipNamedBlade(fixture, kWeaponLetter);
  OpenEquipmentList();
  const auto* rows = VS::Menu::Framework::SessionItemRows().items;
  REQUIRE(rows != nullptr);
  CHECK(rows[0].name[0] == static_cast<std::uint8_t>(kWeaponLetter));
  const auto& labels = fw::SessionState().main_menu.list_text;
  REQUIRE_FALSE(labels.empty());
  CHECK(labels.front().name.empty());
  CHECK(labels.front().help == "");
  CHECK(labels.front().detail.title == "text.equipment.base.dagger");
  CHECK(labels.front().detail.material == "text.equipment.material.wood");
  CHECK(labels.front().detail.hands == "text.equipment.hands.one");
}

TEST_CASE(
    "F02677 and F02678 Live layer fades without touching primitive storage",
    "[status-terminal][status-terminal-live][F02677][F02678]") {
  Fixture fixture;
  st::StatusScreen().fade_screen = 1;
  st::StatusScreen().draw_background_first = 0;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  st::LiveDrawModelSlideFade();
  CHECK(render_tests::ListedItemAt(0).slot == 17);
  st::LiveDrawBackground();
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 5);
  CHECK(draws.back().slot == 2063);
  CHECK(VS::Render::packetScratch.primitive_cursor ==
        fixture.primitives.data());
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
  st::LiveDrawBackground();
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
  CHECK(render_tests::ListedItems().empty());
}

TEST_CASE(
    "F02679 Live uses real preview dimensions and rejects missing preview",
    "[status-terminal][status-terminal-live][F02679]") {
  Fixture fixture;
  st::StatusScreen().delay_screen_update = 2;
  VS::Actors::actorRecords[1]->collision_height = 32768;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  st::LiveDrawFrame();
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  CHECK(st::StatusScreen().delay_screen_update == 1);
  CHECK(VS::Render::FrameScratchpad().camera.look_at.vy == -67108864);
  CHECK(VS::Render::packetScratch.primitive_cursor ==
        fixture.primitives.data());
  CHECK(render_tests::ListedItems().size() == 4);
  {
    equipment_detail_tests::ValueRestore<VS::Actors::ActorRecord*> preview{
        VS::Actors::actorRecords[1]};
    VS::Actors::actorRecords[1] = nullptr;
    st::LiveDrawFrame();
    CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
  }
}

TEST_CASE("Terminal fixture leaves the GTE projection at its baseline",
          "[status-terminal][status-terminal-live][fixture-isolation]") {
  equipment_detail_tests::ValueRestore<decltype(VS::Render::projectionDistance)>
      projection{VS::Render::projectionDistance};
  VS::Render::projectionDistance = 0;
  const VS::Core::Math::PerspectiveProjection frame_projection =
      VS::Render::LiveFrameProjection();
  {
    equipment_detail_tests::ValueRestore<
        decltype(st::StatusScreen().delay_screen_update)>
        delay{st::StatusScreen().delay_screen_update};
    Fixture fixture;
    st::StatusScreen().delay_screen_update = 2;
    st::LiveDrawFrame();
  }
  CHECK(VS::Render::LiveFrameProjection() == frame_projection);
  CHECK(VS::Render::projectionDistance == 0);
}

namespace {
void CheckForeignStateRefused() {
  std::uint8_t forged = 3;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  CHECK(st::LiveUpdateStatusTerminal(&forged) == 0);
  CHECK(forged == 3);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
}

void ReplaceStatusCatalog(const content::DataStore& original) {
  const auto opened = content::DataStore::Open(original.Root());
  if (!opened) FAIL(opened.error());
  const auto* current = content::DataStore::Get();
  REQUIRE(current != nullptr);
  REQUIRE(current->SaveText() != nullptr);
  REQUIRE(current->Items() != nullptr);
  REQUIRE(current->Items() != original.Items());
}
}  // namespace

TEST_CASE(
    "F02682 Live accepts only owner state bytes and current text allocation",
    "[status-terminal][status-terminal-live][F02682]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  CheckForeignStateRefused();
  *fixture.State() = 3;
  REQUIRE(fw::LiveItemTextReady());
  const auto* original = content::DataStore::Get();
  if (!original) FAIL("missing original status catalog");
  {
    content::DataStore::ScopedOverride replaced;
    ReplaceStatusCatalog(*original);
    CHECK_FALSE(fw::LiveItemTextReady());
    CHECK(st::LiveUpdateStatusTerminal(fixture.State()) == 0);
    CHECK(*fixture.State() == 3);
    CHECK(st::RefusedLiveTerminalControllerCount() == refused + 2);
  }
  CHECK(fw::LiveItemTextReady());
}

TEST_CASE("Terminal Live rejects expired item text and preview allocations",
          "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  *fixture.State() = 3;
  {
    content::DataStore::ScopedOverride missing;
    REQUIRE(content::DataStore::Get() == nullptr);
    CHECK_FALSE(fw::LiveItemTextReady());
    CHECK(st::LiveUpdateStatusTerminal(fixture.State()) == 0);
    CHECK(*fixture.State() == 3);
    CHECK(st::RefusedLiveTerminalControllerCount() == refused + 1);
  }
  CHECK(fw::LiveItemTextReady());
  auto* expired_preview = VS::Actors::actorRecords[1];
  fw::ReleaseLiveActorPreview();
  VS::Actors::actorRecords[1] = expired_preview;
  st::LiveDrawFrame();
  CHECK(st::RefusedLiveTerminalControllerCount() == refused + 2);
  CHECK(VS::Render::packetScratch.primitive_cursor ==
        fixture.primitives.data());
  VS::Actors::actorRecords[1] = nullptr;
}

TEST_CASE(
    "F02682 Live initialization saves state and reload never restores camera",
    "[status-terminal][status-terminal-live][F02682]") {
  Fixture fixture;
  VS::Render::projectionDistance = 333;
  VS::Render::FrameScratchpad().camera.angles.pad = 77;
  *fixture.State() = 3;
  const auto refused = st::RefusedLiveTerminalControllerCount();
  REQUIRE(st::LiveUpdateStatusTerminal(fixture.State()) == 0);
  CHECK(st::RefusedLiveTerminalControllerCount() == refused);
  CHECK(*fixture.State() == 5);
  CHECK(st::LiveStatusTerminalControllerState().saved_projection == 333);
  CHECK(st::LiveStatusTerminalControllerState().screen_enabled == 0);
  const auto current = st::terminal_live::LoadView();
  fw::EndProgramState(fw::MenuProgram::kMenu4);
  CHECK(st::LiveStatusTerminalControllerState() == st::StatusTerminalState{});
  CHECK(st::terminal_live::LoadView() == current);
  CHECK(VS::Render::projectionDistance == 512);
}

TEST_CASE("Terminal fixture restores production module bindings",
          "[status-terminal][status-terminal-live]") {
  const auto snapshots = SnapshotModuleBindings();
  std::weak_ptr<const content::ActorModelResource> model;
  {
    Fixture fixture;
    *fixture.State() = 3;
    REQUIRE(st::LiveUpdateStatusTerminal(fixture.State()) == 0);
    model = content::LiveActorModelResource(0);
    REQUIRE_FALSE(model.expired());
  }
  const auto changed = ChangedModuleBindings(snapshots);
  CAPTURE(changed);
  CHECK(changed.empty());
  CHECK(model.expired());
}

TEST_CASE(
    "MENU4 reload ends the limb panel but keeps BATTLE and MAINMENU state",
    "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  REQUIRE(st::LiveUpdateEquipmentDetails(2) == 0);
  REQUIRE(st::LiveUpdateLimbPanel(-1) == 0);
  REQUIRE(st::LiveLimbPanelControllerState().phase != 0);
  st::StatusScreen().selected_element = 4;
  VS::Menu::Framework::SessionMenuMemory().limb_selection_and_dimming = 0x85;
  VS::Battle::stringContext.strings[0] =
      VS::Menu::Framework::SessionWorkspace().strings.data();
  fw::EndProgramState(fw::MenuProgram::kMenu4);
  CHECK(st::LiveEquipmentDetailControllerState() == st::EquipmentDetailState{});
  const auto& limb = st::LiveLimbPanelControllerState();
  const bool limb_ended =
      limb.phase == 0 && limb.actor_slot == 0 &&
      limb.animation_steps == st::LimbPanelState{}.animation_steps;
  CHECK(limb_ended);
  CHECK(st::StatusScreen().selected_element == 0);
  CHECK(VS::Menu::Framework::SessionMenuMemory().limb_selection_and_dimming ==
        0x85);
  CHECK(VS::Battle::stringContext.strings[0] ==
        VS::Menu::Framework::SessionWorkspace().strings.data());
}

TEST_CASE("Terminal reload retains the actual allocations and text arguments",
          "[status-terminal][status-terminal-live]") {
  Fixture fixture;
  const auto* preview = VS::Actors::actorRecords[1];
  const auto* catalog = content::DataStore::Get()->Items();
  VS::Battle::stringContext.strings[0] =
      VS::Menu::Framework::SessionWorkspace().strings.data();
  fw::EndProgramState(fw::MenuProgram::kMenu4);
  CHECK(memory::LivePayloadCapacity(fixture.workspace).has_value());
  CHECK(VS::Actors::actorRecords[1] == preview);
  CHECK(memory::LivePayloadCapacity(preview).has_value());
  REQUIRE(fw::LiveItemTextReady());
  CHECK(content::DataStore::Get()->Items() == catalog);
  CHECK(VS::Battle::stringContext.strings[0] ==
        VS::Menu::Framework::SessionWorkspace().strings.data());
}
