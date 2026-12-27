#include "Extract/ItemConversion.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/ItemHelpText.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Content/StringTables.hpp"
#include "Content/WepModelFiles.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/IndexedText.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/TextContribution.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Content::ItemKind;
constexpr std::uint32_t kFirstMiscActionItem = 323;
// decomp: vs_mainMenu_miscItemToActionMap (src/MENU/MAINMENU.PRG/2D10.c:1571):
// the action each misc item uses, 0 for none.
constexpr std::array<std::uint8_t, 134> kMiscItemToActionMap{
    0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xF3, 0xF4, 0xF5, 0xF6,
    0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEF, 0xEE, 0xF0, 0xF2, 0xF7, 0xF8,
    0xF9, 0xFA, 0xFB, 0xFC, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xF1, 0x00, 0xFE,
    0xFD, 0xFB, 0xF4, 0xFE, 0xFB, 0xF6, 0xF3, 0xF3, 0xFC, 0xFD, 0xFF, 0xFB,
    0xF5, 0xFE, 0xFD, 0xFF, 0xFD, 0xFD, 0xFF, 0xFD, 0xFE, 0xFE, 0xFF, 0xFE,
    0xFC, 0xFF, 0xFD, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x00, 0x00, 0x00, 0x6E, 0x00, 0x00, 0x00, 0x72, 0x00, 0x00, 0x00,
    0x76, 0x00, 0x00, 0x00, 0x7A, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00,
    0x82, 0x00, 0x00, 0x00, 0x5E, 0x5F, 0x60, 0x57, 0x58, 0x5A, 0x5B, 0x4D,
    0x3C, 0x36, 0x3D, 0x37, 0x3E, 0x38, 0x3F, 0x39, 0x4B, 0x4C, 0x52, 0x53,
    0x55, 0x4F, 0x50, 0x5C, 0x5D, 0x3A, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47,
    0x48, 0x49,
};
constexpr std::string_view kSchema = "vs.item-import";
constexpr std::string_view kUntitled = "untitled";
constexpr std::string_view kOriginalNote{
    "Rows without a definition: unused (untitled) rows and the "
    "material names. Display names stay in ITEMNAME.BIN; the "
    "table's display_name column is a label only.",
};
constexpr std::string_view kNativeNote{
    "Native names are shared text references. Original name markup and "
    "terminator extents accompany every original byte, including unused "
    "rows, material names and suffix/padding. Offline preservation only.",
};

// Two blades share a name; the workshop tables already tell them apart by
// blade category, and the catalog uses the same ids.
struct IdOverride {
  std::uint32_t legacy_id;
  std::string_view id;
};
constexpr std::array kOverrides{
    IdOverride{46, "blade.footmans-mace.axe-mace"},
    IdOverride{65, "blade.footmans-mace.heavy-mace"},
};

std::string_view Prefix(ItemKind kind) {
  switch (kind) {
    case ItemKind::kHelm:
    case ItemKind::kBreastArmor:
    case ItemKind::kLeggings:
    case ItemKind::kGlove:
      return "armor";
    default:
      return Content::ItemKindName(kind);
  }
}

std::optional<std::string_view> OverrideOf(std::uint32_t legacy_id) {
  for (const auto& entry : kOverrides) {
    if (entry.legacy_id == legacy_id) return entry.id;
  }
  return std::nullopt;
}

Content::JsonDocument BaseProvenance(const ImportedItems& imported,
                                     std::string_view hash) {
  auto skipped = Content::JsonDocument::array();
  for (const auto& row : imported.skipped) {
    skipped.push_back(
        {{"legacy_id", row.legacy_id}, {"display_name", row.display_name}});
  }
  return {{"schema", kSchema},
          {"schema_version", 1},
          {"source", Content::kItemSource},
          {"source_sha256", hash},
          {"row_bytes", kItemNameBytes},
          {"definitions", imported.rows.size()},
          {"note", kOriginalNote},
          {"skipped_rows", std::move(skipped)}};
}

std::expected<std::vector<std::byte>, std::string> OriginalBytes(
    const Content::JsonDocument& json) {
  const Content::JsonMembers fields(json,
                                    std::string(Content::kItemImportPath));
  auto source =
      Content::JsonSourceOf(fields, Content::kItemImportPath, kSchema, 2);
  if (!source) return std::unexpected(source.error());
  auto stride = fields.Unsigned("row_bytes", kItemNameBytes);
  auto hex = fields.String("original_hex");
  if (source->source != Content::kItemSource || !stride ||
      *stride != kItemNameBytes || !hex) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": incompatible original source");
  }
  auto bytes = source_bytes::Unhex(*hex);
  if (!bytes || bytes->size() % kItemNameBytes != 0 ||
      bytes->size() / kItemNameBytes > Content::kLegacyItemEnd ||
      Core::Sha256Hex(*bytes) != source->source_sha256) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": malformed original bytes or hash mismatch");
  }
  return std::move(*bytes);
}

std::expected<std::string, std::string> ReadText(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

std::expected<Content::ActionIds, std::string> ImportedActionIds(
    const std::filesystem::path& root) {
  if (std::filesystem::exists(root / Content::kActionsPath)) {
    const auto text = ReadText(root, Content::kActionsPath);
    if (!text) return std::unexpected(text.error());
    return Content::ReadActionIds(*text);
  }
  // A first extraction builds the item catalog for models before tables.
  const auto executable = ReadSource(root, Content::kActionSource);
  if (!executable) return std::unexpected(executable.error());
  const auto actions = DecodeDiscActions(*executable);
  if (!actions) return std::unexpected(actions.error());
  Content::ActionIds ids;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    ids[i] = actions->definitions.actions[i].id;
  }
  return ids;
}

std::expected<void, std::string> BindImportedActions(
    const std::filesystem::path& root, ImportedItems& imported) {
  std::optional<Content::ActionIds> ids;
  for (auto& row : imported.rows) {
    auto& item = row.definition;
    if (!item.legacy_id) continue;
    const auto code = ImportedItemAction(*item.legacy_id);
    if (!code) continue;
    if (!ids) {
      auto read = ImportedActionIds(root);
      if (!read) return std::unexpected(read.error());
      ids = std::move(*read);
    }
    item.use_action = ids->at(*code);
    if (item.use_action.empty()) {
      return std::unexpected(
          std::format("item '{}': no action identity for import number {}",
                      item.id, *code));
    }
  }
  return {};
}

std::expected<void, std::string> BindImportedModels(
    const std::filesystem::path& root, const RunStart& run,
    ImportedItems& imported) {
  auto workshop = ReadWorkshopModels(root, run.entries);
  if (!workshop) return std::unexpected(workshop.error());
  if (workshop->empty()) return {};
  std::map<std::string_view, std::string_view> models;
  for (const auto& output : run.previous.outputs) {
    if (output.converter != Content::kWepModelConverterName ||
        !output.alias_of.empty())
      continue;
    if (!models.emplace(output.source, output.id).second) {
      return std::unexpected("multiple weapon models for " + output.source);
    }
  }
  for (const auto& result : *workshop) {
    const auto row = std::ranges::find_if(imported.rows, [&](const auto& item) {
      return item.definition.legacy_id == result.item;
    });
    const auto model = models.find(result.weapon);
    if (row == imported.rows.end() || model == models.end()) {
      return std::unexpected(std::format(
          "item {}: cannot bind {} to a registered model; convert models first",
          result.item, result.weapon));
    }
    row->definition.model = model->second;
  }
  return {};
}

std::optional<std::size_t> HelpEntry(std::uint32_t item) {
  namespace names = Content::text::itemname_bin::index;
  namespace help = Content::text::itemhelp_bin::index;
  constexpr std::array ranges{
      std::array<std::uint32_t, 3>{names::kBattleKnife, names::kArbalest,
                                   help::kBattleKnifeDesc},
      std::array<std::uint32_t, 3>{names::kShortHilt, names::kSonicBullet,
                                   help::kLine90},
      std::array<std::uint32_t, 3>{names::kRoodNecklace, names::kMarlenesRing,
                                   help::kRoodNecklace},
      std::array<std::uint32_t, 3>{names::kTalosFeldspar, names::kWhiteQueen,
                                   help::kGemFeldspar},
      std::array<std::uint32_t, 3>{names::kCureRoot, names::kMandrakeSigil,
                                   help::kCureRootDesc}};
  for (const auto& [first, last, entry] : ranges) {
    if (item >= first && item <= last) return entry + item - first;
  }
  return std::nullopt;
}

std::string Placeholder(std::uint32_t legacy) {
  const auto kind = Content::LegacyItemKind(legacy);
  return std::format("text.equipment.placeholder.{}.slot-{:03}",
                     kind ? Content::ItemKindName(*kind) : "unused", legacy);
}

std::string OtherNameId(std::uint32_t number) {
  constexpr auto kWood = Content::text::itemname_bin::index::kWood;
  if (number == 0) return "text.equipment.name.empty";
  if (number >= kWood && number - kWood < Content::kMaterialTextIds.size()) {
    return std::string(Content::kMaterialTextIds.at(number - kWood));
  }
  return Placeholder(number) + ".name";
}

// The unassigned slots are not inventory definitions. Preserve every named
// placeholder and material separately; all-zero fixture slots have no text.
std::expected<Content::JsonDocument, std::string> OtherNames(
    std::span<const std::byte> bytes, const ImportedItems& imported) {
  auto strings = Content::JsonDocument::object();
  const auto read =
      [&](std::uint32_t legacy) -> std::expected<void, std::string> {
    const auto slot = bytes.subspan(legacy * kItemNameBytes, kItemNameBytes);
    if (std::ranges::all_of(slot,
                            [](std::byte b) { return b == std::byte{}; })) {
      return {};
    }
    const auto id = OtherNameId(legacy);
    const auto decoded = Content::DecodeGameText(slot, id);
    if (!decoded) return std::unexpected(decoded.error());
    strings[id] = decoded->markup;
    return {};
  };
  if (!bytes.empty()) {
    if (auto first = read(0); !first) {
      return std::unexpected(first.error());
    }
  }
  for (const auto& row : imported.skipped) {
    if (auto named = read(row.legacy_id); !named) {
      return std::unexpected(named.error());
    }
  }
  return strings;
}

// Complete ITEMHELP's source order without duplicating item-owned fields.
// The sort pairs and prestige tiers are defined by the same families their
// readers use, not by the text of the first record in each group.
std::expected<Content::JsonDocument, std::string> OtherHelp(
    std::span<const std::byte> bytes, const ImportedItems& imported) {
  namespace field = Content::text::itemhelp_bin::index;
  constexpr std::size_t kCount = field::kCannotUse + 1;
  std::array<std::string, kCount> keys;
  for (const auto& row : imported.rows) {
    if (row.definition.legacy_id) {
      if (const auto index = HelpEntry(*row.definition.legacy_id)) {
        keys.at(*index) = row.definition.help;
      }
    }
  }
  for (const auto& row : imported.skipped) {
    if (const auto index = HelpEntry(row.legacy_id)) {
      keys.at(*index) = Placeholder(row.legacy_id) + ".help";
    }
  }
  // Unused gem and sigil slots extend past the last named entries.
  for (std::size_t i = field::kGemFeldspar; i < field::kWarriorEquipment; ++i) {
    if (!keys.at(i).empty()) continue;
    keys.at(i) = std::format("text.equipment.reserved.{}.slot-{:03}",
                             i < field::kCureRootDesc ? "gem" : "sigil", i);
  }
  keys.at(field::kWarriorEquipment - 1) = Content::kNoEquipmentPrefix;
  const auto put = [&](std::size_t first, const auto& fields) {
    for (const auto& id : fields) keys.at(first++) = id;
  };
  put(field::kWarriorEquipment, Content::kEquipmentPrefixes);
  put(field::kWeaponBasePrestige, Content::kWeaponBaseTitles);
  put(field::kArmorBasePrestige, Content::kArmorBaseTitles);
  put(field::kDagger, Content::kWeaponTypeLabels);
  put(field::kBlunt, Content::kAttackTypeLabels);
  put(field::kOneHanded, Content::kWeaponHandLabels);
  put(field::kDamagePointsDesc, Content::kEquipmentStatHelp);
  std::size_t sort = field::kSortMenu;
  for (const auto& pair : Content::ItemSortText()) {
    keys.at(sort++) = pair.name;
    keys.at(sort++) = pair.help;
  }
  put(field::kConfirmYes, Content::kItemConfirmations);
  const auto prestige = [&](std::size_t first, const auto& titles) {
    for (const auto& pair : titles) {
      put(first, pair);
      first += pair.size();
    }
  };
  prestige(field::kWeaponPrestige, Content::WeaponPrestigeTitles());
  prestige(field::kArmorPrestige, Content::ArmorPrestigeTitles());
  put(field::kShortGrip, Content::kGripDescriptions);
  put(field::kArmorCategory, Content::kArmorTypeLabels);
  put(field::kNoItemsInCategory, Content::kItemDetailIds);
  std::array<std::string_view, kCount> ids;
  std::ranges::copy(keys, ids.begin());
  auto decoded = DecodeIndexedText(
      {0, bytes.size(), ids, Content::kEquipmentRoles}, bytes);
  if (!decoded) return std::unexpected(decoded.error());
  auto strings = Content::JsonDocument::object();
  for (const auto& [id, value] : decoded->items()) {
    if (id.starts_with("text.equipment.")) strings[id] = value;
  }
  return strings;
}

std::expected<Content::JsonDocument, std::string> BindItemHelp(
    std::span<const std::byte> bytes, ImportedItems& imported) {
  constexpr std::size_t kHalfword = 2;
  if (bytes.size() < kHalfword) {
    return std::unexpected("ITEMHELP.BIN: missing offset table");
  }
  const auto count = source_bytes::Read(bytes, 0, kHalfword);
  if (count == 0 || count > bytes.size() / kHalfword) {
    return std::unexpected("ITEMHELP.BIN: invalid offset table size");
  }
  std::vector<std::size_t> offsets;
  for (std::size_t i = 0; i < count; ++i) {
    const auto at =
        kHalfword * source_bytes::Read(bytes, i * kHalfword, kHalfword);
    if (at >= bytes.size() || (!offsets.empty() && at <= offsets.back())) {
      return std::unexpected(
          std::format("ITEMHELP.BIN: invalid offset at entry {}", i));
    }
    offsets.push_back(at);
  }
  offsets.push_back(bytes.size());
  auto strings = Content::JsonDocument::object();
  auto entries = Content::JsonDocument::array();
  for (auto& row : imported.rows) {
    auto& item = row.definition;
    if (!item.legacy_id) continue;
    const auto entry = HelpEntry(*item.legacy_id);
    if (!entry) continue;
    item.help = std::format("text.item.{}.help", item.id);
    if (*entry >= count) {
      return std::unexpected(
          std::format("{}: missing ITEMHELP.BIN entry {}", item.help, *entry));
    }
    const auto begin = offsets.at(*entry);
    const auto slot = bytes.subspan(begin, offsets.at(*entry + 1) - begin);
    const auto decoded = Content::DecodeGameText(slot, item.help);
    if (!decoded) return std::unexpected(decoded.error());
    const auto encoded = Content::EncodeGameText(*decoded, item.help);
    if (!encoded) return std::unexpected(encoded.error());
    if (!std::ranges::equal(*encoded, slot.first(decoded->consumed))) {
      return std::unexpected(item.help +
                             ": original help failed exact reconstruction");
    }
    strings[item.help] = decoded->markup;
    entries.push_back({{"entry", *entry},
                       {"help", item.help},
                       {"consumed", decoded->consumed}});
  }
  imported.provenance["help"] = {{"source", Content::kItemHelpSource},
                                 {"source_sha256", Core::Sha256Hex(bytes)},
                                 {"original_hex", source_bytes::Hex(bytes)},
                                 {"entries", std::move(entries)}};
  return strings;
}

std::expected<void, std::string> ValidateBaseActions(
    const std::filesystem::path& root, const Content::ItemCatalog& items) {
  const auto definitions = items.Definitions();
  if (std::ranges::none_of(definitions, [](const auto& item) {
        return !item.use_action.empty();
      })) {
    return {};
  }
  std::set<std::string> ids;
  if (std::filesystem::exists(root / Content::kActionsPath)) {
    const auto text = ReadText(root, Content::kActionsPath);
    if (!text) return std::unexpected(text.error());
    auto rows = Content::ReadTable(Content::ActionsSpec(), *text,
                                   Content::kActionsPath);
    if (!rows) return std::unexpected(rows.error());
    for (auto& row : *rows) ids.insert(std::move(row.cells.front()));
  } else {
    const auto original = ImportedActionIds(root);
    if (!original) return std::unexpected(original.error());
    ids.insert(original->begin(), original->end());
  }
  for (const auto& item : definitions) {
    if (!item.use_action.empty() && !ids.contains(item.use_action)) {
      return std::unexpected(
          std::format("{}: item '{}': use_action '{}' names no base action",
                      Content::kItemTablePath, item.id, item.use_action));
    }
  }
  return {};
}

std::expected<std::string, std::string> MigrateTable(
    std::string text, const ImportedItems& imported,
    std::uint32_t previous_version) {
  auto csv = Content::ParseCsv(text, Content::kItemTablePath);
  if (!csv) return std::unexpected(csv.error());
  if (csv->empty()) {
    return std::unexpected(std::string(Content::kItemTablePath) +
                           ": missing CSV header");
  }
  auto& header = csv->front().fields;
  const bool upgrade_names = previous_version < 3;
  const auto name = std::ranges::find(header, "name");
  const auto name_at = static_cast<std::size_t>(name - header.begin());
  bool changed = name == header.end() && upgrade_names;
  if (changed) {
    for (auto& record : *csv) record.fields.emplace_back();
    header.back() = "name";
  }
  const auto add_column =
      [&](std::string_view column,
          std::uint32_t since) -> std::optional<std::size_t> {
    if (previous_version >= since ||
        std::ranges::find(header, column) != header.end()) {
      return std::nullopt;
    }
    for (auto& record : *csv) record.fields.emplace_back();
    header.back() = column;
    changed = true;
    return header.size() - 1;
  };
  const auto action_at = add_column("use_action", 4);
  const auto help_at = add_column("help", 5);
  const auto model_at = add_column("model", 6);
  std::vector<std::vector<std::string>> records;
  for (auto& record : *csv) records.push_back(std::move(record.fields));
  if (changed) text = Content::FormatCsv(records);
  auto rows = Content::ReadTable(Content::ItemTableSpec(), text,
                                 Content::kItemTablePath);
  if (!rows) return std::unexpected(rows.error());
  if (upgrade_names || action_at || help_at || model_at) {
    for (std::size_t index = 0; index < rows->size(); ++index) {
      auto& cells = records[index + 1];
      const auto& row = (*rows)[index];
      if (row.cells[1].empty()) continue;
      const auto legacy = static_cast<std::uint32_t>(row.values[1]);
      const auto original = std::ranges::find_if(
          imported.rows, [legacy](const Content::ItemRow& item) {
            return item.definition.legacy_id == legacy;
          });
      if (original != imported.rows.end()) {
        if (upgrade_names && cells.at(name_at).empty()) {
          cells.at(name_at) = original->definition.name;
          changed = true;
        }
        if (action_at) cells.at(*action_at) = original->definition.use_action;
        if (help_at) cells.at(*help_at) = original->definition.help;
        if (model_at) cells.at(*model_at) = original->definition.model;
      }
    }
  }
  if (changed) text = Content::FormatCsv(records);
  return text;
}

std::expected<std::string, std::string> PreserveProvenance(
    const std::filesystem::path& root, const ImportedItems& imported) {
  auto text = ReadText(root, Content::kItemImportPath);
  if (!text) return std::unexpected(text.error());
  auto json = Content::ParseJsonText(std::as_bytes(std::span(*text)),
                                     Content::kItemImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers fields(*json,
                                    std::string(Content::kItemImportPath));
  auto version = fields.Integer("schema_version", 1, 2);
  if (!version) return std::unexpected(version.error());
  auto source = Content::JsonSourceOf(fields, Content::kItemImportPath, kSchema,
                                      static_cast<std::uint32_t>(*version));
  if (!source) return std::unexpected(source.error());
  if (source->source != Content::kItemSource ||
      source->source_sha256 != imported.provenance.at("source_sha256")
                                   .get_ref<const std::string&>()) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": original source changed; refusing migration");
  }
  const auto* old_help = fields.Find("help");
  const bool has_help = imported.provenance.contains("help");
  if (old_help && (!has_help || *old_help != imported.provenance.at("help"))) {
    return std::unexpected(fields.Where("help") +
                           ": original help changed; refusing migration");
  }
  if (*version == 2) {
    auto checked = ParseItemProvenance(std::as_bytes(std::span(*text)));
    if (!checked) return std::unexpected(checked.error());
    if (!has_help || old_help) return text;
    (*json)["help"] = imported.provenance.at("help");
    return Content::FormatJsonText(*json) + "\n";
  }
  auto stride = fields.Unsigned("row_bytes", kItemNameBytes);
  auto count = fields.Unsigned("definitions", Content::kLegacyItemEnd);
  if (!stride || *stride != kItemNameBytes || !count ||
      *count != imported.rows.size()) {
    return std::unexpected(
        std::string(Content::kItemImportPath) +
        ": inconsistent original extent/count; refusing migration");
  }
  for (const auto key : {"original_hex", "names"}) {
    if (const auto* old = fields.Find(key);
        old != nullptr && *old != imported.provenance.at(key)) {
      return std::unexpected(fields.Where(key) +
                             ": conflicts with original; refusing migration");
    }
    (*json)[key] = imported.provenance.at(key);
  }
  (*json)["schema_version"] = 2;
  if (has_help) (*json)["help"] = imported.provenance.at("help");
  if (const auto* note = fields.Find("note");
      note != nullptr && note->is_string() &&
      note->get_ref<const std::string&>() == kOriginalNote) {
    (*json)["note"] = kNativeNote;
  }
  return Content::FormatJsonText(*json) + "\n";
}

std::expected<void, std::string> AddChangedFile(
    std::vector<Content::ImageFile>& files, const std::filesystem::path& root,
    std::string_view path, std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  if (std::filesystem::exists(root / Platform::Utf8Path(path))) {
    auto old = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!old) return std::unexpected(old.error());
    if (std::ranges::equal(*old, bytes)) return {};
  }
  files.push_back({std::string(path), {bytes.begin(), bytes.end()}});
  return {};
}

struct PreparedItems {
  std::string table;
  std::vector<Content::ImageFile> files;
};

std::expected<PreparedItems, std::string> PrepareItems(
    const std::filesystem::path& root, const ImportedItems& imported,
    bool force, std::uint32_t previous_version) {
  PreparedItems prepared{Content::FormatItems(imported.rows), {}};
  if (!force && std::filesystem::exists(root / Content::kItemTablePath)) {
    auto existing = ReadText(root, Content::kItemTablePath);
    if (!existing) return std::unexpected(existing.error());
    auto table = MigrateTable(std::move(*existing), imported, previous_version);
    if (!table) return std::unexpected(table.error());
    prepared.table = std::move(*table);
  }
  auto provenance = Content::FormatJsonText(imported.provenance) + "\n";
  if (!force && std::filesystem::exists(root / Content::kItemImportPath)) {
    auto preserved = PreserveProvenance(root, imported);
    if (!preserved) return std::unexpected(preserved.error());
    provenance = std::move(*preserved);
  }
  const std::array texts{
      std::pair{Content::kItemTablePath, prepared.table},
      std::pair{Content::kItemImportPath, std::move(provenance)}};
  for (const auto& [path, text] : texts) {
    if (auto added = AddChangedFile(prepared.files, root, path, text); !added) {
      return std::unexpected(added.error());
    }
  }
  if (force || previous_version < Content::kItemConverterVersion ||
      !std::filesystem::exists(root / Content::kItemSchemaPath)) {
    auto added =
        AddChangedFile(prepared.files, root, Content::kItemSchemaPath,
                       Content::FormatTableSchema(Content::ItemTableSpec()));
    if (!added) return std::unexpected(added.error());
  }
  return prepared;
}

std::expected<void, std::string> ValidatePreparedText(
    const std::filesystem::path& root, const PreparedItems& items,
    const PreparedTextContribution& text, bool equipment) {
  auto resources = Content::DataStore::LoadResources(root);
  if (!resources) return std::unexpected(resources.error());
  auto assets = Content::PreviewNativeTextAssets(
      **resources, std::as_bytes(std::span(text.catalog_json)));
  if (!assets) return std::unexpected(assets.error());
  if (equipment) {
    auto base = Content::ParseNativeStrings(
        std::as_bytes(std::span(text.catalog_json)));
    if (!base) return std::unexpected(base.error());
    if (auto valid = Content::ValidateEquipmentText(*base); !valid)
      return valid;
    if (auto valid = Content::ValidateEquipmentText(assets->catalog); !valid)
      return valid;
  }
  auto rows = Content::ReadTable(Content::ItemTableSpec(), items.table,
                                 Content::kItemTablePath);
  if (!rows) return std::unexpected(rows.error());
  return Content::ValidateItemTextReferences(*rows, &assets->catalog);
}
}  // namespace

std::optional<std::uint8_t> ImportedItemAction(std::uint32_t legacy_item) {
  if (legacy_item < kFirstMiscActionItem) return std::nullopt;
  const auto index = legacy_item - kFirstMiscActionItem;
  if (index >= kMiscItemToActionMap.size()) return std::nullopt;
  const auto code = kMiscItemToActionMap.at(index);
  return code == 0 ? std::nullopt : std::optional{code};
}

std::expected<ImportedItems, std::string> ImportItemNames(
    std::span<const std::string> names) {
  ImportedItems imported;
  std::map<std::string, std::uint32_t, std::less<>> seen;
  for (std::uint32_t legacy = 1; legacy < names.size(); ++legacy) {
    const auto& name = names[legacy];
    const auto kind = Content::LegacyItemKind(legacy);
    if (!kind || name.empty() || name == kUntitled) {
      imported.skipped.push_back({legacy, name});
      continue;
    }
    std::string id;
    if (const auto fixed = OverrideOf(legacy)) {
      id = *fixed;
    } else {
      auto slug = SemanticSlug(name);
      if (!slug) {
        return std::unexpected(
            std::format("item {} '{}': {}", legacy, name, slug.error()));
      }
      id = std::format("{}.{}", Prefix(*kind), *slug);
    }
    if (const auto [found, added] = seen.emplace(id, legacy); !added) {
      return std::unexpected(
          std::format("items {} and {} both propose id {}; add an explicit "
                      "override",
                      found->second, legacy, id));
    }
    const auto text_id = std::format("text.item.{}.name", id);
    imported.rows.push_back({.definition = {.id = std::move(id),
                                            .legacy_id = legacy,
                                            .kind = *kind,
                                            .name = text_id},
                             .display_name = name});
  }
  std::vector<Content::ItemDefinition> definitions;
  definitions.reserve(imported.rows.size());
  for (const auto& row : imported.rows) {
    definitions.push_back(row.definition);
  }
  if (auto checked = Content::ItemCatalog::Create(std::move(definitions));
      !checked) {
    return std::unexpected(checked.error());
  }
  return imported;
}

std::expected<ImportedItems, std::string> DecodeItemNames(
    std::span<const std::byte> bytes) {
  if (bytes.size() % kItemNameBytes != 0 ||
      bytes.size() / kItemNameBytes > Content::kLegacyItemEnd) {
    return std::unexpected(std::format(
        "{}: expected at most {} names of {} bytes", Content::kItemSource,
        Content::kLegacyItemEnd, kItemNameBytes));
  }
  std::vector<std::string> names;
  for (std::size_t at = 0; at < bytes.size(); at += kItemNameBytes) {
    auto name = DecodeAssetName(bytes.subspan(at, kItemNameBytes));
    if (!name) {
      return std::unexpected(std::format("{} item {}: {}", Content::kItemSource,
                                         at / kItemNameBytes, name.error()));
    }
    names.push_back(std::move(*name));
  }
  auto imported = ImportItemNames(names);
  if (!imported) return std::unexpected(imported.error());
  auto other_names = OtherNames(bytes, *imported);
  if (!other_names) return std::unexpected(other_names.error());
  imported->other_names = std::move(*other_names);
  imported->provenance = BaseProvenance(*imported, Core::Sha256Hex(bytes));
  imported->provenance["schema_version"] = 2;
  imported->provenance["note"] = kNativeNote;
  imported->provenance["original_hex"] = source_bytes::Hex(bytes);
  auto originals = Content::JsonDocument::array();
  for (const auto& row : imported->rows) {
    if (!row.definition.legacy_id) {
      return std::unexpected("imported item is missing its original number");
    }
    const auto legacy = *row.definition.legacy_id;
    const auto context =
        std::format("{} item {}", Content::kItemSource, legacy);
    auto decoded = Content::DecodeGameText(
        bytes.subspan(legacy * kItemNameBytes, kItemNameBytes), context);
    if (!decoded) return std::unexpected(decoded.error());
    if (auto native = Content::ParseNativeText(decoded->markup, context);
        !native) {
      return std::unexpected(native.error());
    }
    imported->strings[row.definition.name] = decoded->markup;
    originals.push_back({{"legacy_id", legacy},
                         {"id", row.definition.id},
                         {"name", row.definition.name},
                         {"markup", decoded->markup},
                         {"consumed", decoded->consumed}});
  }
  imported->provenance["names"] = std::move(originals);
  return imported;
}

std::string FormatItemProvenance(const ImportedItems& imported,
                                 std::string_view source_sha256) {
  auto provenance = imported.provenance.empty()
                        ? BaseProvenance(imported, source_sha256)
                        : imported.provenance;
  provenance["source_sha256"] = source_sha256;
  return Content::FormatJsonText(provenance) + "\n";
}

std::expected<std::vector<std::byte>, std::string> ReconstructItemNames(
    const ImportedItems& imported) {
  auto bytes = OriginalBytes(imported.provenance);
  if (!bytes) return std::unexpected(bytes.error());
  auto original = DecodeItemNames(*bytes);
  if (!original) return std::unexpected(original.error());
  const Content::JsonMembers fields(imported.provenance,
                                    std::string(Content::kItemImportPath));
  auto names = fields.Get("names");
  auto count = fields.Unsigned("definitions", Content::kLegacyItemEnd);
  if (!names || **names != original->provenance.at("names") || !count ||
      *count != original->rows.size() ||
      Content::FormatItems(imported.rows) !=
          Content::FormatItems(original->rows) ||
      imported.strings != original->strings ||
      imported.other_names != original->other_names) {
    return std::unexpected(
        std::string(Content::kItemImportPath) +
        ": original definitions/text/extents do not match provenance");
  }
  // Re-encode every consumed prefix, including material and unused slots.
  // Bytes after the terminator and entirely zero records are provenance.
  std::array<std::string_view, Content::kLegacyItemEnd> labels{};
  for (const auto& row : original->rows) {
    if (row.definition.legacy_id) {
      labels.at(*row.definition.legacy_id) = row.definition.name;
    }
  }
  for (std::size_t at = 0; at < bytes->size(); at += kItemNameBytes) {
    auto slot = std::span(*bytes).subspan(at, kItemNameBytes);
    if (std::ranges::all_of(slot,
                            [](std::byte b) { return b == std::byte{}; })) {
      continue;
    }
    const auto legacy = static_cast<std::uint32_t>(at / kItemNameBytes);
    const auto label = labels.at(legacy);
    const auto id = label.empty() ? OtherNameId(legacy) : std::string(label);
    const auto& strings =
        label.empty() ? imported.other_names : imported.strings;
    const auto encoded = Content::EncodeGameText(
        strings.at(id).get_ref<const std::string&>(), id);
    if (!encoded) return std::unexpected(encoded.error());
    if (encoded->size() > slot.size()) {
      return std::unexpected(id + ": name exceeds its original slot");
    }
    std::ranges::copy(*encoded, slot.begin());
  }
  if (Core::Sha256Hex(*bytes) !=
      imported.provenance.at("source_sha256").get_ref<const std::string&>()) {
    return std::unexpected(
        "ITEMNAME.BIN: re-encoded names differ from the original");
  }
  return bytes;
}

std::expected<ImportedItems, std::string> ParseItemProvenance(
    std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, Content::kItemImportPath);
  if (!json) return std::unexpected(json.error());
  auto original = OriginalBytes(*json);
  if (!original) return std::unexpected(original.error());
  auto imported = DecodeItemNames(*original);
  if (!imported) return std::unexpected(imported.error());
  imported->provenance = std::move(*json);
  if (auto exact = ReconstructItemNames(*imported); !exact) {
    return std::unexpected(exact.error());
  }
  if (imported->provenance.contains("help")) {
    auto exact = ReconstructItemHelp(*imported);
    if (!exact) return std::unexpected(exact.error());
  }
  return imported;
}

std::expected<std::vector<std::byte>, std::string> ReconstructItemHelp(
    const ImportedItems& imported) {
  const Content::JsonMembers fields(imported.provenance,
                                    std::string(Content::kItemImportPath));
  const auto help = fields.Get("help");
  if (!help) return std::unexpected(help.error());
  const Content::JsonMembers original(**help, fields.Where("help"));
  const auto hex = original.String("original_hex");
  if (!hex) return std::unexpected(hex.error());
  auto bytes = source_bytes::Unhex(*hex);
  if (!bytes) return std::unexpected("ITEMHELP.BIN: malformed original bytes");
  ImportedItems decoded;
  decoded.rows = imported.rows;
  auto strings = BindItemHelp(*bytes, decoded);
  if (!strings) return std::unexpected(strings.error());
  if (strings->size() != source_bytes::Read(*bytes, 0, 2)) {
    auto extra = OtherHelp(*bytes, decoded);
    if (!extra) return std::unexpected(extra.error());
  }
  if (decoded.provenance.at("help") != **help) {
    return std::unexpected(
        "ITEMHELP.BIN: original help does not match provenance");
  }
  return std::move(*bytes);
}

std::expected<TableConversionReport, std::string> ConvertDiscItems(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto entry = std::ranges::find(start->entries, Content::kItemSource,
                                       &Content::DataStore::Entry::path);
  if (entry == start->entries.end()) return TableConversionReport{};
  if (entry->form != "raw") {
    return std::unexpected("item import requires raw MENU/ITEMNAME.BIN");
  }
  const auto source_size = entry->size;
  const auto version =
      start->previous.converters.find(Content::kItemConverterName);
  const auto previous_version = version == start->previous.converters.end()
                                    ? Content::kItemConverterVersion
                                    : version->second;
  if (previous_version < 1 ||
      previous_version > Content::kItemConverterVersion) {
    return std::unexpected("unsupported item table version for migration");
  }
  auto source = ReadSource(root, Content::kItemSource);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() != source_size) {
    return std::unexpected(
        "MENU/ITEMNAME.BIN physical size differs from files.tsv");
  }
  auto imported = DecodeItemNames(source->bytes);
  if (!imported) return std::unexpected(imported.error());
  auto exact = ReconstructItemNames(*imported);
  if (!exact || *exact != source->bytes) {
    return std::unexpected(exact ? "item names: round trip mismatch"
                                 : exact.error());
  }
  Content::ConversionOutput output{
      .id = std::string(Content::kItemOutputId),
      .source = source->path,
      .source_sha256 = HashOf(*source),
      .converter = std::string(Content::kItemConverterName),
      .files = {std::string(Content::kItemTablePath),
                std::string(Content::kItemSchemaPath),
                std::string(Content::kItemImportPath)},
      .dependencies = {},
      .note =
          "Semantic item definitions with native text names and optional "
          "original aliases. Every ITEMNAME.BIN byte is preserved offline; "
          "shared native text has one physical owner.",
      .alias_of = {}};
  if (auto owned =
          CheckAuthoringOwnership(start->previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  std::vector<TextContribution> contributions{
      {"items",
       "text.item.",
       {source->path, output.source_sha256},
       imported->strings}};
  if (!imported->other_names.empty()) {
    contributions.push_back({"equipment-names",
                             "text.equipment.",
                             {source->path, output.source_sha256},
                             std::move(imported->other_names)});
  }
  const auto help_entry =
      std::ranges::find(start->entries, Content::kItemHelpSource,
                        &Content::DataStore::Entry::path);
  bool equipment = false;
  if (help_entry != start->entries.end()) {
    auto help = ReadSource(root, Content::kItemHelpSource);
    if (!help) return std::unexpected(help.error());
    if (help_entry->form != "raw" || help->bytes.size() != help_entry->size) {
      return std::unexpected(
          "ITEMHELP.BIN: expected raw bytes matching files.tsv");
    }
    auto strings = BindItemHelp(help->bytes, *imported);
    if (!strings) return std::unexpected(strings.error());
    if (strings->size() != source_bytes::Read(help->bytes, 0, 2)) {
      auto extra = OtherHelp(help->bytes, *imported);
      if (!extra) return std::unexpected(extra.error());
      equipment = true;
      contributions.push_back({"equipment-help",
                               "text.equipment.",
                               {help->path, HashOf(*help)},
                               std::move(*extra),
                               {{source->path, output.source_sha256}}});
    }
    contributions.push_back({"item-help",
                             "text.item.",
                             {help->path, HashOf(*help)},
                             std::move(*strings),
                             {{source->path, output.source_sha256}}});
  }
  const bool replace =
      force || !std::filesystem::exists(root / Content::kItemTablePath);
  if (replace || previous_version < 4) {
    auto bound = BindImportedActions(root, *imported);
    if (!bound) return std::unexpected(bound.error());
  }
  if (replace || previous_version < 6) {
    auto bound = BindImportedModels(root, *start, *imported);
    if (!bound) return std::unexpected(bound.error());
  }
  auto items = PrepareItems(root, *imported, force, previous_version);
  if (!items) return std::unexpected(items.error());
  const auto checked = Content::ParseItems(items->table);
  if (!checked) return std::unexpected(checked.error());
  if (!replace) {
    if (auto valid = ValidateBaseActions(root, *checked); !valid) {
      return std::unexpected(valid.error());
    }
  }
  if (auto valid = checked->WithModels(start->previous); !valid) {
    return std::unexpected(valid.error());
  }
  // Force applies only to items, never to the shared font/save contributor.
  if (auto save = ConvertSaveText(root, false); !save) {
    return std::unexpected(save.error());
  }
  start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto text =
      PrepareTextContributions(root, start->previous, contributions, force);
  if (!text) return std::unexpected(text.error());
  if (auto valid = ValidatePreparedText(root, *items, *text, equipment);
      !valid) {
    return std::unexpected(valid.error());
  }
  auto batch = StartBatch(start->previous, Content::kItemConverterName,
                          Content::kItemConverterVersion, force);
  auto recorded =
      RecordAuthoringOutput(start->previous, root, batch, output, force);
  if (!recorded) return std::unexpected(recorded.error());
  for (auto& file : items->files) text->files.push_back(std::move(file));
  if (text->files.empty() && !*recorded) {
    return TableConversionReport{.unchanged = 1};
  }
  std::vector<OutputBytes> files;
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  const std::array batches{batch, text->batch};
  auto published =
      PublishPreparedBatches(root, start->previous, batches, files);
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}

std::expected<ItemTable, std::string> ReadItemTable(
    const std::filesystem::path& root) {
  const std::filesystem::path path =
      root / Platform::Utf8Path(Content::kItemTablePath);
  std::error_code error;
  const bool exists = std::filesystem::exists(path, error);
  if (error) {
    return std::unexpected(
        std::format("{}: {}", Platform::PathText(path), error.message()));
  }
  if (!exists) return nullptr;
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  auto items = Content::ParseItems(std::string_view(
      reinterpret_cast<const char*>(bytes->data()), bytes->size()));
  if (!items) {
    return std::unexpected(
        std::format("{}: {}", Content::kItemTablePath, items.error()));
  }
  return std::make_shared<const Content::ItemCatalog>(*std::move(items));
}

}  // namespace VS::Extract
