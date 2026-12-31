#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>

#include "Render/DrawPolygon.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
inline constexpr std::size_t kFieldLineEndpoints = 2;

[[nodiscard]] constexpr int ScreenCoordinate(std::int16_t value) noexcept {
  constexpr unsigned kShift = 32 - 11;
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(value)
                                   << kShift) >>
         kShift;
}

[[nodiscard]] constexpr bool IsFieldLine(const DrawPolygon& draw) noexcept {
  return draw.corner_count == kFieldLineEndpoints && !draw.material.textured &&
         draw.material.solid_blend.has_value();
}

struct TextureCopy {
  std::shared_ptr<TextureInstance> target;
  TexturePatch patch;
  // Exactly one of patch.source and source_instance supplies pixels. A live
  // instance is read at execution, after earlier copies, including self-copy.
  std::shared_ptr<const TextureInstance> source_instance{};
};

[[nodiscard]] bool SubmitFieldTextureCopy(const TextureCopy& copy);

// Geometry is mutable until the frame is presented: tint and projection
// passes operate on the draws emitted by one producer, not on source data.
[[nodiscard]] bool FieldDrawsReady();
void AbandonFieldFrame();
[[nodiscard]] bool FieldTraceEnabled();
[[nodiscard]] std::uint64_t FieldTraceId(std::size_t index);

[[nodiscard]] constexpr bool FieldDither(const DrawMaterial& material,
                                         bool inherited) {
  return material.dither.value_or(material.solid_blend.has_value() ||
                                  inherited) &&
         (material.gouraud || (material.textured && !material.raw_texture));
}
[[nodiscard]] std::size_t FieldDrawCount();
[[nodiscard]] std::size_t RemainingFieldDraws();
// Depth is relative to the scene origin. Foreground layers are negative.
[[nodiscard]] bool SubmitFieldDraw(const DrawPolygon& polygon,
                                   std::int64_t depth);
[[nodiscard]] bool SubmitFieldSprites(std::span<const DrawPolygon> sprites,
                                      std::int32_t depth);
enum class OverlayLayer : std::size_t {
  kTransition = 1,
  kVignette = 2,
  kShortcut = 2,
  kTargetLink = 2,
  kMapMarker = 2,
  kStatusLimb = 2,
  kMenuFront = 2,
  kMenuArrow = 3,
  kMenuRow = 4,
  kFloatingLabel = 13,
  kHudNumber = 14,
  kHudGauge = 15,
  kHudCounter = 16,
  kHudStatus = 17,
  kEquipmentLabel = 20,
};
[[nodiscard]] std::optional<OverlayLayer> SceneOverlayLayer(std::int32_t depth);
enum class OverlaySpace : std::uint8_t { kScene, kInterface };
[[nodiscard]] bool SubmitFieldOverlay(
    OverlayLayer layer, std::span<const DrawPolygon> polygons,
    OverlaySpace space = OverlaySpace::kInterface);
[[nodiscard]] bool SubmitSceneOverlay(
    std::int32_t depth, std::span<const DrawPolygon> polygons,
    OverlaySpace space = OverlaySpace::kInterface);
[[nodiscard]] bool ModifyFieldDraws(
    std::size_t first, std::size_t end,
    const std::function<void(DrawPolygon&)>& modify);
}  // namespace VS::Render
