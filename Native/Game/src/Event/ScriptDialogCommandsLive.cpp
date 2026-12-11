// Hand-maintained (tools/port/owned.csv).
// Binds the typed event script dialog commands (ScriptDialogCommands.cpp) to
// the event VM's opcode slots, the menu text boxes, the script's dialog
// strings, the script flags and the string context integers.
#include "Event/ScriptDialogCommandsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <string>

#include "Battle/TargetingState.hpp"
#include "Battle/TextBoxes.hpp"
#include "Core/Diagnostics.hpp"
#include "Event/ScriptActorCommandsLive.hpp"
#include "Event/ScriptDialogCommands.hpp"
#include "Event/ScriptDialogOpcodes.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::SVECTOR;

namespace {
namespace event = VS::Event;

static_assert(std::size(VS::Menu::textBoxes) ==
              static_cast<std::size_t>(event::kTextBoxCount));
static_assert(std::size(event::isTextBoxAwaitingClose) >=
              static_cast<std::size_t>(event::kTextBoxCount));
static_assert(std::size(VS::Battle::stringContext.integers) ==
              static_cast<std::size_t>(event::kDialogIntegerCount));

constexpr unsigned kAlignmentMask = 0x3;
constexpr unsigned kFramePartMask = 0xF;
std::array<event::ScriptDataLease, event::kTextBoxCount + 1> dialogOwners{};

bool ContainsDialogText(const event::ScriptDataLease& lease,
                        const char* text) noexcept {
  const auto bytes = lease.source.Bytes();
  const auto base = reinterpret_cast<std::uintptr_t>(bytes.data());
  const auto pointer = reinterpret_cast<std::uintptr_t>(text);
  return base != 0 && pointer >= base && pointer - base < bytes.size();
}

bool RetainedDialogText(const char* text) noexcept {
  return std::ranges::any_of(dialogOwners, [text](const auto& owner) {
    return ContainsDialogText(owner, text);
  });
}

void ClearRetainedDialogText(VS::Menu::TextBoxState& box) noexcept {
  if (RetainedDialogText(box.text)) {
    box.text = nullptr;
  }
}

void PruneDialogOwners() noexcept {
  for (auto& box : VS::Menu::textBoxes) {
    if (box.state == 0) {
      ClearRetainedDialogText(box);
    }
  }
  for (auto& owner : dialogOwners) {
    const bool borrowed =
        std::ranges::any_of(VS::Menu::textBoxes, [&owner](const auto& box) {
          return ContainsDialogText(owner, box.text);
        });
    if (!borrowed) {
      owner = {};
    }
  }
}

bool RetainDialogOwner(const event::ScriptDataLease& lease) {
  PruneDialogOwners();
  const auto bytes = lease.source.Bytes();
  for (auto& owner : dialogOwners) {
    const auto retained = owner.source.Bytes();
    if (retained.data() == bytes.data() && retained.size() == bytes.size()) {
      return true;
    }
  }
  for (auto& owner : dialogOwners) {
    if (owner.source.Bytes().empty()) {
      owner = lease;
      return true;
    }
  }
  return false;
}

void RefuseNativeDialog(int box, int string_id) {
  VS::Core::Warnf("event", "Native dialog string refused: box=%d string=%d",
                  box, string_id);
}

void Require(bool valid, const char* message) {
  if (!valid) {
    VS::Core::Errorf("event", "%s", message);
    std::abort();
  }
}

const char* RefusalText(event::ScriptDialogRefusal refusal) {
  switch (refusal) {
    case event::ScriptDialogRefusal::kTextBox:
      return "a text box past the menu's boxes";
    case event::ScriptDialogRefusal::kDialogInteger:
      return "a string integer past the string context";
    case event::ScriptDialogRefusal::kShortCommand:
      return "an instruction shorter than its operands";
  }
  return "an unknown request";
}

// The core checks every box against kTextBoxCount before it reaches the host.
VS::Menu::TextBoxState& Box(int box) {
  VS::Menu::TextBoxState* state = VS::Menu::LiveTextBox(box);
  Require(state != nullptr, "Script dialog text box is missing");
  return *state;
}

class LiveScriptDialogHost final : public event::ScriptDialogHost {
 public:
  void Refuse(event::ScriptDialogRefusal refusal, int value) override {
    VS::Core::Warnf("event", "Script dialog command refused %s (%d)",
                    RefusalText(refusal), value);
  }

  [[nodiscard]] int ResolveActor(std::uint16_t reference) override {
    return VS::Event::ResolveLiveScriptActorReference(reference);
  }
  [[nodiscard]] bool SkipActive() const override {
    return event::LiveCutsceneSkipping();
  }
  [[nodiscard]] event::DialogOrigin ActorDialogOrigin(int actor) override {
    SVECTOR anchor{};
    static_cast<void>(event::LiveActorDialogAnchor(actor, &anchor));
    return {.x = anchor.vx, .y = anchor.vy, .heading = anchor.vz};
  }

  void InitTextBox(int box, const event::TextBoxLayout& layout) override {
    ClearRetainedDialogText(Box(box));
    PruneDialogOwners();
    VS::Menu::InitLiveTextBox(box, layout.flags, layout.x, layout.y,
                              layout.chars_per_line, layout.line_count,
                              layout.center_x, layout.center_y);
  }
  [[nodiscard]] event::TextBoxFrame Frame(int box) const override {
    const VS::Menu::TextBoxState& state = Box(box);
    return {.x = state.x,
            .y = state.y,
            .chars_per_line = static_cast<std::uint8_t>(state.chars_per_line),
            .line_count = static_cast<std::uint8_t>(state.line_count)};
  }
  void SetSpeakerTexture(int box, int texture) override {
    Box(box).flags.speaker_texture =
        static_cast<unsigned>(texture) & event::kSpeakerTextureMask;
  }
  void SetSpeakerAnimation(int box, int animation) override {
    Box(box).speaker_animation = static_cast<std::int16_t>(animation);
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the box fields.
  void SetAnchorStyle(int box, int alignment, int frame_part) override {
    VS::Menu::TextBoxState& state = Box(box);
    state.flags.alignment = static_cast<unsigned>(alignment) & kAlignmentMask;
    state.flags.frame_part = static_cast<unsigned>(frame_part) & kFramePartMask;
  }
  void SetOpenDuration(int box, int ticks) override {
    Box(box).open_duration = static_cast<std::int8_t>(ticks);
  }
  [[nodiscard]] event::DialogAnchor TextBoxAnchor(int preset, int orientation,
                                                  int columns,
                                                  int lines) override {
    const VS::Menu::TextAnchor anchor =
        VS::Menu::LiveTextBoxAnchor(preset, orientation, columns, lines);
    return {.x = anchor.x,
            .y = anchor.y,
            .alignment = anchor.alignment,
            .frame_part = anchor.frame_part};
  }

  [[nodiscard]] bool AwaitingClose(int box) const override {
    return event::isTextBoxAwaitingClose[box] != 0;
  }
  void SetAwaitingClose(int box, bool awaiting) override {
    event::isTextBoxAwaitingClose[box] = awaiting ? 1 : 0;
  }
  // The script's dialog strings open with a table of half-word offsets, from
  // the start of the strings, of each string.
  void ShowDialogString(int box, int string_id) override {
    const auto lease = event::LeaseLiveDialogStrings();
    if (!lease) {
      RefuseNativeDialog(box, string_id);
      return;
    }
    const auto bytes = lease->Bytes();
    if (!bytes) {
      RefuseNativeDialog(box, string_id);
      return;
    }
    const auto text = event::ResolveDialogString(*bytes, string_id);
    if (!text || !RetainDialogOwner(*lease)) {
      RefuseNativeDialog(box, string_id);
      return;
    }
    static_cast<void>(VS::Menu::SetLiveTextBoxText(
        box, const_cast<char*>(reinterpret_cast<const char*>(text->data()))));
    PruneDialogOwners();
  }
  [[nodiscard]] int PollTextBox(int box) override {
    return VS::Menu::SetLiveTextBoxText(box, nullptr);
  }
  void SetTextBoxSelection(int selection) override {
    VS::State::stateFlags.text_box_selection = static_cast<char>(selection);
  }
  [[nodiscard]] int DismissTextBox(int box) override {
    const int result = VS::Menu::DismissLiveTextBox(box);
    PruneDialogOwners();
    return result;
  }
  [[nodiscard]] bool SelectionActive() const override {
    return event::isTextSelectionActive != 0;
  }
  void SetSelectionActive(bool active) override {
    event::isTextSelectionActive = active ? 1 : 0;
  }
  [[nodiscard]] int SelectTextBoxChoice(std::uint8_t box_mask) override {
    return VS::Menu::SelectLiveTextBoxChoice(box_mask);
  }

  [[nodiscard]] std::uint8_t ScriptFlag(int id) override {
    return VS::State::LiveScriptFlag(id);
  }
  void SetScriptFlag(int id, int value) override {
    VS::State::SetLiveScriptFlag(id, value);
  }
  void SetDialogInteger(int slot, int value) override {
    VS::Battle::stringContext.integers[slot] = value;
  }
};

using Handler = event::ScriptStep (*)(event::ScriptCommand,
                                      event::ScriptDialogHost&);

event::ScriptFlow RunCommand(Handler handler,
                             const event::ScriptInstruction& instruction,
                             std::size_t length, event::ScriptVmHost& vm) {
  const auto operands = event::InstructionOperands(instruction, length, vm);
  if (!operands) {
    return event::ScriptFlow::Of(event::ScriptFlowKind::kStop);
  }
  LiveScriptDialogHost host;
  return event::FlowOf(handler(*operands, host));
}
}  // namespace

namespace VS::Event {

void PruneLiveScriptDialogText() noexcept { PruneDialogOwners(); }

void ReleaseLiveScriptDialogText() noexcept {
  for (auto& box : VS::Menu::textBoxes) {
    ClearRetainedDialogText(box);
  }
  std::ranges::fill(dialogOwners, ScriptDataLease{});
}

}  // namespace VS::Event

// decomp: vs_battle_script_10_initTextBox (src/BATTLE/BATTLE.PRG/4DEA8.c:489;
// was vs_battle_script_initTextBox), opcode 0x10
VS::Event::ScriptFlow VS::Event::ScriptInitDialogBoxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptInitDialogBox, instruction,
                    event::kInitDialogBoxLength, vm);
}

// decomp: vs_battle_script_11_showTextBox (src/BATTLE/BATTLE.PRG/4DEA8.c:529;
// was vs_battle_script_showTextBox), opcode 0x11
VS::Event::ScriptFlow VS::Event::ScriptShowDialogTextOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptShowDialogText, instruction,
                    event::kShowDialogTextLength, vm);
}

// decomp: vs_battle_script_12_dismissTextBox
// (src/BATTLE/BATTLE.PRG/4DEA8.c:567; was vs_battle_script_dismissTextBox),
// opcode 0x12
VS::Event::ScriptFlow VS::Event::ScriptDismissDialogBoxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptDismissDialogBox, instruction,
                    event::kDismissDialogBoxLength, vm);
}

// decomp: vs_battle_script_13_initTextBoxNearActor
// (src/BATTLE/BATTLE.PRG/4DEA8.c:630; was func_800B6D48), opcode 0x13
VS::Event::ScriptFlow VS::Event::ScriptInitActorDialogBoxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptInitActorDialogBox, instruction,
                    event::kInitActorDialogBoxLength, vm);
}

// decomp: vs_battle_script_14_dismissTextBoxAndWait
// (src/BATTLE/BATTLE.PRG/4DEA8.c:683; was func_800B6F8C), opcode 0x14
VS::Event::ScriptFlow VS::Event::ScriptWaitForDialogDismissalOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptWaitForDialogDismissal, instruction,
                    event::kWaitForDialogDismissalLength, vm);
}

// decomp: vs_battle_script_1B_setPrintfArgInt
// (src/BATTLE/BATTLE.PRG/4DEA8.c:816; was
// vs_battle_script_setStringContextInt), opcode 0x1B
VS::Event::ScriptFlow VS::Event::ScriptSetDialogIntegerOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptSetDialogInteger, instruction,
                    event::kSetDialogIntegerLength, vm);
}

// decomp: vs_battle_script_1D_setTextBoxAnimationDuration
// (src/BATTLE/BATTLE.PRG/4DEA8.c:848; was func_800B7358), opcode 0x1D
VS::Event::ScriptFlow VS::Event::ScriptSetDialogTransitionDurationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptSetDialogTransitionDuration, instruction,
                    event::kSetDialogTransitionDurationLength, vm);
}

// decomp: vs_battle_script_1C_selectTextBox (src/BATTLE/BATTLE.PRG/4DEA8.c:861;
// was vs_battle_script_selectTextBox), opcode 0x1C
VS::Event::ScriptFlow VS::Event::ScriptSelectDialogChoiceOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptSelectDialogChoice, instruction,
                    event::kSelectDialogChoiceLength, vm);
}

// decomp: vs_battle_script_5B_setTextBoxSpeaker
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2405; was func_800B9564), opcode 0x5B
VS::Event::ScriptFlow VS::Event::ScriptSetDialogSpeakerOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptSetDialogSpeaker, instruction,
                    event::kSetDialogSpeakerLength, vm);
}
