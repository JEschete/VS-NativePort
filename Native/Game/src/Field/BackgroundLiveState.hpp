#pragma once
// Hand-maintained (tools/port/owned.csv).
// The room background globals as the copied room loader, weather effects,
// room state and snapshot read and write them. BackgroundLive.cpp defines
// them and mirrors them into the typed RoomBackgroundState
// (Field/Background.hpp) around each call.

#include <stdint.h>

#include <cstdint>

#include "Legacy/Psx.hpp"

namespace VS::Field {
// decomp: D_800F1CE0 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.h:55): zero
// vectors; [0] is the sky dome's turn outside a room.
extern VS::Core::Math::VECTOR backgroundReferenceVectors[2];
// decomp: D_800F1D78 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:366): the
// five gradient colours last spread over the sky dome.
inline constexpr int kBackgroundGradientColorCount = 5;
extern int backgroundGradientColors[kBackgroundGradientColorCount];
// decomp: D_800F1DB4 and D_800F1DB6 (BATTLE/BATTLE.PRG
// src/BATTLE/BATTLE.PRG/146CPrivate.h:374): the tiled background's scroll
// offset.
extern int16_t backgroundOffsetX;
extern int16_t backgroundOffsetY;
// decomp: D_800F1DB8 and D_800F1DBA (BATTLE/BATTLE.PRG
// src/BATTLE/BATTLE.PRG/146C.c:375): the Q12 parallax of the camera's yaw and
// pitch.
extern int16_t backgroundParallaxScaleXFixed12;
extern int16_t backgroundParallaxScaleYFixed12;
// decomp: D_800F1DBE (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:376): how
// many texture pages the tiled background holds.
extern int16_t legacyBackgroundTextureReservationId;
// decomp: D_800F1DC6 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:377): 1
// when the room's five colours match and a solid backdrop replaces the dome.
extern char isSolidBackground;
// decomp: D_800F1DC8 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:378): the
// tiled background's first texture page.
extern char legacyBackgroundTexturePage;
// decomp: D_800F1DC9 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/146C.c:379): 1
// while the tiled background is drawn.
extern std::uint8_t isTiledBackgroundEnabled;
}  // namespace VS::Field
