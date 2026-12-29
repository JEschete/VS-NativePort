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
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"

namespace VS::Menu::Results {
namespace {
// The original cleared the palette's first 32-bit word: two colours.
constexpr std::size_t kPaletteClearedColors = 2;
// The most images one load holds (RANK.DIS's three).
constexpr std::size_t kMostLoadImages = 3;
constexpr std::uint32_t kImageSide = 256;
constexpr std::uint32_t kDrawnRows = 255;
constexpr std::size_t kPaletteSize = 16;
constexpr std::size_t kRankColors = 128;

std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.results", "Results load refused: {} ({} refusals)",
                      reason, refusals);
  }
}

const VS::Content::NativeImage* OwnedImage(const ResultsLoadOwner& owner,
                                           std::size_t index) {
  if (index >= owner.images.size()) {
    Refuse("an image outside the loaded file");
    return nullptr;
  }
  return &owner.images[index];
}

std::size_t RowWords(const VS::Content::NativeImage& image) {
  return image.width / VS::Content::PixelsPerHalfword(image.depth);
}

std::size_t AreaWords(const Render::ScreenRect& area) {
  return area.width > 0 && area.height > 0
             ? static_cast<std::size_t>(area.width) *
                   static_cast<std::size_t>(area.height)
             : 0;
}

void Upload(const Render::ScreenRect& area,
            std::span<const std::uint16_t> words) {
  Render::UploadLiveImageRectangle(
      Render::PackScreenWord(area.x, area.y), words.data(),
      Render::PackScreenWord(area.width, area.height));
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

bool ReserveOwnedPages(ResultsLoadOwner& owner, const TexturePageLoan& loan) {
  if (owner.pages || !owner.images.empty() || owner.loading) {
    Refuse("new load before the previous owner was cleaned up");
    return false;
  }
  owner.pages = Render::ReserveLiveTexturePageRange(
                    loan.first_page, loan.page_count, loan.owner_tag) != 0;
  return owner.pages;
}

bool RetireOwnedPages(ResultsLoadOwner& owner, const TexturePageLoan& loan) {
  if (Render::RetireLiveTexturePageRange(loan.first_page, loan.page_count,
                                         loan.owner_tag) == 0) {
    Refuse("texture page retirement failed; retaining the outstanding loan");
    return false;
  }
  owner.pages = false;
  owner.art.sheets.clear();
  return true;
}

bool LoadOwnedImages(ResultsLoadOwner& owner,
                     std::span<const std::string_view> ids) {
  owner.images.clear();
  owner.art.sheets.clear();
  owner.loading = false;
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

std::optional<ResultsImageAreas> OwnedImageAreas(const ResultsLoadOwner& owner,
                                                 std::size_t index) {
  const VS::Content::NativeImage* const image = OwnedImage(owner, index);
  if (image == nullptr) return std::nullopt;
  ResultsImageAreas areas{
      .pixels =
          Render::ScreenRect{0, 0, static_cast<std::int16_t>(RowWords(*image)),
                             static_cast<std::int16_t>(image->height)},
      .palette = std::nullopt};
  if (VS::Content::IsIndexed(image->depth) && !image->palettes.empty()) {
    areas.palette = Render::ScreenRect{
        0, 0, static_cast<std::int16_t>(image->PaletteEntries()),
        static_cast<std::int16_t>(image->palettes.size())};
  }
  return areas;
}

bool UploadOwnedPixels(const ResultsLoadOwner& owner, std::size_t index,
                       const Render::ScreenRect& area) {
  const VS::Content::NativeImage* const image = OwnedImage(owner, index);
  if (image == nullptr) return false;
  if (area.width <= 0 || area.height <= 0 ||
      static_cast<std::size_t>(area.width) != RowWords(*image) ||
      static_cast<std::uint32_t>(area.height) > image->height) {
    Refuse("an image upload outside the image's rows");
    return false;
  }
  const std::vector<std::uint16_t> words = VS::Content::PackedWords(*image);
  if (words.size() < AreaWords(area)) {
    Refuse("an image upload past the image's pixels");
    return false;
  }
  Upload(area, std::span(words).first(AreaWords(area)));
  return true;
}

bool UploadOwnedPalette(ResultsLoadOwner& owner, std::size_t index,
                        const Render::ScreenRect& area) {
  if (index >= owner.images.size()) {
    Refuse("a palette outside the loaded file");
    return false;
  }
  VS::Content::NativeImage& image = owner.images[index];
  const std::vector<std::uint16_t> colors = VS::Content::PaletteWords(image);
  if (image.palettes.empty() ||
      image.palettes.front().size() < kPaletteClearedColors ||
      area.height <= 0 || AreaWords(area) < kPaletteClearedColors ||
      colors.size() < AreaWords(area)) {
    Refuse("a palette upload past the image's colours");
    return false;
  }
  std::fill_n(image.palettes.front().begin(), kPaletteClearedColors,
              std::uint16_t{0});
  if (auto bound = owner.art.Bind(owner.images, AreaWords(area)); !bound) {
    Refuse(bound.error());
    return false;
  }
  std::vector<std::uint16_t> cleared = VS::Content::PaletteWords(image);
  cleared.resize(AreaWords(area));
  Upload(area, cleared);
  return true;
}

std::optional<std::vector<std::uint16_t>> OwnedPaletteWords(
    const ResultsLoadOwner& owner, std::size_t index) {
  const VS::Content::NativeImage* const image = OwnedImage(owner, index);
  if (image == nullptr) return std::nullopt;
  return VS::Content::PaletteWords(*image);
}

bool ReleaseOwnedImages(ResultsLoadOwner& owner) {
  if (owner.images.empty() || owner.loading) {
    Refuse("a release without uploaded images");
    return false;
  }
  owner.images.clear();
  return true;
}

bool CleanupOwnedLoad(ResultsLoadOwner& owner, const TexturePageLoan& loan) {
  owner.images.clear();
  owner.art.sheets.clear();
  owner.loading = false;
  return !owner.pages || RetireOwnedPages(owner, loan);
}

bool CleanupLiveResultsResources(ResultsLiveResources& resources) {
  const bool game_clear = CleanupLiveGameClearOwnedState(resources);
  const bool time_attack = CleanupLiveTimeAttackOwnedState(resources);
  resources.iq = {};
  resources.esc = {};
  return game_clear && time_attack;
}
}  // namespace VS::Menu::Results
