#include "Menu/Status/ComponentDescriptionsLive.hpp"

#include <cstddef>
#include <cstdint>

#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Status/ComponentDescriptions.hpp"

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
namespace {
class LiveComponentDisplay final : public ComponentDisplay {
 public:
  explicit LiveComponentDisplay(Framework::Context& framework)
      : framework_(framework) {}
  void ShowBladeStats(const Items::WeaponLoadout& weapon) override {
    Framework::PopulateLiveBladeStats(&weapon);
  }
  void ShowGripStats(const Items::EquipmentPart& grip) override {
    Framework::PopulateLiveGripStats(&grip);
  }
  void ShowGemStats(const Items::EquipmentPart& gem) override {
    Framework::PopulateLiveGemStats(&gem);
  }
  void HideComponentBars() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kStatic);
  }
  void ClearComponentStats() override { Framework::ResetLiveEquipmentStats(); }
  bool SelectRow(int row) override {
    if (framework_.host.Rows().empty() || row < 0 ||
        static_cast<std::size_t>(row) >= Framework::kRowCount) {
      return false;
    }
    Framework::MenuItem(framework_, row).selected = 1;
    return true;
  }

 private:
  Framework::Context& framework_;
};
}  // namespace

// ComponentDescriptions.cpp formats these parts directly for the selections.
// decomp: initBladeDescription (src/MENU/MENU4.PRG/120.c:234; was
// _initBladeDescription)
// decomp: initGripInfo (src/MENU/MENU4.PRG/120.c:260; was _initGripInfo)
// decomp: initGemInfo (src/MENU/MENU4.PRG/120.c:280; was _initGemInfo)

// decomp: drawWeaponInfoRow (src/MENU/MENU4.PRG/120.c:297; was
// _drawWeaponInfoRow)
ComponentDescription DescribeWeaponComponent(
    Framework::Context& framework, int row,
    const Items::WeaponLoadout& weapon) {
  Framework::LiveItemRowsHost host(&framework);
  LiveComponentDisplay display(framework);
  ComponentContext context{host, host.StringBuffer(), display};
  return SelectWeaponComponent(context, row, weapon);
}

// decomp: drawShieldInfoRow (src/MENU/MENU4.PRG/120.c:343; was
// _drawShieldInfoRow)
ComponentDescription DescribeShieldComponent(
    Framework::Context& framework, int row,
    const Items::ShieldLoadout& shield) {
  Framework::LiveItemRowsHost host(&framework);
  LiveComponentDisplay display(framework);
  ComponentContext context{host, host.StringBuffer(), display};
  return SelectShieldComponent(context, row, shield);
}

// The screen calls ArmorDescription and AccessoryDescription directly.
// decomp: drawArmorInfoRow (src/MENU/MENU4.PRG/120.c:372; was
// _drawArmorInfoRow)
// decomp: drawAccessoryInfoRow (src/MENU/MENU4.PRG/120.c:387; was
// _drawAccessoryInfoRow)

// decomp: equipmentDetailElementSelectable (src/MENU/MENU4.PRG/120.c:405; was
// _equipmentDetailElementSelectable)
int IsLiveDetailElementSelectable(int element, int flags) {
  return static_cast<int>(IsDetailElementSelectable(
      element, static_cast<std::uint32_t>(flags),
      VS::Menu::Framework::SessionEquipmentDetails().page));
}
}  // namespace VS::Menu::Status
