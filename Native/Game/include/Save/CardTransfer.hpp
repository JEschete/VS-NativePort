#pragma once

#include <array>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>

namespace VS::Game::Save {

struct FileInfo;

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
// Recheck the destination after slot selection. A declined overwrite cancels
// the transfer, and an empty destination never grants replacement consent.
[[nodiscard]] std::expected<bool, std::string> ConfirmCardDestination(
    CardTransfer& request, const std::function<bool(const std::string&)>& ask);
// Offline only: opens the selected catalogs for the duration of the copy.
[[nodiscard]] std::expected<void, std::string> TransferSave(
    const CardTransfer& request);

// Live picker: a revalidated native file, the current content store, and
// only empty destinations. Never installs an offline transfer store.
[[nodiscard]] std::expected<void, std::string> CopyCardFile(
    const std::filesystem::path& saves, FileInfo& selection, bool srm,
    int card_file);
}  // namespace VS::Game::Save
