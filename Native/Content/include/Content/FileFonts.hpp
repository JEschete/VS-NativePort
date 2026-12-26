#pragma once

#include <cstddef>

#include "Content/FontMetrics.hpp"
#include "Content/TitleImages.hpp"
#include "Content/VariableFont.hpp"

namespace VS::Content {
// Both file screens omit the alternate bank's first continuation frame.
inline constexpr auto kFileFontSlots = kVariableFontSlots - 1;
inline constexpr ConverterVersion kFileFontConverter{
    .name = "file-font-json",
    .version = 1,
};
inline constexpr FontMetricsSpec kTitleFileFont{
    "font.ui.title-files",
    "text/fonts/title-files.font.json",
    "image.title.save-menu-font-0",
    kFileFontConverter,
    "file-fonts",
    kTitleImageSource,
};
inline constexpr FontMetricsSpec kDataFileFont{
    "font.ui.data-files", "text/fonts/data-files.font.json",
    kPrimaryFontImage,    kFileFontConverter,
    "file-fonts",         "MENU/MENU7.PRG",
};
}  // namespace VS::Content
