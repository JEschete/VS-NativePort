// Hand-maintained (tools/port/owned.csv).
#include "Menu/Framework/Framework.hpp"  // NOLINT(build/include): native C++ interface.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Battle/FloatingLabelPlacementLive.hpp"
#include "Battle/HudLayout.hpp"
#include "Content/BattleNotices.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeText.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Input/Bindings.hpp"
#include "Input/Pad.hpp"
#include "Items/GearShortcuts.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/CategoryIcons.hpp"
#include "Menu/Inventory/EquipmentRows.hpp"
#include "Menu/VariableText.hpp"
#include "Platform/Enhancements.hpp"
#include "Render/EncodedText.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFont.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Menu::Framework {
using Content::OverlayLoadResult;

struct NativeRowLabel {
  std::string id;
  Content::NativeText tokens;
  Content::NativeFont font;
  int text_width = 0;
};

namespace {
// VS::Core::TextCode and the row text's end.
constexpr std::uint8_t kTextNonPrinting = 0xE5;
constexpr std::uint8_t kTextTerminator = 0xE7;
constexpr std::uint8_t kTextChunkSize = 0xF8;
constexpr std::uint8_t kTextSpacing = 0xFA;
constexpr std::uint8_t kRowTextEnd = 0xFF;
constexpr int kRowTextScrollPause = 30;
constexpr int kRowTextScrollStep = 6;
constexpr int kCountIndent = 16;
constexpr std::uint32_t kDecimalRadix = 10;
// A text chunk opens with its code and a zero byte.
constexpr std::size_t kChunkHeaderBytes = 2;
constexpr auto kMessageEnd = kChunkHeaderBytes + kInformationMessageCopyBytes;

// The pad bits the menus read (PADLup, PADLdown, PADRup, PADRright,
// PADRdown).
constexpr std::uint32_t kPadLUp = 0x1000;
constexpr std::uint32_t kPadLRight = 0x2000;
constexpr std::uint32_t kPadLDown = 0x4000;
constexpr std::uint32_t kPadLLeft = 0x8000;
constexpr std::uint32_t kPadRUp = 0x10;
constexpr std::uint32_t kPadRRight = 0x20;
constexpr std::uint32_t kPadRDown = 0x40;
constexpr std::uint32_t kPadRLeft = 0x80;

using Render::InterfacePalette;
constexpr Layer kOverlayFront{.base = LayerBase::kOverlay, .slot = 0};
constexpr Layer kRowIconLayer{.base = LayerBase::kOverlay, .slot = 1};
constexpr Layer kRowLayer{.base = LayerBase::kOverlay, .slot = 2};
constexpr Layer kRowShadowLayer{.base = LayerBase::kOverlay, .slot = 3};
constexpr Layer kActionCostLayer{.base = LayerBase::kScene, .slot = -1};
constexpr Layer kButtonPromptLayer{.base = LayerBase::kScene, .slot = -3};

// Row geometry and colours.
constexpr int kScreenWidth = 320;
constexpr int kRowHeight = 12;
constexpr int kRowSpacing = 16;
constexpr int kFirstRowY = 18;
constexpr int kRowTextIndent = 6;
constexpr int kIconRowTextIndent = 22;
constexpr unsigned kTextIndentingIcons = 23;
constexpr int kRowFontPaletteBase = 4;
constexpr int kUnselectablePalette = 3;
constexpr int kGradientStops = 8;
constexpr int kFullBrightness = 128;
constexpr int kShadowOffset = 2;
constexpr int kSubTextIndent = 10;
constexpr std::uint8_t kBackgroundWidthStepMask = 7;
constexpr std::uint8_t kBackgroundWidthMask = 0xF;
constexpr int kIconSize = 16;
constexpr std::uint32_t kStepMask = 0xF;

// _getMenuItemGradientColor: the first nine stops blend these colours.
constexpr std::uint32_t kBlendedGradientStops = 9;
constexpr std::uint32_t kGradientTopFrom = 0x6B4100;
constexpr std::uint32_t kGradientTopTo = 0x6C8219;
constexpr std::uint32_t kGradientBottomFrom = 0x330500;
constexpr std::uint32_t kGradientBottomTo = 0x262801;
constexpr int kGradientTableShift = 3;
constexpr std::int64_t kGradientTableBias = 2;

// The rows' slide steps (rowAnimationSteps) are searched over 1..15.
constexpr int kSlideSteps = 16;
constexpr int kSlideJump = 32;

// A row type's icon (bits 26..31) and material (bits 16..18).
constexpr int kRowIconShift = 26;
constexpr int kMaterialShift = 16;
constexpr std::uint32_t kMaterialMask = 7;

struct Sprite {
  int brightness = Render::kInterfaceNeutral;
  std::uint32_t position = 0;
  std::uint32_t size = 0;
  Render::InterfaceSample texture{};
};

void EmitSprite(Context& ctx, Layer layer, const Sprite& sprite) {
  ctx.host.DrawSprite(layer, sprite.texture,
                      {sprite.brightness, static_cast<int>(sprite.position),
                       static_cast<int>(sprite.size)});
}

Render::DrawCorner Corner(int x, int y, std::uint32_t color) {
  return {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
          static_cast<std::uint8_t>(color),
          static_cast<std::uint8_t>(color >> kByteShift),
          static_cast<std::uint8_t>(color >> kHalfwordShift)};
}

Render::DrawPolygon Panel(const Box& box, std::uint32_t left,
                          std::uint32_t right) {
  return {.material = {.gouraud = true,
                       .solid_blend = Render::BlendMode::kAverage,
                       .dither = true},
          .corner_count = Render::kDrawQuadCorners,
          .corners = {Corner(box.x, box.y, left),
                      Corner(box.x + box.w, box.y, right),
                      Corner(box.x, box.y + box.h, left),
                      Corner(box.x + box.w, box.y + box.h, right)}};
}

int DrawRowCell(Context& ctx, const Render::FontStyle& style,
                std::uint32_t glyph, int x, int y) {
  const auto widths = ctx.tables.glyph_widths;
  const int advance = Render::VariableWidthGlyphAdvance(style, widths, glyph);
  if (glyph == Render::kTextSpaceGlyph) return x + advance;
  const auto sample = Render::VariableGlyphSample(style, glyph);
  if (!sample || glyph >= widths.size()) {
    ctx.host.Refuse("row glyph outside the font or palette");
    return x;
  }
  constexpr auto kCell = Render::kVariableFontCellSize;
  EmitSprite(ctx, kRowLayer,
             {.brightness = static_cast<int>(style.color),
              .position = PackXy(x, y),
              .size = PackXy(kCell, kCell),
              .texture = *sample});
  return x + advance;
}

[[nodiscard]] std::uint32_t Word(int value) {
  return static_cast<std::uint32_t>(value);
}

[[nodiscard]] int AnimationStep(Context& ctx, int index) {
  const auto steps = ctx.tables.row_animation_steps;
  if (index < 0 || static_cast<std::size_t>(index) >= steps.size()) {
    ctx.host.Refuse(
        std::format("row animation step {} outside the table", index));
    return 0;
  }
  return steps[static_cast<std::size_t>(index)];
}

// _renderMenuItems: a row above its target lands on the step before the
// first one (1..15) at which it would reach the target.
[[nodiscard]] int StepDownTo(Context& ctx, int target, int origin) {
  int step = 1;
  while (step < kSlideSteps && target + AnimationStep(ctx, step) < origin) {
    ++step;
  }
  return target + AnimationStep(ctx, step - 1);
}

[[nodiscard]] int StepUpTo(Context& ctx, int target, int origin) {
  int step = 1;
  while (step < kSlideSteps && origin < target - AnimationStep(ctx, step)) {
    ++step;
  }
  return target - AnimationStep(ctx, step - 1);
}

// The cursor memory of a menu: the row and page a list reopens at.
struct CursorMemory {
  int row = 0;
  int page = 0;
};

[[nodiscard]] std::optional<std::size_t> MemoryIndex(Context& ctx, int menu) {
  const auto at = static_cast<std::size_t>(menu) * 2;
  if (menu < 0 || at + 1 >= ctx.host.MenuMemory().size()) {
    ctx.host.Refuse(std::format("cursor memory {} outside the record", menu));
    return std::nullopt;
  }
  return at;
}

[[nodiscard]] CursorMemory RecalledCursor(Context& ctx, int menu) {
  const auto at = MemoryIndex(ctx, menu);
  if (!at) {
    return {};
  }
  if (*at == menu_memory_layout::kSelectedEquipmentOffset) {
    return {.row = ctx.state.equipment_row, .page = ctx.state.equipment_page};
  }
  const auto memory = ctx.host.MenuMemory();
  return {.row = memory[*at], .page = memory[*at + 1]};
}

void RememberCursor(Context& ctx, int menu, const CursorMemory& cursor) {
  const auto at = MemoryIndex(ctx, menu);
  if (!at) {
    return;
  }
  if (*at == menu_memory_layout::kSelectedEquipmentOffset) {
    ctx.state.equipment_row = cursor.row;
    ctx.state.equipment_page = cursor.page;
    return;
  }
  const auto memory = ctx.host.MenuMemory();
  memory[*at] = static_cast<std::uint8_t>(cursor.row);
  memory[*at + 1] = static_cast<std::uint8_t>(cursor.page);
}

// vs_mainMenu_addMenuActions and vs_mainmenu_setMenuRows: each entry keeps
// 26 name bytes and 92 description bytes, each closed by two terminators.
void FillItems(std::span<ItemText> items, std::span<const RowText> texts,
               std::span<const std::int32_t> row_types) {
  for (std::size_t i = 0; i < items.size(); ++i) {
    ItemText& item = items[i];
    item.flags = row_types[i];
    const RowText& text = texts[i];
    if (!text.name.empty()) {
      const std::size_t count = std::min(text.name.size(), kRowNameCopyBytes);
      std::copy_n(text.name.begin(), count, item.name.begin());
      std::fill(item.name.begin() + static_cast<std::ptrdiff_t>(count),
                item.name.end(), kTextTerminator);
    } else {
      item.name[0] = kTextTerminator;
      item.name[1] = kTextTerminator;
    }
    if (!text.description.empty()) {
      item.description[0] = kTextChunkSize;
      item.description[1] = 0;
      const std::size_t count =
          std::min(text.description.size(), kRowDescriptionCopyBytes);
      std::copy_n(text.description.begin(), count,
                  item.description.begin() + kChunkHeaderBytes);
      std::fill(item.description.begin() +
                    static_cast<std::ptrdiff_t>(count + kChunkHeaderBytes),
                item.description.end(), kTextTerminator);
    } else {
      item.description[0] = kTextTerminator;
      item.description[1] = kTextTerminator;
    }
  }
}

// The entry `index` of a list, or null when the list is shorter.
[[nodiscard]] ItemText* ListItem(Context& ctx, ItemList list, int index) {
  const auto items = ctx.host.Items(list);
  if (index < 0 || static_cast<std::size_t>(index) >= items.size()) {
    ctx.host.Refuse(std::format("item {} outside the list", index));
    return nullptr;
  }
  return &items[static_cast<std::size_t>(index)];
}

[[nodiscard]] std::span<const std::uint8_t> ItemName(Context& ctx,
                                                     ItemList list, int index) {
  const ItemText* item = ListItem(ctx, list, index);
  return item != nullptr ? std::span<const std::uint8_t>(item->name)
                         : std::span<const std::uint8_t>();
}

[[nodiscard]] std::int32_t ItemFlags(Context& ctx, ItemList list, int index) {
  const ItemText* item = ListItem(ctx, list, index);
  return item != nullptr ? item->flags : 0;
}

void ShowItemDescription(Context& ctx, ItemList list, int index) {
  const ItemText* item = ListItem(ctx, list, index);
  if (!item) return;
  const auto& menu = ctx.state.main_menu;
  const auto& labels =
      list == ItemList::kRows ? menu.list_text : menu.action_text;
  if (static_cast<std::size_t>(index) < labels.size()) {
    const auto& ids = labels[static_cast<std::size_t>(index)];
    if (ids.help) {
      if (ids.slot_count) {
        ctx.host.ShowSlotCount(*ids.help, *ids.slot_count);
      } else {
        ctx.host.ShowItemHelp(*ids.help, ids.detail);
      }
      return;
    }
  }
  SetInformationMessage(ctx, item->description);
}

void AppendRowText(MenuRow& row, RowTextState& owned, std::size_t slot,
                   std::size_t& at, std::uint8_t code) {
  if (at < row.text.size()) {
    row.text[at] = code;
  } else {
    if (owned.overflow.empty()) {
      owned.overflow.assign(row.text.begin(), row.text.end());
      row.text.back() = kRowTextEnd;
      row.native_text_slot = static_cast<std::uint32_t>(slot + 1);
    }
    owned.overflow.push_back(code);
  }
  ++at;
}

void CopyRowText(Context& ctx, MenuRow& row, std::size_t slot,
                 std::span<const std::uint8_t> text) {
  RowTextState& owned = ctx.state.row_text[slot];
  std::size_t output = 0;
  for (std::size_t source = 0; source < text.size(); ++source) {
    const auto code = text[source];
    if (code == kTextSpacing) {
      if (++source == text.size()) break;
      AppendRowText(row, owned, slot, output, code);
      AppendRowText(row, owned, slot, output, text[source]);
    } else if (code == kTextTerminator) {
      AppendRowText(row, owned, slot, output, kRowTextEnd);
      return;
    } else if (code < kTextNonPrinting) {
      AppendRowText(row, owned, slot, output, code);
    }
  }
  ctx.host.Refuse("menu row source text without an end");
  AppendRowText(row, owned, slot, output, kRowTextEnd);
}

void AdvanceRowTextScroll(RowTextState& state, std::size_t next) {
  const bool ended = next == 0;
  if (ended && state.scroll_start == 0) return;
  const int delay = ended || state.scroll_start == 0 ? kRowTextScrollPause
                                                     : kRowTextScrollStep;
  if (++state.scroll_frames < delay) return;
  state.scroll_frames = 0;
  state.scroll_start = next;
}

bool DrawRowLabel(Context& ctx, const MenuRow& row, int pen,
                  std::optional<std::uint32_t> feather = {}) {
  if (!row.native_text_slot ||
      row.native_text_slot > ctx.state.row_text.size()) {
    return false;
  }
  auto& state = ctx.state.row_text[row.native_text_slot - 1];
  if (!state.label) return false;
  const auto& label = *state.label;
  int width = label.text_width > 0 ? label.text_width : row.x + row.w - pen;
  if (row.count != 0) {
    width -= kCountIndent;
    constexpr int kCountDigitStep = 5;
    for (std::uint32_t count = row.count; count >= kDecimalRadix;
         count /= kDecimalRadix) {
      width -= kCountDigitStep;
    }
  }
  const auto palette = row.font_color != 0
                           ? row.font_color
                           : row.unselectable * kUnselectablePalette;
  const auto window = Render::LayoutNativeTextRow(
      label.tokens, label.font, width, state.scroll_start,
      static_cast<std::uint8_t>(palette));
  if (!window) {
    ctx.host.Refuse(label.id + ": " + window.error());
    return true;
  }
  if (auto* text = Render::LiveFieldText()) {
    const auto fade = !feather   ? Render::RowFade::kNone
                      : *feather ? Render::RowFade::kOut
                                 : Render::RowFade::kIn;
    text->Row(window->layout, pen, row.y, fade);
    AdvanceRowTextScroll(state, window->next_token);
    return true;
  }
  for (const auto& glyph : window->layout.glyphs) {
    const auto cell = Render::VariableLayoutCell(glyph);
    const auto x = pen + static_cast<int>(glyph.x);
    if (feather) {
      auto painted = row;
      painted.font_color = glyph.palette;
      painted.unselectable = 0;
      DrawFeatheredRowCharacter(ctx, cell | *feather, x, painted, kRowLayer);
    } else {
      auto style = ctx.host.FontStyle();
      style.palette_offset =
          static_cast<std::uint8_t>(kRowFontPaletteBase + glyph.palette);
      DrawRowCell(ctx, style, cell, x, row.y);
    }
  }
  AdvanceRowTextScroll(state, window->next_token);
  return true;
}

// The glyphs of a row's text up to its end; 0xFA moves the pen.
void DrawRowGlyphs(Context& ctx, const MenuRow& row, int pen) {
  if (DrawRowLabel(ctx, row, pen)) return;
  const auto text = MenuRowText(ctx.state, row);
  RowTextState* scrolling = nullptr;
  if (row.scroll_text) {
    if (row.native_text_slot == 0 ||
        row.native_text_slot > ctx.state.row_text.size()) {
      ctx.host.Refuse("scrolling row without its native text state");
      return;
    }
    scrolling = &ctx.state.row_text[row.native_text_slot - 1];
  }
  std::size_t i = scrolling != nullptr ? scrolling->scroll_start : 0;
  bool ended = false;
  while (true) {
    if (i >= text.size()) {
      ctx.host.Refuse("menu row text without an end");
      return;
    }
    const auto first = i;
    const std::uint8_t c = text[i++];
    if (c == kRowTextEnd) {
      ended = true;
      break;
    }
    int advance = 0;
    if (c == kTextSpacing) {
      if (i >= text.size()) {
        ctx.host.Refuse("menu row text without an end");
        return;
      }
      advance = text[i++];
    } else if (scrolling != nullptr) {
      advance = Render::VariableWidthGlyphAdvance(ctx.host.FontStyle(),
                                                  ctx.tables.glyph_widths, c);
    }
    if (scrolling != nullptr) {
      const int extent = c == kTextSpacing || c == Render::kTextSpaceGlyph
                             ? advance
                             : std::max(advance, Render::kVariableFontCellSize);
      if (pen > row.x + row.w - extent) {
        if (first == scrolling->scroll_start && c != kTextSpacing) {
          ctx.host.Refuse("scrolling row is narrower than its glyph");
          return;
        }
        break;
      }
    }
    if (c == kTextSpacing) {
      pen += advance;
    } else {
      pen = DrawRowCell(ctx, ctx.host.FontStyle(), c, pen, row.y);
    }
  }
  if (scrolling != nullptr) {
    const auto start = scrolling->scroll_start;
    AdvanceRowTextScroll(
        *scrolling, ended ? 0 : start + (text[start] == kTextSpacing ? 2 : 1));
  }
}

// The row loops refuse a missing table once rather than per row.
[[nodiscard]] bool HasRowTable(Context& ctx) {
  if (ctx.host.Rows().empty()) {
    ctx.host.Refuse("menu rows without the menu table");
    return false;
  }
  return true;
}
}  // namespace

std::span<const std::uint8_t> MenuRowText(const State& state,
                                          const MenuRow& row) {
  if (row.native_text_slot > state.row_text.size()) {
    Core::LogWarn("menu.framework", "native row text slot {} is out of range",
                  row.native_text_slot);
    return {};
  }
  if (row.native_text_slot != 0) {
    const auto& text = state.row_text[row.native_text_slot - 1].overflow;
    if (!text.empty()) return text;
  }
  return row.text;
}

// decomp: BATTLE.PRG vs_battle_getMenuItem (src/BATTLE/BATTLE.PRG/5BF94.c:2209)
MenuRow& MenuItem(Context& ctx, int row) {
  const auto rows = ctx.host.Rows();
  if (row < 0 || static_cast<std::size_t>(row) >= rows.size()) {
    ctx.host.Refuse(std::format("menu row {} outside the table", row));
    ctx.state.discard_row = MenuRow{};
    return ctx.state.discard_row;
  }
  return rows[static_cast<std::size_t>(row)];
}

namespace {
MenuRow& PrepareRow(Context& ctx, const RowPlacement& placement) {
  MenuRow& row = MenuItem(ctx, placement.row);
  if (&row == &ctx.state.discard_row) return row;
  if (static_cast<std::size_t>(placement.row) >= ctx.state.row_text.size()) {
    ctx.host.Refuse("menu row has no native text slot");
    return ctx.state.discard_row;
  }
  const MenuRow cleared;
  row.state = RowState::kIdle;
  row.w = static_cast<std::uint8_t>(placement.w);
  row.background_width = static_cast<std::uint8_t>(placement.background_width);
  // The original zeroed the record from gradientState through subText.
  row.gradient_state = cleared.gradient_state;
  row.is_scrollable = cleared.is_scrollable;
  row.selected = cleared.selected;
  row.unselectable = cleared.unselectable;
  row.button_id = cleared.button_id;
  row.row_icon = cleared.row_icon;
  row.font_color = cleared.font_color;
  row.invert_gradient = cleared.invert_gradient;
  row.material = cleared.material;
  row.outset_icon = cleared.outset_icon;
  row.item_page = cleared.item_page;
  row.count = cleared.count;
  row.max = cleared.max;
  row.target0 = cleared.target0;
  row.target1 = cleared.target1;
  row.text = cleared.text;
  row.sub_text = cleared.sub_text;
  row.native_text_slot = 0;
  row.scroll_text = false;
  row.x = static_cast<std::int16_t>(placement.x);
  row.y = static_cast<std::int16_t>(placement.y);
  return row;
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_setMenuItem (src/BATTLE/BATTLE.PRG/5BF94.c:2211)
MenuRow& SetMenuItem(Context& ctx, const RowPlacement& placement,
                     std::span<const std::uint8_t> text) {
  auto& row = PrepareRow(ctx, placement);
  if (&row == &ctx.state.discard_row) return row;
  const auto slot = static_cast<std::size_t>(placement.row);
  ctx.state.row_text[slot] = {};
  CopyRowText(ctx, row, slot, text);
  return row;
}

bool DrawFeatheredLabel(Context& ctx, const MenuRow& row, int pen,
                        std::uint32_t reversed) {
  return DrawRowLabel(ctx, row, pen, reversed);
}

MenuRow* SetMenuItemTokens(Context& ctx, const RowPlacement& placement,
                           std::string_view id,
                           std::span<const Content::TextToken> tokens,
                           int text_width) {
  auto& row = PrepareRow(ctx, placement);
  if (&row == &ctx.state.discard_row) return nullptr;
  const auto slot = static_cast<std::size_t>(placement.row);
  auto& state = ctx.state.row_text[slot];
  // Loot reconstructs its visible rows every frame, including during slides.
  if (!state.label || state.label->id != id ||
      state.label->text_width != text_width ||
      !std::ranges::equal(state.label->tokens, tokens)) {
    state = {};
    auto font = VariableTextFont(id, tokens, ctx.tables.glyph_widths, false);
    if (!font) {
      row.state = RowState::kInactive;
      ctx.host.Refuse(font.error());
      return nullptr;
    }
    state.label = std::make_shared<const NativeRowLabel>(
        std::string(id), Content::NativeText(tokens.begin(), tokens.end()),
        std::move(*font), text_width);
  }
  row.text.front() = kRowTextEnd;
  row.native_text_slot = static_cast<std::uint32_t>(slot + 1);
  return &row;
}

MenuRow* SetMenuItemLabel(Context& ctx, const RowPlacement& placement,
                          const Content::NativeTextCatalog& catalog,
                          std::string_view id) {
  const auto tokens = catalog.Find(id);
  if (!tokens) {
    ctx.host.Refuse(tokens.error());
    return nullptr;
  }
  return SetMenuItemTokens(ctx, placement, id, *tokens);
}

MenuRow* SetCommandTitle(Context& ctx, Submenu command,
                         const RowPlacement& placement) {
  const auto* catalog = ctx.host.TextCatalog();
  const auto index = static_cast<std::size_t>(command);
  if (!catalog || index >= Content::kCommandTitles.size()) {
    ctx.host.Refuse("unavailable command title");
    return nullptr;
  }
  return SetMenuItemLabel(ctx, placement, *catalog,
                          Content::kCommandTitles.at(index));
}

// decomp: BATTLE.PRG vs_battle_uiGradientStop
// (src/BATTLE/BATTLE.PRG/5BF94.c:2272)
std::uint32_t GradientStopColor(Context& ctx, std::uint32_t gradient,
                                std::uint32_t color_index, int brightness) {
  std::uint32_t color0 = 0;
  std::uint32_t color1 = 0;
  if (color_index < kBlendedGradientStops) {
    const auto blend = static_cast<std::int32_t>(color_index);
    color0 = Render::BlendRgbWithBrightness(kGradientTopFrom, kGradientTopTo,
                                            kFullBrightness, blend);
    color1 = Render::BlendRgbWithBrightness(
        kGradientBottomFrom, kGradientBottomTo, kFullBrightness, blend);
  } else {
    const std::int64_t table =
        static_cast<std::int64_t>(color_index >> kGradientTableShift) -
        kGradientTableBias;
    const auto window = ctx.tables.gradient_colors;
    const std::int64_t top =
        table + static_cast<std::int64_t>(kGradientWindowTop);
    const std::int64_t bottom =
        table + static_cast<std::int64_t>(kGradientWindowBottom);
    if (bottom >= static_cast<std::int64_t>(window.size())) {
      ctx.host.Refuse(
          std::format("gradient colour {} outside the tables", color_index));
      return 0;
    }
    color0 = window[static_cast<std::size_t>(top)];
    color1 = window[static_cast<std::size_t>(bottom)];
  }
  return Render::BlendRgbWithBrightness(color0, color1, brightness,
                                        static_cast<std::int32_t>(gradient));
}

int InventorySide(const State& state) {
  constexpr int kItems = 4;
  return (state.control.current_menu & kMenuClosed) == kItems
             ? Render::LiveFieldSide()
             : 0;
}

namespace {
int CommandOffset(const Context& ctx) {
  return (ctx.state.control.current_menu == 0 ||
          ctx.state.control.current_menu == kMenuClosing) &&
                 ctx.state.main_menu.panel.page != CommandPage::kHudLayout
             ? Render::LiveFieldSide()
             : 0;
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_renderMenuItem
// (src/BATTLE/BATTLE.PRG/5BF94.c:2288)
void DrawMenuItem(Context& ctx, MenuRow& row) {
  int y = row.gradient_state;
  const int w = row.w;
  const int background_width = row.background_width;
  if (row.state == RowState::kInactive) {
    return;
  }
  if ((row.selected | row.invert_gradient) != 0 && row.unselectable == 0) {
    y = kGradientStops;
  }
  int color = row.font_color;
  if (color == 0) {
    color = row.unselectable * kUnselectablePalette;
  }
  Render::SetMenuFontStyle(
      ctx.host.FontStyle(),
      static_cast<std::uint8_t>(color + kRowFontPaletteBase));
  int pen = row.x + kRowTextIndent;
  if (static_cast<unsigned>(row.row_icon - 1) < kTextIndentingIcons) {
    pen = row.x + kIconRowTextIndent;
  }
  const int side = CommandOffset(ctx);
  if (side != 0) {
    auto positioned = row;
    positioned.x = static_cast<std::int16_t>(row.x + side);
    DrawRowGlyphs(ctx, positioned, pen + side);
  } else {
    DrawRowGlyphs(ctx, row, pen);
  }

  const auto bg = static_cast<std::uint32_t>(background_width);
  const std::uint32_t color0 =
      GradientStopColor(ctx, Word(kGradientStops - y), bg, kFullBrightness);
  const std::uint32_t color1 =
      GradientStopColor(ctx, Word(y), bg, kFullBrightness);
  if ((background_width & kBackgroundWidthStepMask) != 0) {
    row.background_width = static_cast<std::uint8_t>((background_width + 1) &
                                                     kBackgroundWidthMask);
  }
  if (y != 0) {
    row.gradient_state = static_cast<std::uint8_t>(y - 1);
  }

  const int x = row.x + side;
  const int top = row.y;
  ctx.host.DrawGeometry(
      kRowShadowLayer,
      std::array{Render::SolidRectangle(
          {static_cast<std::int16_t>(x + kShadowOffset),
           static_cast<std::int16_t>(top + kShadowOffset), row.w, kRowHeight},
          0)});
  ctx.host.DrawGeometry(
      kRowLayer, std::array{Panel({x, top, w, kRowHeight}, color0, color1)});

  if (row.sub_text != nullptr) {
    ctx.host.DrawCompactText(
        kRowLayer, row.sub_text,
        Word(x - kSubTextIndent) | (Word(top + 1) << kHalfwordShift),
        Render::kCompactTextGray);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_deactivateMenuItem
// (src/MENU/MAINMENU.PRG/58EC.c:465)
void DeactivateRow(Context& ctx, int row) {
  MenuItem(ctx, row).state = RowState::kInactive;
}

// decomp: MAINMENU.PRG vs_mainMenu_menuItemFlyoutLeft
// (src/MENU/MAINMENU.PRG/C48.c:226)
void FlyOutRowLeft(Context& ctx, int row) {
  MenuRow& item = MenuItem(ctx, row + kActionRowBase);
  if (item.state != RowState::kInactive) {
    item.state = RowState::kDismiss;
    item.target0 = static_cast<std::int16_t>(-item.w);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_flyoutLeftExcept
// (src/MENU/MAINMENU.PRG/C48.c:236)
void FlyOutRowsLeftExcept(Context& ctx, int row) {
  constexpr int kActionRows = 8;
  if (!HasRowTable(ctx)) {
    return;
  }
  for (int i = 0; i < kActionRows; ++i) {
    if (i != row) {
      FlyOutRowLeft(ctx, i);
    }
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_menuItemFlyoutRight
// (src/MENU/MAINMENU.PRG/C48.c:247)
void FlyOutRowRight(Context& ctx, int row) {
  MenuRow& item = MenuItem(ctx, row);
  if (item.state != RowState::kInactive) {
    item.state = RowState::kSlideX;
    item.target0 = kScreenWidth;
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_clearMenuExcept
// (src/MENU/MAINMENU.PRG/C48.c:257)
void ClearMenuExcept(Context& ctx, int row) {
  if (!HasRowTable(ctx)) {
    return;
  }
  for (int i = 0; i < kActionRowBase; ++i) {
    if (i != row) {
      FlyOutRowRight(ctx, i);
    }
  }
}

// decomp: MENU5.PRG clearMenu (src/MENU/MENU5.PRG/4D8.c:212; was _clearMenu)
void ClearMenuExceptTitle(Context& ctx) {
  constexpr int kTitleRow = 5;
  ClearMenuExcept(ctx, kTitleRow);
}

// decomp: MAINMENU.PRG vs_mainMenu_flyoutMenuRightAndHoistSelection
// (src/MENU/MAINMENU.PRG/C48.c:268)
void FlyOutRowsAndHoistSelection(Context& ctx, int row, int offset) {
  constexpr int kRowsPerPanel = 10;
  constexpr int kPanelRows = 30;
  constexpr int kHoistX = 180;
  if (!HasRowTable(ctx)) {
    return;
  }
  for (int i = offset * kRowsPerPanel; i < kPanelRows; ++i) {
    FlyOutRowRight(ctx, i);
  }
  MenuRow& item = MenuItem(ctx, row + (offset * kRowsPerPanel));
  item.state = RowState::kSlideXy;
  item.target0 = kHoistX;
  item.target1 = static_cast<std::int16_t>((offset * kRowSpacing) + kFirstRowY);
  if (item.background_width == 0) {
    item.background_width = 1;
  }
}

// decomp: MAINMENU.PRG vs_mainmenu_ready (src/MENU/MAINMENU.PRG/C48.c:287)
bool AreMenuRowsIdle(Context& ctx) {
  if (!HasRowTable(ctx)) {
    return true;
  }
  for (int i = 0; i < static_cast<int>(kRowCount); ++i) {
    if (MenuItem(ctx, i).state > RowState::kIdle) {
      return false;
    }
  }
  return true;
}

// decomp: MENU9.PRG setMenuRow10 (src/MENU/MENU9.PRG/238.c:252; was
// _setMenuRow10)
void ShowSecondaryTitle(Context& ctx, std::span<const std::uint8_t> text) {
  constexpr int kSecondaryTitleRow = 10;
  constexpr int kSecondaryTitleY = 34;
  constexpr int kTitleWidth = 140;
  constexpr int kSecondaryTitleBackground = 9;
  constexpr int kTitleX = 180;
  MenuRow& row = SetMenuItem(ctx,
                             {.row = kSecondaryTitleRow,
                              .x = kScreenWidth,
                              .y = kSecondaryTitleY,
                              .w = kTitleWidth,
                              .background_width = kSecondaryTitleBackground},
                             text);
  row.state = RowState::kSlideX;
  row.target0 = kTitleX;
  row.selected = 1;
  row.font_color = 1;
}

// decomp: MENU continueMenuTransition (src/MENU/items0.h:107; was
// _continueMenuTransition)
void ContinueItemDetailsTransition(Context& ctx, int row) {
  constexpr int kDetailsRow = 31;
  constexpr int kDetailsX = 16;
  constexpr int kDetailsWidth = 164;
  MenuRow& details = MenuItem(ctx, kDetailsRow);
  details.state = RowState::kSlideX;
  details.target0 = kDetailsX;
  details.w = kDetailsWidth;
  MenuRow& item = MenuItem(ctx, row);
  item.state = RowState::kSlideY;
  item.target0 = kFirstRowY;
}

// decomp: MENU switchItemStatusPage (src/MENU/items1.h:40; was
// _switchItemStatusPage)
void UpdateItemDetailsSelection(Context& ctx, int row, const RowText& text,
                                std::uint32_t row_type, int page) {
  constexpr int kDetailsRow = 31;
  constexpr int kDetailsX = 155;
  constexpr int kDetailsWidth = 165;
  ctx.host.PlaySound(MenuSound::kChange);
  const RowPlacement placement{
      .row = row, .x = kDetailsX, .y = kFirstRowY, .w = kDetailsWidth};
  MenuRow* item = nullptr;
  if (text.name_id.empty()) {
    item = &SetMenuItem(ctx, placement, text.name);
  } else {
    const auto* catalog = ctx.host.TextCatalog();
    if (!catalog) {
      ctx.host.Refuse("named equipment detail without its text catalog");
      return;
    }
    item = SetMenuItemLabel(ctx, placement, *catalog, text.name_id);
    if (!item) return;
  }
  item->selected = 1;
  item->row_icon = static_cast<std::uint8_t>(row_type >> kRowIconShift);
  item->material =
      static_cast<std::uint8_t>((row_type >> kMaterialShift) & kMaterialMask);
  if (text.help_id) {
    ctx.host.ShowItemHelp(*text.help_id, text.detail);
  } else {
    SetInformationMessage(ctx, text.description);
  }
  MenuItem(ctx, kDetailsRow).item_page = static_cast<std::uint16_t>(page + 1);
}
namespace {
// vs_battle_menuState_t's currentMenu (kMenuClosing, kMenuClosed and
// kOpenedFromMainMenu in Framework.hpp), and the masks over it.
constexpr int kMenuReturning = 0x7F;
constexpr int kSubMenuMask = 0x1F;
constexpr int kMenuMask = 0x3F;
constexpr int kStateIndexMask = 0xF;
constexpr int kQuitMenu = 31;
// The screens opened without the main menu.
constexpr int kItemsMenu = 4;
constexpr int kDataMenu = 7;
constexpr int kLootMenu = 12;
constexpr int kChallengeMenu = 15;
constexpr int kUnlockMenu = 3;
// State::action_selection.menu_status.
constexpr std::int16_t kMenuOpen = 1;
constexpr std::int16_t kMenuDone = 2;
// The item shortcut runs MAINMENU.PRG's item screen alone.
constexpr std::uint8_t kItemShortcut = 5;

// Only the original commands have stored unlock bits and overlay IDs.
constexpr int kMainMenuEntries = 10;
constexpr std::uint32_t kMainMenuEntryBits = 0x3FF;
struct ExtraCommand {
  CommandPage page;
  std::string_view label;
  std::string_view help;
};
constexpr std::array<ExtraCommand, 2> kExtraCommands{{
    {CommandPage::kConfig, "CONFIG",
     "Adjust display, HUD,\ncontrols, camera and\nequipment settings."},
    {CommandPage::kExit, "EXIT",
     "Return to the title\nor quit the game.\nSave first."},
}};
constexpr int kCommandCount = kMainMenuEntries + kExtraCommands.size();
constexpr std::uint32_t kCommandBits = (1U << kCommandCount) - 1;
constexpr std::uint32_t kShiftCountMask = 31;
constexpr int kOpenMainMenu = 2;
constexpr int kFirstSlideStep = 9;
constexpr int kMainMenuX = 194;
constexpr int kMainMenuWidth = 126;
constexpr int kEnhancedRowSpacing = 15;
constexpr int kEntryTitleX = 180;
constexpr int kEntryTitleWidth = 140;
constexpr int kEntryTitleBackground = 8;
// The restrictions that disable an entry and the strings naming them.
constexpr std::int32_t kMagicRestrictions = 0xB7;
constexpr std::int32_t kBreakArtRestrictions = 0x15F;
constexpr std::int32_t kInventoryRestrictions = 7;
constexpr int kRestrictionReasons = 9;
// The action restrictions: opened by an event, and the container save.
constexpr std::int32_t kOpenedByEvent = 0x200;
constexpr std::int32_t kContainerSave = 0x400;
// textBoxes[7].state.
constexpr std::uint8_t kInformationBoxShown = 11;
constexpr std::uint8_t kInformationBoxHidden = 0;
constexpr int kFadeLimit = 16;
constexpr int kFadeStep = 2;
constexpr int kStatusBackgroundOt = -2;
constexpr int kMenuBackgroundOt = -4;
// vs_battle_drawCursor's cursor beside the main menu.
constexpr int kMainCursorX = 180;
constexpr int kMainCursorY = 10;
constexpr int kCursorUvU = 32;
constexpr int kCursorUvV = 48;

[[nodiscard]] constexpr int Entry(Submenu submenu) {
  return static_cast<int>(submenu);
}

[[nodiscard]] int CursorBrightness(Context& ctx, int step) {
  const auto table = ctx.tables.cursor_brightness;
  if (step < 0 || static_cast<std::size_t>(step) >= table.size()) {
    ctx.host.Refuse(std::format("cursor step {} outside the table", step));
    return 0;
  }
  return table[static_cast<std::size_t>(step)];
}

// The MIPS shift takes the low five bits of its count.
[[nodiscard]] bool IsEntryEnabled(std::uint32_t enabled, std::uint32_t entry) {
  return ((enabled >> (entry & kShiftCountMask)) & 1U) != 0;
}

bool EnhancedCommands(const State& state) {
  return state.enhanced && state.shortcut_invoked == 0 &&
         state.opened_without_main_menu == 0 &&
         (state.action_restrictions & kOpenedByEvent) == 0;
}

int CommandCount(const State& state) {
  return EnhancedCommands(state) ? kCommandCount : kMainMenuEntries;
}

[[nodiscard]] std::optional<std::uint32_t> NextEnabledEntry(
    Context& ctx, std::uint32_t enabled, std::uint32_t entry) {
  if (enabled == 0) {
    ctx.host.Refuse("main menu without an enabled entry");
    return std::nullopt;
  }
  const auto count = Word(CommandCount(ctx.state));
  if (entry >= count) entry = 0;
  while (!IsEntryEnabled(enabled, entry)) {
    if (++entry == count) entry = 0;
  }
  return entry;
}

[[nodiscard]] std::optional<std::uint32_t> PreviousEnabledEntry(
    Context& ctx, std::uint32_t enabled, std::uint32_t entry) {
  if (enabled == 0) {
    ctx.host.Refuse("main menu without an enabled entry");
    return std::nullopt;
  }
  const auto count = Word(CommandCount(ctx.state));
  do {
    entry = entry == 0 ? count - 1 : entry - 1;
  } while (!IsEntryEnabled(enabled, entry));
  return entry;
}

[[nodiscard]] std::int32_t EntryRestrictions(int entry) {
  if (entry == Entry(Submenu::kMagic)) {
    return kMagicRestrictions;
  }
  if (entry == Entry(Submenu::kBreakArts)) {
    return kBreakArtRestrictions;
  }
  if (entry == Entry(Submenu::kInventory)) {
    return kInventoryRestrictions;
  }
  return 0;
}

void MarkRestrictedEntries(Context& ctx) {
  const std::int32_t restrictions = ctx.state.action_restrictions;
  for (const Submenu entry :
       {Submenu::kMagic, Submenu::kBreakArts, Submenu::kInventory}) {
    MenuItem(ctx, Entry(entry)).unselectable = static_cast<std::uint8_t>(
        (restrictions & EntryRestrictions(Entry(entry))) != 0);
  }
  MenuItem(ctx, Entry(Submenu::kMap)).unselectable =
      static_cast<std::uint8_t>(ctx.host.CurrentSceneId() == 0);
}

bool SettingsList(CommandPage page) { return page == CommandPage::kConfig; }

void LeaveSettingsScene(Context& ctx) {
  if (!SettingsList(ctx.state.main_menu.panel.page) ||
      !ctx.state.ashley.render) {
    return;
  }
  DismissInformationBox(ctx);
  RenderAshley(ctx, AshleyRenderMode::kRestore);
  ctx.host.SetSettingsBackdrop(false);
  SetBackgroundFade(ctx, 0);
}

// UpdateMainMenuSelection(1 or 2): the menu table cleared and the enabled
// entries' slide steps set.
void PrepareMainMenu(Context& ctx, int mode, const Settings& settings) {
  LeaveSettingsScene(ctx);
  Battle::LiveHudEditor().Cancel();
  ctx.state.main_menu.panel = {};
  std::uint32_t selected = ctx.state.submenu_states[0];
  if (mode == kOpenMainMenu && settings.cursor_memory == 0) {
    selected = 0;
  }
  const auto first = NextEnabledEntry(ctx, settings.menu_flags, selected);
  if (!first) {
    return;
  }
  ctx.state.submenu_states[0] = static_cast<std::uint8_t>(*first);
  std::ranges::fill(ctx.host.Rows(), MenuRow{});
  std::ranges::fill(ctx.host.Strings(), std::uint8_t{0});
  std::ranges::fill(ctx.host.RowTypes(), 0);
  int step = kFirstSlideStep;
  for (int entry = 0; entry < CommandCount(ctx.state); ++entry) {
    if (IsEntryEnabled(settings.menu_flags, Word(entry))) {
      MenuItem(ctx, entry).animation_step = static_cast<std::uint8_t>(step++);
    }
  }
  ctx.state.main_menu_cursor_animation = -step;
}

MenuRow& PlaceNativeCommand(Context& ctx, const RowPlacement& placement,
                            std::string_view label) {
  const auto text = Content::ParseNativeText(label, label);
  if (!text) {
    ctx.host.Refuse(text.error());
  } else if (auto* row = SetMenuItemTokens(ctx, placement, label, *text)) {
    return *row;
  }
  ctx.state.discard_row = {};
  return ctx.state.discard_row;
}

MenuRow& PlaceCommand(Context& ctx, const RowPlacement& placement) {
  if (placement.row >= kMainMenuEntries &&
      placement.row < CommandCount(ctx.state)) {
    return PlaceNativeCommand(
        ctx, placement,
        kExtraCommands.at(placement.row - kMainMenuEntries).label);
  }
  if (auto* row = SetCommandTitle(ctx, static_cast<Submenu>(placement.row),
                                  placement)) {
    return *row;
  }
  ctx.state.discard_row = {};
  return ctx.state.discard_row;
}

void SlideInMainMenu(Context& ctx, std::uint32_t enabled) {
  ++ctx.state.main_menu_cursor_animation;
  const int spacing =
      EnhancedCommands(ctx.state) ? kEnhancedRowSpacing : kRowSpacing;
  int shown = 0;
  for (int entry = 0; entry < CommandCount(ctx.state); ++entry) {
    if (!IsEntryEnabled(enabled, Word(entry))) {
      continue;
    }
    MenuRow& row = MenuItem(ctx, entry);
    int step = row.animation_step;
    if (step != 0) {
      --step;
      row.animation_step = static_cast<std::uint8_t>(step);
    }
    PlaceCommand(ctx, {.row = entry,
                       .x = AnimationStep(ctx, step) + kMainMenuX,
                       .y = kFirstRowY + shown * spacing,
                       .w = kMainMenuWidth});
    ++shown;
    MarkRestrictedEntries(ctx);
  }
}

// The caution for a disabled entry: its first restriction names the reason.
void ExplainRestriction(Context& ctx, std::uint32_t entry, std::uint32_t held) {
  if ((held & (kPadLUp | kPadLDown)) != 0) {
    return;
  }
  ctx.host.InitInformationBox(InformationHeader::kCaution);
  ctx.host.SetInformationBoxState(kInformationBoxShown);
  const std::int32_t conditions = ctx.state.action_restrictions &
                                  EntryRestrictions(static_cast<int>(entry));
  int reason = 0;
  while (reason < kRestrictionReasons && (conditions & (1 << reason)) == 0) {
    ++reason;
  }
  ctx.host.ShowCommandRestriction(static_cast<std::size_t>(reason));
}

int DrawCommandCursor(Context& ctx, int step, int x, int y) {
  EmitSprite(ctx, kOverlayFront,
             {.brightness = CursorBrightness(ctx, step),
              .position = PackXy(x + CommandOffset(ctx), y),
              .size = PackXy(kIconSize, kIconSize),
              .texture = {.palette = InterfacePalette::kStatus,
                          .uv = PackUv(kCursorUvU, kCursorUvV)}});
  return (step + 1) & static_cast<int>(kStepMask);
}

void PointAtCommand(Context& ctx, const MenuRow& row) {
  // In a panel, the longer message above the choices overhangs the blade.
  const int rise = ctx.state.main_menu.panel.page == CommandPage::kRoot
                       ? kFirstRowY - kMainCursorY
                       : kEnhancedRowSpacing - kRowHeight;
  auto& step = ctx.state.main_menu_cursor_animation;
  step = DrawCommandCursor(ctx, step, row.x - (kMainMenuX - kMainCursorX),
                           row.y - rise);
}

constexpr int kPanelMessageRow = 1;
constexpr int kPanelX = 112;
constexpr int kDestinationWidth = 96;
constexpr int kBackWidth = 56;
constexpr int kAnswerWidth = 48;

struct PanelText {
  std::string_view title;
  std::string_view message;
  std::string_view first = "BACK";
  std::string_view second{};
};

PanelText CommandPanelText(CommandPage page) {
  switch (page) {
    case CommandPage::kConfig:
      return {"CONFIG", "No extra settings available."};
    case CommandPage::kExit:
      return {"EXIT", "Where would you like to go?", "TITLE SCREEN", "DESKTOP"};
    case CommandPage::kConfirmTitle:
      return {"EXIT", "Return to the title screen?", "NO", "YES"};
    case CommandPage::kConfirmDesktop:
      return {"EXIT", "Exit to the desktop?", "NO", "YES"};
    default:
      throw std::logic_error("Invalid enhanced command page");
  }
}

bool ConfirmingExit(CommandPage page) {
  return page == CommandPage::kConfirmTitle ||
         page == CommandPage::kConfirmDesktop;
}

int FirstChoiceRow(CommandPage page) {
  return kPanelMessageRow + (ConfirmingExit(page) ? 2 : 1);
}

void SlidePanelRow(Context& ctx, int line, int x, std::string_view label,
                   bool selected = false) {
  const bool settings =
      SettingsList(ctx.state.main_menu.panel.page) && ctx.state.controls;
  const int spacing = settings ? kRowSpacing : kEnhancedRowSpacing;
  const bool title = line == 0 || (settings && line == kPanelMessageRow);
  auto& row = PlaceNativeCommand(
      ctx,
      {.row = line,
       .x = kScreenWidth,
       .y = kFirstRowY + line * spacing,
       .w = kScreenWidth - x,
       .background_width = title ? kEntryTitleBackground : 0},
      label);
  row.state = RowState::kSlideX;
  row.target0 = static_cast<std::int16_t>(x);
  row.selected = selected;
}

// The stock full-width information box covers the last command rows.
// Keep this one beside the list and outside the editable HUD.
void CommandInfo(Context& ctx, std::string_view help, bool narrow = false) {
  constexpr int kInset = 6, kTop = 64, kLine = 13, kHeader = 15;
  const int left = kInset - CommandOffset(ctx);
  constexpr int kWidth = 138, kSmall = 102, kPadding = 6;
  constexpr std::uint32_t kDark = 0x200B04, kBlue = 0x602000, kTeal = 0x706010;
  const int width = narrow ? kSmall : kWidth;
  const int height =
      kPadding + kLine * (1 + static_cast<int>(std::ranges::count(help, '\n')));
  Render::FontStyle style;
  Render::SetMenuFontStyle(style, kRowFontPaletteBase);
  int x = left + kPadding;
  int y = kTop + kHeader + kPadding / 2;
  for (const char letter : help) {
    if (letter == '\n') {
      x = left + kPadding;
      y += kLine;
      continue;
    }
    const auto glyph = Content::VariableFontCell(std::string_view(&letter, 1));
    if (!glyph || x + Render::VariableWidthGlyphAdvance(
                          style, ctx.tables.glyph_widths, *glyph) >
                      left + width) {
      ctx.host.Refuse("Command help outside the information panel");
      return;
    }
    x = DrawRowCell(ctx, style, *glyph, x, y);
  }
  ctx.host.DrawCompactText(kOverlayFront, "INFORMATION",
                           PackXy(left + kPadding, kTop + kPadding / 2),
                           Render::kCompactTextGray);
  ctx.host.DrawGeometry(
      kRowShadowLayer,
      std::array{Panel({left, kTop, width, kHeader}, kDark, kTeal),
                 Panel({left, kTop + kHeader, width, height}, kDark, kBlue)});
}

struct SettingRow {
  std::string_view id;
  std::string_view help;
};
struct SettingsTab {
  std::string_view title;
  std::span<const SettingRow> rows;
};

constexpr auto kDisplay = std::to_array<SettingRow>({
    {"window-mode",
     "Play in a window, exclusive fullscreen\nor borderless mode."},
    {"aspect-ratio",
     "Show more scenery on both sides.\nMovies keep their original framing."},
    {"wide-scenes",
     "Widen in-engine scenes. Actors may\nappear outside the original shot."},
    {"scene-edges",
     "Use a soft fade or plain black sides\nfor protected 4:3 scenes."},
    {"field-fit",
     "Fill a 16:9 screen without top and\nbottom bars. Shows less at the "
     "sides."},
});
constexpr auto kGraphics = std::to_array<SettingRow>({
    {"resolution-scale",
     "Render more pixels without changing\nthe artwork or window size."},
    {"room-detail",
     "Keep full room textures at a distance.\nTry Original if fine patterns "
     "shimmer."},
    {"texture-stability",
     "Use subpixel motion and perspective\ncorrection on rooms and models."},
    {"image-filtering",
     "Nearest keeps pixels sharp. Auto blends\nonly at fractional sizes."},
    {"edge-smoothing",
     "Soften diagonal edges on solid 3D\nsurfaces. Keep text and icons sharp."},
    {"anisotropy",
     "Sample along angled floors and walls\nto reduce texture shimmer."},
    {"crt",
     "Add subtle scanlines and a color mask\nto the display, including menus."},
});
constexpr auto kPerformance = std::to_array<SettingRow>({
    {"vsync",
     "Match the display to reduce tearing.\nTurn off for unlocked FPS."},
    {"frame-pacing",
     "Limit display FPS without changing game\nspeed. VRR caps just below "
     "refresh."},
    {"frame-interpolation",
     "Smooth adds pictures between field\nframes without changing game speed."},
    {"loading-prefetch",
     "Prepare the next room during the fade\nto reduce loading time."},
    {"room-loading",
     "Show the loading picture or a black\nscreen between rooms."},
    {"frame-stats",
     "Show FPS, average and maximum ms.\nI counts Smooth samples, not ticks."},
});
constexpr auto kInterface = std::to_array<SettingRow>({
    {"interface-scale",
     "Inset menus, HUD and text without\ncropping the scene."},
    {"hud-layout",
     "Choose your saved HUD or the original.\nNeither choice erases edits."},
    {"edit-hud",
     "Move and resize HUD groups. Adjust the\ngrid, snapping and text labels."},
    {"hd-text",
     "Reconstruct menu and dialogue letters\nat Resolution Scaling 2x or "
     "higher."},
});
constexpr auto kPrompts = std::to_array<SettingRow>({
    {"device-prompts",
     "Show prompts for your active device\nand current bindings."},
    {"controller-notices",
     "Show a brief notice when a controller\nconnects or leaves."},
    {"control-help",
     "Enable the three-page button guide.\nPress Square in Config to read it."},
});
constexpr auto kControls = std::to_array<SettingRow>({
    {"control-remapping",
     "Use your saved custom bindings or\nreturn to the original layout."},
    {"edit-controls",
     "Assign keys and pad buttons.\nConflicting bindings can be swapped."},
    {"background-input",
     "Keep playing by pad while unfocused.\nKeyboard and mouse stay off."},
    {"stick-dead-zone",
     "Ignore small stick movements. Recenter\nboth sticks after changing "
     "this."},
    {"mouse-controls",
     "WASD moves. Space jumps. Drag right to\norbit, left to turn. Hold both "
     "to move."},
    {"boss-intro-skip",
     "Hold Start for half a second to skip\na supported boss introduction."},
    {"data-shortcut",
     "At an active save point, hold L2 and\npress Start to open Data."},
    {"quick-files",
     "At a save point hold L2 and press L1\nto quick save or R1 to quick "
     "load."},
});
constexpr auto kCamera = std::to_array<SettingRow>({
    {"free-look",
     "Turn and tilt with the right stick.\nL3 zooms out, R3 in. Works in "
     "targeting."},
    {"camera-speed",
     "Set the turn and tilt speed for the\nModern camera and mouse."},
    {"camera-invert",
     "Reverse horizontal, vertical or both\ncamera directions."},
});
constexpr auto kEquipment = std::to_array<SettingRow>({
    {"weapon-shortcut",
     "Pin with Select in Items - Equip. Use\nleft/right for weapons, up/down "
     "shields."},
    {"armor-shortcut",
     "Hold R2 at rest to choose an armor set.\nEdit controls can restore "
     "walking."},
});
constexpr auto kConfigTabs = std::to_array<SettingsTab>({
    {"DISPLAY", kDisplay},
    {"GRAPHICS", kGraphics},
    {"PERFORMANCE", kPerformance},
    {"INTERFACE", kInterface},
    {"PROMPTS", kPrompts},
    {"CONTROLS", kControls},
    {"CAMERA", kCamera},
    {"EQUIPMENT", kEquipment},
});

constexpr int kConfigFirst = kPanelMessageRow + 1;
constexpr int kConfigWidth = 162;
constexpr int kVisibleSettings = 11;

int SettingsOffset(int choice, int count) {
  return std::clamp(choice + 1 - kVisibleSettings, 0,
                    std::max(0, count + 1 - kVisibleSettings));
}

std::string ControlLabel(std::string_view id, std::string_view mode) {
  if (id == "weapon-shortcut") {
    return mode == "on" ? "Gear pins: On" : "Gear pins: Off";
  }
  if (id == "armor-shortcut") {
    if (mode == "walk") return "Armor sets: On + walk";
    return mode == "on" ? "Armor sets: On" : "Armor sets: Off";
  }
  if (id == "edit-controls") return "Edit controls";
  if (id == "boss-intro-skip") {
    return mode == "on" ? "Boss intro skip: On" : "Boss intro skip: Off";
  }
  if (id == "data-shortcut") {
    return mode == "on" ? "Data shortcut: On" : "Data shortcut: Off";
  }
  if (id == "quick-files") {
    return mode == "on" ? "Quick files: On" : "Quick files: Off";
  }
  if (id == "mouse-controls") {
    return mode == "on" ? "WASD + mouse: On" : "WASD + mouse: Off";
  }
  if (id == "free-look") {
    return mode == "on" ? "Camera: Modern" : "Camera: Default";
  }
  if (id == "camera-speed") {
    if (mode == "slow") return "Camera speed: Slow";
    if (mode == "fast") return "Camera speed: Fast";
    if (mode == "very-fast") return "Camera speed: Very fast";
    return "Camera speed: Normal";
  }
  if (id == "camera-invert") {
    if (mode == "x") return "Invert: Horizontal";
    if (mode == "y") return "Invert: Vertical";
    return mode == "both" ? "Invert: Both" : "Invert: Off";
  }
  if (id == "stick-dead-zone") {
    return mode == "off" ? "Dead zone: Original"
                         : std::format("Dead zone: {}%", mode);
  }
  if (id == "background-input") {
    return mode == "on" ? "Background pad: On" : "Background pad: Off";
  }
  if (id == "control-remapping") {
    return mode == "on" ? "Controls: Custom" : "Controls: Original";
  }
  throw std::logic_error("Unknown Config setting");
}

std::string FrameLimitLabel(const Platform::EnhancementSettings& settings,
                            std::string_view mode) {
  if (mode == "vrr") return "Frame limit: VRR cap";
  if (mode == "off") {
    return settings.Mode("vsync") == "on" ? "Frame limit: Display"
                                          : "Frame limit: Unlocked";
  }
  return std::format("Frame limit: {} FPS", mode);
}

std::string ConfigLabel(const Platform::EnhancementSettings& settings,
                        std::string_view id) {
  const auto mode = settings.Mode(id);
  if (id == "edit-hud") return "Edit HUD";
  if (id == "hd-text") return mode == "on" ? "HD text: On" : "HD text: Off";
  if (id == "hud-layout") {
    return mode == "on" ? "HUD layout: Custom" : "HUD layout: Original";
  }
  if (id == "controller-notices") {
    return mode == "on" ? "Pad notices: On" : "Pad notices: Off";
  }
  if (id == "device-prompts") {
    return mode == "on" ? "Prompts: Active" : "Prompts: Original";
  }
  if (id == "vsync") return mode == "on" ? "VSync: On" : "VSync: Off";
  if (id == "control-help") {
    return mode == "on" ? "Button guide: On" : "Button guide: Off";
  }
  if (id == "frame-interpolation") {
    return mode == "on" ? "Frame rate: Smooth" : "Frame rate: Original";
  }
  if (id == "frame-stats") {
    return mode == "on" ? "Frame stats: On" : "Frame stats: Off";
  }
  if (id == "window-mode") {
    return mode == "fullscreen"   ? "Window: Fullscreen"
           : mode == "borderless" ? "Window: Borderless"
                                  : "Window: Windowed";
  }
  if (id == "loading-prefetch") {
    return mode == "on" ? "Room prefetch: On" : "Room prefetch: Off";
  }
  if (id == "aspect-ratio") {
    return std::format("Aspect ratio: {}", mode == "off" ? "4:3" : mode);
  }
  if (id == "field-fit") {
    return mode == "fill" ? "16:9 field fit: Fill" : "16:9 field fit: Original";
  }
  if (id == "wide-scenes") {
    return mode == "on" ? "Wide scenes: On" : "Wide scenes: Off";
  }
  if (id == "scene-edges") {
    return mode == "sharp" ? "Scene edges: Sharp" : "Scene edges: Soft";
  }
  if (id == "room-loading") {
    return mode == "black" ? "Room loading: Black" : "Room loading: Original";
  }
  if (id == "resolution-scale") {
    return std::format("Resolution Scaling: {}", mode == "off" ? "1x" : mode);
  }
  if (id == "room-detail") {
    return mode == "high" ? "Room detail: High" : "Room detail: Original";
  }
  if (id == "texture-stability") {
    return mode == "on" ? "Geometry Stability: On" : "Geometry Stability: Off";
  }
  if (id == "interface-scale") {
    return mode == "off"    ? "UI size: Original"
           : mode == "safe" ? "UI size: Safe"
                            : "UI size: Compact";
  }
  if (id == "image-filtering") {
    return mode == "off"    ? "Filter: Nearest"
           : mode == "auto" ? "Filter: Auto"
                            : "Filter: Linear";
  }
  if (id == "edge-smoothing") {
    return mode == "on" ? "Antialiasing: On" : "Antialiasing: Off";
  }
  if (id == "anisotropy") {
    return std::format("Anisotropy: {}", mode == "off" ? "Off" : mode);
  }
  if (id == "crt") return mode == "on" ? "CRT display: On" : "CRT display: Off";
  if (id == "frame-pacing") return FrameLimitLabel(settings, mode);
  return ControlLabel(id, mode);
}

void SettingsRow(Context& ctx, bool opening, int index, int width,
                 std::string_view label) {
  const int x = kScreenWidth - width;
  if (opening) {
    SlidePanelRow(ctx, index, x, label,
                  index == kConfigFirst + ctx.state.main_menu.panel.choice);
    return;
  }
  const auto& current = ctx.state.row_text.at(index).label;
  if (!current || current->id != label) {
    PlaceNativeCommand(
        ctx,
        {.row = index,
         .x = x,
         .y = kFirstRowY + index * (SettingsList(ctx.state.main_menu.panel.page)
                                        ? kRowSpacing
                                        : kEnhancedRowSpacing),
         .w = width,
         .background_width = index == 0 ? kEntryTitleBackground : 0},
        label);
  }
}

// Only the host's control legends use action names as placeholders.
std::string FormatLegend(std::string_view text, bool compact) {
  std::string result;
  constexpr std::string_view kWord =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  while (!text.empty()) {
    const auto end = text.find_first_not_of(kWord);
    const auto word = text.substr(0, end);
    if (const auto action = Input::ParseAction(word)) {
      const auto name = Input::PromptName(*action);
      constexpr std::size_t kLimit = 8;
      result += compact || name.size() > kLimit ? Input::CompactPrompt(*action)
                                                : std::string(name);
    } else {
      result += word;
    }
    if (end == text.npos) break;
    result += text[end];
    text.remove_prefix(end + 1);
  }
  return result;
}

std::string BoundLegend(std::string_view text) {
  if (!Input::DevicePromptsEnabled()) return std::string(text);
  constexpr std::size_t kMaxLetters = 38;
  auto label = FormatLegend(text, false);
  if (label.size() > kMaxLetters) return FormatLegend(text, true);
  return label;
}

class SettingsIcons final : public CategoryIconWorld {
 public:
  explicit SettingsIcons(Context& ctx) : ctx_(ctx) {}
  std::uint8_t CurrentCategory() override {
    return static_cast<std::uint8_t>(ctx_.state.main_menu.panel.tab);
  }
  void DrawListTabNavigation() override { DrawTabNavigation(ctx_, 0); }
  MenuRow& CategoryHeader() override {
    return MenuItem(ctx_, kPanelMessageRow);
  }
  void DrawIcon(CategoryIcon icon) override {
    icon.x -= CommandOffset(ctx_);
    DrawCategoryIcon(ctx_, icon, 0);
  }

 private:
  Context& ctx_;
};

void SettingInformation(Context& ctx, Platform::EnhancementControls& controls) {
  const auto& panel = ctx.state.main_menu.panel;
  const auto features = kConfigTabs.at(panel.tab).rows;
  if (!controls.notice.empty()) {
    ctx.host.ShowSettingHelp(std::exchange(controls.notice, {}));
  } else if (panel.choice == static_cast<int>(features.size())) {
    ctx.host.ShowSettingHelp(
        "Return to the command menu.\nChanges are saved automatically.");
  } else {
    ctx.host.ShowSettingHelp(features[panel.choice].help);
  }
}

void ConfigRows(Context& ctx, Platform::EnhancementControls& controls,
                bool opening) {
  const auto& panel = ctx.state.main_menu.panel;
  const auto& tab = kConfigTabs.at(panel.tab);
  if (opening) {
    SlidePanelRow(ctx, kPanelMessageRow, kEntryTitleX, tab.title, true);
  }
  if (opening || !controls.notice.empty()) SettingInformation(ctx, controls);
  int row = kConfigFirst;
  for (const auto& feature : tab.rows) {
    SettingsRow(ctx, opening, row++, kConfigWidth,
                ConfigLabel(controls.settings, feature.id));
  }
  SettingsRow(ctx, opening, row, kBackWidth, "BACK");
}

template <typename Index>
Index StepChoice(Index current, Index last, bool backwards) {
  if (backwards) return current == 0 ? last : current - 1;
  return current == last ? 0 : current + 1;
}

void ChangeConfig(Context& ctx, Platform::EnhancementControls& controls,
                  std::string_view feature, bool backwards) {
  auto& settings = controls.settings;
  const auto modes = settings.PlayerModes(feature);
  const auto current = std::ranges::find(modes, settings.Mode(feature));
  if (current == modes.end()) {
    controls.notice = "Setting unavailable.";
    ctx.host.PlaySound(MenuSound::kInvalid);
    return;
  }
  const auto offset = static_cast<std::size_t>(current - modes.begin());
  const auto next = StepChoice(offset, modes.size() - 1, backwards);
  const auto queued = settings.Request(feature, modes[next],
                                       Platform::EnhancementSource::kPlayer);
  if (!queued) {
    Core::LogWarn("enhancement", "{}", queued.error());
    controls.notice = "Setting unavailable.";
    ctx.host.PlaySound(MenuSound::kInvalid);
    return;
  }
  ctx.host.PlaySound(MenuSound::kChange);
}

constexpr std::array<std::array<std::string_view, 10>, 3> kGuidePages{{
    {{"FIELD   1 / 3", "Direction: Run", "R2 + direction: Walk", "Square: Jump",
      "Move + Square: Running jump", "Hold R2 for a walking jump",
      "L1 / R1: Turn    Select: Zoom", "Start or R3: First person",
      "Reset: L1 + L2 + R1 + R2", "+ Start + Select. Unsaved data lost!"}},
    {{"SHORTCUTS   2 / 3", "Hold L2, then press one button", "Circle: Warlock",
      "Triangle: Shaman", "Square: Sorcerer", "Cross: Enchanter", "Up: Items",
      "Down: Break Arts", "Right: Chain Abilities", "Left: Defense Abilities"}},
    {{"CONTEXT   3 / 3", "Area aim: Square + Up / Down",
      "Chain or defend: time a fresh", "Square, Triangle or Circle press",
      "Map and Bestiary: L2 + direction", "to rotate, R2 + Up / Down to zoom",
      "Status limbs: L2 + direction", "Status effects: Square + direction",
      "Manual: Square + Up / Down", "turns a whole page"}},
}};

void ShowGuide(Context& ctx, int page, bool opening = true) {
  constexpr int kGuideX = 80;
  if (opening) {
    auto& panel = ctx.state.main_menu.panel;
    if (panel.page != CommandPage::kGuide) {
      LeaveSettingsScene(ctx);
      panel.guide_return = panel.choice;
    }
    panel.page = CommandPage::kGuide;
    panel.choice = page;
    std::ranges::fill(ctx.host.Rows(), MenuRow{});
  }
  auto lines = kGuidePages.at(page);
  if (page == 0 && ctx.state.controls) {
    const auto& settings = ctx.state.controls->settings;
    if (!settings.IsBase("weapon-shortcut")) {
      lines[1] = "Stick: Run   D-pad: Gear";
    }
    if (!settings.IsBase("armor-shortcut")) {
      constexpr int kWalkHint = 5;
      lines[2] = "Hold R2 at rest: Armor sets";
      lines[kWalkHint] = settings.Mode("armor-shortcut") == "walk"
                             ? "Move with R2 to walk"
                             : "Walking is unbound";
    }
  }
  if (page == 0 && ctx.state.controls && Input::DevicePromptsEnabled()) {
    constexpr int kTurn = 6, kLook = 7;
    if (!ctx.state.controls->settings.IsBase("free-look")) {
      if (Input::PromptName(Input::Action::kL3) != "-" &&
          Input::PromptName(Input::Action::kR3) != "-") {
        lines[kTurn] = "L1 / R1: Turn   L3 / R3: Zoom";
      }
      lines[kLook] = "Start: First person";
    } else if (Input::PromptName(Input::Action::kR3) == "-") {
      lines[kLook] = "Start: First person";
    }
  }
  int row = 0;
  const auto line = [&](std::string_view text, bool selected) {
    const auto label = BoundLegend(text);
    if (opening) {
      SlidePanelRow(ctx, row, kGuideX, label, selected);
    } else {
      SettingsRow(ctx, false, row, kScreenWidth - kGuideX, label);
      MenuItem(ctx, row).selected = selected;
    }
    ++row;
  };
  for (const auto text : lines) line(text, false);
  line("Left / Right: Page    Cross: Back", true);
}

void OpenCommandPanel(Context& ctx, CommandPage page, int selected = 0,
                      int tab = 0);

void ReturnToSetting(Context& ctx, std::string_view id) {
  int tab = 0;
  for (const auto& group : kConfigTabs) {
    const auto it = std::ranges::find(group.rows, id, &SettingRow::id);
    if (it != group.rows.end()) {
      OpenCommandPanel(ctx, CommandPage::kConfig,
                       static_cast<int>(it - group.rows.begin()), tab);
      return;
    }
    ++tab;
  }
  throw std::logic_error("Missing editor return setting");
}

void SelectSetting(Context& ctx, int last) {
  const int choice = ctx.state.main_menu.panel.choice;
  const int selected = choice - SettingsOffset(choice, last);
  last = std::min(last, kVisibleSettings - 1);
  for (int i = 0; i <= last; ++i) {
    MenuItem(ctx, kConfigFirst + i).selected = selected == i;
  }
  PointAtCommand(ctx, MenuItem(ctx, kConfigFirst + selected));
}

constexpr int kDeviceRow = 0;
constexpr int kFirstBinding = kDeviceRow + 1;
constexpr int kResetRow = kFirstBinding + static_cast<int>(Input::kActionCount);
constexpr int kBindingsBack = kResetRow + 1;

Input::Action BindingAction(int row) {
  return Input::kActions.at(row - kFirstBinding);
}

std::string_view BindingName(Input::Action action,
                             const Platform::EnhancementSettings& settings) {
  using enum Input::Action;
  const bool modern = !settings.IsBase("free-look");
  switch (action) {
    case kUp:
      return "Move up";
    case kDown:
      return "Move down";
    case kLeft:
      return "Move left";
    case kRight:
      return "Move right";
    case kCross:
      return "Interact / Back";
    case kCircle:
      return "Attack / Confirm";
    case kSquare:
      return "Jump";
    case kTriangle:
      return "Open commands";
    case kL1:
      return "Turn camera left";
    case kR1:
      return "Turn camera right";
    case kL2:
      return "Hold shortcuts";
    case kR2:
      return settings.IsBase("armor-shortcut") ? "Hold to walk" : "Armor sets";
    case kL3:
      return modern ? "Zoom out" : "Zoom out (Modern)";
    case kR3:
      return modern ? "Zoom in" : "First person";
    case kStart:
      return "First person / Start";
    case kSelect:
      return "Toggle zoom";
  }
  throw std::logic_error("Unknown binding action");
}

std::string BindingLabel(const CommandPanel& panel, int row,
                         const Input::Bindings& layout,
                         const Platform::EnhancementControls& controls) {
  if (row == kDeviceRow) {
    return panel.gamepad ? "Device: Controller" : "Device: Keyboard";
  }
  if (row == kResetRow) {
    return panel.reset_pending ? "Confirm reset?" : "Reset to original";
  }
  if (row == kBindingsBack) return "BACK";
  const auto action = BindingAction(row);
  const auto index = static_cast<std::size_t>(action);
  const auto name = BindingName(action, controls.settings);
  const auto pad_name = [&](Input::GamepadControl control) {
    return controls.input ? controls.input->ButtonLabel(control)
                          : Input::GamepadControlName(control);
  };
  if (row == panel.choice && !panel.candidate.empty()) {
    const auto pad = panel.gamepad ? Input::ParseGamepadControl(panel.candidate)
                                   : std::nullopt;
    return std::format("{}: < {} >", name,
                       pad ? pad_name(*pad) : panel.candidate);
  }
  std::string assigned;
  const auto add = [&](std::string_view value) {
    if (!assigned.empty()) assigned += " / ";
    assigned += value;
  };
  if (panel.gamepad) {
    for (auto button : layout.gamepad.at(index)) add(pad_name(button));
  } else {
    for (auto key : layout.keys.at(index)) {
      const auto key_name = Input::KeyName(key);
      add(key_name == "Escape" ? "Esc" : key_name);
    }
  }
  return std::format("{}: {}", name, assigned.empty() ? "Unbound" : assigned);
}

std::string BindingMessage(const CommandPanel& panel,
                           const Platform::EnhancementControls& controls,
                           const Input::Bindings& layout) {
  if (!controls.notice.empty()) {
    return panel.reset_pending ? BoundLegend(controls.notice)
                               : std::string(controls.notice);
  }
  if (!panel.candidate.empty()) {
    const auto owner = layout.Owner(panel.gamepad, panel.candidate);
    const auto action = BindingAction(panel.choice);
    if (owner && *owner != action) {
      if (layout.Primary(action, panel.gamepad).empty()) {
        return "Already in use. Pick a free key.";
      }
      return std::format("Swap with {}?",
                         BindingName(*owner, controls.settings));
    }
    return BoundLegend("Circle: Save   Cross: Cancel");
  }
  if (panel.choice == kDeviceRow) return BoundLegend("Left / Right to change.");
  if (panel.choice >= kResetRow) {
    return BoundLegend("Circle: Choose   Cross: Back");
  }
  return BoundLegend("Circle: Edit   Cross: Back");
}

void BindingRows(Context& ctx, const Platform::EnhancementControls& controls,
                 bool opening) {
  const auto& panel = ctx.state.main_menu.panel;
  const bool editing = !panel.candidate.empty();
  const auto& settings = controls.settings;
  const bool custom = editing || !settings.IsBase("control-remapping");
  const auto draw = [&](const Input::Bindings& layout) {
    constexpr int kWidth = 196;
    SettingsRow(ctx, opening, 0, kScreenWidth - kEntryTitleX,
                editing ? (panel.gamepad ? "EDIT CONTROLLER" : "EDIT KEYBOARD")
                        : (panel.gamepad ? "CONTROLLER" : "KEYBOARD"));
    SettingsRow(ctx, opening, kPanelMessageRow, kScreenWidth - kPanelX,
                BindingMessage(panel, controls, layout));
    const int first = SettingsOffset(panel.choice, kBindingsBack);
    for (int i = 0; i < kVisibleSettings; ++i) {
      const int row = first + i;
      SettingsRow(ctx, opening, kConfigFirst + i,
                  row == kBindingsBack ? kBackWidth : kWidth,
                  BindingLabel(panel, row, layout, controls));
    }
  };
  if (controls.input && !editing) {
    draw(controls.input->CurrentBindings());
  } else {
    draw(controls.bindings->Effective(custom,
                                      !settings.IsBase("mouse-controls")));
  }
}

void ConfirmBinding(Context& ctx, Platform::EnhancementControls& controls) {
  auto& panel = ctx.state.main_menu.panel;
  auto& profile = *controls.bindings;
  const bool desktop = !controls.settings.IsBase("mouse-controls");
  const bool reset = panel.choice == kResetRow;
  if (reset && !panel.reset_pending) {
    panel.reset_pending = true;
    controls.notice = "Circle again to reset.";
    return;
  }
  if (!reset && panel.candidate.empty()) {
    panel.candidate = profile.Effective(true, desktop)
                          .Primary(BindingAction(panel.choice), panel.gamepad);
    if (panel.candidate.empty()) {
      panel.candidate = Input::StepBinding(panel.gamepad, {}, false);
    }
    return;
  }
  const auto result =
      reset ? profile.Reset()
            : profile.Assign(BindingAction(panel.choice), panel.gamepad,
                             panel.candidate, desktop);
  panel.reset_pending = false;
  if (!result) {
    Core::LogWarn("input", "Binding change refused: {}", result.error());
    ctx.host.PlaySound(MenuSound::kInvalid);
    controls.notice = "Not saved. Check bindings.";
    return;
  }
  panel.candidate = {};
  controls.notice = controls.settings.IsBase("control-remapping")
                        ? "Saved. Select Custom to use."
                        : "Custom controls saved.";
}

std::string_view BindingHelp(const CommandPanel& panel) {
  if (!panel.candidate.empty()) {
    return "Left / Right:\nchoose input.\nConfirm to save\nor swap in "
           "the\nCustom layout.";
  }
  if (panel.choice == kDeviceRow) return "Choose keyboard\nor controller.";
  if (panel.choice == kResetRow) {
    return "Reset both\nCustom layouts\nafter you\nconfirm.";
  }
  if (panel.choice == kBindingsBack) return "Return to\nConfig.";
  return "Active inputs.\nFirst is the\nprimary. Edit\nthe Custom\nlayout "
         "here.";
}

bool ArmorBinding(const CommandPanel& panel,
                  const Platform::EnhancementSettings& settings) {
  return panel.candidate.empty() && panel.choice >= kFirstBinding &&
         panel.choice < kResetRow &&
         BindingAction(panel.choice) == Input::Action::kR2 &&
         !settings.IsBase("armor-shortcut");
}

void UpdateBindings(Context& ctx, Platform::EnhancementControls& controls) {
  auto& panel = ctx.state.main_menu.panel;
  const auto buttons = ctx.host.Input();
  const bool select = (buttons.pressed & kPadRRight) != 0;
  const bool cancel = (buttons.pressed & (kPadRUp | kPadRDown)) != 0;
  const bool editing = !panel.candidate.empty();
  if ((cancel && !editing && !panel.reset_pending) ||
      (select && panel.choice == kBindingsBack)) {
    controls.notice = {};
    ctx.host.PlaySound(MenuSound::kLeave);
    ReturnToSetting(ctx, "edit-controls");
    return;
  }
  const bool vertical = (buttons.pressed & (kPadLUp | kPadLDown)) != 0;
  const bool horizontal = (buttons.repeat & (kPadLLeft | kPadLRight)) != 0;
  if (cancel || vertical || horizontal || select) {
    ctx.host.PlaySound(cancel ? MenuSound::kLeave : MenuSound::kChange);
    controls.notice = {};
    if (cancel || vertical || horizontal) panel.reset_pending = false;
    if (cancel) {
      panel.candidate = {};
    } else if (editing && horizontal) {
      panel.candidate = Input::StepBinding(panel.gamepad, panel.candidate,
                                           (buttons.repeat & kPadLLeft) != 0);
    } else if (!editing && vertical) {
      panel.choice = StepChoice(panel.choice, kBindingsBack,
                                (buttons.pressed & kPadLUp) != 0);
    } else if (panel.choice == kDeviceRow) {
      panel.gamepad = !panel.gamepad;
    } else if (horizontal && ArmorBinding(panel, controls.settings)) {
      const auto result = controls.settings.Request(
          "armor-shortcut",
          controls.settings.Mode("armor-shortcut") == "walk" ? "on" : "walk",
          Platform::EnhancementSource::kPlayer);
      if (!result) {
        Core::LogWarn("gear", "Walk binding: {}", result.error());
        controls.notice = "Could not change walk.";
      }
    } else if (select && !horizontal && !vertical) {
      ConfirmBinding(ctx, controls);
    }
  }
  BindingRows(ctx, controls, false);
  if (ArmorBinding(panel, controls.settings)) {
    CommandInfo(ctx,
                controls.settings.Mode("armor-shortcut") == "walk"
                    ? "Walk: Hold\nLeft / Right:\nunbind walk.\nConfirm: "
                      "edit\nboth inputs."
                    : "Walk: Unbound\nLeft / Right:\nhold to walk.\nConfirm: "
                      "edit\narmor input.",
                true);
  } else {
    CommandInfo(ctx, BindingHelp(panel), true);
  }
  SelectSetting(ctx, kBindingsBack);
}

void HudLegend(Context& ctx, const Battle::HudEditor& editor,
               std::string_view error) {
  const auto& layout = editor.Layout();
  const auto box = editor.Bounds(editor.Selection());
  constexpr int kLegendWidth = 240, kTop = 38, kBottom = 143;
  const auto sample = editor.Sample();
  constexpr int kAboveSample = 86;
  const int y = box.y + box.height / 2 >= 112       ? kTop
                : sample == Battle::HudSample::kOff ? kBottom
                                                    : kAboveSample;
  int row = 0;
  const auto line = [&](std::string_view text) {
    const int index = row++;
    PlaceNativeCommand(ctx,
                       {.row = index,
                        .x = (kScreenWidth - kLegendWidth) / 2,
                        .y = y + index * kEnhancedRowSpacing,
                        .w = kLegendWidth},
                       BoundLegend(text));
  };
  line(editor.Heading());
  line("L1/R1: Item   Move/drag   L3: Sample");
  line(std::format("L2/R2: Scale   Triangle: Labels {}",
                   layout.labels ? "On" : "Off"));
  line(std::format("Square: Grid {}   Select: {}",
                   layout.grid ? std::to_string(layout.grid) : "Off",
                   layout.snap && layout.grid ? "Snap" : "Free"));
  if (!error.empty()) {
    line(error);
  } else {
    line(editor.ResetPending() ? "Start again: Reset layout"
                               : "Circle Save  Cross Undo  Start Reset");
  }
  editor.DrawGuides();
  if (sample != Battle::HudSample::kOff) {
    Battle::DrawWeaponStatusSample(sample == Battle::HudSample::kLong);
  }
}

void UpdateHudEditor(Context& ctx, Platform::EnhancementControls& controls) {
  auto& editor = Battle::LiveHudEditor();
  const auto buttons = ctx.host.Input();
  const bool save = (buttons.pressed & kPadRRight) != 0;
  if ((buttons.pressed & kPadRDown) != 0 || !editor.Editing()) {
    editor.Cancel();
    controls.notice = {};
  } else if (save) {
    const auto result = editor.Save();
    if (!result) {
      Core::LogWarn("hud", "Cannot save HUD: {}", result.error());
      controls.notice = "Not saved. Cross to cancel.";
      HudLegend(ctx, editor, controls.notice);
      return;
    }
    controls.notice = {};
    if (auto queued = controls.settings.Request(
            "hud-layout", "on", Platform::EnhancementSource::kPlayer);
        !queued) {
      Core::LogWarn("hud", "HUD activation: {}", queued.error());
      controls.notice = "Saved but not active.";
    }
  } else {
    editor.Process(buttons.pressed, buttons.repeat);
    HudLegend(ctx, editor, controls.notice);
    return;
  }
  ctx.host.PlaySound(MenuSound::kLeave);
  ReturnToSetting(ctx, "edit-hud");
}

void UpdateConfig(Context& ctx, const Settings& settings,
                  Platform::EnhancementControls& controls) {
  auto& panel = ctx.state.main_menu.panel;
  auto& choice = panel.choice;
  const auto features = kConfigTabs.at(panel.tab).rows;
  const auto back = static_cast<int>(features.size());
  const auto pressed = ctx.host.Input().pressed;
  if ((pressed & kPadRLeft) != 0 && !controls.settings.IsBase("control-help")) {
    ctx.host.PlaySound(MenuSound::kSelect);
    ShowGuide(ctx, 0);
    return;
  }
  const bool select = (pressed & kPadRRight) != 0;
  if ((pressed & kPadRDown) != 0 || (select && choice == back)) {
    ctx.host.PlaySound(MenuSound::kLeave);
    PrepareMainMenu(ctx, 1, settings);
    return;
  }
  const auto shoulders = pressed & (Input::L1 | Input::R1);
  if (shoulders == Input::L1 || shoulders == Input::R1) {
    panel.tab = StepChoice(panel.tab, static_cast<int>(kConfigTabs.size()) - 1,
                           shoulders == Input::L1);
    choice = 0;
    controls.notice = {};
    ctx.host.PlaySound(MenuSound::kChange);
    std::ranges::fill(ctx.host.Rows().subspan(1), MenuRow{});
    ConfigRows(ctx, controls, true);
    return;
  }
  if ((pressed & (kPadLUp | kPadLDown)) != 0) {
    controls.notice = {};
    choice = StepChoice(choice, back, (pressed & kPadLUp) != 0);
    ctx.host.PlaySound(MenuSound::kChange);
    SettingInformation(ctx, controls);
  } else if (choice != back &&
             (select || (pressed & (kPadLLeft | kPadLRight)))) {
    const auto id = features[choice].id;
    if (id == "edit-hud") {
      if (!Battle::LiveHudEditor().Begin()) {
        controls.notice = "Check hud-layout.json.";
        ctx.host.PlaySound(MenuSound::kInvalid);
        SettingInformation(ctx, controls);
        return;
      }
      LeaveSettingsScene(ctx);
      ctx.state.main_menu.panel = {.page = CommandPage::kHudLayout};
      std::ranges::fill(ctx.host.Rows(), MenuRow{});
      controls.notice = {};
      ctx.host.PlaySound(MenuSound::kSelect);
      return;
    }
    if (id == "edit-controls" && controls.bindings) {
      LeaveSettingsScene(ctx);
      controls.notice = {};
      ctx.state.main_menu.panel = {
          .page = CommandPage::kBindings,
          .gamepad = controls.input && controls.input->UsingGamepad()};
      std::ranges::fill(ctx.host.Rows(), MenuRow{});
      BindingRows(ctx, controls, true);
      ctx.host.PlaySound(MenuSound::kSelect);
      return;
    }
    controls.notice = {};
    ChangeConfig(ctx, controls, id, (pressed & kPadLLeft) != 0);
    SettingInformation(ctx, controls);
  }
  ConfigRows(ctx, controls, false);
  SelectSetting(ctx, back);
}

void OpenCommandPanel(Context& ctx, CommandPage page, int selected, int tab) {
  const auto text = CommandPanelText(page);
  ctx.state.main_menu.panel = {.page = page, .choice = selected, .tab = tab};
  std::ranges::fill(ctx.host.Rows(), MenuRow{});
  SetCommandLabel(ctx, MenuCommand::kMenu);
  SlidePanelRow(ctx, 0, kEntryTitleX, text.title, true);
  if (SettingsList(page) && ctx.state.controls) {
    SetBackgroundFade(ctx, 1);
    ctx.host.SetSettingsBackdrop(true);
    ctx.host.InitInformationBox(InformationHeader::kInformation);
    RenderAshley(ctx, AshleyRenderMode::kInit);
    ConfigRows(ctx, *ctx.state.controls, true);
    return;
  }
  SlidePanelRow(ctx, kPanelMessageRow, kPanelX, text.message);
  if (ConfirmingExit(page)) {
    SlidePanelRow(ctx, kPanelMessageRow + 1, kPanelX,
                  "Unsaved progress will be lost.");
  }
  const int first = FirstChoiceRow(page);
  const int width = ConfirmingExit(page)  ? kAnswerWidth
                    : text.second.empty() ? kBackWidth
                                          : kDestinationWidth;
  const int x = kScreenWidth - width;
  SlidePanelRow(ctx, first, x, text.first, selected == 0);
  if (!text.second.empty()) {
    SlidePanelRow(ctx, first + 1, x, text.second, selected == 1);
  }
}

int CloseCommandMenu(Context& ctx) {
  LeaveSettingsScene(ctx);
  ctx.state.main_menu.panel = {};
  ctx.host.PlaySound(MenuSound::kLeave);
  ctx.host.SetInformationBoxState(kInformationBoxHidden);
  return -1;
}

void DrawSettingsScene(Context& ctx) {
  auto& panel = ctx.state.main_menu.panel;
  RenderAshley(ctx, AshleyRenderMode::kRender);
  SettingsIcons icons(ctx);
  constexpr int kTabSteps = 4;
  panel.tab_step = std::min(kTabSteps, panel.tab_step + 1);
  DrawCategoryIconStrip(icons, panel.tab_step, 0);
  if (!ctx.state.controls->settings.IsBase("control-help")) {
    constexpr int kGuideIconY = 35;
    constexpr int kGuideTextY = kGuideIconY + 4;
    constexpr int kGuideTextOffset = kIconSize + 3;
    const int left = 10 - CommandOffset(ctx);
    if (Input::DevicePromptsEnabled()) {
      ctx.host.DrawCompactText(
          kOverlayFront, Input::CompactPrompt(Input::Action::kSquare),
          PackXy(left, kGuideTextY), Render::kCompactTextGray);
    } else {
      DrawButtonIcon(ctx, ButtonIcon::kSquare, left, kGuideIconY,
                     kOverlayFront);
    }
    ctx.host.DrawCompactText(kOverlayFront, "GUIDE",
                             PackXy(left + kGuideTextOffset, kGuideTextY),
                             Render::kCompactTextGray);
  }
}

int UpdateCommandPanel(Context& ctx, const Settings& settings) {
  auto& panel = ctx.state.main_menu.panel;
  const auto page = panel.page;
  const bool back_only = SettingsList(page);
  const bool confirm = ConfirmingExit(page);
  const auto buttons = ctx.host.Input();
  SetCommandLabel(ctx, MenuCommand::kMenu);
  if (back_only && ctx.state.controls) DrawSettingsScene(ctx);
  if (!AreMenuRowsIdle(ctx)) return 0;
  if (back_only && (buttons.pressed & kPadRUp) != 0) {
    return CloseCommandMenu(ctx);
  }
  if (page == CommandPage::kHudLayout && ctx.state.controls) {
    UpdateHudEditor(ctx, *ctx.state.controls);
    return 0;
  }
  if (page == CommandPage::kGuide && ctx.state.controls) {
    if ((buttons.pressed & (kPadRDown | kPadRUp | kPadRLeft | kPadRRight)) !=
        0) {
      ctx.host.PlaySound(MenuSound::kLeave);
      OpenCommandPanel(ctx, CommandPage::kConfig, panel.guide_return,
                       panel.tab);
    } else if ((buttons.pressed & (kPadLLeft | kPadLRight)) != 0) {
      ctx.host.PlaySound(MenuSound::kChange);
      ShowGuide(ctx, StepChoice(panel.choice,
                                static_cast<int>(kGuidePages.size()) - 1,
                                (buttons.pressed & kPadLLeft) != 0));
    } else if (Input::DevicePromptsEnabled()) {
      ShowGuide(ctx, panel.choice, false);
    }
    return 0;
  }
  if (page == CommandPage::kBindings && ctx.state.controls &&
      ctx.state.controls->bindings) {
    UpdateBindings(ctx, *ctx.state.controls);
    return 0;
  }
  if (back_only && ctx.state.controls) {
    UpdateConfig(ctx, settings, *ctx.state.controls);
    return 0;
  }
  if ((buttons.pressed & (kPadRUp | kPadRDown)) != 0 ||
      ((buttons.pressed & kPadRRight) != 0 &&
       (back_only || (confirm && panel.choice == 0)))) {
    ctx.host.PlaySound(MenuSound::kLeave);
    if (confirm) {
      OpenCommandPanel(ctx, CommandPage::kExit,
                       page == CommandPage::kConfirmDesktop ? 1 : 0);
    } else {
      PrepareMainMenu(ctx, 1, settings);
    }
    return 0;
  }
  if ((buttons.pressed & kPadRRight) != 0) {
    ctx.host.PlaySound(MenuSound::kSelect);
    if (page == CommandPage::kExit) {
      OpenCommandPanel(ctx, panel.choice == 0 ? CommandPage::kConfirmTitle
                                              : CommandPage::kConfirmDesktop);
    } else if (confirm) {
      panel.page = page == CommandPage::kConfirmTitle
                       ? CommandPage::kLeaveForTitle
                       : CommandPage::kLeaveForDesktop;
    }
    return 0;
  }
  const int first = FirstChoiceRow(page);
  // Carrying a held direction into the prompt must never select Yes.
  if (!back_only && (buttons.pressed & (kPadLUp | kPadLDown)) != 0) {
    ctx.host.PlaySound(MenuSound::kChange);
    panel.choice = 1 - panel.choice;
  }
  if (!back_only) MenuItem(ctx, first + 1 - panel.choice).selected = 0;
  auto& row = MenuItem(ctx, first + panel.choice);
  row.selected = 1;
  if (page == CommandPage::kExit) {
    CommandInfo(ctx, panel.choice == 0
                         ? "End this session and\nshow the title menu."
                         : "Close the game and\nreturn to Windows.");
  } else if (confirm) {
    CommandInfo(ctx, panel.choice == 0
                         ? "Go back without\nlosing progress."
                         : "Leave without saving\nyour latest progress.");
  }
  PointAtCommand(ctx, row);
  return 0;
}

int SelectMainMenuEntry(Context& ctx, std::uint32_t enabled) {
  const Buttons buttons = ctx.host.Input();
  std::uint32_t selected = ctx.state.submenu_states[0];
  MenuRow& previous_row = MenuItem(ctx, static_cast<int>(selected));
  if ((buttons.pressed & kPadRRight) != 0) {
    if (selected >= kMainMenuEntries) {
      if (selected >= Word(CommandCount(ctx.state)) ||
          ctx.state.control.loading) {
        ctx.host.PlaySound(MenuSound::kInvalid);
        return 0;
      }
      ctx.host.PlaySound(MenuSound::kSelect);
      ctx.host.SetInformationBoxState(kInformationBoxHidden);
      OpenCommandPanel(ctx,
                       kExtraCommands.at(selected - kMainMenuEntries).page);
      return 0;
    }
    ctx.host.PlaySound(MenuSound::kSelect);
    previous_row.selected = 1;
    previous_row.background_width = 1;
    ctx.host.SetInformationBoxState(kInformationBoxHidden);
    return static_cast<int>(selected) + 1;
  }
  previous_row.selected = 0;
  if ((buttons.pressed & (kPadRUp | kPadRDown)) != 0) {
    return CloseCommandMenu(ctx);
  }
  if ((buttons.repeat & kPadLUp) != 0) {
    const auto previous = PreviousEnabledEntry(ctx, enabled, selected);
    if (!previous) {
      return 0;
    }
    selected = *previous;
  }
  if ((buttons.repeat & kPadLDown) != 0) {
    ++selected;
  }
  const auto next = NextEnabledEntry(ctx, enabled, selected);
  if (!next) {
    return 0;
  }
  selected = *next;
  if (selected != ctx.state.submenu_states[0]) {
    ctx.host.PlaySound(MenuSound::kChange);
    ctx.state.submenu_states[0] = static_cast<std::uint8_t>(selected);
  }
  MenuRow& row = MenuItem(ctx, static_cast<int>(selected));
  row.selected = 1;
  if (selected >= kMainMenuEntries) {
    CommandInfo(ctx, kExtraCommands.at(selected - kMainMenuEntries).help);
  }
  PointAtCommand(ctx, row);
  if (row.unselectable != 0) {
    ExplainRestriction(ctx, selected, buttons.held);
  } else {
    ctx.host.SetInformationBoxState(kInformationBoxHidden);
  }
  return 0;
}

// The screens a menu opened without the main menu runs (restriction 0x200).
struct EventScreen {
  int menu = 0;
  Submenu submenu = Submenu::kResults;
};

constexpr std::array<EventScreen, 6> kEventScreens{{
    {.menu = kChallengeMenu, .submenu = Submenu::kResults},
    {.menu = kUnlockMenu, .submenu = Submenu::kUnlockNotifications},
    {.menu = 14, .submenu = Submenu::kContainer},
    {.menu = 8, .submenu = Submenu::kRename},
    {.menu = 13, .submenu = Submenu::kSetup},
    {.menu = kLootMenu, .submenu = Submenu::kLoot},
}};

[[nodiscard]] std::optional<Submenu> EventSubmenu(Context& ctx, int menu) {
  for (const EventScreen& screen : kEventScreens) {
    if (screen.menu == menu) {
      return screen.submenu;
    }
  }
  if (menu == kDataMenu) {
    if ((ctx.state.action_restrictions & kContainerSave) != 0) {
      return Submenu::kContainerSave;
    }
    if (ctx.host.Story().game_over == 1) {
      return Submenu::kGameOver;
    }
  }
  return std::nullopt;
}

[[nodiscard]] int RunEventScreen(Context& ctx, int menu, int state_index,
                                 bool loaded) {
  if (!loaded) {
    return 0;
  }
  const auto submenu = EventSubmenu(ctx, menu);
  if (!submenu) {
    ctx.state.action_restrictions = 0;
    return 0;
  }
  return ctx.host.RunSubmenu(*submenu, state_index);
}

// vs_mainMenu_exec's first step: the entry's title slides to the top right.
void OpenMainMenuEntry(Context& ctx, int packed_menu_state, int row) {
  const int entry = (packed_menu_state & kMenuMask) - 1;
  if ((packed_menu_state & kOpenedFromMainMenu) == 0) {
    int unselectable = 0;
    if (entry == Entry(Submenu::kMagic) ||
        entry == Entry(Submenu::kBreakArts)) {
      unselectable = static_cast<int>(
          (ctx.state.action_restrictions & EntryRestrictions(entry)) != 0);
    }
    PlaceCommand(ctx, {.row = entry,
                       .x = kScreenWidth,
                       .y = kFirstRowY,
                       .w = kEntryTitleWidth,
                       .background_width = kEntryTitleBackground})
        .unselectable = static_cast<std::uint8_t>(unselectable);
  }
  if (entry == Entry(Submenu::kInventory) || entry == Entry(Submenu::kStatus) ||
      entry == Entry(Submenu::kData) || entry == Entry(Submenu::kScore)) {
    SetBackgroundFade(ctx, 1);
  }
  SetCommandLabel(ctx, MenuCommand::kMenu);
  ClearMenuExcept(ctx, entry);
  MenuRow& title = MenuItem(ctx, row);
  title.state = RowState::kSlideX;
  title.target0 = kEntryTitleX;
  title.selected = 1;
  if (entry == Entry(Submenu::kStatus)) {
    SetBackgroundPriority(ctx, kStatusBackgroundOt, kFullBrightness);
    title.target0 = kScreenWidth;
  }
}

// The second step: the title rises once idle; the status screen also
// slides in Ashley's name.
[[nodiscard]] bool RaiseMainMenuEntry(Context& ctx, int packed_menu_state,
                                      int row) {
  const int entry = (packed_menu_state & kMenuMask) - 1;
  MenuRow& title = MenuItem(ctx, row);
  if (title.state != RowState::kIdle) {
    return false;
  }
  title.state = RowState::kSlideY;
  title.target0 = kFirstRowY;
  if (entry == Entry(Submenu::kStatus)) {
    MenuRow& name = SetMenuItem(ctx,
                                {.row = Entry(Submenu::kStatus),
                                 .x = kScreenWidth,
                                 .y = kFirstRowY,
                                 .w = kEntryTitleWidth,
                                 .background_width = kEntryTitleBackground},
                                ctx.host.AshleyName());
    name.state = RowState::kSlideX;
    name.target0 = kEntryTitleX;
    name.selected = 1;
  }
  return true;
}

[[nodiscard]] int RunMainMenuEntry(Context& ctx, int packed_menu_state,
                                   bool loaded) {
  const int menu = packed_menu_state & kMenuMask;
  const int state_index = packed_menu_state & kStateIndexMask;
  const int row = (packed_menu_state - 1) & kStateIndexMask;
  std::uint8_t& submenu_state =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  if (submenu_state == 0) {
    OpenMainMenuEntry(ctx, packed_menu_state, row);
    submenu_state = 1;
    return 0;
  }
  if (submenu_state == 1) {
    if (!RaiseMainMenuEntry(ctx, packed_menu_state, row)) {
      return 0;
    }
    constexpr std::uint8_t kEntryRunning = 3;
    submenu_state = kEntryRunning;
  }
  if (!loaded) {
    return 0;
  }
  if (menu > kMainMenuEntries) {
    ctx.host.Refuse(std::format("main menu entry {} has no screen", menu));
    return 0;
  }
  return ctx.host.RunSubmenu(static_cast<Submenu>(menu - 1), state_index);
}

void SelectFromMainMenu(Context& ctx) {
  SetCommandLabel(ctx, MenuCommand::kCommand);
  int state = UpdateMainMenuSelection(ctx, 0);
  if (state == 0) {
    return;
  }
  if (state > 0) {
    state |= kOpenedFromMainMenu;
  } else {
    state = kMenuClosing;
    SetCommandLabel(ctx, MenuCommand::kNone);
  }
  ctx.state.control.current_menu = static_cast<std::uint8_t>(state);
}
}  // namespace

namespace {
constexpr std::uint32_t kGearDark = 0x200B04;
constexpr std::uint32_t kGearBlue = 0x602000;
constexpr std::uint32_t kGearTeal = 0x706010;
constexpr int kGearInset = 6;

void GearLine(Context& ctx, const Box& box, std::string_view text,
              bool highlighted) {
  ctx.host.DrawGeometry(
      kRowShadowLayer,
      std::array{Panel(box, kGearDark, highlighted ? kGearTeal : kGearBlue)});
  Render::FontStyle style;
  Render::SetMenuFontStyle(style, kRowFontPaletteBase);
  int pen = box.x + kGearInset;
  for (const char letter : text) {
    const auto glyph = Content::VariableFontCell(std::string_view(&letter, 1));
    if (!glyph || pen + Render::VariableWidthGlyphAdvance(
                            style, ctx.tables.glyph_widths, *glyph) >
                      box.x + box.w) {
      ctx.host.Refuse("Gear text outside its row");
      return;
    }
    pen = DrawRowCell(ctx, style, *glyph, pen, box.y);
  }
}

std::string CompactSetName(std::string_view name) {
  std::string label;
  const auto tokens = Content::ParseNativeText(name, "armor set");
  if (!tokens) throw std::logic_error(tokens.error());
  for (const auto& token : *tokens) {
    char c = token.identity.size() == 1 ? token.identity.front() : '?';
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    label += c < ' ' || c > 'Z' || c == '#' || c == '$' ? '?' : c;
  }
  return label;
}
}  // namespace

void DrawGearOverlay(Context& ctx) {
  using enum Items::ArmorOperation;
  const auto& gear = Items::LiveGear();
  if (!ctx.state.enhanced) return;
  constexpr int kCenter = 160, kTitle = 62, kFooter = 164;
  constexpr std::uint32_t kBright = 0xFFFFFF, kDim = 0x505050;
  const auto label = [&](int x, int y, std::string_view what, bool lit) {
    ctx.host.DrawCompactText(kOverlayFront, what, PackXy(x, y),
                             lit ? kBright : kDim);
  };
  const auto heading = gear.operation == kConfirm
                           ? "$REPLACE WITH CURRENT ARMOR?"
                       : gear.operation == kRename ? "$RENAME ARMOR SET"
                       : gear.operation == kStore  ? "$STORE CURRENT ARMOR"
                                                   : "$EQUIP ARMOR SET";
  label(kCenter, kTitle, heading, true);
  constexpr std::array<int, 4> kX{87, 105, 87, 69};
  constexpr std::array<int, 4> kY{90, 113, 136, 113};
  constexpr int kFaceOffset = 146;
  for (std::size_t i = 0; i < Items::kArmorSetCount; ++i) {
    const auto slot = i % kX.size();
    const auto prefix = slot == 3 ? "#" : slot == 1 ? "" : "$";
    auto text = CompactSetName(gear.book.Name(i));
    constexpr std::size_t kShort = 7;
    const auto limit = slot % 2 ? kShort : 2 * kShort;
    if (text.size() > limit) {
      text = text.substr(0, limit - 1) + ".";
    }
    label(kX.at(slot) + (i >= kX.size() ? kFaceOffset : 0), kY.at(slot),
          prefix + text,
          gear.operation == kConfirm ? gear.choice == i : gear.book.HasSet(i));
  }
  const auto help = gear.operation == kConfirm
                        ? "Circle: Save   Cross: Cancel"
                        : "L1: Store  R1: Rename  Release R2: Close";
  label(kCenter, kFooter, "$" + CompactSetName(BoundLegend(help)), true);
}

void DrawGearPins(Context& ctx,
                  std::span<const std::optional<Items::ItemHandle>> items,
                  int first, std::optional<Items::ItemHandle> selected) {
  using enum Items::InventoryTable;
  auto& gear = Items::LiveGear();
  auto& bag = Items::LiveInventory();
  if (selected && ((selected->table != kWeapon && selected->table != kShield) ||
                   !bag.Check(*selected))) {
    return;
  }
  const auto buttons = ctx.host.Input();
  if (buttons.pressed) gear.pin_error.clear();
  if (selected && buttons.pressed == Input::Select) {
    if (auto result = gear.book.TogglePin(bag, *selected); !result) {
      Core::LogWarn("gear", "Pin change refused: {}", result.error());
      gear.pin_error = result.error() == "Unpin an item first"
                           ? result.error()
                           : "Pin not saved";
      ctx.host.PlaySound(MenuSound::kInvalid);
    } else {
      ctx.host.PlaySound(MenuSound::kChange);
    }
  }
  const Box hint_box{6 - InventorySide(ctx.state), 2, 146, 14};
  if (selected) {
    const auto hint =
        gear.book.Number(bag, *selected) ? "Select: Unpin" : "Select: Pin";
    GearLine(ctx, hint_box,
             gear.pin_error.empty() ? BoundLegend(hint) : gear.pin_error, true);
  }
  constexpr int kRight = 305, kRise = 2;
  for (int i = 0; i < Inventory::kEquipmentVisibleRows &&
                  first + i < static_cast<int>(items.size());
       ++i) {
    const auto& item = items[first + i];
    const int pin = item ? gear.book.Number(bag, *item) : 0;
    if (!pin) continue;
    const auto& row = MenuItem(ctx, Inventory::kEquipmentFirstRow + i);
    ctx.host.DrawCompactText(
        kOverlayFront, std::to_string(pin),
        PackXy(kRight + InventorySide(ctx.state), row.y + kRise),
        Render::kCompactTextGray);
  }
}

void CancelPendingMenuOverlay(Context& ctx) {
  if (ctx.state.control.loading == 0) return;
  ctx.state.main_menu.panel = {};
  ctx.host.ForgetOverlayLoad();
  ctx.state.loaded_sub_menu = -1;
  ctx.state.control = {.current_menu = kMenuClosed};
  ctx.state.submenu_states = {};
  ctx.state.shortcut_invoked = 0;
  ctx.state.opened_without_main_menu = 0;
  ctx.state.action_restrictions = 0;
  // Action, chest and event callers all leave the menu on status 2. A
  // cleared choice takes the cancellation path, never an old action.
  ctx.state.action_selection = {};
  ctx.state.action_selection.menu_status = kMenuDone;
}

// decomp: BATTLE.PRG vs_battle_loadMenuPrg (src/BATTLE/BATTLE.PRG/5BF94.c:2127)
OverlayLoadResult LoadMenuOverlay(Context& ctx, int packed_menu_state) {
  const int sub_menu = packed_menu_state & kSubMenuMask;
  if (sub_menu == kQuitMenu) {
    return OverlayLoadResult::kReady;
  }
  if (sub_menu == 0 && ctx.state.loaded_sub_menu > 0) {
    return OverlayLoadResult::kReady;
  }
  if (ctx.state.loaded_sub_menu != sub_menu) {
    ctx.state.loaded_sub_menu = static_cast<std::int8_t>(sub_menu);
    ctx.state.control.loading = 1;
    ctx.host.BeginOverlayLoad(sub_menu,
                              ctx.state.shortcut_invoked == kItemShortcut);
  }
  if (ctx.state.control.loading == 0) {
    if (ctx.host.ReleaseBackgroundBuffer()) {
      ctx.host.StoreEquippedStats();
    }
    return OverlayLoadResult::kReady;
  }
  const auto result = ctx.host.PollOverlayLoad();
  if (result == OverlayLoadResult::kFailed) {
    ctx.host.Refuse(std::format("menu overlay {} load failed", sub_menu));
    CancelPendingMenuOverlay(ctx);
    return result;
  }
  if (result == OverlayLoadResult::kPending) return result;
  if (sub_menu == 0) {
    ctx.state.main_menu = MainMenuStatics{};
    ctx.host.ResetMainMenuOverlay();
  }
  ctx.state.control.loading = 0;
  if (ctx.state.opened_without_main_menu != 0) {
    if (ctx.state.shortcut_invoked == kItemShortcut) {
      ctx.host.UpdateMiscItemShortcut(1);
      return OverlayLoadResult::kPending;
    }
    return OverlayLoadResult::kReady;
  }
  if (sub_menu == 0) {
    LoadBackgroundTexture(ctx);
  }
  return OverlayLoadResult::kPending;
}

// decomp: BATTLE.PRG func_800C930C (src/BATTLE/BATTLE.PRG/5BF94.c:2380)
int UpdateMainMenuSelection(Context& ctx, int mode) {
  Settings settings = ctx.host.MenuSettings();
  settings.menu_flags &= kMainMenuEntryBits;
  if (EnhancedCommands(ctx.state)) {
    settings.menu_flags |= kCommandBits & ~kMainMenuEntryBits;
  }
  if (mode != 0) {
    PrepareMainMenu(ctx, mode, settings);
    return 0;
  }
  if (ctx.state.main_menu_cursor_animation < 0) {
    SlideInMainMenu(ctx, settings.menu_flags);
    return 0;
  }
  if (ctx.state.main_menu.panel.page != CommandPage::kRoot) {
    if (!EnhancedCommands(ctx.state)) {
      PrepareMainMenu(ctx, 1, settings);
      return 0;
    }
    if (ctx.state.control.loading != 0) return 0;
    return UpdateCommandPanel(ctx, settings);
  }
  return SelectMainMenuEntry(ctx, settings.menu_flags);
}

// decomp: BATTLE.PRG updateMenu (src/BATTLE/BATTLE.PRG/5BF94.c:2517; was
// func_800C97BC)
void UpdateMenuOverlay(Context& ctx) {
  int packed_menu_state = ctx.state.control.current_menu;
  if (packed_menu_state == kMenuReturning) {
    ctx.state.action_selection.menu_status = kMenuDone;
    ctx.state.control.current_menu = kMenuClosed;
  }
  const int selected = packed_menu_state & kMenuMask;
  if (selected == kMenuClosed) {
    return;
  }
  const auto overlay = LoadMenuOverlay(ctx, 0);
  if (overlay == OverlayLoadResult::kFailed) return;
  if (overlay == OverlayLoadResult::kReady) {
    if (ctx.state.shortcut_invoked == kItemShortcut) {
      ctx.host.UpdateMiscItemShortcut(0);
      return;
    }
    UpdateMainMenu(ctx, packed_menu_state);
    return;
  }
  if (selected == 0) {
    const int result = UpdateMainMenuSelection(ctx, 0);
    if (result != 0) {
      packed_menu_state =
          result > 0 ? (result | kOpenedFromMainMenu) : kMenuClosing;
      ctx.state.control.current_menu =
          static_cast<std::uint8_t>(packed_menu_state);
    }
  }
  if (packed_menu_state >= kMenuClosing || selected == 0) {
    for (int i = 0; i < CommandCount(ctx.state); ++i) {
      DrawMenuItem(ctx, MenuItem(ctx, i));
    }
  }
}

// decomp: BATTLE.PRG vs_battle_drawCursor (src/BATTLE/BATTLE.PRG/5BF94.c:4089)
int DrawMainMenuCursor(Context& ctx, int step, int position) {
  return DrawCommandCursor(ctx, step, kMainCursorX,
                           position * kRowSpacing + kMainCursorY);
}

// decomp: MAINMENU.PRG quitDelay (src/MENU/MAINMENU.PRG/C48.c:297; was
// _quitDelay)
int QuitDelay(Context& ctx) {
  constexpr int kQuitFrames = 5;
  const int frames = ++ctx.state.main_menu.quit_delay;
  ClearMenuExcept(ctx, kNoRow);
  return static_cast<int>(frames == kQuitFrames);
}

// decomp: MAINMENU.PRG func_800FAA5C (src/MENU/MAINMENU.PRG/C48.c:316)
int ReturnFromSubmenu(Context& ctx, int packed_menu_state) {
  if ((packed_menu_state & kOpenedFromMainMenu) != 0) {
    ctx.state.control.current_menu = 0;
    UpdateMainMenuSelection(ctx, 1);
    return 0;
  }
  ctx.state.control.current_menu = kMenuReturning;
  return 1;
}

int ApplyScreenExit(Context& ctx, int state_index, const ScreenExit& exit) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    ctx.host.Refuse(
        std::format("screen state {} outside the menu", state_index));
    return 0;
  }
  if (exit.outcome == ScreenOutcome::kRunning) {
    return 0;
  }
  ctx.state.submenu_states[static_cast<std::size_t>(state_index)] = 0;
  MenuControl& control = ctx.state.control;
  const auto menu = static_cast<std::uint8_t>(Entry(exit.screen) + 1);
  switch (exit.outcome) {
    case ScreenOutcome::kClose:
      control.current_menu = menu;
      break;
    case ScreenOutcome::kExecuteAction:
      SetExecuteAbility(ctx.state.action_selection, exit.action);
      ctx.state.action_selection.selection_kind = exit.selection_kind;
      control.execute_ability_type = exit.resume_step;
      control.return_state = control.current_menu;
      control.current_menu = menu;
      break;
    case ScreenOutcome::kReturn:
    case ScreenOutcome::kRunning:
    default:
      break;
  }
  return 1;
}

// decomp: MAINMENU.PRG vs_mainMenu_exec (src/MENU/MAINMENU.PRG/C48.c:334)
void UpdateMainMenu(Context& ctx, int packed_menu_state) {
  ctx.host.BindInventoryViews();
  const int state_index = packed_menu_state & kStateIndexMask;
  const auto overlay = LoadMenuOverlay(ctx, packed_menu_state);
  if (overlay == OverlayLoadResult::kFailed) return;
  const bool loaded = overlay == OverlayLoadResult::kReady;
  const int selected = packed_menu_state & kMenuMask;
  int submenu_return = 0;
  if (selected == 0) {
    SelectFromMainMenu(ctx);
  } else if (selected == kQuitMenu) {
    submenu_return = QuitDelay(ctx);
  } else if ((ctx.state.action_restrictions & kOpenedByEvent) != 0) {
    submenu_return = RunEventScreen(ctx, selected, state_index, loaded);
  } else {
    submenu_return = RunMainMenuEntry(ctx, packed_menu_state, loaded);
  }
  if (submenu_return == 0 ||
      ReturnFromSubmenu(ctx, ctx.state.control.current_menu) == 0) {
    UpdateScreen(ctx);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_renderScreen
// (src/MENU/MAINMENU.PRG/58EC.c:1719)
void UpdateScreen(Context& ctx) {
  int fade = ctx.state.main_menu.background_fade_step;
  if (ctx.host.HasItems(ItemList::kRows)) {
    UpdateRowSelection(ctx);
  }
  if (ctx.state.main_menu.background_fade_state != 0) {
    fade = std::min(fade + kFadeStep, kFadeLimit);
  } else {
    fade = std::max(fade - kFadeStep, 0);
  }
  ctx.state.main_menu.background_fade_step = fade;
  if (fade != 0) {
    DrawBackground(ctx, fade);
  }
  if (ctx.state.shortcut_invoked == 0) {
    DrawCommandLabel(ctx);
  }
  if (!ctx.host.Rows().empty()) {
    UpdateAndDrawRows(ctx);
  }
  DrawActionCostPanel(ctx);
  ctx.host.UpdateStatPanels();
}

// decomp: MENU5.PRG setNextAction (src/MENU/MENU5.PRG/4D8.c:100; was
// _setNextAction)
void SetMenuVisible(Context& ctx, int display) {
  if (display != 0) {
    SetCommandLabel(ctx, MenuCommand::kMenu);
    ctx.state.main_menu.hide_menu = 0;
    return;
  }
  SetCommandLabel(ctx, MenuCommand::kNone);
  ctx.state.main_menu.hide_menu = 1;
}
namespace {
// VS::Actors::LiveActorStateFlags(0) and Ashley's statuses
// (the status flags of src/BATTLE/BATTLE.PRG/146C.h:486).
constexpr std::uint32_t kStateLocked = 0x80000;
constexpr std::uint32_t kStateLimitMask = 0x40100000;
constexpr std::uint32_t kStateLimited = 0x100000;
constexpr std::uint32_t kStatusStrDown = 1U << 0;
constexpr std::uint32_t kStatusRegen = 1U << 12;
constexpr std::uint32_t kStatusWard = 1U << 13;
// The restriction bits ActionRestrictionFlags returns.
constexpr std::int32_t kRestrictionLocked = 2;
constexpr std::int32_t kRestrictionLimited = 4;
constexpr std::int32_t kRestrictionSheathed = 8;
constexpr std::int32_t kRestrictionNoMp = 0x20;
constexpr std::int32_t kRestrictionNoHp = 0x40;
constexpr std::int32_t kRestrictionRegenOrStrDown = 0x80;
constexpr std::int32_t kRestrictionWard = 0x100;
constexpr int kEventMode = 2;

// The ability groups the main menu enables (magic, break arts, battle
// abilities) and the story's extra entries.
constexpr int kAbilityGroups = 3;
constexpr int kIntroDone = 3;
constexpr std::uint32_t kStoryEntries = 0x120;
// The shortcuts: spell classes 1..4, the items, break arts, abilities 7..8.
constexpr int kLastSpellShortcut = 4;
constexpr int kBreakArtShortcut = 6;
constexpr int kFirstAbilityShortcut = 7;
constexpr int kLastAbilityShortcut = 8;
constexpr int kChestLocationBase = 0x40;

void PrepareWorkspace(Context& ctx) {
  ctx.state.loaded_sub_menu = -1;
  ctx.state.row_text = {};
  ctx.state.main_menu.list_text.clear();
  ctx.state.main_menu.action_text.clear();
  if (!ctx.host.AllocateWorkspace()) {
    ctx.host.Refuse("menu workspace allocation failed");
    return;
  }
  auto flags = static_cast<std::uint16_t>(ctx.host.MenuSettings().menu_flags);
  const auto ranges = ctx.tables.ability_group_action_ranges;
  for (int group = 0; group < kAbilityGroups; ++group) {
    const auto at = static_cast<std::size_t>(group) * 2;
    if (at + 1 >= ranges.size()) {
      ctx.host.Refuse("ability group outside the table");
      break;
    }
    for (int action = ranges[at]; action < ranges[at + 1]; ++action) {
      if (ctx.host.IsActionUnlocked(action)) {
        flags = static_cast<std::uint16_t>(flags | (1U << group));
        break;
      }
    }
  }
  const StoryFlags story = ctx.host.Story();
  if (story.teleportation_state != 0) {
    flags = static_cast<std::uint16_t>(flags | 1U);
  }
  if (story.intro_state >= kIntroDone) {
    flags = static_cast<std::uint16_t>(flags | kStoryEntries);
  }
  ctx.host.SetMenuFlags(flags);
  UpdateMainMenuSelection(ctx, kOpenMainMenu);
}
}  // namespace

// decomp: BATTLE.PRG vs_battle_initUi (src/BATTLE/BATTLE.PRG/5BF94.c:3050; was
// func_800CA9C0)
void InitGameInterface(Context& ctx) {
  ctx.host.ResetBattleInterface();
  ctx.state.main_menu.panel = {};
  ctx.state.loaded_sub_menu = -1;
  ctx.state.unused_interface_flag = 0;
  ctx.host.ForgetWorkspace();
  ctx.state.row_text = {};
  ctx.state.main_menu.list_text.clear();
  ctx.state.main_menu.action_text.clear();
  ctx.host.ForgetBackgroundBuffer();
  ctx.state.control = MenuControl{};
  ctx.host.ForgetOverlayLoad();
  ctx.state.control.current_menu = kMenuClosed;
  ctx.state.action_selection = ActionSelection{};
  ctx.state.submenu_states = {};
  ctx.host.DestroyScreens();
  std::ranges::fill(ctx.host.MenuMemory(), std::uint8_t{0});
}

void ResetBattleProgramState(State& state) noexcept {
  state.main_menu.panel = {};
  state.shortcut_invoked = 0;
  state.opened_without_main_menu = 0;
  state.unlocked_break_art = 0;
  state.unlocked_battle_ability = 0;
  state.save_location_id = 0;
  state.action_restrictions = 0;
  state.main_menu_cursor_animation = 0;
  state.loot_lists = LootListId{};
  state.loot_entry = LootEntryId{};
}

// decomp: BATTLE.PRG func_800CAB40 (src/BATTLE/BATTLE.PRG/5BF94.c:3084)
void ResumeAfterActionSelection(Context& ctx) {
  ctx.state.action_selection.ClearChoice();
  ctx.state.action_selection.menu_status = kMenuOpen;
  if (ctx.state.shortcut_invoked == kItemShortcut) {
    ctx.state.control.current_menu = kItemsMenu;
    ctx.host.UpdateMiscItemShortcut(2);
  } else {
    const std::uint8_t return_state = ctx.state.control.return_state;
    ctx.state.control.current_menu = return_state;
    ctx.state.submenu_states[static_cast<std::size_t>(return_state &
                                                      kStateIndexMask)] =
        ctx.state.control.execute_ability_type;
  }
}

// decomp: BATTLE.PRG func_800CABE0 (src/BATTLE/BATTLE.PRG/5BF94.c:3101)
std::int32_t RestrictionFlagsOf(const RestrictionInputs& inputs, int mode) {
  std::int32_t flags = 0;
  if ((inputs.state_flags & kStateLocked) != 0) {
    flags = kRestrictionLocked;
  }
  if ((inputs.state_flags & kStateLimitMask) == kStateLimited) {
    flags |= kRestrictionLimited;
  }
  if (!inputs.weapon_drawn) {
    flags |= kRestrictionSheathed;
  }
  if (inputs.mp == 0) {
    flags |= kRestrictionNoMp;
  }
  if (inputs.hp == 0) {
    flags |= kRestrictionNoHp;
  }
  if ((inputs.statuses & (kStatusRegen | kStatusStrDown)) != 0) {
    flags |= kRestrictionRegenOrStrDown;
  }
  if ((inputs.statuses & kStatusWard) != 0) {
    flags |= kRestrictionWard;
  }
  if (mode == kEventMode) {
    flags |= kOpenedByEvent;
  }
  return flags;
}

// decomp: BATTLE.PRG func_800CABE0 (src/BATTLE/BATTLE.PRG/5BF94.c:3101)
std::int32_t ActionRestrictionFlags(Context& ctx, int mode) {
  const auto inputs = ctx.host.Restrictions();
  if (!inputs) {
    ctx.host.Refuse("action restrictions without Ashley");
    return mode == kEventMode ? kOpenedByEvent : 0;
  }
  return RestrictionFlagsOf(*inputs, mode);
}

// decomp: BATTLE.PRG openMenu (src/BATTLE/BATTLE.PRG/5BF94.c:3141; was
// func_800CACD0)
int OpenGameMenu(Context& ctx, int menu_state, int mode) {
  if (ctx.state.control.current_menu != kMenuClosed) {
    ctx.host.PlaySound(MenuSound::kInvalid);
    return 0;
  }
  ctx.state.shortcut_invoked = 0;
  ctx.state.opened_without_main_menu = 0;
  ctx.state.action_restrictions = ActionRestrictionFlags(ctx, mode);
  ctx.state.action_selection.ClearChoice();
  ctx.state.control.current_menu = static_cast<std::uint8_t>(menu_state);
  ctx.state.action_selection.menu_status = kMenuOpen;
  if (mode == 0) {
    ctx.host.PlaySound(MenuSound::kOpen);
  }
  if (ctx.host.Rows().empty()) {
    PrepareWorkspace(ctx);
  }
  return 1;
}

// decomp: BATTLE.PRG validateShortcutSelection
// (src/BATTLE/BATTLE.PRG/5BF94.c:3239; was vs_battle_validateShortcutSelection)
int OpenShortcutMenu(Context& ctx, int shortcut) {
  bool none_unlocked = false;
  int menu_state = 0;
  if (shortcut >= 1 && shortcut <= kLastSpellShortcut) {
    none_unlocked = !ctx.host.HasUnlockedSpellClass(shortcut - 1);
    menu_state = Entry(Submenu::kMagic) + 1;
  } else if (shortcut == kItemShortcut) {
    menu_state = kItemsMenu;
  } else if (shortcut == kBreakArtShortcut) {
    none_unlocked = !ctx.host.HasUnlockedWeaponBreakArt();
    menu_state = Entry(Submenu::kBreakArts) + 1;
  } else if (shortcut >= kFirstAbilityShortcut &&
             shortcut <= kLastAbilityShortcut) {
    none_unlocked =
        !ctx.host.HasUnlockedBattleAbility(shortcut - kFirstAbilityShortcut);
    menu_state = Entry(Submenu::kBattleAbilities) + 1;
  }
  if (none_unlocked) {
    ctx.host.PlaySound(MenuSound::kInvalid);
    ctx.state.action_selection.ClearChoice();
    ctx.state.action_selection.menu_status = kMenuDone;
    return 0;
  }
  const int opened = OpenGameMenu(ctx, menu_state, 0);
  ctx.state.shortcut_invoked = static_cast<std::uint8_t>(shortcut);
  ctx.state.opened_without_main_menu = 1;
  return opened;
}

// decomp: BATTLE.PRG freeMenuItems (src/BATTLE/BATTLE.PRG/5BF94.c:3280; was
// func_800CB114)
void ReleaseMenuRows(Context& ctx) {
  Battle::LiveHudEditor().Cancel();
  LeaveSettingsScene(ctx);
  CancelPendingMenuOverlay(ctx);
  ctx.state.main_menu.panel = {};
  if (!ctx.host.Rows().empty()) {
    ctx.host.ReleaseWorkspace();
  }
  ctx.state.row_text = {};
  ctx.state.main_menu.list_text.clear();
  ctx.state.main_menu.action_text.clear();
}

// decomp: BATTLE.PRG func_800CB158 (src/BATTLE/BATTLE.PRG/5BF94.c:3289)
void OpenLootListMenu(Context& ctx, LootListId lists) {
  ctx.state.loot_lists = lists;
  ctx.state.loot_entry = LootEntryId{};
  OpenGameMenu(ctx, kLootMenu, kEventMode);
}

// decomp: BATTLE.PRG func_800CB18C (src/BATTLE/BATTLE.PRG/5BF94.c:3296)
void OpenLootEntryMenu(Context& ctx, LootEntryId entry) {
  ctx.state.loot_entry = entry;
  ctx.state.loot_lists = LootListId{};
  OpenGameMenu(ctx, kLootMenu, kEventMode);
}

// decomp: BATTLE.PRG func_800CB1C0 (src/BATTLE/BATTLE.PRG/5BF94.c:3303)
void OpenChestStorageMenu(Context& ctx, int location) {
  OpenGameMenu(ctx, kDataMenu, kEventMode);
  ctx.state.save_location_id =
      static_cast<std::uint8_t>(location + kChestLocationBase);
  ctx.state.action_restrictions |= kContainerSave;
}

// decomp: BATTLE.PRG setArtAndAbilityToUnlock
// (src/BATTLE/BATTLE.PRG/5BF94.c:3310; was _setArtAndAbilityToUnlock)
void OpenAbilityUnlockMenu(Context& ctx, int art, int ability) {
  ctx.state.unlocked_break_art = static_cast<std::uint8_t>(art);
  ctx.state.unlocked_battle_ability = static_cast<std::uint8_t>(ability);
  OpenGameMenu(ctx, kUnlockMenu, kEventMode);
}

// decomp: BATTLE.PRG func_800CB23C (src/BATTLE/BATTLE.PRG/5BF94.c:3317)
void OpenChallengeMenu(Context& ctx) {
  OpenGameMenu(ctx, kChallengeMenu, kEventMode);
  ctx.state.opened_without_main_menu = 1;
}

// decomp: BATTLE.PRG func_800CB66C (src/BATTLE/BATTLE.PRG/5BF94.c:3437)
ActionSelection& ActionSelectionState(Context& ctx) {
  return ctx.state.action_selection;
}

namespace {
// The action menu's seven visible rows and its page offset below the menu.
constexpr int kVisibleActions = 7;
constexpr int kListRows = 10;
constexpr int kLongActionListOffset = 3;
constexpr int kCountMask = 0xFF;
constexpr int kDiscardActions = 4;
constexpr int kActionsWithoutMemory = 3;
constexpr int kActionSlideX = -kMainMenuX;
constexpr int kCursorRaise = 8;
// The list states after the rows are built: sliding in, then ready.
constexpr std::uint8_t kListBuilt = 16;
constexpr std::uint8_t kListReady = 17;
// The results of a closed list: Rup (back) and Rdown (cancel).
constexpr int kListBack = -3;
constexpr int kListCancelled = -2;

// The cursor of a list: the selected row, its page offset, the item count
// and the visible rows.
struct ListCursor {
  std::int32_t& selected;
  std::int32_t& page;
  int count = 0;
  int visible = 0;
};

void MoveCursorUp(const ListCursor& cursor, std::uint32_t pressed) {
  if (cursor.count <= cursor.visible) {
    cursor.selected =
        cursor.selected == 0 ? cursor.count - 1 : cursor.selected - 1;
    return;
  }
  if (cursor.page == 0) {
    if (cursor.selected != 0) {
      --cursor.selected;
    } else if ((pressed & kPadLUp) != 0) {
      cursor.selected = cursor.visible - 1;
      cursor.page = cursor.count - cursor.visible;
    }
  } else if (cursor.selected == 1) {
    --cursor.page;
  } else {
    --cursor.selected;
  }
}

void MoveCursorDown(const ListCursor& cursor, std::uint32_t pressed) {
  if (cursor.count <= cursor.visible) {
    cursor.selected =
        cursor.selected == cursor.count - 1 ? 0 : cursor.selected + 1;
    return;
  }
  if (cursor.page == cursor.count - cursor.visible) {
    if (cursor.selected != cursor.visible - 1) {
      ++cursor.selected;
    } else if ((pressed & kPadLDown) != 0) {
      cursor.selected = 0;
      cursor.page = 0;
    }
  } else if (cursor.selected == cursor.visible - 2) {
    ++cursor.page;
  } else {
    ++cursor.selected;
  }
}

// A scrolled page: the rows are rebuilt and keep their items' gradients.
struct Relayout {
  int count = 0;
  int visible = 0;
  int row_base = 0;
  int previous_page = 0;
  int page = 0;
};

template <typename CreateRow>
void RelayoutRows(Context& ctx, const Relayout& layout,
                  const CreateRow& create_row) {
  std::vector<std::uint8_t> gradients(static_cast<std::size_t>(layout.count));
  const auto gradient = [&](int item) -> std::uint8_t* {
    if (item < 0 || item >= layout.count) {
      ctx.host.Refuse(
          std::format("gradient of item {} outside the list", item));
      return nullptr;
    }
    return &gradients[static_cast<std::size_t>(item)];
  };
  const int shown = std::min(layout.count, layout.visible);
  for (int i = 0; i < shown; ++i) {
    if (std::uint8_t* state = gradient(i + layout.previous_page)) {
      *state = MenuItem(ctx, i + layout.row_base).gradient_state;
    }
  }
  for (int i = 0;;) {
    MenuRow& row = create_row(i);
    const std::uint8_t* state = gradient(i + layout.page);
    row.gradient_state = state != nullptr ? *state : 0;
    ++i;
    if (i == layout.count) {
      break;
    }
    if (i == layout.visible) {
      if (layout.page + layout.visible < layout.count) {
        row.is_scrollable = kScrollDown;
      }
      break;
    }
  }
}

[[nodiscard]] CursorMemory PlaceActionCursor(CursorMemory cursor, int count) {
  const int scrollable = count - kVisibleActions;
  if (scrollable < 0) {
    cursor.row += cursor.page;
    cursor.page = 0;
    if (cursor.row >= count) {
      cursor.row = 0;
    }
  } else if (scrollable < cursor.page) {
    if (cursor.row + cursor.page >= count) {
      cursor = {};
    } else {
      cursor.row += cursor.page - scrollable;
      cursor.page = scrollable;
    }
  }
  if (cursor.page > 0 && cursor.row == 0) {
    cursor.row = 1;
    --cursor.page;
  }
  if (cursor.page < scrollable && cursor.row == kVisibleActions - 1) {
    cursor.row = kVisibleActions - 2;
    ++cursor.page;
  }
  return cursor;
}

// The texts and row types of a new list, or a refusal when they are short.
void FillList(Context& ctx, ItemList list, int count,
              std::span<const RowText> texts,
              std::span<const std::int32_t> row_types) {
  const auto needed = static_cast<std::size_t>(std::max(count, 0));
  if (texts.size() < needed || row_types.size() < needed) {
    ctx.host.Refuse("menu list shorter than its row count");
    return;
  }
  const std::span<ItemText> items = ctx.host.AllocateItems(list, count);
  const std::size_t filled = std::min(items.size(), needed);
  FillItems(items.first(filled), texts.first(filled), row_types.first(filled));
  const auto rows = texts.first(filled);
  if (std::ranges::any_of(rows, [](const RowText& row) {
        return !row.name_id.empty() || row.help_id.has_value();
      })) {
    auto& menu = ctx.state.main_menu;
    auto& labels = list == ItemList::kRows ? menu.list_text : menu.action_text;
    labels.reserve(filled);
    for (const auto& row : rows) {
      labels.push_back({std::string(row.name_id),
                        std::optional<std::string>(row.help_id), row.slot_count,
                        std::string(row.name_markup), row.detail});
    }
  }
}

MenuRow& PlaceListItem(Context& ctx, const RowPlacement& placement, int index,
                       ItemList list) {
  const auto& menu = ctx.state.main_menu;
  const auto& labels =
      list == ItemList::kRows ? menu.list_text : menu.action_text;
  if (static_cast<std::size_t>(index) < labels.size()) {
    const auto& label = labels[static_cast<std::size_t>(index)];
    const auto& id = label.name;
    if (!id.empty()) {
      if (!label.name_markup.empty()) {
        const auto tokens = Content::ParseNativeText(label.name_markup, id);
        if (!tokens) {
          ctx.host.Refuse(tokens.error());
        } else if (auto* row = SetMenuItemTokens(ctx, placement, id, *tokens)) {
          return *row;
        }
      } else if (const auto* catalog = ctx.host.TextCatalog()) {
        if (auto* row = SetMenuItemLabel(ctx, placement, *catalog, id)) {
          return *row;
        }
      } else {
        ctx.host.Refuse("named menu item without its text catalog");
      }
      ctx.state.discard_row = {};
      return ctx.state.discard_row;
    }
  }
  return SetMenuItem(ctx, placement, ItemName(ctx, list, index));
}

void CloseActions(Context& ctx, int result) {
  MainMenuStatics& menu = ctx.state.main_menu;
  ctx.host.FreeItems(ItemList::kActions);
  menu.action_text.clear();
  RememberCursor(
      ctx, menu.actions_sub_menu_id,
      {.row = menu.selected_item_action, .page = menu.item_action_list_offset});
  menu.selected_item_action = result;
}

void BuildNextActionRow(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  MenuRow& row = CreateActionRow(ctx, menu.action_menu_state, kActionSlideX);
  row.state = RowState::kDismiss;
  row.target0 = 0;
  ++menu.action_menu_state;
  if (menu.action_menu_state == menu.item_action_count) {
    menu.action_menu_state = kListBuilt;
  }
  if (menu.action_menu_state == kVisibleActions) {
    if (menu.action_menu_state + menu.item_action_list_offset <
        menu.item_action_count) {
      row.is_scrollable = kScrollDown;
    }
    menu.action_menu_state = kListBuilt;
  }
}

void NavigateActions(Context& ctx, MenuRow& row) {
  MainMenuStatics& menu = ctx.state.main_menu;
  const Buttons buttons = ctx.host.Input();
  const int highlighted =
      menu.selected_item_action + menu.item_action_list_offset;
  const int previous_page = menu.item_action_list_offset;
  if ((buttons.pressed & kPadRUp) != 0) {
    CloseActions(ctx, kListBack);
    return;
  }
  if ((buttons.pressed & kPadRRight) != 0) {
    if (row.unselectable == 0) {
      row.selected = 1;
      CloseActions(ctx, highlighted);
      return;
    }
    ctx.host.PlaySound(MenuSound::kInvalid);
  }
  row.selected = 0;
  if ((buttons.pressed & kPadRDown) != 0) {
    CloseActions(ctx, kListCancelled);
    return;
  }
  const ListCursor cursor{.selected = menu.selected_item_action,
                          .page = menu.item_action_list_offset,
                          .count = menu.item_action_count,
                          .visible = kVisibleActions};
  if ((buttons.repeat & kPadLUp) != 0) {
    MoveCursorUp(cursor, buttons.pressed);
  }
  if ((buttons.repeat & kPadLDown) != 0) {
    MoveCursorDown(cursor, buttons.pressed);
  }
  if (highlighted != menu.selected_item_action + menu.item_action_list_offset) {
    ctx.host.PlaySound(MenuSound::kChange);
    if (menu.item_action_list_offset != previous_page) {
      RelayoutRows(
          ctx,
          {.count = menu.item_action_count,
           .visible = kVisibleActions,
           .row_base = kActionRowBase,
           .previous_page = previous_page,
           .page = menu.item_action_list_offset},
          [&](int i) -> MenuRow& { return CreateActionRow(ctx, i, 0); });
    }
  }
  MenuRow& current = MenuItem(ctx, menu.selected_item_action + kActionRowBase);
  current.selected = 1;
  menu.action_menu_cursor_step = static_cast<std::uint8_t>(DrawCursor(
      ctx, menu.action_menu_cursor_step, PackXy(0, current.y - kCursorRaise)));
}
}  // namespace

// decomp: MAINMENU.PRG vs_mainMenu_addMenuActions
// (src/MENU/MAINMENU.PRG/58EC.c:61)
void CreateActionRows(Context& ctx, int row_count, int sub_menu_id,
                      std::span<const RowText> texts,
                      std::span<const std::int32_t> row_types) {
  MainMenuStatics& menu = ctx.state.main_menu;
  ctx.state.menu_actions_page_offset =
      static_cast<std::uint8_t>(row_count >> kByteShift);
  const int count = row_count & kCountMask;
  if (ctx.state.menu_actions_page_offset == 0) {
    ctx.state.menu_actions_page_offset = static_cast<std::uint8_t>(
        count < kVisibleActions ? kListRows - count : kLongActionListOffset);
  }
  menu.actions_sub_menu_id = static_cast<std::uint8_t>(sub_menu_id);
  CursorMemory cursor;
  if (sub_menu_id == kDiscardActions) {
    cursor.row = 1;
  } else if (ctx.host.MenuSettings().cursor_memory != 0 &&
             sub_menu_id != kActionsWithoutMemory) {
    cursor = RecalledCursor(ctx, sub_menu_id);
  }
  cursor = PlaceActionCursor(cursor, count);
  menu.selected_item_action = cursor.row;
  menu.item_action_list_offset = cursor.page;
  menu.item_action_count = static_cast<std::uint8_t>(count);
  menu.action_menu_state = 0;
  menu.action_text.clear();
  FillList(ctx, ItemList::kActions, count, texts, row_types);
}

// decomp: MAINMENU.PRG vs_mainMenu_getSelectedAction
// (src/MENU/MAINMENU.PRG/58EC.c:157)
int HighlightedActionRow(Context& ctx) {
  return ctx.state.main_menu.selected_item_action +
         ctx.state.main_menu.item_action_list_offset;
}

// decomp: MAINMENU.PRG vs_mainMenu_actionInputProcessed
// (src/MENU/MAINMENU.PRG/58EC.c:162)
int ActionSelectionResult(Context& ctx) {
  return ctx.host.HasItems(ItemList::kActions)
             ? -1
             : ctx.state.main_menu.selected_item_action;
}

// decomp: MAINMENU.PRG renderActionRow (src/MENU/MAINMENU.PRG/58EC.c:172; was
// _renderActionRow)
MenuRow& CreateActionRow(Context& ctx, int row, int x) {
  const MainMenuStatics& menu = ctx.state.main_menu;
  const int item = menu.item_action_list_offset + row;
  MenuRow& action = PlaceListItem(
      ctx,
      {.row = row + kActionRowBase,
       .x = x,
       .y = ((row + ctx.state.menu_actions_page_offset) * kRowSpacing) +
            kFirstRowY,
       .w = kMainMenuWidth},
      item, ItemList::kActions);
  action.unselectable =
      static_cast<std::uint8_t>(ItemFlags(ctx, ItemList::kActions, item) & 1);
  if (row == 0 && menu.item_action_list_offset != 0) {
    action.is_scrollable = kScrollUp;
  }
  return action;
}

// decomp: MAINMENU.PRG vs_mainMenu_renderItemActionMenu
// (src/MENU/MAINMENU.PRG/58EC.c:189)
void UpdateActionMenu(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  if (menu.action_menu_state < kListRows) {
    BuildNextActionRow(ctx);
    return;
  }
  MenuRow& row = MenuItem(ctx, menu.selected_item_action + kActionRowBase);
  ShowItemDescription(ctx, ItemList::kActions,
                      menu.selected_item_action + menu.item_action_list_offset);
  if (menu.action_menu_state == kListBuilt) {
    if (AreMenuRowsIdle(ctx)) {
      menu.action_menu_state = kListReady;
    }
  } else if (menu.action_menu_state == kListReady) {
    NavigateActions(ctx, row);
  }
}

namespace {
// vs_mainmenu_setMenuRows' row info: the menu id, the rows above the list
// (bits 8..11) and the width added to its rows (bits 12..).
constexpr int kRowYOffsetShift = 12;
// The list row flags.
constexpr std::int32_t kWideRowFlag = 2;
constexpr int kWideRowBackground = 24;
constexpr int kFontColorShift = 2;
constexpr int kInvertShift = 3;
constexpr int kRowValueShift = 9;
constexpr std::int32_t kRowValueMask = 0x7F;
constexpr int kRowMaxShift = 19;
constexpr int kMaxRowCount = 100;
constexpr int kLastOutsetIcon = 102;
constexpr int kFirstLimbName = 103;
constexpr int kListCursorX = 180;
constexpr int kListCursorY = 10;

[[nodiscard]] CursorMemory PlaceListCursor(CursorMemory cursor, int count,
                                           int info) {
  const int visible = kListRows - info;
  if (cursor.row >= visible) {
    cursor.page += cursor.row - visible + 1;
    cursor.row = visible - 1;
  }
  const int max_page = count - kListRows + info;
  if (max_page < 0) {
    cursor.row += cursor.page;
    cursor.page = 0;
    if (cursor.row >= count) {
      cursor.row = 0;
    }
    return cursor;
  }
  if (max_page < cursor.page) {
    if (cursor.row + cursor.page >= count) {
      cursor = {};
    } else {
      cursor.row += cursor.page - max_page;
      cursor.page = max_page;
    }
  }
  bool following = cursor.page < max_page;
  if (cursor.page > 0 && cursor.row == 0) {
    cursor.row = 1;
    --cursor.page;
    following = cursor.page < max_page;
  }
  if (following && cursor.row == kListRows - 1 - info) {
    --cursor.row;
    ++cursor.page;
  }
  return cursor;
}

void CloseRows(Context& ctx, int result) {
  MainMenuStatics& menu = ctx.state.main_menu;
  ctx.host.FreeItems(ItemList::kRows);
  menu.list_text.clear();
  RememberCursor(ctx, menu.sub_menu_id,
                 {.row = menu.selected_row, .page = menu.sub_menu_page});
  menu.selected_row = result;
}

void BuildNextListRow(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  MenuRow& row = CreateListRow(ctx, menu.items_list_row, kScreenWidth);
  row.state = RowState::kSlideX;
  ++menu.items_list_row;
  row.target0 = static_cast<std::int16_t>(kMainMenuX - menu.menu_row_y_offset);
  if (menu.items_list_row == menu.sub_menu_row_count) {
    menu.items_list_row = kListBuilt;
  }
  if (menu.items_list_row == kListRows - menu.sub_menu_row_info) {
    if (menu.items_list_row + menu.sub_menu_page < menu.sub_menu_row_count) {
      row.is_scrollable = kScrollDown;
    }
    menu.items_list_row = kListBuilt;
  }
}

void NavigateRows(Context& ctx, MenuRow& row) {
  MainMenuStatics& menu = ctx.state.main_menu;
  const Buttons buttons = ctx.host.Input();
  const int highlighted = menu.selected_row + menu.sub_menu_page;
  const int previous_page = menu.sub_menu_page;
  if ((buttons.pressed & kPadRUp) != 0) {
    ctx.host.PlaySound(MenuSound::kLeave);
    CloseRows(ctx, kListBack);
    return;
  }
  if ((buttons.pressed & kPadRRight) != 0) {
    if (row.unselectable == 0) {
      row.selected = 1;
      ctx.host.PlaySound(MenuSound::kSelect);
      CloseRows(ctx, highlighted);
      return;
    }
    ctx.host.PlaySound(MenuSound::kInvalid);
  }
  row.selected = 0;
  if ((buttons.pressed & kPadRDown) != 0) {
    ctx.host.PlaySound(MenuSound::kLeave);
    CloseRows(ctx, kListCancelled);
    return;
  }
  const int info = menu.sub_menu_row_info;
  const ListCursor cursor{.selected = menu.selected_row,
                          .page = menu.sub_menu_page,
                          .count = menu.sub_menu_row_count,
                          .visible = kListRows - info};
  if ((buttons.repeat & kPadLUp) != 0) {
    MoveCursorUp(cursor, buttons.pressed);
  }
  if ((buttons.repeat & kPadLDown) != 0) {
    MoveCursorDown(cursor, buttons.pressed);
  }
  if (highlighted != menu.selected_row + menu.sub_menu_page) {
    ctx.host.PlaySound(MenuSound::kChange);
    if (menu.sub_menu_page != previous_page) {
      const int x = kMainMenuX - menu.menu_row_y_offset;
      RelayoutRows(ctx,
                   {.count = menu.sub_menu_row_count,
                    .visible = kListRows - info,
                    .row_base = info * kListRows,
                    .previous_page = previous_page,
                    .page = menu.sub_menu_page},
                   [&](int i) -> MenuRow& { return CreateListRow(ctx, i, x); });
    }
  }
  MenuItem(ctx, menu.selected_row + (info * kListRows)).selected = 1;
  menu.row_selection_cursor_step = static_cast<std::uint8_t>(DrawCursor(
      ctx, menu.row_selection_cursor_step,
      Word(kListCursorX - menu.menu_row_y_offset + InventorySide(ctx.state)) |
          (Word(((menu.selected_row + info) * kRowSpacing) + kListCursorY)
           << kHalfwordShift)));
}
}  // namespace

// decomp: MAINMENU.PRG vs_mainmenu_setMenuRows
// (src/MENU/MAINMENU.PRG/58EC.c:809)
void CreateMenuRows(Context& ctx, int row_count, int row_info,
                    std::span<const RowText> texts,
                    std::span<const std::int32_t> row_types,
                    bool force_cursor_memory) {
  MainMenuStatics& menu = ctx.state.main_menu;
  const int sub_menu_id = row_info & kCountMask;
  menu.menu_row_y_offset =
      static_cast<std::uint8_t>(row_info >> kRowYOffsetShift);
  menu.sub_menu_id = static_cast<std::uint8_t>(sub_menu_id);
  const int info = (row_info >> kByteShift) & kStateIndexMask;
  CursorMemory cursor;
  if (force_cursor_memory || ctx.host.MenuSettings().cursor_memory != 0) {
    cursor = RecalledCursor(ctx, sub_menu_id);
  }
  cursor = PlaceListCursor(cursor, row_count, info);
  menu.selected_row = cursor.row;
  menu.sub_menu_page = cursor.page;
  menu.sub_menu_row_count = row_count;
  menu.sub_menu_row_info = static_cast<std::uint8_t>(info);
  menu.items_list_row = 0;
  menu.list_text.clear();
  FillList(ctx, ItemList::kRows, row_count, texts, row_types);
}

// decomp: MAINMENU.PRG vs_mainMenu_storeCursor
// (src/MENU/MAINMENU.PRG/58EC.c:903)
int CloseRowsAndRememberCursor(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  ctx.host.FreeItems(ItemList::kRows);
  menu.list_text.clear();
  RememberCursor(ctx, menu.sub_menu_id,
                 {.row = menu.selected_row, .page = menu.sub_menu_page});
  return (menu.selected_row + menu.sub_menu_page) |
         ((menu.selected_row + (menu.sub_menu_row_info * kListRows))
          << kByteShift);
}

// decomp: MAINMENU.PRG vs_mainMenu_getConfirmedRow
// (src/MENU/MAINMENU.PRG/58EC.c:914)
int HighlightedRow(Context& ctx) {
  return ctx.state.main_menu.selected_row + ctx.state.main_menu.sub_menu_page;
}

// decomp: MAINMENU.PRG vs_mainmenu_getSelectedRow
// (src/MENU/MAINMENU.PRG/58EC.c:916)
int GetSelectedRow(Context& ctx) {
  return ctx.host.HasItems(ItemList::kRows) ? -1
                                            : ctx.state.main_menu.selected_row;
}

// decomp: MAINMENU.PRG initItemRow (src/MENU/MAINMENU.PRG/58EC.c:921; was
// _initItemRow)
MenuRow& CreateListRow(Context& ctx, int row, int x) {
  const MainMenuStatics& menu = ctx.state.main_menu;
  const int info = menu.sub_menu_row_info;
  const int item = menu.sub_menu_page + row;
  MenuRow& entry =
      PlaceListItem(ctx,
                    {.row = row + (info * kListRows),
                     .x = x,
                     .y = ((row + info) * kRowSpacing) + kFirstRowY,
                     .w = menu.menu_row_y_offset + kMainMenuWidth},
                    item, ItemList::kRows);
  const std::int32_t flags = ItemFlags(ctx, ItemList::kRows, item);
  entry.unselectable = static_cast<std::uint8_t>(flags & 1);
  if ((flags & kWideRowFlag) != 0) {
    entry.background_width =
        static_cast<std::uint8_t>(entry.background_width + kWideRowBackground);
  }
  const int invert = (flags >> kInvertShift) & 1;
  entry.invert_gradient = static_cast<std::uint8_t>(invert);
  entry.font_color =
      static_cast<std::uint8_t>(invert | ((flags >> kFontColorShift) & 1));
  entry.row_icon = static_cast<std::uint8_t>(flags >> kRowIconShift);
  if (row == 0 && menu.sub_menu_page != 0) {
    entry.is_scrollable = kScrollUp;
  }
  const int value = (flags >> kRowValueShift) & kRowValueMask;
  if (value <= kMaxRowCount) {
    entry.count = static_cast<std::uint16_t>(value);
  } else if (value <= kLastOutsetIcon) {
    entry.outset_icon = static_cast<std::uint8_t>(value - kMaxRowCount);
  } else {
    entry.sub_text = ctx.host.LimbName(value - kFirstLimbName);
  }
  entry.material = static_cast<std::uint8_t>(
      (static_cast<std::uint32_t>(flags) >> kMaterialShift) & kMaterialMask);
  entry.max =
      static_cast<std::uint16_t>((flags >> kRowMaxShift) & kRowValueMask);
  return entry;
}

// decomp: MAINMENU.PRG vs_mainMenu_renderItemsList
// (src/MENU/MAINMENU.PRG/58EC.c:958)
void UpdateRowSelection(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  if (menu.sub_menu_row_count == 0) {
    menu.list_text.clear();
    if (ctx.host.HasItems(ItemList::kRows)) {
      ctx.host.FreeItems(ItemList::kRows);
    }
    menu.selected_row = kListCancelled;
    return;
  }
  if (menu.items_list_row < kListRows) {
    BuildNextListRow(ctx);
    return;
  }
  MenuRow& row =
      MenuItem(ctx, menu.selected_row + (menu.sub_menu_row_info * kListRows));
  ShowItemDescription(ctx, ItemList::kRows,
                      menu.selected_row + menu.sub_menu_page);
  if (menu.items_list_row == kListBuilt) {
    if (AreMenuRowsIdle(ctx)) {
      menu.items_list_row = kListReady;
    }
  } else if (menu.items_list_row == kListReady) {
    NavigateRows(ctx, row);
  }
}
namespace {
// vs_mainMenu_printInformation: a row type's caution bit and the text box
// state that shows the box.
constexpr std::int32_t kCautionRow = 1;
constexpr int kInformationRowState = 16;

// _renderMenuCommand: the label slides 2 pixels a frame to 12.
constexpr int kLabelStep = 2;
constexpr int kLabelHeight = 12;
constexpr int kLabelRight = 312;
constexpr int kLabelRaise = 4;
constexpr std::uint32_t kLabelWidthMask = 0xFF;
constexpr int kLabelBrightness = 0x180;
// The labels' sizes (their widths also place them) and texture positions.
constexpr std::array<std::uint32_t, 8> kLabelSizes{
    PackXy(0, 0),   PackXy(62, 10), PackXy(36, 10), PackXy(30, 10),
    PackXy(56, 10), PackXy(30, 10), PackXy(32, 10), PackXy(0, 0),
};
constexpr std::array<std::uint16_t, 7> kLabelUvs{
    PackUv(0, 0),    PackUv(0, 64),   PackUv(64, 64), PackUv(100, 64),
    PackUv(132, 64), PackUv(188, 64), PackUv(0, 74),
};

// The action cost panel: the two headers over a gradient bar.
constexpr std::uint8_t kCostPanelShown = 5;
constexpr int kCostPanelY = 160;
constexpr int kCostPanelBottom = 171;
constexpr int kCostPanelWidth = 80;
constexpr int kCostTileY = 162;
constexpr int kCostTileWidth = 82;
constexpr int kCostTileHeight = 11;
constexpr std::uint32_t kCostPanelDark = 0x200808;
constexpr std::uint32_t kCostPanelLight = 0x663040;
constexpr std::uint32_t kGray = 0x808080;
constexpr std::uint32_t kDisabledShiftMask = 31;

// "#" right-aligns each compact glyph on the numeric pen.
constexpr char kDigitPrefix = '#';
constexpr int kDigitAdvance = 8;
constexpr std::uint32_t kGreaterColor = 0x804020;
constexpr std::uint32_t kLesserColor = 0x204080;

// The button icons, the cursor and the row icons.
constexpr std::uint32_t kButtonColumnMask = 3;
constexpr std::uint32_t kButtonRowMask = 4;
constexpr int kButtonRowStride = 4;
constexpr int kButtonV = 128;
constexpr int kCursorColorShift = 8;
constexpr std::uint32_t kFeatherSteps = 16;
constexpr int kFeatherBrightnessStep = 8;
constexpr int kSemiTransparent = 0x100;
constexpr int kFeatherFlipRows = 15;
constexpr int kMaterialSize = 7;
constexpr int kMaterialsPerColumn = 3;
constexpr int kMaterialCell = 8;
constexpr int kMaterialU = 216;
constexpr int kMaterialV = 200;
constexpr int kGoldMaterial = 2;
constexpr int kOutsetIconU = 96;
constexpr int kOutsetIconV = 128;
constexpr int kRowIconFadeShift = 16;
constexpr int kRowIconBrightShift = 8;
constexpr std::uint32_t kRowIconMask = 0xFF;
constexpr int kRowIconBrightness = 64;
constexpr std::size_t kFirstWideIcon = 23;
constexpr std::uint32_t kWideIconShift = 12;
constexpr int kFadeUp = 2;
// vs_mainMenu_renderMenuRowIcon's icon texture positions.
constexpr std::array<std::uint16_t, 33> kRowIconUvs{
    PackUv(80, 96),   PackUv(144, 96),  PackUv(160, 96),  PackUv(112, 96),
    PackUv(128, 96),  PackUv(176, 96),  PackUv(208, 96),  PackUv(96, 96),
    PackUv(48, 112),  PackUv(128, 112), PackUv(0, 112),   PackUv(16, 112),
    PackUv(32, 112),  PackUv(224, 96),  PackUv(64, 112),  PackUv(80, 112),
    PackUv(96, 112),  PackUv(112, 112), PackUv(128, 112), PackUv(144, 112),
    PackUv(160, 112), PackUv(32, 96),   PackUv(176, 112), PackUv(120, 128),
    PackUv(136, 128), PackUv(152, 128), PackUv(168, 128), PackUv(184, 128),
    PackUv(200, 128), PackUv(216, 128), PackUv(232, 128), PackUv(96, 128),
    PackUv(80, 128),
};

// The button prompt background's lines.
constexpr std::uint32_t kPromptLineColor = 0x203840;
constexpr std::uint32_t kPromptLineFade = 0x081010;

// vs_mainMenu_renderTabNavigation.
constexpr std::uint8_t kTabArrowSteps = 12;
constexpr int kAnimationShift = 2;
constexpr std::uint32_t kDimColor = 0x404040;
constexpr std::array<std::string_view, 4> kTabControls{"1", "L", "1", "R"};
constexpr std::array<std::uint32_t, 4> kTabControlPositions{
    PackXy(216, 8),
    PackXy(210, 8),
    PackXy(288, 8),
    PackXy(282, 8),
};
// The arrows beside the menu tabs, and beside the tab controls (mode 1).
constexpr std::uint32_t kTabArrowLeft = PackXy(16, 16);
constexpr std::uint32_t kTabArrowRight = PackXy(162, 17);
constexpr std::uint32_t kControlArrowLeft = PackXy(200, 5);
constexpr std::uint32_t kControlArrowRight = PackXy(292, 6);

// vs_mainMenu_renderRowLabel: a glyph drawn as twelve fading lines.
constexpr std::uint32_t kGlyphCell = 12;
constexpr int kGlyphLines = 12;
constexpr int kFeatherInBrightness = 264;
constexpr int kFeatherOutBrightness = 352;
constexpr std::uint32_t kLineStep = 1U << kByteShift;
constexpr int kReversedShift = 31;

// _renderScrollableRow.
constexpr std::uint8_t kScrollArrowSteps = 12;
constexpr int kScrollArrowRise = 5;
constexpr int kScrollArrowX = 126;
constexpr int kScrollArrowIndent = 14;
constexpr int kScrollFadeBase = 32;
constexpr int kScrollFadeTop = 120;
constexpr std::int16_t kShadowGap = 2;
constexpr std::int16_t kShineHalf = 128;
constexpr std::uint16_t kReflectionWidth = 256;

[[nodiscard]] std::uint32_t LowHalf(std::uint32_t word) {
  return word & kHalfwordMask;
}

// Whether any of the rows [first, last) is still moving.
[[nodiscard]] bool AnyRowMoving(Context& ctx, int first, int last) {
  for (int i = first; i < last; ++i) {
    if (MenuItem(ctx, i).state > RowState::kIdle) {
      return true;
    }
  }
  return false;
}

void DrawScrollArrow(Context& ctx, const MenuRow& row, int scroll, int bob) {
  std::uint32_t position = 0;
  if (row.x == 0) {
    if (AnyRowMoving(ctx, kActionRowBase, static_cast<int>(kRowCount))) {
      return;
    }
    position = PackXy(kScrollArrowX, row.y + bob);
  } else {
    if (AnyRowMoving(ctx, 0, kActionRowBase)) {
      return;
    }
    position = PackXy(row.x - kScrollArrowIndent, row.y + bob);
  }
  EmitSprite(ctx, kOverlayFront,
             {.brightness = kFullBrightness,
              .position = position,
              .size = PackXy(kIconSize, kIconSize),
              .texture = {.palette = InterfacePalette::kStatusAlternate,
                          .uv = static_cast<std::uint16_t>(
                              PackUv(scroll * kIconSize, kCursorUvV))}});
}

void DrawScrollableGlyphs(Context& ctx, const MenuRow& row, int scroll) {
  int pen = row.x + (row.row_icon != 0 ? kIconRowTextIndent : kRowTextIndent);
  const std::uint32_t reversed = Word(scroll) << kReversedShift;
  if (DrawRowLabel(ctx, row, pen, reversed)) return;
  const auto text = MenuRowText(ctx.state, row);
  std::size_t i = 0;
  while (true) {
    if (i >= text.size()) {
      ctx.host.Refuse("menu row text without an end");
      return;
    }
    const std::uint8_t c = text[i++];
    if (c == kRowTextEnd) {
      return;
    }
    if (c == kTextSpacing) {
      if (i >= text.size()) {
        ctx.host.Refuse("menu row text without an end");
        return;
      }
      pen += text[i++];
    } else {
      pen = DrawFeatheredRowCharacter(ctx, c | reversed, pen, row, kRowLayer);
    }
  }
}

}  // namespace

std::vector<Render::DrawPolygon> ScrollPanel(
    MenuRow& row, const std::function<GradientSample>& sample) {
  if (row.w == 0) return {};
  const bool entering = row.is_scrollable == 1;
  const auto gradient = row.gradient_state;
  std::vector<Render::DrawPolygon> draws;
  draws.reserve(kRowHeight + 1);
  for (int i = 0; i < kRowHeight; ++i) {
    const int level = entering ? kScrollFadeBase + i * kFeatherBrightnessStep
                               : kScrollFadeTop - i * kFeatherBrightnessStep;
    const auto left =
        sample(Word(kGradientStops - gradient), row.background_width, level);
    const auto right = sample(gradient, row.background_width, level);
    draws.push_back({.material = {.gouraud = true,
                                  .semi_transparent = true,
                                  .solid_blend = Render::BlendMode::kAdd,
                                  .dither = true},
                     .corner_count = Render::kFieldLineEndpoints,
                     .corners = {Corner(row.x, row.y + i, left),
                                 Corner(row.x + row.w - 1, row.y + i, right)}});
  }
  if (entering) {
    draws.push_back(Render::SolidRectangle(
        {static_cast<std::int16_t>(row.x + kShadowGap),
         static_cast<std::int16_t>(row.y + kRowHeight), row.w, kShadowGap},
        0));
  }
  // The last submission draws first. All twelve lines dim the same snapshot.
  draws.back().underlay = Render::UnderlayShade{
      .brightness = static_cast<std::uint8_t>(entering ? kScrollFadeTop
                                                       : kScrollFadeBase),
      .row_step = static_cast<std::int8_t>(entering ? -kFeatherBrightnessStep
                                                    : kFeatherBrightnessStep),
      .rows = Render::ScreenRect{row.x, row.y, row.w, kRowHeight},
      .wrap_x = row.x < kShineHalf ? kReflectionWidth : std::uint16_t{0}};
  if (gradient != 0) --row.gradient_state;
  return draws;
}

// decomp: MAINMENU.PRG vs_mainMenu_printInformation
// (src/MENU/MAINMENU.PRG/58EC.c:374)
void UpdateInformationVisibility(Context& ctx, int source_row,
                                 int action_menu_state) {
  if (action_menu_state < kInformationRowState) {
    return;
  }
  const auto row_types = ctx.host.RowTypes();
  if (source_row < 0 ||
      static_cast<std::size_t>(source_row) >= row_types.size()) {
    ctx.host.Refuse(std::format("row type {} outside the table", source_row));
    return;
  }
  const Settings settings = ctx.host.MenuSettings();
  if ((row_types[static_cast<std::size_t>(source_row)] & kCautionRow) != 0) {
    if (settings.information == 0 &&
        (ctx.host.Input().held & (kPadLUp | kPadLDown)) != 0) {
      return;
    }
    ctx.host.InitInformationBox(InformationHeader::kCaution);
    ctx.host.SetInformationBoxState(kInformationBoxShown);
  } else if (settings.information != 0) {
    ctx.host.InitInformationBox(InformationHeader::kInformation);
    ctx.host.SetInformationBoxState(kInformationBoxShown);
  } else {
    ctx.host.SetInformationBoxState(kInformationBoxHidden);
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_setMenuCommand
// (src/MENU/MAINMENU.PRG/58EC.c:412)
void SetCommandLabel(Context& ctx, MenuCommand action) {
  ctx.state.main_menu.menu_action_next = std::to_underlying(action);
}

// decomp: MAINMENU.PRG renderMenuCommand (src/MENU/MAINMENU.PRG/58EC.c:420; was
// _renderMenuCommand)
void DrawCommandLabel(Context& ctx) {
  MainMenuStatics& menu = ctx.state.main_menu;
  if (menu.panel.page == CommandPage::kHudLayout) return;
  const int action = menu.menu_action_current;
  int y = menu.command_label_y;
  if (action != menu.menu_action_next) {
    if (y == 0) {
      menu.menu_action_current = menu.menu_action_next;
      return;
    }
    y -= kLabelStep;
  } else if (y < kLabelHeight) {
    y += kLabelStep;
  }
  menu.command_label_y = y;
  if (action == 0) {
    return;
  }
  if (static_cast<std::size_t>(action) >= kLabelUvs.size()) {
    ctx.host.Refuse(std::format("command label {} outside the table", action));
    return;
  }
  const std::uint32_t size = kLabelSizes[static_cast<std::size_t>(action)];
  EmitSprite(ctx, kOverlayFront,
             {.brightness = kLabelBrightness,
              .position = Word(kLabelRight + CommandOffset(ctx) +
                               InventorySide(ctx.state) -
                               static_cast<int>(size & kLabelWidthMask)) |
                          (Word(y - kLabelRaise) << kHalfwordShift),
              .size = size,
              .texture = {.palette = InterfacePalette::kStatWord,
                          .uv = kLabelUvs[static_cast<std::size_t>(action)],
                          .blend = Render::BlendMode::kAdd}});
}

// decomp: MAINMENU.PRG vs_mainMenu_dismissInformationBox
// (src/MENU/MAINMENU.PRG/58EC.c:471)
void DismissInformationBox(Context& ctx) { ctx.host.DismissInformationBox(); }

// decomp: MAINMENU.PRG vs_mainMenu_initInformationBox
// (src/MENU/MAINMENU.PRG/58EC.c:473)
void InitializeInformationBox(Context& ctx) {
  if (ctx.host.MenuSettings().information != 0) {
    ctx.host.InitInformationBox(InformationHeader::kInformation);
  } else {
    DismissInformationBox(ctx);
  }
}

// decomp: MAINMENU.PRG vs_mainmenu_setInformationMessage
// (src/MENU/MAINMENU.PRG/58EC.c:482)
void SetInformationMessage(Context& ctx,
                           std::span<const std::uint8_t> message) {
  auto& buffer = ctx.state.information_message;
  buffer[0] = kTextChunkSize;
  buffer[1] = 0;
  std::copy_n(message.begin(),
              std::min(message.size(), kInformationMessageCopyBytes),
              buffer.begin() + kChunkHeaderBytes);
  buffer[kMessageEnd] = kTextTerminator;
  buffer[kMessageEnd + 1] = kTextTerminator;
  buffer[kMessageEnd + 2] = 0;
  ctx.host.ShowInformationMessage(buffer);
}

// decomp: MAINMENU.PRG vs_mainmenu_setActionCost
// (src/MENU/MAINMENU.PRG/58EC.c:663)
void SetActionCostText(Context& ctx, int index,
                       std::span<const std::uint8_t> text, int x_offset,
                       int disabled) {
  ctx.state.main_menu.display_action_cost = 1;
  if (index < 0 || static_cast<std::size_t>(index) >= kTextHeaderCount) {
    ctx.host.Refuse(
        std::format("action cost header {} outside the table", index));
    return;
  }
  TextHeader& header = ctx.state.text_headers[static_cast<std::size_t>(index)];
  std::copy_n(text.begin(), std::min(text.size(), kTextHeaderBytes),
              header.text.begin());
  header.disabled = static_cast<std::uint8_t>(disabled);
  header.x = static_cast<std::uint8_t>(x_offset);
}

// decomp: MAINMENU.PRG renderAbilityCost (src/MENU/MAINMENU.PRG/58EC.c:676; was
// _renderAbilityCost)
void DrawActionCostPanel(Context& ctx) {
  std::uint8_t& step = ctx.state.main_menu.action_cost_panel_step;
  if (ctx.state.main_menu.display_action_cost != 0) {
    if (step != 0) {
      --step;
    }
  } else if (step < kCostPanelShown) {
    step = kCostPanelShown;
  } else if (step < kActionCostPanelHidden) {
    ++step;
  }
  if (step >= kActionCostPanelHidden) {
    return;
  }
  const int x1 = -AnimationStep(ctx, step);
  for (const TextHeader& header : ctx.state.text_headers) {
    const auto* begin = reinterpret_cast<const char*>(header.text.data());
    const std::string_view text(
        begin,
        std::ranges::find(header.text, std::uint8_t{0}) - header.text.begin());
    ctx.host.DrawCompactText(
        kOverlayFront, text,
        LowHalf(Word(x1 + header.x)) | (Word(kCostPanelY) << kHalfwordShift),
        kGray >> (header.disabled & kDisabledShiftMask));
  }
  ctx.host.DrawGeometry(
      kActionCostLayer,
      std::array{
          Panel({x1, kCostPanelY, kCostPanelWidth,
                 kCostPanelBottom - kCostPanelY},
                kCostPanelDark, kCostPanelLight),
          Render::SolidRectangle({static_cast<std::int16_t>(x1), kCostTileY,
                                  kCostTileWidth, kCostTileHeight},
                                 0)});
}

Render::ScreenRect ButtonIconRegion(ButtonIcon button) {
  const std::uint32_t id = std::to_underlying(button);
  return {static_cast<std::int16_t>((id & kButtonColumnMask) * kIconSize),
          static_cast<std::int16_t>((id & kButtonRowMask) * kButtonRowStride +
                                    kButtonV),
          kIconSize, kIconSize};
}

// decomp: MAINMENU.PRG vs_mainmenu_renderButton
// (src/MENU/MAINMENU.PRG/58EC.c:494)
void DrawButtonIcon(Context& ctx, ButtonIcon button, int x, int y,
                    Layer layer) {
  const auto region = ButtonIconRegion(button);
  EmitSprite(ctx, layer,
             {.brightness = kFullBrightness,
              .position = PackXy(x, y),
              .size = PackXy(region.width, region.height),
              .texture = {.palette = InterfacePalette::kBadge,
                          .uv = static_cast<std::uint16_t>(
                              PackUv(region.x, region.y))}});
}

// decomp: MAINMENU.PRG vs_mainMenu_renderCursor
// (src/MENU/MAINMENU.PRG/58EC.c:506)
int DrawCursor(Context& ctx, std::uint32_t step, std::uint32_t position) {
  std::uint8_t& color = ctx.state.main_menu.cursor_color;
  // The MIPS shift takes the low five bits of its count.
  const auto cursor_step = static_cast<int>(
      step >>
      ((static_cast<unsigned>(color) * kCursorColorShift) & kShiftCountMask));
  EmitSprite(
      ctx, kOverlayFront,
      {.brightness = CursorBrightness(ctx, cursor_step),
       .position = position,
       .size = PackXy(kIconSize, kIconSize),
       .texture = {.palette = color == 0 ? InterfacePalette::kStatus
                                         : InterfacePalette::kAlternateCursor,
                   .uv = PackUv(kCursorUvU, kCursorUvV)}});
  color = 0;
  return (cursor_step + 1) & static_cast<int>(kStepMask);
}

// decomp: MAINMENU.PRG vs_mainMenu_renderIntColor
// (src/MENU/MAINMENU.PRG/58EC.c:527)
std::uint32_t DrawColoredInteger(Context& ctx, const NumberText& number,
                                 Layer layer) {
  std::uint32_t position = number.position;
  auto digits = static_cast<std::uint32_t>(
      number.value < 0 ? -std::int64_t{number.value} : number.value);
  do {
    const std::array<char, 2> glyph{
        kDigitPrefix, static_cast<char>('0' + (digits % kDecimalRadix))};
    ctx.host.DrawCompactText(layer,
                             std::string_view(glyph.data(), glyph.size()),
                             position, number.color);
    digits /= kDecimalRadix;
    position -= kDigitAdvance;
  } while (digits != 0);
  if (number.value < 0) {
    ctx.host.DrawCompactText(layer, "#-", position + 1, number.color);
  }
  return position;
}

// decomp: MAINMENU.PRG vs_mainMenu_renderIntWithThreshold
// (src/MENU/MAINMENU.PRG/58EC.c:554)
std::uint32_t DrawComparedInteger(Context& ctx, std::int32_t value,
                                  std::uint32_t position,
                                  std::int32_t threshold, Layer layer) {
  std::uint32_t color = kGray;
  if (threshold < value) {
    color = kGreaterColor;
  }
  if (value < threshold) {
    color = kLesserColor;
  }
  return DrawColoredInteger(
      ctx, {.value = value, .position = position, .color = color}, layer);
}

// decomp: MAINMENU.PRG vs_mainMenu_renderIntColorDefault
// (src/MENU/MAINMENU.PRG/58EC.c:571)
void DrawNeutralInteger(Context& ctx, std::int32_t value,
                        std::uint32_t position, Layer layer) {
  DrawColoredInteger(
      ctx, {.value = value, .position = position, .color = kGray}, layer);
}

// decomp: MAINMENU.PRG renderFeatheredIcon (src/MENU/MAINMENU.PRG/58EC.c:582;
// was _renderFeatheredIcon)
void DrawFeatheredRowIcon(Context& ctx, int direction, std::uint32_t position,
                          std::uint16_t uv, Layer layer) {
  if (direction < 0) {
    position += Word(kFeatherFlipRows) << kHalfwordShift;
    uv =
        static_cast<std::uint16_t>(uv + (Word(kFeatherFlipRows) << kByteShift));
  }
  for (std::uint32_t i = 1; i <= kFeatherSteps; ++i) {
    EmitSprite(ctx, layer,
               {.brightness = static_cast<int>(i * kFeatherBrightnessStep) |
                              kSemiTransparent,
                .position = position,
                .size = PackXy(kIconSize, 1),
                .texture = {.palette = InterfacePalette::kRowIcon, .uv = uv}});
    position += Word(direction) << kHalfwordShift;
    uv = static_cast<std::uint16_t>(uv + (Word(direction) << kByteShift));
  }
}

// decomp: MAINMENU.PRG renderItemMaterial (src/MENU/MAINMENU.PRG/58EC.c:605;
// was _renderItemMaterial)
void DrawMaterialIndicator(Context& ctx, int material, std::uint32_t position) {
  const std::uint32_t uv =
      Word(((material / kMaterialsPerColumn) * kMaterialCell) + kMaterialU) |
      (Word(((material % kMaterialsPerColumn) * kMaterialCell) + kMaterialV)
       << kByteShift);
  const auto palette = material == kGoldMaterial
                           ? InterfacePalette::kAlternateCursor
                           : InterfacePalette::kStatusAlternate;
  EmitSprite(
      ctx, kOverlayFront,
      {.position = position,
       .size = PackXy(kMaterialSize, kMaterialSize),
       .texture = {.palette = palette, .uv = static_cast<std::uint16_t>(uv)}});
}

// decomp: MAINMENU.PRG renderOutsetIcon (src/MENU/MAINMENU.PRG/58EC.c:620; was
// _renderOutsetIcon)
void DrawEquipmentStateIcon(Context& ctx, int icon, std::uint32_t position) {
  EmitSprite(
      ctx, kOverlayFront,
      {.position = position,
       .size = PackXy(kIconSize, kIconSize),
       .texture = {.palette = InterfacePalette::kPointer,
                   .uv = static_cast<std::uint16_t>(PackUv(
                       kOutsetIconU - (icon * kIconSize), kOutsetIconV))}});
}

// decomp: MAINMENU.PRG vs_mainMenu_renderMenuRowIcon
// (src/MENU/MAINMENU.PRG/58EC.c:626)
void DrawRowIcon(Context& ctx, int icon, int x, int y) {
  int fade = icon >> kRowIconFadeShift;
  const int bright = (icon >> kRowIconBrightShift) & 1;
  const std::size_t index = static_cast<std::uint32_t>(icon - 1) & kRowIconMask;
  if (index >= kRowIconUvs.size()) {
    ctx.host.Refuse(std::format("row icon {} outside the table", index + 1));
    return;
  }
  const auto uv = kRowIconUvs[index];
  if (fade != 0) {
    if (fade == kFadeUp) {
      fade = -1;
    }
    DrawFeatheredRowIcon(ctx, fade, PackXy(x, y), uv, kRowIconLayer);
    return;
  }
  const bool wide = index >= kFirstWideIcon;
  EmitSprite(ctx, kRowIconLayer,
             {.brightness = kRowIconBrightness << bright,
              .position = PackXy(x, y) - (wide ? kWideIconShift : 0),
              .size = PackXy(kIconSize, kIconSize),
              .texture = {.palette = wide ? InterfacePalette::kPointer
                                          : InterfacePalette::kRowIcon,
                          .uv = uv}});
}

void DrawCategoryIcon(Context& ctx, CategoryIcon icon, int scene_depth) {
  const auto layer =
      icon.overlay ? Layer{} : Layer{LayerBase::kScene, scene_depth};
  EmitSprite(ctx, layer,
             {.position = PackXy(icon.x - InventorySide(ctx.state), icon.y),
              .size = PackXy(kIconSize, kIconSize),
              .texture = {
                  .palette = icon.selected_palette ? InterfacePalette::kPointer
                                                   : InterfacePalette::kRowIcon,
                  .uv = kRowIconUvs.at(kFirstWideIcon + icon.category)}});
}

// decomp: MAINMENU.PRG vs_mainmenu_renderButtonBackground
// (src/MENU/MAINMENU.PRG/58EC.c:729)
void DrawButtonPromptBackground(Context& ctx, const Box& box) {
  for (int i = 0; i < box.h; ++i) {
    const Render::DrawPolygon line{
        .material = {.gouraud = true,
                     .solid_blend = Render::BlendMode::kAverage,
                     .dither = true},
        .corner_count = Render::kFieldLineEndpoints,
        .corners = {Corner(box.x, box.y + i, kPromptLineColor),
                    Corner(box.x + box.w - i, box.y + i, kPromptLineFade)}};
    ctx.host.DrawGeometry(kButtonPromptLayer, std::span(&line, 1));
  }
}

// decomp: MAINMENU.PRG vs_mainMenu_renderTabNavigation
// (src/MENU/MAINMENU.PRG/58EC.c:1270)
void DrawTabNavigation(Context& ctx, int mode) {
  std::uint8_t& step = ctx.state.main_menu.tab_arrow_step;
  auto palette = InterfacePalette::kStatusAlternate;
  std::uint32_t color = kDimColor;
  if (ctx.host.TabArrowsFrozen() || step != kTabArrowAnimationStart) {
    palette = InterfacePalette::kStatus;
    ++step;
    color = kGray;
    if (step >= kTabArrowSteps) {
      step = 0;
    }
  }
  const std::uint32_t bob = Word(step) >> kAnimationShift;
  const auto tab = [&](std::uint32_t position) {
    const int inset = SettingsList(ctx.state.main_menu.panel.page)
                          ? CommandOffset(ctx)
                          : InventorySide(ctx.state);
    return PackXy(static_cast<std::int16_t>(position) - inset,
                  static_cast<int>(position >> kHalfwordShift));
  };
  std::uint32_t left = tab(kTabArrowLeft);
  std::uint32_t right = tab(kTabArrowRight);
  if (mode != 0) {
    if (Input::DevicePromptsEnabled()) {
      ctx.host.DrawCompactText(kOverlayFront,
                               Input::CompactPrompt(Input::Action::kL1),
                               kTabControlPositions[1], color);
      ctx.host.DrawCompactText(kOverlayFront,
                               Input::CompactPrompt(Input::Action::kR1),
                               kTabControlPositions.back(), color);
    } else {
      for (std::size_t i = 0; i < kTabControls.size(); ++i) {
        ctx.host.DrawCompactText(kOverlayFront, kTabControls[i],
                                 kTabControlPositions[i], color);
      }
    }
    left = kControlArrowLeft;
    right = kControlArrowRight;
  }
  const std::uint32_t size = PackXy(kIconSize, kIconSize);
  EmitSprite(ctx, kOverlayFront,
             {.position = left - bob,
              .size = size,
              .texture = {.palette = palette, .uv = PackUv(0, kCursorUvV)}});
  EmitSprite(
      ctx, kOverlayFront,
      {.position = right + bob,
       .size = size,
       .texture = {.palette = palette, .uv = PackUv(kIconSize, kCursorUvV)}});
}

// decomp: MAINMENU.PRG vs_mainMenu_renderRowLabel
// (src/MENU/MAINMENU.PRG/58EC.c:1226)
int DrawFeatheredRowCharacter(Context& ctx, std::uint32_t character, int x,
                              const MenuRow& row, Layer layer) {
  const bool reversed = (character >> kReversedShift) != 0;
  character &= kHalfwordMask;
  if (character == Render::kTextSpaceGlyph) {
    return x + Render::kVariableFontSpaceAdvance;
  }
  const auto widths = ctx.tables.glyph_widths;
  if (character >= widths.size()) {
    ctx.host.Refuse(std::format("glyph {} outside the width table", character));
    return x;
  }
  const int palette = row.font_color != 0
                          ? row.font_color
                          : row.unselectable * kUnselectablePalette;
  auto sample = Render::VariableGlyphSample(
      {.palette_offset =
           static_cast<std::uint8_t>(kRowFontPaletteBase + palette)},
      character);
  if (!sample) {
    ctx.host.Refuse("feathered glyph outside the font or palette");
    return x;
  }
  for (int i = 0; i < kGlyphLines; ++i) {
    EmitSprite(
        ctx, layer,
        {.brightness =
             reversed ? kFeatherOutBrightness - (i * kFeatherBrightnessStep)
                      : (i * kFeatherBrightnessStep) + kFeatherInBrightness,
         .position = PackXy(x, row.y + i),
         .size = PackXy(static_cast<int>(kGlyphCell), 1),
         .texture = *sample});
    sample->uv = static_cast<std::uint16_t>(sample->uv + kLineStep);
  }
  return x + widths[character];
}

// decomp: MAINMENU.PRG renderScrollableRow (src/MENU/MAINMENU.PRG/58EC.c:1320;
// was _renderScrollableRow)
void DrawScrollableRow(Context& ctx, MenuRow& row) {
  MainMenuStatics& menu = ctx.state.main_menu;
  const int scroll = row.is_scrollable - 1;
  const int frame = ctx.host.FrameBufferIndex();
  if (frame != menu.scrollable_row_frame) {
    ++menu.scrollable_row_step;
    menu.scrollable_row_frame = static_cast<std::uint8_t>(frame);
    if (menu.scrollable_row_step >= kScrollArrowSteps) {
      menu.scrollable_row_step = 0;
    }
  }
  const int phase = menu.scrollable_row_step >> kAnimationShift;
  DrawScrollArrow(ctx, row, scroll,
                  scroll == 0 ? phase - kScrollArrowRise : 1 - phase);
  DrawScrollableGlyphs(ctx, row, scroll);
  if (row.w != 0) {
    ctx.host.DrawGeometry(
        kRowLayer,
        ScrollPanel(row, [&ctx](auto gradient, auto color, int level) {
          return GradientStopColor(ctx, gradient, color, level);
        }));
  }
}
namespace {
// _renderMenuItems.
constexpr int kWideSlideTarget = 155;
// The width byte keeps 320 - x modulo 256.
constexpr int kWidthWrap = 64;
constexpr std::uint8_t kMaxSlideWidth = 165;
constexpr int kCounterIndent = 116;
constexpr int kCounterScale = 19;
constexpr int kCounterScaleShift = 4;
constexpr int kCounterBase = 96;
constexpr std::uint32_t kCounterSeparator = 30;
constexpr std::uint32_t kPageNumberOffset = 32;
constexpr int kPagedRowMaxX = 96;
constexpr int kCountDrop = 3;
constexpr int kOutsetIconIndent = 24;
constexpr int kIconRaise = 3;
constexpr int kButtonIndent = 5;
constexpr int kRowIconRaise = 2;
constexpr int kMaterialIndent = 13;
constexpr int kScrollFlagShift = 16;
constexpr int kSelectedShift = 8;

constexpr int kBackgroundBrightnessScale = 8;

void SlideRowX(Context& ctx, MenuRow& row) {
  int origin = row.x;
  const int target = row.target0;
  if (origin < target) {
    origin = std::min(origin + kSlideJump, target);
  } else if (target < origin) {
    origin = StepDownTo(ctx, target, origin);
    if (target >= kWideSlideTarget && row.w < kScreenWidth - origin) {
      row.w = static_cast<std::uint8_t>(kWidthWrap - origin);
      if (kScreenWidth - origin > kMaxSlideWidth) {
        row.w = kMaxSlideWidth;
      }
    }
  }
  row.x = static_cast<std::int16_t>(origin);
  if (origin == target) {
    row.state = RowState::kIdle;
  }
}

void SlideRowY(Context& ctx, MenuRow& row) {
  int origin = row.y;
  const int target = row.target0;
  if (origin < target) {
    origin = StepUpTo(ctx, target, origin);
  } else if (target < origin) {
    origin = StepDownTo(ctx, target, origin);
  }
  row.y = static_cast<std::int16_t>(origin);
  if (origin == target) {
    row.state = RowState::kIdle;
  }
}

void SlideRowXy(Context& ctx, MenuRow& row) {
  if (row.x != row.target0) {
    row.x = static_cast<std::int16_t>(StepDownTo(ctx, row.target0, row.x));
    if (row.w < kScreenWidth - row.x) {
      row.w = static_cast<std::uint8_t>(kWidthWrap - row.x);
    }
    return;
  }
  if (row.y != row.target1) {
    row.y = static_cast<std::int16_t>(StepDownTo(ctx, row.target1, row.y));
  }
  if (row.y == row.target1) {
    row.state = RowState::kIdle;
  }
}

void DismissRow(Context& ctx, MenuRow& row) {
  int origin = row.x;
  const int target = row.target0;
  if (target < origin) {
    origin = std::max(origin - kSlideJump, target);
    if (-row.w >= origin) {
      row.state = RowState::kInactive;
    }
  } else if (origin < target) {
    origin = StepUpTo(ctx, target, origin);
  }
  row.x = static_cast<std::int16_t>(origin);
  if (origin == target) {
    row.state = origin < 0 ? RowState::kInactive : RowState::kIdle;
  }
}

void MoveRow(Context& ctx, MenuRow& row) {
  switch (row.state) {
    case RowState::kSlideX:
      SlideRowX(ctx, row);
      break;
    case RowState::kSlideY:
      SlideRowY(ctx, row);
      break;
    case RowState::kSlideXy:
      SlideRowXy(ctx, row);
      break;
    case RowState::kDismiss:
      DismissRow(ctx, row);
      break;
    default:
      break;
  }
}

// A list row's "count/max" (with the page on the first row) or its count.
void DrawRowCounters(Context& ctx, const MenuRow& row) {
  if (row.max != 0) {
    const std::uint32_t x =
        row.w == kMainMenuWidth
            ? Word(row.x + kCounterIndent)
            : Word(((row.x * kCounterScale) >> kCounterScaleShift) +
                   kCounterBase) &
                  kHalfwordMask;
    const std::uint32_t origin = x | (Word(row.y + 1) << kHalfwordShift);
    DrawNeutralInteger(ctx, row.max, origin, kRowLayer);
    const std::uint32_t separator = origin - kCounterSeparator;
    ctx.host.DrawCompactText(kRowLayer, "/", separator,
                             Render::kCompactTextGray);
    DrawNeutralInteger(ctx, row.count, separator, kRowLayer);
    if (row.y == kFirstRowY && row.x < kPagedRowMaxX) {
      DrawNeutralInteger(ctx, row.item_page, origin + kPageNumberOffset,
                         kRowLayer);
      ctx.host.DrawCompactText(kRowLayer, "-", origin,
                               Render::kCompactTextGray);
    }
  } else if (row.count != 0) {
    const auto count =
        Render::LayoutNumber({.font = 0,
                              .position = static_cast<std::int32_t>(
                                  Word(row.x + row.w - kCountIndent) |
                                  (Word(row.y + kCountDrop) << kHalfwordShift)),
                              .value = row.count});
    for (const auto& glyph : std::span(count.glyphs).first(count.count)) {
      const auto digit = Render::LayoutNumericGlyph(glyph);
      ctx.host.DrawSprite(kRowLayer, {.uv = digit.uv}, digit.geometry);
    }
  }
}

void DrawRowParts(Context& ctx, MenuRow& row) {
  if (row.x < kScreenWidth + InventorySide(ctx.state)) {
    if (row.is_scrollable != 0) {
      DrawScrollableRow(ctx, row);
    } else {
      DrawMenuItem(ctx, row);
    }
    if (row.outset_icon != 0) {
      DrawEquipmentStateIcon(ctx, row.outset_icon - 1,
                             Word(row.x - kOutsetIconIndent) |
                                 (Word(row.y - kIconRaise) << kHalfwordShift));
    }
  }
  if (row.button_id != 0) {
    DrawButtonIcon(ctx, static_cast<ButtonIcon>(row.button_id - 1),
                   row.x + kButtonIndent, row.y - kRowIconRaise, kOverlayFront);
  }
  if (row.row_icon != 0) {
    DrawRowIcon(ctx,
                (row.is_scrollable << kScrollFlagShift) |
                    (row.selected << kSelectedShift) | row.row_icon,
                row.x, row.y - kRowIconRaise);
  }
  if (row.material != 0) {
    DrawMaterialIndicator(ctx, row.material - 1,
                          Word(row.x + kMaterialIndent) |
                              (Word(row.y - kIconRaise) << kHalfwordShift));
  }
}

}  // namespace

// decomp: MAINMENU.PRG vs_mainMenu_toggleBackgroundFade
// (src/MENU/MAINMENU.PRG/58EC.c:455)
void SetBackgroundFade(Context& ctx, int fade_state) {
  MainMenuStatics& menu = ctx.state.main_menu;
  if (fade_state != 0) {
    menu.background_ot_offset = kMenuBackgroundOt;
    menu.background_brightness = kFullBrightness;
  }
  menu.background_fade_state = static_cast<std::uint8_t>(fade_state);
}

// decomp: MAINMENU.PRG vs_mainMenu_setBackgroundRenderPriority
// (src/MENU/MAINMENU.PRG/58EC.c:750)
void SetBackgroundPriority(Context& ctx, int ot_offset, int brightness) {
  ctx.host.SetBackgroundRaised(ot_offset > 0);
  ctx.state.main_menu.background_ot_offset =
      static_cast<std::int16_t>(ot_offset);
  ctx.state.main_menu.background_brightness =
      static_cast<std::int16_t>(brightness);
}

// decomp: MAINMENU.PRG vs_mainMenu_unpackMenubg
// (src/MENU/MAINMENU.PRG/58EC.c:762)
void LoadBackgroundTexture(Context& ctx) {
  const auto* image = ctx.host.AcquireBackground();
  if (!image) return;
  if (!Content::IsMenuImage(*image, Content::kMainMenuImage)) {
    ctx.host.ForgetBackgroundBuffer();
    ctx.host.Refuse("invalid menu background image");
    return;
  }
  if (!ctx.host.BindBackground(*image)) {
    ctx.host.ForgetBackgroundBuffer();
    return;
  }
  SetBackgroundPriority(ctx, kMenuBackgroundOt, kFullBrightness);
}

// decomp: MAINMENU.PRG renderBackground (src/MENU/MAINMENU.PRG/58EC.c:1183; was
// _renderBackground)
void DrawBackground(Context& ctx, int brightness) {
  const auto& menu = ctx.state.main_menu;
  brightness *= kBackgroundBrightnessScale;
  if (brightness == kFullBrightness) {
    ctx.host.DrawBackdrop(menu.background_ot_offset,
                          static_cast<std::uint8_t>(menu.background_brightness),
                          std::nullopt);
    return;
  }
  ctx.host.DrawBackdrop(
      menu.background_ot_offset, static_cast<std::uint8_t>(brightness),
      static_cast<std::uint8_t>(kFullBrightness - brightness));
}

// decomp: MAINMENU.PRG renderMenuItems (src/MENU/MAINMENU.PRG/58EC.c:1465; was
// _renderMenuItems)
void UpdateAndDrawRows(Context& ctx) {
  for (int i = 0; i < static_cast<int>(kRowCount); ++i) {
    MenuRow& row = MenuItem(ctx, i);
    if (row.state == RowState::kInactive) {
      continue;
    }
    MoveRow(ctx, row);
    if (ctx.state.main_menu.hide_menu != 0) {
      continue;
    }
    const int side = InventorySide(ctx.state);
    if (side) {
      auto positioned = row;
      const bool left =
          row.x < kScreenWidth / 3 && row.target0 < kScreenWidth / 3;
      positioned.x = static_cast<std::int16_t>(row.x + (left ? -side : side));
      DrawRowCounters(ctx, positioned);
      DrawRowParts(ctx, positioned);
      row.gradient_state = positioned.gradient_state;
      row.background_width = positioned.background_width;
    } else {
      DrawRowCounters(ctx, row);
      DrawRowParts(ctx, row);
    }
  }
}
namespace {
// AshleyPreviewState::render_state: the preview slides in (2) and then
// holds (0), or slides out (1) or drops away (3).
constexpr std::int32_t kPreviewShown = 0;
constexpr std::int32_t kPreviewLeaving = 1;
constexpr std::int32_t kPreviewEntering = 2;
constexpr std::int32_t kPreviewDropping = 3;
constexpr std::int32_t kPreviewSteps = 10;
constexpr std::int32_t kPreviewRaised = 128;
constexpr std::int32_t kPreviewDropBase = 608;
constexpr std::int32_t kPreviewDropStep = 48;
constexpr std::int32_t kPreviewCameraAngle = 0xB00;
constexpr int kPreviewScaleShift = 8;
constexpr int kCollisionHeightShift = 11;
constexpr std::int64_t kPreviewDistanceScale = 4;
constexpr int kPreviewBackgroundOt = 2046;

constexpr std::int16_t kMatrixOne = 0x1000;

// The original's 32-bit arithmetic.
[[nodiscard]] std::int32_t Wrap(std::int64_t value) {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(value));
}

// The preview's slide offset for this frame.
[[nodiscard]] std::int32_t AdvanceAshleyPreview(Context& ctx) {
  AshleyPreviewState preview = ctx.host.AshleyPreview();
  std::int32_t y = preview.y_offset;
  switch (preview.render_state) {
    case kPreviewShown:
      if (y < kPreviewSteps) {
        preview.y_offset = ++y;
      }
      y = kPreviewRaised - AnimationStep(ctx, kPreviewSteps - y);
      break;
    case kPreviewLeaving:
      if (y > 0) {
        preview.y_offset = --y;
      }
      y = AnimationStep(ctx, y);
      break;
    case kPreviewEntering:
      if (y < kPreviewSteps) {
        preview.y_offset = ++y;
      } else {
        preview.render_state = kPreviewShown;
      }
      y = AnimationStep(ctx, kPreviewSteps - y) + kPreviewRaised;
      break;
    case kPreviewDropping:
      if (y > 0) {
        preview.y_offset = --y;
      }
      y = kPreviewDropBase - (y * kPreviewDropStep);
      break;
    default:
      break;
  }
  ctx.host.SetAshleyPreview(preview);
  return y;
}

// The camera looks at Ashley from the menu's angle, offset by the slide.
void DrawAshley(Context& ctx, std::int32_t y_offset) {
  const std::optional<AshleyMetrics> ashley = ctx.host.Ashley();
  if (!ashley) {
    ctx.host.Refuse("the Ashley preview without Ashley's actor");
    return;
  }
  const std::int64_t distance = ashley->camera_distance;
  const std::int64_t sine = Core::Math::Sine(kPreviewCameraAngle);
  const std::int64_t cosine = Core::Math::Cosine(kPreviewCameraAngle);
  const Core::Math::Vec3 look_at{
      .x = Wrap(static_cast<std::int64_t>(Wrap(-sine * y_offset) >>
                                          kPreviewScaleShift) *
                distance),
      .y = Wrap(-static_cast<std::int64_t>(
          Wrap(static_cast<std::int64_t>(ashley->collision_height)
               << kCollisionHeightShift))),
      .z = Wrap(static_cast<std::int64_t>(Wrap(cosine * y_offset) >>
                                          kPreviewScaleShift) *
                distance)};
  const std::int64_t scaled = Wrap(distance * kPreviewDistanceScale);
  const Core::Math::Vec3 position{
      .x = Wrap(look_at.x + static_cast<std::int64_t>(Wrap(cosine * scaled))),
      .y = look_at.y,
      .z = Wrap(look_at.z + static_cast<std::int64_t>(Wrap(sine * scaled)))};
  ctx.host.DrawAshleyPreview(look_at, position);
}
}  // namespace

// decomp: MENU _renderAshley (src/MENU/_renderAshley.h:27)
void RenderAshley(Context& ctx, AshleyRenderMode mode) {
  AshleyPreviewStatics& ashley = ctx.state.ashley;
  switch (mode) {
    case AshleyRenderMode::kRender: {
      const std::int32_t y_offset = AdvanceAshleyPreview(ctx);
      if (ashley.skip_frame != 0) {
        ashley.skip_frame = 0;
        return;
      }
      if (ashley.render != 0) {
        DrawAshley(ctx, y_offset);
      }
      break;
    }
    case AshleyRenderMode::kInit:
      if (ashley.render == 0) {
        ctx.host.SetAshleyPreview(
            {.y_offset = 0, .render_state = kPreviewEntering});
        ashley.skip_frame = 1;
        ashley.render = 1;
        ctx.host.BeginAshleyPreview();
        SetBackgroundPriority(ctx, kPreviewBackgroundOt, kFullBrightness);
        ctx.host.LoadActorPreview();
      }
      break;
    case AshleyRenderMode::kRestore:
      if (ashley.render != 0) {
        ctx.host.ReleaseActorPreview();
        SetBackgroundPriority(ctx, kMenuBackgroundOt, kFullBrightness);
        ctx.host.EndAshleyPreview();
        ashley.render = 0;
      }
      break;
  }
}

// decomp: MENU5.PRG buildYawMatrix (src/MENU/MENU5.PRG/4D8.c:1761; was
// _buildYawMatrix)
Core::Math::Mat3 BuildYawMatrix(std::int16_t angle) {
  const auto sine = static_cast<std::int16_t>(Core::Math::Sine(-angle));
  const auto cosine = static_cast<std::int16_t>(Core::Math::Cosine(-angle));
  const auto negative_sine = static_cast<std::int16_t>(-sine);
  return {
      .m = {
          {{cosine, 0, negative_sine}, {0, kMatrixOne, 0}, {sine, 0, cosine}}}};
}

// decomp: MENU5.PRG buildPitchMatrix (src/MENU/MENU5.PRG/4D8.c:1777; was
// _buildPitchMatrix)
Core::Math::Mat3 BuildPitchMatrix(std::int16_t angle) {
  const auto sine = static_cast<std::int16_t>(Core::Math::Sine(angle));
  const auto cosine = static_cast<std::int16_t>(Core::Math::Cosine(angle));
  const auto negative_sine = static_cast<std::int16_t>(-sine);
  return {
      .m = {
          {{kMatrixOne, 0, 0}, {0, cosine, negative_sine}, {0, sine, cosine}}}};
}

// decomp: MAINMENU.PRG getNextEmptyObjectDataSlot
// (src/MENU/MAINMENU.PRG/C48.c:88; was _getNextEmptyObjectDataSlot)
int NextFreeActorAssetRequest(Context& ctx) {
  ctx.host.UpdateActorAssetQueue();
  return ctx.host.FindFreeActorAssetRequest();
}

// decomp: MAINMENU.PRG noop (src/MENU/MAINMENU.PRG/C48.c:81; was _nop)
void NoOperation() {}

namespace {
// The sort keys' stat numbers.
constexpr int kSortCategory = 0;
constexpr int kSortMaterial = 1;
constexpr int kSortRange = 2;
constexpr int kSortDamageType = 3;
constexpr int kSortCurrentDp = 4;
constexpr int kSortMaxDp = 5;
constexpr int kSortCurrentPp = 6;
constexpr int kSortMaxPp = 7;
constexpr int kSortStrength = 8;
constexpr int kSortIntelligence = 9;
constexpr int kSortAgility = 10;
constexpr int kSortFirstClass = 11;
constexpr int kSortFirstAffinity = 17;
constexpr int kSortLastAffinity = 23;
constexpr int kShieldFirstClass = 27;
constexpr int kShieldFirstAffinity = 33;
constexpr int kShieldLastAffinity = 39;
// Equipment stats past the shield's class numbers fold onto the weapon's.
constexpr int kEquipmentFoldedStats = 16;

template <std::size_t N>
[[nodiscard]] std::int32_t SortElement(
    Context& ctx, const std::array<std::int32_t, N>& values, int index) {
  if (index < 0 || static_cast<std::size_t>(index) >= N) {
    ctx.host.Refuse(
        std::format("sort key element {} outside its array", index));
    return 0;
  }
  return values[static_cast<std::size_t>(index)];
}

// The stats every equipment sort key reads the same way.
[[nodiscard]] std::optional<std::int32_t> CommonSortValue(
    int stat, const SortStats& stats) {
  switch (stat) {
    case kSortCurrentDp:
      return stats.current_dp;
    case kSortMaxDp:
      return stats.max_dp;
    case kSortCurrentPp:
      return stats.current_pp;
    case kSortMaxPp:
      return stats.max_pp;
    case kSortStrength:
      return stats.strength;
    case kSortIntelligence:
      return stats.intelligence;
    case kSortAgility:
      return stats.agility;
    default:
      return std::nullopt;
  }
}

// The weapon and part keys' identity stats, negated to sort ascending.
[[nodiscard]] std::optional<std::int32_t> IdentitySortValue(
    int stat, const SortStats& stats) {
  switch (stat) {
    case kSortCategory:
      return -stats.category;
    case kSortMaterial:
      return -stats.material;
    case kSortRange:
      return stats.range;
    case kSortDamageType:
      return -stats.damage_type;
    default:
      return CommonSortValue(stat, stats);
  }
}
}  // namespace

// decomp: MENU getWeaponStatValue (src/MENU/items1.h:700; was
// _getWeaponStatValue)
std::int32_t WeaponSortValue(Context& ctx, int stat, const SortStats& weapon) {
  if (const auto value = IdentitySortValue(stat, weapon)) {
    return *value;
  }
  if (stat >= kSortFirstAffinity) {
    return SortElement(ctx, weapon.affinities, stat - kSortFirstAffinity);
  }
  return SortElement(ctx, weapon.classes, stat - kSortFirstClass);
}

// decomp: MENU getShieldStatValue (src/MENU/items1.h:797; was
// _getShieldStatValue)
std::int32_t ShieldSortValue(Context& ctx, int stat, const SortStats& shield) {
  if (stat == kSortMaterial) {
    return -shield.material;
  }
  if (const auto value = CommonSortValue(stat, shield)) {
    return *value;
  }
  if (stat < kShieldFirstAffinity) {
    return SortElement(ctx, shield.classes, stat - kShieldFirstClass);
  }
  if (stat > kShieldLastAffinity) {
    return SortElement(ctx, shield.types, stat - kShieldLastAffinity);
  }
  return SortElement(ctx, shield.affinities, stat - kShieldFirstAffinity);
}

// decomp: MENU getMiscStatValue (src/MENU/items1.h:893; was _getMiscStatValue)
std::int32_t MiscSortValue(int stat, const MiscSortStats& misc) {
  if (stat == kSortCategory) {
    return -misc.definition_order;
  }
  return misc.count;
}

// decomp: MENU getEquipmentStatValue (src/MENU/items1.h:954; was
// _getEquipmentStatValue)
std::int32_t EquipmentSortValue(Context& ctx, int stat,
                                const SortStats& equipment) {
  if (const auto value = IdentitySortValue(stat, equipment)) {
    return *value;
  }
  if (stat >= kShieldFirstClass) {
    stat -= kEquipmentFoldedStats;
  }
  if (stat < kSortFirstAffinity) {
    return SortElement(ctx, equipment.classes, stat - kSortFirstClass);
  }
  if (stat > kSortLastAffinity) {
    return SortElement(ctx, equipment.types, stat - kSortLastAffinity);
  }
  return SortElement(ctx, equipment.affinities, stat - kSortFirstAffinity);
}
}  // namespace VS::Menu::Framework
