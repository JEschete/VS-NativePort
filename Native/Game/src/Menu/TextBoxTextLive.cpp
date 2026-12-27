#include "Menu/TextBoxTextLive.hpp"

#include <algorithm>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Actors/TextureAnimationLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/StringContextLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Battle/TextBoxes.hpp"
#include "Content/AbilityText.hpp"
#include "Content/BattleNotices.hpp"
#include "Content/DataStore.hpp"
#include "Content/EquipmentDetail.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/SetupText.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Diagnostics.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/ManualScreen.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxState.hpp"
#include "Menu/VariableText.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFont.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/TextBoxText.hpp"
#include "State/Timers.hpp"

namespace VS::Menu {
namespace {
constexpr int kTextSoundGroup = 0x7E;

std::uint64_t textBoxProblems = 0;

struct PageText {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuE, Framework::MenuProgram::kMenu9};
  std::optional<Render::TextLayout> layout;
  PageTextSource source = PageTextSource::kDocument;
};

struct InformationItem {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMainMenu, Framework::MenuProgram::kMenu0,
      Framework::MenuProgram::kMenu1,    Framework::MenuProgram::kMenu2,
      Framework::MenuProgram::kMenu3,    Framework::MenuProgram::kMenu4,
      Framework::MenuProgram::kMenu7,    Framework::MenuProgram::kMenu8,
      Framework::MenuProgram::kMenuB,    Framework::MenuProgram::kMenu9,
      Framework::MenuProgram::kMenuC,    Framework::MenuProgram::kMenuD};
  std::string help_id;
  Content::EquipmentDetail detail;
  std::optional<Render::TextLayout> help;
  std::optional<Battle::NoticePages> notice;
  bool targeting = false;
};

void ReportTextBox(const TextBoxState* box, const char* problem) {
  ++textBoxProblems;
  // The first and then every power-of-two report, so a per-frame problem
  // cannot flood the log.
  if (std::has_single_bit(textBoxProblems)) {
    VS::Core::Errorf("text", "text box %p %s (%" PRIu64 " text box problems)",
                     static_cast<const void*>(box), problem, textBoxProblems);
  }
}

// The box's layers in the bound text box ordering buffer: its index in
// textBoxes selects them (the original kept the index in D_800F4E80 while
// drawing the box).
std::uint32_t* TextBoxLayers(const TextBoxState* box) {
  const std::span boxes(textBoxes);
  for (std::size_t index = 0; index < boxes.size(); ++index) {
    if (&boxes[index] == box) {
      const auto tags = SessionTextBoxOrdering().Active();
      return tags.empty() ? nullptr
                          : tags.subspan(index * kTextBoxOrderingTagsPerBox,
                                         kTextBoxOrderingTagsPerBox)
                                .data();
    }
  }
  return nullptr;
}

Render::TextBoxText ViewOf(const TextBoxState& box) {
  Render::TextBoxText view;
  if (box.dialog.line) {
    const auto line = std::span(*box.dialog.line);
    if (box.dialog.first > line.size()) {
      ReportTextBox(&box, "starts after its native dialog line");
      return view;
    }
    view.dialog = line.subspan(box.dialog.first);
  } else {
    view.text = Render::encoded_text_live::TrustedText(box.text);
  }
  view.kind = static_cast<std::uint8_t>(box.flags.kind);
  view.arrow_frame = static_cast<std::uint8_t>(box.flags.arrow_frame);
  view.speaker_texture = static_cast<std::uint8_t>(box.flags.speaker_texture);
  view.done = box.flags.done != 0;
  view.speed = box.speed;
  view.previous_chunks = box.previous_chunks;
  view.x_indent = box.x_indent;
  view.y_indent = box.y_indent;
  view.x = box.x;
  view.y = box.y;
  view.frame_x = box.frame_x;
  view.frame_y = box.frame_y;
  view.brightness = box.brightness;
  view.chars_per_line = box.chars_per_line;
  view.line_count = box.line_count;
  view.speaker_pause = box.speaker_pause;
  return view;
}

void StoreProgress(TextBoxState& box, const Render::TextBoxText& view) {
  box.flags.arrow_frame = view.arrow_frame;
  box.flags.done = view.done ? 1U : 0U;
  box.speed = view.speed;
  box.previous_chunks = view.previous_chunks;
  box.speaker_pause = view.speaker_pause;
}

// The next page starts in the box's own text or in a referenced string; a
// printed integer holds no page break.
char* PageStart(const TextBoxState& box, const Render::TextPosition& page) {
  char* text = nullptr;
  if (page.source == Render::kTextBoxString) {
    text = box.text;
  } else if (page.source >= 0 && page.source < Render::kPrintedIntegerText) {
    text = std::span(VS::Battle::stringContext
                         .strings)[static_cast<std::size_t>(page.source)];
  }
  return text != nullptr ? text + page.offset : nullptr;
}
}  // namespace

std::uint64_t RefusedLiveTextBoxCount() noexcept { return textBoxProblems; }

void BindLivePageText(Render::TextLayout layout, PageTextSource source) {
  Framework::ProgramState<PageText>() = {std::move(layout), source};
}

void ClearLivePageText() { Framework::ProgramState<PageText>() = {}; }

PageTextSource LivePageSource() {
  return Framework::ProgramState<PageText>().source;
}

const Render::TextLayout* LivePageText() {
  const auto& layout = Framework::ProgramState<PageText>().layout;
  return layout ? &*layout : nullptr;
}

void ClearLiveInformationItem() {
  Framework::ProgramState<InformationItem>() = {};
}

void BindLiveNotice(Battle::NoticePages pages, bool targeting) {
  ClearLiveInformationItem();
  auto& current = Framework::ProgramState<InformationItem>();
  current.notice = std::move(pages);
  current.targeting = targeting;
}

const Battle::NoticePages* LiveSceneNotice() {
  const auto& current = Framework::ProgramState<InformationItem>();
  return current.notice && !current.targeting ? &*current.notice : nullptr;
}

namespace {
bool WaitsForConfirmation(std::string_view id) {
  return id == Content::kRepairComplete || id == "text.loot.chest.empty" ||
         id == "text.loot.leave.protected";
}

std::expected<void, std::string> LayoutInformation(
    std::string_view id, const Content::NativeText& tokens,
    const Content::EquipmentDetail& detail) {
  const auto font =
      VariableTextFont(id, tokens, Render::LiveVariableFontGlyphWidths(), true);
  if (!font) return std::unexpected(font.error());
  // Leave one variable-font cell for the animated confirmation arrow.
  constexpr int kLine = Render::kVariableFontCellSize + 1;
  const bool wait = WaitsForConfirmation(id);
  const Render::TextBox box{
      wait ? 304.0 - Render::kVariableFontCellSize : 304.0,
      wait ? 14.0 * kLine : 2.0 * kLine, 1};
  auto layout = Render::LayoutNativeText(tokens, *font, box);
  if (!layout) {
    return std::unexpected(std::format("{}: {}", id, layout.error()));
  }
  if (id == Content::kChainLocked || id == Content::kNoDefense) {
    Battle::CenterInformationLines(*layout);
  }
  auto& current = Framework::ProgramState<InformationItem>();
  current.help_id = id;
  current.detail = detail;
  current.help = std::move(*layout);
  return {};
}
}  // namespace

const Render::TextLayout* LiveInformationHelp() {
  const auto& current = Framework::ProgramState<InformationItem>();
  return current.help ? &*current.help : nullptr;
}

std::expected<void, std::string> BindLiveInformationText(
    std::string_view id, const Content::NativeText& tokens) {
  ClearLiveInformationItem();
  return LayoutInformation(id, tokens, {});
}

std::expected<void, std::string> BindLiveCommandRestriction(
    std::size_t reason) {
  ClearLiveInformationItem();
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    return std::unexpected("missing battle command text");
  }
  const auto message =
      Content::BindDisabledCommand(store->SaveText()->catalog, reason);
  if (!message) return std::unexpected(message.error());
  return LayoutInformation(Content::kDisabledCommand, *message, {});
}

std::expected<void, std::string> BindLiveInformationHelp(
    std::string_view id, const Content::EquipmentDetail& detail) {
  auto& current = Framework::ProgramState<InformationItem>();
  const auto identity = id.empty() ? detail.line : id;
  if (current.help && current.help_id == identity && current.detail == detail) {
    return {};
  }
  ClearLiveInformationItem();
  if (id.empty() && detail.empty()) return {};
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    return std::unexpected("item help needs a native text catalog");
  }
  const auto tokens =
      Content::BindEquipmentHelp(store->SaveText()->catalog, id, detail);
  if (!tokens) return std::unexpected(tokens.error());
  return LayoutInformation(identity, *tokens, detail);
}

std::expected<void, std::string> BindLiveInformationItem(
    std::string_view id, std::string_view definition,
    std::span<const Content::TextToken> weapon_name) {
  ClearLiveInformationItem();
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    return std::unexpected("item prompt needs the text catalog");
  }
  const auto& catalog = store->SaveText()->catalog;
  auto name = weapon_name;
  if (!definition.empty()) {
    if (!store->Items() || !weapon_name.empty()) {
      return std::unexpected("item prompt requires a single name owner");
    }
    const auto ref = store->Items()->Find(definition);
    const auto* item = ref ? store->Items()->Get(*ref) : nullptr;
    if (!item)
      return std::unexpected(std::format("unknown item '{}'", definition));
    const auto found = catalog.Find(item->name);
    if (!found) return std::unexpected(found.error());
    name = *found;
  }
  if (name.empty() || std::ranges::any_of(name, [](const auto& token) {
        return token.kind == Content::TextTokenKind::kNewline ||
               token.kind == Content::TextTokenKind::kArgument;
      })) {
    return std::unexpected(std::string(id) +
                           ": expected a single-line item name");
  }
  auto prompt = catalog.Find(id);
  if (!prompt) return std::unexpected(prompt.error());
  Content::NativeText message;
  std::uint8_t palette = 0;
  bool inserted = false;
  for (const auto& token : *prompt) {
    if (token.kind == Content::TextTokenKind::kArgument) {
      if (token.identity != "item" || inserted) {
        return std::unexpected(std::string(id) + ": invalid item role");
      }
      message.insert(message.end(), name.begin(), name.end());
      message.push_back({Content::TextTokenKind::kPalette, {}, 0, palette});
      inserted = true;
    } else {
      if (token.kind == Content::TextTokenKind::kPalette)
        palette = token.palette;
      message.push_back(token);
    }
  }
  if (!inserted)
    return std::unexpected(std::string(id) + ": missing item role");
  return LayoutInformation(id, message, {});
}

void DrawLiveProgressiveTextBoxText(TextBoxState* box) {
  if (box == nullptr || box->speed == 0) {
    return;
  }
  std::uint32_t* const layers = TextBoxLayers(box);
  if (layers == nullptr) {
    ReportTextBox(box, "is not a dialogue text box or has no ordering table");
    return;
  }
  Render::TextBoxText view = ViewOf(*box);
  if (!view.dialog && box == &std::span(textBoxes)[manual::kPageTextBox]) {
    view.instant_text = LivePageText();
  }
  Battle::NoticePages* notice = nullptr;
  if (!view.dialog && box == &std::span(textBoxes)[kInformationTextBox]) {
    auto& current = Framework::ProgramState<InformationItem>();
    view.instant_text = LiveInformationHelp();
    if (view.instant_text && WaitsForConfirmation(current.help_id)) {
      view.wait_for_page = true;
    }
    if (current.notice) {
      notice = &*current.notice;
      view.instant_text = &notice->current;
      view.wait_for_page = notice->next.has_value();
    }
  }
  const Render::TextBoxInput input{
      .confirm_pressed =
          VS::Input::LowButtonByte(VS::Input::LiveButtons().pressed) != 0,
      .tick_speed = VS::State::tickSpeed};
  const std::optional<Render::ProgressiveTextResult> drawn =
      Render::DrawLiveProgressiveText(
          view, input, VS::Battle::LiveEncodedTextArguments(), layers);
  if (!drawn) {
    return;
  }
  const Render::ProgressiveTextResult& result = *drawn;
  StoreProgress(*box, view);
  if (result.advance_instant_page && notice && notice->next) {
    notice->current = std::move(*notice->next);
    notice->next.reset();
  }
  if (result.next_page) {
    if (view.dialog) {
      if (result.next_page->offset <= view.dialog->size()) {
        box->dialog.first += result.next_page->offset;
      } else {
        ReportTextBox(box, "advanced past its native dialog line");
      }
    } else if (char* const page = PageStart(*box, *result.next_page)) {
      box->text = page;
    } else {
      ReportTextBox(box, "broke its page inside a printed integer");
    }
  }
  if (result.sound != 0) {
    VS::Audio::LivePlaySfxCentered(kTextSoundGroup, result.sound);
  }
  if (result.reset_speaker) {
    VS::Actors::SetLiveActorTextureAnimation(view.speaker_texture, 0, 0, 0);
  }
  if (result.missing_strings != 0) {
    ReportTextBox(box, "referenced a string that is not set");
  }
  if (result.overran) {
    ReportTextBox(box, "exceeded text step or inline name bounds");
  }
}

void DrawLiveScaledTextBoxText(TextBoxState* box, int scale) {
  if (box == nullptr || box->speed == 0) {
    return;
  }
  std::uint32_t* const layers = TextBoxLayers(box);
  if (layers == nullptr) {
    ReportTextBox(box, "is not a dialogue text box or has no ordering table");
    return;
  }
  Render::DrawLiveScaledText(ViewOf(*box), scale, layers);
}

void BlendLiveTextBoxIntoFramebuffer(TextBoxState* box, int glyph_alpha) {
  if (box == nullptr) {
    ReportTextBox(box, "is null");
    return;
  }
  Render::TextBoxText view = ViewOf(*box);
  Render::BlendLiveTextIntoFramebuffer(
      view, glyph_alpha,
      (VS::Input::LiveButtons().pressed & VS::Input::Circle) != 0);
  box->speed = view.speed;
}
}  // namespace VS::Menu
