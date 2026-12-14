#include "Extract/EffectPackageConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Core/Log.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kRawForm = "raw";
constexpr std::uint32_t kResidentPackage = 0;
constexpr std::string_view kResidentId = "effect.resident";
constexpr std::string_view kActionPrefix = "action.";
constexpr std::string_view kUntitledAction = "action.untitled-";
// A package block starts with {u16 size (with this word), u16 type}.
constexpr std::size_t kBlockHeaderBytes = 4;
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::uint32_t kStreamBlock = 13;
constexpr unsigned kByteBits = 8;

using Texts = std::vector<std::pair<std::string, std::string>>;

std::span<const std::byte> TextBytes(const std::string& text) {
  return std::as_bytes(std::span(text));
}

// Block 13's payload as the original holds it; empty when there is none.
std::vector<std::byte> StreamPayload(std::span<const std::byte> bytes) {
  std::size_t at = 0;
  while (at + kBlockHeaderBytes <= bytes.size()) {
    std::uint32_t header = 0;
    for (std::size_t index = 0; index < kBlockHeaderBytes; ++index) {
      header |= std::to_integer<std::uint32_t>(bytes[at + index])
                << (index * kByteBits);
    }
    const std::uint32_t type = header >> kBlockTypeShift;
    const std::size_t size = header & kBlockSizeMask;
    if (type == 0 || size < kBlockHeaderBytes || at + size > bytes.size()) {
      break;
    }
    if (type == kStreamBlock) {
      const auto payload =
          bytes.subspan(at + kBlockHeaderBytes, size - kBlockHeaderBytes);
      return {payload.begin(), payload.end()};
    }
    at += size;
  }
  return {};
}

// The document and import must reload as they were written, and the package
// must be one the runtime can play.
std::expected<void, std::string> CheckReload(const ConvertedEffect& effect,
                                             std::string_view where) {
  const auto& document = effect.document;
  const std::string text = Content::FormatEffectDocument(document);
  auto reloaded = Content::ParseEffectDocument(TextBytes(text), where);
  if (!reloaded) return std::unexpected(reloaded.error());
  if (reloaded->id != document.id || reloaded->package != document.package) {
    return std::unexpected(
        std::format("{}: the document does not reload as written", where));
  }
  const std::string import_text =
      Content::FormatEffectImport(document.id, effect.import);
  auto import =
      Content::ParseEffectImport(TextBytes(import_text), document.id, where);
  if (!import) return std::unexpected(import.error());
  if (*import != effect.import) {
    return std::unexpected(
        std::format("{}: the import does not reload as written", where));
  }
  return Content::ValidateEffectPackage(reloaded->package, where);
}

// Whether every file of `texts` under `root` already holds its text, so
// writing them loses no authored edit.
bool AlreadyWritten(const std::filesystem::path& root, const Texts& texts) {
  return std::ranges::all_of(texts, [&root](const auto& file) {
    const auto bytes = ReadFileBytes(root / Platform::Utf8Path(file.first));
    return bytes && std::ranges::equal(*bytes, TextBytes(file.second));
  });
}

// Per block type: the payload bytes and the bytes the imports patch, over
// every package.
struct BlockTotals {
  std::size_t packages = 0;
  std::size_t bytes = 0;
  std::size_t patched = 0;
};

void LogPatches(const std::map<std::uint8_t, BlockTotals>& totals) {
  for (const auto& [type, block] : totals) {
    Core::LogInfo("extract",
                  "effects: block {}: {} packages, {} bytes, {} patched", type,
                  block.packages, block.bytes, block.patched);
  }
}

Content::ConversionOutput OutputOf(
    std::string_view id, const SourceFile& source,
    std::vector<std::string> files,
    std::vector<Content::SourceDependency> dependencies) {
  return {.id = std::string(id),
          .source = source.path,
          .source_sha256 = HashOf(source),
          .converter = std::string(Content::kEffectPackageConverter.name),
          .files = std::move(files),
          .dependencies = std::move(dependencies),
          .unreferenced = false,
          .note =
              "Effect package: sprites bound to the converted effect "
              "textures, sprite programs, timelines, curves, particles, "
              "the effect script, parameters, transforms, vibrations and "
              "sound programs, and the audio stream by id. Reserved bits, "
              "gaps and padding are kept offline in the import.",
          .alias_of = {}};
}

// The packages files.tsv lists by number.
std::expected<std::map<std::uint32_t, std::string>, std::string> ListPackages(
    std::span<const Content::DataStore::Entry> entries) {
  std::map<std::uint32_t, std::string> packages;
  for (const auto& entry : entries) {
    const auto number = Content::EffectPackageNumber(entry.path);
    if (!number) continue;
    if (entry.form != kRawForm) {
      return std::unexpected(entry.path +
                             ": effect import requires a raw file");
    }
    packages.emplace(*number, entry.path);
  }
  return packages;
}

std::expected<Content::ActionCatalog, std::string> OriginalActions(
    const SourceFile& executable) {
  if (executable.bytes.size() < kActionSourceOffset + kActionSourceBytes) {
    return std::unexpected(executable.path +
                           ": too short to hold the action table");
  }
  auto actions =
      DecodeActions(std::span(executable.bytes)
                        .subspan(kActionSourceOffset, kActionSourceBytes));
  if (!actions) return std::unexpected(actions.error());
  return std::move(actions->definitions);
}
}  // namespace

std::expected<ConvertedEffect, std::string> ConvertEffectPackage(
    const SourceFile& file, std::string_view id,
    const Content::EffectTextureBinding* binding) {
  auto decoded = Content::DecodeEffectPackage(file.bytes, binding, file.path);
  if (!decoded) return std::unexpected(decoded.error());
  const std::vector<std::byte> stream_bytes = StreamPayload(file.bytes);
  const Content::EffectStreamBytes stream = [&stream_bytes](std::string_view)
      -> std::expected<std::vector<std::byte>, std::string> {
    return stream_bytes;
  };
  auto rebuilt = Content::EncodeEffectPackage(
      decoded->package, &decoded->import, stream, file.path);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (*rebuilt != file.bytes) {
    return std::unexpected(
        std::format("{}: the package and import do not rebuild it", file.path));
  }
  ConvertedEffect effect{
      .document = {.id = std::string(id),
                   .origin = Content::JsonSource{.source = file.path,
                                                 .source_sha256 = HashOf(file)},
                   .package = std::move(decoded->package)},
      .import = std::move(decoded->import),
      .blocks = std::move(decoded->blocks)};
  if (auto reloaded = CheckReload(effect, file.path); !reloaded) {
    return std::unexpected(reloaded.error());
  }
  return effect;
}

std::expected<std::map<std::uint32_t, std::string>, std::string>
NameEffectPackages(std::span<const std::uint32_t> numbers,
                   const Content::ActionCatalog& actions) {
  const std::set<std::uint32_t> listed(numbers.begin(), numbers.end());
  std::map<std::uint32_t, std::string> names;
  if (listed.contains(kResidentPackage)) {
    names.emplace(kResidentPackage, kResidentId);
  }
  for (const Content::ActionRule& action : actions.actions) {
    const std::uint32_t package = action.effect_package;
    if (package == kResidentPackage || !listed.contains(package) ||
        names.contains(package) || action.id.starts_with(kUntitledAction) ||
        !action.id.starts_with(kActionPrefix)) {
      continue;
    }
    names.emplace(
        package,
        std::format("{}{}", Content::kEffectIdPrefix,
                    std::string_view(action.id).substr(kActionPrefix.size())));
  }
  for (const std::uint32_t package : listed) {
    if (!names.contains(package)) {
      names.emplace(package, std::format("{}untitled-{:03}",
                                         Content::kEffectIdPrefix, package));
    }
  }
  std::map<std::string_view, std::uint32_t> owners;
  for (const auto& [package, id] : names) {
    if (const auto [owner, added] = owners.try_emplace(id, package); !added) {
      return std::unexpected(
          std::format("effect packages {} and {} are both named {}",
                      owner->second, package, id));
    }
  }
  return names;
}

namespace {
using PackageNames = std::map<std::uint32_t, std::string>;

// What every package's conversion reads beside its own file.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct EffectInputs {
  EffectPackageBindings bindings;
  PackageNames names;
  std::vector<Content::SourceDependency> dependencies;
};

std::expected<EffectInputs, std::string> ReadEffectInputs(
    const std::filesystem::path& root, const RunStart& start,
    const PackageNames& packages) {
  const SourceReader read = [&root](std::string_view path) {
    return ReadSource(root, path);
  };
  auto bindings = BindEffectPackages(start.entries, read);
  if (!bindings) return std::unexpected(bindings.error());
  std::vector<Content::SourceDependency> dependencies{
      {.source = std::string(kEffectPurgePath),
       .source_sha256 = bindings->purge_sha256}};
  // A disc without the executable has no action names to take.
  Content::ActionCatalog actions;
  if (std::ranges::contains(start.entries, Content::kActionSource,
                            &Content::DataStore::Entry::path)) {
    auto executable = ReadSource(root, Content::kActionSource);
    if (!executable) return std::unexpected(executable.error());
    auto original = OriginalActions(*executable);
    if (!original) return std::unexpected(original.error());
    actions = std::move(*original);
    dependencies.push_back({.source = std::string(Content::kActionSource),
                            .source_sha256 = HashOf(*executable)});
  }
  std::vector<std::uint32_t> numbers;
  for (const auto& [number, path] : packages) numbers.push_back(number);
  auto names = NameEffectPackages(numbers, actions);
  if (!names) return std::unexpected(names.error());
  return EffectInputs{.bindings = std::move(*bindings),
                      .names = std::move(*names),
                      .dependencies = std::move(dependencies)};
}

// A root without packages records the converter with no outputs, so the
// store finds it current.
std::expected<TableConversionReport, std::string> PublishNoEffects(
    const std::filesystem::path& root, const RunStart& start, bool force) {
  const std::array batches{
      StartBatch(start.previous, Content::kEffectPackageConverter.name,
                 Content::kEffectPackageConverter.version, force)};
  auto published = PublishBatches(root, start.previous, batches);
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{
      .converted = 0, .unchanged = 0, .removed = *published};
}

// One package's document and import, and the schema beside the resident's.
struct EffectTexts {
  Texts texts;
  std::vector<std::string> files;
};

EffectTexts TextsOf(std::uint32_t number, const ConvertedEffect& effect) {
  const std::string& id = effect.document.id;
  EffectTexts out{
      .texts = {{Content::EffectPath(id),
                 Content::FormatEffectDocument(effect.document)},
                {Content::EffectImportPath(id),
                 Content::FormatEffectImport(id, effect.import)}},
      .files = {Content::EffectPath(id), Content::EffectImportPath(id)}};
  if (number == kResidentPackage) {
    out.texts.emplace_back(std::string(Content::kEffectPackageSchemaPath),
                           Content::FormatEffectPackageSchema());
    out.files.emplace_back(Content::kEffectPackageSchemaPath);
  }
  return out;
}

void AddTotals(std::span<const Content::EffectBlockStats> blocks,
               std::map<std::uint8_t, BlockTotals>& totals) {
  for (const Content::EffectBlockStats& block : blocks) {
    BlockTotals& total = totals[block.type];
    ++total.packages;
    total.bytes += block.bytes;
    total.patched += block.patched;
  }
}
}  // namespace

std::expected<TableConversionReport, std::string> ConvertDiscEffects(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto packages = ListPackages(start->entries);
  if (!packages) return std::unexpected(packages.error());
  if (packages->empty()) return PublishNoEffects(root, *start, force);
  auto inputs = ReadEffectInputs(root, *start, *packages);
  if (!inputs) return std::unexpected(inputs.error());
  auto batch =
      StartBatch(start->previous, Content::kEffectPackageConverter.name,
                 Content::kEffectPackageConverter.version, force);
  TableConversionReport report;
  Texts texts;
  std::map<std::uint8_t, BlockTotals> totals;
  for (const auto& [number, path] : *packages) {
    auto file = ReadSource(root, path);
    if (!file) return std::unexpected(file.error());
    const auto bound = inputs->bindings.packages.find(path);
    auto effect = ConvertEffectPackage(
        *file, inputs->names.at(number),
        bound == inputs->bindings.packages.end() ? nullptr : &bound->second);
    if (!effect) return std::unexpected(effect.error());
    AddTotals(effect->blocks, totals);
    EffectTexts written = TextsOf(number, *effect);
    auto write = RecordAuthoringOutput(
        start->previous, root, batch,
        OutputOf(effect->document.id, *file, std::move(written.files),
                 inputs->dependencies),
        force || AlreadyWritten(root, written.texts));
    if (!write) return std::unexpected(write.error());
    if (!*write) {
      ++report.unchanged;
      continue;
    }
    ++report.converted;
    std::ranges::move(written.texts, std::back_inserter(texts));
  }
  if (auto wrote = WriteTextFiles(root, texts); !wrote) {
    return std::unexpected(wrote.error());
  }
  const std::array batches{batch};
  auto published = PublishBatches(root, start->previous, batches);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  LogPatches(totals);
  Core::LogInfo("extract", "effects: {} converted, {} unchanged, {} removed",
                report.converted, report.unchanged, report.removed);
  return report;
}
}  // namespace VS::Extract
