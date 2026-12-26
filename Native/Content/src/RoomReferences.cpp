// Stable ids for the legacy numbers in room sections (RoomReferences.hpp).
#include "Content/RoomReferences.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ConversionManifest.hpp"
#include "Content/ItemCatalog.hpp"

namespace VS::Content {

const RoomReferences::Domain* RoomReferences::Find(
    std::string_view domain) const {
  const auto found = std::ranges::find(domains_, domain, &Domain::name);
  return found == domains_.end() ? nullptr : &*found;
}

std::expected<void, std::string> RoomReferences::Add(std::string_view domain,
                                                     std::int64_t legacy,
                                                     std::string id) {
  if (id.empty()) {
    return std::unexpected(
        std::format("{} {} is bound to an empty id", domain, legacy));
  }
  if (domain == kRoomItemDomain && NativeItemKind(id)) {
    return std::unexpected(std::format("item '{}' has no import number", id));
  }
  if (const Domain* bound = Find(domain); bound != nullptr) {
    for (const auto& [number, name] : bound->bindings) {
      if (number == legacy && name == id) {
        return {};
      }
      if (number == legacy) {
        return std::unexpected(std::format("{} {} is already {}, not {}",
                                           domain, legacy, name, id));
      }
      if (name == id) {
        return std::unexpected(std::format("{} id {} is already {} {}, not {}",
                                           domain, id, domain, number, legacy));
      }
    }
  } else {
    domains_.push_back(Domain{.name = std::string{domain}, .bindings = {}});
  }
  const auto target = std::ranges::find(domains_, domain, &Domain::name);
  target->bindings.emplace_back(legacy, std::move(id));
  return {};
}

std::expected<void, std::string> RoomReferences::AddNativeItem(std::string id,
                                                               ItemKind kind) {
  if (!IsContentId(id) || LegacyOf(kRoomItemDomain, id) || NativeItemKind(id)) {
    return std::unexpected(
        std::format("invalid or duplicate native room item '{}'", id));
  }
  native_items_.emplace_back(std::move(id), kind);
  return {};
}

std::optional<ItemKind> RoomReferences::NativeItemKind(
    std::string_view id) const {
  const auto found = std::ranges::find(
      native_items_, id, &std::pair<std::string, ItemKind>::first);
  if (found == native_items_.end()) return std::nullopt;
  return found->second;
}

std::expected<std::string, std::string> RoomReferences::IdOf(
    std::string_view domain, std::int64_t legacy) const {
  if (const Domain* bound = Find(domain); bound != nullptr) {
    const auto found = std::ranges::find(
        bound->bindings, legacy, &std::pair<std::int64_t, std::string>::first);
    if (found != bound->bindings.end()) {
      return found->second;
    }
  }
  return std::unexpected(
      std::format("no {} id names {} {}", domain, domain, legacy));
}

std::expected<std::int64_t, std::string> RoomReferences::LegacyOf(
    std::string_view domain, std::string_view id) const {
  if (const Domain* bound = Find(domain); bound != nullptr) {
    const auto found = std::ranges::find(
        bound->bindings, id, &std::pair<std::int64_t, std::string>::second);
    if (found != bound->bindings.end()) {
      return found->first;
    }
  }
  return std::unexpected(std::format("unknown {} id \"{}\"", domain, id));
}

}  // namespace VS::Content
