#pragma once

#include <cstddef>
#include <expected>
#include <string>
#include <vector>

#include "Battle/Encounter.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Game {

// Each tile's floor class, row-major over the room's collision grid.
std::expected<std::vector<EncounterFloor>, std::string> ReadEncounterFloor(
    const VS::Content::RoomNavigation& navigation);

bool IsEncounterHostileSpawn(const VS::Content::RoomEnemyPlacement& source);

bool UsesConfiguredEncounterPlacements(const EncounterSetup& setup, int zone,
                                       int room,
                                       bool external_event_started = false);
bool UsesEncounterRoomEvents(const EncounterSetup& setup,
                             bool external_event_started);

std::expected<VS::Content::RoomEnemyPlacement, std::string>
ReadEncounterSpawnProfile(const EncounterEnemy& enemy);

std::expected<VS::Items::WeaponSpawnLoadout, std::string> ReadEncounterWeapon(
    EncounterWeapon weapon);

std::expected<VS::Content::RoomEnemyPlacement, std::string>
PrepareEncounterSpawn(const VS::Content::RoomEnemyPlacement& source,
                      const EncounterSpawn& instance, std::size_t index);

}  // namespace VS::Game
