// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptDialogCommands.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Event {
namespace {
using Core::Math::SquareRootInteger;
using Core::Math::WrappingAdd;
using Core::Math::WrappingMultiply;

constexpr unsigned kOpenStyleShift = 4;
constexpr unsigned kAlignmentShift = 6;
constexpr unsigned kFrameStyleShift = 8;
constexpr unsigned kFramePartShift = 12;

// Script screen coordinates: x in 2-pixel units, both offset by 32 pixels.
constexpr int kScriptXScale = 2;
constexpr int kScriptScreenOffset = 32;

// The screen area dialog boxes are clamped into.
constexpr int kScreenMargin = 4;
constexpr int kScreenRight = 320;
constexpr int kScreenBottom = 216;

// An actor's heading, in 4096ths of a turn, rounded to the side it faces.
constexpr int kQuarterTurn = 1024;
constexpr int kQuadrantMask = 0xC00;
constexpr unsigned kQuadrantShift = 10;
constexpr int kOrientationStep = 4;

// Speaker references at and past this one name no actor.
constexpr std::uint16_t kNonActorSpeaker = 0x2000;

constexpr unsigned kByteBits = 8;
enum class IntegerFormat : std::uint8_t {
  kUnsignedByte = 0,
  kSignedByte = 1,
  kUnsignedHalf = 2,
  kSignedHalf = 3,
};

// Refuses a box id past the text boxes.
[[nodiscard]] bool ValidBox(unsigned box, ScriptDialogHost& host) {
  if (box < static_cast<unsigned>(kTextBoxCount)) {
    return true;
  }
  host.Refuse(ScriptDialogRefusal::kTextBox, static_cast<int>(box));
  return false;
}

[[nodiscard]] std::uint16_t InitFlags(const ScriptCommand& command) {
  return static_cast<std::uint16_t>(
      command[EventArgumentSlot("init_dialog_box", "box_kind")] |
      (command[EventArgumentSlot("init_dialog_box", "open_style")]
       << kOpenStyleShift) |
      (command[EventArgumentSlot("init_dialog_box", "alignment")]
       << kAlignmentShift) |
      (command[EventArgumentSlot("init_dialog_box", "frame_style")]
       << kFrameStyleShift) |
      (command[EventArgumentSlot("init_dialog_box", "frame_part")]
       << kFramePartShift));
}

[[nodiscard]] std::uint16_t ActorInitFlags(const ScriptCommand& command) {
  return static_cast<std::uint16_t>(
      command[EventArgumentSlot("init_actor_dialog_box", "box_kind")] |
      (command[EventArgumentSlot("init_actor_dialog_box", "open_style")]
       << kOpenStyleShift) |
      (command[EventArgumentSlot("init_actor_dialog_box", "alignment")]
       << kAlignmentShift) |
      (command[EventArgumentSlot("init_actor_dialog_box", "anchor_preset")]
       << kFrameStyleShift) |
      (command[EventArgumentSlot("init_actor_dialog_box", "frame_part")]
       << kFramePartShift));
}

// The layout an init command sets: centred on the box itself when the
// command names it twice, else on the open box it names.
[[nodiscard]] std::optional<TextBoxLayout> InitLayout(
    const ScriptCommand& command, ScriptDialogHost& host) {
  const auto box = static_cast<unsigned>(
      command[EventArgumentSlot("init_dialog_box", "box")]);
  const auto centring_box = static_cast<unsigned>(
      command[EventArgumentSlot("init_dialog_box", "centring_box")]);
  const int left = command[EventArgumentSlot("init_dialog_box", "x")];
  const int top = command[EventArgumentSlot("init_dialog_box", "y")];
  TextBoxLayout layout{
      .flags = InitFlags(command),
      .x = (left * kScriptXScale) - kScriptScreenOffset,
      .y = top - kScriptScreenOffset,
      .chars_per_line =
          command[EventArgumentSlot("init_dialog_box", "chars_per_line")],
      .line_count = command[EventArgumentSlot("init_dialog_box", "line_count")],
  };
  if (!ValidBox(box, host)) {
    return std::nullopt;
  }
  if (box == centring_box) {
    layout.center_x = static_cast<std::int16_t>(
        layout.x + (DialogBoxWidth(layout.chars_per_line) >> 1));
    layout.center_y = static_cast<std::int16_t>(
        layout.y + (DialogBoxHeight(layout.line_count) >> 1));
    return layout;
  }
  if (!ValidBox(centring_box, host)) {
    return std::nullopt;
  }
  const TextBoxFrame frame = host.Frame(static_cast<int>(centring_box));
  layout.center_x = static_cast<std::int16_t>(
      frame.x + (DialogBoxWidth(frame.chars_per_line) >> 1));
  layout.center_y = static_cast<std::int16_t>(
      frame.y + (DialogBoxHeight(frame.line_count) >> 1));
  return layout;
}

// Clamps one axis of a box into [kScreenMargin, limit - size]: the clamped
// start, and how far it moved, as the original's 16-bit locals.
struct AxisClamp {
  std::int16_t start;
  std::int16_t moved;
};
[[nodiscard]] AxisClamp ClampAxis(std::int16_t start, int size, int limit) {
  if (start < kScreenMargin) {
    return {.start = kScreenMargin,
            .moved = static_cast<std::int16_t>(kScreenMargin - start)};
  }
  if (start + size > limit) {
    const auto clamped = static_cast<std::int16_t>(limit - size);
    return {.start = clamped,
            .moved = static_cast<std::int16_t>(clamped - start)};
  }
  return {.start = start, .moved = 0};
}

[[nodiscard]] int ReadDialogInteger(IntegerFormat format, int flag,
                                    ScriptDialogHost& host) {
  switch (format) {
    case IntegerFormat::kUnsignedByte:
      return host.ScriptFlag(flag);
    case IntegerFormat::kSignedByte:
      return static_cast<std::int8_t>(host.ScriptFlag(flag));
    case IntegerFormat::kUnsignedHalf:
    case IntegerFormat::kSignedHalf:
      break;
  }
  const unsigned low = host.ScriptFlag(flag);
  const unsigned high = host.ScriptFlag(flag + 1);
  const auto half = static_cast<std::uint16_t>(low | (high << kByteBits));
  if (format == IntegerFormat::kSignedHalf) {
    return static_cast<std::int16_t>(half);
  }
  return half;
}

}  // namespace

// decomp: vs_battle_script_11_showTextBox (src/BATTLE/BATTLE.PRG/4DEA8.c:529;
// was vs_battle_script_showTextBox).
std::expected<std::span<const std::uint8_t>, DialogStringError>
ResolveDialogString(const ScriptProgram& program, std::size_t index) {
  const auto line = ProgramDialogLine(program, index);
  if (!line) {
    return std::unexpected(DialogStringError::kIndex);
  }
  return *line;
}

DialogPlacement CalcDialogAnchorPlacement(DialogOrigin origin,
                                          const DialogAnchor& anchor,
                                          int columns, int lines) {
  const auto x = static_cast<std::int16_t>(origin.x + anchor.x);
  const auto y = static_cast<std::int16_t>(origin.y + anchor.y);
  const AxisClamp horizontal =
      ClampAxis(x, DialogBoxWidth(columns), kScreenRight);
  const AxisClamp vertical =
      ClampAxis(y, DialogBoxHeight(lines), kScreenBottom);
  DialogPlacement placement{.anchor = anchor,
                            .screen_x = horizontal.start,
                            .screen_y = vertical.start};
  placement.fits = horizontal.moved == 0 && vertical.moved == 0;
  if (!placement.fits) {
    placement.clamp_distance = SquareRootInteger(
        WrappingAdd(WrappingMultiply(horizontal.moved, horizontal.moved),
                    WrappingMultiply(vertical.moved, vertical.moved)));
  }
  return placement;
}

ScriptStep ScriptInitDialogBox(const ScriptCommand& command,
                               ScriptDialogHost& host) {
  const auto layout = InitLayout(command, host);
  if (!layout) {
    return ScriptStep::kAdvance;
  }
  const int box = command[EventArgumentSlot("init_dialog_box", "box")];
  host.InitTextBox(box, *layout);
  host.SetSpeakerAnimation(
      box, command[EventArgumentSlot("init_dialog_box", "speaker_animation")]);
  const auto speaker = static_cast<std::int16_t>(
      command[EventArgumentSlot("init_dialog_box", "speaker")]);
  if (speaker < static_cast<std::int16_t>(kNonActorSpeaker)) {
    host.SetSpeakerTexture(
        box, host.ResolveActor(static_cast<std::uint16_t>(speaker)) &
                 kSpeakerTextureMask);
  }
  return ScriptStep::kAdvance;
}

ScriptStep ScriptShowDialogText(const ScriptCommand& command,
                                ScriptDialogHost& host) {
  const int box = command[EventArgumentSlot("show_dialog_text", "box")];
  if (!ValidBox(static_cast<unsigned>(box), host)) {
    return ScriptStep::kAdvance;
  }
  if (!host.AwaitingClose(box)) {
    host.ShowDialogString(
        box, command[EventArgumentSlot("show_dialog_text", "text")]);
    if (command[EventArgumentSlot("show_dialog_text", "no_wait")] == 0) {
      host.SetAwaitingClose(box, true);
      return ScriptStep::kHold;
    }
    return ScriptStep::kAdvance;
  }
  const int result = host.PollTextBox(box);
  if (result < 0) {
    return ScriptStep::kHold;
  }
  if (result > 0) {
    host.SetTextBoxSelection(result);
  }
  host.SetAwaitingClose(box, false);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptDismissDialogBox(const ScriptCommand& command,
                                  ScriptDialogHost& host) {
  const int box = command[EventArgumentSlot("dismiss_dialog_box", "box")];
  if (ValidBox(static_cast<unsigned>(box), host)) {
    static_cast<void>(host.DismissTextBox(box));
  }
  return ScriptStep::kAdvance;
}

ScriptStep ScriptInitActorDialogBox(const ScriptCommand& command,
                                    ScriptDialogHost& host) {
  const int box = command[EventArgumentSlot("init_actor_dialog_box", "box")];
  if (!ValidBox(static_cast<unsigned>(box), host)) {
    return ScriptStep::kAdvance;
  }
  const DialogOrigin origin =
      host.ActorDialogOrigin(host.ResolveActor(static_cast<std::uint16_t>(
          command[EventArgumentSlot("init_actor_dialog_box", "actor")])));
  const int quadrant =
      ((origin.heading - kQuarterTurn) & kQuadrantMask) >> kQuadrantShift;
  const int preset =
      command[EventArgumentSlot("init_actor_dialog_box", "anchor_preset")];
  const int columns =
      command[EventArgumentSlot("init_actor_dialog_box", "columns")];
  const int lines =
      command[EventArgumentSlot("init_actor_dialog_box", "lines")];

  std::array<DialogPlacement, kDialogPlacementOrder.size()> placements{};
  std::size_t best = placements.size();
  for (std::size_t side = 0; side < placements.size(); ++side) {
    const int orientation =
        (quadrant ^ kDialogPlacementOrder[side]) * kOrientationStep;
    placements[side] = CalcDialogAnchorPlacement(
        origin, host.TextBoxAnchor(preset, orientation, columns, lines),
        columns, lines);
    if (placements[side].fits) {
      best = side;
      break;
    }
  }
  if (best == placements.size()) {
    best = 0;
    for (std::size_t side = 1; side < placements.size(); ++side) {
      if (placements[best].clamp_distance > placements[side].clamp_distance) {
        best = side;
      }
    }
  }

  const DialogPlacement& placement = placements[best];
  host.InitTextBox(
      box, TextBoxLayout{
               .flags = ActorInitFlags(command),
               .x = placement.screen_x,
               .y = placement.screen_y,
               .chars_per_line = columns,
               .line_count = lines,
               .center_x = placement.screen_x + (DialogBoxWidth(columns) >> 1),
               .center_y = placement.screen_y + (DialogBoxHeight(lines) >> 1),
           });
  host.SetSpeakerTexture(box, kActorDialogSpeakerTexture);
  host.SetAnchorStyle(box, placement.anchor.alignment,
                      placement.anchor.frame_part);
  host.SetSpeakerAnimation(
      box,
      command[EventArgumentSlot("init_actor_dialog_box", "speaker_animation")]);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptWaitForDialogDismissal(const ScriptCommand& command,
                                        ScriptDialogHost& host) {
  const int box =
      command[EventArgumentSlot("wait_for_dialog_dismissal", "box")];
  if (!ValidBox(static_cast<unsigned>(box), host)) {
    return ScriptStep::kAdvance;
  }
  return host.DismissTextBox(box) != 0 ? ScriptStep::kHold
                                       : ScriptStep::kAdvance;
}

ScriptStep ScriptSetDialogInteger(const ScriptCommand& command,
                                  ScriptDialogHost& host) {
  const int slot = command[EventArgumentSlot("set_dialog_integer", "slot")];
  if (slot >= kDialogIntegerCount) {
    host.Refuse(ScriptDialogRefusal::kDialogInteger, slot);
    return ScriptStep::kAdvance;
  }
  const int flag = command[EventArgumentSlot("set_dialog_integer", "flag")];
  const auto format = static_cast<IntegerFormat>(
      command[EventArgumentSlot("set_dialog_integer", "format")]);
  host.SetDialogInteger(slot, ReadDialogInteger(format, flag, host));
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetDialogTransitionDuration(const ScriptCommand& command,
                                             ScriptDialogHost& host) {
  host.SetOpenDuration(
      command[EventArgumentSlot("set_dialog_transition_duration", "box")],
      command[EventArgumentSlot("set_dialog_transition_duration", "duration")]);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSelectDialogChoice(const ScriptCommand& command,
                                    ScriptDialogHost& host) {
  if (host.SkipActive()) {
    return ScriptStep::kAdvance;
  }
  const auto box_mask = static_cast<std::uint8_t>(
      command[EventArgumentSlot("select_dialog_choice", "box_mask")]);
  if (!host.SelectionActive()) {
    static_cast<void>(host.SelectTextBoxChoice(box_mask));
    host.SetSelectionActive(true);
    return ScriptStep::kHold;
  }
  const auto choice =
      static_cast<std::int16_t>(host.SelectTextBoxChoice(box_mask));
  if (choice == 0) {
    return ScriptStep::kHold;
  }
  host.SetScriptFlag(kDialogChoiceFlag, choice);
  host.SetSelectionActive(false);
  return ScriptStep::kAdvance;
}

ScriptStep ScriptSetDialogSpeaker(const ScriptCommand& command,
                                  ScriptDialogHost& host) {
  const auto box = static_cast<unsigned>(
      command[EventArgumentSlot("set_dialog_speaker", "box")]);
  if (!ValidBox(box, host)) {
    return ScriptStep::kAdvance;
  }
  const auto speaker = static_cast<std::uint16_t>(
      command[EventArgumentSlot("set_dialog_speaker", "speaker")]);
  const int texture = speaker < kNonActorSpeaker
                          ? host.ResolveActor(speaker) & kSpeakerTextureMask
                          : kNoSpeakerTexture;
  host.SetSpeakerTexture(static_cast<int>(box), texture);
  host.SetSpeakerAnimation(
      static_cast<int>(box),
      command[EventArgumentSlot("set_dialog_speaker", "speaker_animation")]);
  return ScriptStep::kAdvance;
}

}  // namespace VS::Event
