#include "Menu/Status/DetailTransitionsLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Core/Log.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/DetailTransitions.hpp"

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
namespace {
void Refuse(std::string_view reason) {
  VS::Core::LogWarn("menu.status", "{}", reason);
}

bool RowsAvailable() {
  if (VS::Menu::Framework::menuItems == nullptr) {
    Refuse("status transition: missing menu workspace");
    return false;
  }
  return true;
}

class LiveTransitionHost final : public DetailTransitionHost {
 public:
  explicit LiveTransitionHost(Framework::Context* context = nullptr)
      : context_(context) {}
  void Refuse(std::string_view reason) override {
    if (context_ != nullptr) {
      context_->host.Refuse(reason);
    } else {
      Status::Refuse(reason);
    }
  }
  std::span<Framework::MenuRow> Rows() override {
    if (context_ != nullptr) {
      return context_->host.Rows();
    }
    return VS::Menu::Framework::menuItems == nullptr
               ? std::span<Framework::MenuRow>{}
               : std::span{&Framework::LiveMenuRow(0), Framework::kRowCount};
  }
  std::span<const std::uint8_t> StatusText() override {
    const auto bytes = std::as_bytes(std::span(statusStrings));
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()};
  }
  Framework::MenuRow* CreateTitle(const Framework::RowPlacement& placement,
                                  std::span<const std::uint8_t> text) override {
    if (context_ != nullptr) {
      const Framework::LiveContextSync sync(*context_);
      return &Framework::SetMenuItem(*context_, placement, text);
    }
    if (!RowsAvailable()) {
      return nullptr;
    }
    return &Framework::SetLiveMenuItemText(placement, text);
  }
  void FlyOutRight(int row) override {
    if (context_ != nullptr) {
      const Framework::LiveContextSync sync(*context_);
      Framework::FlyOutRowRight(*context_, row);
      return;
    }
    Framework::FlyOutLiveRowRight(row);
  }
  void SetStatPages(int command) override {
    Framework::UpdateLiveEquipmentStatPages(command);
  }
  void AnimatePrimaryStats(int command) override {
    Framework::UpdateLivePrimaryStatPanel(command);
  }
  void PlayLeaveSound() override {
    if (context_ != nullptr) {
      context_->host.PlaySound(Framework::MenuSound::kLeave);
      return;
    }
    Menu::PlayLeaveSound();
  }
  void ClearRowsExcept(int row) override {
    if (context_ != nullptr) {
      const Framework::LiveContextSync sync(*context_);
      Framework::ClearMenuExcept(*context_, row);
      return;
    }
    Framework::ClearLiveMenuExcept(row);
  }
  void FlyOutLeft(int row) override {
    if (context_ != nullptr) {
      const Framework::LiveContextSync sync(*context_);
      Framework::FlyOutRowLeft(*context_, row);
      return;
    }
    Framework::FlyOutLiveRowLeft(row);
  }
  void AnimateDpPpBars(int command) override {
    Framework::UpdateLiveDpPpBars(command);
  }

 private:
  Framework::Context* context_ = nullptr;
};
}  // namespace

// decomp: updateEquipmentDetailSelection (src/MENU/MENU4.PRG/120.c:466; was
// _updateEquipmentDetailSelection)
int NavigateLiveDetailElements(unsigned int selected, int flags) {
  Framework::StatusViewNavigation links{};
  for (std::size_t row = 0; row < links.size(); ++row) {
    std::ranges::copy(VS::Menu::Framework::statusViewNavigationMap[row],
                      links[row].begin());
  }
  const auto result = NavigateDetailElements(
      {.selected = selected,
       .flags = static_cast<std::uint32_t>(flags),
       .repeat = static_cast<std::uint32_t>(VS::Input::buttonRepeat),
       .stat_page =
           static_cast<std::uint8_t>(VS::Menu::Framework::itemStatPage),
       .links = links});
  if (!result) {
    Refuse("status transition: invalid or cyclic detail navigation");
    return std::bit_cast<int>(selected);
  }
  return *result;
}

// decomp: setActiveRow (src/MENU/MENU4.PRG/120.c:1302; was _setActiveRow)
void HoistLiveEquipmentRow(int row) {
  LiveTransitionHost host;
  static_cast<void>(HoistEquipmentRow(host, row));
}
void HoistOwnedEquipmentRow(Framework::Context& context, int row) {
  LiveTransitionHost host(&context);
  static_cast<void>(HoistEquipmentRow(host, row));
}

// decomp: animateEquipmentDetailTransition (src/MENU/MENU4.PRG/120.c:1321; was
// _animateEquipmentDetailTransition)
void BeginLiveDetailTransition(int row) {
  LiveTransitionHost host;
  static_cast<void>(BeginDetailTransition(host, row));
}

// decomp: initUi (src/MENU/MENU4.PRG/120.c:1351; was _initUi)
void InitializeLiveDetailPanel(int row, int class_affinity) {
  LiveTransitionHost host;
  static_cast<void>(InitializeDetailPanel(host, row, class_affinity));
}
void InitializeOwnedDetailPanel(Framework::Context& context, int row,
                                int class_affinity) {
  LiveTransitionHost host(&context);
  static_cast<void>(InitializeDetailPanel(host, row, class_affinity));
}

// decomp: setWeaponRow (src/MENU/MENU4.PRG/120.c:1361; was _setWeaponRow)
void SetLiveWeaponComponentRow(int row, VS::Items::WeaponLoadout* weapon,
                               int init) {
  if (weapon == nullptr) {
    Refuse("status transition: missing weapon");
    return;
  }
  if (!RowsAvailable()) {
    return;
  }
  Framework::LiveItemRowsHost host;
  static_cast<void>(SetWeaponComponentRow(host, row, *weapon, (init & 1) != 0));
}

// decomp: setShieldRow (src/MENU/MENU4.PRG/120.c:1421; was _setShieldRow)
void SetLiveShieldGemRow(int row, VS::Items::ShieldLoadout* shield, int init) {
  if (shield == nullptr) {
    Refuse("status transition: missing shield");
    return;
  }
  if (!RowsAvailable()) {
    return;
  }
  Framework::LiveItemRowsHost host;
  static_cast<void>(SetShieldGemRow(host, row, *shield, (init & 1) != 0));
}

// decomp: exitEquipmentDetail (src/MENU/MENU4.PRG/120.c:1466; was
// _exitEquipmentDetail)
void ExitLiveEquipmentDetails(int clear_dp_pp) {
  if (!RowsAvailable()) {
    return;
  }
  LiveTransitionHost host;
  ExitEquipmentDetails(host, clear_dp_pp != 0);
}

void ExitOwnedEquipmentDetails(Framework::Context& context, bool clear_dp_pp) {
  LiveTransitionHost host(&context);
  ExitEquipmentDetails(host, clear_dp_pp);
}
}  // namespace VS::Menu::Status
