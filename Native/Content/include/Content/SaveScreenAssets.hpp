#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CardText.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"

// The save screens' assets (#62, ASSET_PIPELINE.md §5.1.1): the title
// Continue screen and the in-game Data menu load them by id from the open
// data store instead of reading MENU\SPMCIMG.BIN, MCDATA.BIN and MCMAN.BIN
// into a memory-card resource block. The save-screen converter writes:
//   image.ui.save-screen             SPMCIMG.BIN, 448x256 indexed 8-bit
//                                    thumbnails and slot placeholders
//   image.ui.save-location-palettes  MCDATA.BIN's two 256-colour palettes of
//                                    the location artwork, one row each
//   image.ui.save-file-icons         MCDATA.BIN's seven 16x16 4-bit card file
//                                    icons, stacked, icon i with palette i
//   text/strings.en.json             MCMAN messages and location labels.
namespace VS::Content {

inline constexpr ConverterVersion kSaveScreenConverter =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant alias.
    kSaveScreenConverters[0];
inline constexpr std::string_view kSaveScreenImageSource = "MENU/SPMCIMG.BIN";
inline constexpr std::string_view kSaveScreenDataSource = "MENU/MCDATA.BIN";
inline constexpr std::string_view kSaveScreenTextSource = "MENU/MCMAN.BIN";

inline constexpr std::string_view kSaveScreenImageId = "image.ui.save-screen";
inline constexpr std::string_view kSaveLocationPalettesId{
    "image.ui.save-location-palettes",
};
inline constexpr std::string_view kSaveFileIconsId = "image.ui.save-file-icons";
inline constexpr std::string_view kSaveScreenTextId = "text.ui.save-screen";
inline constexpr std::string_view kSaveScreenImageDirectory = "textures/ui";
inline constexpr std::string_view kLegacySaveScreenTextPath{
    "text/save-screen.en.json",
};
inline constexpr std::string_view kSaveScreenImportPath{
    "text/save-screen.import.json",
};
inline constexpr std::string_view kSaveScreenStringsSchema = "vs.game-strings";

inline constexpr std::uint32_t kSaveScreenImageWidth = 448;
inline constexpr std::uint32_t kSaveScreenImageHeight = 256;
inline constexpr std::size_t kSaveLocationPaletteCount = 2;
inline constexpr std::size_t kSaveLocationPaletteColors = 256;
inline constexpr std::size_t kSaveFileIconCount = 7;
inline constexpr std::uint32_t kSaveFileIconSize = 16;
inline constexpr std::size_t kSaveFileIconColors = 16;
inline constexpr std::size_t kSaveFileIconBitmapBytes{
    kSaveFileIconSize * kSaveFileIconSize / 2,
};

// MCMAN.BIN's index: 137 entries, of which the first 41 are messages.
inline constexpr std::size_t kSaveScreenTableEntries = 137;
inline constexpr std::size_t kSaveScreenMessageCount = 41;
static_assert(kSaveScreenTableEntries == kCardTextIds.size());

// Previous standalone document, read only when migrating existing edits.
inline constexpr auto kSaveScreenMessages = std::to_array<std::string_view>({
    "save",
    "save-description",
    "load",
    "load-description",
    "slot-1",
    "slot-2",
    "select-slot",
    "checking",
    "insert-error",
    "empty-card",
    "save-failed",
    "load-failed",
    "select-file",
    "file-corrupt-description",
    "saving",
    "loading",
    "saved",
    "loaded",
    "in-use",
    "empty",
    "new",
    "removed",
    "accessing-0",
    "accessing-1",
    "container-warn",
    "format-prompt",
    "yes-option",
    "no-option",
    "formatting",
    "formatted",
    "format-failed",
    "format-cancelled",
    "old-data",
    "overwrite-prompt",
    "no-data",
    "card-full",
    "yes-indent",
    "no-indent",
    "container-warn-data-loss",
    "save-prompt",
    "save-disabled",
});
static_assert(kSaveScreenMessages.size() == kSaveScreenMessageCount);
inline constexpr std::string_view kSaveScreenMessagePrefix{
    "text.save.screen.",
};

[[nodiscard]] std::string SaveScreenMessageId(std::size_t entry);

struct SaveScreenAssets {
  NativeImage image;  // Eight-bit indices; location_palettes owns live colors.
  std::array<std::array<std::uint16_t, kSaveLocationPaletteColors>,
             kSaveLocationPaletteCount>
      location_palettes{};
  std::array<std::array<std::uint16_t, kSaveFileIconColors>, kSaveFileIconCount>
      icon_palettes{};
  std::array<std::array<std::byte, kSaveFileIconBitmapBytes>,
             kSaveFileIconCount>
      icon_bitmaps{};
  CardMessages messages;
};

// The 41 messages' markup, in entry order, from a strings document; refuses
// another schema, a missing or unknown id and a non-string value.
[[nodiscard]] std::expected<std::vector<std::string>, std::string>
ParseSaveScreenStrings(std::span<const std::byte> json);

// The location palettes and icons from their images; refuses other shapes.
[[nodiscard]] std::expected<void, std::string> ReadSaveScreenPalettes(
    const NativeImage& palettes, SaveScreenAssets& assets);
[[nodiscard]] std::expected<void, std::string> ReadSaveScreenIcons(
    const NativeImage& icons, SaveScreenAssets& assets);

// The palettes and icons are shared by both atlas versions.
[[nodiscard]] std::expected<void, std::string> LoadSaveScreenCompanions(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    SaveScreenAssets& assets);

// Check the retained artwork independently while migrating standalone text.
[[nodiscard]] std::expected<SaveScreenAssets, std::string> LoadSaveScreenImages(
    const std::filesystem::path& root, const ConversionManifest& manifest);

// The live owner supplies the layered catalog. Offline checks can open the
// registered base catalog without a running session.
[[nodiscard]] std::expected<SaveScreenAssets, std::string> LoadSaveScreenAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const NativeTextCatalog* catalog = nullptr);

}  // namespace VS::Content
