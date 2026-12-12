#pragma once
// Hand-maintained (tools/port/owned.csv).

// Bindings from the generated event VM frame update to the typed splash and
// weather tweens and the scanline overlay (ScriptEffectCommands.hpp)
// (tools/port/copy_fixups.py OWNED_CALL_BINDINGS).
#include "Event/ScriptEffectCommands.hpp"

namespace VS::Event {
// decomp: func_800BB874 (src/BATTLE/BATTLE.PRG/4DEA8.c:3586): draws the
// overlay into the frame's primitive buffer. A frame whose buffer cannot
// hold it is skipped.
void DrawLiveScanlineOverlay();
// decomp: func_800BB9B0 (src/BATTLE/BATTLE.PRG/4DEA8.c:3620)
void UpdateLiveImageTweens();
// decomp: func_800BBAFC (src/BATTLE/BATTLE.PRG/4DEA8.c:3645)
void UpdateLiveWeatherTween();
// The splash tween record (D_800F4B30) of `layer`; idle past the records.
[[nodiscard]] SplashTween LiveSplashTween(int layer);
// Stores `layer`'s splash tween record, keeping its reserved byte; nothing
// happens past the records.
void SetLiveSplashTween(int layer, const SplashTween& tween);

// The event's weather tween (D_800F4B88) as a typed value, and back; the
// store leaves the record's two reserved bytes alone.
[[nodiscard]] WeatherTween LiveWeatherTween();
void StoreLiveWeatherTween(const WeatherTween& tween);
// BATTLE.PRG's reload overwrites the splash and weather tween records
// (D_800F4B30..D_800F4B9E) with its zero file bytes (#615).
void ResetLiveEventImageTweens();
}  // namespace VS::Event
