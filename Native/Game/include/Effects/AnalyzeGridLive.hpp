#pragma once

#include <cstdint>

#include "Effects/AnalyzeGrid.hpp"

namespace VS::Effects {
struct LiveRendererSlot;

// An overlay's analyze grid (AnalyzeGrid.cpp); the behavior catalog
// (Behaviors.hpp) binds each independently verified original overlay.
using AnalyzeGridInstance = bool (*)(AnalyzeGridCommand, AnalyzeGridPlan,
                                     AnalyzeGridHost&);

// Runs `command` of `instance` over the slot's grid state. State remains owned
// by the renderer slot: stopping returns false; the runtime frees it.
[[nodiscard]] bool RunAnalyzeGridBehavior(LiveRendererSlot& slot,
                                          AnalyzeGridCommand command,
                                          std::int32_t packed,
                                          AnalyzeGridInstance instance);
}  // namespace VS::Effects
