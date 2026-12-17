#pragma once

#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The effect ids an action or event script names an effect package by
// (plan D26, #216): each id the conversion manifest publishes (an
// effects/<slug>.json, EffectPackageLoading.hpp) stands for the package
// number the runtime plays, the index of EFFECT/E<N>.P in EFFPURGE's file
// table. Authored files name ids; the runtime keeps the number.
namespace VS::Content {

// The catalog identity table of the published effect ids, which catalog
// effect references name (EffectCatalogIdentity).
inline constexpr std::string_view kEffectCatalogTable = "effects";

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
class EffectIds {
 public:
  // Binds `id` to `number`; refuses an empty id and an id or number already
  // bound to something else.
  [[nodiscard]] std::expected<void, std::string> Add(std::uint32_t number,
                                                     std::string id) {
    if (id.empty()) {
      return std::unexpected(
          std::format("effect package {} has an empty id", number));
    }
    if (const auto found = ids_.find(number); found != ids_.end()) {
      return std::unexpected(std::format("effect package {} is both {} and {}",
                                         number, found->second, id));
    }
    if (const auto found = numbers_.find(id); found != numbers_.end()) {
      return std::unexpected(std::format(
          "effect id {} names packages {} and {}", id, found->second, number));
    }
    numbers_.emplace(id, number);
    ids_.emplace(number, std::move(id));
    return {};
  }

  [[nodiscard]] std::optional<std::uint32_t> NumberOf(
      std::string_view id) const {
    const auto found = numbers_.find(id);
    if (found == numbers_.end()) return std::nullopt;
    return found->second;
  }
  // The id bound to `number`, else null.
  [[nodiscard]] const std::string* IdOf(std::uint32_t number) const {
    const auto found = ids_.find(number);
    return found != ids_.end() ? &found->second : nullptr;
  }
  [[nodiscard]] const std::map<std::uint32_t, std::string>& ByNumber() const {
    return ids_;
  }
  [[nodiscard]] bool Empty() const { return ids_.empty(); }

  bool operator==(const EffectIds&) const = default;

 private:
  std::map<std::uint32_t, std::string> ids_;
  std::map<std::string, std::uint32_t, std::less<>> numbers_;
};

}  // namespace VS::Content
