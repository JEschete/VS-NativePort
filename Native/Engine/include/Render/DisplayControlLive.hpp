#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Render/DisplayControl.hpp"

// Live binding for the display policies (DisplayControl.cpp): the libgpu
// display and draw environments, the frame-buffer index, the viewport globals
// and the loading image supplied by the boot session.
namespace VS::Render {
// Initial field buffers before the room adopts its own display layout.
void PrepareLiveGameBuffers(const FieldDisplayLayout& layout);
[[nodiscard]] int LiveFrameIndex() noexcept;
void SetLiveFrameIndex(int index) noexcept;
void ShowLiveGameBuffer(int index);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original call shape.
void ConfigureLiveFieldDisplay(int frame_width, int frame_height,
                               int projection_distance, int clear_red,
                               int clear_green, int clear_blue);
void PresentLiveFieldFrame(std::uint32_t* ordering_table);
void EnableLiveDisplay();
void DisableLiveDisplay();
void ShowLiveDisplay();
void HideLiveDisplay();
[[nodiscard]] bool ShowLiveLoadingScreen(const LoadingImage& image);
}  // namespace VS::Render
