#pragma once

#include <vector>

#include "Battle/Encounter.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "nlohmann/json.hpp"

// The static scene inventory (COMBAT_LAB.md): the event programs the game
// runs, as the converted documents hold them (events/<id>.json and the room
// scripts of room.json), with their control flow graphs and room handoffs.
// Indexing a scene does not prove it plays.
namespace VS::combat_lab {

// `script`'s instructions reachable from its first, with the control flow
// edges between them by instruction index. Throws std::runtime_error for an
// opcode the VM refuses or a branch outside the program.
nlohmann::json DescribeSceneScript(const Content::EventScript& script);
// Every numbered event the store's conversion manifest publishes, read with
// Content::LoadEventScript.
nlohmann::json ReadSceneEvents(const Content::DataStore& store);
// Every converted room's triggers, entry and door scripts, read with
// Content::RoomRecordsReader, with the encounter catalog's fixture context.
nlohmann::json ReadSceneRooms(const Content::DataStore& store,
                              const std::vector<Game::EncounterZone>& catalog);
// The inventory document: the events, the rooms, and the actor animation
// banks and movie the store holds.
nlohmann::json ReadSceneCatalog(
    const std::vector<Game::EncounterZone>& catalog);

}  // namespace VS::combat_lab
