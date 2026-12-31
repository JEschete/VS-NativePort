#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>

#include "Content/RoomGameplay.hpp"

namespace VS::Render {
class RoomTextures;
}

// Binding from the zone context (VS::Field::zoneContext), the room instance
// (LoadedRoom.hpp), the pending door and the session's heap, disc queue,
// actors, events, camera and music to the typed zone and room loading rules
// (RoomLoading.hpp). Each adapter keeps the original call shape for the
// generated callers (copy_fixups.py OWNED_CALL_BINDINGS). Refusals are
// reported on the "field" channel.
namespace VS::Field {
[[nodiscard]] Render::RoomTextures& LiveRoomTextures() noexcept;
void SetLiveRoomPrefetch(bool enabled);
// decomp: BATTLE.PRG loadZnd (src/BATTLE/BATTLE.PRG/146C.c:14674; was _loadZnd)
void LiveQueueZoneLoad(int zone_id, std::optional<int> room_id = std::nullopt);
// decomp: BATTLE.PRG finishLoadZnd (src/BATTLE/BATTLE.PRG/146C.c:14697; was
// _finishLoadZnd)
void LiveFinishZoneLoad(int zone_id);
// decomp: BATTLE.PRG func_80089098 (src/BATTLE/BATTLE.PRG/146C.c:14757)
void LiveReleaseZoneData();
// decomp: BATTLE.PRG func_80089104 (src/BATTLE/BATTLE.PRG/146C.c:14770)
int LiveZoneSoundFileId();
// decomp: BATTLE.PRG func_80089114 (src/BATTLE/BATTLE.PRG/146C.c:14901)
void LiveSpawnRoomActors();
// decomp: BATTLE.PRG loadMpd (src/BATTLE/BATTLE.PRG/146C.c:15124; was _loadMpd)
void LiveQueueRoomLoad(int room_id);
// decomp: BATTLE.PRG func_80089DC0 (src/BATTLE/BATTLE.PRG/146C.c:15272)
[[nodiscard]] bool LiveFinishRoomLoad(int room_id);
// decomp: BATTLE.PRG func_8008A3A0 (src/BATTLE/BATTLE.PRG/146C.c:15359)
void LiveUnloadCurrentRoom();

// Whether a zone or room read is in flight: from its start until the load
// that awaits it releases it, whether it has a disc request or loaded from
// its conversion (#560).
[[nodiscard]] bool LiveFileReadPending();
// Forgets the zone and room reads and the blocks they took, for a fresh
// gameplay overlay whose heap no longer holds them.
void LiveForgetFileReads();

// The loaded room's environment (the room instance's typed record); nothing
// without a room or an environment. It lives until the room is cleared.
[[nodiscard]] const std::optional<Content::RoomEnvironment>&
CurrentRoomEnvironment();
// Each is 0, or nothing, without an environment.
// decomp: BATTLE.PRG vs_battle_inWorkshop (src/BATTLE/BATTLE.PRG/146C.c:16672)
int LiveIsCurrentRoomWorkshop();
// decomp: BATTLE.PRG vs_battle_getCurrentSceneId
// (src/BATTLE/BATTLE.PRG/146C.c:16676)
int LiveCurrentSceneId();
// decomp: BATTLE.PRG func_8008D418 (src/BATTLE/BATTLE.PRG/146C.c:16678)
[[nodiscard]] std::optional<Content::RoomSlotRef> LiveRoomFallDestination();
// decomp: BATTLE.PRG func_8008E470 (src/BATTLE/BATTLE.PRG/146C.c:17200)
int LiveIsRoomAudioSequenceAbsent();
// decomp: BATTLE.PRG func_8008E4AC (src/BATTLE/BATTLE.PRG/146C.c:17208)
// The room's flight ceiling; nothing without an environment.
[[nodiscard]] std::optional<std::int16_t> LiveRoomEnvironmentParameter();
// decomp: BATTLE.PRG getRoomTrapLevel (src/BATTLE/BATTLE.PRG/146C.c:17210; was
// _getRoomTrapLevel)
int LiveRoomTrapLevel();
}  // namespace VS::Field
