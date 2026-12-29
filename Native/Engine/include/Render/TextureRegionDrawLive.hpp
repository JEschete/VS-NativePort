#pragma once

#include <optional>
#include <span>

#include "Core/Math/Records.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/Images.hpp"

namespace VS::Render {
struct UiTexturedQuad;
class RegionImageSource {
 public:
  virtual ~RegionImageSource() = default;
  [[nodiscard]] virtual std::optional<NativeTextureMaterial> Material(
      const TextureRegion& region) const = 0;
};

// Only the synchronous layout callbacks borrow the source. Submitted
// quads retain their individual textures across the screen's teardown.
class ScopedRegionImages {
 public:
  explicit ScopedRegionImages(const RegionImageSource& source) noexcept;
  explicit ScopedRegionImages(const RegionImageSource&&) = delete;
  ~ScopedRegionImages();
  ScopedRegionImages(const ScopedRegionImages&) = delete;
  ScopedRegionImages& operator=(const ScopedRegionImages&) = delete;

 private:
  const RegionImageSource* previous_;
};

inline constexpr int kResultLayer = -7;
[[nodiscard]] bool SubmitRegion(const UiTexturedQuad& quad);
void DrawLiveTextureTintFade(std::span<const TextureRegion> atlas, int x, int y,
                             int region_id,
                             std::span<const VS::Core::Math::CVECTOR> colors);

void DrawLiveTextureFlashFade(std::span<const TextureRegion> atlas, int x,
                              int y, int region_id,
                              std::span<const VS::Core::Math::CVECTOR> colors);

void DrawLiveTextureWipe(std::span<const TextureRegion> atlas, int x, int y,
                         int region_id,
                         std::span<const VS::Core::Math::CVECTOR> colors,
                         int wipe_edge_x);
}  // namespace VS::Render
