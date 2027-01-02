#include "Title/MenuScene.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/CompactFont.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TitleImages.hpp"
#include "Render/GameFont.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Title {
namespace {
using Render::NativeRect;
using Render::NativeTextureHandle;
constexpr Render::NativeExtent kSize{512, 480};
constexpr NativeRect kVisible{0, 16, 512, 448};
constexpr NativeRect kBackdrop{208, 256, 160, 128};
constexpr NativeRect kCopyright{198, 376, 180, 24};
constexpr auto kStripHalf = std::size_t{160} * 64;
constexpr std::uint8_t kNeutral = 128;
constexpr int kBorder = 32;
constexpr int kTitleWords = 544;
constexpr int kTextWidth = 128;
constexpr int kTextHeight = 32;
constexpr std::size_t kLabelRow = 480;
constexpr int kOutlineHeight = 64;
constexpr int kIndicesPerWord = 4;
constexpr unsigned kIndexBits = 4;
constexpr unsigned kIndexMask = 15;
constexpr std::uint32_t kOpaque = 0xFF000000U;
constexpr unsigned kGreenShift = 8;
constexpr unsigned kBlueShift = 16;

// The two converted direct images also carry indexed artwork in their
// margins. These are word columns and rows within the respective images.
struct Origin {
  bool strip;
  std::size_t x;
  std::size_t y;
};
constexpr std::array<Origin, kMenuItemCount> kOutlines{{
    {true, 0, 0},
    {true, 64, 0},
    {true, 128, 0},
    {false, 0, 256},
    {true, 36, 0},
    {true, 104, 0},
    {true, 168, 0},
    {false, 0, 320},
    {false, 0, 0},
    {false, 0, 64},
}};
constexpr std::array<std::size_t, kMenuItemCount> kLabels{
    64, 96, 128, 160, 288, 224, 192, 256, 320, 352,
};

// Use the same menu palette and moving scanlines as the authored labels.
constexpr std::array<std::string_view, 3> kExitLines{
    "$EXIT",
    "$EXIT? NO",
    "$EXIT? YES",
};
constexpr std::size_t kLabelPixels = std::size_t{kTextWidth} * kTextHeight;
constexpr int kExitScale = 2;
constexpr int kExitTop = 3;

void DrawExitGlyph(const Content::NativeImage& atlas,
                   const Render::CompactPlacement& glyph,
                   std::span<std::uint8_t> line) {
  constexpr int kUvShift = 8;
  const auto size = static_cast<std::uint32_t>(glyph.sprite.packed_size);
  const int left = static_cast<std::int16_t>(glyph.sprite.packed_position);
  const int width = static_cast<int>(size & Render::kPackedWordLowMask);
  const int height = static_cast<int>(size >> Render::kPackedWordHighShift);
  if (left < 0 || (left + width) * kExitScale > kTextWidth ||
      (kExitTop + height) * kExitScale > kTextHeight) {
    throw std::runtime_error("Exit label exceeds the title menu strip");
  }
  for (int y = 0; y < height * kExitScale; ++y) {
    const auto source =
        ((glyph.uv >> kUvShift) + y / kExitScale) * atlas.width +
        (glyph.uv & UINT8_MAX);
    const int dest =
        (kExitTop * kExitScale + y) * kTextWidth + left * kExitScale;
    for (int x = 0; x < width * kExitScale; ++x) {
      // Retain the compact font's antialiasing and dark outline.
      line[dest + x] =
          std::max(line[dest + x], atlas.indices.at(source + x / kExitScale));
    }
  }
}

std::vector<std::uint8_t> ExitLabels() {
  const auto font = Content::LoadLiveCompactFont();
  if (!font) throw std::runtime_error(font.error());
  constexpr int kCenter = kTextWidth / (2 * kExitScale);
  std::vector<std::uint8_t> pixels(kLabelPixels * kExitLines.size());
  for (std::size_t row = 0; row < kExitLines.size(); ++row) {
    const auto glyphs =
        Render::LayoutCompactText(font->metrics, kExitLines.at(row),
                                  Render::PackScreenWord(kCenter, kExitTop));
    auto line = std::span(pixels).subspan(row * kLabelPixels, kLabelPixels);
    for (const auto& glyph : glyphs) {
      DrawExitGlyph(font->atlas, glyph, line);
    }
  }
  return pixels;
}

Content::NativeImage Load(const TitleImageLoader& load, std::string_view id) {
  const auto* spec = Content::TitleImageById(id);
  if (!load || !spec) throw std::logic_error("missing title image binding");
  auto image = load(id);
  if (!image) throw std::runtime_error(image.error());
  if (auto valid = Content::CheckTitleImage(*spec, *image); !valid) {
    throw std::runtime_error(valid.error());
  }
  return std::move(*image);
}

std::vector<std::uint8_t> Indices(const Content::NativeImage& image,
                                  Origin origin, Render::NativeExtent size) {
  std::vector<std::uint8_t> indices;
  indices.reserve(std::size_t{size.width} * size.height);
  for (std::size_t y = 0; y < size.height; ++y) {
    const auto start = (origin.y + y) * image.width + origin.x;
    for (std::size_t x = 0; x < size.width; ++x) {
      const auto word = image.texels.at(start + x / kIndicesPerWord);
      const auto shift = (x % kIndicesPerWord) * kIndexBits;
      indices.push_back(
          static_cast<std::uint8_t>((word >> shift) & kIndexMask));
    }
  }
  return indices;
}

std::uint32_t Opaque(std::uint16_t word) {
  const auto color = Content::ColorOfWord(word);
  return kOpaque | color.red | (std::uint32_t{color.green} << kGreenShift) |
         (std::uint32_t{color.blue} << kBlueShift);
}

void UpdatePlane(Render::NativeScene& scene, NativeTextureHandle& texture,
                 Render::NativeMaterialHandle& material,
                 Render::NativeExtent size,
                 std::span<const std::uint16_t> words) {
  std::vector<std::uint32_t> pixels(words.size());
  std::ranges::transform(words, pixels.begin(), Opaque);
  const Render::NativeTextureUpload upload{size, pixels};
  if (texture == NativeTextureHandle::kNone) {
    texture = scene.Texture(upload);
    material = scene.Material({.texture = texture, .raw_texture = true});
  } else {
    scene.Update(texture, upload);
  }
}

std::span<std::uint16_t> Half(std::span<std::uint16_t> strip, MenuPlane plane) {
  return plane == MenuPlane::kUpperStrip ? strip.first(kStripHalf)
                                         : strip.last(kStripHalf);
}
}  // namespace

MenuScene::MenuScene(Render::NativeRenderer& renderer,
                     const TitleImageLoader& load, bool enhanced)
    : scene_(renderer) {
  auto background = Load(load, "image.title.background");
  const auto strip = Load(load, "image.title.menu-strip");
  for (std::size_t i = 0; i < text_.size(); ++i) {
    const auto origin = kOutlines.at(i);
    const auto width = static_cast<std::uint32_t>(OutlineSprite({}, i).width);
    auto& outline = outlines_.at(i);
    outline.size = {width, kOutlineHeight};
    outline.indices =
        Indices(origin.strip ? strip : background, origin, outline.size);
    auto& label = text_.at(i);
    if (enhanced && i == static_cast<std::size_t>(MenuItemId::kExitDesktop)) {
      label.size = {kTextWidth, kTextHeight * kExitLines.size()};
      label.indices = ExitLabels();
      continue;
    }
    label.size = {kTextWidth, kTextHeight};
    label.indices =
        Indices(background, {false, kLabels.at(i), kLabelRow}, label.size);
  }
  strip_.resize(2 * kStripHalf);
  for (std::size_t row = 0; row < kBackdrop.height / 2; ++row) {
    const auto words = std::span(strip.texels).subspan(row * strip.width);
    for (auto plane : {MenuPlane::kUpperStrip, MenuPlane::kLowerStrip}) {
      const auto left = plane == MenuPlane::kUpperStrip ? 192 : 352;
      auto dest = Half(strip_, plane).subspan(row * kBackdrop.width);
      std::ranges::copy(words.subspan(left, kBackdrop.width), dest.begin());
    }
  }
  // The last margin of the strip overlays the lower left of the backdrop.
  for (std::size_t y = 0; y < strip.height; ++y) {
    const auto src =
        std::span(strip.texels).subspan(y * strip.width + kSize.width, kBorder);
    auto dst = std::span(background.texels)
                   .subspan((y + kVisible.height) * background.width + kBorder);
    std::ranges::copy(src, dst.begin());
  }
  target_ = scene_.Target({kSize, kSize});
  const auto image = scene_.Texture(background);
  const auto material =
      scene_.Material({.texture = image, .raw_texture = true});
  darken_ = scene_.Material(
      {.blend = Render::BlendMode::kSubtract, .translucent = true});
  scene_.Begin(target_, {.clip = kVisible});
  scene_.Draw(material,
              Render::SpriteVertices(
                  {kBorder, kVisible.y, kSize.width, kVisible.height}, 0,
                  kVisible.y, kNeutral),
              {});
  scene_.Finish();
  backdrop_ = std::move(background.texels);
  UpdatePlane(scene_, strip_texture_, strip_material_,
              {kBackdrop.width, kBackdrop.height}, strip_);
}

void MenuScene::Present(bool visible) { scene_.Present(target_, visible); }

void MenuScene::Read(MenuPlane plane, std::span<std::uint16_t> pixels) const {
  if (plane == MenuPlane::kUpperStrip || plane == MenuPlane::kLowerStrip) {
    if (pixels.size() != kStripHalf) {
      throw std::invalid_argument("strip extent");
    }
    const auto start = plane == MenuPlane::kUpperStrip ? 0 : kStripHalf;
    std::ranges::copy(std::span(strip_).subspan(start, kStripHalf),
                      pixels.begin());
    return;
  }
  const auto& area = plane == MenuPlane::kCopyright ? kCopyright : kBackdrop;
  if (pixels.size() != std::size_t{area.width} * area.height) {
    throw std::invalid_argument("title plane extent");
  }
  for (std::size_t y = 0; y < area.height; ++y) {
    const auto offset = (area.y + y) * kTitleWords + area.x;
    std::ranges::copy(std::span(backdrop_).subspan(offset, area.width),
                      pixels.subspan(y * area.width).begin());
  }
}

void MenuScene::Update(MenuPlane plane, std::span<const std::uint16_t> pixels) {
  if (plane == MenuPlane::kUpperStrip || plane == MenuPlane::kLowerStrip) {
    if (pixels.size() != kStripHalf) {
      throw std::invalid_argument("strip extent");
    }
    std::ranges::copy(pixels, Half(strip_, plane).begin());
    if (plane == MenuPlane::kLowerStrip) {
      UpdatePlane(scene_, strip_texture_, strip_material_,
                  {kBackdrop.width, kBackdrop.height}, strip_);
    }
    return;
  }
  if (plane != MenuPlane::kCopyright ||
      pixels.size() != std::size_t{kCopyright.width} * kCopyright.height) {
    throw std::invalid_argument("title copyright extent");
  }
  // The finished backdrop capture includes the top eight copyright lines.
  for (std::size_t y = 0; y < kCopyright.height; ++y) {
    const auto offset = (kCopyright.y + y) * kTitleWords + kCopyright.x;
    std::ranges::copy(pixels.subspan(y * kCopyright.width, kCopyright.width),
                      std::span(backdrop_).subspan(offset).begin());
  }
  UpdatePlane(scene_, copyright_texture_, copyright_material_,
              {kCopyright.width, kCopyright.height}, pixels);
  scene_.Begin(target_, {.clear = std::nullopt, .clip = kVisible});
  scene_.Draw(
      copyright_material_,
      Render::SpriteVertices({0, 0, kCopyright.width, kCopyright.height},
                             kCopyright.x - kBorder, kCopyright.y, kNeutral),
      {});
  scene_.Finish();
}

void MenuScene::Recolor(Label& label, const MenuPalette& colors) {
  std::vector<std::uint32_t> pixels;
  std::vector<std::uint8_t> mask;
  pixels.reserve(label.indices.size());
  mask.reserve(label.indices.size());
  for (auto index : label.indices) {
    const auto word = colors.at(index);
    pixels.push_back(word == 0 ? 0 : Opaque(word));
    mask.push_back((word & Content::kStpBit) != 0 ? 1 : 0);
  }
  const Render::NativeTextureUpload upload{label.size, pixels, mask};
  if (label.texture != NativeTextureHandle::kNone) {
    scene_.Update(label.texture, upload);
    return;
  }
  label.texture = scene_.Texture(upload);
  label.opaque = scene_.Material({.texture = label.texture});
  label.additive = scene_.Material({.texture = label.texture,
                                    .blend = Render::BlendMode::kAdd,
                                    .translucent = true});
}

void MenuScene::SetPalette(std::size_t slot, const MenuPalette& colors) {
  const auto& first =
      slot == kOutlinePaletteSlot ? outlines_.front() : text_.at(slot);
  if (first.texture != NativeTextureHandle::kNone &&
      palettes_.at(slot) == colors) {
    return;
  }
  if (slot == kOutlinePaletteSlot) {
    for (auto& label : outlines_) Recolor(label, colors);
  } else {
    Recolor(text_.at(slot), colors);
  }
  palettes_.at(slot) = colors;
}

void MenuScene::Submit(const MenuSprite& sprite) {
  if (sprite.width <= 0 || sprite.height <= 0) return;
  auto material = strip_material_;
  if (sprite.part != MenuPart::kStrip) {
    const auto& label = sprite.part == MenuPart::kOutline
                            ? outlines_.at(sprite.item)
                            : text_.at(sprite.item);
    material = sprite.additive ? label.additive : label.opaque;
  }
  if (sequence_ == 0) {
    scene_.Begin(target_, {.clear = std::nullopt, .clip = kVisible});
  }
  const NativeRect source{static_cast<std::uint32_t>(sprite.u),
                          static_cast<std::uint32_t>(sprite.v),
                          static_cast<std::uint32_t>(sprite.width),
                          static_cast<std::uint32_t>(sprite.height)};
  scene_.Draw(
      material,
      Render::SpriteVertices(source, sprite.x, sprite.y, sprite.brightness),
      {.layer = static_cast<int>(sprite.part), .sequence = sequence_++});
}

void MenuScene::FinishField() {
  if (sequence_ != 0) scene_.Finish();
  sequence_ = 0;
}

void MenuScene::Darken(MenuFade fade) {
  scene_.Begin(target_, {.clear = std::nullopt, .clip = kVisible});
  const NativeRect fill{0, 0, static_cast<std::uint32_t>(fade.width),
                        static_cast<std::uint32_t>(fade.height)};
  scene_.Draw(darken_, Render::SpriteVertices(fill, 0, 0, fade.subtract), {});
  scene_.Finish();
}
}  // namespace VS::Title
