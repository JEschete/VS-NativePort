#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <vector>

#include "Event/ScriptSources.hpp"
#include "Event/ScriptVm.hpp"

namespace VS::Event {

// Retain this lease for as long as a consumer uses its byte view. It owns the
// bound generation, not whichever source is currently mounted.
struct ScriptDataLease {
  ScriptSource source;
  ScriptLocation location;

  [[nodiscard]] std::optional<ScriptCommand> Bytes() const noexcept {
    return source.View(location);
  }
};

// The running event's execution state, owned by the live VM host rather than
// module storage. Thread cursors and the subroutine return live beside it.
struct ScriptExecution {
  // Per thread, the frames left before the thread resumes.
  // decomp: D_800F4C58 (D_800F4C58@BATTLE/BATTLE.PRG)
  std::array<std::int16_t, kScriptThreadCount> wait_frames{};
  // The script loop counters.
  // decomp: D_800F4C10 (D_800F4C10@BATTLE/BATTLE.PRG)
  std::array<std::uint8_t, kLoopCounterCount> loop_counters{};
  // The flag value cached for the next conditional branch.
  // decomp: D_800F4BB4 (D_800F4BB4@BATTLE/BATTLE.PRG)
  std::int8_t cached_flag = 0;
  // decomp: scriptSkipMode (D_800F4C2C@BATTLE/BATTLE.PRG)
  CutsceneSkip skip = CutsceneSkip::kNone;
  // A skip requested without waiting for the Start button.
  // decomp: D_800F4C68 (D_800F4C68@BATTLE/BATTLE.PRG)
  bool skip_forced = false;
  // decomp: D_800F4C20 (D_800F4C20@BATTLE/BATTLE.PRG)
  bool stops_music_on_skip = false;
  // decomp: D_800F4C22 (D_800F4C22@BATTLE/BATTLE.PRG)
  bool main_thread_finished = false;
};

// Native cursor and source state lives outside resettable module images.
[[nodiscard]] ScriptVmHost& LiveScriptVm();
[[nodiscard]] ScriptExecution& LiveScriptExecution();
// Whether the running cutscene is being skipped (its skip handlers run).
[[nodiscard]] bool LiveCutsceneSkipping();
[[nodiscard]] int ResolveLiveScriptActorReference(std::uint16_t reference);
// The opcode table a thread dispatches through: the normal table, or the skip
// table while a cutscene skip is running.
enum class ScriptDispatch : std::uint8_t { kNormal, kSkip };
// The constant registrations (ScriptOpcodeTables.cpp).
[[nodiscard]] const ScriptOpcodeTable& RegisteredScriptOpcodes(
    ScriptDispatch dispatch);
// The live VM dispatches through its own copy of the registrations, which a
// test or tool may replace entries in until RestoreLiveScriptOpcodes.
[[nodiscard]] ScriptOpcodeTable& LiveScriptOpcodes(ScriptDispatch dispatch);
void RestoreLiveScriptOpcodes();
[[nodiscard]] std::expected<ScriptSource, ScriptSourceError>
LeaseLiveScriptSource(ScriptRegion region);
[[nodiscard]] std::expected<ScriptDataLease, ScriptSourceError>
LeaseLiveDialogStrings();
[[nodiscard]] std::expected<ScriptDataLease, ScriptSourceError>
LeaseLiveTextBoxFrame(int style);
[[nodiscard]] std::expected<ScriptDataLease, ScriptSourceError>
LeaseLiveVibrationPattern(int pattern);
[[nodiscard]] std::expected<void, ScriptSourceError> MountLiveScriptSource(
    ScriptRegion region,
    std::shared_ptr<const std::vector<std::uint8_t>> source);
[[nodiscard]] std::expected<PreparedScriptSource, ScriptSourceError>
PrepareLiveRoomEntrySource(RoomEventLease room);
[[nodiscard]] std::expected<void, ScriptSourceError> PublishLiveScriptSource(
    PreparedScriptSource&& prepared);
[[nodiscard]] RoomEventLease LiveRoomScriptSections();
void PublishLiveRoomScriptSections(RoomEventLease room);

[[nodiscard]] bool InitializeLiveEventScriptData(ScriptLocation source);
[[nodiscard]] bool InitializeLiveScriptOpcodeTable();
[[nodiscard]] int UpdateLiveEventPlayback();
[[nodiscard]] bool ExecuteLiveScriptThread(int thread);
void ReleaseLiveScriptActorControl();

// Stops the running event: every thread stops, its execution state clears, a
// pending event file and chained buffer are released and playback goes idle.
// Mounted sources and data bindings stay, so the next event can start.
void CancelLiveScriptExecution();
// Cancels the running event, then unmounts its sources and data bindings.
// Reset preserves active borrowed bytes. Abandon only immediately before the
// non-returning session transfer, after UI borrows have been invalidated.
void ResetLiveScriptRuntime();
void AbandonLiveScriptUses();

}  // namespace VS::Event
