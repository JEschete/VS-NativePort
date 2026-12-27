#include "Content/BattleNotices.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "Content/TextCatalogRegistration.hpp"

namespace VS::Content {
namespace {
std::expected<std::span<const TextToken>, std::string> Page(
    const NativeTextCatalog& catalog, std::string_view id,
    std::string_view role) {
  auto page = catalog.Find(id);
  if (!page) return std::unexpected(page.error());
  bool found = false;
  for (const auto& token : *page) {
    if (token.kind != TextTokenKind::kArgument) continue;
    if (role.empty() || token.identity != role || found) {
      return std::unexpected(
          std::format("{}: unexpected argument '{}'", id, token.identity));
    }
    found = true;
  }
  if (page->empty() || found != !role.empty()) {
    return std::unexpected(
        std::format("{}: missing message text or required argument", id));
  }
  return *page;
}

std::expected<NativeText, std::string> BindPage(
    const NativeTextCatalog& catalog, std::string_view id,
    std::string_view role, std::span<const TextToken> value) {
  auto page = Page(catalog, id, role);
  if (!page) return std::unexpected(page.error());
  NativeText result;
  for (const auto& token : *page) {
    if (token.kind == TextTokenKind::kArgument) {
      result.insert(result.end(), value.begin(), value.end());
    } else {
      result.push_back(token);
    }
  }
  return result;
}
}  // namespace

std::expected<void, std::string> ValidateBattleNotices(
    const NativeTextCatalog& catalog) {
  for (const auto& notice : kBattleNotices) {
    for (auto id : {notice.text, notice.after_confirm}) {
      if (id.empty()) continue;
      if (auto valid = Page(catalog, id, notice.uses_item ? "item" : "");
          !valid) {
        return std::unexpected(valid.error());
      }
    }
  }
  return {};
}

std::expected<void, std::string> CheckBattleNoticeRegistration(
    const ConversionManifest& manifest) {
  const auto* output = manifest.Find(kNoticeImportId);
  const auto* catalog = manifest.Find(kNativeTextCatalogId);
  if (output == nullptr || output->source != kNoticeSource ||
      output->converter != kNoticeConverter.name || output->files.size() != 1 ||
      output->files.front() != kNoticeImportPath || catalog == nullptr) {
    return std::unexpected("battle notices: invalid registration");
  }
  const auto same_source = [output](const auto& source) {
    return source.source == output->source &&
           source.source_sha256 == output->source_sha256;
  };
  if (!same_source(*catalog) &&
      !std::ranges::any_of(catalog->dependencies, same_source)) {
    return std::unexpected("battle notices: stale shared text source");
  }
  return CheckRequiredConverters(manifest, std::span(&kNoticeConverter, 1));
}

std::expected<BattleNoticeText, std::string> BindBattleNotice(
    const NativeTextCatalog& catalog, BattleNotice role,
    std::span<const TextToken> item) {
  const auto notice =
      std::ranges::find(kBattleNotices, role, &NoticeDefinition::role);
  if (notice == kBattleNotices.end()) {
    return std::unexpected("unknown battle notice");
  }
  if (notice->uses_item &&
      (item.empty() || std::ranges::any_of(item, [](const auto& token) {
         return token.kind == TextTokenKind::kArgument ||
                token.kind == TextTokenKind::kNewline;
       }))) {
    return std::unexpected(
        std::format("{}: expected a single-line item name", notice->text));
  }
  const auto argument = notice->uses_item ? "item" : "";
  auto first = BindPage(catalog, notice->text, argument, item);
  if (!first) return std::unexpected(first.error());
  BattleNoticeText result{std::move(*first), {}, notice->down};
  if (!notice->after_confirm.empty()) {
    auto next = BindPage(catalog, notice->after_confirm, argument, item);
    if (!next) return std::unexpected(next.error());
    result.after_confirm = std::move(*next);
  }
  return result;
}

std::expected<NativeText, std::string> BindDisabledCommand(
    const NativeTextCatalog& catalog, std::size_t reason) {
  if (reason >= kCommandReasons.size()) {
    return std::unexpected("unknown command restriction");
  }
  auto explanation = catalog.Find(kCommandReasons.at(reason));
  if (!explanation) return std::unexpected(explanation.error());
  return BindPage(catalog, kDisabledCommand, "reason", *explanation);
}

std::expected<NativeText, std::string> BindActionNotice(
    const NativeTextCatalog& catalog, std::size_t kind, bool mastered,
    std::string_view action) {
  if (kind >= kActionMessages.size()) {
    return std::unexpected("unknown action message kind");
  }
  const auto id = mastered ? kMasteredMessage : kActionMessages.at(kind);
  const auto message = catalog.Find(id);
  if (!message) return std::unexpected(message.error());
  if (message->empty() && !mastered) return NativeText{};
  const auto name = ParseNativeText(action, id);
  if (!name) return std::unexpected(name.error());
  if (name->empty() || std::ranges::any_of(*name, [](const TextToken& token) {
        return token.kind != TextTokenKind::kGlyph &&
               token.kind != TextTokenKind::kSpacing;
      })) {
    return std::unexpected(std::string(id) + ": invalid action name");
  }
  return BindPage(catalog, id, "action", *name);
}

std::expected<void, std::string> ValidateBattleMenu(
    const NativeTextCatalog& catalog) {
  for (const auto id : kCommandTitles) {
    const auto title = Page(catalog, id, {});
    if (!title) return std::unexpected(title.error());
    if (std::ranges::any_of(*title, [](const auto& token) {
          return token.kind == TextTokenKind::kNewline;
        })) {
      return std::unexpected(std::string(id) + ": expected a single row");
    }
  }
  for (const auto id : kCommandReasons) {
    const auto reason = catalog.Find(id);
    if (!reason) return std::unexpected(reason.error());
    if (id == "text.battle.menu.reason.reserved-first" ||
        id == "text.battle.menu.reason.reserved-middle") {
      if (!reason->empty()) {
        return std::unexpected(std::string(id) + ": reserved");
      }
    } else if (auto valid = Page(catalog, id, {}); !valid) {
      return std::unexpected(valid.error());
    }
  }
  if (auto valid = Page(catalog, kDisabledCommand, "reason"); !valid) {
    return std::unexpected(valid.error());
  }
  for (const auto id : kActionMessages) {
    const auto message = catalog.Find(id);
    if (!message) return std::unexpected(message.error());
    if (message->empty() && (id == "text.battle.menu.action.none" ||
                             id == "text.battle.menu.action.weapon-pp" ||
                             id == "text.battle.menu.action.base-attack")) {
      continue;
    }
    if (auto valid = Page(catalog, id, "action"); !valid) {
      return std::unexpected(valid.error());
    }
  }
  if (auto valid = Page(catalog, kMasteredMessage, "action"); !valid) {
    return std::unexpected(valid.error());
  }
  return {};
}
}  // namespace VS::Content
