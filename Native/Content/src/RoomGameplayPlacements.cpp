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
#include <variant>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// Enemy and object placements (Field/Mpd.hpp MpdEnemySpawn and
// MpdObjectSpawn; the runtime reads the records in Field/RoomLoading.cpp).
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
// The game reads bit 0 of the enemy's surface and variant bytes; the import
// keeps the others.
constexpr std::uint32_t kEnemyReadBit = 1;
constexpr std::size_t kSettingsFields = 7;
constexpr std::size_t kEnemyFields = 21;
constexpr std::size_t kObjectFields = 10;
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
// The AI settings word (RoomEnemyAiSettingsWord).
constexpr std::uint32_t kOverrideFlag = 1;
constexpr unsigned kOverrideShift = 1;
constexpr unsigned kOverrideBits = 11;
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
// The model halfword: the gimmick kind in bits 12-15, the durability in 8-11
// and the material in 5-7.
constexpr unsigned kGimmickShift = 12;
constexpr unsigned kDurabilityShift = 8;
constexpr unsigned kNibbleBits = 4;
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

// The form holds what the runtime reads: the import keeps a linked group past
// kRoomNoLinkedGroup, a roaming wander's centre and the override bits without
// their flag.
RoomEnemyAi AiAt(ByteSpan record) {
  const std::uint32_t settings = U32(record, kSettingsAt);
  const std::uint32_t ai = U32(record, kAiSettingsAt);
  const std::uint32_t radius =
      Field(settings, kWanderRadiusShift, kWanderRadiusBits);
  const bool roams = radius == kRoomWanderRoams;
  return {.group = Field(settings, 0, kGroupBits),
          .decision = Field(settings, kDecisionShift, kDecisionBits),
          .linked_group = std::min(Field(settings, kLinkedShift, kLinkedBits),
                                   kRoomNoLinkedGroup),
          .patrol_row = Field(settings, kPatrolRowShift, kPatrolRowBits),
          .wander_radius = radius,
          .wander_x = roams ? 0 : Field(settings, kWanderXShift, kWanderBits),
          .wander_z = roams ? 0 : Field(settings, kWanderZShift, kWanderBits),
          .settings_override =
              (ai & kOverrideFlag) != 0
                  ? std::optional(Field(ai, kOverrideShift, kOverrideBits))
                  : std::nullopt,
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

// A templated enemy reads bit 0 of its surface byte; an untemplated one places
// on all of it (RoomEnemyPlacement::surface).
std::uint32_t EnemySurface(std::uint8_t enemy, std::uint8_t surface) {
  return enemy == kRoomUntemplatedEnemy ? surface : surface & kEnemyReadBit;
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
  const bool flag_stat =
      stat_test >= kFirstFlagStatTest && stat_test <= kLastStatTest;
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
      .surface =
          EnemySurface(U8(record, kEnemyIdAt), U8(record, kEnemySurfaceAt)),
      .facing_quadrant = U8(record, kEnemyFacingAt),
      .ai = AiAt(record),
      .drop = DropAt(record, 0),
      .second_drop = DropAt(record, 1),
      .random_drop = DropAt(record, 2),
      .disposition = DispositionOf(U8(record, kDispositionAt)),
      .retain_after_defeat = U8(record, kRetainAt) != 0,
      .variant = U8(record, kVariantAt) & kEnemyReadBit,
      .combat_pose = U8(record, kCombatPoseAt),
      .enemy_id = {}};
  return enemy;
}

// The game builds no model for a kind past kFixed, and a breakable gimmick
// with no durability would break after 255 landings; the form refuses both.
// Durability bits on any other kind are unread and stay in the import.
std::expected<RoomObjectPlacement, std::string> ObjectAt(ByteSpan record,
                                                         std::size_t index) {
  const std::uint32_t model = U16(record, kModelAt);
  const std::uint32_t kind = model >> kGimmickShift;
  const std::uint32_t durability = Field(model, kDurabilityShift, kNibbleBits);
  if (kind >= kRoomGimmickKinds) {
    return std::unexpected(std::format("{}: gimmick kind {} has no model",
                                       PlacementWhere(index), kind));
  }
  const auto gimmick = static_cast<RoomGimmickKind>(kind);
  const bool breakable = gimmick == RoomGimmickKind::kBreakable;
  if (breakable && durability == 0) {
    return std::unexpected(std::format(
        "{}: a breakable gimmick has no durability", PlacementWhere(index)));
  }
  const std::uint8_t slot = U8(record, kObjectSlotAt);
  return RoomObjectPlacement{
      .flag = Field(U16(record, kObjectFlagAt), 0, kObjectFlagBits),
      .flag_min = U8(record, kFlagMinAt),
      .flag_max = U8(record, kFlagMaxAt),
      .slot = slot == kAnyObjectSlot ? std::nullopt
                                     : std::optional<std::uint32_t>(slot),
      .tile_x = U8(record, kObjectTileXAt),
      .tile_z = U8(record, kObjectTileZAt),
      .surface = U8(record, kObjectSurfaceAt) & kRoomObjectSurfaceBits,
      .facing_quadrant = U8(record, kObjectFacingAt),
      .gimmick = gimmick,
      .durability = breakable ? durability : 0,
      .material = Field(model, kMaterialShift, kMaterialBits)};
}

struct ByteField {
  std::string_view name;
  std::int64_t value;
  std::int64_t max;
  std::size_t at;
  std::size_t bytes;
};

std::expected<void, std::string> CheckFields(std::span<const ByteField> fields,
                                             const std::string& where) {
  for (const ByteField& field : fields) {
    if (auto fits = CheckFits(where, field.name, field.value, 0, field.max);
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutFields(std::span<const ByteField> fields, std::span<std::byte> record) {
  for (const ByteField& field : fields) {
    if (field.bytes == 1) {
      PutU8(record, field.at, static_cast<std::uint8_t>(field.value));
    } else {
      PutU16(record, field.at, static_cast<std::uint16_t>(field.value));
    }
  }
}

struct BitField {
  std::string_view name;
  std::uint32_t value;
  unsigned shift;
  unsigned bits;
};

std::array<BitField, kSettingsFields> SettingsFields(const RoomEnemyAi& ai) {
  return {{
      {"ai group", ai.group, 0, kGroupBits},
      {"decision", ai.decision, kDecisionShift, kDecisionBits},
      {"linked group", ai.linked_group, kLinkedShift, kLinkedBits},
      {"patrol row", ai.patrol_row, kPatrolRowShift, kPatrolRowBits},
      {"wander radius", ai.wander_radius, kWanderRadiusShift,
       kWanderRadiusBits},
      {"wander x", ai.wander_x, kWanderXShift, kWanderBits},
      {"wander z", ai.wander_z, kWanderZShift, kWanderBits},
  }};
}

std::uint32_t SettingsWord(const RoomEnemyAi& ai) {
  std::uint32_t word = 0;
  for (const BitField& field : SettingsFields(ai)) {
    word |= field.value << field.shift;
  }
  return word;
}

std::uint32_t AiSettingsWord(const RoomEnemyAi& ai) {
  const std::uint32_t override_bits =
      ai.settings_override
          ? kOverrideFlag | (*ai.settings_override << kOverrideShift)
          : 0;
  return override_bits |
         (static_cast<std::uint32_t>(ai.special_mode) << kSpecialModeShift) |
         (static_cast<std::uint32_t>(ai.allow_fallback)
          << kAllowFallbackShift) |
         (static_cast<std::uint32_t>(ai.patrol_rate) << kPatrolRateShift);
}

bool FlagStat(const RoomEnemyPlacement& enemy) {
  return enemy.stat_test >= RoomStatTest::kFlagEqual;
}

std::int64_t StatValue(const RoomEnemyPlacement& enemy) {
  return FlagStat(enemy)
             ? (static_cast<std::int64_t>(enemy.stat_value) << kStatFlagBits) |
                   enemy.stat_flag
             : enemy.stat_value;
}

std::int64_t DropItem(const std::optional<RoomItemDrop>& drop) {
  return drop ? drop->item : 0;
}

std::int64_t DropAmount(const std::optional<RoomItemDrop>& drop) {
  return drop ? drop->amount : 0;
}

// The enemy record's fields past its kind and index bytes.
std::array<ByteField, kEnemyFields> EnemyFields(
    const RoomEnemyPlacement& enemy) {
  return {{
      {"enemy", enemy.enemy, kByteMax, kEnemyIdAt, 1},
      {"slot", enemy.slot, kByteMax, kEnemySlotAt, 1},
      {"flag test", static_cast<std::int64_t>(enemy.flag_test), kByteMax,
       kFlagTestAt, 1},
      {"stat test", static_cast<std::int64_t>(enemy.stat_test), kByteMax,
       kStatTestAt, 1},
      {"flag value", enemy.flag_value, kHalfMax, kFlagValueAt, 2},
      {"stat value", StatValue(enemy), kHalfMax, kStatValueAt, 2},
      {"tile x", enemy.tile_x, kByteMax, kEnemyTileXAt, 1},
      {"surface", enemy.surface, kByteMax, kEnemySurfaceAt, 1},
      {"tile z", enemy.tile_z, kByteMax, kEnemyTileZAt, 1},
      {"facing quadrant", enemy.facing_quadrant, kByteMax, kEnemyFacingAt, 1},
      {"drop item", DropItem(enemy.drop), kHalfMax, kDropAt, 2},
      {"second drop item", DropItem(enemy.second_drop), kHalfMax,
       kDropAt + mpd::kHalfBytes, 2},
      {"random drop item", DropItem(enemy.random_drop), kHalfMax,
       kDropAt + (2 * mpd::kHalfBytes), 2},
      {"drop count", DropAmount(enemy.drop), kByteMax, kDropCountAt, 1},
      {"second drop count", DropAmount(enemy.second_drop), kByteMax,
       kDropCountAt + 1, 1},
      {"random drop rate", DropAmount(enemy.random_drop), kByteMax,
       kDropCountAt + 2, 1},
      {"disposition", DispositionCode(enemy.disposition), kByteMax,
       kDispositionAt, 1},
      {"retain after defeat", enemy.retain_after_defeat ? 1 : 0, kByteMax,
       kRetainAt, 1},
      {"variant", enemy.variant, kByteMax, kVariantAt, 1},
      {"combat pose", enemy.combat_pose, kByteMax, kCombatPoseAt, 1},
      {"scene test", static_cast<std::int64_t>(enemy.scene_test), kByteMax,
       kSceneTestAt, 1},
  }};
}

std::expected<void, std::string> CheckEnemy(const RoomEnemyPlacement& enemy,
                                            const std::string& where) {
  for (const auto* drop :
       {&enemy.drop, &enemy.second_drop, &enemy.random_drop}) {
    if (*drop && !(*drop)->definition.empty() &&
        ((*drop)->item != 0 || !IsContentId((*drop)->definition))) {
      return std::unexpected(std::format("{}: invalid or ambiguous drop '{}'",
                                         where, (*drop)->definition));
    }
  }
  for (const auto& drop : enemy.additional_drops) {
    if (drop.definition.empty()
            ? drop.item == 0 || drop.item > kHalfMax
            : drop.item != 0 || !IsContentId(drop.definition)) {
      return std::unexpected(
          std::format("{}: invalid additional drop '{}' (import {})", where,
                      drop.definition, drop.item));
    }
    if (auto fits =
            CheckFits(where, "additional drop count", drop.amount, 1, kByteMax);
        !fits) {
      return fits;
    }
  }
  if (FlagStat(enemy)) {
    if (auto fits = CheckFits(where, "stat flag", enemy.stat_flag, 0,
                              (1 << kStatFlagBits) - 1);
        !fits) {
      return fits;
    }
  }
  for (const ByteField& field : EnemyFields(enemy)) {
    // An authored enemy has no template byte; EncodePlacements refuses it.
    if (field.at == kEnemyIdAt && enemy.enemy == kRoomNoTemplateSlot) continue;
    if (auto fits = CheckFits(where, field.name, field.value, 0, field.max);
        !fits) {
      return fits;
    }
  }
  for (const BitField& field : SettingsFields(enemy.ai)) {
    if (auto fits = CheckFits(where, field.name, field.value, 0,
                              (1LL << field.bits) - 1);
        !fits) {
      return fits;
    }
  }
  if (!enemy.ai.settings_override) return {};
  return CheckFits(where, "template override", *enemy.ai.settings_override, 0,
                   kRoomSettingsOverrideMask);
}

void PutEnemy(const RoomEnemyPlacement& enemy, std::span<std::byte> record) {
  PutFields(EnemyFields(enemy), record);
  PutU32(record, kSettingsAt, SettingsWord(enemy.ai));
  PutU32(record, kAiSettingsAt, AiSettingsWord(enemy.ai));
}

// The object record's fields past its index byte.
std::array<ByteField, kObjectFields> ObjectFields(
    const RoomObjectPlacement& object) {
  return {{
      {"kind", kObjectKind, kByteMax, 0, 1},
      {"flag", object.flag, (1 << kObjectFlagBits) - 1, kObjectFlagAt, 2},
      {"flag min", object.flag_min, kByteMax, kFlagMinAt, 1},
      {"flag max", object.flag_max, kByteMax, kFlagMaxAt, 1},
      {"slot", object.slot.value_or(kAnyObjectSlot), kByteMax, kObjectSlotAt,
       1},
      {"reserved", kAnyObjectSlot, kByteMax, kObjectReservedAt, 1},
      {"tile x", object.tile_x, kByteMax, kObjectTileXAt, 1},
      {"tile z", object.tile_z, kByteMax, kObjectTileZAt, 1},
      {"surface", object.surface, kByteMax, kObjectSurfaceAt, 1},
      {"facing quadrant", object.facing_quadrant, kByteMax, kObjectFacingAt, 1},
  }};
}

std::expected<void, std::string> CheckObject(const RoomObjectPlacement& object,
                                             const std::string& where) {
  const auto kind = static_cast<std::uint32_t>(object.gimmick);
  if (kind >= kRoomGimmickKinds) {
    return std::unexpected(
        std::format("{}: gimmick kind {} is not 0 to 7", where, kind));
  }
  if (object.gimmick == RoomGimmickKind::kBreakable) {
    if (auto fits = CheckFits(where, "durability", object.durability, 1,
                              kRoomGimmickDurabilityMax);
        !fits) {
      return fits;
    }
  } else if (object.durability != 0) {
    return std::unexpected(
        std::format("{}: only a breakable gimmick has durability", where));
  }
  if (auto fits = CheckFields(ObjectFields(object), where); !fits) {
    return fits;
  }
  return CheckFits(where, "material", object.material, 0,
                   (1 << kMaterialBits) - 1);
}

void PutObject(const RoomObjectPlacement& object, std::span<std::byte> record) {
  PutFields(ObjectFields(object), record);
  PutU16(record, kModelAt,
         static_cast<std::uint16_t>(
             (static_cast<std::uint32_t>(object.gimmick) << kGimmickShift) |
             (object.durability << kDurabilityShift) |
             (object.material << kMaterialShift) | kModelFiller));
}

std::expected<void, std::string> CheckPlacement(const RoomPlacement& placement,
                                                std::size_t index) {
  const std::string where = PlacementWhere(index);
  return std::holds_alternative<RoomEnemyPlacement>(placement)
             ? CheckEnemy(std::get<RoomEnemyPlacement>(placement), where)
             : CheckObject(std::get<RoomObjectPlacement>(placement), where);
}

}  // namespace

std::expected<void, std::string> CheckPlacementDomains(
    std::span<const RoomPlacement> placements) {
  for (std::size_t index = 0; index < placements.size(); ++index) {
    if (auto fits = CheckPlacement(placements[index], index); !fits) {
      return fits;
    }
  }
  return {};
}

std::expected<std::vector<RoomPlacement>, std::string> DecodePlacements(
    ByteSpan section) {
  if (section.size() % kPlacementBytes != 0) {
    return std::unexpected(
        std::format("placements: {} bytes are not whole 0x28-byte records",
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
      auto object = ObjectAt(record, index);
      if (!object) return std::unexpected(object.error());
      placements.emplace_back(*object);
    } else {
      return std::unexpected(
          std::format("{}: kind {} is unknown", PlacementWhere(index), kind));
    }
  }
  return placements;
}

std::expected<Bytes, std::string> EncodePlacements(
    std::span<const RoomPlacement> placements) {
  Bytes section(placements.size() * kPlacementBytes);
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const std::string where = PlacementWhere(index);
    if (auto fits = CheckFits(where, "index", static_cast<std::int64_t>(index),
                              0, kByteMax);
        !fits) {
      return std::unexpected(fits.error());
    }
    const RoomPlacement& placement = placements[index];
    if (const auto* enemy = std::get_if<RoomEnemyPlacement>(&placement)) {
      if (enemy->enemy == kRoomNoTemplateSlot) {
        return std::unexpected(
            std::format("{}: {} has no zone template slot; the MPD form names "
                        "an enemy only "
                        "by its zone's template",
                        where, enemy->enemy_id));
      }
      if (!enemy->additional_drops.empty()) {
        return std::unexpected(std::format(
            "{}: additional drops do not fit the two MPD guaranteed slots",
            where));
      }
      for (const auto* drop :
           {&enemy->drop, &enemy->second_drop, &enemy->random_drop}) {
        if (*drop && !(*drop)->definition.empty()) {
          return std::unexpected(
              std::format("{}: drop '{}' has no MPD item number", where,
                          (*drop)->definition));
        }
      }
    }
    if (auto fits = CheckPlacement(placement, index); !fits) {
      return std::unexpected(fits.error());
    }
    const auto record =
        std::span(section).subspan(index * kPlacementBytes, kPlacementBytes);
    PutU8(record, kIndexAt, static_cast<std::uint8_t>(index));
    if (std::holds_alternative<RoomEnemyPlacement>(placement)) {
      PutEnemy(std::get<RoomEnemyPlacement>(placement), record);
    } else {
      PutObject(std::get<RoomObjectPlacement>(placement), record);
    }
  }
  return section;
}

}  // namespace VS::Content::room_gameplay

namespace VS::Content {

std::uint32_t RoomEnemyAiSettingsWord(const RoomEnemyAi& ai) {
  return room_gameplay::AiSettingsWord(ai);
}

std::uint32_t RoomObjectActorId(const RoomObjectPlacement& object) {
  return static_cast<std::uint32_t>(object.gimmick) |
         (object.durability << room_gameplay::kDurabilityShift);
}

}  // namespace VS::Content
