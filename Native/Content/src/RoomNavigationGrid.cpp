#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"

namespace VS::Content::room_navigation {
namespace {

// The collision map (Field/CollisionSampling.hpp): an 8-byte header (width,
// height, height origin, pattern count), a floor then a ceiling descriptor
// per tile (row-major), then 16-byte sample patterns. A descriptor holds the
// pattern index (bits 0-10) and the height bias / 4 (bits 11-15).
constexpr std::size_t kCollisionHeaderBytes = 8;
constexpr std::size_t kHeightOriginAt = 4;
constexpr std::size_t kDescriptorBytes = 2;
constexpr std::size_t kCollisionLayers = 2;
constexpr std::uint32_t kPatternIndexMask = 0x7FF;
constexpr std::uint32_t kPatternLimit = kPatternIndexMask + 1;
constexpr unsigned kBiasShift = 11;
constexpr std::uint32_t kBiasStep = 4;
constexpr std::uint8_t kHeightCodeMask = 0x7F;
constexpr std::uint8_t kNoSurfaceBit = 0x80;
constexpr std::uint8_t kBiasAlignMask = 0x7C;
constexpr std::uint32_t kSide = kRoomCollisionSamplesPerTileSide;

// Tile cell bits (Field/Mpd.hpp MpdTileCell).
constexpr std::uint32_t kSurfaceKindMask = 0x1F;
constexpr unsigned kSlopeBit = 5;
constexpr unsigned kBlocksSphereBit = 6;
constexpr unsigned kPassabilityShift = 10;
constexpr std::uint32_t kPassabilityMask = 7;
constexpr std::uint32_t kPassabilityKinds = 6;
constexpr unsigned kEventTriggerBit = 13;
constexpr unsigned kDoorBit = 14;
constexpr unsigned kRoomTriggerBit = 16;
constexpr unsigned kPitBit = 17;
constexpr unsigned kOccludesViewBit = 18;
constexpr unsigned kSphereFloorBit = 19;
constexpr unsigned kNoGimmickBit = 20;
constexpr unsigned kAiAreaShift = 23;
constexpr std::uint32_t kAiAreaMask = 0xF;
constexpr unsigned kAiNoWalkBit = 27;
constexpr unsigned kAiNoFlightBit = 28;
constexpr unsigned kAiTargetExposedBit = 29;
constexpr unsigned kAiFlightDetourStopBit = 30;
constexpr unsigned kAiWalkDetourStopBit = 31;
// Bits 7-9, 15 and 21-22: never read (Mpd.hpp, #347).
constexpr std::uint32_t kUnreadCellBits = 0x00608380;
constexpr std::size_t kCellBytes = 4;

// zone_bounds: min x, min z, max x, max z as i16 tiles.
constexpr std::size_t kBoundsBytes = 8;
constexpr std::size_t kBoundsMinZAt = 2;
constexpr std::size_t kBoundsMaxXAt = 4;
constexpr std::size_t kBoundsMaxZAt = 6;
constexpr std::size_t kSection7Bytes = 256;

constexpr std::int64_t kInt16Min = std::numeric_limits<std::int16_t>::min();
constexpr std::int64_t kInt16Max = std::numeric_limits<std::int16_t>::max();

using Pattern = std::array<std::uint8_t, kSamplesPerTile>;

bool Bit(std::uint32_t word, unsigned bit) { return ((word >> bit) & 1U) != 0; }

std::uint32_t Flag(bool value, unsigned bit) {
  return value ? (1U << bit) : 0U;
}

std::uint32_t MaskedCellWord(const RoomTileCell& cell) noexcept {
  const auto passability =
      static_cast<std::uint32_t>(cell.passability) & kPassabilityMask;
  return (cell.surface_kind & kSurfaceKindMask) | Flag(cell.slope, kSlopeBit) |
         Flag(cell.blocks_sphere, kBlocksSphereBit) |
         (passability << kPassabilityShift) |
         Flag(cell.event_trigger, kEventTriggerBit) |
         Flag(cell.door, kDoorBit) | Flag(cell.room_trigger, kRoomTriggerBit) |
         Flag(cell.pit, kPitBit) | Flag(cell.occludes_view, kOccludesViewBit) |
         Flag(cell.sphere_floor, kSphereFloorBit) |
         Flag(cell.no_gimmick, kNoGimmickBit) |
         ((cell.ai_area & kAiAreaMask) << kAiAreaShift) |
         Flag(cell.ai_no_walk, kAiNoWalkBit) |
         Flag(cell.ai_no_flight, kAiNoFlightBit) |
         Flag(cell.ai_target_exposed, kAiTargetExposedBit) |
         Flag(cell.ai_flight_detour_stop, kAiFlightDetourStopBit) |
         Flag(cell.ai_walk_detour_stop, kAiWalkDetourStopBit);
}

std::size_t SampleIndex(std::uint32_t columns, std::uint32_t tile_x,
                        std::uint32_t tile_z, std::uint32_t sample) {
  const std::uint32_t sample_x = tile_x * kSide + (sample % kSide);
  const std::uint32_t sample_z = tile_z * kSide + (sample / kSide);
  return (std::size_t{sample_z} * columns * kSide) + sample_x;
}

Status DecodeLayer(Section section, const RoomCollision& extent,
                   std::size_t layer, std::size_t pattern_count,
                   std::vector<std::uint8_t>& samples) {
  const std::size_t tiles = std::size_t{extent.columns} * extent.rows;
  const std::size_t patterns_at =
      kCollisionHeaderBytes + (tiles * kCollisionLayers * kDescriptorBytes);
  samples.assign(tiles * kSamplesPerTile, 0);
  for (std::uint32_t z = 0; z < extent.rows; ++z) {
    for (std::uint32_t x = 0; x < extent.columns; ++x) {
      const std::size_t descriptor =
          (layer * tiles) + (std::size_t{z} * extent.columns) + x;
      const std::uint16_t word = mpd::U16(
          section, kCollisionHeaderBytes + (descriptor * kDescriptorBytes));
      const std::uint32_t pattern = word & kPatternIndexMask;
      if (pattern >= pattern_count) {
        return std::unexpected(std::format(
            "collision_map descriptor {}: pattern {} is past the {} patterns",
            descriptor, pattern, pattern_count));
      }
      const auto bias =
          static_cast<std::uint8_t>((word >> kBiasShift) * kBiasStep);
      for (std::uint32_t sample = 0; sample < kSamplesPerTile; ++sample) {
        const std::uint8_t stored = mpd::U8(
            section, patterns_at +
                         (static_cast<std::size_t>(pattern) * kSamplesPerTile) +
                         sample);
        samples[SampleIndex(extent.columns, x, z, sample)] =
            static_cast<std::uint8_t>(((stored + bias) & kHeightCodeMask) |
                                      (stored & kNoSurfaceBit));
      }
    }
  }
  return {};
}

std::expected<RoomCollision, std::string> CollisionExtent(Section section) {
  if (section.size() < kCollisionHeaderBytes) {
    return std::unexpected(std::format(
        "collision_map: {} bytes are shorter than the 8-byte header",
        section.size()));
  }
  const std::int16_t width = mpd::S16(section, 0);
  const std::int16_t height = mpd::S16(section, 2);
  if (width < 1 || height < 1 || width > static_cast<int>(kGridSideLimit) ||
      height > static_cast<int>(kGridSideLimit)) {
    return std::unexpected(std::format(
        "collision_map: the grid is {}x{}; the MPD holds 1 to 32 tiles a side",
        width, height));
  }
  return RoomCollision{.columns = static_cast<std::uint32_t>(width),
                       .rows = static_cast<std::uint32_t>(height),
                       .height_origin = mpd::S16(section, kHeightOriginAt),
                       .floor = {},
                       .ceiling = {}};
}

// The pattern a tile's samples store and the bias they are stored against:
// bias = min(height codes) & ~3 (exact for every disc room).
std::pair<Pattern, std::uint32_t> TilePattern(
    const std::vector<std::uint8_t>& samples, std::uint32_t columns,
    std::uint32_t x, std::uint32_t z) {
  Pattern codes{};
  for (std::uint32_t sample = 0; sample < kSamplesPerTile; ++sample) {
    codes[sample] = samples[SampleIndex(columns, x, z, sample)];
  }
  std::uint8_t lowest = kHeightCodeMask;
  for (const std::uint8_t code : codes) {
    lowest =
        std::min(lowest, static_cast<std::uint8_t>(code & kHeightCodeMask));
  }
  const auto bias = static_cast<std::uint8_t>(lowest & kBiasAlignMask);
  Pattern stored{};
  for (std::uint32_t sample = 0; sample < kSamplesPerTile; ++sample) {
    stored[sample] =
        static_cast<std::uint8_t>(((codes[sample] - bias) & kHeightCodeMask) |
                                  (codes[sample] & kNoSurfaceBit));
  }
  return {stored, bias / kBiasStep};
}

Status CheckCollisionShape(const RoomCollision& collision) {
  if (collision.columns < 1 || collision.rows < 1 ||
      collision.columns > kGridSideLimit || collision.rows > kGridSideLimit) {
    return std::unexpected(std::format(
        "collision: the grid is {}x{}; the runtime holds 1 to 32 tiles a side",
        collision.columns, collision.rows));
  }
  const std::size_t samples =
      std::size_t{collision.columns} * collision.rows * kSamplesPerTile;
  if (collision.floor.size() != samples ||
      collision.ceiling.size() != samples) {
    return std::unexpected(std::format(
        "collision: the layers hold {} and {} samples; the grid needs {}",
        collision.floor.size(), collision.ceiling.size(), samples));
  }
  return Fits(collision.height_origin, kInt16Min, kInt16Max,
              "collision: the height origin");
}

}  // namespace

Status Fits(std::int64_t value, std::int64_t min, std::int64_t max,
            std::string_view what) {
  if (value < min || value > max) {
    return std::unexpected(
        std::format("{} {} is outside {} to {}", what, value, min, max));
  }
  return {};
}

Status CheckGridDomains(const RoomNavigation& navigation) {
  if (navigation.collision) {
    if (auto shape = CheckCollisionShape(*navigation.collision); !shape) {
      return shape;
    }
  }
  for (std::size_t index = 0; index < navigation.tiles.size(); ++index) {
    if (auto word = EncodeCell(navigation.tiles[index],
                               std::format("tiles record {}", index));
        !word) {
      return std::unexpected(word.error());
    }
  }
  if (!navigation.camera_bounds) return {};
  const RoomCameraBounds& bounds = *navigation.camera_bounds;
  for (const std::int32_t value :
       {bounds.min.x, bounds.min.z, bounds.max.x, bounds.max.z}) {
    if (auto fits = Fits(value, kInt16Min, kInt16Max, "camera_bounds: a bound");
        !fits) {
      return fits;
    }
  }
  return {};
}

std::size_t TileCount(const std::optional<RoomCollision>& collision) {
  return collision ? std::size_t{collision->columns} * collision->rows : 0;
}

std::expected<std::optional<RoomCollision>, std::string> DecodeCollision(
    Section section) {
  if (section.empty()) return std::optional<RoomCollision>{};
  auto collision = CollisionExtent(section);
  if (!collision) return std::unexpected(collision.error());
  const std::size_t tiles = std::size_t{collision->columns} * collision->rows;
  const std::size_t patterns_at =
      kCollisionHeaderBytes + (tiles * kCollisionLayers * kDescriptorBytes);
  if (section.size() < patterns_at ||
      (section.size() - patterns_at) % kSamplesPerTile != 0) {
    return std::unexpected(std::format(
        "collision_map: {} bytes do not hold {} descriptors and whole 16-byte "
        "patterns",
        section.size(), tiles * kCollisionLayers));
  }
  const std::size_t count = (section.size() - patterns_at) / kSamplesPerTile;
  if (auto floor = DecodeLayer(section, *collision, 0, count, collision->floor);
      !floor) {
    return std::unexpected(floor.error());
  }
  if (auto ceiling =
          DecodeLayer(section, *collision, 1, count, collision->ceiling);
      !ceiling) {
    return std::unexpected(ceiling.error());
  }
  return std::optional<RoomCollision>{std::move(*collision)};
}

std::expected<Bytes, std::string> CanonicalCollision(
    const RoomCollision& collision) {
  if (auto shape = CheckCollisionShape(collision); !shape) {
    return std::unexpected(shape.error());
  }
  std::map<Pattern, std::uint32_t> index_of;
  std::vector<Pattern> patterns;
  std::vector<std::uint16_t> descriptors;
  for (const auto* layer : {&collision.floor, &collision.ceiling}) {
    for (std::uint32_t z = 0; z < collision.rows; ++z) {
      for (std::uint32_t x = 0; x < collision.columns; ++x) {
        const auto [pattern, bias] =
            TilePattern(*layer, collision.columns, x, z);
        const auto [found, added] = index_of.try_emplace(
            pattern, static_cast<std::uint32_t>(patterns.size()));
        if (added) patterns.push_back(pattern);
        descriptors.push_back(
            static_cast<std::uint16_t>(found->second | (bias << kBiasShift)));
      }
    }
  }
  if (patterns.size() > kPatternLimit) {
    return std::unexpected(
        std::format("collision: {} distinct sample patterns; the MPD holds {}",
                    patterns.size(), kPatternLimit));
  }
  Bytes bytes;
  mpd::AppendU16(bytes, static_cast<std::uint16_t>(collision.columns));
  mpd::AppendU16(bytes, static_cast<std::uint16_t>(collision.rows));
  mpd::AppendU16(bytes, static_cast<std::uint16_t>(collision.height_origin));
  mpd::AppendU16(bytes, static_cast<std::uint16_t>(patterns.size()));
  for (const std::uint16_t descriptor : descriptors) {
    mpd::AppendU16(bytes, descriptor);
  }
  for (const Pattern& pattern : patterns) {
    for (const std::uint8_t sample : pattern) mpd::AppendU8(bytes, sample);
  }
  return bytes;
}

std::expected<Bytes, std::string> EncodeCollision(
    const std::optional<RoomCollision>& collision,
    const RoomNavigationImport* import) {
  if (!collision) return Bytes{};
  if (import != nullptr && import->collision) {
    // The stored map wins only while it still decodes to the records.
    const auto stored = DecodeCollision(*import->collision);
    if (stored && *stored == collision) return *import->collision;
  }
  return CanonicalCollision(*collision);
}

std::expected<CellBits, std::string> DecodeCell(std::uint32_t word,
                                                std::string_view where) {
  const std::uint32_t passability =
      (word >> kPassabilityShift) & kPassabilityMask;
  if (passability >= kPassabilityKinds) {
    return std::unexpected(
        std::format("{}: passability {} is not 0 to 5", where, passability));
  }
  RoomTileCell cell{.surface_kind = word & kSurfaceKindMask,
                    .slope = Bit(word, kSlopeBit),
                    .blocks_sphere = Bit(word, kBlocksSphereBit),
                    .passability = static_cast<RoomPassability>(passability),
                    .event_trigger = Bit(word, kEventTriggerBit),
                    .door = Bit(word, kDoorBit),
                    .room_trigger = Bit(word, kRoomTriggerBit),
                    .pit = Bit(word, kPitBit),
                    .occludes_view = Bit(word, kOccludesViewBit),
                    .sphere_floor = Bit(word, kSphereFloorBit),
                    .no_gimmick = Bit(word, kNoGimmickBit),
                    .ai_area = (word >> kAiAreaShift) & kAiAreaMask,
                    .ai_no_walk = Bit(word, kAiNoWalkBit),
                    .ai_no_flight = Bit(word, kAiNoFlightBit),
                    .ai_target_exposed = Bit(word, kAiTargetExposedBit),
                    .ai_flight_detour_stop = Bit(word, kAiFlightDetourStopBit),
                    .ai_walk_detour_stop = Bit(word, kAiWalkDetourStopBit)};
  return CellBits{.cell = cell, .unread = word & kUnreadCellBits};
}

std::expected<std::uint32_t, std::string> EncodeCell(const RoomTileCell& cell,
                                                     std::string_view where) {
  if (cell.surface_kind > kSurfaceKindMask || cell.ai_area > kAiAreaMask) {
    return std::unexpected(
        std::format("{}: surface kind {} or AI area {} do not fit the cell "
                    "word's 5 and 4 bits",
                    where, cell.surface_kind, cell.ai_area));
  }
  return MaskedCellWord(cell);
}

Status DecodeTiles(Section section, RoomNavigation& navigation,
                   RoomNavigationImport& import) {
  const std::size_t tiles = TileCount(navigation.collision);
  if (!navigation.collision && !section.empty()) {
    return std::unexpected("tile_cells: the room has cells but no collision");
  }
  if (section.size() != tiles * kCellBytes) {
    return std::unexpected(
        std::format("tile_cells: {} bytes; the collision grid needs {}",
                    section.size(), tiles * kCellBytes));
  }
  navigation.tiles.reserve(tiles);
  for (std::size_t index = 0; index < tiles; ++index) {
    const auto cell = DecodeCell(mpd::U32(section, index * kCellBytes),
                                 std::format("tile_cells record {}", index));
    if (!cell) return std::unexpected(cell.error());
    navigation.tiles.push_back(cell->cell);
    if (cell->unread != 0) {
      import.cell_bits.push_back(
          {.cell = static_cast<std::uint32_t>(index), .bits = cell->unread});
    }
  }
  return {};
}

std::expected<Bytes, std::string> EncodeTiles(
    const RoomNavigation& navigation, const RoomNavigationImport* import) {
  const std::size_t tiles = TileCount(navigation.collision);
  if (navigation.tiles.size() != tiles) {
    return std::unexpected(
        std::format("tiles: {} cells; the collision grid needs {}",
                    navigation.tiles.size(), tiles));
  }
  std::vector<std::uint32_t> words;
  words.reserve(tiles);
  for (std::size_t index = 0; index < tiles; ++index) {
    const auto word = EncodeCell(navigation.tiles[index],
                                 std::format("tiles record {}", index));
    if (!word) return std::unexpected(word.error());
    words.push_back(*word);
  }
  if (import != nullptr) {
    for (const auto& bits : import->cell_bits) {
      if (bits.cell < words.size()) {
        words[bits.cell] |= bits.bits & kUnreadCellBits;
      }
    }
  }
  Bytes bytes;
  for (const std::uint32_t word : words) mpd::AppendU32(bytes, word);
  return bytes;
}

std::expected<std::optional<RoomCameraBounds>, std::string> DecodeCameraBounds(
    Section section) {
  if (section.empty()) return std::optional<RoomCameraBounds>{};
  if (section.size() != kBoundsBytes) {
    return std::unexpected(
        std::format("zone_bounds: {} bytes; the record is 8", section.size()));
  }
  return std::optional<RoomCameraBounds>{RoomCameraBounds{
      .min = {.x = mpd::S16(section, 0), .z = mpd::S16(section, kBoundsMinZAt)},
      .max = {.x = mpd::S16(section, kBoundsMaxXAt),
              .z = mpd::S16(section, kBoundsMaxZAt)}}};
}

std::expected<Bytes, std::string> EncodeCameraBounds(
    const std::optional<RoomCameraBounds>& bounds) {
  if (!bounds) return Bytes{};
  Bytes bytes;
  for (const std::int32_t value :
       {bounds->min.x, bounds->min.z, bounds->max.x, bounds->max.z}) {
    if (auto fits = Fits(value, kInt16Min, kInt16Max, "camera_bounds: a bound");
        !fits) {
      return std::unexpected(fits.error());
    }
    mpd::AppendU16(bytes, static_cast<std::uint16_t>(value));
  }
  return bytes;
}

// Section 7 has no reader; every disc room with collision holds 256 zero
// bytes.
Bytes CanonicalSection7(const RoomNavigation& navigation) {
  return navigation.collision ? Bytes(kSection7Bytes) : Bytes{};
}

}  // namespace VS::Content::room_navigation

namespace VS::Content {

std::uint32_t RoomTileCellWord(const RoomTileCell& cell) noexcept {
  return room_navigation::MaskedCellWord(cell);
}

}  // namespace VS::Content
