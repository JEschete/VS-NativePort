// The disc files of the ids converted documents name (NamedSources.hpp).
#include "Extract/NamedSources.hpp"

#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/SplashImages.hpp"
#include "Content/TextFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;

template <typename T>
using Result = std::expected<T, std::string>;

bool Exists(const fs::path& root, std::string_view path) {
  std::error_code error;
  return fs::exists(root / Platform::Utf8Path(path), error);
}

Result<std::string> ReadText(const fs::path& root, std::string_view path) {
  return Content::ReadTextFile(root / Platform::Utf8Path(path));
}

// Every string `json` holds, wherever it is.
void CollectStrings(const Content::JsonDocument& json,
                    std::set<std::string, std::less<>>& strings) {
  if (json.is_string()) {
    strings.insert(json.get<std::string>());
  } else if (json.is_structured()) {
    for (const auto& value : json) CollectStrings(value, strings);
  }
}

}  // namespace

void NamedSources::Add(std::string id, std::string source) {
  sources_.emplace(std::move(id), std::move(source));
}

void NamedSources::AddZones(std::span<const Content::ZoneRecord> zones) {
  for (const Content::ZoneRecord& zone : zones) {
    const std::string znd = Content::ZoneFilePath(zone.legacy_zone);
    Add(zone.id, znd);
    for (const std::string& room : zone.rooms) {
      if (!room.empty()) Add(room, znd);
    }
    for (const std::string& image : zone.textures) Add(image, znd);
  }
}

void NamedSources::AddItems(std::span<const Content::ItemDefinition> items) {
  for (const Content::ItemDefinition& item : items) {
    Add(item.id, std::string(Content::kItemSource));
  }
}

void NamedSources::AddAnimationSets(
    const Content::AnimationSetRequests& requests,
    const Content::ConversionManifest& previous) {
  for (const Content::AnimationSetRequest& request : requests.requests) {
    if (const auto* output = previous.Find(request.animation_set);
        output != nullptr) {
      Add(request.animation_set, output->source);
    }
  }
}

void NamedSources::AddScriptAssets(const Content::AssetCatalog& assets) {
  const auto add = [&](const Content::AssetRecord* record) {
    if (record != nullptr && !record->provenance.disc_path.empty()) {
      Add(record->id, record->provenance.disc_path);
    }
  };
  const Content::AudioCatalog& audio = assets.Audio();
  for (const Content::AssetHandle handle : audio.music) {
    add(assets.Record(handle));
  }
  for (const Content::AssetHandle handle : audio.sfx_banks) {
    add(assets.Record(handle));
  }
  // Documents name a splash image by its semantic id; older ones by the
  // catalog's id.
  for (const std::string_view path : Content::kSplashImagePaths) {
    const auto id = Content::AssetIdForDiscPath(path);
    const auto handle = id ? assets.Find(*id) : std::nullopt;
    const Content::AssetRecord* record =
        handle ? assets.Record(*handle) : nullptr;
    add(record);
    if (record != nullptr && !record->provenance.disc_path.empty()) {
      Add(Content::CanonicalSplashImageId(record->id),
          record->provenance.disc_path);
    }
  }
}

void NamedSources::AddEffects(const Content::ConversionManifest& previous) {
  for (const Content::ConversionOutput& output : previous.outputs) {
    if (output.converter == Content::kEffectPackageConverter.name) {
      Add(output.id, output.source);
    }
  }
}

const std::string* NamedSources::Find(std::string_view id) const {
  const auto found = sources_.find(id);
  return found == sources_.end() ? nullptr : &found->second;
}

Result<std::vector<Content::SourceDependency>> NamedSources::DependenciesOf(
    const Content::JsonDocument& json, std::string_view own_id,
    SourceHashes& hashes) const {
  std::set<std::string, std::less<>> strings;
  CollectStrings(json, strings);
  strings.emplace(own_id);
  std::set<std::string, std::less<>> files;
  for (const std::string& value : strings) {
    if (const std::string* source = Find(value)) files.insert(*source);
  }
  std::vector<Content::SourceDependency> dependencies;
  for (const std::string& file : files) {
    auto hash = hashes.Of(file);
    if (!hash) return std::unexpected(hash.error());
    dependencies.push_back({.source = file, .source_sha256 = *hash});
  }
  return dependencies;
}

Result<ScriptCatalogs> ReadScriptCatalogs(
    const fs::path& root, const Content::ConversionManifest& previous,
    NamedSources& sources) {
  ScriptCatalogs catalogs;
  auto effects = Content::PublishedEffectIds(previous);
  if (!effects) return std::unexpected(effects.error());
  catalogs.effects = *std::move(effects);
  sources.AddEffects(previous);
  if (Exists(root, Content::kAnimationSetRequestsPath)) {
    auto text = ReadText(root, Content::kAnimationSetRequestsPath);
    if (!text) return std::unexpected(text.error());
    auto requests = Content::ParseAnimationSetRequests(*text);
    if (!requests) {
      return std::unexpected(std::format(
          "{}: {}", Content::kAnimationSetRequestsPath, requests.error()));
    }
    sources.AddAnimationSets(*requests, previous);
    catalogs.requests = *std::move(requests);
  }
  if (!Exists(root, std::format("{}/{}", Content::kCatalogDirectory,
                                Content::kAssetCatalogFile))) {
    return catalogs;
  }
  auto assets = Content::AssetCatalog::Load(root, 1);
  if (!assets) return std::unexpected(assets.error());
  sources.AddScriptAssets(*assets);
  catalogs.assets = *std::move(assets);
  return catalogs;
}

Result<std::vector<Content::ItemDefinition>> ReadPublishedItems(
    const fs::path& root) {
  if (!Exists(root, Content::kItemTablePath)) return {};
  auto text = ReadText(root, Content::kItemTablePath);
  if (!text) return std::unexpected(text.error());
  auto items = Content::ParseItems(*text);
  if (!items) {
    return std::unexpected(
        std::format("{}: {}", Content::kItemTablePath, items.error()));
  }
  return std::vector<Content::ItemDefinition>(items->Definitions().begin(),
                                              items->Definitions().end());
}

Result<NamedSources> ReadEventSources(
    const fs::path& root, const Content::ConversionManifest& previous) {
  NamedSources sources;
  if (Exists(root, Content::ZoneTablePath(Content::ZoneTable::kZones))) {
    auto zones = Content::ReadZoneTables(
        [&root](std::string_view path) { return ReadText(root, path); },
        Content::ZoneTableScope::kPublished);
    if (!zones) {
      return std::unexpected(std::format("the zone tables: {}", zones.error()));
    }
    sources.AddZones(*zones);
  }
  auto items = ReadPublishedItems(root);
  if (!items) return std::unexpected(items.error());
  sources.AddItems(*items);
  if (auto catalogs = ReadScriptCatalogs(root, previous, sources); !catalogs) {
    return std::unexpected(catalogs.error());
  }
  return sources;
}

}  // namespace VS::Extract
