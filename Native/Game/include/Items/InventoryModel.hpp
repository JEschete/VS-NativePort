#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ItemCatalog.hpp"
#include "Items/ItemRecords.hpp"

// The semantic inventory. Item instances name their definition by its stable
// content id (Content::ItemCatalog) and their material by its material id;
// relations between instances name slots; capacities and equipment rules are
// an InventoryPolicy. The fixed records of ItemRecords.hpp appear only in the
// record adapter (FromRecords, ToInventoryRecords, ToContainerRecords) for
// the game memory that still holds the live inventory.
namespace VS::Items {

enum class InventoryTable : std::uint8_t {
  kWeapon,
  kShield,
  kBlade,
  kGrip,
  kArmor,
  kGem,
  kMisc,
};
inline constexpr std::size_t kInventoryTableCount = 7;
// "weapons", "shields", "blades", "grips", "armor", "gems" or "misc".
[[nodiscard]] std::string_view InventoryTableName(InventoryTable table);

// The limb an armour instance is worn on: none, the six body limbs, or the
// accessory.
inline constexpr std::uint8_t kNotWorn = 0;
inline constexpr std::uint8_t kAccessoryWorn = 7;

struct Durability {
  std::uint16_t dp{};
  std::uint16_t max_dp{};
  std::uint16_t pp{};
  std::uint16_t max_pp{};
  bool operator==(const Durability&) const = default;
};

struct Attributes {
  std::int32_t strength{};
  std::int32_t intelligence{};
  std::int32_t agility{};
  bool operator==(const Attributes&) const = default;
};

struct BladeItem {
  std::string definition;
  std::uint8_t model{};
  std::uint8_t category{};
  Durability durability{};
  Attributes attributes{};
  std::uint8_t cost{};
  std::uint8_t damage_type{};
  std::uint8_t cost_type{};
  // Three bits the original keeps beside the damage and cost types and never
  // reads; carried so a round trip keeps them.
  std::uint8_t source_flags{};
  std::uint16_t recovery_delay{};
  WeaponRange range{};
  PartClasses classes{};
  PartAffinities affinities{};
  std::string material;
  bool operator==(const BladeItem&) const = default;
};

struct GripItem {
  std::string definition;
  std::uint8_t category{};
  std::uint8_t gem_capacity{};
  Attributes attributes{};
  PartTypes types{};
  bool operator==(const GripItem&) const = default;
};

// An armour, accessory or shield base. worn_limb is kNotWorn, a body limb
// (1-6) or kAccessoryWorn; a shield base keeps the byte the original leaves
// there (looted shields hold their 1-based slot).
struct ArmorItem {
  std::string definition;
  std::uint8_t model{};
  std::uint8_t category{};
  Durability durability{};
  std::uint8_t gem_capacity{};
  Attributes attributes{};
  PartTypes types{};
  PartClasses classes{};
  PartAffinities affinities{};
  std::string material;
  std::uint8_t worn_limb{};
  bool operator==(const ArmorItem&) const = default;
};

struct GemItem {
  std::string definition;
  std::uint8_t effects{};
  Attributes attributes{};
  PartClasses classes{};
  PartAffinities affinities{};
  bool operator==(const GemItem&) const = default;
};

struct MiscItem {
  std::string definition;
  std::uint8_t count{};
  bool operator==(const MiscItem&) const = default;
};

// Gem table slots set in a weapon's grip or a shield, per socket.
using GemSockets = std::array<std::optional<std::uint16_t>, kWeaponGemCount>;

// An assembled weapon: the blade and grip table slots it is built from.
struct WeaponItem {
  std::uint16_t blade{};
  std::uint16_t grip{};
  GemSockets gems{};
  ItemName name{};
  bool equipped = false;
  bool operator==(const WeaponItem&) const = default;
};

struct ShieldItem {
  ArmorItem base{};
  GemSockets gems{};
  bool equipped = false;
  // The base record's index byte, which only the original's shield code owns.
  std::uint8_t legacy_index{};
  bool operator==(const ShieldItem&) const = default;
};

// An instance and the 0-based table slot it occupies.
template <class T>
struct Slotted {
  std::uint16_t slot{};
  T item;
  bool operator==(const Slotted&) const = default;
};

// The menus' list order: 0-based table slots, possibly fewer than the items
// (the menus append the rest on opening).
struct InventoryOrder {
  std::vector<std::uint16_t> weapons;
  std::vector<std::uint16_t> shields;
  std::vector<std::uint16_t> blades;
  std::vector<std::uint16_t> grips;
  std::vector<std::uint16_t> armor;
  std::vector<std::uint16_t> gems;
  std::vector<std::uint16_t> misc;
  [[nodiscard]] std::vector<std::uint16_t>& Rows(InventoryTable table);
  [[nodiscard]] const std::vector<std::uint16_t>& Rows(
      InventoryTable table) const;
  bool operator==(const InventoryOrder&) const = default;
};

// A persistable inventory: each table lists its occupied slots in ascending
// order.
struct InventoryState {
  std::vector<Slotted<WeaponItem>> weapons;
  std::vector<Slotted<ShieldItem>> shields;
  std::vector<Slotted<BladeItem>> blades;
  std::vector<Slotted<GripItem>> grips;
  std::vector<Slotted<ArmorItem>> armor;
  std::vector<Slotted<GemItem>> gems;
  std::vector<Slotted<MiscItem>> misc;
  InventoryOrder order;
  bool operator==(const InventoryState&) const = default;
};

using TableCapacities = std::array<std::uint16_t, kInventoryTableCount>;

// Where an inventory lives and what it may hold: per-table capacities and
// whether it is the carried inventory, the only one with equipment and a list
// order.
struct InventoryPolicy {
  std::string_view scope;
  TableCapacities capacities{};
  bool carried = false;
  [[nodiscard]] std::uint16_t Capacity(InventoryTable table) const {
    return capacities[static_cast<std::size_t>(table)];
  }
  bool operator==(const InventoryPolicy&) const = default;
};

inline constexpr InventoryPolicy kCarriedPolicy{
    "inventory",
    {kWeaponSlots, kShieldSlots, kBladeSlots, kGripSlots, kArmorSlots,
     kGemSlots, kMiscSlots},
    true,
};
inline constexpr InventoryPolicy kStoragePolicy{
    "storage",
    {kContainerWeapons, kContainerShields, kContainerBlades, kContainerGrips,
     kContainerArmor, kContainerGems, kContainerMisc},
    false,
};

// Checks everything that does not need the item catalog: slots, value ranges,
// part relations, equipment and list order. Errors read
// "{scope}.{table}/slot {1-based slot}: {reason}".
[[nodiscard]] std::expected<void, std::string> ValidateStructure(
    const InventoryState& state, const InventoryPolicy& policy);

// A reference to one instance of one model. A removed instance's handle, or a
// handle another model issued, is refused.
struct ItemHandle {
  InventoryTable table = InventoryTable::kWeapon;
  std::uint16_t slot = 0;
  std::uint32_t generation = 0;
  std::uint64_t owner = 0;
  bool operator==(const ItemHandle&) const = default;
};

using GemHandles = std::vector<std::optional<ItemHandle>>;

struct WeaponAssembly {
  ItemHandle blade;
  ItemHandle grip;
  GemHandles gems{};
  ItemName name{};
};

// What a looted or bought weapon brings: its parts, assembled on delivery.
struct WeaponDelivery {
  BladeItem blade;
  GripItem grip;
  std::vector<GemItem> gems;
  ItemName name{};
};

struct ShieldDelivery {
  ArmorItem base{};
  std::vector<GemItem> gems;
};

// Display list rows from the game's records: kStrict refuses rows that name
// an empty slot or follow an empty row; kCompact drops them, as the original
// leaves stale rows after consuming an item until the menu rebuilds the list.
enum class OrderImport : std::uint8_t { kStrict, kCompact };

struct InventoryRecords {
  InventoryContents items{};
  InventoryIndices order{};
  bool operator==(const InventoryRecords&) const = default;
};

class InventoryModel {
 public:
  using Catalog = std::shared_ptr<const Content::ItemCatalog>;
  template <class T>
  using Result = std::expected<T, std::string>;

  [[nodiscard]] static Result<InventoryModel> Create(
      Catalog catalog, const InventoryPolicy& policy);
  // Refuses a state that fails ValidateStructure or names a definition the
  // catalog lacks or of the wrong kind.
  [[nodiscard]] static Result<InventoryModel> FromState(
      Catalog catalog, const InventoryPolicy& policy, InventoryState state);
  // The carried inventory from the game's records.
  [[nodiscard]] static Result<InventoryModel> FromRecords(
      Catalog catalog, const InventoryContents& items,
      const InventoryIndices& order, OrderImport import);
  // The storage container from the game's records.
  [[nodiscard]] static Result<InventoryModel> FromRecords(
      Catalog catalog, const ContainerData& items);

  // A copy is a new owner: handles of the original do not apply to it.
  InventoryModel(const InventoryModel& other);
  InventoryModel& operator=(const InventoryModel& other);
  InventoryModel(InventoryModel&&) noexcept = default;
  InventoryModel& operator=(InventoryModel&&) noexcept = default;
  ~InventoryModel() = default;

  [[nodiscard]] const InventoryState& State() const { return m_state_; }
  [[nodiscard]] const InventoryPolicy& Policy() const { return m_policy_; }
  [[nodiscard]] const Content::ItemCatalog& Items() const {
    return *m_catalog_;
  }
  // The legacy records; refuse another policy or unrepresentable values.
  [[nodiscard]] Result<InventoryRecords> ToInventoryRecords() const;
  [[nodiscard]] Result<ContainerData> ToContainerRecords() const;

  [[nodiscard]] std::optional<ItemHandle> HandleAt(InventoryTable table,
                                                   std::uint16_t slot) const;
  [[nodiscard]] Result<void> Check(ItemHandle handle) const;
  [[nodiscard]] const WeaponItem* Weapon(ItemHandle handle) const;
  [[nodiscard]] const ShieldItem* Shield(ItemHandle handle) const;
  [[nodiscard]] const BladeItem* Blade(ItemHandle handle) const;
  [[nodiscard]] const GripItem* Grip(ItemHandle handle) const;
  [[nodiscard]] const ArmorItem* Armor(ItemHandle handle) const;
  [[nodiscard]] const GemItem* Gem(ItemHandle handle) const;
  [[nodiscard]] const MiscItem* Misc(ItemHandle handle) const;

  // Each operation either completes or leaves the model unchanged.
  // Adds an unattached part or item to the first free slot of its table.
  [[nodiscard]] Result<ItemHandle> Add(BladeItem item);
  [[nodiscard]] Result<ItemHandle> Add(GripItem item);
  [[nodiscard]] Result<ItemHandle> Add(ArmorItem item);
  [[nodiscard]] Result<ItemHandle> Add(GemItem item);
  [[nodiscard]] Result<ItemHandle> Add(MiscItem item);
  // Adds every part and assembles them, or refuses when any table is full.
  [[nodiscard]] Result<ItemHandle> Deliver(WeaponDelivery delivery);
  [[nodiscard]] Result<ItemHandle> Deliver(ShieldDelivery delivery);
  // Assembles existing parts, optionally rebuilding an in-progress weapon in
  // its current slot. A rebuilt weapon is unequipped; unused parts stay held.
  [[nodiscard]] Result<ItemHandle> Assemble(
      const WeaponAssembly& assembly,
      std::optional<ItemHandle> replacing = std::nullopt);
  // Removes only the assembly, keeping its blade, grip and gems.
  [[nodiscard]] Result<void> Disassemble(ItemHandle weapon);
  [[nodiscard]] Result<void> SetGems(ItemHandle equipment,
                                     const GemHandles& gems);
  // Removes an item; a weapon takes its blade, grip and gems with it and a
  // shield its gems. A part attached to a weapon or shield is refused.
  [[nodiscard]] Result<void> Remove(ItemHandle handle);
  // Copies the instance and its attached parts. Misc items merge in the
  // carried list order (storage uses slot order), then occupy a free slot.
  // Returns the new instance or the first receiving stack when fully merged.
  [[nodiscard]] Result<ItemHandle> CopyFrom(const InventoryModel& source,
                                            ItemHandle handle);
  // Both inventories change together, or neither does. Existing target
  // handles remain valid; handles of removed source instances become stale.
  [[nodiscard]] Result<ItemHandle> TransferFrom(InventoryModel& source,
                                                ItemHandle handle);
  // Consumes two distinct ingredients and places the unequipped result in
  // the first slot. Blade owners are disassembled; their other parts and
  // shield gems stay held. Actor loadout updates belong to the caller.
  [[nodiscard]] Result<ItemHandle> Combine(ItemHandle first, ItemHandle second,
                                           BladeItem result);
  [[nodiscard]] Result<ItemHandle> Combine(ItemHandle first, ItemHandle second,
                                           ArmorItem result);
  // Takes one from a misc stack and removes the exhausted instance.
  [[nodiscard]] Result<void> Consume(ItemHandle stack);
  // Replaces an item's values; its definition and placement are kept and a
  // different definition is refused.
  [[nodiscard]] Result<void> Update(ItemHandle handle, BladeItem item);
  [[nodiscard]] Result<void> Update(ItemHandle handle, GripItem item);
  [[nodiscard]] Result<void> Update(ItemHandle handle, ArmorItem item);
  [[nodiscard]] Result<void> Update(ItemHandle handle, GemItem item);
  [[nodiscard]] Result<void> Update(ItemHandle handle, MiscItem item);
  [[nodiscard]] Result<void> Rename(ItemHandle weapon, const ItemName& name);
  // Equips a weapon or shield, unequipping the table's other one, or
  // unequips it. Carried inventory only.
  [[nodiscard]] Result<void> SetEquipped(ItemHandle handle, bool equipped);
  // Wears armour on `limb` (kNotWorn takes it off), taking off what that limb
  // wore. Carried inventory only.
  [[nodiscard]] Result<void> Wear(ItemHandle armor, std::uint8_t limb);
  [[nodiscard]] Result<void> SetOrder(InventoryTable table,
                                      std::span<const ItemHandle> rows);
  // Keeps the existing row order and appends unlisted occupied slots.
  [[nodiscard]] Result<void> RebuildOrder(InventoryTable table);

 private:
  InventoryModel(Catalog catalog, const InventoryPolicy& policy,
                 InventoryState state);
  [[nodiscard]] Result<void> Commit(InventoryState next);
  [[nodiscard]] ItemHandle MakeHandle(InventoryTable table,
                                      std::uint16_t slot) const;
  template <class T>
  [[nodiscard]] Result<ItemHandle> AddItem(T item);
  template <class T>
  [[nodiscard]] Result<void> UpdateItem(ItemHandle handle, T item);
  [[nodiscard]] Result<void> RequireCarried(std::string_view operation) const;
  [[nodiscard]] Result<void> RequireKind(ItemHandle handle,
                                         InventoryTable table) const;
  [[nodiscard]] Result<GemSockets> ResolveGems(const GemHandles& gems) const;
  [[nodiscard]] Result<GemHandles> CopyGems(const InventoryState& source,
                                            const GemSockets& gems);
  [[nodiscard]] Result<ItemHandle> CopyInstance(const InventoryModel& source,
                                                ItemHandle handle);
  [[nodiscard]] Result<ItemHandle> ReceiveMisc(MiscItem item);
  [[nodiscard]] Result<void> DetachCombinationIngredient(ItemHandle handle);
  template <class T>
  [[nodiscard]] Result<ItemHandle> CombineItems(ItemHandle first,
                                                ItemHandle second, T result);
  void ApplyPrepared(InventoryModel&& prepared) noexcept;

  Catalog m_catalog_;
  InventoryPolicy m_policy_;
  InventoryState m_state_;
  std::array<std::vector<std::uint32_t>, kInventoryTableCount> m_generations_;
  std::uint64_t m_owner_ = 0;
};

}  // namespace VS::Items
