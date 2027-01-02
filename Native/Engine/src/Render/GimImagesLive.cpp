// Hand-maintained (tools/port/owned.csv).
// Live binding for the event scripts' native GIM compositions (GimImages.cpp):
// the data store, VRAM, texture-page table and frame ordering tables.
#include "Render/GimImagesLive.hpp"

#include <algorithm>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/GimComposition.hpp"
#include "Content/SplashImages.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"
#include "Render/FieldDraws.hpp"

namespace VS::Render {
namespace {

struct LiveGimImage {
  GimImageSet set;
  std::optional<Content::GimCompositionAssets> assets;
};

std::optional<LiveGimImage> liveImage;
std::uint64_t refusedRequests = 0;

const char* RefusalName(GimRefusal refusal) {
  switch (refusal) {
    case GimRefusal::kInvalidAssets:
      return "missing or invalid native composition";
    case GimRefusal::kLayerOutOfRange:
      return "layer past the third";
    case GimRefusal::kRoutineOutOfRange:
      return "unknown draw routine";
    case GimRefusal::kNoSet:
      return "no image set";
    case GimRefusal::kNoCapacity:
      return "missing field layer or insufficient space";
  }
  return "unknown";
}

void Report(GimRefusal refusal) {
  if (std::has_single_bit(++refusedRequests)) {
    VS::Core::Errorf("render",
                     "GIM image request refused: %s (%" PRIu64 " refused)",
                     RefusalName(refusal), refusedRequests);
  }
}

void ReportAssetError(std::string_view asset_id, std::string_view error) {
  VS::Core::Errorf("render", "GIM asset %.*s refused: %.*s",
                   static_cast<int>(asset_id.size()), asset_id.data(),
                   static_cast<int>(error.size()), error.data());
}

class LiveGimHost final : public GimHost {
 public:
  [[nodiscard]] std::uint32_t RandomBits(int bit_count) override {
    return Core::NextLiveInterfaceRandomBits(bit_count);
  }
  void Refuse(GimRefusal refusal) override { Report(refusal); }
};

[[nodiscard]] std::optional<std::size_t> LayerIndex(int layer) {
  if (layer < 0 || static_cast<std::size_t>(layer) >= kGimLayerCount) {
    Report(GimRefusal::kLayerOutOfRange);
    return std::nullopt;
  }
  return static_cast<std::size_t>(layer);
}

[[nodiscard]] GimPlacement Placement(int offset_x, int offset_y,
                                     int scale_and_order, int brightness) {
  return {.offset_x = static_cast<std::int16_t>(offset_x),
          .offset_y = static_cast<std::int16_t>(offset_y),
          .scale_and_order = static_cast<std::int16_t>(scale_and_order),
          .brightness = static_cast<std::uint8_t>(brightness)};
}
}  // namespace

void QueueLiveGimImage(std::string_view asset_id) {
  if (liveImage.has_value()) return;

  const std::string canonical_id = Content::CanonicalSplashImageId(asset_id);
  liveImage.emplace();
  liveImage->set = MakeGimImageSet();
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    ReportAssetError(asset_id, "no extracted native data store is open");
    return;
  }
  if (auto current = store->RequireConversion(
          canonical_id, Content::kGimCompositionConverter);
      !current) {
    ReportAssetError(asset_id, current.error());
    return;
  }
  auto assets = Content::LoadGimCompositionAssets(
      store->Root(), *store->Conversions(), canonical_id);
  if (!assets) {
    ReportAssetError(asset_id, assets.error());
    return;
  }
  liveImage->assets.emplace(std::move(*assets));
}

void ReleaseLiveGimImages() {
  if (!liveImage.has_value()) return;
  if (ReleaseGimImageSet(liveImage->set)) liveImage.reset();
}

void UpdateLiveGimImages() {
  if (!liveImage.has_value()) return;
  LiveGimHost host;
  if (!UpdateGimImageSet(
          liveImage->set,
          liveImage->assets.has_value() ? &*liveImage->assets : nullptr,
          host)) {
    if (liveImage->set.phase == GimLoadPhase::kReady) {
      liveImage->assets.reset();
    }
    return;
  }
  if (!liveImage->set.usable) return;
  GimDraws draws;
  for (std::size_t layer = 0; layer < kGimLayerCount; ++layer) {
    if (!liveImage->set.layers[layer].draw_enabled) {
      continue;
    }
    draws.clear();
    if (!DrawGimLayer(draws, liveImage->set, layer) || draws.empty()) continue;
    const auto order = GimLayerOrder(liveImage->set, layer);
    const bool submitted =
        order.scene
            ? SubmitSceneOverlay(order.depth, draws, OverlaySpace::kScene)
            : SubmitFieldOverlay(static_cast<OverlayLayer>(order.depth), draws,
                                 OverlaySpace::kScene);
    if (!submitted) Report(GimRefusal::kNoCapacity);
  }
}

void ForgetLiveGimImages() { liveImage.reset(); }

bool LiveGimImagesPresent() { return liveImage.has_value(); }

bool LiveGimLayerActive() {
  if (!liveImage || !liveImage->set.usable) return false;
  // A script can preload the next still long before configuring its layers.
  // Once activated, keep the framing through the layer's brightness tween.
  return std::ranges::any_of(liveImage->set.layers, [](const GimLayer& layer) {
    return layer.draw_enabled && !layer.cells.empty();
  });
}

int LiveGimImageLoading() {
  if (!liveImage.has_value()) {
    Report(GimRefusal::kNoSet);
    return 0;
  }
  return liveImage->set.phase == GimLoadPhase::kReady ? 0 : 1;
}

void ConfigureLiveGimLayer(int layer, int routine, int offset_x, int offset_y,
                           int scale_and_order, int brightness) {
  if (!liveImage.has_value()) return;
  const std::optional<std::size_t> index = LayerIndex(layer);
  if (!index.has_value()) {
    return;
  }
  if (routine < 0 || routine >= kGimDrawRoutineCount) {
    Report(GimRefusal::kRoutineOutOfRange);
    return;
  }
  LiveGimHost host;
  ConfigureGimLayer(
      liveImage->set, *index,
      {.routine = static_cast<GimDrawRoutine>(routine),
       .placement = Placement(offset_x, offset_y, scale_and_order, brightness)},
      host);
}

std::optional<GimPlacement> LiveGimLayerPlacement(int layer) {
  if (!liveImage.has_value()) return std::nullopt;
  const std::optional<std::size_t> index = LayerIndex(layer);
  if (!index.has_value()) {
    return std::nullopt;
  }
  return liveImage->set.layers[*index].placement;
}

void PlaceLiveGimLayer(int layer, int offset_x, int offset_y,
                       int scale_and_order, int brightness) {
  if (!liveImage.has_value()) return;
  const std::optional<std::size_t> index = LayerIndex(layer);
  if (index.has_value()) {
    liveImage->set.layers[*index].placement =
        Placement(offset_x, offset_y, scale_and_order, brightness);
  }
}

const GimImageSet* LiveGimImages() {
  return liveImage.has_value() ? &liveImage->set : nullptr;
}

std::uint64_t RefusedLiveGimRequestCount() { return refusedRequests; }
}  // namespace VS::Render
