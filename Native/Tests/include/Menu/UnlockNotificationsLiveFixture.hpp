#pragma once

#include <cstdint>
#include <iterator>

#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/TextBox.hpp"

namespace menu_unlock_tests {

// Runs the MENU2 unlock notifications one frame at a time through the
// framework submenu, as the battle menu does after a kill. Restores the menu
// bytes and text boxes the frames write.
class UnlockNotifications {
 public:
  static constexpr int kStateIndex = 0;
  // Steps of vs_menu2_actionUnlock (BattleAbilitiesUnlock.cpp).
  static constexpr std::uint8_t kCheckBreakArt = 1;
  static constexpr std::uint8_t kUpdateBreakArt = 2;
  static constexpr std::uint8_t kCheckAbility = 3;
  static constexpr std::uint8_t kUpdateAbility = 4;
  static constexpr std::uint8_t kDismiss = 5;

  UnlockNotifications(bool break_art, bool ability) {
    VS::Menu::Framework::SessionState().unlocked_break_art = break_art ? 1 : 0;
    VS::Menu::Framework::SessionState().unlocked_battle_ability =
        ability ? 1 : 0;
    VS::Menu::Framework::SessionState().submenu_states[kStateIndex] = 0;
  }
  UnlockNotifications(const UnlockNotifications&) = delete;
  UnlockNotifications& operator=(const UnlockNotifications&) = delete;
  ~UnlockNotifications() { VS::Menu::Framework::DestroyLiveMenuScreens(); }

  static int Frame() {
    return VS::Menu::Framework::RunLiveSubmenu(
        static_cast<int>(VS::Menu::Framework::Submenu::kUnlockNotifications),
        kStateIndex);
  }
  [[nodiscard]] static std::uint8_t Step() {
    return static_cast<std::uint8_t>(
        VS::Menu::Framework::SessionState().submenu_states[kStateIndex]);
  }
  // Runs one frame and returns the step it leaves, or -1 if the screen ended.
  [[nodiscard]] static int Advance() { return Frame() == 0 ? Step() : -1; }

 private:
  equipment_detail_tests::ValueRestore<std::uint8_t> saved_state_{
      VS::Menu::Framework::SessionState().submenu_states[kStateIndex]};
  equipment_detail_tests::ValueRestore<std::uint8_t> saved_break_art_{
      VS::Menu::Framework::SessionState().unlocked_break_art};
  equipment_detail_tests::ValueRestore<std::uint8_t> saved_ability_{
      VS::Menu::Framework::SessionState().unlocked_battle_ability};
  equipment_detail_tests::ArrayRestore<VS::Menu::TextBoxState,
                                       std::size(VS::Menu::textBoxes)>
      saved_boxes_{VS::Menu::textBoxes};
};

}  // namespace menu_unlock_tests
