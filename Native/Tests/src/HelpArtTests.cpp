#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/HelpArt.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/NativeImage.hpp"
#include "Menu/HelpArtStore.hpp"

namespace {
using help_art_tests::Bytes;
using help_art_tests::HelpArtStore;
using help_art_tests::Hf1Art;
using VS::Content::HelpArt;
using VS::Content::ImageDepth;

constexpr std::uint32_t kBasicControls = 1;
constexpr std::uint32_t kReadMe = 14;

std::expected<HelpArt, std::string> CurrentArt(std::uint32_t topic) {
  const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
  if (store == nullptr) return std::unexpected("no data store is open");
  return VS::Content::LoadHelpArt(*store, topic);
}

std::string ErrorOf(const std::expected<HelpArt, std::string>& art) {
  return art ? std::string{} : art.error();
}

constexpr std::uint32_t kGrownTiles = 60;
constexpr std::uint16_t kMagenta = 0x7C1F;

void GrowBasicControls(VS::Content::HelpAtlasAssets& atlas) {
  help_art_tests::GrowAtlas(atlas, kGrownTiles, kBasicControls);
}

void RecolourAtlas(VS::Content::HelpAtlasAssets& atlas) {
  atlas.image.image.palettes.at(0).at(5) = kMagenta;
}
}  // namespace

TEST_CASE("Help art holds the words of the HF1 file it was converted from",
          "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(3);
  store.AddTopic(kBasicControls, assets, page);
  REQUIRE(store.Open());

  const auto art = CurrentArt(kBasicControls);
  INFO(ErrorOf(art));
  REQUIRE(art);
  CHECK(*art == Hf1Art(assets));
  REQUIRE(art->tiles.size() == 3);
  CHECK(art->tiles[1].words[0] == 0x8281);
  REQUIRE(art->cluts.size() == 16);
  CHECK(art->cluts[15].colors[15] == 0x80FF);
}

TEST_CASE("Four-bit help art holds the words of its HF1 file",
          "[content-images][help-art]") {
  HelpArtStore store;
  const Bytes assets = help_art_tests::HelpAssetBytes(1, 1);
  const std::uint16_t tile = 0;
  store.AddTopic(
      kReadMe, assets,
      help_art_tests::HelpPageBytes(16, 0, std::span(&tile, 1), 16, 16));
  REQUIRE(store.Open());

  const auto art = CurrentArt(kReadMe);
  INFO(ErrorOf(art));
  REQUIRE(art);
  CHECK(*art == Hf1Art(assets));
  REQUIRE(art->tiles.size() == 1);
  CHECK(art->tiles[0].words[0] == 0x0201);
}

TEST_CASE("Help art follows edits to the native atlas, not its HF1 file",
          "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(2);
  store.AddTopic(kBasicControls, assets, page);
  REQUIRE(store.Open());
  const auto edited =
      store.EditAtlas(kBasicControls, ImageDepth::kIndexed8, GrowBasicControls);
  INFO((edited ? std::string{} : edited.error()));
  REQUIRE(edited);

  const auto art = CurrentArt(kBasicControls);
  INFO(ErrorOf(art));
  REQUIRE(art);
  REQUIRE(art->tiles.size() == kGrownTiles);
  CHECK(art->tiles.back().slot == kGrownTiles - 1);
  CHECK(std::ranges::all_of(art->tiles.back().words,
                            [](std::uint16_t word) { return word == 0x3B3B; }));
  CHECK(art->tiles[0] == Hf1Art(assets).tiles[0]);
  CHECK(Hf1Art(assets).tiles.size() == 2);
}

TEST_CASE("Help art follows a recoloured atlas palette",
          "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(2);
  store.AddTopic(kBasicControls, assets, page);
  REQUIRE(store.Open());
  const auto edited =
      store.EditAtlas(kBasicControls, ImageDepth::kIndexed8, RecolourAtlas);
  INFO((edited ? std::string{} : edited.error()));
  REQUIRE(edited);

  const auto art = CurrentArt(kBasicControls);
  INFO(ErrorOf(art));
  REQUIRE(art);
  REQUIRE_FALSE(art->cluts.empty());
  CHECK(art->cluts[0].colors[5] == kMagenta);
  CHECK(art->tiles == Hf1Art(assets).tiles);
}

TEST_CASE("Help art packs each slot once and refuses conflicting atlases",
          "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(2);
  store.AddTopic(kBasicControls, assets, page);
  REQUIRE(store.Open());
  const VS::Content::DataStore* const current = VS::Content::DataStore::Get();
  REQUIRE(current != nullptr);
  REQUIRE(current->Conversions() != nullptr);
  auto atlas = VS::Content::LoadHelpAtlasAssets(
      current->Root(), *current->Conversions(),
      VS::Content::HelpAtlasImageId(kBasicControls, ImageDepth::kIndexed8));
  INFO((atlas ? std::string{} : atlas.error()));
  REQUIRE(atlas);

  std::vector<VS::Content::HelpAtlasAssets> same{*atlas, *atlas};
  const auto packed = VS::Content::PackHelpArt(same);
  INFO(ErrorOf(packed));
  REQUIRE(packed);
  CHECK(*packed == Hf1Art(assets));

  std::vector<VS::Content::HelpAtlasAssets> conflicting{*atlas, *atlas};
  conflicting[1].image.image.indices[0] ^= 1U;
  const auto refused = VS::Content::PackHelpArt(conflicting);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().find("tile 0 differs") != std::string::npos);
}

TEST_CASE(
    "Help art is empty for a topic without art and refuses unknown topics",
    "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(2);
  store.AddTopic(kBasicControls, assets, page);
  store.AddTopic(5, help_art_tests::HelpAssetBytes(0, 0),
                 help_art_tests::EmptyHelpPageBytes());
  REQUIRE(store.Open());

  const auto placeholder = CurrentArt(5);
  INFO(ErrorOf(placeholder));
  REQUIRE(placeholder);
  CHECK(*placeholder == HelpArt{});
  const auto unlisted = CurrentArt(kReadMe);
  REQUIRE(unlisted);
  CHECK(*unlisted == HelpArt{});
  for (const std::uint32_t topic : {0U, 15U}) {
    const auto refused = CurrentArt(topic);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() ==
          std::format("manual topic {} is not one of topics 1 to 14", topic));
  }
}

TEST_CASE("Help art refuses stale or unconverted data",
          "[content-images][help-art]") {
  HelpArtStore store;
  const auto [assets, page] = help_art_tests::EightBitTopic(2);
  store.AddTopic(kBasicControls, assets, page);

  SECTION("art from the converter before the native ids") {
    REQUIRE(store.Open(VS::Content::kHelpAtlasConverter.version - 1));
    const auto refused = CurrentArt(kBasicControls);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().starts_with("basic-controls art: "));
    CHECK(refused.error().ends_with("; rerun VS.Extract images"));
  }
  SECTION("sources that were never converted") {
    REQUIRE(store.OpenSourcesOnly());
    const auto refused = CurrentArt(kBasicControls);
    REQUIRE_FALSE(refused);
    CHECK(refused.error() ==
          "basic-controls art: no conversion manifest is loaded; run "
          "VS.Extract");
  }
}

TEST_CASE("Every disc topic's help art equals its HF1 file",
          "[extract][help-art]") {
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
  const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);

  std::vector<std::uint32_t> without_art;
  for (std::uint32_t topic = 1; topic <= VS::Content::kHelpTopicCount;
       ++topic) {
    const std::string path = std::format("SMALL/HELP{:02}.HF1", topic);
    INFO(path);
    const auto* entry = store->Find(path);
    REQUIRE(entry != nullptr);
    const auto source = store->ReadAll(*entry);
    REQUIRE(source);
    const auto art = VS::Content::LoadHelpArt(*store, topic);
    INFO(ErrorOf(art));
    REQUIRE(art);
    CHECK(*art == Hf1Art(std::as_bytes(std::span(*source))));
    if (art->tiles.empty()) without_art.push_back(topic);
  }
  CHECK(without_art == std::vector<std::uint32_t>{5, 6, 9, 11});
}
