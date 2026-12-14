#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"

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

}  // namespace VS::Content
