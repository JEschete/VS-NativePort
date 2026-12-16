// Hand-maintained (tools/port/owned.csv).
// Live binding for the event scripts' native GIM compositions (GimImages.cpp):
// the data store, VRAM, texture-page table and frame ordering tables.
#include "Render/GimImagesLive.hpp"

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
#include "Render/Display.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"

namespace VS::Render {
namespace {
constexpr std::uint32_t kClutRow = 3;
constexpr int kHalfwordBits = 16;
constexpr std::uint32_t kHalfwordMask = 0xFFFF;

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
    case GimRefusal::kPagesUnavailable:
      return "texture pages not lent";
    case GimRefusal::kNoSet:
      return "no image set";
    case GimRefusal::kNoOrderingEntry:
      return "ordering-table entry outside the frame's table";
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
  void UploadImage(const ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    const std::size_t needed = static_cast<std::size_t>(area.width) *
                               static_cast<std::size_t>(area.height);
    if (pixels.size() < needed) {
      Report(GimRefusal::kInvalidAssets);
      return;
    }
    const auto low = [](std::int16_t value) {
      return static_cast<std::uint32_t>(static_cast<std::uint16_t>(value));
    };
    UploadLiveImageRectangle(
        static_cast<int>(low(area.x) | (low(area.y) << kHalfwordBits)),
        pixels.data(),
        static_cast<int>((low(area.width) & kHalfwordMask) |
                         (low(area.height) << kHalfwordBits)));
  }
  void LoadClutColors(std::span<const std::uint16_t> colors) override {
    LoadLiveClutRow(kClutRow, 0, colors);
  }
  [[nodiscard]] bool ReservePages(std::uint32_t first,
                                  std::uint32_t count) override {
    return ReserveLiveTexturePageRange(first, count, kGimTextureOwner) != 0;
  }
  void RetirePages(std::uint32_t first, std::uint32_t count) override {
    RetireLiveTexturePageRange(first, count, kGimTextureOwner);
  }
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

void QueueLiveGimImage(std::string_view asset_id, int first_page) {
  if (liveImage.has_value()) return;

  const std::string canonical_id = Content::CanonicalSplashImageId(asset_id);
  liveImage.emplace();
  liveImage->set = MakeGimImageSet(first_page);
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
  LiveGimHost host;
  if (ReleaseGimImageSet(liveImage->set, host)) liveImage.reset();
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
  for (std::size_t layer = 0; layer < kGimLayerCount; ++layer) {
    if (!liveImage->set.layers[layer].draw_enabled) {
      continue;
    }
    const GimOrderingEntry entry = GimLayerOrderingEntry(liveImage->set, layer);
    std::uint32_t* chain = LiveFrameOrderingEntry(
        entry.scene ? LiveOrderingBase::kScene : LiveOrderingBase::kOverlay,
        entry.entry);
    if (chain == nullptr) {
      Report(GimRefusal::kNoOrderingEntry);
      continue;
    }
    LivePacketQueue queue(chain);
    DrawGimLayer(queue, liveImage->set, layer, frameBuf);
  }
}

void ForgetLiveGimImages() {
  if (!liveImage.has_value()) return;
  LiveGimHost host;
  RetireGimImageSetPages(liveImage->set, host);
  liveImage.reset();
}

bool LiveGimImagesPresent() { return liveImage.has_value(); }

int LiveGimImageLoading() {
  if (!liveImage.has_value()) {
    Report(GimRefusal::kNoSet);
    return 0;
  }
  return liveImage->set.layers[0].loading ? 1 : 0;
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
