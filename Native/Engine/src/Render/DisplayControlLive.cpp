// Hand-maintained (tools/port/owned.csv).
// Live binding for the display policies (DisplayControl.cpp).
#include "Render/DisplayControlLive.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#include "Core/RandomLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/Display.hpp"
#include "Render/FieldTextLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/GameClockLive.hpp"
#include "State/PlayTime.hpp"
#include "State/Timers.hpp"

using VS::Legacy::ClearImage2;
using VS::Legacy::DISPENV;
using VS::Legacy::DRAWENV;
using VS::Legacy::DrawOTag;
using VS::Legacy::LoadImage;
using VS::Legacy::PutDispEnv;
using VS::Legacy::PutDrawEnv;
using VS::Legacy::RECT;
using VS::Legacy::SetDefDispEnv;
using VS::Legacy::SetDefDrawEnv;
using VS::Legacy::SetDispMask;
using VS::Legacy::setRECT;
using VS::Legacy::setRGB0;

namespace VS::Render {
namespace {
constexpr int kSecondPortShift = 16;

RECT ToRect(const ScreenRect& area) {
  RECT rect{};
  setRECT(&rect, area.x, area.y, area.width, area.height);
  return rect;
}

std::size_t CurrentBuffer() { return static_cast<std::size_t>(frameBuf & 1); }

void PresentEnvironments(std::size_t index) {
  PutDispEnv(&legacyDisplayEnvironments[index]);
  PutDrawEnv(&legacyDrawEnvironments[index]);
}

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
    for (std::size_t i = 0; i < kFrameBufferCount; ++i) {
      const auto& clip = legacyDrawEnvironments[i].clip;
      if (!art || !art->usable || art->phase != GimLoadPhase::kReady ||
          layout.draw_areas[i] != ScreenRect{clip.x, clip.y, clip.w, clip.h}) {
        if (auto* text = LiveFieldText()) text->Reset();
        break;
      }
    }
    for (std::size_t index = 0; index < kFrameBufferCount; ++index) {
      const ScreenRect& draw = layout.draw_areas[index];
      DRAWENV& draw_env = legacyDrawEnvironments[index];
      SetDefDrawEnv(&draw_env, draw.x, draw.y, draw.width, draw.height);
      draw_env.dtd = 1;
      draw_env.dfe = 0;
      draw_env.isbg = 0;
      setRGB0(&draw_env, layout.clear.red, layout.clear.green,
              layout.clear.blue);
      const ScreenRect& shown = layout.display_areas[index];
      DISPENV& display_env = legacyDisplayEnvironments[index];
      SetDefDispEnv(&display_env, shown.x, shown.y, shown.width, shown.height);
      display_env.screen = ToRect(layout.screen);
    }
    legacyViewportLeft = layout.viewport.x;
    legacyViewportTop = layout.viewport.y;
    viewportWidth = layout.viewport.width;
    viewportHeight = static_cast<std::uint16_t>(layout.viewport.height);
    PresentEnvironments(CurrentBuffer());
  }
  void ShowDisplayArea(const ScreenRect& area,
                       const ScreenRect& screen) override {
    if (auto* text = LiveFieldText()) text->Reset();
    DISPENV& display_env = legacyDisplayEnvironments[0];
    SetDefDispEnv(&display_env, area.x, area.y, area.width, area.height);
    display_env.screen = ToRect(screen);
    PutDispEnv(&display_env);
  }
  void ClearToBlack(const ScreenRect& area) override {
    RECT rect = ToRect(area);
    ClearImage2(&rect, 0, 0, 0);
  }
  void WaitTicks(std::int32_t count) override {
    VS::Platform::WaitTicks(count);
  }
  void UploadImage(const ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    RECT rect = ToRect(area);
    // LoadImage only reads the pixels; the policy sized the span to the area.
    LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                         const_cast<std::uint16_t*>(pixels.data())));
  }
  void SetDisplayEnabled(bool enabled) override {
    SetDispMask(enabled ? 1 : 0);
  }
};

class LiveFieldFrame final : public FieldFrameHost {
 public:
  explicit LiveFieldFrame(std::uint32_t* ordering_table)
      : ordering_table_(ordering_table) {}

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
  void PresentFrameBuffer(int index) override {
    PresentEnvironments(static_cast<std::size_t>(index & 1));
  }
  void CommitPalettes() override { CommitLiveClutRows(); }
  void DrawOrderingTable() override {
    const auto& area = legacyDrawEnvironments[frameBuf & 1].clip;
    ComposeFieldText(
        frameBuf, {area.x, area.y, area.w, area.h},
        [](std::uint32_t* table) { DrawOTag(table); }, ordering_table_);
  }

 private:
  std::uint32_t* ordering_table_;
};

}  // namespace

void PrepareLiveGameBuffers(const FieldDisplayLayout& layout) {
  if (auto* text = LiveFieldText()) text->Reset();
  for (std::size_t i = 0; i < kFrameBufferCount; ++i) {
    const auto& area = layout.draw_areas.at(i);
    auto& draw = legacyDrawEnvironments[i];
    SetDefDrawEnv(&draw, area.x, area.y, area.width, area.height);
    draw.dtd = 0;
    draw.isbg = 1;
    setRGB0(&draw, layout.clear.red, layout.clear.green, layout.clear.blue);
    const auto& shown = layout.display_areas.at(i);
    auto& display = legacyDisplayEnvironments[i];
    SetDefDispEnv(&display, shown.x, shown.y, shown.width, shown.height);
    display.screen = ToRect(layout.screen);
  }
  LiveDisplayDevice device;
  device.ClearToBlack({0, 0, 1024, 512});
}

int LiveFrameIndex() noexcept { return frameBuf; }
void SetLiveFrameIndex(int index) noexcept { frameBuf = index; }
void ShowLiveGameBuffer(int index) {
  PresentEnvironments(static_cast<std::size_t>(index & 1));
}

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

void FieldText::Row(const TextLayout& text, int x, int y, RowFade fade) {
  constexpr int kRowDepth = 2;
  const auto* head =
      LiveFrameOrderingEntry(LiveOrderingBase::kOverlay, kRowDepth);
  QueueRowGlyphs(head ? Legacy::GpuPointer(*head) : nullptr, text, x, y, fade);
}

void PresentLiveFieldFrame(std::uint32_t* ordering_table) {
  LiveFieldFrame host(ordering_table);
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
