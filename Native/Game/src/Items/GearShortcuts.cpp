#include "Items/GearShortcuts.hpp"

#include <algorithm>
#include <fstream>
#include <span>
#include <string>
#include <utility>

#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Input/Actions.hpp"
#include "Items/InventoryModel.hpp"
#include "Platform/AtomicFile.hpp"
#include "nlohmann/json.hpp"

namespace VS::Items {
namespace {
using Json = nlohmann::ordered_json;
using Result = std::expected<void, std::string>;
constexpr auto kWeapon = InventoryTable::kWeapon;
constexpr auto kShield = InventoryTable::kShield;
constexpr auto kArmor = InventoryTable::kArmor;
constexpr std::size_t kMaximumBytes = std::size_t{64} * 1024;
constexpr std::size_t kIdentityLimit = 1024;

// Handles are generation-checked in the current bag. After a load, check
// the assembly and material again, not its changing DP, PP or ratings.
std::string Identity(const InventoryModel& bag, ItemHandle item) {
  if (const auto* weapon = bag.Weapon(item)) {
    const auto blade = bag.HandleAt(InventoryTable::kBlade, weapon->blade);
    const auto grip = bag.HandleAt(InventoryTable::kGrip, weapon->grip);
    const auto* edge = blade ? bag.Blade(*blade) : nullptr;
    const auto* handle = grip ? bag.Grip(*grip) : nullptr;
    if (!edge || !handle) return {};
    return Json::array({weapon->blade, edge->definition, edge->material,
                        weapon->grip, handle->definition})
        .dump();
  }
  const auto* shield = bag.Shield(item);
  const auto* armor = shield ? &shield->base : bag.Armor(item);
  if (!armor) return {};
  return Json::array({armor->definition, armor->material}).dump();
}

std::optional<ItemHandle> Resolve(const InventoryModel& bag,
                                  InventoryTable table, GearRef& ref) {
  const auto item = bag.HandleAt(table, ref.slot);
  if (!item) return std::nullopt;
  if (ref.bound && ref.bound->owner == item->owner && *ref.bound != *item) {
    return std::nullopt;
  }
  if (Identity(bag, *item) != ref.identity) return std::nullopt;
  ref.bound = item;
  return item;
}

Json Encode(std::span<const std::optional<GearRef>> refs) {
  auto rows = Json::array();
  for (const auto& ref : refs) {
    if (ref) {
      rows.push_back({{"slot", ref->slot}, {"identity", ref->identity}});
    } else {
      rows.push_back(nullptr);
    }
  }
  return rows;
}

bool Decode(const Json& rows, std::span<std::optional<GearRef>> refs,
            InventoryTable table) {
  if (!rows.is_array() || rows.size() != refs.size()) return false;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto& row = rows.at(i);
    if (row.is_null()) continue;
    if (!row.is_object() || row.size() != 2 || !row.contains("slot") ||
        !row.contains("identity")) {
      return false;
    }
    const auto& slot = row.at("slot");
    const auto& identity = row.at("identity");
    if (!slot.is_number_unsigned() || slot >= kCarriedPolicy.Capacity(table) ||
        !identity.is_string()) {
      return false;
    }
    const auto& key = identity.get_ref<const std::string&>();
    if (key.empty() || key.size() > kIdentityLimit) return false;
    const auto index = slot.get<std::uint16_t>();
    for (const auto& prior : refs.first(i)) {
      if (prior && prior->slot == index) return false;
    }
    refs[i] = GearRef{index, key, {}};
  }
  return true;
}

bool ValidName(std::string_view name) {
  constexpr std::size_t kColumns = 20;
  const auto text = Content::ParseNativeText(name, "armor set");
  return text && !text->empty() && text->size() <= kColumns &&
         std::ranges::all_of(
             *text,
             [](const auto& token) {
               return token.kind == Content::TextTokenKind::kGlyph &&
                      Content::VariableFontCell(token.identity).has_value();
             }) &&
         std::ranges::any_of(
             *text, [](const auto& token) { return token.identity != " "; });
}

bool ReadNames(const Json& root, GearProfile& profile) {
  if (!root.contains("names")) return false;
  const auto& names = root.at("names");
  if (!names.is_array() || names.size() != kArmorSetCount) return false;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (!names.at(i).is_string()) return false;
    const auto& name = names.at(i).get_ref<const std::string&>();
    if (!ValidName(name)) return false;
    profile.names.at(i) = name;
  }
  return true;
}

bool ReadProfile(const Json& root, GearProfile& profile) {
  constexpr std::size_t kFields = 4;
  if (!root.is_object() || !root.contains("version") ||
      !root.contains("weapons") || !root.contains("shields") ||
      !root.contains("armor")) {
    return false;
  }
  const bool legacy = root.at("version") == 1;
  if (root.size() != (legacy ? kFields : kFields + 1) ||
      (!legacy && (root.at("version") != 2 || !ReadNames(root, profile)))) {
    return false;
  }
  const auto& sets = root.at("armor");
  if (!sets.is_array() ||
      sets.size() != (legacy ? kGearSlots : kArmorSetCount) ||
      !Decode(root.at("weapons"), profile.weapons, kWeapon) ||
      !Decode(root.at("shields"), profile.shields, kShield)) {
    return false;
  }
  for (std::size_t i = 0; i < sets.size(); ++i) {
    if (!sets.at(i).is_null() &&
        !Decode(sets.at(i), profile.sets.at(i).emplace(), kArmor)) {
      return false;
    }
  }
  return true;
}

GearPins& Pins(GearProfile& profile, InventoryTable table) {
  return table == kWeapon ? profile.weapons : profile.shields;
}
}  // namespace

Result GearBook::Open(const std::filesystem::path& path) {
  GearProfile next{};
  std::error_code error;
  if (!path.empty() && std::filesystem::exists(path, error)) {
    if (std::filesystem::file_size(path, error) > kMaximumBytes || error) {
      return std::unexpected("Cannot read gear profile");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file || !ReadProfile(Json::parse(file, nullptr, false), next) ||
        file.bad()) {
      return std::unexpected("Check gear-shortcuts.json");
    }
  }
  if (error) return std::unexpected(error.message());
  file_ = path;
  profile_ = std::move(next);
  return {};
}

Result GearBook::Save(GearProfile next) {
  if (!file_.empty()) {
    auto sets = Json::array();
    for (const auto& set : next.sets) {
      sets.push_back(set ? Encode(*set) : Json(nullptr));
    }
    const Json root{{"version", 2},
                    {"names", next.names},
                    {"weapons", Encode(next.weapons)},
                    {"shields", Encode(next.shields)},
                    {"armor", sets}};
    const auto text = root.dump(2) + "\n";
    if (text.size() > kMaximumBytes) {
      return std::unexpected("Gear profile too large");
    }
    std::error_code error;
    if (file_.has_parent_path()) {
      std::filesystem::create_directories(file_.parent_path(), error);
    }
    if (error) return std::unexpected(error.message());
    if (auto saved = Platform::WriteFileAtomically(file_, text); !saved) {
      return saved;
    }
  }
  profile_ = std::move(next);
  return {};
}

int GearBook::Number(const InventoryModel& bag, ItemHandle item) {
  if (item.table != kWeapon && item.table != kShield) return 0;
  auto& pins = Pins(profile_, item.table);
  for (std::size_t i = 0; i < pins.size(); ++i) {
    auto& pin = pins.at(i);
    if (pin && pin->slot == item.slot &&
        Resolve(bag, item.table, *pin) == item) {
      return static_cast<int>(i + 1);
    }
  }
  return 0;
}

Result GearBook::TogglePin(const InventoryModel& bag, ItemHandle item) {
  if (item.table != kWeapon && item.table != kShield) {
    return std::unexpected("Not pinnable");
  }
  if (auto valid = bag.Check(item); !valid) {
    return valid;
  }
  const int number = Number(bag, item);
  auto next = profile_;
  auto& pins = Pins(next, item.table);
  if (number) {
    pins.at(number - 1).reset();
  } else {
    auto key = Identity(bag, item);
    if (key.empty() || key.size() > kIdentityLimit) {
      return std::unexpected("Cannot identify item");
    }
    auto free = std::ranges::find_if(
        pins, [&](auto& pin) { return pin && pin->slot == item.slot; });
    if (free == pins.end()) {
      free = std::ranges::find_if(pins, [&](auto& pin) {
        return !pin || !Resolve(bag, item.table, *pin);
      });
    }
    if (free == pins.end()) return std::unexpected("Unpin an item first");
    *free = GearRef{item.slot, std::move(key), item};
  }
  return Save(std::move(next));
}

std::optional<ItemHandle> GearBook::Cycle(const InventoryModel& bag,
                                          InventoryTable table,
                                          std::optional<ItemHandle> current,
                                          bool backwards) {
  if (table != kWeapon && table != kShield) return std::nullopt;
  const int current_pin =
      current && current->table == table ? Number(bag, *current) : 0;
  auto& pins = Pins(profile_, table);
  std::size_t i = current_pin ? current_pin - 1
                  : backwards ? 0
                              : pins.size() - 1;
  for (std::size_t step = 0; step < pins.size(); ++step) {
    i = (i + (backwards ? kGearSlots - 1 : 1)) % kGearSlots;
    auto& ref = pins.at(i);
    if (ref) {
      if (auto resolved = Resolve(bag, table, *ref)) return resolved;
    }
  }
  return std::nullopt;
}

Result GearBook::Remember(const InventoryModel& bag, std::size_t index) {
  auto next = profile_;
  auto& set = next.sets.at(index).emplace();
  for (const auto& row : bag.State().armor) {
    if (!row.item.worn_limb) continue;
    const auto handle = bag.HandleAt(kArmor, row.slot);
    if (!handle) return std::unexpected("Missing worn item");
    auto key = Identity(bag, *handle);
    if (key.empty() || key.size() > kIdentityLimit) {
      return std::unexpected("Cannot identify armor");
    }
    set.at(row.item.worn_limb - 1) = GearRef{row.slot, std::move(key), handle};
  }
  return Save(std::move(next));
}

bool GearBook::HasSet(std::size_t index) const {
  return profile_.sets.at(index).has_value();
}

Result GearBook::Rename(std::size_t index, std::string name) {
  if (index >= kArmorSetCount || !ValidName(name)) {
    return std::unexpected("Invalid armor set name");
  }
  auto next = profile_;
  next.names.at(index) = std::move(name);
  return Save(std::move(next));
}

std::optional<ArmorSelection> GearBook::Recall(const InventoryModel& bag,
                                               std::size_t index) {
  auto& set = profile_.sets.at(index);
  if (!set) return std::nullopt;
  ArmorSelection selection;
  for (std::size_t i = 0; i < set->size(); ++i) {
    auto& ref = set->at(i);
    if (!ref) continue;
    auto& item = selection.items.at(i);
    item = Resolve(bag, kArmor, *ref);
    selection.missing.at(i) = !item;
  }
  return selection;
}

void GearShortcuts::CancelSelection() {
  selected.reset();
  settle = 0;
  armor_hold_remaining = 0;
  directions = 0;
  notice = {};
}

void GearShortcuts::Reset() {
  CancelSelection();
  sheathing = picking = rename_requested = false;
  operation = ArmorOperation::kEquip;
  remembered_shield.reset();
  choice = 0;
  pin_error.clear();
}

Result GearShortcuts::Configure(const std::filesystem::path& file, bool weapons,
                                std::string_view sets) {
  if (picking || sheathing) {
    return std::unexpected("Finish the gear change first");
  }
  if ((weapons || sets != "off") && !enabled && !armor) {
    if (auto opened = book.Open(file); !opened) {
      return opened;
    }
  }
  const auto shield = enabled && weapons ? remembered_shield : std::nullopt;
  Reset();
  remembered_shield = shield;
  enabled = weapons;
  armor = sets != "off";
  walk = sets == "walk";
  return {};
}

bool GearShortcuts::HoldArmor(std::uint32_t held, std::uint32_t pressed,
                              int ticks) {
  if (!armor || held != Input::R2) {
    armor_hold_remaining = 0;
    return false;
  }
  // A shared walk binding needs time to start moving before the field pauses.
  constexpr int kHoldTicks = 6, kWalkHoldTicks = 16;
  if (pressed & Input::R2) {
    armor_hold_remaining = walk ? kWalkHoldTicks : kHoldTicks;
  }
  if (armor_hold_remaining == 0) return false;
  armor_hold_remaining = std::max(0, armor_hold_remaining - ticks);
  return armor_hold_remaining == 0;
}
}  // namespace VS::Items
