#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Types.hpp"
#include "Render/NativeRenderer.hpp"

struct SDL_Window;
struct SDL_GPUTransferBuffer;

namespace VS::Render {
class NativeScene;

// The swapchain clear color PresentClear draws (#454).
struct SwapchainClearColor {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  float a = 1.0f;
};

// Both non-error outcomes require a successful command submission.
enum class Presentation : std::uint8_t { kPresented, kTemporarilyUnavailable };
enum class ImageFilter : std::uint8_t { kNearest, kAuto, kLinear };
struct PresentationLayout {
  NativeRect destination;
  bool linear;
};
using PresentationResult = std::expected<Presentation, std::string>;

// A software presentation ceiling, independent of the simulation clock.
class FramePacer {
 public:
  void SetLimit(u32 fps);
  std::expected<u32, std::string> SetVariableLimit(float refresh_hz);
  [[nodiscard]] u64 Delay(u64 now_ns);

 private:
  u64 interval_ns_ = 0;
  u64 next_ns_ = 0;
};

struct PresentationStats {
  u64 intervals = 0;
  u64 interpolated = 0;
  u64 elapsed_ns = 0;
  u64 longest_ns = 0;
};

class PresentationMeter {
 public:
  [[nodiscard]] std::optional<PresentationStats> Record(u64 now_ns,
                                                        bool interpolated);

 private:
  std::optional<u64> previous_ns_;
  PresentationStats stats_;
};

// One command buffer per presentation. A successful acquisition need not
// supply a texture (for example, when minimized).
class PresentationCommands {
 public:
  virtual ~PresentationCommands() = default;
  virtual std::expected<void, std::string> PrepareImage(i32 width, i32 height,
                                                        u32 bytes) = 0;
  virtual std::expected<void, std::string> PrepareNative(
      NativeTargetHandle target, u32 vertical_inset) = 0;
  virtual void* MapUpload() = 0;
  virtual void UnmapUpload() = 0;
  virtual bool AcquireCommand() = 0;
  virtual bool UploadImage() = 0;
  virtual bool AcquireSwapchain(bool& available) = 0;
  virtual bool Blit(float aspect) = 0;
  virtual bool Clear(const SwapchainClearColor& color) = 0;
  virtual bool Cancel() = 0;
  virtual bool Submit() = 0;
};

// SDL GPU debug mode (driver validation layers), as SDL reported it when the
// device was created. Validation changes driver behaviour and cost, so a
// Release timing or capture taken with it does not measure the shipping
// configuration (issue #348).
enum class GpuValidation : std::uint8_t {
  kOff,          // not requested
  kOn,           // SDL enabled the validation layers
  kPartial,      // SDL enabled only some of them
  kUnavailable,  // requested, but SDL found no validation layers
  kUnreported,   // requested; SDL did not report the result
};

// The library build default is Debug-on and Release-off. A host can supply its
// own default; the last of --gpu-validation / --no-gpu-validation overrides it.
bool GpuValidationByDefault();
bool ChooseGpuValidation(int argc, const char* const* argv);
// Preserve the host's default when the device library uses another build.
bool ChooseGpuValidation(int argc, const char* const* argv,
                         bool default_enabled);
GpuValidation ClassifyGpuValidation(bool requested,
                                    std::span<const std::string> sdl_reports);
std::string_view GpuValidationName(GpuValidation validation);

// SDL3 GPU device and native renderer, with temporary image presentation for
// movies and the remaining compatibility callers.
class Device {
 public:
  static constexpr float kDefaultDisplayAspect = 4.0f / 3.0f;
  Device();
  explicit Device(PresentationCommands& commands);
  ~Device();
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;

  // `validation` requests SDL GPU debug mode; Validation() reports the result.
  std::expected<void, std::string> Init(SDL_Window* window, bool validation);
  std::expected<void, std::string> SetVSync(bool enabled);
  std::expected<void, std::string> SetCrt(bool enabled);
  void SetImageFilter(ImageFilter filter) noexcept { m_filter_ = filter; }
  void SetNotice(std::string_view text, bool counter = false);
  [[nodiscard]] NativeTargetHandle NoticeTarget() const;
  // Supply the full source and destination. Only the final display blit
  // is filtered, never native geometry, atlas data or framebuffer history.
  [[nodiscard]] PresentationLayout LayoutFor(NativeExtent source,
                                             NativeExtent window,
                                             float aspect) const;
  void Shutdown();

  [[nodiscard]] PresentationResult PresentClear(
      const SwapchainClearColor& color);

  // Shows an RGBA8 image (0xAABBGGRR) letterboxed at the given display aspect
  // (4:3 for the PS1 TV picture).
  [[nodiscard]] PresentationResult PresentImage(
      const u32* rgba, i32 width, i32 height,
      float aspect = kDefaultDisplayAspect);
  [[nodiscard]] PresentationResult PresentNative(
      NativeTargetHandle target, float aspect = kDefaultDisplayAspect,
      u32 vertical_inset = 0);
  NativeRenderer& Native();

  static std::optional<u32> FrameByteCount(i32 width, i32 height);

  const char* BackendName() const;
  GpuValidation Validation() const { return m_validation_; }

 private:
  struct SdlCommands;
  void ClearNotice() noexcept;
  std::expected<void, std::string> EnsureFrameTexture(i32 width, i32 height,
                                                      u32 bytes);

  PresentationCommands* commands_ = nullptr;
  SDL_Window* m_window_ = nullptr;
  SDL_GPUDevice* m_device_ = nullptr;
  SDL_GPUTexture* m_frame_ = nullptr;
  SDL_GPUTransferBuffer* m_upload_ = nullptr;
  i32 m_frame_w_ = 0, m_frame_h_ = 0;
  GpuValidation m_validation_ = GpuValidation::kOff;
  ImageFilter m_filter_ = ImageFilter::kNearest;
  bool m_crt_ = false;
  std::unique_ptr<NativeRenderer> m_native_;
  struct Notice;
  std::unique_ptr<Notice> m_notice_;
};

// Host boundary: failures unwind to the host's diagnostic and nonzero exit.
Presentation RequirePresentation(const PresentationResult& result);

struct PresentedFrame {
  std::vector<u32> pixels;
  i32 width = 0;
  i32 height = 0;
  float aspect = Device::kDefaultDisplayAspect;
  std::optional<NativeTargetHandle> native;
  u32 vertical_inset = 0;

  Presentation Present(Device& gpu, bool enabled) const;
};

}  // namespace VS::Render
