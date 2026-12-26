#include "Items/InventoryModel.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Items/Inventory.hpp"
#include "State/Progress.hpp"

namespace VS::Items {
namespace {
using Content::ItemKind;
template <class T>
using Result = std::expected<T, std::string>;
using Slots = std::vector<std::uint16_t>;

constexpr std::uint8_t kGripCategoryCount = 5;
constexpr std::uint8_t kArmorCategoryCount = 8;
constexpr std::size_t kLastShieldGemEntry = kShieldGemSlots - 1;
constexpr std::array kTables{
    InventoryTable::kWeapon, InventoryTable::kShield, InventoryTable::kBlade,
    InventoryTable::kGrip,   InventoryTable::kArmor,  InventoryTable::kGem,
    InventoryTable::kMisc,
};

std::atomic<std::uint64_t> nextOwner{1};

std::uint64_t NextOwner() {
  return nextOwner.fetch_add(1, std::memory_order_relaxed);
}

std::size_t Index(InventoryTable table) {
  return static_cast<std::size_t>(table);
}

Result<void> CheckTable(InventoryTable table, std::string_view scope) {
  if (Index(table) >= kInventoryTableCount) {
    return std::unexpected(
        std::format("{}: invalid inventory table {}", scope, Index(table)));
  }
  return {};
}

std::unexpected<std::string> SlotError(std::string_view scope,
                                       InventoryTable table, std::size_t slot,
                                       std::string_view reason) {
  return std::unexpected(std::format(
      "{}.{}/slot {}: {}", scope, InventoryTableName(table), slot + 1, reason));
}

std::unexpected<std::string> OrderError(std::string_view scope,
                                        InventoryTable table, std::size_t row,
                                        std::string_view reason) {
  return std::unexpected(std::format("{}_order.{}/slot {}: {}", scope,
                                     InventoryTableName(table), row + 1,
                                     reason));
}

std::unexpected<std::string> HandleError(std::string_view scope,
                                         ItemHandle handle,
                                         std::string_view reason) {
  return SlotError(scope, handle.table, handle.slot, reason);
}

template <class T>
constexpr InventoryTable kTableOf = InventoryTable::kWeapon;
template <>
constexpr InventoryTable kTableOf<ShieldItem> = InventoryTable::kShield;
template <>
constexpr InventoryTable kTableOf<BladeItem> = InventoryTable::kBlade;
template <>
constexpr InventoryTable kTableOf<GripItem> = InventoryTable::kGrip;
template <>
constexpr InventoryTable kTableOf<ArmorItem> = InventoryTable::kArmor;
template <>
constexpr InventoryTable kTableOf<GemItem> = InventoryTable::kGem;
template <>
constexpr InventoryTable kTableOf<MiscItem> = InventoryTable::kMisc;

template <class T, class State>
auto& TableOf(State& state) {
  if constexpr (std::is_same_v<T, WeaponItem>) {
    return state.weapons;
  } else if constexpr (std::is_same_v<T, ShieldItem>) {
    return state.shields;
  } else if constexpr (std::is_same_v<T, BladeItem>) {
    return state.blades;
  } else if constexpr (std::is_same_v<T, GripItem>) {
    return state.grips;
  } else if constexpr (std::is_same_v<T, ArmorItem>) {
    return state.armor;
  } else if constexpr (std::is_same_v<T, GemItem>) {
    return state.gems;
  } else {
    static_assert(std::is_same_v<T, MiscItem>);
    return state.misc;
  }
}

template <class T>
const T* ItemAt(const std::vector<Slotted<T>>& table, std::uint16_t slot) {
  const auto found = std::ranges::find(table, slot, &Slotted<T>::slot);
  return found == table.end() ? nullptr : &found->item;
}

template <class T>
T* ItemAt(std::vector<Slotted<T>>& table, std::uint16_t slot) {
  const auto found = std::ranges::find(table, slot, &Slotted<T>::slot);
  return found == table.end() ? nullptr : &found->item;
}

// Calls `visit(table, entries)` for each table of `state`.
template <class State, class Visit>
void ForEachTable(State& state, Visit&& visit) {
  visit(InventoryTable::kWeapon, state.weapons);
  visit(InventoryTable::kShield, state.shields);
  visit(InventoryTable::kBlade, state.blades);
  visit(InventoryTable::kGrip, state.grips);
  visit(InventoryTable::kArmor, state.armor);
  visit(InventoryTable::kGem, state.gems);
  visit(InventoryTable::kMisc, state.misc);
}

using Occupancy = std::array<std::vector<bool>, kInventoryTableCount>;

// Which slots hold an item; slots past the capacity are ignored.
Occupancy Occupied(const InventoryState& state, const InventoryPolicy& policy) {
  Occupancy result;
  ForEachTable(state, [&](InventoryTable table, const auto& entries) {
    auto& slots = result[Index(table)];
    slots.assign(policy.Capacity(table), false);
    for (const auto& entry : entries) {
      if (entry.slot < slots.size()) slots[entry.slot] = true;
    }
  });
  return result;
}

// The first free slot of `entries` below its capacity, where `item` is
// placed.
template <class T>
Result<std::uint16_t> Insert(std::vector<Slotted<T>>& entries,
                             const InventoryPolicy& policy, T item) {
  constexpr auto kTable = kTableOf<T>;
  std::uint16_t slot = 0;
  for (const auto& entry : entries) {
    if (entry.slot != slot) break;
    ++slot;
  }
  if (slot >= policy.Capacity(kTable)) {
    return std::unexpected(std::format("{}.{}: all {} slots are full",
                                       policy.scope, InventoryTableName(kTable),
                                       policy.Capacity(kTable)));
  }
  const auto at = std::ranges::find_if(
      entries, [slot](const auto& entry) { return entry.slot > slot; });
  entries.insert(at, Slotted<T>{slot, std::move(item)});
  return slot;
}

bool ValidDefinition(std::string_view id) {
  return !id.empty() && Content::IsContentId(id);
}

bool ValidMaterial(std::string_view id) {
  return id.starts_with("material.") && Content::IsContentId(id);
}

bool ValidDurability(const Durability& durability) {
  return durability.dp <= durability.max_dp &&
         durability.pp <= durability.max_pp;
}

using Defect = std::optional<std::string_view>;

Defect DefectOf(const WeaponItem& /*weapon*/) { return std::nullopt; }

Defect DefectOf(const BladeItem& blade) {
  if (!ValidDefinition(blade.definition)) return "invalid definition id";
  if (!ValidDurability(blade.durability)) return "DP or PP above its maximum";
  if (blade.damage_type > kBladeDamageTypeMask ||
      blade.cost_type > kBladeCostTypeMask ||
      blade.source_flags > kBladeReservedBitsMask) {
    return "damage, cost or source bits out of range";
  }
  if (blade.category >= State::kKillWeaponCategories) {
    return "invalid weapon category";
  }
  if (!ValidMaterial(blade.material)) return "unknown material";
  return std::nullopt;
}

Defect DefectOf(const GripItem& grip) {
  if (!ValidDefinition(grip.definition)) return "invalid definition id";
  if (grip.category >= kGripCategoryCount) return "invalid grip category";
  if (grip.gem_capacity > kWeaponGemCount) return "invalid gem capacity";
  return std::nullopt;
}

Defect DefectOf(const ArmorItem& armor) {
  if (!ValidDefinition(armor.definition)) return "invalid definition id";
  if (!ValidDurability(armor.durability)) return "DP or PP above its maximum";
  if (armor.category >= kArmorCategoryCount) return "invalid armor category";
  if (armor.gem_capacity > kWeaponGemCount) return "invalid gem capacity";
  if (!ValidMaterial(armor.material)) return "unknown material";
  if (armor.worn_limb > kAccessoryWorn) return "invalid worn limb";
  return std::nullopt;
}

Defect DefectOf(const ShieldItem& shield) { return DefectOf(shield.base); }

Defect DefectOf(const GemItem& gem) {
  if (!ValidDefinition(gem.definition)) return "invalid definition id";
  return std::nullopt;
}

Defect DefectOf(const MiscItem& item) {
  if (!ValidDefinition(item.definition)) return "invalid definition id";
  if (item.count == 0) return "empty stack";
  return std::nullopt;
}

template <class T>
Result<void> CheckEntries(const std::vector<Slotted<T>>& entries,
                          const InventoryPolicy& policy) {
  constexpr auto kTable = kTableOf<T>;
  int previous = -1;
  for (const auto& entry : entries) {
    if (entry.slot >= policy.Capacity(kTable)) {
      return SlotError(
          policy.scope, kTable, entry.slot,
          std::format("outside the {} slots", policy.Capacity(kTable)));
    }
    if (static_cast<int>(entry.slot) <= previous) {
      return SlotError(policy.scope, kTable, entry.slot,
                       "slot repeated or out of order");
    }
    previous = entry.slot;
    if (const auto defect = DefectOf(entry.item)) {
      return SlotError(policy.scope, kTable, entry.slot, *defect);
    }
  }
  return {};
}

Result<void> CheckSockets(const InventoryState& state,
                          const InventoryPolicy& policy,
                          std::vector<bool>& gems_used, InventoryTable table,
                          std::uint16_t slot, const GemSockets& sockets,
                          unsigned capacity) {
  for (std::size_t socket = 0; socket < sockets.size(); ++socket) {
    if (!sockets[socket]) continue;
    const auto gem = *sockets[socket];
    if (socket >= capacity || ItemAt(state.gems, gem) == nullptr ||
        gems_used[gem]) {
      return SlotError(
          policy.scope, table, slot,
          std::format("gems[{}]={}: dangling, duplicate or excess reference",
                      socket, gem + 1));
    }
    gems_used[gem] = true;
  }
  return {};
}

Result<void> CheckParts(const InventoryState& state,
                        const InventoryPolicy& policy) {
  std::vector<bool> blades(policy.Capacity(InventoryTable::kBlade));
  std::vector<bool> grips(policy.Capacity(InventoryTable::kGrip));
  std::vector<bool> gems(policy.Capacity(InventoryTable::kGem));
  for (const auto& [slot, weapon] : state.weapons) {
    const auto* blade = ItemAt(state.blades, weapon.blade);
    const auto* grip = ItemAt(state.grips, weapon.grip);
    if (blade == nullptr || grip == nullptr || blades[weapon.blade] ||
        grips[weapon.grip]) {
      return SlotError(policy.scope, InventoryTable::kWeapon, slot,
                       std::format("blade={}, grip={}: dangling or shared part",
                                   weapon.blade + 1, weapon.grip + 1));
    }
    blades[weapon.blade] = true;
    grips[weapon.grip] = true;
    auto valid = CheckSockets(state, policy, gems, InventoryTable::kWeapon,
                              slot, weapon.gems, grip->gem_capacity);
    if (!valid) return valid;
  }
  for (const auto& [slot, shield] : state.shields) {
    auto valid = CheckSockets(state, policy, gems, InventoryTable::kShield,
                              slot, shield.gems, shield.base.gem_capacity);
    if (!valid) return valid;
  }
  return {};
}

Result<void> CheckEquipment(const InventoryState& state,
                            const InventoryPolicy& policy) {
  const auto equipped = [](const auto& entry) { return entry.item.equipped; };
  if (!policy.carried) return {};
  if (std::ranges::count_if(state.weapons, equipped) > 1) {
    return std::unexpected(
        std::format("{}.weapons: multiple equipped weapons", policy.scope));
  }
  if (std::ranges::count_if(state.shields, equipped) > 1) {
    return std::unexpected(
        std::format("{}.shields: multiple equipped shields", policy.scope));
  }
  std::array<bool, kAccessoryWorn + 1> worn{};
  for (const auto& [slot, armor] : state.armor) {
    if (armor.worn_limb == kNotWorn) continue;
    if (worn[armor.worn_limb]) {
      return SlotError(policy.scope, InventoryTable::kArmor, slot,
                       std::format("limb {} is already worn", armor.worn_limb));
    }
    worn[armor.worn_limb] = true;
  }
  return {};
}

Result<void> CheckOrder(const InventoryState& state,
                        const InventoryPolicy& policy) {
  const auto occupied = Occupied(state, policy);
  for (const auto table : kTables) {
    const auto& rows = state.order.Rows(table);
    if (!policy.carried && !rows.empty()) {
      return OrderError(policy.scope, table, 0, "storage has no list order");
    }
    std::vector<bool> seen(policy.Capacity(table));
    for (std::size_t row = 0; row < rows.size(); ++row) {
      const auto slot = rows[row];
      if (slot >= seen.size() || !occupied[Index(table)][slot]) {
        return OrderError(policy.scope, table, row,
                          std::format("slot {} is empty", slot + 1));
      }
      if (seen[slot]) {
        return OrderError(policy.scope, table, row,
                          std::format("duplicate slot {}", slot + 1));
      }
      seen[slot] = true;
    }
  }
  return {};
}

bool KindFits(InventoryTable table, ItemKind kind) {
  switch (table) {
    case InventoryTable::kBlade:
      return kind == ItemKind::kBlade;
    case InventoryTable::kGrip:
      return kind == ItemKind::kGrip;
    case InventoryTable::kShield:
      return kind == ItemKind::kShield;
    case InventoryTable::kArmor:
      return kind >= ItemKind::kHelm && kind <= ItemKind::kAccessory;
    case InventoryTable::kGem:
      return kind == ItemKind::kGem;
    case InventoryTable::kMisc:
      return kind >= ItemKind::kConsumable;
    case InventoryTable::kWeapon:
      break;
  }
  return false;
}

template <class T>
const std::string* DefinitionOf(const T& item) {
  if constexpr (std::is_same_v<T, WeaponItem>) {
    return nullptr;
  } else if constexpr (std::is_same_v<T, ShieldItem>) {
    return &item.base.definition;
  } else {
    return &item.definition;
  }
}

const Content::ItemDefinition* Resolve(const Content::ItemCatalog& catalog,
                                       std::string_view id) {
  const auto ref = catalog.Find(id);
  return ref ? catalog.Get(*ref) : nullptr;
}

template <class T>
const std::string* MaterialOf(const T& item) {
  if constexpr (requires { item.material; }) {
    return &item.material;
  } else if constexpr (requires { item.base.material; }) {
    return &item.base.material;
  } else {
    return nullptr;
  }
}

Result<void> CheckDefinitions(const InventoryState& state,
                              const InventoryPolicy& policy,
                              const Content::ItemCatalog& catalog) {
  Result<void> result;
  ForEachTable(state, [&](InventoryTable table, const auto& entries) {
    for (const auto& [slot, item] : entries) {
      const auto* id = DefinitionOf(item);
      if (!result || id == nullptr) return;
      const auto* definition = Resolve(catalog, *id);
      if (definition == nullptr) {
        result = SlotError(policy.scope, table, slot,
                           std::format("unknown item definition '{}'", *id));
      } else if (!KindFits(table, definition->kind)) {
        result =
            SlotError(policy.scope, table, slot,
                      std::format("'{}' is a {} definition", *id,
                                  Content::ItemKindName(definition->kind)));
      } else if (const auto* material = MaterialOf(item);
                 material != nullptr &&
                 catalog.Material(*material) == nullptr) {
        result = SlotError(policy.scope, table, slot,
                           std::format("unknown material '{}'", *material));
      }
    }
  });
  return result;
}

Result<void> Validate(const InventoryState& state,
                      const InventoryPolicy& policy,
                      const Content::ItemCatalog& catalog) {
  auto valid = ValidateStructure(state, policy);
  if (!valid) return valid;
  return CheckDefinitions(state, policy, catalog);
}

template <class T>
const T* LookupIn(const InventoryState& state, ItemHandle handle) {
  if (handle.table != kTableOf<T>) return nullptr;
  return ItemAt(TableOf<T>(state), handle.slot);
}

bool Holds(const InventoryState& state, InventoryTable table,
           std::uint16_t slot) {
  bool found = false;
  ForEachTable(state, [&](InventoryTable current, const auto& entries) {
    if (current == table) {
      found = std::ranges::find(entries, slot, [](const auto& entry) {
                return entry.slot;
              }) != entries.end();
    }
  });
  return found;
}

template <class T>
void EraseSlots(std::vector<Slotted<T>>& entries, const Slots& slots) {
  std::erase_if(entries, [&](const auto& entry) {
    return std::ranges::find(slots, entry.slot) != slots.end();
  });
}

void AddSocketed(Slots& gems, const GemSockets& sockets) {
  for (const auto& gem : sockets) {
    if (gem) gems.push_back(*gem);
  }
}

bool Holds(const GemSockets& sockets, std::uint16_t gem) {
  return std::ranges::find(sockets, std::optional<std::uint16_t>(gem)) !=
         sockets.end();
}

// Where a part is attached: "weapons/slot N" or "shields/slot N", or nothing.
std::optional<std::string> Attachment(const InventoryState& state,
                                      InventoryTable table,
                                      std::uint16_t slot) {
  for (const auto& [parent, weapon] : state.weapons) {
    if ((table == InventoryTable::kBlade && weapon.blade == slot) ||
        (table == InventoryTable::kGrip && weapon.grip == slot) ||
        (table == InventoryTable::kGem && Holds(weapon.gems, slot))) {
      return std::format("weapons/slot {}", parent + 1);
    }
  }
  for (const auto& [parent, shield] : state.shields) {
    if (table == InventoryTable::kGem && Holds(shield.gems, slot)) {
      return std::format("shields/slot {}", parent + 1);
    }
  }
  return std::nullopt;
}

template <class T>
Result<void> Replace(InventoryState& state, std::string_view scope,
                     ItemHandle handle, T item) {
  T* current = nullptr;
  if constexpr (std::is_same_v<T, ArmorItem>) {
    if (handle.table == InventoryTable::kShield) {
      auto* shield = ItemAt(state.shields, handle.slot);
      current = shield == nullptr ? nullptr : &shield->base;
    }
  }
  if (current == nullptr && handle.table == kTableOf<T>) {
    current = ItemAt(TableOf<T>(state), handle.slot);
  }
  if (current == nullptr) {
    return HandleError(scope, handle, "the handle names another kind of item");
  }
  if (current->definition != item.definition) {
    return HandleError(scope, handle,
                       "an update cannot change the item's definition");
  }
  if constexpr (std::is_same_v<T, ArmorItem>) {
    item.worn_limb = current->worn_limb;
  }
  *current = std::move(item);
  return {};
}

// --- Record adapter -------------------------------------------------------

bool IsOccupied(const InventoryWeapon& record) { return record.blade != 0; }
bool IsOccupied(const InventoryShield& record) { return record.base.id != 0; }
template <class Record>
bool IsOccupied(const Record& record) {
  return record.id != 0;
}

// The legacy number a part's sub id counts from: the record's id less the
// first id of its kind family, plus one.
std::uint32_t SubIdBase(ItemKind first) {
  const auto range = std::ranges::find(Content::kItemKindRanges, first,
                                       &Content::ItemKindRange::kind);
  return range->first - 1;
}

std::uint16_t MaterialIndex(std::string_view id) {
  const auto found = std::ranges::find(Content::kMaterialIds, id);
  return static_cast<std::uint16_t>(
      std::distance(Content::kMaterialIds.begin(), found));
}

class Importer {
 public:
  Importer(const Content::ItemCatalog& catalog, const InventoryPolicy& policy)
      : m_catalog_(catalog), m_policy_(policy) {}

  [[nodiscard]] Result<std::string> Definition(InventoryTable table,
                                               std::size_t slot, unsigned id,
                                               std::optional<unsigned> sub_id,
                                               ItemKind family) const {
    const auto ref = m_catalog_.FindLegacy(id);
    const auto* definition = ref ? m_catalog_.Get(*ref) : nullptr;
    if (definition == nullptr) {
      return SlotError(m_policy_.scope, table, slot,
                       std::format("item {} has no definition", id));
    }
    if (sub_id && *sub_id + SubIdBase(family) != id) {
      return SlotError(
          m_policy_.scope, table, slot,
          std::format("sub id {} disagrees with item {}", *sub_id, id));
    }
    return definition->id;
  }

  [[nodiscard]] Result<std::string> Material(InventoryTable table,
                                             std::size_t slot,
                                             unsigned index) const {
    if (index >= Content::kMaterialIds.size()) {
      return SlotError(m_policy_.scope, table, slot,
                       std::format("material {} has no id", index));
    }
    return std::string(Content::kMaterialIds[index]);
  }

  // The carried inventory numbers each occupied record with its 1-based slot.
  [[nodiscard]] Result<void> Numbered(InventoryTable table, std::size_t slot,
                                      unsigned stored) const {
    if (m_policy_.carried && stored != slot + 1) {
      return SlotError(
          m_policy_.scope, table, slot,
          std::format("stored index {}, expected {}", stored, slot + 1));
    }
    return {};
  }

  [[nodiscard]] Result<bool> Equipped(InventoryTable table, std::size_t slot,
                                      unsigned flag) const {
    if (flag > 1) {
      return SlotError(m_policy_.scope, table, slot,
                       std::format("equipped flag {}", flag));
    }
    return flag != 0;
  }

  // 1-based gem references; the game masks a shield's with
  // kShieldGemSlotMask when it loads them.
  [[nodiscard]] Result<GemSockets> Sockets(
      InventoryTable table, std::size_t slot,
      const std::array<std::uint8_t, kShieldGemSlots>& raw) const {
    if (raw[kLastShieldGemEntry] != 0) {
      return SlotError(m_policy_.scope, table, slot,
                       "the fourth gem entry is set");
    }
    GemSockets sockets{};
    for (std::size_t socket = 0; socket < sockets.size(); ++socket) {
      unsigned reference = raw[socket];
      if (reference == 0) continue;
      if (table == InventoryTable::kShield) reference &= kShieldGemSlotMask;
      if (reference == 0) {
        return SlotError(
            m_policy_.scope, table, slot,
            std::format("gems[{}]={:#x} names no slot", socket, raw[socket]));
      }
      sockets[socket] = static_cast<std::uint16_t>(reference - 1);
    }
    return sockets;
  }

  [[nodiscard]] Result<BladeItem> Blade(const InventoryBlade& record,
                                        std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kBlade;
    auto definition =
        Definition(kTable, slot, record.id, record.sub_id, ItemKind::kBlade);
    if (!definition) return std::unexpected(definition.error());
    auto material = Material(kTable, slot, record.material);
    if (!material) return std::unexpected(material.error());
    auto numbered = Numbered(kTable, slot, record.index);
    if (!numbered) return std::unexpected(numbered.error());
    return BladeItem{
        .definition = std::move(*definition),
        .model = record.weapon_model_id,
        .category = record.category,
        .durability = {record.current_dp, record.max_dp, record.current_pp,
                       record.max_pp},
        .attributes = {record.strength, record.intelligence, record.agility},
        .cost = record.cost,
        .damage_type = record.DamageType(),
        .cost_type = record.CostType(),
        .source_flags = record.ReservedBits(),
        .recovery_delay = record.recovery_delay,
        .range = record.range,
        .classes = record.classes,
        .affinities = record.affinities,
        .material = std::move(*material),
    };
  }

  [[nodiscard]] Result<GripItem> Grip(const InventoryGrip& record,
                                      std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kGrip;
    auto definition =
        Definition(kTable, slot, record.id, record.sub_id, ItemKind::kGrip);
    if (!definition) return std::unexpected(definition.error());
    auto numbered = Numbered(kTable, slot, record.index);
    if (!numbered) return std::unexpected(numbered.error());
    return GripItem{
        .definition = std::move(*definition),
        .category = record.category,
        .gem_capacity = record.gem_slots,
        .attributes = {record.strength, record.intelligence, record.agility},
        .types = record.types,
    };
  }

  [[nodiscard]] Result<ArmorItem> Armor(const InventoryArmor& record,
                                        InventoryTable table,
                                        std::size_t slot) const {
    auto definition =
        Definition(table, slot, record.id, record.sub_id, ItemKind::kShield);
    if (!definition) return std::unexpected(definition.error());
    auto material = Material(table, slot, record.material);
    if (!material) return std::unexpected(material.error());
    if (table == InventoryTable::kArmor) {
      auto numbered = Numbered(table, slot, record.index);
      if (!numbered) return std::unexpected(numbered.error());
    }
    return ArmorItem{
        .definition = std::move(*definition),
        .model = record.weapon_model_id,
        .category = record.category,
        .durability = {record.current_dp, record.max_dp, record.current_pp,
                       record.max_pp},
        .gem_capacity = record.gem_slots,
        .attributes = {record.strength, record.intelligence, record.agility},
        .types = record.types,
        .classes = record.classes,
        .affinities = record.affinities,
        .material = std::move(*material),
        .worn_limb = record.limb,
    };
  }

  [[nodiscard]] Result<GemItem> Gem(const InventoryGem& record,
                                    std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kGem;
    auto definition =
        Definition(kTable, slot, record.id, record.sub_id, ItemKind::kGem);
    if (!definition) return std::unexpected(definition.error());
    auto numbered =
        Numbered(kTable, slot, static_cast<std::uint8_t>(record.index));
    if (!numbered) return std::unexpected(numbered.error());
    return GemItem{
        .definition = std::move(*definition),
        .effects = record.gem_effects,
        .attributes = {record.strength, record.intelligence, record.agility},
        .classes = record.classes,
        .affinities = record.affinities,
    };
  }

  [[nodiscard]] Result<MiscItem> Misc(const InventoryMisc& record,
                                      std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kMisc;
    auto definition = Definition(kTable, slot, record.id, std::nullopt,
                                 ItemKind::kConsumable);
    if (!definition) return std::unexpected(definition.error());
    auto numbered = Numbered(kTable, slot, record.index);
    if (!numbered) return std::unexpected(numbered.error());
    return MiscItem{.definition = std::move(*definition),
                    .count = record.count};
  }

  [[nodiscard]] Result<WeaponItem> Weapon(const InventoryWeapon& record,
                                          std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kWeapon;
    auto numbered = Numbered(kTable, slot, record.index);
    if (!numbered) return std::unexpected(numbered.error());
    auto equipped = Equipped(kTable, slot, record.is_equipped);
    if (!equipped) return std::unexpected(equipped.error());
    auto gems = Sockets(kTable, slot, record.gems);
    if (!gems) return std::unexpected(gems.error());
    if (record.grip == 0) {
      return SlotError(m_policy_.scope, kTable, slot, "weapon has no grip");
    }
    return WeaponItem{
        .blade = static_cast<std::uint16_t>(record.blade - 1),
        .grip = static_cast<std::uint16_t>(record.grip - 1),
        .gems = *gems,
        .name = record.name,
        .equipped = *equipped,
    };
  }

  [[nodiscard]] Result<ShieldItem> Shield(const InventoryShield& record,
                                          std::size_t slot) const {
    constexpr auto kTable = InventoryTable::kShield;
    auto numbered = Numbered(kTable, slot, record.index);
    if (!numbered) return std::unexpected(numbered.error());
    auto equipped = Equipped(kTable, slot, record.is_equipped);
    if (!equipped) return std::unexpected(equipped.error());
    auto gems = Sockets(kTable, slot, record.gems);
    if (!gems) return std::unexpected(gems.error());
    auto base = Armor(record.base, kTable, slot);
    if (!base) return std::unexpected(base.error());
    return ShieldItem{
        .base = std::move(*base),
        .gems = *gems,
        .equipped = *equipped,
        .legacy_index = record.base.index,
    };
  }

  // An empty weapon or shield slot may not be equipped.
  [[nodiscard]] Result<void> Empty(InventoryTable table, std::size_t slot,
                                   unsigned equipped) const {
    if (equipped != 0) {
      return SlotError(m_policy_.scope, table, slot, "empty slot is equipped");
    }
    return {};
  }

 private:
  const Content::ItemCatalog& m_catalog_;
  const InventoryPolicy& m_policy_;
};

template <class Item, class Record, std::size_t N, class Convert>
Result<void> ImportTable(const Importer& importer, InventoryTable table,
                         const std::array<Record, N>& records,
                         std::vector<Slotted<Item>>& entries,
                         Convert&& convert) {
  for (std::size_t slot = 0; slot < N; ++slot) {
    const auto& record = records[slot];
    if (!IsOccupied(record)) {
      if constexpr (requires { record.is_equipped; }) {
        auto empty = importer.Empty(table, slot, record.is_equipped);
        if (!empty) return empty;
      }
      continue;
    }
    auto item = convert(record, slot);
    if (!item) return std::unexpected(item.error());
    entries.push_back({static_cast<std::uint16_t>(slot), std::move(*item)});
  }
  return {};
}

struct Parents {
  std::vector<unsigned> blades;
  std::vector<unsigned> grips;
  std::vector<unsigned> gems;
};

// The parent numbers the records derive from the relations: a weapon's
// 1-based slot, or a shield's with kShieldGemFlag.
Parents ParentsOf(const InventoryState& state, const InventoryPolicy& policy) {
  Parents parents{
      std::vector<unsigned>(policy.Capacity(InventoryTable::kBlade)),
      std::vector<unsigned>(policy.Capacity(InventoryTable::kGrip)),
      std::vector<unsigned>(policy.Capacity(InventoryTable::kGem)),
  };
  for (const auto& [slot, weapon] : state.weapons) {
    const unsigned parent = slot + 1U;
    parents.blades[weapon.blade] = parent;
    parents.grips[weapon.grip] = parent;
    for (const auto& gem : weapon.gems) {
      if (gem) parents.gems[*gem] = parent;
    }
  }
  for (const auto& [slot, shield] : state.shields) {
    const unsigned parent = (slot + 1U) | kShieldGemFlag;
    for (const auto& gem : shield.gems) {
      if (gem) parents.gems[*gem] = parent;
    }
  }
  return parents;
}

template <class Records>
Result<void> CheckParents(const InventoryState& state,
                          const InventoryPolicy& policy,
                          const Records& records) {
  const auto parents = ParentsOf(state, policy);
  for (const auto& [slot, blade] : state.blades) {
    if (records.blades[slot].assembled_weapon_index != parents.blades[slot]) {
      return SlotError(policy.scope, InventoryTable::kBlade, slot,
                       "parent disagrees with weapon references");
    }
  }
  for (const auto& [slot, grip] : state.grips) {
    if (records.grips[slot].assembled_weapon_index != parents.grips[slot]) {
      return SlotError(policy.scope, InventoryTable::kGrip, slot,
                       "parent disagrees with weapon references");
    }
  }
  for (const auto& [slot, gem] : state.gems) {
    if (records.gems[slot].set_item_index != parents.gems[slot]) {
      return SlotError(policy.scope, InventoryTable::kGem, slot,
                       "parent disagrees with equipment references");
    }
  }
  return {};
}

template <class Records>
Result<InventoryState> ImportTables(const Content::ItemCatalog& catalog,
                                    const InventoryPolicy& policy,
                                    const Records& records) {
  const Importer in(catalog, policy);
  InventoryState state;
  auto valid =
      ImportTable(in, InventoryTable::kWeapon, records.weapons, state.weapons,
                  [&](const auto& record, std::size_t slot) {
                    return in.Weapon(record, slot);
                  });
  if (valid) {
    valid =
        ImportTable(in, InventoryTable::kShield, records.shields, state.shields,
                    [&](const auto& record, std::size_t slot) {
                      return in.Shield(record, slot);
                    });
  }
  if (valid) {
    valid =
        ImportTable(in, InventoryTable::kBlade, records.blades, state.blades,
                    [&](const auto& record, std::size_t slot) {
                      return in.Blade(record, slot);
                    });
  }
  if (valid) {
    valid = ImportTable(in, InventoryTable::kGrip, records.grips, state.grips,
                        [&](const auto& record, std::size_t slot) {
                          return in.Grip(record, slot);
                        });
  }
  if (valid) {
    valid = ImportTable(in, InventoryTable::kArmor, records.armor, state.armor,
                        [&](const auto& record, std::size_t slot) {
                          return in.Armor(record, InventoryTable::kArmor, slot);
                        });
  }
  if (valid) {
    valid = ImportTable(in, InventoryTable::kGem, records.gems, state.gems,
                        [&](const auto& record, std::size_t slot) {
                          return in.Gem(record, slot);
                        });
  }
  if (valid) {
    valid = ImportTable(in, InventoryTable::kMisc, records.misc, state.misc,
                        [&](const auto& record, std::size_t slot) {
                          return in.Misc(record, slot);
                        });
  }
  if (valid) valid = ValidateStructure(state, policy);
  if (valid) valid = CheckParents(state, policy, records);
  if (!valid) return std::unexpected(valid.error());
  return state;
}

template <class Record, std::size_t N>
Result<Slots> ImportRows(const std::array<Record, N>& records,
                         const std::array<std::uint8_t, N>& rows,
                         InventoryTable table, OrderImport import) {
  constexpr std::string_view kScope = "inventory";
  std::array<bool, N> seen{};
  bool empty_seen = false;
  Slots result;
  for (std::size_t row = 0; row < N; ++row) {
    const unsigned reference = rows[row];
    if (reference == 0) {
      empty_seen = true;
      continue;
    }
    if (reference > N) {
      return OrderError(
          kScope, table, row,
          std::format("reference {} exceeds capacity {}", reference, N));
    }
    if (seen[reference - 1]) {
      return OrderError(kScope, table, row,
                        std::format("duplicate reference {}", reference));
    }
    seen[reference - 1] = true;
    const bool strict = import == OrderImport::kStrict;
    if (!IsOccupied(records[reference - 1])) {
      if (!strict) continue;
      return OrderError(
          kScope, table, row,
          std::format("reference {} points to an empty slot", reference));
    }
    if (strict && empty_seen) {
      return OrderError(
          kScope, table, row,
          std::format("reference {} follows an empty row", reference));
    }
    result.push_back(static_cast<std::uint16_t>(reference - 1));
  }
  return result;
}

Result<InventoryOrder> ImportOrder(const InventoryContents& records,
                                   const InventoryIndices& rows,
                                   OrderImport import) {
  InventoryOrder order;
  Result<void> valid;
  const auto take = [&](const auto& items, const auto& indices,
                        InventoryTable table) {
    if (!valid) return;
    auto imported = ImportRows(items, indices, table, import);
    if (!imported) {
      valid = std::unexpected(imported.error());
      return;
    }
    order.Rows(table) = std::move(*imported);
  };
  take(records.weapons, rows.weapons, InventoryTable::kWeapon);
  take(records.shields, rows.shields, InventoryTable::kShield);
  take(records.blades, rows.blades, InventoryTable::kBlade);
  take(records.grips, rows.grips, InventoryTable::kGrip);
  take(records.armor, rows.armor, InventoryTable::kArmor);
  take(records.gems, rows.gems, InventoryTable::kGem);
  take(records.misc, rows.misc, InventoryTable::kMisc);
  if (!valid) return std::unexpected(valid.error());
  return order;
}

Result<void> CheckRecordAttributes(const Attributes& attributes,
                                   std::string_view scope, InventoryTable table,
                                   std::uint16_t slot) {
  for (const auto& [name, value] :
       {std::pair{"strength", attributes.strength},
        std::pair{"intelligence", attributes.intelligence},
        std::pair{"agility", attributes.agility}}) {
    if (!std::in_range<std::int8_t>(value)) {
      return SlotError(
          scope, table, slot,
          std::format("{} {} exceeds legacy signed-byte storage", name, value));
    }
  }
  return {};
}

Result<void> CheckRecordRepresentation(const InventoryState& state,
                                       const InventoryPolicy& policy,
                                       const Content::ItemCatalog& catalog) {
  Result<void> valid;
  ForEachTable(state, [&](InventoryTable table, const auto& entries) {
    for (const auto& entry : entries) {
      if (!valid) return;
      if (const auto* id = DefinitionOf(entry.item); id != nullptr) {
        const auto* definition = Resolve(catalog, *id);
        if (definition == nullptr || !definition->legacy_id) {
          valid = SlotError(
              policy.scope, table, entry.slot,
              std::format("item '{}' has no legacy save representation", *id));
          return;
        }
        if (!definition->model.empty() && !catalog.OriginalModel(*id)) {
          valid = SlotError(
              policy.scope, table, entry.slot,
              std::format("model '{}' has no legacy save representation",
                          definition->model));
          return;
        }
      }
      if (const auto* material = MaterialOf(entry.item);
          material != nullptr &&
          std::ranges::find(Content::kMaterialIds, *material) ==
              Content::kMaterialIds.end()) {
        valid = SlotError(policy.scope, table, entry.slot,
                          "material has no legacy save representation");
        return;
      }
      if constexpr (requires { entry.item.attributes; }) {
        valid = CheckRecordAttributes(entry.item.attributes, policy.scope,
                                      table, entry.slot);
      } else if constexpr (requires { entry.item.base.attributes; }) {
        valid = CheckRecordAttributes(entry.item.base.attributes, policy.scope,
                                      table, entry.slot);
      }
    }
  });
  if (!valid) return valid;
  for (const auto& entry : state.shields) {
    for (const auto& socket : entry.item.gems) {
      if (socket && *socket >= kShieldGemSlotMask) {
        return SlotError(policy.scope, InventoryTable::kShield, entry.slot,
                         "gem slot exceeds the legacy shield reference");
      }
    }
  }
  return valid;
}

std::uint32_t LegacyId(const Content::ItemCatalog& catalog,
                       std::string_view id) {
  const auto* definition = Resolve(catalog, id);
  if (definition == nullptr || !definition->legacy_id) {
    throw std::logic_error("validated item has no legacy save representation");
  }
  return *definition->legacy_id;
}

InventoryArmor ArmorRecord(const ArmorItem& item,
                           const Content::ItemCatalog& catalog,
                           std::uint8_t index) {
  const auto id = LegacyId(catalog, item.definition);
  return InventoryArmor{
      .id = static_cast<std::uint8_t>(id),
      .sub_id = static_cast<std::uint8_t>(id - SubIdBase(ItemKind::kShield)),
      .weapon_model_id =
          catalog.OriginalModel(item.definition).value_or(item.model),
      .category = item.category,
      .max_dp = item.durability.max_dp,
      .max_pp = item.durability.max_pp,
      .current_dp = item.durability.dp,
      .current_pp = item.durability.pp,
      .gem_slots = item.gem_capacity,
      .strength = static_cast<std::int8_t>(item.attributes.strength),
      .intelligence = static_cast<std::int8_t>(item.attributes.intelligence),
      .agility = static_cast<std::int8_t>(item.attributes.agility),
      .types = item.types,
      .classes = item.classes,
      .affinities = item.affinities,
      .material = MaterialIndex(item.material),
      .limb = item.worn_limb,
      .index = index,
  };
}

std::uint8_t SocketRecord(const std::optional<std::uint16_t>& gem) {
  return gem ? static_cast<std::uint8_t>(*gem + 1) : std::uint8_t{0};
}

InventoryBlade BladeRecord(const BladeItem& blade,
                           const Content::ItemCatalog& catalog, unsigned parent,
                           std::uint16_t slot) {
  const auto id = LegacyId(catalog, blade.definition);
  InventoryBlade record{
      .id = static_cast<std::uint8_t>(id),
      .sub_id = static_cast<std::uint8_t>(id - SubIdBase(ItemKind::kBlade)),
      .weapon_model_id =
          catalog.OriginalModel(blade.definition).value_or(blade.model),
      .category = blade.category,
      .max_dp = blade.durability.max_dp,
      .max_pp = blade.durability.max_pp,
      .current_dp = blade.durability.dp,
      .current_pp = blade.durability.pp,
      .strength = static_cast<std::int8_t>(blade.attributes.strength),
      .intelligence = static_cast<std::int8_t>(blade.attributes.intelligence),
      .agility = static_cast<std::int8_t>(blade.attributes.agility),
      .cost = blade.cost,
      .recovery_delay = blade.recovery_delay,
      .range = blade.range,
      .classes = blade.classes,
      .affinities = blade.affinities,
      .material = MaterialIndex(blade.material),
      .assembled_weapon_index = static_cast<std::uint8_t>(parent),
      .index = static_cast<std::uint8_t>(slot + 1),
  };
  record.SetDamageType(blade.damage_type);
  record.SetCostType(blade.cost_type);
  record.SetReservedBits(blade.source_flags);
  return record;
}

InventoryGrip GripRecord(const GripItem& grip,
                         const Content::ItemCatalog& catalog, unsigned parent,
                         std::uint16_t slot) {
  const auto id = LegacyId(catalog, grip.definition);
  return InventoryGrip{
      .id = static_cast<std::uint16_t>(id),
      .sub_id = static_cast<std::uint8_t>(id - SubIdBase(ItemKind::kGrip)),
      .category = grip.category,
      .gem_slots = grip.gem_capacity,
      .strength = static_cast<std::int8_t>(grip.attributes.strength),
      .intelligence = static_cast<std::int8_t>(grip.attributes.intelligence),
      .agility = static_cast<std::int8_t>(grip.attributes.agility),
      .types = grip.types,
      .assembled_weapon_index = static_cast<std::uint16_t>(parent),
      .index = static_cast<std::uint16_t>(slot + 1),
  };
}

InventoryGem GemRecord(const GemItem& gem, const Content::ItemCatalog& catalog,
                       unsigned parent, std::uint16_t slot) {
  const auto id = LegacyId(catalog, gem.definition);
  return InventoryGem{
      .id = static_cast<std::uint16_t>(id),
      .sub_id = static_cast<std::uint8_t>(id - SubIdBase(ItemKind::kGem)),
      .gem_effects = gem.effects,
      .strength = static_cast<std::int8_t>(gem.attributes.strength),
      .intelligence = static_cast<std::int8_t>(gem.attributes.intelligence),
      .agility = static_cast<std::int8_t>(gem.attributes.agility),
      .classes = gem.classes,
      .affinities = gem.affinities,
      .set_item_index = static_cast<std::uint16_t>(parent),
      .index = static_cast<std::int16_t>(slot + 1),
  };
}

// A carried inventory's empty slots keep their 1-based number, as the game's
// slot reset leaves them; the container's are zero, as its copy leaves them.
template <class Records>
void NumberEmptySlots(Records& records) {
  const auto number = [](auto& table) {
    for (std::size_t slot = 0; slot < table.size(); ++slot) {
      table[slot].index = static_cast<decltype(table[slot].index)>(slot + 1);
    }
  };
  number(records.weapons);
  number(records.shields);
  number(records.blades);
  number(records.grips);
  number(records.armor);
  number(records.gems);
  number(records.misc);
}

// Writes `state` over `records`.
template <class Records>
void Export(const InventoryState& state, const InventoryPolicy& policy,
            const Content::ItemCatalog& catalog, Records& records) {
  records = {};
  if (policy.carried) NumberEmptySlots(records);
  const auto parents = ParentsOf(state, policy);
  for (const auto& [slot, weapon] : state.weapons) {
    auto& record = records.weapons[slot];
    record.index = static_cast<std::uint8_t>(slot + 1);
    record.blade = static_cast<std::uint8_t>(weapon.blade + 1);
    record.grip = static_cast<std::uint8_t>(weapon.grip + 1);
    record.is_equipped = weapon.equipped ? 1 : 0;
    for (std::size_t socket = 0; socket < weapon.gems.size(); ++socket) {
      record.gems[socket] = SocketRecord(weapon.gems[socket]);
    }
    record.name = weapon.name;
  }
  for (const auto& [slot, shield] : state.shields) {
    auto& record = records.shields[slot];
    record.index = static_cast<std::uint8_t>(slot + 1);
    record.is_equipped = shield.equipped ? 1 : 0;
    record.base = ArmorRecord(shield.base, catalog, shield.legacy_index);
    for (std::size_t socket = 0; socket < shield.gems.size(); ++socket) {
      record.gems[socket] = SocketRecord(shield.gems[socket]);
    }
  }
  for (const auto& [slot, blade] : state.blades) {
    records.blades[slot] =
        BladeRecord(blade, catalog, parents.blades[slot], slot);
  }
  for (const auto& [slot, grip] : state.grips) {
    records.grips[slot] = GripRecord(grip, catalog, parents.grips[slot], slot);
  }
  for (const auto& [slot, armor] : state.armor) {
    records.armor[slot] =
        ArmorRecord(armor, catalog, static_cast<std::uint8_t>(slot + 1));
  }
  for (const auto& [slot, gem] : state.gems) {
    records.gems[slot] = GemRecord(gem, catalog, parents.gems[slot], slot);
  }
  for (const auto& [slot, item] : state.misc) {
    records.misc[slot] = InventoryMisc{
        .id = static_cast<std::uint16_t>(LegacyId(catalog, item.definition)),
        .count = item.count,
        .index = static_cast<std::uint8_t>(slot + 1),
    };
  }
}

template <class Indices>
void ExportOrder(const InventoryOrder& order, Indices& rows) {
  const auto write = [](const Slots& slots, auto& target) {
    for (std::size_t row = 0; row < slots.size(); ++row) {
      target[row] = static_cast<std::uint8_t>(slots[row] + 1);
    }
  };
  write(order.weapons, rows.weapons);
  write(order.shields, rows.shields);
  write(order.blades, rows.blades);
  write(order.grips, rows.grips);
  write(order.armor, rows.armor);
  write(order.gems, rows.gems);
  write(order.misc, rows.misc);
}
}  // namespace

std::string_view InventoryTableName(InventoryTable table) {
  switch (table) {
    case InventoryTable::kWeapon:
      return "weapons";
    case InventoryTable::kShield:
      return "shields";
    case InventoryTable::kBlade:
      return "blades";
    case InventoryTable::kGrip:
      return "grips";
    case InventoryTable::kArmor:
      return "armor";
    case InventoryTable::kGem:
      return "gems";
    case InventoryTable::kMisc:
      return "misc";
  }
  return "unknown";
}

namespace {
template <class Order>
auto& RowsOf(Order& order, InventoryTable table) {
  switch (table) {
    case InventoryTable::kWeapon:
      return order.weapons;
    case InventoryTable::kShield:
      return order.shields;
    case InventoryTable::kBlade:
      return order.blades;
    case InventoryTable::kGrip:
      return order.grips;
    case InventoryTable::kArmor:
      return order.armor;
    case InventoryTable::kGem:
      return order.gems;
    case InventoryTable::kMisc:
      break;
  }
  return order.misc;
}
}  // namespace

std::vector<std::uint16_t>& InventoryOrder::Rows(InventoryTable table) {
  return RowsOf(*this, table);
}

const std::vector<std::uint16_t>& InventoryOrder::Rows(
    InventoryTable table) const {
  return RowsOf(*this, table);
}

std::expected<void, std::string> ValidateStructure(
    const InventoryState& state, const InventoryPolicy& policy) {
  Result<void> valid;
  ForEachTable(state, [&](InventoryTable /*table*/, const auto& entries) {
    if (valid) valid = CheckEntries(entries, policy);
  });
  if (valid) valid = CheckParts(state, policy);
  if (valid) valid = CheckEquipment(state, policy);
  if (valid) valid = CheckOrder(state, policy);
  return valid;
}

InventoryModel::InventoryModel(Catalog catalog, const InventoryPolicy& policy,
                               InventoryState state)
    : m_catalog_(std::move(catalog)),
      m_policy_(policy),
      m_state_(std::move(state)),
      m_owner_(NextOwner()) {
  for (const auto table : kTables) {
    m_generations_[Index(table)].assign(policy.Capacity(table), 1);
  }
}

InventoryModel::InventoryModel(const InventoryModel& other)
    : InventoryModel(other.m_catalog_, other.m_policy_, other.m_state_) {
  m_generations_ = other.m_generations_;
}

InventoryModel& InventoryModel::operator=(const InventoryModel& other) {
  if (this != &other) {
    m_catalog_ = other.m_catalog_;
    m_policy_ = other.m_policy_;
    m_state_ = other.m_state_;
    m_generations_ = other.m_generations_;
    m_owner_ = NextOwner();
  }
  return *this;
}

InventoryModel::Result<InventoryModel> InventoryModel::Create(
    Catalog catalog, const InventoryPolicy& policy) {
  return FromState(std::move(catalog), policy, {});
}

InventoryModel::Result<InventoryModel> InventoryModel::FromState(
    Catalog catalog, const InventoryPolicy& policy, InventoryState state) {
  if (!catalog) return std::unexpected("the item catalog is unavailable");
  auto valid = Validate(state, policy, *catalog);
  if (!valid) return std::unexpected(valid.error());
  return InventoryModel(std::move(catalog), policy, std::move(state));
}

InventoryModel::Result<InventoryModel> InventoryModel::FromRecords(
    Catalog catalog, const InventoryContents& items,
    const InventoryIndices& order, OrderImport import) {
  if (!catalog) return std::unexpected("the item catalog is unavailable");
  auto state = ImportTables(*catalog, kCarriedPolicy, items);
  if (!state) return std::unexpected(state.error());
  auto rows = ImportOrder(items, order, import);
  if (!rows) return std::unexpected(rows.error());
  state->order = std::move(*rows);
  return FromState(std::move(catalog), kCarriedPolicy, std::move(*state));
}

InventoryModel::Result<InventoryModel> InventoryModel::FromRecords(
    Catalog catalog, const ContainerData& items) {
  if (!catalog) return std::unexpected("the item catalog is unavailable");
  auto state = ImportTables(*catalog, kStoragePolicy, items);
  if (!state) return std::unexpected(state.error());
  return FromState(std::move(catalog), kStoragePolicy, std::move(*state));
}

InventoryModel::Result<InventoryRecords> InventoryModel::ToInventoryRecords()
    const {
  if (m_policy_ != kCarriedPolicy) {
    return std::unexpected(
        std::format("{} is not the carried inventory", m_policy_.scope));
  }
  InventoryRecords records;
  const auto exact =
      CheckRecordRepresentation(m_state_, m_policy_, *m_catalog_);
  if (!exact) return std::unexpected(exact.error());
  Export(m_state_, m_policy_, *m_catalog_, records.items);
  ExportOrder(m_state_.order, records.order);
  return records;
}

InventoryModel::Result<ContainerData> InventoryModel::ToContainerRecords()
    const {
  if (m_policy_ != kStoragePolicy) {
    return std::unexpected(
        std::format("{} is not the storage container", m_policy_.scope));
  }
  ContainerData records;
  const auto exact =
      CheckRecordRepresentation(m_state_, m_policy_, *m_catalog_);
  if (!exact) return std::unexpected(exact.error());
  Export(m_state_, m_policy_, *m_catalog_, records);
  return records;
}

ItemHandle InventoryModel::MakeHandle(InventoryTable table,
                                      std::uint16_t slot) const {
  return {table, slot, m_generations_[Index(table)][slot], m_owner_};
}

std::optional<ItemHandle> InventoryModel::HandleAt(InventoryTable table,
                                                   std::size_t slot) const {
  if (static_cast<std::size_t>(table) >= kInventoryTableCount ||
      slot >= m_policy_.Capacity(table)) {
    return std::nullopt;
  }
  const auto native_slot = static_cast<std::uint16_t>(slot);
  if (!Holds(m_state_, table, native_slot)) return std::nullopt;
  return MakeHandle(table, native_slot);
}

InventoryModel::Result<void> InventoryModel::Check(ItemHandle handle) const {
  const auto valid = CheckTable(handle.table, m_policy_.scope);
  if (!valid) return valid;
  if (handle.owner != m_owner_) {
    return HandleError(m_policy_.scope, handle,
                       "the handle belongs to another inventory");
  }
  const auto& generations = m_generations_[Index(handle.table)];
  if (handle.slot >= generations.size() ||
      generations[handle.slot] != handle.generation ||
      !Holds(m_state_, handle.table, handle.slot)) {
    return HandleError(m_policy_.scope, handle, "stale item handle");
  }
  return {};
}

const WeaponItem* InventoryModel::Weapon(ItemHandle handle) const {
  return Check(handle) ? LookupIn<WeaponItem>(m_state_, handle) : nullptr;
}
const ShieldItem* InventoryModel::Shield(ItemHandle handle) const {
  return Check(handle) ? LookupIn<ShieldItem>(m_state_, handle) : nullptr;
}
const BladeItem* InventoryModel::Blade(ItemHandle handle) const {
  return Check(handle) ? LookupIn<BladeItem>(m_state_, handle) : nullptr;
}
const GripItem* InventoryModel::Grip(ItemHandle handle) const {
  return Check(handle) ? LookupIn<GripItem>(m_state_, handle) : nullptr;
}
const ArmorItem* InventoryModel::Armor(ItemHandle handle) const {
  return Check(handle) ? LookupIn<ArmorItem>(m_state_, handle) : nullptr;
}
const GemItem* InventoryModel::Gem(ItemHandle handle) const {
  return Check(handle) ? LookupIn<GemItem>(m_state_, handle) : nullptr;
}
const MiscItem* InventoryModel::Misc(ItemHandle handle) const {
  return Check(handle) ? LookupIn<MiscItem>(m_state_, handle) : nullptr;
}

InventoryModel::Result<std::optional<ItemHandle>> InventoryModel::Parent(
    ItemHandle part) const {
  const auto valid = Check(part);
  if (!valid) return std::unexpected(valid.error());
  for (const auto& weapon : m_state_.weapons) {
    if ((part.table == InventoryTable::kBlade &&
         weapon.item.blade == part.slot) ||
        (part.table == InventoryTable::kGrip &&
         weapon.item.grip == part.slot) ||
        (part.table == InventoryTable::kGem &&
         std::ranges::find(weapon.item.gems, part.slot) !=
             weapon.item.gems.end())) {
      return HandleAt(InventoryTable::kWeapon, weapon.slot);
    }
  }
  if (part.table == InventoryTable::kGem) {
    for (const auto& shield : m_state_.shields) {
      if (std::ranges::find(shield.item.gems, part.slot) !=
          shield.item.gems.end()) {
        return HandleAt(InventoryTable::kShield, shield.slot);
      }
    }
  }
  return std::nullopt;
}

InventoryModel::Result<void> InventoryModel::Commit(InventoryState next) {
  auto valid = Validate(next, m_policy_, *m_catalog_);
  if (!valid) return valid;
  const auto before = Occupied(m_state_, m_policy_);
  const auto after = Occupied(next, m_policy_);
  for (std::size_t table = 0; table < kInventoryTableCount; ++table) {
    for (std::size_t slot = 0; slot < before[table].size(); ++slot) {
      if (before[table][slot] && !after[table][slot]) {
        ++m_generations_[table][slot];
      }
    }
  }
  m_state_ = std::move(next);
  return {};
}

namespace {
// Drops list rows whose slot no longer holds an item.
void PruneOrder(InventoryState& state, const InventoryPolicy& policy) {
  const auto occupied = Occupied(state, policy);
  for (const auto table : kTables) {
    const auto& slots = occupied[Index(table)];
    std::erase_if(state.order.Rows(table), [&](std::uint16_t slot) {
      return slot >= slots.size() || !slots[slot];
    });
  }
}

// Places `gems` in the gem table and returns their slots as sockets.
Result<GemSockets> PlaceGems(InventoryState& next,
                             const InventoryPolicy& policy,
                             std::vector<GemItem> gems) {
  GemSockets sockets{};
  if (gems.size() > sockets.size()) {
    return std::unexpected(std::format("{}.gems: {} gems exceed {} sockets",
                                       policy.scope, gems.size(),
                                       sockets.size()));
  }
  for (std::size_t socket = 0; socket < gems.size(); ++socket) {
    auto slot = Insert(next.gems, policy, std::move(gems[socket]));
    if (!slot) return std::unexpected(slot.error());
    sockets[socket] = *slot;
  }
  return sockets;
}
}  // namespace

template <class T>
InventoryModel::Result<ItemHandle> InventoryModel::AddItem(T item) {
  auto next = m_state_;
  auto slot = Insert(TableOf<T>(next), m_policy_, std::move(item));
  if (!slot) return std::unexpected(slot.error());
  auto committed = Commit(std::move(next));
  if (!committed) return std::unexpected(committed.error());
  return MakeHandle(kTableOf<T>, *slot);
}

InventoryModel::Result<ItemHandle> InventoryModel::Add(BladeItem item) {
  return AddItem(std::move(item));
}
InventoryModel::Result<ItemHandle> InventoryModel::Add(GripItem item) {
  return AddItem(std::move(item));
}
InventoryModel::Result<ItemHandle> InventoryModel::Add(ArmorItem item) {
  return AddItem(std::move(item));
}
InventoryModel::Result<ItemHandle> InventoryModel::Add(GemItem item) {
  return AddItem(std::move(item));
}
InventoryModel::Result<ItemHandle> InventoryModel::Add(MiscItem item) {
  return AddItem(std::move(item));
}

InventoryModel::Result<ItemHandle> InventoryModel::Deliver(
    WeaponDelivery delivery) {
  if (delivery.gems.size() > kWeaponGemCount) {
    return std::unexpected("weapon delivery exceeds its gem sockets");
  }
  auto next = m_state_;
  auto blade = Insert(next.blades, m_policy_, std::move(delivery.blade));
  if (!blade) return std::unexpected(blade.error());
  auto grip = Insert(next.grips, m_policy_, std::move(delivery.grip));
  if (!grip) return std::unexpected(grip.error());
  std::vector<GemItem> present;
  for (auto& gem : delivery.gems) {
    if (gem) present.push_back(std::move(*gem));
  }
  const auto placed = PlaceGems(next, m_policy_, std::move(present));
  if (!placed) return std::unexpected(placed.error());
  GemSockets gems{};
  std::size_t component = 0;
  for (std::size_t socket = 0; socket < delivery.gems.size(); ++socket) {
    if (delivery.gems[socket]) gems[socket] = (*placed)[component++];
  }
  auto weapon = Insert(
      next.weapons, m_policy_,
      WeaponItem{
          .blade = *blade, .grip = *grip, .gems = gems, .name = delivery.name});
  if (!weapon) return std::unexpected(weapon.error());
  auto committed = Commit(std::move(next));
  if (!committed) return std::unexpected(committed.error());
  return MakeHandle(InventoryTable::kWeapon, *weapon);
}

InventoryModel::Result<ItemHandle> InventoryModel::Deliver(
    ShieldDelivery delivery) {
  if (delivery.gems.size() > kWeaponGemCount) {
    return std::unexpected("shield delivery exceeds its gem sockets");
  }
  auto next = m_state_;
  std::vector<GemItem> present;
  for (auto& gem : delivery.gems) {
    if (gem) present.push_back(std::move(*gem));
  }
  const auto placed = PlaceGems(next, m_policy_, std::move(present));
  if (!placed) return std::unexpected(placed.error());
  GemSockets gems{};
  std::size_t component = 0;
  for (std::size_t socket = 0; socket < delivery.gems.size(); ++socket) {
    if (delivery.gems[socket]) gems[socket] = (*placed)[component++];
  }
  auto shield =
      Insert(next.shields, m_policy_,
             ShieldItem{.base = std::move(delivery.base), .gems = gems});
  if (!shield) return std::unexpected(shield.error());
  auto committed = Commit(std::move(next));
  if (!committed) return std::unexpected(committed.error());
  return MakeHandle(InventoryTable::kShield, *shield);
}

InventoryModel::Result<void> InventoryModel::RequireKind(
    ItemHandle handle, InventoryTable table) const {
  const auto valid = Check(handle);
  if (!valid) return valid;
  if (handle.table != table) {
    return HandleError(
        m_policy_.scope, handle,
        std::format("expected the {} table", InventoryTableName(table)));
  }
  return {};
}

InventoryModel::Result<GemSockets> InventoryModel::ResolveGems(
    const GemHandles& gems) const {
  GemSockets sockets{};
  if (gems.size() > sockets.size()) {
    return std::unexpected(std::format("{}.gems: {} sockets exceed {}",
                                       m_policy_.scope, gems.size(),
                                       sockets.size()));
  }
  for (std::size_t socket = 0; socket < gems.size(); ++socket) {
    const auto& gem = gems[socket];
    if (!gem) continue;
    const auto valid = RequireKind(*gem, InventoryTable::kGem);
    if (!valid) return std::unexpected(valid.error());
    sockets[socket] = gem->slot;
  }
  return sockets;
}

InventoryModel::Result<ItemHandle> InventoryModel::Assemble(
    const WeaponAssembly& assembly, std::optional<ItemHandle> replacing) {
  auto valid = RequireKind(assembly.blade, InventoryTable::kBlade);
  if (valid) valid = RequireKind(assembly.grip, InventoryTable::kGrip);
  if (valid && replacing) {
    valid = RequireKind(*replacing, InventoryTable::kWeapon);
  }
  if (!valid) return std::unexpected(valid.error());
  const auto gems = ResolveGems(assembly.gems);
  if (!gems) return std::unexpected(gems.error());
  const WeaponItem weapon{.blade = assembly.blade.slot,
                          .grip = assembly.grip.slot,
                          .gems = *gems,
                          .name = assembly.name};
  if (replacing && *ItemAt(m_state_.weapons, replacing->slot) == weapon) {
    return *replacing;
  }
  auto next = m_state_;
  std::uint16_t slot = 0;
  if (replacing) {
    slot = replacing->slot;
    *ItemAt(next.weapons, slot) = weapon;
  } else {
    const auto placed = Insert(next.weapons, m_policy_, weapon);
    if (!placed) return std::unexpected(placed.error());
    slot = *placed;
  }
  const auto committed = Commit(std::move(next));
  if (!committed) return std::unexpected(committed.error());
  return MakeHandle(InventoryTable::kWeapon, slot);
}

InventoryModel::Result<void> InventoryModel::Disassemble(ItemHandle weapon) {
  const auto valid = RequireKind(weapon, InventoryTable::kWeapon);
  if (!valid) return valid;
  auto next = m_state_;
  EraseSlots(next.weapons, {weapon.slot});
  PruneOrder(next, m_policy_);
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::SetGems(ItemHandle equipment,
                                                     const GemHandles& gems) {
  const auto valid = Check(equipment);
  if (!valid) return valid;
  if (equipment.table != InventoryTable::kWeapon &&
      equipment.table != InventoryTable::kShield) {
    return HandleError(m_policy_.scope, equipment,
                       "only a weapon or shield has gem sockets");
  }
  const auto sockets = ResolveGems(gems);
  if (!sockets) return std::unexpected(sockets.error());
  auto next = m_state_;
  if (equipment.table == InventoryTable::kWeapon) {
    ItemAt(next.weapons, equipment.slot)->gems = *sockets;
  } else {
    ItemAt(next.shields, equipment.slot)->gems = *sockets;
  }
  return Commit(std::move(next));
}

InventoryModel::Result<GemHandles> InventoryModel::CopyGems(
    const InventoryState& source, const GemSockets& gems) {
  GemHandles copied;
  copied.reserve(gems.size());
  for (const auto& slot : gems) {
    if (!slot) {
      copied.push_back(std::nullopt);
      continue;
    }
    const auto gem = Add(*ItemAt(source.gems, *slot));
    if (!gem) return std::unexpected(gem.error());
    copied.push_back(*gem);
  }
  return copied;
}

InventoryModel::Result<ItemHandle> InventoryModel::ReceiveMisc(MiscItem item) {
  Slots order;
  if (m_policy_.carried) {
    const auto rebuilt = RebuildOrder(InventoryTable::kMisc);
    if (!rebuilt) return std::unexpected(rebuilt.error());
    order = m_state_.order.misc;
  } else {
    for (const auto& entry : m_state_.misc) order.push_back(entry.slot);
  }
  using Count = decltype(item.count);
  std::uint64_t remaining = item.count;
  std::optional<std::uint16_t> first;
  for (const auto slot : order) {
    auto& stack = *ItemAt(m_state_.misc, slot);
    if (stack.definition != item.definition) continue;
    const auto total = remaining + stack.count;
    const auto stored =
        std::min<std::uint64_t>(total, Inventory::kMiscStackLimit);
    if (!first && stored != stack.count) first = slot;
    stack.count = static_cast<Count>(stored);
    remaining = total - stored;
  }
  if (remaining == 0) {
    if (!first) {
      return std::unexpected(
          std::format("{}: no stack received the misc item", m_policy_.scope));
    }
    return MakeHandle(InventoryTable::kMisc, *first);
  }
  if (remaining > std::numeric_limits<Count>::max()) {
    return std::unexpected(
        std::format("{}: misc remainder {} exceeds instance count storage",
                    m_policy_.scope, remaining));
  }
  item.count = static_cast<Count>(remaining);
  return Add(std::move(item));
}

InventoryModel::Result<ItemHandle> InventoryModel::CopyInstance(
    const InventoryModel& source, ItemHandle handle) {
  const auto& state = source.m_state_;
  switch (handle.table) {
    case InventoryTable::kBlade:
      return Add(*ItemAt(state.blades, handle.slot));
    case InventoryTable::kGrip:
      return Add(*ItemAt(state.grips, handle.slot));
    case InventoryTable::kArmor:
      return Add(*ItemAt(state.armor, handle.slot));
    case InventoryTable::kGem:
      return Add(*ItemAt(state.gems, handle.slot));
    case InventoryTable::kMisc:
      return ReceiveMisc(*ItemAt(state.misc, handle.slot));
    case InventoryTable::kWeapon: {
      const auto& weapon = *ItemAt(state.weapons, handle.slot);
      const auto copied =
          Deliver(WeaponDelivery{.blade = *ItemAt(state.blades, weapon.blade),
                                 .grip = *ItemAt(state.grips, weapon.grip),
                                 .gems = {},
                                 .name = weapon.name});
      if (!copied) return copied;
      const auto gems = CopyGems(state, weapon.gems);
      if (!gems) return std::unexpected(gems.error());
      const auto socketed = SetGems(*copied, *gems);
      if (!socketed) return std::unexpected(socketed.error());
      return copied;
    }
    case InventoryTable::kShield: {
      const auto& shield = *ItemAt(state.shields, handle.slot);
      const auto copied =
          Deliver(ShieldDelivery{.base = shield.base, .gems = {}});
      if (!copied) return copied;
      const auto gems = CopyGems(state, shield.gems);
      if (!gems) return std::unexpected(gems.error());
      const auto socketed = SetGems(*copied, *gems);
      if (!socketed) return std::unexpected(socketed.error());
      ItemAt(m_state_.shields, copied->slot)->legacy_index =
          shield.legacy_index;
      return copied;
    }
  }
  return std::unexpected("invalid inventory table");
}

void InventoryModel::ApplyPrepared(InventoryModel&& prepared) noexcept {
  static_assert(std::is_nothrow_move_assignable_v<InventoryState>);
  static_assert(std::is_nothrow_move_assignable_v<decltype(m_generations_)>);
  m_state_ = std::move(prepared.m_state_);
  m_generations_ = std::move(prepared.m_generations_);
}

InventoryModel::Result<ItemHandle> InventoryModel::CopyFrom(
    const InventoryModel& source, ItemHandle handle) {
  const auto valid = source.Check(handle);
  if (!valid) return std::unexpected(valid.error());
  auto prepared = *this;
  const auto copied = prepared.CopyInstance(source, handle);
  if (!copied) return std::unexpected(copied.error());
  const auto accepted = Validate(prepared.m_state_, m_policy_, *m_catalog_);
  if (!accepted) return std::unexpected(accepted.error());
  ApplyPrepared(std::move(prepared));
  return MakeHandle(copied->table, copied->slot);
}

InventoryModel::Result<ItemHandle> InventoryModel::TransferFrom(
    InventoryModel& source, ItemHandle handle) {
  if (&source == this) {
    return std::unexpected("source and target are the same inventory");
  }
  const auto valid = source.Check(handle);
  if (!valid) return std::unexpected(valid.error());
  auto prepared_source = source;
  auto prepared_target = *this;
  const auto staged = prepared_source.MakeHandle(handle.table, handle.slot);
  const auto copied = prepared_target.CopyInstance(prepared_source, staged);
  if (!copied) return std::unexpected(copied.error());
  const auto removed = prepared_source.Remove(staged);
  if (!removed) return std::unexpected(removed.error());
  const auto accepted =
      Validate(prepared_target.m_state_, m_policy_, *m_catalog_);
  if (!accepted) return std::unexpected(accepted.error());
  source.ApplyPrepared(std::move(prepared_source));
  ApplyPrepared(std::move(prepared_target));
  return MakeHandle(copied->table, copied->slot);
}

InventoryModel::Result<void> InventoryModel::DetachCombinationIngredient(
    ItemHandle handle) {
  if (handle.table == InventoryTable::kBlade) {
    const auto owner =
        std::ranges::find(m_state_.weapons, handle.slot,
                          [](const auto& entry) { return entry.item.blade; });
    if (owner != m_state_.weapons.end()) {
      return Disassemble(MakeHandle(InventoryTable::kWeapon, owner->slot));
    }
  } else if (handle.table == InventoryTable::kShield) {
    return SetGems(handle, {});
  }
  return {};
}

template <class T>
InventoryModel::Result<ItemHandle> InventoryModel::CombineItems(
    ItemHandle first, ItemHandle second, T result) {
  constexpr auto kTable = kTableOf<T>;
  auto valid = RequireKind(first, kTable);
  if (valid) valid = RequireKind(second, kTable);
  if (!valid) return std::unexpected(valid.error());
  if (first.slot == second.slot) {
    return std::unexpected("combination needs two distinct ingredients");
  }
  if constexpr (std::is_same_v<T, ArmorItem>) result.worn_limb = kNotWorn;
  const auto order = m_state_.order.Rows(kTable);
  auto prepared = *this;
  const auto left = prepared.MakeHandle(kTable, first.slot);
  const auto right = prepared.MakeHandle(kTable, second.slot);
  valid = prepared.DetachCombinationIngredient(left);
  if (valid) valid = prepared.DetachCombinationIngredient(right);
  if (valid) valid = prepared.Remove(left);
  if (valid) valid = prepared.Remove(right);
  if (!valid) return std::unexpected(valid.error());
  auto& table = TableOf<T>(prepared.m_state_);
  const auto at =
      std::ranges::lower_bound(table, first.slot, {}, &Slotted<T>::slot);
  table.insert(at, Slotted<T>{first.slot, std::move(result)});
  prepared.m_state_.order.Rows(kTable) = order;
  PruneOrder(prepared.m_state_, m_policy_);
  if (m_policy_.carried) valid = prepared.RebuildOrder(kTable);
  if (valid) valid = Validate(prepared.m_state_, m_policy_, *m_catalog_);
  if (!valid) return std::unexpected(valid.error());
  ApplyPrepared(std::move(prepared));
  return MakeHandle(kTable, first.slot);
}

InventoryModel::Result<ItemHandle> InventoryModel::Combine(ItemHandle first,
                                                           ItemHandle second,
                                                           BladeItem result) {
  return CombineItems(first, second, std::move(result));
}

InventoryModel::Result<ItemHandle> InventoryModel::Combine(ItemHandle first,
                                                           ItemHandle second,
                                                           ArmorItem result) {
  const auto valid = Check(first);
  if (!valid) return std::unexpected(valid.error());
  if (first.table == InventoryTable::kShield) {
    return CombineItems(
        first, second,
        ShieldItem{.base = std::move(result),
                   .legacy_index =
                       ItemAt(m_state_.shields, first.slot)->legacy_index});
  }
  return CombineItems(first, second, std::move(result));
}

InventoryModel::Result<void> InventoryModel::Remove(ItemHandle handle) {
  auto valid = Check(handle);
  if (!valid) return valid;
  auto next = m_state_;
  switch (handle.table) {
    case InventoryTable::kWeapon: {
      const auto& weapon = *ItemAt(next.weapons, handle.slot);
      Slots gems;
      AddSocketed(gems, weapon.gems);
      EraseSlots(next.blades, {weapon.blade});
      EraseSlots(next.grips, {weapon.grip});
      EraseSlots(next.gems, gems);
      EraseSlots(next.weapons, {handle.slot});
      break;
    }
    case InventoryTable::kShield: {
      Slots gems;
      AddSocketed(gems, ItemAt(next.shields, handle.slot)->gems);
      EraseSlots(next.gems, gems);
      EraseSlots(next.shields, {handle.slot});
      break;
    }
    case InventoryTable::kBlade:
    case InventoryTable::kGrip:
    case InventoryTable::kGem:
      if (const auto parent = Attachment(next, handle.table, handle.slot)) {
        return HandleError(m_policy_.scope, handle,
                           std::format("attached to {}", *parent));
      }
      ForEachTable(next, [&](InventoryTable table, auto& entries) {
        if (table == handle.table) EraseSlots(entries, {handle.slot});
      });
      break;
    case InventoryTable::kArmor:
      EraseSlots(next.armor, {handle.slot});
      break;
    case InventoryTable::kMisc:
      EraseSlots(next.misc, {handle.slot});
      break;
  }
  PruneOrder(next, m_policy_);
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::Consume(ItemHandle stack) {
  const auto valid = Check(stack);
  if (!valid) return valid;
  if (stack.table != InventoryTable::kMisc) {
    return HandleError(m_policy_.scope, stack,
                       "only a misc stack can be consumed");
  }
  auto item = *ItemAt(m_state_.misc, stack.slot);
  if (item.count == 1) return Remove(stack);
  --item.count;
  return Update(stack, std::move(item));
}

template <class T>
InventoryModel::Result<void> InventoryModel::UpdateItem(ItemHandle handle,
                                                        T item) {
  auto valid = Check(handle);
  if (!valid) return valid;
  auto next = m_state_;
  auto replaced = Replace(next, m_policy_.scope, handle, std::move(item));
  if (!replaced) return replaced;
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::MoveMiscCount(ItemHandle source,
                                                           ItemHandle target,
                                                           std::uint8_t count) {
  auto valid = RequireKind(source, InventoryTable::kMisc);
  if (valid) valid = RequireKind(target, InventoryTable::kMisc);
  if (!valid) return valid;
  const auto* from = Misc(source);
  const auto* to = Misc(target);
  if (from == nullptr || to == nullptr || source == target || count == 0) {
    return std::unexpected(
        "misc movement requires distinct stacks and a quantity");
  }
  if (from->definition != to->definition || count > from->count ||
      static_cast<unsigned>(to->count) + count > Inventory::kMiscStackLimit) {
    return std::unexpected("misc movement exceeds the compatible stack bounds");
  }
  auto prepared = *this;
  auto receiving = *to;
  receiving.count = static_cast<std::uint8_t>(receiving.count + count);
  valid = prepared.Update(prepared.MakeHandle(target.table, target.slot),
                          std::move(receiving));
  if (!valid) return valid;
  const auto staged_source = prepared.MakeHandle(source.table, source.slot);
  if (count == from->count) {
    valid = prepared.Remove(staged_source);
  } else {
    auto remaining = *from;
    remaining.count = static_cast<std::uint8_t>(remaining.count - count);
    valid = prepared.Update(staged_source, std::move(remaining));
  }
  if (!valid) return valid;
  ApplyPrepared(std::move(prepared));
  return {};
}

InventoryModel::Result<void> InventoryModel::Update(ItemHandle handle,
                                                    BladeItem item) {
  return UpdateItem(handle, std::move(item));
}
InventoryModel::Result<void> InventoryModel::Update(ItemHandle handle,
                                                    GripItem item) {
  return UpdateItem(handle, std::move(item));
}
InventoryModel::Result<void> InventoryModel::Update(ItemHandle handle,
                                                    ArmorItem item) {
  return UpdateItem(handle, std::move(item));
}
InventoryModel::Result<void> InventoryModel::Update(ItemHandle handle,
                                                    GemItem item) {
  return UpdateItem(handle, std::move(item));
}
InventoryModel::Result<void> InventoryModel::Update(ItemHandle handle,
                                                    MiscItem item) {
  return UpdateItem(handle, std::move(item));
}

InventoryModel::Result<void> InventoryModel::Update(
    std::span<const ItemUpdate> items) {
  auto next = m_state_;
  for (const auto& item : items) {
    const auto valid = Check(item.handle);
    if (!valid) return valid;
    const auto replaced = std::visit(
        [&](const auto& value) -> Result<void> {
          if constexpr (std::is_same_v<std::decay_t<decltype(value)>,
                                       ItemName>) {
            if (item.handle.table != InventoryTable::kWeapon) {
              return HandleError(m_policy_.scope, item.handle,
                                 "only a weapon has a name");
            }
            ItemAt(next.weapons, item.handle.slot)->name = value;
            return {};
          } else {
            return Replace(next, m_policy_.scope, item.handle, value);
          }
        },
        item.value);
    if (!replaced) return replaced;
  }
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::Rename(ItemHandle weapon,
                                                    const ItemName& name) {
  auto valid = Check(weapon);
  if (!valid) return valid;
  if (weapon.table != InventoryTable::kWeapon) {
    return HandleError(m_policy_.scope, weapon, "only a weapon has a name");
  }
  auto next = m_state_;
  ItemAt(next.weapons, weapon.slot)->name = name;
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::RequireCarried(
    std::string_view operation) const {
  if (!m_policy_.carried) {
    return std::unexpected(std::format("{}: only the carried inventory has {}",
                                       m_policy_.scope, operation));
  }
  return {};
}

InventoryModel::Result<void> InventoryModel::SetEquipped(ItemHandle handle,
                                                         bool equipped) {
  auto valid = RequireCarried("equipment");
  if (valid) valid = Check(handle);
  if (!valid) return valid;
  auto next = m_state_;
  const auto equip = [&](auto& entries) {
    for (auto& [slot, item] : entries) {
      item.equipped =
          slot == handle.slot ? equipped : item.equipped && !equipped;
    }
  };
  if (handle.table == InventoryTable::kWeapon) {
    equip(next.weapons);
  } else if (handle.table == InventoryTable::kShield) {
    equip(next.shields);
  } else {
    return HandleError(m_policy_.scope, handle,
                       "only a weapon or shield is equipped");
  }
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::Wear(ItemHandle armor,
                                                  std::uint8_t limb) {
  auto valid = RequireCarried("worn armor");
  if (valid) valid = Check(armor);
  if (!valid) return valid;
  if (armor.table != InventoryTable::kArmor) {
    return HandleError(m_policy_.scope, armor, "only armor is worn");
  }
  if (limb > kAccessoryWorn) {
    return HandleError(m_policy_.scope, armor,
                       std::format("invalid worn limb {}", limb));
  }
  auto next = m_state_;
  for (auto& [slot, item] : next.armor) {
    if (slot == armor.slot) {
      item.worn_limb = limb;
    } else if (limb != kNotWorn && item.worn_limb == limb) {
      item.worn_limb = kNotWorn;
    }
  }
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::SetOrder(
    InventoryTable table, std::span<const ItemHandle> rows) {
  auto valid = RequireCarried("a list order");
  if (valid) valid = CheckTable(table, m_policy_.scope);
  if (!valid) return valid;
  Slots slots;
  slots.reserve(rows.size());
  for (const auto& row : rows) {
    valid = Check(row);
    if (!valid) return valid;
    if (row.table != table) {
      return HandleError(
          m_policy_.scope, row,
          std::format("not a row of the {} list", InventoryTableName(table)));
    }
    slots.push_back(row.slot);
  }
  auto next = m_state_;
  next.order.Rows(table) = std::move(slots);
  return Commit(std::move(next));
}

InventoryModel::Result<void> InventoryModel::RebuildOrder(
    InventoryTable table) {
  auto valid = RequireCarried("a list order");
  if (valid) valid = CheckTable(table, m_policy_.scope);
  if (!valid) return valid;
  auto next = m_state_;
  auto& rows = next.order.Rows(table);
  ForEachTable(next, [&](InventoryTable current, const auto& entries) {
    if (current != table) return;
    for (const auto& entry : entries) {
      if (std::ranges::find(rows, entry.slot) == rows.end()) {
        rows.push_back(entry.slot);
      }
    }
  });
  return Commit(std::move(next));
}

}  // namespace VS::Items
