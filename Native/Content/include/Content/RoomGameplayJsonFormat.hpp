#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomReferences.hpp"

// The JSON form behind RoomGameplayJson and RoomGameplayOf: writers per
// section and a reader that keeps the first error with its JSON path.
namespace VS::Content::room_gameplay_json {

// The first error of one document read.
class JsonErrors {
 public:
  void Fail(std::string message);
  [[nodiscard]] bool Failed() const { return !error_.empty(); }
  [[nodiscard]] const std::string& Error() const { return error_; }

 private:
  std::string error_;
};

// One object's members. Accessors return a zero value after an error, which
// stays the document's error.
class JsonFields {
 public:
  JsonFields(JsonErrors& errors, const JsonDocument& json, std::string where,
             std::initializer_list<std::string_view> keys);
  JsonFields(JsonErrors& errors, const JsonDocument& json, std::string where,
             std::span<const std::string_view> keys);

  [[nodiscard]] std::string Where(std::string_view key) const;
  [[nodiscard]] bool Has(std::string_view key) const {
    return members_.Find(key) != nullptr;
  }
  [[nodiscard]] const JsonDocument& Member(std::string_view key);
  [[nodiscard]] std::uint32_t Unsigned(std::string_view key, std::uint64_t max);
  [[nodiscard]] std::int32_t Integer(std::string_view key, std::int64_t min,
                                     std::int64_t max);
  [[nodiscard]] bool Boolean(std::string_view key);
  [[nodiscard]] std::string String(std::string_view key);
  // Index of the member's name in `names`.
  [[nodiscard]] std::size_t Name(std::string_view key,
                                 std::span<const std::string_view> names);
  [[nodiscard]] bool IsNull(std::string_view key);
  JsonErrors& Errors() { return errors_; }

 private:
  JsonErrors& errors_;
  JsonMembers members_;
  JsonDocument null_;
};

// The elements of an array member, or none after an error.
[[nodiscard]] std::span<const JsonDocument> ArrayOf(JsonErrors& errors,
                                                    const JsonDocument& json,
                                                    const std::string& where);
[[nodiscard]] std::string At(std::string_view where, std::size_t index);

[[nodiscard]] std::uint32_t UnsignedOf(JsonErrors& errors,
                                       const JsonDocument& json,
                                       const std::string& where,
                                       std::uint64_t max);
[[nodiscard]] std::int32_t IntegerOf(JsonErrors& errors,
                                     const JsonDocument& json,
                                     const std::string& where, std::int64_t min,
                                     std::int64_t max);

// A reference: the id `references` binds to `legacy` in `domain`, else the
// number itself.
[[nodiscard]] JsonDocument RefJson(const RoomReferences& references,
                                   std::string_view domain,
                                   std::int64_t legacy);
[[nodiscard]] std::int64_t RefOf(JsonErrors& errors, const JsonDocument& json,
                                 const RoomReferences& references,
                                 std::string_view domain,
                                 const std::string& where, std::int64_t max);

// A room by zone and slot: its "zone-room" id, else {"zone", "slot"}.
[[nodiscard]] JsonDocument RoomRefJson(const RoomReferences& references,
                                       std::uint32_t zone, std::int32_t slot);
struct RoomRef {
  std::uint32_t zone = 0;
  std::int32_t slot = 0;
};
[[nodiscard]] RoomRef RoomRefOf(JsonErrors& errors, const JsonDocument& json,
                                const RoomReferences& references,
                                const std::string& where,
                                std::int32_t slot_min);

// Flag sets as arrays of names, bit i named names[i].
[[nodiscard]] JsonDocument FlagsJson(std::uint32_t bits,
                                     std::span<const std::string_view> names);
[[nodiscard]] std::uint32_t FlagsOf(JsonErrors& errors,
                                    const JsonDocument& json,
                                    const std::string& where,
                                    std::span<const std::string_view> names);

// Rows of `kCount` indices as arrays of numbers.
template <std::size_t kCount>
[[nodiscard]] JsonDocument TuplesJson(
    std::span<const std::array<std::uint32_t, kCount>> rows) {
  JsonDocument json = JsonDocument::array();
  for (const auto& row : rows) json.push_back(row);
  return json;
}

template <std::size_t kCount>
[[nodiscard]] std::vector<std::array<std::uint32_t, kCount>> TuplesOf(
    JsonErrors& errors, const JsonDocument& json, const std::string& where) {
  std::vector<std::array<std::uint32_t, kCount>> rows;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    const std::string at = At(where, index);
    const auto row = ArrayOf(errors, array[index], at);
    if (!errors.Failed() && row.size() != kCount) {
      errors.Fail(std::format("{} must hold {} indices", at, kCount));
    }
    std::array<std::uint32_t, kCount> values{};
    for (std::size_t each = 0; each < row.size() && !errors.Failed(); ++each) {
      values.at(each) = UnsignedOf(errors, row[each], At(at, each),
                                   std::numeric_limits<std::uint32_t>::max());
    }
    rows.push_back(values);
  }
  return rows;
}

// Room sections (RoomGameplayJson.cpp).
[[nodiscard]] JsonDocument DoorsJson(std::span<const RoomDoor> doors,
                                     const RoomReferences& references);
[[nodiscard]] std::vector<RoomDoor> DoorsOf(JsonErrors& errors,
                                            const JsonDocument& json,
                                            const RoomReferences& references,
                                            const std::string& where);
[[nodiscard]] JsonDocument EnvironmentJson(
    const std::optional<RoomEnvironment>& environment,
    const RoomReferences& references);
[[nodiscard]] std::optional<RoomEnvironment> EnvironmentOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);
[[nodiscard]] JsonDocument ContainersJson(
    std::span<const RoomContainer> containers,
    const RoomReferences& references);
[[nodiscard]] std::vector<RoomContainer> ContainersOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);

// Minimap, sound, triggers and scripts (RoomGameplayEventsJson.cpp).
[[nodiscard]] JsonDocument MinimapJson(std::span<const RoomMinimapRoom> rooms,
                                       const RoomReferences& references);
[[nodiscard]] std::vector<RoomMinimapRoom> MinimapOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);
[[nodiscard]] JsonDocument SoundJson(std::span<const RoomSoundEffect> effects);
[[nodiscard]] std::vector<RoomSoundEffect> SoundOf(JsonErrors& errors,
                                                   const JsonDocument& json,
                                                   const std::string& where,
                                                   const ImageFileReader& read);
[[nodiscard]] JsonDocument TriggerArgumentsJson(
    const RoomTriggerCondition& condition, const RoomReferences& references);
[[nodiscard]] JsonDocument TriggersJson(std::span<const RoomTrigger> triggers,
                                        const RoomReferences& references);
[[nodiscard]] std::vector<RoomTrigger> TriggersOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);
[[nodiscard]] JsonDocument ScriptJson(
    const std::optional<RoomEventScript>& script,
    const RoomReferences& references);
[[nodiscard]] std::optional<RoomEventScript> ScriptOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);

// Placements and loot (RoomGameplayPlacementsJson.cpp).
[[nodiscard]] JsonDocument PlacementsJson(
    std::span<const RoomPlacement> placements,
    const RoomReferences& references);
[[nodiscard]] std::vector<RoomPlacement> PlacementsOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where);
[[nodiscard]] JsonDocument LootJson(const std::optional<RoomLoot>& loot,
                                    const RoomReferences& references);
[[nodiscard]] std::optional<RoomLoot> LootOf(JsonErrors& errors,
                                             const JsonDocument& json,
                                             const RoomReferences& references,
                                             const std::string& where);

}  // namespace VS::Content::room_gameplay_json
