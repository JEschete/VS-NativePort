// Hand-maintained (tools/port/owned.csv).
#include "Event/EventSceneTransition.hpp"

#include <cstddef>
#include <cstdint>

#include "Event/ScriptCommand.hpp"
#include "Event/ScriptStep.hpp"
#include "Field/DoorRecord.hpp"

namespace VS::Event {
namespace {
constexpr EventOperationSlots kCacheOp{"clear_room_actor_cache"};
constexpr std::size_t kCacheZone = kCacheOp("zone");
constexpr std::size_t kCacheRoom = kCacheOp("room");
constexpr EventOperationSlots kHudOp{"set_hud_visible"};
constexpr std::size_t kHudVisible = kHudOp("visible");
// The bit the hide command flips.
constexpr std::uint8_t kHudVisibleBit = 0x01;
constexpr EventOperationSlots kMenuOp{"run_menu_transition"};
constexpr std::size_t kMenuMode = kMenuOp("mode");
constexpr EventOperationSlots kChangeRoomOp{"change_room"};
constexpr std::size_t kZone = kChangeRoomOp("zone");
constexpr std::size_t kRoom = kChangeRoomOp("room");
constexpr std::size_t kEntryTileX = kChangeRoomOp("tile_x");
constexpr std::size_t kEntrySurface = kChangeRoomOp("surface");
constexpr std::size_t kEntryTileZ = kChangeRoomOp("tile_z");
constexpr std::size_t kEntryFacing = kChangeRoomOp("facing");
constexpr std::size_t kEntryStep = kChangeRoomOp("entry_step");
constexpr std::size_t kWalksIn = kChangeRoomOp("walks_in");
constexpr std::size_t kKeepEvent = kChangeRoomOp("keep_event");
constexpr std::size_t kZoneMusicSwitch = kChangeRoomOp("zone_music_switch");
constexpr std::size_t kEffect = kChangeRoomOp("effect");
constexpr std::size_t kSpeed = kChangeRoomOp("speed");
// A destination zone of 0 changes room within the current zone.
constexpr std::uint8_t kCurrentZone = 0;

// What a menu transition mode runs.
enum class MenuTransitionKind : std::uint8_t {
  kCubePuzzle,
  kTimeAttackStart,
  kGameClear,
  kPostActionRewards,
  kGameMenu,
};

// An 8-bit argument, as the byte the original loaded.
std::uint8_t Byte(const ScriptCommand& command, std::size_t slot) {
  return static_cast<std::uint8_t>(command[slot]);
}

MenuTransitionKind KindOf(std::uint8_t mode) {
  if (mode >= kFirstCubePuzzleMode && mode < kTimeAttackStartMode) {
    return MenuTransitionKind::kCubePuzzle;
  }
  switch (mode) {
    case kTimeAttackStartMode:
      return MenuTransitionKind::kTimeAttackStart;
    case kGameClearMode:
      return MenuTransitionKind::kGameClear;
    case kPostActionRewardsMode:
      return MenuTransitionKind::kPostActionRewards;
    default:
      return MenuTransitionKind::kGameMenu;
  }
}

// 4A0A8.c:1828-1874: opens what `mode` runs.
void StartMenuTransition(std::uint8_t mode, SceneTransitionHost& host) {
  switch (KindOf(mode)) {
    case MenuTransitionKind::kCubePuzzle:
      host.SetScriptFlag(kResultsScreenFlag,
                         kCubePuzzleScreenOfMode.at(static_cast<std::size_t>(
                             mode - kFirstCubePuzzleMode)));
      host.BeginEventRewardResults();
      break;
    case MenuTransitionKind::kTimeAttackStart:
      host.SetScriptFlag(kResultsScreenFlag, kTimeAttackStartScreen);
      host.BeginEventRewardResults();
      break;
    case MenuTransitionKind::kGameClear:
      // During a time attack the game clear shows the time attack's results.
      if (host.ScriptFlag(kResultsScreenFlag) == kTimeAttackStartScreen) {
        host.SetScriptFlag(kResultsScreenFlag, kTimeAttackResultsScreen);
      }
      host.BeginEventRewardResults();
      host.SetMusicSlot(kResultsMusicSlot);
      break;
    case MenuTransitionKind::kPostActionRewards:
      host.BeginPostActionRewards();
      break;
    case MenuTransitionKind::kGameMenu:
      host.OpenGameMenu(mode, kScriptGameMenuMode);
      break;
  }
}

// 4A0A8.c:1849-1855 and 1868-1872: holds while the reward sequence runs.
ScriptStep FinishRewardSequence(bool reset_screen, bool& active,
                                SceneTransitionHost& host) {
  if (host.UpdateRewardSequence()) return ScriptStep::kHold;
  if (reset_screen) host.SetScriptFlag(kResultsScreenFlag, kGameClearScreen);
  active = false;
  return ScriptStep::kAdvanceAndYield;
}

// 4A0A8.c:1876-1882: holds until the game menu reports itself closed.
ScriptStep FinishGameMenu(bool& active, SceneTransitionHost& host) {
  host.UpdateMenuOverlay();
  if (host.GameMenuStatus() != kGameMenuClosed) return ScriptStep::kHold;
  host.ReleaseMenuRows();
  active = false;
  return ScriptStep::kAdvanceAndYield;
}

ScriptStep FinishMenuTransition(std::uint8_t mode, bool& active,
                                SceneTransitionHost& host) {
  switch (KindOf(mode)) {
    case MenuTransitionKind::kCubePuzzle:
    case MenuTransitionKind::kGameClear:
      return FinishRewardSequence(true, active, host);
    case MenuTransitionKind::kTimeAttackStart:
    case MenuTransitionKind::kPostActionRewards:
      return FinishRewardSequence(false, active, host);
    case MenuTransitionKind::kGameMenu:
      return FinishGameMenu(active, host);
  }
  return ScriptStep::kHold;
}

// 4A0A8.c:2023-2031: the door the script describes. The original left the
// rest of its stack record unset; the native door keeps them zero. The
// catalog's tile, surface and facing widths are the door record's masks.
Field::DoorRecord ScriptedDoor(const ScriptCommand& command) {
  return Field::DoorRecord{
      .destination_zone_id = Byte(command, kZone),
      .destination_room_id = Byte(command, kRoom),
      .entry_surface = Byte(command, kEntrySurface),
      .entry_tile_x = Byte(command, kEntryTileX),
      .entry_tile_z = Byte(command, kEntryTileZ),
      .entry_facing = Byte(command, kEntryFacing),
      .has_entry_step = command[kEntryStep] != 0,
      .walks_in = command[kWalksIn] != 0,
  };
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_script_53_forgetZoneEnemies (F01099,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2196; was func_800B91C4, 0x800B91C4-0x800B91F0)
ScriptStep ScriptClearRoomActorCache(const ScriptCommand& command,
                                     SceneTransitionHost& host) {
  const std::uint8_t zone = Byte(command, kCacheZone);
  const std::uint8_t room = Byte(command, kCacheRoom);
  host.ForgetRoomEnemies(room, zone);
  return ScriptStep::kAdvance;
}

// decomp: BATTLE.PRG vs_battle_script_58_setUiVisible (F01104,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2267; was func_800B92D0, 0x800B92D0-0x800B92F4)
ScriptStep ScriptSetHudVisible(const ScriptCommand& command,
                               SceneTransitionHost& host) {
  const std::uint8_t visible = Byte(command, kHudVisible);
  host.SetGameplayHudHidden(
      static_cast<std::uint8_t>(visible ^ kHudVisibleBit));
  return ScriptStep::kAdvance;
}

// decomp: BATTLE.PRG vs_battle_script_59_openMenu (F01105,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2282; was func_800B92F4, 0x800B92F4-0x800B94D8)
ScriptStep ScriptRunMenuTransition(const ScriptCommand& command,
                                   bool& menu_transition_active,
                                   SceneTransitionHost& host) {
  const std::uint8_t mode = Byte(command, kMenuMode);
  if (menu_transition_active) {
    return FinishMenuTransition(mode, menu_transition_active, host);
  }
  StartMenuTransition(mode, host);
  menu_transition_active = true;
  return ScriptStep::kHold;
}

// decomp: BATTLE.PRG vs_battle_script_68 (F01120,
// src/BATTLE/BATTLE.PRG/4DEA8.c:2605; was func_800B98C0, 0x800B98C0-0x800B9A40)
ScriptStep ScriptChangeRoom(const ScriptCommand& command,
                            std::int16_t& room_change_state,
                            SceneTransitionHost& host) {
  if (room_change_state == kRoomChangeIdle) {
    const Field::DoorRecord door = ScriptedDoor(command);
    const std::uint8_t effect = Byte(command, kEffect);
    const std::uint8_t speed = Byte(command, kSpeed);
    if (door.destination_zone_id == kCurrentZone) {
      host.BeginScriptedRoomTransition(door, effect, speed);
    } else {
      host.SetZoneMusicSwitchEnabled(command[kZoneMusicSwitch] != 0);
      host.BeginScriptedZoneTransition(door, effect, speed);
    }
    room_change_state = command[kKeepEvent] != 0 ? kRoomChangeKeepsEvent
                                                 : kRoomChangeStopsEvent;
  }
  if (room_change_state != kRoomChangeArrived) return ScriptStep::kHold;
  room_change_state = kRoomChangeIdle;
  return ScriptStep::kAdvance;
}
}  // namespace VS::Event
