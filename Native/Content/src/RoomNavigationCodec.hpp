#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/RoomNavigation.hpp"

// The navigation family's section codecs, shared by RoomNavigation*.cpp.
namespace VS::Content::room_navigation {

using Bytes = std::vector<std::byte>;
using Section = std::span<const std::byte>;
using Status = std::expected<void, std::string>;

inline constexpr std::uint32_t kGridSideLimit = 32;
inline constexpr std::uint32_t kSamplesPerTile =
    kRoomCollisionSamplesPerTileSide * kRoomCollisionSamplesPerTileSide;

// The grid's tile count, 0 without collision.
[[nodiscard]] std::size_t TileCount(
    const std::optional<RoomCollision>& collision);

// RoomNavigationGrid.cpp: collision_map, tile_cells, zone_bounds, section7.
[[nodiscard]] std::expected<std::optional<RoomCollision>, std::string>
DecodeCollision(Section section);
[[nodiscard]] std::expected<Bytes, std::string> CanonicalCollision(
    const RoomCollision& collision);
[[nodiscard]] std::expected<Bytes, std::string> EncodeCollision(
    const std::optional<RoomCollision>& collision,
    const RoomNavigationImport* import);

struct CellBits {
  RoomTileCell cell;
  std::uint32_t unread = 0;
};
[[nodiscard]] std::expected<CellBits, std::string> DecodeCell(
    std::uint32_t word, std::string_view where);
[[nodiscard]] std::expected<std::uint32_t, std::string> EncodeCell(
    const RoomTileCell& cell, std::string_view where);

[[nodiscard]] Status DecodeTiles(Section section, RoomNavigation& navigation,
                                 RoomNavigationImport& import);
[[nodiscard]] std::expected<Bytes, std::string> EncodeTiles(
    const RoomNavigation& navigation, const RoomNavigationImport* import);

[[nodiscard]] std::expected<std::optional<RoomCameraBounds>, std::string>
DecodeCameraBounds(Section section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeCameraBounds(
    const std::optional<RoomCameraBounds>& bounds);

[[nodiscard]] Bytes CanonicalSection7(const RoomNavigation& navigation);

// RoomNavigationAi.cpp: ai_navigation.
[[nodiscard]] Status DecodeAi(Section section, RoomNavigation& navigation,
                              RoomNavigationImport& import);
[[nodiscard]] std::expected<Bytes, std::string> EncodeAi(
    const RoomNavigation& navigation, const RoomNavigationImport* import);

// RoomNavigationTriggers.cpp: floor_triggers, lock_triggers, view_triggers.
[[nodiscard]] Status DecodeFloorTriggers(Section section,
                                         RoomNavigation& navigation,
                                         RoomNavigationImport& import);
[[nodiscard]] std::expected<Bytes, std::string> EncodeFloorTriggers(
    const RoomNavigation& navigation, const RoomNavigationImport* import);
[[nodiscard]] Status DecodeLockTriggers(Section section,
                                        RoomNavigation& navigation,
                                        RoomNavigationImport& import);
[[nodiscard]] std::expected<Bytes, std::string> EncodeLockTriggers(
    const RoomNavigation& navigation, const RoomNavigationImport* import);
[[nodiscard]] Status DecodeViewTriggers(Section section,
                                        RoomNavigation& navigation);
[[nodiscard]] std::expected<Bytes, std::string> EncodeViewTriggers(
    const RoomNavigation& navigation);

// RoomNavigationPlatforms.cpp: moving_platforms.
[[nodiscard]] Status DecodePlatforms(Section section,
                                     RoomNavigation& navigation,
                                     RoomNavigationImport& import);
[[nodiscard]] std::expected<Bytes, std::string> EncodePlatforms(
    const RoomNavigation& navigation, const RoomNavigationImport* import);

// Shared range check for the encoders: `value` fits [min, max].
[[nodiscard]] Status Fits(std::int64_t value, std::int64_t min,
                          std::int64_t max, std::string_view what);

// JSON names of the enums, indexed by value.
inline constexpr std::array<std::string_view, 6> kPassabilityNames{
    "open",           "closed_above_sum", "closed_above_difference",
    "closed_below_sum", "closed_below_difference", "closed"};
inline constexpr std::array<std::string_view, 3> kTrapAiMarkNames{
    "flag_100", "flag_200", "none"};
inline constexpr std::array<std::string_view, 4> kLockKindNames{
    "none", "item", "magic", "item_or_magic"};
inline constexpr std::array<std::string_view, 5> kCompanionNames{
    "none", "minus_z", "plus_x", "plus_z", "minus_x"};
inline constexpr std::array<std::string_view, 2> kCameraNames{"near", "far"};

// 20.12 fixed point per world unit in platform positions.
inline constexpr double kFixedOne = 4096.0;

// The collision layer `samples` as an 8-bit greyscale PNG `columns` tiles wide
// (RoomNavigationFiles.cpp), and back.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string> SamplesPng(
    const std::vector<std::uint8_t>& samples, std::uint32_t columns,
    std::uint32_t rows);
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string>
SamplesOfPng(std::span<const std::byte> png, std::uint32_t columns,
             std::uint32_t rows, std::string_view where);

// Tile cells as JSON objects of their non-default members (RoomNavigationJson
// .cpp), and back (RoomNavigationJsonReader.cpp).
[[nodiscard]] JsonDocument CellJson(const RoomTileCell& cell);
[[nodiscard]] std::expected<RoomTileCell, std::string> CellOf(
    const JsonDocument& json, const std::string& where);

}  // namespace VS::Content::room_navigation
