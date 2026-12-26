#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The stable ids room records name instead of the legacy numbers the MPD
// sections hold (ASSET_PIPELINE.md §6.3, #198): items, rooms, enemy
// templates, images, events and the like. A room's typed records keep the
// numbers the runtime indexes by; its authored files name each one by id, and
// a room converter fills one map per conversion from the catalogs.
//
// A domain is a short lowercase name (`item`, `room`, `enemy-template`,
// `image`) that the record family using it documents with its legacy key.
namespace VS::Content {
enum class ItemKind : std::uint8_t;

// The domains the room families name, with their legacy keys.
inline constexpr std::string_view kRoomItemDomain = "item";  // item number
// The template's slot in the room's zone, named by the enemy-imports row
// that imported it (EnemyImportId).
inline constexpr std::string_view kRoomEnemyTemplateDomain = "enemy-template";
// The TIM's index in the room's zone texture table.
inline constexpr std::string_view kRoomImageDomain = "image";
inline constexpr std::string_view kRoomZoneRoomDomain = "zone-room";
inline constexpr std::string_view kRoomBackgroundDomain = "background";
// The action number; traps name actions kRoomTrapActionBase on
// (RoomNavigation.hpp).
inline constexpr std::string_view kRoomActionDomain = "action";
// The domains event scripts name besides rooms and items (EventScript.hpp):
// a zone by its number (legacy_zone), a shared animation set by the request
// number that loads it (AnimationSetRequests.hpp), a music file and a sound
// effect bank by their entries in the audio catalog's tables (the lowest
// entry of a file a table lists twice), a splash image by its entry in
// SplashImages.hpp's table (the lowest, likewise) and an effect by its
// package number (EffectPackages.hpp).
inline constexpr std::string_view kZoneDomain = "zone";
inline constexpr std::string_view kAnimationSetDomain = "animation-set-request";
inline constexpr std::string_view kMusicDomain = "music";
inline constexpr std::string_view kSoundBankDomain = "sound-bank";
inline constexpr std::string_view kSplashImageDomain = "splash-image";
inline constexpr std::string_view kEffectDomain = "effect";
// A room's own zone's rooms by slot: its scripts run in that zone, so a
// change_room to the current zone names them (RoomReferencesOf).
inline constexpr std::string_view kHomeZoneRoomDomain = "home-zone-room";

inline constexpr unsigned kRoomZoneShift = 16;
inline constexpr std::int64_t kRoomSlotLimit = 0xFFFF;
inline constexpr unsigned kRoomFarSectorShift = 32;

// A room by zone number and room table slot.
[[nodiscard]] constexpr std::int64_t RoomZoneRoomKey(
    std::uint32_t zone, std::uint32_t slot) noexcept {
  return (static_cast<std::int64_t>(zone) << kRoomZoneShift) | slot;
}
// A tiled background by the sector and size of its FAR file.
[[nodiscard]] constexpr std::int64_t RoomBackgroundKey(
    std::uint32_t far_sector, std::uint32_t far_bytes) noexcept {
  return (static_cast<std::int64_t>(far_sector) << kRoomFarSectorShift) |
         far_bytes;
}
// A converted tiled background's RoomBackgroundKey and layout id: the table
// the MPD codec maps a room's background through (RoomBackgroundIdsOf).
using RoomBackgroundId = std::pair<std::int64_t, std::string>;

class RoomReferences {
 public:
  // Binds `legacy` and `id` in `domain`; refuses an empty id and a number or
  // id already bound to something else there.
  [[nodiscard]] std::expected<void, std::string> Add(std::string_view domain,
                                                     std::int64_t legacy,
                                                     std::string id);
  // The id bound to `legacy`; the error names the domain and number.
  [[nodiscard]] std::expected<std::string, std::string> IdOf(
      std::string_view domain, std::int64_t legacy) const;
  // The number bound to `id`; the error names the domain and id.
  [[nodiscard]] std::expected<std::int64_t, std::string> LegacyOf(
      std::string_view domain, std::string_view id) const;
  // Loot can name items with no MPD number. These are not event/lock aliases.
  [[nodiscard]] std::expected<void, std::string> AddNativeItem(std::string id,
                                                               ItemKind kind);
  [[nodiscard]] std::optional<ItemKind> NativeItemKind(
      std::string_view id) const;

 private:
  struct Domain {
    std::string name;
    std::vector<std::pair<std::int64_t, std::string>> bindings;
  };
  [[nodiscard]] const Domain* Find(std::string_view domain) const;
  // Vectors, not maps: moving the references then cannot throw.
  std::vector<Domain> domains_;
  std::vector<std::pair<std::string, ItemKind>> native_items_;
};

}  // namespace VS::Content
