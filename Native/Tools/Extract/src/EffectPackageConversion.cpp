#include "Extract/EffectPackageConversion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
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
#include "Content/EmbeddedAudio.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/SequenceDirectory.hpp"
#include "Core/Log.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kRawForm = "raw";
constexpr std::uint32_t kResidentPackage = 0;
constexpr std::string_view kResidentId = "effect.resident";
// A package block starts with {u16 size (with this word), u16 type}.
constexpr std::size_t kBlockHeaderBytes = 4;
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::uint32_t kStreamBlock = 13;
constexpr unsigned kByteBits = 8;

using Files = std::vector<Content::ImageFile>;
using Json = Content::JsonDocument;
template <class T>
using Result = std::expected<T, std::string>;

std::span<const std::byte> TextBytes(const std::string& text) {
  return std::as_bytes(std::span(text));
}

Content::ImageFile TextFile(std::string path, const std::string& text) {
  const auto bytes = TextBytes(text);
  return {.name = std::move(path), .bytes = {bytes.begin(), bytes.end()}};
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

Result<void> ConvertSounds(ConvertedEffect& effect) {
  auto& package = effect.document.package;
  if (!package.sound_programs) return {};
  const auto& programs = *package.sound_programs;
  Content::EffectSoundSequences sounds(programs.size());
  for (std::size_t index = 0; index < programs.size(); ++index) {
    if (!programs[index]) continue;
    const auto id =
        std::format("sequence.sfx.{}.sound-{}", effect.document.id, index);
    auto files = Content::EncodeEmbeddedAudio(
        *programs[index], Content::SequenceSource::kEffect, id);
    if (!files) {
      return std::unexpected(std::format("{}: /sound_programs/{}: {}",
                                         effect.document.id, index,
                                         files.error()));
    }
    std::ranges::move(*files, std::back_inserter(effect.audio_files));
    sounds[index] = Content::EmbeddedAudio{.id = id, .sequence = {}};
  }
  package.sound_programs.reset();
  package.sound_sequences = std::move(sounds);
  return {};
}

// Rebuild only from the reloaded documents, including the effect's own
// sequence files. The separately converted block 13 stream is unchanged.
Result<void> CheckReload(ConvertedEffect& effect, const SourceFile& file) {
  const auto& where = file.path;
  const auto& document = effect.document;
  const auto read = Content::FileListReader(effect.audio_files);
  const std::string text = Content::FormatEffectDocument(document);
  auto reloaded = Content::ParseEffectDocument(TextBytes(text), where, read);
  if (!reloaded) return std::unexpected(reloaded.error());
  if (reloaded->id != document.id || reloaded->origin != document.origin ||
      reloaded->package != document.package) {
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
  const auto stream_bytes = StreamPayload(file.bytes);
  const Content::EffectStreamBytes stream =
      [&stream_bytes](std::string_view) -> Result<std::vector<std::byte>> {
    return stream_bytes;
  };
  auto rebuilt = Content::EncodeEffectPackage(reloaded->package, &*import,
                                              stream, where, read);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (*rebuilt != file.bytes) {
    return std::unexpected(
        std::format("{}: the package and import do not rebuild it", where));
  }
  effect.document = std::move(*reloaded);
  return {};
}

// Whether writing every file loses no authored edit.
bool AlreadyWritten(const Content::ImageFileReader& read, const Files& files) {
  return std::ranges::all_of(files, [&read](const auto& file) {
    const auto bytes = read(file.name);
    return bytes && *bytes == file.bytes;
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
              "the effect script, parameters, transforms, vibrations, "
              "named sound sequences, and the audio stream by id. Reserved "
              "bits, layouts, gaps and padding are kept offline.",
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
}  // namespace

std::expected<ConvertedEffect, std::string> ConvertEffectPackage(
    const SourceFile& file, std::string_view id,
    const EffectPackageBinding* binding) {
  const Content::EffectTextureBinding* textures =
      binding != nullptr && (!binding->textures.pages.empty() ||
                             binding->textures.palette.has_value())
          ? &binding->textures
          : nullptr;
  auto decoded = Content::DecodeEffectPackage(file.bytes, textures, file.path);
  if (!decoded) return std::unexpected(decoded.error());
  if (binding != nullptr) decoded->package.behaviors = binding->behaviors;
  ConvertedEffect effect{
      .document = {.id = std::string(id),
                   .origin = Content::JsonSource{.source = file.path,
                                                 .source_sha256 = HashOf(file)},
                   .package = std::move(decoded->package)},
      .import = std::move(decoded->import),
      .blocks = std::move(decoded->blocks),
      .audio_files = {}};
  if (auto sounds = ConvertSounds(effect); !sounds) {
    return std::unexpected(sounds.error());
  }
  if (auto reloaded = CheckReload(effect, file); !reloaded) {
    return std::unexpected(reloaded.error());
  }
  return effect;
}

std::expected<std::map<std::uint32_t, std::string>, std::string>
NameEffectPackages(std::span<const std::uint32_t> numbers,
                   const Content::EffectIds& played) {
  const std::set<std::uint32_t> listed(numbers.begin(), numbers.end());
  std::map<std::uint32_t, std::string> names;
  for (const std::uint32_t package : listed) {
    names.emplace(package, package == kResidentPackage
                               ? std::string(kResidentId)
                               : PlayedEffectId(played, package));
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
  EffectImageRoles images;
};

Result<void> BindImageRoles(EffectInputs& inputs) {
  std::set<std::string> used;
  const auto assign = [&](std::string& image, std::string id) -> Result<void> {
    if (!used.insert(id).second || !inputs.images.emplace(image, id).second) {
      return std::unexpected(image + ": ambiguous effect image role " + id);
    }
    image = std::move(id);
    return {};
  };
  for (auto& [source, binding] : inputs.bindings.packages) {
    const auto number = Content::EffectPackageNumber(source);
    if (!number || !inputs.names.contains(*number)) {
      return std::unexpected(source + ": effect image has no package");
    }
    const auto& name = inputs.names.at(*number);
    for (auto& page : binding.textures.pages) {
      if (auto named = assign(page.image,
                              std::format("image.{}.page-{}", name, page.slot));
          !named) {
        return named;
      }
    }
    if (auto& palette = binding.textures.palette) {
      if (auto named = assign(palette->image, "image." + name + ".palette");
          !named) {
        return named;
      }
    }
  }
  return {};
}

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
  Content::EffectIds played;
  const bool has_actions = std::ranges::contains(
      start.entries, Content::kActionSource, &Content::DataStore::Entry::path);
  if (has_actions) {
    auto executable = ReadSource(root, Content::kActionSource);
    if (!executable) return std::unexpected(executable.error());
    auto original = DecodeDiscActions(*executable);
    if (!original) return std::unexpected(original.error());
    played = std::move(original->effects);
    dependencies.push_back({.source = std::string(Content::kActionSource),
                            .source_sha256 = HashOf(*executable)});
  }
  std::vector<std::uint32_t> numbers;
  for (const auto& [number, path] : packages) numbers.push_back(number);
  auto names = NameEffectPackages(numbers, played);
  if (!names) return std::unexpected(names.error());
  EffectInputs inputs{.bindings = std::move(*bindings),
                      .names = std::move(*names),
                      .dependencies = std::move(dependencies),
                      .images = {}};
  if (has_actions) {
    if (auto roles = BindImageRoles(inputs); !roles) {
      return std::unexpected(roles.error());
    }
  }
  return inputs;
}

// A single manifest owner for the document, import, resident schema and all
// its sound files. The effect identity table still sees one id per package.
Files FilesOf(std::uint32_t number, ConvertedEffect& effect) {
  const std::string& id = effect.document.id;
  Files out;
  out.push_back(TextFile(Content::EffectPath(id),
                         Content::FormatEffectDocument(effect.document)));
  out.push_back(TextFile(Content::EffectImportPath(id),
                         Content::FormatEffectImport(id, effect.import)));
  if (number == kResidentPackage) {
    out.push_back(TextFile(std::string(Content::kEffectPackageSchemaPath),
                           Content::FormatEffectPackageSchema()));
  }
  std::ranges::move(effect.audio_files, std::back_inserter(out));
  return out;
}

Result<void> CheckDocument(const Content::ImageFileReader& read,
                           const std::string& id) {
  const auto path = Content::EffectPath(id);
  auto bytes = read(path);
  if (!bytes) return std::unexpected(path + ": missing effect document");
  auto parsed = Content::ParseEffectDocument(*bytes, path, read);
  if (!parsed) return std::unexpected(parsed.error());
  if (parsed->id != id) {
    return std::unexpected(path + ": expected effect id " + id);
  }
  return {};
}

// Replace only the v4 converter's untouched hex slots. Reconstruct each
// original slot from the new files, not from the author's old document.
Result<void> MigrateSounds(Json& slots, const Content::EffectPackage& package,
                           const Content::ImageFileReader& read,
                           const std::string& path) {
  const auto& sounds = package.sound_sequences;
  if (!sounds && slots.is_null()) return {};
  const auto edited = [&] {
    return std::unexpected(path +
                           ": edited legacy sound_programs; preserve "
                           "edits before using --force");
  };
  if (!sounds || !slots.is_array() || slots.size() != sounds->size()) {
    return edited();
  }
  for (std::size_t index = 0; index < sounds->size(); ++index) {
    const auto& sound = (*sounds)[index];
    if (!sound) {
      if (!slots[index].is_null()) return edited();
      continue;
    }
    auto bytes = Content::RebuildEmbeddedAudio(read, *sound);
    if (!bytes) return std::unexpected(bytes.error());
    if (slots[index] != source_bytes::Hex(*bytes)) return edited();
    slots[index] = sound->id;
  }
  return {};
}

// The resident owns the generated schema. Do not silently overwrite a
// locally modified copy when replacing the legacy hex field.
Result<void> CheckLegacySchema(const Content::ImageFileReader& previous,
                               const Files& files) {
  const auto schema = std::ranges::find(
      files, Content::kEffectPackageSchemaPath, &Content::ImageFile::name);
  if (schema == files.end()) return {};
  const auto old = previous(schema->name);
  if (old == schema->bytes) return {};
  auto legacy = Content::ParseJsonText(schema->bytes, schema->name);
  if (!legacy) return std::unexpected(legacy.error());
  const Json::json_pointer bank(
      "/$defs/effect_package/properties/sound_programs/anyOf/1");
  const Json hex{{"type", "string"}, {"pattern", "^([0-9a-f]{2})*$"}};
  const Json item{{"anyOf", Json::array({Json{{"type", "null"}}, hex})}};
  legacy->at(bank) = {{"type", "array"}, {"items", item}};
  if (!old || !std::ranges::equal(
                  *old, TextBytes(Content::FormatJsonText(*legacy) + "\n"))) {
    return std::unexpected(schema->name +
                           ": changed schema; preserve edits before --force");
  }
  return {};
}

Result<void> MigrateDocument(const Content::ImageFileReader& previous,
                             const ConvertedEffect& effect, Files& files) {
  if (auto schema = CheckLegacySchema(previous, files); !schema) {
    return schema;
  }
  auto& document = files.front();
  const auto& path = document.name;
  auto bytes = previous(path);
  if (!bytes) return std::unexpected(path + ": missing legacy document");
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  const Json::json_pointer slots("/package/sound_programs");
  if (!json->contains(slots)) {
    return std::unexpected(path + ": expected a legacy effect document");
  }
  const auto read = Content::FileListReader(files);
  if (auto migrated =
          MigrateSounds(json->at(slots), effect.document.package, read, path);
      !migrated) {
    return migrated;
  }
  if (effect.document.package.sound_sequences) {
    document = TextFile(path, Content::FormatJsonText(*json) + "\n");
  } else {
    document.bytes = std::move(*bytes);
  }
  const auto& import = files.at(1);
  if (previous(import.name) != import.bytes) {
    return std::unexpected(import.name +
                           ": missing or changed effect import; preserve "
                           "edits before using --force");
  }
  return CheckDocument(read, effect.document.id);
}

Result<bool> PrepareEffect(const std::filesystem::path& root,
                           const Content::ConversionManifest& previous,
                           ConverterBatch& batch,
                           Content::ConversionOutput output,
                           const ConvertedEffect& effect, Files& files,
                           bool force) {
  const auto read = Content::DirectoryFileReader(root);
  const auto& id = effect.document.id;
  const auto* prior = previous.Find(id);
  const bool identical = prior && !force && AlreadyWritten(read, files);
  auto write = RecordAuthoringOutput(previous, root, batch, std::move(output),
                                     force || identical);
  if (!write) return std::unexpected(write.error());
  if (force || !prior || identical) return write;
  if (!*write) {
    if (auto valid = CheckDocument(read, id); !valid) {
      return std::unexpected(valid.error());
    }
    for (const auto& file : files) {
      if (file.name.contains("/import/") && read(file.name) != file.bytes) {
        return std::unexpected(file.name +
                               ": changed offline import; "
                               "preserve edits before --force");
      }
    }
    return false;
  }
  constexpr std::uint32_t kLegacyVersion = 4;
  const auto version = previous.converters.find(batch.name);
  if (version == previous.converters.end() ||
      version->second != kLegacyVersion ||
      std::ranges::any_of(
          prior->files,
          [](const auto& path) { return path.starts_with("audio/"); }) ||
      !PresentOutput(root, prior)) {
    return std::unexpected(id +
                           ": incomplete or changed effect output; "
                           "preserve edits before using --force");
  }
  if (auto migrated = MigrateDocument(read, effect, files); !migrated) {
    return std::unexpected(migrated.error());
  }
  return true;
}

Result<std::size_t> PublishEffects(const std::filesystem::path& root,
                                   const Content::ConversionManifest& previous,
                                   const ConverterBatch& batch,
                                   const Files& pending, bool force) {
  // A removed or renamed package could otherwise delete edited sounds.
  if (!force) {
    std::set<std::string_view> retained;
    for (const auto& output : batch.outputs) {
      retained.insert(output.files.begin(), output.files.end());
    }
    for (const auto& old : previous.outputs) {
      if (old.converter != batch.name) continue;
      for (const auto& path : old.files) {
        if (!retained.contains(path) &&
            std::filesystem::exists(root / Platform::Utf8Path(path))) {
          return std::unexpected(path +
                                 ": refusing to remove effect files; "
                                 "preserve edits before using --force");
        }
      }
    }
  }
  std::vector<OutputBytes> files;
  for (const auto& file : pending) files.push_back({file.name, file.bytes});
  return PublishPreparedBatches(root, previous, std::span(&batch, 1), files);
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

Result<EffectImageRoles> ReadEffectImageRoles(const std::filesystem::path& root,
                                              const RunStart& start) {
  using Entry = Content::DataStore::Entry;
  if (!std::ranges::contains(start.entries, Content::kActionSource,
                             &Entry::path) ||
      !std::ranges::contains(start.entries, kEffectPurgePath, &Entry::path)) {
    return EffectImageRoles{};
  }
  auto packages = ListPackages(start.entries);
  if (!packages) return std::unexpected(packages.error());
  if (packages->empty()) return EffectImageRoles{};
  auto inputs = ReadEffectInputs(root, start, *packages);
  if (!inputs) return std::unexpected(inputs.error());
  return std::move(inputs->images);
}

namespace {
bool RenameImageFields(Json& object, const EffectImageRoles& roles) {
  bool changed = false;
  for (auto& [field, value] : object.items()) {
    if (value.is_structured()) {
      if (RenameImageFields(value, roles)) changed = true;
    } else if (field == "image" && value.is_string()) {
      const auto it = roles.find(value.get<std::string>());
      if (it != roles.end()) {
        value = it->second;
        changed = true;
      }
    }
  }
  return changed;
}

bool IsPreviousSurface(const Content::ConversionOutput& output) {
  if (output.converter != kFbtTextureConverterName &&
      output.converter != kFbcPaletteConverterName) {
    return false;
  }
  const auto id = output.converter == kFbtTextureConverterName
                      ? ImageIdForDiscPath(output.source)
                      : FbcPaletteIdForDiscPath(output.source);
  return id && output.id == *id;
}
}  // namespace

Result<bool> NameEffectImages(Content::ImageFile& document,
                              std::string_view owner,
                              const EffectImageRoles& roles) {
  auto json = Content::ParseJsonText(document.bytes, document.name);
  if (!json) return std::unexpected(json.error());
  if (!json->contains("id") || json->at("id") != std::string(owner)) {
    return std::unexpected(document.name +
                           ": mismatched image or package identity");
  }
  const auto name = roles.find(owner);
  if (name != roles.end()) json->at("id") = name->second;
  if (!RenameImageFields(*json, roles) && name == roles.end()) return false;
  document = TextFile(document.name, Content::FormatJsonText(*json) + "\n");
  return true;
}

Result<void> NameEffectOutputs(ConverterBatch& batch,
                               const EffectImageRoles& roles) {
  if (roles.empty()) return {};
  std::vector<Content::ConversionOutput> aliases;
  for (auto& output : batch.outputs) {
    auto old = batch.name == kFbtTextureConverterName
                   ? ImageIdForDiscPath(output.source)
                   : FbcPaletteIdForDiscPath(output.source);
    if (!old) return std::unexpected(old.error());
    const auto named = roles.find(*old);
    if (named == roles.end()) continue;
    if (output.id != *old && output.id != named->second) {
      return std::unexpected(output.id + ": conflicting surface identity");
    }
    output.id = named->second;
    if (auto it = roles.find(output.alias_of); it != roles.end()) {
      output.alias_of = it->second;
    }
    auto alias = AliasOutputOf(output, *old);
    // A shared page has two names for the same source, not an alias chain.
    if (!output.alias_of.empty()) {
      alias.alias_of = output.alias_of;
      alias.note = "Compatibility alias of " + alias.alias_of;
    }
    aliases.push_back(std::move(alias));
  }
  std::ranges::move(aliases, std::back_inserter(batch.outputs));
  return {};
}

namespace {
Result<void> StageSurfaces(const std::filesystem::path& root,
                           const Content::ConversionManifest& previous,
                           const EffectImageRoles& roles, ConverterBatch& batch,
                           Files& pending) {
  const bool effects = batch.name == Content::kEffectPackageConverter.name;
  for (const auto& output : previous.outputs) {
    if (output.converter != batch.name) continue;
    if (!effects && IsPreviousSurface(output)) {
      const auto named = roles.find(output.id);
      if (named == roles.end()) {
        return std::unexpected(output.id + ": no package binding for surface");
      }
      if (previous.Find(named->second)) {
        return std::unexpected(output.id +
                               ": surface destination already registered");
      }
    }
    batch.outputs.push_back(output);
    if (!output.alias_of.empty()) continue;
    for (const auto& path : output.files) {
      if (effects ? path != Content::EffectPath(output.id)
                  : !path.ends_with(Content::kImageSidecarSuffix)) {
        continue;
      }
      auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
      if (!bytes) return std::unexpected(bytes.error());
      Content::ImageFile doc{path, *std::move(bytes)};
      auto changed = NameEffectImages(doc, output.id, roles);
      if (!changed) return std::unexpected(changed.error());
      if (!*changed) continue;
      if (auto owned = CheckAuthoringOwnership(previous, root, output, false);
          !owned) {
        return owned;
      }
      pending.push_back(std::move(doc));
    }
  }
  if (effects) return {};
  return NameEffectOutputs(batch, roles);
}
}  // namespace

Result<std::size_t> UpgradeEffectImages(const std::filesystem::path& root) {
  auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous ||
      std::ranges::none_of((**previous).outputs, [](const auto& output) {
        return output.alias_of.empty() && IsPreviousSurface(output);
      })) {
    return 0;
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto names = ReadEffectImageRoles(root, *start);
  if (!names) return std::unexpected(names.error());
  if (names->empty()) return 0;
  Files pending;
  std::vector<ConverterBatch> batches;
  for (const auto converter :
       {kFbtTextureConverterName, kFbcPaletteConverterName,
        Content::kEffectPackageConverter.name}) {
    auto version = start->previous.converters.find(converter);
    if (version == start->previous.converters.end()) continue;
    auto& batch = batches.emplace_back(
        StartBatch(start->previous, converter, version->second, false));
    if (auto staged =
            StageSurfaces(root, start->previous, *names, batch, pending);
        !staged) {
      return std::unexpected(staged.error());
    }
  }
  std::vector<OutputBytes> files;
  for (const auto& file : pending) files.push_back({file.name, file.bytes});
  auto published =
      PublishPreparedBatches(root, start->previous, batches, files);
  if (!published) return std::unexpected(published.error());
  return files.size() + 1;
}

std::expected<TableConversionReport, std::string> ConvertDiscEffects(
    const std::filesystem::path& root, bool force) {
  if (auto upgrade = UpgradeSceneEffectIds(root); !upgrade) {
    return std::unexpected(upgrade.error());
  }
  if (auto images = UpgradeEffectImages(root); !images) {
    return std::unexpected(images.error());
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto packages = ListPackages(start->entries);
  if (!packages) return std::unexpected(packages.error());
  auto batch =
      StartBatch(start->previous, Content::kEffectPackageConverter.name,
                 Content::kEffectPackageConverter.version, force);
  if (packages->empty()) {
    auto published = PublishEffects(root, start->previous, batch, {}, force);
    if (!published) return std::unexpected(published.error());
    return TableConversionReport{
        .converted = 0, .unchanged = 0, .removed = *published};
  }
  auto inputs = ReadEffectInputs(root, *start, *packages);
  if (!inputs) return std::unexpected(inputs.error());
  TableConversionReport report;
  Files pending;
  const auto roles = ImportedEffectRenames();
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
    Files files = FilesOf(number, *effect);
    std::vector<std::string> names;
    for (const auto& item : files) names.push_back(item.name);
    auto output = OutputOf(effect->document.id, *file, std::move(names),
                           inputs->dependencies);
    auto write = PrepareEffect(root, start->previous, batch, std::move(output),
                               *effect, files, force);
    if (!write) return std::unexpected(write.error());
    auto legacy = std::format("effect.untitled-{:03}", number);
    if (const auto found = roles.find(legacy);
        found != roles.end() && found->second == effect->document.id) {
      batch.outputs.push_back(
          AliasOutputOf(batch.outputs.back(), std::move(legacy)));
    }
    if (!*write) {
      ++report.unchanged;
      continue;
    }
    ++report.converted;
    std::ranges::move(files, std::back_inserter(pending));
  }
  auto published = PublishEffects(root, start->previous, batch, pending, force);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  LogPatches(totals);
  Core::LogInfo("extract", "effects: {} converted, {} unchanged, {} removed",
                report.converted, report.unchanged, report.removed);
  return report;
}
}  // namespace VS::Extract
