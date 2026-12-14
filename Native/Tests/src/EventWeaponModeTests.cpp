#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponModel.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hud.hpp"
#include "Content/ActorAssetResources.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/ModuleData.hpp"
#include "Content/SeqFile.hpp"
#include "Event/Actors.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Event/WeaponModeOpcode.hpp"
#include "Legacy/Psx.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/ScriptCommands.hpp"
#include "TestSupport/ScriptOpcodes.hpp"
#include "TestSupport/ScriptSources.hpp"

namespace {

constexpr std::uint8_t kWeaponModeOpcode = 0x72;

auto RecordBytes(const VS::Actors::ActorRecord& record) {
  std::array<std::byte, sizeof(record)> bytes{};
  std::memcpy(bytes.data(), &record, bytes.size());
  return bytes;
}

struct WeaponModeFixture {
  VS::Actors::ActorRecord* saved_record = VS::Actors::actorRecords[0];
  VS::Battle::Actor* saved_actor = VS::Battle::actors[0];
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  std::array<VS::Actors::WeaponModel*, 2> saved_weapons{
      VS::Actors::weaponModels[0], VS::Actors::weaponModels[1]};
  decltype(std::to_array(VS::Event::weaponDrawStates)) saved_modes =
      std::to_array(VS::Event::weaponDrawStates);
  std::uint8_t& pending = VS::Event::weaponTransitionPending;
  std::uint8_t saved_pending = pending;
  VS::Event::CutsceneSkip saved_skip = VS::Event::LiveScriptExecution().skip;
  std::uint8_t saved_phase = VS::Event::playbackPhase;
  std::uint8_t saved_gate = VS::State::LiveScriptFlag(0xAC);
  char saved_sequence = VS::Actors::lastResolvedSequenceIndex;
  decltype(VS::Battle::hudBattleMode) saved_hud = VS::Battle::hudBattleMode;
  VS::Actors::ActorRecord record{};
  VS::Battle::Actor actor{};
  std::array<VS::Actors::WeaponModel, 2> weapons{};

  WeaponModeFixture() {
    VS::Content::ClearLiveActorAssetQueue();
    VS::Actors::actorRecords[0] = &record;
    VS::Battle::characterState = VS::Battle::actors[0] = &actor;
    for (std::size_t index = 0; index < weapons.size(); ++index) {
      VS::Actors::weaponModels[index] = &weapons[index];
      weapons[index].attachment_bone = 1;
    }
    VS::Event::weaponDrawStates[0] = 0;
    VS::Event::weaponDrawStates[1] = 1;
    VS::State::SetLiveScriptFlag(0xAC, 1);
    VS::Event::LiveScriptExecution().skip = VS::Event::CutsceneSkip::kNone;
    VS::Event::playbackPhase = 4;
    pending = 0;
    const auto bank = MakeBank();
    for (const auto kind : {VS::Content::ActorSequenceKind::kEmbedded,
                            VS::Content::ActorSequenceKind::kCommon,
                            VS::Content::ActorSequenceKind::kBattle}) {
      REQUIRE(VS::Actors::BindLiveNativeSequence(0, kind, bank));
    }
    record.common_entry_count = 128;
    record.common_animation_count = 128;
    record.frames_per_step = 1;
    record.instance.attach_parent = 0xFF;
    record.instance.is_visible = -1;
    record.instance.is_frozen = -1;
    record.instance.sound_enabled = 1;
    record.sound_effect.kind = 2;
    record.model_id = 1;
  }

  ~WeaponModeFixture() {
    VS::Actors::actorRecords[0] = saved_record;
    VS::Battle::actors[0] = saved_actor;
    VS::Battle::characterState = saved_character;
    std::copy(saved_weapons.begin(), saved_weapons.end(),
              VS::Actors::weaponModels);
    std::copy(saved_modes.begin(), saved_modes.end(),
              VS::Event::weaponDrawStates);
    VS::Event::RestoreLiveScriptOpcodes();
    pending = saved_pending;
    VS::Event::LiveScriptExecution().skip = saved_skip;
    VS::Event::playbackPhase = saved_phase;
    VS::State::SetLiveScriptFlag(0xAC, saved_gate);
    VS::Actors::lastResolvedSequenceIndex = saved_sequence;
    VS::Battle::hudBattleMode = saved_hud;
    VS::Content::ClearLiveActorAssetQueue();
    VS::Content::ResetLiveActorAssetResources();
  }
  WeaponModeFixture(const WeaponModeFixture&) = delete;
  WeaponModeFixture& operator=(const WeaponModeFixture&) = delete;

  // Each of the 128 entries maps to its own four-frame clip without bones,
  // so every animation change starts a new clip.
  static std::shared_ptr<const VS::Content::SeqBank> MakeBank() {
    VS::Content::SeqBank bank;
    bank.motion = {VS::Content::SeqTrack{
        .start = VS::Content::SeqStart::kVector, .commands = {}}};
    for (std::uint8_t entry = 0; entry < 128; ++entry) {
      bank.clips.push_back({.length = 4,
                            .base = std::nullopt,
                            .events = std::nullopt,
                            .root = VS::Content::SeqOwn{0},
                            .travel = std::nullopt,
                            .rotations = {},
                            .scales = std::nullopt});
      bank.map.emplace_back(std::optional<std::uint8_t>{entry});
    }
    return std::make_shared<const VS::Content::SeqBank>(std::move(bank));
  }

  void Prepare(int mode) {
    actor.weapon_drawn = static_cast<std::uint8_t>(0xA4 | (mode ^ 1));
    record.instance.weapon_drawn = mode ^ 1;
    for (auto& weapon : weapons) {
      weapon.shown = mode ^ 1;
      weapon.blend_level = 17;
      weapon.blend_target = 23;
      weapon.blend_frames = 9;
    }
  }

  void CheckImmediate(int mode) const {
    CHECK(pending == 0);
    CHECK((actor.weapon_drawn & 1) == mode);
    CHECK((actor.weapon_drawn & 0xFE) == 0xA4);
    CHECK(record.instance.weapon_drawn == mode);
    CHECK(VS::Battle::hudBattleMode == mode);
    CheckVisibility(mode);
  }

  void CheckVisibility(int mode) const {
    for (const auto& weapon : weapons) {
      CHECK(weapon.shown == mode);
      CHECK(weapon.blend_level == (mode ? 64 : 0));
      CHECK(weapon.blend_target == (mode ? 64 : 0));
      CHECK(weapon.blend_frames == 0);
    }
  }

  void AdvanceFrames(int count) {
    for (int frame = 0; frame < count; ++frame) {
      VS::Actors::AdvanceLiveSkeletalAnimation(record, 0);
    }
  }

  void FinishAnimation(int count = 5) {
    REQUIRE(record.animation_length == 4);
    for (int frame = 0; frame < count; ++frame) {
      CHECK(record.pose.holding_last_frame == 0);
      VS::Actors::AdvanceLiveSkeletalAnimation(record, 0);
    }
    CAPTURE(record.animation_id, record.queued_animation, record.pose.frame);
    REQUIRE(record.pose.holding_last_frame != 0);
  }

  void CheckAnimatedStart(int mode, int variant, int phase) const {
    CHECK(pending == 1);
    CHECK(record.animation_id == (variant - 1) * 2 + (mode ^ 1) + 109);
    CHECK(record.animation_length == 4);
    CHECK(record.pose.holding_last_frame == 0);
    CHECK(record.queued_animation == (phase == 0 && variant == 2 ? 1 : 0));
  }

  void CheckAnimatedFinish(int mode, bool retained_idle = false) const {
    CHECK(pending == 0);
    CHECK(record.animation_id == (mode ? 101 : 6));
    CHECK(record.pose.frame == (retained_idle ? 4 : 0));
    CHECK((record.pose.holding_last_frame != 0) == retained_idle);
  }

  void CheckVmWait(VS::Event::ScriptLocation cursor,
                   VS::Event::ScriptLocation script) const {
    REQUIRE(cursor == script);
    CHECK(pending == 1);
  }

  void CheckVmFinish(VS::Event::ScriptLocation cursor, int mode) const {
    CHECK_FALSE(cursor.Present());
    CHECK(pending == 0);
    CHECK(record.animation_id == (mode ? 101 : 6));
  }

  void CheckVmSkip(VS::Event::ScriptLocation cursor, int mode) const {
    CHECK_FALSE(cursor.Present());
    CheckImmediate(mode);
  }

  // The opcode byte both registered tables run `handler` for.
  static std::uint8_t Opcode(VS::Event::ScriptOpcode handler) {
    const auto& skip =
        VS::Event::RegisteredScriptOpcodes(VS::Event::ScriptDispatch::kSkip);
    const auto found = std::ranges::find(skip, handler);
    REQUIRE(found != skip.end());
    const auto opcode = static_cast<std::uint8_t>(found - skip.begin());
    CHECK(VS::Event::RegisteredScriptOpcodes(
              VS::Event::ScriptDispatch::kNormal)[opcode] == handler);
    return opcode;
  }
};
}  // namespace

TEST_CASE("Script weapon mode honors its story gate without changing actors",
          "[event][weapon-mode]") {
  WeaponModeFixture fixture;
  fixture.Prepare(1);
  VS::State::SetLiveScriptFlag(0xAC, 0);
  const auto before = RecordBytes(fixture.record);
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode, 1, 1};
  CHECK(VS::test_support::RunLiveOpcode(
            VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  CHECK(fixture.pending == 0);
  CHECK((fixture.actor.weapon_drawn & 1) == 0);
  CHECK(RecordBytes(fixture.record) == before);
}

TEST_CASE("Script weapon mode applies immediate and skipped final visibility",
          "[event][weapon-mode]") {
  const int mode = GENERATE(0, 1);
  const int skip = GENERATE(0, 2);
  WeaponModeFixture fixture;
  fixture.Prepare(mode);
  VS::Event::LiveScriptExecution().skip =
      static_cast<VS::Event::CutsceneSkip>(skip);
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode,
                                      static_cast<std::uint8_t>(mode),
                                      static_cast<std::uint8_t>(skip ? 3 : 0)};
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  fixture.CheckImmediate(mode);
}

TEST_CASE("Script weapon mode waits for real skeletal animation completion",
          "[event][weapon-mode]") {
  const int mode = GENERATE(0, 1);
  const int variant = GENERATE(1, 2, 3);
  const int phase = GENERATE(0, 4);
  CAPTURE(mode, variant, phase);
  WeaponModeFixture fixture;
  fixture.Prepare(mode);
  VS::Event::playbackPhase = static_cast<std::uint8_t>(phase);
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode,
                                      static_cast<std::uint8_t>(mode),
                                      static_cast<std::uint8_t>(variant)};
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 1);
  fixture.CheckAnimatedStart(mode, variant, phase);
  CHECK(VS::test_support::RunLiveOpcode(
            VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 1);
  CHECK(fixture.record.pose.frame == 0);
  fixture.FinishAnimation(phase == 0 && variant == 2 ? 10 : 5);
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  fixture.CheckAnimatedFinish(mode, phase == 0 && variant == 2 && mode == 1);
}

TEST_CASE("Script weapon mode also waits for the original queued idle",
          "[event][weapon-mode]") {
  const int mode = GENERATE(0, 1);
  WeaponModeFixture fixture;
  fixture.Prepare(mode);
  VS::Event::playbackPhase = 0;
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode,
                                      static_cast<std::uint8_t>(mode), 2};
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 1);
  CHECK(fixture.record.queued_animation == 1);
  fixture.AdvanceFrames(5);
  CHECK(fixture.record.animation_id == (mode ? 101 : 1));
  CHECK(fixture.record.queued_animation == 0);
  CHECK(fixture.record.pose.frame == 0);
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 1);
  CHECK(fixture.pending == 1);
  fixture.FinishAnimation();
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  fixture.CheckAnimatedFinish(mode, mode == 1);
}

TEST_CASE("Skipping an active weapon transition clears its wait without replay",
          "[event][weapon-mode]") {
  const int mode = GENERATE(0, 1);
  WeaponModeFixture fixture;
  fixture.Prepare(mode);
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode,
                                      static_cast<std::uint8_t>(mode), 1};
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 1);
  const auto animation = fixture.record.animation_id;
  VS::Event::LiveScriptExecution().skip = VS::Event::CutsceneSkip::kSkipping;
  VS::State::SetLiveScriptFlag(0xAC, 0);
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  fixture.CheckImmediate(mode);
  CHECK(fixture.record.animation_id == animation);
}

TEST_CASE("Production event dispatch holds then advances the weapon opcode",
          "[event][weapon-mode]") {
  const int mode = GENERATE(0, 1);
  const int skip = GENERATE(0, 2);
  WeaponModeFixture fixture;
  const VS::test_support::LiveScriptRuntimeScope runtime;
  fixture.Prepare(mode);
  VS::Event::playbackPhase = 4;
  VS::Event::LiveScriptExecution().skip =
      static_cast<VS::Event::CutsceneSkip>(skip);
  const auto weapon =
      WeaponModeFixture::Opcode(VS::Event::ScriptSetAshleyBattleModeOpcode);
  const auto stop =
      WeaponModeFixture::Opcode(VS::Event::CommandStopScriptContext);
  const auto script = VS::test_support::MountLiveEventScript(
      {VS::test_support::CommandFromBytes(
           {weapon, static_cast<std::uint8_t>(mode), 1}),
       {.opcode = stop}});
  auto& host = VS::Event::LiveScriptVm();
  host.SetThreadCursor(0, script);
  REQUIRE_FALSE(VS::Event::ExecuteLiveScriptThread(0));
  if (skip != 0) {
    fixture.CheckVmSkip(host.ThreadCursor(0), mode);
    return;
  }
  fixture.CheckVmWait(host.ThreadCursor(0), script);
  fixture.FinishAnimation();
  CHECK_FALSE(VS::Event::ExecuteLiveScriptThread(0));
  fixture.CheckVmFinish(host.ThreadCursor(0), mode);
}

TEST_CASE(
    "Script weapon mode uses its native table without inventing a boolean "
    "bound",
    "[event][weapon-mode]") {
  WeaponModeFixture fixture;
  fixture.Prepare(0);
  constexpr auto kOperand = std::size(VS::Event::weaponDrawStates) - 1;
  VS::Event::weaponDrawStates[kOperand] = 0;
  VS::Event::LiveScriptExecution().skip = VS::Event::CutsceneSkip::kSkipping;
  std::array<std::uint8_t, 3> command{kWeaponModeOpcode,
                                      static_cast<std::uint8_t>(kOperand), 255};
  REQUIRE(VS::test_support::RunLiveOpcode(
              VS::Event::ScriptSetAshleyBattleModeOpcode, command, 0) == 0);
  CHECK(fixture.pending == 0);
  CHECK((fixture.actor.weapon_drawn & 1) == 0);
  CHECK(fixture.record.instance.weapon_drawn == 0);
  CHECK(VS::Battle::hudBattleMode == 0);
  fixture.CheckVisibility(1);
}
