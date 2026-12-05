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

#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"

// Room chest loot (Items/ItemRecords.hpp BattleLoot and the inventory
// records it embeds; Items/Loot.cpp LoadRoomChestLoot).
namespace VS::Content::room_gameplay {
namespace {

using mpd::kByteBits;
using mpd::PutU16;
using mpd::PutU8;
using mpd::U16;
using mpd::U8;

constexpr std::size_t kLootBytes = 0x220;
constexpr std::size_t kHeaderBytes = 4;
constexpr std::size_t kBladeBytes = 0x2C;
constexpr std::size_t kGripBytes = 0x10;
constexpr std::size_t kGemBytes = 0x1C;
constexpr std::size_t kArmorBytes = 0x28;
constexpr std::size_t kWeaponGems = 3;
constexpr std::size_t kNameBytes = 24;
constexpr std::size_t kArmorSlots = 2;
constexpr std::size_t kItemSlots = 3;
constexpr std::size_t kItemSlotBytes = 4;

constexpr std::size_t kWeaponAt = 0x000;
constexpr std::size_t kWeaponGripAt = kHeaderBytes + kBladeBytes;
constexpr std::size_t kWeaponGemsAt = kWeaponGripAt + kGripBytes;
constexpr std::size_t kWeaponNameAt = kWeaponGemsAt + kWeaponGems * kGemBytes;
constexpr std::size_t kWeaponBytes = kWeaponNameAt + kNameBytes;
constexpr std::size_t kBladeAt = 0x0AC;
constexpr std::size_t kGripAt = 0x0DC;
constexpr std::size_t kShieldAt = 0x0F0;
constexpr std::size_t kShieldGemsAt = kHeaderBytes + kArmorBytes;
constexpr std::size_t kShieldBytes = kShieldGemsAt + kWeaponGems * kGemBytes;
constexpr std::size_t kArmorAt = 0x170;
constexpr std::size_t kAccessoryAt = 0x1C8;
constexpr std::size_t kGemAt = 0x1F4;
constexpr std::size_t kItemsAt = 0x214;
constexpr std::size_t kItemFlagsAt = 2;
constexpr std::size_t kItemCountAt = 3;
constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kHalfMax = 0xFFFF;

static_assert(kWeaponBytes == kBladeAt);
static_assert(kShieldAt + kShieldBytes == kArmorAt);
static_assert(kItemsAt + kItemSlots * kItemSlotBytes == kLootBytes);

template <typename Record, std::int32_t Record::* kMember>
std::span<std::int32_t> One(Record& record) {
  return {&(record.*kMember), 1};
}

template <typename Record, auto kMember>
std::span<std::int32_t> Many(Record& record) {
  return record.*kMember;
}

using Role = LootFieldRole;
using Blade = RoomLootBlade;
using Grip = RoomLootGrip;
using Gem = RoomLootGem;
using Armor = RoomLootArmor;

// clang-format off
constexpr std::array<LootField<Blade>, 25> kBladeFields{{
    {"item", 0, 1, false, 0, 8, Role::kItem, One<Blade, &Blade::item>},
    {"sub_id", 1, 1, false, 0, 8, Role::kNumber, One<Blade, &Blade::sub_id>},
    {"weapon_model", 2, 1, false, 0, 8, Role::kNumber,
     One<Blade, &Blade::weapon_model>},
    {"category", 3, 1, false, 0, 8, Role::kNumber,
     One<Blade, &Blade::category>},
    {"max_dp", 4, 2, false, 0, 16, Role::kNumber, One<Blade, &Blade::max_dp>},
    {"max_pp", 6, 2, false, 0, 16, Role::kNumber, One<Blade, &Blade::max_pp>},
    {"dp", 8, 2, false, 0, 16, Role::kNumber, One<Blade, &Blade::dp>},
    {"pp", 10, 2, false, 0, 16, Role::kNumber, One<Blade, &Blade::pp>},
    {"strength", 12, 1, true, 0, 8, Role::kNumber,
     One<Blade, &Blade::strength>},
    {"intelligence", 13, 1, true, 0, 8, Role::kNumber,
     One<Blade, &Blade::intelligence>},
    {"agility", 14, 1, true, 0, 8, Role::kNumber, One<Blade, &Blade::agility>},
    {"cost", 15, 1, false, 0, 8, Role::kNumber, One<Blade, &Blade::cost>},
    {"damage_type", 16, 1, false, 0, 2, Role::kNumber,
     One<Blade, &Blade::damage_type>},
    {"cost_type", 16, 1, false, 2, 3, Role::kNumber,
     One<Blade, &Blade::cost_type>},
    {"recovery_delay", 18, 2, false, 0, 16, Role::kNumber,
     One<Blade, &Blade::recovery_delay>},
    {"range", 20, 1, false, 0, 8, Role::kNumber, One<Blade, &Blade::range>},
    {"range_y", 21, 1, false, 0, 8, Role::kNumber,
     One<Blade, &Blade::range_y>},
    {"range_z", 22, 1, false, 0, 8, Role::kNumber,
     One<Blade, &Blade::range_z>},
    {"attack_shape", 23, 1, false, 0, 3, Role::kNumber,
     One<Blade, &Blade::attack_shape>},
    {"attack_angle", 23, 1, false, 3, 5, Role::kNumber,
     One<Blade, &Blade::attack_angle>},
    {"classes", 24, 1, true, 0, 8, Role::kNumber,
     Many<Blade, &Blade::classes>},
    {"affinities", 32, 1, true, 0, 8, Role::kNumber,
     Many<Blade, &Blade::affinities>},
    {"material", 40, 2, false, 0, 16, Role::kMaterial,
     One<Blade, &Blade::material>},
    {"assembled_weapon", 42, 1, false, 0, 8, Role::kNumber,
     One<Blade, &Blade::assembled_weapon>},
    {"index", 43, 1, false, 0, 8, Role::kNumber, One<Blade, &Blade::index>},
}};

constexpr std::array<LootField<Grip>, 10> kGripFields{{
    {"item", 0, 2, false, 0, 16, Role::kItem, One<Grip, &Grip::item>},
    {"sub_id", 2, 1, false, 0, 8, Role::kNumber, One<Grip, &Grip::sub_id>},
    {"category", 3, 1, false, 0, 8, Role::kNumber,
     One<Grip, &Grip::category>},
    {"gem_slots", 4, 1, false, 0, 8, Role::kNumber,
     One<Grip, &Grip::gem_slots>},
    {"strength", 5, 1, true, 0, 8, Role::kNumber, One<Grip, &Grip::strength>},
    {"intelligence", 6, 1, true, 0, 8, Role::kNumber,
     One<Grip, &Grip::intelligence>},
    {"agility", 7, 1, true, 0, 8, Role::kNumber, One<Grip, &Grip::agility>},
    {"types", 8, 1, true, 0, 8, Role::kNumber, Many<Grip, &Grip::types>},
    {"assembled_weapon", 12, 2, false, 0, 16, Role::kNumber,
     One<Grip, &Grip::assembled_weapon>},
    {"index", 14, 2, false, 0, 16, Role::kNumber, One<Grip, &Grip::index>},
}};

constexpr std::array<LootField<Gem>, 10> kGemFields{{
    {"item", 0, 2, false, 0, 16, Role::kItem, One<Gem, &Gem::item>},
    {"sub_id", 2, 1, false, 0, 8, Role::kNumber, One<Gem, &Gem::sub_id>},
    {"gem_effects", 4, 1, false, 0, 8, Role::kNumber,
     One<Gem, &Gem::gem_effects>},
    {"strength", 5, 1, true, 0, 8, Role::kNumber, One<Gem, &Gem::strength>},
    {"intelligence", 6, 1, true, 0, 8, Role::kNumber,
     One<Gem, &Gem::intelligence>},
    {"agility", 7, 1, true, 0, 8, Role::kNumber, One<Gem, &Gem::agility>},
    {"classes", 8, 1, true, 0, 8, Role::kNumber, Many<Gem, &Gem::classes>},
    {"affinities", 16, 1, true, 0, 8, Role::kNumber,
     Many<Gem, &Gem::affinities>},
    {"set_item", 24, 2, false, 0, 16, Role::kNumber,
     One<Gem, &Gem::set_item>},
    {"index", 26, 2, true, 0, 16, Role::kNumber, One<Gem, &Gem::index>},
}};

constexpr std::array<LootField<Armor>, 18> kArmorFields{{
    {"item", 0, 1, false, 0, 8, Role::kItem, One<Armor, &Armor::item>},
    {"sub_id", 1, 1, false, 0, 8, Role::kNumber, One<Armor, &Armor::sub_id>},
    {"weapon_model", 2, 1, false, 0, 8, Role::kNumber,
     One<Armor, &Armor::weapon_model>},
    {"category", 3, 1, false, 0, 8, Role::kNumber,
     One<Armor, &Armor::category>},
    {"max_dp", 4, 2, false, 0, 16, Role::kNumber, One<Armor, &Armor::max_dp>},
    {"max_pp", 6, 2, false, 0, 16, Role::kNumber, One<Armor, &Armor::max_pp>},
    {"dp", 8, 2, false, 0, 16, Role::kNumber, One<Armor, &Armor::dp>},
    {"pp", 10, 2, false, 0, 16, Role::kNumber, One<Armor, &Armor::pp>},
    {"gem_slots", 12, 1, false, 0, 8, Role::kNumber,
     One<Armor, &Armor::gem_slots>},
    {"strength", 13, 1, true, 0, 8, Role::kNumber,
     One<Armor, &Armor::strength>},
    {"intelligence", 14, 1, true, 0, 8, Role::kNumber,
     One<Armor, &Armor::intelligence>},
    {"agility", 15, 1, true, 0, 8, Role::kNumber,
     One<Armor, &Armor::agility>},
    {"types", 16, 1, true, 0, 8, Role::kNumber,
     Many<Armor, &Armor::types>},
    {"classes", 20, 1, true, 0, 8, Role::kNumber,
     Many<Armor, &Armor::classes>},
    {"affinities", 28, 1, true, 0, 8, Role::kNumber,
     Many<Armor, &Armor::affinities>},
    {"material", 36, 2, false, 0, 16, Role::kMaterial,
     One<Armor, &Armor::material>},
    {"limb", 38, 1, false, 0, 8, Role::kNumber, One<Armor, &Armor::limb>},
    {"index", 39, 1, false, 0, 8, Role::kNumber, One<Armor, &Armor::index>},
}};
// clang-format on

std::uint32_t RawAt(ByteSpan bytes, std::size_t at, std::size_t size) {
  return size == 1 ? U8(bytes, at) : U16(bytes, at);
}

template <typename Record>
Record RecordAt(ByteSpan bytes, std::span<const LootField<Record>> fields) {
  Record record{};
  for (const LootField<Record>& field : fields) {
    const std::span<std::int32_t> values = field.values(record);
    for (std::size_t index = 0; index < values.size(); ++index) {
      const std::uint32_t raw =
          RawAt(bytes, field.offset + index * field.bytes, field.bytes);
      auto value =
          static_cast<std::int32_t>(Field(raw, field.shift, field.width));
      if (field.is_signed && (value >> (field.width - 1)) != 0) {
        value -= 1 << field.width;
      }
      values[index] = value;
    }
  }
  return record;
}

template <typename Record>
std::expected<void, std::string> CheckRecord(
    const Record& record, std::span<const LootField<Record>> fields,
    const std::string& where) {
  Record copy = record;
  for (const LootField<Record>& field : fields) {
    const std::int64_t span = std::int64_t{1} << field.width;
    const std::int64_t minimum = field.is_signed ? -span / 2 : 0;
    const std::int64_t maximum = field.is_signed ? span / 2 - 1 : span - 1;
    for (const std::int32_t value : field.values(copy)) {
      if (auto fits = CheckFits(where, field.name, value, minimum, maximum);
          !fits) {
        return fits;
      }
    }
  }
  return {};
}

template <typename Record>
void PutRecord(const Record& record, std::span<const LootField<Record>> fields,
               std::span<std::byte> bytes) {
  Record copy = record;
  for (const LootField<Record>& field : fields) {
    const std::uint32_t mask = (std::uint32_t{1} << field.width) - 1;
    const std::span<std::int32_t> values = field.values(copy);
    for (std::size_t index = 0; index < values.size(); ++index) {
      const std::size_t at = field.offset + index * field.bytes;
      const std::uint32_t raw =
          RawAt(bytes, at, field.bytes) |
          ((static_cast<std::uint32_t>(values[index]) & mask) << field.shift);
      if (field.bytes == 1) {
        PutU8(bytes, at, static_cast<std::uint8_t>(raw));
      } else {
        PutU16(bytes, at, static_cast<std::uint16_t>(raw));
      }
    }
  }
}

bool AllZero(ByteSpan bytes) {
  return std::ranges::all_of(
      bytes, [](std::byte value) { return value == std::byte{}; });
}

// The slot's difficulty flags, or nothing for an empty slot. Nothing reads
// the rest of an empty slot (LootRows.cpp offers no difficulty), so its
// bytes go to the import.
std::optional<std::uint32_t> SlotFlags(ByteSpan slot) {
  const std::uint8_t flags = U8(slot, 0);
  if (flags != 0) return flags;
  return std::nullopt;
}

std::vector<std::optional<RoomLootGem>> GemsAt(ByteSpan bytes) {
  std::vector<std::optional<RoomLootGem>> gems;
  for (std::size_t gem = 0; gem < kWeaponGems; ++gem) {
    const ByteSpan record = bytes.subspan(gem * kGemBytes, kGemBytes);
    gems.push_back(AllZero(record)
                       ? std::nullopt
                       : std::optional(RecordAt<Gem>(record, kGemFields)));
  }
  while (!gems.empty() && !gems.back()) gems.pop_back();
  return gems;
}

template <typename Record>
std::optional<RoomLootPart<Record>> PartAt(
    ByteSpan slot, std::span<const LootField<Record>> fields) {
  const auto flags = SlotFlags(slot);
  if (!flags) return std::nullopt;
  return RoomLootPart<Record>{
      .difficulty_flags = *flags,
      .record = RecordAt<Record>(slot.subspan(kHeaderBytes), fields)};
}

std::expected<void, std::string> DecodeWeapons(ByteSpan section,
                                               RoomLoot& loot) {
  const ByteSpan weapon = section.subspan(kWeaponAt, kWeaponBytes);
  const auto flags = SlotFlags(weapon);
  if (flags) {
    const ByteSpan name = weapon.subspan(kWeaponNameAt, kNameBytes);
    RoomLootWeapon decoded{
        .difficulty_flags = *flags,
        .blade = RecordAt<Blade>(weapon.subspan(kHeaderBytes), kBladeFields),
        .grip = RecordAt<Grip>(weapon.subspan(kWeaponGripAt), kGripFields),
        .gems = GemsAt(weapon.subspan(kWeaponGemsAt)),
        .name = {}};
    for (const std::byte byte : name) {
      decoded.name.push_back(std::to_integer<std::uint8_t>(byte));
    }
    while (!decoded.name.empty() && decoded.name.back() == 0) {
      decoded.name.pop_back();
    }
    loot.weapon = std::move(decoded);
  }
  loot.blade = PartAt<Blade>(
      section.subspan(kBladeAt, kHeaderBytes + kBladeBytes), kBladeFields);
  loot.grip = PartAt<Grip>(section.subspan(kGripAt, kHeaderBytes + kGripBytes),
                           kGripFields);
  return {};
}

std::expected<void, std::string> DecodeArmor(ByteSpan section, RoomLoot& loot) {
  const ByteSpan shield = section.subspan(kShieldAt, kShieldBytes);
  const auto flags = SlotFlags(shield);
  if (flags) {
    loot.shield = RoomLootShield{
        .difficulty_flags = *flags,
        .shield = RecordAt<Armor>(shield.subspan(kHeaderBytes), kArmorFields),
        .gems = GemsAt(shield.subspan(kShieldGemsAt))};
  }
  constexpr std::size_t kArmorSlotBytes = kHeaderBytes + kArmorBytes;
  for (std::size_t slot = 0; slot < kArmorSlots; ++slot) {
    loot.armor.push_back(PartAt<Armor>(
        section.subspan(kArmorAt + slot * kArmorSlotBytes, kArmorSlotBytes),
        kArmorFields));
  }
  while (!loot.armor.empty() && !loot.armor.back()) loot.armor.pop_back();
  loot.accessory = PartAt<Armor>(section.subspan(kAccessoryAt, kArmorSlotBytes),
                                 kArmorFields);
  loot.gem = PartAt<Gem>(section.subspan(kGemAt, kHeaderBytes + kGemBytes),
                         kGemFields);
  return {};
}

std::expected<void, std::string> DecodeItems(ByteSpan section, RoomLoot& loot) {
  for (std::size_t slot = 0; slot < kItemSlots; ++slot) {
    const ByteSpan bytes =
        section.subspan(kItemsAt + slot * kItemSlotBytes, kItemSlotBytes);
    const std::uint8_t flags = U8(bytes, kItemFlagsAt);
    if (flags == 0) {
      loot.items.emplace_back();
      continue;
    }
    loot.items.push_back(RoomLootItem{.item = U16(bytes, 0),
                                      .difficulty_flags = flags,
                                      .count = U8(bytes, kItemCountAt)});
  }
  while (!loot.items.empty() && !loot.items.back()) loot.items.pop_back();
  return {};
}

std::expected<void, std::string> CheckHeader(std::uint32_t flags,
                                             const std::string& where) {
  return CheckFits(where, "difficulty flags", flags, 1, kByteMax);
}

void PutHeader(std::uint32_t flags, std::span<std::byte> slot) {
  PutU8(slot, 0, static_cast<std::uint8_t>(flags));
}

std::expected<void, std::string> CheckGems(
    std::span<const std::optional<RoomLootGem>> gems,
    const std::string& where) {
  if (gems.size() > kWeaponGems) {
    return std::unexpected(std::format("{}: {} gems do not fit the 3 gem slots",
                                       where, gems.size()));
  }
  for (std::size_t gem = 0; gem < gems.size(); ++gem) {
    if (!gems[gem]) continue;
    if (auto fits = CheckRecord<Gem>(*gems[gem], kGemFields,
                                     std::format("{} gem {}", where, gem));
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutGems(std::span<const std::optional<RoomLootGem>> gems,
             std::span<std::byte> bytes) {
  for (std::size_t gem = 0; gem < gems.size(); ++gem) {
    if (!gems[gem]) continue;
    PutRecord<Gem>(*gems[gem], kGemFields,
                   bytes.subspan(gem * kGemBytes, kGemBytes));
  }
}

std::expected<void, std::string> CheckWeapon(const RoomLootWeapon& weapon) {
  const std::string where = "loot weapon";
  if (auto fits = CheckHeader(weapon.difficulty_flags, where); !fits) {
    return fits;
  }
  if (auto fits = CheckRecord<Blade>(weapon.blade, kBladeFields, where);
      !fits) {
    return fits;
  }
  if (auto fits = CheckRecord<Grip>(weapon.grip, kGripFields, where); !fits) {
    return fits;
  }
  if (auto fits = CheckGems(weapon.gems, where); !fits) {
    return fits;
  }
  if (weapon.name.size() > kNameBytes) {
    return std::unexpected(
        std::format("{}: the {}-byte name does not fit 24 bytes", where,
                    weapon.name.size()));
  }
  return {};
}

void PutWeapon(const RoomLootWeapon& weapon, std::span<std::byte> slot) {
  PutHeader(weapon.difficulty_flags, slot);
  PutRecord<Blade>(weapon.blade, kBladeFields,
                   slot.subspan(kHeaderBytes, kBladeBytes));
  PutRecord<Grip>(weapon.grip, kGripFields,
                  slot.subspan(kWeaponGripAt, kGripBytes));
  PutGems(weapon.gems, slot.subspan(kWeaponGemsAt));
  std::ranges::transform(weapon.name, slot.subspan(kWeaponNameAt).begin(),
                         [](std::uint8_t value) { return std::byte{value}; });
}

template <typename Record>
std::expected<void, std::string> CheckPart(
    const std::optional<RoomLootPart<Record>>& part, std::string_view name,
    std::span<const LootField<Record>> fields) {
  if (!part) return {};
  const std::string where = std::format("loot {}", name);
  if (auto fits = CheckHeader(part->difficulty_flags, where); !fits) {
    return fits;
  }
  return CheckRecord<Record>(part->record, fields, where);
}

template <typename Record>
void PutPart(const std::optional<RoomLootPart<Record>>& part,
             std::span<const LootField<Record>> fields,
             std::span<std::byte> slot) {
  if (!part) return;
  PutHeader(part->difficulty_flags, slot);
  PutRecord<Record>(part->record, fields, slot.subspan(kHeaderBytes));
}

constexpr std::size_t kArmorSlotBytes = kHeaderBytes + kArmorBytes;

std::expected<void, std::string> CheckShield(const RoomLootShield& shield) {
  if (auto fits = CheckHeader(shield.difficulty_flags, "loot shield"); !fits) {
    return fits;
  }
  if (auto fits =
          CheckRecord<Armor>(shield.shield, kArmorFields, "loot shield");
      !fits) {
    return fits;
  }
  return CheckGems(shield.gems, "loot shield");
}

std::expected<void, std::string> CheckArmor(const RoomLoot& loot) {
  if (loot.shield) {
    if (auto fits = CheckShield(*loot.shield); !fits) {
      return fits;
    }
  }
  if (loot.armor.size() > kArmorSlots) {
    return std::unexpected(
        std::format("loot: {} armor pieces do not fit the 2 armor slots",
                    loot.armor.size()));
  }
  for (std::size_t slot = 0; slot < loot.armor.size(); ++slot) {
    if (auto fits = CheckPart<Armor>(
            loot.armor[slot], std::format("armor {}", slot), kArmorFields);
        !fits) {
      return fits;
    }
  }
  if (auto fits = CheckPart<Armor>(loot.accessory, "accessory", kArmorFields);
      !fits) {
    return fits;
  }
  return CheckPart<Gem>(loot.gem, "gem", kGemFields);
}

void PutArmor(const RoomLoot& loot, std::span<std::byte> section) {
  if (loot.shield) {
    const std::span<std::byte> slot = section.subspan(kShieldAt, kShieldBytes);
    PutHeader(loot.shield->difficulty_flags, slot);
    PutRecord<Armor>(loot.shield->shield, kArmorFields,
                     slot.subspan(kHeaderBytes, kArmorBytes));
    PutGems(loot.shield->gems, slot.subspan(kShieldGemsAt));
  }
  for (std::size_t slot = 0; slot < loot.armor.size(); ++slot) {
    PutPart<Armor>(
        loot.armor[slot], kArmorFields,
        section.subspan(kArmorAt + slot * kArmorSlotBytes, kArmorSlotBytes));
  }
  PutPart<Armor>(loot.accessory, kArmorFields,
                 section.subspan(kAccessoryAt, kArmorSlotBytes));
  PutPart<Gem>(loot.gem, kGemFields,
               section.subspan(kGemAt, kHeaderBytes + kGemBytes));
}

std::expected<void, std::string> CheckItems(
    std::span<const std::optional<RoomLootItem>> items) {
  if (items.size() > kItemSlots) {
    return std::unexpected(std::format(
        "loot: {} items do not fit the 3 item slots", items.size()));
  }
  for (std::size_t slot = 0; slot < items.size(); ++slot) {
    if (!items[slot]) continue;
    const RoomLootItem& item = *items[slot];
    const std::string where = std::format("loot item {}", slot);
    if (auto fits = CheckFits(where, "item", item.item, 0, kHalfMax); !fits) {
      return fits;
    }
    if (auto fits = CheckFits(where, "count", item.count, 0, kByteMax); !fits) {
      return fits;
    }
    if (auto fits = CheckFits(where, "difficulty flags", item.difficulty_flags,
                              1, kByteMax);
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutItems(std::span<const std::optional<RoomLootItem>> items,
              std::span<std::byte> section) {
  for (std::size_t slot = 0; slot < items.size(); ++slot) {
    if (!items[slot]) continue;
    const RoomLootItem& item = *items[slot];
    const std::span<std::byte> bytes =
        section.subspan(kItemsAt + slot * kItemSlotBytes, kItemSlotBytes);
    PutU16(bytes, 0, static_cast<std::uint16_t>(item.item));
    PutU8(bytes, kItemFlagsAt,
          static_cast<std::uint8_t>(item.difficulty_flags));
    PutU8(bytes, kItemCountAt, static_cast<std::uint8_t>(item.count));
  }
}

}  // namespace

std::span<const LootField<RoomLootBlade>> BladeFields() { return kBladeFields; }
std::span<const LootField<RoomLootGrip>> GripFields() { return kGripFields; }
std::span<const LootField<RoomLootGem>> GemFields() { return kGemFields; }
std::span<const LootField<RoomLootArmor>> ArmorFields() { return kArmorFields; }

std::expected<std::optional<RoomLoot>, std::string> DecodeLoot(
    ByteSpan section) {
  if (section.empty()) return std::nullopt;
  if (section.size() != kLootBytes) {
    return std::unexpected(std::format(
        "loot: {} bytes are not one 0x220-byte record", section.size()));
  }
  RoomLoot loot;
  if (auto weapons = DecodeWeapons(section, loot); !weapons) {
    return std::unexpected(weapons.error());
  }
  if (auto armor = DecodeArmor(section, loot); !armor) {
    return std::unexpected(armor.error());
  }
  if (auto items = DecodeItems(section, loot); !items) {
    return std::unexpected(items.error());
  }
  return loot;
}

std::expected<void, std::string> CheckLootDomains(
    const std::optional<RoomLoot>& loot) {
  if (!loot) return {};
  if (loot->weapon) {
    if (auto fits = CheckWeapon(*loot->weapon); !fits) {
      return fits;
    }
  }
  if (auto fits = CheckPart<Blade>(loot->blade, "blade", kBladeFields); !fits) {
    return fits;
  }
  if (auto fits = CheckPart<Grip>(loot->grip, "grip", kGripFields); !fits) {
    return fits;
  }
  if (auto fits = CheckArmor(*loot); !fits) {
    return fits;
  }
  return CheckItems(loot->items);
}

std::expected<Bytes, std::string> EncodeLoot(
    const std::optional<RoomLoot>& loot) {
  if (!loot) return Bytes{};
  if (auto fits = CheckLootDomains(loot); !fits) {
    return std::unexpected(fits.error());
  }
  Bytes section(kLootBytes);
  const std::span<std::byte> bytes = section;
  if (loot->weapon) {
    PutWeapon(*loot->weapon, bytes.subspan(kWeaponAt, kWeaponBytes));
  }
  PutPart<Blade>(loot->blade, kBladeFields,
                 bytes.subspan(kBladeAt, kHeaderBytes + kBladeBytes));
  PutPart<Grip>(loot->grip, kGripFields,
                bytes.subspan(kGripAt, kHeaderBytes + kGripBytes));
  PutArmor(*loot, bytes);
  PutItems(loot->items, bytes);
  return section;
}

}  // namespace VS::Content::room_gameplay
