#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeText.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Status/DetailTransitions.hpp"
#include "Menu/StatusComponentsWorld.hpp"

namespace vs_test::status_transitions {
namespace Framework = VS::Menu::Framework;
namespace Items = VS::Items;
namespace status = VS::Menu::Status;

inline constexpr char kSubText[] = "x";

enum class Event : std::uint32_t {
  kFlyRight = 1,
  kCreate = 2,
  kDeactivate = 3,
  kStatPages = 4,
  kPrimary = 5,
  kLeave = 6,
  kClear = 7,
  kFlyLeft = 8,
  kBars = 9,
};

inline auto RowBytes(const Framework::MenuRow& row) {
  std::array<std::byte, sizeof(row)> bytes{};
  std::ranges::copy(std::as_bytes(std::span(&row, 1)), bytes.begin());
  return bytes;
}

class World final : public Framework::ItemRowsHost,
                    public status::DetailTransitionHost {
 public:
  explicit World(std::uint32_t seed = 0) : text(seed) {
    for (const auto* id :
         {"text.menu.status.equipment.weapon",
          "text.menu.status.equipment.shield",
          "text.menu.status.equipment.armor", "text.equipment.none"}) {
      catalog.strings[id] = {{.identity = "T"}};
    }
    for (const auto& item : text.inventory->Items().Definitions()) {
      if (!item.name.empty()) catalog.strings[item.name] = {{.identity = "I"}};
    }
    for (std::size_t index = 0; index < rows.size(); ++index) {
      const auto value = static_cast<std::uint8_t>(seed + index * 13);
      rows[index] = {.state = Framework::RowState::kIdle,
                     .row_icon = value,
                     .material = value,
                     .x = value,
                     .target0 = value,
                     .sub_text = kSubText};
      rows[index].text.fill(value);
    }
  }

  status_components::World text;
  VS::Content::NativeTextCatalog catalog;
  std::array<Framework::MenuRow, Framework::kRowCount> rows{};
  std::array<std::string, Framework::kRowCount> labels{};
  std::vector<std::uint32_t> events;
  std::size_t row_extent = Framework::kRowCount;
  bool refuse_creation = false;

  void Refuse(std::string_view reason) override { text.Refuse(reason); }
  std::span<Framework::MenuRow> Rows() override {
    return std::span(rows).first(row_extent);
  }
  std::span<const std::uint8_t> WeaponHands() override {
    return text.WeaponHands();
  }
  std::span<std::uint8_t> StringBuffer() override { return text.buffer; }
  const Items::InventoryModel* Inventory() override { return text.Inventory(); }

  Framework::MenuRow* CreateTitle(const Framework::RowPlacement& placement,
                                  std::string_view id) override {
    return Create(placement, id);
  }
  Framework::MenuRow* SetMenuItemLabel(const Framework::RowPlacement& placement,
                                       std::string_view id) override {
    auto* row = Create(placement, id);
    if (!row) Refuse("test host: unavailable item label");
    return row;
  }
  void DeactivateRow(int row) override {
    EventArgument(Event::kDeactivate, row);
  }
  void FlyOutRight(int row) override { EventArgument(Event::kFlyRight, row); }
  void SetStatPages(int command) override {
    EventArgument(Event::kStatPages, command);
  }
  void AnimatePrimaryStats(int command) override {
    EventArgument(Event::kPrimary, command);
  }
  void PlayLeaveSound() override {
    events.push_back(static_cast<std::uint32_t>(Event::kLeave));
  }
  void ClearRowsExcept(int row) override { EventArgument(Event::kClear, row); }
  void FlyOutLeft(int row) override { EventArgument(Event::kFlyLeft, row); }
  void AnimateDpPpBars(int command) override {
    EventArgument(Event::kBars, command);
  }

 private:
  void EventArgument(Event kind, int argument) {
    events.insert(events.end(), {static_cast<std::uint32_t>(kind),
                                 static_cast<std::uint32_t>(argument)});
  }

  Framework::MenuRow* Create(const Framework::RowPlacement& placement,
                             std::string_view id) {
    const auto value = catalog.Find(id);
    if (!value || !VS::Content::BindNativeText(*value, {}, id) ||
        refuse_creation || placement.row < 0 ||
        static_cast<std::size_t>(placement.row) >= row_extent) {
      return nullptr;
    }
    const auto slot = static_cast<std::size_t>(placement.row);
    labels[slot] = id;
    events.insert(events.end(),
                  {static_cast<std::uint32_t>(Event::kCreate),
                   static_cast<std::uint32_t>(placement.row),
                   static_cast<std::uint32_t>(placement.x),
                   static_cast<std::uint32_t>(placement.y),
                   static_cast<std::uint32_t>(placement.w),
                   static_cast<std::uint32_t>(placement.background_width)});
    return &rows[slot];
  }
};

using status_components::Weapon;

inline Items::ShieldLoadout Shield() {
  Items::ShieldLoadout shield{};
  shield.base.gem_slots = 3;
  shield.gems = Weapon().gems;
  return shield;
}
}  // namespace vs_test::status_transitions
