#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

namespace VS::Content {
struct HelpArt;
struct HelpPageLine;
struct HelpPageSprite;
}  // namespace VS::Content

// Bindings from the manual illustration cores (ManualIllustration.hpp) to VRAM
// and the current frame's primitive buffer. Art that does not fit the VRAM
// grids, sprites the cores refuse and packets that do not fit are refused with
// a throttled warning.
namespace VS::Menu::manual {
struct BlinkState;

// UploadHelpArt into VRAM. False after a logged refusal.
[[nodiscard]] bool LiveUploadHelpArt(const Content::HelpArt& art);
// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
void LiveDrawIllustration(const Content::HelpPageSprite& sprite,
                          BlinkState& blink, std::int32_t scroll_position);
// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
void LiveDrawDiagramLines(std::span<const Content::HelpPageLine> lines,
                          std::span<BlinkState> blinks,
                          std::int32_t scroll_position);
// Refusals logged since start-up.
[[nodiscard]] std::uint64_t LiveIllustrationRefusalCount();
}  // namespace VS::Menu::manual
