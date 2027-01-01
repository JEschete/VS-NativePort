#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>

#include "Render/BlendMode.hpp"
#include "Render/DisplayControl.hpp"

// Typed geometry and material state shared by the field and immediate draws.
namespace VS::Render {

class TextureInstance;

struct NativeTextureMaterial {
  std::shared_ptr<const TextureInstance> texture{};
  std::uint32_t palette_row = 0;
  BlendMode blend = BlendMode::kAverage;

  [[nodiscard]] std::expected<void, std::string> Validate() const;
  friend bool operator==(const NativeTextureMaterial&,
                         const NativeTextureMaterial&) = default;
};

// A texture page in the page space, as the GPU addresses it: the page x in
// 64-pixel units (bits 0-3), y 256 (bit 4), the semi-transparency mode (bits
// 5-6) and the texel depth (bits 7-8). Drawing a textured polygon makes its
// page and mode current, as the GPU's polygon tpage field did. A VRAM handle
// until owned textures replace it (#208).
struct TexturePageId {
  std::uint16_t word = 0;

  friend bool operator==(const TexturePageId&, const TexturePageId&) = default;
};

// A palette's page-space position: x in 16-pixel units (bits 0-5) and the row
// (bits 6-14).
struct PaletteId {
  std::uint16_t word = 0;

  friend bool operator==(const PaletteId&, const PaletteId&) = default;
};

// A run of disjoint shade rows shares one snapshot of the active picture.
enum class Picture : std::uint8_t { kDisplayed, kActive, kShadeRow };
struct PictureSample {
  Picture source;
  std::int16_t origin_x = 0;
  friend bool operator==(const PictureSample&, const PictureSample&) = default;
};

struct DrawMaterial {
  // Colours interpolate across the polygon; otherwise corner 0's colour fills
  // it.
  bool gouraud = false;
  bool textured = false;
  bool semi_transparent = false;
  // Textured texels are drawn without the corner colour modulating them.
  bool raw_texture = false;
  TexturePageId page{};
  PaletteId palette{};
  // Owned sources use image-local UVs and a transparent border, not page-space
  // coordinates, CLUTs or the legacy texture window. Blend is explicit.
  std::optional<NativeTextureMaterial> native_texture = std::nullopt;
  std::optional<BlendMode> solid_blend = std::nullopt;
  std::optional<bool> dither = std::nullopt;
  // Displayed samples share one snapshot. Active samples capture the picture
  // at their own layer, after any preceding draws.
  std::optional<PictureSample> picture = std::nullopt;

  friend bool operator==(const DrawMaterial&, const DrawMaterial&) = default;
};

struct DrawCorner {
  // Screen position before the draw offset; the GPU reads 11 signed bits.
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  // An image-local rectangle may end at the exclusive edge 256.
  std::uint16_t u = 0;
  std::uint16_t v = 0;

  friend bool operator==(const DrawCorner&, const DrawCorner&) = default;
};

inline constexpr std::size_t kDrawTriangleCorners = 3;
inline constexpr std::size_t kDrawQuadCorners = 4;

// A panel may shade the active picture before adding its own colors. Edge
// rows use one snapshot for all scanlines and step the brightness vertically.
struct UnderlayShade {
  std::uint8_t brightness = 0;
  std::int8_t row_step = 0;
  std::optional<ScreenRect> rows = std::nullopt;
  std::uint16_t wrap_x = 0;
  friend bool operator==(const UnderlayShade&, const UnderlayShade&) = default;
};

// A triangle, or a quad drawn as triangles (0, 1, 2) and (1, 2, 3).
struct ProjectionDetail {
  float dx = 0;
  float dy = 0;
  float depth = 0;
  friend bool operator==(const ProjectionDetail&,
                         const ProjectionDetail&) = default;
};

struct DrawPolygon {
  DrawMaterial material{};
  std::uint8_t corner_count = kDrawTriangleCorners;
  std::array<DrawCorner, kDrawQuadCorners> corners{};
  // Optional local scissor. It belongs to this draw, not the next layer.
  std::optional<ScreenRect> clip = std::nullopt;
  std::optional<UnderlayShade> underlay = std::nullopt;
  // Stable projected vertices, independent of visibility and depth sorting.
  // Zero leaves a corner at its authored position on intermediate pictures.
  std::array<std::uint64_t, kDrawQuadCorners> motion{};
  bool fitted_sprite = false;
  std::array<ProjectionDetail, kDrawQuadCorners> projection{};

  [[nodiscard]] constexpr bool HasValidCornerCount() const noexcept {
    return corner_count == kDrawTriangleCorners ||
           corner_count == kDrawQuadCorners;
  }

  friend bool operator==(const DrawPolygon&, const DrawPolygon&) = default;
};

}  // namespace VS::Render
