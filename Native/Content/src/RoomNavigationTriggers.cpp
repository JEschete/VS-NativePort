#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"

// floor_triggers, lock_triggers and view_triggers (Field/Mpd.hpp,
// InteractionTarget.cpp, ChestInteractions.cpp, RoomSwitches.cpp,
// RoomRendering.cpp).
namespace VS::Content::room_navigation {
namespace {

constexpr std::size_t kFloorBytes = 0xC;
constexpr std::size_t kTileZAt = 2;
constexpr std::size_t kLayerAt = 4;
constexpr std::size_t kKindAt = 6;
constexpr std::size_t kSwitchAt = 8;
constexpr std::size_t kLockEffectAt = 9;
constexpr std::size_t kActivationAt = 10;
constexpr std::size_t kFadeAt = 11;
constexpr std::int16_t kTrapKinds = static_cast<std::int16_t>(kRoomTrapKinds);
constexpr std::int16_t kSavePointKind = 16;
constexpr std::int8_t kDisabledTrap = 1;
constexpr std::int16_t kSwitchFlag100 = 0;
constexpr std::int16_t kSwitchFlag200 = 1;
constexpr std::int16_t kSwitchNone = 2;

constexpr std::size_t kLockBytes = 0x14;
constexpr std::size_t kKeyAt = 0xC;
constexpr std::size_t kOpenAt = 0xE;
constexpr std::size_t kLinkAt = 0x10;
constexpr std::size_t kTriggeredAt = 0x12;
constexpr std::size_t kDelayAt = 0x13;
constexpr std::int32_t kLockActivation = -25;  // every disc lock (0xE7)
constexpr std::uint8_t kLockStates = 4;
constexpr std::int16_t kCompanionBase = 3;  // kinds 4-7 are companions
constexpr std::int16_t kCompanionLast = 7;
constexpr std::int16_t kNoLink = -1;

// View triggers: x bits 0-4, z 5-9, layer 10, facing 11-13, far 14.
constexpr std::size_t kViewHeaderBytes = 4;
constexpr std::size_t kViewAlignment = 4;
constexpr std::uint32_t kViewCoordinateMask = 0x1F;
constexpr unsigned kViewZShift = 5;
constexpr unsigned kViewLayerShift = 10;
constexpr unsigned kViewFacingShift = 11;
constexpr std::uint32_t kViewFacingMask = 7;
constexpr unsigned kViewFarShift = 14;
constexpr std::uint16_t kViewReservedBit = 0x8000;
constexpr std::int64_t kGroupIdMax = std::numeric_limits<std::int8_t>::max();

constexpr std::int64_t kInt16Min = std::numeric_limits<std::int16_t>::min();
constexpr std::int64_t kInt16Max = std::numeric_limits<std::int16_t>::max();
constexpr std::int64_t kInt8Max = std::numeric_limits<std::int8_t>::max();
constexpr std::int64_t kInt8Min = -kInt8Max - 1;
constexpr std::int64_t kByteMax = std::numeric_limits<std::uint8_t>::max();

Status CheckRecords(Section section, std::size_t stride,
                    std::string_view name) {
  if (stride != 0 && section.size() % stride != 0) {
    return std::unexpected(
        std::format("{}: {} bytes are not whole {}-byte records", name,
                    section.size(), stride));
  }
  return {};
}

RoomTile TileAt(Section record) {
  return {.x = mpd::S16(record, 0), .z = mpd::S16(record, kTileZAt)};
}

Status CheckPlace(const RoomTile& tile, std::int32_t layer,
                  std::string_view where) {
  for (const std::int32_t value : {tile.x, tile.z, layer}) {
    if (auto fits = Fits(value, kInt16Min, kInt16Max,
                         std::format("{}: a tile or layer", where));
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutPlace(const RoomTile& tile, std::int32_t layer, Bytes& record) {
  mpd::PutU16(record, 0, static_cast<std::uint16_t>(tile.x));
  mpd::PutU16(record, kTileZAt, static_cast<std::uint16_t>(tile.z));
  mpd::PutU16(record, kLayerAt, static_cast<std::uint16_t>(layer));
}

std::expected<RoomFloorTrigger, std::string> DecodeFloor(
    Section record, std::size_t index, RoomNavigationImport& import) {
  const std::string where = std::format("floor_triggers record {}", index);
  const std::int16_t kind = mpd::S16(record, kKindAt);
  const std::int16_t switch_value = mpd::S16(record, kSwitchAt);
  const std::int8_t activation = mpd::S8(record, kActivationAt);
  if (mpd::S8(record, kFadeAt) != 0) {
    return std::unexpected(
        std::format("{}: the marker fade is runtime state, not 0", where));
  }
  RoomFloorTrigger trigger{.tile = TileAt(record),
                           .layer = mpd::S16(record, kLayerAt)};
  const auto keep = [&](std::int16_t canonical) {
    if (switch_value != canonical) {
      import.floor_switches.push_back(
          {.record = static_cast<std::uint32_t>(index), .value = switch_value});
    }
  };
  if (kind == kSavePointKind) {
    trigger.kind = RoomFloorTriggerKind::kSavePoint;
    trigger.save_point_id = mpd::U8(record, kActivationAt);
    keep(0);
    return trigger;
  }
  if (kind < 0 || kind >= kTrapKinds) {
    return std::unexpected(
        std::format("{}: kind {} is not a trap (0-15) or 16", where, kind));
  }
  if (activation != 0 && activation != kDisabledTrap) {
    return std::unexpected(
        std::format("{}: trap activation {} is not 0 or 1", where, activation));
  }
  trigger.trap_kind = static_cast<std::uint32_t>(kind);
  trigger.disabled = activation == kDisabledTrap;
  if (switch_value == kSwitchFlag100) {
    trigger.ai_mark = RoomTrapAiMark::kFlag100;
  } else if (switch_value == kSwitchFlag200) {
    trigger.ai_mark = RoomTrapAiMark::kFlag200;
  } else {
    keep(kSwitchNone);
  }
  return trigger;
}

std::int16_t CanonicalSwitch(const RoomFloorTrigger& trigger) {
  if (trigger.kind == RoomFloorTriggerKind::kSavePoint) return 0;
  switch (trigger.ai_mark) {
    case RoomTrapAiMark::kFlag100:
      return kSwitchFlag100;
    case RoomTrapAiMark::kFlag200:
      return kSwitchFlag200;
    case RoomTrapAiMark::kNone:
      break;
  }
  return kSwitchNone;
}

// The trigger fields the game keeps: halfword places, the save point id in the
// trigger's activation byte and trap kinds 0 to 15 (Field/LoadedRoom.cpp
// RoomFloorTriggers, TriggerKind).
Status CheckFloor(const RoomFloorTrigger& trigger, std::string_view where) {
  if (auto place = CheckPlace(trigger.tile, trigger.layer, where); !place) {
    return place;
  }
  if (trigger.kind == RoomFloorTriggerKind::kSavePoint) {
    return Fits(trigger.save_point_id, 0, kByteMax,
                std::format("{}: the save point id", where));
  }
  if (trigger.trap_kind >= static_cast<std::uint32_t>(kTrapKinds)) {
    return std::unexpected(std::format("{}: trap kind {} is not 0 to 15", where,
                                       trigger.trap_kind));
  }
  return {};
}

std::expected<Bytes, std::string> EncodeFloor(const RoomFloorTrigger& trigger,
                                              std::string_view where,
                                              std::int32_t switch_value) {
  if (auto checked = CheckFloor(trigger, where); !checked) {
    return std::unexpected(checked.error());
  }
  Bytes record(kFloorBytes);
  PutPlace(trigger.tile, trigger.layer, record);
  std::int16_t kind = kSavePointKind;
  std::int64_t activation = 0;
  if (trigger.kind == RoomFloorTriggerKind::kSavePoint) {
    activation = trigger.save_point_id;
  } else {
    kind = static_cast<std::int16_t>(trigger.trap_kind);
    activation = trigger.disabled ? kDisabledTrap : 0;
  }
  if (auto fits = Fits(switch_value, kInt16Min, kInt16Max,
                       std::format("{}: the switch value", where));
      !fits) {
    return std::unexpected(fits.error());
  }
  mpd::PutU16(record, kKindAt, static_cast<std::uint16_t>(kind));
  mpd::PutU16(record, kSwitchAt, static_cast<std::uint16_t>(switch_value));
  mpd::PutU8(record, kActivationAt, static_cast<std::uint8_t>(activation));
  return record;
}

std::expected<RoomDoorCompanion, std::string> CompanionOf(
    std::int16_t kind, std::string_view where) {
  if (kind == 0) return RoomDoorCompanion::kNone;
  if (kind <= kCompanionBase || kind > kCompanionLast) {
    return std::unexpected(std::format(
        "{}: kind {} is not 0 or a companion door 4 to 7", where, kind));
  }
  return static_cast<RoomDoorCompanion>(kind - kCompanionBase);
}

Status CheckLockRuntime(Section record, std::string_view where) {
  if (mpd::S8(record, kFadeAt) != 0 || mpd::S16(record, kOpenAt) != 0 ||
      mpd::S8(record, kTriggeredAt) != 0 || mpd::S8(record, kDelayAt) != 0) {
    return std::unexpected(std::format(
        "{}: fade, open, triggered and delay are runtime state, not 0", where));
  }
  return {};
}

std::expected<RoomLockTrigger, std::string> DecodeLock(
    Section record, std::size_t index, std::size_t count,
    RoomNavigationImport& import) {
  const std::string where = std::format("lock_triggers record {}", index);
  if (auto runtime = CheckLockRuntime(record, where); !runtime) {
    return std::unexpected(runtime.error());
  }
  const auto companion = CompanionOf(mpd::S16(record, kKindAt), where);
  if (!companion) return std::unexpected(companion.error());
  const std::uint8_t state = mpd::U8(record, kSwitchAt);
  if (state >= kLockStates) {
    return std::unexpected(
        std::format("{}: lock state {} is not 0 to 3", where, state));
  }
  const std::int16_t link = mpd::S16(record, kLinkAt);
  if (link != kNoLink && (link < 0 || std::cmp_greater_equal(link, count))) {
    return std::unexpected(
        std::format("{}: linked lock {} is not -1 or one of the {} locks",
                    where, link, count));
  }
  const std::int8_t activation = mpd::S8(record, kActivationAt);
  if (activation != 0 && activation != kLockActivation) {
    import.lock_activations.push_back(
        {.record = static_cast<std::uint32_t>(index), .value = activation});
  }
  return RoomLockTrigger{
      .tile = TileAt(record),
      .layer = mpd::S16(record, kLayerAt),
      .companion = *companion,
      .lock = static_cast<RoomLockKind>(state),
      .item = mpd::S16(record, kKeyAt),
      .open_effect = mpd::U8(record, kLockEffectAt),
      .linked_lock = link == kNoLink ? std::nullopt
                                     : std::optional<std::uint32_t>(
                                           static_cast<std::uint32_t>(link)),
      .enabled = activation != 0};
}

std::int64_t LinkValue(const RoomLockTrigger& lock) {
  return lock.linked_lock ? static_cast<std::int64_t>(*lock.linked_lock)
                          : kNoLink;
}

// The lock fields the game keeps: halfword places, item and link and a byte
// open effect (Field/RoomSwitchesLive.cpp door animation state).
Status CheckLock(const RoomLockTrigger& lock, std::string_view where) {
  if (auto place = CheckPlace(lock.tile, lock.layer, where); !place) {
    return place;
  }
  for (auto fits : {Fits(lock.item, kInt16Min, kInt16Max,
                         std::format("{}: the item", where)),
                    Fits(lock.open_effect, 0, kByteMax,
                         std::format("{}: the open effect", where)),
                    Fits(LinkValue(lock), kNoLink, kInt16Max,
                         std::format("{}: the link", where))}) {
    if (!fits) return fits;
  }
  return {};
}

std::expected<Bytes, std::string> EncodeLock(const RoomLockTrigger& lock,
                                             std::string_view where,
                                             std::int32_t activation) {
  if (auto checked = CheckLock(lock, where); !checked) {
    return std::unexpected(checked.error());
  }
  if (auto fits = Fits(activation, kInt8Min, kInt8Max,
                       std::format("{}: the activation", where));
      !fits) {
    return std::unexpected(fits.error());
  }
  Bytes record(kLockBytes);
  PutPlace(lock.tile, lock.layer, record);
  const std::int64_t link = LinkValue(lock);
  const std::int16_t kind =
      lock.companion == RoomDoorCompanion::kNone
          ? 0
          : static_cast<std::int16_t>(
                static_cast<std::int16_t>(lock.companion) + kCompanionBase);
  mpd::PutU16(record, kKindAt, static_cast<std::uint16_t>(kind));
  mpd::PutU8(record, kSwitchAt, static_cast<std::uint8_t>(lock.lock));
  mpd::PutU8(record, kLockEffectAt,
             static_cast<std::uint8_t>(lock.open_effect));
  mpd::PutU8(record, kActivationAt, static_cast<std::uint8_t>(activation));
  mpd::PutU16(record, kKeyAt, static_cast<std::uint16_t>(lock.item));
  mpd::PutU16(record, kLinkAt, static_cast<std::uint16_t>(link));
  return record;
}

template <typename Value>
Value ImportedOr(const std::vector<RoomNavigationRecordValue>& values,
                 std::size_t record, Value canonical) {
  for (const RoomNavigationRecordValue& value : values) {
    if (value.record == record) return static_cast<Value>(value.value);
  }
  return canonical;
}

std::expected<RoomViewOcclusion, std::string> DecodeView(Section section,
                                                         std::size_t& at,
                                                         std::size_t index) {
  const std::string where = std::format("view_triggers record {}", index);
  if (section.size() - at < kViewHeaderBytes) {
    return std::unexpected(std::format("{}: the header is cut off", where));
  }
  const std::uint16_t packed = mpd::U16(section, at);
  const std::uint16_t count = mpd::U16(section, at + mpd::kHalfBytes);
  const std::size_t padded =
      (count + kViewAlignment - 1) / kViewAlignment * kViewAlignment;
  if ((packed & kViewReservedBit) != 0 ||
      section.size() - at - kViewHeaderBytes < padded) {
    return std::unexpected(std::format(
        "{}: bit 15 is set or the {} group ids run past the section", where,
        count));
  }
  RoomViewOcclusion view;
  view.tile = {.x = static_cast<std::int32_t>(packed & kViewCoordinateMask),
               .z = static_cast<std::int32_t>((packed >> kViewZShift) &
                                              kViewCoordinateMask)};
  view.layer = (packed >> kViewLayerShift) & 1U;
  view.facing = (packed >> kViewFacingShift) & kViewFacingMask;
  view.far_camera = ((packed >> kViewFarShift) & 1U) != 0;
  const std::size_t ids_at = at + kViewHeaderBytes;
  for (std::size_t id = 0; id < padded; ++id) {
    const std::int8_t value = mpd::S8(section, ids_at + id);
    if (id >= count ? value != 0 : value < 0) {
      return std::unexpected(std::format(
          "{}: group id byte {} is {}; ids are 0 to 127 and the pad is 0",
          where, id, value));
    }
    if (id < count) {
      view.hide_groups.push_back(static_cast<std::uint32_t>(value));
    }
  }
  at = ids_at + padded;
  return view;
}

Status EncodeView(const RoomViewOcclusion& view, std::size_t index,
                  Bytes& bytes) {
  const std::string where = std::format("view_occlusion record {}", index);
  if (view.tile.x < 0 || view.tile.z < 0 ||
      view.tile.x > static_cast<std::int32_t>(kViewCoordinateMask) ||
      view.tile.z > static_cast<std::int32_t>(kViewCoordinateMask) ||
      view.layer > 1 || view.facing > kViewFacingMask) {
    return std::unexpected(std::format(
        "{}: tile ({}, {}), layer {} or facing {} does not fit the MPD's 5, 5, "
        "1 and 3 bits",
        where, view.tile.x, view.tile.z, view.layer, view.facing));
  }
  if (auto fits = Fits(static_cast<std::int64_t>(view.hide_groups.size()), 0,
                       std::numeric_limits<std::uint16_t>::max(),
                       std::format("{}: the group count", where));
      !fits) {
    return fits;
  }
  mpd::AppendU16(
      bytes,
      static_cast<std::uint16_t>(
          static_cast<std::uint32_t>(view.tile.x) |
          (static_cast<std::uint32_t>(view.tile.z) << kViewZShift) |
          (view.layer << kViewLayerShift) | (view.facing << kViewFacingShift) |
          ((view.far_camera ? 1U : 0U) << kViewFarShift)));
  mpd::AppendU16(bytes, static_cast<std::uint16_t>(view.hide_groups.size()));
  for (const std::uint32_t group : view.hide_groups) {
    if (auto fits =
            Fits(group, 0, kGroupIdMax, std::format("{}: group", where));
        !fits) {
      return fits;
    }
    mpd::AppendU8(bytes, static_cast<std::uint8_t>(group));
  }
  while (bytes.size() % kViewAlignment != 0) mpd::AppendU8(bytes, 0);
  return {};
}

}  // namespace

Status CheckTriggerDomains(const RoomNavigation& navigation) {
  for (std::size_t index = 0; index < navigation.floor_triggers.size();
       ++index) {
    if (auto floor = CheckFloor(navigation.floor_triggers[index],
                                std::format("floor_triggers record {}", index));
        !floor) {
      return floor;
    }
  }
  for (std::size_t index = 0; index < navigation.lock_triggers.size();
       ++index) {
    if (auto lock = CheckLock(navigation.lock_triggers[index],
                              std::format("lock_triggers record {}", index));
        !lock) {
      return lock;
    }
  }
  return {};
}

Status DecodeFloorTriggers(Section section, RoomNavigation& navigation,
                           RoomNavigationImport& import) {
  if (auto whole = CheckRecords(section, kFloorBytes, "floor_triggers");
      !whole) {
    return whole;
  }
  for (std::size_t index = 0; index * kFloorBytes < section.size(); ++index) {
    auto trigger = DecodeFloor(
        section.subspan(index * kFloorBytes, kFloorBytes), index, import);
    if (!trigger) return std::unexpected(trigger.error());
    navigation.floor_triggers.push_back(*trigger);
  }
  return {};
}

std::expected<Bytes, std::string> EncodeFloorTriggers(
    const RoomNavigation& navigation, const RoomNavigationImport* import) {
  Bytes bytes;
  for (std::size_t index = 0; index < navigation.floor_triggers.size();
       ++index) {
    const RoomFloorTrigger& trigger = navigation.floor_triggers[index];
    std::int32_t switch_value = CanonicalSwitch(trigger);
    const bool keeps = trigger.kind == RoomFloorTriggerKind::kSavePoint ||
                       trigger.ai_mark == RoomTrapAiMark::kNone;
    if (import != nullptr && keeps) {
      switch_value = ImportedOr(import->floor_switches, index, switch_value);
    }
    auto record = EncodeFloor(
        trigger, std::format("floor_triggers record {}", index), switch_value);
    if (!record) return std::unexpected(record.error());
    bytes.insert(bytes.end(), record->begin(), record->end());
  }
  return bytes;
}

Status DecodeLockTriggers(Section section, RoomNavigation& navigation,
                          RoomNavigationImport& import) {
  if (auto whole = CheckRecords(section, kLockBytes, "lock_triggers"); !whole) {
    return whole;
  }
  const std::size_t count = section.size() / kLockBytes;
  for (std::size_t index = 0; index < count; ++index) {
    auto lock = DecodeLock(section.subspan(index * kLockBytes, kLockBytes),
                           index, count, import);
    if (!lock) return std::unexpected(lock.error());
    navigation.lock_triggers.push_back(*lock);
  }
  return {};
}

std::expected<Bytes, std::string> EncodeLockTriggers(
    const RoomNavigation& navigation, const RoomNavigationImport* import) {
  Bytes bytes;
  for (std::size_t index = 0; index < navigation.lock_triggers.size();
       ++index) {
    const RoomLockTrigger& lock = navigation.lock_triggers[index];
    std::int32_t activation = 0;
    if (lock.enabled) {
      activation = kLockActivation;
      if (import != nullptr) {
        activation = ImportedOr(import->lock_activations, index, activation);
      }
    }
    auto record = EncodeLock(
        lock, std::format("lock_triggers record {}", index), activation);
    if (!record) return std::unexpected(record.error());
    bytes.insert(bytes.end(), record->begin(), record->end());
  }
  return bytes;
}

Status DecodeViewTriggers(Section section, RoomNavigation& navigation) {
  std::size_t at = 0;
  while (at < section.size()) {
    auto view = DecodeView(section, at, navigation.view_occlusion.size());
    if (!view) return std::unexpected(view.error());
    navigation.view_occlusion.push_back(std::move(*view));
  }
  return {};
}

std::expected<Bytes, std::string> EncodeViewTriggers(
    const RoomNavigation& navigation) {
  Bytes bytes;
  for (std::size_t index = 0; index < navigation.view_occlusion.size();
       ++index) {
    if (auto view = EncodeView(navigation.view_occlusion[index], index, bytes);
        !view) {
      return std::unexpected(view.error());
    }
  }
  return bytes;
}

}  // namespace VS::Content::room_navigation
