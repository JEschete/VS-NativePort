// Hand-maintained (tools/port/owned.csv).
// Live binding for the display policies (DisplayControl.cpp).
#include "Render/DisplayControlLive.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#include "Core/RandomLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/Display.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "State/GameClockLive.hpp"
#include "State/PlayTime.hpp"
#include "State/Timers.hpp"

namespace VS::Render {
namespace {
constexpr int kSecondPortShift = 16;
constexpr int kLoadingWidth = 320;

class LiveDisplayDevice final : public DisplayDevice {
 public:
  void SetGeometryOffset(std::int32_t x, std::int32_t y) override {
    LiveFrameProjection().SetScreenOffset(x, y);
  }
  void SetProjectionDistance(std::int32_t distance) override {
    LiveFrameProjection().SetDistance(distance);
  }
  void ApplyFieldLayout(const FieldDisplayLayout& layout) override {
    // A continuing event carries its artwork across an unchanged layout.
    // Ordinary room entry reveals the loading strip until the first swap.
    const auto* art = LiveGimImages();
    if (!art || !art->usable || art->phase != GimLoadPhase::kReady ||
        fieldLayout.draw_areas != layout.draw_areas) {
      ResetRoomPictures();
    }
    fieldLayout = layout;
    legacyViewportLeft = layout.viewport.x;
    legacyViewportTop = layout.viewport.y;
    viewportWidth = layout.viewport.width;
    viewportHeight = static_cast<std::uint16_t>(layout.viewport.height);
  }
  void ShowDisplayArea(const ScreenRect& area,
                       const ScreenRect& screen) override {
    fieldLayout = {.screen = screen, .viewport = area};
  }
  void ClearToBlack(const ScreenRect&) override { ClearLiveDisplay(); }
  void WaitTicks(std::int32_t count) override {
    VS::Platform::WaitTicks(count);
  }
  void UploadImage(const ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    // Both logical buffers share the immutable loading picture.
    if (area.x < kLoadingWidth) BindLoadingPicture(area, pixels);
  }
  void SetDisplayEnabled(bool enabled) override {
    if (auto* field = LiveFieldText()) field->SetVisible(enabled);
  }
};

class LiveFieldFrame final : public FieldFrameHost {
 public:
  [[nodiscard]] int FrameBuffer() const override { return frameBuf; }
  void SelectFrameBuffer(int index) override { frameBuf = index; }
  void AdvanceRandom() override { VS::Core::NextLiveRandomBounded(0); }
  void SetGeometryOffset(std::int32_t x, std::int32_t y) override {
    LiveFrameProjection().SetScreenOffset(x, y);
  }
  [[nodiscard]] std::int32_t TickSpeed() const override {
    return VS::State::tickSpeed;
  }
  void UpdatePlayTime(std::int32_t ticks) override {
    VS::State::UpdateLivePlayTimeAndLoading(ticks);
  }
  [[nodiscard]] bool FrameStepPaused() const override {
    return isFrameStepPaused != 0;
  }
  void ToggleFrameStepPause() override { isFrameStepPaused ^= 1; }
  // The original polled both pads inline (146C.c:5998-6008).
  std::uint32_t PollSecondControllerPressed() override {
    auto& buttons = Input::LiveControllerState().buttons;
    const auto first =
        static_cast<std::uint16_t>(VS::Input::ReadLiveControllerPort(0));
    buttons.held = first;
    const auto second = static_cast<std::uint32_t>(
        VS::Input::ReadLiveControllerPort(kSecondPortShift));
    const std::uint32_t state = first | (second << kSecondPortShift);
    buttons.held = state;
    VS::Input::UpdateLiveControllerConnection(0);
    VS::Input::UpdateLiveControllerConnection(kSecondPortShift);
    const auto previous = buttons.previous;
    const std::uint32_t pressed = ~previous & state;
    buttons.pressed = pressed;
    buttons.released = previous & ~state;
    buttons.previous = buttons.held;
    return pressed >> kSecondPortShift;
  }
  void PresentFrameBuffer(int index) override { frameBuf = index; }
  void CommitPalettes() override { CommitLiveClutRows(); }
  void ComposeFrame() override { ComposeFieldText(frameBuf); }
};

}  // namespace

void PrepareLiveGameBuffers(const FieldDisplayLayout& layout) {
  ClearLiveDisplay();
  fieldLayout = layout;
}

void ClearLiveDisplay() {
  if (auto* field = LiveFieldText()) field->Reset();
}

int LiveFrameIndex() noexcept { return frameBuf; }
void SetLiveFrameIndex(int index) noexcept { frameBuf = index; }
void ShowLiveGameBuffer(int index) { SetLiveFrameIndex(index); }

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original call shape.
void ConfigureLiveFieldDisplay(int frame_width, int frame_height,
                               int projection_distance, int clear_red,
                               int clear_green, int clear_blue) {
  LiveDisplayDevice device;
  ConfigureFieldDisplay(
      device,
      FieldDisplaySettings{.frame_width = frame_width,
                           .frame_height = frame_height,
                           .projection_distance = projection_distance,
                           .clear = {static_cast<std::uint8_t>(clear_red),
                                     static_cast<std::uint8_t>(clear_green),
                                     static_cast<std::uint8_t>(clear_blue)}});
}

void PresentLiveFieldFrame() {
  LiveFieldFrame host;
  PresentFieldFrame(host);
}

void EnableLiveDisplay() {
  LiveDisplayDevice device;
  EnableDisplay(device);
}

void DisableLiveDisplay() {
  LiveDisplayDevice device;
  DisableDisplay(device);
}

void ShowLiveDisplay() {
  LiveDisplayDevice device;
  ShowDisplay(device);
}

void HideLiveDisplay() {
  LiveDisplayDevice device;
  HideDisplay(device);
}

bool ShowLiveLoadingScreen(const LoadingImage& image) {
  LiveDisplayDevice device;
  return ShowLoadingScreen(device, image);
}
}  // namespace VS::Render
