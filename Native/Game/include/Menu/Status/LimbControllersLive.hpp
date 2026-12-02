#pragma once

#include <cstdint>

#include "Menu/Status/LimbControllers.hpp"

namespace VS::Battle {
struct ActorStats;
}  // namespace VS::Battle

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Checked bindings over the existing actor roster, MENU4 text and menu
// workspace. No actor, string bank or render storage is allocated or freed.
// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
void LiveDrawLimbConditionIndicator(int condition, int position, int dimming);
void LiveDrawLimbLeaderLine(int limb, int position, int unused_fade,
                            int opacity);
void LiveDrawStatusEffectIcons(VS::Battle::ActorStats* actor,
                               int animation_step);
int LiveNavigateStatusEffects(VS::Battle::ActorStats* actor,
                              int selection_active);
int LiveUpdateLimbPanel(int request);
void LiveShowSelectedLimbCondition();
void LivePopulateSelectedLimbDefense();
// The navigation and the condition message on a screen's framework context.
int NavigateOwnedStatusEffects(Framework::Context& framework,
                               VS::Battle::ActorStats* actor,
                               int selection_active);
void ShowOwnedSelectedLimbCondition(Framework::Context& framework);

// The panel's and the navigation's MENU4.PRG program state.
[[nodiscard]] const LimbPanelState& LiveLimbPanelControllerState();
[[nodiscard]] const StatusEffectNavigationState&
LiveStatusEffectNavigationControllerState();
[[nodiscard]] std::uint64_t RefusedLiveLimbControllerCount();
}  // namespace VS::Menu::Status
