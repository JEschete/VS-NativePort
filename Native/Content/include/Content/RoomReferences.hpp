#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The stable ids room records name instead of the legacy numbers the MPD
// sections hold (ASSET_PIPELINE.md §6.3, #198): items, rooms, enemy
// templates, images, events and the like. A room's typed records keep the
// numbers the runtime indexes by; its authored files name each one by id, and
// a room converter fills one map per conversion from the catalogs.
//
// A domain is a short lowercase name (`item`, `room`, `enemy`, `image`) that
// the record family using it documents with its legacy key.
namespace VS::Content {

class RoomReferences {
 public:
  // Binds `legacy` and `id` in `domain`; refuses an empty id and a number or
  // id already bound to something else there.
  [[nodiscard]] std::expected<void, std::string> Add(std::string_view domain,
                                                     std::int64_t legacy,
                                                     std::string id);
  // The id bound to `legacy`; the error names the domain and number.
  [[nodiscard]] std::expected<std::string, std::string> IdOf(
      std::string_view domain, std::int64_t legacy) const;
  // The number bound to `id`; the error names the domain and id.
  [[nodiscard]] std::expected<std::int64_t, std::string> LegacyOf(
      std::string_view domain, std::string_view id) const;

 private:
  struct Domain {
    std::string name;
    std::vector<std::pair<std::int64_t, std::string>> bindings;
  };
  [[nodiscard]] const Domain* Find(std::string_view domain) const;
  // Vectors, not maps: moving the references then cannot throw.
  std::vector<Domain> domains_;
};

}  // namespace VS::Content
