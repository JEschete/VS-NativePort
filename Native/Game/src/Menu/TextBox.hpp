#pragma once
// BATTLE.PRG's live text boxes, their selection, their ordering tables and the
// scene notification state (src/BATTLE/BATTLE.PRG/5BF94.c).
// TextBoxStateLive.cpp reads and writes the boxes; ModuleData.cpp fills the two
// tables from the module image.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Legacy/Psx.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/TextBoxState.hpp"
#include "Menu/TextBoxUpdate.hpp"

namespace VS::Menu {
// Each original subject occupies two 12-byte half-rows. The next word
// after item 489 belongs to the puzzle timer.
inline constexpr std::size_t kNoticeItemCount = 32;
inline constexpr std::size_t kNotificationItemNameBytes = 24;
using ItemNoticeName = std::array<char, kNotificationItemNameBytes>;
using NotificationItemNames = std::array<ItemNoticeName, kNoticeItemCount>;

// decomp: D_800EB9D8 (src/BATTLE/BATTLE.PRG/5BF94.c:364): the scene
// notification's heap text, null while none is shown.
extern std::int32_t* sceneNotificationBuffer;
// decomp: D_800EBF58 (src/BATTLE/BATTLE.PRG/5BF94.c:391): every second row
// names an item from 0x1CA.
extern NotificationItemNames kNotificationItemNames;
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

// D_800F4CD0's words: three buffers of 34 tags.
inline constexpr std::size_t kTextBoxOrderingWords = 102;
// The tags each box draws into in the bound buffer.
inline constexpr std::size_t kTextBoxOrderingTagsPerBox = 4;
static_assert(kTextBoxOrderingBufferCount * kTextBoxOrderingTags ==
              kTextBoxOrderingWords);
static_assert(kTextBoxCount * kTextBoxOrderingTagsPerBox <=
              kTextBoxOrderingTags);

// The text boxes' ordering tables: three buffers of 34 tags the boxes draw
// into in turn, four tags per box, and the buffer bound this frame. The tags
// link to one another by address, so the tables stay inside the object; a
// saved copy assigned back restores them in place.
class TextBoxOrdering {
 public:
  // Clears buffer `index`'s tags and binds it. An index past the last buffer
  // is refused and leaves the tables and the binding unchanged.
  bool Begin(std::uint8_t index);
  [[nodiscard]] std::uint8_t Buffer() const { return buffer_; }
  [[nodiscard]] bool Bound() const { return bound_; }
  // The bound buffer's tags, empty until a buffer is bound.
  [[nodiscard]] std::span<std::uint32_t> Active();
  // Every buffer's tags.
  [[nodiscard]] std::span<const std::uint32_t> Tables() const {
    return tables_;
  }

 private:
  // decomp: D_800F4CD0 (BATTLE/BATTLE.PRG src/BATTLE/BATTLE.PRG/5BF94.c:420)
  std::array<std::uint32_t, kTextBoxOrderingWords> tables_{};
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
