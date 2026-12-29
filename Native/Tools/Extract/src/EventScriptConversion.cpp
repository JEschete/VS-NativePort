#include "Extract/EventScriptConversion.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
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
#include "Content/ActionCategoryCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Content/DialogText.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/TextFile.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Log.hpp"
#include "Extract/EventTextRoles.hpp"
#include "Extract/NamedSources.hpp"
#include "Extract/TextContribution.hpp"
#include "Extract/VariableFontConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kEventPrefix = "EVENT/";
constexpr std::string_view kEventExtension = ".EVT";
constexpr std::size_t kEventDigits = 4;

bool AllZero(std::span<const std::byte> bytes) {
  return std::ranges::all_of(
      bytes, [](std::byte value) { return value == std::byte{0}; });
}

std::span<const std::byte> TextBytes(const std::string& text) {
  return std::as_bytes(std::span(text));
}

std::expected<std::unique_ptr<const Content::ActionCatalog>, std::string>
EventActions(const std::filesystem::path& root,
             const Content::ConversionManifest& manifest) {
  if (!manifest.Find(Content::kActionOutputId)) return nullptr;
  const auto read = [&root](std::string_view file) {
    return Content::ReadTextFile(root / Platform::Utf8Path(file));
  };
  const auto category_csv = read(Content::kActionCategoriesPath);
  if (!category_csv) return std::unexpected(category_csv.error());
  const auto categories = Content::ParseActionCategoryCatalog(*category_csv);
  if (!categories) return std::unexpected(categories.error());
  const auto actions = read(Content::kActionsPath);
  if (!actions) return std::unexpected(actions.error());
  const auto hits = read(Content::kActionHitsPath);
  if (!hits) return std::unexpected(hits.error());
  auto catalog = Content::ParseActionCatalog(*actions, *hits, *categories);
  if (!catalog) return std::unexpected(catalog.error());
  return std::make_unique<const Content::ActionCatalog>(std::move(*catalog));
}

// The document must reload as the script it was written from.
std::expected<void, std::string> CheckReload(
    const Content::EventDocument& document, std::string_view where,
    const Content::RoomReferences* references,
    const Content::ActionCatalog* actions = nullptr) {
  const std::string text =
      Content::FormatEventDocument(document, references, actions);
  auto reloaded =
      Content::ParseEventDocument(TextBytes(text), where, references, actions);
  if (!reloaded) return std::unexpected(reloaded.error());
  if (reloaded->id != document.id || reloaded->script != document.script) {
    return std::unexpected(
        std::format("{}: the document does not reload as written", where));
  }
  if (auto valid = Content::ValidateEventScript(reloaded->script, where);
      !valid) {
    return std::unexpected(valid.error());
  }
  return {};
}

// The files one output writes: the document and the offline import.
struct EventFiles {
  std::string document;
  std::string import;
};

EventFiles FilesOf(const ConvertedEvent& event,
                   const Content::RoomReferences& references,
                   const Content::ActionCatalog* actions) {
  return {Content::FormatEventDocument(event.document, &references, actions),
          Content::FormatEventImport(event.document.id, event.import)};
}

using EventTexts = std::vector<std::pair<std::string, std::string>>;

bool HasMetadata(const Content::JsonDocument& json) {
  if (!json.is_structured()) return false;
  if (json.contains(Content::kDisplayName)) return true;
  for (const auto& value : json) {
    if (HasMetadata(value)) return true;
  }
  return false;
}

std::string EditConflict(std::string_view path) {
  return std::format(
      "{}: conversion would replace authored edits; preserve "
      "the edits or explicitly use --force",
      path);
}

bool Missing(const std::filesystem::path& path) {
  std::error_code error;
  return !std::filesystem::exists(path, error) && !error;
}

// Whether writing `texts` under `root` loses no authored edit: every file
// already holds its text, except that the event document may spell the same
// `document` differently (a number an earlier converter wrote where this one
// writes an id) and the schema is the converter's own.
bool Unedited(const std::filesystem::path& root, const EventTexts& texts,
              std::string_view id, const Content::RoomReferences& references,
              const Content::ActionCatalog* actions) {
  const std::string path = Content::EventPath(id);
  return std::ranges::all_of(texts, [&](const auto& file) {
    if (file.first == Content::kEventScriptSchemaPath) return true;
    const auto target = root / Platform::Utf8Path(file.first);
    if (Missing(target)) return true;
    const auto bytes = ReadFileBytes(target);
    if (!bytes) return false;
    if (std::ranges::equal(*bytes, TextBytes(file.second))) return true;
    const auto json = Content::ParseJsonText(*bytes, file.first);
    if (!json) return false;
    if (file.first == Content::EventImportPath(id)) {
      if (HasMetadata(*json)) return false;
      const auto read = Content::ParseEventImport(*bytes, id, file.first);
      const auto fresh =
          Content::ParseEventImport(TextBytes(file.second), id, file.first);
      return read && fresh && *read == *fresh;
    }
    if (file.first != path || !json->contains("script") ||
        HasMetadata(json->at("script"))) {
      return false;
    }
    const auto read =
        Content::ParseEventDocument(*bytes, path, &references, actions);
    const auto fresh = Content::ParseEventDocument(TextBytes(file.second), path,
                                                   &references, actions);
    return read && fresh && read->id == fresh->id &&
           read->origin == fresh->origin && read->script == fresh->script;
  });
}

// A v6 document may have edited inline text. Accept only its original table
// and indexing; prove all other fields, including author metadata and the
// unpatched import, are replaceable before upgrading.
using InlineDialog = std::vector<std::string>;

std::expected<InlineDialog, std::string> ReadInlineDialog(
    const std::filesystem::path& root, const ConvertedEvent& event,
    std::span<const std::string_view> roles,
    const Content::RoomReferences& references,
    const Content::ActionCatalog* actions) {
  const auto& document = event.document;
  const std::string path = Content::EventPath(document.id);
  const auto target = root / Platform::Utf8Path(path);
  if (Missing(target)) return InlineDialog{};
  const auto bytes = ReadFileBytes(target);
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  if (!json->contains("script") || !json->at("script").contains("text")) {
    return std::unexpected(path + ": missing dialog table");
  }
  auto& lines = json->at("script").at("text");
  if (lines.is_array() && !lines.empty() && !lines.front().contains("markup")) {
    // A migrated script can add or reorder references without changing
    // which roles the original EVT contributed.
    if (auto current =
            Content::ParseEventDocument(*bytes, path, &references, actions);
        !current) {
      return std::unexpected(current.error());
    }
    return InlineDialog{};
  }
  if (!lines.is_array() || lines.empty() || lines.size() != roles.size()) {
    return std::unexpected(path + ": dialog table size changed");
  }
  InlineDialog authored;
  for (std::size_t index = 0; index < lines.size(); ++index) {
    auto& line = lines.at(index);
    const auto& source = document.script.text.at(index);
    if (!line.contains("id") || line.at("id") != source.id ||
        !line.contains("markup")) {
      return std::unexpected(std::format(
          "{}: expected dialog role '{}' at index {}", path, source.id, index));
    }
    auto& markup = line.at("markup");
    if (!markup.is_string()) return std::unexpected(EditConflict(path));
    authored.push_back(markup.get<std::string>());
    markup = source.markup;
  }
  const auto normalized = Content::FormatJsonText(*json);
  const auto original = Content::ParseEventDocument(TextBytes(normalized), path,
                                                    &references, actions);
  if (!original || HasMetadata(json->at("script")) ||
      original->id != document.id || original->origin != document.origin ||
      original->script != document.script) {
    return std::unexpected(EditConflict(path));
  }
  const auto import = Content::EventImportPath(document.id);
  const auto raw = Content::FormatEventImport(document.id, event.import);
  if (!Unedited(root, {{import, raw}}, document.id, references, actions)) {
    return std::unexpected(EditConflict(import));
  }
  return authored;
}

// Each output this run records, reusing the previous one when its source,
// dependencies, converter version and files are unchanged.
struct EventOutputs {
  const std::filesystem::path& root;
  const Content::ConversionManifest& previous;
  const Content::RoomReferences& references;
  const Content::ActionCatalog* actions;
  ConverterBatch& batch;
  bool force = false;

  // Whether the output's files must be written; it is recorded either way.
  // Unedited files are replaced even when the output's source or
  // dependencies changed: no authored edit is lost.
  std::expected<bool, std::string> Add(Content::ConversionOutput output,
                                       const EventTexts& texts,
                                       std::string_view id,
                                       bool upgrading) const {
    if (upgrading) {
      // A matching manifest alone cannot prove this is a shared-role file.
      if (auto owned = CheckAuthoringOwnership(previous, root, output, true);
          !owned) {
        return std::unexpected(owned.error());
      }
      batch.outputs.push_back(std::move(output));
      return true;
    }
    const bool safe = force || Unedited(root, texts, id, references, actions);
    auto write =
        RecordAuthoringOutput(previous, root, batch, std::move(output), safe);
    if (write && *write && !safe) {
      return std::unexpected(EditConflict(Content::EventPath(id)));
    }
    return write;
  }
};

Content::ConversionOutput OutputOf(std::string_view id,
                                   const SourceFile& source,
                                   std::vector<std::string> files,
                                   std::string note) {
  return {.id = Content::EventOutputId(id),
          .source = source.path,
          .source_sha256 = HashOf(source),
          .converter = std::string(Content::kEventScriptConverter.name),
          .files = std::move(files),
          .dependencies = {},
          .unreferenced = false,
          .note = std::move(note),
          .alias_of = {}};
}

// Records each event with the files its ids come from, and keeps its files
// to write unless the previous output is unchanged.
struct EventRecorder {
  const EventOutputs& outputs;
  const Content::RoomReferences& references;
  const NamedSources& sources;
  SourceHashes& hashes;
  TableConversionReport& report;
  EventTexts& texts;

  std::expected<void, std::string> Add(const ConvertedEvent& event,
                                       Content::ConversionOutput output,
                                       const EventTexts& extra,
                                       bool upgrading = false) const {
    const std::string& id = event.document.id;
    auto files = FilesOf(event, references, outputs.actions);
    auto json = Content::ParseJsonText(TextBytes(files.document),
                                       Content::EventPath(id));
    if (!json) return std::unexpected(json.error());
    const auto target =
        outputs.root / Platform::Utf8Path(Content::EventPath(id));
    if (!outputs.force && !Missing(target)) {
      const auto bytes = ReadFileBytes(target);
      if (!bytes) return std::unexpected(bytes.error());
      const auto previous =
          Content::ParseJsonText(*bytes, Content::EventPath(id));
      if (!previous) return std::unexpected(previous.error());
      if (const auto label = previous->find(Content::kDisplayName);
          label != previous->end()) {
        if (!label->is_string()) {
          return std::unexpected(EditConflict(Content::EventPath(id)));
        }
        Content::JsonDocument labeled = {
            {std::string(Content::kDisplayName), *label}};
        labeled.update(*json);
        files.document = Content::FormatJsonText(labeled) + "\n";
      }
    }
    auto dependencies = sources.DependenciesOf(*json, id, hashes);
    if (!dependencies) return std::unexpected(dependencies.error());
    for (const auto& dependency : output.dependencies) {
      const auto at =
          std::ranges::lower_bound(*dependencies, dependency.source, {},
                                   &Content::SourceDependency::source);
      if (at == dependencies->end() || at->source != dependency.source) {
        dependencies->insert(at, dependency);
      } else if (*at != dependency) {
        return std::unexpected(dependency.source +
                               ": inconsistent event dependency hashes");
      }
    }
    output.dependencies = *std::move(dependencies);
    EventTexts written{{Content::EventPath(id), std::move(files.document)},
                       {Content::EventImportPath(id), std::move(files.import)}};
    written.insert(written.end(), extra.begin(), extra.end());
    auto write = outputs.Add(std::move(output), written, id, upgrading);
    if (!write) return std::unexpected(write.error());
    if (!*write) {
      ++report.unchanged;
      return {};
    }
    ++report.converted;
    std::ranges::move(written, std::back_inserter(texts));
    return {};
  }
};
}  // namespace

std::optional<std::uint32_t> EventFileNumber(std::string_view path) {
  if (!path.starts_with(kEventPrefix) || !path.ends_with(kEventExtension)) {
    return std::nullopt;
  }
  const std::string_view digits =
      path.substr(kEventPrefix.size(),
                  path.size() - kEventPrefix.size() - kEventExtension.size());
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (digits.size() != kEventDigits || error != std::errc() ||
      end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  return number;
}

std::expected<ConvertedEvent, std::string> ConvertEventFile(
    const SourceFile& file, std::string_view id,
    const Content::RoomReferences* references,
    const Content::ActionCatalog* actions) {
  auto decoded = Content::DecodeEventScriptBytes(file.bytes, file.path);
  if (!decoded) return std::unexpected(decoded.error());
  auto rebuilt = Content::EncodeEventScriptBytes(decoded->script,
                                                 &decoded->import, file.path);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (*rebuilt != file.bytes) {
    return std::unexpected(
        std::format("{}: the script and import do not rebuild it", file.path));
  }
  ConvertedEvent event{
      .document = {.id = std::string(id),
                   .origin = Content::JsonSource{.source = file.path,
                                                 .source_sha256 = HashOf(file)},
                   .script = std::move(decoded->script)},
      .import = std::move(decoded->import)};
  if (auto reloaded =
          CheckReload(event.document, file.path, references, actions);
      !reloaded) {
    return std::unexpected(reloaded.error());
  }
  return event;
}

std::expected<ConvertedEvent, std::string> ConvertEventSubroutine(
    const SourceFile& battle, const Content::RoomReferences* references) {
  const std::string where = std::format("{} subroutine at {:#x}", battle.path,
                                        Content::kEventSubroutineOffset);
  if (battle.bytes.size() <
      Content::kEventSubroutineOffset + Content::kEventSubroutineBytes) {
    return std::unexpected(where + ": the file is too short");
  }
  const auto code = std::span(battle.bytes)
                        .subspan(Content::kEventSubroutineOffset,
                                 Content::kEventSubroutineBytes);
  auto decoded = Content::DecodeEventCode(code, where);
  if (!decoded) return std::unexpected(decoded.error());
  auto canonical = Content::EncodeEventCode(decoded->instructions, where);
  if (!canonical) return std::unexpected(canonical.error());
  auto import = Content::DiffEventBytes(*canonical, code, where);
  if (!import) return std::unexpected(import.error());
  auto rebuilt = Content::ApplyEventImport(*canonical, *import, where);
  if (!rebuilt || !std::ranges::equal(*rebuilt, code)) {
    return std::unexpected(where + ": the code and import do not rebuild it");
  }
  ConvertedEvent event{
      .document = {.id = std::string(Content::kEventSubroutineId),
                   .origin =
                       Content::JsonSource{.source = battle.path,
                                           .source_sha256 = HashOf(battle)},
                   .script = {.instructions = std::move(decoded->instructions),
                              .text = {},
                              .frame_styles = {},
                              .vibrations = {}}},
      .import = std::move(*import)};
  if (auto reloaded = CheckReload(event.document, where, references);
      !reloaded) {
    return std::unexpected(reloaded.error());
  }
  return event;
}

namespace {
struct DialogMetrics {
  Content::SourceDependency source;
  std::vector<std::uint16_t> widths;
};

bool NeedsWidths(std::string_view markup) {
  for (auto at = markup.find('{'); at != std::string_view::npos;
       at = markup.find('{', at + 1)) {
    const auto token = markup.substr(at);
    if (token.starts_with("{{")) {
      ++at;
    } else if (token.starts_with("{glyph:") || token.starts_with("{code:")) {
      return true;
    }
  }
  return false;
}

struct EventDialog {
  DialogMetrics metrics;
  std::vector<TextContribution> owners;
  std::set<std::string> edits;

  // Derive provenance solely from the original. A retained v6 edit affects
  // the catalog value, never the reconstruction of the source event.
  std::expected<void, std::string> Import(
      Content::EventLine& line, std::string_view role,
      const std::string* authored, Content::EventScriptImport& provenance,
      TextContribution& owner) {
    if (!role.starts_with(owner.prefix) || role.size() == owner.prefix.size() ||
        !Content::IsContentId(role) || owner.strings.contains(role)) {
      return std::unexpected(
          std::format("{}: invalid or duplicate event dialog role '{}'",
                      owner.owner, role));
    }
    const bool original_metrics = NeedsWidths(line.markup);
    const bool edited = authored != nullptr && *authored != line.markup;
    if ((original_metrics || (edited && NeedsWidths(*authored))) &&
        metrics.widths.empty()) {
      return std::unexpected(
          std::format("{}: missing variable advances from {}", role,
                      Content::kEventSubroutineSource));
    }
    if (original_metrics && owner.dependencies.empty()) {
      owner.dependencies.push_back(metrics.source);
    }
    auto imported = Content::ImportDialogLine(line.markup, role, metrics.widths,
                                              provenance);
    if (!imported) return std::unexpected(imported.error());
    line.id = role;
    line.markup = std::move(*imported);
    if (!edited) {
      owner.strings[line.id] = line.markup;
      return {};
    }
    Content::EventScriptImport ignored;
    auto migrated =
        Content::ImportDialogLine(*authored, role, metrics.widths, ignored);
    if (!migrated) return std::unexpected(migrated.error());
    edits.insert(line.id);
    owner.strings[line.id] = std::move(*migrated);
    return {};
  }

  // True when rewriting an inline document, even if the manifest looked
  // current. A textless event (including a scratch script) needs no catalog.
  std::expected<bool, std::string> Prepare(std::uint32_t number,
                                           const SourceFile& file,
                                           const EventOutputs& outputs,
                                           ConvertedEvent& event,
                                           Content::ConversionOutput& output) {
    auto& script = event.document.script;
    if (script.text.empty()) return false;
    const auto roles = EventTextRoles(static_cast<int>(number));
    if (roles.size() != script.text.size()) {
      return std::unexpected(
          std::format("{}: expected {} dialog roles, found {}", file.path,
                      script.text.size(), roles.size()));
    }
    const auto prefix = roles.front().substr(0, roles.front().rfind('.'));
    if (!prefix.starts_with("text.event.") || prefix == "text.event.") {
      return std::unexpected(file.path + ": missing event scene name");
    }
    InlineDialog authored;
    if (!outputs.force) {
      auto prior = ReadInlineDialog(outputs.root, event, roles,
                                    outputs.references, outputs.actions);
      if (!prior) return std::unexpected(prior.error());
      authored = std::move(*prior);
    }
    TextContribution owner{
        .owner = std::string(prefix.substr(std::string_view("text.").size())),
        .prefix = std::string(prefix) + ".",
        .source = {file.path, output.source_sha256},
        .strings = Content::JsonDocument::object()};
    for (std::size_t index = 0; index < roles.size(); ++index) {
      const auto* edit = authored.empty() ? nullptr : &authored.at(index);
      if (auto line = Import(script.text.at(index), roles[index], edit,
                             event.import, owner);
          !line) {
        return std::unexpected(line.error());
      }
    }
    auto rebuilt =
        Content::EncodeEventScriptBytes(script, &event.import, file.path);
    if (!rebuilt) return std::unexpected(rebuilt.error());
    if (*rebuilt != file.bytes) {
      return std::unexpected(file.path +
                             ": shared dialog and import do not rebuild it");
    }
    output.dependencies = owner.dependencies;
    owners.push_back(std::move(owner));
    return !authored.empty();
  }

  // The catalog writer retains existing values under unchanged ownership.
  // A missing role or a competing v6 edit must not silently disappear.
  std::expected<void, std::string> CheckCatalog(
      const PreparedTextContribution& prepared) const {
    const auto catalog = Content::ParseJsonText(
        TextBytes(prepared.catalog_json), Content::kSaveTextPath);
    if (!catalog) return std::unexpected(catalog.error());
    const auto& strings = catalog->at("strings");
    for (const auto& owner : owners) {
      for (const auto& item : owner.strings.items()) {
        const auto found = strings.find(item.key());
        if (found == strings.end() || !found->is_string()) {
          return std::unexpected(item.key() + ": missing shared event text");
        }
        if (edits.contains(item.key()) && *found != item.value()) {
          return std::unexpected(EditConflict(item.key()));
        }
      }
    }
    return {};
  }
};

// BATTLE.PRG's built-in subroutine, which also publishes the event script
// schema. Keep its original advances once, not the editable font metrics.
std::expected<void, std::string> AddEventSubroutine(
    const std::filesystem::path& root, const EventRecorder& recorder,
    DialogMetrics& metrics) {
  auto battle = ReadSource(root, Content::kEventSubroutineSource);
  if (!battle) return std::unexpected(battle.error());
  auto event = ConvertEventSubroutine(*battle, &recorder.references);
  if (!event) return std::unexpected(event.error());
  if (battle->bytes.size() >= kVariableMetricsOffset + kVariableMetricsBytes) {
    const auto advances =
        std::span(battle->bytes)
            .subspan(kVariableMetricsOffset, Content::kVariableFontSlots);
    if (!event->document.origin) {
      return std::unexpected(battle->path + ": missing subroutine source");
    }
    metrics.source = {battle->path, event->document.origin->source_sha256};
    metrics.widths.resize(advances.size());
    std::ranges::transform(advances, metrics.widths.begin(), [](std::byte b) {
      return std::to_integer<std::uint16_t>(b);
    });
  }
  const EventTexts schema{{std::string(Content::kEventScriptSchemaPath),
                           Content::FormatEventScriptSchema()}};
  const auto id = Content::kEventSubroutineId;
  return recorder.Add(
      *event,
      OutputOf(id, *battle,
               {Content::EventPath(id), Content::EventImportPath(id),
                std::string(Content::kEventScriptSchemaPath)},
               std::format("BATTLE.PRG's built-in event subroutine: the {} "
                           "code bytes at {:#x} only, with the event script "
                           "schema. Not whole BATTLE.PRG conversion.",
                           Content::kEventSubroutineBytes,
                           Content::kEventSubroutineOffset)),
      schema);
}

std::expected<std::size_t, std::string> PublishEvents(
    const EventOutputs& outputs, const EventTexts& texts,
    const EventDialog& dialog) {
  std::vector<OutputBytes> files;
  for (const auto& [name, text] : texts) {
    files.push_back({name, TextBytes(text)});
  }
  if (dialog.owners.empty()) {
    return PublishPreparedBatches(outputs.root, outputs.previous,
                                  std::span(&outputs.batch, 1), files);
  }
  auto shared = PrepareTextContributions(outputs.root, outputs.previous,
                                         dialog.owners, outputs.force);
  if (!shared) return std::unexpected(shared.error());
  // The shared registration changes when a new owner is added, but the
  // event converter must never adopt another converter's files.
  for (const auto& output : shared->batch.outputs) {
    if (auto owned = CheckAuthoringOwnership(outputs.previous, outputs.root,
                                             output, true);
        !owned) {
      return std::unexpected(owned.error());
    }
  }
  if (auto valid = dialog.CheckCatalog(*shared); !valid) {
    return std::unexpected(valid.error());
  }
  for (const auto& file : shared->files) {
    files.push_back({file.name, file.bytes});
  }
  const std::array batches{std::move(outputs.batch), std::move(shared->batch)};
  return PublishPreparedBatches(outputs.root, outputs.previous, batches, files);
}
}  // namespace

std::expected<TableConversionReport, std::string> ConvertDiscEvents(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto references = Content::ReadEventReferences(root);
  if (!references) return std::unexpected(references.error());
  const auto actions = EventActions(root, start->previous);
  if (!actions) return std::unexpected(actions.error());
  const auto sources = ReadEventSources(root, start->previous);
  if (!sources) return std::unexpected(sources.error());
  SourceHashes hashes(root);
  auto batch = StartBatch(start->previous, Content::kEventScriptConverter.name,
                          Content::kEventScriptConverter.version, force);
  const EventOutputs outputs{root,           start->previous, *references,
                             actions->get(), batch,           force};
  TableConversionReport report;
  EventTexts texts;
  std::size_t placeholders = 0;
  const EventRecorder recorder{outputs, *references, *sources,
                               hashes,  report,      texts};
  EventDialog dialog;
  const auto battle_entry =
      std::ranges::find(start->entries, Content::kEventSubroutineSource,
                        &Content::DataStore::Entry::path);
  if (battle_entry != start->entries.end()) {
    if (auto added = AddEventSubroutine(root, recorder, dialog.metrics);
        !added) {
      return std::unexpected(added.error());
    }
  }
  for (const auto& entry : start->entries) {
    const auto number = EventFileNumber(entry.path);
    if (!number) continue;
    if (entry.form != "raw") {
      return std::unexpected(entry.path + ": event import requires a raw file");
    }
    auto file = ReadSource(root, entry.path);
    if (!file) return std::unexpected(file.error());
    if (AllZero(file->bytes)) {
      ++placeholders;
      continue;
    }
    const std::string id = Content::EventId(*number);
    auto event = ConvertEventFile(*file, id, &*references, actions->get());
    if (!event) return std::unexpected(event.error());
    auto output = OutputOf(
        id, *file, {Content::EventPath(id), Content::EventImportPath(id)},
        "Event script: instructions, dialog roles, frame styles and vibration "
        "patterns. Reserved bits, dialog operands, gaps and padding stay "
        "offline in the import.");
    auto upgrading = dialog.Prepare(*number, *file, outputs, *event, output);
    if (!upgrading) return std::unexpected(upgrading.error());
    auto added = recorder.Add(*event, std::move(output), {}, *upgrading);
    if (!added) return std::unexpected(added.error());
  }
  auto published = PublishEvents(outputs, texts, dialog);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  Core::LogInfo("extract",
                "events: {} converted, {} unchanged, {} all-zero placeholders",
                report.converted, report.unchanged, placeholders);
  return report;
}

namespace {
using Json = Content::JsonDocument;
using Result = std::expected<void, std::string>;

Result NameReference(Json& value, bool trigger, const std::string& where) {
  std::optional<std::uint32_t> number;
  if (value.is_string()) {
    number = Content::EventNumber(value.get<std::string>());
  } else if (trigger) {
    const auto slot = Content::JsonWholeNumber(value);
    if (slot && std::in_range<std::uint32_t>(*slot)) {
      number = static_cast<std::uint32_t>(*slot);
    }
  }
  if (!number) return std::unexpected(where + ": invalid event reference");
  const auto id = Content::EventId(*number);
  if (id.starts_with("event.")) value = id;
  return {};
}

Result NameChainedEvents(Json& script, const std::string& path) {
  if (script.is_null()) return {};
  const auto list = script.find("instructions");
  if (list == script.end() || !list->is_array()) {
    return std::unexpected(path + ": expected script instructions");
  }
  for (auto& instruction : *list) {
    if (!instruction.contains("op") ||
        instruction.at("op") != "load_next_event") {
      continue;
    }
    auto event = instruction.find("event");
    if (event == instruction.end()) {
      return std::unexpected(path + ": missing chained event");
    }
    if (auto named = NameReference(*event, false, path); !named) {
      return named;
    }
  }
  return {};
}

Result NameTriggers(Json& json, const Content::RoomReferences& references,
                    const std::string& path) {
  namespace format = Content::room_gameplay_json;
  format::JsonErrors errors;
  const auto triggers =
      format::TriggersOf(errors, json, references, path + ".gameplay.triggers");
  if (errors.Failed()) return std::unexpected(errors.Error());
  for (std::size_t index = 0; index < triggers.size(); ++index) {
    auto& trigger = json.at(index);
    auto& run = trigger.at("run");
    if (run.contains("event")) {
      if (auto named = NameReference(run.at("event"), true, path); !named) {
        return named;
      }
    }
    auto& when = trigger.at("when");
    const auto& conditions = triggers[index].conditions;
    for (std::size_t i = 0; i < conditions.size(); ++i) {
      auto& operands = when.at(i).at("operands");
      if (operands.is_array()) {
        operands = format::TriggerArgumentsJson(conditions[i], references);
      }
    }
  }
  return {};
}

Result NameRoomEvents(Json& room, const Content::RoomReferences& references,
                      const std::string& path) {
  const auto gameplay = room.find("gameplay");
  if (gameplay == room.end() || !gameplay->contains("entry_script") ||
      !gameplay->contains("door_scripts") ||
      !gameplay->at("door_scripts").is_array() ||
      !gameplay->contains("triggers") || !gameplay->at("triggers").is_array()) {
    return std::unexpected(path + ": expected room scripts and triggers");
  }
  if (auto entry = NameChainedEvents(gameplay->at("entry_script"), path);
      !entry) {
    return entry;
  }
  for (auto& script : gameplay->at("door_scripts")) {
    if (auto named = NameChainedEvents(script, path); !named) {
      return named;
    }
  }
  return NameTriggers(gameplay->at("triggers"), references, path);
}

Result NameScene(Json& doc, const Content::ConversionOutput& output,
                 const std::string& path) {
  const auto number = EventFileNumber(output.source);
  const auto id = number ? Content::EventId(*number)
                         : std::string(Content::kEventSubroutineId);
  if (output.id != Content::EventOutputId(id) || !doc.contains("id") ||
      (doc.at("id") != id && doc.at("id") != Content::EventStorageKey(id)) ||
      !doc.contains("source") || doc.at("source") != output.source ||
      !doc.contains("source_sha256") ||
      doc.at("source_sha256") != output.source_sha256 ||
      !doc.contains("script") || doc.at("script").is_null()) {
    return std::unexpected(path + ": event identity or provenance mismatch");
  }
  doc.at("id") = id;
  return NameChainedEvents(doc.at("script"), path);
}

Result PrepareScene(const std::filesystem::path& root,
                    const Content::ConversionOutput& output,
                    const Content::RoomReferences& references,
                    const std::string& path, EventTexts& pending) {
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(path + ": not owned by " + output.id);
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto doc = Content::ParseJsonText(*bytes, path);
  if (!doc) return std::unexpected(doc.error());
  const bool room = output.converter == Content::kRoomConverterName;
  if (auto schema = Content::CheckJsonSchema(
          Content::JsonMembers(*doc, path), path,
          room ? Content::kRoomSchema : Content::kEventScriptSchema,
          room ? Content::kRoomSchemaVersion
               : Content::kEventScriptSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  if (room && (!doc->contains("id") || doc->at("id") != output.id)) {
    return std::unexpected(path + ": room identity mismatch");
  }
  const auto original = *doc;
  auto named = room ? NameRoomEvents(*doc, references, path)
                    : NameScene(*doc, output, path);
  if (!named) return named;
  if (*doc != original) {
    pending.emplace_back(path, Content::FormatJsonText(*doc) + "\n");
  }
  return {};
}

Result PrepareEventSchema(const std::filesystem::path& root,
                          const Content::ConversionOutput& output,
                          EventTexts& pending) {
  const auto path = Content::kEventScriptSchemaPath;
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(output.id + ": missing schema ownership");
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto prior = Content::ParseJsonText(*bytes, path);
  if (!prior) return std::unexpected(prior.error());
  auto text = Content::FormatEventScriptSchema();
  auto schema = Content::ParseJsonText(TextBytes(text), path);
  if (!schema) return std::unexpected(schema.error());
  if (*prior == *schema) return {};
  schema->at("$defs").at("event_id") = {{"type", "string"},
                                        {"pattern", "^event-[0-9]{4,}$"}};
  if (*prior != *schema) {
    return std::unexpected(std::string(path) + ": unexpected schema edits");
  }
  pending.emplace_back(path, std::move(text));
  return {};
}
}  // namespace

std::expected<std::size_t, std::string> UpgradeEventAuthoring(
    const std::filesystem::path& root) {
  auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  if (!*manifest) {
    return std::unexpected("event authoring requires a converted data root");
  }
  auto references = Content::ReadEventReferences(root);
  if (!references) return std::unexpected(references.error());
  EventTexts pending;
  for (const auto& output : (*manifest)->outputs) {
    if (!output.alias_of.empty()) continue;
    const auto begin = pending.size();
    std::string path;
    if (output.converter == Content::kEventScriptConverter.name) {
      const auto number = EventFileNumber(output.source);
      if (number) {
        path = Content::EventPath(Content::EventId(*number));
      } else if (output.source == Content::kEventSubroutineSource) {
        path = Content::EventPath(Content::kEventSubroutineId);
        if (auto schema = PrepareEventSchema(root, output, pending); !schema) {
          return std::unexpected(schema.error());
        }
      } else {
        return std::unexpected(output.id + ": invalid event source");
      }
    } else if (output.converter == Content::kRoomConverterName) {
      const auto directory = Content::RoomDirectoryOf(output.id);
      if (!directory) return std::unexpected(directory.error());
      path = std::format("{}/{}", *directory, Content::kRoomFile);
    } else {
      continue;
    }
    auto prepared = PrepareScene(root, output, *references, path, pending);
    if (!prepared) return std::unexpected(prepared.error());
    if (pending.size() != begin) {
      auto changed = output;
      changed.files.clear();
      for (auto i = begin; i < pending.size(); ++i) {
        changed.files.push_back(pending[i].first);
      }
      if (auto owned =
              CheckAuthoringOwnership(**manifest, root, changed, false);
          !owned) {
        return std::unexpected(owned.error());
      }
    }
  }
  return WriteTextFiles(root, pending);
}
}  // namespace VS::Extract
