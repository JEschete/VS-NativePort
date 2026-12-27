#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Content/EquipmentDetail.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Content {
class DataStore;
class ItemCatalog;
struct ItemDefinition;
}  // namespace VS::Content

// Catalog labels and composed equipment help are independent of the
// player-assigned weapon name, which is resolved from a checked instance.
namespace VS::Menu::Framework {
struct MenuRow;
struct RowPlacement;
struct RowText;

// Synchronous borrow across a detail page's statistics callback.
struct DetailRowText {
  std::span<const char> name;
  std::span<const char> description;
  std::uint32_t row_type = 0;
  std::string_view name_id{};
  std::optional<std::string_view> help_id{};
  Content::EquipmentDetail detail{};
  [[nodiscard]] RowText View() const;
};

// The bytes a row description is formatted into: vs_battle_stringBuf and the
// callers' description buffers.
inline constexpr std::size_t kRowDescriptionBufferBytes = 96;
inline constexpr std::uint32_t kGemRowType = 0x58000000;
[[nodiscard]] constexpr std::uint32_t StackRowType(std::uint8_t count) {
  constexpr int kRowCountShift = 9;
  return static_cast<std::uint32_t>(count) << kRowCountShift;
}

enum class TextSource : std::uint8_t { kNone, kEmpty, kWeaponName };

struct TextRef {
  TextSource source = TextSource::kNone;
  // A weapon name is resolved from its current owner, never a loadout copy.
  std::optional<Items::ItemHandle> item{};
  std::optional<std::string_view> help_id{};
  Content::EquipmentDetail detail{};
  friend bool operator==(const TextRef&, const TextRef&) = default;
};

// A row's menuText[0] (name) and menuText[1] (description) and its row type
// (icon in bits 26-31, material in bits 16-18, count in bits 9-15). An
// absent text is one the original left as it was.
struct ItemRowText {
  std::optional<TextRef> name;
  std::optional<TextRef> description;
  std::uint32_t row_type = 0;
  // Catalog views for typed lists. A description alongside help is the
  // shared equipment line, not a copy of the item-specific text.
  std::string_view name_id{};
  std::optional<std::string_view> help_id{};
  [[nodiscard]] Content::EquipmentDetail DetailLine() const {
    return description ? description->detail : Content::EquipmentDetail{};
  }
  [[nodiscard]] std::optional<TextRef> Detail() const {
    if (!help_id) return description;
    auto ref = description.value_or(TextRef{});
    ref.help_id = help_id;
    return ref;
  }
};

struct StandaloneItemRow {
  std::string_view name;
  std::string_view help;
  std::uint32_t row_type = 0;
};

// Views into the inventory's catalog. Equipment with composed descriptions
// and identity-only import records continue through the part formatters.
[[nodiscard]] std::expected<std::optional<StandaloneItemRow>, std::string>
StandaloneRow(const Items::InventoryModel& inventory, Items::ItemHandle item);

class ItemTextHost {
 public:
  virtual ~ItemTextHost() = default;
  virtual void Refuse(std::string_view what) = 0;
  // vs_mainMenu_weaponHands: per blade category, the ITEMHELP hand text.
  [[nodiscard]] virtual std::span<const std::uint8_t> WeaponHands() = 0;
  // Null when no model is bound. Never substitute another owner's items.
  [[nodiscard]] virtual const Items::InventoryModel* Inventory() = 0;
  [[nodiscard]] const Content::ItemDefinition* NamedDefinition(
      std::string_view id);
  [[nodiscard]] const Content::ItemDefinition* PartDefinition(
      const Items::EquipmentPart& part);
  [[nodiscard]] virtual std::optional<Items::WeaponLoadout>
  InventoryWeaponLoadout(Items::ItemHandle weapon);
  [[nodiscard]] virtual std::optional<Items::ShieldLoadout>
  InventoryShieldLoadout(Items::ItemHandle shield);
};

// ItemTextHost plus vs_battle_stringBuf and the menu rows. Item reads go
// through the bound model with handles belonging to that model.
class ItemRowsHost : public ItemTextHost {
 public:
  [[nodiscard]] virtual std::span<std::uint8_t> StringBuffer() = 0;
  virtual void DeactivateRow(int row) = 0;
  virtual MenuRow* SetMenuItemLabel(const RowPlacement& placement,
                                    std::string_view name_id) = 0;
  [[nodiscard]] MenuRow* SetDefinitionRow(const RowPlacement& placement,
                                          std::string_view definition);
};

struct ItemTextLoadState {
  std::shared_ptr<const Content::ItemCatalog> owner;
  [[nodiscard]] bool Ready(const Content::DataStore* store) const;
};

// MAINMENU.PRG vs_mainMenu_getEquipmentMaxStats (C48.c:87): over the second
// class (six) and affinity (seven) totals, the greatest (bits 8-15 rank it
// against 50/95), the runner-up (bits 0-7 rank it in steps of ten) and the
// key holding the greatest (bits 16+: the class, or 6 + the affinity).
[[nodiscard]] int EquipmentTitleRanks(
    const Items::ClassAffinityCurrent& totals);

[[nodiscard]] std::expected<Content::EquipmentDetail, std::string> BladeDetail(
    ItemTextHost& host, const Items::EquipmentPart& blade);
[[nodiscard]] std::expected<Content::EquipmentDetail, std::string> GripDetail(
    const Items::EquipmentPart& grip);

ItemRowText FormatWeaponRow(ItemTextHost& host,
                            const Items::WeaponLoadout& weapon,
                            std::span<std::uint8_t> buffer);
ItemRowText FormatInventoryWeaponRow(ItemTextHost& host,
                                     Items::ItemHandle weapon,
                                     std::span<std::uint8_t> buffer);
ItemRowText FormatBladeRow(ItemTextHost& host, const Items::BladeItem& blade,
                           std::span<std::uint8_t> buffer);
ItemRowText FormatGripRow(ItemTextHost& host, const Items::GripItem& grip,
                          std::span<std::uint8_t> buffer);
ItemRowText FormatShieldRow(ItemTextHost& host,
                            const Items::ShieldLoadout& shield,
                            std::span<std::uint8_t> buffer);
ItemRowText FormatInventoryShieldRow(ItemTextHost& host,
                                     Items::ItemHandle shield,
                                     std::span<std::uint8_t> buffer);
ItemRowText FormatArmorRow(ItemTextHost& host, const Items::ArmorLoadout& armor,
                           std::span<std::uint8_t> buffer);
ItemRowText FormatInventoryArmorRow(ItemTextHost& host,
                                    const Items::ArmorItem& armor,
                                    std::span<std::uint8_t> buffer);
ItemRowText FormatGemRow(ItemTextHost& host, const Items::GemItem& gem,
                         std::span<std::uint8_t> buffer);
ItemRowText FormatMiscItemRow(ItemTextHost& host, const Items::MiscItem& misc,
                              std::span<std::uint8_t> buffer);

ItemRowText FormatPartRow(ItemTextHost& host, const Items::BladeItem& blade,
                          std::span<std::uint8_t> buffer);
ItemRowText FormatPartRow(ItemTextHost& host, const Items::GripItem& grip,
                          std::span<std::uint8_t> buffer);
ItemRowText FormatPartRow(ItemTextHost& host, const Items::GemItem& gem,
                          std::span<std::uint8_t> buffer);

// Inventory and Status share component layout but use different menu slots.
struct ComponentSlot {
  int base;
  int row;
  bool slide_in;
};
MenuRow* PlaceBladeComponent(ItemRowsHost& host, ComponentSlot slot,
                             const Items::BladeItem& blade);
MenuRow* PlaceGripComponent(ItemRowsHost& host, ComponentSlot slot,
                            const Items::GripItem& grip);
MenuRow* PlaceGemComponent(ItemRowsHost& host, ComponentSlot slot,
                           const Items::GemItem* gem, bool shield);

// The weapon detail screen's blade (row 1), grip (row 2) and gem (rows 3-5)
// rows of the checked weapon; null when the grip has no such gem slot. A
// slide-in row enters from the right edge.
MenuRow* CreateWeaponComponentRow(ItemRowsHost& host, int row,
                                  Items::ItemHandle weapon, bool slide_in);
// The shield detail screen's gem rows 1-3.
MenuRow* CreateShieldGemRow(ItemRowsHost& host, int row,
                            Items::ItemHandle shield, bool slide_in);

[[nodiscard]] std::expected<void, std::string> LoadItemText(
    ItemTextLoadState& state, const Content::DataStore* store);
void UnloadItemTextWhenReady(ItemTextLoadState& state);
}  // namespace VS::Menu::Framework
