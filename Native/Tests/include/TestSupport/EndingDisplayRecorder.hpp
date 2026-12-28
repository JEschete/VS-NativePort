#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "Content/EndingArt.hpp"
#include "Content/NativeImage.hpp"
#include "Ending/DisplayHost.hpp"
#include "Render/TimImage.hpp"

namespace VS::test_support {
// One TIM block: its VRAM rectangle and the byte every pixel holds.
struct TimBlockSpec {
  Render::ScreenRect area{};
  std::byte fill{};
};

inline void AppendLittleEndian(std::vector<std::byte>& bytes,
                               std::uint32_t value, std::size_t count) {
  for (std::size_t index = 0; index < count; ++index) {
    bytes.push_back(static_cast<std::byte>((value >> (8 * index)) & 0xFFU));
  }
}

inline void AppendTimBlock(std::vector<std::byte>& bytes,
                           const TimBlockSpec& block) {
  const std::size_t pixels = static_cast<std::size_t>(block.area.width) *
                             static_cast<std::size_t>(block.area.height) * 2;
  AppendLittleEndian(
      bytes, static_cast<std::uint32_t>(Render::kTimBlockHeaderBytes + pixels),
      4);
  for (const std::int16_t field :
       {block.area.x, block.area.y, block.area.width, block.area.height}) {
    AppendLittleEndian(bytes, static_cast<std::uint16_t>(field), 2);
  }
  bytes.insert(bytes.end(), pixels, block.fill);
}

// A TIM's bytes: the header, the CLUT block when one is given (a 4-bit mode)
// or none (a 16-bit mode), then the image block.
[[nodiscard]] inline std::vector<std::byte> TimBytes(
    const TimBlockSpec& image,
    const std::optional<TimBlockSpec>& clut = std::nullopt) {
  constexpr std::uint32_t kTimId = 0x10;
  constexpr std::uint32_t kDirectColorMode = 2;
  std::vector<std::byte> bytes;
  AppendLittleEndian(bytes, kTimId, 4);
  AppendLittleEndian(bytes, clut ? Render::kTimClutFlag : kDirectColorMode, 4);
  if (clut) AppendTimBlock(bytes, *clut);
  AppendTimBlock(bytes, image);
  return bytes;
}

// Records every DisplayHost call an ENDING.PRG core makes; Base is the core's
// host interface (DisplayHost or one derived from it).
template <typename Base>
class EndingDisplayRecorder : public Base {
 public:
  std::vector<Ending::SpriteDraw> sprites;
  std::vector<Ending::GlyphDraw> glyphs;
  std::vector<Ending::TexturedQuadDraw> textured_quads;
  std::vector<Ending::GradientQuadDraw> gradient_quads;
  std::vector<Ending::TileDraw> tiles;
  std::vector<Ending::TexturePageChange> page_changes;
  // Display, environment and frame calls in order.
  std::vector<std::string> calls;
  std::vector<Ending::DrawEnvironment> environments;
  std::vector<Render::ScreenRect> loaded_areas;
  std::vector<std::vector<std::byte>> loaded_pixels;
  std::vector<int> begun_buffers;
  std::vector<int> drawn_slots;
  Ending::DisplayLayout layout{};
  std::uint32_t buttons = 0;
  int frame_buffer = 0;
  int advanced_frames = 0;
  int presented_frames = 0;
  int controller_updates = 0;
  int tick_waits = 0;

  void DrawSprite(const Ending::SpriteDraw& sprite) override {
    sprites.push_back(sprite);
  }
  void DrawGlyph(const Ending::GlyphDraw& glyph) override {
    glyphs.push_back(glyph);
  }
  void DrawTexturedQuad(const Ending::TexturedQuadDraw& quad) override {
    textured_quads.push_back(quad);
  }
  void DrawGradientQuad(const Ending::GradientQuadDraw& quad) override {
    gradient_quads.push_back(quad);
  }
  void DrawTile(const Ending::TileDraw& tile) override {
    tiles.push_back(tile);
  }
  void ChangeTexturePage(const Ending::TexturePageChange& change) override {
    page_changes.push_back(change);
  }

  void SetDisplayEnabled(bool enabled) override {
    calls.emplace_back(enabled ? "display on" : "display off");
  }
  void SetGeometryOffset(int x, int y) override {
    calls.push_back("offset " + std::to_string(x) + " " + std::to_string(y));
  }
  void SetProjectionDistance(int distance) override {
    calls.push_back("projection " + std::to_string(distance));
  }
  void ApplyDisplayLayout(const Ending::DisplayLayout& applied) override {
    layout = applied;
    calls.emplace_back("layout");
  }
  void ApplyDrawEnvironment(
      int buffer, const Ending::DrawEnvironment& environment) override {
    environments.push_back(environment);
    calls.push_back("environment " + std::to_string(buffer));
  }
  void SetInterlaced(int buffer, bool interlaced) override {
    calls.push_back("interlace " + std::to_string(buffer) +
                    (interlaced ? " on" : " off"));
  }
  // Only the comparison fixture reconstructs the previous upload layout.
  void Record(const Render::ScreenRect& area,
              std::span<const std::uint16_t> words) {
    const auto pixels = std::as_bytes(words);
    loaded_areas.push_back(area);
    loaded_pixels.emplace_back(pixels.begin(), pixels.end());
  }
  void BindImage(const Ending::ImageBinding& binding,
                 const Content::NativeImage& image) override {
    const auto words = Content::PackedWords(image);
    if (binding.role == Ending::ImageRole::kRank) {
      Record({0, 256, static_cast<std::int16_t>(image.width),
              static_cast<std::int16_t>(image.height)},
             words);
    } else if (binding.role == Ending::ImageRole::kAtlas) {
      constexpr std::size_t kWidth = 64;
      constexpr std::size_t kHeight = 255;
      const auto left = static_cast<std::int16_t>(832 + kWidth * binding.page);
      Record({left, 256, kWidth, kHeight},
             std::span(words).first(kWidth * kHeight));
      if (binding.supplies_atlas_palette) {
        auto colors = Content::PaletteWords(image);
        colors.resize(128);
        std::fill_n(colors.begin(), 2, std::uint16_t{0});
        Record({768, 511, 128, 1}, colors);
      }
    } else {
      const auto* art = Content::EndingArtById(binding.id);
      if (!art || !art->origin.clut) {
        throw std::logic_error("unknown staff-roll fixture");
      }
      const auto rect = [](Content::TimRect area) {
        return Render::ScreenRect{area.x, area.y,
                                  static_cast<std::int16_t>(area.width),
                                  static_cast<std::int16_t>(area.height)};
      };
      Record(rect(*art->origin.clut), Content::PaletteWords(image));
      Record(rect(art->origin.image), words);
    }
  }
  void ShowFrameBuffer(int buffer) override {
    calls.push_back("show " + std::to_string(buffer));
  }
  [[nodiscard]] int FrameBuffer() const override { return frame_buffer; }
  void SetFrameBuffer(int buffer) override { frame_buffer = buffer; }
  void DrawFrame(int ordering_slot) override {
    drawn_slots.push_back(ordering_slot);
    ++presented_frames;
  }
  void AdvanceFrameClock() override { ++advanced_frames; }
  void UpdateControllers() override { ++controller_updates; }
  [[nodiscard]] std::uint32_t ButtonsPressed() const override {
    return buttons;
  }
  void BeginDraws(int buffer) override { begun_buffers.push_back(buffer); }
  void ResetHeap() override { calls.emplace_back("reset heap"); }
  void WaitTick() override { ++tick_waits; }
};
}  // namespace VS::test_support
