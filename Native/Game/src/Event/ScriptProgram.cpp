// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptProgram.hpp"

#include <cstddef>
#include <format>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace VS::Event {
namespace {

Input::VibrationMotorSteps MotorStepsOf(
    const Content::EventVibrationEnvelope& envelope) {
  Input::VibrationMotorSteps motor;
  motor.steps.reserve(envelope.steps.size());
  for (const Content::EventVibrationStep& step : envelope.steps) {
    motor.steps.push_back({.frames = step.frames, .level = step.level});
  }
  motor.end_level = envelope.end_level;
  return motor;
}

Input::VibrationSteps VibrationStepsOf(
    const Content::EventVibration& vibration) {
  Input::VibrationSteps steps;
  std::span(steps.motors)[static_cast<std::size_t>(Input::Motor::kSmall)] =
      MotorStepsOf(vibration.small_motor);
  std::span(steps.motors)[static_cast<std::size_t>(Input::Motor::kLarge)] =
      MotorStepsOf(vibration.large_motor);
  return steps;
}

Menu::FrameDefinition FrameOf(const Content::EventFrameShape& shape) {
  Menu::FrameDefinition frame;
  frame.base_vertices = shape.base_vertices;
  frame.base_faces = shape.faces.size();
  frame.vertices = shape.vertices;
  frame.faces.assign(shape.faces.begin(), shape.faces.end());
  std::size_t next_vertex = frame.base_vertices;
  for (const Content::EventFramePart& part : shape.parts) {
    frame.parts.push_back({.start_edge = part.start_edge,
                           .resume_edge = part.resume_edge,
                           .first_vertex = next_vertex,
                           .vertex_count = part.vertex_count,
                           .first_face = frame.faces.size(),
                           .face_count = part.faces.size()});
    next_vertex += part.vertex_count;
    frame.faces.insert(frame.faces.end(), part.faces.begin(), part.faces.end());
  }
  return frame;
}

std::expected<void, std::string> AddText(const Content::EventScript& script,
                                         std::string_view where,
                                         ScriptProgram& program) {
  for (const Content::EventLine& line : script.text) {
    const auto encoded = Content::EncodeEventText(line.markup, line.id);
    if (!encoded) {
      return std::unexpected(
          std::format("{} line {}: {}", where, line.id, encoded.error()));
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(encoded->size());
    for (const std::byte value : *encoded) {
      bytes.push_back(static_cast<std::uint8_t>(value));
    }
    program.dialog.push_back(std::move(bytes));
  }
  return {};
}

std::expected<void, std::string> AddFrames(const Content::EventScript& script,
                                           std::string_view where,
                                           ScriptProgram& program) {
  for (std::size_t slot = 0; slot < script.frame_styles.size(); ++slot) {
    if (!script.frame_styles.at(slot)) continue;
    auto frame = FrameOf(*script.frame_styles.at(slot));
    if (const auto valid = Menu::ValidateTextBoxFrame(frame); !valid) {
      return std::unexpected(
          std::format("{} frame style {} cannot be drawn (error {})", where,
                      static_cast<int>(slot) + Content::kEventFrameStyleFirst,
                      static_cast<int>(valid.error())));
    }
    program.frame_styles.at(slot) = std::move(frame);
  }
  return {};
}

}  // namespace

std::expected<std::shared_ptr<const ScriptProgram>, std::string>
MakeScriptProgram(const Content::EventScript& script, std::string_view where) {
  if (const auto valid = Content::ValidateEventScript(script, where); !valid) {
    return std::unexpected(valid.error());
  }
  try {
    auto program = std::make_shared<ScriptProgram>();
    program->commands.reserve(script.instructions.size());
    for (const Content::EventInstruction& instruction : script.instructions) {
      program->commands.push_back(CommandOf(instruction));
    }
    if (auto text = AddText(script, where, *program); !text) {
      return std::unexpected(std::move(text.error()));
    }
    if (auto frames = AddFrames(script, where, *program); !frames) {
      return std::unexpected(std::move(frames.error()));
    }
    for (std::size_t slot = 0; slot < script.vibrations.size(); ++slot) {
      if (script.vibrations.at(slot)) {
        program->vibrations.at(slot) =
            VibrationStepsOf(*script.vibrations.at(slot));
      }
    }
    return std::shared_ptr<const ScriptProgram>{std::move(program)};
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("{}: out of memory", where));
  }
}

std::optional<std::span<const std::uint8_t>> ProgramDialogLine(
    const ScriptProgram& program, std::size_t index) {
  if (index >= program.dialog.size()) return std::nullopt;
  return std::span<const std::uint8_t>{program.dialog[index]};
}

const Menu::FrameDefinition* ProgramFrameStyle(const ScriptProgram& program,
                                               int style) {
  const int slot = style - Content::kEventFrameStyleFirst;
  if (slot < 0 ||
      static_cast<std::size_t>(slot) >= program.frame_styles.size()) {
    return nullptr;
  }
  const auto& frame = program.frame_styles.at(static_cast<std::size_t>(slot));
  return frame ? &*frame : nullptr;
}

const Input::VibrationSteps* ProgramVibration(const ScriptProgram& program,
                                              int pattern) {
  if (pattern < 0 ||
      static_cast<std::size_t>(pattern) >= program.vibrations.size()) {
    return nullptr;
  }
  const auto& steps = program.vibrations.at(static_cast<std::size_t>(pattern));
  return steps ? &*steps : nullptr;
}

}  // namespace VS::Event
