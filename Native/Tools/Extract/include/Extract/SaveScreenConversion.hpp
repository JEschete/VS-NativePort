#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Extract/ConverterBatch.hpp"

// The save-screen converter (#62, ASSET_PIPELINE.md §5.1.1): MENU\SPMCIMG.BIN,
// MCDATA.BIN and MCMAN.BIN become the images and messages
// Content/SaveScreenAssets.hpp names, and an import provenance file keeps
// every source byte no output authors (MCDATA's reserved records, each MCMAN
// entry's bytes and padding, the location names). Each output is checked to
// rebuild its source bytes exactly; a source that does not is refused.
namespace VS::Extract {
inline constexpr std::string_view kLocationPalettesLabel{
    "Save location thumbnail palettes",
};
inline constexpr std::string_view kFileIconsLabel{
    "Memory card file icons and palettes",
};

struct SaveScreenImport {
  Content::ImageDocument image;      // image.ui.save-screen
  Content::ImageDocument palettes;   // image.ui.save-location-palettes
  Content::ImageDocument icons;      // image.ui.save-file-icons
  Content::JsonDocument strings;     // Shared text.save.screen.* contribution
  Content::JsonDocument provenance;  // text/save-screen.import.json
};

// The import of the three sources; refuses a size, index or message the
// outputs cannot rebuild exactly.
[[nodiscard]] std::expected<SaveScreenImport, std::string> DecodeSaveScreen(
    const SourceFile& image, const SourceFile& data, const SourceFile& text);

// MCDATA.BIN's bytes from the palette and icon images and the provenance's
// reserved bytes; MCMAN.BIN from the messages checked against provenance.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RebuildSaveScreenData(const SaveScreenImport& import);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RebuildSaveScreenText(const SaveScreenImport& import);

// Writes the outputs under `root` and records them in manifest.json. Outputs
// whose source is unchanged are kept as they are, with any authored edits;
// a changed source over authored files needs `force`.
[[nodiscard]] std::expected<void, std::string> ConvertSaveScreen(
    const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
