#include "Extract/EventScriptConversion.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Core/Log.hpp"
#include "Extract/NamedSources.hpp"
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

// The document must reload as the script it was written from.
std::expected<void, std::string> CheckReload(
    const Content::EventDocument& document, std::string_view where,
    const Content::RoomReferences* references) {
  const std::string text = Content::FormatEventDocument(document, references);
  auto reloaded =
      Content::ParseEventDocument(TextBytes(text), where, references);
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
                   const Content::RoomReferences& references) {
  return {Content::FormatEventDocument(event.document, &references),
          Content::FormatEventImport(event.document.id, event.import)};
}

using EventTexts = std::vector<std::pair<std::string, std::string>>;

// Whether writing `texts` under `root` loses no authored edit: every file
// already holds its text, except that the event document may spell the same
// `document` differently (a number an earlier converter wrote where this one
// writes an id) and the schema is the converter's own.
bool Unedited(const std::filesystem::path& root, const EventTexts& texts,
              const Content::EventDocument& document,
              const Content::RoomReferences& references) {
  const std::string path = Content::EventPath(document.id);
  return std::ranges::all_of(texts, [&](const auto& file) {
    if (file.first == Content::kEventScriptSchemaPath) return true;
    const auto bytes = ReadFileBytes(root / Platform::Utf8Path(file.first));
    if (!bytes) return false;
    if (std::ranges::equal(*bytes, TextBytes(file.second))) return true;
    if (file.first != path) return false;
    const auto read = Content::ParseEventDocument(*bytes, path, &references);
    return read && read->id == document.id && read->origin == document.origin &&
           read->script == document.script;
  });
}

// Each output this run records, reusing the previous one when its source,
// dependencies, converter version and files are unchanged.
struct EventOutputs {
  const std::filesystem::path& root;
  const Content::ConversionManifest& previous;
  const Content::RoomReferences& references;
  ConverterBatch& batch;
  bool force = false;

  // Whether the output's files must be written; it is recorded either way.
  // Unedited files are replaced even when the output's source or
  // dependencies changed: no authored edit is lost.
  std::expected<bool, std::string> Add(
      Content::ConversionOutput output, const EventTexts& texts,
      const Content::EventDocument& document) const {
    return RecordAuthoringOutput(
        previous, root, batch, std::move(output),
        force || Unedited(root, texts, document, references));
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
                                       const EventTexts& extra) const {
    const std::string& id = event.document.id;
    auto files = FilesOf(event, references);
    auto json = Content::ParseJsonText(TextBytes(files.document),
                                       Content::EventPath(id));
    if (!json) return std::unexpected(json.error());
    auto dependencies = sources.DependenciesOf(*json, id, hashes);
    if (!dependencies) return std::unexpected(dependencies.error());
    output.dependencies = *std::move(dependencies);
    EventTexts written{{Content::EventPath(id), std::move(files.document)},
                       {Content::EventImportPath(id), std::move(files.import)}};
    written.insert(written.end(), extra.begin(), extra.end());
    auto write = outputs.Add(std::move(output), written, event.document);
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
    const Content::RoomReferences* references) {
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
  if (auto reloaded = CheckReload(event.document, file.path, references);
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
// BATTLE.PRG's built-in subroutine, which also publishes the event script
// schema.
std::expected<void, std::string> AddEventSubroutine(
    const std::filesystem::path& root, const EventRecorder& recorder) {
  auto battle = ReadSource(root, Content::kEventSubroutineSource);
  if (!battle) return std::unexpected(battle.error());
  auto event = ConvertEventSubroutine(*battle, &recorder.references);
  if (!event) return std::unexpected(event.error());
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
}  // namespace

std::expected<TableConversionReport, std::string> ConvertDiscEvents(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto references = Content::ReadEventReferences(root);
  if (!references) return std::unexpected(references.error());
  const auto sources = ReadEventSources(root, start->previous);
  if (!sources) return std::unexpected(sources.error());
  SourceHashes hashes(root);
  auto batch = StartBatch(start->previous, Content::kEventScriptConverter.name,
                          Content::kEventScriptConverter.version, force);
  const EventOutputs outputs{root, start->previous, *references, batch, force};
  TableConversionReport report;
  EventTexts texts;
  std::size_t placeholders = 0;
  const EventRecorder recorder{outputs, *references, *sources,
                               hashes,  report,      texts};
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
    auto event = ConvertEventFile(*file, id, &*references);
    if (!event) return std::unexpected(event.error());
    auto added = recorder.Add(
        *event,
        OutputOf(id, *file,
                 {Content::EventPath(id), Content::EventImportPath(id)},
                 "Event script: instructions, dialog text, frame styles and "
                 "vibration patterns. Reserved bits, gaps and padding are "
                 "kept offline in the import."),
        {});
    if (!added) return std::unexpected(added.error());
  }
  const auto battle_entry =
      std::ranges::find(start->entries, Content::kEventSubroutineSource,
                        &Content::DataStore::Entry::path);
  if (battle_entry != start->entries.end()) {
    if (auto added = AddEventSubroutine(root, recorder); !added) {
      return std::unexpected(added.error());
    }
  }
  if (auto written = WriteTextFiles(root, texts); !written) {
    return std::unexpected(written.error());
  }
  const std::array batches{batch};
  auto published = PublishBatches(root, start->previous, batches);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  Core::LogInfo("extract",
                "events: {} converted, {} unchanged, {} all-zero placeholders",
                report.converted, report.unchanged, placeholders);
  return report;
}
}  // namespace VS::Extract
