#include "Render/Device.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/CompactFont.hpp"
#include "Core/Log.hpp"
#include "Render/GameFont.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/NativeScene.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Render {

namespace {
constexpr NativeExtent kNoticeSize{180, 20};
constexpr NativeExtent kCounterSize{256, 20};

#ifdef _DEBUG
constexpr bool kGpuValidationByDefault = true;
#else
constexpr bool kGpuValidationByDefault = false;
#endif

// Collects SDL's GPU-category messages while the device is created: SDL logs
// whether it found the validation layers only there. Other categories pass
// through to the previous output function.
class SdlGpuReportCapture {
 public:
  explicit SdlGpuReportCapture(std::vector<std::string>* reports)
      : reports_(reports) {
    if (reports_ == nullptr) return;
    SDL_GetLogOutputFunction(&previous_, &previous_data_);
    priority_ = SDL_GetLogPriority(SDL_LOG_CATEGORY_GPU);
    SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_INFO);
    SDL_SetLogOutputFunction(&Output, this);
  }
  ~SdlGpuReportCapture() {
    if (reports_ == nullptr) return;
    SDL_SetLogOutputFunction(previous_, previous_data_);
    SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, priority_);
  }
  SdlGpuReportCapture(const SdlGpuReportCapture&) = delete;
  SdlGpuReportCapture& operator=(const SdlGpuReportCapture&) = delete;

  bool Lost() const { return lost_; }

 private:
  static void SDLCALL Output(void* userdata, int category,
                             SDL_LogPriority priority, const char* message) {
    auto& self = *static_cast<SdlGpuReportCapture*>(userdata);
    if (category == SDL_LOG_CATEGORY_GPU && message != nullptr) {
      // SDL is C: an exception must not unwind through it.
      try {
        self.reports_->emplace_back(message);
      } catch (const std::exception&) {
        self.lost_ = true;
      }
      return;
    }
    if (self.previous_ != nullptr) {
      self.previous_(self.previous_data_, category, priority, message);
    }
  }

  std::vector<std::string>* reports_;
  SDL_LogOutputFunction previous_ = nullptr;
  void* previous_data_ = nullptr;
  SDL_LogPriority priority_ = SDL_LOG_PRIORITY_INVALID;
  bool lost_ = false;
};

}  // namespace

bool GpuValidationByDefault() { return kGpuValidationByDefault; }

bool ChooseGpuValidation(int argc, const char* const* argv) {
  return ChooseGpuValidation(argc, argv, kGpuValidationByDefault);
}

bool ChooseGpuValidation(int argc, const char* const* argv,
                         bool default_enabled) {
  bool validation = default_enabled;
  if (argv == nullptr || argc <= 0) return validation;
  for (const char* argument : std::span(argv, static_cast<std::size_t>(argc))) {
    const std::string_view text = argument == nullptr ? "" : argument;
    if (text == "--gpu-validation") {
      validation = true;
    } else if (text == "--no-gpu-validation") {
      validation = false;
    }
  }
  return validation;
}

GpuValidation ClassifyGpuValidation(bool requested,
                                    std::span<const std::string> sdl_reports) {
  if (!requested) return GpuValidation::kOff;
  const auto reported = [sdl_reports](std::string_view text) {
    return std::ranges::any_of(sdl_reports, [text](const std::string& report) {
      return report.find(text) != std::string::npos;
    });
  };
  // SDL 3.4 D3D12 and Vulkan report the layers with these messages.
  if (reported("Validation layers enabled")) return GpuValidation::kOn;
  if (reported("Validation layers partially enabled")) {
    return GpuValidation::kPartial;
  }
  if (reported("Validation layers not found")) {
    return GpuValidation::kUnavailable;
  }
  return GpuValidation::kUnreported;
}

std::string_view GpuValidationName(GpuValidation validation) {
  switch (validation) {
    case GpuValidation::kOff:
      return "off";
    case GpuValidation::kOn:
      return "on";
    case GpuValidation::kPartial:
      return "partial";
    case GpuValidation::kUnavailable:
      return "unavailable";
    case GpuValidation::kUnreported:
      return "unreported";
  }
  return "unreported";
}

void FramePacer::SetLimit(u32 fps) {
  constexpr u64 kSecond = 1'000'000'000;
  interval_ns_ = fps == 0 ? 0 : kSecond / fps;
  next_ns_ = 0;
}

std::expected<u32, std::string> FramePacer::SetVariableLimit(float refresh_hz) {
  // Leave headroom below the display ceiling; this is not VRR detection.
  constexpr u32 kHeadroom = 3;
  constexpr float kMinimumRefresh = 30.0f;
  if (!std::isfinite(refresh_hz) || refresh_hz < kMinimumRefresh ||
      refresh_hz >= static_cast<float>(std::numeric_limits<u32>::max())) {
    return std::unexpected("No usable display refresh rate for the VRR cap");
  }
  const auto fps = static_cast<u32>(std::round(refresh_hz)) - kHeadroom;
  SetLimit(fps);
  return fps;
}

u64 FramePacer::Delay(u64 now_ns) {
  if (interval_ns_ == 0) return 0;
  // Anchor at the deadline, not the last wakeup. A missed interval starts
  // a fresh schedule instead of a burst of catch-up presentations.
  if (next_ns_ == 0 ||
      (now_ns > next_ns_ && now_ns - next_ns_ >= interval_ns_)) {
    next_ns_ = now_ns;
  }
  const auto delay = next_ns_ > now_ns ? next_ns_ - now_ns : 0;
  next_ns_ += interval_ns_;
  return delay;
}

std::optional<PresentationStats> PresentationMeter::Record(u64 now_ns,
                                                           bool interpolated) {
  const auto previous = std::exchange(previous_ns_, now_ns);
  if (!previous) return std::nullopt;
  const auto interval = now_ns - *previous;
  stats_.elapsed_ns += interval;
  stats_.longest_ns = std::max(stats_.longest_ns, interval);
  ++stats_.intervals;
  if (interpolated) ++stats_.interpolated;
  constexpr u64 kSecond = 1'000'000'000;
  if (stats_.elapsed_ns < kSecond) return std::nullopt;
  return std::exchange(stats_, {});
}

struct Device::Notice {
  NativeExtent size;
  NativeScene scene;
  NativeTargetHandle target;
  NativeMaterialHandle material;
  Content::CompactFont metrics;
  std::string text;

  Notice(NativeRenderer& gpu, const Content::CompactFontAsset& font,
         NativeExtent extent)
      : size(extent),
        scene(gpu),
        target(scene.Target({size, size})),
        material(scene.Material(
            {.texture = scene.Texture(font.atlas), .raw_texture = true})),
        metrics(font.metrics) {}
};

Device::Device() = default;
Device::Device(PresentationCommands& commands) : commands_(&commands) {}
Device::~Device() { Shutdown(); }

std::expected<void, std::string> Device::Init(SDL_Window* window,
                                              bool validation) {
  m_window_ = window;
  std::vector<std::string> reports;
  bool lost_reports = false;
  {
    const SdlGpuReportCapture capture(validation ? &reports : nullptr);
    m_device_ = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, validation,
        nullptr);
    lost_reports = capture.Lost();
  }
  for (const auto& report : reports) {
    VS::Core::LogInfo("render", "SDL GPU: {}", report);
  }
  if (lost_reports) {
    VS::Core::LogWarn("render",
                      "SDL GPU reports were lost while recording them");
  }
  if (!m_device_) {
    return std::unexpected(std::string("SDL_CreateGPUDevice failed: ") +
                           SDL_GetError());
  }
  if (!SDL_ClaimWindowForGPUDevice(m_device_, m_window_)) {
    return std::unexpected(std::string("SDL_ClaimWindowForGPUDevice failed: ") +
                           SDL_GetError());
  }
  m_validation_ = ClassifyGpuValidation(validation, reports);
  if (validation && m_validation_ != GpuValidation::kOn) {
    VS::Core::LogWarn("render", "GPU backend: {}; validation requested but {}",
                      BackendName(), GpuValidationName(m_validation_));
  } else {
    VS::Core::LogInfo("render", "GPU backend: {}; validation {}", BackendName(),
                      GpuValidationName(m_validation_));
  }
  m_native_ = std::make_unique<NativeRenderer>();
  if (auto initialized = m_native_->Init(m_device_); !initialized) {
    const auto error = initialized.error();
    Shutdown();
    return std::unexpected(error);
  }
  return {};
}

std::expected<void, std::string> Device::SetVSync(bool enabled) {
  if (!m_device_ || !m_window_) {
    return std::unexpected("No active display");
  }
  const auto mode =
      enabled ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;
  if (!SDL_WindowSupportsGPUPresentMode(m_device_, m_window_, mode)) {
    return std::unexpected("The display does not support that VSync mode");
  }
  if (!SDL_SetGPUSwapchainParameters(m_device_, m_window_,
                                     SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
    return std::unexpected(std::string("VSync change failed: ") +
                           SDL_GetError());
  }
  return {};
}

std::expected<void, std::string> Device::SetCrt(bool enabled) {
  if (!m_native_ || !m_window_) {
    return std::unexpected("CRT requires an active display");
  }
  auto result = m_native_->SetCrt(m_window_, enabled);
  if (result) m_crt_ = enabled;
  return result;
}

void Device::ClearNotice() noexcept { m_notice_.reset(); }

NativeTargetHandle Device::NoticeTarget() const {
  return m_notice_ ? m_notice_->target : NativeTargetHandle::kNone;
}

void Device::SetNotice(std::string_view text, bool counter) {
  if (text.empty()) {
    ClearNotice();
    return;
  }
  const auto extent = counter ? kCounterSize : kNoticeSize;
  if (!m_notice_ || m_notice_->size != extent) {
    auto font = Content::LoadLiveCompactFont();
    if (!font) throw std::runtime_error(font.error());
    m_notice_ = std::make_unique<Notice>(Native(), *font, extent);
  }
  auto& notice = *m_notice_;
  if (text == notice.text) return;
  constexpr NativeColor kBackground{8, 32, 64};
  constexpr int kBaseline = 6;
  const auto glyphs = LayoutCompactText(
      notice.metrics, "$" + std::string(text),
      PackScreenWord(static_cast<i32>(extent.width / 2), kBaseline));
  notice.scene.Begin(notice.target, {.clear = kBackground});
  for (const auto& glyph : glyphs) {
    const auto position = glyph.sprite.packed_position;
    const auto size = static_cast<u32>(glyph.sprite.packed_size);
    const NativeRect source{
        static_cast<u32>(glyph.uv) & UINT8_MAX, static_cast<u32>(glyph.uv >> 8),
        size & kPackedWordLowMask, size >> kPackedWordHighShift};
    notice.scene.Draw(
        notice.material,
        SpriteVertices(source, static_cast<i16>(position),
                       position >> kPackedWordHighShift, kInterfaceNeutral),
        {});
  }
  notice.scene.Finish();
  notice.text = text;
}

void Device::Shutdown() {
  m_crt_ = false;
  ClearNotice();
  m_filter_ = ImageFilter::kNearest;
  m_native_.reset();
  if (m_device_) {
    if (m_frame_) {
      SDL_ReleaseGPUTexture(m_device_, m_frame_);
      m_frame_ = nullptr;
    }
    if (m_upload_) {
      SDL_ReleaseGPUTransferBuffer(m_device_, m_upload_);
      m_upload_ = nullptr;
    }
    if (m_window_) {
      SDL_ReleaseWindowFromGPUDevice(m_device_, m_window_);
    }
    SDL_DestroyGPUDevice(m_device_);
    m_device_ = nullptr;
    m_validation_ = GpuValidation::kOff;
  }
}

std::optional<u32> Device::FrameByteCount(i32 width, i32 height) {
  if (width <= 0 || height <= 0) return std::nullopt;
  const u64 bytes =
      static_cast<u64>(width) * static_cast<u64>(height) * sizeof(u32);
  if (bytes > std::numeric_limits<u32>::max()) return std::nullopt;
  return static_cast<u32>(bytes);
}

std::expected<void, std::string> Device::EnsureFrameTexture(i32 width,
                                                            i32 height,
                                                            u32 bytes) {
  if (!m_device_) {
    return std::unexpected("image presentation requires a device");
  }
  if (m_frame_ && m_upload_ && m_frame_w_ == width && m_frame_h_ == height) {
    return {};
  }
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D;
  ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  ti.width = static_cast<Uint32>(width);
  ti.height = static_cast<Uint32>(height);
  ti.layer_count_or_depth = 1;
  ti.num_levels = 1;
  SDL_GPUTexture* frame = SDL_CreateGPUTexture(m_device_, &ti);
  if (!frame) {
    return std::unexpected(std::string("SDL_CreateGPUTexture: ") +
                           SDL_GetError());
  }
  SDL_GPUTransferBufferCreateInfo bi{};
  bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  bi.size = bytes;
  SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(m_device_, &bi);
  if (!upload) {
    const std::string error = SDL_GetError();
    SDL_ReleaseGPUTexture(m_device_, frame);
    return std::unexpected("SDL_CreateGPUTransferBuffer: " + error);
  }
  if (m_frame_) SDL_ReleaseGPUTexture(m_device_, m_frame_);
  if (m_upload_) SDL_ReleaseGPUTransferBuffer(m_device_, m_upload_);
  m_frame_ = frame;
  m_upload_ = upload;
  m_frame_w_ = width;
  m_frame_h_ = height;
  return {};
}

PresentationLayout Device::LayoutFor(NativeExtent source, NativeExtent window,
                                     float aspect) const {
  const auto sw = static_cast<float>(window.width);
  const auto sh = static_cast<float>(window.height);
  float w = sw, h = sh;
  if (w / h > aspect) {
    w = h * aspect;
  } else {
    h = w / aspect;
  }
  const NativeRect area{static_cast<u32>((sw - w) / 2),
                        static_cast<u32>((sh - h) / 2), static_cast<u32>(w),
                        static_cast<u32>(h)};
  const bool integral = source.width && source.height &&
                        area.width % source.width == 0 &&
                        area.height % source.height == 0;
  const bool linear = m_filter_ == ImageFilter::kLinear ||
                      (m_filter_ == ImageFilter::kAuto && !integral);
  return {area, linear};
}

struct Device::SdlCommands final : PresentationCommands {
  explicit SdlCommands(Device& owner) : device(owner) {}

  std::expected<void, std::string> PrepareImage(i32 width, i32 height,
                                                u32 bytes) override {
    if (auto ready = device.EnsureFrameTexture(width, height, bytes); !ready) {
      return ready;
    }
    source.texture = device.m_frame_;
    source.w = static_cast<Uint32>(width);
    source.h = static_cast<Uint32>(height);
    source.d = 1;
    return {};
  }

  std::expected<void, std::string> PrepareNative(NativeTargetHandle target,
                                                 u32 vertical_inset) override {
    if (!device.m_native_) {
      return std::unexpected("native presentation requires a device");
    }
    const auto description = device.m_native_->Describe(target);
    if (!description) return std::unexpected(description.error());
    source.texture = device.m_native_->PresentationTexture(target);
    if (!source.texture) {
      return std::unexpected("missing native presentation texture");
    }
    if (vertical_inset > (description->pixels.height - 1) / 2) {
      return std::unexpected("native presentation inset leaves no active rows");
    }
    source.y = vertical_inset;
    source.w = description->pixels.width;
    source.h = description->pixels.height - 2 * vertical_inset;
    return {};
  }

  void* MapUpload() override {
    return SDL_MapGPUTransferBuffer(device.m_device_, device.m_upload_, true);
  }

  void UnmapUpload() override {
    SDL_UnmapGPUTransferBuffer(device.m_device_, device.m_upload_);
  }

  bool AcquireCommand() override {
    command = SDL_AcquireGPUCommandBuffer(device.m_device_);
    return command != nullptr;
  }

  bool UploadImage() override {
    auto* copy = SDL_BeginGPUCopyPass(command);
    if (!copy) return false;
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = device.m_upload_;
    SDL_UploadToGPUTexture(copy, &src, &source, true);
    SDL_EndGPUCopyPass(copy);
    return true;
  }

  bool AcquireSwapchain(bool& available) override {
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(command, device.m_window_,
                                               &swapchain, &sw, &sh)) {
      return false;
    }
    available = swapchain != nullptr;
    return true;
  }

  bool Blit(float aspect) override {
    SDL_GPUBlitInfo blit{};
    blit.source.texture = source.texture;
    blit.source.y = source.y;
    blit.source.w = source.w;
    blit.source.h = source.h;
    blit.destination.texture = swapchain;
    const auto layout =
        device.LayoutFor({source.w, source.h}, {sw, sh}, aspect);
    constexpr u32 kMinimumCrtLines = 480;
    if (device.m_crt_ && layout.destination.height >= kMinimumCrtLines) {
      return device.Native().BlitCrt(
          command, source.texture, {0, source.y, source.w, source.h}, swapchain,
          layout.destination, layout.linear);
    }
    blit.destination.x = layout.destination.x;
    blit.destination.y = layout.destination.y;
    blit.destination.w = layout.destination.width;
    blit.destination.h = layout.destination.height;
    blit.load_op = SDL_GPU_LOADOP_CLEAR;
    blit.clear_color = {0, 0, 0, 1};
    blit.filter =
        layout.linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(command, &blit);
    return true;
  }

  bool Clear(const SwapchainClearColor& color) override {
    SDL_GPUColorTargetInfo target{};
    target.texture = swapchain;
    target.clear_color = SDL_FColor{color.r, color.g, color.b, color.a};
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    auto* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
    if (!pass) return false;
    SDL_EndGPURenderPass(pass);
    return true;
  }

  bool Cancel() override { return SDL_CancelGPUCommandBuffer(command); }
  bool Submit() override {
    if (swapchain && device.m_notice_) {
      const auto scale = device.Native().ResolutionScale();
      const auto size = device.m_notice_->size;
      const bool counter = size == kCounterSize;
      constexpr u32 kNoticeHeight = 300, kCounterHeight = 600;
      constexpr u32 kInsetDivisor = 24;
      const auto factor = counter ? sh / kCounterHeight : sh / kNoticeHeight;
      const auto width = std::min(sw, size.width * std::max(1U, factor));
      const auto height =
          std::min(sh, std::max(1U, width * size.height / size.width));
      SDL_GPUBlitInfo info{};
      info.source.texture =
          device.Native().PresentationTexture(device.NoticeTarget());
      info.source.w = size.width * scale;
      info.source.h = size.height * scale;
      info.destination.texture = swapchain;
      info.destination.x = counter ? sw - width : (sw - width) / 2;
      info.destination.y =
          counter ? 0 : sh - height - std::min(sh - height, sh / kInsetDivisor);
      info.destination.w = width;
      info.destination.h = height;
      info.load_op = SDL_GPU_LOADOP_LOAD;
      info.filter = SDL_GPU_FILTER_NEAREST;
      SDL_BlitGPUTexture(command, &info);
    }
    return SDL_SubmitGPUCommandBuffer(command);
  }

  Device& device;
  SDL_GPUTextureRegion source{};
  SDL_GPUCommandBuffer* command = nullptr;
  SDL_GPUTexture* swapchain = nullptr;
  Uint32 sw = 0, sh = 0;
};

namespace {
std::unexpected<std::string> CancelFailedFrame(PresentationCommands& commands,
                                               std::string error) {
  if (!commands.Cancel()) {
    error += std::string("; SDL_CancelGPUCommandBuffer: ") + SDL_GetError();
  }
  return std::unexpected(error);
}

PresentationResult SubmitFrame(PresentationCommands& commands, bool upload,
                               float aspect, const SwapchainClearColor* clear) {
  if (!commands.AcquireCommand()) {
    return std::unexpected(std::string("SDL_AcquireGPUCommandBuffer: ") +
                           SDL_GetError());
  }
  if (upload && !commands.UploadImage()) {
    return CancelFailedFrame(
        commands, std::string("SDL_BeginGPUCopyPass: ") + SDL_GetError());
  }
  bool available = false;
  if (!commands.AcquireSwapchain(available)) {
    return CancelFailedFrame(
        commands, std::string("SDL_WaitAndAcquireGPUSwapchainTexture: ") +
                      SDL_GetError());
  }
  // SDL forbids cancellation after acquiring a texture. Even a minimized
  // window must submit the command buffer before it can count as a skip.
  std::string error;
  if (available) {
    if (!(clear ? commands.Clear(*clear) : commands.Blit(aspect))) {
      error = std::string("SDL_BeginGPURenderPass: ") + SDL_GetError();
    }
  }
  if (!commands.Submit()) {
    if (!error.empty()) error += "; ";
    error += std::string("SDL_SubmitGPUCommandBuffer: ") + SDL_GetError();
  }
  if (!error.empty()) return std::unexpected(error);
  return available ? Presentation::kPresented
                   : Presentation::kTemporarilyUnavailable;
}
}  // namespace

PresentationResult Device::PresentImage(const u32* rgba, i32 width, i32 height,
                                        float aspect) {
  const auto bytes = FrameByteCount(width, height);
  if (!rgba || !bytes || !std::isfinite(aspect) || aspect <= 0) {
    return std::unexpected("invalid image or presentation aspect");
  }
  SdlCommands sdl(*this);
  PresentationCommands& commands = commands_ ? *commands_ : sdl;
  if (auto ready = commands.PrepareImage(width, height, *bytes); !ready) {
    return std::unexpected(ready.error());
  }
  void* map = commands.MapUpload();
  if (!map) {
    return std::unexpected(std::string("SDL_MapGPUTransferBuffer: ") +
                           SDL_GetError());
  }
  SDL_memcpy(map, rgba, *bytes);
  commands.UnmapUpload();
  return SubmitFrame(commands, true, aspect, nullptr);
}

PresentationResult Device::PresentClear(const SwapchainClearColor& color) {
  if (!commands_ && !m_device_) {
    return std::unexpected("clear presentation requires a device");
  }
  SdlCommands sdl(*this);
  return SubmitFrame(commands_ ? *commands_ : sdl, false, kDefaultDisplayAspect,
                     &color);
}

NativeRenderer& Device::Native() {
  if (!m_native_) {
    throw std::logic_error(
        "native renderer requested before device initialization");
  }
  return *m_native_;
}

PresentationResult Device::PresentNative(NativeTargetHandle target,
                                         float aspect, u32 vertical_inset) {
  if (!std::isfinite(aspect) || aspect <= 0) {
    return std::unexpected("invalid native presentation aspect");
  }
  SdlCommands sdl(*this);
  PresentationCommands& commands = commands_ ? *commands_ : sdl;
  if (auto ready = commands.PrepareNative(target, vertical_inset); !ready) {
    return std::unexpected(ready.error());
  }
  return SubmitFrame(commands, false, aspect, nullptr);
}

Presentation RequirePresentation(const PresentationResult& result) {
  if (!result) {
    throw std::runtime_error("presentation failed: " + result.error());
  }
  return *result;
}

Presentation PresentedFrame::Present(Device& gpu, bool enabled) const {
  if (!enabled) return RequirePresentation(gpu.PresentClear({}));
  if (native) {
    return RequirePresentation(
        gpu.PresentNative(*native, aspect, vertical_inset));
  }
  return RequirePresentation(
      gpu.PresentImage(pixels.data(), width, height, aspect));
}

const char* Device::BackendName() const {
  return m_device_ ? SDL_GetGPUDeviceDriver(m_device_) : "none";
}

}  // namespace VS::Render
