#include "Title/TitleLogos.hpp"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <string>
#include <string_view>

#include "Content/TitleImages.hpp"
#include "Render/NativeRenderer.hpp"

namespace VS::Title {
namespace {
constexpr Render::NativeExtent kPixels{320, 240};
constexpr Render::NativeExtent kLogical{320, 224};
constexpr Render::NativeRect kViewport{0, 8, 320, 224};
constexpr std::array kImages{"image.title.publisher", "image.title.developer"};
constexpr std::size_t kQuadCorners = 4;

std::array<Render::NativeVertex, kQuadCorners> Vertices(
    Logo logo, std::uint8_t brightness) {
  const float x = logo == Logo::kPublisher ? 32.0f : 96.0f;
  const float y = logo == Logo::kPublisher ? 88.0f : 104.0f;
  const float width = logo == Logo::kPublisher ? 256.0f : 128.0f;
  const float height = logo == Logo::kPublisher ? 48.0f : 13.0f;
  const Render::NativeColor color{brightness, brightness, brightness};
  return {{{x, y, 0, 0, color},
           {x + width, y, width, 0, color},
           {x, y + height, 0, height, color},
           {x + width, y + height, width, height, color}}};
}

void ReportRelease(const std::expected<void, std::string>& result) {
  if (!result) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Title logo cleanup: %s",
                 result.error().c_str());
  }
}
}  // namespace

TitleLogos::TitleLogos(Render::NativeRenderer& renderer)
    : renderer_(renderer) {}

TitleLogos::~TitleLogos() {
  try {
    Release();
  } catch (const std::exception& error) {
    SDL_LogError(SDL_LOG_CATEGORY_GPU, "Title logo cleanup: %s", error.what());
  }
}

void TitleLogos::Release() {
  const auto presentation = renderer_.Presentation();
  if (presentation &&
      std::ranges::find(targets_, presentation->target) != targets_.end()) {
    renderer_.ClearPresentation();
  }
  for (const auto material : materials_) {
    if (material != Render::NativeMaterialHandle::kNone) {
      ReportRelease(renderer_.DestroyMaterial(material));
    }
  }
  for (const auto texture : textures_) {
    if (texture != Render::NativeTextureHandle::kNone) {
      ReportRelease(renderer_.DestroyTexture(texture));
    }
  }
  for (const auto target : targets_) {
    if (target != Render::NativeTargetHandle::kNone) {
      ReportRelease(renderer_.DestroyTarget(target));
    }
  }
}

std::expected<void, std::string> TitleLogos::Load(
    const TitleImageLoader& loader) {
  if (!loader || targets_[0] != Render::NativeTargetHandle::kNone ||
      textures_[0] != Render::NativeTextureHandle::kNone) {
    return std::unexpected(
        "title logos require an unused scene and image loader");
  }
  for (std::size_t at = 0; at < kImages.size(); ++at) {
    const auto id = kImages[at];
    const auto* identity = Content::TitleImageById(id);
    if (identity == nullptr) {
      return std::unexpected(
          std::format("title logo {} is not registered", id));
    }
    auto image = loader(id);
    if (!image) {
      return std::unexpected(std::format("{}: {}", id, image.error()));
    }
    if (auto valid = Content::CheckTitleImage(*identity, *image); !valid) {
      return std::unexpected(std::format("{}: {}", id, valid.error()));
    }
    auto texture = renderer_.CreateTexture(*image);
    if (!texture) return std::unexpected(texture.error());
    textures_[at] = *texture;
    auto material = renderer_.CreateMaterial({.texture = *texture});
    if (!material) return std::unexpected(material.error());
    materials_[at] = *material;
  }
  for (auto& target : targets_) {
    auto created = renderer_.CreateTarget({kPixels, kLogical});
    if (!created) return std::unexpected(created.error());
    target = *created;
  }
  return renderer_.SelectPresentation(targets_[shown_], visible_);
}

std::expected<void, std::string> TitleLogos::Draw(Logo logo,
                                                  std::uint8_t brightness) {
  const auto index = static_cast<std::size_t>(logo);
  if (index >= materials_.size()) {
    return std::unexpected("title logo identity is outside the scene");
  }
  const auto viewport = renderer_.PhysicalRect(kViewport);
  if (auto begun = renderer_.BeginFrame(
          targets_[drawing_],
          {.clear = std::nullopt, .viewport = viewport, .clip = viewport});
      !begun) {
    return begun;
  }
  if (auto submitted =
          renderer_.Submit(materials_[index], Vertices(logo, brightness));
      !submitted) {
    renderer_.AbortFrame();
    return submitted;
  }
  if (auto ended = renderer_.EndFrame(); !ended) {
    renderer_.AbortFrame();
    return std::unexpected(ended.error());
  }
  return {};
}

std::expected<void, std::string> TitleLogos::Present(std::size_t buffer) {
  if (buffer >= targets_.size()) {
    return std::unexpected(
        "title logo presentation buffer is outside the scene");
  }
  if (auto selected = renderer_.SelectPresentation(targets_[buffer], visible_);
      !selected) {
    return selected;
  }
  shown_ = buffer;
  drawing_ = 1 - buffer;
  return {};
}

std::expected<void, std::string> TitleLogos::SetVisible(bool visible) {
  if (auto selected = renderer_.SelectPresentation(targets_[shown_], visible);
      !selected) {
    return selected;
  }
  visible_ = visible;
  return {};
}
}  // namespace VS::Title
