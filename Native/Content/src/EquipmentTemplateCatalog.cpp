#include "Content/EquipmentTemplateCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentAssembly.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr ColumnSpec Ref(std::string_view name, std::string_view target,
                         std::string_view description, bool clearable = false) {
  return {.name = name,
          .type = ColumnType::kReference,
          .references = target,
          .description = description,
          .optional = true,
          .allow_none = clearable};
}

constexpr ColumnSpec kId{
    .name = "id",
    .type = ColumnType::kId,
    .references = {},
    .description = "Stable definition or socket-row identity.",
};
constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kWeaponColumns{
    kId,
    Ref("extends", "weapon-loadouts", "Parent assembly; none clears.", true),
    Ref("blade", "blade-loadouts", "Required blade after inheritance."),
    Ref("grip", "grip-loadouts",
        "Optional grip; none makes a blade-only assembly.", true),
    Ref("name", kNativeTextCatalogId,
        "Optional native-text identity for the assembled name.", true),
    Ref("gems", "equipment-gem-sets",
        "Socket array; replaces the parent array. None clears.", true),
};
constexpr std::array kShieldColumns{
    kId,
    Ref("extends", "shield-loadouts", "Parent assembly; none clears.", true),
    Ref("base", "armor-loadouts",
        "Required shield-kind base after inheritance."),
    Ref("gems", "equipment-gem-sets",
        "Socket array; replaces the parent array. None clears.", true),
};
constexpr std::array kSetColumns{kId};
constexpr std::array kSocketColumns{
    kId,
    ColumnSpec{.name = "set",
               .type = ColumnType::kReference,
               .references = "equipment-gem-sets",
               .description = "Owning socket array."},
    ColumnSpec{.name = "socket",
               .minimum = 0,
               .maximum = std::numeric_limits<std::uint32_t>::max(),
               .references = {},
               .description = "Zero-based socket; contiguous within this "
                              "array, including empty slots."},
    Ref("gem", "gem-loadouts",
        "Gem template, or explicit none for an empty socket.", true),
};
constexpr std::array kSpecs{
    TableSpec{.name = "weapon-loadouts",
              .description = "Inherited weapon assemblies.",
              .columns = kWeaponColumns,
              .key = kKey},
    TableSpec{.name = "shield-loadouts",
              .description = "Inherited shield assemblies.",
              .columns = kShieldColumns,
              .key = kKey},
    TableSpec{.name = "equipment-gem-sets",
              .description = "Replaceable ordered gem arrays.",
              .columns = kSetColumns,
              .key = kKey},
    TableSpec{.name = "equipment-gem-sockets",
              .description = "Explicitly ordered gem sockets.",
              .columns = kSocketColumns,
              .key = kKey},
};
constexpr std::array<std::string_view, kEquipmentTemplateTableCount> kPaths{
    "catalogs/items/weapon-loadouts.csv",
    "catalogs/items/shield-loadouts.csv",
    "catalogs/items/equipment-gem-sets.csv",
    "catalogs/items/equipment-gem-sockets.csv",
};
enum Table : std::size_t { kWeapons, kShields, kGemSets, kSockets };
enum WeaponColumn : std::size_t {
  kIdColumn,
  kParent,
  kBlade,
  kGrip,
  kName,
  kWeaponGems
};
enum ShieldColumn : std::size_t { kBase = 2, kShieldGems };
enum SocketColumn : std::size_t { kSet = 1, kSocket, kGem };
using GemSets = std::map<std::string, TemplateGemSockets, std::less<>>;

bool Absent(const TableRow& row, const TableSpec& spec, std::size_t column) {
  return row.cells[column].empty() ||
         IsExplicitNoneReference(spec.columns[column], row.cells[column]);
}

std::expected<GemSets, std::string> ReadGemSets(
    std::span<const TableRow> sets, std::span<const TableRow> sockets,
    const WeaponComponentCatalog& components) {
  std::map<std::string, std::vector<const TableRow*>, std::less<>> grouped;
  for (const auto& set : sets) {
    grouped.emplace(set.cells[kIdColumn], std::vector<const TableRow*>{});
  }
  for (const auto& row : sockets) {
    const auto owner = grouped.find(row.cells[kSet]);
    if (owner == grouped.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "set", "missing gem set"));
    }
    owner->second.push_back(&row);
  }
  GemSets result;
  for (auto& [id, rows] : grouped) {
    std::ranges::sort(rows, {},
                      [](const TableRow* row) { return row->values[kSocket]; });
    auto& slots = result[id];
    for (const auto* row : rows) {
      if (row->values[kSocket] != static_cast<std::int64_t>(slots.size())) {
        return std::unexpected(CellError(
            row->source, row->line, "socket",
            "duplicate or noncontiguous socket; use none for empty slots"));
      }
      const auto& gem = row->cells[kGem];
      if (gem.empty()) {
        return std::unexpected(CellError(row->source, row->line, "gem",
                                         "use none for an empty socket"));
      }
      if (IsExplicitNoneReference(kSocketColumns[kGem], gem)) {
        slots.emplace_back();
        continue;
      }
      const auto ref = components.Find(WeaponComponentKind::kGem, gem);
      if (!ref || components.Gem(*ref) == nullptr) {
        return std::unexpected(
            CellError(row->source, row->line, "gem", "missing gem template"));
      }
      slots.push_back(*ref);
    }
  }
  return result;
}

std::expected<TemplateGemSockets, std::string> ResolveSockets(
    const TableRow& row, const TableSpec& spec, std::size_t column,
    const GemSets& sets, std::uint32_t capacity) {
  if (Absent(row, spec, column)) return TemplateGemSockets{};
  const auto found = sets.find(row.cells[column]);
  if (found == sets.end()) {
    return std::unexpected(
        CellError(row.source, row.line, "gems", "missing gem set"));
  }
  if (found->second.size() > capacity) {
    return std::unexpected(
        CellError(row.source, row.line, "gems",
                  "socket array exceeds equipment capacity"));
  }
  return found->second;
}

std::expected<WeaponTemplateDefinition, std::string> ReadWeapon(
    const TableRow& row, const WeaponComponentCatalog& components,
    const GemSets& sets, const NativeTextCatalog& names) {
  const auto blade_ref =
      components.Find(WeaponComponentKind::kBlade, row.cells[kBlade]);
  const auto* blade = blade_ref ? components.Blade(*blade_ref) : nullptr;
  if (!blade_ref || blade == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "blade", "missing blade template"));
  }
  WeaponTemplateDefinition definition{};
  definition.id = row.cells[kIdColumn];
  definition.blade = *blade_ref;
  std::uint32_t capacity = 0;
  if (!Absent(row, kSpecs[kWeapons], kGrip)) {
    const auto grip_ref =
        components.Find(WeaponComponentKind::kGrip, row.cells[kGrip]);
    const auto* grip = grip_ref ? components.Grip(*grip_ref) : nullptr;
    if (!grip_ref || grip == nullptr) {
      return std::unexpected(
          CellError(row.source, row.line, "grip", "missing grip template"));
    }
    if (((1U << blade->category) & kGripBladeCategories.at(grip->category)) ==
        0) {
      return std::unexpected(CellError(row.source, row.line, "grip",
                                       "incompatible blade and grip families"));
    }
    definition.grip = *grip_ref;
    capacity = grip->gem_capacity;
  }
  if (!Absent(row, kSpecs[kWeapons], kName)) {
    if (auto name = names.Find(row.cells[kName]); !name) {
      return std::unexpected(
          CellError(row.source, row.line, "name", name.error()));
    }
    definition.name = row.cells[kName];
  }
  auto gems =
      ResolveSockets(row, kSpecs[kWeapons], kWeaponGems, sets, capacity);
  if (!gems) return std::unexpected(gems.error());
  definition.gems = std::move(*gems);
  return definition;
}

std::expected<ShieldTemplateDefinition, std::string> ReadShield(
    const TableRow& row, const ArmorTemplateCatalog& armor,
    const GemSets& sets) {
  const auto base_ref = armor.Find(row.cells[kBase]);
  const auto* base = base_ref ? armor.Get(*base_ref) : nullptr;
  const auto* item = base ? armor.Items().Get(base->item) : nullptr;
  if (!base_ref || base == nullptr || item == nullptr ||
      item->kind != ItemKind::kShield) {
    return std::unexpected(CellError(row.source, row.line, "base",
                                     "expected a resolved shield base"));
  }
  auto gems = ResolveSockets(row, kSpecs[kShields], kShieldGems, sets,
                             base->gem_capacity);
  if (!gems) return std::unexpected(gems.error());
  return ShieldTemplateDefinition{row.cells[kIdColumn], *base_ref,
                                  std::move(*gems)};
}

std::expected<void, std::string> CheckEquipmentReferences(
    const LoadoutDefinition& loadout,
    const EquipmentTemplateCatalog& equipment) {
  const std::array bindings{
      std::pair{LoadoutEquipmentKind::kWeapon, &loadout.weapon},
      std::pair{LoadoutEquipmentKind::kShield, &loadout.shield},
      std::pair{LoadoutEquipmentKind::kAccessory, &loadout.accessory},
  };
  for (const auto& [kind, pointer] : bindings) {
    if (const auto& id = *pointer; id) {
      if (auto valid = equipment.Validate(kind, *id); !valid) {
        return valid;
      }
    }
  }
  for (const auto& binding : loadout.armor) {
    if (auto valid =
            equipment.Validate(LoadoutEquipmentKind::kArmor, binding.armor);
        !valid) {
      return valid;
    }
  }
  return {};
}

struct LootSlot {
  LoadoutEquipmentKind kind;
  const std::string* id = nullptr;
};

std::optional<LootSlot> EquipmentForRoll(const LoadoutDefinition& loadout,
                                         const EnemyLootRoll& roll) {
  switch (roll.source) {
    case EnemyLootSource::kWeapon:
      return LootSlot{LoadoutEquipmentKind::kWeapon,
                      loadout.weapon ? &*loadout.weapon : nullptr};
    case EnemyLootSource::kShield:
      return LootSlot{LoadoutEquipmentKind::kShield,
                      loadout.shield ? &*loadout.shield : nullptr};
    case EnemyLootSource::kAccessory:
      return LootSlot{LoadoutEquipmentKind::kAccessory,
                      loadout.accessory ? &*loadout.accessory : nullptr};
    case EnemyLootSource::kArmor: {
      const auto found = std::ranges::find(loadout.armor, roll.limb,
                                           &LoadoutArmorBinding::part);
      return LootSlot{LoadoutEquipmentKind::kArmor,
                      found == loadout.armor.end() ? nullptr : &found->armor};
    }
  }
  return std::nullopt;
}

}  // namespace

std::expected<EquipmentTemplateCatalog, std::string>
EquipmentTemplateCatalog::FromRows(const Rows& rows,
                                   WeaponComponentCatalog components,
                                   ArmorTemplateCatalog armor,
                                   const NativeTextCatalog& names) {
  for (const auto& table : rows) {
    if (table.size() > std::numeric_limits<std::uint32_t>::max()) {
      return std::unexpected(
          "equipment templates exceed the native handle range");
    }
  }
  const auto sets = ReadGemSets(rows[kGemSets], rows[kSockets], components);
  if (!sets) return std::unexpected(sets.error());
  const auto weapons = ExpandTableInheritance(kSpecs[kWeapons], rows[kWeapons]);
  if (!weapons) return std::unexpected(weapons.error());
  const auto shields = ExpandTableInheritance(kSpecs[kShields], rows[kShields]);
  if (!shields) return std::unexpected(shields.error());
  EquipmentTemplateCatalog catalog;
  for (const auto& row : *weapons) {
    auto definition = ReadWeapon(row, components, *sets, names);
    if (!definition) return std::unexpected(definition.error());
    catalog.m_weapons_.push_back(std::move(*definition));
  }
  for (const auto& row : *shields) {
    auto definition = ReadShield(row, armor, *sets);
    if (!definition) return std::unexpected(definition.error());
    catalog.m_shields_.push_back(std::move(*definition));
  }
  catalog.m_components_ = std::move(components);
  catalog.m_armor_ = std::move(armor);
  catalog.Index();
  return catalog;
}

void EquipmentTemplateCatalog::Index() {
  static std::atomic<std::uint64_t> next{1};
  m_token_ = next.fetch_add(1, std::memory_order_relaxed);
  const auto add = [&](LoadoutEquipmentKind kind, std::size_t index) {
    m_by_id_.push_back({kind, static_cast<std::uint32_t>(index), m_token_});
  };
  for (std::size_t index = 0; index < m_weapons_.size(); ++index) {
    add(LoadoutEquipmentKind::kWeapon, index);
  }
  for (std::size_t index = 0; index < m_shields_.size(); ++index) {
    add(LoadoutEquipmentKind::kShield, index);
  }
  const auto armor = m_armor_.Definitions();
  for (std::size_t index = 0; index < armor.size(); ++index) {
    const auto* item = m_armor_.Items().Get(armor[index].item);
    if (item == nullptr) throw std::logic_error("unowned armor template item");
    if (item->kind == ItemKind::kShield) continue;
    add(item->kind == ItemKind::kAccessory ? LoadoutEquipmentKind::kAccessory
                                           : LoadoutEquipmentKind::kArmor,
        index);
  }
  std::ranges::sort(m_by_id_, {}, [this](EquipmentTemplateRef ref) {
    return std::pair{ref.kind, IdOf(ref)};
  });
}

std::expected<EquipmentTemplateCatalog, std::string>
EquipmentTemplateCatalog::Parse(const EquipmentTemplateTexts& texts,
                                WeaponComponentCatalog components,
                                ArmorTemplateCatalog armor,
                                const NativeTextCatalog& names) {
  Rows rows;
  for (std::size_t table = 0; table < rows.size(); ++table) {
    auto parsed = ReadTable(kSpecs[table], texts[table], kPaths[table]);
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(components), std::move(armor), names);
}

std::expected<EquipmentTemplateCatalog, std::string>
EquipmentTemplateCatalog::Load(const CatalogDatabase& database,
                               WeaponComponentCatalog components,
                               ArmorTemplateCatalog armor,
                               const NativeTextCatalog& names) {
  Rows rows;
  for (std::size_t table = 0; table < rows.size(); ++table) {
    auto parsed = database.Read(kSpecs[table]);
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(components), std::move(armor), names);
}

std::string_view EquipmentTemplateCatalog::IdOf(
    EquipmentTemplateRef ref) const {
  switch (ref.kind) {
    case LoadoutEquipmentKind::kWeapon:
      return m_weapons_.at(ref.index).id;
    case LoadoutEquipmentKind::kShield:
      return m_shields_.at(ref.index).id;
    case LoadoutEquipmentKind::kAccessory:
    case LoadoutEquipmentKind::kArmor:
      return m_armor_.Definitions()[ref.index].id;
  }
  throw std::logic_error("invalid indexed equipment template kind");
}

std::optional<EquipmentTemplateRef> EquipmentTemplateCatalog::Find(
    LoadoutEquipmentKind kind, std::string_view id) const {
  const auto found = std::ranges::lower_bound(
      m_by_id_, std::pair{kind, id}, {}, [this](EquipmentTemplateRef ref) {
        return std::pair{ref.kind, IdOf(ref)};
      });
  if (found == m_by_id_.end() || found->kind != kind || IdOf(*found) != id) {
    return std::nullopt;
  }
  return *found;
}

const WeaponTemplateDefinition* EquipmentTemplateCatalog::Weapon(
    EquipmentTemplateRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.kind != LoadoutEquipmentKind::kWeapon ||
      ref.index >= m_weapons_.size()) {
    return nullptr;
  }
  return &m_weapons_[ref.index];
}

const ShieldTemplateDefinition* EquipmentTemplateCatalog::Shield(
    EquipmentTemplateRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.kind != LoadoutEquipmentKind::kShield ||
      ref.index >= m_shields_.size()) {
    return nullptr;
  }
  return &m_shields_[ref.index];
}

const ArmorTemplateDefinition* EquipmentTemplateCatalog::Armor(
    EquipmentTemplateRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      (ref.kind != LoadoutEquipmentKind::kArmor &&
       ref.kind != LoadoutEquipmentKind::kAccessory) ||
      ref.index >= m_armor_.Definitions().size()) {
    return nullptr;
  }
  const auto& definition = m_armor_.Definitions()[ref.index];
  const auto* item = m_armor_.Items().Get(definition.item);
  if (item == nullptr || item->kind == ItemKind::kShield ||
      (item->kind == ItemKind::kAccessory) !=
          (ref.kind == LoadoutEquipmentKind::kAccessory)) {
    return nullptr;
  }
  return &definition;
}

std::expected<void, std::string> EquipmentTemplateCatalog::Validate(
    LoadoutEquipmentKind kind, std::string_view id) const {
  if (!Find(kind, id)) {
    return std::unexpected(
        std::format("missing or wrong-kind equipment template '{}'", id));
  }
  return {};
}

std::expected<void, std::string> EquipmentTemplateCatalog::ValidateEnemyBinding(
    const LoadoutDefinition& loadout, const BodyPlanDefinition& plan,
    const EnemyLootDefinition& loot) const {
  if (auto valid = ValidateLoadoutBodyPlan(loadout, plan); !valid) {
    return valid;
  }
  if (auto valid = CheckEquipmentReferences(loadout, *this); !valid) {
    return std::unexpected(
        std::format("loadout {}: {}", loadout.id, valid.error()));
  }
  for (const auto& roll : loot.rolls) {
    const auto context = std::format("loadout {}, loot {}, roll {}", loadout.id,
                                     loot.id, roll.id);
    if (roll.source == EnemyLootSource::kArmor &&
        std::ranges::find(plan.parts, roll.limb, &BodyPartDefinition::part) ==
            plan.parts.end()) {
      return std::unexpected(
          std::format("{}: part '{}' is absent from body plan {}", context,
                      roll.limb, plan.id));
    }
    const auto slot = EquipmentForRoll(loadout, roll);
    if (!slot) {
      return std::unexpected(std::format("{}: unknown loot source", context));
    }
    if (roll.chance.numerator == 0) continue;
    if (slot->id == nullptr) {
      return std::unexpected(std::format(
          "{}: positive drop chance from absent equipment", context));
    }
    if (slot->kind == LoadoutEquipmentKind::kWeapon) {
      const auto ref = Find(slot->kind, *slot->id);
      const auto* weapon = ref ? Weapon(*ref) : nullptr;
      if (weapon == nullptr) {
        return std::unexpected(
            std::format("{}: invalid weapon template reference", context));
      }
      if (!weapon->grip) {
        return std::unexpected(std::format(
            "{}: positive drop chance from blade-only weapon", context));
      }
    }
  }
  return {};
}

std::array<CatalogTableSource, kEquipmentTemplateTableCount>
EquipmentTemplateCatalogSources() {
  return {{{kSpecs[kWeapons], Platform::Utf8Path(kPaths[kWeapons])},
           {kSpecs[kShields], Platform::Utf8Path(kPaths[kShields])},
           {kSpecs[kGemSets], Platform::Utf8Path(kPaths[kGemSets])},
           {kSpecs[kSockets], Platform::Utf8Path(kPaths[kSockets])}}};
}

}  // namespace VS::Content
