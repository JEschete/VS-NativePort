#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

#include "Save/MemoryCard/GameFiles.hpp"

namespace VS::Save::MemoryCard {

inline constexpr std::size_t kFileIdentityWords = 3;

// A raw 128 KiB card. File numbers are 1..5; their contents are opaque.
class CardImage {
 public:
  static std::expected<CardImage, std::string> Open(
      const std::filesystem::path& path);
  static CardImage Blank();

  [[nodiscard]] bool HasFile(int number) const;
  [[nodiscard]] std::expected<std::vector<std::byte>, std::string> Read(
      int number) const;
  [[nodiscard]] std::expected<void, std::string> Put(int number,
                                                     ConstSaveImage image,
                                                     bool overwrite);

  // Blank creates only. Open replaces only its unchanged source, retaining
  // the preimage in a new <card>.<unique id>.bak sibling. Reopen to edit again.
  [[nodiscard]] std::expected<void, std::string> Commit(
      const std::filesystem::path& path) const;

 private:
  CardImage() = default;

  std::vector<std::byte> bytes_;
  std::array<std::vector<std::size_t>, kSlotCount> chains_;
  std::filesystem::path source_;
  std::array<std::uint32_t, kFileIdentityWords> identity_{};
  std::vector<std::byte> original_;
};

}  // namespace VS::Save::MemoryCard
