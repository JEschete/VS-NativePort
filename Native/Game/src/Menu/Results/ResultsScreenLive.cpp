#include "Menu/Results/ResultsScreenLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

#include "Content/CdDriveLive.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/TimImage.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"

namespace VS::Menu::Results {
namespace {
constexpr std::size_t kHalfwordBytes = 2;
constexpr std::size_t kPaletteClearBytes = 4;

std::uint64_t refusals = 0;

void Refuse(const char* reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::Warnf("menu.results", "Results load refused: %s", reason);
  }
}

bool RequestMatches(const ResultsLoadOwner& owner) {
  return owner.request != nullptr && owner.generation != 0 &&
         Content::LiveDiscRequestGeneration(owner.request) == owner.generation;
}
}  // namespace

bool ReserveOwnedPages(ResultsLoadOwner& owner, const TexturePageLoan& loan) {
  if (owner.pages || owner.buffer != nullptr || owner.request != nullptr) {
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
  return true;
}

bool BeginOwnedRead(ResultsLoadOwner& owner,
                    const VS::Content::DiscFile& file) {
  if (file.size <= 0) {
    Refuse("invalid texture file size");
    return false;
  }
  owner.bytes = static_cast<std::size_t>(file.size);
  owner.buffer = static_cast<std::byte*>(
      Core::Memory::AllocateLiveFromHighEnd(owner.bytes));
  owner.buffer_bound = owner.buffer != nullptr;
  if (!owner.buffer_bound) {
    owner.bytes = 0;
    Refuse("texture allocation refused");
    return false;
  }
  owner.request = Content::AllocateLiveDiscRequest(&file);
  if (owner.request != nullptr) {
    Content::EnqueueLiveDiscRequest(owner.request, owner.buffer);
  } else {
    owner.request =
        Content::CompleteLiveRefusedDiscRequest(&file, owner.buffer);
  }
  owner.generation = Content::LiveDiscRequestGeneration(owner.request);
  owner.request_bound = RequestMatches(owner);
  if (!owner.request_bound) {
    Refuse("texture request allocation refused");
    return false;
  }
  return true;
}

bool OwnedReadLoaded(const ResultsLoadOwner& owner) {
  if (!owner.request_bound || !owner.buffer_bound || !RequestMatches(owner)) {
    Refuse("missing or reused controller request");
    return false;
  }
  if (owner.request->state == VS::Content::DiscRequestState::kError) {
    Refuse("queue error is not Loaded");
  }
  return owner.request->state == VS::Content::DiscRequestState::kLoaded;
}

void ReleaseOwnedRequest(ResultsLoadOwner& owner) {
  if (owner.request != nullptr) {
    if (RequestMatches(owner)) {
      Content::ReleaseLiveDiscRequest(owner.request);
    } else {
      Refuse("request identity changed; not releasing another owner");
    }
  }
  owner.request = nullptr;
  owner.generation = 0;
  owner.request_bound = false;
}

std::optional<std::span<std::byte>> OwnedLoadBuffer(
    const ResultsLoadOwner& owner) {
  if (owner.buffer == nullptr || owner.bytes == 0) {
    Refuse("missing texture storage");
    return std::nullopt;
  }
  const auto capacity = Core::Memory::LivePayloadCapacity(owner.buffer);
  if (!capacity.has_value() || *capacity < owner.bytes) {
    Refuse("texture storage no longer belongs to the live heap");
    return std::nullopt;
  }
  return std::span(owner.buffer, owner.bytes);
}

bool FreeOwnedBuffer(ResultsLoadOwner& owner) {
  const auto bytes = OwnedLoadBuffer(owner);
  if (!bytes.has_value()) return false;
  if (!Content::CancelLiveDiscWrites(*bytes)) {
    Refuse("texture writes could not be cancelled; retaining storage");
    return false;
  }
  Core::Memory::FreeLiveFromHighEnd(owner.buffer);
  owner.buffer = nullptr;
  owner.bytes = 0;
  owner.buffer_bound = false;
  return true;
}

bool CleanupOwnedLoad(ResultsLoadOwner& owner, const TexturePageLoan& loan) {
  if (owner.buffer != nullptr && !FreeOwnedBuffer(owner)) return false;
  ReleaseOwnedRequest(owner);
  return !owner.pages || RetireOwnedPages(owner, loan);
}

std::optional<std::span<std::byte>> OwnedTimBytes(const ResultsLoadOwner& owner,
                                                  std::size_t index,
                                                  std::size_t count) {
  const auto bytes = OwnedLoadBuffer(owner);
  if (!owner.buffer_bound || !bytes.has_value() || index >= count ||
      index * kGameClearTimStride >= bytes->size()) {
    Refuse("TIM offset outside its active texture buffer");
    return std::nullopt;
  }
  const auto tail = bytes->subspan(index * kGameClearTimStride);
  return tail.first(std::min(tail.size(), kGameClearTimStride));
}

std::optional<ResultsTimBlocks> ParseOwnedTim(
    std::span<const std::byte> tim, std::optional<Render::TimImage>& parsed) {
  parsed = Render::ParseTim(tim);
  if (!parsed.has_value()) {
    Refuse("malformed TIM");
    return std::nullopt;
  }
  ResultsTimBlocks blocks{.pixels = parsed->image.area,
                          .palette = std::nullopt};
  if (parsed->clut.has_value()) blocks.palette = parsed->clut->area;
  return blocks;
}

bool UploadOwnedTimBlock(std::span<std::byte> tim,
                         const Render::TimBlock& block,
                         const Render::ScreenRect& area, bool palette) {
  const std::array<std::int16_t, 4> rect{area.x, area.y, area.width,
                                         area.height};
  const auto count = static_cast<std::size_t>(
      std::max(0, static_cast<int>(area.width) * area.height));
  const auto size = count * kHalfwordBytes;
  if (area.width <= 0 || area.height <= 0 || block.rect_offset > tim.size() ||
      sizeof(rect) > tim.size() - block.rect_offset ||
      block.pixel_offset > tim.size() ||
      size > tim.size() - block.pixel_offset || size > block.pixel_bytes ||
      (palette && size < kPaletteClearBytes)) {
    Refuse("TIM upload exceeds parsed rectangle or pixel storage");
    return false;
  }
  std::memcpy(tim.data() + block.rect_offset, rect.data(), sizeof(rect));
  const auto pixels = tim.subspan(block.pixel_offset, size);
  if (palette) {
    std::ranges::fill(pixels.first(kPaletteClearBytes), std::byte{0});
  }
  Render::UploadLiveImageRectangle(
      Render::PackScreenWord(area.x, area.y), pixels.data(),
      Render::PackScreenWord(area.width, area.height));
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
