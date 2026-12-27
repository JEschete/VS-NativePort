#include "Extract/AudioSequenceConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/SequenceNames.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Kind = Content::SequenceSource;
using Json = Content::JsonDocument;
using Paths = std::map<std::string, std::string, std::less<>>;
template <class T>
using Result = std::expected<T, std::string>;
constexpr auto kConverter = Content::kAudioSequenceConverter;
constexpr std::string_view kImportSchema = "vs.sequence-import";
constexpr std::string_view kIndexPath = "audio/sequences.json";
constexpr std::string_view kIndexId = "sequence.catalog";
constexpr std::string_view kMusic = "MUSIC/MUSIC";
constexpr std::string_view kEffect = "SE/EFFECT";
constexpr std::string_view kBank = "SE/SEP";
struct SourceName {
  Kind kind;
  std::string_view name;
};
constexpr auto kKinds = std::to_array<SourceName>({
    {Kind::kMusic, "music"},
    {Kind::kShared, "shared"},
    {Kind::kShortShared, "short_shared"},
    {Kind::kBank, "bank"},
    {Kind::kEffect, "effect"},
});

std::span<const std::byte> Bytes(std::string_view value) {
  return std::as_bytes(std::span(value));
}
}  // namespace

std::string FormatSequenceImport(const SequenceImport& original,
                                 std::string_view id) {
  auto ranges = Json::array();
  for (const auto& range : original.ranges) {
    ranges.push_back({{"offset", range.offset},
                      {"events", range.count},
                      {"bytes", range.bytes}});
  }
  const auto kind =
      std::ranges::find(kKinds, original.source, &SourceName::kind);
  return Content::FormatJsonText(
             {{"schema", kImportSchema},
              {"schema_version", 1},
              {"id", id},
              {"kind", kind == kKinds.end() ? std::string_view{} : kind->name},
              {"layout", source_bytes::Hex(original.layout)},
              {"ranges", std::move(ranges)}}) +
         "\n";
}

Result<SequenceImport> ParseSequenceImport(std::span<const std::byte> bytes,
                                           std::string_view id) {
  auto json = Content::ParseJsonText(bytes, id);
  if (!json) return std::unexpected(json.error());
  Content::JsonMembers fields(*json, std::string(id));
  if (auto checked = Content::CheckJsonSchema(fields, id, kImportSchema, 1);
      !checked) {
    return std::unexpected(checked.error());
  }
  if (auto only = fields.Only(
          {"schema", "schema_version", "id", "kind", "layout", "ranges"});
      !only) {
    return std::unexpected(only.error());
  }
  auto name = fields.String("kind");
  if (!name) return std::unexpected(name.error());
  const auto kind = std::ranges::find(kKinds, *name, &SourceName::name);
  auto layout = fields.String("layout");
  auto ranges = fields.Find("ranges");
  if (fields.String("id") != id || kind == kKinds.end() || !layout || !ranges ||
      !ranges->is_array()) {
    return std::unexpected(std::string(id) + ": invalid sequence provenance");
  }
  auto decoded = source_bytes::Unhex(*layout);
  if (!decoded) {
    return std::unexpected(fields.Where("layout") + ": invalid hex");
  }
  SequenceImport result{kind->kind, std::move(*decoded), {}};
  for (const auto& entry : *ranges) {
    Content::JsonMembers range(entry, fields.Where("ranges"));
    auto offset = range.Unsigned("offset", result.layout.size());
    auto count = range.Unsigned("events", result.layout.size());
    auto length = range.Unsigned("bytes", result.layout.size());
    if (!range.Only({"offset", "events", "bytes"}) || !offset || !count ||
        !length || *length > result.layout.size() - *offset) {
      return std::unexpected(fields.Where("ranges") + ": invalid extent");
    }
    result.ranges.push_back({*offset, *count, *length});
  }
  return result;
}

namespace {
Kind SourceKind(std::string_view path) {
  if (path.starts_with(kMusic)) return Kind::kMusic;
  if (path.starts_with(kBank)) return Kind::kBank;
  return path == "SE/EFFECT00.DAT" ? Kind::kShared : Kind::kShortShared;
}

Result<void> ConvertFile(const SourceFile& file,
                         const Content::ConversionOutput& output,
                         Paths& pending) {
  auto imported =
      ImportAudioSequence(file.bytes, SourceKind(file.path), output.id);
  if (!imported) return std::unexpected(file.path + ": " + imported.error());
  auto text = Content::FormatAudioSequence(imported->sequence);
  if (!text) return std::unexpected(text.error());
  auto loaded = Content::ParseAudioSequence(Bytes(*text), output.id);
  if (!loaded) return std::unexpected(loaded.error());
  if (*loaded != imported->sequence) {
    return std::unexpected(output.id + ": sequence changed after JSON reload");
  }
  auto metadata = FormatSequenceImport(imported->original, output.id);
  auto original = ParseSequenceImport(Bytes(metadata), output.id);
  if (!original) return std::unexpected(original.error());
  auto rebuilt = RebuildAudioSequence(*loaded, *original);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (*rebuilt != file.bytes) {
    return std::unexpected(output.id +
                           ": sequence does not rebuild its source");
  }
  pending.emplace(output.files.at(0), std::move(*text));
  pending.emplace(output.files.at(1), std::move(metadata));
  return {};
}

Result<void> Retain(const std::filesystem::path& root,
                    const Content::ConversionOutput& output) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(output.files.at(0)));
  if (!bytes) return std::unexpected(bytes.error());
  auto sequence = Content::ParseAudioSequence(*bytes, output.id);
  if (!sequence) return std::unexpected(sequence.error());
  if (sequence->id != output.id || sequence->program.music.has_value() !=
                                       output.source.starts_with(kMusic)) {
    return std::unexpected(
        output.id + ": edited sequence has a mismatched identity or kind");
  }
  auto data = ReadFileBytes(root / Platform::Utf8Path(output.files.at(1)));
  if (!data) return std::unexpected(data.error());
  auto original = ParseSequenceImport(*data, output.id);
  if (!original) return std::unexpected(original.error());
  if (original->source != SourceKind(output.source)) {
    return std::unexpected(output.id + ": wrong source kind");
  }
  return {};
}

struct AudioBatch {
  const std::filesystem::path& root;
  const Content::ConversionManifest& previous;
  ConverterBatch batch;
  TableConversionReport report;
  Paths pending;
  Json cues = Json::array();
  Json skipped = Json::array();
  std::vector<Content::SourceDependency> sources;
  bool force;

  Result<void> Add(const SourceFile& file) {
    const auto digest = HashOf(file);
    sources.push_back({file.path, digest});
    if (file.bytes.size() == 1 && file.bytes.front() == std::byte{}) {
      skipped.push_back(
          {{"source", file.path}, {"reason", "one-byte zero placeholder"}});
      return {};
    }
    const auto name =
        std::ranges::find(kSequenceNames, file.path, &SequenceName::source);
    if (name == kSequenceNames.end()) {
      return std::unexpected(file.path + ": no verified sequence identity");
    }
    const std::string id(name->id);
    const auto folder = file.path.starts_with(kMusic) ? "music" : "sfx";
    const auto path = std::format("audio/{}/{}.seq.json", folder, id);
    const auto metadata = std::format("audio/import/{}.json", id);
    cues.push_back({{"id", id}, {"file", path}, {"source", file.path}});
    const Content::ConversionOutput output{
        .id = id,
        .source = file.path,
        .source_sha256 = digest,
        .converter = std::string(kConverter.name),
        .files = {path, metadata},
        .dependencies = {},
        .unreferenced = false,
        .note =
            "Named sequence tracks and controls. Layout and unused bytes are "
            "offline provenance.",
        .alias_of = {}};
    if (!force && previous.Find(id) &&
        std::filesystem::exists(root / Platform::Utf8Path(path)) &&
        !std::filesystem::exists(root / Platform::Utf8Path(metadata))) {
      return std::unexpected(
          path + ": missing import; preserve edits before reimport");
    }
    auto write = RecordAuthoringOutput(previous, root, batch, output, force);
    if (!write) return std::unexpected(write.error());
    if (!*write) {
      ++report.unchanged;
      return Retain(root, output);
    }
    ++report.converted;
    return ConvertFile(file, output, pending);
  }

  Result<void> Catalog() {
    std::ranges::sort(sources, {}, &Content::SourceDependency::source);
    const auto primary = sources.front();
    Content::ConversionOutput output{
        .id = std::string(kIndexId),
        .source = primary.source,
        .source_sha256 = primary.source_sha256,
        .converter = std::string(kConverter.name),
        .files = {std::string(kIndexPath),
                  std::string(Content::kAudioSequenceSchemaPath)},
        .dependencies = {sources.begin() + 1, sources.end()},
        .unreferenced = false,
        .note = std::format("Sequence bindings; {} one-byte placeholders "
                            "skipped. No playback data for placeholders.",
                            skipped.size()),
        .alias_of = {}};
    auto write = RecordAuthoringOutput(previous, root, batch, output, force);
    if (!write) return std::unexpected(write.error());
    const auto catalog =
        Content::FormatJsonText({{"schema", "vs.audio-sequences"},
                                 {"schema_version", 1},
                                 {"sequences", std::move(cues)},
                                 {"skipped", std::move(skipped)}}) +
        "\n";
    const auto schema = Content::FormatAudioSequenceSchema();
    if (!*write) {
      for (const auto& path : output.files) {
        auto file = ReadFileBytes(root / Platform::Utf8Path(path));
        if (!file || !std::ranges::equal(
                         *file, Bytes(path == kIndexPath ? catalog : schema))) {
          return std::unexpected(
              path + ": generated sequence index or schema changed");
        }
      }
      return {};
    }
    pending.emplace(output.files[0], catalog);
    pending.emplace(output.files[1], schema);
    return {};
  }
};
}  // namespace

Result<TableConversionReport> ConvertAudioSequences(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  AudioBatch run{.root = root,
                 .previous = start->previous,
                 .batch = StartBatch(start->previous, kConverter.name,
                                     kConverter.version, force),
                 .report = {},
                 .pending = {},
                 .sources = {},
                 .force = force};
  for (const auto& entry : start->entries) {
    if (!entry.path.ends_with(".DAT") ||
        !(entry.path.starts_with(kMusic) || entry.path.starts_with(kEffect) ||
          entry.path.starts_with(kBank))) {
      continue;
    }
    auto file = ReadSource(root, entry.path);
    if (!file) return std::unexpected(file.error());
    if (entry.form != "raw" || file->bytes.size() != entry.size) {
      return std::unexpected(entry.path +
                             ": expected original sequence and size");
    }
    if (auto added = run.Add(*file); !added) {
      return std::unexpected(added.error());
    }
  }
  if (run.sources.empty()) return std::unexpected("no source audio sequences");
  if (auto catalog = run.Catalog(); !catalog) {
    return std::unexpected(catalog.error());
  }
  std::vector<OutputBytes> files;
  for (const auto& [path, text] : run.pending) {
    files.push_back({path, Bytes(text)});
  }
  auto published = PublishPreparedBatches(root, start->previous,
                                          std::span(&run.batch, 1), files);
  if (!published) return std::unexpected(published.error());
  run.report.removed = *published;
  return run.report;
}
}  // namespace VS::Extract
