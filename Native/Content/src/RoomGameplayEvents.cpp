#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// Room event triggers (Event/RoomTriggers.cpp) and the entry and door event
// scripts (Event/ScriptControl.cpp). The bytecode regions stay bytes (#202).
namespace VS::Content::room_gameplay {
namespace {

using mpd::AppendU16;
using mpd::AppendU8;
using mpd::kHalfBytes;
using mpd::PutU16;
using mpd::S16;
using mpd::U16;
using mpd::U8;

constexpr std::size_t kMaxTriggers = 16;
constexpr std::uint16_t kTriggerTableEnd = 0xFFFF;
constexpr std::uint8_t kConditionsEnd = 0xFF;
constexpr std::uint8_t kNegateNext = 0xFE;
constexpr std::uint32_t kDoorEvent = 0x8000;
constexpr std::uint32_t kDoorSelectorMask = 0xF;
constexpr std::uint32_t kEventFileMax = 0x7FFF;
constexpr std::int64_t kRequestsMax = 0xFF;  // a byte
constexpr std::size_t kSectionAlignment = 4;
// RoomTriggers.cpp kConditionBytes: the type byte and its operands.
constexpr std::array<std::uint8_t, kTriggerConditionTypes + 1> kConditionBytes{
    0, 3, 5, 4, 3, 4, 5, 5, 3, 1, 5, 6, 5, 5, 7, 4, 3,
};

constexpr std::size_t kScriptHeaderBytes = 0x10;
constexpr std::size_t kDialogAt = 2;
constexpr std::size_t kFrameStylesAt = 4;
constexpr std::size_t kVibrationsAt = 6;
constexpr std::size_t kEventScriptBytes = 0x1800;
constexpr std::size_t kDoorScriptEntries = 16;
constexpr std::size_t kDoorTableBytes = kDoorScriptEntries * kHalfBytes;
constexpr std::size_t kSignedHalfMax = 0x7FFF;

// Reads one trigger record from `at`; fails on an overrun.
class TriggerReader {
 public:
  TriggerReader(ByteSpan section, std::size_t at, std::size_t index)
      : section_(section),
        at_(at),
        where_(std::format("triggers record {}", index)) {}

  [[nodiscard]] std::expected<RoomTrigger, std::string> Read() {
    if (at_ + 1 + kHalfBytes > section_.size()) return Overrun();
    RoomTrigger trigger;
    trigger.requests = U8(section_, at_);
    const std::uint32_t event = U16(section_, at_ + 1);
    at_ += 1 + kHalfBytes;
    trigger.run = (event & kDoorEvent) != 0 ? RoomTriggerRun::kDoorScript
                                            : RoomTriggerRun::kEventFile;
    trigger.target = trigger.run == RoomTriggerRun::kDoorScript
                         ? event & kDoorSelectorMask
                         : event;
    if (auto conditions = ReadConditions(trigger); !conditions) {
      return std::unexpected(conditions.error());
    }
    return trigger;
  }

 private:
  std::expected<void, std::string> ReadConditions(RoomTrigger& trigger) {
    bool negated = false;
    while (true) {
      if (at_ >= section_.size()) return Overrun();
      const std::uint8_t type = U8(section_, at_++);
      if (type == kConditionsEnd || type == kNegateNext) {
        if (negated) {
          return std::unexpected(std::format(
              "{}: a negation is not followed by a condition", where_));
        }
        if (type == kConditionsEnd) return {};
        negated = true;
        continue;
      }
      const std::size_t operands = TriggerOperandBytes(type);
      if (type == 0 || type > kTriggerConditionTypes) {
        return std::unexpected(
            std::format("{}: condition type {} is unknown", where_, type));
      }
      if (at_ + operands > section_.size()) return Overrun();
      RoomTriggerCondition condition;
      condition.type = type;
      condition.negated = negated;
      for (std::size_t operand = 0; operand < operands; ++operand) {
        condition.operands.push_back(U8(section_, at_++));
      }
      trigger.conditions.push_back(std::move(condition));
      negated = false;
    }
  }

  std::unexpected<std::string> Overrun() const {
    return std::unexpected(
        std::format("{}: the record runs past the section", where_));
  }

  ByteSpan section_;
  std::size_t at_;
  std::string where_;
};

std::expected<void, std::string> AppendTrigger(const RoomTrigger& trigger,
                                               std::size_t index,
                                               Bytes& section) {
  const std::string where = std::format("triggers record {}", index);
  if (auto fits =
          CheckFits(where, "requests", trigger.requests, 0, kRequestsMax);
      !fits) {
    return fits;
  }
  const bool door = trigger.run == RoomTriggerRun::kDoorScript;
  if (auto fits =
          CheckFits(where, door ? "door script" : "event file", trigger.target,
                    0, door ? kDoorSelectorMask : kEventFileMax);
      !fits) {
    return fits;
  }
  AppendU8(section, static_cast<std::uint8_t>(trigger.requests));
  AppendU16(section, static_cast<std::uint16_t>(
                         door ? kDoorEvent | trigger.target : trigger.target));
  for (const RoomTriggerCondition& condition : trigger.conditions) {
    if (condition.type == 0 || condition.type > kTriggerConditionTypes ||
        condition.operands.size() != TriggerOperandBytes(condition.type)) {
      return std::unexpected(std::format(
          "{}: condition type {} with {} operands has no MPD encoding", where,
          condition.type, condition.operands.size()));
    }
    if (condition.negated) AppendU8(section, kNegateNext);
    AppendU8(section, static_cast<std::uint8_t>(condition.type));
    for (const std::uint8_t operand : condition.operands) {
      AppendU8(section, operand);
    }
  }
  AppendU8(section, kConditionsEnd);
  return {};
}

std::expected<std::size_t, std::string> HeaderOffset(ByteSpan script,
                                                     std::size_t at,
                                                     std::string_view where,
                                                     std::size_t from) {
  const std::size_t offset = U16(script, at);
  if (offset < from || offset > script.size()) {
    return std::unexpected(std::format(
        "{}: table offset {} is not between {} and the script end {}", where,
        offset, from, script.size()));
  }
  return offset;
}

std::vector<std::byte> Region(ByteSpan script, std::size_t begin,
                              std::size_t end) {
  const ByteSpan region = script.subspan(begin, end - begin);
  return {region.begin(), region.end()};
}

// The door-table entries naming a script, as (offset, entry) pairs.
std::vector<std::pair<std::size_t, std::size_t>> DoorScriptOffsets(
    ByteSpan section) {
  std::vector<std::pair<std::size_t, std::size_t>> offsets;
  for (std::size_t entry = 0; entry < kDoorScriptEntries; ++entry) {
    const std::int32_t offset = S16(section, entry * kHalfBytes);
    if (offset != 0 && static_cast<std::size_t>(offset) != section.size()) {
      offsets.emplace_back(
          static_cast<std::size_t>(static_cast<std::uint16_t>(offset)), entry);
    }
  }
  return offsets;
}

std::size_t ScriptEnd(
    ByteSpan section,
    std::span<const std::pair<std::size_t, std::size_t>> offsets,
    std::size_t begin) {
  std::size_t end = section.size();
  for (const auto& [offset, entry] : offsets) {
    if (offset > begin) end = std::min(end, offset);
  }
  return end;
}

std::size_t ScriptBytes(const RoomEventScript& script) {
  return kScriptHeaderBytes + script.code.size() +
         script.dialog_strings.size() + script.frame_styles.size() +
         script.vibrations.size();
}

// The script runner holds one 0x1800-byte script (Event/ScriptVm.hpp).
std::expected<void, std::string> CheckScriptSize(const RoomEventScript& script,
                                                 std::string_view where) {
  const std::size_t size = ScriptBytes(script);
  if (size > kEventScriptBytes) {
    return std::unexpected(std::format(
        "{}: {} bytes exceed the 0x1800-byte event script limit", where, size));
  }
  return {};
}

}  // namespace

std::expected<void, std::string> CheckEventDomains(
    const RoomGameplay& records) {
  for (std::size_t index = 0; index < records.triggers.size(); ++index) {
    const RoomTrigger& trigger = records.triggers[index];
    if (trigger.run != RoomTriggerRun::kEventFile) continue;
    if (auto fits = CheckFits(std::format("triggers record {}", index),
                              "event file", trigger.target, 0, kEventFileMax);
        !fits) {
      return fits;
    }
  }
  if (records.entry_script) {
    if (auto fits = CheckScriptSize(*records.entry_script, "entry_script");
        !fits) {
      return fits;
    }
  }
  for (std::size_t entry = 0; entry < records.door_scripts.size(); ++entry) {
    if (!records.door_scripts[entry]) continue;
    if (auto fits =
            CheckScriptSize(*records.door_scripts[entry],
                            std::format("door_scripts entry {}", entry));
        !fits) {
      return fits;
    }
  }
  return {};
}

std::size_t TriggerOperandBytes(std::uint32_t type) {
  if (type == 0 || type > kTriggerConditionTypes) return 0;
  return kConditionBytes.at(type) - 1u;
}

std::expected<std::vector<RoomTrigger>, std::string> DecodeTriggers(
    ByteSpan section) {
  std::vector<RoomTrigger> triggers;
  for (std::size_t index = 0; index < kMaxTriggers; ++index) {
    const std::size_t at = index * kHalfBytes;
    if (at + kHalfBytes > section.size()) {
      return std::unexpected(
          "triggers: the record offsets run past the section");
    }
    const std::uint16_t offset = U16(section, at);
    if (offset == kTriggerTableEnd) break;
    auto trigger = TriggerReader(section, offset, index).Read();
    if (!trigger) return std::unexpected(trigger.error());
    triggers.push_back(std::move(*trigger));
  }
  return triggers;
}

std::expected<Bytes, std::string> EncodeTriggers(
    std::span<const RoomTrigger> triggers) {
  if (triggers.size() > kMaxTriggers) {
    return std::unexpected(std::format(
        "triggers: {} records do not fit the 16-entry table", triggers.size()));
  }
  const std::size_t table =
      (triggers.size() + (triggers.size() < kMaxTriggers ? 1 : 0)) * kHalfBytes;
  Bytes section(table);
  for (std::size_t index = 0; index < triggers.size(); ++index) {
    if (section.size() > kTriggerTableEnd - 1) {
      return std::unexpected(std::format(
          "triggers record {}: offset {} does not fit the MPD field", index,
          section.size()));
    }
    PutU16(section, index * kHalfBytes,
           static_cast<std::uint16_t>(section.size()));
    if (auto appended = AppendTrigger(triggers[index], index, section);
        !appended) {
      return std::unexpected(appended.error());
    }
  }
  if (triggers.size() < kMaxTriggers) {
    PutU16(section, triggers.size() * kHalfBytes, kTriggerTableEnd);
  }
  section.resize((section.size() + kSectionAlignment - 1) / kSectionAlignment *
                 kSectionAlignment);
  return section;
}

std::expected<RoomEventScript, std::string> DecodeEventScript(
    ByteSpan script, std::string_view where) {
  if (script.size() < kScriptHeaderBytes) {
    return std::unexpected(std::format("{}: {} bytes hold no script header",
                                       where, script.size()));
  }
  auto dialog = HeaderOffset(script, kDialogAt, where, kScriptHeaderBytes);
  if (!dialog) return std::unexpected(dialog.error());
  auto styles = HeaderOffset(script, kFrameStylesAt, where, *dialog);
  if (!styles) return std::unexpected(styles.error());
  auto vibrations = HeaderOffset(script, kVibrationsAt, where, *styles);
  if (!vibrations) return std::unexpected(vibrations.error());
  return RoomEventScript{
      .code = Region(script, kScriptHeaderBytes, *dialog),
      .dialog_strings = Region(script, *dialog, *styles),
      .frame_styles = Region(script, *styles, *vibrations),
      .vibrations = Region(script, *vibrations, script.size())};
}

std::expected<Bytes, std::string> EncodeEventScript(
    const RoomEventScript& script, std::string_view where) {
  if (auto fits = CheckScriptSize(script, where); !fits) {
    return std::unexpected(fits.error());
  }
  const std::size_t dialog = kScriptHeaderBytes + script.code.size();
  const std::size_t styles = dialog + script.dialog_strings.size();
  const std::size_t vibrations = styles + script.frame_styles.size();
  const std::size_t size = ScriptBytes(script);
  Bytes bytes(kScriptHeaderBytes);
  PutU16(bytes, 0, static_cast<std::uint16_t>(size));
  PutU16(bytes, kDialogAt, static_cast<std::uint16_t>(dialog));
  PutU16(bytes, kFrameStylesAt, static_cast<std::uint16_t>(styles));
  PutU16(bytes, kVibrationsAt, static_cast<std::uint16_t>(vibrations));
  for (const auto* region : {&script.code, &script.dialog_strings,
                             &script.frame_styles, &script.vibrations}) {
    bytes.insert(bytes.end(), region->begin(), region->end());
  }
  return bytes;
}

std::expected<std::optional<RoomEventScript>, std::string> DecodeEntryScript(
    ByteSpan section) {
  if (section.empty()) return std::nullopt;
  auto script = DecodeEventScript(section, "entry_script");
  if (!script) return std::unexpected(script.error());
  return *script;
}

std::expected<Bytes, std::string> EncodeEntryScript(
    const std::optional<RoomEventScript>& script) {
  if (!script) return Bytes{};
  return EncodeEventScript(*script, "entry_script");
}

std::expected<RoomDoorScripts, std::string> DecodeDoorScripts(
    ByteSpan section) {
  RoomDoorScripts scripts;
  if (section.empty()) return scripts;
  if (section.size() < kDoorTableBytes) {
    return std::unexpected("door_scripts: the section has no 16-entry table");
  }
  const auto offsets = DoorScriptOffsets(section);
  scripts.resize(kDoorScriptEntries);
  for (const auto& [offset, entry] : offsets) {
    const std::string where = std::format("door_scripts entry {}", entry);
    if (offset < kDoorTableBytes || offset >= section.size()) {
      return std::unexpected(std::format(
          "{}: offset {} is not a script inside the section", where, offset));
    }
    const std::size_t end = ScriptEnd(section, offsets, offset);
    auto script =
        DecodeEventScript(section.subspan(offset, end - offset), where);
    if (!script) return std::unexpected(script.error());
    scripts.at(entry) = std::move(*script);
  }
  while (!scripts.empty() && !scripts.back()) scripts.pop_back();
  return scripts;
}

std::expected<Bytes, std::string> EncodeDoorScripts(
    std::span<const std::optional<RoomEventScript>> scripts) {
  if (scripts.size() > kDoorScriptEntries) {
    return std::unexpected(
        std::format("door_scripts: {} entries do not fit the 16-entry table",
                    scripts.size()));
  }
  if (std::ranges::none_of(
          scripts, [](const auto& script) { return script.has_value(); })) {
    return Bytes{};
  }
  Bytes section(kDoorTableBytes);
  // Entries with equal scripts share one copy, as the corpus does.
  std::vector<std::pair<const RoomEventScript*, std::size_t>> written;
  for (std::size_t entry = 0; entry < scripts.size(); ++entry) {
    if (!scripts[entry]) continue;
    const auto shared = std::ranges::find_if(written, [&](const auto& seen) {
      return *seen.first == *scripts[entry];
    });
    std::size_t offset = section.size();
    if (shared != written.end()) {
      offset = shared->second;
    } else {
      auto bytes = EncodeEventScript(
          *scripts[entry], std::format("door_scripts entry {}", entry));
      if (!bytes) return std::unexpected(bytes.error());
      written.emplace_back(&*scripts[entry], offset);
      section.insert(section.end(), bytes->begin(), bytes->end());
    }
    if (offset > kSignedHalfMax) {
      return std::unexpected(std::format(
          "door_scripts entry {}: offset {} does not fit the MPD field", entry,
          offset));
    }
    PutU16(section, entry * kHalfBytes, static_cast<std::uint16_t>(offset));
  }
  return section;
}

}  // namespace VS::Content::room_gameplay
