// Hand-maintained (tools/port/owned.csv).
// Live binding for the gazette rows (GazetteRows.hpp): implements the hosts
// over the frame's packets, the menu framework's rows and cursor memory, the
// settings and the score screen's strings.
#include "Menu/Score/GazetteRowsLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

#include "Battle/StatusEffects.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Score/GazetteRows.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Render/Display.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Legacy::GpuHandle;

namespace VS::Menu::Score {
namespace {
// The rows link before the overlay ordering table's third entry and the
// arrow before its second (238.c:79, 107).
constexpr std::size_t kRowOrderingEntry = 2;
constexpr std::size_t kArrowOrderingEntry = 1;
constexpr Framework::Layer kRowLayer{
    .base = Framework::LayerBase::kOverlay,
    .slot = static_cast<int>(kRowOrderingEntry),
};
constexpr std::size_t kLineWords = 7;
constexpr std::uint32_t kLineTag = 0x06000000U;
constexpr std::uint32_t kLinkMask = 0xFFFFFFU;
// vs_getRGB0(Tile, 0, 0, 0).
constexpr int kShadowTileCode = 0x60000000;
constexpr std::size_t kSpriteDrawModeWord = 1;
constexpr std::size_t kSpriteTextureWord = 4;
// _menuText's halfwords: the offsets, then the strings.
constexpr std::size_t kMenuTextHalfwords = std::size(menuText);
// A top menu row's two text entries: the name and no description.
constexpr std::size_t kTextPerRow = 2;
// D_800F4EE8.cursorMemories[2] and [3].
constexpr std::size_t kTopMenuCursorRow = 2;
constexpr std::size_t kTopMenuFirstRow = 3;

// The arrow animation and the top menu's step, MENU9.PRG program state (238.c's
// statics are bss).
struct RowsProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  ScrollableRowAnimation animation;
  TopMenuState top_menu;
};
RowsProgramState& RowsState() {
  return Framework::ProgramState<RowsProgramState>();
}
std::uint64_t refusals = 0;

void Refuse(std::string_view what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.score", "gazette rows: {} ({} refusals)", what,
                      refusals);
  }
}

[[nodiscard]] std::uint32_t* RowOrderingEntry() {
  auto* table = static_cast<std::uint32_t*>(
      VS::Render::FrameScratchpad().overlay_ordering_table);
  return table == nullptr ? nullptr : table + kRowOrderingEntry;
}

class LiveScrollableRow final : public ScrollableRowHost {
 public:
  LiveScrollableRow(Framework::Context& framework, Framework::MenuRow& row,
                    std::uint32_t* before)
      : framework_(framework), row_(row), before_(before) {}

  int FrameBufferIndex() override { return VS::Render::frameBuf; }
  std::span<const std::uint8_t> Text(const Framework::MenuRow& row) override {
    return Framework::MenuRowText(framework_.state, row);
  }
  void DrawScrollArrow(const ScrollArrowSprite& arrow) override {
    std::uint32_t* packet = Render::QueueLiveSpriteWithTexturePage(
        arrow.brightness, static_cast<int>(arrow.position),
        static_cast<int>(arrow.size),
        before_ - (kRowOrderingEntry - kArrowOrderingEntry));
    packet[kSpriteTextureWord] = arrow.texture;
  }
  int DrawGlyph(std::uint32_t character, int x) override {
    return Framework::DrawFeatheredRowCharacter(framework_, character, x, row_,
                                                kRowLayer);
  }
  std::uint32_t GradientStopColor(std::uint32_t gradient,
                                  std::uint32_t color_index,
                                  int brightness) override {
    return Framework::GradientStopColor(framework_, gradient, color_index,
                                        brightness);
  }
  void AddGradientLine(const GradientLine& line) override {
    std::uint32_t* packet = Render::ReserveLivePrimitiveWords(kLineWords);
    if (packet == nullptr) {
      Refuse("no room for a row background line");
      return;
    }
    packet[0] = (*before_ & kLinkMask) | kLineTag;
    std::ranges::copy(line, packet + 1);
    *before_ = GpuHandle(packet);
    VS::Render::FrameScratchpad().primitive_cursor = packet + kLineWords;
  }
  void AddShadowTile(std::uint32_t position, std::uint32_t size) override {
    Render::InsertLiveThreeWordPrimitive(before_, kShadowTileCode,
                                         static_cast<int>(position),
                                         static_cast<int>(size));
  }
  void AddReflection(const ReflectionSprite& reflection) override {
    std::uint32_t* packet = Render::QueueLiveSprite(
        reflection.brightness, static_cast<int>(reflection.position),
        static_cast<int>(reflection.size), before_);
    packet[kSpriteDrawModeWord] = reflection.draw_mode;
    packet[kSpriteTextureWord] = reflection.texture;
  }
  void Refuse(const char* reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
  Framework::MenuRow& row_;
  std::uint32_t* before_;
};

// _menuText's string at offset entry `choice`, or null when the entry or
// its offset is outside the table.
[[nodiscard]] char* TopMenuChoiceText(std::size_t choice) {
  if (choice >= kMenuTextHalfwords) return nullptr;
  const std::size_t offset = menuText[choice];
  if (offset >= kMenuTextHalfwords) return nullptr;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return reinterpret_cast<char*>(&menuText[offset]);
}

class LiveGazetteMenu final : public GazetteMenuHost {
 public:
  explicit LiveGazetteMenu(Framework::Context& framework, char** text = nullptr)
      : framework_(framework), text_(text) {}

  void ListTopMenuChoices() override {
    listed_.assign(kTopMenuChoiceCount * kTextPerRow, nullptr);
    for (std::size_t choice = 0; choice < kTopMenuChoiceCount; ++choice) {
      listed_[choice * kTextPerRow] = TopMenuChoiceText(choice);
      if (listed_[choice * kTextPerRow] == nullptr) {
        Score::Refuse("top menu text offset outside _menuText");
      }
    }
    text_ = listed_.data();
  }
  std::uint8_t GazetteRow() override {
    return VS::Battle::menu9CursorMemory.gazette_row;
  }
  void SetTopMenuCursor(TopMenuCursor cursor) override {
    VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kTopMenuCursorRow] = cursor.row;
    VS::Menu::Framework::SessionMenuMemory().cursor_memories[kTopMenuFirstRow] =
        cursor.first_row;
  }
  std::uint8_t TopMenuCursorRow() override {
    return VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kTopMenuCursorRow];
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t setting) override {
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(setting);
  }
  void ShowRows(std::int32_t row_info,
                std::span<const std::int32_t> row_types) override {
    Framework::CreateMenuRows(
        framework_, static_cast<int>(row_types.size()), row_info,
        Framework::LegacyRowTexts(text_, row_types.size()), row_types);
  }
  std::int32_t SelectedRow() override {
    return Framework::GetSelectedRow(framework_);
  }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearMenuExcept(framework_, row);
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    Framework::FlyOutRowsAndHoistSelection(framework_, row, offset);
  }
  std::int32_t MenuRowsIdle() override {
    return Framework::AreMenuRowsIdle(framework_) ? 1 : 0;
  }
  void Refuse(const char* reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
  char** text_;
  std::vector<char*> listed_;
};
}  // namespace

// decomp: MENU9.PRG renderScrollableMenuItem
// (src/MENU/MENU9.PRG/238.c:61; was _renderScrollableMenuItem), 80102A7C
void RenderLiveScrollableRow(Framework::MenuRow* row) {
  if (row == nullptr) {
    Refuse("scrollable row without a row or an ordering table");
    return;
  }
  Framework::WithLiveContext([row](Framework::Context& framework) {
    RenderOwnedScrollableRow(framework, *row);
  });
}

void RenderOwnedScrollableRow(Framework::Context& framework,
                              Framework::MenuRow& row) {
  std::uint32_t* before = RowOrderingEntry();
  if (before == nullptr) {
    Refuse("scrollable row without a row or an ordering table");
    return;
  }
  LiveScrollableRow host(framework, row, before);
  RenderScrollableRow(host, RowsState().animation, row);
}

// decomp: MENU9.PRG setRows (src/MENU/MENU9.PRG/238.c:203; was _setRows),
// 80102E10
void RestoreLiveTopMenuCursor(int row_count, int absolute_row, char* text[]) {
  if (text == nullptr && row_count > 0) {
    Refuse("top menu rows without text");
    return;
  }
  Framework::WithLiveContext([&](Framework::Context& framework) {
    LiveGazetteMenu host(framework, text);
    RestoreTopMenuCursor(host, row_count, absolute_row);
  });
}

// decomp: MENU9.PRG getSelectedRow (src/MENU/MENU9.PRG/238.c:235; was
// _getSelectedRow), 80102F0C
int LiveSelectedTopMenuRow() {
  return Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    return GetSelectedTopMenuRow(host);
  });
}

// decomp: MENU9.PRG topMenu (src/MENU/MENU9.PRG/238.c:1435; was _topMenu),
// 80104BD0
int UpdateLiveTopMenu(int initialize) {
  return Framework::WithLiveContext(
      [initialize](Framework::Context& framework) {
        return UpdateOwnedTopMenu(framework, initialize);
      });
}

int UpdateOwnedTopMenu(Framework::Context& framework, int initialize) {
  LiveGazetteMenu host(framework);
  return UpdateTopMenu(host, RowsState().top_menu, initialize);
}

// decomp: MENU9.PRG clearMenuExceptRow8 (src/MENU/MENU9.PRG/238.c:265; was
// _clearMenuExceptRow8), 80102FB8
void ClearLiveMenuExceptRow8() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    ClearMenuExceptRow8(host);
  });
}

// decomp: MENU9.PRG menuReady (src/MENU/MENU9.PRG/238.c:271; was _menuReady),
// 80102FD8
void PollLiveMenuReady() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    PollMenuReady(host);
  });
}

ScrollableRowAnimation& LiveScrollableRowAnimation() {
  return RowsState().animation;
}

TopMenuState& LiveTopMenuState() { return RowsState().top_menu; }

std::uint64_t LiveGazetteRowsRefusals() noexcept { return refusals; }
}  // namespace VS::Menu::Score
