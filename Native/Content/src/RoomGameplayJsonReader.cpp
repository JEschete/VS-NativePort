#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"

namespace VS::Content::room_gameplay_json {
namespace {

constexpr std::string_view kZoneRoomDomain = "zone-room";
constexpr unsigned kZoneShift = 16;
constexpr std::int64_t kSlotLimit = 0xFFFF;

}  // namespace

void JsonErrors::Fail(std::string message) {
  if (error_.empty()) error_ = std::move(message);
}

JsonFields::JsonFields(JsonErrors& errors, const JsonDocument& json,
                       std::string where,
                       std::initializer_list<std::string_view> keys)
    : JsonFields(errors, json, std::move(where),
                 std::span(keys.begin(), keys.size())) {}

JsonFields::JsonFields(JsonErrors& errors, const JsonDocument& json,
                       std::string where,
                       std::span<const std::string_view> keys)
    : errors_(errors), members_(json, std::move(where)) {
  if (errors_.Failed()) return;
  if (auto only = members_.Only(keys); !only) errors_.Fail(only.error());
}

std::string JsonFields::Where(std::string_view key) const {
  return members_.Where(key);
}

const JsonDocument& JsonFields::Member(std::string_view key) {
  if (errors_.Failed()) return null_;
  auto value = members_.Get(key);
  if (!value) {
    errors_.Fail(value.error());
    return null_;
  }
  return **value;
}

std::uint32_t JsonFields::Unsigned(std::string_view key, std::uint64_t max) {
  const JsonDocument& value = Member(key);
  return UnsignedOf(errors_, value, Where(key), max);
}

std::int32_t JsonFields::Integer(std::string_view key, std::int64_t min,
                                 std::int64_t max) {
  if (errors_.Failed()) return 0;
  auto value = members_.Integer(key, min, max);
  if (!value) {
    errors_.Fail(value.error());
    return 0;
  }
  return static_cast<std::int32_t>(*value);
}

bool JsonFields::Boolean(std::string_view key) {
  if (errors_.Failed()) return false;
  auto value = members_.Boolean(key);
  if (!value) {
    errors_.Fail(value.error());
    return false;
  }
  return *value;
}

std::string JsonFields::String(std::string_view key) {
  if (errors_.Failed()) return {};
  auto value = members_.String(key);
  if (!value) {
    errors_.Fail(value.error());
    return {};
  }
  return *value;
}

std::size_t JsonFields::Name(std::string_view key,
                             std::span<const std::string_view> names) {
  const std::string name = String(key);
  if (errors_.Failed()) return 0;
  const auto found = std::ranges::find(names, name);
  if (found == names.end()) {
    std::string known;
    for (const std::string_view each : names) {
      known += known.empty() ? "" : ", ";
      known += each;
    }
    errors_.Fail(std::format("{} must be one of {}", Where(key), known));
    return 0;
  }
  return static_cast<std::size_t>(found - names.begin());
}

std::vector<std::byte> JsonFields::Hex(std::string_view key) {
  const std::string text = String(key);
  if (errors_.Failed()) return {};
  auto bytes = room_gameplay::BytesOfHex(text);
  if (!bytes) {
    errors_.Fail(
        std::format("{} must be lowercase hex byte pairs", Where(key)));
    return {};
  }
  return std::move(*bytes);
}

bool JsonFields::IsNull(std::string_view key) {
  return Member(key).is_null();
}

std::span<const JsonDocument> ArrayOf(JsonErrors& errors,
                                      const JsonDocument& json,
                                      const std::string& where) {
  if (errors.Failed()) return {};
  if (!json.is_array()) {
    errors.Fail(std::format("{} must be an array", where));
    return {};
  }
  const auto& array = json.get_ref<const JsonDocument::array_t&>();
  return array;
}

std::string At(std::string_view where, std::size_t index) {
  return std::format("{}[{}]", where, index);
}

std::uint32_t UnsignedOf(JsonErrors& errors, const JsonDocument& json,
                         const std::string& where, std::uint64_t max) {
  if (errors.Failed()) return 0;
  const auto number = JsonWholeNumber(json);
  if (!number || *number < 0 || static_cast<std::uint64_t>(*number) > max) {
    errors.Fail(
        std::format("{} must be a whole number from 0 to {}", where, max));
    return 0;
  }
  return static_cast<std::uint32_t>(*number);
}

std::int32_t IntegerOf(JsonErrors& errors, const JsonDocument& json,
                       const std::string& where, std::int64_t min,
                       std::int64_t max) {
  if (errors.Failed()) return 0;
  const auto number = JsonWholeNumber(json);
  if (!number || *number < min || *number > max) {
    errors.Fail(std::format("{} must be a whole number from {} to {}", where,
                            min, max));
    return 0;
  }
  return static_cast<std::int32_t>(*number);
}

JsonDocument RefJson(const RoomReferences& references, std::string_view domain,
                     std::int64_t legacy) {
  auto id = references.IdOf(domain, legacy);
  if (id) return *id;
  return legacy;
}

std::int64_t RefOf(JsonErrors& errors, const JsonDocument& json,
                   const RoomReferences& references, std::string_view domain,
                   const std::string& where, std::int64_t max) {
  if (errors.Failed()) return 0;
  if (json.is_string()) {
    auto legacy = references.LegacyOf(domain, json.get<std::string>());
    if (!legacy) {
      errors.Fail(std::format("{}: {}", where, legacy.error()));
      return 0;
    }
    return *legacy;
  }
  const auto number = JsonWholeNumber(json);
  if (!number || *number < 0 || *number > max) {
    errors.Fail(std::format(
        "{} must be a {} id or a whole number from 0 to {}", where, domain,
        max));
    return 0;
  }
  return *number;
}

JsonDocument RoomRefJson(const RoomReferences& references, std::uint32_t zone,
                         std::int32_t slot) {
  if (slot >= 0 && slot <= kSlotLimit) {
    auto id = references.IdOf(
        kZoneRoomDomain, (static_cast<std::int64_t>(zone) << kZoneShift) | slot);
    if (id) return *id;
  }
  return JsonDocument{{"zone", zone}, {"slot", slot}};
}

RoomRef RoomRefOf(JsonErrors& errors, const JsonDocument& json,
                  const RoomReferences& references, const std::string& where,
                  std::int32_t slot_min) {
  if (errors.Failed()) return {};
  if (json.is_string()) {
    auto legacy = references.LegacyOf(kZoneRoomDomain, json.get<std::string>());
    if (!legacy) {
      errors.Fail(std::format("{}: {}", where, legacy.error()));
      return {};
    }
    return {.zone = static_cast<std::uint32_t>(*legacy >> kZoneShift),
            .slot = static_cast<std::int32_t>(*legacy & kSlotLimit)};
  }
  JsonFields fields(errors, json, where, {"zone", "slot"});
  return {.zone = fields.Unsigned("zone", kSlotLimit),
          .slot = fields.Integer("slot", slot_min, kSlotLimit)};
}

JsonDocument FlagsJson(std::uint32_t bits,
                       std::span<const std::string_view> names) {
  JsonDocument flags = JsonDocument::array();
  for (std::size_t bit = 0; bit < names.size(); ++bit) {
    if ((bits >> bit & 1u) != 0) flags.push_back(names[bit]);
  }
  return flags;
}

std::uint32_t FlagsOf(JsonErrors& errors, const JsonDocument& json,
                      const std::string& where,
                      std::span<const std::string_view> names) {
  std::uint32_t bits = 0;
  const auto flags = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < flags.size(); ++index) {
    const auto found = flags[index].is_string()
                           ? std::ranges::find(
                                 names, flags[index].get<std::string>())
                           : names.end();
    if (found == names.end()) {
      errors.Fail(std::format("{} is not a known flag", At(where, index)));
      return 0;
    }
    bits |= 1u << (found - names.begin());
  }
  return bits;
}

}  // namespace VS::Content::room_gameplay_json
