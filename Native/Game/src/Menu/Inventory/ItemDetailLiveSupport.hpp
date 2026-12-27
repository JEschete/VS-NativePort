#pragma once

#include <cstdint>

#include "Input/ControllerLive.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentDetailControllers.hpp"

namespace VS::Menu::Inventory {
// A detail controller's world on its screen's framework context.
template <typename World>
class LiveDetailWorld : public World {
 public:
  std::int32_t RowsReady() override {
    require_rows_();
    return Framework::AreMenuRowsIdle(framework_) ? 1 : 0;
  }
  std::uint32_t PressedButtons() override {
    return VS::Input::LiveButtons().pressed;
  }
  void BeginTransition(DetailRowId row) override {
    BeginOwnedDetailsTransition(framework_, row.index);
  }
  void InitializeLayout(DetailRowId row, DetailStatPages pages) override {
    InitializeOwnedDetailsLayout(framework_, row.index,
                                 static_cast<int>(pages));
  }

 protected:
  LiveDetailWorld(Framework::Context& framework, void (*require_rows)())
      : framework_(framework), require_rows_(require_rows) {}
  [[nodiscard]] Framework::Context& FrameworkContext() { return framework_; }

 private:
  Framework::Context& framework_;
  void (*require_rows_)();
};

}  // namespace VS::Menu::Inventory
