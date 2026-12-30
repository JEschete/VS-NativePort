#pragma once

#include <array>
#include <expected>
#include <filesystem>
#include <string>

namespace VS::Game::Save {

enum class TransferDirection { kImport, kExport };

// Both numbers are one-based, as displayed in the two load menus.
struct CardTransfer {
  TransferDirection direction;
  std::filesystem::path card;
  std::filesystem::path saves;
  std::filesystem::path data;
  int native_slot;
  int card_file;
  bool overwrite = false;
};

inline constexpr int kTransferSlots = 99;
inline constexpr int kTransferCardFiles = 5;
[[nodiscard]] std::expected<std::array<bool, kTransferCardFiles>, std::string>
CardSlots(const std::filesystem::path& card);
[[nodiscard]] std::expected<std::array<bool, kTransferSlots>, std::string>
NativeSlots(const std::filesystem::path& saves);
// Offline only: opens the selected catalogs for the duration of the copy.
[[nodiscard]] std::expected<void, std::string> TransferSave(
    const CardTransfer& request);
}  // namespace VS::Game::Save
