#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "Core/Types.hpp"

struct SDL_Window;
union SDL_Event;

namespace VS::Platform {

enum class WindowMode { kWindowed, kFullscreen, kBorderless };

struct WindowDesc {
  static constexpr i32 kDefaultWidth = 1280;
  static constexpr i32 kDefaultHeight = 960;
  std::string title = "Vagrant Story";
  i32 width = kDefaultWidth;  // 4:3 by default (the original is 320x240)
  i32 height = kDefaultHeight;
  bool resizable = true;
  // Hosts can present loading feedback before device discovery.
  bool initialize_devices = true;
};

// Owns SDL initialization and the main window. Every other system receives the
// native window handle from here; nothing else calls SDL_Init.
class App {
 public:
  static constexpr unsigned kInactivePollMs = 10;
  App() = default;
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  std::expected<void, std::string> Init(const WindowDesc& desc);
  std::expected<void, std::string> InitDevices(bool gamepads = true);
  void Shutdown();

  // Pumps OS events and forwards each to `handler`. Returns false once quit was
  // requested.
  bool PumpEvents(const std::function<void(const SDL_Event&)>& handler);

  SDL_Window* Window() const { return window_; }
  [[nodiscard]] std::expected<void, std::string> SetWindowMode(WindowMode mode);
  bool HasInputFocus() const;

 private:
  SDL_Window* window_ = nullptr;
  bool sdl_initialized_ = false;
  bool focus_lost_ = false;
};

// Directory containing the running executable.
std::filesystem::path ExecutableDir();

// With an observer, also forward complete lines from the combined output log
// while the child runs. The view is valid only during the callback.
using ProcessLine = std::function<void(std::string_view)>;
std::expected<int, std::string> RunProcess(
    std::span<const std::string> arguments,
    const std::filesystem::path& output = {}, const ProcessLine& observe = {});

}  // namespace VS::Platform
