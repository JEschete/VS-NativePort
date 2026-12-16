#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <span>

#include "Render/DisplayControl.hpp"

namespace VS::Content {
struct HelpArt;
struct HelpBlink;
struct HelpPageLine;
struct HelpPageSprite;
}  // namespace VS::Content

// The manual's illustrations (MENUE.PRG 494.c:481-511, 619-713, 883-960):
// the tile and palette uploads of a topic's help art, and the atlas sprites
// and diagram lines of a help page (Content/HelpPage.hpp) with the blinks
// that show and hide them. The cores read the typed page and hand typed
// upload and draw commands to a target, so they reach no frame scratch,
// primitive cursor or VRAM themselves (ManualIllustrationLive.cpp).
namespace VS::Menu::manual {
// The tile atlas: 48 columns of 4x16 VRAM tiles from (832, 256), each 32
// words of 4-bit or 8-bit texels.
inline constexpr std::int32_t kTileAtlasX = 832;
inline constexpr std::int32_t kTileAtlasY = 256;
inline constexpr std::int16_t kTileVramWidth = 4;
inline constexpr std::int16_t kTileHeight = 16;
inline constexpr std::int32_t kTilesPerAtlasRow = 48;
inline constexpr std::size_t kTileWords = 32;
// Sixteen rows of tiles reach the bottom of VRAM (y 511).
inline constexpr std::int32_t kMaxSpriteTiles = 768;

// The CLUT grid: 16 columns of 16-colour palettes from (768, 496), 8 words
// each.
inline constexpr std::int32_t kClutGridX = 768;
inline constexpr std::int32_t kClutGridY = 496;
inline constexpr std::int16_t kClutWidth = 16;
inline constexpr std::int32_t kClutsPerRow = 16;
inline constexpr std::size_t kClutWords = 8;
// Sixteen rows of palettes reach the bottom of VRAM (y 511).
inline constexpr std::int32_t kMaxCluts = 256;

class ImageUploader {
 public:
  virtual ~ImageUploader() = default;
  // Copies the pixels of `area` (its words, first to last) into VRAM.
  virtual void Upload(const Render::ScreenRect& area,
                      std::span<const std::uint32_t> pixels) = 0;
};

// The VRAM area of atlas tile `index` (0 to kMaxSpriteTiles - 1).
[[nodiscard]] Render::ScreenRect SpriteTileRect(std::int32_t index) noexcept;
// The VRAM area of palette `index` (0 to kMaxCluts - 1).
[[nodiscard]] Render::ScreenRect ClutRect(std::int32_t index) noexcept;

// Uploads a topic's help art (Content/HelpArt.hpp), replacing _copySprites
// and _copyCluts over the HF1 file: each tile to SpriteTileRect(slot) and
// each CLUT to ClutRect(slot). False, uploading nothing, when a slot lies
// past the grids.
[[nodiscard]] bool UploadHelpArt(const Content::HelpArt& art,
                                 ImageUploader& uploader);

// A blink's progress (the runtime half of the original's AnimationState,
// 494.c:42): the shown frame, the ticks spent on it and the last visibility.
// Pages keep one per illustration and diagram line beside the immutable
// page, and reset them when a topic is loaded.
struct BlinkState {
  std::size_t frame = 0;
  std::uint32_t timer = 0;
  bool hidden = false;

  friend bool operator==(const BlinkState&, const BlinkState&) = default;
};

// decomp: MENUE.PRG getAnimationState (src/MENU/MENUE.PRG/494.c:944; was
// _getAnimationState). Past the last frame the stored visibility is returned
// unchanged; otherwise the current frame decides it, and the frame advances
// once the timer reaches the blink's frame length, restarting after the last
// frame when the blink repeats. Returns true when the content is hidden.
bool AdvanceVisibilityAnimation(const Content::HelpBlink& blink,
                                BlinkState& state) noexcept;

// One clipped atlas sprite, with the texture page its texels are on.
struct IllustrationTile {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::uint8_t u = 0;
  std::uint8_t v = 0;
  std::uint16_t clut = 0;
  std::int16_t width = 0;
  std::int16_t height = 0;
  std::uint16_t texture_page = 0;

  friend bool operator==(const IllustrationTile&,
                         const IllustrationTile&) = default;
};

class IllustrationTarget {
 public:
  virtual ~IllustrationTarget() = default;
  // Queues the raw-texture sprite, then its texture page in front of it.
  virtual void DrawTile(const IllustrationTile& tile) = 0;
};

enum class DrawResult : std::uint8_t {
  kDrawn,
  // The blink hid the content.
  kHidden,
  // The sprite's tiles do not cover it or lie past the VRAM grids, or the
  // lines and their blink states differ in number; nothing was drawn and no
  // blink advanced.
  kRefused,
};

// The packed CLUT word of palette slot `palette` (16 per row from
// (768, 496)).
[[nodiscard]] std::uint16_t IllustrationClut(std::uint32_t palette) noexcept;

// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
// Draws the sprite's tiles that fall in the content panel's rows 39-184 after
// scrolling by 13 pixels per line, advancing `blink` when the sprite blinks.
DrawResult DrawIllustration(const Content::HelpPageSprite& sprite,
                            BlinkState& blink, std::int32_t scroll_position,
                            IllustrationTarget& target);

struct DiagramLine {
  std::int16_t x0 = 0;
  std::int16_t y0 = 0;
  std::int16_t x1 = 0;
  std::int16_t y1 = 0;
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;

  friend bool operator==(const DiagramLine&, const DiagramLine&) = default;
};

class DiagramLineTarget {
 public:
  virtual ~DiagramLineTarget() = default;
  // Queues the flat line.
  virtual void DrawLine(const DiagramLine& line) = 0;
};

// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines). Advances every blinking line's state, then draws the
// shown lines with an end inside the content panel; `blinks` holds one state
// per line.
DrawResult DrawDiagramLines(std::span<const Content::HelpPageLine> lines,
                            std::span<BlinkState> blinks,
                            std::int32_t scroll_position,
                            DiagramLineTarget& target);
}  // namespace VS::Menu::manual
