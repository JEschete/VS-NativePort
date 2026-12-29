#pragma once
// Hand-maintained (tools/port/owned.csv).
// The framework-owned MENUF.PRG results screen: the presentation record the
// game-clear, time-attack and cube-puzzle screens share, and the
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

inline constexpr std::size_t kRankColors = 128;

// The staging copy is released after initialization. Draws retain their own
// texture references when the presentation releases its artwork.
struct ResultsLoadOwner {
  std::vector<VS::Content::NativeImage> images;
  // Between BeginImageLoad and EndImageLoad, where the original held its
  // disc request.
  bool loading = false;
  ResultsArtwork art;
};

// The native images held until a cube-puzzle screen binds them.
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

// Loads the converted images `ids` names from the open data store, in order,
// after verifying their dis-png outputs. A missing store, conversion or image
// refuses the load and holds nothing. Loads complete in the call, so the
// original's CD read time is not emulated.
[[nodiscard]] bool LoadOwnedImages(ResultsLoadOwner& owner,
                                   std::span<const std::string_view> ids);
// Whether the owner's images are loaded and not yet bound.
[[nodiscard]] bool OwnedImagesLoaded(const ResultsLoadOwner& owner);
void EndOwnedLoad(ResultsLoadOwner& owner);
[[nodiscard]] bool BindOwnedArtwork(ResultsLoadOwner& owner, std::size_t count,
                                    std::size_t colors);
[[nodiscard]] bool ReleaseOwnedImages(ResultsLoadOwner& owner);
// Releases all results artwork and stops any owned countdown effect.
[[nodiscard]] bool CleanupLiveResultsResources(ResultsLiveResources& resources);
}  // namespace VS::Menu::Results
