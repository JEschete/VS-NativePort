#include "Field/LoadedRoom.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Log.hpp"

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

RoomInstance& Install(Content::SharedRoom definition,
                      Content::RoomDefinition room) {
  std::unique_ptr<const Audio::SoundEffectBank> bank = RoomSoundBank(room);
  return currentRoom.emplace(RoomInstance{.definition = std::move(definition),
                                          .room = std::move(room),
                                          .weather_area = std::nullopt,
                                          .sound_bank = std::move(bank)});
}
}  // namespace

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
