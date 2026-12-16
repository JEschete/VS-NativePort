#pragma once
// Hand-maintained (tools/port/owned.csv).
// The framework-owned MENUF.PRG results screen: the presentation record the
// game-clear, time-attack and cube-puzzle screens share, and the disc, heap,
// texture-page, native-image and countdown resources their loads hold while
// the screen is owned. A MENUF reload or teardown cleans the resources up
// before it destroys the screen.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Menu/Results/TimeAttackTerminal.hpp"
#include "Render/TimImage.hpp"

namespace VS::Content {
struct DiscFile;
struct DiscQueueSlot;
}  // namespace VS::Content

namespace VS::Menu::Results {
// One game-clear or time-attack texture load. The bound flags are the
// original's file-backed request and buffer slots, views of the owner.
struct ResultsLoadOwner {
  std::byte* buffer = nullptr;
  std::size_t bytes = 0;
  VS::Content::DiscQueueSlot* request = nullptr;
  std::uint64_t generation = 0;
  bool pages = false;
  bool request_bound = false;
  bool buffer_bound = false;
};

// The native images held while a cube-puzzle screen uploads them.
struct CubePuzzleAssetLoad {
  std::vector<VS::Content::NativeImage> images;
  bool started = false;
  bool ready = false;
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

// The steps every game-clear and time-attack texture load shares. A refused
// step is logged and keeps whatever it could not release for a later cleanup.
[[nodiscard]] bool ReserveOwnedPages(ResultsLoadOwner& owner,
                                     const TexturePageLoan& loan);
[[nodiscard]] bool RetireOwnedPages(ResultsLoadOwner& owner,
                                    const TexturePageLoan& loan);
// Allocates the file's buffer from the heap's high end and queues its read; a
// full queue completes the request refused instead of dropping it.
[[nodiscard]] bool BeginOwnedRead(ResultsLoadOwner& owner,
                                  const VS::Content::DiscFile& file);
// Whether the owner's read has loaded; a queue error is not a load.
[[nodiscard]] bool OwnedReadLoaded(const ResultsLoadOwner& owner);
// Releases the owner's request unless another owner has since reused it.
void ReleaseOwnedRequest(ResultsLoadOwner& owner);
// The owner's buffer, while the live heap still holds it.
[[nodiscard]] std::optional<std::span<std::byte>> OwnedLoadBuffer(
    const ResultsLoadOwner& owner);
// Cancels the buffer's pending writes, then frees it.
[[nodiscard]] bool FreeOwnedBuffer(ResultsLoadOwner& owner);
// Frees the buffer, releases the request and retires the page loan.
[[nodiscard]] bool CleanupOwnedLoad(ResultsLoadOwner& owner,
                                    const TexturePageLoan& loan);
// TIM `index` of the `count` the buffer holds at kGameClearTimStride.
[[nodiscard]] std::optional<std::span<std::byte>> OwnedTimBytes(
    const ResultsLoadOwner& owner, std::size_t index, std::size_t count);
// Parses one TIM into `parsed` and returns the areas its blocks cover.
[[nodiscard]] std::optional<ResultsTimBlocks> ParseOwnedTim(
    std::span<const std::byte> tim, std::optional<Render::TimImage>& parsed);
// Writes the area into the block's rectangle and uploads the block; a
// palette's first two entries are cleared before the upload.
[[nodiscard]] bool UploadOwnedTimBlock(std::span<std::byte> tim,
                                       const Render::TimBlock& block,
                                       const Render::ScreenRect& area,
                                       bool palette);

// Releases the game-clear and time-attack owners and stops the countdown
// controls; failure retains what could not be released for a retry. Cube
// puzzle image data is released with the screen resources.
[[nodiscard]] bool CleanupLiveResultsResources(ResultsLiveResources& resources);
}  // namespace VS::Menu::Results
