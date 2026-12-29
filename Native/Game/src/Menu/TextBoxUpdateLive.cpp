#include "Menu/TextBoxUpdateLive.hpp"

#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Battle/Hud.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxFramesLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/TextBoxUpdate.hpp"
#include "Render/FieldDraws.hpp"
#include "State/Timers.hpp"

namespace VS::Menu {
namespace {
constexpr int kTextOrderingSlot = -6;
constexpr int kTimerVisible = 1;
std::uint64_t refusedUpdates = 0;

void RefuseUpdate() {
  ++refusedUpdates;
  if (std::has_single_bit(refusedUpdates)) {
    VS::Core::Warnf(
        "menu",
        "Text-box update refused an unbound frame or ordering buffer "
        "(count=%" PRIu64 ")",
        refusedUpdates);
  }
}

class LiveUpdateHost final : public TextBoxUpdateHost {
 public:
  explicit LiveUpdateHost(TextBoxOrdering& ordering) : ordering_(ordering) {}

  TextBox ReadBox(std::size_t index) const override {
    return ReadLiveTextBox(index);
  }
  void WriteBox(std::size_t index, const TextBox& box) override {
    WriteLiveTextBox(index, box);
  }
  std::int32_t TickSpeed() const override { return VS::State::tickSpeed; }
  void BlendText(std::size_t index, std::int32_t scale) override {
    auto& box = std::span(textBoxes)[index];
    // Map and Score release their native page before the closing ticks finish.
    if (box.state < 0 && !box.text && !box.dialog.line) return;
    BlendLiveTextBoxIntoFramebuffer(&box, scale);
  }
  void DrawInformationBackdrop(std::size_t index) override {
    DrawLiveInformationBoxBackdrop(static_cast<std::int32_t>(index));
  }
  void DrawFrame(std::size_t index) override {
    DrawLiveTextBoxFrame(static_cast<std::int32_t>(index));
  }
  void DrawProgressiveText(std::size_t index) override {
    DrawLiveProgressiveTextBoxText(&std::span(textBoxes)[index]);
  }
  void DrawScaledText(std::size_t index, std::int32_t scale) override {
    DrawLiveScaledTextBoxText(&std::span(textBoxes)[index], scale);
  }
  void SubmitOrdering() override {
    if (!ordering_.Submit(kTextOrderingSlot)) RefuseUpdate();
  }
  std::uint8_t OrderingBufferIndex() const override {
    return ordering_.Buffer();
  }
  void BeginOrderingBuffer(std::uint8_t index) override {
    ordering_.Begin(index);
  }
  bool TimerVisible() const override {
    return VS::Battle::lowerScreenUiState == kTimerVisible;
  }
  void DrawTimer() override {
    Battle::DrawLivePuzzleTimer(&VS::State::sceneTimer);
  }
  void DrawOverlay() override {
    Effects::ScreenDistortion::DrawLiveScreenOverlay();
  }
  void AdvanceRandomBits() override { Core::NextLiveInterfaceRandomBits(0); }

 private:
  TextBoxOrdering& ordering_;
};
}  // namespace

// decomp: F01392 func_800CB83C (src/BATTLE/BATTLE.PRG/5BF94.c:3502).
void UpdateLiveTextBoxes() {
  auto& ordering = SessionTextBoxOrdering();
  if (!Render::SceneOverlayLayer(kTextOrderingSlot) || !ordering.Bound()) {
    RefuseUpdate();
    return;
  }
  LiveUpdateHost host(ordering);
  if (UpdateTextBoxes(host) != TextBoxUpdateStatus::kComplete) {
    RefuseUpdate();
  }
}
}  // namespace VS::Menu
