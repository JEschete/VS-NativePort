#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "Input/ControllerLive.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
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

inline std::span<char> FindLiveItemDetailText(char* text,
                                              std::span<char> borrowed_buffer) {
  const auto address = reinterpret_cast<std::uintptr_t>(text);
  const std::array tables{
      borrowed_buffer, VS::Menu::Framework::SessionWorkspace().strings,
      std::span<char>{reinterpret_cast<char*>(VS::Menu::Framework::itemHelp),
                      VS::Menu::Framework::itemHelp == nullptr
                          ? 0
                          : Framework::kItemHelpBytes},
      std::span<char>{reinterpret_cast<char*>(VS::Menu::Framework::ItemNames()),
                      VS::Menu::Framework::ItemNames() == nullptr
                          ? 0
                          : Framework::kItemNamesBytes}};
  for (const auto table : tables) {
    const auto first = reinterpret_cast<std::uintptr_t>(table.data());
    if (!table.empty() && address >= first && address - first < table.size()) {
      return {text, table.size() - (address - first)};
    }
  }
  return {};
}
}  // namespace VS::Menu::Inventory
