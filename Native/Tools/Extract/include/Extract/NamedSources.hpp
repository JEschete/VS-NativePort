#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"

// The disc file each stable id a converted document names comes from. A room
// or event output records the files of the ids it names as dependencies, so a
// changed one converts it again and the runtime refuses it until then.
namespace VS::Extract {

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
class NamedSources {
 public:
  // Binds `id` to `source` unless `id` is bound already.
  void Add(std::string id, std::string source);
  // A zone, its rooms and its texture images by the zone's ZND.
  void AddZones(std::span<const Content::ZoneRecord> zones);
  void AddItems(std::span<const Content::ItemDefinition> items);
  // Each shared animation set `requests` loads, by the disc file `previous`
  // converted it from.
  void AddAnimationSets(const Content::AnimationSetRequests& requests,
                        const Content::ConversionManifest& previous);
  // The music, sound banks and splash images scripts name, by their records'
  // disc files.
  void AddScriptAssets(const Content::AssetCatalog& assets);
  // Each effect `previous` publishes, by the package file it converted.
  void AddEffects(const Content::ConversionManifest& previous);

  // The disc file `id` comes from; nullptr when no catalog binds it.
  [[nodiscard]] const std::string* Find(std::string_view id) const;

  // The files `own_id` and every string `json` holds come from, with their
  // hashes, sorted by file. Strings no catalog binds add nothing.
  [[nodiscard]] std::expected<std::vector<Content::SourceDependency>,
                              std::string>
  DependenciesOf(const Content::JsonDocument& json, std::string_view own_id,
                 SourceHashes& hashes) const;

 private:
  std::map<std::string, std::string, std::less<>> sources_;
};

// The catalogs scripts name besides zones and items, when published.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ScriptCatalogs {
  std::optional<Content::AnimationSetRequests> requests;
  std::optional<Content::AssetCatalog> assets;
  // The effects `previous` publishes; none before the effects convert.
  Content::EffectIds effects;
};

// Reads the script catalogs published under `root` and binds their sources.
[[nodiscard]] std::expected<ScriptCatalogs, std::string> ReadScriptCatalogs(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, NamedSources& sources);

// The item table published under `root`; empty when there is none.
[[nodiscard]] std::expected<std::vector<Content::ItemDefinition>, std::string>
ReadPublishedItems(const std::filesystem::path& root);

// The sources of every id an event script can name, from the zone tables,
// items and script catalogs published under `root`. A catalog the root lacks
// binds nothing.
[[nodiscard]] std::expected<NamedSources, std::string> ReadEventSources(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous);

}  // namespace VS::Extract
