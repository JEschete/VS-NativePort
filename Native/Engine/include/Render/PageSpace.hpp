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

namespace VS::Render {

struct EffectPathTraceRange {
  u64 first;
  u64 last;
  static std::expected<EffectPathTraceRange, std::string> Parse(
      std::string_view text);
};

// The PS1 game addresses every image, palette and frame by coordinates in one
// 1024x512 space of 16-bit pixels (owner decision 2026-10-17: one page image,
// plan §6.2). Uploads, readbacks, copies and drawing all act on it with the
// original semantics, so the copied game code runs unchanged; the host shows
// the display rectangle. Drawing commands are the GPU packet words the game
// builds (GP0 command set).
class PageSpace {
 public:
  static constexpr i32 Width = 1024;
  static constexpr i32 Height = 512;

  struct Rect {
    i32 x = 0, y = 0, w = 0, h = 0;
  };

  struct Display {
    Rect area{0, 0, 320,
              240};     // source rectangle in the page space (w in pixels)
    i32 screenY = 0;    // first TV line shown
    i32 screenH = 240;  // TV lines shown
    bool rgb24 = false;
    bool interlaced = false;
    bool enabled = false;
  };

  // A mixed frame can consume subsequent software fragments as input to a
  // native pass. The observer never writes the page or changes draw state.
  class FragmentObserver {
   public:
    virtual ~FragmentObserver() = default;
    virtual void Observe(i32 x, i32 y, u16 source,
                         std::optional<BlendMode> blend) = 0;
  };
  void ObserveFragments(FragmentObserver* observer) {
    observation_.target = observer;
  }
  [[nodiscard]] Rect DrawArea() const {
    return {m_areaX1, m_areaY1, m_areaX2 - m_areaX1 + 1,
            m_areaY2 - m_areaY1 + 1};
  }
  [[nodiscard]] i32 DrawOffsetX() const { return m_offX; }
  [[nodiscard]] i32 DrawOffsetY() const { return m_offY; }
  [[nodiscard]] bool DitherEnabled() const { return m_dither; }

  PageSpace();

  // ---- transfers
  void Fill(Rect r, u8 red, u8 green,
            u8 blue);  // ignores draw area and mask, like the GPU fill command
  void Upload(Rect r, const u16* pixels);
  void Download(Rect r, u16* pixels) const;
  void Copy(Rect src, i32 dstX, i32 dstY);

  // ---- drawing state (DRAWENV and the E1-E6 commands)
  void SetDrawArea(i32 x1, i32 y1, i32 x2, i32 y2);  // inclusive
  void SetDrawOffset(i32 x, i32 y);
  void SetTexturePage(u16 tpage);  // E1 low bits / polygon tpage field
  void SetDither(bool on) { m_dither = on; }
  void SetTextureWindow(u32 word);  // E2 payload
  void SetMask(bool set, bool check) {
    m_maskSet = set;
    m_maskCheck = check;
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

  void ConfigureEffectPathTrace(std::optional<EffectPathTraceRange> range);
  void SetEffectPathTraceTick(u64 tick);
  bool IsEffectPathTraceEnabled() const { return m_effectTrace; }

  // ---- display
  Display& DisplayState() { return m_display; }
  const Display& DisplayState() const { return m_display; }
  // Converts what the TV shows to RGBA8 (0xAABBGGRR). Returns false when the
  // display is blanked.
  bool Present(std::vector<u32>& rgba, i32& width, i32& height) const;

  u16 At(i32 x, i32 y) const {
    return m_px[(y & (Height - 1)) * Width + (x & (Width - 1))];
  }
  std::span<const u16> Pixels() const { return m_px; }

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

  std::vector<u16> m_px;
  i32 m_areaX1 = 0, m_areaY1 = 0, m_areaX2 = 1023, m_areaY2 = 511;
  i32 m_offX = 0, m_offY = 0;
  i32 m_pageX = 0, m_pageY = 0, m_semiMode = 0, m_depth = 0;
  bool m_dither = false;
  bool m_maskSet = false, m_maskCheck = false;
  u32 m_winMaskX = 0, m_winMaskY = 0, m_winOffX = 0, m_winOffY = 0;
  Display m_display;
  std::optional<EffectPathTraceRange> m_effectTraceRange;
  bool m_effectTrace = false;
  // Observers belong to the live destination, never to a saved page snapshot.
  struct Observation {
    FragmentObserver* target = nullptr;
    Observation() = default;
    Observation(const Observation&) {}
    Observation& operator=(Observation) { return *this; }
  } observation_;
};

// The page space the copied game draws into (libgpu shims) and the host
// presents.
PageSpace& GamePages();

}  // namespace VS::Render
