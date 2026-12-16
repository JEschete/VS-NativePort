#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Legacy/Psx.hpp"

namespace VS::Content {
struct HelpArt;
}  // namespace VS::Content

// Bindings from the manual illustration cores (ManualIllustration.hpp) to the
// help files, the scroll position, VRAM and the current frame's primitive
// buffer, keeping the original call shapes for MENUE.PRG's callers. Buffers
// outside a live game heap payload, records that run past theirs, art that
// does not fit the VRAM grids and packets that do not fit are refused with a
// throttled warning.
namespace VS::Menu::manual {
struct VisibilityAnimation;

// UploadHelpArt into VRAM. False after a logged refusal.
[[nodiscard]] bool LiveUploadHelpArt(const Content::HelpArt& art);
// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
// `data` points into the help text file.
void LiveDrawIllustration(std::int16_t* data);
// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
void LiveDrawDiagramLines();
// LiveDrawDiagramLines over an owned help text instead of helpText.
void LiveDrawOwnedDiagramLines(std::int16_t* help_text);
// decomp: MENUE.PRG getAnimationState (src/MENU/MENUE.PRG/494.c:944; was
// _getAnimationState). Returns 0 after a logged refusal of a null state.
std::int16_t LiveAdvanceVisibilityAnimation(VisibilityAnimation* state);
// Refusals logged since start-up.
[[nodiscard]] std::uint64_t LiveIllustrationRefusalCount();
}  // namespace VS::Menu::manual
