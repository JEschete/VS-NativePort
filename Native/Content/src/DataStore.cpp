#include "Content/DataStore.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AreaMap.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/AudioBank.hpp"
#include "Content/AudioSequence.hpp"
#include "Content/AudioStream.hpp"
#include "Content/BattleNotices.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/CompactFont.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/DataAccess.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EndingArt.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/EventScript.hpp"
#include "Content/FileFonts.hpp"
#include "Content/GimComposition.hpp"
#include "Content/HelpPage.hpp"
#include "Content/ItemHelpText.hpp"
#include "Content/MenuImages.hpp"
#include "Content/MenuText.hpp"
#include "Content/MovieEncoder.hpp"
#include "Content/PuzzleChallengeCatalog.hpp"
#include "Content/ResultImages.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Content/ScoreText.hpp"
#include "Content/SourceStampCache.hpp"
#include "Content/SystemImages.hpp"
#include "Content/TargetText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/TitleImages.hpp"
#include "Content/VariableFont.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Content/ZudFile.hpp"
#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Platform/CrashHandler.hpp"
#include "Platform/Paths.hpp"
#include "Platform/Sha256.hpp"

namespace fs = std::filesystem;

namespace VS::Content {

namespace {

std::shared_ptr<DataStore>& Instance() {
  static std::shared_ptr<DataStore> store;
  return store;
}

// What OpenShared reuses: a store opened for `root` while its manifest files
// still have these sizes and modification times.
struct FileStamp {
  std::optional<std::uintmax_t> size;
  std::optional<fs::file_time_type> modified;
  bool operator==(const FileStamp&) const = default;
};

struct SharedStore {
  fs::path root;
  std::array<FileStamp, 2> stamps;
  std::shared_ptr<DataStore> store;
};

struct SharedStores {
  SharedStore assets;
  std::vector<SharedStore> fixtures;
};

SharedStores& SharedInstance() {
  static SharedStores shared;
  return shared;
}

FileStamp StampOf(const fs::path& path) {
  std::error_code error;
  FileStamp stamp;
  if (const auto size = fs::file_size(path, error); !error) {
    stamp.size = size;
  }
  if (const auto time = fs::last_write_time(path, error); !error) {
    stamp.modified = time;
  }
  return stamp;
}

std::array<FileStamp, 2> StampsOf(const fs::path& root) {
  return {StampOf(root / DataStore::ManifestName),
          StampOf(root / Platform::Utf8Path(kConversionManifestName))};
}

// One spelling per directory, so relative, absolute and dotted spellings of a
// root share its OpenShared store.
fs::path SharedRootOf(const fs::path& root) {
  std::error_code error;
  auto resolved = fs::weakly_canonical(root, error);
  return error ? root.lexically_normal() : resolved;
}

// The last catalog generation issued; handles from earlier catalogs no longer
// resolve.
u32 catalogGeneration = 0;

bool ParseU32(std::string_view s, u32& out) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
  return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

// A disc file type the runtime reads only through a converter's outputs.
// `prefix` is the path start ("" for any directory). `form` is the files.tsv
// form of its sources: raw sources are under disc\ and are rehashed, while
// interleaved ones (movies, XA) have no disc\ copy to hash, so only their
// outputs' files are required.
struct ConvertedType {
  std::string_view prefix;
  std::string_view extension;
  std::string_view converter;
  std::string_view form;
  bool exact = false;
  // How many outputs, each with its own files, a source has (one per image);
  // null when a source has one output, or aliases sharing its files.
  std::size_t (*outputs_of)(std::string_view source) = nullptr;
  // One more source the converter reads part of, by exact path.
  std::string_view also = {};

  [[nodiscard]] bool Matches(std::string_view path) const {
    if (!also.empty() && path == also) return true;
    if (exact) return path == prefix;
    return path.starts_with(prefix) && path.ends_with(extension);
  }
};

constexpr std::string_view kRawForm = "raw";

// The composition plus its indexed 4-bit and 8-bit atlas images.
constexpr std::size_t kGimCompositionOutputs = 3;

std::size_t GimCompositionOutputCount(std::string_view) {
  return kGimCompositionOutputs;
}

constexpr std::array kConvertedTypes{
    ConvertedType{"", ".TIM", "tim-png", kRawForm},
    ConvertedType{"GIM/", ".GIM", kGimCompositionConverter.name, kRawForm,
                  false, &GimCompositionOutputCount},
    ConvertedType{"", ".FBC", "fbc-palette-png", kRawForm},
    ConvertedType{"", ".FBT", "fbt-texture-png", kRawForm},
    ConvertedType{kDisSourcePrefix, kDisSourceExtension, kDisImageConverterName,
                  kRawForm, false, &DisImageCount},
    ConvertedType{kPuzzleChallengeSource, "", kPuzzleChallengeConverter.name,
                  kRawForm, true},
    ConvertedType{kTitleImageSource, "", kTitleImageConverterName, kRawForm,
                  true, &TitleImageCount},
    ConvertedType{kMainMenuImage.source, "", kMenuBackgroundConverter.name,
                  kRawForm, true, nullptr, kAreaMapImage.source},
    ConvertedType{kGameOverImage.source, "", kGameOverImageConverter.name,
                  kRawForm, true},
    ConvertedType{kSystemArtSource, "", kSystemImageConverter.name, kRawForm,
                  true, &SystemImageCount, kLoadingArtSource},
    ConvertedType{kEndingArtSource, "", kEndingArtConverterName, kRawForm, true,
                  &EndingArtCount},
    ConvertedType{kEndingIllustrationPrefix, kEndingIllustrationExtension,
                  kEndingIllustrationConverterName, kRawForm},
    ConvertedType{"", ".SYD", kSydRecipeConverterName, kRawForm},
    ConvertedType{kMaterialSource, "", kMaterialConverterName, kRawForm, true},
    ConvertedType{kItemSource, "", kItemConverterName, kRawForm, true},
    ConvertedType{kLearningSource, "", kLearningConverter.name, kRawForm, true},
    ConvertedType{kStatusSource, "", kStatusConverter.name, kRawForm, true},
    ConvertedType{kActionCategorySource, "", kActionCategoryConverter.name,
                  kRawForm, true},
    ConvertedType{kActionSource, "", kActionCatalogConverter.name, kRawForm,
                  true},
    ConvertedType{kEndingResultsSource, "", kEndingResultsConverter.name,
                  kRawForm, true},
    ConvertedType{kCreditsFontSource, "", kCreditsFontConverter.name, kRawForm,
                  true},
    ConvertedType{kCreditsTimelineSource, "", kCreditsTimelineConverter.name,
                  kRawForm, true},
    ConvertedType{kFieldLocationsSource, "", kFieldLocationsConverter.name,
                  kRawForm, true},
    ConvertedType{kBestiarySource, "", kBestiaryConverter, kRawForm, true},
    ConvertedType{"", ".SHP", "shp-gltf", kRawForm},
    ConvertedType{"", ".SEQ", "seq-gltf", kRawForm},
    ConvertedType{"", ".WEP", "wep-gltf", kRawForm},
    ConvertedType{"", kEsqExtension, kEsqAnimationSetConverterName, kRawForm},
    ConvertedType{"", kEtmExtension, kEtmTextureConverterName, kRawForm},
    ConvertedType{"", kZudExtension, kZudArchetypeConverterName, kRawForm},
    ConvertedType{"", kZndExtension, kZndTableConverterName, kRawForm},
    ConvertedType{"", kRoomExtension, kRoomConverterName, kRawForm},
    ConvertedType{"EVENT/", ".EVT", kEventScriptConverter.name, kRawForm, false,
                  nullptr, kEventSubroutineSource},
    ConvertedType{kAreaMapSourcePrefix, kAreaMapSourceExtension,
                  kAreaMapConverter.name, kRawForm},
    ConvertedType{"EFFECT/", ".P", kEffectPackageConverter.name, kRawForm},
    ConvertedType{kWaveBankPrefix, kWaveBankExtension, kWaveBankConverterName,
                  kRawForm},
    ConvertedType{"", kXaExtension, kXaFlacConverterName, "stream"},
    ConvertedType{"", kMovieExtension, kStrMkvConverterName, kMovieForm},
};

// The fix each stale or missing output error names.
constexpr std::string_view kRerun = " (run VS.Extract extract <disc> <dir>)";

std::string_view RerunFor(std::string_view converter) {
  if (converter == kSystemImageConverter.name) {
    return " (run VS.Extract system-images <dir>)";
  }
  if (converter == kMenuBackgroundConverter.name ||
      converter == kGameOverImageConverter.name) {
    return " (run VS.Extract menu-images <dir>)";
  }
  if (converter == kBestiaryConverter) {
    return " (run VS.Extract bestiary <dir>)";
  }
  if (converter == kSaveTextConverter) return " (run VS.Extract text <dir>)";
  if (converter == kStatusConverter.name) {
    return " (run VS.Extract status <dir>)";
  }
  if (converter == kActionCategoryConverter.name) {
    return " (run VS.Extract action-categories <dir>)";
  }
  if (converter == kActionCatalogConverter.name) {
    return " (run VS.Extract actions <dir>)";
  }
  if (converter == kEndingResultsConverter.name) {
    return " (run VS.Extract ending-results <dir>)";
  }
  if (converter == kCreditsFontConverter.name) {
    return " (run VS.Extract credits-font <dir>)";
  }
  if (converter == kCreditsTimelineConverter.name) {
    return " (run VS.Extract credits-timeline <dir>)";
  }
  if (converter == kFieldLocationsConverter.name) {
    return " (run VS.Extract field-locations <dir>)";
  }
  if (converter == kPuzzleChallengeConverter.name) {
    return " (run VS.Extract puzzle-challenges <dir>)";
  }
  if (converter == kRoomConverterName) return " (run VS.Extract rooms <dir>)";
  if (converter == kEventScriptConverter.name) {
    return " (run VS.Extract events <dir>)";
  }
  if (converter == kAreaMapConverter.name) {
    return " (run VS.Extract areas <dir>)";
  }
  if (converter == kEffectPackageConverter.name) {
    return " (run VS.Extract effects <dir>)";
  }
  return converter == kMaterialConverterName || converter == kItemConverterName
             ? " (run VS.Extract tables <dir>)"
             : kRerun;
}

// Whether `entry` is an empty placeholder, which no converter reads: no
// bytes, one zero byte (the unused SOUND, MUSIC and SE slots), or a small
// file of zeros (the 411 unused EVENT slots, 6144 bytes each).
std::expected<bool, std::string> IsPlaceholder(const DataStore& store,
                                               const DataStore::Entry& entry) {
  constexpr u64 kZeroPlaceholderBytes = 0x1800;
  if (entry.form != kRawForm || entry.size > kZeroPlaceholderBytes) {
    return false;
  }
  if (entry.size == 0) return true;
  std::vector<u8> bytes(static_cast<std::size_t>(entry.size));
  if (!store.Read(entry, 0, bytes)) {
    return std::unexpected("cannot read " +
                           Platform::PathText(store.FileOf(entry)));
  }
  return std::ranges::all_of(bytes, [](u8 value) { return value == 0; });
}

// The SHA-256 of each extracted file one check has read: many outputs share
// a dependency such as EFFECT/EFFPURGE.BIN.
struct SourceHashes {
  std::unordered_map<std::string, std::string> values;
  SourceStampCache& cache;
  SourceVerification verification;
  SourceVerificationStats& statistics;
};

// Whether `entry`'s bytes still hash to `sha256`.
std::expected<bool, std::string> HashMatches(const DataStore& store,
                                             SourceHashes& hashes,
                                             const DataStore::Entry& entry,
                                             std::string_view sha256) {
  const auto found = hashes.values.find(entry.path);
  if (found != hashes.values.end()) return found->second == sha256;
  const auto path = store.FileOf(entry);
  const auto before = ReadSourceFileStamp(path);
  if (!before) return std::unexpected(before.error());
  if (before->size != entry.size) {
    return std::unexpected(
        std::format("{}: source size is {}, expected {} from files.tsv",
                    Platform::PathText(path), before->size, entry.size));
  }
  if (hashes.verification == SourceVerification::kCached &&
      hashes.cache.Use(entry.path, *before, sha256)) {
    hashes.values.emplace(entry.path, sha256);
    ++hashes.statistics.cache_hits;
    return true;
  }
  const auto bytes = store.ReadAll(entry);
  if (!bytes) return std::unexpected(bytes.error());
  const auto digest = Platform::Sha256Of(std::as_bytes(std::span(*bytes)));
  if (!digest) {
    return std::unexpected(Platform::PathText(path) + ": " + digest.error());
  }
  const auto actual = Core::HexOf(*digest);
  ++hashes.statistics.files_hashed;
  hashes.statistics.bytes_hashed += bytes->size();
  const auto after = ReadSourceFileStamp(path);
  if (!after) return std::unexpected(after.error());
  if (*before != *after) {
    return std::unexpected(Platform::PathText(path) +
                           ": source changed during verification; retry");
  }
  hashes.values.emplace(entry.path, actual);
  if (actual != sha256) return false;
  hashes.cache.Remember(entry.path, *after, actual);
  return true;
}

// Whether every file `conversion` lists exists under the data root.
std::expected<void, std::string> RequireOutputFiles(
    const DataStore& store, const ConversionOutput& conversion) {
  for (const std::string& file : conversion.files) {
    const fs::path path = store.Root() / Platform::Utf8Path(file);
    std::error_code error;
    const bool regular = fs::is_regular_file(path, error);
    if (error && error != std::errc::no_such_file_or_directory) {
      return std::unexpected("cannot inspect " + Platform::PathText(path) +
                             ": " + error.message());
    }
    if (!regular) {
      return std::unexpected(std::format(
          "missing {} output {}{}", conversion.converter,
          Platform::PathText(path), RerunFor(conversion.converter)));
    }
  }
  return {};
}

// Whether the output `type`'s converter made from `entry` is current with its
// source and dependencies, and the output holding its files has every file.
// An interleaved source has no extracted bytes to rehash; its output's files
// are still required.
std::expected<void, std::string> RequireConvertedSource(
    const DataStore& store, const ConversionManifest& manifest,
    SourceHashes& hashes, const DataStore::Entry& entry,
    const ConversionOutput& conversion) {
  if (entry.form == kRawForm) {
    const auto current =
        HashMatches(store, hashes, entry, conversion.source_sha256);
    if (!current) return std::unexpected(current.error());
    if (!*current) {
      return std::unexpected(std::format("stale {} source hash for {}{}",
                                         conversion.converter, entry.path,
                                         RerunFor(conversion.converter)));
    }
  }
  for (const SourceDependency& dependency : conversion.dependencies) {
    const DataStore::Entry* dependency_entry = store.Find(dependency.source);
    if (dependency_entry == nullptr) {
      return std::unexpected(std::format("missing {} dependency {} for {}",
                                         conversion.converter,
                                         dependency.source, entry.path));
    }
    const auto matches =
        HashMatches(store, hashes, *dependency_entry, dependency.source_sha256);
    if (!matches) return std::unexpected(matches.error());
    if (!*matches) {
      return std::unexpected(
          std::format("stale {} dependency {} for {}{}", conversion.converter,
                      dependency.source, entry.path, kRerun));
    }
  }
  const ConversionOutput* const files = manifest.FilesOf(conversion);
  if (files == nullptr) {
    return std::unexpected(std::format("{}: alias target {} is not registered",
                                       entry.path, conversion.alias_of));
  }
  return RequireOutputFiles(store, *files);
}

std::expected<void, std::string> RequireConversionOutput(
    const DataStore& store, const ConversionManifest& manifest,
    SourceHashes& hashes, const ConversionRequirement& request) {
  if (auto required = CheckRequiredConverters(
          manifest, std::span<const ConverterVersion>(&request.converter, 1));
      !required) {
    return std::unexpected(required.error() + std::string(kRerun));
  }
  const ConversionOutput* const output = manifest.Find(request.id);
  if (output == nullptr || output->converter != request.converter.name) {
    return std::unexpected(std::format("{} is not a registered {} output",
                                       request.id, request.converter.name));
  }
  const auto require =
      [&](const ConversionOutput& current) -> std::expected<void, std::string> {
    const auto* source = store.Find(current.source);
    if (source == nullptr) {
      return std::unexpected(
          std::format("{}: source {} is not in the extracted data", current.id,
                      current.source));
    }
    return RequireConvertedSource(store, manifest, hashes, *source, current);
  };
  if (auto valid = require(*output); !valid) {
    return valid;
  }
  const ConversionOutput* const files = manifest.FilesOf(*output);
  if (files == nullptr) {
    return std::unexpected(
        std::format("{}: alias target is not registered", request.id));
  }
  return files == output ? std::expected<void, std::string>{} : require(*files);
}

using SourceOutputs = std::vector<const ConversionOutput*>;
using OutputMap = std::unordered_map<std::string_view, SourceOutputs>;

// Each output of `type`'s converter by source path, checking that it names a
// file of `type` in its form and that aliases share one physical output owner.
std::expected<OutputMap, std::string> OutputsBySource(
    const DataStore& store, const ConversionManifest& manifest,
    const ConvertedType& type) {
  OutputMap outputs;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter != type.converter) continue;
    const DataStore::Entry* source = store.Find(output.source);
    if (source == nullptr || source->form != type.form ||
        !type.Matches(output.source)) {
      return std::unexpected(std::format(
          "{} output names a missing or non-{} {}*{} source {}", type.converter,
          type.form, type.prefix, type.extension, output.source));
    }
    auto& matches = outputs[output.source];
    if (!matches.empty() &&
        ((type.outputs_of == nullptr &&
          manifest.FilesOf(*matches.front()) != manifest.FilesOf(output)) ||
         matches.front()->source_sha256 != output.source_sha256)) {
      return std::unexpected(std::format("multiple {} outputs name {}",
                                         type.converter, output.source));
    }
    matches.push_back(&output);
  }
  return outputs;
}

// Whether every file of `type`, other than a placeholder, has its current
// converted output, and every output of its converter names such a file.
std::expected<void, std::string> RequireConvertedType(
    const DataStore& store, const ConversionManifest& manifest,
    SourceHashes& hashes, const ConvertedType& type) {
  const auto outputs = OutputsBySource(store, manifest, type);
  if (!outputs) return std::unexpected(outputs.error());
  for (const DataStore::Entry& entry : store.Entries()) {
    if (!type.Matches(entry.path)) continue;
    const auto found = outputs->find(entry.path);
    if (found == outputs->end()) {
      const auto placeholder = IsPlaceholder(store, entry);
      if (!placeholder) return std::unexpected(placeholder.error());
      if (*placeholder) continue;
      // An interleaved file is listed as "stream" until it is converted.
      if (entry.form != type.form && type.form == kRawForm) {
        return std::unexpected(std::format("{} source is not raw: {}",
                                           type.converter, entry.path));
      }
      return std::unexpected(std::format("no {} output for {}{}",
                                         type.converter, entry.path,
                                         RerunFor(type.converter)));
    }
    if (type.outputs_of != nullptr &&
        found->second.size() != type.outputs_of(entry.path)) {
      return std::unexpected(
          std::format("{} has {} {} outputs; {} expected{}", entry.path,
                      found->second.size(), type.converter,
                      type.outputs_of(entry.path), RerunFor(type.converter)));
    }
    for (const auto* output : found->second) {
      if (auto required =
              RequireConvertedSource(store, manifest, hashes, entry, *output);
          !required) {
        return required;
      }
    }
  }
  return {};
}

struct CatalogRecords {
  std::optional<WorkshopRecipeCatalog> recipes;
  std::optional<MaterialCatalog> materials;
  std::optional<ItemCatalog> items;
  std::optional<BestiaryCatalog> bestiary;
  std::optional<LearningCatalog> learning;
  std::optional<StatusCatalog> status;
  std::optional<ActionCategoryCatalog> action_categories;
  std::optional<ActionCatalog> actions;
  std::optional<EndingResultsCatalog> ending_results;
  std::optional<CreditsFont> credits_font;
  std::optional<FieldLocationCatalog> field_locations;
  std::optional<PuzzleChallengeCatalog> puzzle_challenges;
  std::shared_ptr<const EnemyCatalog> enemies;
};

struct LoadedCatalogs {
  CatalogDatabase database;
  CatalogRecords records;
};

// The catalog families the conversion manifest publishes.
struct CatalogFamilies {
  bool recipes = false;
  bool materials = false;
  bool items = false;
  bool bestiary = false;
  bool learning = false;
  bool status = false;
  bool action_categories = false;
  bool actions = false;
  bool ending_results = false;
  bool credits_font = false;
  bool field_locations = false;
  bool puzzle_challenges = false;
  bool enemies = false;

  [[nodiscard]] bool Any() const {
    return recipes || materials || items || bestiary || learning || status ||
           action_categories || actions || ending_results || credits_font ||
           field_locations || puzzle_challenges || enemies;
  }
};

// Loads one published family unless an earlier family already failed.
template <typename Catalog>
using CatalogResult = std::expected<Catalog, std::string>;

template <typename Catalog>
using CatalogLoader = CatalogResult<Catalog> (*)(const CatalogDatabase&);

template <typename Catalog>
void ReadFamily(const CatalogDatabase& database, bool published,
                std::optional<Catalog>& field,
                std::type_identity_t<CatalogLoader<Catalog>> load,
                std::optional<std::string>& error) {
  if (error || !published) return;
  auto loaded = load(database);
  if (!loaded) {
    error = std::move(loaded.error());
    return;
  }
  field = std::move(*loaded);
}

std::expected<CatalogRecords, std::string> ReadCatalogRecords(
    const CatalogDatabase& database, const CatalogFamilies& families) {
  CatalogRecords records;
  std::optional<std::string> error;
  ReadFamily(database, families.action_categories, records.action_categories,
             &LoadActionCategoryCatalog, error);
  if (!error && families.actions) {
    if (!records.action_categories) {
      return std::unexpected("actions require published action categories");
    }
    auto actions = LoadActionCatalog(database, *records.action_categories);
    if (!actions) return std::unexpected(actions.error());
    records.actions = std::move(*actions);
  }
  ReadFamily(database, families.status, records.status, &LoadStatusCatalog,
             error);
  ReadFamily(database, families.ending_results, records.ending_results,
             &LoadEndingResultsCatalog, error);
  ReadFamily(database, families.credits_font, records.credits_font,
             &LoadCreditsFont, error);
  ReadFamily(database, families.field_locations, records.field_locations,
             &LoadFieldLocationCatalog, error);
  ReadFamily(database, families.puzzle_challenges, records.puzzle_challenges,
             &LoadPuzzleChallengeCatalog, error);
  if (!error && families.learning) {
    auto loaded =
        LoadLearning(database, records.actions ? &*records.actions : nullptr);
    if (!loaded) {
      error = std::move(loaded.error());
    } else {
      records.learning = std::move(*loaded);
    }
  }
  ReadFamily(database, families.recipes, records.recipes, &LoadWorkshopRecipes,
             error);
  ReadFamily(database, families.materials, records.materials, &LoadMaterials,
             error);
  ReadFamily(database, families.items, records.items, &LoadItems, error);
  ReadFamily(database, families.bestiary, records.bestiary, &LoadBestiary,
             error);
  if (error) return std::unexpected(std::move(*error));
  if (records.items && records.materials) {
    auto bound = records.items->WithMaterials(*records.materials);
    if (!bound) return std::unexpected(bound.error());
    records.items = std::move(*bound);
  }
  return records;
}

std::expected<CatalogRecords, std::string> ReadCatalogGraph(
    const CatalogDatabase& database, const CatalogFamilies& families,
    const DataStore& store) {
  auto records = ReadCatalogRecords(database, families);
  if (!records) return std::unexpected(records.error());
  const auto* text = store.SaveText();
  if (records->items) {
    if (!store.IsSaveTransfer()) {
      auto references = ValidateItemTextReferences(
          database, text == nullptr ? nullptr : &text->catalog);
      if (!references) return std::unexpected(references.error());
    }
    const auto* manifest = store.Conversions();
    if (!manifest) return std::unexpected("item catalog without a manifest");
    auto models = records->items->WithModels(*manifest);
    if (!models) return std::unexpected(models.error());
    records->items = std::move(*models);
    if (records->recipes) {
      auto workshop = CheckWorkshopItems(*records->recipes, *records->items);
      if (!workshop) return std::unexpected(workshop.error());
    }
    for (const auto& item : records->items->Definitions()) {
      if (!item.use_action.empty() &&
          (!records->actions ||
           !records->actions->RuntimeIndex(item.use_action))) {
        return std::unexpected(
            std::format("item '{}': use_action '{}' has no published action",
                        item.id, item.use_action));
      }
    }
  }
  if (!families.enemies) return records;
  if (!records->items || !records->materials || !records->actions ||
      text == nullptr) {
    return std::unexpected(
        "enemy catalogs require items, materials, actions and native text");
  }
  auto enemies =
      LoadEnemyCatalogGraph(database, store, text->catalog, *records->items,
                            *records->materials, *records->actions);
  if (!enemies) return std::unexpected(enemies.error());
  records->enemies = std::make_shared<const EnemyCatalog>(std::move(*enemies));
  return records;
}

// One conversion registration: the single output a converter may publish, with
// the converter version the manifest must record for it.
struct CatalogRegistration {
  std::string_view converter;
  std::uint32_t version = 0;
  std::string_view id;
  std::string_view source;
  std::string_view error;
};

bool ValidRegistration(const ConversionManifest& manifest,
                       const ConversionOutput& output,
                       const CatalogRegistration& registration, bool seen) {
  const auto version = manifest.converters.find(registration.converter);
  return !seen && output.id == registration.id &&
         output.source == registration.source && output.alias_of.empty() &&
         version != manifest.converters.end() &&
         version->second == registration.version;
}

// Marks the family published by `output`, or returns its registration error.
std::expected<void, std::string> RegisterFamily(
    const ConversionManifest& manifest, const ConversionOutput& output,
    const CatalogRegistration& registration, bool& family) {
  if (output.converter != registration.converter) return {};
  if (!ValidRegistration(manifest, output, registration, family)) {
    return std::unexpected(std::string(registration.error));
  }
  family = true;
  return {};
}

void AppendSources(std::vector<CatalogTableSource>& sources,
                   std::vector<CatalogTableSource> more) {
  for (auto& source : more) sources.push_back(std::move(source));
}

std::expected<CatalogFamilies, std::string> ReadCatalogFamilies(
    const ConversionManifest& manifest) {
  CatalogFamilies families;
  const std::array registrations{
      std::pair{CatalogRegistration{
                    kEnemyCatalogConverter.name, kEnemyCatalogConverter.version,
                    kEnemyCatalogOutputId, kEnemyCatalogSource,
                    "invalid enemy catalog conversion registration"},
                &families.enemies},
      std::pair{
          CatalogRegistration{
              kActionCategoryConverter.name, kActionCategoryConverter.version,
              kActionCategoryOutputId, kActionCategorySource,
              "invalid action category conversion registration"},
          &families.action_categories},
      std::pair{CatalogRegistration{kActionCatalogConverter.name,
                                    kActionCatalogConverter.version,
                                    kActionOutputId, kActionSource,
                                    "invalid action conversion registration"},
                &families.actions},
      std::pair{
          CatalogRegistration{kStatusConverter.name, kStatusConverter.version,
                              kStatusOutputId, kStatusSource,
                              "invalid status conversion registration"},
          &families.status},
      std::pair{
          CatalogRegistration{kEndingResultsConverter.name,
                              kEndingResultsConverter.version,
                              kEndingResultsOutputId, kEndingResultsSource,
                              "invalid ending results conversion registration "
                              "(run VS.Extract ending-results <dir>)"},
          &families.ending_results},
      std::pair{CatalogRegistration{kCreditsFontConverter.name,
                                    kCreditsFontConverter.version,
                                    kCreditsFontOutputId, kCreditsFontSource,
                                    "invalid credits font conversion "
                                    "registration (run VS.Extract "
                                    "credits-font <dir>)"},
                &families.credits_font},
      std::pair{
          CatalogRegistration{kFieldLocationsConverter.name,
                              kFieldLocationsConverter.version,
                              kFieldLocationsOutputId, kFieldLocationsSource,
                              "invalid field locations conversion "
                              "registration (run VS.Extract field-locations "
                              "<dir>)"},
          &families.field_locations},
      std::pair{
          CatalogRegistration{
              kPuzzleChallengeConverter.name, kPuzzleChallengeConverter.version,
              kPuzzleChallengeOutputId, kPuzzleChallengeSource,
              "invalid puzzle challenge conversion registration (run "
              "VS.Extract puzzle-challenges <dir>)"},
          &families.puzzle_challenges},
      std::pair{CatalogRegistration{kLearningConverter.name,
                                    kLearningConverter.version,
                                    kLearningOutputId, kLearningSource,
                                    "invalid learning conversion registration "
                                    "(run VS.Extract tables <dir>)"},
                &families.learning},
      std::pair{
          CatalogRegistration{kBestiaryConverter, kBestiaryConverterVersion,
                              kBestiaryId, kBestiarySource,
                              "invalid bestiary conversion registration"},
          &families.bestiary},
      std::pair{
          CatalogRegistration{kMaterialConverterName, kMaterialConverterVersion,
                              kMaterialOutputId, kMaterialSource,
                              "invalid material conversion registration "
                              "(run VS.Extract tables <dir>)"},
          &families.materials},
      std::pair{CatalogRegistration{kItemConverterName, kItemConverterVersion,
                                    kItemOutputId, kItemSource,
                                    "invalid item conversion registration "
                                    "(run VS.Extract tables <dir>)"},
                &families.items}};
  for (const auto& output : manifest.outputs) {
    if (output.id == kEnemyCatalogOutputId &&
        output.converter != kEnemyCatalogConverter.name) {
      return std::unexpected("invalid enemy catalog conversion registration");
    }
    for (const auto& [registration, family] : registrations) {
      if (auto marked = RegisterFamily(manifest, output, registration, *family);
          !marked) {
        return std::unexpected(marked.error());
      }
    }
    families.recipes |= output.converter == kSydRecipeConverterName;
  }
  if (families.actions && !families.action_categories) {
    return std::unexpected(
        "the action catalog names action categories, but none are published "
        "(run VS.Extract action-categories <dir>)");
  }
  if (families.enemies &&
      (!families.items || !families.materials || !families.actions)) {
    return std::unexpected(
        "enemy catalogs require published item, material and action catalogs");
  }
  return families;
}

std::expected<void, std::string> CheckEnemyCatalogFiles(
    const ConversionManifest& manifest) {
  const auto* output = manifest.Find(kEnemyCatalogOutputId);
  if (output == nullptr) {
    return std::unexpected("missing enemy catalog conversion registration");
  }
  auto tables = EnemyCatalogGraphSources();
  for (const auto& table : tables) {
    auto schema = table.file;
    schema.replace_extension(".schema.json");
    for (const auto& path : {table.file, schema}) {
      const auto file = path.generic_string();
      if (std::ranges::find(output->files, file) == output->files.end()) {
        return std::unexpected(
            std::format("enemy catalogs: unregistered table file {}", file));
      }
      for (const auto& owner : manifest.outputs) {
        if (owner.id != output->id &&
            std::ranges::find(owner.files, file) != owner.files.end()) {
          return std::unexpected(std::format(
              "enemy catalogs: {} is also claimed by {}", file, owner.id));
        }
      }
    }
  }
  return {};
}

std::vector<CatalogTableSource> CatalogSourcesOf(
    const CatalogFamilies& families) {
  auto sources = families.recipes ? WorkshopCatalogSources()
                                  : std::vector<CatalogTableSource>{};
  if (families.materials) sources.push_back(MaterialCatalogSource());
  if (families.items) sources.push_back(ItemCatalogSource());
  if (families.bestiary) sources.push_back(BestiaryCatalogSource());
  if (families.learning) AppendSources(sources, LearningCatalogSources());
  if (families.status) AppendSources(sources, StatusCatalogSources());
  if (families.ending_results) {
    AppendSources(sources, EndingResultsCatalogSources());
  }
  if (families.credits_font) {
    AppendSources(sources, CreditsFontCatalogSources());
  }
  if (families.field_locations) {
    AppendSources(sources, FieldLocationCatalogSources());
  }
  if (families.puzzle_challenges) {
    AppendSources(sources, PuzzleChallengeCatalogSources());
  }
  if (families.action_categories) {
    AppendSources(sources, ActionCategoryCatalogSources());
  }
  if (families.actions) AppendSources(sources, ActionCatalogSources());
  if (families.enemies) AppendSources(sources, EnemyCatalogGraphSources());
  return sources;
}

// Select only published families: the extractor can open raw/synthetic stores
// before generating their tables. All selected consumers share one cache.
std::expected<std::optional<LoadedCatalogs>, std::string> LoadListedCatalogs(
    const DataStore& store) {
  const auto& root = store.Root();
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) return std::nullopt;
  const auto listed = ReadCatalogFamilies(*manifest);
  if (!listed) return std::unexpected(listed.error());
  const CatalogFamilies& families = *listed;
  if (!families.Any()) return std::nullopt;
  const auto sources = CatalogSourcesOf(families);
  std::vector<CatalogIdentitySource> identities;
  if (families.enemies) {
    if (auto valid = store.RequireConversion(kEnemyCatalogOutputId,
                                             kEnemyCatalogConverter);
        !valid) {
      return std::unexpected(valid.error());
    }
    if (auto valid = CheckEnemyCatalogFiles(*manifest); !valid) {
      return std::unexpected(valid.error());
    }
    auto resources = EnemyCatalogResourceIdentities(store);
    if (!resources) return std::unexpected(resources.error());
    identities = std::move(*resources);
  }
  if (families.actions && !families.enemies) {
    identities.push_back(EffectCatalogIdentity(*manifest));
  }
  if (families.items && !families.enemies) {
    CatalogIdentitySource models{.table = "weapon-models", .ids = {}};
    for (const auto& output : manifest->outputs) {
      if (output.converter == kWepModelConverterName) {
        models.ids.push_back(output.id);
      }
    }
    if (!models.ids.empty()) identities.push_back(std::move(models));
  }
  if (families.recipes && !families.materials) {
    identities.push_back(OriginalWorkshopMaterialIdentities());
  }
  auto database = store.IsSaveTransfer()
                      ? CatalogDatabase::LoadSubset(root, sources, identities)
                      : CatalogDatabase::Load(root, sources, true, identities);
  if (!database) {
    return std::unexpected(
        database.error() +
        " (check catalog-layers.json and layer CSVs; for missing base tables, "
        "re-run VS.Extract tables " +
        Platform::PathText(root) + ")");
  }
  auto records = ReadCatalogGraph(*database, families, store);
  if (!records && database->CacheHit()) {
    Core::LogWarn("content", "compiled catalog rejected; recompiling CSVs: {}",
                  records.error());
    database = CatalogDatabase::Load(root, sources, false, identities);
    if (!database) return std::unexpected(database.error());
    records = ReadCatalogGraph(*database, families, store);
  }
  if (!records) {
    return std::unexpected(records.error() +
                           " (check catalog-layers.json and layer CSVs; run "
                           "VS.Extract tables <dir> for missing base tables)");
  }
  return LoadedCatalogs{std::move(*database), std::move(*records)};
}

// The credits timeline the manifest lists, or nothing when it lists none.
std::expected<std::optional<CreditsTimeline>, std::string> LoadCreditsTimeline(
    const fs::path& root, const ConversionManifest& manifest) {
  const ConversionOutput* output = manifest.Find(kCreditsTimelineOutputId);
  if (output == nullptr) return std::nullopt;
  const std::string rerun(RerunFor(kCreditsTimelineConverter.name));
  const CatalogRegistration registration{
      kCreditsTimelineConverter.name, kCreditsTimelineConverter.version,
      kCreditsTimelineOutputId, kCreditsTimelineSource, ""};
  if (output->converter != registration.converter ||
      !ValidRegistration(manifest, *output, registration, false)) {
    return std::unexpected("invalid credits timeline conversion registration" +
                           rerun);
  }
  const fs::path path = root / Platform::Utf8Path(kCreditsTimelinePath);
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::unexpected("cannot read " + Platform::PathText(path) + rerun);
  }
  const std::string text{std::istreambuf_iterator<char>(in), {}};
  auto timeline = ParseCreditsTimeline(std::as_bytes(std::span(text)));
  if (!timeline) return std::unexpected(timeline.error() + rerun);
  return std::move(*timeline);
}

// catalogs\ also holds the tier-1 tables (catalogs\menu\); either asset
// catalog file means the asset catalog was written and must load.
std::expected<std::optional<AssetCatalog>, std::string> LoadWrittenAssetCatalog(
    const fs::path& root) {
  std::error_code error;
  const fs::path catalogs = root / Platform::Utf8Path(kCatalogDirectory);
  const bool cataloged =
      fs::exists(catalogs / Platform::Utf8Path(kAssetCatalogFile), error) ||
      (!error &&
       fs::exists(catalogs / Platform::Utf8Path(kAudioCatalogFile), error));
  if (cataloged) {
    if (catalogGeneration == std::numeric_limits<u32>::max()) {
      return std::unexpected("asset catalog generations exhausted");
    }
    auto catalog = AssetCatalog::Load(root, ++catalogGeneration);
    if (!catalog) {
      return std::unexpected(catalog.error() + " (re-run VS.Extract catalogs " +
                             Platform::PathText(root) + ")");
    }
    return std::move(*catalog);
  }
  if (error) {
    return std::unexpected("cannot inspect " + Platform::PathText(catalogs) +
                           ": " + error.message());
  }
  return std::nullopt;
}

}  // namespace

DataStore::ScopedOverride::ScopedOverride() {
  m_previous_ = std::move(Instance());
}

DataStore::ScopedOverride::~ScopedOverride() { Restore(); }

std::expected<void, std::string> DataStore::ScopedOverride::OpenSaveTransfer(
    const fs::path& root) {
  if (!m_active_) return std::unexpected("Save transfer scope has ended");
  constexpr std::string_view kConverters[]{
      kMaterialConverterName,        kItemConverterName,
      kWepModelConverterName,        kActionCategoryConverter.name,
      kActionCatalogConverter.name,  kEffectPackageConverter.name,
      kFieldLocationsConverter.name, kRoomConverterName,
      kAreaMapConverter.name,        kSaveScreenConverter.name};
  auto entries = LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  auto manifest = LoadConversionSubset(root, kConverters);
  if (!manifest) return std::unexpected(manifest.error());
  auto store = std::make_shared<DataStore>();
  store->m_save_transfer_ = true;
  store->m_root_ = root;
  store->m_entries_ = std::move(*entries);
  store->m_conversion_manifest_ = std::move(*manifest);
  auto tables = LoadListedCatalogs(*store);
  if (!tables) return std::unexpected(tables.error());
  if (!*tables || !(**tables).records.items || !(**tables).records.actions) {
    return std::unexpected(
        "The selected data folder lacks the item or action catalogs.");
  }
  auto& records = (**tables).records;
  store->m_items_ =
      std::make_shared<const ItemCatalog>(std::move(*records.items));
  store->m_actions_ = std::move(records.actions);
  store->m_field_locations_ = std::move(records.field_locations);
  Instance() = std::move(store);
  return {};
}

void DataStore::ScopedOverride::Restore() noexcept {
  if (!m_active_) return;
  Instance() = std::move(m_previous_);
  m_active_ = false;
}

u32 DataStore::Entry::SectorCount() const {
  const u64 rounded =
      (static_cast<u64>(size) + kDataSectorBytes - 1) / kDataSectorBytes;
  return static_cast<u32>(std::max<u64>(rounded, 1));
}

bool DataStore::Entry::ContainsSector(u32 sector) const {
  return sector >= lba &&
         static_cast<u64>(sector) < static_cast<u64>(lba) + SectorCount();
}

std::expected<std::vector<DataStore::Entry>, std::string>
DataStore::LoadManifest(const fs::path& root) {
  enum : usize {
    kLbaColumn,
    kSizeColumn,
    kFormColumn,
    kPathColumn,
    kColumnCount
  };
  std::ifstream in(root / ManifestName);
  if (!in) {
    return std::unexpected("no extracted data at " +
                           Platform::PathText(root / ManifestName) +
                           " (run VS.Extract extract <disc> <dir>)");
  }
  std::vector<Entry> entries;
  std::string line;
  std::getline(in, line);  // header
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::string_view v(line);
    Entry e;
    std::string_view cols[kColumnCount];
    for (usize column = 0; column < kColumnCount; ++column) {
      const usize tab = column < kPathColumn ? v.find('\t') : v.size();
      if (tab == std::string_view::npos) {
        return std::unexpected("bad line in " +
                               Platform::PathText(root / ManifestName) + ": " +
                               line);
      }
      cols[column] = v.substr(0, tab);
      v = column < kPathColumn ? v.substr(tab + 1) : std::string_view{};
    }
    if (!ParseU32(cols[kLbaColumn], e.lba) ||
        !ParseU32(cols[kSizeColumn], e.size)) {
      return std::unexpected("bad line in " +
                             Platform::PathText(root / ManifestName) + ": " +
                             line);
    }
    e.form = cols[kFormColumn];
    e.path = cols[kPathColumn];
    entries.push_back(std::move(e));
  }
  std::ranges::sort(entries, {}, &Entry::lba);
  return entries;
}

std::expected<std::vector<CatalogTableSource>, std::string>
DataStore::CatalogSources(const ConversionManifest& manifest) {
  if (auto valid = ValidateConversionManifest(manifest); !valid) {
    return std::unexpected(valid.error());
  }
  const auto families = ReadCatalogFamilies(manifest);
  if (!families) return std::unexpected(families.error());
  if (families->enemies) {
    if (auto valid = CheckEnemyCatalogFiles(manifest); !valid) {
      return std::unexpected(valid.error());
    }
  }
  return CatalogSourcesOf(*families);
}

std::expected<std::unique_ptr<DataStore>, std::string> DataStore::LoadResources(
    const fs::path& root) {
  auto entries = LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  auto store = std::make_unique<DataStore>();
  store->m_root_ = root;
  store->m_entries_ = std::move(*entries);
  auto conversions = LoadConversionManifest(root);
  if (!conversions) return std::unexpected(conversions.error());
  store->m_conversion_manifest_ = std::move(*conversions);
  auto catalog = LoadWrittenAssetCatalog(root);
  if (!catalog) return std::unexpected(catalog.error());
  store->m_catalog_ = std::move(*catalog);
  return store;
}

std::expected<void, std::string> DataStore::Open(const fs::path& root) {
  auto resources = LoadResources(root);
  if (!resources) return std::unexpected(resources.error());
  auto store = std::move(*resources);
  if (store->m_conversion_manifest_ &&
      store->m_conversion_manifest_->Find(kSaveTextId) != nullptr) {
    auto text = LoadSaveTextAssets(*store);
    if (!text) return std::unexpected(text.error());
    store->m_save_text_ = std::move(*text);
    if (store->Find(kItemHelpSource) && store->Find("MENU/MAINMENU.PRG")) {
      if (auto valid = ValidateEquipmentText(store->m_save_text_->catalog);
          !valid) {
        return std::unexpected(valid.error() + "; run VS.Extract items <dir>");
      }
    }
    if (store->m_conversion_manifest_->Find(kSaveScreenTextId)) {
      if (auto cards = ResolveCardMessages(store->m_save_text_->catalog);
          !cards) {
        return std::unexpected(cards.error() +
                               "; run VS.Extract save-screen <dir>");
      }
    }
    for (const auto& menu : kMenuTextSources) {
      if (!store->Find(menu.path)) continue;
      const auto* output =
          store->m_conversion_manifest_->Find(kNativeTextCatalogId);
      if (!output || (output->source != menu.path &&
                      std::ranges::find(output->dependencies, menu.path,
                                        &SourceDependency::source) ==
                          output->dependencies.end())) {
        return std::unexpected(
            std::string(menu.path) +
            ": missing text; run VS.Extract menu-text <dir>");
      }
      if (auto valid = menu.validate(store->m_save_text_->catalog); !valid) {
        return std::unexpected(valid.error());
      }
    }
    if (store->Find(kManualTopicSource) &&
        store->m_conversion_manifest_->Find(HelpPageId(1))) {
      const auto* output =
          store->m_conversion_manifest_->Find(kNativeTextCatalogId);
      if (!output ||
          (output->source != kManualTopicSource &&
           std::ranges::find(output->dependencies, kManualTopicSource,
                             &SourceDependency::source) ==
               output->dependencies.end())) {
        return std::unexpected(
            "missing manual topics; run VS.Extract help-pages <dir>");
      }
      if (auto valid = ValidateManualTopics(store->m_save_text_->catalog);
          !valid) {
        return std::unexpected(valid.error());
      }
    }
  }
  if (store->m_conversion_manifest_ &&
      store->m_conversion_manifest_->Find(kNoticeImportId)) {
    if (auto registered =
            CheckBattleNoticeRegistration(*store->m_conversion_manifest_);
        !registered) {
      return std::unexpected(registered.error());
    }
    if (!store->m_save_text_) {
      return std::unexpected("battle notices: missing native text catalog");
    }
    if (auto valid = ValidateBattleNotices(store->m_save_text_->catalog);
        !valid) {
      return std::unexpected(valid.error());
    }
    if (auto valid = ValidateBattleMenu(store->m_save_text_->catalog); !valid) {
      return std::unexpected(valid.error() +
                             "; run VS.Extract battle-notices <dir>");
    }
    if (auto valid = ValidateTargetText(store->m_save_text_->catalog); !valid) {
      return std::unexpected(valid.error() +
                             "; run VS.Extract battle-notices <dir>");
    }
  }
  auto tables = LoadListedCatalogs(*store);
  if (!tables) return std::unexpected(tables.error());
  if (*tables) {
    store->m_workshop_recipes_ = std::move((**tables).records.recipes);
    store->m_materials_ = std::move((**tables).records.materials);
    if ((**tables).records.items) {
      store->m_items_ = std::make_shared<const ItemCatalog>(
          std::move(*(**tables).records.items));
    }
    store->m_learning_ = std::move((**tables).records.learning);
    store->m_status_ = std::move((**tables).records.status);
    store->m_action_categories_ =
        std::move((**tables).records.action_categories);
    store->m_actions_ = std::move((**tables).records.actions);
    if (store->m_actions_) {
      if (store->m_conversion_manifest_) {
        auto effects = PublishedEffectIds(*store->m_conversion_manifest_);
        if (!effects) return std::unexpected(effects.error());
        store->m_effect_ids_ = std::move(*effects);
      }
      const auto count = store->m_actions_->actions.size() +
                         store->m_actions_->native_actions.size();
      for (std::size_t i = 0; i < count; ++i) {
        const auto index = static_cast<int>(i);
        if (!store->ActionEffect(index)) {
          const auto* rule = store->m_actions_->RuleByRuntimeIndex(index);
          return std::unexpected(std::format(
              "action {}: effect '{}' has no usable presentation package",
              index, rule ? rule->effect : ""));
        }
      }
    }
    store->m_ending_results_ = std::move((**tables).records.ending_results);
    if (store->m_ending_results_) {
      const auto* catalog =
          store->m_save_text_ ? &store->m_save_text_->catalog : nullptr;
      for (const auto& rank : store->m_ending_results_->ranks) {
        const auto line = ResolveScoreRank(rank, catalog);
        if (!line) return std::unexpected(line.error());
      }
    }
    store->m_credits_font_ = std::move((**tables).records.credits_font);
    store->m_field_locations_ = std::move((**tables).records.field_locations);
    store->m_puzzle_challenges_ =
        std::move((**tables).records.puzzle_challenges);
    store->m_enemies_ = std::move((**tables).records.enemies);
    store->m_catalog_tables_ = std::move((**tables).database);
  }
  if (store->m_conversion_manifest_) {
    auto timeline = LoadCreditsTimeline(root, *store->m_conversion_manifest_);
    if (!timeline) return std::unexpected(timeline.error());
    store->m_credits_timeline_ = std::move(*timeline);
  }
  if (*tables && (**tables).records.bestiary) {
    if (!store->m_save_text_) {
      return std::unexpected("bestiary: missing native text catalog");
    }
    auto references = ValidateBestiaryTextReferences(
        *store->m_catalog_tables_, store->m_save_text_->catalog);
    if (!references) {
      return std::unexpected(references.error());
    }
  }
  if (store->m_catalog_tables_) {
    if (auto cached = store->m_catalog_tables_->PublishCache(); !cached) {
      Core::LogWarn("content",
                    "catalog validated; cache could not be saved: {}",
                    cached.error());
    }
    for (const auto& conflict : store->m_catalog_tables_->Conflicts()) {
      VS::Core::LogInfo("content", "catalog conflict {} [{}]: {} overrides {}",
                        conflict.table, conflict.key, conflict.winning_source,
                        conflict.previous_source);
    }
  }
  VS::Core::LogInfo("content", "extracted data: {} files, {} assets from {}",
                    store->m_entries_.size(),
                    store->m_catalog_ ? store->m_catalog_->Size() : 0,
                    Platform::PathText(root));
  Instance() = std::move(store);
  return {};
}

std::optional<std::uint16_t> DataStore::ActionEffect(int runtime_index) const {
  const auto* rule =
      m_actions_ ? m_actions_->RuleByRuntimeIndex(runtime_index) : nullptr;
  if (!rule) return std::nullopt;
  if (rule->effect.empty()) return 0;
  const auto number = m_effect_ids_.NumberOf(rule->effect);
  if (!number || *number == 0 || !std::in_range<std::uint16_t>(*number)) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(*number);
}

std::expected<void, std::string> DataStore::OpenShared(const fs::path& root) {
  auto& [assets, fixtures] = SharedInstance();
  const auto key = SharedRootOf(root);
  const auto stamps = StampsOf(root);
  if (assets.store && assets.root == key) {
    if (assets.stamps == stamps) {
      Instance() = assets.store;
      return {};
    }
    assets = {};
  }
  const auto cached = std::ranges::find(fixtures, key, &SharedStore::root);
  if (cached != fixtures.end()) {
    if (cached->stamps == stamps) {
      std::rotate(fixtures.begin(), cached, cached + 1);
      Instance() = fixtures.front().store;
      return {};
    }
    fixtures.erase(cached);
  }
  if (auto opened = Open(root); !opened) {
    return opened;
  }
  SharedStore entry{.root = key, .stamps = stamps, .store = Instance()};
  if (entry.store->Catalog() != nullptr) {
    assets = std::move(entry);
  } else {
    constexpr std::size_t kSharedFixtures = 16;
    if (fixtures.size() == kSharedFixtures) fixtures.pop_back();
    fixtures.insert(fixtures.begin(), std::move(entry));
  }
  return {};
}

std::expected<void, std::string> DataStore::RequireCatalog() const {
  if (m_catalog_) return {};
  return std::unexpected(
      "no asset catalog in " +
      Platform::PathText(m_root_ / Platform::Utf8Path(kCatalogDirectory)) +
      " (run VS.Extract catalogs " + Platform::PathText(m_root_) +
      ", or prepare the disc again with VS.Launcher)");
}

std::expected<void, std::string> DataStore::RequireConversion(
    std::string_view id, ConverterVersion converter) const {
  const std::array outputs{ConversionRequirement{id, converter}};
  return RequireConversionOutputs(outputs);
}

std::expected<void, std::string> DataStore::RequireConversionOutputs(
    std::span<const ConversionRequirement> outputs,
    SourceVerificationStats* statistics) const {
  SourceVerificationStats local;
  auto& measured = statistics != nullptr ? *statistics : local;
  measured = {};
  for (const auto& output : outputs) {
    if (!IsContentId(output.id)) {
      return std::unexpected(
          std::format("invalid conversion output id '{}'", output.id));
    }
  }
  if (!m_conversion_manifest_) {
    return std::unexpected("no conversion manifest is loaded");
  }
  SourceStampCache cache(m_root_);
  SourceHashes hashes{.values = {},
                      .cache = cache,
                      .verification = SourceVerification::kFull,
                      .statistics = measured};
  for (const auto& output : outputs) {
    if (auto valid = RequireConversionOutput(*this, *m_conversion_manifest_,
                                             hashes, output);
        !valid) {
      return valid;
    }
  }
  return {};
}

namespace {
// Whether the disc holds a zone file, whose rooms place enemies.
bool HoldsZones(const DataStore& store) {
  return std::ranges::any_of(store.Entries(), [](const DataStore::Entry& file) {
    return file.path.starts_with("MAP/") && file.path.ends_with(".ZND");
  });
}

// Enemies spawn only from the published enemy graph (#199), which the catalog
// load has already verified against its sources; there is no ZND fallback.
std::expected<void, std::string> RequireEnemyCatalog(const DataStore& store) {
  if (store.Enemies() != nullptr ||
      store.Find(kEnemyCatalogSource) == nullptr || !HoldsZones(store)) {
    return {};
  }
  const auto root = Platform::PathText(store.Root());
  const auto bindings =
      Platform::PathText(store.Root() / Platform::Utf8Path(kEnemyBindingsFile));
  return std::unexpected(std::format(
      "{}: missing enemy catalog; run VS.Extract enemy-bindings {} {} and "
      "VS.Extract enemies {} {}, or VS.Extract extract <disc> {}",
      kEnemyCatalogOutputId, root, bindings, root, bindings, root));
}
}  // namespace

std::expected<void, std::string> DataStore::RequireConversions(
    SourceVerification verification,
    SourceVerificationStats* statistics) const {
  SourceVerificationStats local;
  auto& measured = statistics != nullptr ? *statistics : local;
  measured = {};
  if (!m_conversion_manifest_) {
    return std::unexpected(
        "no conversion manifest in " +
        Platform::PathText(m_root_ /
                           Platform::Utf8Path(kConversionManifestName)) +
        " (run VS.Extract extract <disc> <dir>)");
  }
  if (auto required =
          CheckRequiredConverters(*m_conversion_manifest_, kRequiredConverters);
      !required) {
    return std::unexpected(required.error() + std::string(kRerun));
  }
  if (auto enemies = RequireEnemyCatalog(*this); !enemies) {
    return enemies;
  }
  SourceStampCache cache(m_root_);
  if (auto loaded = cache.Load(); !loaded) {
    Core::LogWarn("content", "source stamp cache ignored; checking sources: {}",
                  loaded.error());
  }
  SourceHashes hashes{.values = {},
                      .cache = cache,
                      .verification = verification,
                      .statistics = measured};
  for (const ConvertedType& type : kConvertedTypes) {
    if (auto required =
            RequireConvertedType(*this, *m_conversion_manifest_, hashes, type);
        !required) {
      return required;
    }
  }
  if (Find("SE/EFFECT00.DAT") ||
      m_conversion_manifest_->Find(kAudioSequenceIndexId)) {
    if (auto valid = RequireConversionOutput(
            *this, *m_conversion_manifest_, hashes,
            {kAudioSequenceIndexId, kAudioSequenceConverter});
        !valid) {
      return std::unexpected(valid.error() +
                             "; run VS.Extract audio-sequences <dir>");
    }
  }
  if (m_conversion_manifest_->Find(kNoticeImportId)) {
    if (auto valid =
            RequireConversionOutput(*this, *m_conversion_manifest_, hashes,
                                    {kNoticeImportId, kNoticeConverter});
        !valid) {
      return std::unexpected(valid.error() +
                             "; run VS.Extract battle-notices <dir>");
    }
  }
  if (Find(kFontMetricsSource) && Find(kSystemArtSource)) {
    for (const auto& font : {kCompactFontSpec, kVariableFontSpec}) {
      if (auto required =
              RequireConversionOutput(*this, *m_conversion_manifest_, hashes,
                                      {font.id, font.converter});
          !required) {
        return std::unexpected(std::format("{}; run VS.Extract {} <dir>",
                                           required.error(), font.command));
      }
    }
  }
  // The save-screen converter's outputs each name one of its three sources
  // (#62); MCMAN.BIN is also a save-text source, so they are checked by id.
  if (Find(kSaveScreenImageSource) != nullptr &&
      Find(kSaveScreenDataSource) != nullptr &&
      Find(kSaveScreenTextSource) != nullptr) {
    if (Find(kTitleFileFont.source) && Find(kDataFileFont.source)) {
      for (const auto& font : {kTitleFileFont, kDataFileFont}) {
        if (auto required =
                RequireConversionOutput(*this, *m_conversion_manifest_, hashes,
                                        {font.id, font.converter});
            !required) {
          return std::unexpected(required.error() +
                                 "; run VS.Extract file-fonts <dir>");
        }
      }
    }
    if (auto required = CheckRequiredConverters(*m_conversion_manifest_,
                                                kSaveScreenConverters);
        !required) {
      return std::unexpected(required.error() +
                             "; run VS.Extract save-screen <dir>");
    }
    for (const auto id : {kSaveScreenImageId, kSaveLocationPalettesId,
                          kSaveFileIconsId, kSaveScreenTextId}) {
      const auto* output = m_conversion_manifest_->Find(id);
      const auto* source = output == nullptr ? nullptr : Find(output->source);
      if (source == nullptr || output->converter != kSaveScreenConverter.name) {
        return std::unexpected(
            std::string(id) +
            ": missing save-screen assets; run VS.Extract save-screen <dir>");
      }
      if (auto required = RequireConvertedSource(*this, *m_conversion_manifest_,
                                                 hashes, *source, *output);
          !required) {
        return required;
      }
    }
  }
  // The text/font converter owns sections of two sources, not one container
  // per output. Keep section ownership distinct from the generic file gate.
  if (Find("MENU/MCMAN.BIN") != nullptr && Find("TITLE/TITLE.PRG") != nullptr) {
    for (const auto id : {kSaveTextId, kSaveFontId, kSaveFontImageId}) {
      const auto* output = m_conversion_manifest_->Find(id);
      const auto* source = output == nullptr ? nullptr : Find(output->source);
      if (source == nullptr || output->converter != kSaveTextConverter) {
        return std::unexpected(
            std::string(id) +
            ": missing native save text; run VS.Extract text <dir>");
      }
      if (auto required = RequireConvertedSource(*this, *m_conversion_manifest_,
                                                 hashes, *source, *output);
          !required) {
        return required;
      }
    }
    if (const auto* output = m_conversion_manifest_->Find(kNativeTextCatalogId);
        output != nullptr) {
      const auto* source = Find(output->source);
      if (source == nullptr ||
          output->converter != kNativeTextCatalogConverter) {
        return std::unexpected("native text: invalid contributor source");
      }
      if (auto required = RequireConvertedSource(*this, *m_conversion_manifest_,
                                                 hashes, *source, *output);
          !required) {
        return required;
      }
    }
  }
  if (auto saved = cache.Publish(); !saved) {
    Core::LogWarn("content", "sources verified; cache could not be saved: {}",
                  saved.error());
  }
  Core::LogDebug(
      "content", "source verification: {} hashes ({} bytes), {} stamp hits",
      measured.files_hashed, measured.bytes_hashed, measured.cache_hits);
  return {};
}

std::expected<void, std::string> DataStore::ReadAsset(AssetHandle asset,
                                                      std::span<u8> out) const {
  if (!m_catalog_) {
    return std::unexpected("asset read refused: no asset catalog is loaded");
  }
  const AssetRecord* record = m_catalog_->Record(asset);
  if (record == nullptr) {
    return std::unexpected(std::format(
        "asset read refused: handle {}/{} was not issued by the open catalog "
        "(generation {})",
        asset.index, asset.generation, m_catalog_->Generation()));
  }
  if (out.size() > record->LoadBytes()) {
    return std::unexpected(
        std::format("asset read refused: {} bytes exceed {}'s {}-byte load",
                    out.size(), record->id, record->LoadBytes()));
  }
  const usize bytes = std::min<usize>(out.size(), record->bytes);
  const fs::path path = m_catalog_->FileOf(*record);
  std::ifstream file(path, std::ios::binary);
  file.read(reinterpret_cast<char*>(out.data()),
            static_cast<std::streamsize>(bytes));
  if (!file || static_cast<usize>(file.gcount()) != bytes) {
    return std::unexpected(std::format("cannot read {} bytes of {} ({})", bytes,
                                       Platform::PathText(path), record->id));
  }
  std::fill(out.begin() + static_cast<std::ptrdiff_t>(bytes), out.end(), u8{0});
  return {};
}

const DataStore* DataStore::Get() { return Instance().get(); }

std::shared_ptr<const DataStore> DataStore::Retain() { return Instance(); }

const DataStore::Entry* DataStore::Find(std::string_view path) const {
  for (const Entry& e : m_entries_) {
    if (e.path == path) {
      return &e;
    }
  }
  return nullptr;
}

const DataStore::Entry* DataStore::FindBySector(u32 lba) const {
  auto it = std::ranges::upper_bound(m_entries_, lba, {}, &Entry::lba);
  if (it == m_entries_.begin()) {
    return nullptr;
  }
  --it;
  return it->ContainsSector(lba) ? &*it : nullptr;
}

fs::path DataStore::FileOf(const Entry& e) const {
  // a converted file keeps the disc name with its form as the extension
  // (MOV/TITLE.STR.mkv)
  const fs::path disc = m_root_ / "disc" / fs::path(e.path);
  fs::path result = disc;
  if (e.form != "raw") result += "." + e.form;
  return result;
}

bool DataStore::Read(const Entry& e, u64 offset, std::span<u8> out) const {
  std::ifstream f(FileOf(e), std::ios::binary);
  if (!f) {
    return false;
  }
  f.seekg(static_cast<std::streamoff>(offset));
  f.read(reinterpret_cast<char*>(out.data()),
         static_cast<std::streamsize>(out.size()));
  return static_cast<usize>(f.gcount()) == out.size();
}

std::expected<std::vector<u8>, std::string> DataStore::ReadAll(
    const Entry& e) const {
  std::vector<u8> data(e.size);
  if (!Read(e, 0, data)) {
    return std::unexpected("cannot read " + Platform::PathText(FileOf(e)));
  }
  return data;
}

}  // namespace VS::Content

int VS::Content::ReadDiscBytes(unsigned lba, unsigned bytes, void* dest) {
  using VS::u32;
  using VS::u64;
  using VS::u8;
  using VS::usize;
  using VS::Content::DataStore;
  const DataStore* store = DataStore::Get();
  if (store == nullptr) {
    return 0;
  }
  // A read runs on through consecutive files, as the drive read sectors
  // (MCDATA.BIN is read together with the MCMAN.BIN after it). Bytes past a
  // file's end inside its last sector, and sectors no file holds, read as 0.
  static std::unordered_set<std::string> logged;
  auto* out = static_cast<u8*>(dest);
  u32 sector = lba;
  usize remaining = bytes;
  while (remaining != 0) {
    const DataStore::Entry* e = store->FindBySector(sector);
    if (e == nullptr) {
      VS::Core::LogError(
          "content",
          "no extracted file holds sector {} (read of {} bytes at sector {})",
          sector, bytes, lba);
      VS::Platform::LogCallStack("bad disc read");
      std::memset(out, 0, remaining);
      return 0;
    }
    const u64 offset =
        static_cast<u64>(sector - e->lba) * DataStore::kDataSectorBytes;
    const u32 sectors = e->SectorCount();
    const usize span = std::min<usize>(
        remaining, (static_cast<u64>(e->lba) + sectors - sector) *
                       DataStore::kDataSectorBytes);
    const usize n = static_cast<usize>(
        std::min<u64>(span, offset < e->size ? e->size - offset : 0));
    if (n != 0 && !store->Read(*e, offset, std::span(out, n))) {
      VS::Core::LogError("content", "read failed: {} at {} ({} bytes)", e->path,
                         offset, n);
      return 0;
    }
    std::memset(out + n, 0, span - n);
    const auto level = logged.insert(e->path).second
                           ? VS::Core::LogLevel::Info
                           : VS::Core::LogLevel::Debug;
    VS::Core::Log(level, "content", "disc read: {} (sector {}, {} bytes, {})",
                  e->path, sector, span, e->form);
    out += span;
    remaining -= span;
    sector += static_cast<u32>(span / DataStore::kDataSectorBytes);
  }
  return 1;
}
