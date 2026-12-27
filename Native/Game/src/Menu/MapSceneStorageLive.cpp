#include "Menu/MapSceneStorageLive.hpp"

#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/MapText.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/VariableText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFont.hpp"
#include "Render/NativeTextLayout.hpp"

namespace VS::Menu::map {
namespace {
std::expected<void, std::string> ShowLabel(
    std::string_view id, std::span<const Content::TextToken> name,
    PageTextSource source) {
  auto font =
      VariableTextFont(id, name, Render::LiveVariableFontGlyphWidths(), false);
  if (!font) return std::unexpected(font.error());
  constexpr int kCell = Render::kVariableFontCellSize;
  constexpr int kUnit = kCell / 2;
  // The map has no frame. A long name can extend past the nominal
  // sixteen columns in either direction, but must fit the screen.
  auto layout = Render::LayoutNativeText(name, *font, {320, kCell, 1});
  if (!layout)
    return std::unexpected(std::format("{}: {}", id, layout.error()));
  if (layout->glyphs.empty())
    return std::unexpected(std::string(id) + ": empty map label");
  const auto& last = layout->glyphs.back();
  const int pen = static_cast<int>(last.x) + last.source.advance;
  const int shift = (kRoomTextColumns * 2 - pen / kUnit) * (kUnit / 2);
  for (auto& glyph : layout->glyphs) glyph.x += shift;
  StartLivePageText(std::move(*layout), source);
  return {};
}
}  // namespace

std::expected<void, std::string> ShowLiveMapRoomName(
    std::string_view area, std::span<const Content::TextToken> name) {
  return ShowLabel(area, name, PageTextSource::kMapRoom);
}

std::expected<void, std::string> ShowLivePalingCaption() {
  if (LivePageSource() == PageTextSource::kPaling) return {};
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    return std::unexpected("missing map text catalog");
  }
  const auto text = store->SaveText()->catalog.Find(Content::kPalingCaption);
  if (!text) return std::unexpected(text.error());
  return ShowLabel(Content::kPalingCaption, *text, PageTextSource::kPaling);
}

void ClearLiveMapText(bool cold) {
  const auto source = LivePageSource();
  if (source != PageTextSource::kMapRoom &&
      !(cold && source == PageTextSource::kPaling))
    return;
  ClearLivePageText();
  auto box = ReadLiveTextBox(0);
  box.speed = 0;
  box.state = 0;
  WriteLiveTextBox(0, box);
}
}  // namespace VS::Menu::map
