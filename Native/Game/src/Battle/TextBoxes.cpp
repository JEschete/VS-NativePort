// BATTLE.PRG's door and chest messages.
#include "Battle/TextBoxes.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Battle/ActionCatalogLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ItemCatalog.hpp"
#include "Menu/VariableText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFont.hpp"

namespace VS::Battle {
namespace {
constexpr int kCell = Render::kVariableFontCellSize;
constexpr int kLine = kCell + 1;
constexpr int kWidth = 24 * kCell;
constexpr int kMaxRows = 14;
constexpr int kSceneLines = 3;
constexpr int kTargetLines = 4;
constexpr int kHalfUnit = 3;
constexpr int kUnit = 2 * kHalfUnit;

std::expected<Render::TextLayout, std::string> CenteredPage(
    std::string_view id, const Content::NativeText& text,
    std::span<const std::uint16_t> advances, int down, bool confirm) {
  auto font = Menu::VariableTextFont(id, text, advances, true);
  if (!font) return std::unexpected(font.error());
  // A cell extends past its advance. Leave space for the continuation arrow
  // on the waiting page and center by pen advance, not atlas cell width.
  auto layout = Render::LayoutNativeText(
      text, *font,
      {static_cast<double>(kWidth + kUnit - (confirm ? kCell : 0)),
       kMaxRows * kLine, 1});
  if (!layout) {
    return std::unexpected(std::format("{}: {}", id, layout.error()));
  }
  if (layout->glyphs.empty()) {
    return std::unexpected(std::format("{}: empty notice", id));
  }
  CenterInformationLines(*layout, down);
  return layout;
}
}  // namespace

void CenterInformationLines(Render::TextLayout& layout, int down) {
  auto rest = std::span(layout.glyphs);
  while (!rest.empty()) {
    const auto y = rest.front().y;
    const auto end = std::ranges::find_if(
        rest, [y](const auto& glyph) { return glyph.y != y; });
    const auto line = rest.first(static_cast<std::size_t>(end - rest.begin()));
    const auto& last = line.back();
    const int pen = static_cast<int>(last.x) + last.source.advance;
    const int shift = std::max(0, kWidth / kUnit - pen / kUnit) * kHalfUnit;
    for (auto& glyph : line) {
      glyph.x += shift;
      glyph.y += down;
    }
    rest = rest.subspan(line.size());
  }
}

std::expected<Content::NativeText, std::string> ActorLabel(
    std::string_view encoded) {
  const auto decoded = Content::DecodeGameText(
      std::as_bytes(std::span(encoded)), "actor.display-name");
  if (!decoded) return std::unexpected(decoded.error());
  return Content::ParseNativeText(decoded->markup, "actor.display-name");
}

std::expected<NoticePages, std::string> LayoutTargetSummary(
    const Content::NativeTextCatalog& catalog,
    const Content::TargetArguments& arguments,
    std::span<const std::uint16_t> advances) {
  auto text = Content::BindTargetSummary(catalog, arguments);
  if (!text) return std::unexpected(text.error());
  auto layout =
      CenteredPage(Content::kTargetSummary, *text, advances, 0, false);
  if (!layout) return std::unexpected(layout.error());
  const int lines =
      std::max(kTargetLines,
               kSceneLines + (static_cast<int>(layout->height) - 1) / kLine);
  return NoticePages{.current = std::move(*layout), .next = {}, .lines = lines};
}

// decomp: D_800EBDDC (src/BATTLE/BATTLE.PRG/5BF94.c:389); contents: module
// image (ModuleData.cpp).
std::expected<NoticePages, std::string> LayoutBattleNotice(
    const Content::NativeTextCatalog& catalog, Content::BattleNotice role,
    std::span<const Content::TextToken> item,
    std::span<const std::uint16_t> advances) {
  const auto notice = std::ranges::find(Content::kBattleNotices, role,
                                        &Content::NoticeDefinition::role);
  if (notice == Content::kBattleNotices.end()) {
    return std::unexpected("unknown battle notice");
  }
  const auto text = Content::BindBattleNotice(catalog, role, item);
  if (!text) return std::unexpected(text.error());
  auto first = CenteredPage(notice->text, text->first, advances, text->down,
                            !text->after_confirm.empty());
  if (!first) return std::unexpected(first.error());
  NoticePages pages{.current = std::move(*first), .next = {}};
  auto height = pages.current.height;
  if (!text->after_confirm.empty()) {
    auto second = CenteredPage(notice->after_confirm, text->after_confirm,
                               advances, 0, false);
    if (!second) return std::unexpected(second.error());
    height = std::max(height, second->height);
    pages.next = std::move(*second);
  }
  const auto base =
      role == Content::BattleNotice::kNoTargets ? kTargetLines : kSceneLines;
  pages.lines = base + (static_cast<int>(height) - 1) / kLine;
  return pages;
}

std::expected<NoticePages, std::string> LiveActionNotice(std::int32_t action,
                                                         bool mastered) {
  const auto* store = Content::DataStore::Get();
  const auto* rule = LiveActionRule(action);
  if (!store || !store->SaveText() || !rule) {
    return std::unexpected(std::format("missing text or action {}", action));
  }
  const auto text = Content::BindActionNotice(store->SaveText()->catalog,
                                              rule->kind, mastered, rule->name);
  if (!text) return std::unexpected(text.error());
  // The empty action kinds still open and time the original blank box.
  NoticePages pages{.current = {}, .next = {}, .lines = kSceneLines};
  if (text->empty()) return pages;
  const auto id = mastered ? Content::kMasteredMessage
                           : Content::kActionMessages.at(rule->kind);
  auto layout =
      CenteredPage(id, *text, Render::LiveVariableFontGlyphWidths(), 0, false);
  if (!layout) return std::unexpected(layout.error());
  pages.lines += (static_cast<int>(layout->height) - 1) / kLine;
  pages.current = std::move(*layout);
  return pages;
}

std::expected<NoticePages, std::string> LiveBattleNotice(
    Content::BattleNotice role, std::int32_t original_item) {
  const auto* store = Content::DataStore::Get();
  if (!store || !store->SaveText()) {
    return std::unexpected("battle notice requires the native text catalog");
  }
  const auto& catalog = store->SaveText()->catalog;
  std::span<const Content::TextToken> name;
  if (original_item != 0) {
    const auto* items = store->Items();
    if (!items) {
      return std::unexpected("battle notice requires the item catalog");
    }
    const auto ref =
        items->FindLegacy(static_cast<std::uint32_t>(original_item));
    const auto* item = ref ? items->Get(*ref) : nullptr;
    if (!item || (item->kind != Content::ItemKind::kKey &&
                  item->kind != Content::ItemKind::kSigil)) {
      return std::unexpected(
          std::format("unknown lock item {}", original_item));
    }
    auto tokens = catalog.Find(item->name);
    if (!tokens) return std::unexpected(tokens.error());
    name = *tokens;
  }
  return LayoutBattleNotice(catalog, role, name,
                            Render::LiveVariableFontGlyphWidths());
}
}  // namespace VS::Battle
