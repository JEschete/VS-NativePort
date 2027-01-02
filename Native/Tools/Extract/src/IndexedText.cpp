#include "Extract/IndexedText.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Content/CardText.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/TargetText.hpp"
#include "Core/String/GameText.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/TextContribution.hpp"

namespace VS::Extract {
namespace {
using Bytes = std::vector<std::byte>;
constexpr std::size_t kWord = sizeof(std::uint16_t);
constexpr std::byte kAlign{0xEB};
constexpr std::string_view kCenter = "{justify:toggle}";
constexpr std::string_view kStart = "{glyph-cost:0}{justify:toggle}";
constexpr std::string_view kConfirm = "{confirm}";
constexpr std::string_view kPalingStart{
    "{font:base}{justify:toggle}{glyph-cost:0}",
};
constexpr std::array kIgnoredPair{std::byte{0xF6}, std::byte{0xEF}};
// Row copying, progressive help and Files::DrawText ignore F6 EF. Record
// the pair counts before each visible glyph and the terminator for export.
using PairCounts = std::array<int, 4>;
std::optional<PairCounts> PlaceholderPairs(std::string_view id) {
  if (id.starts_with("text.teleport.placeholder.")) {
    return id.ends_with(".help") ? PairCounts{1, 1, 4, 4}
                                 : PairCounts{1, 1, 0, 0};
  }
  if (id.starts_with("text.save.screen.placeholder.location-")) {
    return PairCounts{1, 1, 0, 2};
  }
  if (id.starts_with("text.save.screen.placeholder.container-")) {
    return PairCounts{4, 0, 0, 1};
  }
  return std::nullopt;
}

std::expected<Bytes, std::string> EncodePlaceholder(
    std::string_view id, std::span<const std::byte> text,
    const PairCounts& counts) {
  if (text.size() != counts.size()) {
    return std::unexpected(std::string(id) + ": not an original placeholder");
  }
  Bytes result;
  for (std::size_t i = 0; i < counts.size(); ++i) {
    for (int pair = 0; pair < counts[i]; ++pair) {
      result.insert(result.end(), kIgnoredPair.begin(), kIgnoredPair.end());
    }
    result.push_back(text[i]);
  }
  return result;
}

// The blocker is invisible in the progressive drawer. The last Score field
// is never selected. Don't assign a glyph meaning to either sequence.
Bytes OriginalBlank(std::string_view id) {
  constexpr int kBlockerPairs = 3;
  constexpr int kReservedChoicePairs = 7;
  const int pairs = id == Content::kBlockerLabel          ? kBlockerPairs
                    : id == Content::kScoreChoices.back() ? kReservedChoicePairs
                                                          : 0;
  Bytes bytes;
  for (int i = 0; i < pairs; ++i) {
    bytes.insert(bytes.end(), kIgnoredPair.begin(), kIgnoredPair.end());
  }
  if (pairs) bytes.push_back(std::byte{Core::String::kGameTextTerminator});
  return bytes;
}

bool ReplaceArgument(std::string_view& markup, std::string& result,
                     std::span<const std::string_view> roles, bool numeric,
                     bool exporting) {
  for (std::size_t index = 0; index < roles.size(); ++index) {
    if (roles[index].empty()) continue;
    const auto original =
        numeric ? std::format("{{decimal:arg={},digits=auto}}", index)
                : std::format("{{string:arg={}}}", index);
    const auto named = std::format("{{value:{}}}", roles[index]);
    const auto& from = exporting ? named : original;
    if (markup.starts_with(from)) {
      result += exporting ? original : named;
      markup.remove_prefix(from.size());
      return true;
    }
  }
  return false;
}

std::string Arguments(const IndexedText& table, std::string_view markup,
                      bool exporting) {
  std::string result;
  while (!markup.empty()) {
    if (markup.starts_with("{{") || markup.starts_with("}}")) {
      result += markup.substr(0, 2);
      markup.remove_prefix(2);
      continue;
    }
    if (markup.front() == '{' &&
        (ReplaceArgument(markup, result, table.strings, false, exporting) ||
         ReplaceArgument(markup, result, table.numbers, true, exporting))) {
      continue;
    }
    result += markup.front();
    markup.remove_prefix(1);
  }
  return result;
}

bool Confirmation(std::string_view id) {
  return Content::CardWaitsForConfirmation(id) ||
         id == Content::kRepairComplete || id == "text.loot.chest.empty" ||
         id == "text.loot.leave.protected";
}

std::expected<std::string, std::string> DecodeEntry(
    const IndexedText& table, std::span<const std::byte> entry,
    std::string_view id) {
  if (const auto blank = OriginalBlank(id); !blank.empty()) {
    if (entry.size() != blank.size() + 1 || entry.back() != kAlign ||
        !std::ranges::equal(entry.first(blank.size()), blank)) {
      return std::unexpected(std::string(id) + ": unexpected original blank");
    }
    return std::string{};
  }
  Bytes visible;
  if (PlaceholderPairs(id)) {
    while (!entry.empty()) {
      if (entry.size() >= kIgnoredPair.size() &&
          std::ranges::equal(entry.first(kIgnoredPair.size()), kIgnoredPair)) {
        entry = entry.subspan(kIgnoredPair.size());
      } else {
        visible.push_back(entry.front());
        entry = entry.subspan(1);
      }
    }
    entry = visible;
  }
  auto decoded = Content::DecodeGameText(entry, id);
  if (!decoded) return std::unexpected(decoded.error());
  auto& markup = decoded->markup;
  if (id == Content::kPalingCaption) {
    if (!markup.starts_with(kPalingStart)) {
      return std::unexpected(std::string(id) + ": invalid caption layout");
    }
    markup.erase(0, kPalingStart.size());
  }
  if (id == Content::kChainLocked || id == Content::kNoDefense) {
    if (!markup.starts_with(kCenter)) {
      return std::unexpected(std::string(id) +
                             ": missing locked label centering");
    }
    markup.erase(0, kCenter.size());
  }
  if (Confirmation(id)) {
    if (!markup.ends_with(kConfirm)) {
      return std::unexpected(std::string(id) + ": missing completion wait");
    }
    markup.resize(markup.size() - kConfirm.size());
  }
  if (id.starts_with("text.riskbreaker-rank.")) {
    if (!markup.starts_with(Content::kRankTextPrefix)) {
      return std::unexpected(std::string(id) + ": missing instant rank layout");
    }
    markup.erase(0, Content::kRankTextPrefix.size());
  }
  if (id == Content::kTargetSummary) {
    const auto split = markup.find('\n');
    if (!markup.starts_with(kStart) || split == std::string::npos ||
        !std::string_view(markup).substr(split + 1).starts_with(kCenter)) {
      return std::unexpected(std::string(id) + ": invalid centered layout");
    }
    markup.erase(split + 1, kCenter.size());
    markup.erase(0, kStart.size());
  }
  return Arguments(table, markup, false);
}

std::expected<Bytes, std::string> EncodeEntry(const IndexedText& table,
                                              std::string_view text,
                                              std::string_view id) {
  if (text.empty()) {
    auto blank = OriginalBlank(id);
    if (!blank.empty()) return blank;
  }
  auto markup = Arguments(table, text, true);
  if (id == Content::kPalingCaption) markup.insert(0, kPalingStart);
  if (id == Content::kChainLocked || id == Content::kNoDefense) {
    markup.insert(0, kCenter);
  }
  if (Confirmation(id)) markup += kConfirm;
  if (id.starts_with("text.riskbreaker-rank.")) {
    markup.insert(0, Content::kRankTextPrefix);
  }
  if (id == Content::kTargetSummary) {
    const auto split = markup.find('\n');
    if (split == std::string::npos) {
      return std::unexpected(std::string(id) + ": missing original line break");
    }
    markup.insert(split + 1, kCenter);
    markup.insert(0, kStart);
  }
  auto encoded = Content::EncodeGameText(markup, id);
  if (const auto pairs = PlaceholderPairs(id); encoded && pairs) {
    return EncodePlaceholder(id, *encoded, *pairs);
  }
  return encoded;
}
}  // namespace

std::expected<Bytes, std::string> EncodeIndexedText(
    const IndexedText& definition, const Content::JsonDocument& strings) {
  Bytes index;
  Bytes body;
  for (const auto id : definition.ids) {
    const auto found = strings.find(id);
    if (found == strings.end() || !found->is_string()) {
      return std::unexpected(std::string(id) + ": missing text");
    }
    const auto entry =
        EncodeEntry(definition, found->get_ref<const std::string&>(), id);
    if (!entry) return std::unexpected(entry.error());
    const auto offset = definition.ids.size() + body.size() / kWord;
    if (offset > std::numeric_limits<std::uint16_t>::max() ||
        offset * kWord + entry->size() > definition.bytes) {
      return std::unexpected(std::string(id) + ": exceeds original section");
    }
    source_bytes::Append(index, static_cast<std::uint32_t>(offset), kWord);
    body.insert(body.end(), entry->begin(), entry->end());
    if (body.size() % kWord) body.push_back(kAlign);
  }
  index.insert(index.end(), body.begin(), body.end());
  if (index.size() != definition.bytes) {
    return std::unexpected("indexed text: wrong original table size");
  }
  return index;
}

std::expected<Content::JsonDocument, std::string> DecodeIndexedText(
    const IndexedText& definition, std::span<const std::byte> section) {
  const auto ids = definition.ids;
  if (ids.empty() || section.size() != definition.bytes ||
      ids.size() > section.size() / kWord ||
      source_bytes::Read(section, 0, kWord) != ids.size()) {
    return std::unexpected("indexed text: invalid section or index size");
  }
  auto strings = Content::JsonDocument::object();
  const auto offset = [section](std::size_t i) {
    return kWord * source_bytes::Read(section, i * kWord, kWord);
  };
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const auto begin = offset(i);
    const auto end = i + 1 < ids.size() ? offset(i + 1) : section.size();
    if (begin >= end || end > section.size() || strings.contains(ids[i])) {
      return std::unexpected(std::string(ids[i]) +
                             ": invalid offsets or duplicate role");
    }
    auto value =
        DecodeEntry(definition, section.subspan(begin, end - begin), ids[i]);
    if (!value) return std::unexpected(value.error());
    strings[ids[i]] = std::move(*value);
  }
  const auto rebuilt = EncodeIndexedText(definition, strings);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (!std::ranges::equal(*rebuilt, section)) {
    return std::unexpected(std::string(ids.front()) +
                           ": table did not round trip");
  }
  return strings;
}

namespace {
struct MenuSection {
  std::string_view source;
  std::string_view owner;
  std::string_view prefix;
  std::span<const IndexedText> tables;
};
constexpr auto kMenuSections = std::to_array<MenuSection>({
    {Content::kMapTextSource, "menu-map", "text.map.", kMapTables},
    {Content::kMagicTextSource, "menu-magic", "text.magic.",
     std::span(&kMagicTable, 1)},
    {Content::kMagicTextSource, "menu-teleport", "text.teleport.",
     std::span(&kTeleportTable, 1)},
    {Content::kAbilityTextSource, "menu-abilities", "text.ability.",
     kAbilityTables},
    {Content::kBreakArtTextSource, "menu-break-arts", "text.break-arts.",
     std::span(&kBreakArtTable, 1)},
    {Content::kStoragePromptSource, "menu-storage", "text.storage.",
     std::span(&kStoragePromptTable, 1)},
    {Content::kTransferTextSource, "menu-transfer", "text.transfer.",
     std::span(&kTransferTable, 1)},
    {Content::kSettingsTextSource, "menu-options", "text.options.",
     std::span(&kOptionsTable, 1)},
    {Content::kSettingsTextSource, "menu-rename", "text.rename.",
     std::span(&kRenameTable, 1)},
    {Content::kInventoryTextSource, "menu-inventory", "text.inventory.",
     std::span(&kInventoryTable, 1)},
    {Content::kLootTextSource, "menu-loot", "text.loot.",
     std::span(&kLootTable, 1)},
    {Content::kSetupTextSource, "menu-setup", "text.setup.",
     std::span(&kSetupTable, 1)},
    {Content::kStatusTextSource, "menu-status", "text.menu.status.",
     std::span(&kStatusTable, 1)},
    {Content::kScoreTextSource, "score-choices", "text.menu.score.choice.",
     std::span(&kScoreChoiceTable, 1)},
    {Content::kScoreTextSource, "score-ranks", "text.riskbreaker-rank.",
     std::span(&kScoreRankTable, 1)},
    {Content::kScoreTextSource, "score-records", "text.score.",
     kScoreRecordTables},
});

std::expected<void, std::string> ImportMenu(
    const std::filesystem::path& root, const Content::DataStore::Entry& entry,
    std::vector<TextContribution>& owners) {
  if (entry.form != "raw") {
    return std::unexpected(entry.path + ": expected raw program");
  }
  const auto source = ReadSource(root, entry.path);
  if (!source) return std::unexpected(source.error());
  const auto hash = HashOf(*source);
  for (const auto& section : kMenuSections) {
    if (entry.path != section.source) continue;
    auto strings = Content::JsonDocument::object();
    for (const auto& table : section.tables) {
      if (source->bytes.size() != entry.size ||
          source->bytes.size() < table.offset + table.bytes) {
        return std::unexpected(entry.path +
                               ": truncated or mismatched program");
      }
      auto fields = DecodeIndexedText(
          table, std::span(source->bytes).subspan(table.offset, table.bytes));
      if (!fields) return std::unexpected(fields.error());
      for (auto& item : fields->items()) {
        if (strings.contains(item.key())) {
          return std::unexpected(item.key() + ": duplicate menu role");
        }
        strings[item.key()] = std::move(item.value());
      }
    }
    owners.push_back({std::string(section.owner),
                      std::string(section.prefix),
                      {source->path, hash},
                      std::move(strings)});
  }
  return {};
}
}  // namespace

std::expected<void, std::string> ConvertMenuText(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  std::vector<TextContribution> owners;
  for (const auto& menu : Content::kMenuTextSources) {
    const auto entry = std::ranges::find(start->entries, menu.path,
                                         &Content::DataStore::Entry::path);
    if (entry != start->entries.end()) {
      if (auto imported = ImportMenu(root, *entry, owners); !imported) {
        return imported;
      }
    }
  }
  if (owners.empty()) return std::unexpected("menu text: no source programs");
  auto text = PrepareTextContributions(root, start->previous, owners, force);
  if (!text) return std::unexpected(text.error());
  const auto bytes = std::as_bytes(std::span(text->catalog_json));
  const auto base = Content::ParseNativeStrings(bytes);
  if (!base) return std::unexpected(base.error());
  const auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  const auto preview = Content::PreviewNativeTextAssets(**store, bytes);
  if (!preview) return std::unexpected(preview.error());
  for (const auto& menu : Content::kMenuTextSources) {
    if (!(*store)->Find(menu.path)) continue;
    if (auto valid = menu.validate(*base); !valid) {
      return valid;
    }
    if (auto valid = menu.validate(preview->catalog); !valid) {
      return valid;
    }
  }
  std::vector<OutputBytes> files;
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  if (files.empty()) return {};
  auto saved = PublishPreparedBatches(root, start->previous,
                                      std::span(&text->batch, 1), files);
  if (!saved) return std::unexpected(saved.error());
  return {};
}
}  // namespace VS::Extract
