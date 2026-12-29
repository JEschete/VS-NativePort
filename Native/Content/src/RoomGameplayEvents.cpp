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

#include "Content/EventScript.hpp"
#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// Room event triggers (Event/RoomTriggers.cpp) and the entry and door event
// scripts, typed event programs (Content/EventScript.hpp, #202).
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
constexpr unsigned kByteBits = 8;
constexpr unsigned kTestShift = 4;
constexpr unsigned kFlagSplit = 6;
constexpr unsigned kLowFlagShift = 2;
constexpr int kHighFlagMask = 0xF;
constexpr int kSecondFlagMask = 3;
constexpr int kFlagMax = 1023;
constexpr std::size_t kFlagComparisonBytes = 3;

bool IsHalf(TriggerFieldKind kind) {
  return kind == TriggerFieldKind::kActor || kind == TriggerFieldKind::kItem ||
         kind == TriggerFieldKind::kStoreFlag;
}

bool ComparesFlags(std::uint32_t type) {
  const auto test = static_cast<TriggerTest>(type);
  return test == TriggerTest::kFlagImmediate || test == TriggerTest::kFlagPair;
}

void AppendArguments(std::uint32_t type, const TriggerArguments& args,
                     Bytes& out) {
  if (ComparesFlags(type)) {
    AppendU8(out, static_cast<std::uint8_t>((args.comparison << kTestShift) |
                                            (args.flag >> kFlagSplit)));
    AppendU8(out, static_cast<std::uint8_t>((args.flag << kLowFlagShift) |
                                            (args.other_flag >> kByteBits)));
    AppendU8(out, static_cast<std::uint8_t>(args.other_flag | args.immediate));
    return;
  }
  for (const auto& field : TriggerFields(type)) {
    const auto value = args.*field.member;
    if (IsHalf(field.kind)) {
      AppendU16(out, static_cast<std::uint16_t>(value));
    } else {
      AppendU8(out, static_cast<std::uint8_t>(value));
    }
  }
}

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
      const auto args =
          DecodeTriggerArguments(type, section_.subspan(at_, operands));
      if (!args) return Overrun();
      trigger.conditions.push_back(
          {.type = type, .negated = negated, .arguments = args});
      at_ += operands;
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
    if (!condition.arguments ||
        !ValidTriggerArguments(condition.type, *condition.arguments)) {
      return std::unexpected(std::format(
          "{}: condition type {} has no MPD encoding", where, condition.type));
    }
    if (condition.negated) AppendU8(section, kNegateNext);
    AppendU8(section, static_cast<std::uint8_t>(condition.type));
    AppendArguments(condition.type, *condition.arguments, section);
  }
  AppendU8(section, kConditionsEnd);
  return {};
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
    if (auto valid = ValidateEventScript(*records.entry_script, "entry_script");
        !valid) {
      return valid;
    }
  }
  for (std::size_t entry = 0; entry < records.door_scripts.size(); ++entry) {
    if (!records.door_scripts[entry]) continue;
    if (auto valid =
            ValidateEventScript(*records.door_scripts[entry],
                                std::format("door_scripts entry {}", entry));
        !valid) {
      return valid;
    }
  }
  return {};
}

std::span<const TriggerField> TriggerFields(std::uint32_t type) {
  using enum TriggerFieldKind;
  using Args = TriggerArguments;
  static constexpr TriggerField kX{"tile_x", &Args::tile_x};
  static constexpr TriggerField kZ{"tile_z", &Args::tile_z};
  static constexpr TriggerField kWidth{"width", &Args::width};
  static constexpr TriggerField kHeight{"height", &Args::height};
  static constexpr TriggerField kWho{"actor", &Args::actor, kActor};
  static constexpr TriggerField kStore{"store_flag", &Args::store_flag,
                                       kStoreFlag};
  static constexpr TriggerField kCompare{"test", &Args::comparison, kTest};
  static constexpr TriggerField kLeft{"flag", &Args::flag, kFlag};
  static constexpr std::array kTile{kX, kZ};
  static constexpr std::array kRectangle{kX, kZ, kWidth, kHeight};
  static constexpr std::array kImmediate{
      kCompare, kLeft, TriggerField{"immediate", &Args::immediate}};
  static constexpr std::array kFlags{
      kCompare, kLeft, TriggerField{"other_flag", &Args::other_flag, kFlag}};
  static constexpr std::array kSingle{kWho};
  static constexpr std::array kCount{
      TriggerField{"disposition", &Args::disposition, kDisposition}, kStore};
  static constexpr std::array kPair{
      kWho, TriggerField{"other_actor", &Args::other_actor, kActor}};
  static constexpr std::array kHp{kWho, kStore};
  static constexpr std::array kInventory{
      TriggerField{"item", &Args::item, kItem}, kStore};
  static constexpr std::array kGimmick{TriggerField{"gimmick", &Args::gimmick},
                                       kX, kZ,
                                       TriggerField{"level", &Args::level},
                                       TriggerField{"facing", &Args::facing}};
  static constexpr std::array kSupport{kX, kZ, kStore};
  static constexpr std::array kActorTile{kWho, kX, kZ};
  static constexpr std::array kActorRectangle{kWho, kX, kZ, kWidth, kHeight};
  static constexpr std::array<std::span<const TriggerField>,
                              kTriggerConditionTypes>
      kFields{kTile,      kRectangle,      kImmediate,
              kSingle,    kCount,          kPair,
              kHp,        kTile,           std::span<const TriggerField>{},
              kInventory, kGimmick,        kSupport,
              kActorTile, kActorRectangle, kFlags,
              kSingle};
  return kFields.at(type - 1);
}

std::size_t TriggerOperandBytes(std::uint32_t type) {
  if (type == 0 || type > kTriggerConditionTypes) return 0;
  if (ComparesFlags(type)) return kFlagComparisonBytes;
  std::size_t count = 0;
  for (const auto& field : TriggerFields(type)) {
    count += IsHalf(field.kind) ? kHalfBytes : 1;
  }
  return count;
}

bool ValidTriggerArguments(std::uint32_t type, const TriggerArguments& args) {
  if (type == 0 || type > kTriggerConditionTypes) return false;
  TriggerArguments used;
  for (const auto& field : TriggerFields(type)) {
    const auto value = args.*field.member;
    used.*field.member = value;
    switch (field.kind) {
      case TriggerFieldKind::kTest:
        if (value < 0 || value > kHighFlagMask) return false;
        break;
      case TriggerFieldKind::kFlag:
        if (value < 0 || value > kFlagMax) return false;
        break;
      case TriggerFieldKind::kActor:
        if (!std::in_range<std::uint16_t>(value)) return false;
        break;
      case TriggerFieldKind::kItem:
      case TriggerFieldKind::kStoreFlag:
        if (!std::in_range<std::int16_t>(value)) return false;
        break;
      default:
        if (!std::in_range<std::uint8_t>(value)) return false;
    }
  }
  return used == args;
}

std::optional<TriggerArguments> DecodeTriggerArguments(std::uint32_t type,
                                                       ByteSpan bytes) {
  if (type == 0 || type > kTriggerConditionTypes ||
      bytes.size() != TriggerOperandBytes(type)) {
    return std::nullopt;
  }
  TriggerArguments result;
  if (ComparesFlags(type)) {
    result.comparison = U8(bytes, 0) >> kTestShift;
    result.flag = ((U8(bytes, 0) & kHighFlagMask) << kFlagSplit) |
                  (U8(bytes, 1) >> kLowFlagShift);
    if (static_cast<TriggerTest>(type) == TriggerTest::kFlagPair) {
      result.other_flag =
          ((U8(bytes, 1) & kSecondFlagMask) << kByteBits) | U8(bytes, 2);
    } else {
      result.immediate = U8(bytes, 2);
    }
    return result;
  }
  std::size_t at = 0;
  for (const auto& field : TriggerFields(type)) {
    auto& value = result.*field.member;
    if (IsHalf(field.kind)) {
      value = field.kind == TriggerFieldKind::kActor ? U16(bytes, at)
                                                     : S16(bytes, at);
      at += kHalfBytes;
    } else {
      value = U8(bytes, at++);
    }
  }
  return result;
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
  auto decoded = DecodeEventScriptBytes(script, where);
  if (!decoded) return std::unexpected(decoded.error());
  return std::move(decoded->script);
}

std::expected<Bytes, std::string> EncodeEventScript(
    const RoomEventScript& script, std::string_view where) {
  return EncodeEventScriptBytes(script, nullptr, where);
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
