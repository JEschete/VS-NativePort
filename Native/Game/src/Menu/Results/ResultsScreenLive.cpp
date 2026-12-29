#include "Menu/Results/ResultsScreenLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ResultImages.hpp"
#include "Core/Log.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/ResultsPalette.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"

namespace VS::Menu::Results {
namespace {
// The original cleared the palette's first 32-bit word: two colours.
constexpr std::size_t kPaletteClearedColors = 2;
// The most images one load holds (RANK.DIS's three).
constexpr std::size_t kMostLoadImages = 3;
constexpr std::uint32_t kImageSide = 256;
constexpr std::uint32_t kDrawnRows = 255;
constexpr std::size_t kPaletteSize = 16;

std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.results", "Results load refused: {} ({} refusals)",
                      reason, refusals);
  }
}

}  // namespace

std::optional<Render::NativeTextureMaterial> ResultsArtwork::Material(
    const Render::TextureRegion& region) const {
  // Decode the static atlas metadata, never a current hardware page.
  constexpr unsigned kFirstSheet = 0x1D;
  constexpr unsigned kFirstRow = 0x7FF0;
  constexpr unsigned kBlendShift = 5;
  constexpr unsigned kBlendMask = 3;
  constexpr unsigned kSelectionBits = kBlendMask << kBlendShift;
  const auto index = (region.texture_page & ~kSelectionBits) - kFirstSheet;
  const auto row = region.clut - kFirstRow;
  if (index >= sheets.size() || !sheets.at(index) ||
      row >= sheets.at(index)->Image().palettes.size()) {
    return std::nullopt;
  }
  return Render::NativeTextureMaterial{
      sheets.at(index), row,
      static_cast<Render::BlendMode>((region.texture_page >> kBlendShift) &
                                     kBlendMask)};
}

std::expected<void, std::string> ResultsArtwork::Bind(
    std::span<const Content::NativeImage> images, std::size_t color_count) {
  if (images.empty() || images.size() > kMostLoadImages ||
      (color_count != kRankColors && color_count != kResultsClutWords)) {
    return std::unexpected("invalid result sheet count or palette extent");
  }
  const auto& labels = images.front();
  const auto rows = color_count / kPaletteSize;
  if (labels.palettes.size() < rows ||
      labels.PaletteEntries() != kPaletteSize) {
    return std::unexpected("results labels have an incomplete palette");
  }
  auto palettes = labels.palettes;
  palettes.resize(rows);
  if (palettes.front().size() != kPaletteSize) {
    return std::unexpected("invalid result palette row");
  }
  std::fill_n(palettes.front().begin(), kPaletteClearedColors,
              std::uint16_t{0});
  ResultsArtwork next;
  next.sheets.reserve(images.size());
  for (const auto& image : images) {
    if (image.depth != Content::ImageDepth::kIndexed4 ||
        image.width != kImageSide || image.height != kImageSide) {
      return std::unexpected("results need 256-square four-bit sheets");
    }
    if (auto valid = Content::ValidateImage(image); !valid) {
      return std::unexpected(valid.error());
    }
    auto source = std::make_shared<Content::NativeImage>(image);
    source->height = kDrawnRows;
    source->indices.resize(std::size_t{kDrawnRows} * kImageSide);
    source->palettes = palettes;
    auto texture = Render::TextureInstance::Create(std::move(source));
    if (!texture) return std::unexpected(texture.error());
    next.sheets.push_back(
        std::make_shared<Render::TextureInstance>(*std::move(texture)));
  }
  sheets = std::move(next.sheets);
  return {};
}

std::expected<void, std::string> ResultsArtwork::SetColors(
    std::span<const std::uint16_t> colors) {
  if (sheets.empty() || colors.size() != kResultsClutWords) {
    return std::unexpected("results pulse has no complete image set");
  }
  const auto rows = colors.size() / kPaletteSize;
  for (const auto& sheet : sheets) {
    if (!sheet || sheet->Image().palettes.size() != rows ||
        sheet->Image().PaletteEntries() != kPaletteSize) {
      return std::unexpected("results pulse has no matching palette rows");
    }
  }
  for (const auto& sheet : sheets) {
    for (std::size_t row = 0; row < rows; ++row) {
      const auto entries = colors.subspan(row * kPaletteSize, kPaletteSize);
      if (auto updated = sheet->UpdatePalette(row, 0, entries); !updated) {
        return updated;
      }
    }
  }
  return {};
}

bool LoadOwnedImages(ResultsLoadOwner& owner,
                     std::span<const std::string_view> ids) {
  if (owner.loading || !owner.images.empty() || !owner.art.sheets.empty()) {
    Refuse("new load before the previous owner was cleaned up");
    return false;
  }
  if (ids.empty() || ids.size() > kMostLoadImages) {
    Refuse("an image list outside the results files");
    return false;
  }
  const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
  const VS::Content::ConversionManifest* const manifest =
      store == nullptr ? nullptr : store->Conversions();
  if (manifest == nullptr) {
    Refuse("no extracted-data store with converted images is open");
    return false;
  }
  std::array<VS::Content::ConversionRequirement, kMostLoadImages>
      requirements{};
  for (std::size_t index = 0; index < ids.size(); ++index) {
    requirements.at(index) = {
        .id = ids[index],
        .converter = {VS::Content::kDisImageConverterName,
                      VS::Content::kDisImageConverterVersion}};
  }
  if (auto valid = store->RequireConversionOutputs(
          std::span(requirements).first(ids.size()));
      !valid) {
    Refuse(std::format("native image load failed: {}", valid.error()));
    return false;
  }
  std::vector<VS::Content::NativeImage> images;
  images.reserve(ids.size());
  for (const std::string_view id : ids) {
    auto document =
        VS::Content::LoadConvertedImageById(store->Root(), *manifest, id);
    if (!document) {
      Refuse(std::format("native image load failed: {}", document.error()));
      return false;
    }
    images.push_back(std::move(document->image));
  }
  owner.images = std::move(images);
  owner.loading = true;
  return true;
}

bool OwnedImagesLoaded(const ResultsLoadOwner& owner) {
  if (!owner.loading || owner.images.empty()) {
    Refuse("a load poll without loaded images");
    return false;
  }
  return true;
}

void EndOwnedLoad(ResultsLoadOwner& owner) { owner.loading = false; }

bool BindOwnedArtwork(ResultsLoadOwner& owner, std::size_t count,
                      std::size_t colors) {
  if (!owner.loading || owner.images.size() != count) {
    Refuse("incomplete results image set");
    return false;
  }
  if (const auto result = owner.art.Bind(owner.images, colors); !result) {
    Refuse(result.error());
    return false;
  }
  return true;
}

bool ReleaseOwnedImages(ResultsLoadOwner& owner) {
  if (owner.images.empty() || owner.loading || owner.art.sheets.empty()) {
    Refuse("a release without bound images");
    return false;
  }
  owner.images.clear();
  return true;
}

bool CleanupLiveResultsResources(ResultsLiveResources& resources) {
  const bool game_clear = CleanupLiveGameClearOwnedState(resources);
  const bool time_attack = CleanupLiveTimeAttackOwnedState(resources);
  resources.iq = {};
  resources.esc = {};
  return game_clear && time_attack;
}
}  // namespace VS::Menu::Results
