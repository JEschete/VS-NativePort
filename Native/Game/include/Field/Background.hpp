#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Content/BackgroundAssets.hpp"
#include "Content/NativeImage.hpp"
#include "Content/RoomGameplay.hpp"
#include "Field/Camera.hpp"
#include "Field/WeatherArea.hpp"

// The room background (BATTLE.PRG 146C.c:17431-17723 and 2842C.c:472-537):
// the sky dome shaded with the room's five gradient colours, the solid
// backdrop rooms with one colour draw instead, and the tiled picture
// backgrounds some rooms scroll with the camera. BackgroundHost supplies the
// room, camera, decoded images and native drawing services.
namespace VS::Field {
struct RoomWeatherState;  // Field/Environment.hpp

struct OwnedBackgroundLayout;

// The room's sky gradient, zenith to horizon, as 0x00BBGGRR words.
inline constexpr std::size_t kGradientColorCount = 5;
using GradientColors = std::array<std::int32_t, kGradientColorCount>;

// D_80068C1C: the sky dome's 34 vertices and the colour word of each.
inline constexpr std::size_t kSkyDomeVertexCount = 34;
using SkyDomeColors = std::array<std::uint32_t, kSkyDomeVertexCount>;

// Q12 1.0: the parallax scale that moves the picture with the camera.
inline constexpr std::int16_t kUnitParallax = 0x1000;

// The background globals (146C.c:17431-17723).
struct RoomBackgroundState {
  GradientColors gradient_colors{};   // D_800F1D78
  std::int16_t offset_x = 0;          // D_800F1DB4
  std::int16_t offset_y = 0;          // D_800F1DB6
  std::int16_t parallax_x = 0;        // D_800F1DB8, Q12
  std::int16_t parallax_y = 0;        // D_800F1DBA, Q12
  std::uint8_t solid = 0;             // D_800F1DC6
  std::uint8_t tiled_enabled = 0;     // D_800F1DC9
  std::uint8_t texture_uploaded = 0;  // native load step, not a legacy global
  std::shared_ptr<const OwnedBackgroundLayout> layout{};

  friend bool operator==(const RoomBackgroundState&,
                         const RoomBackgroundState&) = default;
};

// The background and weather fields of the room's environment
// (Content::RoomEnvironment), as the rules read them: the gradient as
// 0x00BBGGRR words and the weather area as the room last stored it.
struct RoomEnvironment {
  GradientColors background_colors{};
  CameraVector background_rotation;
  std::int16_t wind_direction = 0;
  std::int16_t wind_direction_limit = 0;
  std::int16_t wind_direction_interval = 0;
  std::int16_t weather_intensity = 0;
  std::int16_t weather_intensity_limit = 0;
  std::int16_t weather_intensity_interval = 0;
  std::int16_t wind_strength = 0;
  std::int16_t wind_strength_limit = 0;
  std::int16_t wind_strength_interval = 0;
  WeatherArea weather_area;

  friend bool operator==(const RoomEnvironment&,
                         const RoomEnvironment&) = default;
};

// The collision map's size in tiles.
struct CollisionMapExtent {
  std::int16_t width = 0;
  std::int16_t height = 0;
};

// D_800F1BB0: the room's colour tint, -128..127 per channel.
struct RoomTint {
  std::int8_t red = 0;
  std::int8_t green = 0;
  std::int8_t blue = 0;
  std::int16_t is_active = 0;
};

struct ScreenPoint {
  std::int16_t x = 0;
  std::int16_t y = 0;

  friend bool operator==(const ScreenPoint&, const ScreenPoint&) = default;
};

struct TexelPoint {
  std::uint8_t u = 0;
  std::uint8_t v = 0;

  friend bool operator==(const TexelPoint&, const TexelPoint&) = default;
};

struct PrimitiveColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;

  friend bool operator==(const PrimitiveColor&,
                         const PrimitiveColor&) = default;
};

// The corners of a POLY_FT4, a POLY_GT4 and a picture cell.
inline constexpr std::size_t kQuadCorners = 4;

// The POLY_FT4 and POLY_GT4 fields the background writes, corners in
// top-left, top-right, bottom-left, bottom-right order. A flat quad uses
// colors[0].
struct TexturedQuad {
  std::array<ScreenPoint, kQuadCorners> corners{};
  std::array<TexelPoint, kQuadCorners> texels{};
  std::array<PrimitiveColor, kQuadCorners> colors{};

  friend bool operator==(const TexturedQuad&, const TexturedQuad&) = default;
};

// A TILE: an untextured rectangle.
struct FillRect {
  PrimitiveColor color;
  ScreenPoint position;
  std::int16_t width = 0;
  std::int16_t height = 0;

  friend bool operator==(const FillRect&, const FillRect&) = default;
};

// Image-local texel origin and signed extents.
struct TextureRect {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t width = 0;
  std::int16_t height = 0;

  friend bool operator==(const TextureRect&, const TextureRect&) = default;
};

struct BackgroundTile {
  TextureRect texture;
  std::array<PrimitiveColor, kQuadCorners> corners{};
};

// vs_battle_backgroundLayout (2842C.h:16): the picture's size in cells and
// the cells the host could read, row by row.
struct BackgroundLayout {
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::span<const BackgroundTile> tiles;
  std::int32_t cell_size_units = Content::kBackgroundDefaultCellUnits;
};

struct OwnedBackgroundLayout {
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::vector<BackgroundTile> tiles;
  std::string image_id{};
  Content::NativeImage image{};
  std::int32_t cell_size_units = Content::kBackgroundDefaultCellUnits;
};

class BackgroundHost {
 public:
  BackgroundHost() = default;
  BackgroundHost(const BackgroundHost&) = delete;
  BackgroundHost& operator=(const BackgroundHost&) = delete;
  BackgroundHost(BackgroundHost&&) = delete;
  BackgroundHost& operator=(BackgroundHost&&) = delete;
  virtual ~BackgroundHost() = default;

  // The room's environment, absent outside a room or without one.
  [[nodiscard]] virtual std::optional<RoomEnvironment> Environment() = 0;
  // Keeps the world-unit weather area for the rest of the room's stay.
  virtual void StoreWeatherArea(const WeatherArea& area) = 0;
  // The room's collision map size (its instance's collision heights),
  // absent without one.
  [[nodiscard]] virtual std::optional<CollisionMapExtent>
  CollisionMapSize() = 0;
  // Writes the 34 vertex colour words into the sky dome.
  virtual void StoreSkyDomeColors(const SkyDomeColors& colors) = 0;
  // The frame camera (scratch 0x1F800034).
  [[nodiscard]] virtual ViewCamera FrameCamera() = 0;
  [[nodiscard]] virtual RoomTint ActiveRoomTint() = 0;
  // A frame primitive linked at the farthest ordering-table entry.
  virtual void AddFlatTexturedQuad(const TexturedQuad& quad) = 0;
  virtual void AddShadedTexturedQuad(const TexturedQuad& quad) = 0;
  virtual void AddFill(const FillRect& fill) = 0;
  // Loads the frame's view into the GTE, builds the dome's view at
  // `position` turned by `angles` (corrected for a zoomed far clip when
  // `scale_compensated`) and draws the dome.
  virtual void DrawSkyDome(const CameraVector& position,
                           const CameraVector& angles,
                           bool scale_compensated) = 0;
  // D_800F1CE0[0]: the dome's turn when neither the caller nor the room
  // gives one.
  [[nodiscard]] virtual CameraVector ReferenceRotation() = 0;
  [[nodiscard]] virtual std::expected<
      std::shared_ptr<const OwnedBackgroundLayout>, std::string>
  LoadBackgroundLayout(const Content::RoomTiledBackground& background) = 0;
  // The room's tiled background, absent outside a room or without one. Its
  // converted layout selects the picture's image.
  [[nodiscard]] virtual std::optional<Content::RoomTiledBackground>
  TiledBackground() = 0;
  [[nodiscard]] virtual std::expected<void, std::string> BindBackgroundImage(
      std::shared_ptr<const Content::NativeImage> image) = 0;
  virtual void ReleaseBackgroundImage() = 0;
};

// func_8008E88C: clears the background and weather loads, then reads the
// room's colours (InitializeRoomBackgroundColors).
void InitializeRoomBackground(BackgroundHost& host, RoomBackgroundState& state,
                              RoomWeatherState& weather);
// func_8008E938: resets the scroll and parallax, picks the solid backdrop or
// the dome's colours, and turns the room's weather area into world units.
void InitializeRoomBackgroundColors(BackgroundHost& host,
                                    RoomBackgroundState& state);
// func_8008EAE4.
void SetBackgroundParallaxScale(RoomBackgroundState& state,
                                std::int32_t parallax_x,
                                std::int32_t parallax_y);
// func_8008EAF8.
void SetTiledBackgroundEnabled(RoomBackgroundState& state,
                               std::int32_t enabled);
// func_8008EB24.
[[nodiscard]] const GradientColors& RoomBackgroundColors(
    const RoomBackgroundState& state);
// func_8008EB30: keeps the five colours and spreads them over the dome's
// vertex rings.
void SetRoomBackgroundColors(BackgroundHost& host, RoomBackgroundState& state,
                             const GradientColors& colors);
// func_8008EC48: the tiled picture, the solid backdrop or the sky dome.
void DrawRoomBackground(BackgroundHost& host, const RoomBackgroundState& state,
                        const std::optional<CameraVector>& rotation_override);
// func_8008EFCC: validates the native layout/image binding.
[[nodiscard]] std::int32_t QueueTiledBackgroundLoad(
    BackgroundHost& host, RoomBackgroundState& state,
    std::int32_t placement_hint);
// func_8008F0FC: binds the converted image once, then signals completion.
[[nodiscard]] std::int32_t FinishTiledBackgroundLoad(
    BackgroundHost& host, RoomBackgroundState& state);
// func_8008F234: disables the picture and releases its image and layout; 1
// when a layout was loaded.
std::int32_t ReleaseTiledBackground(BackgroundHost& host,
                                    RoomBackgroundState& state);
// SetRoomBackgroundOffset and DrawRoomBackgroundTiles (2842C.c:472-537) are
// declared with the weather in Field/Environment.hpp.
}  // namespace VS::Field
