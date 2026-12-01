// Hand-maintained (tools/port/owned.csv).
#include "Event/EventSceneTransitionLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "Actors/RoomEnemyMemoryLive.hpp"
#include "Audio/MusicLive.hpp"
#include "Battle/HudStateLive.hpp"
#include "Battle/RewardFlowLive.hpp"
#include "Core/Log.hpp"
#include "Event/EventSceneTransition.hpp"
#include "Event/ScriptAudio.hpp"
#include "Event/ScriptCommand.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Event/ScriptStep.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/DoorRecordLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/TransitionsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "State/ScriptFlagsLive.hpp"

namespace VS::Event {
namespace {
[[noreturn]] void Refuse(const char* operation, const char* reason) {
  VS::Core::LogError("event.scene", "{} refused: {}", operation, reason);
  std::abort();
}

VS::Field::MpdDoorRecord PackedDoor(const Field::DoorRecord& door) {
  VS::Field::MpdDoorRecord record{};
  Field::StoreDoorRecord(door, record);
  return record;
}

class LiveSceneTransitionServices final : public SceneTransitionHost {
 public:
  void Refuse(SceneTransitionRefusal /*refusal*/, int value) override {
    VS::Core::LogError("event.scene",
                       "scene handoff refused a {}-byte instruction", value);
    std::abort();
  }

  void ForgetRoomEnemies(std::uint8_t room, std::uint8_t zone) override {
    Actors::ForgetLiveRoomEnemies(room, zone);
  }
  void SetGameplayHudHidden(std::uint8_t command) override {
    static_cast<void>(Battle::SetLiveGameplayHudHidden(command));
  }

  std::uint8_t ScriptFlag(int id) override { return State::LiveScriptFlag(id); }
  void SetScriptFlag(int id, std::uint8_t value) override {
    State::SetLiveScriptFlag(id, value);
  }

  void BeginEventRewardResults() override {
    Battle::BeginLiveEventRewardResults();
  }
  void BeginPostActionRewards() override {
    Battle::BeginLivePostActionRewards();
  }
  bool UpdateRewardSequence() override {
    return Battle::UpdateLiveRewardSequence() != 0;
  }
  void SetMusicSlot(std::uint8_t slot) override {
    musicSlot = static_cast<char>(slot);
  }

  void OpenGameMenu(std::uint8_t menu, int mode) override {
    static_cast<void>(Menu::Framework::OpenLiveGameMenu(menu, mode));
  }
  void UpdateMenuOverlay() override {
    Menu::Framework::UpdateLiveMenuOverlay();
  }
  std::int16_t GameMenuStatus() override {
    const Menu::Framework::ActionSelection* selection =
        Menu::Framework::LiveActionSelectionState();
    if (selection == nullptr) {
      VS::Event::Refuse("ScriptRunMenuTransition", "missing menu state");
    }
    return selection->menu_status;
  }
  void ReleaseMenuRows() override { Menu::Framework::ReleaseLiveMenuRows(); }

  void SetZoneMusicSwitchEnabled(bool enabled) override {
    static_cast<void>(Audio::LiveSetZoneMusicSwitchEnabled(enabled ? 1 : 0));
  }
  void BeginScriptedRoomTransition(const Field::DoorRecord& door,
                                   std::uint8_t effect,
                                   std::uint8_t speed) override {
    const VS::Field::MpdDoorRecord record = PackedDoor(door);
    Field::LiveBeginScriptedRoomTransition(&record, effect, speed);
  }
  void BeginScriptedZoneTransition(const Field::DoorRecord& door,
                                   std::uint8_t effect,
                                   std::uint8_t speed) override {
    const VS::Field::MpdDoorRecord record = PackedDoor(door);
    Field::LiveBeginScriptedZoneTransition(&record, effect, speed);
  }
};
}  // namespace

SceneTransitionHost& LiveSceneTransitionHost() {
  static LiveSceneTransitionServices host;
  return host;
}
}  // namespace VS::Event

// decomp: BATTLE.PRG vs_battle_script_53_forgetZoneEnemies (F01099,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2196; was func_800B91C4,
// 0x800B91C4-0x800B91F0), opcode 0x53 in the normal and skip tables.
VS::Event::ScriptFlow VS::Event::ScriptClearRoomActorCacheOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  const auto command =
      InstructionOperands(instruction, kClearRoomActorCacheLength, vm);
  if (!command) return ScriptFlow::Of(ScriptFlowKind::kStop);
  return FlowOf(ScriptClearRoomActorCache(*command, LiveSceneTransitionHost()));
}

// decomp: BATTLE.PRG vs_battle_script_58_setUiVisible (F01104,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2267; was func_800B92D0,
// 0x800B92D0-0x800B92F4), opcode 0x58 in the normal and skip tables.
VS::Event::ScriptFlow VS::Event::ScriptSetHudVisibleOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  const auto command =
      InstructionOperands(instruction, kSetHudVisibleLength, vm);
  if (!command) return ScriptFlow::Of(ScriptFlowKind::kStop);
  return FlowOf(ScriptSetHudVisible(*command, LiveSceneTransitionHost()));
}

// decomp: BATTLE.PRG vs_battle_script_59_openMenu (F01105,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2282; was func_800B92F4,
// 0x800B92F4-0x800B94D8), opcode 0x59 in the normal and skip tables. The
// active flag is written only when the opcode sets or clears it, as the
// original wrote it, so a hold keeps whatever nonzero byte it found.
VS::Event::ScriptFlow VS::Event::ScriptRunMenuTransitionOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  const auto command =
      InstructionOperands(instruction, kRunMenuTransitionLength, vm);
  if (!command) return ScriptFlow::Of(ScriptFlowKind::kStop);
  const bool was_active = vm.MenuTransitionActive();
  bool active = was_active;
  const ScriptStep step =
      ScriptRunMenuTransition(*command, active, LiveSceneTransitionHost());
  if (active != was_active) vm.SetMenuTransitionActive(active);
  return FlowOf(step);
}

// decomp: BATTLE.PRG vs_battle_script_68 (F01120,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2605; was func_800B98C0,
// 0x800B98C0-0x800B9A40), opcode 0x68 in the normal and skip tables.
VS::Event::ScriptFlow VS::Event::ScriptChangeRoomOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  const auto command = InstructionOperands(instruction, kChangeRoomLength, vm);
  if (!command) return ScriptFlow::Of(ScriptFlowKind::kStop);
  std::int16_t state = vm.RoomChangeState();
  const ScriptStep step =
      ScriptChangeRoom(*command, state, LiveSceneTransitionHost());
  vm.SetRoomChangeState(state);
  return FlowOf(step);
}
