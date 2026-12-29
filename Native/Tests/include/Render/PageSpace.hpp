#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Types.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/EffectPathTrace.hpp"

namespace VS::Render {

// Test-only reference for original uploads, drawing and display in one
// 1024x512 image. Shipping frames use owned textures and native targets.
class PageSpace : public EffectPathTrace {
 public:
  static constexpr i32 kWidth = 1024;
  static constexpr i32 kHeight = 512;

  struct Rect {
    i32 x = 0, y = 0, w = 0, h = 0;
  };

  struct Display {
    Rect area{0, 0, 320,
              240};    // source rectangle in the page space (w in pixels)
    i32 screen_y = 0;  // first TV line shown
    i32 screen_height = 240;  // TV lines shown
    bool rgb24 = false;
    bool interlaced = false;
    bool enabled = false;
  };

  [[nodiscard]] Rect DrawArea() const {
    return {area_x1_, area_y1_, area_x2_ - area_x1_ + 1,
            area_y2_ - area_y1_ + 1};
  }
  [[nodiscard]] i32 DrawOffsetX() const { return off_x_; }
  [[nodiscard]] i32 DrawOffsetY() const { return off_y_; }
  [[nodiscard]] bool DitherEnabled() const { return dither_; }

  PageSpace();

  // ---- transfers
  void Fill(Rect r, u8 red, u8 green,
            u8 blue);  // ignores draw area and mask, like the GPU fill command
  void Upload(Rect r, const u16* pixels);
  void Download(Rect r, u16* pixels) const;
  void Copy(Rect src, i32 dst_x, i32 dst_y);

  // ---- drawing state (DRAWENV and the E1-E6 commands)
  void SetDrawArea(i32 x1, i32 y1, i32 x2, i32 y2);  // inclusive
  void SetDrawOffset(i32 x, i32 y);
  void SetTexturePage(u16 tpage);  // E1 low bits / polygon tpage field
  void SetDither(bool on) { dither_ = on; }
  void SetTextureWindow(u32 word);  // E2 payload
  void SetMask(bool set, bool check) {
    mask_set_ = set;
    mask_check_ = check;
  }

  // Executes one packet's command words (the words after the ordering-table
  // tag). Returns words consumed. Polygon commands decode into a DrawPolygon
  // and draw through the same path as Draw.
  usize Execute(std::span<const u32> words);

  // Draws a typed polygon with the current draw state, as the equivalent
  // polygon packet would: corners are offset by the draw offset and clipped
  // to the draw area, and a textured polygon makes its page and
  // semi-transparency mode current. Owned texture materials instead sample
  // their image and explicit palette/blend without changing the legacy page.
  // False, drawing nothing, for an invalid corner count or native material.
  bool Draw(const DrawPolygon& polygon);
  // As above, additionally confined to `target` (pixels outside it are not
  // written); the texture page still becomes current when nothing is drawn.
  bool Draw(const DrawPolygon& polygon, const Rect& target);

  // ---- display
  Display& DisplayState() { return display_; }
  const Display& DisplayState() const { return display_; }
  // Converts what the TV shows to RGBA8 (0xAABBGGRR). Returns false when the
  // display is blanked.
  bool Present(std::vector<u32>& rgba, i32& width, i32& height) const;

  u16 At(i32 x, i32 y) const {
    return px_[(y & (kHeight - 1)) * kWidth + (x & (kWidth - 1))];
  }
  std::span<const u16> Pixels() const { return px_; }

 private:
  struct Vertex {
    i32 x, y;
    i32 r, g, b;
    i32 u, v;
  };
  struct Prim {
    bool textured = false, gouraud = false, semi = false, raw = false;
    u16 clut = 0;
    const NativeTextureMaterial* native_texture = nullptr;
  };

  void Triangle(const Vertex& a, const Vertex& b, const Vertex& c,
                const Prim& p);
  void Rectangle(i32 x, i32 y, i32 w, i32 h, i32 u, i32 v, u32 color,
                 const Prim& p);
  void Line(Vertex a, Vertex b, const Prim& p);
  // `command_address` identifies the packet a primitive came from (0 for a
  // typed draw); `opcode` is its GP0 command byte.
  bool DrawAt(const DrawPolygon& polygon, std::uintptr_t command_address);
  void TracePrimitive(std::uintptr_t command_address, u32 opcode,
                      std::span<const Vertex> vertices,
                      const Prim& primitive) const;
  void Plot(i32 x, i32 y, i32 r, i32 g, i32 b, i32 u, i32 v, const Prim& p,
            bool dither);
  void TransferPixel(i32 x, i32 y, u16 value, bool apply_mask);
  u16 Texel(i32 u, i32 v, u16 clut) const;

  std::vector<u16> px_;
  i32 area_x1_ = 0, area_y1_ = 0, area_x2_ = 1023, area_y2_ = 511;
  i32 off_x_ = 0, off_y_ = 0;
  i32 page_x_ = 0, page_y_ = 0, semi_mode_ = 0, depth_ = 0;
  bool dither_ = false;
  bool mask_set_ = false, mask_check_ = false;
  u32 win_mask_x_ = 0, win_mask_y_ = 0, win_off_x_ = 0, win_off_y_ = 0;
  Display display_;
};

// Shared by the historical GPU comparison fixtures.
PageSpace& GamePages();

}  // namespace VS::Render
