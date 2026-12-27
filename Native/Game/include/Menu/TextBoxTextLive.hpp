#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "Content/EquipmentDetail.hpp"
#include "Content/NativeText.hpp"
#include "Core/String/DialogText.hpp"

namespace VS::Battle {
struct NoticePages;
}
namespace VS::Render {
struct TextLayout;
}

namespace VS::Menu {
struct TextBoxState;

void StartLiveDialogText(int box_id,
                         std::shared_ptr<const Core::String::DialogText> line);
void StartLiveNotice(Battle::NoticePages pages, bool targeting);
void ShowLiveTargetSummary(Battle::NoticePages pages);
void BindLiveNotice(Battle::NoticePages pages, bool targeting);
[[nodiscard]] const Battle::NoticePages* LiveSceneNotice();
enum class PageTextSource { kDocument, kMapRoom, kPaling };
void StartLivePageText(Render::TextLayout layout,
                       PageTextSource source = PageTextSource::kDocument);
void BindLivePageText(Render::TextLayout layout, PageTextSource source);
[[nodiscard]] PageTextSource LivePageSource();
void ClearLivePageText();
[[nodiscard]] const Render::TextLayout* LivePageText();
[[nodiscard]] std::expected<void, std::string> BindLiveInformationItem(
    std::string_view id, std::string_view definition,
    std::span<const Content::TextToken> weapon_name);
[[nodiscard]] std::expected<void, std::string> ShowLiveInformationItem(
    std::string_view id, std::string_view definition,
    std::span<const Content::TextToken> weapon_name = {});
void ClearLiveInformationItem();
[[nodiscard]] const Render::TextLayout* LiveInformationHelp();
[[nodiscard]] std::expected<void, std::string> BindLiveInformationText(
    std::string_view id, const Content::NativeText& tokens);
[[nodiscard]] std::expected<void, std::string> ShowLiveInformationText(
    std::string_view id, const Content::NativeText& tokens);
[[nodiscard]] std::expected<void, std::string> BindLiveInformationHelp(
    std::string_view id, const Content::EquipmentDetail& detail = {});
[[nodiscard]] std::expected<void, std::string> ShowLiveInformationHelp(
    std::string_view id, const Content::EquipmentDetail& detail = {});
[[nodiscard]] std::expected<void, std::string> ShowLiveCommandRestriction(
    std::size_t reason);
[[nodiscard]] std::expected<void, std::string> BindLiveCommandRestriction(
    std::size_t reason);

// The dialogue text boxes' text drawers (TextBoxTextLive.cpp): each binds a
// box of textBoxes, its four layers of the active text box ordering table,
// the first controller, the tick speed and the battle string context to the
// Render text drawers (Render/GameFontLive.hpp). The box's text is trusted
// for Render::kTrustedEncodedTextBytes. A box outside textBoxes, or a frame
// without a text box ordering table, is refused and reported.

// decomp: F01334 printVariableWidthFont
// (src/BATTLE/BATTLE.PRG/5BF94.c:1253).
void DrawLiveProgressiveTextBoxText(TextBoxState* box);
// decomp: F01335 printFixedWidthFont (src/BATTLE/BATTLE.PRG/5BF94.c:1643).
void DrawLiveScaledTextBoxText(TextBoxState* box, int scale);
// decomp: F01337 renderTextImmediate (src/BATTLE/BATTLE.PRG/5BF94.c:1783).
void BlendLiveTextBoxIntoFramebuffer(TextBoxState* box, int glyph_alpha);

// Text box draws refused, or that referenced a missing string, broke a page
// inside a printed integer or overran, since start-up.
[[nodiscard]] std::uint64_t RefusedLiveTextBoxCount() noexcept;
}  // namespace VS::Menu
