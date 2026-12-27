#include "Menu/Status/ComponentDescriptions.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "Content/ItemCatalog.hpp"
#include "Items/EquipmentStats.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
namespace {
constexpr int kComponentRowBase = 20;
constexpr int kBladeRow = 1;
constexpr int kGripRow = 2;
constexpr int kFirstWeaponGemRow = 3;
constexpr int kWeaponRows = 6;
constexpr int kFirstShieldGemRow = 1;
constexpr int kShieldRows = 4;
constexpr int kFirstSocketElement = 9;
constexpr std::uint32_t kSocketMask = 0xF;
constexpr std::uint32_t kPpFlag = 1U << 5;
constexpr std::uint32_t kDpFlag = 1U << 6;
constexpr std::uint32_t kRangeRiskFlag = 1U << 4;
enum class DetailElement {
  kPp = 0,
  kDp = 1,
  kStat0 = 2,
  kStat1 = 3,
  kStat2 = 4,
  kStat3 = 5,
  kStat4 = 6,
  kStat5 = 7,
  kStat6 = 8,
  kComponent0 = 9,
  kComponent1 = 10,
  kComponent2 = 11,
  kComponent3 = 12,
  kComponent4 = 13,
  kComponent5 = 14,
  kComponent6 = 15,
  kRange = 16,
  kRisk = 17,
  kPrimary0 = 18,
  kPrimary1 = 19,
  kPrimary2 = 20,
};

ComponentDescription Refuse(Framework::ItemTextHost& host,
                            std::string_view reason) {
  host.Refuse(reason);
  return std::nullopt;
}

ComponentDescription RowDescription(const Framework::ItemRowText& row) {
  if (row.help_id) return row.Detail();
  if (!row.description ||
      row.description->source == Framework::TextSource::kEmpty ||
      row.description->source == Framework::TextSource::kNone) {
    return std::nullopt;
  }
  return row.description;
}

std::optional<std::string_view> PartHelp(Framework::ItemTextHost& host,
                                         const Items::EquipmentPart& part,
                                         Content::ItemKind kind) {
  const auto* item = host.PartDefinition(part);
  if (!item || item->kind != kind) return std::nullopt;
  return item->help;
}

ComponentDescription NoGems() {
  return Framework::TextRef{.help_id = "text.equipment.no-gems"};
}

bool ValidMenuRow(Framework::ItemTextHost& host, int row) {
  if (row < -kComponentRowBase ||
      row >= static_cast<int>(Framework::kRowCount) - kComponentRowBase) {
    host.Refuse("status component: selection outside the menu workspace");
    return false;
  }
  return true;
}

ComponentDescription Highlight(ComponentContext& context, int row,
                               ComponentDescription description) {
  if (!description) {
    return std::nullopt;
  }
  if (!context.display.SelectRow(row + kComponentRowBase)) {
    return Refuse(context.text, "status component: missing menu workspace");
  }
  return description;
}

ComponentDescription SelectGem(ComponentContext& context,
                               const Items::EquipmentPart& gem) {
  if (!Items::HasEquipment(gem)) {
    const auto description = NoGems();
    if (description) {
      context.display.HideComponentBars();
      context.display.ClearComponentStats();
    }
    return description;
  }
  const auto description =
      CopyGemDescription(context.text, gem, context.buffer);
  if (description) {
    context.display.ShowGemStats(gem);
  }
  return description;
}
}  // namespace

// decomp: initBladeDescription (src/MENU/MENU4.PRG/120.c:234; was
// _initBladeDescription); original MENU4.PRG [0x80102F64, 0x80103080).
ComponentDescription FormatBladeDescription(
    Framework::ItemTextHost& host, const Items::EquipmentPart& blade,
    std::span<std::uint8_t> /*buffer*/) {
  const auto help = PartHelp(host, blade, Content::ItemKind::kBlade);
  if (help) {
    auto detail = Framework::BladeDetail(host, blade);
    if (!detail) return Refuse(host, detail.error());
    return Framework::TextRef{.help_id = help, .detail = std::move(*detail)};
  }
  return Refuse(host, "status component: blade has no named definition");
}

// decomp: initGripInfo (src/MENU/MENU4.PRG/120.c:260; was _initGripInfo);
// original MENU4.PRG [0x80103080, 0x80103118).
ComponentDescription FormatGripDescription(Framework::ItemTextHost& host,
                                           const Items::EquipmentPart& grip,
                                           std::span<std::uint8_t> /*buffer*/) {
  const auto help = PartHelp(host, grip, Content::ItemKind::kGrip);
  if (help) {
    auto detail = Framework::GripDetail(grip);
    if (!detail) return Refuse(host, detail.error());
    return Framework::TextRef{.help_id = help, .detail = std::move(*detail)};
  }
  return Refuse(host, "status component: grip has no named definition");
}

// decomp: initGemInfo (src/MENU/MENU4.PRG/120.c:280; was _initGemInfo);
// original MENU4.PRG [0x80103118, 0x8010317C).
ComponentDescription CopyGemDescription(Framework::ItemTextHost& host,
                                        const Items::EquipmentPart& gem,
                                        std::span<std::uint8_t> /*buffer*/) {
  if (const auto help = PartHelp(host, gem, Content::ItemKind::kGem)) {
    return Framework::TextRef{.help_id = help};
  }
  return Refuse(host, "status component: gem has no named definition");
}

// decomp: drawWeaponInfoRow (src/MENU/MENU4.PRG/120.c:297; was
// _drawWeaponInfoRow); original MENU4.PRG [0x8010317C, 0x801032C4).
ComponentDescription SelectWeaponComponent(ComponentContext& context, int row,
                                           const Items::WeaponLoadout& weapon) {
  if (!ValidMenuRow(context.text, row)) {
    return std::nullopt;
  }
  ComponentDescription description;
  if (row == 0) {
    description = RowDescription(
        Framework::FormatWeaponRow(context.text, weapon, context.buffer));
  } else if (row == kBladeRow) {
    description =
        FormatBladeDescription(context.text, weapon.blade, context.buffer);
    if (description) {
      context.display.ShowBladeStats(weapon);
    }
  } else if (row == kGripRow) {
    description =
        FormatGripDescription(context.text, weapon.grip, context.buffer);
    if (description) {
      context.display.ShowGripStats(weapon.grip);
    }
  } else if (row >= kFirstWeaponGemRow && row < kWeaponRows) {
    description = SelectGem(
        context,
        weapon.gems[static_cast<std::size_t>(row - kFirstWeaponGemRow)]);
  } else {
    description = NoGems();
  }
  return Highlight(context, row, description);
}

// decomp: drawShieldInfoRow (src/MENU/MENU4.PRG/120.c:343; was
// _drawShieldInfoRow); original MENU4.PRG [0x801032C4, 0x801033A4).
ComponentDescription SelectShieldComponent(ComponentContext& context, int row,
                                           const Items::ShieldLoadout& shield) {
  if (!ValidMenuRow(context.text, row)) {
    return std::nullopt;
  }
  ComponentDescription description;
  if (row == 0) {
    description = RowDescription(
        Framework::FormatShieldRow(context.text, shield, context.buffer));
  } else if (row >= kFirstShieldGemRow && row < kShieldRows) {
    description = SelectGem(
        context,
        shield.gems[static_cast<std::size_t>(row - kFirstShieldGemRow)]);
  } else {
    description = NoGems();
  }
  return Highlight(context, row, description);
}

// decomp: drawArmorInfoRow (src/MENU/MENU4.PRG/120.c:372; was
// _drawArmorInfoRow); original MENU4.PRG [0x801033A4, 0x801033D4).
ComponentDescription ArmorDescription(Framework::ItemTextHost& host,
                                      const Items::ArmorLoadout& armor,
                                      std::span<std::uint8_t> buffer) {
  return RowDescription(Framework::FormatArmorRow(host, armor, buffer));
}

// decomp: drawAccessoryInfoRow (src/MENU/MENU4.PRG/120.c:387; was
// _drawAccessoryInfoRow); original MENU4.PRG [0x801033D4, 0x8010341C).
ComponentDescription AccessoryDescription(
    Framework::ItemTextHost& host,
    const Items::AccessorySpawnLoadout& accessory,
    std::span<std::uint8_t> buffer) {
  if (!Items::HasEquipment(accessory.accessory)) {
    return Refuse(host, "status component: absent accessory (#418)");
  }
  Items::ArmorLoadout loadout{};
  Items::BuildArmorStatsFromPart(loadout,
                                 {.equipment = accessory.accessory,
                                  .material = accessory.accessory.material});
  return RowDescription(Framework::FormatArmorRow(host, loadout, buffer));
}

// decomp: equipmentDetailElementSelectable (src/MENU/MENU4.PRG/120.c:405; was
// _equipmentDetailElementSelectable); original MENU4.PRG [0x8010341C,
// 0x801034BC).
bool IsDetailElementSelectable(int element, std::uint32_t flags,
                               std::uint8_t stat_page) {
  switch (static_cast<DetailElement>(element)) {
    case DetailElement::kPp:
      return (flags & kPpFlag) != 0;
    case DetailElement::kDp:
      return (flags & kDpFlag) != 0;
    case DetailElement::kStat3:
    case DetailElement::kStat4:
    case DetailElement::kStat5:
      return stat_page != Framework::stat_page::kType;
    case DetailElement::kStat6:
      return stat_page == Framework::stat_page::kAffinity;
    case DetailElement::kComponent0:
    case DetailElement::kComponent1:
    case DetailElement::kComponent2:
    case DetailElement::kComponent3:
    case DetailElement::kComponent4:
    case DetailElement::kComponent5:
    case DetailElement::kComponent6:
      return (flags & kSocketMask) >=
             static_cast<std::uint32_t>(element - kFirstSocketElement);
    case DetailElement::kRange:
    case DetailElement::kRisk:
      return (flags & kRangeRiskFlag) != 0;
    case DetailElement::kStat0:
    case DetailElement::kStat1:
    case DetailElement::kStat2:
    case DetailElement::kPrimary0:
    case DetailElement::kPrimary1:
    case DetailElement::kPrimary2:
      return true;
    default:
      return false;
  }
}
}  // namespace VS::Menu::Status
