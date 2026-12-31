#pragma once

#include <Windows.h>

#include <filesystem>
#include <optional>

#include "Save/CardTransfer.hpp"

namespace VS::Launcher {

enum class Picker { kFile, kFolder, kExportCard };
std::filesystem::path PickPath(HWND owner, Picker mode,
                               const wchar_t* pattern = nullptr,
                               const wchar_t* title = nullptr);

std::optional<Game::Save::CardTransfer> ChooseCardTransfer(
    HWND owner, const std::filesystem::path& saves,
    const std::filesystem::path& state);

void EditDisplaySettings(HWND owner, const std::filesystem::path& state);

}  // namespace VS::Launcher
