// Hand-maintained (tools/port/owned.csv).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Content/EventOpcodeCatalog.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Event/ScriptDialogCommands.hpp"
#include "Event/ScriptVm.hpp"

namespace VS::Event {
namespace {

// Branch tests (the operation's high nibble, in place): the flag against the
// operand.
enum class FlagTest : std::uint8_t {
  kAtMost = 0x00,
  kAtLeast = 0x10,
  kEqual = 0x20,
  kNotEqual = 0x30,
  kBelow = 0x40,
  kAbove = 0x50,
  kAnyBits = 0x60,
};

// Flag arithmetic (the operation's high nibble, in place).
enum class FlagOperation : std::uint8_t {
  kAdd = 0x00,
  kSubtract = 0x10,
  kMultiply = 0x20,
  kDivide = 0x30,
  kRemainder = 0x40,
  kAnd = 0x50,
  kOr = 0x60,
  kAssign = 0x70,
  kAbsoluteDifference = 0x80,
  kSwap = 0x90,
};

// A loop counter or loop-back operand of 0xFF is no counter.
constexpr std::uint8_t kNoLoopCounter = 0xFF;

// The scene timer duration bytes, most significant first, above a zero low
// byte.
constexpr unsigned kTimerHighShift = 24;
constexpr unsigned kTimerMiddleShift = 16;
constexpr unsigned kTimerLowShift = 8;

// Special operation results and arguments.
constexpr int kRewardSequenceFlag = 0xB6;
constexpr std::uint8_t kRewardSequenceRunning = 3;
constexpr int kSpecialResultFlag = 0xB1;
constexpr int kEnemyDisposition = 4;

// The tick speed once an event finishes.
constexpr int kFieldTickSpeed = 2;

// The skip: the end-of-cutscene opcode its sound scan stops at, the text
// box waits it clears and the palette reset passes it runs.
constexpr std::uint8_t kEndCutsceneOpcode = 0x0F;
constexpr std::uint8_t kSkipActiveValue = 1;
constexpr int kSkippedTextBoxes = 4;
constexpr int kPalettePasses = 3;

// The skip's palette reset: transform_palettes mode 8 over actor reference
// 0x2001, once per palette bank.
// decomp: skipResetPaletteOp (D_800E9BE0, BATTLE.PRG file offset 0x813E0;
// src/BATTLE/BATTLE.PRG/4DEA8.c:306, used at :418)
constexpr std::uint8_t kTransformPalettesOpcode = 0x70;
constexpr std::int32_t kPaletteResetMode = 8;
constexpr std::int32_t kPaletteResetActors = 0x2001;
// A skipped cutscene whose rest sets flag 0xAA to 1 before its end keeps the
// room sound.
// decomp: skipTailMarkerOp (D_800E9BE8, file offset 0x813E8;
// src/BATTLE/BATTLE.PRG/4DEA8.c:307, compared at :427)
constexpr std::uint8_t kImmediateFlagOperationOpcode = 0x50;
constexpr std::int32_t kSoundRestoreFlag = 0xAA;
constexpr std::int32_t kSoundRestoreValue = 1;

// The 18x36 block at (470, 384) the skip copies back to (16, 400).
constexpr TextureMove kSkipTextureMove{470, 384, 18, 36, 16, 400};

// Actor references: the top nibble picks a model id (low twelve bits) or a
// slot (low five bits).
constexpr unsigned kReferenceKindShift = 12;
constexpr unsigned kModelReference = 0;
constexpr unsigned kSlotReference = 1;
constexpr unsigned kModelIdMask = 0xFFF;
constexpr unsigned kSlotMask = 0x1F;

// Q12 fractions and angles (4096 per turn).
constexpr std::int32_t kOne = 4096;
constexpr std::int32_t kQuadrants = 4;
constexpr std::int32_t kQuarterTurn = kOne / kQuadrants;
constexpr std::int32_t kHalfTurn = kOne / 2;
constexpr unsigned kFractionShift = 12;
enum class CurveFamily : std::uint8_t {
  kLinear = 0,
  kEaseOut = 1,
  kEaseInOut = 2,
  kEaseIn = 3,
};

[[nodiscard]] bool ValidThread(int thread, ScriptVmHost& host) {
  if (thread >= 0 && thread < kScriptThreadCount) {
    return true;
  }
  host.Refuse(ScriptVmRefusal::kScriptThread, thread);
  return false;
}

[[nodiscard]] constexpr ScriptFlow Advance() {
  return ScriptFlow::Of(ScriptFlowKind::kAdvance);
}
[[nodiscard]] constexpr ScriptFlow Hold() {
  return ScriptFlow::Of(ScriptFlowKind::kHold);
}
[[nodiscard]] constexpr ScriptFlow Yield() {
  return ScriptFlow::Of(ScriptFlowKind::kAdvanceAndYield);
}

[[nodiscard]] bool TestHolds(std::uint8_t test, int left, int right,
                             bool bit_test_allowed) {
  switch (static_cast<FlagTest>(test)) {
    case FlagTest::kAtMost:
      return left <= right;
    case FlagTest::kAtLeast:
      return left >= right;
    case FlagTest::kEqual:
      return left == right;
    case FlagTest::kNotEqual:
      return left != right;
    case FlagTest::kBelow:
      return left < right;
    case FlagTest::kAbove:
      return left > right;
    case FlagTest::kAnyBits:
      return bit_test_allowed && (left & right) != 0;
  }
  return false;
}

// The R3000 DIV remainder: a zero divisor leaves the dividend.
[[nodiscard]] constexpr std::int32_t R3000Remainder(std::int32_t dividend,
                                                    std::int32_t divisor) {
  if (divisor == 0) {
    return dividend;
  }
  if (divisor == -1) {
    return 0;
  }
  return dividend % divisor;
}

// The common arithmetic of the immediate and flag-pair operations; false for
// an operation that writes nothing.
[[nodiscard]] bool Arithmetic(std::uint8_t operation, std::int32_t current,
                              std::int32_t operand, std::int32_t& result) {
  switch (static_cast<FlagOperation>(operation)) {
    case FlagOperation::kAdd:
      result = Core::Math::WrappingAdd(current, operand);
      return true;
    case FlagOperation::kSubtract:
      result = Core::Math::WrappingSubtract(current, operand);
      return true;
    case FlagOperation::kMultiply:
      result = Core::Math::WrappingMultiply(current, operand);
      return true;
    case FlagOperation::kDivide:
      result = Core::Math::R3000Quotient(current, operand);
      return true;
    case FlagOperation::kRemainder:
      result = R3000Remainder(current, operand);
      return true;
    case FlagOperation::kAnd:
      result = current & operand;
      return true;
    case FlagOperation::kOr:
      result = current | operand;
      return true;
    case FlagOperation::kAssign:
      result = operand;
      return true;
    default:
      return false;
  }
}

[[nodiscard]] bool IsCurrent(ScriptLocation location, ScriptVmHost& host) {
  if (location.generation == host.RegionGeneration(location.region)) {
    return true;
  }
  host.Refuse(ScriptVmRefusal::kStaleScriptRegion,
              static_cast<int>(location.region));
  return false;
}

[[nodiscard]] ScriptLocation StartOf(ScriptRegion region,
                                     const ScriptVmHost& host) {
  return {.region = region, .generation = host.RegionGeneration(region)};
}

// The instruction after `source`.
[[nodiscard]] constexpr ScriptLocation Next(ScriptLocation source) {
  ++source.index;
  return source;
}

void ClearScriptViews(ScriptVmHost& host) { host.SetScriptData({}); }

void ResetEventState(ScriptVmHost& host) {
  host.SetSkipState(CutsceneSkip::kNone);
  host.SetSkipForced(false);
  host.SetFlag(kSkipActiveFlag, 0);
  for (int thread = 0; thread < kScriptThreadCount; ++thread) {
    host.SetWaitFrames(thread, 0);
  }
  host.SetEffectWaitPending(false);
  host.SetWeaponTransitionPending(false);
  host.SetTextSelectionActive(false);
  host.SetScanlineOverlayEnabled(false);
  host.SetMenuTransitionActive(false);
  host.SetRoomChangeState(0);
  host.SetFieldCameraRestoreScripted(false);
  host.SetMainThreadFinished(false);
  for (int text_box = 0; text_box < kTextBoxCount; ++text_box) {
    host.SetTextBoxAwaitingClose(text_box, false);
  }
  for (int curve = 0; curve < kCustomEasingCurveCount; ++curve) {
    host.SetCustomEasingCurve(curve, EasingCurve{});
  }
  host.CancelImageTweens();
  host.CaptureEventMusicSlot();
  host.ClearEventFile();
  for (int flag = kEventLocalFlagFirst; flag < kEventLocalFlagEnd; ++flag) {
    host.SetFlag(flag, 0);
  }
}

// Clears the waits and stops the music, sound, vibration and actors of a
// cutscene the player skipped; the skip handlers then run the rest of the
// script at once behind a faded-out, disabled display.
void BeginCutsceneSkip(ScriptVmHost& host) {
  host.NoteCutsceneSkip(0);
  host.SetSkipForced(false);
  for (int thread = 0; thread < kScriptThreadCount; ++thread) {
    host.SetWaitFrames(thread, 0);
  }
  for (int text_box = 0; text_box < kSkippedTextBoxes; ++text_box) {
    host.SetTextBoxAwaitingClose(text_box, false);
  }
  if (host.StopsMusicOnSkip()) {
    host.StopEventMusic();
  }
  host.StopAllSfx();
  host.StopScriptVibration();
  ResetCutsceneActorsToIdle(host);
  host.BeginSkipFadeOut();
  host.DisableDisplay();
  host.SetFlag(kSkipActiveFlag, kSkipActiveValue);
  host.SetSkipState(CutsceneSkip::kSkipping);
}

// Resets the three palette banks the skipped cutscene may have transformed.
void ResetSkippedPalettes(ScriptVmHost& host) {
  constexpr std::string_view kOperation = "transform_palettes";
  ScriptCommand command{.opcode = kTransformPalettesOpcode};
  command.arguments[EventArgumentSlot(kOperation, "mode")] = kPaletteResetMode;
  command.arguments[EventArgumentSlot(kOperation, "actors")] =
      kPaletteResetActors;
  for (int pass = 0; pass < kPalettePasses; ++pass) {
    command.arguments[EventArgumentSlot(kOperation, "target")] = pass;
    host.TransformPalettes(command);
  }
}

[[nodiscard]] bool IsSoundRestoreMarker(const ScriptCommand& command) {
  constexpr std::string_view kOperation = "apply_flag_operation_immediate";
  return command.opcode == kImmediateFlagOperationOpcode &&
         command[EventArgumentSlot(kOperation, "operation")] ==
             static_cast<std::int32_t>(FlagOperation::kAssign) &&
         command[EventArgumentSlot(kOperation, "flag")] == kSoundRestoreFlag &&
         command[EventArgumentSlot(kOperation, "operand")] ==
             kSoundRestoreValue;
}

// True when the sound restore marker comes before the next end of cutscene.
[[nodiscard]] bool FindSoundRestoreMarker(ScriptLocation scan,
                                          ScriptVmHost& host) {
  if (!IsCurrent(scan, host)) {
    return false;
  }
  if (const ScriptProgram* program = host.Program(scan.region)) {
    for (std::size_t index = scan.index; index < program->commands.size();
         ++index) {
      const ScriptCommand& command = program->commands[index];
      if (command.opcode == kEndCutsceneOpcode) {
        return false;
      }
      if (IsSoundRestoreMarker(command)) {
        return true;
      }
    }
  }
  host.Refuse(ScriptVmRefusal::kUnboundedSkipScan,
              static_cast<int>(scan.index));
  return false;
}

[[nodiscard]] ScriptFlow EndCutscene(const ScriptInstruction& instruction,
                                     ScriptFlow otherwise, ScriptVmHost& host) {
  const CutsceneSkip previous = host.SkipState();
  host.SetSkipState(CutsceneSkip::kNone);
  if (previous == CutsceneSkip::kSkipping) {
    FinishSkippedCutscene(instruction.location, host);
    return Yield();
  }
  return otherwise;
}

[[nodiscard]] ScriptFlow WaitOn(std::int16_t initial, bool released,
                                const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  const int thread = instruction.thread;
  const std::int16_t frames = host.WaitFrames(thread);
  if (frames == 0) {
    host.SetWaitFrames(thread, initial);
    return Hold();
  }
  if (released) {
    host.SetWaitFrames(thread, 0);
    return Advance();
  }
  const auto remaining = static_cast<std::int16_t>(frames - 1);
  host.SetWaitFrames(thread, remaining);
  if (remaining <= 0) {
    host.SetWaitFrames(thread, 0);
    return Advance();
  }
  return Hold();
}

// Special operation 1: the reward results, then the ending once they close.
[[nodiscard]] ScriptFlow RunRewardSequence(ScriptVmHost& host) {
  if (host.MenuTransitionActive()) {
    if (host.UpdateRewardSequence()) {
      return Hold();
    }
    host.SetFlag(kRewardSequenceFlag, 0);
    host.SetMenuTransitionActive(false);
    host.RunEndingAndReturnToTitle();
    return Advance();
  }
  host.SetFlag(kRewardSequenceFlag, kRewardSequenceRunning);
  host.BeginEventRewardResults();
  host.SetMenuTransitionActive(true);
  return Hold();
}

[[nodiscard]] ScriptFlow CallSubroutine(const ScriptInstruction& instruction,
                                        ScriptVmHost& host) {
  if (!IsCurrent(instruction.location, host)) {
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  host.SetSubroutineReturn(Next(instruction.location));
  return ScriptFlow::JumpTo(StartOf(ScriptRegion::kSubroutine, host));
}

void SetCameraPitchPreset(std::uint8_t preset, ScriptVmHost& host) {
  const std::span<const std::int16_t> presets = host.CameraPitchPresets();
  if (preset >= presets.size()) {
    host.Refuse(ScriptVmRefusal::kPitchPreset, preset);
    return;
  }
  host.ApplySpecialOperation(SpecialOperation::kSetCameraPitchPreset,
                             presets[preset]);
}

void UnlockActionOnce(std::uint8_t action, ScriptVmHost& host) {
  if (host.IsActionUnlocked(action)) {
    host.SetFlag(kSpecialResultFlag, 0);
    return;
  }
  host.UnlockAction(action);
  host.SetFlag(kSpecialResultFlag, 1);
}

// The scene timer duration packed from its hours, minutes and seconds bytes.
[[nodiscard]] int TimerDuration(const ScriptCommand& command) {
  constexpr std::string_view kOperation = "configure_scene_timer";
  const auto byte = [&command](std::size_t slot) {
    return static_cast<std::uint32_t>(command[slot]);
  };
  return static_cast<int>(
      (byte(EventArgumentSlot(kOperation, "hours")) << kTimerHighShift) |
      (byte(EventArgumentSlot(kOperation, "minutes")) << kTimerMiddleShift) |
      (byte(EventArgumentSlot(kOperation, "seconds")) << kTimerLowShift));
}

// The curve families on a Q12 fraction.
[[nodiscard]] int CurveOf(CurveFamily family, std::int32_t fraction) {
  switch (family) {
    case CurveFamily::kEaseOut:
      return Core::Math::Sine(fraction / kQuadrants);
    case CurveFamily::kEaseInOut:
      return (Core::Math::Cosine(fraction / 2 + kHalfTurn) + kOne) >> 1;
    case CurveFamily::kEaseIn:
      return Core::Math::Sine(fraction / kQuadrants - kQuarterTurn) + kOne;
    case CurveFamily::kLinear:
    default:
      return fraction;
  }
}

// Squares the fraction `power` times, towards 1 for a negative power.
[[nodiscard]] std::int32_t RaiseFraction(std::int32_t fraction, int power) {
  const auto square = [](std::int32_t value) {
    return Core::Math::WrappingMultiply(value, value) >> kFractionShift;
  };
  if (power >= 0) {
    for (int i = 0; i < power; ++i) {
      fraction = square(fraction);
    }
    return fraction;
  }
  fraction = Core::Math::WrappingSubtract(kOne, fraction);
  for (int i = 0; i < -power; ++i) {
    fraction = square(fraction);
  }
  return Core::Math::WrappingSubtract(kOne, fraction);
}

// Instruction `index` of `cursor`'s program, or none when it lies outside it.
[[nodiscard]] ScriptLocation BranchTarget(ScriptLocation cursor,
                                          std::int32_t index,
                                          ScriptVmHost& host) {
  if (!IsCurrent(cursor, host)) {
    return {};
  }
  const ScriptProgram* program = host.Program(cursor.region);
  if (program == nullptr || index < 0 ||
      static_cast<std::size_t>(index) >= program->commands.size()) {
    host.Refuse(ScriptVmRefusal::kJumpOutsideScript, index);
    return {};
  }
  cursor.index = static_cast<std::uint32_t>(index);
  return cursor;
}

// What a thread does after an opcode: run on from `cursor` this frame,
// finish, or end its frame storing `cursor` (none stops the thread).
struct Step {
  bool keep_running = false;
  bool finished = false;
  ScriptLocation cursor{};
  bool store = false;
};

[[nodiscard]] Step Follow(ScriptFlow flow, ScriptLocation cursor,
                          ScriptVmHost& host) {
  const bool reuses_cursor = flow.kind != ScriptFlowKind::kStop &&
                             flow.kind != ScriptFlowKind::kFinish &&
                             flow.kind != ScriptFlowKind::kJumpTo;
  if (reuses_cursor && !IsCurrent(cursor, host)) {
    return {.store = true};
  }
  switch (flow.kind) {
    case ScriptFlowKind::kAdvance:
      return {.keep_running = true, .cursor = Next(cursor)};
    case ScriptFlowKind::kHold:
      return {.cursor = cursor, .store = true};
    case ScriptFlowKind::kFinish:
      return {.finished = true};
    case ScriptFlowKind::kAdvanceAndYield:
      return {.cursor = Next(cursor), .store = true};
    case ScriptFlowKind::kBranch:
      cursor = BranchTarget(cursor, flow.index, host);
      return {.keep_running = cursor.Present(),
              .cursor = cursor,
              .store = !cursor.Present()};
    case ScriptFlowKind::kJumpTo:
      return {.keep_running = flow.target.Present(),
              .cursor = flow.target,
              .store = !flow.target.Present()};
    case ScriptFlowKind::kStop:
    default:
      return {.store = true};
  }
}

// Refuses a cursor past the last instruction of its program.
[[nodiscard]] bool RunnableAt(ScriptLocation cursor, ScriptVmHost& host) {
  if (!IsCurrent(cursor, host)) {
    return false;
  }
  const ScriptProgram* program = host.Program(cursor.region);
  if (program != nullptr && cursor.index < program->commands.size()) {
    return true;
  }
  host.Refuse(ScriptVmRefusal::kCursorOutsideScript,
              static_cast<int>(cursor.index));
  return false;
}

[[nodiscard]] int ConfirmRequestedEvent(ScriptVmHost& host) {
  if (!host.StartConfirmed()) {
    return 0;
  }
  host.SetPhase(PlaybackPhase::kStarting);
  host.SetStartConfirmed(false);
  host.InitializeEventCamera();
  host.ReturnAllActorsToIdle();
  host.ClearScriptControlledActors();
  return 2;
}

void StopEventStartup(ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone) {
    host.CancelEventFile();
  }
  host.DiscardChainedEventBuffer();
  host.SetChainedEventLoaded(false);
  host.SetStartConfirmed(false);
  host.SetMainThreadFinished(false);
  host.SetSubroutineReturn({});
  for (int thread = 0; thread < kScriptThreadCount; ++thread) {
    host.SetThreadCursor(thread, {});
    host.SetWaitFrames(thread, 0);
  }
  ClearScriptViews(host);
  ReleaseScriptActorControl(host);
  host.ClearScriptControlledActors();
  host.SetPhase(PlaybackPhase::kIdle);
}

void StartEventScript(ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone) {
    host.Refuse(ScriptVmRefusal::kEventFileBusy, host.EventId());
    StopEventStartup(host);
    return;
  }
  host.SetScriptBackdropEnabled(false);
  host.SetChainedEventLoaded(false);
  switch (host.Source()) {
    case EventSource::kRoomEntryScript:
      if (InitializeEventScriptData(StartOf(ScriptRegion::kEventScript, host),
                                    host)) {
        host.SetPhase(PlaybackPhase::kRunning);
        return;
      }
      break;
    case EventSource::kDoorScript: {
      // The door event's entry names its script in the room's door scripts.
      const int entry = host.EventId();
      if (entry < 0 ||
          !host.BindRoomDoorSource(static_cast<std::size_t>(entry))) {
        host.Refuse(ScriptVmRefusal::kDoorScript, entry);
        break;
      }
      if (InitializeEventScriptData(StartOf(ScriptRegion::kDoorEvents, host),
                                    host)) {
        host.SetPhase(PlaybackPhase::kRunning);
        return;
      }
      break;
    }
    case EventSource::kEventFile:
      if (QueueEventScriptLoad(EventBuffer::kScript, host)) {
        host.SetPhase(PlaybackPhase::kLoading);
        return;
      }
      break;
    default:
      host.Refuse(ScriptVmRefusal::kEventSource,
                  static_cast<int>(host.Source()));
      break;
  }
  StopEventStartup(host);
}

void AwaitEventFile(ScriptVmHost& host) {
  const EventFileStatus status = host.EventFile();
  if (status == EventFileStatus::kNone) {
    host.Refuse(ScriptVmRefusal::kMissingEventFile, host.EventId());
    StopEventStartup(host);
    return;
  }
  if (status == EventFileStatus::kLoading) {
    return;
  }
  host.ReleaseEventFile();
  if (status != EventFileStatus::kReady) {
    host.Refuse(ScriptVmRefusal::kEventFileRead, host.EventId());
    StopEventStartup(host);
    return;
  }
  if (host.ChainedEventLoaded()) {
    if (!host.AdoptChainedEvent()) {
      host.Refuse(ScriptVmRefusal::kChainedEventAdoption, host.EventId());
      StopEventStartup(host);
      return;
    }
    host.SetChainedEventLoaded(false);
  }
  if (!InitializeEventScriptData(StartOf(ScriptRegion::kEventScript, host),
                                 host)) {
    StopEventStartup(host);
    return;
  }
  host.SetPhase(PlaybackPhase::kRunning);
}

void RunScriptThreads(ScriptVmHost& host) {
  if (ExecuteScriptThread(ScriptThreadId::kMain, host)) {
    if (!host.FieldCameraRestoreScripted() && !host.ChainedEventLoaded() &&
        host.RoomChangeState() == 0) {
      host.RestoreEventFieldCamera();
    }
    host.SetMainThreadFinished(true);
  }
  for (int thread = 1; thread < kScriptThreadCount; ++thread) {
    if (host.ThreadCursor(thread).Present()) {
      ExecuteScriptThread(static_cast<ScriptThreadId>(thread), host);
    }
  }
}

void RunEventFrame(ScriptVmHost& host) {
  constexpr std::uint8_t kCameraTracksComplete = 0xFF;
  host.UpdateEventCameraOrigin();
  if (!host.MainThreadFinished()) {
    RunScriptThreads(host);
  }
  host.UpdateEventCameraTracks();
  host.UpdateEventScreenTransforms();
  host.ApplyEventCameraState();
  host.UpdateImageTweens();
  host.UpdateWeatherTween();
  if (host.ScanlineOverlayEnabled()) {
    host.DrawScanlineOverlay();
  }
  if (host.MainThreadFinished() &&
      host.EventCameraCompletionMask() == kCameraTracksComplete) {
    if (host.ChainedEventLoaded()) {
      host.SetPhase(PlaybackPhase::kLoading);
      host.SetSource(EventSource::kEventFile);
    } else {
      ReleaseScriptActorControl(host);
      host.SetPhase(PlaybackPhase::kIdle);
    }
    host.SetMainThreadFinished(false);
  }
}

}  // namespace

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/40564.c:1280, 800AACDC; fixed
// source/destination rectangle.
void RestoreScriptTextureRectangle(ScriptVmHost& host) {
  host.MoveTextureRectangle(kSkipTextureMove);
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:356, 800B66A8; report then
// continue.
ScriptFlow ScriptReportInvalidOpcode(const ScriptInstruction& instruction,
                                     ScriptVmHost& host) {
  host.NoteInvalidOpcode(instruction);
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_nop (src/BATTLE/BATTLE.PRG/4DEA8.c:368;
// was func_800B66E4), returns 0.
ScriptFlow ScriptNoOperation(const ScriptInstruction& /*instruction*/,
                             ScriptVmHost& /*host*/) {
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_yield (src/BATTLE/BATTLE.PRG/4DEA8.c:373;
// was func_800B66EC), returns 4.
ScriptFlow ScriptYieldFrame(const ScriptInstruction& /*instruction*/,
                            ScriptVmHost& /*host*/) {
  return Yield();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:378, 800B66F4; completion
// state 4 releases wait.
ScriptFlow ScriptWaitForEventFile(const ScriptInstruction& /*instruction*/,
                                  ScriptVmHost& host) {
  if (host.EventFile() == EventFileStatus::kFailed) {
    host.Refuse(ScriptVmRefusal::kEventFileRead, host.EventId());
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  return host.EventFile() == EventFileStatus::kLoading ? Hold() : Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:400, 800B6744; low-bit music
// policy/forced yield.
ScriptFlow ScriptBeginSkippableCutscene(const ScriptInstruction& instruction,
                                        ScriptVmHost& host) {
  host.SetSkipState(CutsceneSkip::kSkippable);
  host.SetStopsMusicOnSkip(
      instruction.command[EventArgumentSlot("begin_skippable_cutscene",
                                            "keep_music_on_skip")] == 0);
  return host.SkipForced() ? Yield() : Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:412, 800B6778;
// end/marker/stride at 800B67DC-800B6830.
void FinishSkippedCutscene(ScriptLocation scan, ScriptVmHost& host) {
  ResetSkippedPalettes(host);
  RestoreScriptTextureRectangle(host);
  if (FindSoundRestoreMarker(scan, host)) {
    host.SetFlag(kSkipActiveFlag, 0);
    return;
  }
  host.RestartRoomEffectSound();
  host.SetFlag(kSkipActiveFlag, 0);
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:447, 800B6868; skip snapshot
// before clearing.
ScriptFlow ScriptEndCutsceneAndJump(const ScriptInstruction& instruction,
                                    ScriptVmHost& host) {
  return EndCutscene(instruction,
                     ScriptFlow::Branch(instruction.command[EventArgumentSlot(
                         "end_cutscene_and_jump", "target")]),
                     host);
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:464, 800B68C4; independently
// reviewed plain end.
ScriptFlow ScriptEndCutscene(const ScriptInstruction& instruction,
                             ScriptVmHost& host) {
  return EndCutscene(instruction, Advance(), host);
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:693, 800B6FB0; byte mask
// over the pressed word.
ScriptFlow ScriptWaitForButtonAndYield(const ScriptInstruction& instruction,
                                       ScriptVmHost& host) {
  const auto buttons = static_cast<std::uint8_t>(
      instruction
          .command[EventArgumentSlot("wait_for_button_and_yield", "buttons")]);
  return (host.HeldButtons() & buttons) != 0 ? Yield() : Hold();
}

// decomp: BATTLE.PRG vs_battle_script_40_jumpFwdUnlessFlagImm
// (src/BATTLE/BATTLE.PRG/4DEA8.c:1835; was vs_battle_script_jumpFwdIfFlag).
ScriptFlow ScriptBranchOnFlagImmediate(const ScriptInstruction& instruction,
                                       ScriptVmHost& host) {
  constexpr std::string_view kOperation =
      "branch_unless_flag_compares_immediate";
  const ScriptCommand& command = instruction.command;
  const auto flag = host.Flag(command[EventArgumentSlot(kOperation, "flag")]);
  const auto immediate = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "immediate")]);
  const auto test =
      static_cast<std::uint8_t>(command[EventArgumentSlot(kOperation, "test")]);
  if (TestHolds(test, flag, immediate, true)) {
    return Advance();
  }
  return ScriptFlow::Branch(command[EventArgumentSlot(kOperation, "target")]);
}

// decomp: BATTLE.PRG vs_battle_script_41_jumpFwdUnlessFlag
// (src/BATTLE/BATTLE.PRG/4DEA8.c:1899; was vs_battle_script_jumpFwdIfFlags).
ScriptFlow ScriptBranchOnFlagPair(const ScriptInstruction& instruction,
                                  ScriptVmHost& host) {
  constexpr std::string_view kOperation = "branch_unless_flags_compare";
  const ScriptCommand& command = instruction.command;
  const auto left =
      host.Flag(command[EventArgumentSlot(kOperation, "first_flag")]);
  const auto right =
      host.Flag(command[EventArgumentSlot(kOperation, "second_flag")]);
  const auto test =
      static_cast<std::uint8_t>(command[EventArgumentSlot(kOperation, "test")]);
  if (TestHolds(test, left, right, false)) {
    return Advance();
  }
  return ScriptFlow::Branch(command[EventArgumentSlot(kOperation, "target")]);
}

// decomp: BATTLE.PRG jumpFwd aliases (4A0A8.c:1630/1635/1675/1680).
ScriptFlow ScriptJumpForward(const ScriptInstruction& instruction,
                             ScriptVmHost& /*host*/) {
  constexpr std::size_t kTarget = EventArgumentSlot("jump", "target");
  static_assert(kTarget == EventArgumentSlot("jump_45", "target") &&
                kTarget == EventArgumentSlot("jump_4b", "target") &&
                kTarget == EventArgumentSlot("jump_4c", "target"));
  return ScriptFlow::Branch(instruction.command[kTarget]);
}

// decomp: BATTLE.PRG vs_battle_script_46_switchOnFlag
// (src/BATTLE/BATTLE.PRG/4DEA8.c:1972; was vs_battle_script_setFlagImmContext).
ScriptFlow ScriptCacheFlagValue(const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  host.SetCachedFlag(static_cast<std::int8_t>(host.Flag(
      instruction.command[EventArgumentSlot("cache_flag_value", "flag")])));
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_47_jumpFwdCase
// (src/BATTLE/BATTLE.PRG/4DEA8.c:1985; was
// vs_battle_script_jumpFwdIfFlagContext).
ScriptFlow ScriptBranchOnCachedFlag(const ScriptInstruction& instruction,
                                    ScriptVmHost& host) {
  constexpr std::string_view kOperation = "branch_on_cached_flag_case";
  const ScriptCommand& command = instruction.command;
  const auto cached = static_cast<std::uint8_t>(host.CachedFlag());
  if (cached == command[EventArgumentSlot(kOperation, "case_value")]) {
    return ScriptFlow::Branch(command[EventArgumentSlot(kOperation, "target")]);
  }
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_48_endSceneReset
// (src/BATTLE/BATTLE.PRG/4DEA8.c:1997; was func_800B8C44).
ScriptFlow ScriptReturnToSavedAddress(const ScriptInstruction& /*instruction*/,
                                      ScriptVmHost& host) {
  const ScriptLocation saved = host.SubroutineReturn();
  if (saved.Present() && !IsCurrent(saved, host)) {
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  return saved.Present() ? ScriptFlow::JumpTo(saved) : Advance();
}

// decomp: BATTLE.PRG vs_battle_script_49_setLoopCounter
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2009; was func_800B8C54).
ScriptFlow ScriptSetLoopCounter(const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  constexpr std::string_view kOperation = "set_loop_counter";
  const ScriptCommand& command = instruction.command;
  const auto counter = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "counter")]);
  if (counter == kNoLoopCounter) {
    return Advance();
  }
  if (counter >= kLoopCounterCount) {
    host.Refuse(ScriptVmRefusal::kLoopCounter, counter);
    return Advance();
  }
  host.SetLoopCounter(counter,
                      static_cast<std::uint8_t>(
                          command[EventArgumentSlot(kOperation, "count")]));
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_4A_loopCondition
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2024; was vs_battle_script_jumpBackIf).
ScriptFlow ScriptLoopBackward(const ScriptInstruction& instruction,
                              ScriptVmHost& host) {
  constexpr std::string_view kOperation = "loop_backward";
  const ScriptCommand& command = instruction.command;
  const ScriptFlow back =
      ScriptFlow::Branch(command[EventArgumentSlot(kOperation, "distance")]);
  const auto counter = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "counter")]);
  if (counter == kNoLoopCounter) {
    return back;
  }
  if (counter >= kLoopCounterCount) {
    host.Refuse(ScriptVmRefusal::kLoopCounter, counter);
    return Advance();
  }
  const auto remaining =
      static_cast<std::uint8_t>(host.LoopCounter(counter) - 1U);
  host.SetLoopCounter(counter, remaining);
  return remaining != 0 ? back : Advance();
}

// decomp: BATTLE.PRG vs_battle_script_50_modifyFlagImm
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2066; was vs_battle_script_setFlagImm).
ScriptFlow ScriptApplyImmediateFlagOperation(
    const ScriptInstruction& instruction, ScriptVmHost& host) {
  constexpr std::string_view kOperation = "apply_flag_operation_immediate";
  const ScriptCommand& command = instruction.command;
  const int flag = command[EventArgumentSlot(kOperation, "flag")];
  const auto operation = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "operation")]);
  const std::int32_t operand =
      command[EventArgumentSlot(kOperation, "operand")];
  if (static_cast<FlagOperation>(operation) == FlagOperation::kAssign) {
    host.SetFlag(flag, static_cast<std::uint8_t>(operand));
    return Advance();
  }
  if (operation > static_cast<std::uint8_t>(FlagOperation::kAssign)) {
    return Advance();
  }
  std::int32_t result = 0;
  if (Arithmetic(operation, host.Flag(flag), operand, result)) {
    host.SetFlag(flag, static_cast<std::uint8_t>(result));
  }
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_51_modifyFlag
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2119; was vs_battle_script_setFlag).
ScriptFlow ScriptApplyFlagPairOperation(const ScriptInstruction& instruction,
                                        ScriptVmHost& host) {
  constexpr std::string_view kOperation = "apply_flag_pair_operation";
  const ScriptCommand& command = instruction.command;
  const int first = command[EventArgumentSlot(kOperation, "first_flag")];
  const int second = command[EventArgumentSlot(kOperation, "second_flag")];
  const auto operation = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "operation")]);
  switch (static_cast<FlagOperation>(operation)) {
    case FlagOperation::kAbsoluteDifference: {
      const std::int32_t difference = host.Flag(first) - host.Flag(second);
      host.SetFlag(first, static_cast<std::uint8_t>(
                              difference < 0 ? -difference : difference));
      return Advance();
    }
    case FlagOperation::kSwap: {
      const std::uint8_t previous = host.Flag(first);
      host.SetFlag(first, host.Flag(second));
      host.SetFlag(second, previous);
      return Advance();
    }
    case FlagOperation::kAssign:
      host.SetFlag(first, host.Flag(second));
      return Advance();
    default:
      break;
  }
  if (operation > static_cast<std::uint8_t>(FlagOperation::kAssign)) {
    return Advance();
  }
  std::int32_t result = 0;
  if (Arithmetic(operation, host.Flag(first), host.Flag(second), result)) {
    host.SetFlag(first, static_cast<std::uint8_t>(result));
  }
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:2181, 800B9170; count is
// narrowed at 800B91AC.
ScriptFlow ScriptStoreInventoryItemPresence(
    const ScriptInstruction& instruction, ScriptVmHost& host) {
  constexpr std::string_view kOperation = "store_inventory_item_count";
  const ScriptCommand& command = instruction.command;
  const int count = host.CountInventoryItem(static_cast<std::int16_t>(
      command[EventArgumentSlot(kOperation, "item")]));
  host.SetFlag(command[EventArgumentSlot(kOperation, "flag")],
               static_cast<std::uint8_t>(count));
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:2237, 800B9254; packed
// selector at 800B9264.
ScriptFlow ScriptStoreButtonState(const ScriptInstruction& instruction,
                                  ScriptVmHost& host) {
  constexpr std::string_view kOperation = "store_button_state";
  const ScriptCommand& command = instruction.command;
  const int value =
      command[EventArgumentSlot(kOperation, "pressed_source")] != 0
          ? host.PressedButtonsLowByte()
          : host.PreviousButtons();
  host.SetFlag(command[EventArgumentSlot(kOperation, "flag")],
               static_cast<std::uint8_t>(value));
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:2387, 800B94D8; packed bytes
// occupy bits 8-31.
ScriptFlow ScriptConfigureTimer(const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  constexpr std::string_view kOperation = "configure_scene_timer";
  const ScriptCommand& command = instruction.command;
  if (command[EventArgumentSlot(kOperation, "start")] == 0) {
    host.ResetSceneTimer();
    return Advance();
  }
  const auto mode =
      static_cast<std::uint8_t>(command[EventArgumentSlot(kOperation, "mode")]);
  const auto scope = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "scope")]);
  const std::span<const std::int16_t> modes = host.SceneTimerModes();
  const std::span<const std::int16_t> scopes = host.SceneTimerScopes();
  if (mode >= modes.size()) {
    host.Refuse(ScriptVmRefusal::kTimerMode, mode);
    return Advance();
  }
  if (scope >= scopes.size()) {
    host.Refuse(ScriptVmRefusal::kTimerScope, scope);
    return Advance();
  }
  host.StartSceneTimer(modes[mode], scopes[scope], TimerDuration(command));
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:2458, 800B96B0; initialize
// before consumption.
ScriptFlow ScriptWaitForButtonOrTimeout(const ScriptInstruction& instruction,
                                        ScriptVmHost& host) {
  if (!ValidThread(instruction.thread, host)) {
    return Advance();
  }
  constexpr std::string_view kOperation = "wait_for_button_or_timeout";
  const ScriptCommand& command = instruction.command;
  const bool pressed =
      (host.HeldButtons() &
       static_cast<std::uint8_t>(
           command[EventArgumentSlot(kOperation, "buttons")])) != 0;
  const ScriptFlow flow =
      WaitOn(static_cast<std::int16_t>(
                 command[EventArgumentSlot(kOperation, "timeout")]),
             pressed, instruction, host);
  if (flow.kind == ScriptFlowKind::kAdvance) {
    host.ClearHeldButtons();
  }
  return flow;
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:2483, 800B9724; two-byte
// slot and signed nibble.
ScriptFlow ScriptConfigureEasingCurve(const ScriptInstruction& instruction,
                                      ScriptVmHost& host) {
  constexpr std::string_view kOperation = "configure_easing_curve";
  const ScriptCommand& command = instruction.command;
  host.SetCustomEasingCurve(
      command[EventArgumentSlot(kOperation, "curve")],
      {.family = static_cast<std::uint8_t>(
           command[EventArgumentSlot(kOperation, "family")]),
       .power = static_cast<std::int8_t>(
           command[EventArgumentSlot(kOperation, "power")])});
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:3300, 800BB028; selectors
// 0-17 at 8006967C.
ScriptFlow CommandSpecialOperation(const ScriptInstruction& instruction,
                                   ScriptVmHost& host) {
  constexpr std::string_view kOperation = "run_special_operation";
  const ScriptCommand& command = instruction.command;
  const auto operation = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "operation")]);
  const auto argument = static_cast<std::uint8_t>(
      command[EventArgumentSlot(kOperation, "argument")]);
  switch (static_cast<SpecialOperation>(operation)) {
    case SpecialOperation::kRunRewardSequence:
      return RunRewardSequence(host);
    case SpecialOperation::kForceSkip:
      host.SetSkipForced(true);
      return Advance();
    case SpecialOperation::kUnlockAction:
      UnlockActionOnce(argument, host);
      return Advance();
    case SpecialOperation::kCountDispositionActors:
      host.SetFlag(kSpecialResultFlag,
                   static_cast<std::uint8_t>(
                       host.CountActorsByDisposition(kEnemyDisposition)));
      return Advance();
    case SpecialOperation::kSetCameraPitchPreset:
      SetCameraPitchPreset(argument, host);
      return Advance();
    case SpecialOperation::kCallSubroutine:
      return CallSubroutine(instruction, host);
    case SpecialOperation::kQueueAshleyModel:
    case SpecialOperation::kSetEventActorActivity:
    case SpecialOperation::kFreeChainedEvent:
    case SpecialOperation::kSetFieldCameraOverride:
    case SpecialOperation::kPauseSceneTimer:
    case SpecialOperation::kStartCameraOrbitReturn:
    case SpecialOperation::kScaleCameraDuration:
    case SpecialOperation::kFreezeMovingPlatforms:
    case SpecialOperation::kClearGeometryOcclusion:
    case SpecialOperation::kPauseMovingPlatforms:
    case SpecialOperation::kSetVignette:
    case SpecialOperation::kCancelRoomVisit:
      host.ApplySpecialOperation(static_cast<SpecialOperation>(operation),
                                 argument);
      return Advance();
  }
  host.NoteUndefinedSpecialOperation(operation);
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_F0 (src/BATTLE/BATTLE.PRG/4DEA8.c:3448;
// was func_800BB474).
ScriptFlow CommandWaitFrames(const ScriptInstruction& instruction,
                             ScriptVmHost& host) {
  if (!ValidThread(instruction.thread, host)) {
    return Advance();
  }
  return WaitOn(
      static_cast<std::int16_t>(
          instruction.command[EventArgumentSlot("wait_frames", "frames")]),
      false, instruction, host);
}

// decomp: BATTLE.PRG vs_battle_script_F1 (src/BATTLE/BATTLE.PRG/4DEA8.c:3464;
// was func_800BB4CC).
ScriptFlow CommandSetTickSpeed(const ScriptInstruction& instruction,
                               ScriptVmHost& host) {
  host.SetTickSpeed(static_cast<std::uint8_t>(
      instruction.command[EventArgumentSlot("set_tick_speed", "tick_speed")]));
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_F4 (src/BATTLE/BATTLE.PRG/4DEA8.c:3476;
// was func_800BB504).
ScriptFlow CommandWaitScriptContext(const ScriptInstruction& instruction,
                                    ScriptVmHost& host) {
  constexpr std::string_view kOperation = "wait_for_or_stop_script_thread";
  const ScriptCommand& command = instruction.command;
  const int thread = command[EventArgumentSlot(kOperation, "thread")];
  if (command[EventArgumentSlot(kOperation, "stop")] != 0) {
    host.SetThreadCursor(thread, {});
    return Advance();
  }
  return host.ThreadCursor(thread).Present() ? Hold() : Advance();
}

// decomp: BATTLE.PRG vs_battle_script_F5 (src/BATTLE/BATTLE.PRG/4DEA8.c:3486;
// was func_800BB554).
ScriptFlow CommandStartScriptContext(const ScriptInstruction& instruction,
                                     ScriptVmHost& host) {
  if (!IsCurrent(instruction.location, host)) {
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  // The started thread runs the instructions after this one; this thread
  // branches past them.
  constexpr std::string_view kOperation = "start_script_thread";
  const ScriptCommand& command = instruction.command;
  const int thread = command[EventArgumentSlot(kOperation, "thread")];
  if (ValidThread(thread, host)) {
    host.SetThreadCursor(thread, Next(instruction.location));
  }
  return ScriptFlow::Branch(command[EventArgumentSlot(kOperation, "target")]);
}

// decomp: BATTLE.PRG vs_battle_script_F6 (src/BATTLE/BATTLE.PRG/4DEA8.c:3492;
// was func_800BB5A4), returns 3.
ScriptFlow CommandStopScriptContext(const ScriptInstruction& /*instruction*/,
                                    ScriptVmHost& /*host*/) {
  return {.kind = ScriptFlowKind::kStop};
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:3494, 800BB5AC;
// allocate/queue before chained flag.
ScriptFlow CommandLoadNextEvent(const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone || host.ChainedEventLoaded()) {
    host.Refuse(ScriptVmRefusal::kEventFileBusy, host.EventId());
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  const std::int16_t previous = host.EventId();
  host.SetEventId(static_cast<std::int16_t>(
      instruction.command[EventArgumentSlot("load_next_event", "event")]));
  if (!host.AllocateChainedEventBuffer()) {
    host.Refuse(ScriptVmRefusal::kEventBufferAllocation, host.EventId());
    host.SetEventId(previous);
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  if (!QueueEventScriptLoad(EventBuffer::kChained, host)) {
    host.DiscardChainedEventBuffer();
    host.SetEventId(previous);
    return ScriptFlow::Of(ScriptFlowKind::kStop);
  }
  host.SetChainedEventLoaded(true);
  return Advance();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:3503, 800BB604; all eight
// dismissals precede finish.
ScriptFlow CommandFinishEvent(const ScriptInstruction& /*instruction*/,
                              ScriptVmHost& host) {
  int open_text_boxes = 0;
  for (int text_box = 0; text_box < kTextBoxCount; ++text_box) {
    if (host.DismissTextBox(text_box)) {
      ++open_text_boxes;
    }
  }
  if (open_text_boxes != 0) {
    return Hold();
  }
  host.SetTickSpeed(kFieldTickSpeed);
  return ScriptFlow::Of(ScriptFlowKind::kFinish);
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:4895, 800BEB00; playback
// byte query.
PlaybackPhase EventPlaybackState(const ScriptVmHost& host) {
  return host.Phase();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:4897, 800BEB10; source
// nibble/event halfword.
std::int16_t PendingEventSelector(const ScriptVmHost& host) {
  constexpr unsigned kSourceShift = 12;
  return static_cast<std::int16_t>(
      (static_cast<unsigned>(host.Source()) << kSourceShift) |
      static_cast<std::uint16_t>(host.EventId()));
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/4DEA8.c:4936, 800BEC30; requested
// phase latches start.
int RequestEventStart(ScriptVmHost& host) {
  if (host.Phase() == PlaybackPhase::kRequested) {
    host.SetStartConfirmed(true);
  }
  return 1;
}

// decomp: BATTLE.PRG parseEvt (src/BATTLE/BATTLE.PRG/4DEA8.c:5289; was
// func_800BF5F0).
bool InitializeEventScriptData(ScriptLocation data, ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone) {
    host.Refuse(ScriptVmRefusal::kEventFileBusy, host.EventId());
    return false;
  }
  const bool current = IsCurrent(data, host);
  const ScriptProgram* program = current ? host.Program(data.region) : nullptr;
  const bool runnable = data.Present() && program != nullptr &&
                        data.index < program->commands.size();
  if (current && !runnable) {
    host.Refuse(ScriptVmRefusal::kScriptHeader, static_cast<int>(data.index));
  }
  host.SetScriptData(runnable ? data : ScriptLocation{});
  host.SetThreadCursor(0, runnable ? data : ScriptLocation{});
  for (int thread = 1; thread < kScriptThreadCount; ++thread) {
    host.SetThreadCursor(thread, {});
  }
  ResetEventState(host);
  return runnable;
}

// decomp: BATTLE.PRG func_800BF850 (src/BATTLE/BATTLE.PRG/4DEA8.c:5343).
int UpdateEventPlayback(ScriptVmHost& host) {
  switch (host.Phase()) {
    case PlaybackPhase::kIdle:
      return 0;
    case PlaybackPhase::kRequested:
      return ConfirmRequestedEvent(host);
    case PlaybackPhase::kStarting:
      StartEventScript(host);
      return 2;
    case PlaybackPhase::kLoading:
      AwaitEventFile(host);
      return 2;
    case PlaybackPhase::kRunning:
    default:
      RunEventFrame(host);
      return 2;
  }
}

// decomp: BATTLE.PRG func_800BFBB8 (src/BATTLE/BATTLE.PRG/573B8.c:67).
bool ExecuteScriptThread(ScriptThreadId script_thread, ScriptVmHost& host) {
  const int thread = static_cast<int>(script_thread);
  if (!ValidThread(thread, host)) {
    return true;
  }
  if (thread == 0 && host.SkipState() == CutsceneSkip::kSkippable &&
      (host.StartPressed() || host.SkipForced())) {
    BeginCutsceneSkip(host);
  }
  ScriptLocation cursor = host.ThreadCursor(thread);
  if (!cursor.Present()) {
    host.Refuse(ScriptVmRefusal::kMissingCursor, thread);
    return true;
  }
  for (std::size_t steps = 0; steps < kScriptDispatchBudget; ++steps) {
    if (!RunnableAt(cursor, host)) {
      host.SetThreadCursor(thread, {});
      return false;
    }
    const Step step = Follow(host.RunOpcode(cursor, thread), cursor, host);
    if (step.finished) {
      return true;
    }
    if (!step.keep_running) {
      host.SetThreadCursor(thread, step.cursor);
      return false;
    }
    cursor = step.cursor;
  }
  host.Refuse(ScriptVmRefusal::kDispatchBudget,
              static_cast<int>(kScriptDispatchBudget));
  host.SetThreadCursor(thread, {});
  return false;
}

// decomp: BATTLE.PRG func_800BFD9C (src/BATTLE/BATTLE.PRG/573B8.c:87).
void ReleaseScriptActorControl(ScriptVmHost& host) {
  for (int actor = 0; actor < kScriptControlledActorCount; ++actor) {
    if (host.ScriptControlledActor(actor)) {
      host.ResetActorMovement(actor);
    }
  }
  host.FreeEventCamera();
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/573B8.c:154, 800BFE34; byte-indexed
// instruction lengths.
int OpcodeSize(std::uint8_t opcode) {
  const Content::EventOpcodeSpec* spec = Content::FindEventOpcode(opcode);
  return spec != nullptr ? static_cast<int>(spec->length) : 0;
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/573B8.c:156, 800BFE50;
// model/slot/special reference forms.
int ResolveScriptActorReference(std::uint16_t reference, ScriptVmHost& host) {
  switch (reference >> kReferenceKindShift) {
    case kModelReference:
      return host.FindActorByModelId(
          static_cast<int>(reference & kModelIdMask));
    case kSlotReference:
      return static_cast<int>(reference & kSlotMask);
    default:
      return reference;
  }
}

int EvaluateInterpolationCurve(std::int16_t mode, std::int16_t frame,
                               std::int16_t duration, ScriptVmHost& host) {
  const std::int32_t position = std::min(frame, duration);
  const auto ratio = [&](std::int32_t scale) {
    return Core::Math::R3000Quotient(position * scale, duration);
  };
  switch (static_cast<EasingMode>(mode)) {
    case EasingMode::kLinear:
      return ratio(kOne);
    case EasingMode::kEaseOut:
      return Core::Math::Sine(ratio(kQuarterTurn));
    case EasingMode::kEaseInOut:
      return (Core::Math::Cosine(ratio(kHalfTurn) + kHalfTurn) + kOne) >> 1;
    case EasingMode::kEaseIn:
      return Core::Math::Sine(ratio(kQuarterTurn) - kQuarterTurn) + kOne;
    default:
      break;
  }
  const int curve = mode - static_cast<int>(EasingMode::kCustomFirst);
  if (curve < 0 || curve >= kCustomEasingCurveCount) {
    host.Refuse(ScriptVmRefusal::kEasingMode, mode);
    return ratio(kOne);
  }
  const EasingCurve easing = host.CustomEasingCurve(curve);
  return CurveOf(static_cast<CurveFamily>(easing.family),
                 RaiseFraction(ratio(kOne), easing.power));
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/573B8.c:177, 800C00E8; queue into
// owned selected buffer.
bool QueueEventScriptLoad(EventBuffer destination, ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone) {
    host.Refuse(ScriptVmRefusal::kEventFileBusy, host.EventId());
    return false;
  }
  if (!host.QueueEventFileLoad(host.EventId(), destination)) {
    host.Refuse(ScriptVmRefusal::kEventFileQueue, host.EventId());
    return false;
  }
  return true;
}

// decomp: BATTLE.PRG src/BATTLE/BATTLE.PRG/573B8.c:185, 800C0150; all 17 loaded
// actor slots.
void ResetCutsceneActorsToIdle(ScriptVmHost& host) {
  for (int actor = 0; actor < kScriptControlledActorCount; ++actor) {
    if (host.ActorPresent(actor)) {
      host.PlayActorIdleAnimation(actor);
    }
  }
}

// decomp: INITBTL.PRG src/BATTLE/INITBTL.PRG/12AC.c:116, 800FAAAC; reset and
// allocate event work buffers.
bool InitializeScriptOpcodeTable(ScriptVmHost& host) {
  if (host.EventFile() != EventFileStatus::kNone) {
    host.CancelEventFile();
  }
  host.DiscardChainedEventBuffer();
  host.SetChainedEventLoaded(false);
  host.SetSubroutineReturn({});
  ClearScriptViews(host);
  host.SetAmbientSoundSuspended(false);
  host.SetPhase(PlaybackPhase::kIdle);
  host.SetStartConfirmed(false);
  host.SetMainThreadFinished(false);
  for (int thread = 0; thread < kScriptThreadCount; ++thread) {
    host.SetThreadCursor(thread, {});
    host.SetWaitFrames(thread, 0);
  }
  host.SetRoomChangeState(0);
  if (!host.AllocateEventBuffers()) {
    host.Refuse(ScriptVmRefusal::kEventBufferAllocation, 0);
    return false;
  }
  return true;
}

}  // namespace VS::Event
