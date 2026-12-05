#include "Field/LoadedRoom.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Items/ChestLoot.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/Loot.hpp"

namespace VS::Field {
namespace {
std::optional<RoomInstance> currentRoom;

// The bank the room's effect scripts play: its sound effects, numbered from 1.
// The game never changes them, so the bank is built once per load.
std::unique_ptr<const Audio::SoundEffectBank> RoomSoundBank(
    const Content::RoomDefinition& room) {
  const std::vector<Content::RoomSoundEffect>& effects =
      room.gameplay.sound_effects;
  if (effects.empty()) return nullptr;
  std::vector<Audio::SoundBankEffect> bank;
  bank.reserve(effects.size());
  for (const Content::RoomSoundEffect& effect : effects) {
    bank.push_back({.sample_bank = effect.sample_bank,
                    .entries = effect.entries,
                    .programs = effect.programs});
  }
  std::unique_ptr<const Audio::SoundEffectBank> built =
      Audio::SoundEffectBank::Build(bank);
  if (built == nullptr) {
    VS::Core::LogError("field", "room sound effects overflow a sound bank");
  }
  return built;
}

// The chests the room's containers place, closed, the first holding the room's
// loot: the room load then opens those whose flags are set. A converted room's
// fields fit the chest's 16-bit fields, as its room file encoding
// (Content::RoomFileBytes) checks before the room loads.
std::vector<Items::TreasureChest> RoomChests(
    const Content::RoomDefinition& room) {
  const auto half = [](auto value) { return static_cast<std::int16_t>(value); };
  std::vector<Items::TreasureChest> chests;
  chests.reserve(room.gameplay.containers.size());
  for (const Content::RoomContainer& container : room.gameplay.containers) {
    chests.push_back({.tile_x = half(container.tile_x),
                      .tile_z = half(container.tile_z),
                      .layer = half(container.layer),
                      .lid_rotation_id = half(container.lid_rotation),
                      .lock_level = half(container.lock),
                      .required_item = half(container.required_item),
                      .opened_flag = half(container.opened_flag),
                      .facing = half(container.facing)});
  }
  if (room.gameplay.loot) {
    // Rooms such as MAP416 hold loot but no container, so nothing offers it.
    static_cast<void>(Items::LoadRoomChestLoot(
        chests, Items::ChestLoot(*room.gameplay.loot)));
  }
  return chests;
}

// The room's floor triggers as the game starts them, each holding its
// record's activation. A converted room's save point ids fit the byte, as its
// room file encoding checks before the room loads.
std::vector<FloorTrigger> RoomFloorTriggers(
    const Content::RoomDefinition& room) {
  std::vector<FloorTrigger> triggers;
  triggers.reserve(room.navigation.floor_triggers.size());
  for (const Content::RoomFloorTrigger& record :
       room.navigation.floor_triggers) {
    const bool save_point =
        record.kind == Content::RoomFloorTriggerKind::kSavePoint;
    const std::uint32_t activation =
        save_point ? record.save_point_id : (record.disabled ? 1U : 0U);
    triggers.push_back({.record = record,
                        .activation = static_cast<std::uint8_t>(activation)});
  }
  return triggers;
}

RoomInstance& Install(Content::SharedRoom definition,
                      Content::RoomDefinition room) {
  std::unique_ptr<const Audio::SoundEffectBank> bank = RoomSoundBank(room);
  std::vector<Items::TreasureChest> chests = RoomChests(room);
  std::vector<FloorTrigger> floor_triggers = RoomFloorTriggers(room);
  return currentRoom.emplace(
      RoomInstance{.definition = std::move(definition),
                   .room = std::move(room),
                   .weather_area = std::nullopt,
                   .sound_bank = std::move(bank),
                   .chests = std::move(chests),
                   .floor_triggers = std::move(floor_triggers)});
}
}  // namespace

std::int16_t TriggerKind(const Content::RoomFloorTrigger& trigger) noexcept {
  return trigger.kind == Content::RoomFloorTriggerKind::kSavePoint
             ? kSavePointTriggerKind
             : static_cast<std::int16_t>(trigger.trap_kind);
}

const Content::ConvertedRoom* CurrentRoomDefinition() noexcept {
  return currentRoom ? currentRoom->definition.get() : nullptr;
}

RoomInstance* CurrentRoomInstance() noexcept {
  return currentRoom ? &*currentRoom : nullptr;
}

void SetCurrentRoomDefinition(Content::SharedRoom room) {
  if (room == nullptr) {
    ClearCurrentRoom();
    return;
  }
  Content::RoomDefinition records = room->room;
  Install(std::move(room), std::move(records));
}

RoomInstance& InstallCurrentRoom(Content::RoomDefinition room) {
  return Install(nullptr, std::move(room));
}

void ClearCurrentRoom() noexcept { currentRoom.reset(); }
}  // namespace VS::Field
