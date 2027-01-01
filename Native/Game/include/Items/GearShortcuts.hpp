#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "Input/Actions.hpp"
#include "Items/InventoryModel.hpp"

namespace VS::Input {
class InputSystem;
}

namespace VS::Items {
inline constexpr std::size_t kGearSlots = 4;
inline constexpr std::array kArmorButtons{
    Input::Up,       Input::Right,  Input::Down,  Input::Left,
    Input::Triangle, Input::Circle, Input::Cross, Input::Square,
};
inline constexpr auto kArmorSetCount = kArmorButtons.size();
enum class ArmorOperation { kEquip, kStore, kRename, kConfirm };

struct GearRef {
  std::uint16_t slot{};
  std::string identity;
  std::optional<ItemHandle> bound;
};

using GearPins = std::array<std::optional<GearRef>, kGearSlots>;
using ArmorSet = std::array<std::optional<GearRef>, kAccessoryWorn>;
struct GearProfile {
  GearPins weapons;
  GearPins shields;
  std::array<std::optional<ArmorSet>, kArmorSetCount> sets;
  std::array<std::string, kArmorSetCount> names{
      "Field", "Guard", "Hunt", "Arcane", "Fire", "Water", "Earth", "Air"};
};

struct ArmorSelection {
  std::array<std::optional<ItemHandle>, kAccessoryWorn> items{};
  std::array<bool, kAccessoryWorn> missing{};
};

class GearBook {
 public:
  std::expected<void, std::string> Open(const std::filesystem::path& path);
  std::expected<void, std::string> TogglePin(const InventoryModel& bag,
                                             ItemHandle item);
  int Number(const InventoryModel& bag, ItemHandle item);
  std::optional<ItemHandle> Cycle(const InventoryModel& bag,
                                  InventoryTable table,
                                  std::optional<ItemHandle> current,
                                  bool backwards);
  std::expected<void, std::string> Remember(const InventoryModel& bag,
                                            std::size_t index);
  bool HasSet(std::size_t index) const;
  std::string_view Name(std::size_t index) const {
    return profile_.names.at(index);
  }
  std::expected<void, std::string> Rename(std::size_t index, std::string name);
  std::optional<ArmorSelection> Recall(const InventoryModel& bag,
                                       std::size_t index);

 private:
  std::expected<void, std::string> Save(GearProfile next);
  GearProfile profile_{};
  std::filesystem::path file_;
};

struct GearNotice {
  std::string name;
  std::string text;
  int frame = 0;
};

enum class GearCommand { kNone, kSheathe, kOpenSets, kConsumed };

struct GearShortcuts {
  GearBook book;
  bool enabled = false;
  bool armor = false;
  bool walk = false;
  std::optional<ItemHandle> selected;
  std::optional<ItemHandle> remembered_shield;
  int settle = 0;
  bool sheathing = false;
  int armor_hold_remaining = 0;
  bool picking = false;
  ArmorOperation operation = ArmorOperation::kEquip;
  bool rename_requested = false;
  std::size_t choice = 0;
  GearNotice notice;
  std::string pin_error;
  std::uint32_t directions = 0;

  void Reset();
  void CancelSelection();
  std::expected<void, std::string> Configure(const std::filesystem::path& file,
                                             bool weapons,
                                             std::string_view sets);
  bool HoldArmor(std::uint32_t held, std::uint32_t pressed, int ticks);
};

GearShortcuts& LiveGear();
GearCommand UpdateLiveGear(const Input::InputSystem& input, bool ready,
                           bool drawn, int ticks);
bool FinishLiveGearSheathe();
bool UpdateLiveArmorPicker();
}  // namespace VS::Items
