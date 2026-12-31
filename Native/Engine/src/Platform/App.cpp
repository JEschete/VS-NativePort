#include "Platform/App.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Log.hpp"
#include "Platform/Paths.hpp"

namespace VS::Platform {

App::~App() { Shutdown(); }

namespace {
std::expected<void, std::string> ApplyMode(SDL_Window* window, bool fullscreen,
                                           const SDL_DisplayMode* exclusive) {
  if ((!fullscreen && !SDL_SetWindowFullscreen(window, false)) ||
      !SDL_SetWindowFullscreenMode(window, exclusive) ||
      (fullscreen && !SDL_SetWindowFullscreen(window, true))) {
    return std::unexpected(std::string("Window mode: ") + SDL_GetError());
  }
  if (!SDL_SyncWindow(window)) {
    return std::unexpected("Window mode change timed out");
  }
  if (((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0) !=
          fullscreen ||
      (SDL_GetWindowFullscreenMode(window) != nullptr) !=
          (exclusive != nullptr)) {
    return std::unexpected("Window mode refused by display");
  }
  return {};
}
}  // namespace

std::expected<void, std::string> App::SetWindowMode(WindowMode mode) {
  if (!window_) return std::unexpected("Window has not been created");
  const bool fullscreen =
      (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
  const auto* current = SDL_GetWindowFullscreenMode(window_);
  const SDL_DisplayMode previous = current ? *current : SDL_DisplayMode{};
  SDL_DisplayMode exclusive{};
  if (mode == WindowMode::kFullscreen) {
    const auto display = SDL_GetDisplayForWindow(window_);
    const auto* desktop = SDL_GetDesktopDisplayMode(display);
    if (!desktop || !SDL_GetClosestFullscreenDisplayMode(
                        display, desktop->w, desktop->h, desktop->refresh_rate,
                        true, &exclusive)) {
      return std::unexpected(std::string("Fullscreen mode: ") + SDL_GetError());
    }
  }
  const auto changed =
      ApplyMode(window_, mode != WindowMode::kWindowed,
                mode == WindowMode::kFullscreen ? &exclusive : nullptr);
  if (!changed) {
    if (const auto restored =
            ApplyMode(window_, fullscreen, current ? &previous : nullptr);
        !restored) {
      return std::unexpected(changed.error() +
                             "; rollback: " + restored.error());
    }
  }
  return changed;
}

std::expected<void, std::string> App::Init(const WindowDesc& desc) {
  const SDL_InitFlags devices =
      desc.initialize_devices ? SDL_INIT_AUDIO | SDL_INIT_GAMEPAD : 0;
  if (!SDL_Init(SDL_INIT_VIDEO | devices)) {
    return std::unexpected(std::string("SDL_Init failed: ") + SDL_GetError());
  }
  sdl_initialized_ = true;
  SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (desc.resizable) {
    flags |= SDL_WINDOW_RESIZABLE;
  }
  window_ =
      SDL_CreateWindow(desc.title.c_str(), desc.width, desc.height, flags);
  if (!window_) {
    return std::unexpected(std::string("SDL_CreateWindow failed: ") +
                           SDL_GetError());
  }
  VS::Core::LogInfo("platform", "SDL {}.{}.{} window {}x{}", SDL_MAJOR_VERSION,
                    SDL_MINOR_VERSION, SDL_MICRO_VERSION, desc.width,
                    desc.height);
  return {};
}

std::expected<void, std::string> App::InitDevices(bool gamepads) {
  if (!sdl_initialized_) {
    return std::unexpected("initialize the application before its devices");
  }
  const SDL_InitFlags flags =
      SDL_INIT_AUDIO | (gamepads ? SDL_INIT_GAMEPAD : 0);
  if (!SDL_InitSubSystem(flags)) {
    return std::unexpected(std::string("SDL device initialization failed: ") +
                           SDL_GetError());
  }
  return {};
}

void App::Shutdown() {
  if (window_) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
  if (sdl_initialized_) {
    SDL_Quit();
    sdl_initialized_ = false;
  }
}

bool App::PumpEvents(const std::function<void(const SDL_Event&)>& handler) {
  bool running = true;
  focus_lost_ = false;
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        ev.type == SDL_EVENT_WINDOW_MINIMIZED) {
      focus_lost_ = true;
    }
    if (ev.type == SDL_EVENT_QUIT ||
        ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
      running = false;
    }
    if (handler) {
      handler(ev);
    }
  }
  return running;
}

bool App::HasInputFocus() const {
  const auto flags = SDL_GetWindowFlags(window_);
  // A loss and gain can be delivered by the same pump after a long stall.
  return !focus_lost_ && (flags & SDL_WINDOW_INPUT_FOCUS) != 0 &&
         (flags & SDL_WINDOW_MINIMIZED) == 0;
}

std::filesystem::path ExecutableDir() {
  const char* base = SDL_GetBasePath();
  if (!base) {
    throw std::runtime_error(
        std::string("Executable directory is unavailable: ") + SDL_GetError());
  }
  return Utf8Path(base);
}

namespace {
std::expected<void, std::string> StreamOutput(SDL_Process* process,
                                              SDL_IOStream* log,
                                              const ProcessLine& observe) {
  auto* pipe = SDL_GetProcessOutput(process);
  if (!pipe) return std::unexpected(std::string(SDL_GetError()));
  constexpr std::size_t kBufferSize = 8192;
  std::array<char, kBufferSize> bytes{};
  std::string pending;
  for (;;) {
    const auto count = SDL_ReadIO(pipe, bytes.data(), bytes.size());
    if (count == 0) {
      const auto status = SDL_GetIOStatus(pipe);
      if (status == SDL_IO_STATUS_EOF) break;
      if (status != SDL_IO_STATUS_NOT_READY) {
        return std::unexpected("Cannot read process output: " +
                               std::string(SDL_GetError()));
      }
      constexpr int kPollMilliseconds = 20;
      SDL_Delay(kPollMilliseconds);
      continue;
    }
    if (SDL_WriteIO(log, bytes.data(), count) != count) {
      return std::unexpected("Cannot write process output: " +
                             std::string(SDL_GetError()));
    }
    pending.append(bytes.data(), count);
    std::string_view rest(pending);
    for (auto end = rest.find('\n'); end != rest.npos; end = rest.find('\n')) {
      auto line = rest.substr(0, end);
      if (line.ends_with('\r')) line.remove_suffix(1);
      observe(line);
      rest.remove_prefix(end + 1);
    }
    pending.erase(0, pending.size() - rest.size());
  }
  if (!pending.empty()) observe(pending);
  return {};
}
}  // namespace

std::expected<int, std::string> RunProcess(
    std::span<const std::string> arguments, const std::filesystem::path& output,
    const ProcessLine& observe) {
  if (arguments.empty() || arguments.front().empty()) {
    return std::unexpected("process executable is missing");
  }
  if (observe && output.empty()) {
    return std::unexpected("Streaming process output requires a log file");
  }
  std::vector<const char*> pointers;
  pointers.reserve(arguments.size() + 1);
  for (const auto& argument : arguments) {
    if (argument.find('\0') != std::string::npos) {
      return std::unexpected("process argument contains a null character");
    }
    pointers.push_back(argument.c_str());
  }
  pointers.push_back(nullptr);
  const auto properties = SDL_CreateProperties();
  if (!properties) return std::unexpected(std::string(SDL_GetError()));
  struct PropertiesScope {
    SDL_PropertiesID value;
    ~PropertiesScope() { SDL_DestroyProperties(value); }
  } properties_scope{properties};
  std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> file(
      output.empty() ? nullptr : SDL_IOFromFile(PathText(output).c_str(), "ab"),
      SDL_CloseIO);
  if (!output.empty() && !file) {
    return std::unexpected("Cannot open process output " + PathText(output) +
                           ": " + SDL_GetError());
  }
  // SDL appends only on its own writes. The child shares this file position, so
  // without this each process would overwrite the output of the one before it.
  if (file && SDL_SeekIO(file.get(), 0, SDL_IO_SEEK_END) < 0) {
    return std::unexpected("Cannot append to process output " +
                           PathText(output) + ": " + SDL_GetError());
  }
  bool configured =
      SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                             static_cast<void*>(pointers.data()));
  if (file) {
    configured =
        configured &&
        SDL_SetNumberProperty(
            properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
            observe ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_REDIRECT) &&
        (observe ||
         SDL_SetPointerProperty(
             properties, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, file.get())) &&
        SDL_SetBooleanProperty(
            properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
  }
  if (!configured) return std::unexpected(std::string(SDL_GetError()));
  const std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process(
      SDL_CreateProcessWithProperties(properties), SDL_DestroyProcess);
  if (!process) return std::unexpected(std::string(SDL_GetError()));
  int exit_code = 0;
  // A child blocked on a full pipe cannot exit. Drain before waiting, and
  // never leave it writing into staging after an observer or log failure.
  if (observe) {
    struct StopOnFailure {
      SDL_Process* child;
      ~StopOnFailure() {
        if (child) {
          SDL_KillProcess(child, true);
          SDL_WaitProcess(child, true, nullptr);
        }
      }
    } guard{process.get()};
    if (auto streamed = StreamOutput(process.get(), file.get(), observe);
        !streamed) {
      return std::unexpected(streamed.error());
    }
    guard.child = nullptr;
  }
  if (!SDL_WaitProcess(process.get(), true, &exit_code)) {
    return std::unexpected(std::string(SDL_GetError()));
  }
  if (file && !SDL_CloseIO(file.release())) {
    return std::unexpected("Cannot finish process output " + PathText(output) +
                           ": " + SDL_GetError());
  }
  return exit_code;
}

}  // namespace VS::Platform
