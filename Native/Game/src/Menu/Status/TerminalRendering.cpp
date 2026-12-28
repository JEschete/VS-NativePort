#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "Menu/Status/TerminalControllers.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): the catalog's component.
namespace VS::Menu::Status {
namespace {
namespace math = Core::Math;
constexpr std::int16_t kPanelHeight = 240;
constexpr std::int16_t kFadeWidth = 96;
constexpr std::int16_t kLeftEdge = 64;
constexpr std::int16_t kDivider = kLeftEdge + kFadeWidth;
constexpr std::int16_t kMargin = kDivider + kFadeWidth;
constexpr std::int16_t kWidth = kMargin + kLeftEdge;
constexpr std::uint8_t kDim = 16;
constexpr std::uint8_t kBright = 144;
constexpr int kModelSlideCenter = 128;
constexpr int kSlideScale = 8;
constexpr int kOrbitScale = 10;
constexpr int kHeightScale = 2048;
constexpr int kVerticalOrbitScale = 4;
constexpr int kCameraClip = 4096;

Render::DrawPolygon Strip(std::int16_t x, std::uint8_t left, std::uint8_t right,
                          Render::DrawMaterial material) {
  auto draw = Render::SolidRectangle({x, 0, kFadeWidth, kPanelHeight}, 0);
  draw.material = std::move(material);
  for (auto& corner : draw.corners) {
    corner.u = static_cast<std::uint16_t>(corner.x);
    corner.v = static_cast<std::uint16_t>(corner.y);
    corner.red = corner.green = corner.blue = corner.x == x ? left : right;
  }
  return draw;
}

Render::DrawPolygon Fade(std::int16_t x, std::uint8_t left,
                         std::uint8_t right) {
  return Strip(x, left, right,
               {.gouraud = true,
                .textured = true,
                .dither = false,
                .picture = Render::PictureSample{Render::Picture::kActive}});
}
}  // namespace

// decomp: fadeScreenLeft (src/MENU/MENU4.PRG/120.c:2083; was _fadeScreenLeft)
std::optional<Render::DrawPolygon> DrawModelSlideFade(bool enabled) {
  if (!enabled) return std::nullopt;
  return Fade(0, 0, Render::kInterfaceNeutral);
}

// decomp: drawMenuBackground (src/MENU/MENU4.PRG/120.c:2123; was
// _drawMenuBackground)
std::optional<StatusBackground> DrawBackground(
    const std::shared_ptr<const Render::TextureInstance>& backdrop) {
  if (!backdrop || backdrop->Image().width != kWidth ||
      backdrop->Image().height != kPanelHeight) {
    return std::nullopt;
  }
  const Render::NativeTextureMaterial art{backdrop, 0, Render::BlendMode::kAdd};
  // Newest first: darken the live model before adding the left edge of the art.
  return StatusBackground{
      Strip(kLeftEdge, kDim, kBright,
            {.gouraud = true,
             .textured = true,
             .semi_transparent = true,
             .native_texture = art,
             .dither = false}),
      Render::SolidRectangle({kMargin, 0, kLeftEdge, kPanelHeight}, 0),
      Strip(kDivider, Render::kInterfaceNeutral, Render::kInterfaceNeutral,
            {.textured = true, .native_texture = art, .dither = false}),
      Fade(kLeftEdge, Render::kInterfaceNeutral, 0)};
}

// decomp: drawScreen (src/MENU/MENU4.PRG/120.c:2192; was _drawScreen)
TerminalResult DrawFrame(TerminalFrameHost& host) {
  const auto model = host.ModelCamera();
  if (!model) {
    return std::unexpected(TerminalError::kMissingActor);
  }
  auto& frame = host.Frame();
  auto& camera = host.Camera();
  const int slide =
      math::WrappingSubtract(kModelSlideCenter, frame.animation_step);
  const int yaw_sine = math::Sine(frame.yaw);
  const int yaw_cosine = math::Cosine(frame.yaw);
  const int pitch_sine = math::Sine(frame.pitch);
  const int pitch_cosine = math::Cosine(frame.pitch);
  camera.look_at.x = math::WrappingMultiply(
      math::WrappingMultiply(math::WrappingNegate(yaw_sine), slide) >>
          kSlideScale,
      model->distance);
  camera.look_at.y = -static_cast<int>(model->height) * kHeightScale;
  camera.look_at.z = math::WrappingMultiply(
      math::WrappingMultiply(yaw_cosine, slide) >> kSlideScale,
      model->distance);
  camera.position.x = math::WrappingAdd(
      camera.look_at.x,
      math::WrappingMultiply(
          math::WrappingMultiply(yaw_cosine, pitch_cosine) >> kOrbitScale,
          model->distance));
  camera.position.y = math::WrappingSubtract(
      camera.look_at.y, math::WrappingMultiply(
                            math::WrappingMultiply(pitch_sine, model->distance),
                            kVerticalOrbitScale));
  camera.position.z = math::WrappingAdd(
      camera.look_at.z,
      math::WrappingMultiply(
          math::WrappingMultiply(yaw_sine, pitch_cosine) >> kOrbitScale,
          model->distance));
  camera.angles = {};
  camera.far_clip = kCameraClip;
  if (!host.BuildCamera()) {
    return std::unexpected(TerminalError::kUnavailableService);
  }
  if (frame.model_delay != 0) {
    --frame.model_delay;
  } else if (!host.DrawPreview()) {
    return std::unexpected(TerminalError::kUnavailableService);
  }
  if (!(host.Background() && host.Fade() && host.LimbPanel() &&
        host.Vitals())) {
    return std::unexpected(TerminalError::kUnavailableService);
  }
  return 0;
}
}  // namespace VS::Menu::Status
