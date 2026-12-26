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
//   text/save-screen.en.json         MCMAN.BIN's 41 screen messages as game
//                                    text markup (GameTextCodec)
// The runtime encodes the messages into an indexed table: entry i's halfword
// offset at halfword i, then the strings, so code addresses a message by its
// entry (StringTables.hpp mcman_bin::index) and an authored message of any
// length needs no code change. The save and container location names
// (entries 41-136) are card-summary data the native screens do not show;
// their bytes stay in the import provenance and their entries read empty.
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
inline constexpr std::string_view kSaveScreenTextPath{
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
// The encoded table's capacity in halfwords; a longer authored text is
// refused with its size.
inline constexpr std::size_t kSaveScreenTextHalfwords = 0x800;

// The message of MCMAN.BIN entry i is
// text.save.screen.<kSaveScreenMessages[i]>.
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

using SaveScreenTextTable = std::array<std::uint16_t, kSaveScreenTextHalfwords>;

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
  SaveScreenTextTable text{};
  std::size_t text_halfwords = 0;  // the encoded table's used length
};

// The 41 messages' markup, in entry order, from a strings document; refuses
// another schema, a missing or unknown id and a non-string value.
[[nodiscard]] std::expected<std::vector<std::string>, std::string>
ParseSaveScreenStrings(std::span<const std::byte> json);
// The encoded table of `messages` (entry order); entries past them read the
// empty string. Refuses markup GameTextCodec cannot encode and a table past
// kSaveScreenTextHalfwords.
[[nodiscard]] std::expected<SaveScreenTextTable, std::string>
BuildSaveScreenTextTable(std::span<const std::string> messages,
                         std::size_t* used_halfwords = nullptr);

// The location palettes and icons from their images; refuses other shapes.
[[nodiscard]] std::expected<void, std::string> ReadSaveScreenPalettes(
    const NativeImage& palettes, SaveScreenAssets& assets);
[[nodiscard]] std::expected<void, std::string> ReadSaveScreenIcons(
    const NativeImage& icons, SaveScreenAssets& assets);

// The palettes, icons and messages are shared by both atlas versions.
[[nodiscard]] std::expected<void, std::string> LoadSaveScreenCompanions(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    SaveScreenAssets& assets);

// Every save-screen asset the manifest registers under `root`, checked
// against the save-screen converter's outputs.
[[nodiscard]] std::expected<SaveScreenAssets, std::string> LoadSaveScreenAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest);

}  // namespace VS::Content
