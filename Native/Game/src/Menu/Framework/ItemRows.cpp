// Hand-maintained (tools/port/owned.csv).
#include "Menu/Framework/ItemRows.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ItemHelpText.hpp"
#include "Items/EquipmentStats.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::Framework {
namespace {

// decomp: local statics of vs_mainMenu_getEquipmentMaxStats
// (src/MENU/MAINMENU.PRG/C48.c:204, src/MENU/MAINMENU.PRG/C48.c:213); the max
// table's fourth entry (8192) is never read.
constexpr std::array<int, 11> kSubmaxThresholds{
    10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 32767,
};
constexpr std::array<int, 3> kMaxThresholds{50, 95, 32767};
constexpr int kRankShift = 8;
constexpr int kKeyShift = 16;
constexpr int kAffinityKeyBase = 6;
constexpr std::uint32_t kRankMask = 0xFF;
// Row types: the icon in bits 26-31, the material in bits 16-18 and a misc
// item's count from bit 9.
constexpr int kRowIconShift = 26;
constexpr int kRowMaterialShift = 16;
constexpr std::uint32_t kRowMaterialMask = 7;
constexpr std::uint32_t kShieldRowType = 0x3C000000;
constexpr std::uint32_t kGripIconBase = 10;
constexpr std::uint32_t kArmorIconBase = 14;
constexpr std::uint8_t kShieldGemIcon = 0x16;

constexpr std::uint8_t kAccessoryCategory = 7;

// The detail screens' component rows: rows 11 and up, sixteen pixels apart,
// right-aligned to the screen edge.
constexpr int kComponentRowBase = 10;
constexpr int kComponentRowPitch = 16;
constexpr int kComponentRowTop = 18;
constexpr int kScreenWidth = 320;
constexpr int kPartRowWidth = 158;
constexpr int kGemRowWidth = 151;
constexpr int kBladeRow = 1;
constexpr int kGripRow = 2;
constexpr int kFirstWeaponGemRow = 3;
constexpr int kFirstShieldGemRow = 1;

const TextRef kEmptyText{.source = TextSource::kEmpty};
}  // namespace

const Content::ItemDefinition* ItemTextHost::NamedDefinition(
    std::string_view id) {
  if (id.empty()) return nullptr;
  const auto* inventory = Inventory();
  if (!inventory) return nullptr;
  const auto& catalog = inventory->Items();
  const auto ref = catalog.Find(id);
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  return item && !item->name.empty() ? item : nullptr;
}

RowText DetailRowText::View() const {
  return {
      .name = {reinterpret_cast<const std::uint8_t*>(name.data()), name.size()},
      .description = {reinterpret_cast<const std::uint8_t*>(description.data()),
                      description.size()},
      .name_id = name_id,
      .help_id = help_id,
      .detail = detail};
}

const Content::ItemDefinition* ItemTextHost::PartDefinition(
    const Items::EquipmentPart& part) {
  if (!part.definition.empty()) return NamedDefinition(part.definition);
  const auto* inventory = Inventory();
  if (!inventory || part.id == 0) return nullptr;
  const auto& catalog = inventory->Items();
  const auto ref = catalog.FindLegacy(part.id);
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  return item && !item->name.empty() ? item : nullptr;
}

std::optional<Items::WeaponLoadout> ItemTextHost::InventoryWeaponLoadout(
    Items::ItemHandle weapon) {
  const auto* inventory = Inventory();
  if (inventory == nullptr) {
    Refuse("item rows: no inventory model is bound");
    return std::nullopt;
  }
  Items::WeaponLoadout loadout{};
  const auto result =
      Items::LoadInventoryWeaponStats(loadout, weapon, *inventory);
  if (!result) {
    Refuse(result.error());
    return std::nullopt;
  }
  return loadout;
}

std::optional<Items::ShieldLoadout> ItemTextHost::InventoryShieldLoadout(
    Items::ItemHandle shield) {
  const auto* inventory = Inventory();
  if (inventory == nullptr) {
    Refuse("item rows: no inventory model is bound");
    return std::nullopt;
  }
  Items::ShieldLoadout loadout{};
  const auto result =
      Items::LoadInventoryShieldStats(loadout, shield, *inventory);
  if (!result) {
    Refuse(result.error());
    return std::nullopt;
  }
  return loadout;
}

namespace {

std::uint32_t PartRowType(std::uint32_t category, std::uint32_t material) {
  return (category << kRowIconShift) + (material << kRowMaterialShift);
}

ItemRowText RefusedRow(ItemTextHost& host, std::span<std::uint8_t> buffer,
                       std::string_view what, std::optional<TextRef> name) {
  host.Refuse(what);
  if (!buffer.empty()) {
    buffer.front() = Render::kTextTerminator;
  }
  return {.name = name, .description = TextRef{.source = TextSource::kEmpty}};
}

template <typename Item>
std::expected<Items::EquipmentPart, std::string> ReadPart(
    ItemTextHost& host, const Item& item,
    std::expected<void, std::string> (*read)(Items::EquipmentPart&, const Item&,
                                             const Content::ItemCatalog&)) {
  const auto* inventory = host.Inventory();
  if (inventory == nullptr) {
    return std::unexpected("item text: no inventory model is bound");
  }
  Items::EquipmentPart part{};
  const auto result = read(part, item, inventory->Items());
  if (!result) {
    return std::unexpected(result.error());
  }
  return part;
}

MenuRow* PlaceComponentRow(ItemRowsHost& host, ComponentSlot slot, int width,
                           std::optional<std::string_view> definition) {
  const int x = kScreenWidth - width;
  const RowPlacement placement{
      .row = slot.base + slot.row,
      .x = x,
      .y = (slot.row * kComponentRowPitch) + kComponentRowTop,
      .w = width,
      .background_width = 0};
  MenuRow* item = nullptr;
  if (definition) {
    item = host.SetDefinitionRow(placement, *definition);
  } else {
    host.DeactivateRow(placement.row);
    item = host.SetMenuItemLabel(placement, "text.equipment.none");
  }
  if (!item) return nullptr;
  item->unselectable = static_cast<std::uint8_t>(!definition);
  if (slot.slide_in) {
    item->x = kScreenWidth;
    item->state = RowState::kSlideX;
    item->target0 = static_cast<std::int16_t>(x);
  }
  return item;
}

MenuRow* GemSlotRow(ItemRowsHost& host, const Items::InventoryModel& inventory,
                    ComponentSlot slot, std::optional<std::uint16_t> socket,
                    bool shield) {
  const Items::GemItem* gem = nullptr;
  if (socket) {
    const auto handle =
        inventory.HandleAt(Items::InventoryTable::kGem, *socket);
    gem = handle ? inventory.Gem(*handle) : nullptr;
    if (!gem) {
      host.Refuse("item text: the slot's gem is missing");
      return nullptr;
    }
  }
  return PlaceGemComponent(host, slot, gem, shield);
}
}  // namespace

MenuRow* ItemRowsHost::SetDefinitionRow(const RowPlacement& placement,
                                        std::string_view definition) {
  const auto* inventory = Inventory();
  if (!inventory) {
    Refuse("item text: no inventory model is bound");
    return nullptr;
  }
  const auto& catalog = inventory->Items();
  const auto ref = catalog.Find(definition);
  const auto* item = ref ? catalog.Get(*ref) : nullptr;
  if (!item) {
    Refuse("item text: unknown equipment definition");
    return nullptr;
  }
  if (!item->name.empty()) {
    DeactivateRow(placement.row);
    return SetMenuItemLabel(placement, item->name);
  }
  Refuse("item text: equipment definition has no name");
  return nullptr;
}

MenuRow* PlaceBladeComponent(ItemRowsHost& host, ComponentSlot slot,
                             const Items::BladeItem& blade) {
  const auto part = ReadPart(host, blade, Items::ReadInventoryBladeStats);
  if (!part) {
    host.Refuse(part.error());
    return nullptr;
  }
  auto* row = PlaceComponentRow(host, slot, kPartRowWidth, blade.definition);
  if (row) {
    row->row_icon = part->category;
    row->material =
        static_cast<std::uint8_t>(part->material & kRowMaterialMask);
  }
  return row;
}

MenuRow* PlaceGripComponent(ItemRowsHost& host, ComponentSlot slot,
                            const Items::GripItem& grip) {
  auto* row = PlaceComponentRow(host, slot, kPartRowWidth, grip.definition);
  if (row) {
    row->row_icon = static_cast<std::uint8_t>(grip.category + kGripIconBase);
    row->material = 0;
  }
  return row;
}

MenuRow* PlaceGemComponent(ItemRowsHost& host, ComponentSlot slot,
                           const Items::GemItem* gem, bool shield) {
  auto* row = PlaceComponentRow(
      host, slot, kGemRowWidth,
      gem ? std::optional<std::string_view>(gem->definition) : std::nullopt);
  if (row) {
    row->row_icon = kShieldGemIcon;
    if (!shield) row->material = 0;
  }
  return row;
}

std::expected<std::optional<StandaloneItemRow>, std::string> StandaloneRow(
    const Items::InventoryModel& inventory, Items::ItemHandle item) {
  if (const auto valid = inventory.Check(item); !valid) {
    return std::unexpected(valid.error());
  }
  std::string_view id;
  std::uint32_t flags = 0;
  if (const auto* stack = inventory.Misc(item)) {
    id = stack->definition;
    flags = StackRowType(stack->count);
  } else if (const auto* gem = inventory.Gem(item)) {
    id = gem->definition;
    flags = kGemRowType;
  } else if (const auto* armor = inventory.Armor(item);
             armor && armor->category == kAccessoryCategory) {
    id = armor->definition;
    Items::EquipmentPart part;
    if (auto read =
            Items::ReadInventoryArmorStats(part, *armor, inventory.Items());
        !read) {
      return std::unexpected(read.error());
    }
    flags = PartRowType(part.category + kArmorIconBase, part.material);
  } else {
    return std::nullopt;
  }
  const auto ref = inventory.Items().Find(id);
  const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
  if (!definition) {
    return std::unexpected("item list has an unknown definition");
  }
  if (definition->name.empty()) return std::nullopt;
  return StandaloneItemRow{definition->name, definition->help, flags};
}

// decomp: MAINMENU.PRG vs_mainMenu_getEquipmentMaxStats
// (src/MENU/MAINMENU.PRG/C48.c:94)
int EquipmentTitleRanks(const Items::ClassAffinityCurrent& totals) {
  int max_value = 0;
  int submax_value = 0;
  int key = 0;
  int is_affinity = 0;
  const auto consider = [&](int value, int index, bool affinity) {
    if (max_value < value) {
      submax_value = max_value;
      max_value = value;
      key = index;
      if (affinity) {
        is_affinity = 1;
      }
    } else if (submax_value < value) {
      submax_value = value;
    }
  };
  for (std::size_t index = 0; index < Items::kClassCount; ++index) {
    consider(totals.classes[1][index], static_cast<int>(index), false);
  }
  for (std::size_t index = 0; index < Items::kAffinityCount; ++index) {
    consider(totals.affinities[1][index], static_cast<int>(index), true);
  }
  const auto rank = [](int value, std::span<const int> thresholds) {
    const auto found = std::ranges::find_if(
        thresholds, [value](int threshold) { return value < threshold; });
    return found == thresholds.end()
               ? 0
               : static_cast<int>(found - thresholds.begin());
  };
  const int submax_rank = rank(submax_value, kSubmaxThresholds);
  const int max_rank = rank(max_value, kMaxThresholds);
  return submax_rank + (max_rank << kRankShift) +
         (((is_affinity * kAffinityKeyBase) + key) << kKeyShift);
}

namespace {
std::expected<void, std::string> SetMaterial(Content::EquipmentDetail& detail,
                                             ItemTextHost& host,
                                             const Items::EquipmentPart& part) {
  std::uint32_t number = part.material;
  if (!part.material_id.empty()) {
    const auto* inventory = host.Inventory();
    if (!inventory) {
      return std::unexpected("item text: no inventory model is bound");
    }
    const auto* material = inventory->Items().Material(part.material_id);
    if (!material) {
      return std::unexpected("item text: unknown material " + part.material_id);
    }
    if (!material->name.empty()) {
      const auto name = inventory->Items().MaterialName(material->id);
      if (!name) return std::unexpected(name.error());
      detail.material_name.assign(name->begin(), name->end());
      return {};
    }
    if (!material->legacy_id)
      return std::unexpected("item text: material without a name");
    number = *material->legacy_id;
  }
  if (number == 0 || number > Content::kMaterialTextIds.size()) {
    return std::unexpected("item text: material outside the named materials");
  }
  detail.material = Content::kMaterialTextIds.at(number - 1);
  return {};
}

void SetTitle(Content::EquipmentDetail& detail,
              const Items::ClassAffinityCurrent& stats, std::string_view base,
              const Content::PrestigeTitles& titles) {
  const auto ranks = static_cast<std::uint32_t>(EquipmentTitleRanks(stats));
  const auto prefix = ranks & kRankMask;
  const auto rank = (ranks >> kRankShift) & kRankMask;
  detail.prefix = prefix == 0 ? Content::kNoEquipmentPrefix
                              : Content::kEquipmentPrefixes.at(prefix - 1);
  detail.title =
      rank == 0 ? base
                : std::string_view(titles.at(ranks >> kKeyShift).at(rank - 1));
}

ItemRowText ArmorRow(ItemTextHost& host, const Items::EquipmentPart& part,
                     const Items::ClassAffinityCurrent& stats,
                     std::string_view name, std::uint32_t type, bool shield) {
  const auto category = shield ? 1U : static_cast<unsigned>(part.category);
  if (category == 0 || category > Content::kArmorTypeLabels.size()) {
    return RefusedRow(host, {}, "item text: invalid armor category",
                      kEmptyText);
  }
  Content::EquipmentDetail detail{
      .line = Content::kArmorLine,
      .category = Content::kArmorTypeLabels.at(category - 1)};
  if (auto valid = SetMaterial(detail, host, part); !valid) {
    return RefusedRow(host, {}, valid.error(), kEmptyText);
  }
  SetTitle(detail, stats, Content::kArmorBaseTitles.at(category - 1),
           Content::ArmorPrestigeTitles());
  return {.name = std::nullopt,
          .description = TextRef{.detail = std::move(detail)},
          .row_type = type,
          .name_id = name,
          .help_id = std::string_view{}};
}
}  // namespace

std::expected<Content::EquipmentDetail, std::string> BladeDetail(
    ItemTextHost& host, const Items::EquipmentPart& blade) {
  const auto hands = host.WeaponHands();
  if (blade.category == 0 || blade.category > hands.size() ||
      blade.category > Content::kWeaponTypeLabels.size()) {
    return std::unexpected("item text: blade category past the hand table");
  }
  const auto category = blade.category - 1U;
  const auto hand = hands[category];
  if (blade.damage_type == 0 ||
      blade.damage_type > Content::kAttackTypeLabels.size() ||
      hand >= Content::kWeaponHandLabels.size()) {
    return std::unexpected("item text: invalid damage type or hand count");
  }
  Content::EquipmentDetail detail{
      .line = Content::kWeaponLine,
      .category = Content::kWeaponTypeLabels.at(category),
      .damage = Content::kAttackTypeLabels.at(blade.damage_type - 1),
      .hands = Content::kWeaponHandLabels.at(hand)};
  if (auto valid = SetMaterial(detail, host, blade); !valid) {
    return std::unexpected(valid.error());
  }
  return detail;
}

std::expected<Content::EquipmentDetail, std::string> GripDetail(
    const Items::EquipmentPart& grip) {
  if (grip.category == 0 || grip.category > Content::kGripDescriptions.size()) {
    return std::unexpected("item text: invalid grip category");
  }
  return Content::EquipmentDetail{
      .line = Content::kGripLine,
      .grip = Content::kGripDescriptions.at(grip.category - 1)};
}

// decomp: MAINMENU.PRG vs_mainMenu_setWeaponRow
// (src/MENU/MAINMENU.PRG/2D10.c:133)
ItemRowText FormatWeaponRow(ItemTextHost& host,
                            const Items::WeaponLoadout& weapon,
                            std::span<std::uint8_t> buffer) {
  const Items::EquipmentPart& blade = weapon.blade;
  auto detail = BladeDetail(host, blade);
  if (!detail) return RefusedRow(host, buffer, detail.error(), std::nullopt);
  if (blade.category > Content::kWeaponBaseTitles.size()) {
    return RefusedRow(host, buffer, "item text: missing weapon title",
                      std::nullopt);
  }
  SetTitle(*detail, weapon.class_affinity,
           Content::kWeaponBaseTitles.at(blade.category - 1),
           Content::WeaponPrestigeTitles());
  return {.name = std::nullopt,
          .description = TextRef{.detail = std::move(*detail)},
          .row_type = PartRowType(blade.category, blade.material),
          .help_id = std::string_view{}};
}

// decomp: MAINMENU.PRG vs_mainMenu_setWeaponRowFromInventory
// (src/MENU/MAINMENU.PRG/2D10.c:172)
ItemRowText FormatInventoryWeaponRow(ItemTextHost& host,
                                     Items::ItemHandle weapon,
                                     std::span<std::uint8_t> buffer) {
  const TextRef name{.source = TextSource::kWeaponName, .item = weapon};
  const auto* inventory = host.Inventory();
  const auto loadout =
      inventory != nullptr && inventory->Weapon(weapon) != nullptr
          ? host.InventoryWeaponLoadout(weapon)
          : std::nullopt;
  if (!loadout) {
    return RefusedRow(host, buffer,
                      "item text: no stats for the weapon's inventory table",
                      name);
  }
  ItemRowText row = FormatWeaponRow(host, *loadout, buffer);
  row.name = name;
  return row;
}

// decomp: MAINMENU.PRG vs_mainMenu_setBladeRow
// (src/MENU/MAINMENU.PRG/2D10.c:188)
ItemRowText FormatBladeRow(ItemTextHost& host, const Items::BladeItem& blade,
                           std::span<std::uint8_t> buffer) {
  return FormatPartRow(host, blade, buffer);
}

// decomp: MAINMENU.PRG vs_mainMenu_setGripRow
// (src/MENU/MAINMENU.PRG/2D10.c:212)
ItemRowText FormatGripRow(ItemTextHost& host, const Items::GripItem& grip,
                          std::span<std::uint8_t> buffer) {
  return FormatPartRow(host, grip, buffer);
}

ItemRowText FormatPartRow(ItemTextHost& host, const Items::BladeItem& blade,
                          std::span<std::uint8_t> buffer) {
  const auto* item = host.NamedDefinition(blade.definition);
  if (!item)
    return RefusedRow(host, buffer, "item text: blade has no named definition",
                      kEmptyText);
  const auto part = ReadPart(host, blade, Items::ReadInventoryBladeStats);
  if (!part) return RefusedRow(host, buffer, part.error(), kEmptyText);
  auto detail = BladeDetail(host, *part);
  if (!detail) return RefusedRow(host, buffer, detail.error(), kEmptyText);
  return {.name = std::nullopt,
          .description = TextRef{.detail = std::move(*detail)},
          .row_type = PartRowType(part->category, part->material),
          .name_id = item->name,
          .help_id = item->help};
}

ItemRowText FormatPartRow(ItemTextHost& host, const Items::GripItem& grip,
                          std::span<std::uint8_t> buffer) {
  const auto* item = host.NamedDefinition(grip.definition);
  if (!item)
    return RefusedRow(host, buffer, "item text: grip has no named definition",
                      kEmptyText);
  const auto part = ReadPart(host, grip, Items::ReadInventoryGripStats);
  if (!part) return RefusedRow(host, buffer, part.error(), kEmptyText);
  auto detail = GripDetail(*part);
  if (!detail) return RefusedRow(host, buffer, detail.error(), kEmptyText);
  return {.name = std::nullopt,
          .description = TextRef{.detail = std::move(*detail)},
          .row_type = (part->category + kGripIconBase) << kRowIconShift,
          .name_id = item->name,
          .help_id = item->help};
}

ItemRowText FormatPartRow(ItemTextHost& host, const Items::GemItem& gem,
                          std::span<std::uint8_t> buffer) {
  const auto* item = host.NamedDefinition(gem.definition);
  if (!item)
    return RefusedRow(host, buffer, "item text: gem has no named definition",
                      kEmptyText);
  if (item->kind != Content::ItemKind::kGem) {
    return RefusedRow(host, buffer, "item text: expected a gem", kEmptyText);
  }
  return {.name = std::nullopt,
          .description = std::nullopt,
          .row_type = kGemRowType,
          .name_id = item->name,
          .help_id = item->help};
}

// decomp: MAINMENU.PRG vs_mainMenu_setShieldRow
// (src/MENU/MAINMENU.PRG/2D10.c:229)
ItemRowText FormatShieldRow(ItemTextHost& host,
                            const Items::ShieldLoadout& shield,
                            std::span<std::uint8_t> buffer) {
  const Items::EquipmentPart& base = shield.base;
  const auto* named = host.PartDefinition(base);
  const auto type =
      (static_cast<std::uint32_t>(base.material) << kRowMaterialShift) +
      kShieldRowType;
  if (named)
    return ArmorRow(host, base, shield.class_affinity, named->name, type, true);
  return RefusedRow(host, buffer, "item text: shield has no named definition",
                    kEmptyText);
}

// decomp: MAINMENU.PRG vs_mainMenu_setShieldRowFromInventory
// (src/MENU/MAINMENU.PRG/2D10.c:262)
ItemRowText FormatInventoryShieldRow(ItemTextHost& host,
                                     Items::ItemHandle shield,
                                     std::span<std::uint8_t> buffer) {
  const auto* inventory = host.Inventory();
  const auto loadout =
      inventory != nullptr && inventory->Shield(shield) != nullptr
          ? host.InventoryShieldLoadout(shield)
          : std::nullopt;
  if (!loadout) {
    return RefusedRow(host, buffer,
                      "item text: no stats for the shield's inventory table",
                      TextRef{.source = TextSource::kEmpty});
  }
  return FormatShieldRow(host, *loadout, buffer);
}

// decomp: MAINMENU.PRG vs_mainMenu_setArmorRow
// (src/MENU/MAINMENU.PRG/2D10.c:276)
ItemRowText FormatArmorRow(ItemTextHost& host, const Items::ArmorLoadout& armor,
                           std::span<std::uint8_t> buffer) {
  const Items::EquipmentPart& base = armor.armor;
  const auto* named = host.PartDefinition(base);
  const auto type = PartRowType(base.category + kArmorIconBase, base.material);
  if (named) {
    if (base.category == kAccessoryCategory) {
      return {.name = std::nullopt,
              .description = std::nullopt,
              .row_type = type,
              .name_id = named->name,
              .help_id = named->help};
    }
    return ArmorRow(host, base, armor.class_affinity, named->name, type, false);
  }
  return RefusedRow(host, buffer, "item text: armor has no named definition",
                    kEmptyText);
}

// decomp: MAINMENU.PRG vs_mainMenu_setArmorRowFromInventory
// (src/MENU/MAINMENU.PRG/2D10.c:318)
ItemRowText FormatInventoryArmorRow(ItemTextHost& host,
                                    const Items::ArmorItem& armor,
                                    std::span<std::uint8_t> buffer) {
  const auto part = ReadPart(host, armor, Items::ReadInventoryArmorStats);
  if (!part) {
    return RefusedRow(host, buffer, part.error(), kEmptyText);
  }
  Items::ArmorLoadout loadout{};
  Items::BuildArmorStatsFromPart(
      loadout, {.equipment = *part, .material = part->material});
  return FormatArmorRow(host, loadout, buffer);
}

// decomp: MAINMENU.PRG vs_mainMenu_setGemRow
// (src/MENU/MAINMENU.PRG/2D10.c:327)
ItemRowText FormatGemRow(ItemTextHost& host, const Items::GemItem& gem,
                         std::span<std::uint8_t> buffer) {
  return FormatPartRow(host, gem, buffer);
}

// decomp: MAINMENU.PRG vs_mainMenu_setMiscRow
// (src/MENU/MAINMENU.PRG/2D10.c:340)
ItemRowText FormatMiscItemRow(ItemTextHost& host, const Items::MiscItem& misc,
                              std::span<std::uint8_t> buffer) {
  const auto* inventory = host.Inventory();
  if (inventory == nullptr) {
    return RefusedRow(host, buffer, "item text: no inventory model is bound",
                      kEmptyText);
  }
  const auto& catalog = inventory->Items();
  const auto reference = catalog.Find(misc.definition);
  const auto* definition = reference ? catalog.Get(*reference) : nullptr;
  if (definition == nullptr) {
    return RefusedRow(host, buffer, "item text: unknown misc item definition",
                      kEmptyText);
  }
  if (definition->kind < Content::ItemKind::kConsumable ||
      definition->kind > Content::ItemKind::kSigil) {
    return RefusedRow(host, buffer,
                      "item text: misc item definition has the wrong kind",
                      kEmptyText);
  }
  if (definition->name.empty()) {
    return RefusedRow(host, buffer, "item text: misc item has no name",
                      kEmptyText);
  }
  return {.name = std::nullopt,
          .description = std::nullopt,
          .row_type = StackRowType(misc.count),
          .name_id = definition->name,
          .help_id = definition->help};
}

// decomp: MAINMENU.PRG vs_mainMenu_initWeaponDetailsRow
// (src/MENU/MAINMENU.PRG/2D10.c:19)
MenuRow* CreateWeaponComponentRow(ItemRowsHost& host, int row,
                                  Items::ItemHandle handle, bool slide_in) {
  const auto* inventory = host.Inventory();
  const auto* weapon =
      inventory == nullptr ? nullptr : inventory->Weapon(handle);
  if (weapon == nullptr) {
    host.Refuse("weapon component row: no such weapon");
    return nullptr;
  }
  const ComponentSlot placement{kComponentRowBase, row, slide_in};
  if (row == kBladeRow) {
    const auto blade_handle =
        inventory->HandleAt(Items::InventoryTable::kBlade, weapon->blade);
    const auto* blade =
        blade_handle ? inventory->Blade(*blade_handle) : nullptr;
    if (blade == nullptr) {
      host.Refuse("weapon component row: the weapon's blade is missing");
      return nullptr;
    }
    return PlaceBladeComponent(host, placement, *blade);
  }
  const auto grip_handle =
      inventory->HandleAt(Items::InventoryTable::kGrip, weapon->grip);
  const auto* grip = grip_handle ? inventory->Grip(*grip_handle) : nullptr;
  if (grip == nullptr) {
    host.Refuse("weapon component row: the weapon's grip is missing");
    return nullptr;
  }
  if (row == kGripRow) return PlaceGripComponent(host, placement, *grip);
  const int slot = row - kFirstWeaponGemRow;
  if (slot >= grip->gem_capacity) {
    host.DeactivateRow(row + kComponentRowBase);
    return nullptr;
  }
  if (slot < 0 || static_cast<std::size_t>(slot) >= weapon->gems.size()) {
    host.Refuse("weapon component row: a gem slot past the weapon");
    return nullptr;
  }
  return GemSlotRow(host, *inventory, placement,
                    weapon->gems[static_cast<std::size_t>(slot)], false);
}

// decomp: MAINMENU.PRG vs_mainMenu_initShieldDetailsRow
// (src/MENU/MAINMENU.PRG/2D10.c:84)
MenuRow* CreateShieldGemRow(ItemRowsHost& host, int row,
                            Items::ItemHandle handle, bool slide_in) {
  const auto* inventory = host.Inventory();
  const auto* shield =
      inventory == nullptr ? nullptr : inventory->Shield(handle);
  if (shield == nullptr) {
    host.Refuse("shield gem row: no such shield");
    return nullptr;
  }
  const int slot = row - kFirstShieldGemRow;
  if (slot >= shield->base.gem_capacity) {
    host.DeactivateRow(row + kComponentRowBase);
    return nullptr;
  }
  if (slot < 0 || static_cast<std::size_t>(slot) >= shield->gems.size()) {
    host.Refuse("shield gem row: a gem slot past the shield");
    return nullptr;
  }
  return GemSlotRow(host, *inventory, {kComponentRowBase, row, slide_in},
                    shield->gems[static_cast<std::size_t>(slot)], true);
}

bool ItemTextLoadState::Ready(const Content::DataStore* store) const {
  return owner && store && store->SaveText() && store->Items() == owner.get();
}

// decomp: MAINMENU.PRG vs_mainMenu_loadItemText
// (src/MENU/MAINMENU.PRG/2D10.c:1121)
std::expected<void, std::string> LoadItemText(ItemTextLoadState& state,
                                              const Content::DataStore* store) {
  state.owner.reset();
  if (!store || !store->Items() || !store->SaveText()) {
    return std::unexpected("item text: missing item or text catalog");
  }
  if (auto valid = Content::ValidateEquipmentText(store->SaveText()->catalog);
      !valid) {
    return valid;
  }
  state.owner = store->ItemsShared();
  return {};
}

// decomp: MAINMENU.PRG vs_mainMenu_ensureItemTextUnloaded
// (src/MENU/MAINMENU.PRG/2D10.c:1163)
void UnloadItemTextWhenReady(ItemTextLoadState& state) { state.owner.reset(); }
}  // namespace VS::Menu::Framework
