// Hand-maintained (tools/port/owned.csv).
#include "Render/TexturePages.hpp"

#include <algorithm>
#include <span>

namespace VS::Render {
namespace {
bool InLendableRange(TexturePageRange range) noexcept {
  return range.first >= kResidentTexturePageCount &&
         range.first <= kTexturePageCount &&
         range.count <= kTexturePageCount - range.first;
}

bool IsValidOwner(int owner) noexcept {
  return owner >= kMinTexturePageOwner && owner <= kMaxTexturePageOwner;
}

std::span<TexturePage> PagesOf(TexturePageTable& pages,
                               TexturePageRange range) noexcept {
  return std::span<TexturePage>(pages).subspan(range.first, range.count);
}
}  // namespace

void InitializeTexturePages(TexturePageTable& pages) noexcept {
  pages.fill({});
  std::fill_n(pages.begin(), kResidentTexturePageCount,
              TexturePage{.state = TexturePageState::kResident});
}

void AdvanceTexturePageRetirements(TexturePageTable& pages) noexcept {
  for (TexturePage& page : pages) {
    if (page.state == TexturePageState::kRetired) {
      page = {};
    } else if (page.state == TexturePageState::kRetiring) {
      page = {.state = TexturePageState::kRetired};
    }
  }
}

TexturePageResult ReserveTexturePages(TexturePageTable& pages,
                                      TexturePageRange range, int owner) {
  if (!InLendableRange(range)) {
    return TexturePageResult::kOutOfRange;
  }
  if (!IsValidOwner(owner)) {
    return TexturePageResult::kInvalidOwner;
  }
  const std::span<TexturePage> lent = PagesOf(pages, range);
  if (!std::ranges::all_of(lent, [](const TexturePage& page) {
        return page.state == TexturePageState::kFree;
      })) {
    return TexturePageResult::kOccupied;
  }
  std::ranges::fill(lent,
                    TexturePage{.state = TexturePageState::kOwned,
                                .owner = static_cast<std::uint8_t>(owner)});
  return TexturePageResult::kDone;
}

std::expected<TexturePageRange, TexturePageResult> ReserveImageTexturePages(
    TexturePageTable& pages, TexturePageRange preferred, int owner) {
  if (!IsValidOwner(owner)) {
    return std::unexpected(TexturePageResult::kInvalidOwner);
  }
  if (preferred.count == 0 ||
      preferred.count > kTexturePageCount - kResidentTexturePageCount) {
    return std::unexpected(TexturePageResult::kOutOfRange);
  }
  if (ReserveTexturePages(pages, preferred, owner) ==
      TexturePageResult::kDone) {
    return preferred;
  }
  for (std::uint32_t first = kResidentTexturePageCount;
       first <= kTexturePageCount - preferred.count; ++first) {
    const TexturePageRange candidate{.first = first, .count = preferred.count};
    if (ReserveTexturePages(pages, candidate, owner) ==
        TexturePageResult::kDone) {
      return candidate;
    }
  }
  return std::unexpected(TexturePageResult::kOccupied);
}

TexturePageResult CheckTexturePageRetirement(const TexturePageTable& pages,
                                             TexturePageRange range,
                                             int owner) {
  if (!InLendableRange(range)) {
    return TexturePageResult::kOutOfRange;
  }
  if (!IsValidOwner(owner)) {
    return TexturePageResult::kInvalidOwner;
  }
  const auto lent =
      std::span<const TexturePage>(pages).subspan(range.first, range.count);
  const TexturePage held{.state = TexturePageState::kOwned,
                         .owner = static_cast<std::uint8_t>(owner)};
  if (!std::ranges::all_of(
          lent, [&held](const TexturePage& page) { return page == held; })) {
    return TexturePageResult::kOwnerMismatch;
  }
  return TexturePageResult::kDone;
}

TexturePageResult RetireTexturePages(TexturePageTable& pages,
                                     TexturePageRange range, int owner) {
  const auto result = CheckTexturePageRetirement(pages, range, owner);
  if (result != TexturePageResult::kDone) return result;
  std::ranges::fill(PagesOf(pages, range),
                    TexturePage{.state = TexturePageState::kRetiring});
  return TexturePageResult::kDone;
}
}  // namespace VS::Render
