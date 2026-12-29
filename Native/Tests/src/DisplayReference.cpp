#include "Render/DisplayReference.hpp"

#include "Legacy/Render/LibGpu.hpp"
using VS::Legacy::DISPENV;
using VS::Legacy::DRAWENV;
// decomp: vs_main_drawEnv (vs_main_drawEnv@SLUS_010.40)
DRAWENV VS::Render::legacyDrawEnvironments[VS::Render::kFrameBufferCount];

// decomp: vs_main_dispEnv (vs_main_dispEnv@SLUS_010.40)
DISPENV VS::Render::legacyDisplayEnvironments[VS::Render::kFrameBufferCount];
