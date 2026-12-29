#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <span>

namespace VS::Content {
struct HelpBlink;
struct HelpPageLine;
struct HelpPageSprite;
}  // namespace VS::Content

// The manual's illustrations (MENUE.PRG 494.c:481-511, 619-713, 883-960):
// the atlas sprites and diagram lines of a help page with their blinks.
namespace VS::Menu::manual {
inline constexpr std::int16_t kTileHeight = 16;
inline constexpr std::int32_t kMaxSpriteTiles = 768;
inline constexpr std::int32_t kMaxCluts = 256;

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

// A clipped tile. Its topic supplies the image coordinates and palette row.
struct IllustrationTile {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::uint32_t tile = 0;
  std::uint32_t palette = 0;
  std::int16_t width = 0;
  std::int16_t height = 0;
  bool four_bit = false;

  friend bool operator==(const IllustrationTile&,
                         const IllustrationTile&) = default;
};

class IllustrationTarget {
 public:
  virtual ~IllustrationTarget() = default;
  virtual void DrawTile(const IllustrationTile& tile) = 0;
};

enum class DrawResult : std::uint8_t {
  kDrawn,
  // The blink hid the content.
  kHidden,
  // The sprite's tiles do not cover it or lie past the atlas limits, or the
  // lines and their blink states differ in number; nothing was drawn and no
  // blink advanced.
  kRefused,
};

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
