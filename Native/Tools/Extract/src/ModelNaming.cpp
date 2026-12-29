#include "Extract/ModelNaming.hpp"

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
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Content/ZudFile.hpp"
#include "Core/Sha256.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ItemConversion.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;
using Content::ConversionManifest;
using Content::ConversionOutput;
using Content::DataStore;

template <typename T>
using Result = std::expected<T, std::string>;
using Check = Result<void>;
using Renames = std::map<std::string, std::string, std::less<>>;

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kUntitled = "untitled-";
constexpr std::string_view kUntitledName = "untitled";
constexpr std::string_view kItemNamesPath = "MENU/ITEMNAME.BIN";
constexpr std::string_view kWeaponDirectory = "OBJ";
// A shield's item name follows the blades' (WorkshopAuthoring.cpp).
constexpr std::uint32_t kEquipmentItemBase = 126;
// A template's name and its weapon's name (ZoneTables.hpp enemy layout).
constexpr std::size_t kTemplateNameAt = 0x004;
constexpr std::size_t kTemplateWeaponNameAt = 0x128;
// The ZUD identity bytes that number its body and weapon files.
constexpr std::size_t kCharacterByte = 0;
constexpr std::size_t kWeaponByte = 1;

// Whether `name` gives a model its slug: readable text that is no
// placeholder.
bool Nameable(std::string_view name) {
  if (name.empty() || name.find("[control") != std::string_view::npos) {
    return false;
  }
  const auto slug = SemanticSlug(name);
  return slug && *slug != kUntitledName;
}

// untitled-027 for OBJ/1B.SHP (the hexadecimal stem in decimal); another
// stem's slug after untitled-.
Result<std::string> UntitledModelSlug(std::string_view path) {
  const std::size_t slash = path.rfind('/');
  std::string_view stem =
      path.substr(slash == std::string_view::npos ? 0 : slash + 1);
  if (const std::size_t dot = stem.rfind('.'); dot != std::string_view::npos) {
    stem = stem.substr(0, dot);
  }
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(stem.data(), stem.data() + stem.size(), number, 16);
  if (!stem.empty() && error == std::errc() &&
      end == stem.data() + stem.size()) {
    return std::format("{}{:03}", kUntitled, number);
  }
  auto slug = SemanticSlug(stem);
  if (!slug) return std::unexpected(std::format("{}: {}", path, slug.error()));
  return std::string(kUntitled) + *slug;
}

// Disc paths by their bytes' SHA-256, each list sorted.
using HashPaths = std::map<std::string, std::vector<std::string>, std::less<>>;

Result<HashPaths> HashFiles(const fs::path& root,
                            std::span<const std::string> paths) {
  HashPaths hashes;
  for (const std::string& path : paths) {
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    hashes[HashOf(*source)].push_back(path);
  }
  for (auto& [hash, listed] : hashes) std::ranges::sort(listed);
  return hashes;
}

// The file whose bytes hash to `hash`: the one `number` names, else the first
// by path (as the archetypes match their sections).
std::string MatchOf(const HashPaths& files, std::string_view hash,
                    std::string_view extension, std::uint8_t number) {
  const auto found = files.find(hash);
  if (found == files.end()) return {};
  const std::string numbered = std::format("{:02X}", number);
  for (const std::string& path : found->second) {
    if (DiscStemOf(path, extension) == numbered) return path;
  }
  return found->second.front();
}

std::string TemplateName(const Content::ZndTemplate& data, std::size_t at) {
  auto name =
      DecodeAssetName(std::span(data).subspan(at, Content::kZoneNameBytes));
  return name ? *std::move(name) : std::string{};
}

// The body and weapon files a ZUD holds.
struct ZudModels {
  std::string body;
  std::string weapon;
};

Result<ZudModels> ReadZudModels(const fs::path& root, std::string_view path,
                                const HashPaths& characters,
                                const HashPaths& weapons) {
  auto source = ReadSource(root, path);
  if (!source) return std::unexpected(source.error());
  auto zud = Content::DecodeZudFile(source->bytes);
  if (!zud) return ZudModels{};
  ZudModels models;
  const auto& body = zud->Section(Content::ZudSection::kBody);
  if (!body.empty()) {
    models.body =
        MatchOf(characters, Core::Sha256Hex(body), Content::kShpExtension,
                zud->identity.at(kCharacterByte));
  }
  const auto& weapon = zud->Section(Content::ZudSection::kWeapon);
  if (!weapon.empty()) {
    models.weapon =
        MatchOf(weapons, Core::Sha256Hex(weapon), Content::kWepExtension,
                zud->identity.at(kWeaponByte));
  }
  return models;
}

// Every template of every zone in path order, with the models its ZUD holds.
Result<std::vector<TemplateModels>> ReadTemplates(
    const fs::path& root, std::span<const DataStore::Entry> entries,
    std::span<const std::string> zones, const HashPaths& characters,
    const HashPaths& weapons) {
  std::map<std::string, ZudModels, std::less<>> zud_models;
  std::vector<TemplateModels> templates;
  for (const std::string& path : zones) {
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    auto zone = Content::DecodeZndFile(source->bytes);
    if (!zone) continue;
    for (const Content::ZndEnemy& enemy : zone->enemies) {
      auto zud = ZoneFileRead(entries, enemy.zud, Content::kZudExtension);
      if (!zud) continue;
      auto models = zud_models.find((*zud)->path);
      if (models == zud_models.end()) {
        auto read = ReadZudModels(root, (*zud)->path, characters, weapons);
        if (!read) return std::unexpected(read.error());
        models = zud_models.emplace((*zud)->path, *std::move(read)).first;
      }
      templates.push_back(
          {.name = TemplateName(enemy.data, kTemplateNameAt),
           .weapon_name = TemplateName(enemy.data, kTemplateWeaponNameAt),
           .body = models->second.body,
           .weapon = models->second.weapon});
    }
  }
  return templates;
}

bool HasRaw(std::span<const DataStore::Entry> entries, std::string_view path) {
  return std::ranges::any_of(entries, [path](const DataStore::Entry& entry) {
    return entry.form == kRawForm && entry.path == path;
  });
}

std::string WeaponPath(std::uint8_t model) {
  return std::format("{}/{:02X}{}", kWeaponDirectory, model,
                     Content::kWepExtension);
}

}  // namespace

// The workshop's blades, then its shields, with the WEP model each shows;
// nothing unless ITEMNAME.BIN and both SYD files are extracted.
Result<std::vector<WorkshopModelName>> ReadWorkshopModels(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  using Content::WorkshopKind;
  constexpr std::array kKinds{WorkshopKind::kBlade, WorkshopKind::kShield};
  std::vector<WorkshopModelName> names;
  if (!HasRaw(entries, kItemNamesPath)) return names;
  for (const WorkshopKind kind : kKinds) {
    if (!HasRaw(entries, Content::LayoutOf(kind).source)) return names;
  }
  auto items = ReadItemDisplayNames(root);
  if (!items) return std::unexpected(items.error());
  const auto item = [&items](std::size_t id) {
    return id < items->size() ? items->at(id) : std::string{};
  };
  for (const WorkshopKind kind : kKinds) {
    auto source = ReadSource(root, Content::LayoutOf(kind).source);
    if (!source) return std::unexpected(source.error());
    auto table = DecodeSydRecipes(kind, source->bytes);
    if (!table) return std::unexpected(table.error());
    auto reserved = DecodeSydReservedBytes(kind, source->bytes);
    if (!reserved) return std::unexpected(reserved.error());
    std::vector<std::uint8_t> models(table->blades.size() +
                                     table->pieces.size());
    for (const auto& entry : *reserved) {
      if (entry.offset == kSydModelByte) {
        models.at(entry.legacy_id) = entry.value;
      }
    }
    const auto base = kind == WorkshopKind::kBlade ? 0U : kEquipmentItemBase;
    for (std::uint32_t legacy = 1; legacy < models.size(); ++legacy) {
      const auto id = legacy + base;
      if (kind == WorkshopKind::kBlade && models[legacy] == 0 &&
          item(id) == kUntitledName) {
        continue;
      }
      names.push_back(
          {.name = item(id), .weapon = WeaponPath(models[legacy]), .item = id});
    }
  }
  return names;
}

namespace {
// --- Upgrading a manifest's ids.

// The converter versions that wrote the ids the disc files suggest, and the
// versions that name them.
struct IdUpgrade {
  std::string_view converter;
  std::uint32_t from = 0;
  std::uint32_t to = 0;
};

constexpr std::array kIdUpgrades{
    IdUpgrade{.converter = Content::kShpModelConverterName,
              .from = kLegacyShpModelVersion,
              .to = kSoundViewShpVersion},
    IdUpgrade{.converter = Content::kSeqAnimationConverterName,
              .from = kLegacySeqAnimationVersion,
              .to = kSemanticSeqAnimationVersion},
    IdUpgrade{.converter = Content::kWepModelConverterName,
              .from = kLegacyWepModelVersion,
              .to = kNamedWepModelVersion},
    IdUpgrade{.converter = Content::kZudArchetypeConverterName,
              .from = kItemNumberArchetypeVersion,
              .to = kSoundViewZudVersion},
};

bool AtVersion(const ConversionManifest& manifest, std::string_view converter,
               std::uint32_t version) {
  const auto found = manifest.converters.find(converter);
  return found != manifest.converters.end() && found->second == version;
}

std::string_view BaseName(std::string_view path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string_view DirectoryOf(std::string_view path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string_view::npos ? std::string_view{}
                                         : path.substr(0, slash);
}

// The renamed ids and files of one upgrade.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct IdRenames {
  Renames ids;      // output and image ids
  Renames files;    // root-relative paths
  Renames origins;  // each file moved to another directory: its old path
  // Each moved glTF's new path: its old and new stem (its mesh name).
  std::map<std::string, std::pair<std::string, std::string>, std::less<>> stems;
  std::set<std::string, std::less<>> directories;  // that files move in
  std::set<std::string, std::less<>> base_names;   // of the moved files
  std::vector<std::string> archetypes;             // moved archetype JSON files
};

// Records `output`'s new id and its files' moves from `old_stem` to the new
// id's stem.
void RenameModel(const ConversionOutput& output, const std::string& id,
                 std::string_view old_stem, IdRenames& renames) {
  renames.ids.emplace(output.id, id);
  renames.ids.emplace(ModelImageId(output.id), ModelImageId(id));
  const std::string new_stem = ModelFileStem(id);
  const std::string prefix = std::string(old_stem) + ".";
  for (const std::string& file : output.files) {
    const std::string_view name = BaseName(file);
    if (!name.starts_with(prefix)) continue;
    const std::string_view directory = DirectoryOf(file);
    std::string moved = std::format("{}/{}{}", directory, new_stem,
                                    name.substr(old_stem.size()));
    if (name.ends_with(Content::kGltfSuffix)) {
      renames.stems.emplace(moved, std::pair{std::string(old_stem), new_stem});
    }
    renames.directories.emplace(directory);
    renames.base_names.emplace(name);
    renames.files.emplace(file, std::move(moved));
  }
}

// Records archetype `output`'s new id, the model and image ids of a body of
// its own (model.map.z049u06 -> model.archetype.<slug>), and its files' moves
// from models\zud\<old stem>.* to models\archetypes\<slug>.*.
void MoveArchetype(const ConversionOutput& output, const std::string& id,
                   std::string_view old_stem, IdRenames& renames) {
  renames.ids.emplace(output.id, id);
  const std::string model = "model." + id;
  if (const std::size_t dot = output.id.find('.'); dot != std::string::npos) {
    renames.ids.emplace("model" + output.id.substr(dot), model);
    renames.ids.emplace(ModelImageId(output.id), ModelImageId(model));
  }
  const std::string new_stem = ModelFileStem(id);
  const std::string prefix = std::string(old_stem) + ".";
  const std::string document = prefix + "json";
  for (const std::string& file : output.files) {
    const std::string_view name = BaseName(file);
    std::string moved =
        name.starts_with(prefix)
            ? std::format("{}/{}{}", Content::kArchetypeDirectory, new_stem,
                          name.substr(old_stem.size()))
            : std::format("{}/{}", Content::kArchetypeDirectory, name);
    if (name.ends_with(Content::kGltfSuffix)) {
      renames.stems.emplace(moved, std::pair{std::string(old_stem), new_stem});
    }
    if (name == document) renames.archetypes.push_back(moved);
    renames.directories.emplace(DirectoryOf(file));
    renames.directories.emplace(Content::kArchetypeDirectory);
    renames.base_names.emplace(name);
    renames.origins.emplace(moved, file);
    renames.files.emplace(file, std::move(moved));
  }
}

// The identities PlanRenames names legacy outputs by.
struct LegacyIds {
  const ModelIdentities& identities;
  const PathIdentities& archetypes;
  const Renames& bank_ids;
  bool legacy_archetypes = false;
};

// An earlier upgrade step writes the disc-path id a named output keeps as its
// alias; it becomes the named id too.
void RenameAlias(const ConversionManifest& manifest,
                 const ConversionOutput& output, bool bank,
                 IdRenames& renames) {
  const ConversionOutput* target = manifest.Find(output.alias_of);
  if (target == nullptr || target->source != output.source) return;
  renames.ids.emplace(output.id, output.alias_of);
  if (!bank) {
    renames.ids.emplace(ModelImageId(output.id), ModelImageId(output.alias_of));
  }
}

Check RenameOutput(const ConversionManifest& manifest,
                   const ConversionOutput& output, const LegacyIds& legacy,
                   IdRenames& renames) {
  const bool model = output.converter == Content::kShpModelConverterName;
  const bool weapon = output.converter == Content::kWepModelConverterName;
  const bool bank = output.converter == Content::kSeqAnimationConverterName;
  const bool archetype =
      output.converter == Content::kZudArchetypeConverterName;
  if (!output.alias_of.empty()) {
    if (model || weapon || bank) RenameAlias(manifest, output, bank, renames);
    return {};
  }
  if (model && AtVersion(manifest, output.converter, kLegacyShpModelVersion)) {
    auto identity = IdentityOf(legacy.identities.characters, output.source);
    if (!identity) return std::unexpected(identity.error());
    const auto stem = DiscStemOf(output.source, Content::kShpExtension);
    if (!stem) return std::unexpected(output.source + " is no SHP file");
    if ((*identity)->id != output.id) {
      RenameModel(output, (*identity)->id, *stem, renames);
    }
  } else if (weapon &&
             AtVersion(manifest, output.converter, kLegacyWepModelVersion)) {
    auto identity = IdentityOf(legacy.identities.weapons, output.source);
    if (!identity) return std::unexpected(identity.error());
    const auto stem = DiscStemOf(output.source, Content::kWepExtension);
    if (!stem) return std::unexpected(output.source + " is no WEP file");
    if ((*identity)->id != output.id) {
      RenameModel(output, (*identity)->id, *stem, renames);
    }
  } else if (bank && AtVersion(manifest, output.converter,
                               kLegacySeqAnimationVersion)) {
    const auto id = legacy.bank_ids.find(output.source);
    if (id == legacy.bank_ids.end()) {
      return std::unexpected(output.source + " has no owner to name it by");
    }
    if (id->second != output.id) renames.ids.emplace(output.id, id->second);
  } else if (archetype && legacy.legacy_archetypes) {
    auto identity = IdentityOf(legacy.archetypes, output.source);
    if (!identity) return std::unexpected(identity.error());
    const auto stem = DiscStemOf(output.source, Content::kZudExtension);
    if (!stem) return std::unexpected(output.source + " is no ZUD file");
    MoveArchetype(output, (*identity)->id, *stem, renames);
  }
  return {};
}

Result<IdRenames> PlanRenames(const fs::path& root,
                              const ConversionManifest& manifest) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const bool legacy_models =
      AtVersion(manifest, Content::kShpModelConverterName,
                kLegacyShpModelVersion) ||
      AtVersion(manifest, Content::kSeqAnimationConverterName,
                kLegacySeqAnimationVersion) ||
      AtVersion(manifest, Content::kWepModelConverterName,
                kLegacyWepModelVersion);
  ModelIdentities identities;
  if (legacy_models) {
    auto read = ReadModelIdentities(root, start->entries);
    if (!read) return std::unexpected(read.error());
    identities = *std::move(read);
  }
  const bool legacy_archetypes =
      AtVersion(manifest, Content::kZudArchetypeConverterName,
                kItemNumberArchetypeVersion);
  PathIdentities archetypes;
  if (legacy_archetypes) {
    auto read = ReadArchetypeIdentities(root, start->entries);
    if (!read) return std::unexpected(read.error());
    archetypes = *std::move(read);
  }
  Renames bank_ids;
  if (AtVersion(manifest, Content::kSeqAnimationConverterName,
                kLegacySeqAnimationVersion)) {
    auto read =
        ReadSequenceBankIds(root, start->entries, identities.characters);
    if (!read) return std::unexpected(read.error());
    bank_ids = *std::move(read);
  }
  IdRenames renames;
  const LegacyIds legacy{.identities = identities,
                         .archetypes = archetypes,
                         .bank_ids = bank_ids,
                         .legacy_archetypes = legacy_archetypes};
  for (const ConversionOutput& output : manifest.outputs) {
    if (auto renamed = RenameOutput(manifest, output, legacy, renames);
        !renamed) {
      return std::unexpected(renamed.error());
    }
  }
  return renames;
}

// What a string literal in the file at `file` (root-relative) becomes: its
// glTF's old stem the new one, and a path to a moved file the moved name. A
// file moved to another directory reads its paths from where it was.
std::optional<std::string> RenamedLiteral(std::string_view literal,
                                          std::string_view file,
                                          const IdRenames& renames) {
  if (const auto stems = renames.stems.find(file);
      stems != renames.stems.end() && literal == stems->second.first) {
    return stems->second.second;
  }
  const std::string_view name = BaseName(literal);
  if (!renames.base_names.contains(name)) return std::nullopt;
  const auto origin = renames.origins.find(file);
  const std::string_view from =
      origin == renames.origins.end() ? file : std::string_view(origin->second);
  for (const fs::path& candidate :
       {(Platform::Utf8Path(DirectoryOf(from)) / Platform::Utf8Path(literal))
            .lexically_normal(),
        Platform::Utf8Path(literal).lexically_normal()}) {
    const auto moved = renames.files.find(candidate.generic_string());
    if (moved == renames.files.end()) continue;
    return std::format("{}{}", literal.substr(0, literal.size() - name.size()),
                       BaseName(moved->second));
  }
  return std::nullopt;
}

// `text` with RenamedLiteral applied to each JSON string literal without
// escapes; nothing when none changes.
std::optional<std::string> RenameLiterals(std::string_view text,
                                          std::string_view file,
                                          const IdRenames& renames) {
  std::string renamed;
  std::size_t copied = 0;
  for (std::size_t at = text.find('"'); at != std::string_view::npos;) {
    std::size_t end = at + 1;
    bool escaped = false;
    while (end < text.size() && text[end] != '"') {
      if (text[end] == '\\') {
        escaped = true;
        ++end;
      }
      ++end;
    }
    if (end >= text.size()) break;
    if (!escaped) {
      const std::string_view literal = text.substr(at + 1, end - at - 1);
      if (auto replaced = RenamedLiteral(literal, file, renames)) {
        renamed.append(text.substr(copied, at + 1 - copied));
        renamed.append(*replaced);
        copied = end;
      }
    }
    at = text.find('"', end + 1);
  }
  if (copied == 0) return std::nullopt;
  renamed.append(text.substr(copied));
  return renamed;
}

bool IsIdCharacter(char letter) {
  return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
         (letter >= '0' && letter <= '9') || letter == '.' || letter == '_' ||
         letter == '-';
}

// `text` with every whole id token `ids` maps around `marker` replaced;
// nothing when none is.
std::optional<std::string> RenameMarkedIds(std::string_view text,
                                           const Renames& ids,
                                           std::string_view marker) {
  std::string renamed;
  std::size_t copied = 0;
  bool changed = false;
  for (std::size_t at = text.find(marker); at != std::string_view::npos;) {
    std::size_t begin = at;
    while (begin > copied && IsIdCharacter(text[begin - 1])) --begin;
    std::size_t end = at + marker.size();
    while (end < text.size() && IsIdCharacter(text[end])) ++end;
    std::size_t token_end = end;
    while (token_end > begin && text[token_end - 1] == '.') --token_end;
    if (const auto found = ids.find(text.substr(begin, token_end - begin));
        found != ids.end()) {
      renamed.append(text.substr(copied, begin - copied));
      renamed.append(found->second);
      copied = token_end;
      changed = true;
    }
    at = text.find(marker, end);
  }
  if (!changed) return std::nullopt;
  renamed.append(text.substr(copied));
  return renamed;
}

// `text` with every whole id token `ids` maps replaced: the ids the disc
// files suggest, around ".obj." (model.obj.4f) or ".map."
// (archetype.map.z001u00); nothing when none is.
std::optional<std::string> RenameIds(std::string_view text,
                                     const Renames& ids) {
  constexpr std::array<std::string_view, 2> kMarkers{".obj.", ".map."};
  std::optional<std::string> renamed;
  for (const std::string_view marker : kMarkers) {
    if (auto pass = RenameMarkedIds(renamed ? std::string_view(*renamed) : text,
                                    ids, marker)) {
      renamed = *std::move(pass);
    }
  }
  return renamed;
}

bool IsTextFile(const fs::path& path) {
  const std::string name = path.filename().generic_string();
  if (name.ends_with(".schema.json")) return false;
  return name.ends_with(".json") || name.ends_with(Content::kGltfSuffix) ||
         name.ends_with(".csv");
}

// The JSON, glTF and CSV files under the root's catalogs, models and
// textures, root-relative and sorted.
Result<std::vector<std::string>> TextFiles(const fs::path& root) {
  constexpr std::array kDirectories{std::string_view{"catalogs"},
                                    std::string_view{"models"},
                                    std::string_view{"textures"}};
  std::vector<std::string> files;
  for (const std::string_view directory : kDirectories) {
    const fs::path base = root / Platform::Utf8Path(directory);
    std::error_code error;
    if (!fs::is_directory(base, error)) continue;
    for (fs::recursive_directory_iterator it(base, error), end;
         !error && it != end; it.increment(error)) {
      if (!it->is_regular_file(error) || error || !IsTextFile(it->path())) {
        continue;
      }
      files.push_back(it->path().lexically_relative(root).generic_string());
    }
    if (error) {
      return std::unexpected(Platform::PathText(base) + ": " + error.message());
    }
  }
  std::ranges::sort(files);
  return files;
}

// Rewrites the old ids and file names in every text file; returns how many
// it wrote.
Result<std::size_t> RenameInTextFiles(const fs::path& root,
                                      const IdRenames& renames) {
  auto files = TextFiles(root);
  if (!files) return std::unexpected(files.error());
  std::size_t written = 0;
  for (const std::string& file : *files) {
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
    if (!bytes) return std::unexpected(bytes.error());
    std::string text(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
    bool changed = false;
    const bool json = !file.ends_with(".csv");
    if (json && !renames.files.empty() &&
        (renames.directories.contains(DirectoryOf(file)) ||
         text.find("characters/") != std::string::npos ||
         text.find("weapons/") != std::string::npos)) {
      if (auto renamed = RenameLiterals(text, file, renames)) {
        text = *std::move(renamed);
        changed = true;
      }
    }
    if (auto renamed = RenameIds(text, renames.ids)) {
      text = *std::move(renamed);
      changed = true;
    }
    if (!changed) continue;
    const fs::path path = root / Platform::Utf8Path(file);
    const std::string name = path.filename().generic_string();
    const std::array output{
        OutputBytes{.name = name, .bytes = std::as_bytes(std::span(text))}};
    if (auto wrote = WriteOutputFiles(path.parent_path(), output); !wrote) {
      return std::unexpected(wrote.error());
    }
    ++written;
  }
  return written;
}

// The manifest with the renamed outputs, their old ids as aliases, moved
// files and the naming versions.
ConversionManifest RenamedManifest(ConversionManifest manifest,
                                   const IdRenames& renames,
                                   std::size_t& renamed) {
  std::vector<ConversionOutput> aliases;
  for (ConversionOutput& output : manifest.outputs) {
    for (std::string& file : output.files) {
      if (const auto moved = renames.files.find(file);
          moved != renames.files.end()) {
        file = moved->second;
      }
    }
    if (const auto target = renames.ids.find(output.alias_of);
        !output.alias_of.empty() && target != renames.ids.end()) {
      output.alias_of = target->second;
      output.note = "Compatibility alias of " + target->second;
      continue;
    }
    if (!output.alias_of.empty()) continue;
    const auto id = renames.ids.find(output.id);
    if (id == renames.ids.end()) continue;
    const std::string legacy = output.id;
    output.id = id->second;
    aliases.push_back(AliasOutputOf(output, legacy));
    ++renamed;
  }
  std::ranges::move(aliases, std::back_inserter(manifest.outputs));
  std::ranges::sort(manifest.outputs, {}, &ConversionOutput::id);
  for (const IdUpgrade& upgrade : kIdUpgrades) {
    if (AtVersion(manifest, upgrade.converter, upgrade.from)) {
      manifest.converters[std::string(upgrade.converter)] = upgrade.to;
    }
  }
  return manifest;
}

}  // namespace

Result<bool> MoveUpgradedFile(const fs::path& root, std::string_view from,
                              std::string_view to) {
  const fs::path source = root / Platform::Utf8Path(from);
  const fs::path target = root / Platform::Utf8Path(to);
  std::error_code error;
  const bool has_source = fs::exists(source, error);
  if (error) {
    return std::unexpected(Platform::PathText(source) + ": " + error.message());
  }
  const bool has_target = fs::exists(target, error);
  if (error) {
    return std::unexpected(Platform::PathText(target) + ": " + error.message());
  }
  if (!has_source) {
    if (has_target) return false;
    return std::unexpected(std::format("{} is missing", from));
  }
  if (has_target) {
    return std::unexpected(
        std::format("cannot move {} to {}, which exists", from, to));
  }
  fs::create_directories(target.parent_path(), error);
  if (error) {
    return std::unexpected(Platform::PathText(target.parent_path()) + ": " +
                           error.message());
  }
  fs::rename(source, target, error);
  if (error) {
    return std::unexpected(
        std::format("cannot move {} to {}: {}", from, to, error.message()));
  }
  return true;
}

Result<ModelIdentities> NameModels(
    std::span<const std::string> characters,
    std::span<const std::string> weapons,
    std::span<const TemplateModels> templates,
    std::span<const WorkshopModelName> workshop) {
  std::map<std::string_view, std::string_view> character_names;
  std::map<std::string_view, std::string_view> weapon_names;
  for (const WorkshopModelName& entry : workshop) {
    if (Nameable(entry.name)) {
      weapon_names.try_emplace(entry.weapon, entry.name);
    }
  }
  for (const TemplateModels& entry : templates) {
    if (!entry.body.empty() && Nameable(entry.name)) {
      character_names.try_emplace(entry.body, entry.name);
    }
    if (!entry.weapon.empty() && Nameable(entry.weapon_name)) {
      weapon_names.try_emplace(entry.weapon, entry.weapon_name);
    }
  }
  auto named_characters = NamePaths(characters, character_names,
                                    kCharacterModelIdPrefix, UntitledModelSlug);
  if (!named_characters) return std::unexpected(named_characters.error());
  auto named_weapons =
      NamePaths(weapons, weapon_names, kWeaponModelIdPrefix, UntitledModelSlug);
  if (!named_weapons) return std::unexpected(named_weapons.error());
  return ModelIdentities{.characters = *std::move(named_characters),
                         .weapons = *std::move(named_weapons),
                         .previous_ids = {}};
}

namespace {
using Shapes = std::map<std::string, Content::WepFile>;

// Palettes and pixels can differ even when the complete articulated shape
// matches. Two different named owners would not establish a unique role.
const PathIdentity* MatchingShape(const Content::WepFile& weapon,
                                  const Shapes& shapes,
                                  const PathIdentities& names) {
  const PathIdentity* match = nullptr;
  for (const auto& [path, candidate] : shapes) {
    const Content::ShpModel& geometry = candidate;
    if (geometry != static_cast<const Content::ShpModel&>(weapon) ||
        candidate.rotations != weapon.rotations) {
      continue;
    }
    if (match) return nullptr;
    match = &names.at(path);
  }
  return match;
}

Check NameWeaponShapes(const fs::path& root, ModelIdentities& models) {
  auto& names = models.weapons;
  const auto unnamed = [](const auto& pair) {
    return pair.second.display_name.empty();
  };
  if (std::ranges::none_of(names, unnamed) ||
      std::ranges::all_of(names, unnamed)) {
    return {};
  }
  Shapes shapes;
  Shapes variants;
  std::set<std::string> taken;
  for (const auto& [path, name] : names) {
    auto file = ReadSource(root, path);
    if (!file) return std::unexpected(file.error());
    auto weapon = Content::DecodeWep(file->bytes);
    if (!weapon) return std::unexpected(path + ": " + weapon.error());
    auto& group = name.display_name.empty() ? variants : shapes;
    group.emplace(path, *std::move(weapon));
    taken.insert(name.id);
  }
  for (const auto& [path, weapon] : variants) {
    const auto* match = MatchingShape(weapon, shapes, names);
    if (!match) continue;
    const auto base = match->id + "-shape";
    auto id = base;
    for (std::size_t suffix = 2; taken.contains(id); ++suffix) {
      id = std::format("{}-{}", base, suffix);
    }
    taken.insert(id);
    auto& name = names.at(path);
    models.previous_ids.emplace(id, name.id);
    name = {.id = std::move(id),
            .display_name = match->display_name + " shape"};
  }
  return {};
}
}  // namespace

Result<ModelIdentities> ReadModelIdentities(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<std::string> characters;
  std::vector<std::string> weapons;
  std::vector<std::string> zones;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    if (entry.path.ends_with(Content::kShpExtension)) {
      characters.push_back(entry.path);
    } else if (entry.path.ends_with(Content::kWepExtension)) {
      weapons.push_back(entry.path);
    } else if (entry.path.ends_with(Content::kZndExtension)) {
      zones.push_back(entry.path);
    }
  }
  std::ranges::sort(zones);
  std::vector<TemplateModels> templates;
  if (!zones.empty() && (!characters.empty() || !weapons.empty())) {
    auto character_hashes = HashFiles(root, characters);
    if (!character_hashes) return std::unexpected(character_hashes.error());
    auto weapon_hashes = HashFiles(root, weapons);
    if (!weapon_hashes) return std::unexpected(weapon_hashes.error());
    auto read =
        ReadTemplates(root, entries, zones, *character_hashes, *weapon_hashes);
    if (!read) return std::unexpected(read.error());
    templates = *std::move(read);
  }
  auto workshop = ReadWorkshopModels(root, entries);
  if (!workshop) return std::unexpected(workshop.error());
  auto models = NameModels(characters, weapons, templates, *workshop);
  if (!models) return std::unexpected(models.error());
  if (auto named = NameWeaponShapes(root, *models); !named) {
    return std::unexpected(named.error());
  }
  return models;
}

Result<PathIdentities> NameArchetypes(
    std::span<const std::string> zuds,
    std::span<const TemplateArchetype> templates) {
  std::map<std::string_view, std::string_view> names;
  for (const TemplateArchetype& entry : templates) {
    if (!entry.zud.empty() && Nameable(entry.name)) {
      names.try_emplace(entry.zud, entry.name);
    }
  }
  return NamePaths(zuds, names, kArchetypeIdPrefix, UntitledModelSlug);
}

Result<PathIdentities> ReadArchetypeIdentities(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<std::string> zuds;
  std::vector<std::string> zones;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    if (entry.path.ends_with(Content::kZudExtension)) {
      zuds.push_back(entry.path);
    } else if (entry.path.ends_with(Content::kZndExtension)) {
      zones.push_back(entry.path);
    }
  }
  std::ranges::sort(zones);
  std::vector<TemplateArchetype> templates;
  if (!zuds.empty()) {
    for (const std::string& path : zones) {
      auto source = ReadSource(root, path);
      if (!source) return std::unexpected(source.error());
      auto zone = Content::DecodeZndFile(source->bytes);
      if (!zone) continue;
      for (const Content::ZndEnemy& enemy : zone->enemies) {
        auto zud = ZoneFileRead(entries, enemy.zud, Content::kZudExtension);
        if (!zud) continue;
        templates.push_back({.name = TemplateName(enemy.data, kTemplateNameAt),
                             .zud = (*zud)->path});
      }
    }
  }
  return NameArchetypes(zuds, templates);
}

Result<const PathIdentity*> IdentityOf(const PathIdentities& identities,
                                       std::string_view path) {
  const auto found = identities.find(path);
  if (found == identities.end()) {
    return std::unexpected(std::format("{} has no semantic model id", path));
  }
  return &found->second;
}

std::string ModelFileStem(std::string_view id) {
  const std::size_t dot = id.rfind('.');
  return std::string(dot == std::string_view::npos ? id : id.substr(dot + 1));
}

std::string ModelImageId(std::string_view id) {
  const std::size_t dot = id.find('.');
  return dot == std::string_view::npos ? std::string(id)
                                       : "image" + std::string(id.substr(dot));
}

std::string SequenceBankId(std::string_view owner_id, std::string_view role) {
  return std::format("{}{}.{}", kSequenceBankIdPrefix, ModelFileStem(owner_id),
                     role);
}

Result<ModelIdUpgradeReport> UpgradeModelIds(const fs::path& root) {
  ModelIdUpgradeReport report;
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  if (!*loaded) return report;
  const ConversionManifest& manifest = **loaded;
  if (std::ranges::none_of(kIdUpgrades, [&manifest](const IdUpgrade& upgrade) {
        return AtVersion(manifest, upgrade.converter, upgrade.from);
      })) {
    auto sounds = UpgradeModelSounds(root, manifest);
    if (!sounds) return std::unexpected(sounds.error());
    report.written += *sounds;
    return report;
  }
  auto renames = PlanRenames(root, manifest);
  if (!renames) return std::unexpected(renames.error());
  std::set<fs::path> vacated;
  for (const auto& [from, to] : renames->files) {
    auto moved = MoveUpgradedFile(root, from, to);
    if (!moved) return std::unexpected(moved.error());
    if (*moved) ++report.written;
    vacated.insert((root / Platform::Utf8Path(from)).parent_path());
  }
  // A directory every file moved out of (models\zud) goes too.
  for (const fs::path& directory : vacated) {
    std::error_code error;
    if (fs::is_directory(directory, error) && fs::is_empty(directory, error)) {
      fs::remove(directory, error);
    }
  }
  if (!renames->archetypes.empty()) {
    auto items = ReadItemTable(root);
    if (!items) return std::unexpected(items.error());
    for (const std::string& file : renames->archetypes) {
      auto named = EditJsonOutput(
          root, file, [&file, &items](Content::JsonDocument& json) {
            return NameArchetypeItems(json, file, items->get());
          });
      if (!named) return std::unexpected(named.error());
      if (*named) ++report.written;
    }
  }
  auto written = RenameInTextFiles(root, *renames);
  if (!written) return std::unexpected(written.error());
  report.written += *written;
  const ConversionManifest upgraded =
      RenamedManifest(manifest, *renames, report.renamed);
  if (auto wrote = WriteConversionManifest(root, upgraded); !wrote) {
    return std::unexpected(wrote.error());
  }
  auto sounds = UpgradeModelSounds(root, upgraded);
  if (!sounds) return std::unexpected(sounds.error());
  report.written += *sounds;
  return report;
}

}  // namespace VS::Extract
