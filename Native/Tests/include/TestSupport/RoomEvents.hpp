#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "Content/RoomGameplay.hpp"

// A room's trigger and event script records for event tests
// (Event/RoomTriggers.hpp, #198), and the script VM images a room's event
// lease builds from them.
namespace VS::test_support {

// Where a script's code starts in its image, after the 0x10-byte header.
inline constexpr std::size_t kScriptCodeAt = 0x10;

[[nodiscard]] inline std::vector<std::byte> ScriptBytes(
    const std::vector<std::uint8_t>& values) {
  std::vector<std::byte> bytes;
  std::ranges::transform(values, std::back_inserter(bytes),
                         [](std::uint8_t value) { return std::byte{value}; });
  return bytes;
}

// A script of only code.
[[nodiscard]] inline Content::RoomEventScript ScriptWithCode(
    const std::vector<std::uint8_t>& code) {
  Content::RoomEventScript script;
  script.code = ScriptBytes(code);
  return script;
}

// A code-only script whose image is `image_bytes` long, its code `fill`.
[[nodiscard]] inline Content::RoomEventScript ScriptOfImageSize(
    std::size_t image_bytes, std::uint8_t fill = 0) {
  return ScriptWithCode(
      std::vector<std::uint8_t>(image_bytes - kScriptCodeAt, fill));
}

// A script the VM can start: after the code, a frame-style table (entries 0
// to 7) and a vibration table (8 patterns), all absent.
[[nodiscard]] inline Content::RoomEventScript PlayableScript(
    const std::vector<std::uint8_t>& code) {
  constexpr std::size_t kStyleTableBytes = 16;
  constexpr std::size_t kVibrationTableBytes = 16;
  auto script = ScriptWithCode(code);
  script.frame_styles.assign(kStyleTableBytes, std::byte{0});
  script.vibrations.assign(kVibrationTableBytes, std::byte{0});
  return script;
}

inline void PutHalf(std::vector<std::uint8_t>& image, std::size_t at,
                    std::size_t value) {
  image.at(at) = static_cast<std::uint8_t>(value & 0xFFU);
  image.at(at + 1) = static_cast<std::uint8_t>((value >> 8U) & 0xFFU);
}

// A code-only script's image: the header, whose size and dialog, frame-style
// and vibration offsets are all the image's end, then the code.
[[nodiscard]] inline std::vector<std::uint8_t> ScriptImage(
    const std::vector<std::uint8_t>& code) {
  std::vector<std::uint8_t> image(kScriptCodeAt);
  for (std::size_t at = 0; at < 8; at += 2) {
    PutHalf(image, at, kScriptCodeAt + code.size());
  }
  image.insert(image.end(), code.begin(), code.end());
  return image;
}

// Door entries 0, 1, ... holding code-only scripts.
[[nodiscard]] inline Content::RoomDoorScripts DoorScripts(
    const std::vector<std::vector<std::uint8_t>>& codes) {
  Content::RoomDoorScripts scripts;
  std::ranges::transform(
      codes, std::back_inserter(scripts),
      [](const auto& code) { return std::optional{ScriptWithCode(code)}; });
  return scripts;
}

[[nodiscard]] inline Content::RoomTriggerCondition If(
    std::uint32_t type, std::vector<std::uint8_t> operands = {}) {
  return {.type = type, .negated = false, .operands = std::move(operands)};
}

[[nodiscard]] inline Content::RoomTriggerCondition Not(
    std::uint32_t type, std::vector<std::uint8_t> operands = {}) {
  return {.type = type, .negated = true, .operands = std::move(operands)};
}

// A trigger answering `requests` (by default the actor-state request).
[[nodiscard]] inline Content::RoomTrigger Trigger(
    std::vector<Content::RoomTriggerCondition> conditions,
    std::uint32_t target = 37, std::uint32_t requests = 8,
    Content::RoomTriggerRun run = Content::RoomTriggerRun::kEventFile) {
  return {.requests = requests,
          .run = run,
          .target = target,
          .conditions = std::move(conditions)};
}

}  // namespace VS::test_support
