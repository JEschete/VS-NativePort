#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>

#include "Content/VariableFont.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFont.hpp"
#include "Render/TextBoxText.hpp"

// Live binding for GameFont.hpp and TextBoxText.hpp: the session's compact
// metrics, variable font, shared font style and the current frame's
// primitive buffer and ordering tables and VRAM (GameFontLive.cpp). The caller
// supplies the text box's text, its four ordering-table layers, the frame's
// input and the encoded-text arguments; Game binds the dialogue text boxes
// (Menu/TextBoxTextLive.hpp).
namespace VS::Render {
class ScopedLiveCompactFont {
 public:
  explicit ScopedLiveCompactFont(const Content::CompactFont& font) noexcept;
  explicit ScopedLiveCompactFont(const Content::CompactFont&&) = delete;
  ~ScopedLiveCompactFont();
  ScopedLiveCompactFont(const ScopedLiveCompactFont&) = delete;
  ScopedLiveCompactFont& operator=(const ScopedLiveCompactFont&) = delete;

 private:
  const Content::CompactFont* previous_;
};

[[nodiscard]] const Content::CompactFont* LiveCompactFont() noexcept;
void DrawLiveCompactTextAt(OverlayLayer layer, const char* text,
                           ScreenVertex position, std::uint32_t color);
[[nodiscard]] std::optional<int> DrawLiveGlyphAt(OverlayLayer layer,
                                                 std::uint32_t glyph, int x,
                                                 int y);

class ScopedLiveVariableFont {
 public:
  explicit ScopedLiveVariableFont(
      const Content::VariableFontAdvances& font) noexcept;
  explicit ScopedLiveVariableFont(const Content::VariableFontAdvances&&) =
      delete;
  ~ScopedLiveVariableFont();
  ScopedLiveVariableFont(const ScopedLiveVariableFont&) = delete;
  ScopedLiveVariableFont& operator=(const ScopedLiveVariableFont&) = delete;

 private:
  const Content::VariableFontAdvances* previous_;
};

// BATTLE.PRG _fontTable, D_800F4CB8 and _fontBrightness: the style later
// glyphs draw with.
[[nodiscard]] FontStyle& LiveFontStyle() noexcept;

// BATTLE.PRG vs_battle_renderTextRawColor: in front of `chain`, or of the
// frame's overlay ordering table when it is null.
void DrawLiveCompactTextColor(const char* text, int xy, int color,
                              std::uint32_t* chain);
// BATTLE.PRG vs_battle_renderTextRaw: in gray.
void DrawLiveCompactText(const char* text, int xy, void* chain);
// BATTLE.PRG vs_battle_printVariableWidthFontChar: in front of entry 3 of the
// four text box layers at `layers`.
int DrawLiveVariableWidthGlyph(std::uint32_t glyph, int x, int y,
                               std::uint32_t* layers);
// BATTLE.PRG vs_battle_setFontStyle.
void SetLiveMenuFontStyle(int palette_offset);

// The text drawers over a text box's text with the live font style and
// tables. The progressive and scaled drawers draw in front of entry 3 of the
// four text box layers at `layers`; null layers are refused, reported and
// counted.
//
// BATTLE.PRG _printVariableWidthFont through DrawProgressiveTextBoxText;
// nullopt when refused.
[[nodiscard]] std::optional<ProgressiveTextResult> DrawLiveProgressiveText(
    TextBoxText& box, const TextBoxInput& input,
    const EncodedTextArguments& arguments, std::uint32_t* layers);
// BATTLE.PRG _printFixedWidthFont through DrawScaledTextBoxText.
void DrawLiveScaledText(const TextBoxText& box, int scale,
                        std::uint32_t* layers);
// BATTLE.PRG _renderTextImmediate through BlendTextBoxIntoFramebuffer, into
// the drawn framebuffer (frameBuf) in VRAM.
void BlendLiveTextIntoFramebuffer(TextBoxText& box, int glyph_alpha,
                                  bool skip_pressed);

// Text draws refused since start-up: null layers, or a VRAM area larger than
// its pixels.
[[nodiscard]] std::uint64_t RefusedLiveTextCount() noexcept;
}  // namespace VS::Render
