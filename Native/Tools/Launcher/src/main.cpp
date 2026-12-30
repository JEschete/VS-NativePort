#include <Windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "Launcher/Setup.hpp"
#include "Launcher/Updates.hpp"
#include "Launcher/Window.hpp"
#include "Platform/App.hpp"
#include "Platform/Paths.hpp"
#include "Save/CardTransfer.hpp"

namespace {
namespace fs = std::filesystem;
namespace Launcher = VS::Launcher;
bool consoleMode = false;
void Report(const std::string& message, UINT icon = MB_ICONERROR) {
  if (consoleMode) {
    std::fprintf(stderr, "launcher: %s\n", message.c_str());
  } else {
    const auto text = VS::Platform::Utf8Path(message).wstring();
    MessageBoxW(nullptr, text.c_str(), L"Vagrant Story Native", MB_OK | icon);
  }
}

void MigrateDefaultState(const fs::path& state) {
  constexpr std::size_t kMaximumWindowsPathCharacters = 32768;
  std::wstring roaming(kMaximumWindowsPathCharacters, L'\0');
  const DWORD size = GetEnvironmentVariableW(
      L"APPDATA", roaming.data(), static_cast<DWORD>(roaming.size()));
  if (size == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) return;
  if (size == 0 || size >= roaming.size()) {
    throw std::runtime_error("Cannot locate legacy launcher data.");
  }
  roaming.resize(size);
  const auto legacy = fs::path(roaming) / "VS-NativePort" / "VagrantStory";
  const auto migrated = Launcher::MigrateLegacyState(legacy, state);
  if (!migrated) throw std::runtime_error(migrated.error());
  if (*migrated) {
    Report("Previous launcher data and saves were moved into this game folder.",
           MB_ICONINFORMATION);
  }
}

// The updating launcher holds the single-instance lock and its old files
// until it exits, moments after starting this one.
void WaitForPreviousLauncher(DWORD process_id) {
  constexpr DWORD kExitWaitMilliseconds = 30000;
  const std::unique_ptr<void, decltype(&CloseHandle)> process(
      OpenProcess(SYNCHRONIZE, FALSE, process_id), CloseHandle);
  if (process) WaitForSingleObject(process.get(), kExitWaitMilliseconds);
}

std::vector<std::wstring> ReadArguments() {
  int count = 0;
  const auto raw = CommandLineToArgvW(GetCommandLineW(), &count);
  if (!raw) throw std::runtime_error("Cannot read command-line arguments.");
  std::vector<std::wstring> arguments(raw, raw + count);
  LocalFree(static_cast<HLOCAL>(raw));
  return arguments;
}

namespace saves = VS::Game::Save;

// Offline mode never starts setup or migrates the user's default state.
int Transfer(const std::vector<std::wstring>& arguments) {
  saves::CardTransfer request{};
  request.direction = arguments[1] == L"--import-card"
                          ? saves::TransferDirection::kImport
                          : saves::TransferDirection::kExport;
  constexpr std::size_t kFirstOption = 3;
  if (arguments.size() < kFirstOption) {
    throw std::runtime_error("Missing memory card path.");
  }
  request.card = arguments[2];
  for (std::size_t i = kFirstOption; i < arguments.size(); ++i) {
    const auto& option = arguments[i];
    if (option == L"--overwrite") {
      request.overwrite = true;
      continue;
    }
    ++i;
    if (i == arguments.size() || arguments[i].starts_with(L"--")) {
      throw std::runtime_error("Missing transfer option value.");
    }
    const auto& value = arguments[i];
    if (option == L"--data") {
      request.data = value;
    } else if (option == L"--save-dir") {
      request.saves = value;
    } else if (option == L"--slot" || option == L"--card-file") {
      const auto text = VS::Platform::PathText(value);
      auto& number =
          option == L"--slot" ? request.native_slot : request.card_file;
      const auto parsed =
          std::from_chars(text.data(), text.data() + text.size(), number);
      constexpr std::errc kSuccess{};
      if (parsed.ec != kSuccess || parsed.ptr != text.data() + text.size()) {
        throw std::runtime_error("Expected a decimal slot number.");
      }
    } else {
      throw std::runtime_error("Unknown transfer option.");
    }
  }
  if (request.data.empty() || request.saves.empty()) {
    throw std::runtime_error(
        "Specify --data and --save-dir for offline transfer.");
  }
  const auto transferred = saves::TransferSave(request);
  if (!transferred) throw std::runtime_error(transferred.error());
  std::printf(
      "Transferred card file %d %s native slot %d.\n", request.card_file,
      request.direction == saves::TransferDirection::kImport ? "to" : "from",
      request.native_slot);
  return 0;
}

struct Options {
  bool prepare_only = false;
  bool verify_only = false;
  fs::path state;
  Launcher::Settings overrides;
};

void SetOption(Options& options, const std::wstring& option,
               const fs::path& value) {
  if (value.empty()) {
    throw std::runtime_error("Launcher option paths must not be empty.");
  }
  if (option == L"--finish-update") {
    WaitForPreviousLauncher(std::stoul(value.wstring()));
  } else if (option == L"--state-dir") {
    options.state = fs::absolute(value);
  } else if (option == L"--cue") {
    options.overrides.cue = fs::absolute(value);
  } else if (option == L"--save-dir") {
    options.overrides.saves = fs::absolute(value);
  } else if (option == L"--ffmpeg") {
    options.overrides.ffmpeg = fs::absolute(value);
  } else {
    throw std::runtime_error("Unknown launcher option.");
  }
}

Options ParseOptions(const std::vector<std::wstring>& arguments) {
  Options options;
  for (std::size_t index = 1; index < arguments.size(); ++index) {
    const auto& option = arguments[index];
    if (option == L"--prepare-only") {
      options.prepare_only = true;
      continue;
    }
    if (option == L"--verify-only") {
      options.verify_only = true;
      continue;
    }
    if (index + 1 == arguments.size() ||
        arguments[index + 1].starts_with(L"--")) {
      throw std::runtime_error("Missing launcher option value.");
    }
    SetOption(options, option, fs::path(arguments[++index]));
  }
  if (options.prepare_only && options.verify_only) {
    throw std::runtime_error("Choose either --prepare-only or --verify-only.");
  }
  return options;
}

// Empty when the owner declines to reset unreadable settings.
std::optional<Launcher::Settings> LoadOrResetSettings(const fs::path& state) {
  auto loaded = Launcher::LoadSettings(state);
  if (loaded) return *loaded;
  if (consoleMode) throw std::runtime_error(loaded.error());
  const auto question =
      VS::Platform::Utf8Path(loaded.error() +
                             "\nReset launcher settings? Your assets and "
                             "saves will not be deleted.")
          .wstring();
  if (MessageBoxW(nullptr, question.c_str(), L"Launcher settings",
                  MB_YESNO | MB_ICONWARNING) != IDYES) {
    return std::nullopt;
  }
  fs::rename(state / "launcher.json",
             state / ("launcher-invalid-" + std::to_string(GetTickCount64()) +
                      ".json"));
  loaded = Launcher::LoadSettings(state);
  if (!loaded) throw std::runtime_error(loaded.error());
  return *loaded;
}

int RunConsole(const Options& options, const Launcher::Settings& settings,
               const fs::path& installation) {
  if (options.verify_only) {
    const auto result = Launcher::VerifyDisc(settings.cue);
    if (!result) throw std::runtime_error(result.error());
    std::printf("Verified USA SLUS-01040\nSHA-256: %s\n",
                result->sha256.c_str());
    return 0;
  }
  const auto result = Launcher::Prepare(
      settings, installation, options.state,
      [](const Launcher::ProgressUpdate& update) {
        if (update.percent >= 0) {
          std::printf("%s %d%%\n", update.message.c_str(), update.percent);
        } else {
          std::printf("%s\n", update.message.c_str());
        }
        std::fflush(stdout);
      });
  if (!result) throw std::runtime_error(result.error());
  return 0;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) try {
  if (GetACP() != CP_UTF8) {
    throw std::runtime_error("Windows 10 version 1903 or later is required.");
  }
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(initialized)) {
    throw std::runtime_error("Cannot initialize Windows dialogs.");
  }
  struct ComScope {
    ~ComScope() { CoUninitialize(); }
  } com;
  const auto installation = VS::Platform::ExecutableDir();
  const auto arguments = ReadArguments();
  if (arguments.size() > 1 &&
      (arguments[1] == L"--import-card" || arguments[1] == L"--export-card")) {
    consoleMode = true;
    return Transfer(arguments);
  }
  // Reaching this point proves an update's launcher and libraries can load.
  if (std::find(arguments.begin(), arguments.end(), L"--self-check") !=
      arguments.end()) {
    return 0;
  }
  consoleMode = std::find(arguments.begin(), arguments.end(),
                          L"--prepare-only") != arguments.end() ||
                std::find(arguments.begin(), arguments.end(),
                          L"--verify-only") != arguments.end();
  auto options = ParseOptions(arguments);
  const bool default_state = options.state.empty();
  if (default_state) options.state = installation;
  const std::unique_ptr<void, decltype(&CloseHandle)> single(
      CreateMutexW(nullptr, FALSE, L"Local\\VSNativePortLauncher"),
      CloseHandle);
  if (!single) throw std::runtime_error("Cannot initialize launcher lock.");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    throw std::runtime_error("The launcher is already open.");
  }
  if (default_state) MigrateDefaultState(options.state);
  if (auto result = Launcher::CleanAssetLeftovers(options.state); !result) {
    throw std::runtime_error(result.error());
  }
  if (const auto recovered = Launcher::RecoverInterruptedUpdate(installation);
      recovered) {
    Launcher::CleanUpdateLeftovers(installation);
  } else {
    Report("An interrupted update could not be undone: " + recovered.error());
  }
  const auto loaded = LoadOrResetSettings(options.state);
  if (!loaded) return 1;
  auto settings = *loaded;
  const auto& overrides = options.overrides;
  if (!overrides.cue.empty()) settings.cue = overrides.cue;
  if (!overrides.saves.empty()) settings.saves = overrides.saves;
  if (!overrides.ffmpeg.empty()) settings.ffmpeg = overrides.ffmpeg;
  if (options.verify_only || options.prepare_only) {
    return RunConsole(options, settings, installation);
  }
  return Launcher::ShowLauncher(settings, installation, options.state, show);
} catch (const std::exception& error) {
  Report(error.what());
  return 1;
}
