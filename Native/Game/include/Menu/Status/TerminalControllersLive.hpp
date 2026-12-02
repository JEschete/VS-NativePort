#pragma once

#include <cstdint>

#include "Menu/Status/TerminalControllers.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
int LiveUpdateEquipmentDetails(int row);
int LiveUpdateEquipmentList(int element);
int LiveUpdateOwnedEquipmentList(Framework::Context& context,
                                 EquipmentListState& list,
                                 EquipmentDetailState& detail,
                                 TerminalFrame& frame, TerminalView& view,
                                 int element);
void LiveDrawModelSlideFade();
void LiveDrawBackground();
void LiveDrawFrame();
// The pointer must be one of Framework's live submenu-state bytes.
int LiveUpdateStatusTerminal(std::uint8_t* state);
int LiveUpdateOwnedStatusTerminal(Framework::Context& context,
                                  StatusTerminalState& screen,
                                  EquipmentDetailState& equipment_detail,
                                  EquipmentListState& equipment_list,
                                  TerminalFrame& frame, TerminalView& view,
                                  bool& view_initialized, std::uint8_t& state);

// The controllers' MENU4.PRG program state.
[[nodiscard]] const EquipmentDetailState& LiveEquipmentDetailControllerState();
[[nodiscard]] const EquipmentListState& LiveEquipmentListControllerState();
[[nodiscard]] const StatusTerminalState& LiveStatusTerminalControllerState();
[[nodiscard]] std::uint64_t RefusedLiveTerminalControllerCount();
}  // namespace VS::Menu::Status
