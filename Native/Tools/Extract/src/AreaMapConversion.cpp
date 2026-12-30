#include "Extract/AreaMapConversion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventReferences.hpp"
#include "Content/JsonText.hpp"
#include "Core/Log.hpp"
#include "Extract/NamedSources.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kUnusedArea = "unused-";

std::span<const std::byte> TextBytes(const std::string& text) {
  return std::as_bytes(std::span(text));
}

// The document must reload as the map it was written from.
std::expected<void, std::string> CheckReload(
    const Content::AreaMap& area, std::string_view where,
    const Content::RoomReferences& references) {
  const std::string text = Content::FormatAreaMapDocument(area, references);
  auto reloaded =
      Content::ParseAreaMapDocument(TextBytes(text), where, references);
  if (!reloaded) return std::unexpected(reloaded.error());
  if (*reloaded != area) {
    return std::unexpected(
        std::format("{}: the document does not reload as written", where));
  }
  return {};
}

using AreaTexts = std::vector<std::pair<std::string, std::string>>;

bool AlreadyWritten(const std::filesystem::path& root, const AreaTexts& texts) {
  return std::ranges::all_of(texts, [&root](const auto& file) {
    const auto bytes = ReadFileBytes(root / Platform::Utf8Path(file.first));
    return bytes && std::ranges::equal(*bytes, TextBytes(file.second));
  });
}

// An area map on the disc and the identity it converts under.
struct AreaSource {
  std::string path;
  AreaIdentity identity;
};

// Every area map's identity, in path order; names come from MENU5.PRG's
// mapNames by scene, read only when the disc has area maps.
std::expected<std::vector<AreaSource>, std::string> AreaSourcesOf(
    const std::filesystem::path& root,
    std::span<const Content::DataStore::Entry> entries) {
  std::vector<AreaSource> sources;
  for (const Content::DataStore::Entry& entry : entries) {
    const auto scene = AreaMapScene(entry.path);
    if (!scene) continue;
    if (entry.form != kRawForm) {
      return std::unexpected(entry.path + ": area import requires a raw file");
    }
    sources.push_back(
        {.path = entry.path,
         .identity = {
             .id = {}, .scene = *scene, .name = {}, .placeholder = false}});
  }
  if (sources.empty()) return sources;
  auto names = ReadAreaNames(root);
  if (!names) return std::unexpected(names.error());
  std::ranges::sort(sources, {}, &AreaSource::path);
  std::set<std::string, std::less<>> taken;
  for (AreaSource& source : sources) {
    AreaIdentity& identity = source.identity;
    if (identity.scene < names->size()) {
      identity.name = (*names)[identity.scene];
    }
    std::string slug;
    if (identity.name.empty()) {
      slug = std::format("{}{:03}", kUnusedArea, identity.scene);
    } else {
      auto named = SemanticSlug(identity.name);
      if (!named) {
        return std::unexpected(
            std::format("{}: {}", identity.name, named.error()));
      }
      slug = *std::move(named);
    }
    // The dummy map stands in for a scene the game never shows.
    identity.placeholder = identity.name.empty() || identity.scene == 0;
    std::string unique = slug;
    for (std::size_t suffix = 2; taken.contains(unique); ++suffix) {
      unique = std::format("{}-{}", slug, suffix);
    }
    taken.insert(unique);
    identity.id = std::string(Content::kAreaIdPrefix) + unique;
  }
  return sources;
}

Content::ConversionOutput OutputOf(const AreaIdentity& identity,
                                   const SourceFile& source,
                                   std::vector<std::string> files) {
  return {.id = identity.id,
          .source = source.path,
          .source_sha256 = HashOf(source),
          .converter = std::string(Content::kAreaMapConverter.name),
          .files = std::move(files),
          .dependencies = {},
          .unreferenced = false,
          .note =
              "Area map: each room's name, plan, markers and NEXT order. "
              "The visited words, unread marker bytes and names without "
              "an English spelling are kept offline in the import.",
          .alias_of = {}};
}

// An area's id comes from its scene's name.
std::expected<void, std::string> RegisterAreaIds(
    std::span<const AreaSource> areas, Content::RoomReferences& references,
    NamedSources& sources) {
  for (const AreaSource& area : areas) {
    if (auto added = references.Add(Content::kAreaDomain, area.identity.scene,
                                    area.identity.id);
        !added) {
      return std::unexpected(added.error());
    }
    sources.Add(area.identity.id, std::string(kAreaNamesSource));
  }
  return {};
}

// The area's document and import; the first area in path order also
// publishes the schema.
AreaTexts AreaTextsOf(const std::string& id, const ConvertedArea& converted,
                      const std::string& document, bool with_schema) {
  AreaTexts written{{Content::AreaMapPath(id), document},
                    {Content::AreaMapImportPath(id),
                     Content::FormatAreaMapImport(id, converted.import)}};
  if (with_schema) {
    written.emplace_back(std::string(Content::kAreaMapSchemaPath),
                         Content::FormatAreaMapSchema());
  }
  return written;
}

}  // namespace

std::expected<ConvertedArea, std::string> ConvertAreaMapFile(
    const SourceFile& file, const AreaIdentity& identity,
    const Content::RoomReferences& references) {
  auto decoded = Content::DecodeAreaMapBytes(file.bytes, references, file.path);
  if (!decoded) return std::unexpected(decoded.error());
  ConvertedArea converted{.area = std::move(decoded->area),
                          .import = std::move(decoded->import)};
  Content::AreaMap& area = converted.area;
  area.id = identity.id;
  area.origin =
      Content::JsonSource{.source = file.path, .source_sha256 = HashOf(file)};
  area.scene = identity.scene;
  area.name = identity.name;
  area.placeholder = identity.placeholder;
  if (auto valid = Content::ValidateAreaMap(area, file.path); !valid) {
    return std::unexpected(valid.error());
  }
  auto rebuilt = Content::EncodeAreaMapBytes(area, references,
                                             &converted.import, file.path);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (*rebuilt != file.bytes) {
    return std::unexpected(
        std::format("{}: the map and import do not rebuild it", file.path));
  }
  if (auto reloaded = CheckReload(area, file.path, references); !reloaded) {
    return std::unexpected(reloaded.error());
  }
  return converted;
}

std::expected<TableConversionReport, std::string> ConvertDiscAreaMaps(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto areas = AreaSourcesOf(root, start->entries);
  if (!areas) return std::unexpected(areas.error());
  auto references = Content::ReadEventReferences(root);
  if (!references) return std::unexpected(references.error());
  auto sources = ReadEventSources(root, start->previous);
  if (!sources) return std::unexpected(sources.error());
  if (auto registered = RegisterAreaIds(*areas, *references, *sources);
      !registered) {
    return std::unexpected(registered.error());
  }
  SourceHashes hashes(root);
  auto batch = StartBatch(start->previous, Content::kAreaMapConverter.name,
                          Content::kAreaMapConverter.version, force);
  TableConversionReport report;
  AreaTexts texts;
  bool schema_pending = true;
  for (const AreaSource& source : *areas) {
    auto file = ReadSource(root, source.path);
    if (!file) return std::unexpected(file.error());
    auto converted = ConvertAreaMapFile(*file, source.identity, *references);
    if (!converted) return std::unexpected(converted.error());
    const std::string& id = source.identity.id;
    const std::string document =
        Content::FormatAreaMapDocument(converted->area, *references);
    auto json =
        Content::ParseJsonText(TextBytes(document), Content::AreaMapPath(id));
    if (!json) return std::unexpected(json.error());
    AreaTexts written = AreaTextsOf(id, *converted, document, schema_pending);
    schema_pending = false;
    std::vector<std::string> files;
    for (const auto& text : written) files.push_back(text.first);
    auto output = OutputOf(source.identity, *file, std::move(files));
    auto dependencies = sources->DependenciesOf(*json, id, hashes);
    if (!dependencies) return std::unexpected(dependencies.error());
    output.dependencies = *std::move(dependencies);
    auto write =
        RecordAuthoringOutput(start->previous, root, batch, std::move(output),
                              force || AlreadyWritten(root, written));
    if (!write) return std::unexpected(write.error());
    if (!*write) {
      ++report.unchanged;
      continue;
    }
    ++report.converted;
    std::ranges::move(written, std::back_inserter(texts));
  }
  std::vector<OutputBytes> outputs;
  for (const auto& [path, text] : texts) {
    outputs.push_back({path, TextBytes(text)});
  }
  auto published = PublishImports(root, start->previous, std::span(&batch, 1),
                                  outputs, force);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  Core::LogInfo("extract", "areas: {} converted, {} unchanged",
                report.converted, report.unchanged);
  return report;
}

}  // namespace VS::Extract
