#pragma once
// Hand-maintained (tools/port/owned.csv).
// The framework-owned MENUF.PRG results screen: the presentation record the
// game-clear, time-attack and cube-puzzle screens share, and the texture-page,
// native-image and countdown resources their loads hold while the screen is
// owned. A MENUF reload or teardown cleans the resources up before it destroys
// the screen.

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Menu/Results/TimeAttackTerminal.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/TextureRegionDrawLive.hpp"

namespace VS::Menu::Results {
// All sheets of a single presentation use the labels image's palettes.
struct ResultsArtwork final : Render::RegionImageSource {
  std::vector<std::shared_ptr<Render::TextureInstance>> sheets;
  [[nodiscard]] std::expected<void, std::string> Bind(
      std::span<const Content::NativeImage> images, std::size_t color_count);
  [[nodiscard]] std::expected<void, std::string> SetColors(
      std::span<const std::uint16_t> colors);
  [[nodiscard]] std::optional<Render::NativeTextureMaterial> Material(
      const Render::TextureRegion& region) const override;
};

// One game-clear or time-attack image load: the converted images (dis-png)
// in the original file's TIM order, held from the load until the screen's
// initializer releases them, and the texture pages the screen borrows.
struct ResultsLoadOwner {
  std::vector<VS::Content::NativeImage> images;
  bool pages = false;
  // Between BeginImageLoad and EndImageLoad, where the original held its
  // disc request.
  bool loading = false;
  ResultsArtwork art;
};

// The native images held while a cube-puzzle screen uploads them.
struct CubePuzzleAssetLoad {
  std::vector<VS::Content::NativeImage> images;
  bool started = false;
  bool ready = false;
  ResultsArtwork art;
};

struct ResultsLiveResources {
  ResultsLoadOwner game_clear{};
  // Indexed by TimeAttackAsset.
  std::array<ResultsLoadOwner, 2> time_attack{};
  // The countdown's tick speed and framebuffer effect, which cleanup stops.
  bool countdown_controls = false;
  CubePuzzleAssetLoad iq{};
  CubePuzzleAssetLoad esc{};
};

struct ResultsScreen {
  ResultsScreenState record{};
  ResultsLiveResources resources{};
};

// The steps every game-clear and time-attack image load shares. A refused
// step is logged and keeps whatever it could not release for a later cleanup.
[[nodiscard]] bool ReserveOwnedPages(ResultsLoadOwner& owner,
                                     const TexturePageLoan& loan);
[[nodiscard]] bool RetireOwnedPages(ResultsLoadOwner& owner,
                                    const TexturePageLoan& loan);
// Loads the converted images `ids` names from the open data store, in order,
// after verifying their dis-png outputs. A missing store, conversion or image
// refuses the load and holds nothing. Loads complete in the call, so the
// original's CD read time is not emulated.
[[nodiscard]] bool LoadOwnedImages(ResultsLoadOwner& owner,
                                   std::span<const std::string_view> ids);
// Whether the owner's images are loaded and not yet uploaded.
[[nodiscard]] bool OwnedImagesLoaded(const ResultsLoadOwner& owner);
void EndOwnedLoad(ResultsLoadOwner& owner);
// The halfword areas image `index` covers: its pixels and, when it is
// indexed, its palette rows.
[[nodiscard]] std::optional<ResultsImageAreas> OwnedImageAreas(
    const ResultsLoadOwner& owner, std::size_t index);
// Uploads the first `area.height` rows of image `index`; `area.width` must be
// the image's row in halfwords.
[[nodiscard]] bool UploadOwnedPixels(const ResultsLoadOwner& owner,
                                     std::size_t index,
                                     const Render::ScreenRect& area);
// Clears the image's first two colours in place, as the original cleared its
// buffer, then uploads the area's first colours.
[[nodiscard]] bool UploadOwnedPalette(ResultsLoadOwner& owner,
                                      std::size_t index,
                                      const Render::ScreenRect& area);
// The image's colours, every palette row in order.
[[nodiscard]] std::optional<std::vector<std::uint16_t>> OwnedPaletteWords(
    const ResultsLoadOwner& owner, std::size_t index);
[[nodiscard]] bool ReleaseOwnedImages(ResultsLoadOwner& owner);
// Releases the images and retires the page loan.
[[nodiscard]] bool CleanupOwnedLoad(ResultsLoadOwner& owner,
                                    const TexturePageLoan& loan);

// Releases the game-clear and time-attack owners and stops the countdown
// controls; failure retains what could not be released for a retry. Cube
// puzzle image data is released with the screen resources.
[[nodiscard]] bool CleanupLiveResultsResources(ResultsLiveResources& resources);
}  // namespace VS::Menu::Results
