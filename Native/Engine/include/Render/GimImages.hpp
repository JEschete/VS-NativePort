#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Content/GimComposition.hpp"
#include "Render/DrawPolygon.hpp"

namespace VS::Render {
inline constexpr std::size_t kGimLayerCount = 3;
inline constexpr int kGimScreenWidth = 320;
inline constexpr int kGimScreenHeight = 240;
inline constexpr int kGimTileWidth = 64;
inline constexpr int kGimTileHeight = 15;
inline constexpr int kGimUnitScale = 0x1000;
inline constexpr int kGimSceneOrderFlag = 0x4000;
inline constexpr int kGimScaleMask = 0x3FFF;
inline constexpr std::uint8_t kGimFullBrightness = 128;

enum class GimDrawRoutine : std::uint8_t {
  kTiles,
  kFramebufferFade,
  kScanlineWipe,
  kCrossfade
};
inline constexpr int kGimDrawRoutineCount = 4;
enum class GimLoadPhase : std::uint8_t { kReading = 1, kBound, kReady };
enum class GimRefusal : std::uint8_t {
  kInvalidAssets,
  kLayerOutOfRange,
  kRoutineOutOfRange,
  kNoSet,
  kNoCapacity
};

struct GimPlacement {
  std::int16_t offset_x = 0;
  std::int16_t offset_y = 0;
  std::int16_t scale_and_order = kGimUnitScale;
  std::uint8_t brightness = kGimFullBrightness;
  friend bool operator==(const GimPlacement&, const GimPlacement&) = default;
};
struct GimLayerSetup {
  GimDrawRoutine routine = GimDrawRoutine::kTiles;
  GimPlacement placement;
};
struct GimLayer {
  bool draw_enabled = false;
  GimDrawRoutine routine = GimDrawRoutine::kTiles;
  GimPlacement placement;
  std::array<std::uint16_t, kGimScreenHeight> wipe_widths{};
  std::uint8_t columns = 0;
  std::uint8_t rows = 0;
  std::uint16_t backdrop_color = 0;
  std::vector<Content::GimTileCell> cells;
  NativeTextureMaterial material;
};
struct GimImageSet {
  std::array<GimLayer, kGimLayerCount> layers{};
  GimLoadPhase phase = GimLoadPhase::kReading;
  bool usable = false;
};
class GimHost {
 public:
  virtual ~GimHost() = default;
  [[nodiscard]] virtual std::uint32_t RandomBits(int bit_count) = 0;
  virtual void Refuse(GimRefusal refusal) = 0;
};
[[nodiscard]] GimImageSet MakeGimImageSet();
void ActivateGimLayer(GimImageSet& set, std::size_t layer, GimHost& host);
bool ConfigureGimLayer(GimImageSet& set, std::size_t layer,
                       const GimLayerSetup& setup, GimHost& host);
// Failed loads still advance through both script wait steps.
[[nodiscard]] bool UpdateGimImageSet(
    GimImageSet& set, const Content::GimCompositionAssets* assets,
    GimHost& host);
[[nodiscard]] bool ReleaseGimImageSet(GimImageSet& set);

struct GimOrder {
  bool scene;
  int depth;
};
[[nodiscard]] GimOrder GimLayerOrder(const GimImageSet& set, std::size_t layer);

using GimDraws = std::vector<DrawPolygon>;
void DrawGimTiles(GimDraws& draws, const GimLayer& layer);
void DrawGimFramebufferFade(GimDraws& draws, const GimLayer& layer);
void DrawGimScanlineWipe(GimDraws& draws, const GimLayer& layer);
void DrawGimCrossfade(GimDraws& draws, const GimLayer& layer);
[[nodiscard]] ScreenRect SetGimWorkspaceDrawArea(const GimLayer& layer);
[[nodiscard]] ScreenRect SetGimFramebufferDrawArea();
[[nodiscard]] bool DrawGimLayer(GimDraws& draws, const GimImageSet& set,
                                std::size_t layer);
}  // namespace VS::Render
