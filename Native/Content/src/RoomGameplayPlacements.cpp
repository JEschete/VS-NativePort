#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// Enemy and object placements (Field/Mpd.hpp MpdEnemySpawn and
// MpdObjectSpawn; Field/RoomLoading.cpp DecodeRoomPlacements).
namespace VS::Content::room_gameplay {
namespace {

using mpd::PutU16;
using mpd::PutU32;
using mpd::PutU8;
using mpd::U16;
using mpd::U32;
using mpd::U8;

constexpr std::size_t kPlacementBytes = 0x28;
constexpr std::uint8_t kEnemyKind = 0;
constexpr std::uint8_t kObjectKind = 1;
constexpr std::size_t kIndexAt = 1;
constexpr std::size_t kHiddenAt = 2;

// MpdEnemySpawn.
constexpr std::size_t kEnemyIdAt = 4;
constexpr std::size_t kEnemySlotAt = 5;
constexpr std::size_t kFlagTestAt = 6;
constexpr std::size_t kStatTestAt = 7;
constexpr std::size_t kFlagValueAt = 8;
constexpr std::size_t kStatValueAt = 0xA;
constexpr std::size_t kEnemyTileXAt = 0xC;
constexpr std::size_t kEnemySurfaceAt = 0xD;
constexpr std::size_t kEnemyTileZAt = 0xE;
constexpr std::size_t kEnemyFacingAt = 0xF;
constexpr std::size_t kSettingsAt = 0x10;
constexpr std::size_t kAiSettingsAt = 0x14;
constexpr std::size_t kDropAt = 0x1A;
constexpr std::size_t kDropCountAt = 0x20;
constexpr std::size_t kDispositionAt = 0x23;
constexpr std::size_t kRetainAt = 0x24;
constexpr std::size_t kVariantAt = 0x25;
constexpr std::size_t kCombatPoseAt = 0x26;
constexpr std::size_t kSceneTestAt = 0x27;
constexpr std::size_t kDrops = 3;
constexpr std::uint8_t kLastFlagTest = 3;
constexpr std::uint8_t kLastStatTest = 5;
constexpr std::uint8_t kLastSceneTest = 3;
constexpr std::uint8_t kNeutralCode = 1;
constexpr std::uint8_t kHostileCode = 2;
constexpr std::uint8_t kPeacefulCode = 0;
constexpr std::uint8_t kFirstFlagStatTest = 3;
constexpr unsigned kStatFlagBits = 10;

// Settings word (ActorSpawning.cpp, ActorSettings.cpp).
constexpr unsigned kDecisionShift = 4;
constexpr unsigned kLinkedShift = 9;
constexpr unsigned kPatrolRowShift = 14;
constexpr unsigned kWanderRadiusShift = 16;
constexpr unsigned kWanderXShift = 22;
constexpr unsigned kWanderZShift = 27;
constexpr unsigned kGroupBits = 4;
constexpr unsigned kDecisionBits = 5;
constexpr unsigned kLinkedBits = 5;
constexpr unsigned kPatrolRowBits = 2;
constexpr unsigned kWanderRadiusBits = 6;
constexpr unsigned kWanderBits = 5;
constexpr unsigned kSavedFlagsShift = 1;
constexpr unsigned kSavedFlagsBits = 11;
constexpr unsigned kSpecialModeShift = 12;
constexpr unsigned kAllowFallbackShift = 13;
constexpr unsigned kPatrolRateShift = 14;

// MpdObjectSpawn.
constexpr std::size_t kObjectFlagAt = 4;
constexpr std::size_t kFlagMinAt = 6;
constexpr std::size_t kFlagMaxAt = 7;
constexpr std::size_t kObjectSlotAt = 8;
constexpr std::size_t kObjectReservedAt = 9;
constexpr std::size_t kObjectTileXAt = 0xA;
constexpr std::size_t kObjectTileZAt = 0xB;
constexpr std::size_t kObjectSurfaceAt = 0xC;
constexpr std::size_t kObjectFacingAt = 0xD;
constexpr std::size_t kModelAt = 0xE;
constexpr std::uint8_t kAnyObjectSlot = 0xFF;
constexpr unsigned kObjectFlagBits = 10;
constexpr unsigned kModelHighShift = 12;
constexpr std::uint32_t kModelLowMask = 0xF;
constexpr std::uint32_t kModelMidMask = 0xF00;
constexpr unsigned kMaterialShift = 5;
constexpr unsigned kMaterialBits = 3;
// The unread low five model bits; 3 in every corpus record.
constexpr std::uint32_t kModelFiller = 3;

constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kHalfMax = 0xFFFF;

std::string PlacementWhere(std::size_t index) {
  return std::format("placements record {}", index);
}

std::optional<RoomItemDrop> DropAt(ByteSpan record, std::size_t drop) {
  const std::uint32_t item = U16(record, kDropAt + drop * mpd::kHalfBytes);
  const std::uint32_t amount = U8(record, kDropCountAt + drop);
  if (item == 0 && amount == 0) return std::nullopt;
  return RoomItemDrop{.item = item, .amount = amount};
}

RoomEnemyAi AiAt(ByteSpan record) {
  const std::uint32_t settings = U32(record, kSettingsAt);
  const std::uint32_t ai = U32(record, kAiSettingsAt);
  return {.group = Field(settings, 0, kGroupBits),
          .decision = Field(settings, kDecisionShift, kDecisionBits),
          .linked_group = Field(settings, kLinkedShift, kLinkedBits),
          .patrol_row = Field(settings, kPatrolRowShift, kPatrolRowBits),
          .wander_radius =
              Field(settings, kWanderRadiusShift, kWanderRadiusBits),
          .wander_x = Field(settings, kWanderXShift, kWanderBits),
          .wander_z = Field(settings, kWanderZShift, kWanderBits),
          .saved_flags = Field(ai, kSavedFlagsShift, kSavedFlagsBits),
          .special_mode = Field(ai, kSpecialModeShift, 1) != 0,
          .allow_fallback = Field(ai, kAllowFallbackShift, 1) != 0,
          .patrol_rate = Field(ai, kPatrolRateShift, 1) != 0};
}

RoomDisposition DispositionOf(std::uint8_t code) {
  if (code == kNeutralCode) return RoomDisposition::kNeutral;
  if (code == kHostileCode) return RoomDisposition::kHostile;
  return RoomDisposition::kPeaceful;
}

std::uint8_t DispositionCode(RoomDisposition disposition) {
  switch (disposition) {
    case RoomDisposition::kNeutral:
      return kNeutralCode;
    case RoomDisposition::kHostile:
      return kHostileCode;
    case RoomDisposition::kPeaceful:
      break;
  }
  return kPeacefulCode;
}

std::expected<RoomEnemyPlacement, std::string> EnemyAt(ByteSpan record,
                                                       std::size_t index) {
  if (U8(record, kHiddenAt) != 0) {
    return std::unexpected(std::format(
        "{}: hidden is runtime state, not authored", PlacementWhere(index)));
  }
  const std::uint8_t flag_test = U8(record, kFlagTestAt);
  const std::uint8_t stat_test = U8(record, kStatTestAt);
  const std::uint8_t scene_test = U8(record, kSceneTestAt);
  const std::uint32_t stat_value = U16(record, kStatValueAt);
  const bool flag_stat = stat_test >= kFirstFlagStatTest &&
                         stat_test <= kLastStatTest;
  RoomEnemyPlacement enemy{
      .enemy = U8(record, kEnemyIdAt),
      .slot = U8(record, kEnemySlotAt),
      .flag_test = flag_test <= kLastFlagTest
                       ? static_cast<RoomFlagTest>(flag_test)
                       : RoomFlagTest::kNone,
      .flag_value = U16(record, kFlagValueAt),
      .stat_test = stat_test <= kLastStatTest
                       ? static_cast<RoomStatTest>(stat_test)
                       : RoomStatTest::kNone,
      .stat_value = flag_stat ? stat_value >> kStatFlagBits : stat_value,
      .stat_flag = flag_stat ? Field(stat_value, 0, kStatFlagBits) : 0,
      .scene_test = scene_test <= kLastSceneTest
                        ? static_cast<RoomSceneTest>(scene_test)
                        : RoomSceneTest::kNone,
      .tile_x = U8(record, kEnemyTileXAt),
      .tile_z = U8(record, kEnemyTileZAt),
      .surface = U8(record, kEnemySurfaceAt),
      .facing_quadrant = U8(record, kEnemyFacingAt),
      .ai = AiAt(record),
      .drop = DropAt(record, 0),
      .second_drop = DropAt(record, 1),
      .random_drop = DropAt(record, 2),
      .disposition = DispositionOf(U8(record, kDispositionAt)),
      .retain_after_defeat = U8(record, kRetainAt) != 0,
      .variant = U8(record, kVariantAt),
      .combat_pose = U8(record, kCombatPoseAt)};
  return enemy;
}

RoomObjectPlacement ObjectAt(ByteSpan record) {
  const std::uint32_t model = U16(record, kModelAt);
  const std::uint8_t slot = U8(record, kObjectSlotAt);
  return {.flag = Field(U16(record, kObjectFlagAt), 0, kObjectFlagBits),
          .flag_min = U8(record, kFlagMinAt),
          .flag_max = U8(record, kFlagMaxAt),
          .slot = slot == kAnyObjectSlot ? std::nullopt
                                         : std::optional<std::uint32_t>(slot),
          .tile_x = U8(record, kObjectTileXAt),
          .tile_z = U8(record, kObjectTileZAt),
          .surface = U8(record, kObjectSurfaceAt),
          .facing_quadrant = U8(record, kObjectFacingAt),
          .model = (model >> kModelHighShift) | (model & kModelMidMask),
          .material = Field(model, kMaterialShift, kMaterialBits)};
}

struct ByteField {
  std::string_view name;
  std::int64_t value;
  std::int64_t max;
  std::size_t at;
  std::size_t bytes;
};

std::expected<void, std::string> PutFields(std::span<const ByteField> fields,
                                           const std::string& where,
                                           std::span<std::byte> record) {
  for (const ByteField& field : fields) {
    if (auto fits = CheckFits(where, field.name, field.value, 0, field.max);
        !fits) {
      return fits;
    }
    if (field.bytes == 1) {
      PutU8(record, field.at, static_cast<std::uint8_t>(field.value));
    } else {
      PutU16(record, field.at, static_cast<std::uint16_t>(field.value));
    }
  }
  return {};
}

std::expected<std::uint32_t, std::string> SettingsWord(
    const RoomEnemyAi& ai, const std::string& where) {
  const struct {
    std::string_view name;
    std::uint32_t value;
    unsigned shift;
    unsigned bits;
  } fields[] = {
      {"ai group", ai.group, 0, kGroupBits},
      {"decision", ai.decision, kDecisionShift, kDecisionBits},
      {"linked group", ai.linked_group, kLinkedShift, kLinkedBits},
      {"patrol row", ai.patrol_row, kPatrolRowShift, kPatrolRowBits},
      {"wander radius", ai.wander_radius, kWanderRadiusShift,
       kWanderRadiusBits},
      {"wander x", ai.wander_x, kWanderXShift, kWanderBits},
      {"wander z", ai.wander_z, kWanderZShift, kWanderBits},
  };
  std::uint32_t word = 0;
  for (const auto& field : fields) {
    if (auto fits = CheckFits(where, field.name, field.value, 0,
                              (1LL << field.bits) - 1);
        !fits) {
      return std::unexpected(fits.error());
    }
    word |= field.value << field.shift;
  }
  return word;
}

std::expected<void, std::string> PutEnemy(const RoomEnemyPlacement& enemy,
                                          std::size_t index,
                                          std::span<std::byte> record) {
  const std::string where = PlacementWhere(index);
  const bool flag_stat = enemy.stat_test >= RoomStatTest::kFlagEqual;
  const std::int64_t stat_value =
      flag_stat ? (static_cast<std::int64_t>(enemy.stat_value)
                   << kStatFlagBits) |
                      enemy.stat_flag
                : enemy.stat_value;
  if (flag_stat) {
    if (auto fits = CheckFits(where, "stat flag", enemy.stat_flag, 0,
                              (1 << kStatFlagBits) - 1);
        !fits) {
      return fits;
    }
  }
  const std::uint32_t drops[kDrops][2] = {
      {enemy.drop ? enemy.drop->item : 0, enemy.drop ? enemy.drop->amount : 0},
      {enemy.second_drop ? enemy.second_drop->item : 0,
       enemy.second_drop ? enemy.second_drop->amount : 0},
      {enemy.random_drop ? enemy.random_drop->item : 0,
       enemy.random_drop ? enemy.random_drop->amount : 0}};
  const ByteField fields[] = {
      {"index", static_cast<std::int64_t>(index), kByteMax, kIndexAt, 1},
      {"enemy", enemy.enemy, kByteMax, kEnemyIdAt, 1},
      {"slot", enemy.slot, kByteMax, kEnemySlotAt, 1},
      {"flag test", static_cast<std::int64_t>(enemy.flag_test), kByteMax,
       kFlagTestAt, 1},
      {"stat test", static_cast<std::int64_t>(enemy.stat_test), kByteMax,
       kStatTestAt, 1},
      {"flag value", enemy.flag_value, kHalfMax, kFlagValueAt, 2},
      {"stat value", stat_value, kHalfMax, kStatValueAt, 2},
      {"tile x", enemy.tile_x, kByteMax, kEnemyTileXAt, 1},
      {"surface", enemy.surface, kByteMax, kEnemySurfaceAt, 1},
      {"tile z", enemy.tile_z, kByteMax, kEnemyTileZAt, 1},
      {"facing quadrant", enemy.facing_quadrant, kByteMax, kEnemyFacingAt, 1},
      {"drop item", drops[0][0], kHalfMax, kDropAt, 2},
      {"second drop item", drops[1][0], kHalfMax, kDropAt + 2, 2},
      {"random drop item", drops[2][0], kHalfMax, kDropAt + 4, 2},
      {"drop count", drops[0][1], kByteMax, kDropCountAt, 1},
      {"second drop count", drops[1][1], kByteMax, kDropCountAt + 1, 1},
      {"random drop rate", drops[2][1], kByteMax, kDropCountAt + 2, 1},
      {"disposition", DispositionCode(enemy.disposition), kByteMax,
       kDispositionAt, 1},
      {"retain after defeat", enemy.retain_after_defeat ? 1 : 0, kByteMax,
       kRetainAt, 1},
      {"variant", enemy.variant, kByteMax, kVariantAt, 1},
      {"combat pose", enemy.combat_pose, kByteMax, kCombatPoseAt, 1},
      {"scene test", static_cast<std::int64_t>(enemy.scene_test), kByteMax,
       kSceneTestAt, 1},
  };
  if (auto put = PutFields(fields, where, record); !put) return put;
  auto settings = SettingsWord(enemy.ai, where);
  if (!settings) return std::unexpected(settings.error());
  PutU32(record, kSettingsAt, *settings);
  if (auto fits = CheckFits(where, "saved flags", enemy.ai.saved_flags, 0,
                            (1 << kSavedFlagsBits) - 1);
      !fits) {
    return fits;
  }
  PutU32(record, kAiSettingsAt,
         (enemy.ai.saved_flags << kSavedFlagsShift) |
             (static_cast<std::uint32_t>(enemy.ai.special_mode)
              << kSpecialModeShift) |
             (static_cast<std::uint32_t>(enemy.ai.allow_fallback)
              << kAllowFallbackShift) |
             (static_cast<std::uint32_t>(enemy.ai.patrol_rate)
              << kPatrolRateShift));
  return {};
}

std::expected<void, std::string> PutObject(const RoomObjectPlacement& object,
                                           std::size_t index,
                                           std::span<std::byte> record) {
  const std::string where = PlacementWhere(index);
  if ((object.model & ~(kModelLowMask | kModelMidMask)) != 0) {
    return std::unexpected(std::format(
        "{}: model {:#x} does not fit the MPD field (bits 0-3 and 8-11)",
        where, object.model));
  }
  const ByteField fields[] = {
      {"kind", kObjectKind, kByteMax, 0, 1},
      {"index", static_cast<std::int64_t>(index), kByteMax, kIndexAt, 1},
      {"flag", object.flag, (1 << kObjectFlagBits) - 1, kObjectFlagAt, 2},
      {"flag min", object.flag_min, kByteMax, kFlagMinAt, 1},
      {"flag max", object.flag_max, kByteMax, kFlagMaxAt, 1},
      {"slot", object.slot.value_or(kAnyObjectSlot), kByteMax, kObjectSlotAt,
       1},
      {"reserved", kAnyObjectSlot, kByteMax, kObjectReservedAt, 1},
      {"tile x", object.tile_x, kByteMax, kObjectTileXAt, 1},
      {"tile z", object.tile_z, kByteMax, kObjectTileZAt, 1},
      {"surface", object.surface, kByteMax, kObjectSurfaceAt, 1},
      {"facing quadrant", object.facing_quadrant, kByteMax, kObjectFacingAt,
       1},
  };
  if (auto put = PutFields(fields, where, record); !put) return put;
  if (auto fits = CheckFits(where, "material", object.material, 0,
                            (1 << kMaterialBits) - 1);
      !fits) {
    return fits;
  }
  PutU16(record, kModelAt,
         static_cast<std::uint16_t>(
             ((object.model & kModelLowMask) << kModelHighShift) |
             (object.model & kModelMidMask) |
             (object.material << kMaterialShift) | kModelFiller));
  return {};
}

}  // namespace

std::expected<std::vector<RoomPlacement>, std::string> DecodePlacements(
    ByteSpan section) {
  if (section.size() % kPlacementBytes != 0) {
    return std::unexpected(std::format(
        "placements: {} bytes are not whole 0x28-byte records",
        section.size()));
  }
  std::vector<RoomPlacement> placements;
  for (std::size_t at = 0; at < section.size(); at += kPlacementBytes) {
    const ByteSpan record = section.subspan(at, kPlacementBytes);
    const std::size_t index = placements.size();
    const std::uint8_t kind = U8(record, 0);
    if (kind == kEnemyKind) {
      auto enemy = EnemyAt(record, index);
      if (!enemy) return std::unexpected(enemy.error());
      placements.emplace_back(*enemy);
    } else if (kind == kObjectKind) {
      placements.emplace_back(ObjectAt(record));
    } else {
      return std::unexpected(std::format("{}: kind {} is unknown",
                                         PlacementWhere(index), kind));
    }
  }
  return placements;
}

std::expected<Bytes, std::string> EncodePlacements(
    std::span<const RoomPlacement> placements) {
  Bytes section(placements.size() * kPlacementBytes);
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const auto record =
        std::span(section).subspan(index * kPlacementBytes, kPlacementBytes);
    const RoomPlacement& placement = placements[index];
    const auto put =
        std::holds_alternative<RoomEnemyPlacement>(placement)
            ? PutEnemy(std::get<RoomEnemyPlacement>(placement), index, record)
            : PutObject(std::get<RoomObjectPlacement>(placement), index,
                        record);
    if (!put) return std::unexpected(put.error());
  }
  return section;
}

}  // namespace VS::Content::room_gameplay
