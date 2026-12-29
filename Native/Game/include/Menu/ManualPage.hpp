#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>

#include "Render/DisplayControl.hpp"

// The manual page's frame (MENUE.PRG 494.c:577-616, 716-881, 962-987): the
// clipped content pass, the gradient page background, the scroll fades at
// the panel's top and bottom edges with their bouncing page arrows, and the
// shaded boxes behind the control hints. Depths are relative to the scene.
namespace VS::Menu::manual {
inline constexpr std::int32_t kPageContentSlot = 0;
// The page background and the control hint boxes.
inline constexpr std::int32_t kPagePanelSlot = 7;
// The scroll fades and page arrows.
inline constexpr std::int32_t kPageFadeSlot = -7;

struct PagePoint {
  std::int16_t x = 0;
  std::int16_t y = 0;

  friend bool operator==(const PagePoint&, const PagePoint&) = default;
};

struct PageColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;

  friend bool operator==(const PageColor&, const PageColor&) = default;
};

struct PageTexel {
  std::uint16_t u = 0;
  std::uint16_t v = 0;

  friend bool operator==(const PageTexel&, const PageTexel&) = default;
};

// Quad corners in the GPU's order: top left, top right, bottom left, bottom
// right.
inline constexpr std::size_t kQuadCorners = 4;
inline constexpr std::size_t kBottomRight = 3;
using PageCorners = std::array<PagePoint, kQuadCorners>;

// POLY_G4: a Gouraud-shaded quad.
struct GradientQuad {
  PageCorners corners{};
  std::array<PageColor, kQuadCorners> colors{};

  friend bool operator==(const GradientQuad&, const GradientQuad&) = default;
};

enum class PageImage : std::uint8_t { kArrow, kDimArrow, kBackdrop };

struct TexturedQuad {
  PageCorners corners{};
  std::array<PageTexel, kQuadCorners> texels{};
  PageColor color{};
  PageImage image = PageImage::kArrow;

  friend bool operator==(const TexturedQuad&, const TexturedQuad&) = default;
};

// TILE: a flat rectangle.
struct PageTile {
  PagePoint position{};
  std::int16_t width = 0;
  std::int16_t height = 0;
  PageColor color{};
  bool semi_transparent = false;

  friend bool operator==(const PageTile&, const PageTile&) = default;
};

// LINE_G2: a Gouraud-shaded line.
struct GradientLine {
  PagePoint from{};
  PagePoint to{};
  PageColor from_color{};
  PageColor to_color{};

  friend bool operator==(const GradientLine&, const GradientLine&) = default;
};

// POLY_F4: a flat quad.
struct FlatQuad {
  PageCorners corners{};
  PageColor color{};

  friend bool operator==(const FlatQuad&, const FlatQuad&) = default;
};

class PagePrimitiveTarget {
 public:
  virtual ~PagePrimitiveTarget() = default;
  virtual void DrawGradientQuad(std::int32_t slot,
                                const GradientQuad& quad) = 0;
  virtual void DrawTexturedQuad(std::int32_t slot,
                                const TexturedQuad& quad) = 0;
  virtual void DrawTile(std::int32_t slot, const PageTile& tile) = 0;
  virtual void DrawGradientLine(std::int32_t slot,
                                const GradientLine& line) = 0;
  virtual void DrawFlatQuad(std::int32_t slot, const FlatQuad& quad) = 0;
};

enum class PageDrawResult : std::uint8_t {
  kDrawn,
  // An input the original would have read or looped past its data with;
  // nothing was drawn.
  kRefused,
};

// A rectangle in the original's int arguments, before 16-bit truncation.
struct PageRect {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t width = 0;
  std::int32_t height = 0;
};

// The gradient palette (_colorStops0, _colorStops1): left and right colours.
inline constexpr std::int32_t kPageGradients = 4;

// decomp: MENUE.PRG setPageBg (src/MENU/MENUE.PRG/494.c:720; was _setPageBg). A
// left-to-right gradient quad covering `rect`, then the dithered opaque texture
// page, both in the panel slot. A gradient outside the palette is refused.
PageDrawResult DrawPageBackground(const PageRect& rect, std::int32_t gradient,
                                  PagePrimitiveTarget& target);

enum class PageArrow : std::uint8_t {
  kUp = 0,
  kDown = 1,
};

// The page arrows' shared state: the 16-frame bounce counter
// (_pageArrowAnimState) and whether Square was held last frame, which picks
// the dimmed palette.
struct PageArrowState {
  std::int32_t animation_state = 0;
  bool square_held = false;
};

// The arrow's top edge: the up arrow bounces around y 36-40, the down arrow
// around y 184-188.
[[nodiscard]] std::int32_t PageArrowTop(PageArrow arrow,
                                        std::int32_t animation_state) noexcept;

// decomp: MENUE.PRG drawPaginationArrow (src/MENU/MENUE.PRG/494.c:848; was
// _drawPaginationArrow). A 16x16 raw-texture arrow at x 152 in the fade slot.
void DrawPageArrow(PageArrow arrow, const PageArrowState& state,
                   PagePrimitiveTarget& target);

// The fades' rows: 16 rows of 3 textured chunks (128, 128 and 64 pixels
// wide), dimming from 128 at the panel edge to 0.
inline constexpr std::int32_t kScrollFadeRows = 16;
inline constexpr std::int32_t kScrollFadeChunks = 3;
using ScrollFadeWidths = std::array<std::int32_t, kScrollFadeChunks>;
inline constexpr ScrollFadeWidths kScrollFadeChunkWidths{128, 128, 64};
// The original table's second level, 115, is darker than its third
// (preserved).
inline constexpr std::array<std::uint8_t, kScrollFadeRows> kScrollFadeLevels{
    128, 115, 121, 88, 76, 64, 53, 42, 33, 24, 17, 11, 6, 3, 1, 0,
};

// decomp: MENUE.PRG fadeMenuUpper (src/MENU/MENUE.PRG/494.c:744; was
// _fadeMenuUpper). The up arrow, then rows 52-67 of the page background redrawn
// additively and darkened by additive 320x1 tiles, row 52 strongest, then the
// dithered additive texture page, all in the fade slot.
void DrawUpperScrollFade(const PageArrowState& arrow,
                         PagePrimitiveTarget& target);
// decomp: MENUE.PRG fadeMenuLower (src/MENU/MENUE.PRG/494.c:795; was
// _fadeMenuLower). The down arrow and rows 187 up to 172, row 187 strongest.
void DrawLowerScrollFade(const PageArrowState& arrow,
                         PagePrimitiveTarget& target);

// Which fades the help page shows (494.c _showMenu): the upper one once
// scrolled down, the lower one while lines remain below.
struct ScrollFades {
  bool upper = false;
  bool lower = false;

  friend bool operator==(const ScrollFades&, const ScrollFades&) = default;
};
[[nodiscard]] ScrollFades VisibleScrollFades(std::int32_t scroll_position,
                                             std::int32_t line_count) noexcept;

// More shaded rows than VRAM is tall are refused (the original looped
// through any height).
inline constexpr std::int64_t kMaxControlRows = 512;

// decomp: MENUE.PRG drawControlsBg (src/MENU/MENUE.PRG/494.c:966; was
// _drawControlsBg). One gradient line per row but the last, each a pixel
// shorter than the one above, then a black quad 2 pixels down and right whose
// bottom edge is `height` pixels shorter, all in the panel slot.
PageDrawResult DrawControlsBackground(const PageRect& rect,
                                      PagePrimitiveTarget& target);

class PageContentTarget {
 public:
  virtual ~PageContentTarget() = default;
  // _drawContentLines (494.c:883).
  virtual void DrawDiagramLines(Render::ScreenRect clip) = 0;
  // _drawSprite (494.c:629) on the page's illustration `index`.
  virtual void DrawIllustration(std::size_t index, Render::ScreenRect clip) = 0;
};

inline constexpr Render::ScreenRect kContentClip{13, 55, 300, 130};

// decomp: MENUE.PRG drawContent (src/MENU/MENUE.PRG/494.c:581; was
// _drawContent). The draw area set to `clip` and the panel clip are linked
// around the diagram lines and the page's `illustration_count` illustrations,
// so the GPU, walking the slot from its head, clips to the panel first and
// restores `clip` after.
void DrawPageContent(std::size_t illustration_count, PageContentTarget& target);
}  // namespace VS::Menu::manual
