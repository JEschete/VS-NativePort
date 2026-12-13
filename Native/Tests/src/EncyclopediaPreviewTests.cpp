#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponModel.hpp"
#include "Battle/TargetingState.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/EnemyPreviews.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Score/EncyclopediaPreview.hpp"
#include "Menu/Score/EncyclopediaPreviewLive.hpp"
#include "Menu/TextBox.hpp"
#include "TestSupport/ModelFixtures.hpp"

using VS::Content::disc::Locate;

namespace {
namespace score = VS::Menu::Score;
using VS::Content::ActorAssetOutcome;
using VS::Content::ActorAssetRequest;
using VS::Content::ActorAssetTicket;
using VS::Content::AssetAddress;

constexpr auto At(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<AssetAddress>(value);
}

// The fake host issues tickets from 1, in submission order.
constexpr auto Ticket(std::uint32_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<ActorAssetTicket>(value);
}

// Whether a preview holds no definitions, model buffer or ticket.
bool HoldsNothing(const score::EnemyPreviewState& state) {
  return state.model_buffer == AssetAddress::kNone && !state.native_assets &&
         state.tickets == score::EnemyPreviewState{}.tickets;
}

constexpr AssetAddress kEquippedBuffer = At(0x40000);
constexpr AssetAddress kCompanionBuffer = At(0x50000);

// An enemy with a blade, a shield, both sequences and a companion: the
// identity bytes of _zudData_t under their meanings.
std::shared_ptr<score::EnemyPreviewAssets> NativePreviewAssets() {
  auto archetype = std::make_shared<VS::Content::ActorArchetypeDefinition>();
  archetype->header = {.model_id = 13,
                       .blade_item_id = 17,
                       .weapon_category = 9,
                       .weapon_material = 4,
                       .shield = 27,
                       .shield_material = 5,
                       .movement_class = 6};
  archetype->body = std::make_shared<VS::Content::ShpModelDocument>();
  archetype->weapon = std::make_shared<VS::Content::WepModelDocument>();
  archetype->shield = std::make_shared<VS::Content::WepModelDocument>();
  archetype->battle_animation = std::make_shared<VS::Content::SeqFile>();
  archetype->common_animation = std::make_shared<VS::Content::SeqFile>();
  auto assets = std::make_shared<score::EnemyPreviewAssets>();
  assets->archetype = archetype;
  assets->companion = std::make_shared<VS::Content::ShpModelDocument>();
  assets->body_texture = std::make_shared<VS::Content::ShpModelDocument>();
  assets->companion_texture = std::make_shared<VS::Content::ShpModelDocument>();
  return assets;
}

struct FakeHost final : score::EnemyPreviewHost {
  std::uint8_t step = 0;
  score::EnemyPreviewFile file{.archetype = "archetype.preview-test",
                               .palette_flag = 3,
                               .native_assets = NativePreviewAssets()};
  std::optional<std::string> file_error;
  bool model_heap_full = false;
  // Submissions past this count are refused.
  std::size_t asset_capacity = 16;
  bool cancel_refused = false;
  std::vector<score::EnemyPreviewPart> bound_parts;
  std::vector<ActorAssetRequest> queued;
  std::map<ActorAssetTicket, ActorAssetOutcome> outcomes;
  std::uint32_t next_ticket = 1;
  std::vector<std::string> calls;
  std::vector<std::string> refusals;

  [[nodiscard]] std::uint8_t LoadStep() const override { return step; }
  void SetLoadStep(std::uint8_t value) override { step = value; }
  [[nodiscard]] std::expected<score::EnemyPreviewFile, std::string> File(
      int preview_code) const override {
    CHECK(preview_code >= 0);
    if (file_error) return std::unexpected(*file_error);
    return file;
  }
  [[nodiscard]] AssetAddress AllocateModelBuffer(
      score::EnemyPreviewLayout layout) override {
    const bool companion = layout == score::EnemyPreviewLayout::kCompanion;
    calls.push_back(companion ? "AllocateCompanionBuffer"
                              : "AllocateEquippedBuffer");
    if (model_heap_full) return AssetAddress::kNone;
    return companion ? kCompanionBuffer : kEquippedBuffer;
  }
  void FreeModelBuffer(AssetAddress /*buffer*/) override {
    calls.emplace_back("FreeModelBuffer");
  }
  [[nodiscard]] AssetAddress ModelPart(
      AssetAddress buffer, score::EnemyPreviewPart part) const override {
    return VS::Content::AdvanceAddress(
        buffer, 0x100 * static_cast<std::ptrdiff_t>(part));
  }
  [[nodiscard]] std::optional<ActorAssetTicket> SubmitAsset(
      const ActorAssetRequest& request) override {
    if (queued.size() >= asset_capacity) return std::nullopt;
    queued.push_back(request);
    const auto ticket = static_cast<ActorAssetTicket>(next_ticket++);
    outcomes[ticket] = ActorAssetOutcome::kPending;
    return ticket;
  }
  void UpdateAssetQueue() override { calls.emplace_back("UpdateAssetQueue"); }
  [[nodiscard]] ActorAssetOutcome AssetOutcome(
      ActorAssetTicket ticket) override {
    const auto found = outcomes.find(ticket);
    return found == outcomes.end() ? ActorAssetOutcome::kUnknown
                                   : found->second;
  }
  void ForgetAsset(ActorAssetTicket ticket) override {
    calls.push_back("Forget:" +
                    std::to_string(static_cast<std::uint32_t>(ticket)));
    outcomes.erase(ticket);
  }
  [[nodiscard]] bool CancelAssets() override {
    calls.emplace_back("CancelAssets");
    if (cancel_refused) return false;
    for (auto& [ticket, outcome] : outcomes) {
      if (outcome == ActorAssetOutcome::kPending) {
        outcome = ActorAssetOutcome::kCancelled;
      }
    }
    return true;
  }
  [[nodiscard]] bool ReleasePart(AssetAddress /*buffer*/,
                                 score::EnemyPreviewPart part) override {
    calls.push_back("ReleasePart:" + std::to_string(static_cast<int>(part)));
    return std::ranges::find(bound_parts, part) == bound_parts.end();
  }
  void ResetPreviewPose() override { calls.emplace_back("ResetPreviewPose"); }
  void SetWeaponDrawn(int slot, bool drawn) override {
    calls.push_back("WeaponDrawn:" + std::to_string(slot) + ":" +
                    std::to_string(static_cast<int>(drawn)));
  }
  void SetAnimation(int slot, std::uint8_t animation) override {
    calls.push_back("Animation:" + std::to_string(slot) + ":" +
                    std::to_string(animation));
  }
  void PlayAnimation(int slot, int animation, int blend_frames) override {
    calls.push_back("Play:" + std::to_string(slot) + ":" +
                    std::to_string(animation) + ":" +
                    std::to_string(blend_frames));
  }
  void InitializeAnimationPose(int slot) override {
    calls.push_back("InitializePose:" + std::to_string(slot));
  }
  void SetDisplayFlags(int slot, int flags) override {
    calls.push_back("Display:" + std::to_string(slot) + ":" +
                    std::to_string(flags));
  }
  void ClearCompanion(int slot) override {
    calls.push_back("ClearCompanion:" + std::to_string(slot));
  }
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }

  [[nodiscard]] bool Called(std::string_view call) const {
    return std::ranges::find(calls, call) != calls.end();
  }

  void LoadAll() {
    for (auto& [ticket, outcome] : outcomes) {
      outcome = ActorAssetOutcome::kLoaded;
    }
  }
};

AssetAddress Part(AssetAddress buffer, score::EnemyPreviewPart part) {
  return VS::Content::AdvanceAddress(buffer,
                                     0x100 * static_cast<std::ptrdiff_t>(part));
}

// The calls abandoning a load whose parts are queued: the parts are
// cancelled and forgotten, the records released and the buffer freed.
std::vector<std::string> AbandonCalls(std::size_t parts) {
  std::vector<std::string> calls{"CancelAssets"};
  for (std::size_t ticket = 1; ticket <= parts; ++ticket) {
    calls.push_back("Forget:" + std::to_string(ticket));
  }
  for (const char* part : {"ReleasePart:0", "ReleasePart:1", "ReleasePart:2",
                           "ReleasePart:3", "FreeModelBuffer"}) {
    calls.emplace_back(part);
  }
  return calls;
}

// A state whose definitions are resolved and whose model buffer is held.
score::EnemyPreviewState ResolvedState(FakeHost& host, int preview_code) {
  score::EnemyPreviewState state;
  CHECK(score::QueueEnemyModelRead(host, state, preview_code));
  host.calls.clear();
  return state;
}

// A state whose parts have all loaded and whose definitions are released.
score::EnemyPreviewState PosedState(FakeHost& host, int preview_code) {
  score::EnemyPreviewState state = ResolvedState(host, preview_code);
  CHECK(score::LoadEnemyModelParts(host, state) == 1);
  host.LoadAll();
  CHECK(score::LoadEnemyModelParts(host, state) == 1);
  CHECK(score::LoadEnemyModelParts(host, state) == 0);
  host.calls.clear();
  return state;
}

// A state on the shared parts step whose five parts are queued and pending.
score::EnemyPreviewState QueuedState(FakeHost& host, int preview_code) {
  host.step = 1;
  score::EnemyPreviewState state = ResolvedState(host, preview_code);
  CHECK(score::LoadEnemyPreview(host, state, preview_code) == 1);
  host.calls.clear();
  return state;
}

// A preview abandoned after its second part failed, whose queued parts the
// asset queue refuses to cancel.
score::EnemyPreviewState StuckState(FakeHost& host) {
  score::EnemyPreviewState state = QueuedState(host, 7);
  host.outcomes[Ticket(2)] = ActorAssetOutcome::kFailed;
  host.cancel_refused = true;
  CHECK(score::LoadEnemyPreview(host, state, 7) == score::kEnemyPreviewFailed);
  host.calls.clear();
  return state;
}
}  // namespace

TEST_CASE(
    "Enemy preview steps resolve the definitions and advance the shared step",
    "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state;
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(host.step == 1);
  CHECK(state.preview_code == 7);
  CHECK(state.native_assets == host.file.native_assets);
  CHECK(state.palette_flag == 3);
  CHECK(state.model_buffer == kEquippedBuffer);
  CHECK(host.queued.empty());
  CHECK(host.calls == std::vector<std::string>{"AllocateEquippedBuffer"});
}

TEST_CASE("Enemy preview queues its parts on the parts step",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state;
  host.step = 1;
  REQUIRE(score::QueueEnemyModelRead(host, state, 7));
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(host.queued.size() == 5);
  CHECK(host.step == 1);
  CHECK(state.tickets ==
        std::array{Ticket(1), Ticket(2), Ticket(3), Ticket(4), Ticket(5)});
}

TEST_CASE("Enemy preview keeps its definitions while its parts are loading",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = QueuedState(host, 7);
  host.outcomes[Ticket(1)] = ActorAssetOutcome::kLoaded;
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(state.native_assets == host.file.native_assets);
  CHECK(state.tickets[4] == Ticket(5));
  CHECK(host.calls == std::vector<std::string>{"UpdateAssetQueue"});
  CHECK(host.step == 1);
}

TEST_CASE("Enemy preview releases its definitions once its parts have loaded",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = QueuedState(host, 7);
  host.LoadAll();
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK_FALSE(state.native_assets);
  CHECK(host.calls == std::vector<std::string>{"UpdateAssetQueue", "Forget:1",
                                               "Forget:2", "Forget:3",
                                               "Forget:4", "Forget:5"});
  CHECK(state.tickets == score::EnemyPreviewState{}.tickets);
  CHECK(host.step == 1);
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(host.step == 2);
}

TEST_CASE("Enemy preview pose step draws the weapon and resets the step",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state;
  host.step = 2;
  CHECK(score::LoadEnemyPreview(host, state, 7) == 0);
  CHECK(host.step == 0);
  CHECK(host.calls == std::vector<std::string>{
                          "ResetPreviewPose", "WeaponDrawn:1:1", "Play:1:1:0"});
  const std::uint8_t other = GENERATE(3, 0x80, 0xFF);
  host.step = other;
  host.calls.clear();
  CHECK(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(host.step == other);
  CHECK(host.calls.empty());
}

TEST_CASE("Equipped enemy parts carry fields over in the original order",
          "[encyclopedia-preview]") {
  FakeHost host;
  const auto& assets = *host.file.native_assets;
  const auto& archetype = *assets.archetype;
  score::EnemyPreviewState state = ResolvedState(host, 7);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  REQUIRE(host.queued.size() == 5);
  // The parts name no memory and no bytes; their records bind into the model
  // buffer (EnemyPreviewRecordMemory).
  CHECK(host.queued[0] ==
        ActorAssetRequest{.kind = 2,
                          .target_slot = 1,
                          .model_id = 13,
                          .native_model = archetype.body,
                          .native_texture = assets.body_texture,
                          .sub_kind = 0xFF,
                          .material = 6,
                          .variant = 1});
  CHECK(host.queued[1] == ActorAssetRequest{.kind = 4,
                                            .target_slot = 2,
                                            .model_id = 17,
                                            .native_weapon = archetype.weapon,
                                            .sub_kind = 1,
                                            .texture_slot = 0xF0,
                                            .material = 4,
                                            .variant = 1});
  CHECK(host.queued[2] == ActorAssetRequest{.kind = 4,
                                            .target_slot = 3,
                                            .model_id = 27,
                                            .native_weapon = archetype.shield,
                                            .sub_kind = 1,
                                            .texture_slot = 0xF1,
                                            .material = 5,
                                            .variant = 1});
  CHECK(host.queued[3] ==
        ActorAssetRequest{.kind = 8,
                          .target_slot = 1,
                          .model_id = 9,
                          .native_sequence = archetype.battle_animation,
                          .sub_kind = 0,
                          .texture_slot = 0xF1,
                          .material = 5,
                          .variant = 1});
  CHECK(host.queued[4].model_id == 0);
  CHECK(host.queued[4].native_sequence == archetype.common_animation);
  CHECK(host.calls.empty());
}

TEST_CASE("Companion enemies queue the companion record instead of weapons",
          "[encyclopedia-preview]") {
  FakeHost host;
  const auto& assets = *host.file.native_assets;
  score::EnemyPreviewState state = ResolvedState(host, 31);
  CHECK(state.variant == 1);
  CHECK(state.model_buffer == kCompanionBuffer);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  REQUIRE(host.queued.size() == 4);
  CHECK(host.queued[1] ==
        ActorAssetRequest{.kind = 1,
                          .target_slot = 16,
                          .model_id = 27,
                          .native_model = assets.companion,
                          .native_texture = assets.companion_texture,
                          .sub_kind = 1,
                          .texture_slot = 0xFC,
                          .material = 6,
                          .variant = 0});
}

TEST_CASE("Companion enemies queue no weapon parts after the companion",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = ResolvedState(host, 31);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  REQUIRE(host.queued.size() == 4);
  CHECK(host.queued[2].destination == AssetAddress::kNone);
  CHECK(host.queued[2].variant == 0);
  CHECK_FALSE(host.queued[2].native_model);
  CHECK_FALSE(host.queued[2].native_texture);
  CHECK_FALSE(host.queued[2].native_weapon);
  CHECK(host.queued[3].texture_slot == 0xFC);
}

TEST_CASE("Preview records bind into the model buffer by part",
          "[encyclopedia-preview]") {
  using Table = VS::Content::ActorRecordTable;
  using PreviewPart = score::EnemyPreviewPart;
  FakeHost host;
  const score::EnemyPreviewState equipped = ResolvedState(host, 7);
  CHECK(score::EnemyPreviewRecordMemory(host, equipped, Table::kActor, 1) ==
        Part(kEquippedBuffer, PreviewPart::kEnemy));
  CHECK(score::EnemyPreviewRecordMemory(host, equipped, Table::kWeapon, 2) ==
        Part(kEquippedBuffer, PreviewPart::kWeapon));
  CHECK(score::EnemyPreviewRecordMemory(host, equipped, Table::kWeapon, 3) ==
        Part(kEquippedBuffer, PreviewPart::kShield));
  // Records that are not the layout's parts bind nothing.
  CHECK(score::EnemyPreviewRecordMemory(host, equipped, Table::kActor, 16) ==
        AssetAddress::kNone);
  CHECK(score::EnemyPreviewRecordMemory(host, equipped, Table::kWeapon, 4) ==
        AssetAddress::kNone);
  score::EnemyPreviewState companion;
  REQUIRE(score::QueueEnemyModelRead(host, companion, 31));
  CHECK(score::EnemyPreviewRecordMemory(host, companion, Table::kActor, 16) ==
        Part(kCompanionBuffer, PreviewPart::kCompanion));
  CHECK(score::EnemyPreviewRecordMemory(host, companion, Table::kWeapon, 2) ==
        AssetAddress::kNone);
  CHECK(score::EnemyPreviewRecordMemory(host, {}, Table::kActor, 1) ==
        AssetAddress::kNone);
}

TEST_CASE("Companion variants follow the table and its first entry quirk",
          "[encyclopedia-preview]") {
  CHECK(score::CompanionVariant(30) == 0);
  CHECK(score::CompanionVariant(31) == 1);
  CHECK(score::CompanionVariant(33) == 3);
  CHECK(score::CompanionVariant(173) == 5);
  CHECK(score::CompanionVariant(0) == 0);
  CHECK(score::CompanionVariant(29) == 0);
  CHECK(score::CompanionVariant(30 + 256) == 0);
  CHECK(score::CompanionVariant(-1) == 0);
  FakeHost host;
  score::EnemyPreviewState state = ResolvedState(host, 30);
  CHECK(state.model_buffer == kEquippedBuffer);
}

TEST_CASE("Enemy preview loads refuse ids past the file table",
          "[encyclopedia-preview]") {
  const int preview_code = GENERATE(-1, 256, 0x10000);
  FakeHost host;
  score::EnemyPreviewState state;
  CHECK_FALSE(score::QueueEnemyModelRead(host, state, preview_code));
  CHECK(state == score::EnemyPreviewState{});
  CHECK(host.calls.empty());
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Enemy preview loads refuse while an earlier preview holds blocks",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state;
  REQUIRE(score::QueueEnemyModelRead(host, state, 7));
  const score::EnemyPreviewState held = state;
  host.calls.clear();
  CHECK_FALSE(score::QueueEnemyModelRead(host, state, 8));
  CHECK(state == held);
  CHECK(host.calls.empty());
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Enemy preview loads refuse an entry without native definitions",
          "[encyclopedia-preview][native-encyclopedia]") {
  FakeHost host;
  host.file.native_assets.reset();
  score::EnemyPreviewState state;
  CHECK(score::LoadEnemyPreview(host, state, 7) == score::kEnemyPreviewFailed);
  CHECK(state == score::EnemyPreviewState{});
  CHECK(host.step == 0);
  CHECK(host.calls.empty());
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Enemy preview loads refuse an exhausted heap",
          "[encyclopedia-preview]") {
  FakeHost host;
  host.model_heap_full = true;
  score::EnemyPreviewState state;
  CHECK_FALSE(score::QueueEnemyModelRead(host, state, 7));
  CHECK(state == score::EnemyPreviewState{});
  CHECK(host.calls == std::vector<std::string>{"AllocateEquippedBuffer"});
  CHECK(host.refusals.size() == 1);
  CHECK(score::LoadEnemyModelParts(host, state) == 0);
}

TEST_CASE("Enemy preview abandons a load without its model buffer",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = ResolvedState(host, 7);
  state.model_buffer = AssetAddress::kNone;
  CHECK(score::LoadEnemyModelParts(host, state) == score::kEnemyPreviewFailed);
  CHECK(host.queued.empty());
  CHECK(host.refusals.size() == 1);
  CHECK(HoldsNothing(state));
  CHECK(host.calls.empty());
}

TEST_CASE("A part the asset queue refuses abandons the parts before it",
          "[encyclopedia-preview]") {
  FakeHost host;
  host.asset_capacity = 2;
  score::EnemyPreviewState state = ResolvedState(host, 7);
  CHECK(score::LoadEnemyModelParts(host, state) == score::kEnemyPreviewFailed);
  CHECK(host.queued.size() == 2);
  CHECK(host.calls == AbandonCalls(2));
  CHECK(host.outcomes.empty());
  CHECK(host.refusals.size() == 1);
  CHECK(HoldsNothing(state));
}

TEST_CASE("A failed, cancelled or lost part abandons the preview",
          "[encyclopedia-preview]") {
  const ActorAssetOutcome outcome =
      GENERATE(ActorAssetOutcome::kFailed, ActorAssetOutcome::kCancelled,
               ActorAssetOutcome::kUnknown);
  FakeHost host;
  score::EnemyPreviewState state = QueuedState(host, 7);
  host.outcomes[Ticket(1)] = ActorAssetOutcome::kLoaded;
  if (outcome == ActorAssetOutcome::kUnknown) {
    host.outcomes.erase(Ticket(3));
  } else {
    host.outcomes[Ticket(3)] = outcome;
  }
  CHECK(score::LoadEnemyPreview(host, state, 7) == score::kEnemyPreviewFailed);
  CHECK(host.step == 0);
  std::vector<std::string> expected = AbandonCalls(5);
  expected.insert(expected.begin(), "UpdateAssetQueue");
  CHECK(host.calls == expected);
  CHECK(host.outcomes.empty());
  CHECK(HoldsNothing(state));
  // The abandoned load leaves nothing in the way of the next one.
  CHECK(score::LoadEnemyPreview(host, state, 8) == 1);
  CHECK(host.step == 1);
  CHECK(state.preview_code == 8);
}

TEST_CASE("An abandoned preview keeps its buffer while its parts stay queued",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = QueuedState(host, 7);
  host.outcomes[Ticket(2)] = ActorAssetOutcome::kFailed;
  host.cancel_refused = true;
  CHECK(score::LoadEnemyPreview(host, state, 7) == score::kEnemyPreviewFailed);
  CHECK(host.calls ==
        std::vector<std::string>{"UpdateAssetQueue", "CancelAssets"});
  CHECK(state.native_assets == host.file.native_assets);
  CHECK(state.model_buffer == kEquippedBuffer);
  CHECK(state.tickets[0] == Ticket(1));
}

TEST_CASE("A new load retries a refused cancellation and is refused with it",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = StuckState(host);
  const score::EnemyPreviewState stuck = state;
  CHECK(score::LoadEnemyPreview(host, state, 8) == score::kEnemyPreviewFailed);
  CHECK(std::ranges::count(host.calls, "CancelAssets") == 1);
  CHECK(host.step == 0);
  CHECK(state == stuck);
}

TEST_CASE("A new load abandons the old parts once they can be cancelled",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = StuckState(host);
  REQUIRE(score::LoadEnemyPreview(host, state, 8) ==
          score::kEnemyPreviewFailed);
  host.cancel_refused = false;
  host.calls.clear();
  CHECK(score::LoadEnemyPreview(host, state, 8) == 1);
  std::vector<std::string> expected = AbandonCalls(5);
  expected.emplace_back("AllocateEquippedBuffer");
  CHECK(host.calls == expected);
  CHECK(host.outcomes.empty());
  CHECK(host.step == 1);
  CHECK(state.preview_code == 8);
  CHECK(state.tickets == score::EnemyPreviewState{}.tickets);
}

TEST_CASE("Freeing the preview releases its own records and the buffer once",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = PosedState(host, 7);
  score::FreeEnemyPreview(host, state);
  CHECK(host.calls == std::vector<std::string>{"ReleasePart:0", "ReleasePart:1",
                                               "ReleasePart:2", "ReleasePart:3",
                                               "FreeModelBuffer"});
  CHECK(state.model_buffer == AssetAddress::kNone);
  host.calls.clear();
  score::FreeEnemyModelBuffer(host, state);
  score::FreeEnemyPreview(host, state);
  CHECK(host.calls.empty());
  CHECK(host.refusals.empty());
}

TEST_CASE("Freeing the preview keeps a buffer a record stays bound in",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = PosedState(host, 7);
  host.bound_parts = {score::EnemyPreviewPart::kWeapon};
  score::FreeEnemyPreview(host, state);
  CHECK(host.calls == std::vector<std::string>{"ReleasePart:0", "ReleasePart:1",
                                               "ReleasePart:2",
                                               "ReleasePart:3"});
  CHECK(state.model_buffer == kEquippedBuffer);
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Freeing a loading preview cancels its parts before its buffer",
          "[encyclopedia-preview]") {
  FakeHost host;
  host.step = 1;
  score::EnemyPreviewState state = ResolvedState(host, 7);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  host.calls.clear();
  score::FreeEnemyPreview(host, state);
  CHECK(host.calls == AbandonCalls(5));
  CHECK(host.outcomes.empty());
  CHECK(host.step == 0);
  CHECK(HoldsNothing(state));
}

TEST_CASE("Freeing the preview keeps the buffer a queued part still uses",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = ResolvedState(host, 7);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  host.cancel_refused = true;
  host.calls.clear();
  host.refusals.clear();
  const score::EnemyPreviewState held = state;
  score::FreeEnemyPreview(host, state);
  CHECK(state == held);
  CHECK(host.refusals.size() == 1);
  CHECK(host.calls == std::vector<std::string>{"CancelAssets"});
}

TEST_CASE("Switching enemies loads the next enemy after the release",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::EnemyPreviewState state = PosedState(host, 31);
  score::FreeEnemyPreview(host, state);
  host.calls.clear();
  REQUIRE(score::QueueEnemyModelRead(host, state, 7));
  CHECK(host.refusals.empty());
  CHECK(state.preview_code == 7);
  CHECK(state.variant == 0);
  CHECK(state.native_assets == host.file.native_assets);
  CHECK(state.model_buffer == kEquippedBuffer);
}

TEST_CASE("Ashley preview pose sets the encyclopedia animation",
          "[encyclopedia-preview]") {
  FakeHost host;
  score::InitializeAshleyPreviewPose(host);
  CHECK(host.calls ==
        std::vector<std::string>{"Animation:1:33", "WeaponDrawn:1:0",
                                 "InitializePose:1", "Display:1:3",
                                 "ClearCompanion:1"});
}

TEST_CASE("Native preview companions retain their own body and texture",
          "[encyclopedia-preview][native-encyclopedia]") {
  FakeHost host;
  const auto assets = NativePreviewAssets();
  host.file.native_assets = assets;
  auto state = ResolvedState(host, 31);
  REQUIRE(score::LoadEnemyModelParts(host, state) == 1);
  REQUIRE(host.queued.size() == 4);
  const auto& companion = host.queued[1];
  CHECK(companion.native_model == assets->companion);
  CHECK(companion.native_texture == assets->companion_texture);
  CHECK(companion.model_id == 27);
  CHECK(companion.variant == 0);
  CHECK(host.queued[2].native_sequence == assets->archetype->battle_animation);
  CHECK(host.queued[3].native_sequence == assets->archetype->common_animation);
}

TEST_CASE("Native preview submission failure retains uncancellable resources",
          "[encyclopedia-preview][native-encyclopedia]") {
  FakeHost host;
  host.asset_capacity = 2;
  host.cancel_refused = true;
  auto state = ResolvedState(host, 7);
  REQUIRE(score::LoadEnemyModelParts(host, state) ==
          score::kEnemyPreviewFailed);
  CHECK(state.native_assets);
  CHECK(state.model_buffer == kEquippedBuffer);
  CHECK(host.queued.size() == 2);
  host.cancel_refused = false;
  score::FreeEnemyPreview(host, state);
  CHECK(HoldsNothing(state));
  CHECK(host.outcomes.empty());
  host.queued.clear();
  CHECK(score::QueueEnemyModelRead(host, state, 8));
}

TEST_CASE("Native preview sources refuse incomplete parts without publishing",
          "[encyclopedia-preview][native-encyclopedia]") {
  const int missing = GENERATE(0, 1, 2, 3);
  FakeHost host;
  auto assets = NativePreviewAssets();
  if (missing == 3) {
    assets->companion.reset();
  } else {
    auto archetype = std::make_shared<VS::Content::ActorArchetypeDefinition>(
        *assets->archetype);
    if (missing == 0) archetype->body.reset();
    if (missing == 1) archetype->weapon.reset();
    if (missing == 2) archetype->shield.reset();
    assets->archetype = archetype;
  }
  host.file.native_assets = assets;
  auto state = ResolvedState(host, missing == 3 ? 31 : 7);
  CHECK(score::LoadEnemyModelParts(host, state) == score::kEnemyPreviewFailed);
  CHECK(host.queued.empty());
  CHECK(HoldsNothing(state));
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Native preview resolution errors do not fall back and permit retry",
          "[encyclopedia-preview][native-encyclopedia]") {
  FakeHost host;
  host.file_error = "missing native preview body";
  score::EnemyPreviewState state;
  CHECK(score::LoadEnemyPreview(host, state, 7) == score::kEnemyPreviewFailed);
  CHECK(HoldsNothing(state));
  CHECK(host.calls.empty());
  CHECK(host.refusals == std::vector<std::string>{*host.file_error});
  host.file_error.reset();
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(state.native_assets == host.file.native_assets);
  CHECK(host.calls == std::vector<std::string>{"AllocateEquippedBuffer"});
  score::FreeEnemyPreview(host, state);
}

TEST_CASE(
    "Native preview cancellation before submission frees its model buffer",
    "[encyclopedia-preview][native-encyclopedia]") {
  FakeHost host;
  score::EnemyPreviewState state;
  REQUIRE(score::LoadEnemyPreview(host, state, 7) == 1);
  CHECK(host.calls == std::vector<std::string>{"AllocateEquippedBuffer"});
  score::FreeEnemyPreview(host, state);
  CHECK(HoldsNothing(state));
  CHECK(host.step == 0);
  CHECK(host.queued.empty());
}

namespace {
// Saves the asset queue, load step and preview state, swaps in a fresh game
// heap and opens the extracted data, whose converted archetypes the live
// preview resolves.
struct LivePreviewFixture {
  std::vector<std::byte> arena = std::vector<std::byte>(0x400000);
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Content::DataStore::ScopedOverride store;
  decltype(VS::Content::legacyActorAssetRequests) saved_requests =
      VS::Content::legacyActorAssetRequests;
  std::uint8_t saved_step = VS::Content::objectDataLoadStep;
  score::EnemyPreviewState saved_state = score::LiveEnemyPreviewState();

  LivePreviewFixture() {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    INFO(VS::test_support::ErrorOf(opened));
    REQUIRE(opened.has_value());
    VS::Content::legacyActorAssetRequests.fill({});
    VS::Content::objectDataLoadStep = 0;
    score::LiveEnemyPreviewState() = {};
  }
  ~LivePreviewFixture() {
    // Completion entries outlive the queue; a test's pending tickets would
    // fill the table for the tests after it.
    VS::Content::ClearLiveActorAssetQueue();
    for (const ActorAssetTicket ticket :
         score::LiveEnemyPreviewState().tickets) {
      VS::Content::ForgetLiveActorAsset(ticket);
    }
    VS::Content::legacyActorAssetRequests = saved_requests;
    VS::Content::objectDataLoadStep = saved_step;
    score::LiveEnemyPreviewState() = saved_state;
  }
  LivePreviewFixture(const LivePreviewFixture&) = delete;
  LivePreviewFixture& operator=(const LivePreviewFixture&) = delete;
  LivePreviewFixture(LivePreviewFixture&&) = delete;
  LivePreviewFixture& operator=(LivePreviewFixture&&) = delete;
};

template <typename T = std::byte>
T* Pointer(AssetAddress address) {
  return reinterpret_cast<T*>(static_cast<std::uintptr_t>(address));
}

// Where the live preview's owned request binds `slot` of `table`.
const std::uint8_t* RecordMemory(VS::Content::ActorRecordTable table,
                                 int slot) {
  return Pointer<std::uint8_t>(score::LiveEnemyPreviewRecordMemory(
      VS::Content::kEnemyPreviewActorAssetOwner, table, slot));
}

// Resolves preview `preview_code`'s definitions and queues its parts on the
// parts step.
score::EnemyPreviewState QueuePreviewParts(int preview_code) {
  REQUIRE(score::QueueLiveEnemyModelRead(preview_code));
  VS::Content::objectDataLoadStep = 1;
  REQUIRE(score::LoadLiveEnemyModelParts() == 1);
  return score::LiveEnemyPreviewState();
}

// Resolves preview `preview_code`'s definitions without queueing its parts.
score::EnemyPreviewState ResolvePreview(int preview_code) {
  REQUIRE(score::QueueLiveEnemyModelRead(preview_code));
  VS::Content::objectDataLoadStep = 1;
  return score::LiveEnemyPreviewState();
}

std::size_t QueuedTickets(const score::EnemyPreviewState& state) {
  return static_cast<std::size_t>(
      std::ranges::count_if(state.tickets, [](ActorAssetTicket ticket) {
        return ticket != ActorAssetTicket::kNone;
      }));
}

void CheckColdPreviewRelease(const score::EnemyPreviewState& before) {
  CHECK(score::LiveEnemyPreviewState() == score::EnemyPreviewState{});
  CHECK_FALSE(
      VS::Core::Memory::LivePayloadCapacity(Pointer(before.model_buffer))
          .has_value());
  CHECK(VS::Content::objectDataLoadStep == 0);
}

// Whether the live asset queue has forgotten every one of the tickets.
bool LiveTicketsForgotten(
    const std::array<ActorAssetTicket, score::kEnemyPreviewParts>& tickets) {
  return std::ranges::all_of(tickets, [](ActorAssetTicket ticket) {
    return VS::Content::LiveActorAssetCompletion(ticket).outcome ==
           ActorAssetOutcome::kUnknown;
  });
}

void CheckEmptyPreviewQueue() {
  CHECK(std::ranges::all_of(
      VS::Content::legacyActorAssetRequests,
      [](const auto& item) { return item.asset_kind == 0; }));
  CHECK(VS::Content::modelParseResetFlag == 0);
}

struct PreviewLifecycleFixture : LivePreviewFixture {
  game_clear_live_tests::SavedModuleData saved_module;
  game_clear_live_tests::SavedRuntime saved_runtime;
  game_clear_live_tests::SavedGlobals<
      VS::Actors::actorRecords, VS::Actors::weaponModels,
      VS::Content::legacyModelLoadPhase, VS::Content::modelParseResetFlag,
      VS::Content::modelParseBoundRecord>
      saved_loader;

  PreviewLifecycleFixture() {
    std::ranges::fill(VS::Actors::actorRecords, nullptr);
    std::ranges::fill(VS::Actors::weaponModels, nullptr);
    VS::Content::legacyModelLoadPhase = 0;
    VS::Content::modelParseResetFlag = 0;
    VS::Content::modelParseBoundRecord = false;
  }
  ~PreviewLifecycleFixture() {
    CHECK(score::CleanupLiveEnemyPreviewOwnedState());
  }
  PreviewLifecycleFixture(const PreviewLifecycleFixture&) = delete;
  PreviewLifecycleFixture& operator=(const PreviewLifecycleFixture&) = delete;
  PreviewLifecycleFixture(PreviewLifecycleFixture&&) = delete;
  PreviewLifecycleFixture& operator=(PreviewLifecycleFixture&&) = delete;
};

// Updates the preview until every part has loaded and its tickets and
// definitions are released.
void FinishPreviewParts() {
  const score::EnemyPreviewState& state = score::LiveEnemyPreviewState();
  for (int step = 0; step < 32 && state.native_assets; ++step) {
    REQUIRE(score::LoadLiveEnemyModelParts() == 1);
  }
  REQUIRE(VS::Content::FindLiveFreeActorAssetRequest() == 0);
  CHECK_FALSE(state.native_assets);
  CHECK(state.tickets == score::EnemyPreviewState{}.tickets);
}

std::span<std::byte> BindForeignPreviewActor() {
  auto* record =
      static_cast<std::byte*>(VS::Core::Memory::AllocateLiveFromLowEnd(
          sizeof(VS::Actors::ActorRecord)));
  REQUIRE(record != nullptr);
  ActorAssetRequest request;
  request.kind =
      static_cast<std::uint8_t>(VS::Content::ActorAssetKind::kActorModelParse);
  request.target_slot = 1;
  request.model_id = VS::Content::kModellessActorId;
  request.destination = At(reinterpret_cast<std::uintptr_t>(record));
  REQUIRE(VS::Content::QueueLiveActorAsset(request) == 0);
  REQUIRE(VS::Content::UpdateLiveActorAssetQueue() == 1);
  REQUIRE(static_cast<void*>(VS::Actors::actorRecords[1]) == record);
  return {record, sizeof(VS::Actors::ActorRecord)};
}

void FillForeignPreviewQueue(std::span<std::byte> record) {
  ActorAssetRequest request;
  request.kind =
      static_cast<std::uint8_t>(VS::Content::ActorAssetKind::kActorModelParse);
  request.target_slot = 1;
  request.model_id = VS::Content::kModellessActorId;
  request.destination = At(reinterpret_cast<std::uintptr_t>(record.data()));
  const int first = VS::Content::FindLiveFreeActorAssetRequest();
  for (int slot = first; slot < VS::Content::kActorAssetRequestCount; ++slot) {
    request.variant = static_cast<std::uint8_t>(slot);
    REQUIRE(VS::Content::QueueLiveActorAsset(request) == slot);
  }
}
}  // namespace

TEST_CASE("Live enemy preview queues parts that name neither memory nor bytes",
          "[encyclopedia-preview][encyclopedia-preview-live]") {
  const bool companion = GENERATE(true, false);
  LivePreviewFixture fixture;
  const auto state = QueuePreviewParts(companion ? 31 : 7);
  const auto queued = QueuedTickets(state);
  REQUIRE(queued >= 1);
  CHECK(VS::Content::FindLiveFreeActorAssetRequest() ==
        static_cast<int>(queued));
  // #48, #200.
  CHECK(std::ranges::all_of(
      std::span(VS::Content::legacyActorAssetRequests).first(queued),
      [](const auto& request) {
        return request.destination == nullptr && request.data_address == 0;
      }));
}

TEST_CASE("Live enemy preview binds parts at native record strides",
          "[encyclopedia-preview][encyclopedia-preview-live]") {
  using Table = VS::Content::ActorRecordTable;
  const bool companion = GENERATE(true, false);
  LivePreviewFixture fixture;
  const auto state = QueuePreviewParts(companion ? 31 : 7);
  const auto* buffer = Pointer<std::uint8_t>(state.model_buffer);
  const auto* attachment = buffer + sizeof(VS::Actors::ActorRecord);
  CHECK(RecordMemory(Table::kActor, 1) == buffer);
  // Another owner's records do not bind into the preview's buffer.
  CHECK(score::LiveEnemyPreviewRecordMemory({.value = 0x101}, Table::kActor,
                                            1) == AssetAddress::kNone);
  if (companion) {
    CHECK(RecordMemory(Table::kActor, 16) == attachment);
    CHECK(RecordMemory(Table::kWeapon, 2) == nullptr);
  } else {
    CHECK(RecordMemory(Table::kActor, 16) == nullptr);
    CHECK(RecordMemory(Table::kWeapon, 2) == attachment);
    CHECK(RecordMemory(Table::kWeapon, 3) ==
          attachment + sizeof(VS::Actors::WeaponModel));
  }
}

TEST_CASE("Live enemy preview abandons parts a queue reset drops",
          "[encyclopedia-preview][encyclopedia-preview-live]") {
  LivePreviewFixture fixture;
  const score::EnemyPreviewState before = QueuePreviewParts(7);
  score::EnemyPreviewState& state = score::LiveEnemyPreviewState();
  REQUIRE(state.tickets[0] != ActorAssetTicket::kNone);
  // The battle start-up's reset drops every queued request; the preview
  // must not wait on, or free its buffer under, parts that never complete.
  VS::Content::ClearLiveActorAssetQueue();
  const std::uint64_t refusals = score::LiveEnemyPreviewRefusals();
  CHECK(score::LoadLiveEnemyModelParts() == score::kEnemyPreviewFailed);
  CHECK(score::LiveEnemyPreviewRefusals() > refusals);
  CHECK(HoldsNothing(state));
  CHECK_FALSE(
      VS::Core::Memory::LivePayloadCapacity(Pointer(before.model_buffer))
          .has_value());
  CHECK(LiveTicketsForgotten(before.tickets));
  CHECK(score::LoadLiveEnemyModelParts() == 0);
}

TEST_CASE("Live enemy preview refuses ids past the file table",
          "[encyclopedia-preview][encyclopedia-preview-live]") {
  LivePreviewFixture fixture;
  const std::uint64_t before = score::LiveEnemyPreviewRefusals();
  CHECK_FALSE(score::QueueLiveEnemyModelRead(256));
  CHECK(score::LiveEnemyPreviewRefusals() == before + 1);
  CHECK(score::LiveEnemyPreviewState() == score::EnemyPreviewState{});
  CHECK(VS::Content::FindLiveFreeActorAssetRequest() == 0);
}

// #200: the preview loads the archetype its code names in the preview table,
// by semantic id; no disc location is consulted.
TEST_CASE("Live enemy previews load each code's archetype by its id",
          "[encyclopedia-preview][encyclopedia-preview-live][extract]") {
  LivePreviewFixture fixture;
  for (int code = 0; code < score::kEnemyPreviewFiles; ++code) {
    const auto id = VS::Content::EnemyPreviewArchetype(code);
    INFO(code << ' ' << id);
    REQUIRE(score::QueueLiveEnemyModelRead(code));
    const auto& assets = score::LiveEnemyPreviewState().native_assets;
    REQUIRE(assets);
    REQUIRE(assets->archetype);
    CHECK(assets->archetype->id == id);
    CHECK(assets->archetype->body);
    REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  }
  CHECK(VS::Content::EnemyPreviewArchetype(5) ==
        VS::Content::kEnemyPreviewArchetypes.front().archetype);
}

TEST_CASE("Actual cold session drains the pending enemy preview owner",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  const game_clear_live_tests::SavedModuleData saved_module;
  const game_clear_live_tests::SavedGlobals<
      VS::Menu::textBoxSelector, VS::Battle::stringContext,
      VS::Event::isTextBoxAwaitingClose, VS::Menu::sceneNotificationBuffer,
      VS::Menu::sceneNotificationTimer, VS::Menu::sceneNotificationTimed>
      saved_ui;
  LivePreviewFixture fixture;
  const auto before = QueuePreviewParts(7);
  void* const foreign = VS::Core::Memory::AllocateLiveFromLowEnd(64);
  REQUIRE(foreign != nullptr);
  const auto entry = +[] { return 0; };
  CHECK(VS::Boot::RunLiveSessionLoop(entry, entry) == 0);
  CheckColdPreviewRelease(before);
  CHECK(LiveTicketsForgotten(before.tickets));
  CHECK(VS::Core::Memory::LivePayloadCapacity(foreign).has_value());
  VS::Core::Memory::FreeLiveFromLowEnd(foreign);
}

TEST_CASE("Only completed MENU9 abandons a resolved or queued preview",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  const bool queued = GENERATE(false, true);
  PreviewLifecycleFixture fixture;
  const auto before = queued ? QueuePreviewParts(7) : ResolvePreview(7);
  {
    menu_overlay_tests::Load other(
        3, {Locate("MENU/MENU2.PRG").lba, Locate("MENU/MENU2.PRG").size});
    REQUIRE(other.Complete() == 1);
    CHECK(score::LiveEnemyPreviewState() == before);
  }
  {
    menu_overlay_tests::Load menu(
        10, {Locate("MENU/MENU9.PRG").lba, Locate("MENU/MENU9.PRG").size});
    REQUIRE(menu.Poll() == 0);
    CHECK(score::LiveEnemyPreviewState() == before);
    REQUIRE(menu.Complete() == 1);
  }
  CheckColdPreviewRelease(before);
}

TEST_CASE("Actual heap replacement cancels queued preview parts",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  PreviewLifecycleFixture fixture;
  const auto before = QueuePreviewParts(31);
  const auto refusals = VS::Core::Memory::RefusedLiveHeapRequestCount();
  VS::Boot::ResetLiveSessionHeap();
  CheckColdPreviewRelease(before);
  CheckEmptyPreviewQueue();
  CHECK(VS::Core::Memory::GameHeap().Empty());
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refusals);
}

TEST_CASE("Preview cleanup releases partial and completed native model parts",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  const bool complete = GENERATE(false, true);
  // 31 queues the companion's body in place of the weapons.
  const int preview_code = GENERATE(7, 31);
  PreviewLifecycleFixture fixture;
  const auto before = QueuePreviewParts(preview_code);
  const auto refused = VS::Content::LiveActorAssetRefusals();
  static_cast<void>(VS::Content::UpdateLiveActorAssetQueue());
  CHECK(VS::Actors::actorRecords[1] != nullptr);
  if (complete) FinishPreviewParts();
  REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  CheckColdPreviewRelease(before);
  CheckEmptyPreviewQueue();
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(VS::Actors::actorRecords[16] == nullptr);
  CHECK(VS::Actors::weaponModels[2] == nullptr);
  CHECK(VS::Actors::weaponModels[3] == nullptr);
  CHECK(LiveTicketsForgotten(before.tickets));
  CHECK(VS::Content::LiveActorAssetRefusals() == refused);
}

TEST_CASE("Preview cleanup without a preview leaves the shared step",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  PreviewLifecycleFixture fixture;
  VS::Content::objectDataLoadStep = 7;
  REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  CHECK(VS::Content::objectDataLoadStep == 7);
  VS::Content::objectDataLoadStep = 0;
}

TEST_CASE("Preview cleanup refuses an invalid allocation before losing owners",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  PreviewLifecycleFixture fixture;
  const auto before = ResolvePreview(7);
  auto& state = score::LiveEnemyPreviewState();
  const auto refused = score::LiveEnemyPreviewRefusals();
  state.model_buffer = At(4);
  CHECK_FALSE(score::CleanupLiveEnemyPreviewOwnedState());
  CHECK(score::LiveEnemyPreviewRefusals() == refused + 1);
  CHECK(VS::Core::Memory::LivePayloadCapacity(Pointer(before.model_buffer))
            .has_value());
  state = before;
  REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  CheckColdPreviewRelease(before);
}

TEST_CASE("Preview cleanup preserves foreign actors queue order and tail",
          "[encyclopedia-preview][gazette-preview-lifecycle]") {
  PreviewLifecycleFixture fixture;
  const auto foreign = BindForeignPreviewActor();
  const auto before = QueuePreviewParts(7);
  const int first_foreign = VS::Content::FindLiveFreeActorAssetRequest();
  FillForeignPreviewQueue(foreign);
  const auto tail = VS::Content::legacyActorAssetRequests[15];
  REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  CheckColdPreviewRelease(before);
  CHECK(static_cast<void*>(VS::Actors::actorRecords[1]) == foreign.data());
  CHECK(VS::Core::Memory::LivePayloadCapacity(foreign.data()).has_value());
  CHECK(VS::Content::legacyActorAssetRequests[0].variant == first_foreign);
  CHECK(VS::Content::legacyActorAssetRequests[15].variant == tail.variant);
  CHECK(VS::Content::legacyActorAssetRequests[15].destination ==
        tail.destination);
  VS::Content::ClearLiveActorAssetQueue();
  CHECK(VS::Content::ReleaseLiveActorModel(1) == 0);
  VS::Core::Memory::FreeLiveFromLowEnd(foreign.data());
}
