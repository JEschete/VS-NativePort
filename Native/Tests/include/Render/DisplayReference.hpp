#pragma once
#include "Legacy/Render/LibGpu.hpp"
#include "Render/Display.hpp"
namespace VS::Render {
// decomp: vs_main_drawEnv (vs_main_drawEnv@SLUS_010.40)
extern VS::Legacy::DRAWENV legacyDrawEnvironments[kFrameBufferCount];
// decomp: vs_main_dispEnv (vs_main_dispEnv@SLUS_010.40)
extern VS::Legacy::DISPENV legacyDisplayEnvironments[kFrameBufferCount];
}  // namespace VS::Render
