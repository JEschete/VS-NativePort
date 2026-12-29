#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Legacy/Psx.hpp"
#include "Menu/Score/GazetteCamera.hpp"

// Binds the camera, preview and compact text to the native field. Panels
// submit as complete runs; missing layers or capacity are reported on
// menu.score.
namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// MENU9.PRG (238.c).
void RestoreLiveCamera();
void BuildLiveViewerCamera(VS::Core::Math::MATRIX* camera_matrix);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void DrawLiveEnemyBanner(int x, int y, int width, int height, int gradient);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void DrawLiveGradientPanel(int x, int y, int width, int height, int gradient);
void DrawLiveFooterBackground(int top);
void RenderLiveOverview(int animation_step);
void DrawLiveViewerEdgeFade();

// The framework-owned score screen's forms of BuildLiveViewerCamera and
// RenderLiveOverview: the viewer camera comes from `settings` instead of the
// module's camera globals.
Core::Math::Transform3 BuildLiveViewerCameraFrom(
    const ViewerCameraSettings& settings);
void RenderLiveOverviewWith(int animation_step,
                            const ViewerCameraSettings& camera);

// Inputs the binding refused since start-up.
[[nodiscard]] std::uint64_t LiveGazetteCameraRefusals() noexcept;
}  // namespace VS::Menu::Score
