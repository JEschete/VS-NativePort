#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackages.hpp"

// The converted effect packages (#216): every effects/<slug>.json the
// conversion manifest publishes, current against its disc file and the
// EFFPURGE.BIN binding and action table it was named and bound from.
namespace VS::Content {

class EffectPackageCatalog {
 public:
  // Refuses a repeated id or two documents from one package file.
  [[nodiscard]] static std::expected<EffectPackageCatalog, std::string> Build(
      std::vector<EffectDocument> effects);

  [[nodiscard]] const std::vector<EffectDocument>& Effects() const {
    return effects_;
  }
  [[nodiscard]] const EffectDocument* Find(std::string_view id) const;
  // The effect converted from EFFECT/ENNN.P, by N.
  [[nodiscard]] const EffectDocument* FindPackage(std::uint32_t number) const;

 private:
  std::vector<EffectDocument> effects_;  // by id
};

// Loads and validates every published effect; refuses a missing, stale or
// invalid one by name. Every call reads the files again: the caller keeps the
// catalog for as long as the store it came from.
using SharedEffectPackages = std::shared_ptr<const EffectPackageCatalog>;
[[nodiscard]] std::expected<SharedEffectPackages, std::string>
LoadEffectPackages(const DataStore& store);

// The effect converted from EFFECT/ENNN.P, loaded and validated alone, as the
// battle binds one package per effect; refuses as LoadEffectPackages does,
// and a package number nothing converted.
using SharedEffectDocument = std::shared_ptr<const EffectDocument>;
[[nodiscard]] std::expected<SharedEffectDocument, std::string>
LoadEffectPackage(const DataStore& store, std::uint32_t number);

// Whether the conversion manifest publishes the effect converted from
// EFFECT/ENNN.P; an effect without one plays no package of its own.
[[nodiscard]] bool EffectPackagePublished(const DataStore& store,
                                          std::uint32_t number);

// The id of every effect the manifest publishes by the package number it was
// converted from, without reading the files; refuses an output whose source
// is no package file and two outputs of one package.
[[nodiscard]] std::expected<EffectIds, std::string> PublishedEffectIds(
    const ConversionManifest& manifest);

// The effect ids the catalogs' effect references name (the effects identity
// table): every effect the manifest publishes.
[[nodiscard]] CatalogIdentitySource EffectCatalogIdentity(
    const ConversionManifest& manifest);

}  // namespace VS::Content
