#pragma once
// The MENUF.PRG results screens' DIS files (src/MENU/MENUF.PRG/3B8.c).
#include <cstddef>
#include <cstdint>
#include <utility>

#include "Content/DiscQueue.hpp"

namespace VS::Menu::Results {
// decomp: disFileIndices (src/MENU/MENUF.PRG/3B8.c:58; was _disFileIndices):
// the results screens' DIS image files.
enum class DisFile : std::uint8_t { kRank, kTime, kAttack, kIq, kEsc };

// One DIS file per DisFile, kRank through kEsc.
inline constexpr std::size_t kDisFileCount = 5;
static_assert(std::to_underlying(DisFile::kEsc) + 1 == kDisFileCount);

// decomp: _disFiles (_disFiles@src/MENU/MENUF.PRG/3B8.c): the disc location of
// each results screen's DIS file, indexed by DisFile.
extern const VS::Content::DiscFile kDisFiles[kDisFileCount];

[[nodiscard]] inline const VS::Content::DiscFile& DiscFileFor(
    DisFile file) noexcept {
  return kDisFiles[std::to_underlying(file)];
}
}  // namespace VS::Menu::Results
