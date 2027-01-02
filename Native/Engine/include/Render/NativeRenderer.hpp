#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Render/BlendMode.hpp"

struct SDL_GPUDevice;
struct SDL_GPUCommandBuffer;
struct SDL_GPUTexture;
struct SDL_Window;

namespace VS::Content {
struct NativeImage;
}

namespace VS::Render {

enum class NativeTextureHandle : std::uint64_t { kNone = 0 };
enum class NativeMaterialHandle : std::uint64_t { kNone = 0 };
enum class NativeTargetHandle : std::uint64_t { kNone = 0 };

struct NativeExtent {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool operator==(const NativeExtent&) const = default;
};

struct NativeRect {
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool operator==(const NativeRect&) const = default;
};

struct NativeColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  bool operator==(const NativeColor&) const = default;
};

struct TextModulation {
  static constexpr std::uint8_t kNeutral = 128;
  std::uint8_t top = kNeutral;
  std::uint8_t bottom = kNeutral;
};

struct NativeTargetDescription {
  NativeExtent pixels{};
  NativeExtent logical{};
  bool operator==(const NativeTargetDescription&) const = default;
};

enum class InterfaceScale : std::uint8_t { kOriginal, kSafe, kCompact };

struct NativeTextureUpload {
  NativeExtent size{};
  std::span<const std::uint32_t> rgba{};
  std::span<const std::uint8_t> blend_mask{};
};

enum class NativeBlendCoverage : std::uint8_t { kMarkedTexels, kAll };
enum class NativeShading : std::uint8_t { kFlat, kGouraud };
enum class NativeSurface : std::uint8_t { kArtwork, kRoom, kModel };

// Indexed field draws sample a byte from the red channel and resolve it
// through the palette snapshot owned by the submitted material.
inline constexpr std::size_t kNativePaletteEntries = 256;
using NativePalette = std::array<std::uint32_t, kNativePaletteEntries>;

struct NativeMaterial {
  NativeTextureHandle texture = NativeTextureHandle::kNone;
  BlendMode blend = BlendMode::kAverage;
  NativeBlendCoverage blend_coverage = NativeBlendCoverage::kMarkedTexels;
  NativeShading shading = NativeShading::kFlat;
  bool translucent = false;
  bool raw_texture = false;
  bool dither = false;
  // Optional 16.16 source weight instead of a fixed blend mode.
  std::optional<std::uint32_t> opacity = std::nullopt;
  std::shared_ptr<const NativePalette> palette{};
  bool variable_glyph = false;
};

struct NativeVertex {
  float x = 0;
  float y = 0;
  float u = 0;
  float v = 0;
  NativeColor color{};
  // Zero keeps screen-space interpolation. Never used for draw ordering.
  float view_depth = 0;
};

// Layers ascend, depth descends, sequence ascends; exact ties retain submission
// order.
struct NativeSortKey {
  std::int32_t layer = 0;
  std::int32_t depth = 0;
  std::int64_t sequence = 0;
  bool operator==(const NativeSortKey&) const = default;
};

struct NativeFrameOptions {
  std::optional<NativeColor> clear = NativeColor{};
  // Physical target pixels; vertices map logical coordinates into viewport.
  std::optional<NativeRect> viewport{};
  std::optional<NativeRect> clip{};
  bool transparent_clear = false;
  std::uint32_t dither_origin_x = 0;
};

struct NativeFrameReceipt {
  NativeTargetHandle target = NativeTargetHandle::kNone;
  std::uint64_t serial = 0;
  std::uint64_t history_epoch = 0;
  std::size_t draws = 0;
};

struct NativePixels {
  NativeExtent size{};
  std::vector<std::uint32_t> rgba{};
};

struct NativeResourceCounts {
  std::size_t textures = 0;
  std::size_t materials = 0;
  std::size_t targets = 0;
};

struct NativePresentation {
  NativeTargetHandle target = NativeTargetHandle::kNone;
  bool enabled = false;
};

class Device;
struct TextLayout;

// The device and this renderer stay on their owning thread. Handles are never
// recycled across resources or renderer instances. Frames retain no caller
// memory.
class NativeRenderer {
 public:
  NativeRenderer();
  ~NativeRenderer();
  NativeRenderer(const NativeRenderer&) = delete;
  NativeRenderer& operator=(const NativeRenderer&) = delete;

  std::expected<void, std::string> Init(SDL_GPUDevice* device);
  void Shutdown() noexcept;
  std::expected<void, std::string> Reset();

  // Uniform scale of the 1x pixel sizes passed to CreateTarget/Reconfigure.
  // Existing target owners keep their handles; successful replacement
  // advances each history epoch. Describe and readback use physical pixels.
  std::expected<void, std::string> SetResolutionScale(std::uint32_t scale);
  [[nodiscard]] std::uint32_t ResolutionScale() const noexcept;
  [[nodiscard]] NativeRect PhysicalRect(NativeRect base) const;
  std::expected<void, std::string> SetInterfaceScale(InterfaceScale scale);
  std::expected<void, std::string> SetAntialiasing(bool enabled);
  std::expected<void, std::string> SetAnisotropy(unsigned taps);
  std::expected<void, std::string> SetHdText(bool enabled);
  [[nodiscard]] bool Antialiasing() const noexcept;
  [[nodiscard]] NativeRect InterfaceViewport(NativeRect field) const;

  std::expected<NativeTextureHandle, std::string> CreateTexture(
      const NativeTextureUpload& upload);
  std::expected<NativeTextureHandle, std::string> CreateTexture(
      const Content::NativeImage& image, std::uint32_t palette_row = 0);
  std::expected<void, std::string> UpdateTexture(
      NativeTextureHandle texture, const NativeTextureUpload& upload);
  std::expected<NativeMaterialHandle, std::string> CreateMaterial(
      const NativeMaterial& material);
  std::expected<NativeTargetHandle, std::string> CreateTarget(
      const NativeTargetDescription& description);
  std::expected<void, std::string> DestroyTexture(NativeTextureHandle texture);
  std::expected<void, std::string> DestroyMaterial(
      NativeMaterialHandle material);
  std::expected<void, std::string> DestroyTarget(NativeTargetHandle target);

  std::expected<void, std::string> BeginFrame(
      NativeTargetHandle target, const NativeFrameOptions& options = {});
  // Subsequent submissions use this viewport and scissor until changed.
  std::expected<void, std::string> SetDrawViewport(NativeRect view);
  // Two vertices describe an inclusive untextured line. Integral endpoints
  // at unit scale keep the original pixel steps. Three or four describe a
  // triangle or a quad.
  std::expected<void, std::string> Submit(
      NativeMaterialHandle material, std::span<const NativeVertex> vertices,
      NativeSortKey order = {}, std::optional<NativeRect> clip = {},
      NativeSurface surface = NativeSurface::kArtwork);
  // One ordered run; an invalid glyph or palette leaves no partial text.
  std::expected<void, std::string> SubmitText(
      const TextLayout& layout, int x, int y,
      std::span<const NativeMaterialHandle> palettes, NativeSortKey order = {},
      TextModulation modulation = {});
  std::expected<NativeFrameReceipt, std::string> EndFrame();
  void AbortFrame() noexcept;
  [[nodiscard]] bool FrameOpen() const noexcept;

  std::expected<NativePixels, std::string> Readback(
      NativeTargetHandle target, std::optional<NativeRect> area = {});
  std::expected<NativeTextureHandle, std::string> Capture(
      NativeTargetHandle target, NativeRect area);
  // Creates and populates the replacement before retiring the old target.
  // Failure leaves the handle, presentation and history epoch unchanged.
  std::expected<void, std::string> Reconfigure(
      NativeTargetHandle& target, const NativeTargetDescription& description);
  std::expected<NativeTargetDescription, std::string> Describe(
      NativeTargetHandle target) const;
  std::expected<std::uint64_t, std::string> HistoryEpoch(
      NativeTargetHandle target) const;

  std::expected<void, std::string> SelectPresentation(NativeTargetHandle target,
                                                      bool enabled = true);
  void ClearPresentation() noexcept;
  [[nodiscard]] std::optional<NativePresentation> Presentation() const noexcept;
  [[nodiscard]] NativeResourceCounts Resources() const noexcept;

 private:
  friend class Device;
  std::expected<void, std::string> SetCrt(SDL_Window* window, bool enabled);
  bool BlitCrt(SDL_GPUCommandBuffer* command, SDL_GPUTexture* source,
               NativeRect crop, SDL_GPUTexture* destination, NativeRect area,
               bool linear);
  SDL_GPUTexture* PresentationTexture(NativeTargetHandle target) const;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

class ScopedNativeRenderer {
 public:
  explicit ScopedNativeRenderer(NativeRenderer& renderer);
  ~ScopedNativeRenderer();
  ScopedNativeRenderer(const ScopedNativeRenderer&) = delete;
  ScopedNativeRenderer& operator=(const ScopedNativeRenderer&) = delete;

 private:
  NativeRenderer* previous_ = nullptr;
};

[[nodiscard]] NativeRenderer* LiveNativeRenderer() noexcept;

}  // namespace VS::Render
