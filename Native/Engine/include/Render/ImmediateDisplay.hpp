#pragma once

#include <span>

#include "Render/DrawPolygon.hpp"

namespace VS::Render {
// Title file screens swap independently of the field. In-game screens
// append to the picture still waiting for the next field swap.
void BeginImmediateDisplay();
void SwapImmediateDisplay();
void EndImmediateDisplay();
[[nodiscard]] bool DrawImmediate(std::span<const DrawPolygon> draws);
}  // namespace VS::Render
