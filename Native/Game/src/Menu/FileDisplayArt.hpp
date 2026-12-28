#pragma once

#include <array>

#include "Render/DisplayControl.hpp"
#include "Title/TitleArt.hpp"

namespace VS::Menu::Files {
// The shared file renderer owns its atlas layout, including the margins
// around the 192-pixel background. The title scene has already been released.
struct FileDisplayArt {
  Title::Image image;
  Render::ScreenRect area;
};
inline constexpr std::array<FileDisplayArt, 7> kFileDisplayArt{{
    {Title::Image::kSaveUiPageZero, {768, 0, 64, 224}},
    {Title::Image::kSaveUiPageOne, {448, 256, 64, 256}},
    {Title::Image::kSaveFontPageZero, {832, 0, 64, 224}},
    {Title::Image::kSaveFontPageOne, {896, 0, 64, 224}},
    {Title::Image::kDebugFont, {960, 66, 64, 158}},
    {Title::Image::kSaveBackgroundPalette, {768, 227, 256, 1}},
    {Title::Image::kSaveBackgroundPixels, {672, 256, 96, 240}},
}};
inline constexpr std::array<Render::ScreenRect, 2> kFileMargins{{
    {640, 256, 32, 240},
    {768, 256, 32, 240},
}};
}  // namespace VS::Menu::Files
