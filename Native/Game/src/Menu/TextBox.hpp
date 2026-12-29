#pragma once
// BATTLE.PRG's live text boxes, their selection, their layers and the
// scene notification state (src/BATTLE/BATTLE.PRG/5BF94.c).
// TextBoxStateLive.cpp reads and writes the boxes.
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBoxState.hpp"
#include "Menu/TextBoxUpdate.hpp"
#include "Render/DrawPolygon.hpp"

namespace VS::Menu {
// decomp: D_800EB9D8 (src/BATTLE/BATTLE.PRG/5BF94.c:364): the scene
// notification's heap text, null while none is shown.
extern std::int32_t* sceneNotificationBuffer;
// decomp: D_800EBF58 (src/BATTLE/BATTLE.PRG/5BF94.c:391): every second row
// names an item from 0x1CA.
// Lock subjects now resolve through the item catalog.
// decomp: D_800EC2D8 (src/BATTLE/BATTLE.PRG/5BF94.c:396): each information
// header sprite's texture word.
extern std::uint32_t kInformationHeaderSpriteWords[kInformationHeaderCount];
// decomp: D_800F4E68 (src/BATTLE/BATTLE.PRG/5BF94.c:421): the ticks a timed
// notification stays up.
extern std::uint8_t sceneNotificationTimer;
// decomp: D_800F4E69 (src/BATTLE/BATTLE.PRG/5BF94.c:422): set when the
// notification closes by itself.
extern std::uint8_t sceneNotificationTimed;
// decomp: textBoxSelector (src/BATTLE/BATTLE.PRG/5BF94.c:423)
extern TextBoxSelectorState textBoxSelector;
// decomp: vs_battle_textBoxes (src/BATTLE/BATTLE.PRG/battleUi.h:304)
extern TextBoxState textBoxes[kTextBoxCount];

struct TextBoxDraws {
  std::vector<Render::DrawPolygon> backdrop;
  std::vector<Render::DrawPolygon> frame;
  std::vector<Render::DrawPolygon> glyphs;
};

// Draws become field-owned at submission. Only the active batch needs storage.
class TextBoxOrdering {
 public:
  bool Begin(std::uint8_t index);
  [[nodiscard]] std::uint8_t Buffer() const { return buffer_; }
  [[nodiscard]] bool Bound() const { return bound_; }
  [[nodiscard]] TextBoxDraws& Box(std::size_t index) {
    return boxes_.at(index);
  }
  [[nodiscard]] bool Submit(std::int32_t depth) const;

 private:
  // decomp: D_800F4CD0 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:420)
  std::array<TextBoxDraws, kTextBoxCount> boxes_{};
  // decomp: D_800EB9CE (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:361):
  // the module image byte is 0.
  std::uint8_t buffer_ = 0;
  // decomp: D_800F51B8 (src/BATTLE/BATTLE.PRG/5BF94.c:426): the ordering table
  // the boxes draw into this frame, four entries per box.
  // The original pointer is null until the first buffer is bound.
  bool bound_ = false;
};

// The session's text box ordering.
[[nodiscard]] TextBoxOrdering& SessionTextBoxOrdering();
}  // namespace VS::Menu
