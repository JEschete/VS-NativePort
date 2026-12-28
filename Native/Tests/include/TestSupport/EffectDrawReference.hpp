#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "Effects/Package.hpp"
#include "Effects/Templates/RingCore.hpp"

namespace VS::test_support::effect_reference {
struct SpriteRecord {
  std::uint16_t clut;
  std::uint16_t tpage;
  std::uint8_t u;
  std::uint8_t v;
  std::uint8_t w;
  std::uint8_t h;
  std::array<Effects::LivePackageTextureCorner, 4> corners;
};
static_assert(sizeof(SpriteRecord) == 24);

inline SpriteRecord Sprite(const Effects::LivePackageTexture& texture) {
  const auto& material = texture.material;
  const auto& surface = material.surface;
  const auto x = static_cast<std::uint16_t>(Content::kEffectPaletteX +
                                            surface.first_color);
  const auto y =
      static_cast<std::uint16_t>(Content::kEffectPaletteFirstRow + surface.row);
  const auto page = static_cast<std::uint8_t>(Content::kEffectFirstTexturePage +
                                              surface.sheet);
  const auto depth = surface.depth == Content::ImageDepth::kIndexed4   ? 0U
                     : surface.depth == Content::ImageDepth::kIndexed8 ? 1U
                                                                       : 2U;
  return {.clut = static_cast<std::uint16_t>(
              x / 16U | (y << 6) | (material.semi_transparent ? 0x8000U : 0U)),
          .tpage = static_cast<std::uint16_t>(
              page | (std::to_underlying(material.blend) << 5) | (depth << 7)),
          .u = texture.u,
          .v = texture.v,
          .w = texture.w,
          .h = texture.h,
          .corners = texture.corners};
}

// The synthetic template fixture assigns this material the two sentinel
// selectors below. They are deliberately not a real effect image address.
inline constexpr Effects::EffectMaterial kMaterial{
    .surface = {.sheet = 3, .row = 2, .first_color = 16},
    .blend = Render::BlendMode::kAddQuarter,
    .semi_transparent = true,
};
inline constexpr std::uint32_t kMode = 0xE1000000;
inline constexpr std::uint32_t kRestore = 0xE1000200;

constexpr std::uint32_t ColorWord(Effects::Templates::RingColor color,
                                  std::uint8_t code) {
  return color.r | (std::uint32_t{color.g} << 8) |
         (std::uint32_t{color.b} << 16) | (std::uint32_t{code} << 24);
}

constexpr std::uint32_t UvWord(Effects::Templates::RingUv uv,
                               std::uint16_t high) {
  return uv.u | (std::uint32_t{uv.v} << 8) | (std::uint32_t{high} << 16);
}

template <typename Primitive>
auto Face(const Primitive& draw, std::uint32_t link = 0,
          std::uint16_t padding = 0) {
  if (draw.material != kMaterial) {
    throw std::logic_error("wrong template material");
  }
  constexpr auto kCount = std::tuple_size_v<decltype(draw.screens)>;
  constexpr std::uint8_t kCode = kCount == 3 ? 0x36 : 0x3E;
  std::array<std::uint32_t, 3 * kCount + 3> words{};
  words[0] =
      (link & 0xFFFFFFU) | (static_cast<std::uint32_t>(words.size() - 1) << 24);
  words[1] = kMode;
  const std::array<std::uint16_t, 4> high{0x1234, 0x567, padding, padding};
  for (std::size_t i = 0; i < kCount; ++i) {
    const auto color = [&] {
      if constexpr (requires { draw.colors; }) {
        return draw.colors.at(i);
      } else {
        return draw.color;
      }
    }();
    const auto uv = draw.uvs.at(i);
    const std::size_t at = 2 + i * 3;
    words.at(at) = ColorWord({color.r, color.g, color.b}, kCode);
    words.at(at + 1) = draw.screens.at(i);
    words.at(at + 2) = UvWord({uv.u, uv.v}, high.at(i));
  }
  words.back() = kRestore;
  return words;
}
}  // namespace VS::test_support::effect_reference
