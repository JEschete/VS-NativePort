#pragma once

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::container {
void DrawLiveCategoryIcons(int animation_step, int details_phase);
[[nodiscard]] int UpdateLiveWeaponDetails(int selection);
[[nodiscard]] int UpdateLiveBladeDetails(int selection);
[[nodiscard]] int UpdateLiveGripDetails(int selection);
[[nodiscard]] int UpdateLiveShieldDetails(int selection);
[[nodiscard]] int UpdateLiveArmorDetails(int selection);
[[nodiscard]] int UpdateLiveGemDetails(int selection);
[[nodiscard]] int UpdateLiveItemDetails(int selection);

// The detail controllers on the screen's framework context.
void DrawOwnedCategoryIcons(Framework::Context& framework, int animation_step,
                            int details_phase);
[[nodiscard]] int UpdateOwnedWeaponDetails(Framework::Context& framework,
                                           int selection);
[[nodiscard]] int UpdateOwnedBladeDetails(Framework::Context& framework,
                                          int selection);
[[nodiscard]] int UpdateOwnedGripDetails(Framework::Context& framework,
                                         int selection);
[[nodiscard]] int UpdateOwnedShieldDetails(Framework::Context& framework,
                                           int selection);
[[nodiscard]] int UpdateOwnedArmorDetails(Framework::Context& framework,
                                          int selection);
[[nodiscard]] int UpdateOwnedGemDetails(Framework::Context& framework,
                                        int selection);
[[nodiscard]] int UpdateOwnedItemDetailDispatch(Framework::Context& framework,
                                                int selection);

// Cold session/test initialization only. Ordinary MENUD reload retains BSS.
void ResetLiveContainerDetailControllers();
}  // namespace VS::Menu::container
