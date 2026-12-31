#include "Render/NativeScene.hpp"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <exception>
#include <expected>
#include <stdexcept>
#include <string>
#include <utility>

namespace VS::Render {
namespace {
template <typename T>
T Require(std::expected<T, std::string> value) {
  if (!value) throw std::runtime_error("native scene: " + value.error());
  return *std::move(value);
}

void Released(const std::expected<void, std::string>& result) {
  if (!result) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Scene cleanup: %s",
                 result.error().c_str());
  }
}
}  // namespace

NativeQuad SpriteVertices(NativeRect source, int x, int y,
                          std::uint8_t brightness) {
  const auto left = static_cast<float>(x);
  const auto top = static_cast<float>(y);
  const auto u = static_cast<float>(source.x);
  const auto v = static_cast<float>(source.y);
  const auto width = static_cast<float>(source.width);
  const auto height = static_cast<float>(source.height);
  const NativeColor tint{brightness, brightness, brightness};
  return {{{left, top, u, v, tint},
           {left + width, top, u + width, v, tint},
           {left, top + height, u, v + height, tint},
           {left + width, top + height, u + width, v + height, tint}}};
}

NativeScene::NativeScene(NativeRenderer& renderer) : renderer_(renderer) {}

NativeScene::~NativeScene() {
  try {
    if (drawing_) renderer_.AbortFrame();
    const auto shown = renderer_.Presentation();
    if (shown && std::ranges::contains(targets_, shown->target)) {
      renderer_.ClearPresentation();
    }
    for (auto material : materials_) {
      if (material != NativeMaterialHandle::kNone) {
        Released(renderer_.DestroyMaterial(material));
      }
    }
    for (auto texture : textures_) {
      if (texture != NativeTextureHandle::kNone) {
        Released(renderer_.DestroyTexture(texture));
      }
    }
    for (auto target : targets_) {
      if (target != NativeTargetHandle::kNone) {
        Released(renderer_.DestroyTarget(target));
      }
    }
  } catch (const std::exception& error) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Scene cleanup: %s", error.what());
  }
}

NativeTargetHandle NativeScene::Target(NativeTargetDescription description) {
  auto& handle = targets_.emplace_back();
  handle = Require(renderer_.CreateTarget(description));
  return handle;
}

NativeTextureHandle NativeScene::Texture(const Content::NativeImage& image,
                                         std::uint32_t palette) {
  auto& handle = textures_.emplace_back();
  handle = Require(renderer_.CreateTexture(image, palette));
  return handle;
}

NativeTextureHandle NativeScene::Texture(NativeTextureUpload upload) {
  auto& handle = textures_.emplace_back();
  handle = Require(renderer_.CreateTexture(upload));
  return handle;
}

NativeTextureHandle NativeScene::Capture(NativeTargetHandle target,
                                         NativeRect area) {
  auto& handle = textures_.emplace_back();
  handle = Require(renderer_.Capture(target, area));
  return handle;
}

void NativeScene::Update(NativeTextureHandle handle,
                         NativeTextureUpload upload) {
  Require(renderer_.UpdateTexture(handle, upload));
}

NativeMaterialHandle NativeScene::Material(NativeMaterial material) {
  auto& handle = materials_.emplace_back();
  handle = Require(renderer_.CreateMaterial(material));
  return handle;
}

void NativeScene::Present(NativeTargetHandle target, bool visible) {
  Require(renderer_.SelectPresentation(target, visible));
}

void NativeScene::Begin(NativeTargetHandle target, NativeFrameOptions options) {
  if (options.viewport) {
    options.viewport = renderer_.PhysicalRect(*options.viewport);
  }
  if (options.clip) options.clip = renderer_.PhysicalRect(*options.clip);
  Require(renderer_.BeginFrame(target, options));
  drawing_ = true;
}

void NativeScene::Draw(NativeMaterialHandle material,
                       const NativeQuad& vertices, NativeSortKey order) {
  if (!drawing_) throw std::logic_error("no active scene frame");
  Require(renderer_.Submit(material, vertices, order));
}

void NativeScene::Finish() {
  if (!drawing_) throw std::logic_error("no active scene frame");
  Require(renderer_.EndFrame());
  drawing_ = false;
}
}  // namespace VS::Render
