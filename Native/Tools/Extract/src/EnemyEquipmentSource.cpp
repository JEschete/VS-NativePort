#include "Extract/EnemyEquipmentSource.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ArmorTemplateCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/LoadoutCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/WeaponComponentCatalog.hpp"

namespace VS::Extract {
namespace {

using enemy_source::Cells;
using enemy_source::Fields;
using enemy_source::kSourceGems;
using enemy_source::kSourceLimbs;
using enemy_source::Overrides;
using enemy_source::SourceFields;
constexpr std::uint32_t kSourceGripItemOffset = 95;
constexpr std::uint32_t kSourceGemItemOffset = 260;
constexpr std::uint32_t kSourceArmorItemOffset = 126;
enum EquipmentTable : std::size_t { kWeapons, kShields, kGemSets, kGemSockets };
std::uint32_t SubIdOffset(Content::ItemKind kind) {
  switch (kind) {
    case Content::ItemKind::kBlade:
      return 0;
    case Content::ItemKind::kGrip:
      return kSourceGripItemOffset;
    case Content::ItemKind::kGem:
      return kSourceGemItemOffset;
    default:
      return kSourceArmorItemOffset;
  }
}

std::expected<const Content::ItemDefinition*, std::string> PartItem(
    const Fields& fields, const Content::ItemCatalog& items) {
  const auto number = fields.at("item_id").value;
  if (number == 0) {
    for (const auto& [column, field] : fields) {
      if (field.value != 0) {
        return std::unexpected(
            std::format("{}: '{}' is nonzero without an item",
                        fields.at("part").text, column));
      }
    }
    return nullptr;
  }
  const auto ref = items.FindLegacy(static_cast<std::uint32_t>(number));
  const auto* item = ref ? items.Get(*ref) : nullptr;
  if (item == nullptr) {
    return std::unexpected(
        std::format("{}: missing item {}", fields.at("part").text, number));
  }
  if (fields.at("sub_id").value != number - SubIdOffset(item->kind)) {
    return std::unexpected(fields.at("part").text +
                           ": sub_id disagrees with item identity");
  }
  return item;
}

bool IsArmor(Content::ItemKind kind) {
  return kind == Content::ItemKind::kHelm ||
         kind == Content::ItemKind::kBreastArmor ||
         kind == Content::ItemKind::kLeggings ||
         kind == Content::ItemKind::kGlove;
}

bool WornKindMatches(Content::LoadoutEquipmentKind slot,
                     Content::ItemKind item) {
  switch (slot) {
    case Content::LoadoutEquipmentKind::kShield:
      return item == Content::ItemKind::kShield;
    case Content::LoadoutEquipmentKind::kAccessory:
      return item == Content::ItemKind::kAccessory;
    case Content::LoadoutEquipmentKind::kArmor:
      return IsArmor(item);
    case Content::LoadoutEquipmentKind::kWeapon:
      return false;
  }
  return false;
}

class EquipmentImporter {
 public:
  EquipmentImporter(const SourceFields& source,
                    const EnemyEquipmentBinding& binding,
                    const Content::BodyPlanDefinition& body,
                    const Content::ItemCatalog& items)
      : source_(source), binding_(binding), body_(body), items_(items) {
    result_.loadout = "loadout." + binding.enemy;
    result_.loot = "loot." + binding.enemy;
    Append(Content::WeaponComponentCatalogSources());
    const std::array armor{Content::ArmorTemplateCatalogSource()};
    Append(armor);
    Append(Content::EquipmentTemplateCatalogSources());
    Append(Content::LoadoutCatalogSources());
    Append(Content::EnemyLootCatalogSources());
  }

  std::expected<ImportedEnemyEquipment, std::string> Run() {
    auto name = WeaponName();
    if (!name) return std::unexpected(name.error());
    auto weapon = Weapon(*name);
    if (!weapon) return std::unexpected(weapon.error());
    auto shield = Shield();
    if (!shield) return std::unexpected(shield.error());
    auto accessory = Worn(
        "accessory", Content::LoadoutEquipmentKind::kAccessory,
        source_.parts.at("accessory").at("material").value, {}, "accessory");
    if (!accessory) return std::unexpected(accessory.error());
    if (auto done = Add(Content::LoadoutTableSpec(),
                        {result_.loadout, "", *weapon, *shield, *accessory,
                         weapon->empty() ? *name : ""});
        !done) {
      return std::unexpected(done.error());
    }
    if (auto done = Add(Content::EnemyLootTableSpec(), {result_.loot}); !done) {
      return std::unexpected(done.error());
    }
    for (const auto slot : {"weapon", "shield", "accessory"}) {
      if (auto done =
              Roll(slot, {},
                   source_.enemy.at(std::string(slot) + "_drop_rate").value);
          !done) {
        return std::unexpected(done.error());
      }
    }
    if (auto done = Armor(); !done) {
      return std::unexpected(done.error());
    }
    return std::move(result_);
  }

 private:
  void Append(std::span<const Content::CatalogTableSource> sources) {
    for (const auto& source : sources) {
      result_.tables.push_back({.source = source, .rows = {}});
    }
  }

  std::string Id(std::string_view family, std::string_view slot) const {
    return std::format("{}.{}.{}", family, binding_.enemy, slot);
  }

  std::expected<void, std::string> Add(const Content::TableSpec& spec,
                                       Cells cells) {
    auto checked = Content::ReadTableRow(spec, cells, binding_.enemy, 1);
    if (!checked) return std::unexpected(checked.error());
    for (auto& table : result_.tables) {
      if (table.source.spec.name == spec.name) {
        table.rows.push_back(std::move(cells));
        return {};
      }
    }
    return std::unexpected("unregistered enemy import table " +
                           std::string(spec.name));
  }

  std::expected<void, std::string> AddPart(const Content::TableSpec& spec,
                                           const Fields& fields,
                                           Overrides overrides) {
    overrides.emplace("extends", "");
    auto cells = enemy_source::Project(spec, fields, overrides);
    if (!cells) return std::unexpected(cells.error());
    return Add(spec, std::move(*cells));
  }

  std::expected<std::string, std::string> Component(
      std::string_view slot, Content::ItemKind kind,
      const Content::TableSpec& spec, Overrides overrides = {}) {
    const auto& fields = source_.parts.at(std::string(slot));
    auto item = PartItem(fields, items_);
    if (!item) return std::unexpected(item.error());
    if (*item == nullptr) return std::string{};
    if ((*item)->kind != kind) {
      return std::unexpected(std::string(slot) + ": wrong item kind");
    }
    const auto id = Id(spec.name, slot);
    overrides.emplace("id", id);
    overrides.emplace("item", (*item)->id);
    if (auto done = AddPart(spec, fields, std::move(overrides)); !done) {
      return std::unexpected(done.error());
    }
    return id;
  }

  std::expected<std::string, std::string> Worn(
      std::string_view slot, Content::LoadoutEquipmentKind kind,
      std::int64_t material, std::string_view model, std::string_view role) {
    const auto& fields = source_.parts.at(std::string(slot));
    auto item = PartItem(fields, items_);
    if (!item) return std::unexpected(item.error());
    if (*item == nullptr) {
      if (material != 0 || !model.empty()) {
        return std::unexpected(std::string(slot) +
                               ": material or appearance without equipment");
      }
      return std::string{};
    }
    if (!WornKindMatches(kind, (*item)->kind)) {
      return std::unexpected(std::string(slot) + ": wrong worn item kind");
    }
    if (fields.at("category").text != Content::ItemKindName((*item)->kind)) {
      return std::unexpected(std::string(slot) +
                             ": category disagrees with item identity");
    }
    if (kind == Content::LoadoutEquipmentKind::kShield && model.empty()) {
      return std::unexpected("shield requires its source appearance");
    }
    const auto id = Id("armor-loadouts", role);
    if (auto done =
            AddPart(Content::ArmorTemplateTableSpec(), fields,
                    {{"id", id},
                     {"item", (*item)->id},
                     {"material", std::string(Content::kMaterialIds.at(
                                      static_cast<std::size_t>(material)))},
                     {"model", std::string(model)}});
        !done) {
      return std::unexpected(done.error());
    }
    return id;
  }

  std::expected<std::string, std::string> Gems(std::string_view equipment,
                                               std::int64_t capacity) {
    if (capacity < 0 || capacity > static_cast<std::int64_t>(kSourceGems)) {
      return std::unexpected(std::string(equipment) +
                             ": capacity exceeds source gem slots");
    }
    const auto specs = Content::EquipmentTemplateCatalogSources();
    const auto set = Id("gem-set", equipment);
    if (capacity != 0) {
      if (auto done = Add(specs[kGemSets].spec, {set}); !done) {
        return std::unexpected(done.error());
      }
    }
    for (std::size_t at = 0; at < kSourceGems; ++at) {
      const auto slot = std::format("{}.gem{}", equipment, at + 1);
      auto gem = Component(slot, Content::ItemKind::kGem,
                           Content::GemTemplateTableSpec());
      if (!gem) return std::unexpected(gem.error());
      if (at >= static_cast<std::size_t>(capacity)) {
        if (!gem->empty()) return std::unexpected(slot + ": beyond capacity");
        continue;
      }
      if (auto done = Add(specs[kGemSockets].spec,
                          {Id("gem-socket", slot), set, std::to_string(at),
                           gem->empty() ? "none" : *gem});
          !done) {
        return std::unexpected(done.error());
      }
    }
    return capacity == 0 ? std::string{} : set;
  }

  std::expected<std::string, std::string> Weapon(const std::string& text) {
    const auto material = source_.enemy.at("weapon_material").value;
    auto blade =
        Component("weapon.blade", Content::ItemKind::kBlade,
                  Content::BladeTemplateTableSpec(),
                  {{"material", std::string(Content::kMaterialIds.at(
                                    static_cast<std::size_t>(material)))},
                   {"model", binding_.weapon_model}});
    if (!blade) return std::unexpected(blade.error());
    auto grip = Component("weapon.grip", Content::ItemKind::kGrip,
                          Content::GripTemplateTableSpec());
    if (!grip) return std::unexpected(grip.error());
    auto gems =
        Gems("weapon", source_.parts.at("weapon.grip").at("gem_slots").value);
    if (!gems) return std::unexpected(gems.error());
    if (blade->empty()) {
      if (!grip->empty() || !gems->empty() || material != 0 ||
          !binding_.weapon_model.empty()) {
        return std::unexpected("weapon payload without a blade");
      }
      return std::string{};
    }
    if (binding_.weapon_model.empty()) {
      return std::unexpected("blade requires its source appearance");
    }
    const auto id = Id("weapon-loadout", "weapon");
    const auto specs = Content::EquipmentTemplateCatalogSources();
    if (auto done =
            Add(specs[kWeapons].spec, {id, "", *blade, *grip, text, *gems});
        !done) {
      return std::unexpected(done.error());
    }
    return id;
  }

  std::expected<std::string, std::string> WeaponName() {
    const auto& name = source_.enemy.at("weapon_name").text;
    if (name.empty()) return std::string{};
    const auto text = Id("text", "weapon-name");
    if (auto valid = Content::ParseNativeText(name, text); !valid) {
      return std::unexpected(valid.error());
    }
    result_.strings.emplace(text, name);
    return text;
  }

  std::expected<std::string, std::string> Shield() {
    auto base = Worn("shield.base", Content::LoadoutEquipmentKind::kShield,
                     source_.enemy.at("shield_material").value,
                     binding_.shield_model, "shield");
    if (!base) return std::unexpected(base.error());
    auto gems =
        Gems("shield", source_.parts.at("shield.base").at("gem_slots").value);
    if (!gems) return std::unexpected(gems.error());
    if (base->empty()) {
      if (!gems->empty()) return std::unexpected("shield gems without a base");
      return std::string{};
    }
    const auto id = Id("shield-loadout", "shield");
    const auto specs = Content::EquipmentTemplateCatalogSources();
    if (auto done = Add(specs[kShields].spec, {id, "", *base, *gems}); !done) {
      return std::unexpected(done.error());
    }
    return id;
  }

  std::expected<void, std::string> Roll(std::string_view slot,
                                        std::string_view part,
                                        std::int64_t chance) {
    const auto role =
        part.empty() ? std::string(slot) : std::format("{}.{}", slot, part);
    return Add(Content::EnemyLootRollTableSpec(),
               {Id("loot-roll", role), result_.loot, std::to_string(roll_++),
                std::format("equipped-{}", slot), std::string(part),
                std::to_string(chance),
                std::to_string(Content::kImportedDropDenominator)});
  }

  std::expected<void, std::string> Armor() {
    for (std::size_t at = 0; at < kSourceLimbs; ++at) {
      const auto& part = body_.parts.at(at).part;
      const auto& limb = source_.limbs.at(at);
      auto armor = Worn(std::format("limb{}.armor", at),
                        Content::LoadoutEquipmentKind::kArmor,
                        limb.at("armor_material").value, {},
                        std::format("armor.{}", part));
      if (!armor) return std::unexpected(armor.error());
      if (!armor->empty()) {
        if (auto done =
                Add(Content::LoadoutArmorTableSpec(),
                    {Id("loadout-armor", part), result_.loadout, part, *armor});
            !done) {
          return done;
        }
      }
      if (auto done = Roll("armor", part, limb.at("armor_drop_rate").value);
          !done) {
        return done;
      }
    }
    return {};
  }

  const SourceFields& source_;
  const EnemyEquipmentBinding& binding_;
  const Content::BodyPlanDefinition& body_;
  const Content::ItemCatalog& items_;
  ImportedEnemyEquipment result_;
  std::size_t roll_ = 0;
};

}  // namespace

std::expected<ImportedEnemyEquipment, std::string> ImportEnemyEquipment(
    const Content::ZoneEnemyFields& source,
    const EnemyEquipmentBinding& binding,
    const Content::BodyPlanDefinition& body,
    const Content::ItemCatalog& items) {
  if (!Content::IsContentId(binding.enemy)) {
    return std::unexpected(
        "enemy equipment import requires a semantic enemy ID");
  }
  if (body.parts.size() != kSourceLimbs) {
    return std::unexpected(binding.enemy + ": source requires six body parts");
  }
  auto plans = Content::BodyPlanCatalog::Create({body});
  if (!plans) return std::unexpected(plans.error());
  auto fields = enemy_source::ReadSourceFields(source);
  if (!fields) return std::unexpected(fields.error());
  auto result =
      EquipmentImporter(*fields, binding, plans->Definitions().front(), items)
          .Run();
  if (!result) {
    return std::unexpected(binding.enemy + ": " + result.error());
  }
  return result;
}

}  // namespace VS::Extract
