#pragma once
// Hand-maintained (tools/port/owned.csv).
// A typed event script ready to run (#202): an event file, a room's entry or
// door script or the built-in subroutine, built from Content::EventScript.
// The VM addresses its commands by instruction index; the dialog, frame and
// vibration opcodes read its other tables. Nothing here keeps the original
// byte layout or its size limits.
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EventScript.hpp"
#include "Core/String/DialogText.hpp"
#include "Event/ScriptCommand.hpp"
#include "Input/Controller.hpp"
#include "Menu/TextBoxFrames.hpp"

namespace VS::Event {

struct ScriptProgram {
  std::vector<ScriptCommand> commands;
  std::vector<Core::String::DialogText> dialog;
  // Text box frame styles kEventFrameStyleFirst.. (lower styles are built in).
  std::array<std::optional<Menu::FrameDefinition>, Content::kEventFrameStyles>
      frame_styles{};
  // Vibration patterns as the controller plays them, by pattern number.
  std::array<std::optional<Input::VibrationSteps>,
             Content::kEventVibrationPatterns>
      vibrations{};
};

// A validated program for `script`, or the first problem naming `where`.
[[nodiscard]] std::expected<std::shared_ptr<const ScriptProgram>, std::string>
MakeScriptProgram(const Content::EventScript& script, std::string_view where);

// An empty line is distinct from an absent one.
using DialogLineView = std::span<const Core::String::DialogToken>;
[[nodiscard]] std::optional<DialogLineView> ProgramDialogLine(
    const ScriptProgram& program, std::size_t index);
// Frame style `style` (kEventFrameStyleFirst..) or null when the program does
// not define it.
[[nodiscard]] const Menu::FrameDefinition* ProgramFrameStyle(
    const ScriptProgram& program, int style);
// Vibration pattern `pattern`, or null when the program does not define it.
[[nodiscard]] const Input::VibrationSteps* ProgramVibration(
    const ScriptProgram& program, int pattern);

}  // namespace VS::Event
