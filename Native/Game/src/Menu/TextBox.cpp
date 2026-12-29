// BATTLE.PRG's live text boxes, their selection and the scene notification
// state.
#include "Menu/TextBox.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBoxState.hpp"
#include "Render/FieldDraws.hpp"

namespace VS::Menu {
// decomp: D_800EB9D8 (src/BATTLE/BATTLE.PRG/5BF94.c:364)
std::int32_t* sceneNotificationBuffer;

// decomp: D_800EBF58 (src/BATTLE/BATTLE.PRG/5BF94.c:391); contents: module
// image (ModuleData.cpp).
// Replaced by the shared catalog in Battle/TextBoxes.cpp.

// decomp: D_800EC2D8 (src/BATTLE/BATTLE.PRG/5BF94.c:396); contents: module
// image (ModuleData.cpp).
std::uint32_t kInformationHeaderSpriteWords[kInformationHeaderCount];

// decomp: D_800F4E68 (src/BATTLE/BATTLE.PRG/5BF94.c:421)
std::uint8_t sceneNotificationTimer;

// decomp: D_800F4E69 (src/BATTLE/BATTLE.PRG/5BF94.c:422)
std::uint8_t sceneNotificationTimed;

// decomp: textBoxSelector (src/BATTLE/BATTLE.PRG/5BF94.c:423)
TextBoxSelectorState textBoxSelector;

// decomp: vs_battle_textBoxes (src/BATTLE/BATTLE.PRG/battleUi.h:304)
TextBoxState textBoxes[kTextBoxCount];

namespace {
TextBoxOrdering sessionTextBoxOrdering;
}  // namespace

bool TextBoxOrdering::Begin(std::uint8_t index) {
  if (index >= kTextBoxOrderingBufferCount) {
    return false;
  }
  buffer_ = index;
  bound_ = true;
  for (auto& box : boxes_) {
    box.backdrop.clear();
    box.frame.clear();
    box.glyphs.clear();
  }
  return true;
}

bool TextBoxOrdering::Submit(std::int32_t depth) const {
  if (!bound_) return false;
  std::size_t count = 0;
  for (const auto& box : boxes_) {
    count += box.glyphs.size() + box.frame.size() + box.backdrop.size();
  }
  if (!count) return true;
  if (count > Render::RemainingFieldDraws()) return false;
  std::vector<Render::DrawPolygon> batch;
  batch.reserve(count);
  // Equal-depth field draws run newest first. Box zero paints first, with
  // its backdrop below the frame and its glyphs above it.
  for (auto box = boxes_.rbegin(); box != boxes_.rend(); ++box) {
    batch.insert(batch.end(), box->glyphs.begin(), box->glyphs.end());
    batch.insert(batch.end(), box->frame.begin(), box->frame.end());
    batch.insert(batch.end(), box->backdrop.begin(), box->backdrop.end());
  }
  return Render::SubmitSceneOverlay(depth, batch);
}

TextBoxOrdering& SessionTextBoxOrdering() { return sessionTextBoxOrdering; }
}  // namespace VS::Menu
