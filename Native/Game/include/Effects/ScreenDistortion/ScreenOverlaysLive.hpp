#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Effects/ScreenDistortion/RadialWarp.hpp"

// Bind the active controller to native field capture and overlay draws.
namespace VS::Effects::ScreenDistortion {
// func_800F9800.
void SetLiveFeedbackLayer(int ordering_layer);
// func_800F986C: the feedback tiles of the controller's feedback layer.
void DrawLiveFeedbackTiles();
// func_800F9BC0: the typed radial warp setter for event camera commands.
void SetLiveRadialWarp(RadialWarpSettings settings);
// func_800F9BC0 behind word arguments; keeps the low halfword of each, as the
// original's stores did for its word-passing callers.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void SetLiveRadialWarpWords(int scale_word, int growth_word);
// func_800F9DE8.
void SetLiveVignetteEnabled(int enabled);
// func_800F9FB8: the vignette in the foreground.
void DrawLiveVignette();

// The controller lifetime (ScreenOverlayLifetime.cpp) over D_800EB9B4 and its
// default controller (VS::Effects::screenEffectDefaults), the disc queue,
// and overlay workspace. Attaching points D_800EB9B4 at the
// defaults; detaching resets the defaults. func_800CA97C.
void ResetLiveScreenOverlay();
// _loadScreff2. Refuses a missing controller. A failed read is reported
// and detached so script waits end and a later acquisition can retry.
void LoadLiveScreenOverlay(int begin_load);
// func_800CB708.
void DrawLiveScreenOverlay();
// func_800CB79C.
void AcquireLiveScreenOverlay();
// func_800CB7DC.
void ReleaseLiveScreenOverlay();
}  // namespace VS::Effects::ScreenDistortion
