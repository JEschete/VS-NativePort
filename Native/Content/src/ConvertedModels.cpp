// Converted character and weapon models the runtime loads
// (ConvertedModels.hpp).
#include "Content/ConvertedModels.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZudFile.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
namespace fs = std::filesystem;

constexpr std::string_view kJsonSuffix = ".json";

auto LoadResource(auto& definitions, const DataStore& store,
                  std::string_view id, auto load) -> decltype(load(store, id)) {
  const auto found = definitions.find(id);
  if (found != definitions.end()) return found->second;
  auto definition = load(store, id);
  if (definition) definitions.emplace(id, *definition);
  return definition;
}

struct ModelFileLocation {
  std::filesystem::path directory;
  std::string stem;

  bool operator==(const ModelFileLocation&) const = default;
};

// The directory and stem of the one glTF file an output lists.
std::expected<ModelFileLocation, std::string> ModelFilesOf(
    const DataStore& store, const ConvertedSource& source) {
  std::string_view gltf;
  for (const std::string& file : source.files->files) {
    if (!file.ends_with(kGltfSuffix)) continue;
    if (!gltf.empty()) {
      return std::unexpected(
          std::format("{} has multiple glTF models", source.entry->path));
    }
    gltf = file;
  }
  if (gltf.empty()) {
    return std::unexpected(
        std::format("{} has no glTF model", source.entry->path));
  }
  const std::string_view stem_path =
      gltf.substr(0, gltf.size() - kGltfSuffix.size());
  const std::size_t separator = stem_path.rfind('/');
  ModelFileLocation location{
      .directory = store.Root(),
      .stem = std::string(stem_path.substr(
          separator == std::string_view::npos ? 0 : separator + 1))};
  if (separator != std::string_view::npos) {
    location.directory /= Platform::Utf8Path(stem_path.substr(0, separator));
  }
  return location;
}

struct ModelKind {
  std::string_view extension;  // the disc file's
  std::string_view converter;
};

std::expected<ConvertedSource, std::string> FindNamedSource(
    const DataStore& store, std::string_view id, const ModelKind& kind,
    std::uint32_t version) {
  if (auto valid = store.RequireConversion(
          id, {.name = kind.converter, .version = version});
      !valid) {
    return std::unexpected(valid.error());
  }
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("no conversion manifest is loaded");
  }
  const ConversionOutput* const output = manifest->Find(id);
  if (output == nullptr) {
    return std::unexpected(std::format("{} is not registered", id));
  }
  const DataStore::Entry* const entry = store.Find(output->source);
  if (entry == nullptr || entry->form != "raw" ||
      !entry->path.ends_with(kind.extension)) {
    return std::unexpected(
        std::format("{} does not name a raw {} source", id, kind.extension));
  }
  const ConversionOutput* const files = manifest->FilesOf(*output);
  if (files == nullptr) {
    return std::unexpected(std::format("{} has no output files", id));
  }
  return ConvertedSource{.entry = entry, .conversion = output, .files = files};
}

// The output a read names and where its glTF model is.
struct FoundModel {
  ConvertedSource source;
  ModelFileLocation location;
};

std::expected<FoundModel, std::string> FindModel(const DataStore& store,
                                                 const ConvertedModelRead& read,
                                                 const ModelKind& kind) {
  auto found = FindConvertedSource(store, {.lba = read.lba,
                                           .rounded_size = read.rounded_size,
                                           .extension = kind.extension,
                                           .converter = kind.converter});
  if (!found) return std::unexpected(found.error());
  auto location = ModelFilesOf(store, *found);
  if (!location) return std::unexpected(location.error());
  return FoundModel{.source = *found, .location = std::move(*location)};
}

// Whether the document `source`'s output read back to is the one the manifest
// records.
template <typename Document>
std::expected<void, std::string> CheckRecorded(const ConvertedSource& source,
                                               const Document& document) {
  if (document.id != source.files->id ||
      document.source != source.files->source ||
      document.source_sha256 != source.conversion->source_sha256) {
    return std::unexpected(std::format(
        "{} does not match its conversion manifest", source.entry->path));
  }
  return {};
}

// The disc file's bytes `encode` rebuilds from the document `source`'s output
// read back to.
template <typename Document, typename Encode>
std::expected<std::vector<std::byte>, std::string> RebuiltBytes(
    const ConvertedSource& source, const Document& document, Encode encode) {
  if (auto recorded = CheckRecorded(source, document); !recorded) {
    return std::unexpected(recorded.error());
  }
  auto bytes = encode(document);
  if (!bytes) {
    return std::unexpected(
        std::format("{}: {}", source.entry->path, bytes.error()));
  }
  return bytes;
}

std::string ModelScore(const ConversionOutput& output) {
  return ShpSoundId(output.converter == kZudArchetypeConverterName
                        ? "model." + output.id
                        : output.id);
}

std::expected<std::vector<ImageFile>, std::string> CaptureModelFiles(
    const DataStore& store, const ConversionOutput& output,
    const ModelFileLocation& location) {
  std::vector<ImageFile> inputs;
  const auto read = DirectoryFileReader(store.Root());
  const auto id = ModelScore(output);
  const auto score = EmbeddedAudioPath(id);
  const auto layout = EmbeddedAudioImportPath(id);
  for (const std::string& file : output.files) {
    if (file == layout) continue;
    const fs::path path = store.Root() / Platform::Utf8Path(file);
    if (file != score &&
        (path.parent_path() != location.directory ||
         file.ends_with(".seq.json") || file.ends_with(".import.json"))) {
      return std::unexpected(output.id + ": foreign model file " + file);
    }
    auto bytes = read(file);
    if (!bytes) {
      return std::unexpected(std::format("cannot read model input {}", file));
    }
    const auto name = path.filename().generic_u8string();
    inputs.push_back(
        {.name = {name.begin(), name.end()}, .bytes = std::move(*bytes)});
  }
  return inputs;
}

// An offline export may resolve only the owning output's import layout.
ImageFileReader ModelImport(const DataStore& store,
                            const ConversionOutput& output) {
  return [&store, &output](const std::string& name) -> ImageFileBytes {
    const auto id = ModelScore(output);
    const auto path = EmbeddedAudioImportPath(id);
    if (name != id + ".import.json" ||
        std::ranges::find(output.files, path) == output.files.end()) {
      return std::nullopt;
    }
    return DirectoryFileReader(store.Root())(path);
  };
}

// Retain the last few documents, and reuse snapshots still owned by callers.
// Callers capture current files before every lookup.
template <typename Document>
class ModelDocumentCache {
 public:
  template <typename Decode>
  std::expected<std::shared_ptr<const Document>, std::string> Load(
      const fs::path& location, std::vector<ImageFile> inputs, Decode decode) {
    const std::scoped_lock lock(mutex_);
    std::erase_if(known_, [](const auto& model) { return model.expired(); });
    for (const auto& weak : known_) {
      if (auto model = weak.lock();
          model && model->location == location && model->inputs == inputs) {
        return Retain(model);
      }
    }
    auto decoded = decode(inputs);
    if (!decoded) return std::unexpected(decoded.error());
    auto model = std::make_shared<const CachedModel>(
        CachedModel{.location = location,
                    .inputs = std::move(inputs),
                    .document = std::move(*decoded)});
    known_.emplace_back(model);
    return Retain(model);
  }

 private:
  static constexpr std::size_t kCachedModels = 4;

  struct CachedModel {
    fs::path location;
    std::vector<ImageFile> inputs;
    Document document;
  };

  std::shared_ptr<const Document> Retain(
      const std::shared_ptr<const CachedModel>& model) {
    const auto found = std::ranges::find(models_, model);
    if (found == models_.end()) {
      models_.insert(models_.begin(), model);
      if (models_.size() > kCachedModels) models_.pop_back();
    } else {
      std::rotate(models_.begin(), found, std::next(found));
    }
    return {model, &model->document};
  }

  std::mutex mutex_;
  std::vector<std::shared_ptr<const CachedModel>> models_;
  std::vector<std::weak_ptr<const CachedModel>> known_;
};

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadShpModel(const DataStore& store, const ConvertedSource& source,
             const ModelFileLocation& location) {
  auto inputs = CaptureModelFiles(store, *source.files, location);
  if (!inputs) {
    return std::unexpected(
        std::format("{}: {}", source.entry->path, inputs.error()));
  }
  static ModelDocumentCache<ShpModelDocument> cache;
  auto document = cache.Load(
      location.directory / Platform::Utf8Path(location.stem),
      std::move(*inputs), [&](const std::vector<ImageFile>& files) {
        return DecodeShpModelFiles(location.stem, FileListReader(files));
      });
  if (!document) {
    return std::unexpected(
        std::format("{}: {}", source.entry->path, document.error()));
  }
  return document;
}

// The shp-gltf output of the model whose glTF holds `bank`: the bank output's
// one SHP dependency, which must be at the hash the model output records.
std::expected<ConvertedSource, std::string> OwnerOf(
    const DataStore& store, const ConvertedSource& bank) {
  const std::string& path = bank.entry->path;
  const SourceDependency* owner = nullptr;
  for (const SourceDependency& dependency : bank.conversion->dependencies) {
    if (!dependency.source.ends_with(kShpExtension)) continue;
    if (owner != nullptr) {
      return std::unexpected(
          std::format("{} names more than one owner model", path));
    }
    owner = &dependency;
  }
  if (owner == nullptr) {
    return std::unexpected(std::format("{} names no owner model", path));
  }
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("no conversion manifest is loaded");
  }
  const DataStore::Entry* const entry = store.Find(owner->source);
  const ConversionOutput* const model =
      manifest->FindSource(kShpModelConverterName, owner->source);
  if (entry == nullptr || model == nullptr ||
      model->source_sha256 != owner->source_sha256) {
    return std::unexpected(
        std::format("{}: its owner {} has no {} output at the recorded hash",
                    path, owner->source, kShpModelConverterName));
  }
  return ConvertedSource{.entry = entry, .conversion = model, .files = model};
}

std::expected<std::shared_ptr<const ShpSequenceBankDocument>, std::string>
LoadSequenceDocument(const DataStore& store, const ConvertedSource& bank,
                     const ConvertedSource& owner) {
  const std::string& path = bank.entry->path;
  auto location = ModelFilesOf(store, owner);
  if (!location) return std::unexpected(location.error());
  auto listed = ModelFilesOf(store, bank);
  if (!listed) return std::unexpected(listed.error());
  if (*listed != *location) {
    return std::unexpected(
        std::format("{} lists a glTF model that its owner {} does not", path,
                    owner.entry->path));
  }
  auto document = LoadShpModel(store, owner, *location);
  if (!document) return std::unexpected(document.error());
  if (auto recorded = CheckRecorded(owner, **document); !recorded) {
    return std::unexpected(recorded.error());
  }
  const auto& sequences = (*document)->sequences;
  const auto found = std::ranges::find_if(
      sequences, [&](const ShpSequenceBankDocument& owned) {
        return owned.animation.source == bank.files->source &&
               owned.animation.source_sha256 == bank.files->source_sha256;
      });
  if (found == sequences.end()) {
    return std::unexpected(
        std::format("{}'s model holds no {} at the hash its output records",
                    owner.entry->path, path));
  }
  return std::shared_ptr<const ShpSequenceBankDocument>(*document, &*found);
}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
RegionModelDefinition(const DataStore& store, const ImageDocument& region) {
  const auto named = [](const ImageDependency& dependency) {
    return dependency.role == kEtmRegionModelRole;
  };
  const auto& dependencies = region.provenance.dependencies;
  const auto model = std::ranges::find_if(dependencies, named);
  if (model == dependencies.end()) {
    return std::unexpected(std::format("{} names no model", region.id));
  }
  if (std::ranges::count_if(dependencies, named) != 1) {
    return std::unexpected(
        std::format("{} names more than one model", region.id));
  }
  const DataStore::Entry* const entry = store.Find(model->source);
  if (entry == nullptr) {
    return std::unexpected(
        std::format("{}: its model {} is not in the extracted data", region.id,
                    model->source));
  }
  auto found = FindConvertedSource(
      store, {.lba = entry->lba,
              .rounded_size = std::uint64_t{entry->SectorCount()} *
                              DataStore::kDataSectorBytes,
              .extension = kShpExtension,
              .converter = kShpModelConverterName});
  if (!found) return std::unexpected(found.error());
  if (model->source_sha256 != found->conversion->source_sha256) {
    return std::unexpected(
        std::format("{}: its model {} has a different source hash", region.id,
                    model->source));
  }
  return LoadCharacterModelDefinition(store, found->conversion->id);
}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
RegionTextureDefinition(const DataStore& store, const ShpModelDocument& model,
                        const ImageDocument& region) {
  auto texture = LoadCharacterTextureDefinition(store, model);
  if (!texture) return std::unexpected(texture.error());
  const auto& owner = *texture ? **texture : model;
  if (!owner.shp.texture) {
    return std::unexpected(region.id + ": its model has no texture");
  }
  const auto& image = *owner.shp.texture;
  if (*texture &&
      (!model.lender_texture || model.lender_texture->width != image.Width() ||
       model.lender_texture->height != image.Height() ||
       model.shp.colored != owner.shp.colored)) {
    return std::unexpected(
        region.id +
        ": its texture lender has incompatible dimensions or layout");
  }
  const auto depth =
      image.Is8Bit() ? ImageDepth::kIndexed8 : ImageDepth::kIndexed4;
  if (region.image.depth != depth) {
    return std::unexpected(std::format(
        "{} is {} bits deep, but its model draws its texture at {} bits",
        region.id, BitsPerPixel(region.image.depth), BitsPerPixel(depth)));
  }
  return texture;
}

std::expected<ActorTextureRegionDefinition, std::string> LoadTextureRegion(
    const DataStore& store, const ConversionOutput& files,
    const std::string& file) {
  const fs::path stem = Platform::Utf8Path(std::string_view(file).substr(
      0, file.size() - kImageSidecarSuffix.size()));
  const std::string png =
      file.substr(0, file.size() - kImageSidecarSuffix.size()) +
      std::string(kImagePngSuffix);
  if (std::ranges::find(files.files, png) == files.files.end()) {
    return std::unexpected(file + ": its PNG is not registered");
  }
  auto image =
      DecodeImageFiles(stem.filename().string(),
                       DirectoryFileReader(store.Root() / stem.parent_path()));
  if (!image) return std::unexpected(image.error());
  if (image->provenance.source != files.source ||
      image->provenance.source_sha256 != files.source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", files.source));
  }
  for (const auto& dependency : image->provenance.dependencies) {
    const bool registered = std::ranges::any_of(
        files.dependencies, [&](const SourceDependency& source) {
          return source.source == dependency.source &&
                 source.source_sha256 == dependency.source_sha256;
        });
    if (!registered) {
      return std::unexpected(
          std::format("{}: dependency {} is not registered at its source hash",
                      image->id, dependency.source));
    }
  }
  auto model = RegionModelDefinition(store, *image);
  if (!model) return std::unexpected(model.error());
  auto texture = RegionTextureDefinition(store, **model, *image);
  if (!texture) return std::unexpected(texture.error());
  return ActorTextureRegionDefinition{
      .model = *model,
      .texture = *texture ? *std::move(texture) : *model,
      .image = std::make_shared<const ImageDocument>(*std::move(image))};
}

// The one JSON file `source` lists besides model sidecars, which holds its
// `what`.
std::expected<std::string_view, std::string> JsonFileOf(
    const ConvertedSource& source, std::string_view what) {
  const std::string& path = source.entry->path;
  std::optional<std::string_view> json;
  for (const std::string& file : source.files->files) {
    if (!file.ends_with(kJsonSuffix) || file.ends_with(kImageSidecarSuffix) ||
        file.starts_with("audio/")) {
      continue;
    }
    if (json) {
      return std::unexpected(
          std::format("{} has more than one {} file", path, what));
    }
    json = file;
  }
  if (!json) {
    return std::unexpected(std::format("{} has no {} file", path, what));
  }
  return *json;
}

std::expected<JsonDocument, std::string> ReadJsonFile(const DataStore& store,
                                                      std::string_view file,
                                                      std::string_view path) {
  const ImageFileBytes text =
      DirectoryFileReader(store.Root())(std::string(file));
  if (!text) {
    return std::unexpected(std::format("{}: {} cannot be read", path, file));
  }
  return ParseJsonText(*text, file);
}

std::expected<std::shared_ptr<const ActorArchetypeDocument>, std::string>
LoadArchetypeDocument(const DataStore& store, std::string_view file,
                      std::string_view where) {
  auto text = DirectoryFileReader(store.Root())(std::string(file));
  if (!text) {
    return std::unexpected(std::format("{}: {} cannot be read", where, file));
  }
  std::vector<ImageFile> inputs;
  inputs.push_back({.name = std::string(file), .bytes = std::move(*text)});
  static ModelDocumentCache<ActorArchetypeDocument> cache;
  return cache.Load(store.Root() / Platform::Utf8Path(file), std::move(inputs),
                    [&](const std::vector<ImageFile>& files)
                        -> std::expected<ActorArchetypeDocument, std::string> {
                      auto json = ParseJsonText(files.front().bytes, file);
                      if (!json) return std::unexpected(json.error());
                      return ActorArchetypeOf(*json, file);
                    });
}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadArchetypeBody(const DataStore& store, const ConvertedSource& source,
                  ActorModelResourceScope& resources,
                  const ActorArchetypeDocument& archetype,
                  std::string_view json) {
  if (const auto* reference =
          std::get_if<ArchetypeReference>(&archetype.body)) {
    return resources.Character(reference->id);
  }
  const auto* own = std::get_if<ArchetypeOwnModel>(&archetype.body);
  if (own == nullptr) {
    return std::unexpected(std::format("{} names no body", json));
  }
  const auto stem = ArchetypeModelStem(own->file);
  auto location = ModelFilesOf(store, source);
  if (!location) return std::unexpected(location.error());
  fs::path path = store.Root();
  path /= Platform::Utf8Path(json);
  if (!stem || location->stem != *stem ||
      location->directory != path.parent_path()) {
    return std::unexpected(std::format(
        "{}: body {} is not its registered model", json, own->file));
  }
  auto body = LoadShpModel(store, source, *location);
  if (!body) return std::unexpected(body.error());
  if ((*body)->id != "model." + source.files->id ||
      (*body)->source != archetype.source ||
      (*body)->source_sha256 != archetype.source_sha256) {
    return std::unexpected(
        std::format("{}: body {} has mismatched provenance", json, own->file));
  }
  return body;
}

std::expected<std::shared_ptr<const SeqFile>, std::string>
LoadArchetypeAnimation(
    ActorModelResourceScope& resources,
    const std::shared_ptr<const ActorArchetypeDocument>& document,
    const ArchetypeAnimation& animation, std::string_view where) {
  std::shared_ptr<const SeqFile> file;
  if (const auto* reference = std::get_if<ArchetypeReference>(&animation)) {
    auto bank = resources.Animation(reference->id);
    if (!bank) return std::unexpected(bank.error());
    file = std::shared_ptr<const SeqFile>(*bank, &(*bank)->animation.file);
  } else if (const auto* own = std::get_if<SeqFile>(&animation)) {
    file = std::shared_ptr<const SeqFile>(document, own);
  } else {
    return file;
  }
  if (auto valid = ValidateSeqBank(file->bank, file->bones); !valid) {
    return std::unexpected(std::format("{}: {}", where, valid.error()));
  }
  return file;
}

std::expected<void, std::string> ResolveArchetypeComponents(
    ActorModelResourceScope& resources,
    const std::shared_ptr<const ActorArchetypeDocument>& document,
    ActorArchetypeDefinition& definition) {
  for (const auto& [reference, destination, identity] :
       {std::tuple{&document->weapon, &definition.weapon,
                   &definition.weapon_model_id},
        std::tuple{&document->shield, &definition.shield,
                   &definition.shield_model_id}}) {
    if (!*reference) continue;
    auto weapon = resources.Weapon((*reference)->id);
    if (!weapon) return std::unexpected(weapon.error());
    *destination = std::move(*weapon);
    *identity = (*reference)->id;
  }
  for (const auto& [animation, destination, identity, name] :
       {std::tuple{&document->common_animation, &definition.common_animation,
                   &definition.common_animation_id, "common_animation"},
        std::tuple{&document->battle_animation, &definition.battle_animation,
                   &definition.battle_animation_id, "battle_animation"}}) {
    auto bank =
        LoadArchetypeAnimation(resources, document, *animation,
                               std::format("{}.{}", definition.id, name));
    if (!bank) return std::unexpected(bank.error());
    // A battle bank of another skeleton stays preserved but unbound, as the
    // original skips it (ParseNativeSequence); no common bank may differ.
    if (*bank && destination == &definition.common_animation &&
        (*bank)->bones != definition.body->shp.bones.size()) {
      return std::unexpected(std::format("{}.{} has {} bones; the body has {}",
                                         definition.id, name, (*bank)->bones,
                                         definition.body->shp.bones.size()));
    }
    *destination = std::move(*bank);
    const auto* reference = std::get_if<ArchetypeReference>(animation);
    *identity =
        reference != nullptr ? std::optional(reference->id) : std::nullopt;
  }
  return {};
}

using PartLoader = std::expected<std::vector<std::byte>, std::string> (*)(
    const DataStore&, const ConvertedModelRead&);

// The bytes of the part `id` names, loaded as a read of its output's source
// loads them.
std::expected<std::vector<std::byte>, std::string> LoadNamedPart(
    const DataStore& store, const ConvertedModelRead& read,
    std::string_view where, std::string_view id, std::string_view converter,
    PartLoader load) {
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("no conversion manifest is loaded");
  }
  const ConversionOutput* const output = manifest->Find(id);
  if (output == nullptr || output->converter != converter) {
    return std::unexpected(std::format("{} names {}, which is not a {} output",
                                       where, id, converter));
  }
  const DataStore::Entry* const entry = store.Find(output->source);
  if (entry == nullptr) {
    return std::unexpected(
        std::format("{} names {}, whose source {} is not in the extracted data",
                    where, id, output->source));
  }
  return load(store, {.lba = entry->lba,
                      .rounded_size = std::uint64_t{entry->SectorCount()} *
                                      DataStore::kDataSectorBytes,
                      .event_lengths = read.event_lengths});
}

std::expected<std::vector<std::byte>, std::string> BodyBytes(
    const DataStore& store, const ConvertedModelRead& read,
    const ConvertedSource& source, const ActorArchetypeDocument& document,
    std::string_view json) {
  if (const auto* own = std::get_if<ArchetypeOwnModel>(&document.body)) {
    // Diagnose a reference to a sibling from its manifest, without opening
    // that sibling's model or sound files.
    const auto file = std::format("{}/{}", kArchetypeDirectory, own->file);
    const auto* manifest = store.Conversions();
    if (manifest && std::ranges::find(source.files->files, file) ==
                        source.files->files.end()) {
      for (const auto& other : manifest->outputs) {
        if (other.converter == kZudArchetypeConverterName &&
            std::ranges::find(other.files, file) != other.files.end()) {
          return std::unexpected(
              std::format("{}: its body {} is from {}, not {}", json, own->file,
                          other.source, document.source));
        }
      }
    }
    ActorModelResourceScope resources(store);
    auto model = LoadArchetypeBody(store, source, resources, document, json);
    if (!model) return std::unexpected(model.error());
    auto bytes = EncodeShpModelDocument(**model, read.event_lengths,
                                        ModelImport(store, *source.files));
    if (!bytes) {
      return std::unexpected(std::format("{}: {}", own->file, bytes.error()));
    }
    return bytes;
  }
  const auto* reference = std::get_if<ArchetypeReference>(&document.body);
  if (reference == nullptr) {
    return std::unexpected(std::format("{} names no body", json));
  }
  return LoadNamedPart(store, read, std::format("{}'s body", json),
                       reference->id, kShpModelConverterName,
                       LoadConvertedModel);
}

std::expected<std::vector<std::byte>, std::string> AnimationBytes(
    const DataStore& store, const ConvertedModelRead& read,
    const ArchetypeAnimation& animation, std::string_view where) {
  if (const auto* reference = std::get_if<ArchetypeReference>(&animation)) {
    return LoadNamedPart(store, read, where, reference->id,
                         kSeqAnimationConverterName, LoadConvertedSequence);
  }
  if (const auto* file = std::get_if<SeqFile>(&animation)) {
    auto bytes = EncodeSeqFile(*file, read.event_lengths);
    if (!bytes) {
      return std::unexpected(std::format("{}: {}", where, bytes.error()));
    }
    return bytes;
  }
  return std::vector<std::byte>{};
}

}  // namespace

std::expected<std::string, std::string> ImportedWeaponModelId(
    const ConversionManifest& manifest, int number) {
  constexpr int kFirstInvalidWeaponModel = 0x80;
  if (number <= 0 || number >= kFirstInvalidWeaponModel) {
    return std::unexpected("invalid imported weapon model number");
  }
  const ConversionOutput* owner = nullptr;
  for (const auto& output : manifest.outputs) {
    if (OriginalWeaponModelNumber(output) != number) continue;
    const auto* files = manifest.FilesOf(output);
    if (!files || files->converter != kWepModelConverterName ||
        !files->alias_of.empty()) {
      return std::unexpected("invalid native weapon conversion alias");
    }
    if (owner != nullptr && owner != files) {
      return std::unexpected("ambiguous native weapon conversion");
    }
    owner = files;
  }
  if (!owner) return std::unexpected("missing native weapon conversion");
  return owner->id;
}

std::expected<std::shared_ptr<const WepModelDocument>, std::string>
LoadWeaponModelDefinition(const DataStore& store, std::string_view id) {
  auto source = FindNamedSource(
      store, id,
      {.extension = kWepExtension, .converter = kWepModelConverterName},
      kWepModelConverterVersion);
  if (!source) return std::unexpected(source.error());
  auto location = ModelFilesOf(store, *source);
  if (!location) return std::unexpected(location.error());
  auto document = LoadWepModelFiles(location->directory, location->stem);
  if (!document) return std::unexpected(document.error());
  if (auto recorded = CheckRecorded(*source, *document); !recorded) {
    return std::unexpected(recorded.error());
  }
  return std::make_shared<const WepModelDocument>(std::move(*document));
}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadCharacterModelDefinition(const DataStore& store, std::string_view id) {
  auto source = FindNamedSource(
      store, id,
      {.extension = kShpExtension, .converter = kShpModelConverterName},
      kShpModelConverterVersion);
  if (!source) return std::unexpected(source.error());
  auto location = ModelFilesOf(store, *source);
  if (!location) return std::unexpected(location.error());
  auto document = LoadShpModel(store, *source, *location);
  if (!document) return std::unexpected(document.error());
  if (auto recorded = CheckRecorded(*source, **document); !recorded) {
    return std::unexpected(recorded.error());
  }
  return document;
}

std::expected<std::shared_ptr<const ShpSequenceBankDocument>, std::string>
LoadCharacterAnimationDefinition(const DataStore& store, std::string_view id) {
  auto bank = FindNamedSource(
      store, id,
      {.extension = kSeqExtension, .converter = kSeqAnimationConverterName},
      kSeqAnimationConverterVersion);
  if (!bank) return std::unexpected(bank.error());
  auto owner = OwnerOf(store, *bank);
  if (!owner) return std::unexpected(owner.error());
  if (auto valid = store.RequireConversion(
          owner->conversion->id, {.name = kShpModelConverterName,
                                  .version = kShpModelConverterVersion});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto document = LoadSequenceDocument(store, *bank, *owner);
  if (!document) return std::unexpected(document.error());
  if ((*document)->id != bank->files->id) {
    return std::unexpected(
        std::format("{} does not match its registered bank id", id));
  }
  return document;
}

std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
LoadActorArchetypeDefinition(const DataStore& store, std::string_view id) {
  return ActorModelResourceScope(store).Archetype(id);
}

namespace {
std::expected<AnimationSetDocument, std::string> ReadAnimationSet(
    const DataStore& store, std::string_view id) {
  auto source = FindNamedSource(
      store, id,
      {.extension = kEsqExtension, .converter = kEsqAnimationSetConverterName},
      kEsqAnimationSetConverterVersion);
  if (!source) return std::unexpected(source.error());
  // A set's id before it was named stays only for old references.
  if (!source->conversion->alias_of.empty()) {
    return std::unexpected(std::format("{} is a compatibility alias of {}", id,
                                       source->conversion->alias_of));
  }
  auto json = JsonFileOf(*source, "animation set");
  if (!json) return std::unexpected(json.error());
  auto parsed = ReadJsonFile(store, *json, source->entry->path);
  if (!parsed) return std::unexpected(parsed.error());
  auto document = AnimationSetOf(*parsed, *json);
  if (!document) return std::unexpected(document.error());
  if (document->source != source->conversion->source ||
      document->source_sha256 != source->conversion->source_sha256) {
    return std::unexpected(std::format(
        "{} does not match its conversion manifest", source->entry->path));
  }
  if (auto valid = ValidateAnimationSetDefinition(*document); !valid) {
    return std::unexpected(std::format("{}.{}", *json, valid.error()));
  }
  return document;
}

// These script requests selected the sole declared clip in the original
// bindings (#725, #748, #750). Never read motion bytes as extra map entries.
struct SharedClipAlias {
  std::string_view set;
  std::string_view previous_set;
  std::string_view model;
  std::string_view previous_model;
  std::uint16_t model_number;
  std::size_t declared_index;
  std::size_t requested_index;
};

constexpr SharedClipAlias kSharedClipAliases[]{
    {"animation-set.scene-secondary-residence-one-week-later",
     "animation-set.untitled-071",
     "model.character.secondary-residence-epilogue-actor",
     "model.character.untitled-113", 113, 0, 1},
    {"animation-set.scene-headquarters-night-2", "animation-set.untitled-030",
     "model.character.headquarters-night-shared-actor",
     "model.character.untitled-122", 122, 1, 3},
    {"animation-set.scene-demo-standoff", "animation-set.untitled-019",
     "model.character.dinas-walk-demo-actor", "model.character.untitled-130",
     130, 0, 1},
    {"animation-set.scene-picnic-vision-2", "animation-set.untitled-039",
     "model.character.picnic-vision-actor", "model.character.untitled-173", 173,
     0, 1},
};

void BindSharedClipAlias(std::string_view id, AnimationSetDocument& set) {
  const auto alias =
      std::ranges::find_if(kSharedClipAliases, [id](const auto& row) {
        return id == row.set || id == row.previous_set;
      });
  if (alias == std::ranges::end(kSharedClipAliases)) return;
  for (auto& entry : set.entries) {
    if (entry.actor_models.size() != 1) continue;
    const auto& model = entry.actor_models.front();
    if (model.legacy_model_id != alias->model_number ||
        (model.model_id != alias->model &&
         model.model_id != alias->previous_model)) {
      continue;
    }
    auto& bank = entry.animation.bank;
    // Match the whole imported map, [0] or [null, 0]. Any authored
    // extension (even an explicit null) takes precedence.
    if (bank.clips.size() != 1 ||
        bank.map.size() != alias->declared_index + 1 ||
        bank.map.back() != SeqMapping{std::uint8_t{0}} ||
        (alias->declared_index != 0 && bank.map.front() != SeqMapping{})) {
      return;
    }
    // The headquarters script asks for 3, not 2. Leave the gap unbound.
    bank.map.resize(alias->requested_index + 1);
    bank.map.back() = bank.map[alias->declared_index];
    return;
  }
}
}  // namespace

std::expected<std::shared_ptr<const AnimationSetDocument>, std::string>
LoadAnimationSetDefinition(const DataStore& store, std::string_view id) {
  auto document = ReadAnimationSet(store, id);
  if (!document) return std::unexpected(document.error());
  return std::make_shared<const AnimationSetDocument>(std::move(*document));
}

std::expected<std::shared_ptr<const AnimationSetDocument>, std::string>
LoadPlayableAnimationSet(const DataStore& store, std::string_view id) {
  auto document = ReadAnimationSet(store, id);
  if (!document) return std::unexpected(document.error());
  BindSharedClipAlias(id, *document);
  return std::make_shared<const AnimationSetDocument>(std::move(*document));
}

std::expected<std::shared_ptr<const ActorTextureDefinition>, std::string>
LoadActorTextureDefinition(const DataStore& store, std::string_view id) {
  auto source = FindNamedSource(
      store, id,
      {.extension = kEtmExtension, .converter = kEtmTextureConverterName},
      kEtmTextureConverterVersion);
  if (!source) return std::unexpected(source.error());
  // A sheet's id before it was named stays only for old references.
  if (!source->conversion->alias_of.empty()) {
    return std::unexpected(std::format("{} is a compatibility alias of {}", id,
                                       source->conversion->alias_of));
  }
  const auto& files = *source->files;
  ActorTextureDefinition definition{.id = files.id,
                                    .source = files.source,
                                    .source_sha256 = files.source_sha256,
                                    .regions = {}};
  std::set<std::string> images;
  std::set<std::string> models;
  for (const auto& file : files.files) {
    if (!file.ends_with(kImageSidecarSuffix)) continue;
    auto region = LoadTextureRegion(store, files, file);
    if (!region) return std::unexpected(region.error());
    if (!images.insert(region->image->id).second) {
      return std::unexpected(
          std::format("{} repeats region {}", id, region->image->id));
    }
    if (!models.insert(region->model->id).second) {
      return std::unexpected(std::format(
          "{} has ambiguous regions for model {}", id, region->model->id));
    }
    definition.regions.push_back(*std::move(region));
  }
  if (definition.regions.empty()) {
    return std::unexpected(std::format("{} has no region images", id));
  }
  return std::make_shared<const ActorTextureDefinition>(std::move(definition));
}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
LoadCharacterTextureDefinition(const DataStore& store,
                               const ShpModelDocument& model) {
  if (model.shp.texture) return nullptr;
  if (model.lender_model.empty()) {
    return std::unexpected(model.id + ": missing texture source");
  }
  auto texture = LoadCharacterModelDefinition(store, model.lender_model);
  if (!texture) return std::unexpected(texture.error());
  if (!(*texture)->shp.texture) {
    return std::unexpected(model.id + ": texture source has no own texture");
  }
  return texture;
}

ActorModelResourceScope::ActorModelResourceScope(const DataStore& store,
                                                 const ItemCatalog* items)
    : store_(store), items_(items != nullptr ? items : store.Items()) {}

std::expected<std::shared_ptr<const ShpModelDocument>, std::string>
ActorModelResourceScope::Character(std::string_view id) {
  return LoadResource(characters_, store_, id, LoadCharacterModelDefinition);
}

std::expected<std::shared_ptr<const ShpSequenceBankDocument>, std::string>
ActorModelResourceScope::Animation(std::string_view id) {
  return LoadResource(animations_, store_, id,
                      LoadCharacterAnimationDefinition);
}

std::expected<std::shared_ptr<const WepModelDocument>, std::string>
ActorModelResourceScope::Weapon(std::string_view id) {
  return LoadResource(weapons_, store_, id, LoadWeaponModelDefinition);
}

namespace {

struct ArchetypeFile {
  ConvertedSource source;
  std::string_view json;
};

// The registered zud-json output archetype `id` names and its JSON file.
std::expected<ArchetypeFile, std::string> FindArchetypeFile(
    const DataStore& store, std::string_view id) {
  auto source = FindNamedSource(
      store, id,
      {.extension = kZudExtension, .converter = kZudArchetypeConverterName},
      kZudArchetypeConverterVersion);
  if (!source) return std::unexpected(source.error());
  // An archetype's disc-path id stays only for old references.
  if (!source->conversion->alias_of.empty()) {
    return std::unexpected(std::format("{} is a compatibility alias of {}", id,
                                       source->conversion->alias_of));
  }
  auto json = JsonFileOf(*source, "archetype");
  if (!json) return std::unexpected(json.error());
  return ArchetypeFile{.source = *source, .json = *json};
}

}  // namespace

std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
ActorModelResourceScope::Archetype(std::string_view id) {
  const auto found = archetypes_.find(id);
  if (found != archetypes_.end()) return found->second;
  auto file = FindArchetypeFile(store_, id);
  if (!file) return std::unexpected(file.error());
  auto document = LoadArchetypeDocument(store_, file->json, id);
  if (!document) return std::unexpected(document.error());
  auto definition = ResolveArchetypeAt(file->source, file->json, *document);
  if (!definition) return std::unexpected(definition.error());
  archetypes_.emplace(id, *definition);
  return definition;
}

std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
ActorModelResourceScope::ResolveArchetype(
    std::string_view id,
    const std::shared_ptr<const ActorArchetypeDocument>& document) {
  if (document == nullptr) {
    return std::unexpected(std::format("{} has no document", id));
  }
  auto file = FindArchetypeFile(store_, id);
  if (!file) return std::unexpected(file.error());
  return ResolveArchetypeAt(file->source, file->json, document);
}

std::expected<std::shared_ptr<const ActorArchetypeDefinition>, std::string>
ActorModelResourceScope::ResolveArchetypeAt(
    const ConvertedSource& source, std::string_view json,
    const std::shared_ptr<const ActorArchetypeDocument>& document) {
  const std::string& id = source.conversion->id;
  const auto& authored = *document;
  if (authored.source != source.files->source ||
      authored.source_sha256 != source.files->source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", id));
  }
  auto body = LoadArchetypeBody(store_, source, *this, authored, json);
  if (!body) return std::unexpected(body.error());
  if (auto valid = CheckArchetypeItems(authored.header, items_); !valid) {
    return std::unexpected(std::format("{}: {}", json, valid.error()));
  }
  auto definition = std::make_shared<ActorArchetypeDefinition>();
  definition->id = id;
  definition->source = source.conversion->source;
  definition->source_sha256 = source.conversion->source_sha256;
  definition->header = authored.header;
  definition->body = std::move(*body);
  if (const auto* reference = std::get_if<ArchetypeReference>(&authored.body)) {
    definition->body_model_id = reference->id;
  }
  if (auto valid = ResolveArchetypeComponents(*this, document, *definition);
      !valid) {
    return std::unexpected(valid.error());
  }
  return std::shared_ptr<const ActorArchetypeDefinition>(std::move(definition));
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedModel(
    const DataStore& store, const ConvertedModelRead& read) {
  auto found = FindModel(
      store, read,
      {.extension = kShpExtension, .converter = kShpModelConverterName});
  if (!found) return std::unexpected(found.error());
  auto document = LoadShpModel(store, found->source, found->location);
  if (!document) return std::unexpected(document.error());
  return RebuiltBytes(
      found->source, **document, [&](const ShpModelDocument& model) {
        return EncodeShpModelDocument(model, read.event_lengths,
                                      ModelImport(store, *found->source.files));
      });
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedWeapon(
    const DataStore& store, const ConvertedModelRead& read) {
  auto found = FindModel(
      store, read,
      {.extension = kWepExtension, .converter = kWepModelConverterName});
  if (!found) return std::unexpected(found.error());
  auto document =
      LoadWepModelFiles(found->location.directory, found->location.stem);
  if (!document) {
    return std::unexpected(
        std::format("{}: {}", found->source.entry->path, document.error()));
  }
  return RebuiltBytes(
      found->source, *document,
      [](const WepModelDocument& weapon) { return EncodeWep(weapon.wep); });
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedSequence(
    const DataStore& store, const ConvertedModelRead& read) {
  auto bank =
      FindConvertedSource(store, {.lba = read.lba,
                                  .rounded_size = read.rounded_size,
                                  .extension = kSeqExtension,
                                  .converter = kSeqAnimationConverterName});
  if (!bank) return std::unexpected(bank.error());
  const std::string& path = bank->entry->path;
  auto owner = OwnerOf(store, *bank);
  if (!owner) return std::unexpected(owner.error());
  auto document = LoadSequenceDocument(store, *bank, *owner);
  if (!document) return std::unexpected(document.error());
  auto bytes = EncodeSeqFile((*document)->animation.file, read.event_lengths);
  if (!bytes) {
    return std::unexpected(std::format("{}: {}", path, bytes.error()));
  }
  return bytes;
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedAnimationSet(
    const DataStore& store, const ConvertedModelRead& read) {
  auto set =
      FindConvertedSource(store, {.lba = read.lba,
                                  .rounded_size = read.rounded_size,
                                  .extension = kEsqExtension,
                                  .converter = kEsqAnimationSetConverterName});
  if (!set) return std::unexpected(set.error());
  auto json = JsonFileOf(*set, "animation set");
  if (!json) return std::unexpected(json.error());
  auto document = LoadAnimationSetDefinition(store, set->conversion->id);
  if (!document) return std::unexpected(document.error());
  auto file = AnimationSetSourceFileOf(**document);
  if (!file) return std::unexpected(std::format("{}: {}", *json, file.error()));
  auto bytes = EncodeEsqFile(*file, read.event_lengths);
  if (!bytes) {
    return std::unexpected(std::format("{}: {}", *json, bytes.error()));
  }
  return bytes;
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedActorTexture(
    const DataStore& store, const ConvertedModelRead& read) {
  auto sheet =
      FindConvertedSource(store, {.lba = read.lba,
                                  .rounded_size = read.rounded_size,
                                  .extension = kEtmExtension,
                                  .converter = kEtmTextureConverterName});
  if (!sheet) return std::unexpected(sheet.error());
  auto definition = LoadActorTextureDefinition(store, sheet->conversion->id);
  if (!definition) return std::unexpected(definition.error());
  std::vector<ImageDocument> regions;
  for (const auto& region : (*definition)->regions) {
    regions.push_back(*region.image);
  }
  auto rebuilt = EtmSheetOfImages(regions, (*definition)->source);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  auto bytes = EncodeEtmFile(*rebuilt);
  if (!bytes) {
    return std::unexpected(
        std::format("{}: {}", sheet->entry->path, bytes.error()));
  }
  return bytes;
}

std::expected<std::vector<std::byte>, std::string> LoadConvertedArchetype(
    const DataStore& store, const ConvertedModelRead& read) {
  auto archetype =
      FindConvertedSource(store, {.lba = read.lba,
                                  .rounded_size = read.rounded_size,
                                  .extension = kZudExtension,
                                  .converter = kZudArchetypeConverterName});
  if (!archetype) return std::unexpected(archetype.error());
  const std::string& path = archetype->entry->path;
  auto json = JsonFileOf(*archetype, "archetype");
  if (!json) return std::unexpected(json.error());
  auto document = LoadArchetypeDocument(store, *json, path);
  if (!document) return std::unexpected(document.error());
  const auto& authored = **document;
  if (authored.source != archetype->conversion->source ||
      authored.source_sha256 != archetype->conversion->source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", path));
  }
  auto header = ResolveArchetypeHeader(authored.header, store.Items());
  if (!header) {
    return std::unexpected(std::format("{}: {}", *json, header.error()));
  }
  ZudFile zud{.identity = ZudIdentityOf(*header), .sections = {}};
  auto& sections = zud.sections;
  using enum ZudSection;
  auto body = BodyBytes(store, read, *archetype, authored, *json);
  if (!body) return std::unexpected(body.error());
  sections.at(static_cast<std::size_t>(kBody)) = std::move(*body);
  for (const auto& [section, part] : {std::pair{kWeapon, &authored.weapon},
                                      std::pair{kShield, &authored.shield}}) {
    if (!*part) continue;
    auto bytes = LoadNamedPart(
        store, read, std::format("{}'s {}", *json, ZudSectionName(section)),
        (*part)->id, kWepModelConverterName, LoadConvertedWeapon);
    if (!bytes) return std::unexpected(bytes.error());
    sections.at(static_cast<std::size_t>(section)) = std::move(*bytes);
  }
  for (const auto& [section, animation] :
       {std::pair{kCommonAnimation, &authored.common_animation},
        std::pair{kBattleAnimation, &authored.battle_animation}}) {
    auto bytes =
        AnimationBytes(store, read, *animation,
                       std::format("{}'s {}", *json, ZudSectionName(section)));
    if (!bytes) return std::unexpected(bytes.error());
    sections.at(static_cast<std::size_t>(section)) = std::move(*bytes);
  }
  auto bytes = EncodeZudFile(zud);
  if (!bytes) {
    return std::unexpected(std::format("{}: {}", path, bytes.error()));
  }
  return bytes;
}

}  // namespace VS::Content
