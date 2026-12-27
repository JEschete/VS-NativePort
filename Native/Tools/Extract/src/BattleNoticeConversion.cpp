#include "Extract/BattleNoticeConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/NativeText.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/TextContribution.hpp"

namespace VS::Extract {
namespace {
using Content::kBattleNotices;
using Content::NoticeDefinition;
using Bytes = std::vector<std::byte>;
constexpr std::size_t kWord = sizeof(std::uint16_t);
constexpr auto kIndexBytes = kBattleNotices.size() * kWord;
constexpr std::string_view kConfirm = "{confirm}{page}";
constexpr std::string_view kOriginalItem = "{string:arg=0}";
constexpr std::string_view kItem = "{value:item}";
constexpr std::string_view kPrefix = "text.battle.notice.";
constexpr std::string_view kMenuPrefix = "text.battle.menu.";
constexpr std::string_view kInstant = "{glyph-cost:0}";
constexpr std::string_view kReason = "{value:reason}";
constexpr std::string_view kAction = "{value:action}";
constexpr std::byte kPadding{0xEB};

constexpr auto MenuIds() {
  std::array<std::string_view, Content::kCommandTitles.size() +
                                   Content::kCommandReasons.size() +
                                   Content::kActionMessages.size() + 2>
      ids{};
  auto out = std::ranges::copy(Content::kCommandTitles, ids.begin()).out;
  *out++ = Content::kDisabledCommand;
  out = std::ranges::copy(Content::kCommandReasons, out).out;
  out = std::ranges::copy(Content::kActionMessages, out).out;
  *out = Content::kMasteredMessage;
  return ids;
}
constexpr auto kMenuIds = MenuIds();

std::string PagePrefix(int down) {
  std::string prefix = "{glyph-cost:0}";
  if (down != 0) prefix += std::format("{{down:{}}}", down);
  return prefix + "{justify:toggle}";
}

// A doubled brace quotes a literal, not a control or argument.
std::string Translate(std::string_view text, std::string_view from,
                      std::string_view to) {
  std::string result;
  while (!text.empty()) {
    if (text.starts_with("{{") || text.starts_with("}}")) {
      result += text.substr(0, 2);
      text.remove_prefix(2);
    } else if (text.starts_with(from)) {
      result += to;
      text.remove_prefix(from.size());
    } else {
      result += text.front();
      text.remove_prefix(1);
    }
  }
  return result;
}

std::expected<void, std::string> ImportPage(BattleNoticeImport& imported,
                                            std::string_view id,
                                            std::string_view markup, int down) {
  const auto prefix = PagePrefix(down);
  if (!markup.starts_with(prefix)) {
    return std::unexpected(std::format("{}: unexpected notice layout", id));
  }
  imported.strings[id] =
      Translate(markup.substr(prefix.size()), kOriginalItem, kItem);
  return {};
}

std::expected<void, std::string> ImportNotice(BattleNoticeImport& imported,
                                              const NoticeDefinition& notice,
                                              std::span<const std::byte> slot,
                                              std::size_t offset) {
  const auto text = Content::DecodeGameText(slot, notice.text);
  if (!text) return std::unexpected(text.error());
  const std::string_view markup = text->markup;
  const auto page = markup.find(kConfirm);
  if ((page == std::string_view::npos) != notice.after_confirm.empty()) {
    return std::unexpected(
        std::format("{}: unexpected notice page count", notice.text));
  }
  if (auto first = ImportPage(imported, notice.text, markup.substr(0, page),
                              notice.down);
      !first) {
    return first;
  }
  if (!notice.after_confirm.empty()) {
    auto next = ImportPage(imported, notice.after_confirm,
                           markup.substr(page + kConfirm.size()), 0);
    if (!next) return next;
  }
  imported.entries.push_back(
      {{"text", notice.text},
       {"halfword_offset", offset / kWord},
       {"trailer", source_bytes::Hex(slot.subspan(text->consumed))}});
  return {};
}

std::expected<Bytes, std::string> RebuildNotice(
    const NoticeDefinition& notice, const Content::JsonDocument& strings,
    Content::NativeTextCatalog& pages) {
  std::string markup;
  for (const auto id : {notice.text, notice.after_confirm}) {
    if (id.empty()) continue;
    const auto text = strings.find(id);
    if (text == strings.end() || !text->is_string()) {
      return std::unexpected(std::format("{}: missing notice page", id));
    }
    const auto& value = text->get_ref<const std::string&>();
    auto tokens = Content::ParseNativeText(value, id);
    if (!tokens) return std::unexpected(tokens.error());
    pages.strings.emplace(id, std::move(*tokens));
    if (!markup.empty()) markup += kConfirm;
    markup += PagePrefix(id == notice.text ? notice.down : 0);
    markup += Translate(value, kItem, kOriginalItem);
  }
  return Content::EncodeGameText(markup, notice.text);
}

std::expected<void, std::string> CheckPrepared(
    const std::filesystem::path& root, const PreparedTextContribution& text) {
  const auto bytes = std::as_bytes(std::span(text.catalog_json));
  const auto base = Content::ParseNativeStrings(bytes);
  if (!base) return std::unexpected(base.error());
  if (auto valid = Content::ValidateBattleNotices(*base); !valid) {
    return valid;
  }
  if (auto valid = Content::ValidateBattleMenu(*base); !valid) {
    return valid;
  }
  if (auto valid = Content::ValidateTargetText(*base); !valid) {
    return valid;
  }
  const auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  const auto preview = Content::PreviewNativeTextAssets(**store, bytes);
  if (!preview) return std::unexpected(preview.error());
  if (auto valid = Content::ValidateBattleNotices(preview->catalog); !valid) {
    return valid;
  }
  if (auto valid = Content::ValidateBattleMenu(preview->catalog); !valid) {
    return valid;
  }
  return Content::ValidateTargetText(preview->catalog);
}
}  // namespace

std::expected<BattleNoticeImport, std::string> DecodeBattleNotices(
    std::span<const std::byte> table) {
  if (table.size() != kNoticeBytes) {
    return std::unexpected("battle notices: unexpected table extent");
  }
  BattleNoticeImport result;
  const auto offset = [table](std::size_t i) {
    return std::size_t{source_bytes::Read(table, i * kWord, kWord)} * kWord;
  };
  if (offset(0) != kIndexBytes) {
    return std::unexpected("battle notices: invalid first offset");
  }
  for (std::size_t i = 0; i < kBattleNotices.size(); ++i) {
    const auto begin = offset(i);
    const auto end =
        i + 1 < kBattleNotices.size() ? offset(i + 1) : table.size();
    const auto& notice = kBattleNotices.at(i);
    if (end <= begin || end > table.size()) {
      return std::unexpected(
          std::format("{}: invalid notice offsets", notice.text));
    }
    if (auto slot = ImportNotice(result, notice,
                                 table.subspan(begin, end - begin), begin);
        !slot) {
      return std::unexpected(slot.error());
    }
  }
  const auto rebuilt = RebuildBattleNotices(result);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (!std::ranges::equal(*rebuilt, table)) {
    return std::unexpected(
        "battle notices: native pages do not reproduce the table");
  }
  return result;
}

std::expected<Bytes, std::string> RebuildBattleNotices(
    const BattleNoticeImport& imported) {
  if (!imported.entries.is_array() ||
      imported.entries.size() != kBattleNotices.size()) {
    return std::unexpected("battle notices: invalid entry provenance");
  }
  Bytes index;
  Bytes contents;
  Content::NativeTextCatalog pages;
  for (std::size_t i = 0; i < kBattleNotices.size(); ++i) {
    const auto& notice = kBattleNotices.at(i);
    const Content::JsonMembers entry(imported.entries.at(i),
                                     std::string(notice.text));
    const auto id = entry.String("text");
    const auto offset = entry.Unsigned("halfword_offset", kNoticeBytes / kWord);
    const auto trailer = entry.String("trailer");
    if (!id || *id != notice.text || !offset ||
        *offset * kWord != kIndexBytes + contents.size() || !trailer) {
      return std::unexpected(
          std::format("{}: invalid notice provenance", notice.text));
    }
    const auto body = RebuildNotice(notice, imported.strings, pages);
    if (!body) return std::unexpected(body.error());
    const auto bytes = source_bytes::Unhex(*trailer);
    if (!bytes) {
      return std::unexpected(std::format("{}: invalid trailer", notice.text));
    }
    source_bytes::Append(index, static_cast<std::uint32_t>(*offset), kWord);
    contents.insert(contents.end(), body->begin(), body->end());
    contents.insert(contents.end(), bytes->begin(), bytes->end());
  }
  if (auto valid = Content::ValidateBattleNotices(pages); !valid) {
    return std::unexpected(valid.error());
  }
  index.insert(index.end(), contents.begin(), contents.end());
  if (index.size() != kNoticeBytes) {
    return std::unexpected("battle notices: wrong rebuilt size");
  }
  return index;
}

std::expected<Bytes, std::string> EncodeBattleMenu(
    const Content::JsonDocument& strings) {
  Bytes index;
  Bytes body;
  for (const auto id : kMenuIds) {
    auto found = strings.find(id);
    if (found == strings.end() || !found->is_string()) {
      return std::unexpected(std::string(id) + ": missing menu message");
    }
    const bool disabled = id == Content::kDisabledCommand;
    auto markup = Translate(found->get_ref<const std::string&>(),
                            disabled ? kReason : kAction, kOriginalItem);
    if (disabled) markup.insert(0, kInstant);
    const auto encoded = Content::EncodeGameText(markup, id);
    if (!encoded) return std::unexpected(encoded.error());
    if (body.size() + encoded->size() > kBattleMenuBytes) {
      return std::unexpected(std::string(id) +
                             ": exceeds original menu section");
    }
    source_bytes::Append(
        index,
        static_cast<std::uint32_t>(kMenuIds.size() + body.size() / kWord),
        kWord);
    body.insert(body.end(), encoded->begin(), encoded->end());
    if (body.size() % kWord) body.push_back(kPadding);
  }
  index.insert(index.end(), body.begin(), body.end());
  if (index.size() != kBattleMenuBytes) {
    return std::unexpected("battle menu: wrong original table size");
  }
  return index;
}

std::expected<Content::JsonDocument, std::string> DecodeBattleMenu(
    std::span<const std::byte> table) {
  if (table.size() != kBattleMenuBytes ||
      source_bytes::Read(table, 0, kWord) != kMenuIds.size()) {
    return std::unexpected("battle menu: invalid section or index size");
  }
  const auto offset = [table](std::size_t i) {
    return kWord * source_bytes::Read(table, i * kWord, kWord);
  };
  auto strings = Content::JsonDocument::object();
  for (std::size_t i = 0; i < kMenuIds.size(); ++i) {
    const auto id = kMenuIds.at(i);
    const auto begin = offset(i);
    const auto end = i + 1 < kMenuIds.size() ? offset(i + 1) : table.size();
    if (begin >= end || end > table.size()) {
      return std::unexpected(std::string(id) + ": invalid menu offsets");
    }
    const auto decoded =
        Content::DecodeGameText(table.subspan(begin, end - begin), id);
    if (!decoded) return std::unexpected(decoded.error());
    std::string_view markup = decoded->markup;
    const bool disabled = id == Content::kDisabledCommand;
    if (disabled) {
      if (!markup.starts_with(kInstant)) {
        return std::unexpected("battle menu: expected instant restriction");
      }
      markup.remove_prefix(kInstant.size());
    }
    strings[id] =
        Translate(markup, kOriginalItem, disabled ? kReason : kAction);
  }
  const auto rebuilt = EncodeBattleMenu(strings);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (!std::ranges::equal(*rebuilt, table)) {
    return std::unexpected("battle menu: import does not reproduce the source");
  }
  return strings;
}

std::expected<void, std::string> ConvertBattleNotices(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto entry = std::ranges::find(start->entries, Content::kNoticeSource,
                                       &Content::DataStore::Entry::path);
  if (entry == start->entries.end() || entry->form != "raw") {
    return std::unexpected("battle notices require a raw BATTLE.PRG");
  }
  const auto source = ReadSource(root, entry->path);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() != entry->size ||
      source->bytes.size() < kNoticeOffset + kNoticeBytes) {
    return std::unexpected(
        "battle notices: truncated or mismatched BATTLE.PRG");
  }
  auto imported = DecodeBattleNotices(
      std::span(source->bytes).subspan(kNoticeOffset, kNoticeBytes));
  if (!imported) return std::unexpected(imported.error());
  const auto hash = HashOf(*source);
  auto menu = DecodeBattleMenu(
      std::span(source->bytes).subspan(kBattleMenuOffset, kBattleMenuBytes));
  if (!menu) return std::unexpected(menu.error());
  auto targets = DecodeIndexedText(
      kTargetTable, std::span(source->bytes)
                        .subspan(kTargetTable.offset, kTargetTable.bytes));
  if (!targets) return std::unexpected(targets.error());
  const std::array owners{TextContribution{"battle-notices",
                                           std::string(kPrefix),
                                           {source->path, hash},
                                           std::move(imported->strings)},
                          TextContribution{"battle-menu",
                                           std::string(kMenuPrefix),
                                           {source->path, hash},
                                           std::move(*menu)},
                          TextContribution{"battle-targets",
                                           "text.target.",
                                           {source->path, hash},
                                           std::move(*targets)}};
  auto text = PrepareTextContributions(root, start->previous, owners, force);
  if (!text) return std::unexpected(text.error());
  if (auto valid = CheckPrepared(root, *text); !valid) {
    return valid;
  }
  const auto converter = Content::kNoticeConverter;
  auto batch =
      StartBatch(start->previous, converter.name, converter.version, force);
  Content::ConversionOutput output;
  output.id = Content::kNoticeImportId;
  output.source = source->path;
  output.source_sha256 = hash;
  output.converter = converter.name;
  output.files.emplace_back(Content::kNoticeImportPath);
  auto write = RecordAuthoringOutput(start->previous, root, batch,
                                     std::move(output), force);
  if (!write) return std::unexpected(write.error());
  const auto provenance =
      Content::FormatJsonText({{"schema", "vs.battle-notices-import"},
                               {"schema_version", 1},
                               {"source", source->path},
                               {"source_sha256", hash},
                               {"offset", kNoticeOffset},
                               {"entries", std::move(imported->entries)}}) +
      "\n";
  std::vector<OutputBytes> files;
  if (*write) {
    files.push_back(
        {Content::kNoticeImportPath, std::as_bytes(std::span(provenance))});
  } else {
    const auto old = ReadFileBytes(root / Content::kNoticeImportPath);
    if (!old ||
        !std::ranges::equal(*old, std::as_bytes(std::span(provenance)))) {
      return std::unexpected("battle notices: invalid retained provenance");
    }
  }
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  if (files.empty()) {
    return Content::CheckBattleNoticeRegistration(start->previous);
  }
  const std::array batches{batch, text->batch};
  auto saved = PublishPreparedBatches(root, start->previous, batches, files);
  if (!saved) return std::unexpected(saved.error());
  return {};
}
}  // namespace VS::Extract
