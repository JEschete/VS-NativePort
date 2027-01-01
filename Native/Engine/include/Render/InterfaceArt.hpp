#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

#include "Render/DisplayControl.hpp"
#include "Render/DrawPolygon.hpp"

namespace VS::Content {
struct BattleImages;
struct CompactFont;
struct NativeImage;
}  // namespace VS::Content

namespace VS::Render {
enum class OverlayLayer : std::size_t;
enum class InterfaceSheet : std::uint8_t {
  kHud,
  kMenu,
  kVariable,
  kDialogFrame
};

// The primary, secondary and debug font images each own sixteen color rows.
enum class InterfacePalette : std::uint8_t {
  kDigits = 12,
  kStatWord = 13,
  kInformationHeader = 13,
  kCompact = 14,
  kDimmedDigit = 15,
  kStatus = 28,
  kStatusAlternate = 29,
  kAlternateCursor = 30,
  kBadge = 31,
  kFadingStatus = 32,
  kShortcut = 33,
  kMarker = 34,
  kDialogFrame = 34,
  kCompassLetter = 35,
  kTimingCue = 36,
  kCompassNorth = 36,
  kCompassGlow = 40,
  kCompassNorthGlow = 41,
  kCompassNeedle = 42,
  kPointer = 45,
  kRowIcon = 46,
  kStatusMark = 47,
};

struct InterfaceSample {
  InterfaceSheet sheet = InterfaceSheet::kHud;
  InterfacePalette palette = InterfacePalette::kDigits;
  std::uint16_t uv = 0;
  BlendMode blend = BlendMode::kAverage;
};

inline constexpr std::uint8_t kInterfaceNeutral = 128;
inline constexpr std::uint32_t kInterfaceNeutralTint = 0x808080;

struct InterfaceSprite {
  std::int32_t brightness_transparency = kInterfaceNeutral;
  std::int32_t packed_position = 0;
  std::int32_t packed_size = 0;
};

class InterfaceArt {
 public:
  [[nodiscard]] static std::expected<InterfaceArt, std::string> Create(
      const Content::BattleImages& images);
  void ApplyDevicePrompts(Content::NativeImage& glyphs);
  [[nodiscard]] NativeTextureMaterial Material(
      InterfaceSheet sheet, InterfacePalette palette,
      BlendMode blend = BlendMode::kAverage) const;
  [[nodiscard]] DrawPolygon Sprite(InterfaceSample sample,
                                   const InterfaceSprite& geometry) const;
  [[nodiscard]] DrawPolygon Rectangle(
      InterfaceSample sample, ScreenRect area,
      std::uint32_t tint = kInterfaceNeutralTint,
      bool translucent = false) const;

 private:
  static constexpr std::size_t kSheetCount = 4;
  std::array<std::shared_ptr<const TextureInstance>, kSheetCount> sheets_{};
  std::shared_ptr<const TextureInstance> badges_;
};

[[nodiscard]] DrawPolygon SolidRectangle(ScreenRect area, std::uint32_t color);
struct ImageOrigin {
  std::uint16_t u = 0;
  std::uint16_t v = 0;
};
[[nodiscard]] DrawPolygon TextureRectangle(
    NativeTextureMaterial material, ScreenRect area, ImageOrigin source,
    std::uint32_t tint = kInterfaceNeutralTint, bool translucent = false);
void TintRectangle(DrawPolygon& draw, std::uint32_t color);
[[nodiscard]] bool SubmitCompactText(const InterfaceArt& art,
                                     OverlayLayer layer,
                                     const Content::CompactFont& font,
                                     std::string_view text,
                                     std::int32_t position, std::uint32_t color,
                                     float scale = 1.0f);
}  // namespace VS::Render
