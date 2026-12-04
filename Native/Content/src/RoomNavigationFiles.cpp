#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <lodepng.h>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomNavigation.hpp"
#include "RoomNavigationCodec.hpp"

// The collision PNGs and the navigation import (schemas/rooms/
// room-navigation-import.schema.json).
namespace VS::Content {
namespace {

namespace nav = room_navigation;
template <typename Value>
using Result = std::expected<Value, std::string>;
using Status = nav::Status;

constexpr unsigned kGreyDepth = 8;
constexpr std::uint64_t kU32Max = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint64_t kU16Max = std::numeric_limits<std::uint16_t>::max();
constexpr std::int64_t kI32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kI32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::uint32_t kNibbleBits = 4;
constexpr std::uint32_t kNibbleMask = 0xF;
constexpr std::uint32_t kDecimalDigits = 10;
constexpr std::string_view kHexDigits = "0123456789abcdef";

std::uint32_t Side(std::uint32_t tiles) {
  return tiles * kRoomCollisionSamplesPerTileSide;
}

JsonDocument HexJson(const std::optional<std::vector<std::byte>>& bytes) {
  if (!bytes) return nullptr;
  std::string text;
  for (const std::byte value : *bytes) {
    const auto octet = std::to_integer<std::uint32_t>(value);
    text += kHexDigits[octet >> kNibbleBits];
    text += kHexDigits[octet & kNibbleMask];
  }
  return text;
}

std::optional<std::uint32_t> NibbleOf(char digit) {
  if (digit >= '0' && digit <= '9') {
    return static_cast<std::uint32_t>(digit - '0');
  }
  if (digit >= 'a' && digit <= 'f') {
    return static_cast<std::uint32_t>(digit - 'a') + kDecimalDigits;
  }
  return std::nullopt;
}

Result<std::vector<std::byte>> BytesOfHex(const JsonDocument& json,
                                          const std::string& where) {
  const auto refuse = [&] {
    return std::unexpected(
        std::format("{} must be lowercase hexadecimal bytes", where));
  };
  if (!json.is_string()) return refuse();
  const auto& text = json.get_ref<const std::string&>();
  if (text.size() % 2 != 0) return refuse();
  std::vector<std::byte> bytes;
  for (std::size_t at = 0; at < text.size(); at += 2) {
    const auto high = NibbleOf(text[at]);
    const auto low = NibbleOf(text[at + 1]);
    if (!high || !low) return refuse();
    bytes.push_back(static_cast<std::byte>((*high << kNibbleBits) | *low));
  }
  return bytes;
}

Result<std::optional<std::vector<std::byte>>> OptionalHex(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::optional<std::vector<std::byte>>{};
  auto bytes = BytesOfHex(**value, members.Where(key));
  if (!bytes) return std::unexpected(bytes.error());
  return std::optional<std::vector<std::byte>>{std::move(*bytes)};
}

template <typename Value, typename Read>
Result<std::vector<Value>> ListOf(const JsonMembers& members,
                                  std::string_view key, Read read) {
  auto list = members.Get(key);
  if (!list) return std::unexpected(list.error());
  if (!(*list)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  std::vector<Value> values;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto value =
        read((**list)[index], std::format("{}[{}]", members.Where(key), index));
    if (!value) return std::unexpected(value.error());
    values.push_back(std::move(*value));
  }
  return values;
}

Result<RoomNavigationCellBits> CellBitsOf(const JsonDocument& json,
                                          const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"cell", "bits"}); !only) {
    return std::unexpected(only.error());
  }
  auto cell = members.Unsigned("cell", kU32Max);
  if (!cell) return std::unexpected(cell.error());
  auto bits = members.Unsigned("bits", kU32Max);
  if (!bits) return std::unexpected(bits.error());
  return RoomNavigationCellBits{.cell = static_cast<std::uint32_t>(*cell),
                                .bits = static_cast<std::uint32_t>(*bits)};
}

Result<RoomNavigationRecordValue> RecordValueOf(const JsonDocument& json,
                                                const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"record", "value"}); !only) {
    return std::unexpected(only.error());
  }
  auto record = members.Unsigned("record", kU32Max);
  if (!record) return std::unexpected(record.error());
  auto value = members.Integer("value", kI32Min, kI32Max);
  if (!value) return std::unexpected(value.error());
  return RoomNavigationRecordValue{
      .record = static_cast<std::uint32_t>(*record),
      .value = static_cast<std::int32_t>(*value)};
}

Result<RoomNavigationPlatformImport> PlatformImportOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only =
          members.Only({"record", "freeze_tint_value", "unused_slots"});
      !only) {
    return std::unexpected(only.error());
  }
  auto record = members.Unsigned("record", kU32Max);
  if (!record) return std::unexpected(record.error());
  RoomNavigationPlatformImport platform;
  platform.record = static_cast<std::uint32_t>(*record);
  auto tint = members.Get("freeze_tint_value");
  if (!tint) return std::unexpected(tint.error());
  if (!(*tint)->is_null()) {
    auto value = members.Unsigned("freeze_tint_value", kU32Max);
    if (!value) return std::unexpected(value.error());
    platform.freeze_tint_value = static_cast<std::uint32_t>(*value);
  }
  auto slots = members.Get("unused_slots");
  if (!slots) return std::unexpected(slots.error());
  auto bytes = BytesOfHex(**slots, members.Where("unused_slots"));
  if (!bytes) return std::unexpected(bytes.error());
  platform.unused_slots = std::move(*bytes);
  return platform;
}

JsonDocument RecordValuesJson(
    const std::vector<RoomNavigationRecordValue>& values) {
  JsonDocument json = JsonDocument::array();
  for (const RoomNavigationRecordValue& value : values) {
    json.push_back({{"record", value.record}, {"value", value.value}});
  }
  return json;
}

Status HexMembersOf(const JsonMembers& members, RoomNavigationImport& import) {
  const std::array fields{
      std::pair{std::string_view("collision"), &import.collision},
      std::pair{std::string_view("section7"), &import.section7},
      std::pair{std::string_view("ai_stale"), &import.ai_stale},
      std::pair{std::string_view("ai_tail"), &import.ai_tail}};
  for (const auto& [key, field] : fields) {
    auto bytes = OptionalHex(members, key);
    if (!bytes) return std::unexpected(bytes.error());
    *field = std::move(*bytes);
  }
  return {};
}

}  // namespace

namespace room_navigation {

std::expected<std::vector<std::byte>, std::string> SamplesPng(
    const std::vector<std::uint8_t>& samples, std::uint32_t columns,
    std::uint32_t rows) {
  lodepng::State state;
  state.info_raw.colortype = LCT_GREY;
  state.info_raw.bitdepth = kGreyDepth;
  state.info_png.color.colortype = LCT_GREY;
  state.info_png.color.bitdepth = kGreyDepth;
  state.encoder.auto_convert = 0;
  state.encoder.add_id = 0;
  std::vector<unsigned char> png;
  if (const unsigned error =
          lodepng::encode(png, samples, Side(columns), Side(rows), state);
      error != 0) {
    return std::unexpected(std::format("collision: cannot encode the PNG: {}",
                                       lodepng_error_text(error)));
  }
  std::vector<std::byte> bytes(png.size());
  std::ranges::transform(png, bytes.begin(),
                         [](unsigned char value) { return std::byte{value}; });
  return bytes;
}

std::expected<std::vector<std::uint8_t>, std::string> SamplesOfPng(
    std::span<const std::byte> png, std::uint32_t columns, std::uint32_t rows,
    std::string_view where) {
  std::vector<unsigned char> encoded(png.size());
  std::ranges::transform(png, encoded.begin(), [](std::byte value) {
    return std::to_integer<unsigned char>(value);
  });
  lodepng::State state;
  state.decoder.color_convert = 0;
  unsigned width = 0;
  unsigned height = 0;
  if (const unsigned error = lodepng_inspect(&width, &height, &state,
                                             encoded.data(), encoded.size());
      error != 0) {
    return std::unexpected(std::format("{}: not a readable PNG: {}", where,
                                       lodepng_error_text(error)));
  }
  if (width != Side(columns) || height != Side(rows) ||
      state.info_png.color.colortype != LCT_GREY ||
      state.info_png.color.bitdepth != kGreyDepth) {
    return std::unexpected(std::format(
        "{}: the samples must be an 8-bit greyscale {}x{} PNG", where,
        Side(columns), Side(rows)));
  }
  std::vector<unsigned char> raw;
  if (const unsigned error = lodepng::decode(raw, width, height, state, encoded);
      error != 0) {
    return std::unexpected(std::format("{}: cannot decode the PNG: {}", where,
                                       lodepng_error_text(error)));
  }
  return std::vector<std::uint8_t>(raw.begin(), raw.end());
}

}  // namespace room_navigation

std::expected<std::vector<ImageFile>, std::string> RoomNavigationFiles(
    const RoomNavigation& navigation) {
  std::vector<ImageFile> files;
  if (!navigation.collision) return files;
  const RoomCollision& collision = *navigation.collision;
  for (const auto& [name, samples] :
       {std::pair{kRoomCollisionFloorFile, &collision.floor},
        std::pair{kRoomCollisionCeilingFile, &collision.ceiling}}) {
    auto png = nav::SamplesPng(*samples, collision.columns, collision.rows);
    if (!png) return std::unexpected(png.error());
    files.push_back({.name = std::string(name), .bytes = std::move(*png)});
  }
  return files;
}

JsonDocument RoomNavigationImportJson(const RoomNavigationImport& import) {
  JsonDocument cells = JsonDocument::array();
  for (const RoomNavigationCellBits& bits : import.cell_bits) {
    cells.push_back({{"cell", bits.cell}, {"bits", bits.bits}});
  }
  JsonDocument platforms = JsonDocument::array();
  for (const RoomNavigationPlatformImport& platform : import.platforms) {
    platforms.push_back(
        {{"record", platform.record},
         {"freeze_tint_value", platform.freeze_tint_value
                                   ? JsonDocument(*platform.freeze_tint_value)
                                   : JsonDocument(nullptr)},
         {"unused_slots", HexJson(platform.unused_slots)}});
  }
  return {{"collision", HexJson(import.collision)},
          {"cell_bits", std::move(cells)},
          {"section7", HexJson(import.section7)},
          {"ai_stale", HexJson(import.ai_stale)},
          {"ai_tail", HexJson(import.ai_tail)},
          {"gate_end_reserved", import.gate_end_reserved},
          {"floor_switches", RecordValuesJson(import.floor_switches)},
          {"lock_activations", RecordValuesJson(import.lock_activations)},
          {"platforms", std::move(platforms)}};
}

std::expected<RoomNavigationImport, std::string> RoomNavigationImportOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only(
          {"collision", "cell_bits", "section7", "ai_stale", "ai_tail",
           "gate_end_reserved", "floor_switches", "lock_activations",
           "platforms"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomNavigationImport import;
  if (auto hex = HexMembersOf(members, import); !hex) {
    return std::unexpected(hex.error());
  }
  auto cells = ListOf<RoomNavigationCellBits>(members, "cell_bits", CellBitsOf);
  if (!cells) return std::unexpected(cells.error());
  auto reserved = ListOf<std::uint16_t>(
      members, "gate_end_reserved",
      [](const JsonDocument& value, const std::string& path) -> Result<std::uint16_t> {
        if (!value.is_number_unsigned() || value.get<std::uint64_t>() > kU16Max) {
          return std::unexpected(std::format(
              "{} must be a whole number from 0 to {}", path, kU16Max));
        }
        return static_cast<std::uint16_t>(value.get<std::uint64_t>());
      });
  if (!reserved) return std::unexpected(reserved.error());
  auto switches =
      ListOf<RoomNavigationRecordValue>(members, "floor_switches", RecordValueOf);
  if (!switches) return std::unexpected(switches.error());
  auto activations = ListOf<RoomNavigationRecordValue>(
      members, "lock_activations", RecordValueOf);
  if (!activations) return std::unexpected(activations.error());
  auto platforms = ListOf<RoomNavigationPlatformImport>(members, "platforms",
                                                        PlatformImportOf);
  if (!platforms) return std::unexpected(platforms.error());
  import.cell_bits = std::move(*cells);
  import.gate_end_reserved = std::move(*reserved);
  import.floor_switches = std::move(*switches);
  import.lock_activations = std::move(*activations);
  import.platforms = std::move(*platforms);
  return import;
}

}  // namespace VS::Content
