#include "Render/NativeRenderer.hpp"

#include <SDL3/SDL.h>
#include <SDL3_shadercross/SDL_shadercross.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Render/NativeRendererShaders.hpp"
#include "Render/NativeTextLayout.hpp"

namespace VS::Render {
namespace {

constexpr std::uint32_t kMaximumDimension = 16384;
constexpr float kMaximumCoordinate = 1048576.0f;
constexpr std::uint32_t kPixelBytes = 4;
constexpr std::uint32_t kByteMask = 255;
constexpr unsigned kAlphaShift = 24;
constexpr unsigned kGreenShift = 8;
constexpr unsigned kBlueShift = 16;
constexpr unsigned kColorPrecisionShift =
    // NOLINTNEXTLINE(whitespace/indent_namespace): continued initializer.
    Content::kEditorChannelBits - Content::kChannelBits;
constexpr std::uint32_t kRgbMask = (1U << kAlphaShift) - 1;
constexpr std::uint32_t kMarkedAlpha = 128;
constexpr std::uint32_t kIndexedTexture = 2;
constexpr std::uint32_t kHdGlyph = 4;
constexpr double kHalfPixel = 0.5;
constexpr std::uint32_t kMinimumVertexBytes = 4096;
constexpr std::size_t kLineEndpoints = 2;
constexpr float kLineShaderSelector = -2.0f;
constexpr float kSecondProjectedTriangle = -3.0f;
constexpr std::size_t kTriangleCorners = 3;
constexpr std::size_t kQuadCorners = 4;
constexpr std::size_t kColorComponents = 3;
constexpr std::size_t kWeightedUvComponents = 3;
constexpr std::size_t kMaterialUniformBytes = 192;
constexpr std::uint32_t kFullOpacity = 1U << 16;
constexpr std::array<std::size_t, 6> kQuadIndices{0, 1, 2, 1, 2, 3};
constexpr auto kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

std::atomic<std::uint64_t> nextResource{1};
NativeRenderer* liveRenderer = nullptr;

template <class T, auto Release>
struct GpuDeleter {
  SDL_GPUDevice* device = nullptr;
  void operator()(T* value) const noexcept {
    if (value != nullptr) Release(device, value);
  }
};

template <class T, auto Release>
using Gpu = std::unique_ptr<T, GpuDeleter<T, Release>>;
using Texture = Gpu<SDL_GPUTexture, SDL_ReleaseGPUTexture>;
using Transfer = Gpu<SDL_GPUTransferBuffer, SDL_ReleaseGPUTransferBuffer>;
using Buffer = Gpu<SDL_GPUBuffer, SDL_ReleaseGPUBuffer>;
using Shader = Gpu<SDL_GPUShader, SDL_ReleaseGPUShader>;
using Pipeline = Gpu<SDL_GPUGraphicsPipeline, SDL_ReleaseGPUGraphicsPipeline>;
using Sampler = Gpu<SDL_GPUSampler, SDL_ReleaseGPUSampler>;
using Fence = Gpu<SDL_GPUFence, SDL_ReleaseGPUFence>;
using SelectedFrame = std::optional<NativePresentation>;

std::string SdlError(std::string_view operation) {
  return std::format("native renderer {}: {}", operation, SDL_GetError());
}

std::expected<std::uint32_t, std::string> ByteCount(NativeExtent size) {
  if (size.width == 0 || size.height == 0 || size.width > kMaximumDimension ||
      size.height > kMaximumDimension) {
    return std::unexpected(
        std::format("native image extent {}x{} is outside 1..{}", size.width,
                    size.height, kMaximumDimension));
  }
  const auto bytes = std::uint64_t{size.width} * size.height * kPixelBytes;
  if (bytes > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(
        "native image byte count exceeds the GPU transfer range");
  }
  return static_cast<std::uint32_t>(bytes);
}

bool Contains(NativeExtent size, NativeRect area) {
  return area.width != 0 && area.height != 0 && area.x < size.width &&
         area.y < size.height && area.width <= size.width - area.x &&
         area.height <= size.height - area.y;
}

NativeRect Whole(NativeExtent size) { return {0, 0, size.width, size.height}; }

template <class Handle>
Handle NewHandle() {
  auto value = nextResource.load();
  while (value != std::numeric_limits<std::uint64_t>::max()) {
    if (nextResource.compare_exchange_weak(value, value + 1)) {
      return static_cast<Handle>(value);
    }
  }
  throw std::overflow_error("native renderer resource identities exhausted");
}

std::expected<Texture, std::string> MakeTexture(SDL_GPUDevice* device,
                                                NativeExtent size,
                                                bool target) {
  if (auto bytes = ByteCount(size); !bytes) {
    return std::unexpected(bytes.error());
  }
  SDL_GPUTextureCreateInfo info{};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = kColorFormat;
  info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER |
               (target ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
  info.width = size.width;
  info.height = size.height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  Texture texture{SDL_CreateGPUTexture(device, &info), {device}};
  if (!texture) return std::unexpected(SdlError("create texture"));
  return texture;
}

std::expected<Transfer, std::string> MakeTransfer(
    SDL_GPUDevice* device, std::uint32_t bytes,
    SDL_GPUTransferBufferUsage usage) {
  const SDL_GPUTransferBufferCreateInfo info{
      .usage = usage, .size = bytes, .props = 0};
  Transfer transfer{SDL_CreateGPUTransferBuffer(device, &info), {device}};
  if (!transfer) return std::unexpected(SdlError("create transfer buffer"));
  return transfer;
}

std::expected<std::vector<std::uint32_t>, std::string> EncodeUpload(
    const NativeTextureUpload& upload) {
  const auto bytes = ByteCount(upload.size);
  if (!bytes) return std::unexpected(bytes.error());
  const auto count = *bytes / kPixelBytes;
  if (upload.rgba.size() != count ||
      (!upload.blend_mask.empty() && upload.blend_mask.size() != count)) {
    return std::unexpected(
        "native texture pixels or blend mask do not match its extent");
  }
  std::vector<std::uint32_t> pixels(upload.rgba.begin(), upload.rgba.end());
  for (std::size_t at = 0; at < pixels.size(); ++at) {
    const auto alpha = pixels[at] >> kAlphaShift;
    if (alpha != 0 && alpha != kByteMask) {
      return std::unexpected(
          "native base texture requires opaque or transparent coverage");
    }
    if (alpha == 0) {
      pixels[at] = 0;
    } else if (!upload.blend_mask.empty() && upload.blend_mask[at] != 0) {
      pixels[at] = (pixels[at] & kRgbMask) | (kMarkedAlpha << kAlphaShift);
    }
  }
  return pixels;
}

std::expected<void, std::string> Upload(SDL_GPUDevice* device,
                                        SDL_GPUTexture* texture,
                                        NativeExtent size,
                                        std::span<const std::uint32_t> pixels) {
  const auto bytes = ByteCount(size);
  if (!bytes) return std::unexpected(bytes.error());
  auto transfer =
      MakeTransfer(device, *bytes, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
  if (!transfer) return std::unexpected(transfer.error());
  void* destination = SDL_MapGPUTransferBuffer(device, transfer->get(), false);
  if (destination == nullptr) {
    return std::unexpected(SdlError("map texture upload"));
  }
  std::memcpy(destination, pixels.data(), *bytes);
  SDL_UnmapGPUTransferBuffer(device, transfer->get());
  auto* command = SDL_AcquireGPUCommandBuffer(device);
  if (command == nullptr) {
    return std::unexpected(SdlError("acquire texture upload"));
  }
  auto* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(SdlError("begin texture upload"));
  }
  const SDL_GPUTextureTransferInfo source{.transfer_buffer = transfer->get(),
                                          .offset = 0,
                                          .pixels_per_row = size.width,
                                          .rows_per_layer = size.height};
  const SDL_GPUTextureRegion target{.texture = texture,
                                    .mip_level = 0,
                                    .layer = 0,
                                    .x = 0,
                                    .y = 0,
                                    .z = 0,
                                    .w = size.width,
                                    .h = size.height,
                                    .d = 1};
  SDL_UploadToGPUTexture(copy, &source, &target, false);
  SDL_EndGPUCopyPass(copy);
  if (!SDL_SubmitGPUCommandBuffer(command)) {
    return std::unexpected(SdlError("submit texture upload"));
  }
  return {};
}

struct CompilerScope {
  bool ready = SDL_ShaderCross_Init();
  ~CompilerScope() {
    if (ready) SDL_ShaderCross_Quit();
  }
};

std::expected<Shader, std::string> Compile(SDL_GPUDevice* device,
                                           const char* source,
                                           SDL_ShaderCross_ShaderStage stage) {
  const SDL_ShaderCross_HLSL_Info hlsl{.source = source,
                                       .entrypoint = "main",
                                       .include_dir = nullptr,
                                       .defines = nullptr,
                                       .shader_stage = stage,
                                       .props = 0};
  std::size_t size = 0;
  const std::unique_ptr<void, decltype(&SDL_free)> bytecode{
      SDL_ShaderCross_CompileSPIRVFromHLSL(&hlsl, &size), SDL_free};
  if (!bytecode) return std::unexpected(SdlError("compile HLSL"));
  const auto* bytes = static_cast<const Uint8*>(bytecode.get());
  const std::unique_ptr<SDL_ShaderCross_GraphicsShaderMetadata,
                        decltype(&SDL_free)>
      metadata{SDL_ShaderCross_ReflectGraphicsSPIRV(bytes, size, 0), SDL_free};
  if (!metadata) return std::unexpected(SdlError("reflect shader"));
  const SDL_ShaderCross_SPIRV_Info spirv{.bytecode = bytes,
                                         .bytecode_size = size,
                                         .entrypoint = "main",
                                         .shader_stage = stage,
                                         .props = 0};
  Shader shader{SDL_ShaderCross_CompileGraphicsShaderFromSPIRV(
                    device, &spirv, &metadata->resource_info, 0),
                {device}};
  if (!shader) return std::unexpected(SdlError("create shader"));
  return shader;
}

struct GpuVertex {
  std::array<float, 2> position{};
  std::array<float, kWeightedUvComponents> uv{};
  std::array<float, kColorComponents> color{};
  float triangle = -1;
};

std::expected<Pipeline, std::string> MakePipeline(
    SDL_GPUDevice* device, const char* filter = nullptr,
    SDL_GPUTextureFormat format = kColorFormat) {
  const CompilerScope compiler;
  if (!compiler.ready) {
    return std::unexpected(SdlError("initialize shadercross"));
  }
  auto vertex = Compile(
      device, filter ? native_shaders::kScreenVertex : native_shaders::kVertex,
      SDL_SHADERCROSS_SHADERSTAGE_VERTEX);
  if (!vertex) return std::unexpected(vertex.error());
  auto fragment = Compile(device, filter ? filter : native_shaders::kFragment,
                          SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT);
  if (!fragment) return std::unexpected(fragment.error());
  const SDL_GPUVertexBufferDescription buffer{
      .slot = 0,
      .pitch = sizeof(GpuVertex),
      .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
      .instance_step_rate = 0};
  const std::array attributes{
      SDL_GPUVertexAttribute{.location = 0,
                             .buffer_slot = 0,
                             .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
                             .offset = offsetof(GpuVertex, position)},
      SDL_GPUVertexAttribute{.location = 1,
                             .buffer_slot = 0,
                             .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                             .offset = offsetof(GpuVertex, uv)},
      SDL_GPUVertexAttribute{.location = 2,
                             .buffer_slot = 0,
                             .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
                             .offset = offsetof(GpuVertex, color)}};
  SDL_GPUColorTargetDescription target{};
  target.format = format;
  SDL_GPUGraphicsPipelineCreateInfo info{};
  info.vertex_shader = vertex->get();
  info.fragment_shader = fragment->get();
  if (!filter) {
    info.vertex_input_state = {
        .vertex_buffer_descriptions = &buffer,
        .num_vertex_buffers = 1,
        .vertex_attributes = attributes.data(),
        .num_vertex_attributes = static_cast<Uint32>(attributes.size())};
  }
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  info.target_info.color_target_descriptions = &target;
  info.target_info.num_color_targets = 1;
  Pipeline pipeline{SDL_CreateGPUGraphicsPipeline(device, &info), {device}};
  if (!pipeline) return std::unexpected(SdlError("create graphics pipeline"));
  return pipeline;
}

std::expected<Sampler, std::string> MakeSampler(
    SDL_GPUDevice* device, SDL_GPUFilter filter = SDL_GPU_FILTER_NEAREST) {
  SDL_GPUSamplerCreateInfo info{};
  info.min_filter = filter;
  info.mag_filter = filter;
  info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  Sampler sampler{SDL_CreateGPUSampler(device, &info), {device}};
  if (!sampler) return std::unexpected(SdlError("create sampler"));
  return sampler;
}

struct ScreenPass {
  SDL_GPUTexture* source;
  SDL_GPUTexture* destination;
  NativeRect area;
  NativeRect crop{};
};

bool DrawScreenPass(SDL_GPUCommandBuffer* command, const Pipeline& pipeline,
                    const Sampler& sampler, const ScreenPass& screen) {
  SDL_GPUColorTargetInfo target{};
  target.texture = screen.destination;
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.store_op = SDL_GPU_STOREOP_STORE;
  target.clear_color = {0, 0, 0, 1};
  auto* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
  if (!pass) return false;
  const auto region = [](NativeRect rect) {
    return std::array{static_cast<float>(rect.x), static_cast<float>(rect.y),
                      static_cast<float>(rect.width),
                      static_cast<float>(rect.height)};
  };
  const std::array uniforms{region(screen.area), region(screen.crop)};
  const auto& area = uniforms.front();
  const SDL_GPUViewport view{area[0], area[1], area[2], area[3], 0, 1};
  SDL_SetGPUViewport(pass, &view);
  const SDL_Rect scissor{static_cast<int>(screen.area.x),
                         static_cast<int>(screen.area.y),
                         static_cast<int>(screen.area.width),
                         static_cast<int>(screen.area.height)};
  SDL_SetGPUScissor(pass, &scissor);
  SDL_BindGPUGraphicsPipeline(pass, pipeline.get());
  const SDL_GPUTextureSamplerBinding binding{screen.source, sampler.get()};
  SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
  SDL_PushGPUFragmentUniformData(command, 0, uniforms.data(), sizeof(uniforms));
  SDL_DrawGPUPrimitives(pass, kTriangleCorners, 1, 0, 0);
  SDL_EndGPURenderPass(pass);
  return true;
}

SDL_FColor ClearColor(NativeColor color) {
  const auto channel = [](std::uint8_t value) {
    const auto five = static_cast<std::uint8_t>(value >> kColorPrecisionShift);
    return static_cast<float>(Content::ExpandChannel(five)) /
           static_cast<float>(kByteMask);
  };
  return {channel(color.red), channel(color.green), channel(color.blue), 1};
}

std::expected<void, std::string> InitializeTarget(SDL_GPUDevice* device,
                                                  SDL_GPUTexture* texture) {
  auto* command = SDL_AcquireGPUCommandBuffer(device);
  if (command == nullptr) {
    return std::unexpected(SdlError("acquire target initialization"));
  }
  SDL_GPUColorTargetInfo target{};
  target.texture = texture;
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.store_op = SDL_GPU_STOREOP_STORE;
  target.clear_color = {0, 0, 0, 1};
  auto* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
  if (pass == nullptr) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(SdlError("initialize target"));
  }
  SDL_EndGPURenderPass(pass);
  if (!SDL_SubmitGPUCommandBuffer(command)) {
    return std::unexpected(SdlError("submit target initialization"));
  }
  return {};
}

struct TextureResource {
  Texture texture{};
  NativeExtent size{};
};

struct TargetResource {
  NativeTargetDescription description{};
  NativeExtent base_pixels{};
  Texture texture{};
  Texture previous{};
  std::uint64_t history_epoch = 1;
};

std::expected<TargetResource, std::string> AllocateTarget(
    SDL_GPUDevice* device, NativeTargetDescription description,
    std::uint32_t scale) {
  if (auto bytes = ByteCount(description.logical); !bytes) {
    return std::unexpected(bytes.error());
  }
  const auto base = description.pixels;
  if (std::uint64_t{base.width} * scale > kMaximumDimension ||
      std::uint64_t{base.height} * scale > kMaximumDimension) {
    return std::unexpected("scaled target exceeds the GPU dimension limit");
  }
  description.pixels = {base.width * scale, base.height * scale};
  auto texture = MakeTexture(device, description.pixels, true);
  if (!texture) return std::unexpected(texture.error());
  auto previous = MakeTexture(device, description.pixels, true);
  if (!previous) return std::unexpected(previous.error());
  return TargetResource{description, base, std::move(*texture),
                        std::move(*previous), 1};
}

void CarryPicture(SDL_GPUCommandBuffer* command, const TargetResource& source,
                  TargetResource& target) {
  SDL_GPUBlitInfo blit{};
  blit.source.texture = source.texture.get();
  blit.source.w = source.description.pixels.width;
  blit.source.h = source.description.pixels.height;
  blit.destination.texture = target.texture.get();
  blit.destination.w = target.description.pixels.width;
  blit.destination.h = target.description.pixels.height;
  blit.load_op = SDL_GPU_LOADOP_CLEAR;
  blit.clear_color = {0, 0, 0, 1};
  blit.filter = SDL_GPU_FILTER_NEAREST;
  SDL_BlitGPUTexture(command, &blit);
  target.history_epoch = source.history_epoch + 1;
}

struct Draw {
  NativeMaterialHandle material = NativeMaterialHandle::kNone;
  NativeSortKey key{};
  NativeRect viewport{};
  NativeRect clip{};
  std::array<NativeVertex, kQuadCorners> vertices{};
  std::size_t count = 0;
  bool rectangle = false;
  NativeSurface surface = NativeSurface::kArtwork;
  bool split = false;
  std::optional<NativeRect> snapshot = std::nullopt;
};

struct PendingFrame {
  NativeTargetHandle target = NativeTargetHandle::kNone;
  NativeFrameOptions options{};
  NativeRect viewport{};
  NativeRect clip{};
  std::vector<Draw> draws{};
};

struct MaterialUniforms {
  std::uint32_t textured = 0;
  std::uint32_t raw_texture = 0;
  std::uint32_t translucent = 0;
  std::uint32_t blend = 0;
  std::uint32_t blend_all = 0;
  std::uint32_t dither = 0;
  std::array<std::uint32_t, 2> image_size{};
  std::array<float, 2> target_size{};
  std::array<std::int32_t, 2> origin{};
  std::array<std::array<std::int32_t, kQuadCorners>, kQuadCorners> corners{};
  std::array<std::array<std::int32_t, kQuadCorners>, kQuadCorners> tints{};
  std::int32_t opacity = -1;
  std::uint32_t dither_origin_x = 0;
  std::uint32_t edge_mask = 0;
  std::uint32_t taps = 0;
};
static_assert(sizeof(MaterialUniforms) == kMaterialUniformBytes);

// At unit scale integer vertices have exact pixel weights. Bound the signed
// shader numerator by (max attribute + 1/2) * the bounding rectangle area.
constexpr float kMaxSpan = 1024;
bool IntegralDraw(const Draw& draw) {
  constexpr float kMaxTexel = 2047;
  auto left = draw.vertices.front().x, right = left;
  auto top = draw.vertices.front().y, bottom = top;
  for (const auto& v : std::span(draw.vertices).first(draw.count)) {
    if (std::trunc(v.x) != v.x || std::trunc(v.y) != v.y ||
        std::trunc(v.u) != v.u || std::trunc(v.v) != v.v || v.u < 0 ||
        v.u > kMaxTexel || v.v < 0 || v.v > kMaxTexel) {
      return false;
    }
    left = std::min(left, v.x);
    right = std::max(right, v.x);
    top = std::min(top, v.y);
    bottom = std::max(bottom, v.y);
  }
  return right - left <= kMaxSpan && bottom - top <= kMaxSpan;
}

void AlignSpriteTexels(Draw& draw, const NativeRect& view,
                       NativeExtent logical) {
  if (!draw.rectangle ||
      (logical.width == view.width && logical.height == view.height)) {
    return;
  }
  const auto& [tl, tr, bl, br] = draw.vertices;
  if (tl.u != bl.u || tr.u != br.u || tl.v != tr.v || bl.v != br.v ||
      std::trunc(tl.u) != tl.u || std::trunc(tl.v) != tl.v) {
    return;
  }
  const float u = tr.u - tl.u;
  const float v = bl.v - tl.v;
  if (std::abs(u) != tr.x - tl.x || std::abs(v) != bl.y - tl.y) return;
  // At a reduced scale of n/d, samples visit n phases per texel, not n/d.
  // Centre those phases inside the half-open atlas cell, including flips.
  const auto bias = [](std::uint32_t pixels, std::uint32_t units) {
    return static_cast<float>(kHalfPixel) *
           (1.0f - static_cast<float>(std::gcd(pixels, units)) /
                       static_cast<float>(pixels));
  };
  const float dx = bias(view.width, logical.width);
  const float dy = bias(view.height, logical.height);
  for (auto& vertex : draw.vertices) {
    vertex.u -= std::copysign(dx, u);
    vertex.v -= std::copysign(dy, v);
  }
}

GpuVertex VertexOf(const NativeVertex& value, NativeColor color, float triangle,
                   bool perspective = false) {
  const float weight = perspective ? 1.0f / value.view_depth : 1.0f;
  return {
      .position = {value.x, value.y},
      .uv = {value.u * weight, value.v * weight, weight},
      .color = {static_cast<float>(color.red), static_cast<float>(color.green),
                static_cast<float>(color.blue)},
      .triangle = triangle};
}

bool Finite(const NativeVertex& vertex) {
  if (vertex.view_depth != 0 &&
      !(vertex.view_depth >= 1 && vertex.view_depth <= UINT16_MAX)) {
    return false;
  }
  for (const float value : {vertex.x, vertex.y, vertex.u, vertex.v}) {
    if (!std::isfinite(value) || std::abs(value) > kMaximumCoordinate) {
      return false;
    }
  }
  return true;
}

std::expected<std::array<NativeVertex, kQuadCorners>, std::string> GlyphQuad(
    const PlacedTextGlyph& glyph, NativeExtent atlas, double x, double y,
    TextModulation modulation) {
  const auto& source = glyph.source;
  if (source.x < 0 || source.y < 0 || source.width <= 0 || source.height <= 0 ||
      !Contains(atlas, {static_cast<std::uint32_t>(source.x),
                        static_cast<std::uint32_t>(source.y),
                        static_cast<std::uint32_t>(source.width),
                        static_cast<std::uint32_t>(source.height)})) {
    return std::unexpected("native text: glyph outside its atlas");
  }
  const double left = x + glyph.x, top = y + glyph.y;
  const double right = left + glyph.width, bottom = top + glyph.height;
  for (const auto value : {left, top, right, bottom}) {
    if (!std::isfinite(value) || std::abs(value) > kMaximumCoordinate) {
      return std::unexpected("native text: invalid glyph coordinates");
    }
  }
  const float x0 = static_cast<float>(left), y0 = static_cast<float>(top);
  const float x1 = static_cast<float>(right), y1 = static_cast<float>(bottom);
  if (x1 <= x0 || y1 <= y0) {
    return std::unexpected("native text: empty glyph rectangle");
  }
  const float u = static_cast<float>(source.x) - 0.5f;
  const float v = static_cast<float>(source.y) - 0.5f;
  const float u1 = u + static_cast<float>(source.width);
  const float v1 = v + static_cast<float>(source.height);
  const auto gray = [](std::uint8_t level) {
    return NativeColor{level, level, level};
  };
  return std::array<NativeVertex, kQuadCorners>{
      {{x0, y0, u, v, gray(modulation.top)},
       {x1, y0, u1, v, gray(modulation.top)},
       {x0, y1, u, v1, gray(modulation.bottom)},
       {x1, y1, u1, v1, gray(modulation.bottom)}}};
}

// Rasterize a line's inclusive bounds and let the shader keep the exact
// major-axis samples. Hardware line primitives can omit the last endpoint.
std::array<NativeVertex, kQuadCorners> LineBounds(const Draw& draw) {
  const auto& a = draw.vertices[0];
  const auto& b = draw.vertices[1];
  const auto x = std::min(a.x, b.x) - 0.5f;
  const auto y = std::min(a.y, b.y) - 0.5f;
  const auto right = std::max(a.x, b.x) + 1;
  const auto bottom = std::max(a.y, b.y) + 1;
  return {{{x, y}, {right, y}, {x, bottom}, {right, bottom}}};
}

bool NeedsSecondSnapshot(const Draw& draw, NativeExtent logical) {
  if (draw.rectangle || draw.count != kQuadCorners) return false;
  // Opposite sides of the shared edge cannot double-blend. Keep the split
  // for clipped or nearly flat triangles where raster snapping can fold it.
  const auto& [a, b, c, d] = draw.vertices;
  for (const auto& v : draw.vertices) {
    if (v.x < 0 || v.y < 0 || v.x >= static_cast<float>(logical.width) ||
        v.y >= static_cast<float>(logical.height)) {
      return true;
    }
  }
  const double sx = static_cast<double>(draw.viewport.width) / logical.width;
  const double sy = static_cast<double>(draw.viewport.height) / logical.height;
  const double dx = (c.x - b.x) * sx;
  const double dy = (c.y - b.y) * sy;
  const auto side = [&](const NativeVertex& v) {
    const double x = (v.x - b.x) * sx;
    const double y = (v.y - b.y) * sy;
    const double area = dx * y - dy * x;
    constexpr double kSubpixelGuard = 0.125;
    const double guard = kSubpixelGuard * (std::abs(dx) + std::abs(dy) +
                                           std::abs(x) + std::abs(y) + 1);
    return area > guard ? 1 : area < -guard ? -1 : 0;
  };
  return side(a) * side(d) >= 0;
}

NativeRect DrawFootprint(const Draw& draw, NativeExtent logical) {
  // Include the vertex shader's half-pixel shift.
  // Round outwards so a scaled or fractional edge cannot sample stale pixels.
  const auto edge = [](float coordinate, std::uint32_t extent,
                       std::uint32_t size) {
    return std::clamp(
        kHalfPixel + static_cast<double>(coordinate) * extent / size, 0.0,
        static_cast<double>(extent));
  };
  const auto corners =
      draw.count == kLineEndpoints ? LineBounds(draw) : draw.vertices;
  const auto vertices = std::span(corners).first(
      draw.count == kTriangleCorners ? kTriangleCorners : kQuadCorners);
  const auto [left, right] =
      std::ranges::minmax(vertices, {}, &NativeVertex::x);
  const auto [top, bottom] =
      std::ranges::minmax(vertices, {}, &NativeVertex::y);
  const auto& view = draw.viewport;
  const auto& clip = draw.clip;
  const auto x0 =
      std::max(clip.x, view.x + static_cast<std::uint32_t>(
                                    edge(left.x, view.width, logical.width)));
  const auto y0 =
      std::max(clip.y, view.y + static_cast<std::uint32_t>(
                                    edge(top.y, view.height, logical.height)));
  const auto x1 = std::min(clip.x + clip.width,
                           view.x + static_cast<std::uint32_t>(std::ceil(edge(
                                        right.x, view.width, logical.width))));
  const auto y1 = std::min(
      clip.y + clip.height,
      view.y + static_cast<std::uint32_t>(
                   std::ceil(edge(bottom.y, view.height, logical.height))));
  if (x1 <= x0 || y1 <= y0) return {};
  return {x0, y0, x1 - x0, y1 - y0};
}

// Plan one destination copy for blends whose pixels are untouched by all
// intervening draws. Expand the copy at the first draw, never reorder draws.
class BlendBatch {
 public:
  void Prepare(Draw& draw, bool translucent, NativeExtent logical) {
    draw.snapshot.reset();
    if (size_ == writes_.size()) size_ = 0;
    if (!translucent && !size_) return;
    const auto area = DrawFootprint(draw, logical);
    if (!translucent) {
      writes_.at(size_++) = area;
      return;
    }
    draw.split = NeedsSecondSnapshot(draw, logical);
    if (!area.width || draw.split) {
      draw.snapshot = area;
      size_ = 0;
      return;
    }
    const auto overlaps = [area](NativeRect prior) {
      return area.x < prior.x + prior.width && prior.x < area.x + area.width &&
             area.y < prior.y + prior.height && prior.y < area.y + area.height;
    };
    if (!size_ ||
        std::ranges::any_of(std::span(writes_).first(size_), overlaps)) {
      size_ = 0;
      snapshot_ = &draw.snapshot.emplace(area);
    } else {
      auto& box = *snapshot_;
      const auto right = std::max(box.x + box.width, area.x + area.width);
      const auto bottom = std::max(box.y + box.height, area.y + area.height);
      box.x = std::min(box.x, area.x);
      box.y = std::min(box.y, area.y);
      box.width = right - box.x;
      box.height = bottom - box.y;
    }
    writes_.at(size_++) = area;
  }

 private:
  static constexpr std::size_t kBatchLimit = 32;
  std::array<NativeRect, kBatchLimit> writes_{};
  std::size_t size_ = 0;
  NativeRect* snapshot_ = nullptr;
};

std::expected<void, std::string> CopyTexture(SDL_GPUCommandBuffer* command,
                                             SDL_GPUTexture* source,
                                             SDL_GPUTexture* destination,
                                             NativeRect area,
                                             bool preserve_position = false) {
  auto* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) return std::unexpected(SdlError("begin target copy"));
  const SDL_GPUTextureLocation from{.texture = source,
                                    .mip_level = 0,
                                    .layer = 0,
                                    .x = area.x,
                                    .y = area.y,
                                    .z = 0};
  SDL_GPUTextureLocation to{};
  to.texture = destination;
  if (preserve_position) {
    to.x = area.x;
    to.y = area.y;
  }
  SDL_CopyGPUTextureToTexture(copy, &from, &to, area.width, area.height, 1,
                              false);
  SDL_EndGPUCopyPass(copy);
  return {};
}

}  // namespace

struct NativeRenderer::Impl {
  SDL_GPUDevice* device = nullptr;
  std::thread::id thread{};
  Pipeline pipeline{};
  Pipeline edges{};
  Pipeline crt{};
  Sampler linear{};
  unsigned anisotropy = 0;
  bool hd_text = false;
  Sampler sampler{};
  Texture blank{};
  Buffer vertices{};
  Transfer vertex_upload{};
  std::uint32_t vertex_capacity = 0;
  std::unordered_map<NativeTextureHandle, TextureResource> textures;
  std::unordered_map<NativeMaterialHandle, NativeMaterial> materials;
  std::unordered_map<NativeTargetHandle, TargetResource> targets;
  std::optional<PendingFrame> frame{};
  SelectedFrame presentation{};
  std::uint32_t resolution_scale = 1;
  InterfaceScale interface_scale = InterfaceScale::kOriginal;
  std::uint64_t serial = 0;

  std::expected<void, std::string> Ready() const {
    if (device == nullptr) {
      return std::unexpected("native renderer is not initialized");
    }
    if (thread != std::this_thread::get_id()) {
      return std::unexpected("native renderer used outside its owning thread");
    }
    return {};
  }

  std::expected<void, std::string> Idle() const {
    if (auto ready = Ready(); !ready) {
      return ready;
    }
    if (frame) {
      return std::unexpected("native resource change while a frame is open");
    }
    return {};
  }

  bool HdGlyph(const NativeMaterial& material) const {
    return hd_text && resolution_scale > 1 && material.variable_glyph;
  }

  std::expected<void, std::string> VertexBuffers(std::uint32_t bytes) {
    if (vertices && bytes <= vertex_capacity) return {};
    const auto capacity = std::max(bytes, kMinimumVertexBytes);
    const SDL_GPUBufferCreateInfo info{
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = capacity, .props = 0};
    Buffer buffer{SDL_CreateGPUBuffer(device, &info), {device}};
    if (!buffer) return std::unexpected(SdlError("create vertex buffer"));
    auto upload =
        MakeTransfer(device, capacity, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    if (!upload) return std::unexpected(upload.error());
    vertices = std::move(buffer);
    vertex_upload = std::move(*upload);
    vertex_capacity = capacity;
    return {};
  }

  std::vector<GpuVertex> PrepareVertices(PendingFrame& pending) {
    std::stable_sort(pending.draws.begin(), pending.draws.end(),
                     [](const Draw& left, const Draw& right) {
                       if (left.key.layer != right.key.layer) {
                         return left.key.layer < right.key.layer;
                       }
                       if (left.key.depth != right.key.depth) {
                         return left.key.depth > right.key.depth;
                       }
                       return left.key.sequence < right.key.sequence;
                     });
    std::vector<GpuVertex> result;
    result.reserve(pending.draws.size() * kQuadIndices.size());
    const auto logical = targets.at(pending.target).description.logical;
    BlendBatch blends;
    for (auto& draw : pending.draws) {
      const bool unit_scale = logical.width == draw.viewport.width &&
                              logical.height == draw.viewport.height;
      const auto& material = materials.at(draw.material);
      blends.Prepare(draw, material.translucent || HdGlyph(material), logical);
      if (draw.count == kLineEndpoints) {
        const auto bounds = LineBounds(draw);
        for (const auto index : kQuadIndices) {
          result.push_back(VertexOf(bounds.at(index), {}, kLineShaderSelector));
        }
        continue;
      }
      const auto vertices = std::span(draw.vertices).first(draw.count);
      const bool perspective =
          std::ranges::all_of(vertices,
                              [](const auto& v) { return v.view_depth > 0; }) &&
          std::ranges::any_of(vertices, [&](const auto& v) {
            return v.view_depth != vertices.front().view_depth;
          });
      const bool integral = unit_scale && !perspective && IntegralDraw(draw);
      const auto count = draw.count == kTriangleCorners ? kTriangleCorners
                                                        : kQuadIndices.size();
      for (std::size_t at = 0; at < count; ++at) {
        const auto index = kQuadIndices.at(at);
        const auto& vertex = draw.vertices[index];
        const auto color = material.shading == NativeShading::kFlat
                               ? draw.vertices[0].color
                               : vertex.color;
        const bool second = at >= kTriangleCorners;
        const float triangle =
            integral ? (second ? 1.0f : 0.0f)
                     : (second ? kSecondProjectedTriangle : -1.0f);
        result.push_back(VertexOf(vertex, color, triangle, perspective));
      }
    }
    return result;
  }

  SDL_GPURenderPass* BeginPass(SDL_GPUCommandBuffer* command,
                               TargetResource& target,
                               const PendingFrame& pending, bool first) {
    SDL_GPUColorTargetInfo color{};
    color.texture = target.texture.get();
    color.load_op = first && pending.options.clear ? SDL_GPU_LOADOP_CLEAR
                                                   : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    if (pending.options.clear) {
      color.clear_color = ClearColor(*pending.options.clear);
      if (pending.options.transparent_clear) color.clear_color.a = 0;
    }
    auto* pass = SDL_BeginGPURenderPass(command, &color, 1, nullptr);
    if (pass == nullptr) return nullptr;
    SDL_BindGPUGraphicsPipeline(pass, pipeline.get());
    static constexpr NativePalette kEmptyPalette{};
    SDL_PushGPUFragmentUniformData(command, 1, kEmptyPalette.data(),
                                   sizeof(kEmptyPalette));
    SetViewport(command, pass, target, pending.viewport);
    const SDL_GPUBufferBinding binding{.buffer = vertices.get(), .offset = 0};
    if (vertices) SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    return pass;
  }

  static void SetViewport(SDL_GPUCommandBuffer* command,
                          SDL_GPURenderPass* pass, const TargetResource& target,
                          NativeRect viewport) {
    const SDL_GPUViewport view{.x = static_cast<float>(viewport.x),
                               .y = static_cast<float>(viewport.y),
                               .w = static_cast<float>(viewport.width),
                               .h = static_cast<float>(viewport.height),
                               .min_depth = 0,
                               .max_depth = 1};
    SDL_SetGPUViewport(pass, &view);
    const std::array<float, 4> dimensions{
        static_cast<float>(target.description.logical.width),
        static_cast<float>(target.description.logical.height),
        static_cast<float>(viewport.width),
        static_cast<float>(viewport.height)};
    SDL_PushGPUVertexUniformData(command, 0, dimensions.data(),
                                 sizeof(dimensions));
  }

  void DrawItem(SDL_GPUCommandBuffer* command, SDL_GPURenderPass* pass,
                const TargetResource& target, const PendingFrame& pending,
                const Draw& draw, std::uint32_t first, std::uint32_t count) {
    const auto& viewport = pending.viewport;
    const SDL_Rect scissor{
        static_cast<int>(draw.clip.x), static_cast<int>(draw.clip.y),
        static_cast<int>(draw.clip.width), static_cast<int>(draw.clip.height)};
    SDL_SetGPUScissor(pass, &scissor);
    const auto& material = materials.at(draw.material);
    SDL_GPUTexture* texture = blank.get();
    NativeExtent size{1, 1};
    if (material.texture != NativeTextureHandle::kNone) {
      const auto& resource = textures.at(material.texture);
      texture = resource.texture.get();
      size = resource.size;
    }
    const bool glyph = HdGlyph(material);
    const std::array bindings{
        SDL_GPUTextureSamplerBinding{texture, sampler.get()},
        SDL_GPUTextureSamplerBinding{
            material.translucent || glyph ? target.previous.get() : blank.get(),
            sampler.get()}};
    SDL_BindGPUFragmentSamplers(pass, 0, bindings.data(),
                                static_cast<Uint32>(bindings.size()));
    if (material.palette) {
      SDL_PushGPUFragmentUniformData(command, 1, material.palette->data(),
                                     sizeof(NativePalette));
    }
    MaterialUniforms uniforms{
        .textured = material.palette ? kIndexedTexture
                    : material.texture != NativeTextureHandle::kNone ? 1U
                                                                     : 0U,
        .raw_texture = material.raw_texture ? 1U : 0U,
        .translucent = material.translucent ? 1U : 0U,
        .blend = static_cast<std::uint32_t>(material.blend),
        .blend_all =
            material.blend_coverage == NativeBlendCoverage::kAll ? 1U : 0U,
        .dither = material.dither ? 1U : 0U,
        .image_size = {size.width, size.height},
        .target_size = {static_cast<float>(target.description.pixels.width),
                        static_cast<float>(target.description.pixels.height)},
        .origin = {static_cast<std::int32_t>(viewport.x),
                   static_cast<std::int32_t>(viewport.y)},
        .opacity = material.opacity
                       ? static_cast<std::int32_t>(*material.opacity)
                       : -1,
        .dither_origin_x = pending.options.dither_origin_x,
        .edge_mask = edges && draw.surface != NativeSurface::kArtwork &&
                             !material.translucent
                         ? 1U
                         : 0U,
        .taps = draw.surface == NativeSurface::kRoom ? anisotropy : 0U};
    if (glyph) {
      uniforms.textured |= kHdGlyph;
    }
    for (std::size_t i = 0; i < draw.count; ++i) {
      const auto& vertex = draw.vertices.at(i);
      const auto color = material.shading == NativeShading::kFlat
                             ? draw.vertices.front().color
                             : vertex.color;
      uniforms.corners.at(i) = {static_cast<std::int32_t>(vertex.x),
                                static_cast<std::int32_t>(vertex.y),
                                static_cast<std::int32_t>(vertex.u),
                                static_cast<std::int32_t>(vertex.v)};
      uniforms.tints.at(i) = {color.red, color.green, color.blue, 0};
    }
    if (draw.count == kLineEndpoints) {
      const auto logical = target.description.logical;
      uniforms.corners[kLineEndpoints] = {
          static_cast<int>(logical.width), static_cast<int>(logical.height),
          static_cast<int>(viewport.width), static_cast<int>(viewport.height)};
      // Only lines have a spare fourth corner. Keep their exact endpoints
      // alongside the original integral samples for the scaled line shader.
      const auto& a = draw.vertices.front();
      const auto& b = draw.vertices[1];
      uniforms.corners.back() =
          std::bit_cast<std::array<std::int32_t, kQuadCorners>>(
              std::array{a.x, a.y, b.x, b.y});
    }
    SDL_PushGPUFragmentUniformData(command, 0, &uniforms, sizeof(uniforms));
    SDL_DrawGPUPrimitives(pass, count, 1, first, 0);
  }

  std::expected<std::uint32_t, std::string> DrawTriangles(
      SDL_GPUCommandBuffer* command, SDL_GPURenderPass*& pass,
      TargetResource& target, const PendingFrame& pending, const Draw& draw,
      std::uint32_t first) {
    const auto count = static_cast<std::uint32_t>(draw.count == kTriangleCorners
                                                      ? kTriangleCorners
                                                      : kQuadIndices.size());
    if (draw.snapshot && !draw.snapshot->width) return count;
    const auto batch =
        draw.split ? static_cast<std::uint32_t>(kTriangleCorners) : count;
    for (std::uint32_t offset = 0; offset < count; offset += batch) {
      if (draw.snapshot) {
        // A folded quad can cover a pixel twice. The next triangle must blend
        // with the previous triangle's result, not the pre-quad image.
        SDL_EndGPURenderPass(pass);
        pass = nullptr;
        if (auto copied =
                CopyTexture(command, target.texture.get(),
                            target.previous.get(), *draw.snapshot, true);
            !copied) {
          return std::unexpected(copied.error());
        }
        pass = BeginPass(command, target, pending, false);
        if (pass == nullptr) {
          return std::unexpected(SdlError("begin blended triangle"));
        }
      }
      DrawItem(command, pass, target, pending, draw, first + offset, batch);
    }
    return count;
  }
};

NativeRenderer::NativeRenderer() : impl_(std::make_unique<Impl>()) {}
NativeRenderer::~NativeRenderer() { Shutdown(); }

std::expected<void, std::string> NativeRenderer::Init(SDL_GPUDevice* device) {
  if (device == nullptr || impl_->device != nullptr) {
    return std::unexpected(
        "native renderer requires an unbound, valid GPU device");
  }
  auto pipeline = MakePipeline(device);
  if (!pipeline) return std::unexpected(pipeline.error());
  auto sampler = MakeSampler(device);
  if (!sampler) return std::unexpected(sampler.error());
  auto blank = MakeTexture(device, {1, 1}, false);
  if (!blank) return std::unexpected(blank.error());
  const std::array<std::uint32_t, 1> pixel{0xFFFFFFFFU};
  if (auto uploaded = Upload(device, blank->get(), {1, 1}, pixel); !uploaded) {
    return uploaded;
  }
  impl_->pipeline = std::move(*pipeline);
  impl_->sampler = std::move(*sampler);
  impl_->blank = std::move(*blank);
  impl_->device = device;
  impl_->thread = std::this_thread::get_id();
  return {};
}

void NativeRenderer::Shutdown() noexcept {
  if (impl_->device != nullptr && !SDL_WaitForGPUIdle(impl_->device)) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Native renderer shutdown wait: %s",
                 SDL_GetError());
  }
  impl_->frame.reset();
  impl_->presentation.reset();
  impl_->materials.clear();
  impl_->textures.clear();
  impl_->targets.clear();
  impl_->vertices.reset();
  impl_->vertex_upload.reset();
  impl_->blank.reset();
  impl_->edges.reset();
  impl_->crt.reset();
  impl_->linear.reset();
  impl_->anisotropy = 0;
  impl_->hd_text = false;
  impl_->sampler.reset();
  impl_->pipeline.reset();
  impl_->device = nullptr;
  impl_->resolution_scale = 1;
  impl_->interface_scale = InterfaceScale::kOriginal;
  impl_->vertex_capacity = 0;
}

std::expected<void, std::string> NativeRenderer::Reset() {
  if (auto ready = impl_->Ready(); !ready) {
    return ready;
  }
  if (!SDL_WaitForGPUIdle(impl_->device)) {
    return std::unexpected(SdlError("reset wait"));
  }
  AbortFrame();
  ClearPresentation();
  impl_->materials.clear();
  impl_->textures.clear();
  impl_->targets.clear();
  return {};
}

std::expected<NativeTextureHandle, std::string> NativeRenderer::CreateTexture(
    const NativeTextureUpload& upload) {
  if (auto idle = impl_->Idle(); !idle) {
    return std::unexpected(idle.error());
  }
  auto pixels = EncodeUpload(upload);
  if (!pixels) return std::unexpected(pixels.error());
  auto texture = MakeTexture(impl_->device, upload.size, false);
  if (!texture) return std::unexpected(texture.error());
  if (auto loaded = Upload(impl_->device, texture->get(), upload.size, *pixels);
      !loaded) {
    return std::unexpected(loaded.error());
  }
  const auto handle = NewHandle<NativeTextureHandle>();
  impl_->textures.emplace(handle,
                          TextureResource{std::move(*texture), upload.size});
  return handle;
}

std::expected<NativeTextureHandle, std::string> NativeRenderer::CreateTexture(
    const Content::NativeImage& image, std::uint32_t palette_row) {
  if (auto valid = Content::ValidateImage(image); !valid) {
    return std::unexpected(valid.error());
  }
  const bool indexed = Content::IsIndexed(image.depth);
  if ((indexed && palette_row >= image.palettes.size()) ||
      (!indexed && palette_row != 0)) {
    return std::unexpected("native texture palette row is outside its image");
  }
  const auto count = static_cast<std::size_t>(image.width) * image.height;
  std::vector<std::uint32_t> pixels;
  std::vector<std::uint8_t> mask;
  pixels.reserve(count);
  mask.reserve(count);
  for (std::size_t at = 0; at < count; ++at) {
    const auto word = indexed ? image.palettes[palette_row][image.indices[at]]
                              : image.texels[at];
    const auto color = Content::ColorOfWord(word);
    pixels.push_back(std::uint32_t{color.red} |
                     (std::uint32_t{color.green} << kGreenShift) |
                     (std::uint32_t{color.blue} << kBlueShift) |
                     (std::uint32_t{color.alpha} << kAlphaShift));
    mask.push_back((word & Content::kStpBit) != 0 ? 1 : 0);
  }
  return CreateTexture({{image.width, image.height}, pixels, mask});
}

std::expected<void, std::string> NativeRenderer::UpdateTexture(
    NativeTextureHandle handle, const NativeTextureUpload& upload) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  const auto found = impl_->textures.find(handle);
  if (found == impl_->textures.end()) {
    return std::unexpected("native texture handle is stale or foreign");
  }
  if (found->second.size != upload.size) {
    return std::unexpected("native texture update changes its extent");
  }
  auto pixels = EncodeUpload(upload);
  if (!pixels) return std::unexpected(pixels.error());
  auto replacement = MakeTexture(impl_->device, upload.size, false);
  if (!replacement) return std::unexpected(replacement.error());
  if (auto loaded =
          Upload(impl_->device, replacement->get(), upload.size, *pixels);
      !loaded) {
    return loaded;
  }
  found->second.texture = std::move(*replacement);
  return {};
}

std::expected<NativeMaterialHandle, std::string> NativeRenderer::CreateMaterial(
    const NativeMaterial& material) {
  if (auto idle = impl_->Idle(); !idle) {
    return std::unexpected(idle.error());
  }
  if (material.texture != NativeTextureHandle::kNone &&
      !impl_->textures.contains(material.texture)) {
    return std::unexpected("native material names a stale or foreign texture");
  }
  if ((material.palette || material.variable_glyph) &&
      material.texture == NativeTextureHandle::kNone) {
    return std::unexpected("native palette or glyph requires a texture");
  }
  if (material.opacity &&
      (!material.translucent || *material.opacity > kFullOpacity)) {
    return std::unexpected(
        "fixed opacity needs a translucent material and a weight in 0..65536");
  }
  if (material.blend == BlendMode::kCrossfade &&
      (!material.translucent || material.raw_texture || material.opacity ||
       material.dither)) {
    return std::unexpected(
        "crossfade requires undithered, modulated translucent artwork");
  }
  if (static_cast<unsigned>(material.blend) >
          static_cast<unsigned>(BlendMode::kCrossfade) ||
      static_cast<unsigned>(material.blend_coverage) >
          static_cast<unsigned>(NativeBlendCoverage::kAll) ||
      static_cast<unsigned>(material.shading) >
          static_cast<unsigned>(NativeShading::kGouraud)) {
    return std::unexpected(
        "native material has an unknown blend or shading rule");
  }
  const auto handle = NewHandle<NativeMaterialHandle>();
  impl_->materials.emplace(handle, material);
  return handle;
}

std::expected<void, std::string> NativeRenderer::SetAntialiasing(bool enabled) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (!enabled) {
    impl_->edges.reset();
  } else if (!impl_->edges) {
    auto pipeline = MakePipeline(impl_->device, native_shaders::kEdges);
    if (!pipeline) return std::unexpected(pipeline.error());
    impl_->edges = std::move(*pipeline);
  }
  return {};
}

bool NativeRenderer::Antialiasing() const noexcept {
  return impl_->edges != nullptr;
}

std::expected<void, std::string> NativeRenderer::SetHdText(bool enabled) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  impl_->hd_text = enabled;
  return {};
}

std::expected<void, std::string> NativeRenderer::SetAnisotropy(unsigned taps) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  constexpr unsigned kMaxTaps = 4;
  if (taps != 0 && taps != 2 && taps != kMaxTaps) {
    return std::unexpected("room sampling requires 0, 2 or 4 taps");
  }
  impl_->anisotropy = taps;
  return {};
}

std::expected<void, std::string> NativeRenderer::SetCrt(SDL_Window* window,
                                                        bool enabled) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (!enabled) {
    impl_->crt.reset();
    impl_->linear.reset();
  } else if (!impl_->crt) {
    auto pipeline =
        MakePipeline(impl_->device, native_shaders::kCrt,
                     SDL_GetGPUSwapchainTextureFormat(impl_->device, window));
    if (!pipeline) return std::unexpected(pipeline.error());
    auto sampler = MakeSampler(impl_->device, SDL_GPU_FILTER_LINEAR);
    if (!sampler) return std::unexpected(sampler.error());
    impl_->crt = std::move(*pipeline);
    impl_->linear = std::move(*sampler);
  }
  return {};
}

bool NativeRenderer::BlitCrt(SDL_GPUCommandBuffer* command,
                             SDL_GPUTexture* source, NativeRect crop,
                             SDL_GPUTexture* destination, NativeRect area,
                             bool linear) {
  return DrawScreenPass(command, impl_->crt,
                        linear ? impl_->linear : impl_->sampler,
                        {source, destination, area, crop});
}

std::uint32_t NativeRenderer::ResolutionScale() const noexcept {
  return impl_->resolution_scale;
}

NativeRect NativeRenderer::PhysicalRect(NativeRect base) const {
  const auto scale = ResolutionScale();
  if (!Contains({kMaximumDimension, kMaximumDimension}, base)) {
    throw std::invalid_argument("invalid scene rectangle");
  }
  return {base.x * scale, base.y * scale, base.width * scale,
          base.height * scale};
}

std::expected<void, std::string> NativeRenderer::SetInterfaceScale(
    InterfaceScale scale) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  impl_->interface_scale = scale;
  return {};
}

NativeRect NativeRenderer::InterfaceViewport(NativeRect field) const {
  if (impl_->interface_scale == InterfaceScale::kOriginal) return field;
  const auto inset = [this](std::uint32_t size) {
    constexpr unsigned kSafeInset = 32, kCompactInset = 16;
    return impl_->interface_scale == InterfaceScale::kSafe
               ? size / kSafeInset
               : size / kCompactInset;
  };
  const auto x = inset(field.width);
  const auto y = inset(field.height);
  return {field.x + x, field.y + y, field.width - 2 * x, field.height - 2 * y};
}

std::expected<void, std::string> NativeRenderer::SetResolutionScale(
    std::uint32_t scale) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  constexpr std::uint32_t kMaximumScale = 9;
  if (scale == 0 || scale > kMaximumScale) {
    return std::unexpected("resolution scale must be between 1 and 9");
  }
  if (scale == ResolutionScale()) return {};
  // Stage every swap partner, loading picture and live scene before the
  // first blit. No failure can publish only part of a resized scene.
  decltype(impl_->targets) next;
  for (const auto& [handle, target] : impl_->targets) {
    auto created = AllocateTarget(
        impl_->device, {target.base_pixels, target.description.logical}, scale);
    if (!created) return std::unexpected(created.error());
    next.emplace(handle, std::move(*created));
  }
  if (!next.empty()) {
    auto* command = SDL_AcquireGPUCommandBuffer(impl_->device);
    if (!command) return std::unexpected(SdlError("acquire scale change"));
    for (auto& [handle, target] : next) {
      CarryPicture(command, impl_->targets.at(handle), target);
    }
    if (!SDL_SubmitGPUCommandBuffer(command)) {
      return std::unexpected(SdlError("submit scale change"));
    }
    impl_->targets.swap(next);
  }
  impl_->resolution_scale = scale;
  return {};
}

std::expected<NativeTargetHandle, std::string> NativeRenderer::CreateTarget(
    const NativeTargetDescription& description) {
  if (auto idle = impl_->Idle(); !idle) {
    return std::unexpected(idle.error());
  }
  auto target = AllocateTarget(impl_->device, description, ResolutionScale());
  if (!target) return std::unexpected(target.error());
  if (auto cleared = InitializeTarget(impl_->device, target->texture.get());
      !cleared) {
    return std::unexpected(cleared.error());
  }
  const auto handle = NewHandle<NativeTargetHandle>();
  impl_->targets.emplace(handle, std::move(*target));
  return handle;
}

std::expected<void, std::string> NativeRenderer::DestroyTexture(
    NativeTextureHandle texture) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (impl_->textures.erase(texture) == 0) {
    return std::unexpected("native texture handle is stale or foreign");
  }
  return {};
}

std::expected<void, std::string> NativeRenderer::DestroyMaterial(
    NativeMaterialHandle material) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (impl_->materials.erase(material) == 0) {
    return std::unexpected("native material handle is stale or foreign");
  }
  return {};
}

std::expected<void, std::string> NativeRenderer::DestroyTarget(
    NativeTargetHandle target) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (impl_->presentation && impl_->presentation->target == target) {
    return std::unexpected("native target is still selected for presentation");
  }
  if (impl_->targets.erase(target) == 0) {
    return std::unexpected("native target handle is stale or foreign");
  }
  return {};
}

std::expected<void, std::string> NativeRenderer::BeginFrame(
    NativeTargetHandle target, const NativeFrameOptions& options) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  const auto found = impl_->targets.find(target);
  if (found == impl_->targets.end()) {
    return std::unexpected("native frame target is stale or foreign");
  }
  const auto size = found->second.description.pixels;
  const auto viewport = options.viewport.value_or(Whole(size));
  const auto clip = options.clip.value_or(Whole(size));
  if (!Contains(size, viewport) || !Contains(size, clip)) {
    return std::unexpected("native viewport or clip is outside its target");
  }
  impl_->frame = PendingFrame{target, options, viewport, clip, {}};
  return {};
}

std::expected<void, std::string> NativeRenderer::SetDrawViewport(
    NativeRect view) {
  if (auto ready = impl_->Ready(); !ready) {
    return ready;
  }
  if (!impl_->frame) return std::unexpected("draw viewport requires a frame");
  auto& frame = *impl_->frame;
  const auto size = impl_->targets.at(frame.target).description.pixels;
  if (!Contains(size, view)) {
    return std::unexpected("draw viewport outside target");
  }
  frame.viewport = frame.clip = view;
  return {};
}

std::expected<void, std::string> NativeRenderer::Submit(
    NativeMaterialHandle handle, std::span<const NativeVertex> vertices,
    NativeSortKey order, std::optional<NativeRect> clip,
    NativeSurface surface) {
  if (auto ready = impl_->Ready(); !ready) {
    return ready;
  }
  if (!impl_->frame) {
    return std::unexpected("native draw requires an open frame");
  }
  if (vertices.size() < kLineEndpoints || vertices.size() > kQuadCorners) {
    return std::unexpected("native draw requires two to four vertices");
  }
  if (!std::ranges::all_of(vertices, Finite)) {
    return std::unexpected("native draw has an invalid coordinate");
  }
  const auto found = impl_->materials.find(handle);
  if (found == impl_->materials.end()) {
    return std::unexpected("native draw material is stale or foreign");
  }
  const auto texture = found->second.texture;
  if (texture != NativeTextureHandle::kNone &&
      !impl_->textures.contains(texture)) {
    return std::unexpected("native draw material has a retired texture");
  }
  constexpr auto kMaximumDraws = std::numeric_limits<std::uint32_t>::max() /
                                 (sizeof(GpuVertex) * kQuadIndices.size());
  if (impl_->frame->draws.size() >= kMaximumDraws) {
    return std::unexpected("native frame exceeds GPU vertex capacity");
  }
  const auto bounds = impl_->frame->clip;
  const auto region = clip.value_or(bounds);
  if (region.x < bounds.x || region.y < bounds.y ||
      !Contains({bounds.width, bounds.height},
                {region.x - bounds.x, region.y - bounds.y, region.width,
                 region.height})) {
    return std::unexpected("native draw clip is outside its frame");
  }
  Draw draw{.material = handle,
            .key = order,
            .viewport = impl_->frame->viewport,
            .clip = region,
            .count = vertices.size(),
            .surface = surface};
  std::ranges::copy(vertices, draw.vertices.begin());
  if (draw.count == kLineEndpoints) {
    if (texture != NativeTextureHandle::kNone ||
        std::abs(vertices.front().x - vertices.back().x) > kMaxSpan ||
        std::abs(vertices.front().y - vertices.back().y) > kMaxSpan) {
      return std::unexpected(
          "native line needs bounded endpoints and no texture");
    }
    draw.rectangle = true;
  } else if (draw.count == kQuadCorners) {
    const auto& [tl, tr, bl, br] = draw.vertices;
    draw.rectangle = tl.x < tr.x && tl.y < bl.y && tl.y == tr.y &&
                     bl.y == br.y && tl.x == bl.x && tr.x == br.x;
    if (texture != NativeTextureHandle::kNone && tl.view_depth == 0) {
      const auto& frame = *impl_->frame;
      AlignSpriteTexels(draw, frame.viewport,
                        impl_->targets.at(frame.target).description.logical);
    }
  }
  impl_->frame->draws.push_back(draw);
  return {};
}

std::expected<void, std::string> NativeRenderer::SubmitText(
    const TextLayout& layout, int x, int y,
    std::span<const NativeMaterialHandle> palettes, NativeSortKey order,
    TextModulation modulation) {
  if (auto ready = impl_->Ready(); !ready) {
    return ready;
  }
  if (!impl_->frame) {
    return std::unexpected("native text requires an open frame");
  }
  // Layout and atlas rectangles use edges; the shaders use pixel and texel
  // centres. Offset both so scaling cannot sample the neighbouring glyph.
  const auto& frame = *impl_->frame;
  const auto logical = impl_->targets.at(frame.target).description.logical;
  const double origin_x = x - kHalfPixel * logical.width / frame.viewport.width;
  const double origin_y =
      y - kHalfPixel * logical.height / frame.viewport.height;
  const auto submit =
      [&](const PlacedTextGlyph& glyph) -> std::expected<void, std::string> {
    if (glyph.palette >= palettes.size()) {
      return std::unexpected("native text: missing palette binding");
    }
    const auto handle = palettes[glyph.palette];
    const auto material = impl_->materials.find(handle);
    if (material == impl_->materials.end()) {
      return std::unexpected("native text: stale or foreign material");
    }
    const auto atlas = impl_->textures.find(material->second.texture);
    if (atlas == impl_->textures.end()) {
      return std::unexpected("native text: missing or retired atlas");
    }
    const auto vertices =
        GlyphQuad(glyph, atlas->second.size, origin_x, origin_y, modulation);
    if (!vertices) return std::unexpected(vertices.error());
    return Submit(handle, *vertices, order);
  };
  auto& draws = impl_->frame->draws;
  const auto first = draws.size();
  for (const auto& glyph : layout.glyphs) {
    if (auto submitted = submit(glyph); !submitted) {
      draws.resize(first);
      return submitted;
    }
  }
  return {};
}

std::expected<NativeFrameReceipt, std::string> NativeRenderer::EndFrame() {
  if (auto ready = impl_->Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  if (!impl_->frame) return std::unexpected("native frame is not open");
  auto& frame = *impl_->frame;
  const auto vertices = impl_->PrepareVertices(frame);
  const auto bytes =
      static_cast<std::uint32_t>(vertices.size() * sizeof(GpuVertex));
  if (auto buffers = impl_->VertexBuffers(bytes); !buffers) {
    return std::unexpected(buffers.error());
  }
  void* mapped =
      SDL_MapGPUTransferBuffer(impl_->device, impl_->vertex_upload.get(), true);
  if (mapped == nullptr) return std::unexpected(SdlError("map vertices"));
  if (bytes != 0) std::memcpy(mapped, vertices.data(), bytes);
  SDL_UnmapGPUTransferBuffer(impl_->device, impl_->vertex_upload.get());
  auto* command = SDL_AcquireGPUCommandBuffer(impl_->device);
  if (command == nullptr) return std::unexpected(SdlError("acquire frame"));
  auto* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(SdlError("begin vertex upload"));
  }
  const SDL_GPUTransferBufferLocation source{impl_->vertex_upload.get(), 0};
  const SDL_GPUBufferRegion destination{impl_->vertices.get(), 0, bytes};
  if (bytes != 0) SDL_UploadToGPUBuffer(copy, &source, &destination, true);
  SDL_EndGPUCopyPass(copy);
  auto& target = impl_->targets.at(frame.target);
  auto* pass = impl_->BeginPass(command, target, frame, true);
  if (pass == nullptr) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(SdlError("begin frame"));
  }
  std::uint32_t first = 0;
  for (const auto& draw : frame.draws) {
    if (frame.viewport != draw.viewport) {
      frame.viewport = draw.viewport;
      impl_->SetViewport(command, pass, target, frame.viewport);
    }
    const auto drawn =
        impl_->DrawTriangles(command, pass, target, frame, draw, first);
    if (!drawn) {
      SDL_CancelGPUCommandBuffer(command);
      return std::unexpected(drawn.error());
    }
    first += *drawn;
  }
  SDL_EndGPURenderPass(pass);
  const bool resolve =
      impl_->edges && std::ranges::any_of(frame.draws, [](const auto& draw) {
        return draw.surface != NativeSurface::kArtwork;
      });
  if (resolve) {
    // Ordered blending is finished. Resolve into its scratch target rather
    // than copying over a texture just used as a blend input.
    const auto area = Whole(target.description.pixels);
    if (!DrawScreenPass(command, impl_->edges, impl_->sampler,
                        {target.texture.get(), target.previous.get(), area})) {
      auto error = SdlError("resolve geometry edges");
      SDL_CancelGPUCommandBuffer(command);
      return std::unexpected(std::move(error));
    }
  }
  if (!SDL_SubmitGPUCommandBuffer(command)) {
    return std::unexpected(SdlError("submit frame"));
  }
  if (resolve) std::swap(target.texture, target.previous);
  const NativeFrameReceipt receipt{frame.target, ++impl_->serial,
                                   target.history_epoch, frame.draws.size()};
  impl_->frame.reset();
  return receipt;
}

void NativeRenderer::AbortFrame() noexcept { impl_->frame.reset(); }
bool NativeRenderer::FrameOpen() const noexcept {
  return impl_->frame.has_value();
}

std::expected<NativePixels, std::string> NativeRenderer::Readback(
    NativeTargetHandle handle, std::optional<NativeRect> requested) {
  if (auto idle = impl_->Idle(); !idle) {
    return std::unexpected(idle.error());
  }
  const auto found = impl_->targets.find(handle);
  if (found == impl_->targets.end()) {
    return std::unexpected("native capture target is stale or foreign");
  }
  const auto area = requested.value_or(Whole(found->second.description.pixels));
  if (!Contains(found->second.description.pixels, area)) {
    return std::unexpected("native capture rectangle is outside its target");
  }
  const auto bytes = ByteCount({area.width, area.height});
  if (!bytes) return std::unexpected(bytes.error());
  auto transfer =
      MakeTransfer(impl_->device, *bytes, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
  if (!transfer) return std::unexpected(transfer.error());
  auto* command = SDL_AcquireGPUCommandBuffer(impl_->device);
  if (command == nullptr) return std::unexpected(SdlError("acquire capture"));
  auto* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(SdlError("begin capture"));
  }
  const SDL_GPUTextureRegion source{.texture = found->second.texture.get(),
                                    .mip_level = 0,
                                    .layer = 0,
                                    .x = area.x,
                                    .y = area.y,
                                    .z = 0,
                                    .w = area.width,
                                    .h = area.height,
                                    .d = 1};
  const SDL_GPUTextureTransferInfo destination{
      .transfer_buffer = transfer->get(),
      .offset = 0,
      .pixels_per_row = area.width,
      .rows_per_layer = area.height};
  SDL_DownloadFromGPUTexture(copy, &source, &destination);
  SDL_EndGPUCopyPass(copy);
  Fence fence{SDL_SubmitGPUCommandBufferAndAcquireFence(command),
              {impl_->device}};
  if (!fence) return std::unexpected(SdlError("submit capture"));
  SDL_GPUFence* const waited = fence.get();
  if (!SDL_WaitForGPUFences(impl_->device, true, &waited, 1)) {
    return std::unexpected(SdlError("wait for capture"));
  }
  NativePixels result{.size = {area.width, area.height},
                      .rgba = std::vector<std::uint32_t>(*bytes / kPixelBytes)};
  const void* mapped =
      SDL_MapGPUTransferBuffer(impl_->device, transfer->get(), false);
  if (mapped == nullptr) return std::unexpected(SdlError("map capture"));
  std::memcpy(result.rgba.data(), mapped, *bytes);
  SDL_UnmapGPUTransferBuffer(impl_->device, transfer->get());
  // A retained blend mark is coverage metadata, not display transparency.
  for (auto& pixel : result.rgba) {
    if ((pixel >> kAlphaShift) == kMarkedAlpha) {
      pixel |= kByteMask << kAlphaShift;
    }
  }
  return result;
}

std::expected<NativeTextureHandle, std::string> NativeRenderer::Capture(
    NativeTargetHandle handle, NativeRect area) {
  if (auto idle = impl_->Idle(); !idle) {
    return std::unexpected(idle.error());
  }
  const auto found = impl_->targets.find(handle);
  if (found == impl_->targets.end()) {
    return std::unexpected("native capture target is stale or foreign");
  }
  if (!Contains(found->second.description.pixels, area)) {
    return std::unexpected("native capture rectangle is outside its target");
  }
  auto texture = MakeTexture(impl_->device, {area.width, area.height}, false);
  if (!texture) return std::unexpected(texture.error());
  auto* command = SDL_AcquireGPUCommandBuffer(impl_->device);
  if (command == nullptr) {
    return std::unexpected(SdlError("acquire texture capture"));
  }
  if (auto copied = CopyTexture(command, found->second.texture.get(),
                                texture->get(), area);
      !copied) {
    SDL_CancelGPUCommandBuffer(command);
    return std::unexpected(copied.error());
  }
  if (!SDL_SubmitGPUCommandBuffer(command)) {
    return std::unexpected(SdlError("submit texture capture"));
  }
  const auto result = NewHandle<NativeTextureHandle>();
  impl_->textures.emplace(
      result, TextureResource{std::move(*texture), {area.width, area.height}});
  return result;
}

std::expected<void, std::string> NativeRenderer::Reconfigure(
    NativeTargetHandle& handle, const NativeTargetDescription& description) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  const auto found = impl_->targets.find(handle);
  if (found == impl_->targets.end()) {
    return std::unexpected("native reconfiguration target is stale or foreign");
  }
  if (found->second.base_pixels == description.pixels &&
      found->second.description.logical == description.logical) {
    return {};
  }
  const auto old = handle;
  auto replacement = CreateTarget(description);
  if (!replacement) return std::unexpected(replacement.error());
  const auto rollback = [&] { impl_->targets.erase(*replacement); };
  auto* command = SDL_AcquireGPUCommandBuffer(impl_->device);
  if (command == nullptr) {
    rollback();
    return std::unexpected(SdlError("acquire reconfiguration"));
  }
  CarryPicture(command, impl_->targets.at(old),
               impl_->targets.at(*replacement));
  if (!SDL_SubmitGPUCommandBuffer(command)) {
    rollback();
    return std::unexpected(SdlError("submit reconfiguration"));
  }
  if (impl_->presentation && impl_->presentation->target == old) {
    impl_->presentation->target = *replacement;
  }
  impl_->targets.erase(old);
  handle = *replacement;
  return {};
}

std::expected<NativeTargetDescription, std::string> NativeRenderer::Describe(
    NativeTargetHandle target) const {
  if (auto ready = impl_->Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const auto found = impl_->targets.find(target);
  if (found == impl_->targets.end()) {
    return std::unexpected("native target handle is stale or foreign");
  }
  return found->second.description;
}

std::expected<std::uint64_t, std::string> NativeRenderer::HistoryEpoch(
    NativeTargetHandle target) const {
  if (auto ready = impl_->Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const auto found = impl_->targets.find(target);
  if (found == impl_->targets.end()) {
    return std::unexpected("native target handle is stale or foreign");
  }
  return found->second.history_epoch;
}

std::expected<void, std::string> NativeRenderer::SelectPresentation(
    NativeTargetHandle target, bool enabled) {
  if (auto idle = impl_->Idle(); !idle) {
    return idle;
  }
  if (!impl_->targets.contains(target)) {
    return std::unexpected("native presentation target is stale or foreign");
  }
  impl_->presentation = NativePresentation{target, enabled};
  return {};
}

void NativeRenderer::ClearPresentation() noexcept {
  impl_->presentation.reset();
}
SelectedFrame NativeRenderer::Presentation() const noexcept {
  return impl_->presentation;
}
NativeResourceCounts NativeRenderer::Resources() const noexcept {
  return {impl_->textures.size(), impl_->materials.size(),
          impl_->targets.size()};
}
SDL_GPUTexture* NativeRenderer::PresentationTexture(
    NativeTargetHandle target) const {
  const auto found = impl_->targets.find(target);
  return found == impl_->targets.end() ? nullptr : found->second.texture.get();
}

ScopedNativeRenderer::ScopedNativeRenderer(NativeRenderer& renderer)
    : previous_(std::exchange(liveRenderer, &renderer)) {}
ScopedNativeRenderer::~ScopedNativeRenderer() { liveRenderer = previous_; }
NativeRenderer* LiveNativeRenderer() noexcept { return liveRenderer; }

}  // namespace VS::Render
