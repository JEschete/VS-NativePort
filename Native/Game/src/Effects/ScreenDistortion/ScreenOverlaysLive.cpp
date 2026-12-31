// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"

#include <cstdint>

#include "Boot/SessionLive.hpp"
#include "Content/DiscImage.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/OverlayFiles.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Log.hpp"
#include "Effects/ScreenDistortion/RadialWarpLive.hpp"
#include "Effects/ScreenDistortion/ScreenOverlayLifetime.hpp"
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FrameCaptureLive.hpp"

using VS::Content::disc::Locate;

namespace VS::Effects::ScreenDistortion {
namespace {
ScreenOverlayControls ReadControls(const LiveScreenEffectOverlay& overlay) {
  return {.feedback_layer = overlay.feedback_layer,
          .radial_warp = {.scale = static_cast<std::uint16_t>(
                              overlay.radial_warp_scale),
                          .growth = overlay.radial_warp_growth},
          .vignette_enabled = overlay.vignette_enabled};
}

void WriteControls(LiveScreenEffectOverlay& overlay,
                   const ScreenOverlayControls& controls) {
  overlay.feedback_layer = controls.feedback_layer;
  overlay.radial_warp_scale =
      static_cast<std::int16_t>(controls.radial_warp.scale);
  overlay.radial_warp_growth = controls.radial_warp.growth;
  overlay.vignette_enabled = controls.vignette_enabled;
}

// The active controller, or null after reporting `operation` as refused.
LiveScreenEffectOverlay* LiveOverlay(const char* operation) {
  if (screenEffectOverlay == nullptr) {
    VS::Core::LogError("effects",
                       "screen overlay {} refused: no overlay controller",
                       operation);
  }
  return screenEffectOverlay;
}

template <typename Update>
void UpdateLiveControls(const char* operation, Update update) {
  LiveScreenEffectOverlay* overlay = LiveOverlay(operation);
  if (overlay == nullptr) {
    return;
  }
  ScreenOverlayControls controls = ReadControls(*overlay);
  update(controls);
  WriteControls(*overlay, controls);
}
}  // namespace

void SetLiveFeedbackLayer(int ordering_layer) {
  UpdateLiveControls("feedback layer", [&](ScreenOverlayControls& controls) {
    SetFeedbackLayer(controls, ordering_layer);
  });
}

void DrawLiveFeedbackTiles() {
  const LiveScreenEffectOverlay* overlay = LiveOverlay("feedback tiles");
  if (overlay == nullptr) {
    return;
  }
  const auto depth = FeedbackOrderingSlot(overlay->feedback_layer);
  if (!Render::SubmitFieldCapture(depth, DrawFeedbackTiles())) {
    Core::LogWarn("effects", "feedback capture refused at depth {}", depth);
  }
}

void SetLiveRadialWarp(RadialWarpSettings settings) {
  UpdateLiveControls("radial warp", [&](ScreenOverlayControls& controls) {
    SetRadialWarp(controls, settings);
  });
}

void SetLiveRadialWarpWords(int scale_word, int growth_word) {
  SetLiveRadialWarp(RadialWarpFromWords(scale_word, growth_word));
}

void SetLiveVignetteEnabled(int enabled) {
  UpdateLiveControls("vignette", [&](ScreenOverlayControls& controls) {
    SetVignetteEnabled(controls, enabled);
  });
}

void DrawLiveVignette() {
  if (!Render::SubmitFieldOverlay(Render::OverlayLayer::kVignette,
                                  DrawVignette(),
                                  Render::OverlaySpace::kScene)) {
    Core::LogWarn("effects", "vignette refused by the field scene");
  }
}

namespace {
class LiveScreenOverlayLoader final : public ScreenOverlayLoader {
 public:
  bool AcquireWorkspace(int owner_tag) override {
    if (Content::AcquireLiveOverlayWorkspace(owner_tag) == 0) return false;
    owns_workspace_ = true;
    return true;
  }
  void ReleaseWorkspace(int owner_tag) override {
    image_.Reset();
    // Menus use the same tag; a detached controller must not drop their claim.
    if (owns_workspace_) {
      static_cast<void>(Content::ReleaseLiveOverlayWorkspace(owner_tag));
      owns_workspace_ = false;
    }
  }
  VS::Content::DiscQueueSlot* AllocateOverlayRead() override {
    const auto file = Locate("GIM/SCREFF2.PRG");
    return image_.Allocate({.sector = file.lba, .bytes = file.size});
  }
  bool EnqueueOverlayRead(VS::Content::DiscQueueSlot* read) override {
    return image_.Enqueue(read);
  }
  VS::Content::DiscQueueSlot* CompleteRefusedOverlayRead() override {
    return image_.CompleteRefused();
  }
  Content::OverlayLoadResult OverlayReadStatus(
      const VS::Content::DiscQueueSlot* read) override {
    return Content::OverlayReadStatus(image_.Status(read));
  }
  bool ReleaseOverlayRead(VS::Content::DiscQueueSlot* read) override {
    return image_.ReleaseRead(read);
  }
  void ReportLoadFailure() override {
    Core::LogError("effects", "SCREFF2.PRG load failed; overlay disabled");
  }
  void WaitForOverlayReady() override { Boot::WaitForOverlayReadyLive(); }

 private:
  Content::DiscImage image_;
  bool owns_workspace_ = false;
};

LiveScreenOverlayLoader& ScreenLoader() {
  static LiveScreenOverlayLoader loader;
  return loader;
}

class LiveScreenOverlayPainter final : public ScreenOverlayPainter {
 public:
  // The live draws read the same words from the attached controller.
  void WarpPolygons(RadialWarpSettings /*settings*/) override {
    WarpLivePolygonVertices();
  }
  void DrawFeedbackTiles(std::uint16_t /*feedback_layer*/) override {
    DrawLiveFeedbackTiles();
  }
  void DrawVignette() override { DrawLiveVignette(); }
};

// The attached controller, or the defaults the next attach points at.
LiveScreenEffectOverlay& LiveLifetimeRecord() {
  return screenEffectOverlay != nullptr ? *screenEffectOverlay
                                        : screenEffectDefaults;
}

ScreenOverlayLifetime ReadLiveLifetime() {
  const LiveScreenEffectOverlay& record = LiveLifetimeRecord();
  return {.attached = screenEffectOverlay != nullptr,
          .loading = record.loading,
          .controls = ReadControls(record),
          .read = record.slot};
}

// Attaching points D_800EB9B4 at the defaults; a detached lifetime is
// written to the defaults, as the original's reset cleared them.
void WriteLiveLifetime(const ScreenOverlayLifetime& lifetime) {
  if (!lifetime.attached) {
    if (screenEffectOverlay != nullptr &&
        screenEffectOverlay != &screenEffectDefaults) {
      *screenEffectOverlay = {};
      WriteControls(*screenEffectOverlay, lifetime.controls);
    }
    screenEffectOverlay = nullptr;
  } else if (screenEffectOverlay == nullptr) {
    screenEffectOverlay = &screenEffectDefaults;
  }
  LiveScreenEffectOverlay& record = LiveLifetimeRecord();
  record.loading = lifetime.loading;
  WriteControls(record, lifetime.controls);
  record.slot = lifetime.read;
}

template <typename Update>
void UpdateLiveLifetime(Update update) {
  ScreenOverlayLifetime lifetime = ReadLiveLifetime();
  update(lifetime);
  WriteLiveLifetime(lifetime);
}
}  // namespace

void ResetLiveScreenOverlay() {
  ScreenLoader().ReleaseWorkspace(kScreenOverlayWorkspaceOwner);
  UpdateLiveLifetime(
      [](ScreenOverlayLifetime& lifetime) { ResetScreenOverlay(lifetime); });
}

void LoadLiveScreenOverlay(int begin_load) {
  if (LiveOverlay("load") == nullptr) {
    return;
  }
  UpdateLiveLifetime([&](ScreenOverlayLifetime& lifetime) {
    LoadScreenOverlay(lifetime, begin_load, ScreenLoader());
  });
}

void DrawLiveScreenOverlay() {
  UpdateLiveLifetime([](ScreenOverlayLifetime& lifetime) {
    LiveScreenOverlayPainter painter;
    DrawScreenOverlay(lifetime, ScreenLoader(), painter);
  });
}

void AcquireLiveScreenOverlay() {
  UpdateLiveLifetime([](ScreenOverlayLifetime& lifetime) {
    AcquireScreenOverlay(lifetime, ScreenLoader());
  });
}

void ReleaseLiveScreenOverlay() {
  UpdateLiveLifetime([](ScreenOverlayLifetime& lifetime) {
    ReleaseScreenOverlay(lifetime, ScreenLoader());
  });
}
}  // namespace VS::Effects::ScreenDistortion
