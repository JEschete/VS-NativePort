// The esq-json converter (EsqConversion.hpp).
#include "Extract/EsqConversion.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
using Content::AnimationSetDocument;
using Content::ConversionOutput;
using Content::DataStore;
using Content::EsqEntry;
using Content::EsqFile;
using Content::ImageFile;
using Content::kSeqEventLengthCount;
using Content::kSeqEventLengthsAt;
using Content::SourceDependency;

namespace {
namespace fs = std::filesystem;
using Check = std::expected<void, std::string>;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kRawForm = "raw";
constexpr std::uint32_t kByteBits = 8;
constexpr int kHexBase = 16;

// BATTLE.PRG's shared set tables (ActorAssets.cpp SequenceFile and
// BindSharedActorSequence): the kind each model number binds by, then each
// set's first sector (halfwords, from kSetFirstSector) and sector count
// (bytes), by set number. The game reads a model's kind from the kind table
// without a bound, so a model number past 255 reads the set tables' bytes.
// decomp: D_800E8960 (src/BATTLE/BATTLE.PRG/30DB0.c:61)
constexpr std::size_t kKindTableAt = 0x80160;
// decomp: D_800E8A60 (D_800E8A60@BATTLE/BATTLE.PRG)
constexpr std::size_t kSetOffsetsAt = 0x80260;
// decomp: D_800E8B40 (D_800E8B40@BATTLE/BATTLE.PRG)
constexpr std::size_t kSetSectorsAt = 0x80340;
constexpr std::size_t kSetCount = 112;
constexpr auto kKindTableBytes = kSetSectorsAt + kSetCount - kKindTableAt;
constexpr std::uint32_t kSetFirstSector = 0x19797;
constexpr auto kProgramBytes = kSeqEventLengthsAt + kSeqEventLengthCount;
static_assert(kKindTableAt + kKindTableBytes <= kSeqEventLengthsAt);

// A model a set may bind.
struct SetModel {
  std::string path;
  std::string id;  // its semantic model id (ModelNaming.hpp)
  std::string source_sha256;
  Content::AnimationSkeleton skeleton;
};

// What the sets convert from: every ESQ files.tsv lists, with BATTLE.PRG and
// the models (by number) when it lists any.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct SetSources {
  std::vector<SourceFile> sets;
  std::optional<SourceFile> program;
  std::map<std::int32_t, SetModel> models;
};

// The model number `path` names when it is a model the game loads by number
// (OBJ/4F.SHP -> 79).
std::optional<std::int32_t> ModelNumberOf(std::string_view path) {
  const auto stem = DiscStemOf(path, Content::kShpExtension);
  if (!stem) return std::nullopt;
  std::int32_t number = 0;
  const char* const end = stem->data() + stem->size();
  const auto [last, error] =
      std::from_chars(stem->data(), end, number, kHexBase);
  if (error != std::errc() || last != end || ShpLenderPath(number) != path) {
    return std::nullopt;
  }
  return number;
}

Result<SetModel> ModelOf(const SourceFile& source, std::string id) {
  auto bones = Content::DecodeShpBones(source.bytes);
  if (!bones) {
    return std::unexpected(std::format("{}: {}", source.path, bones.error()));
  }
  return SetModel{.path = source.path,
                  .id = std::move(id),
                  .source_sha256 = HashOf(source),
                  .skeleton = Content::AnimationSkeletonOf(*bones)};
}

// Reads the models only when there are sets to bind them.
Result<SetSources> ReadSetSources(
    const fs::path& root, const std::vector<DataStore::Entry>& entries) {
  SetSources sources;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    const bool set = entry.path.ends_with(Content::kEsqExtension);
    if (!set && entry.path != kBattleProgramPath) continue;
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    if (set) {
      sources.sets.push_back(std::move(*source));
    } else {
      sources.program = std::move(*source);
    }
  }
  if (sources.sets.empty()) return sources;
  auto identities = ReadModelIdentities(root, entries);
  if (!identities) return std::unexpected(identities.error());
  for (const DataStore::Entry& entry : entries) {
    const auto number = ModelNumberOf(entry.path);
    if (entry.form != kRawForm || !number) continue;
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    auto identity = IdentityOf(identities->characters, entry.path);
    if (!identity) return std::unexpected(identity.error());
    auto model = ModelOf(*source, (*identity)->id);
    if (!model) return std::unexpected(model.error());
    sources.models.emplace(*number, std::move(*model));
  }
  return sources;
}

std::uint32_t ProgramByte(const SourceFile& program, std::size_t at) {
  return std::to_integer<std::uint32_t>(program.bytes[at]);
}

std::uint32_t ProgramHalfword(const SourceFile& program, std::size_t at) {
  return ProgramByte(program, at) | (ProgramByte(program, at + 1) << kByteBits);
}

// Every set has a set table entry (SharedSetFiles checks the entries).
Check CheckSetTables(const SourceFile& program,
                     const std::map<std::uint32_t, std::string>& set_files,
                     const SetSources& sources) {
  std::set<std::string_view> named;
  for (const auto& [number, path] : set_files) named.insert(path);
  for (const SourceFile& set : sources.sets) {
    if (!named.contains(set.path)) {
      return std::unexpected(
          std::format("{} is named by no entry of {}'s set tables", set.path,
                      program.path));
    }
  }
  return {};
}

// The game reads selectors as signed halfwords.
std::int32_t SelectorOf(const EsqEntry& entry) {
  return static_cast<std::int16_t>(entry.selector);
}

// The kind the game binds model `number` by, if it reads one.
std::optional<std::int32_t> KindOf(const SourceFile& program,
                                   std::int32_t number) {
  if (number < 0 || static_cast<std::size_t>(number) >= kKindTableBytes) {
    return std::nullopt;
  }
  return static_cast<std::int32_t>(
      ProgramByte(program, kKindTableAt + static_cast<std::size_t>(number)));
}

Check CheckSelectors(const SourceFile& set, const EsqFile& file) {
  for (std::size_t later = 1; later < file.entries.size(); ++later) {
    for (std::size_t earlier = 0; earlier < later; ++earlier) {
      if (file.entries[earlier].selector == file.entries[later].selector) {
        return std::unexpected(std::format(
            "{}: entry {} repeats entry {}'s selector {}, so the "
            "game would never use it",
            set.path, later, earlier, file.entries[later].selector));
      }
    }
  }
  return {};
}

// A model an entry binds, by the number the game knows it by.
struct BoundModel {
  std::int32_t number = 0;
  const SetModel* model = nullptr;
};

// The models each entry binds, as the game binds them: a model takes the first
// entry whose selector is its kind or its number. The converter records the
// result as each entry's explicit actor models.
std::vector<std::vector<BoundModel>> BoundModels(const EsqFile& file,
                                                 const SourceFile& program,
                                                 const SetSources& sources) {
  std::vector<std::vector<BoundModel>> bound(file.entries.size());
  for (const auto& [number, model] : sources.models) {
    const std::optional<std::int32_t> kind = KindOf(program, number);
    const auto entry =
        std::ranges::find_if(file.entries, [&](const EsqEntry& candidate) {
          const std::int32_t selector = SelectorOf(candidate);
          return selector == number || selector == kind;
        });
    if (entry != file.entries.end()) {
      bound[static_cast<std::size_t>(entry - file.entries.begin())].push_back(
          {.number = number, .model = &model});
    }
  }
  return bound;
}

// BATTLE.PRG and the models the set binds, sorted by source, with each entry's
// skeleton, actor models and texture row model (empty when it has no texture
// row), by entry. Every entry binds a model with its bones, and a texture row
// is for a model number.
struct SetBindings {
  std::vector<SourceDependency> dependencies{};
  std::vector<Content::AnimationSkeleton> skeletons{};
  std::vector<std::vector<Content::AnimationSetActorModel>> actor_models{};
  std::vector<std::string> texture_models{};
};

Result<Content::AnimationSetActorModel> ActorModelOf(const BoundModel& bound) {
  if (!std::in_range<std::uint16_t>(bound.number)) {
    return std::unexpected(std::format("{} has no 16-bit model number {}",
                                       bound.model->path, bound.number));
  }
  return Content::AnimationSetActorModel{
      .model_id = bound.model->id,
      .legacy_model_id = static_cast<std::uint16_t>(bound.number)};
}

Result<SetBindings> SetDependencies(const SourceFile& set, const EsqFile& file,
                                    const SourceFile& program,
                                    const SetSources& sources) {
  SetBindings bindings;
  bindings.skeletons.resize(file.entries.size());
  bindings.actor_models.resize(file.entries.size());
  bindings.texture_models.resize(file.entries.size());
  bindings.dependencies.push_back(
      {.source = program.path, .source_sha256 = HashOf(program)});
  const auto bound = BoundModels(file, program, sources);
  for (std::size_t index = 0; index < file.entries.size(); ++index) {
    const EsqEntry& entry = file.entries[index];
    if (bound[index].empty()) {
      return std::unexpected(
          std::format("{}: entry {} (selector {}) binds no model files.tsv "
                      "lists",
                      set.path, index, entry.selector));
    }
    for (const BoundModel& binding : bound[index]) {
      const SetModel* model = binding.model;
      if (model->skeleton.size() != entry.animation.bones) {
        return std::unexpected(std::format(
            "{}: entry {} (selector {}) animates {} bones, but {} has {}",
            set.path, index, entry.selector, entry.animation.bones, model->path,
            model->skeleton.size()));
      }
      auto& skeleton = bindings.skeletons[index];
      if (skeleton.empty()) {
        skeleton = model->skeleton;
      } else if (skeleton != model->skeleton) {
        return std::unexpected(
            std::format("{}: selector {} binds incompatible joint hierarchies",
                        set.path, entry.selector));
      }
      bindings.dependencies.push_back(
          {.source = model->path, .source_sha256 = model->source_sha256});
      auto actor = ActorModelOf(binding);
      if (!actor) return std::unexpected(actor.error());
      bindings.actor_models[index].push_back(std::move(*actor));
    }
    if (entry.texture_row) {
      const auto texture = sources.models.find(SelectorOf(entry));
      if (texture == sources.models.end()) {
        return std::unexpected(
            std::format("{}: entry {} gives texture row {} to selector {}, "
                        "which is no model number files.tsv lists",
                        set.path, index, *entry.texture_row, entry.selector));
      }
      bindings.texture_models[index] = texture->second.id;
    }
  }
  std::ranges::sort(bindings.dependencies, {}, &SourceDependency::source);
  return bindings;
}

Result<EsqFile> DecodeSet(const SourceFile& set,
                          std::span<const std::uint8_t> event_lengths) {
  auto file = Content::DecodeEsqFile(set.bytes, event_lengths);
  if (!file) {
    return std::unexpected(std::format("{}: {}", set.path, file.error()));
  }
  return file;
}

using TextureRegion = std::optional<Content::AnimationSetTextureBinding>;
using TextureRegions = std::vector<TextureRegion>;

// Gives each texture region (by entry) to the actor model its entry's
// selector names: the game gave a row only to the model whose number selected
// the entry.
Check AttachTextureRegions(AnimationSetDocument& document,
                           TextureRegions regions, const std::string& where) {
  for (std::size_t index = 0; index < regions.size(); ++index) {
    const auto& selector = document.entries.at(index).source_selector;
    if (!regions[index] || !selector) continue;
    Content::AnimationSetActorModel* named = nullptr;
    for (auto& entry : document.entries) {
      const auto found =
          std::ranges::find(entry.actor_models, *selector,
                            &Content::AnimationSetActorModel::legacy_model_id);
      if (found != entry.actor_models.end()) named = &*found;
    }
    if (named == nullptr) {
      return std::unexpected(
          std::format("{}: entries[{}] gives a texture region to legacy "
                      "model {}, which no entry lists",
                      where, index, *selector));
    }
    named->texture_region = std::move(regions[index]);
  }
  return {};
}

// The set `conversion` plans: each entry's provenance, skeleton and actor
// models, a texture row giving the model its selector names that model's own
// region.
Result<AnimationSetDocument> DocumentOf(const EsqConversion& conversion) {
  auto file = DecodeSet(conversion.set, conversion.events.lengths);
  if (!file) return std::unexpected(file.error());
  const std::size_t count = file->entries.size();
  if (conversion.skeletons.size() != count ||
      conversion.actor_models.size() != count ||
      conversion.texture_models.size() != count) {
    return std::unexpected(conversion.set.path +
                           ": the planned bindings do not match its entries");
  }
  AnimationSetDocument document{.source = conversion.set.path,
                                .source_sha256 = HashOf(conversion.set),
                                .entries = {}};
  TextureRegions regions;
  for (std::size_t index = 0; index < count; ++index) {
    EsqEntry& entry = file->entries[index];
    TextureRegion region;
    if (entry.texture_row) {
      region = Content::AnimationSetTextureBinding{
          .model_id = conversion.texture_models[index]};
    }
    regions.push_back(std::move(region));
    document.entries.push_back({.source_selector = entry.selector,
                                .source_texture_row = entry.texture_row,
                                .actor_models = conversion.actor_models[index],
                                .skeleton = conversion.skeletons[index],
                                .animation = std::move(entry.animation)});
  }
  if (auto attached = AttachTextureRegions(document, std::move(regions),
                                           conversion.set.path);
      !attached) {
    return std::unexpected(attached.error());
  }
  return document;
}

Result<EsqConversion> PlanConversion(const SourceFile& set, std::string id,
                                     const SourceFile& program,
                                     const SetSources& sources,
                                     const SeqEventTable& events) {
  auto file = DecodeSet(set, events.lengths);
  if (!file) return std::unexpected(file.error());
  if (auto unique = CheckSelectors(set, *file); !unique) {
    return std::unexpected(unique.error());
  }
  auto dependencies = SetDependencies(set, *file, program, sources);
  if (!dependencies) return std::unexpected(dependencies.error());
  return EsqConversion{
      .set = set,
      .id = std::move(id),
      .events = events,
      .dependencies = std::move(dependencies->dependencies),
      .skeletons = std::move(dependencies->skeletons),
      .actor_models = std::move(dependencies->actor_models),
      .texture_models = std::move(dependencies->texture_models)};
}

// The manifest entry `conversion` makes, without its file.
ConversionOutput SetOutputOf(const EsqConversion& conversion) {
  return ConversionOutput{
      .id = conversion.id,
      .source = conversion.set.path,
      .source_sha256 = HashOf(conversion.set),
      .converter = std::string(Content::kEsqAnimationSetConverterName),
      .files = {},
      .dependencies = conversion.dependencies,
      .unreferenced = false,
      .note = {},
      .alias_of = {}};
}

// The file must read back to `document` and rebuild the source bytes.
Check VerifySet(const AnimationSetDocument& document, const ImageFile& file,
                const EsqConversion& conversion) {
  const std::string& path = conversion.set.path;
  auto json = Content::ParseJsonText(file.bytes, file.name);
  if (!json) {
    return std::unexpected(std::format("{}: the converted set is not JSON: {}",
                                       path, json.error()));
  }
  auto read = Content::AnimationSetOf(*json, file.name);
  if (!read) {
    return std::unexpected(std::format(
        "{}: the converted set does not read back: {}", path, read.error()));
  }
  if (*read != document) {
    return std::unexpected(std::format(
        "{}: the converted set reads back to a different set", path));
  }
  auto rebuilt = Content::AnimationSetSourceFileOf(*read);
  if (!rebuilt) {
    return std::unexpected(std::format("{}: {}", path, rebuilt.error()));
  }
  auto encoded = Content::EncodeEsqFile(*rebuilt, conversion.events.lengths);
  if (!encoded || *encoded != conversion.set.bytes) {
    return std::unexpected(std::format(
        "{}: the converted set does not rebuild the source bytes", path));
  }
  return {};
}

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct BindingUpgradeSources {
  SetSources sources;
  Content::ConversionManifest manifest;
};

Result<BindingUpgradeSources> ReadBindingUpgradeSources(const fs::path& root) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto sources = ReadSetSources(root, start->entries);
  if (!sources) return std::unexpected(sources.error());
  if (!sources->program) {
    return std::unexpected("shared binding upgrade needs BATTLE/BATTLE.PRG");
  }
  if (auto events = ProgramEventTable(*sources->program); !events) {
    return std::unexpected(events.error());
  }
  return BindingUpgradeSources{.sources = std::move(*sources),
                               .manifest = std::move(start->previous)};
}

Check VerifyBindingDependencies(const ConversionOutput& output,
                                const SetBindings& bindings,
                                const SetSources& sources,
                                const std::string& where) {
  std::map<std::string, std::string, std::less<>> hashes;
  if (sources.program) {
    hashes.emplace(sources.program->path, HashOf(*sources.program));
  }
  for (const auto& [number, model] : sources.models) {
    hashes.emplace(model.path, model.source_sha256);
  }
  for (const auto& dependency : output.dependencies) {
    const auto source = hashes.find(dependency.source);
    if (source == hashes.end() || source->second != dependency.source_sha256) {
      return std::unexpected(where +
                             ": changed or missing binding dependency " +
                             dependency.source);
    }
  }
  for (const auto& dependency : bindings.dependencies) {
    const auto recorded = std::ranges::find(
        output.dependencies, dependency.source, &SourceDependency::source);
    if (recorded == output.dependencies.end() ||
        recorded->source_sha256 != dependency.source_sha256) {
      return std::unexpected(where + ": unverified binding dependency " +
                             dependency.source);
    }
  }
  return {};
}

// `previous` (a version 5 or 6 entry) with its selector renamed
// source_selector and followed by `current`'s actor models, which now hold
// its texture region, and with `current`'s skeleton before its bank when it
// had none. Every other member, labels and edits included, is kept in place.
Content::JsonDocument UpgradedEntry(const Content::JsonDocument& previous,
                                    const Content::JsonDocument& current) {
  auto named = Content::JsonDocument::object();
  for (auto member = previous.begin(); member != previous.end(); ++member) {
    if (member.key() == "texture_region") continue;
    if (member.key() == "selector") {
      named["source_selector"] = member.value();
      named["actor_models"] = current["actor_models"];
      continue;
    }
    if (member.key() == "bank" && !previous.contains("skeleton")) {
      named["skeleton"] = current["skeleton"];
    }
    named[member.key()] = member.value();
  }
  return named;
}

// Moves a version 5 or 6 set to explicit actor models (and, from version 5,
// skeleton contracts), derived from its verified source and the models the
// game binds to each entry.
Result<bool> UpgradeBindingDocument(Content::JsonDocument& json,
                                    const BindingUpgradeSources& context,
                                    const std::string& where) {
  auto upgrade = Content::AnimationSetUpgradeSourceOf(json, where);
  if (!upgrade) return std::unexpected(upgrade.error());
  AnimationSetDocument& document = upgrade->document;
  const auto source = std::ranges::find(context.sources.sets, document.source,
                                        &SourceFile::path);
  const auto output = std::ranges::find(
      context.manifest.outputs, document.source, &ConversionOutput::source);
  if (source == context.sources.sets.end() ||
      output == context.manifest.outputs.end() ||
      output->converter != Content::kEsqAnimationSetConverterName ||
      source->path != output->source ||
      HashOf(*source) != document.source_sha256 ||
      output->source_sha256 != document.source_sha256) {
    return std::unexpected(where + ": shared binding source is not verified");
  }
  if (!context.sources.program) {
    return std::unexpected(where + ": missing shared binding program source");
  }
  auto file = Content::AnimationSetSourceFileOf(document);
  if (!file) return std::unexpected(where + ": " + file.error());
  auto bindings = SetDependencies(*source, *file, *context.sources.program,
                                  context.sources);
  if (!bindings) return std::unexpected(bindings.error());
  if (auto verified =
          VerifyBindingDependencies(*output, *bindings, context.sources, where);
      !verified) {
    return std::unexpected(verified.error());
  }
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    auto& entry = document.entries[index];
    // Version 6 skeletons are authored data the reader has already checked.
    if (entry.skeleton.empty()) {
      entry.skeleton = std::move(bindings->skeletons[index]);
    }
    entry.actor_models = std::move(bindings->actor_models[index]);
  }
  if (auto attached = AttachTextureRegions(
          document, std::move(upgrade->texture_regions), where);
      !attached) {
    return std::unexpected(attached.error());
  }
  if (auto valid = Content::ValidateAnimationSetDefinition(document); !valid) {
    return std::unexpected(where + ": " + valid.error());
  }
  const auto current = Content::AnimationSetJson(document);
  for (std::size_t entry = 0; entry < document.entries.size(); ++entry) {
    json["entries"][entry] =
        UpgradedEntry(json["entries"][entry], current["entries"][entry]);
  }
  json["schema_version"] = Content::kAnimationSetSchemaVersion;
  const auto read = Content::AnimationSetOf(json, where);
  if (!read) return std::unexpected(read.error());
  if (*read != document) {
    return std::unexpected(where +
                           ": the upgraded set reads back to a different set");
  }
  return true;
}

// The version that wrote explicit actor models under ids the disc files
// suggest (animation-set.obj.e001); UpgradeAnimationSetIds names them next.
constexpr std::uint32_t kBindingVersion = 7;
}  // namespace

// The request table `text` with every id `renamed` maps replaced in its
// `column`; nothing when no row names one.
Result<std::optional<std::string>> RenameRequestIds(
    std::string_view text, std::string_view column_name,
    const std::map<std::string, std::string, std::less<>>& renamed) {
  auto records = Content::ParseCsv(text, Content::kAnimationSetRequestsPath);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) return std::nullopt;
  const std::vector<std::string>& header = records->front().fields;
  const auto column = std::ranges::find(header, column_name);
  if (column == header.end()) return std::nullopt;
  const auto at = static_cast<std::size_t>(column - header.begin());
  bool changed = false;
  for (Content::CsvRecord& record : *records | std::views::drop(1)) {
    if (record.fields.size() <= at) continue;
    const auto found = renamed.find(record.fields[at]);
    if (found == renamed.end()) continue;
    record.fields[at] = found->second;
    changed = true;
  }
  if (!changed) return std::nullopt;
  std::vector<std::vector<std::string>> fields;
  fields.reserve(records->size());
  for (Content::CsvRecord& record : *records) {
    fields.push_back(std::move(record.fields));
  }
  return Content::FormatCsv(fields);
}

std::expected<bool, std::string> RenameAnimationSetRequestIds(
    const fs::path& root, std::string_view column,
    const std::map<std::string, std::string, std::less<>>& renamed) {
  const fs::path path =
      root / Platform::Utf8Path(Content::kAnimationSetRequestsPath);
  std::error_code error;
  if (!fs::exists(path, error)) {
    if (error) {
      return std::unexpected(Platform::PathText(path) + ": " + error.message());
    }
    return false;
  }
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  const std::string text(reinterpret_cast<const char*>(bytes->data()),
                         bytes->size());
  auto renamed_text = RenameRequestIds(text, column, renamed);
  if (!renamed_text) return std::unexpected(renamed_text.error());
  if (!*renamed_text) return false;
  const std::array files{
      OutputBytes{.name = Content::kAnimationSetRequestsPath,
                  .bytes = std::as_bytes(std::span(**renamed_text))}};
  if (auto written = WriteOutputFiles(root, files); !written) {
    return std::unexpected(written.error());
  }
  return true;
}

namespace {

// Rewrites the request table's set ids; whether it changed.
Result<bool> RenameRequestTable(
    const fs::path& root,
    const std::map<std::string, std::string, std::less<>>& renamed) {
  return RenameAnimationSetRequestIds(root, "animation_set", renamed);
}

// Names a version 8 manifest's request table rows that still use set aliases;
// a request table kept from before the sets were named (the request converter
// keeps an existing file) still names them.
Result<bool> RenameAliasRequests(const fs::path& root,
                                 const Content::ConversionManifest& manifest) {
  std::map<std::string, std::string, std::less<>> renamed;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter == Content::kEsqAnimationSetConverterName &&
        !output.alias_of.empty()) {
      renamed.emplace(output.id, output.alias_of);
    }
  }
  return RenameRequestTable(root, renamed);
}

// Gives one version 7 set output its semantic id, moving its file and
// recording its old ids in `renamed` and its legacy alias in `aliases`;
// how many files it moved.
Result<std::size_t> NameSetOutput(
    const fs::path& root, ConversionOutput& output, const std::string& id,
    std::map<std::string, std::string, std::less<>>& renamed,
    std::vector<ConversionOutput>& aliases) {
  std::size_t moved = 0;
  if (output.id != id) {
    if (output.files.size() != 1) {
      return std::unexpected(
          std::format("{} lists {} files, not its one set file", output.id,
                      output.files.size()));
    }
    const std::string file = std::format(
        "{}/{}", Content::kAnimationSetDirectory, AnimationSetFileName(id));
    if (output.files.front() != file) {
      if (auto move = MoveUpgradedFile(root, output.files.front(), file);
          !move) {
        return std::unexpected(move.error());
      }
      ++moved;
      output.files = {file};
    }
    renamed.emplace(output.id, id);
    output.id = id;
  }
  auto legacy = LegacyAnimationSetId(output.source);
  if (!legacy) return std::unexpected(legacy.error());
  auto ids = SceneSetAliases(output.source, id, *std::move(legacy));
  if (!ids) return std::unexpected(ids.error());
  for (auto& alias : *ids) {
    if (alias == id) continue;
    renamed.emplace(alias, id);
    aliases.push_back(AliasOutputOf(output, std::move(alias)));
  }
  return moved;
}

}  // namespace

std::expected<AnimationAuthoringReport, std::string>
UpgradeAnimationSetBindings(const fs::path& root) {
  constexpr std::uint32_t kTextureRegionVersion = 5;
  constexpr std::uint32_t kSkeletonVersion = 6;
  constexpr std::array kSteps{
      AuthoringVersionStep{Content::kEsqAnimationSetConverterName,
                           kTextureRegionVersion, kBindingVersion},
      AuthoringVersionStep{Content::kEsqAnimationSetConverterName,
                           kSkeletonVersion, kBindingVersion}};
  std::optional<BindingUpgradeSources> context;
  AnimationAuthoringReport report;
  auto written = UpgradeConverterOutputs(
      root, kSteps,
      [](std::string_view file) { return file.ends_with(".json"); },
      [&](const std::string& file,
          Content::JsonDocument& json) -> Result<bool> {
        const Content::JsonMembers members(json, file);
        const auto version = members.Unsigned(
            "schema_version", Content::kAnimationSetSchemaVersion);
        if (!version) return std::unexpected(version.error());
        if (*version == Content::kAnimationSetSchemaVersion) {
          const auto current = Content::AnimationSetOf(json, file);
          if (!current) return std::unexpected(current.error());
          if (auto valid = Content::ValidateAnimationSetDefinition(*current);
              !valid) {
            return std::unexpected(file + ": " + valid.error());
          }
          return false;
        }
        if (!context) {
          auto sources = ReadBindingUpgradeSources(root);
          if (!sources) return std::unexpected(sources.error());
          context = std::move(*sources);
        }
        auto changed = UpgradeBindingDocument(json, *context, file);
        if (changed && *changed) ++report.documents;
        return changed;
      });
  if (!written) return std::unexpected(written.error());
  report.written = *written;
  return report;
}
std::expected<SeqEventTable, std::string> ProgramEventTable(
    const SourceFile& program) {
  if (program.bytes.size() < kProgramBytes) {
    return std::unexpected(std::format(
        "{} is too short for its file tables and the event stride table",
        program.path));
  }
  SeqEventTable events{
      .source = program.path, .source_sha256 = HashOf(program), .lengths = {}};
  std::ranges::transform(
      std::span(program.bytes)
          .subspan(kSeqEventLengthsAt, kSeqEventLengthCount),
      std::back_inserter(events.lengths),
      [](std::byte value) { return std::to_integer<std::uint8_t>(value); });
  return events;
}

std::expected<AnimationAuthoringReport, std::string> UpgradeAnimationSetIds(
    const fs::path& root) {
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  AnimationAuthoringReport report;
  if (!*loaded) return report;
  Content::ConversionManifest& manifest = **loaded;
  const auto version =
      manifest.converters.find(Content::kEsqAnimationSetConverterName);
  if (version == manifest.converters.end()) return report;
  if (version->second == Content::kEsqAnimationSetConverterVersion) {
    auto table = RenameAliasRequests(root, manifest);
    if (!table) return std::unexpected(table.error());
    if (*table) ++report.written;
    return report;
  }
  if (version->second != kBindingVersion) return report;
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto identities = ReadAnimationSetIdentities(root, start->entries);
  if (!identities) return std::unexpected(identities.error());
  std::map<std::string, std::string, std::less<>> renamed;
  std::vector<ConversionOutput> outputs;
  std::vector<ConversionOutput> aliases;
  for (ConversionOutput& output : manifest.outputs) {
    if (output.converter != Content::kEsqAnimationSetConverterName) {
      outputs.push_back(std::move(output));
      continue;
    }
    // Earlier aliases are made again from their sets' new ids.
    if (!output.alias_of.empty()) continue;
    const auto identity = identities->find(output.source);
    if (identity == identities->end()) {
      // No extracted set to name it after; the converter drops it.
      outputs.push_back(std::move(output));
      continue;
    }
    auto moved =
        NameSetOutput(root, output, identity->second.id, renamed, aliases);
    if (!moved) return std::unexpected(moved.error());
    report.written += *moved;
    outputs.push_back(std::move(output));
  }
  std::ranges::move(aliases, std::back_inserter(outputs));
  manifest.outputs = std::move(outputs);
  auto table = RenameRequestTable(root, renamed);
  if (!table) return std::unexpected(table.error());
  if (*table) ++report.written;
  version->second = Content::kEsqAnimationSetConverterVersion;
  if (auto written = WriteConversionManifest(root, manifest); !written) {
    return std::unexpected(written.error());
  }
  ++report.written;
  return report;
}

std::expected<std::map<std::uint32_t, std::string>, std::string> SharedSetFiles(
    const SourceFile& program, std::span<const DataStore::Entry> entries) {
  if (program.bytes.size() < kSetSectorsAt + kSetCount) {
    return std::unexpected(
        std::format("{} is too short for its set file tables", program.path));
  }
  std::map<std::uint32_t, const DataStore::Entry*> by_sector;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form == kRawForm &&
        entry.path.ends_with(Content::kEsqExtension)) {
      by_sector.emplace(entry.lba, &entry);
    }
  }
  std::map<std::uint32_t, std::string> files;
  for (std::size_t set = 0; set < kSetCount; ++set) {
    const std::uint32_t sectors = ProgramByte(program, kSetSectorsAt + set);
    if (sectors == 0) continue;
    const std::uint32_t lba =
        kSetFirstSector +
        ProgramHalfword(program, kSetOffsetsAt + (set * sizeof(std::uint16_t)));
    const auto found = by_sector.find(lba);
    if (found == by_sector.end() || found->second->SectorCount() != sectors) {
      return std::unexpected(
          std::format("{}: set {} names {} sectors at LBA {}, which is no ESQ "
                      "files.tsv lists",
                      program.path, set, sectors, lba));
    }
    files.emplace(static_cast<std::uint32_t>(set), found->second->path);
  }
  return files;
}

std::expected<std::string, std::string> LegacyAnimationSetId(
    std::string_view disc_path) {
  if (!DiscStemOf(disc_path, Content::kEsqExtension)) {
    return std::unexpected(
        std::format("'{}' is not an ESQ animation set", disc_path));
  }
  auto image = ImageIdForDiscPath(disc_path);
  if (!image) return std::unexpected(image.error());
  // image.<directories>.<stem> -> animation-set.<directories>.<stem>
  std::string id =
      std::format("{}{}", kAnimationSetIdPrefix,
                  std::string_view(*image).substr(image->find('.') + 1));
  if (!Content::IsContentId(id)) {
    return std::unexpected(
        std::format("'{}' gives the animation set id '{}', which is not valid",
                    disc_path, id));
  }
  return id;
}

std::expected<ConvertedModel, std::string> ConvertEsqAnimationSet(
    const EsqConversion& conversion) {
  auto document = DocumentOf(conversion);
  if (!document) return std::unexpected(document.error());
  if (auto valid = Content::ValidateAnimationSetDefinition(*document); !valid) {
    return std::unexpected(conversion.set.path + ": " + valid.error());
  }
  if (!conversion.id.starts_with(kAnimationSetIdPrefix) ||
      !Content::IsContentId(conversion.id)) {
    return std::unexpected(std::format("{}: '{}' is not an animation set id",
                                       conversion.set.path, conversion.id));
  }
  const std::string text =
      Content::FormatJsonText(Content::AnimationSetJson(*document)) + "\n";
  const auto bytes = std::as_bytes(std::span(text));
  ImageFile file{.name = AnimationSetFileName(conversion.id),
                 .bytes = {bytes.begin(), bytes.end()}};
  if (auto verified = VerifySet(*document, file, conversion); !verified) {
    return std::unexpected(verified.error());
  }
  std::vector<ImageFile> files;
  files.push_back(std::move(file));
  return ConvertedModelOf(SetOutputOf(conversion), std::move(files),
                          Content::kAnimationSetDirectory);
}

std::expected<ModelConversionReport, std::string> ConvertDiscAnimationSets(
    const fs::path& root, bool force) {
  // Existing outputs move to the named event form instead of reconverting.
  if (!force) {
    if (auto upgraded = UpgradeAnimationAuthoring(root); !upgraded) {
      return std::unexpected(upgraded.error());
    }
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto sources = ReadSetSources(root, start->entries);
  if (!sources) return std::unexpected(sources.error());
  std::vector<ModelJob> jobs;
  if (!sources->sets.empty()) {
    if (!sources->program) {
      return std::unexpected(
          std::format("{} needs {}, which files.tsv does not list",
                      sources->sets.front().path, kBattleProgramPath));
    }
    const SourceFile& program = *sources->program;
    auto events = ProgramEventTable(program);
    if (!events) return std::unexpected(events.error());
    auto set_files = SharedSetFiles(program, start->entries);
    if (!set_files) return std::unexpected(set_files.error());
    if (auto named = CheckSetTables(program, *set_files, *sources); !named) {
      return std::unexpected(named.error());
    }
    auto identities = ReadAnimationSetIdentities(root, start->entries);
    if (!identities) return std::unexpected(identities.error());
    for (const SourceFile& set : sources->sets) {
      const auto identity = identities->find(set.path);
      if (identity == identities->end()) {
        return std::unexpected(std::format("{} has no set id", set.path));
      }
      auto legacy = LegacyAnimationSetId(set.path);
      if (!legacy) return std::unexpected(legacy.error());
      auto aliases =
          SceneSetAliases(set.path, identity->second.id, *std::move(legacy));
      if (!aliases) return std::unexpected(aliases.error());
      auto conversion =
          PlanConversion(set, identity->second.id, program, *sources, *events);
      if (!conversion) return std::unexpected(conversion.error());
      jobs.push_back({.expected = SetOutputOf(*conversion),
                      .companions = {},
                      .aliases = *std::move(aliases),
                      .companion_aliases = {},
                      // NOLINTNEXTLINE(bugprone-exception-escape): map move.
                      .convert = [conversion = std::move(*conversion)] {
                        return ConvertEsqAnimationSet(conversion);
                      }});
    }
  }
  return RunModelConverter(
      root, *start,
      {.name = Content::kEsqAnimationSetConverterName,
       .version = Content::kEsqAnimationSetConverterVersion,
       .directory = Content::kAnimationSetDirectory,
       .force = force,
       .companion = std::nullopt},
      jobs);
}

}  // namespace VS::Extract
