#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Content/RoomReferences.hpp"

namespace {

using VS::Content::RoomReferences;

constexpr std::int64_t kDagger = 1;
constexpr std::int64_t kShortSword = 2;

[[nodiscard]] RoomReferences Items() {
  RoomReferences references;
  REQUIRE(references.Add("item", kDagger, "item.dagger").has_value());
  REQUIRE(references.Add("item", kShortSword, "item.short-sword").has_value());
  return references;
}

}  // namespace

TEST_CASE("Room references map legacy numbers and ids both ways per domain",
          "[content-tables][mpd]") {
  RoomReferences references = Items();
  REQUIRE(references.Add("room", kDagger, "room.untitled-001").has_value());

  CHECK(references.IdOf("item", kShortSword) ==
        std::string{"item.short-sword"});
  CHECK(references.LegacyOf("item", "item.dagger") == kDagger);
  CHECK(references.IdOf("room", kDagger) == std::string{"room.untitled-001"});
  // Rebinding the same pair is accepted.
  CHECK(references.Add("item", kDagger, "item.dagger").has_value());
}

TEST_CASE("Room references refuse conflicting and empty bindings",
          "[content-tables][mpd]") {
  RoomReferences references = Items();

  const auto renamed = references.Add("item", kDagger, "item.knife");
  REQUIRE_FALSE(renamed.has_value());
  CHECK(renamed.error() == "item 1 is already item.dagger, not item.knife");
  const auto reused = references.Add("item", 3, "item.dagger");
  REQUIRE_FALSE(reused.has_value());
  CHECK(reused.error() == "item id item.dagger is already item 1, not 3");
  const auto empty = references.Add("item", 3, "");
  REQUIRE_FALSE(empty.has_value());
  CHECK(empty.error() == "item 3 is bound to an empty id");
}

TEST_CASE("Room references name the domain and key they cannot find",
          "[content-tables][mpd]") {
  const RoomReferences references = Items();

  const auto number = references.IdOf("enemy", kDagger);
  REQUIRE_FALSE(number.has_value());
  CHECK(number.error() == "no enemy id names enemy 1");
  const auto id = references.LegacyOf("item", "item.axe");
  REQUIRE_FALSE(id.has_value());
  CHECK(id.error() == "unknown item id \"item.axe\"");
}
