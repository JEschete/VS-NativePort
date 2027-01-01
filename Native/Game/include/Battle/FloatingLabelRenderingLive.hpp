#pragma once

#include "Battle/FloatingLabelRendering.hpp"

namespace VS::Battle {
struct FloatingLabel;
int DrawLiveValueLabelCaption(int x, int y, VS::Battle::FloatingLabel* label);
void DrawLiveLockedFloatingLabel(int x, int y,
                                 VS::Battle::FloatingLabel* label);
void DrawLiveStatusRemovalMarker(int x, int y, int animation_step);
void DrawLiveAbilityTimingResult(int x, int y,
                                 VS::Battle::FloatingLabel* label);
void DrawLiveChainCount(int x, int y, VS::Battle::FloatingLabel* label);
void DrawLiveGearNotice(int frame, std::string_view name,
                        std::string_view details);
void DrawLiveAbilityTimingCue();
// The shared label renderer and its ordered native quad draw.
FloatingLabelRenderWorld& LiveFloatingLabelRenderer();
bool DrawLiveFloatingLabelQuad(const FloatingLabelQuad& quad,
                               Render::OverlayLayer layer);
}  // namespace VS::Battle
