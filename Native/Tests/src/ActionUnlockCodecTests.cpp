#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Save/MemoryCard/ActionUnlockCodec.hpp"
#include "TestSupport/ActionRoot.hpp"

namespace {
namespace Content = VS::Content;
namespace MemoryCard = VS::Save::MemoryCard;
namespace Support = VS::test_support;

const Content::ActionCatalog& Actions() {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  if (catalog == nullptr) FAIL("action catalog is unavailable");
  return *catalog;
}
}  // namespace

TEST_CASE("Learned actions pack eight to a byte from the high bit",
          "[save][save-memory-card][action-unlock-codec]") {
  Support::ActionRoot root;
  const auto& catalog = Actions();
  std::set<std::string, std::less<>> identities;
  for (const int index : {0, 3, 7, 8, 100, 255}) {
    const auto* rule = catalog.Rule(index);
    REQUIRE(rule != nullptr);
    identities.insert(rule->id);
  }
  MemoryCard::ActionUnlockImage expected{};
  expected.at(0) = std::byte{0x91};
  expected.at(1) = std::byte{0x80};
  expected.at(12) = std::byte{0x08};
  expected.at(31) = std::byte{0x01};
  CHECK(MemoryCard::EncodeActionUnlocks(identities, catalog) == expected);
  CHECK(MemoryCard::DecodeActionUnlocks(expected, catalog) == identities);
}

TEST_CASE("Memory-card action unlock codec maps legacy numbers to identities",
          "[action-unlock-codec][memory-card]") {
  Support::ActionRoot root;
  const auto& catalog = Actions();
  const auto* first = catalog.Rule(1);
  const auto* second = catalog.Rule(2);
  REQUIRE(first != nullptr);
  REQUIRE(second != nullptr);
  const std::set<std::string, std::less<>> identities{first->id, second->id};

  const auto encoded = MemoryCard::EncodeActionUnlocks(identities, catalog);
  REQUIRE(encoded);
  CHECK(std::to_integer<std::uint8_t>(encoded->at(0)) == 0x60);

  const auto decoded = MemoryCard::DecodeActionUnlocks(*encoded, catalog);
  REQUIRE(decoded);
  CHECK(*decoded == identities);
}

TEST_CASE("Memory-card action unlock codec refuses native-only actions",
          "[action-unlock-codec][memory-card]") {
  Support::ActionRoot root;
  auto catalog = Actions();
  Content::ActionRule native{};
  native.id = "action.native-unlock";
  native.name = "Native action";
  native.kind = 2;
  catalog.native_actions.push_back(native);
  const std::set<std::string, std::less<>> identities{native.id};

  const auto encoded = MemoryCard::EncodeActionUnlocks(identities, catalog);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().find("no original memory-card action number") !=
        std::string::npos);

  const auto unknown =
      MemoryCard::EncodeActionUnlocks({"action.not-published"}, catalog);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().find("not in the action catalog") != std::string::npos);
}

TEST_CASE("Memory-card action unlock codec refuses malformed images",
          "[action-unlock-codec][memory-card]") {
  Support::ActionRoot root;
  const auto decoded =
      MemoryCard::DecodeActionUnlocks(std::span<const std::byte>{}, Actions());
  REQUIRE_FALSE(decoded);
  CHECK(decoded.error().find("wrong size") != std::string::npos);
}
