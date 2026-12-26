#include "Items/ChestLoot.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MaterialCatalog.hpp"

namespace VS::Items {
namespace {
constexpr std::int32_t kMaximumAttackAngle = 31;

class LootReader {
 public:
  explicit LootReader(const Content::ItemCatalog& catalog)
      : catalog_(catalog) {}

  template <typename T, typename Value>
  T Number(Value value, std::string_view field) {
    if (!std::in_range<T>(value)) {
      Fail(
          std::format("{} value {} is outside its native range", field, value));
      return {};
    }
    return static_cast<T>(value);
  }

  template <std::size_t N, std::size_t M>
  std::array<std::int8_t, N> Ratings(const std::array<std::int32_t, M>& from) {
    static_assert(M <= N);
    std::array<std::int8_t, N> ratings{};
    for (std::size_t i = 0; i < from.size(); ++i) {
      ratings[i] = Number<std::int8_t>(from[i], "equipment rating");
    }
    return ratings;
  }

  template <typename Record>
  static Attributes Stats(const Record& from) {
    return {from.strength, from.intelligence, from.agility};
  }

  template <typename Record>
  Durability Wear(const Record& from) {
    return {.dp = Number<std::uint16_t>(from.dp, "DP"),
            .max_dp = Number<std::uint16_t>(from.max_dp, "maximum DP"),
            .pp = Number<std::uint16_t>(from.pp, "PP"),
            .max_pp = Number<std::uint16_t>(from.max_pp, "maximum PP")};
  }

  template <typename Record>
  std::string Definition(const Record& record) {
    const auto id = record.item;
    if (!record.definition.empty()) {
      if (id != 0 || !catalog_.Find(record.definition)) {
        Fail(std::format("unknown or ambiguous item '{}'", record.definition));
        return {};
      }
      return record.definition;
    }
    const auto ref = id > 0 && std::in_range<std::uint32_t>(id)
                         ? catalog_.FindLegacy(static_cast<std::uint32_t>(id))
                         : std::nullopt;
    const auto* definition = ref ? catalog_.Get(*ref) : nullptr;
    if (definition == nullptr) {
      Fail(std::format("item {} has no catalog definition", id));
      return {};
    }
    return definition->id;
  }

  std::string Material(std::int32_t id) {
    if (id < 0 ||
        static_cast<std::size_t>(id) >= Content::kMaterialIds.size()) {
      Fail(std::format("material {} has no catalog definition", id));
      return {};
    }
    return std::string(Content::kMaterialIds[static_cast<std::size_t>(id)]);
  }

  LootHeader Header(std::uint32_t flags) {
    return {Number<std::uint8_t>(flags, "difficulty flags")};
  }

  BladeItem Blade(const Content::RoomLootBlade& from) {
    WeaponRange range{.range = Number<std::uint8_t>(from.range, "range"),
                      .range_y = Number<std::uint8_t>(from.range_y, "range y"),
                      .range_z = Number<std::uint8_t>(from.range_z, "range z")};
    if (from.attack_shape < 0 || from.attack_shape > kAttackShapeBitsMask ||
        from.attack_angle < 0 || from.attack_angle > kMaximumAttackAngle) {
      Fail("attack shape or angle is outside the native range");
    }
    range.SetAttackShape(
        Number<std::uint8_t>(from.attack_shape, "attack shape"));
    range.SetAttackShapeAngle(
        Number<std::uint8_t>(from.attack_angle, "attack angle"));
    return {
        .definition = Definition(from),
        .model = Number<std::uint8_t>(from.weapon_model, "blade model"),
        .category = Number<std::uint8_t>(from.category, "blade category"),
        .durability = Wear(from),
        .attributes = Stats(from),
        .cost = Number<std::uint8_t>(from.cost, "blade cost"),
        .damage_type = Number<std::uint8_t>(from.damage_type, "damage type"),
        .cost_type = Number<std::uint8_t>(from.cost_type, "cost type"),
        .recovery_delay =
            Number<std::uint16_t>(from.recovery_delay, "recovery delay"),
        .range = range,
        .classes = Ratings<kPartClassSlots>(from.classes),
        .affinities = Ratings<kPartAffinitySlots>(from.affinities),
        .material = Material(from.material)};
  }

  GripItem Grip(const Content::RoomLootGrip& from) {
    return {
        .definition = Definition(from),
        .category = Number<std::uint8_t>(from.category, "grip category"),
        .gem_capacity = Number<std::uint8_t>(from.gem_slots, "grip sockets"),
        .attributes = Stats(from),
        .types = Ratings<kPartTypeSlots>(from.types)};
  }

  GemItem Gem(const Content::RoomLootGem& from) {
    return {.definition = Definition(from),
            .effects = Number<std::uint8_t>(from.gem_effects, "gem effects"),
            .attributes = Stats(from),
            .classes = Ratings<kPartClassSlots>(from.classes),
            .affinities = Ratings<kPartAffinitySlots>(from.affinities)};
  }

  ArmorItem Armor(const Content::RoomLootArmor& from) {
    return {
        .definition = Definition(from),
        .model = Number<std::uint8_t>(from.weapon_model, "armor model"),
        .category = Number<std::uint8_t>(from.category, "armor category"),
        .durability = Wear(from),
        .gem_capacity = Number<std::uint8_t>(from.gem_slots, "armor sockets"),
        .attributes = Stats(from),
        .types = Ratings<kPartTypeSlots>(from.types),
        .classes = Ratings<kPartClassSlots>(from.classes),
        .affinities = Ratings<kPartAffinitySlots>(from.affinities),
        .material = Material(from.material)};
  }

  std::vector<std::optional<GemItem>> Gems(
      const std::vector<std::optional<Content::RoomLootGem>>& from) {
    if (from.size() > kWeaponGemCount) Fail("too many gem sockets");
    std::vector<std::optional<GemItem>> gems;
    for (std::size_t i = 0; i < std::min(from.size(), kWeaponGemCount); ++i) {
      gems.push_back(from[i] ? std::optional(Gem(*from[i])) : std::nullopt);
    }
    return gems;
  }

  LootedWeapon Weapon(const Content::RoomLootWeapon& from) {
    LootedWeapon weapon{.header = Header(from.difficulty_flags),
                        .blade = Blade(from.blade),
                        .grip = Grip(from.grip),
                        .gems = Gems(from.gems)};
    if (from.name.size() > weapon.name.size()) Fail("weapon name is too long");
    for (std::size_t i = 0; i < std::min(from.name.size(), weapon.name.size());
         ++i) {
      weapon.name[i] = std::bit_cast<char>(from.name[i]);
    }
    return weapon;
  }

  LootedShield Shield(const Content::RoomLootShield& from) {
    return {.header = Header(from.difficulty_flags),
            .shield = Armor(from.shield),
            .gems = Gems(from.gems)};
  }

  LootedItem Misc(const std::optional<Content::RoomLootItem>& from) {
    if (!from || (from->item == 0 && from->definition.empty()) ||
        from->count == 0)
      return {};
    return {.difficulty_flags = Header(from->difficulty_flags).difficulty_flags,
            .item = {.definition = Definition(*from),
                     .count = Number<std::uint8_t>(from->count, "misc count")}};
  }

  template <typename Looted, typename Record, typename Convert>
  Looted Part(const std::optional<Content::RoomLootPart<Record>>& from,
              Convert convert) {
    if (!from) return {};
    return {Header(from->difficulty_flags), (this->*convert)(from->record)};
  }

  BattleLoot Read(const Content::RoomLoot& from) {
    BattleLoot loot;
    if (from.weapon) loot.weapon = Weapon(*from.weapon);
    loot.blade = Part<LootedBlade>(from.blade, &LootReader::Blade);
    loot.grip = Part<LootedGrip>(from.grip, &LootReader::Grip);
    if (from.shield) loot.shield = Shield(*from.shield);
    if (from.armor.size() > loot.armor.size()) Fail("too many armor drops");
    for (std::size_t i = 0; i < std::min(from.armor.size(), loot.armor.size());
         ++i) {
      loot.armor[i] = Part<LootedArmor>(from.armor[i], &LootReader::Armor);
    }
    loot.accessory = Part<LootedArmor>(from.accessory, &LootReader::Armor);
    loot.gem = Part<LootedGem>(from.gem, &LootReader::Gem);
    if (from.items.size() > loot.misc.size()) {
      Fail("too many miscellaneous drops");
    }
    for (std::size_t i = 0; i < std::min(from.items.size(), loot.misc.size());
         ++i) {
      loot.misc[i] = Misc(from.items[i]);
    }
    return loot;
  }

  const std::optional<std::string>& Error() const { return error_; }

 private:
  void Fail(std::string message) {
    if (!error_) error_ = "chest loot: " + std::move(message);
  }
  const Content::ItemCatalog& catalog_;
  std::optional<std::string> error_;
};

InventoryModel::Result<void> ValidateBundle(const BattleLoot& loot,
                                            InventoryModel inventory) {
  std::optional<std::string> error;
  const auto accept = [&](const auto& result) {
    if (!result && !error) error = result.error();
  };
  const auto part = [&](std::uint8_t flags, const auto& item) {
    if (flags != 0 && !error) accept(inventory.Add(item));
  };
  if (loot.weapon.header.difficulty_flags != 0) {
    accept(inventory.Deliver(WeaponDelivery{.blade = loot.weapon.blade,
                                            .grip = loot.weapon.grip,
                                            .gems = loot.weapon.gems,
                                            .name = loot.weapon.name}));
  }
  if (loot.shield.header.difficulty_flags != 0 && !error) {
    accept(inventory.Deliver(
        ShieldDelivery{.base = loot.shield.shield, .gems = loot.shield.gems}));
  }
  part(loot.blade.header.difficulty_flags, loot.blade.blade);
  part(loot.grip.header.difficulty_flags, loot.grip.grip);
  for (const auto& armor : loot.armor) {
    part(armor.header.difficulty_flags, armor.armor);
  }
  part(loot.accessory.header.difficulty_flags, loot.accessory.armor);
  part(loot.gem.header.difficulty_flags, loot.gem.gem);
  for (const auto& misc : loot.misc) part(misc.difficulty_flags, misc.item);
  if (error) return std::unexpected("chest loot: " + *error);
  return {};
}
}  // namespace

InventoryModel::Result<BattleLoot> ChestLoot(const Content::RoomLoot& loot,
                                             InventoryModel::Catalog catalog) {
  auto validator = InventoryModel::Create(catalog, kCarriedPolicy);
  if (!validator) return std::unexpected(validator.error());
  LootReader reader(*catalog);
  auto converted = reader.Read(loot);
  if (reader.Error()) return std::unexpected(*reader.Error());
  const auto valid = ValidateBundle(converted, std::move(*validator));
  if (!valid) return std::unexpected(valid.error());
  return converted;
}
}  // namespace VS::Items
