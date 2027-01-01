#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/NativeText.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/GearShortcuts.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Inventory/EquipmentMenus.hpp"
#include "Menu/Inventory/EquipmentRows.hpp"
#include "Menu/Inventory/EquipmentRowsLive.hpp"
#include "Menu/Sounds.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Items {
namespace {
using Menu::Inventory::EquipmentModelChoice;
using Menu::Inventory::IsTwoHandedWeapon;
using Menu::Inventory::ReplaceLiveFieldModel;
constexpr int kSettleTicks = 20;
constexpr int kWeapon = 0, kShield = 1;
constexpr auto kWeapons = InventoryTable::kWeapon;
constexpr auto kShields = InventoryTable::kShield;
constexpr std::array<std::string_view, kClassCount> kClasses{
    "Human", "Beast", "Undead", "Phantom", "Dragon", "Evil",
};
constexpr std::array<std::string_view, kAffinityCount> kAffinities{
    "Physical", "Air", "Fire", "Earth", "Water", "Light", "Dark",
};
constexpr std::array<std::string_view, 4> kDamage{
    "None",
    "Blunt",
    "Edged",
    "Piercing",
};

std::string Compact(std::string_view text) {
  std::string line;
  for (char c : text) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    // The compact font reserves # and $ for alignment.
    line += c < ' ' || c > 'Z' || c == '#' || c == '$' ? '?' : c;
  }
  return line;
}

void Notify(std::string_view message, std::string_view name = {}) {
  LiveGear().notice = {.name = name.empty() ? std::string{} : Compact(name),
                       .text = Compact(message)};
}

std::string WeaponName(const ItemName& name) {
  constexpr std::uint8_t kSpacing = 0xFA;
  std::string text;
  for (std::size_t i = 0; i < name.size(); ++i) {
    const auto glyph = static_cast<std::uint8_t>(name.at(i));
    if (glyph == Render::kTextTerminator) break;
    if (glyph == kSpacing) {
      text += ' ';
      ++i;
    } else {
      Content::AppendGameGlyphLabel(text, glyph);
    }
  }
  return text;
}

void Refuse(std::string_view reason) {
  Core::LogWarn("gear", "{}", reason);
  Menu::PlayInvalidSound();
  Notify("Gear change refused");
}

template <std::size_t N>
std::string_view Highest(const std::array<std::string_view, N>& names,
                         std::span<const std::int16_t> values) {
  const auto shown = values.first(N);
  const auto best = std::ranges::max_element(shown);
  return names.at(best - shown.begin());
}

std::string Ratings(const ClassAffinityCurrent& stats) {
  return std::format("{} / {}", Highest(kClasses, stats.classes[kEquipmentRow]),
                     Highest(kAffinities, stats.affinities[kEquipmentRow]));
}

bool Preview(ItemHandle item) {
  const auto& bag = LiveInventory();
  if (item.table == kWeapons) {
    WeaponLoadout loadout;
    if (auto result = LoadInventoryWeaponStats(loadout, item, bag); !result) {
      Refuse(result.error());
      return false;
    }
    if (loadout.damage_type >= kDamage.size()) {
      Refuse("Unknown weapon damage type");
      return false;
    }
    Notify(std::format("{} / {}", Ratings(loadout.class_affinity),
                       kDamage.at(loadout.damage_type)),
           WeaponName(loadout.name));
  } else {
    ShieldLoadout loadout;
    if (auto result = LoadInventoryShieldStats(loadout, item, bag); !result) {
      Refuse(result.error());
      return false;
    }
    const auto ref = bag.Items().Find(loadout.base.definition);
    const auto* definition = ref ? bag.Items().Get(*ref) : nullptr;
    if (!definition || definition->name.empty()) {
      Refuse("Missing shield name");
      return false;
    }
    const auto* store = Content::DataStore::Get();
    if (!store || !store->SaveText()) {
      Refuse("Missing shield catalog");
      return false;
    }
    const auto tokens = store->SaveText()->catalog.Find(definition->name);
    if (!tokens) {
      Refuse(tokens.error());
      return false;
    }
    std::string name;
    for (const auto& token : *tokens) name += token.identity;
    const auto types = std::span(loadout.base.types).subspan(1);
    const auto best = std::ranges::max_element(types) - types.begin();
    Notify(std::format("{} / {}", Ratings(loadout.class_affinity),
                       kDamage.at(best + 1)),
           name);
  }
  return true;
}

EquipmentModelChoice Model(const EquipmentPart& part, bool shield) {
  if (!HasEquipment(part)) return {};
  return {shield ? 0 : part.category, part.import_model, part.material,
          part.appearance};
}

struct Change {
  WeaponLoadout weapon;
  ShieldLoadout shield;
  bool change_weapon = false;
  bool change_shield = false;
};

std::expected<Change, std::string> PlanChange(ItemHandle item,
                                              const Battle::ActorStats& stats) {
  const auto& bag = LiveInventory();
  Change next{stats.weapon, stats.shield};
  if (item.table == kWeapons) {
    if (auto result = LoadInventoryWeaponStats(next.weapon, item, bag);
        !result) {
      return std::unexpected(result.error());
    }
    if (!WithActorReach(next.weapon.range,
                        static_cast<std::uint8_t>(stats.reach))) {
      return std::unexpected("Weapon range exceeds targeting volume");
    }
    next.change_weapon = true;
    const auto remembered = LiveGear().remembered_shield;
    if (IsTwoHandedWeapon(next.weapon.blade.category)) {
      next.change_shield = HasEquipment(stats.shield.base);
      next.shield = {};
    } else if (IsTwoHandedWeapon(stats.weapon.blade.category) && remembered &&
               bag.Shield(*remembered)) {
      if (auto result = LoadInventoryShieldStats(next.shield, remembered, bag);
          !result) {
        return std::unexpected(result.error());
      }
      next.change_shield = true;
    }
  } else {
    if (IsTwoHandedWeapon(stats.weapon.blade.category)) {
      return std::unexpected("Two-handed weapon");
    }
    if (auto result = LoadInventoryShieldStats(next.shield, item, bag);
        !result) {
      return std::unexpected(result.error());
    }
    next.change_shield = true;
  }
  return next;
}

bool ApplyChange(const Change& next, Battle::ActorStats& stats) {
  const auto previous = Content::LiveActorSequenceResources(0);
  const auto old_weapon = Model(stats.weapon.blade, false);
  const auto old_shield = Model(stats.shield.base, true);
  const auto shield = stats.shield.inventory_item;
  const auto weapon = stats.weapon.inventory_item;
  const bool sequence =
      next.change_weapon && previous.battle_model != next.weapon.blade.category;
  bool ready = !sequence || Menu::Inventory::ReplaceLiveFieldSequence(
                                next.weapon.blade.category);
  if (ready && next.change_weapon) {
    ready = ReplaceLiveFieldModel(kWeapon, Model(next.weapon.blade, false));
  }
  if (ready && next.change_shield) {
    ready = ReplaceLiveFieldModel(kShield, Model(next.shield.base, true));
  }
  if (ready && next.change_shield && !next.shield.inventory_item) {
    ready = EquipLiveAshleyShield(std::nullopt);
  }
  if (ready && next.change_weapon) {
    ready = EquipLiveAshleyWeapon(next.weapon.inventory_item);
  }
  if (ready && next.change_shield && next.shield.inventory_item) {
    ready = EquipLiveAshleyShield(next.shield.inventory_item);
  }
  if (!ready) {
    if ((stats.weapon.inventory_item != weapon &&
         !EquipLiveAshleyWeapon(weapon)) ||
        (stats.shield.inventory_item != shield &&
         !EquipLiveAshleyShield(shield)) ||
        (sequence && !Content::BindLiveActorSequenceResources(0, previous)) ||
        (next.change_weapon && !ReplaceLiveFieldModel(kWeapon, old_weapon)) ||
        (next.change_shield && !ReplaceLiveFieldModel(kShield, old_shield))) {
      throw std::runtime_error("Cannot restore previous field equipment");
    }
  } else if (next.change_shield) {
    LiveGear().remembered_shield =
        next.shield.inventory_item ? next.shield.inventory_item : shield;
  }
  Menu::Framework::ResetLiveAshleyEquipmentPose();
  return ready;
}

void CommitGear() {
  auto& gear = LiveGear();
  const auto selected = std::exchange(gear.selected, std::nullopt);
  auto* stats =
      Battle::characterState ? Battle::characterState->stats : nullptr;
  if (!selected || !stats || !gear.book.Number(LiveInventory(), *selected) ||
      Content::FindLiveFreeActorAssetRequest() != 0 ||
      !Inventory::StoreLiveEquippedStats()) {
    Refuse("Equipment changed or asset queue busy");
    return;
  }
  const auto change = PlanChange(*selected, *stats);
  if (!change) {
    Refuse(change.error());
    return;
  }
  if (!ApplyChange(*change, *stats)) {
    Refuse("Could not load field equipment");
    return;
  }
  Core::LogInfo("gear", "Equipped {} slot {} shield {}",
                InventoryTableName(selected->table), selected->slot,
                stats->shield.inventory_item
                    ? stats->shield.inventory_item->slot + 1
                    : 0);
}

void Cycle(std::uint32_t press, bool drawn) {
  auto& gear = LiveGear();
  const auto* stats =
      Battle::characterState ? Battle::characterState->stats : nullptr;
  if (!stats) {
    Refuse("Missing equipment owner");
    return;
  }
  const auto table = press & (Input::Left | Input::Right) ? kWeapons : kShields;
  const auto equipped = table == kWeapons ? stats->weapon.inventory_item
                                          : stats->shield.inventory_item;
  const auto from =
      gear.selected && gear.selected->table == table ? gear.selected : equipped;
  gear.selected.reset();
  gear.settle = 0;
  const auto frame = gear.notice.frame;
  if (table == kShields && IsTwoHandedWeapon(stats->weapon.blade.category)) {
    Notify("Two-handed weapon");
    return;
  }
  const auto next = gear.book.Cycle(LiveInventory(), table, from,
                                    (press & (Input::Left | Input::Up)) != 0);
  if (!next) {
    Notify(table == kWeapons ? "No pinned weapons" : "No pinned shields");
  } else if (Preview(*next) && next != equipped) {
    gear.selected = next;
    constexpr int kBattleExtraTicks = 30;
    gear.settle = kSettleTicks + (drawn ? kBattleExtraTicks : 0);
  }
  constexpr int kSettledFrame = 4;
  gear.notice.frame = std::min(frame, kSettledFrame);
}

using WornItems = decltype(ArmorSelection::items);
WornItems Wearing() {
  WornItems worn{};
  auto& bag = LiveInventory();
  for (const auto& row : bag.State().armor) {
    if (row.item.worn_limb) {
      worn.at(row.item.worn_limb - 1) =
          bag.HandleAt(InventoryTable::kArmor, row.slot);
    }
  }
  return worn;
}

bool Wear(std::size_t index, std::optional<ItemHandle> item) {
  return index == kAccessoryWorn - 1
             ? EquipLiveAshleyAccessory(item)
             : EquipLiveAshleyArmor(static_cast<int>(index), item);
}

bool CheckArmor(const ArmorSelection& set, const WornItems& before) {
  const auto& bag = LiveInventory();
  for (std::size_t i = 0; i < set.items.size(); ++i) {
    const auto item = set.items.at(i);
    if (!item || item == before.at(i)) continue;
    const auto* piece = bag.Armor(*item);
    if (!piece ||
        piece->category != Menu::Inventory::ArmorCategoryForPart(i + 1) ||
        std::ranges::count(set.items, item) != 1) {
      return false;
    }
    if (i == kAccessoryWorn - 1) {
      AccessorySpawnLoadout accessory;
      if (!LoadInventoryAccessoryStats(accessory, item, bag)) return false;
    } else {
      ArmorLoadout armor;
      if (!LoadInventoryArmorStats(armor, item, bag)) return false;
    }
  }
  return true;
}

bool Dress(const WornItems& before, const WornItems& after) {
  // Free both arms before moving a glove from one to the other.
  for (std::size_t i = 0; i < after.size(); ++i) {
    if (before.at(i) && before.at(i) != after.at(i) && !Wear(i, {})) {
      return false;
    }
  }
  for (std::size_t i = 0; i < after.size(); ++i) {
    if (after.at(i) && before.at(i) != after.at(i) && !Wear(i, after.at(i))) {
      return false;
    }
  }
  return true;
}

void ApplyArmor(ArmorSelection set) {
  constexpr std::array<std::string_view, kAccessoryWorn> kParts{
      "R.Arm", "L.Arm", "Head", "Body", "Legs", "Limb", "Acc"};
  const auto before = Wearing();
  std::string missing;
  for (std::size_t i = 0; i < set.items.size(); ++i) {
    if (set.missing.at(i)) {
      missing += std::format(" {}", kParts.at(i));
      set.items.at(i) = before.at(i);
    }
  }
  if (!CheckArmor(set, before)) {
    Refuse("Armor set no longer fits");
    return;
  }
  if (!Inventory::StoreLiveEquippedStats()) {
    Refuse("Could not store armor condition");
    return;
  }
  if (!Dress(before, set.items)) {
    if (!Dress(Wearing(), before)) {
      throw std::runtime_error("Cannot restore previous armor set");
    }
    Refuse("Could not equip armor");
    return;
  }
  if (missing.empty()) {
    Notify("Armor set equipped");
  } else {
    Notify(missing, "Missing");
  }
  Core::LogInfo("gear", "Armor set {} applied, missing: {}",
                LiveGear().choice + 1, missing);
}
}  // namespace

GearShortcuts& LiveGear() {
  static GearShortcuts gear;
  return gear;
}

GearCommand UpdateLiveGear(const Input::InputSystem& input, bool ready,
                           bool drawn, int ticks) {
  auto& gear = LiveGear();
  const auto buttons = Input::LiveButtons();
  if (input.State().reset_presses || !LiveInventoryOwner() ||
      (buttons.held & (Input::L2 | Input::Triangle | Input::Cross |
                       Input::Start | Input::Square))) {
    gear.CancelSelection();
    return GearCommand::kNone;
  }
  const auto directions = gear.enabled ? input.PadDirections() : 0U;
  if (!ready || Input::LiveMouse().move) {
    gear.CancelSelection();
    gear.directions = directions;
    return GearCommand::kNone;
  }
  const bool open =
      gear.armor && !gear.walk
          ? buttons.held == Input::R2 && buttons.pressed == Input::R2
          : gear.TapArmor(buttons.held, buttons.pressed, ticks);
  if (open) {
    gear.CancelSelection();
    gear.picking = true;
    gear.operation = ArmorOperation::kEquip;
    return GearCommand::kOpenSets;
  }
  const auto press = directions & buttons.pressed;
  if (std::has_single_bit(press)) Cycle(press, drawn);
  gear.directions = directions;
  if (!gear.selected) return GearCommand::kNone;
  gear.settle -= ticks;
  if (gear.settle > 0) {
    return buttons.pressed & Input::Circle ? GearCommand::kConsumed
                                           : GearCommand::kNone;
  }
  if (drawn) {
    gear.sheathing = true;
    return GearCommand::kSheathe;
  }
  CommitGear();
  return GearCommand::kConsumed;
}

bool FinishLiveGearSheathe() {
  auto& gear = LiveGear();
  if (!std::exchange(gear.sheathing, false)) return false;
  CommitGear();
  return true;
}

bool UpdateLiveArmorPicker() {
  auto& gear = LiveGear();
  const auto press = Input::LiveButtons().pressed;
  if (press & Input::R2) {
    gear.picking = false;
  } else if (gear.operation == ArmorOperation::kConfirm) {
    if (press & Input::Cross) gear.operation = ArmorOperation::kEquip;
    if (press != Input::Circle) return true;
    const auto saved = gear.book.Remember(LiveInventory(), gear.choice);
    if (saved) {
      Notify("Armor set saved");
    } else {
      Refuse(saved.error());
    }
    gear.picking = false;
  } else if (press & (Input::L1 | Input::R1)) {
    const auto mode =
        press & Input::L1 ? ArmorOperation::kStore : ArmorOperation::kRename;
    gear.operation = gear.operation == mode ? ArmorOperation::kEquip : mode;
  } else {
    const auto found = std::ranges::find(kArmorButtons, press);
    if (found == kArmorButtons.end()) return true;
    gear.choice = static_cast<std::size_t>(found - kArmorButtons.begin());
    if (gear.operation == ArmorOperation::kStore) {
      gear.operation = ArmorOperation::kConfirm;
    } else if (gear.operation == ArmorOperation::kRename) {
      gear.rename_requested = true;
      gear.picking = false;
    } else if (auto set = gear.book.Recall(LiveInventory(), gear.choice)) {
      ApplyArmor(*set);
      gear.picking = false;
    } else {
      Menu::PlayInvalidSound();
    }
  }
  return gear.picking;
}
}  // namespace VS::Items
