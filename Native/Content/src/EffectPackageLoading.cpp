#include "Content/EffectPackageLoading.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AudioStream.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ImageFiles.hpp"

namespace VS::Content {
namespace {

constexpr std::string_view kRerunEffects = " (run VS.Extract effects <dir>)";

std::string PackageSource(std::uint32_t number) {
  return std::format("EFFECT/E{:03}.P", number);
}

const ConversionOutput* PublishedPackage(const DataStore& store,
                                         const std::string& source) {
  const ConversionManifest* const manifest = store.Conversions();
  return manifest == nullptr
             ? nullptr
             : manifest->FindSource(kEffectPackageConverter.name, source);
}

// Reads and validates the published effect `id`.
std::expected<EffectDocument, std::string> ReadEffect(
    const ImageFileReader& read, std::string_view id) {
  const std::string path = EffectPath(id);
  auto bytes = read(path);
  if (!bytes) {
    return std::unexpected(
        std::format("cannot read {}{}", path, kRerunEffects));
  }
  auto effect = ParseEffectDocument(*bytes, path, read);
  if (!effect) return std::unexpected(effect.error());
  if (effect->id != id) {
    return std::unexpected(
        std::format("{}: its id is '{}'; expected '{}'", path, effect->id, id));
  }
  if (const auto& stream = effect->package.audio_stream;
      stream && !read(AudioStreamFile(*stream))) {
    return std::unexpected(std::format(
        "{}: audio stream {} is not converted (run VS.Extract extract "
        "<disc> <dir>)",
        path, *stream));
  }
  return effect;
}

}  // namespace

std::expected<EffectPackageCatalog, std::string> EffectPackageCatalog::Build(
    std::vector<EffectDocument> effects) {
  std::ranges::sort(effects, {}, &EffectDocument::id);
  std::map<std::uint32_t, std::string_view> packages;
  for (std::size_t index = 0; index < effects.size(); ++index) {
    const EffectDocument& effect = effects[index];
    if (index > 0 && effects[index - 1].id == effect.id) {
      return std::unexpected(
          std::format("two effects are named '{}'", effect.id));
    }
    const std::optional<std::uint32_t> number =
        effect.origin ? EffectPackageNumber(effect.origin->source)
                      : std::nullopt;
    if (!number) continue;
    if (const auto [owner, added] = packages.try_emplace(*number, effect.id);
        !added) {
      return std::unexpected(std::format("{} and {} both come from {}",
                                         owner->second, effect.id,
                                         effect.origin->source));
    }
  }
  EffectPackageCatalog catalog;
  catalog.effects_ = std::move(effects);
  return catalog;
}

const EffectDocument* EffectPackageCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(effects_, id, {}, &EffectDocument::id);
  return found != effects_.end() && found->id == id ? &*found : nullptr;
}

const EffectDocument* EffectPackageCatalog::FindPackage(
    std::uint32_t number) const {
  const auto found =
      std::ranges::find_if(effects_, [number](const auto& effect) {
        return effect.origin &&
               EffectPackageNumber(effect.origin->source) == number;
      });
  return found != effects_.end() ? &*found : nullptr;
}

std::expected<std::shared_ptr<const EffectPackageCatalog>, std::string>
LoadEffectPackages(const DataStore& store) {
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected(std::format("no conversion manifest publishes {}{}",
                                       kEffectPackageConverter.name,
                                       kRerunEffects));
  }
  std::vector<ConversionRequirement> required;
  for (const ConversionOutput& output : manifest->outputs) {
    if (output.converter == kEffectPackageConverter.name &&
        output.alias_of.empty()) {
      required.push_back(
          {.id = output.id, .converter = kEffectPackageConverter});
    }
  }
  if (required.empty()) {
    return std::unexpected(std::format("no {} output publishes an effect{}",
                                       kEffectPackageConverter.name,
                                       kRerunEffects));
  }
  if (auto current = store.RequireConversionOutputs(required); !current) {
    return std::unexpected(current.error() + std::string(kRerunEffects));
  }
  const ImageFileReader read = DirectoryFileReader(store.Root());
  std::vector<EffectDocument> effects;
  for (const ConversionRequirement& output : required) {
    auto effect = ReadEffect(read, output.id);
    if (!effect) return std::unexpected(effect.error());
    effects.push_back(*std::move(effect));
  }
  auto catalog = EffectPackageCatalog::Build(std::move(effects));
  if (!catalog) return std::unexpected(catalog.error());
  return std::make_shared<const EffectPackageCatalog>(*std::move(catalog));
}

std::expected<SharedEffectDocument, std::string> LoadEffectPackage(
    const DataStore& store, std::uint32_t number) {
  const std::string source = PackageSource(number);
  const ConversionOutput* const output = PublishedPackage(store, source);
  if (output == nullptr) {
    return std::unexpected(std::format("no {} output publishes {}{}",
                                       kEffectPackageConverter.name, source,
                                       kRerunEffects));
  }
  const std::vector<ConversionRequirement> required{
      {.id = output->id, .converter = kEffectPackageConverter}};
  if (auto current = store.RequireConversionOutputs(required); !current) {
    return std::unexpected(current.error() + std::string(kRerunEffects));
  }
  auto effect = ReadEffect(DirectoryFileReader(store.Root()), output->id);
  if (!effect) return std::unexpected(effect.error());
  return std::make_shared<const EffectDocument>(*std::move(effect));
}

bool EffectPackagePublished(const DataStore& store, std::uint32_t number) {
  return PublishedPackage(store, PackageSource(number)) != nullptr;
}

std::expected<EffectIds, std::string> PublishedEffectIds(
    const ConversionManifest& manifest) {
  EffectIds ids;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter != kEffectPackageConverter.name ||
        !output.alias_of.empty()) {
      continue;
    }
    const std::optional<std::uint32_t> number =
        EffectPackageNumber(output.source);
    if (!number) {
      return std::unexpected(std::format(
          "effect {} comes from {}, which is no EFFECT/ENNN.P package{}",
          output.id, output.source, kRerunEffects));
    }
    if (auto added = ids.Add(*number, output.id); !added) {
      return std::unexpected(added.error() + std::string(kRerunEffects));
    }
  }
  return ids;
}

CatalogIdentitySource EffectCatalogIdentity(
    const ConversionManifest& manifest) {
  CatalogIdentitySource identity{.table = std::string(kEffectCatalogTable),
                                 .ids = {}};
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter == kEffectPackageConverter.name &&
        output.alias_of.empty()) {
      identity.ids.push_back(output.id);
    }
  }
  return identity;
}

}  // namespace VS::Content
