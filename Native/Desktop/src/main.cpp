#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <charconv>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Battle/Encounter.hpp"
#include "Boot/GameApp.hpp"
#include "Content/DataStore.hpp"
#include "Content/Disc.hpp"
#include "Core/FrameClock.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Log.hpp"
#include "Diagnostics/GameplayTrace.hpp"
#include "Event/EventSceneTransitionLive.hpp"
#include "Field/DoorRecord.hpp"
#include "Input/Bindings.hpp"
#include "Input/Pad.hpp"
#include "Movie/IntroPlayerLive.hpp"
#include "Platform/App.hpp"
#include "Platform/CrashHandler.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/Paths.hpp"
#include "Render/Device.hpp"
#include "Render/FieldText.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/PageSpace.hpp"

namespace fs = std::filesystem;
using VS::i32;
using VS::u32;
using VS::u64;
using VS::usize;
namespace Audio = VS::Audio;
namespace Boot = VS::Boot;
namespace Content = VS::Content;
namespace Core = VS::Core;
namespace Game = VS::Game;
namespace Input = VS::Input;
namespace Platform = VS::Platform;
namespace Render = VS::Render;

namespace {

#ifdef VS_RELEASE_BUILD
constexpr bool kEnableDetailedGameLogging = false;
constexpr std::string_view kBuildConfiguration = "Release";
constexpr bool kGpuValidationDefault = false;
// The player package admits no development enhancement switches or fixtures
// (#605).
constexpr bool kDevelopmentEnhancements = false;
#else
constexpr bool kEnableDetailedGameLogging = true;
constexpr std::string_view kBuildConfiguration = "Debug";
constexpr bool kGpuValidationDefault = true;
constexpr bool kDevelopmentEnhancements = true;
#endif

bool ConfigureLogging(int argc, char** argv, Game::GameplayTrace* trace) {
  const auto reject = [trace](const std::string& message) {
    std::fprintf(stderr, "%s\n", message.c_str());
    if (trace != nullptr) {
      trace->Event("startup.error", {{"message", message}});
    }
    return false;
  };
  for (int i = 1; i < argc; ++i) {
    const std::string_view option = argv[i];
    if (option != "--log-level" && option != "--log-channels") {
      continue;
    }
    if (i + 1 == argc || std::string_view(argv[i + 1]).starts_with("--")) {
      return reject(std::format("{} requires a value", argv[i]));
    }
    const std::string_view value = argv[++i];
    if (option == "--log-level") {
      const auto level = Core::ParseLogLevel(value);
      if (!level) {
        return reject(
            "--log-level expects trace, debug, info, warn, error, or off");
      }
      Core::SetLogLevel(*level);
    } else if (!Core::SetLogChannels(value)) {
      return reject(
          "--log-channels expects comma-separated names (no spaces), or *");
    }
  }
  if constexpr (!kEnableDetailedGameLogging) {
    Core::SetLogLevel(Core::LogLevel::Off);
    Core::SetConsoleLogLevel(Core::LogLevel::Off);
    return true;
  }
  if (trace == nullptr &&
      !Core::SetLogFile(
          (Platform::ExecutableDir() / "vs-native.log").string().c_str())) {
    return reject("cannot open vs-native.log");
  }
  return true;
}

std::optional<std::string> Option(int argc, char** argv,
                                  std::string_view name) {
  for (int i = 1; i + 1 < argc; ++i) {
    if (argv[i] == name) {
      return std::string(argv[i + 1]);
    }
  }
  return std::nullopt;
}

// Walks up from the executable for `relative` (so a dev build finds the
// repository copy).
std::optional<fs::path> FindUp(const fs::path& relative) {
  std::error_code ec;
  for (fs::path dir = Platform::ExecutableDir(); !dir.empty();
       dir = dir.parent_path()) {
    if (fs::exists(dir / relative, ec)) {
      return dir / relative;
    }
    if (dir == dir.parent_path()) {
      break;
    }
  }
  return std::nullopt;
}

// --disc <path>, else the first of: VS_DISC env var, disks\SLUS-01040.cue or
// SLUS-01040\ found walking up from the executable (so a dev build finds the
// repo copy).
std::optional<fs::path> LocateDisc(int argc, char** argv) {
  if (auto opt = Option(argc, argv, "--disc")) {
    return Platform::Utf8Path(*opt);
  }
  if (const char* env = SDL_getenv("VS_DISC")) {
    return Platform::Utf8Path(env);
  }
  if (auto p = FindUp(fs::path("disks") / "SLUS-01040.cue")) {
    return p;
  }
  return FindUp("SLUS-01040");
}

// --data <dir>, else Native\data found walking up from the executable.
std::optional<fs::path> LocateData(int argc, char** argv) {
  if (auto opt = Option(argc, argv, "--data")) {
    return Platform::Utf8Path(*opt);
  }
  return FindUp(fs::path("Native") / "data" / Content::DataStore::ManifestName)
      .transform([](const fs::path& p) { return p.parent_path(); });
}

// --capture <dir> --at <tick,first:last,...>: writes the presented frame at
// selected ticks (for reference comparisons).
std::optional<u64> ParseTick(std::string_view text) {
  u64 value = 0;
  const char* end = text.data() + text.size();
  // from_chars is bounded by end and never expects a null terminator.
  // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
  const auto result = std::from_chars(text.data(), end, value);
  if (result.ec != std::errc() || result.ptr != end) return std::nullopt;
  return value;
}

Render::NativePixels ReadNativeFrame(Render::NativeTargetHandle target) {
  auto* renderer = Render::LiveNativeRenderer();
  if (renderer == nullptr) {
    throw std::logic_error("native capture has no renderer");
  }
  auto pixels = renderer->Readback(target);
  if (!pixels) throw std::runtime_error(pixels.error());
  return std::move(*pixels);
}

struct Capture {
  fs::path dir;
  std::vector<u64> ticks;
  std::vector<Render::EffectPathTraceRange> ranges;
  bool pages = false;

  bool Selects(u64 tick) const {
    return std::ranges::binary_search(ticks, tick) ||
           std::ranges::any_of(ranges, [tick](const auto& range) {
             return tick >= range.first && tick <= range.last;
           });
  }

  // Records the configuration the frames were captured in, including GPU
  // validation (issue #348): Release has no other log of it. Named apart from
  // a trace's manifest.json so a capture into a run directory cannot replace
  // it.
  void WriteManifest(const Render::Device& gpu,
                     const std::vector<std::string>& arguments) const {
    if (dir.empty()) return;
    fs::create_directories(dir);
    const auto source = Game::TraceSourceProvenance(Platform::ExecutableDir());
    const nlohmann::json manifest{
        {"schema", 1},
        {"host", "desktop"},
        {"configuration", kBuildConfiguration},
        {"build", __DATE__ " " __TIME__},
        {"revision", source.at("revision")},
        {"worktree", source.at("worktree")},
        {"source_status", source.at("status")},
        {"gpu_backend", gpu.BackendName()},
        {"gpu_validation", Render::GpuValidationName(gpu.Validation())},
        {"arguments", arguments}};
    std::ofstream stream(dir / "capture.json");
    stream << manifest.dump(2) << '\n';
    if (!stream.flush()) {
      throw std::runtime_error("cannot write capture manifest");
    }
  }

  void WriteClear(u64 tick) const {
    if (dir.empty() || !Selects(tick)) return;
    constexpr i32 kClearWidth = 320;
    constexpr i32 kClearHeight = 240;
    constexpr u32 kOpaqueBlack = 0xFF000000u;
    const std::vector<u32> black(static_cast<usize>(kClearWidth) * kClearHeight,
                                 kOpaqueBlack);
    Write(tick, black, kClearWidth, kClearHeight);
  }

  void WriteNative(u64 tick, Render::NativeTargetHandle target) const {
    if (dir.empty() || !Selects(tick)) return;
    const auto pixels = ReadNativeFrame(target);
    Write(tick, pixels.rgba, static_cast<i32>(pixels.size.width),
          static_cast<i32>(pixels.size.height), false);
  }

  void Write(u64 tick, const std::vector<u32>& rgba, i32 w, i32 h,
             bool compatibility_pages = true) const {
    if (dir.empty() || !Selects(tick)) {
      return;
    }
    fs::create_directories(dir);
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888,
                              const_cast<u32*>(rgba.data()),
                              w * static_cast<i32>(sizeof(u32))),
        SDL_DestroySurface);
    const fs::path file = dir / ("frame_" + std::to_string(tick) + ".bmp");
    if (!surface || !SDL_SaveBMP(surface.get(), file.string().c_str())) {
      VS::Core::LogError("capture", "{}: {}", file.string(), SDL_GetError());
    } else {
      VS::Core::LogInfo("capture", "{} ({}x{})", file.string(), w, h);
    }
    if (pages && compatibility_pages) {
      constexpr u32 kChannelBits = 5;
      constexpr u32 kChannelMaximum = (1u << kChannelBits) - 1;
      constexpr u32 kByteMaximum = (1u << CHAR_BIT) - 1;
      constexpr u32 kOpaqueAlpha = 0xFF000000u;
      const auto source = Render::GamePages().Pixels();
      std::ofstream raw(dir / ("pages_" + std::to_string(tick) + ".bin"),
                        std::ios::binary);
      raw.write(reinterpret_cast<const char*>(source.data()),
                static_cast<std::streamsize>(source.size_bytes()));
      if (!raw) {
        VS::Core::LogError("capture", "Failed to write raw pages at tick {}",
                           tick);
      }
      std::vector<u32> colors(source.size());
      for (usize index = 0; index < source.size(); ++index) {
        const u32 pixel = source[index];
        const u32 red =
            (pixel & kChannelMaximum) * kByteMaximum / kChannelMaximum;
        const u32 green = ((pixel >> kChannelBits) & kChannelMaximum) *
                          kByteMaximum / kChannelMaximum;
        const u32 blue = ((pixel >> (2 * kChannelBits)) & kChannelMaximum) *
                         kByteMaximum / kChannelMaximum;
        colors[index] =
            kOpaqueAlpha | red | (green << CHAR_BIT) | (blue << (2 * CHAR_BIT));
      }
      const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>
          page_surface(SDL_CreateSurfaceFrom(
                           Render::PageSpace::Width, Render::PageSpace::Height,
                           SDL_PIXELFORMAT_ABGR8888, colors.data(),
                           Render::PageSpace::Width * sizeof(u32)),
                       SDL_DestroySurface);
      const fs::path output = dir / ("pages_" + std::to_string(tick) + ".bmp");
      if (!page_surface ||
          !SDL_SaveBMP(page_surface.get(), output.string().c_str())) {
        VS::Core::LogError("capture", "{}: {}", output.string(),
                           SDL_GetError());
      }
    }
  }
};

Capture ParseCapture(int argc, char** argv) {
  Capture c;
  c.pages = std::any_of(argv + 1, argv + argc, [](const char* argument) {
    return std::string_view(argument) == "--capture-pages";
  });
  if (auto dir = Option(argc, argv, "--capture")) {
    c.dir = *dir;
    const std::string at = Option(argc, argv, "--at").value_or("");
    std::string_view list = at;
    while (!list.empty()) {
      const usize comma = list.find(',');
      const std::string_view item = list.substr(0, comma);
      if (item.find(':') != std::string_view::npos) {
        const auto range = Render::EffectPathTraceRange::Parse(item);
        if (!range) {
          throw std::runtime_error("--at: " + range.error());
        }
        c.ranges.push_back(*range);
      } else {
        const auto tick = ParseTick(item);
        if (!tick) throw std::runtime_error("--at contains an invalid tick");
        c.ticks.push_back(*tick);
      }
      list = comma == std::string_view::npos ? std::string_view{}
                                             : list.substr(comma + 1);
    }
  }
  std::ranges::sort(c.ticks);
  return c;
}

// --press <tick:Buttons,...> (e.g. "3300:Right,3400:Cross"): scripted presses,
// each held for a few ticks, so a capture run can drive the menus.
struct InputScript {
  static constexpr u64 kHoldTicks = 3;
  std::vector<std::pair<u64, u32>> presses;

  u32 MaskAt(u64 tick) const {
    u32 mask = 0;
    for (const auto& [at, buttons] : presses) {
      if (tick >= at && tick - at < kHoldTicks) {
        mask |= buttons;
      }
    }
    return mask;
  }
};

InputScript ParseInputScript(int argc, char** argv) {
  InputScript s;
  const std::string text = Option(argc, argv, "--press").value_or("");
  std::string_view list = text;
  while (!list.empty()) {
    const usize comma = list.find(',');
    const std::string_view item = list.substr(0, comma);
    const usize colon = item.find(':');
    const auto tick = ParseTick(item.substr(0, colon));
    if (colon == std::string_view::npos || !tick) {
      throw std::runtime_error("--press expects tick:Buttons entries");
    }
    s.presses.emplace_back(*tick, Input::ParseButtons(item.substr(colon + 1)));
    list = comma == std::string_view::npos ? std::string_view{}
                                           : list.substr(comma + 1);
  }
  return s;
}

// Repeatable --debug-zone-jump <tick:zone:room:x:z>: a verification route for
// content no saved state reaches, such as the ending (#62). Each jump waits
// for stable field control before starting the scripted transition of event
// opcode 0x68. Flags, HP and progress stay as the session has them; the
// destination's original entry events and everything after them run unchanged.
struct DebugZoneJump {
  static constexpr int kStableTicks = 30;
  u64 from_tick = 0;
  VS::Field::DoorRecord door;
  int stable_ticks = 0;
  bool started = false;

  void Poll(u64 tick, const fs::path& report_dir, usize index) {
    if (started || tick < from_tick) return;
    const auto state = Game::InspectGameplay();
    constexpr std::uint32_t kExploration = 1;
    if (!state.ready || state.control_mode != kExploration ||
        state.transition != 0) {
      stable_ticks = 0;
      return;
    }
    if (++stable_ticks < kStableTicks) return;
    constexpr std::uint8_t kEffect = 1;
    constexpr std::uint8_t kSpeed = 16;
    auto& host = VS::Event::LiveSceneTransitionHost();
    host.SetZoneMusicSwitchEnabled(true);
    host.BeginScriptedZoneTransition(door, kEffect, kSpeed);
    started = true;
    VS::Core::LogInfo("debug.jump",
                      "zone jump to zone {} room {} tile {},{} at tick {} "
                      "from zone {} room {}",
                      door.destination_zone_id, door.destination_room_id,
                      door.entry_tile_x, door.entry_tile_z, tick, state.zone,
                      state.room);
    if (report_dir.empty()) return;
    fs::create_directories(report_dir);
    const std::string report_name =
        index == 0 ? "debug-zone-jump.json"
                   : "debug-zone-jump-" + std::to_string(index + 1) + ".json";
    std::ofstream stream(report_dir / report_name);
    stream << nlohmann::json{{"tick", tick},
                             {"from_zone", state.zone},
                             {"from_room", state.room},
                             {"zone", door.destination_zone_id},
                             {"room", door.destination_room_id},
                             {"tile_x", door.entry_tile_x},
                             {"tile_z", door.entry_tile_z}}
                  .dump()
           << '\n';
  }
};

std::vector<DebugZoneJump> ParseDebugZoneJumps(int argc, char** argv) {
  std::vector<std::string_view> specifications;
  for (int index = 1; index < argc; ++index) {
    const std::string_view option = argv[index];
    if (option != "--debug-zone-jump") continue;
    if (++index == argc) {
      throw std::runtime_error("--debug-zone-jump requires tick:zone:room:x:z");
    }
    specifications.emplace_back(argv[index]);
  }

  constexpr u64 kLastZone = Game::EncounterLimits::kLastZone;
  constexpr u64 kLastTile = Game::EncounterLimits::kTiles - 1;
  constexpr u64 kLastRoom = 255;
  enum JumpField : usize { kTick, kZone, kRoom, kTileX, kTileZ, kFieldCount };
  std::vector<DebugZoneJump> jumps;
  for (const std::string_view specification : specifications) {
    std::vector<u64> fields;
    bool valid = true;
    std::string_view list = specification;
    for (usize colon = 0; valid && colon != std::string_view::npos;) {
      colon = list.find(':');
      const auto value = ParseTick(list.substr(0, colon));
      valid = value.has_value();
      if (valid) fields.push_back(*value);
      if (colon != std::string_view::npos) list = list.substr(colon + 1);
    }
    if (!valid || fields.size() != kFieldCount || fields[kZone] == 0 ||
        fields[kZone] > kLastZone || fields[kRoom] > kLastRoom ||
        fields[kTileX] > kLastTile || fields[kTileZ] > kLastTile) {
      throw std::runtime_error(
          "--debug-zone-jump expects tick:zone:room:x:z with zone 1-255 and "
          "tiles 0-31");
    }
    if (!jumps.empty() && fields[kTick] <= jumps.back().from_tick) {
      throw std::runtime_error(
          "Repeated --debug-zone-jump ticks must be strictly increasing");
    }
    DebugZoneJump jump;
    jump.from_tick = fields[kTick];
    jump.door.destination_zone_id = static_cast<std::uint8_t>(fields[kZone]);
    jump.door.destination_room_id = static_cast<std::uint8_t>(fields[kRoom]);
    jump.door.entry_tile_x = static_cast<std::uint8_t>(fields[kTileX]);
    jump.door.entry_tile_z = static_cast<std::uint8_t>(fields[kTileZ]);
    jumps.push_back(jump);
  }
  return jumps;
}

// --dev-enhancement <tick:feature:mode,...>: development switches requested
// at the start of a logical tick (#605). Only a development registry admits
// them, so the player package refuses every one.
struct DevelopmentSwitch {
  u64 tick = 0;
  std::string feature;
  std::string mode;
};

std::vector<DevelopmentSwitch> ParseDevelopmentSwitches(int argc, char** argv) {
  std::vector<DevelopmentSwitch> switches;
  const std::string text = Option(argc, argv, "--dev-enhancement").value_or("");
  std::string_view list = text;
  while (!list.empty()) {
    const usize comma = list.find(',');
    const std::string_view item = list.substr(0, comma);
    const usize first = item.find(':');
    const usize second =
        first == std::string_view::npos ? first : item.find(':', first + 1);
    const auto tick = ParseTick(item.substr(0, first));
    if (!tick || second == std::string_view::npos || second == first + 1 ||
        second + 1 == item.size()) {
      throw std::runtime_error(
          "--dev-enhancement expects tick:feature:mode entries");
    }
    switches.push_back(
        {.tick = *tick,
         .feature = std::string(item.substr(first + 1, second - first - 1)),
         .mode = std::string(item.substr(second + 1))});
    list = comma == std::string_view::npos ? std::string_view{}
                                           : list.substr(comma + 1);
  }
  std::ranges::stable_sort(switches, {}, &DevelopmentSwitch::tick);
  return switches;
}

struct RunSettings {
  u64 max_ticks = 0;
  u32 speed = 1;
  int frame_tick_step = 0;
  bool devices = true;
  bool gpu_validation = false;
  Capture capture;
  InputScript script;
  std::vector<DebugZoneJump> zone_jumps;
  std::optional<fs::path> save_directory;
  // The key and gamepad bindings, read only when the devices are.
  fs::path input_config;
  // Phase 2 preferences; --scripted runs read only an explicit file.
  std::optional<fs::path> enhancement_config;
  std::vector<DevelopmentSwitch> development_switches;
  std::optional<Render::EffectPathTraceRange> effect_paths;
  std::vector<std::string> arguments;
};

RunSettings ParseRunSettings(int argc, char** argv) {
  RunSettings settings;
  settings.arguments.assign(argv, argv + argc);
  settings.gpu_validation =
      Render::ChooseGpuValidation(argc, argv, kGpuValidationDefault);
  const auto runtime_config = fs::path("config") / "input.json";
  settings.input_config =
      FindUp(runtime_config)
          .value_or(Platform::ExecutableDir() / runtime_config);
#ifdef VS_DEBUG_DESKTOP_OUTPUT
  settings.save_directory = Platform::ExecutableDir().parent_path() / "saves";
#endif
  if (auto s = Option(argc, argv, "--speed")) {
    std::from_chars(s->data(), s->data() + s->size(), settings.speed);
    settings.speed = std::max(settings.speed, 1u);
  }
  if (auto frames = Option(argc, argv, "--frames")) {
    std::from_chars(frames->data(), frames->data() + frames->size(),
                    settings.max_ticks);
  }
  settings.capture = ParseCapture(argc, argv);
  settings.script = ParseInputScript(argc, argv);
  settings.zone_jumps = ParseDebugZoneJumps(argc, argv);
  settings.development_switches = ParseDevelopmentSwitches(argc, argv);
  for (int i = 1; i < argc; ++i) {
    const std::string_view option = argv[i];
    if (option == "--fixed-frame-ticks") {
      constexpr unsigned kMaxFrameTickStep = 262;
      if (i + 1 == argc) {
        throw std::runtime_error("--fixed-frame-ticks requires 1-262");
      }
      const auto step = ParseTick(argv[++i]);
      if (!step || *step == 0 || *step > kMaxFrameTickStep) {
        throw std::runtime_error("--fixed-frame-ticks must be 1-262");
      }
      settings.frame_tick_step = static_cast<int>(*step);
      continue;
    }
    if (option == "--trace-effect-paths") {
      if (i + 1 == argc) {
        throw std::runtime_error("--trace-effect-paths requires first:last");
      }
      const auto range = Render::EffectPathTraceRange::Parse(argv[++i]);
      if (!range) throw std::runtime_error(range.error());
      settings.effect_paths = *range;
      continue;
    }
    if (option != "--save-dir" && option != "--input-config" &&
        option != "--enhancement-config") {
      continue;
    }
    if (i + 1 == argc || std::string_view(argv[i + 1]).empty() ||
        std::string_view(argv[i + 1]).starts_with("--")) {
      throw std::runtime_error(
          std::format("{} requires a {}", option,
                      option == "--save-dir" ? "directory" : "file path"));
    }
    const std::string_view text = argv[++i];
    const fs::path path(std::u8string(text.begin(), text.end()));
    if (option == "--save-dir") {
      settings.save_directory = path;
    } else if (option == "--input-config") {
      settings.input_config = path;
    } else {
      settings.enhancement_config = path;
    }
  }
  settings.devices =
      std::none_of(argv + 1, argv + argc, [](const char* argument) {
        return std::string_view(argument) == "--scripted";
      });
  if (!settings.enhancement_config && settings.devices) {
    const auto runtime_config = fs::path("config") / "enhancements.json";
    settings.enhancement_config =
        FindUp(runtime_config)
            .value_or(Platform::ExecutableDir() / runtime_config);
  }
  if (settings.effect_paths &&
      ParseTick(Option(argc, argv, "--speed").value_or("1")) != 1) {
    throw std::runtime_error("--trace-effect-paths requires normal --speed 1");
  }
  return settings;
}

void ConfigureEffectPathTrace(const RunSettings& settings,
                              Game::GameplayTrace* trace) {
  if (settings.effect_paths &&
      !Core::IsLogEnabled(Core::LogLevel::Trace, "effect-path")) {
    throw std::runtime_error(
        "effect-path tracing requires trace logging and the effect-path "
        "channel");
  }
  Render::GamePages().ConfigureEffectPathTrace(settings.effect_paths);
  if (settings.effect_paths && trace != nullptr) {
    trace->Event("effect.paths.settings",
                 {{"first", settings.effect_paths->first},
                  {"last", settings.effect_paths->last},
                  {"speed", 1}});
  }
}

void BeginLogicalTick(u64 tick, bool trace_frames) {
  Core::SetLogTick(tick);
  Render::GamePages().SetEffectPathTraceTick(tick);
  if (trace_frames) VS::Core::LogTrace("frame", "begin tick");
}

void ReportStartupFailure(const char* title, const std::string& message,
                          SDL_Window* window) {
  VS::Core::LogError("boot", "{}", message);
  if constexpr (!kEnableDetailedGameLogging) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message.c_str(),
                             window);
  }
}

struct PresentedFrame {
  std::vector<u32> pixels;
  i32 width = 0;
  i32 height = 0;
  float aspect = Render::Device::kDefaultDisplayAspect;
  std::optional<Render::NativeTargetHandle> native;
};

bool UpdatePresentedFrame(PresentedFrame& frame) {
  frame.native.reset();
  const auto movie = VS::Movie::Intro::CurrentVideoFrame();
  if (!movie.rgba.empty()) {
    frame.pixels.assign(movie.rgba.begin(), movie.rgba.end());
    frame.width = movie.width;
    frame.height = movie.height;
    frame.aspect =
        static_cast<float>(movie.width) / static_cast<float>(movie.height);
    return true;
  }
  frame.aspect = Render::Device::kDefaultDisplayAspect;
  auto* renderer = Render::LiveNativeRenderer();
  const auto presentation =
      renderer != nullptr ? renderer->Presentation() : std::nullopt;
  if (presentation) {
    const auto description = renderer->Describe(presentation->target);
    if (!description) throw std::runtime_error(description.error());
    frame.pixels.clear();
    frame.width = static_cast<i32>(description->pixels.width);
    frame.height = static_cast<i32>(description->pixels.height);
    frame.native = presentation->target;
    return presentation->enabled;
  }
  return Render::GamePages().Present(frame.pixels, frame.width, frame.height);
}

// The development fixture of the shared enhancement path (#605).
constexpr Platform::EnhancementFeature kProbeFeature{
    .id = "dev-probe",
    .issue = 605,
    .category = Platform::EnhancementCategory::kFixture,
    .availability = Platform::EnhancementAvailability::kPreparation,
};

// While on, marks the top-left corner of the presented image so captures show
// each live switch. "broken" always fails to apply.
class PresentationProbe {
 public:
  Platform::EnhancementApplier Applier() {
    return [this](std::string_view /*from*/,
                  std::string_view to) -> std::expected<void, std::string> {
      if (to == "broken") {
        return std::unexpected("the probe refuses this mode by design");
      }
      on_ = to == "on";
      return {};
    };
  }

  void Mark(PresentedFrame& frame) const {
    if (!on_) return;
    if (frame.native) {
      frame.pixels = ReadNativeFrame(*frame.native).rgba;
      frame.native.reset();
    }
    if (frame.pixels.size() !=
        static_cast<usize>(frame.width) * static_cast<usize>(frame.height)) {
      return;
    }
    constexpr i32 kSide = 16;
    constexpr u32 kMagenta = 0xFFFF00FFu;
    for (i32 y = 0; y < std::min(kSide, frame.height); ++y) {
      for (i32 x = 0; x < std::min(kSide, frame.width); ++x) {
        frame.pixels[(static_cast<usize>(y) * static_cast<usize>(frame.width)) +
                     static_cast<usize>(x)] = kMagenta;
      }
    }
  }

 private:
  bool on_ = false;
};

// The shared enhancement path as the desktop drives it (#605). Saved
// preferences are requested at startup and every switch applies at the start
// of a logical tick, before that tick's input and game update.
class HostEnhancements {
 public:
  HostEnhancements(const RunSettings& run, Game::GameplayTrace* trace)
      : settings_(kDevelopmentEnhancements, std::span(&kProbeFeature, 1)),
        switches_(run.development_switches),
        trace_(trace) {
    if constexpr (kDevelopmentEnhancements) {
      auto attached = settings_.Attach(
          kProbeFeature.id, {"off", "on", "broken"}, probe_.Applier());
      if (!attached) throw std::logic_error(attached.error());
    }
    if (!run.enhancement_config) return;
    const auto problems = Platform::LoadEnhancementPreferences(
        settings_, *run.enhancement_config);
    if (trace_ != nullptr) {
      trace_->Event("enhancement.preferences",
                    {{"path", Platform::PathText(*run.enhancement_config)},
                     {"problems", problems}});
    }
  }
  HostEnhancements(const HostEnhancements&) = delete;
  HostEnhancements& operator=(const HostEnhancements&) = delete;

  void ApplyAt(u64 tick) {
    for (; !switches_.empty() && switches_.front().tick <= tick;
         switches_ = switches_.subspan(1)) {
      Request(switches_.front(), tick);
    }
    for (const auto& change : settings_.ApplyPending()) {
      Report(change, tick);
    }
  }

  void Mark(PresentedFrame& frame) const { probe_.Mark(frame); }

 private:
  void Request(const DevelopmentSwitch& request, u64 tick) {
    const auto queued =
        settings_.Request(request.feature, request.mode,
                          Platform::EnhancementSource::kDevelopment);
    if (!queued) {
      Core::LogWarn("enhancement", "{} -> {} refused: {}", request.feature,
                    request.mode, queued.error());
    }
    if (trace_ != nullptr) {
      trace_->Event("enhancement.request",
                    {{"feature", request.feature},
                     {"mode", request.mode},
                     {"source", "development"},
                     {"refused", queued ? nlohmann::json()
                                        : nlohmann::json(queued.error())}},
                    tick);
    }
  }

  void Report(const Platform::EnhancementChange& change, u64 tick) {
    const std::string source(Platform::EnhancementSourceName(change.source));
    if (change.error) {
      Core::LogWarn("enhancement", "{} {} -> {} ({}) failed; {} stays: {}",
                    change.id, change.from, change.to, source, change.from,
                    *change.error);
    } else {
      Core::LogInfo("enhancement", "{} {} -> {} ({})", change.id, change.from,
                    change.to, source);
    }
    if (trace_ != nullptr) {
      trace_->Event("enhancement.apply",
                    {{"feature", change.id},
                     {"from", change.from},
                     {"to", change.to},
                     {"source", source},
                     {"error", change.error ? nlohmann::json(*change.error)
                                            : nlohmann::json()}},
                    tick);
    }
  }

  Platform::EnhancementSettings settings_;
  PresentationProbe probe_;
  std::span<const DevelopmentSwitch> switches_;
  Game::GameplayTrace* trace_ = nullptr;
};

// Reads the player's key and gamepad bindings. A rejected file leaves the
// defaults in force; the player hears why from the log, or from a warning in a
// build without one.
void LoadInputBindings(Input::InputSystem& input, const fs::path& path,
                       Game::GameplayTrace* trace, SDL_Window* window) {
  auto loaded = Input::LoadBindingsFile(path);
  if (trace != nullptr) {
    trace->Event(
        "input.bindings",
        {{"path", Platform::PathText(path)},
         {"source", std::string(Input::BindingsSourceName(loaded.source))},
         {"diagnostics", loaded.diagnostics}});
  }
  if constexpr (!kEnableDetailedGameLogging) {
    if (!loaded.diagnostics.empty()) {
      std::string message =
          std::format("{} could not be used, so the default controls apply:",
                      Platform::PathText(path));
      for (const auto& diagnostic : loaded.diagnostics) {
        message += "\n- " + diagnostic;
      }
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Control bindings",
                               message.c_str(), window);
    }
  }
  input.SetBindings(std::move(loaded.bindings));
}

// Advances one logical tick; returns whether it produced an image.
bool RunLogicalTick(Game::GameApp& game, Input::InputSystem& input,
                    Platform::ProgressWatchdog& watchdog,
                    const RunSettings& settings,
                    std::vector<DebugZoneJump>& zone_jumps,
                    HostEnhancements& enhancements, Game::GameplayTrace* trace,
                    PresentedFrame& frame) {
  watchdog.Pulse(game.Ticks() + 1);
  const bool trace_frames = trace != nullptr && trace->FramesEnabled();
  BeginLogicalTick(game.Ticks() + 1, trace_frames);
  enhancements.ApplyAt(game.Ticks() + 1);
  input.Inject(settings.script.MaskAt(game.Ticks() + 1));
  for (usize index = 0; index < zone_jumps.size(); ++index) {
    zone_jumps[index].Poll(game.Ticks() + 1, settings.capture.dir, index);
  }
  input.RequestRumble(game.Rumble());
  const auto& pad = input.Update();
  if (pad.pressed) {
    VS::Core::LogInfo("input", "pressed {}",
                      Input::DescribeButtons(pad.pressed));
  }
  game.Tick(pad, true);
  if (trace != nullptr) {
    if (trace_frames) {
      const auto state = Game::InspectGameplay();
      trace->Frame(game.Ticks(), pad, state, Game::InspectGameplayScene(state));
    } else {
      trace->Flush();
    }
    if (trace->Failed()) {
      throw std::runtime_error("detailed gameplay trace failed");
    }
  }
  const bool shown = UpdatePresentedFrame(frame);
  enhancements.Mark(frame);
  if (trace_frames) {
    VS::Core::LogTrace("frame", "end tick; presented={}, image={}x{}", shown,
                       frame.width, frame.height);
  }
  if (shown && frame.native) {
    settings.capture.WriteNative(game.Ticks(), *frame.native);
  } else if (shown) {
    settings.capture.Write(game.Ticks(), frame.pixels, frame.width,
                           frame.height);
  } else {
    settings.capture.WriteClear(game.Ticks());
  }
  return shown;
}

void PresentFrame(Render::Device& gpu, const PresentedFrame& frame,
                  bool shown) {
  if (shown && frame.native) {
    if (auto presented = gpu.PresentNative(*frame.native, frame.aspect);
        !presented) {
      throw std::runtime_error(presented.error());
    }
  } else if (shown) {
    gpu.PresentImage(frame.pixels.data(), frame.width, frame.height,
                     frame.aspect);
  } else {
    gpu.PresentClear({0.0f, 0.0f, 0.0f, 1.0f});
  }
}

int RunGame(const RunSettings& settings, Game::GameplayTrace* trace) {
  ConfigureEffectPathTrace(settings, trace);
  Core::StepFrameCounterTicks(settings.frame_tick_step);
  if (settings.frame_tick_step != 0) {
    Core::LogInfo("boot", "deterministic frame budget: step={}",
                  settings.frame_tick_step);
  }
  VS::Core::LogInfo("boot", "run: tick limit={}, speed={}, scripted presses={}",
                    settings.max_ticks, settings.speed,
                    settings.script.presses.size());

  Platform::App app;
  if (auto r = app.Init({}); !r) {
    ReportStartupFailure("Window initialization failed", r.error(), nullptr);
    return 1;
  }
  Render::Device gpu;
  if (auto r = gpu.Init(app.Window(), settings.gpu_validation); !r) {
    ReportStartupFailure("Graphics initialization failed", r.error(),
                         app.Window());
    return 1;
  }
  const Render::ScopedNativeRenderer native_scope(gpu.Native());
  Render::FieldText field_text(gpu.Native());
  if (trace != nullptr) {
    trace->Event("render.gpu",
                 {{"backend", gpu.BackendName()},
                  {"validation", Render::GpuValidationName(gpu.Validation())}});
  }
  settings.capture.WriteManifest(gpu, settings.arguments);
  Audio::AudioDevice audio(settings.speed == 1);
  if (auto r = audio.Open(); !r) {
    VS::Core::LogWarn("boot", "{} (continuing without audio)", r.error());
  }
  struct MovieScope {
    ~MovieScope() { VS::Movie::Intro::StopLive(); }
  } movie_scope;

  Input::InputSystem input;
  if (settings.devices) {
    LoadInputBindings(input, settings.input_config, trace, app.Window());
  } else {
    input.SetDevicesEnabled(false);
    VS::Core::LogInfo("input", "--scripted: keyboard and gamepad ignored");
  }
  Game::GameApp game({settings.save_directory});
  HostEnhancements enhancements(settings, trace);
  Platform::ProgressWatchdog watchdog(settings.max_ticks != 0);
  Core::FrameClock clock;
  double last = app.NowSeconds();
  PresentedFrame frame;
  std::vector<DebugZoneJump> zone_jumps = settings.zone_jumps;

  const auto handle_event = [&input, &audio](const SDL_Event& event) {
    audio.HandleEvent(event);
    input.HandleEvent(event);
  };
  bool running = true;
  while (running && app.PumpEvents(handle_event)) {
    const double now = app.NowSeconds();
    const u32 ticks = clock.Advance(now - last) * settings.speed;
    last = now;
    bool shown = false;
    for (u32 index = 0; index < ticks && (settings.max_ticks == 0 ||
                                          game.Ticks() < settings.max_ticks);
         ++index) {
      // The PS1 samples the pad every vertical blank. Catch-up and accelerated
      // batches pump events before each tick so a short press or release is
      // sampled on the next tick rather than at the end of the whole batch.
      if (index != 0 && !app.PumpEvents(handle_event)) {
        running = false;
        break;
      }
      shown = RunLogicalTick(game, input, watchdog, settings, zone_jumps,
                             enhancements, trace, frame);
    }
    if (ticks == 0) {
      shown = UpdatePresentedFrame(frame);
      enhancements.Mark(frame);
    }
    PresentFrame(gpu, frame, shown);
    if (settings.max_ticks != 0 && game.Ticks() >= settings.max_ticks) {
      VS::Core::LogInfo("boot", "stopping after {} ticks (--frames)",
                        game.Ticks());
      break;
    }
  }
  if (trace != nullptr) {
    const auto mode = game.CurrentMode();
    trace->Event("host.exit",
                 {{"ticks", game.Ticks()},
                  {"game_finished", game.Finished()},
                  {"mode", mode ? Boot::ModeName(*mode) : "none"}},
                 game.Ticks());
  }
  return 0;
}

int RunDesktop(int argc, char** argv, Game::GameplayTrace* trace) {
  Platform::InstallCrashHandler();
  std::unique_ptr<Content::Disc> disc;
  if (auto disc_path = LocateDisc(argc, argv)) {
    if (auto opened = Content::Disc::Open(*disc_path)) {
      disc = std::move(*opened);
      VS::Core::LogInfo("boot", "disc '{}' ({} entries) from {}", disc->Label(),
                        disc->Files().size(), Platform::PathText(*disc_path));
    } else {
      VS::Core::LogWarn("boot", "{}", opened.error());
    }
  }
  const auto data_root = LocateData(argc, argv);
  if (!data_root) {
    VS::Core::LogError("boot",
                       "no extracted data; run VS.Extract extract <disc> "
                       "Native\\data, or pass --data <dir>");
    if constexpr (!kEnableDetailedGameLogging) {
      SDL_ShowSimpleMessageBox(
          SDL_MESSAGEBOX_ERROR, "Game data not prepared",
          "Open VS.Launcher.exe and press Play to prepare your own game disc.",
          nullptr);
    }
    return 1;
  }
  // The asset catalog (#47) names every file the game reads by id; data
  // prepared before it existed has none.
  auto opened = Content::DataStore::Open(*data_root);
  if (opened) opened = Content::DataStore::Get()->RequireCatalog();
  if (opened) {
    const bool verify_all =
        std::any_of(argv + 1, argv + argc, [](const char* argument) {
          return std::string_view(argument) == "--verify-all";
        });
    opened = Content::DataStore::Get()->RequireConversions(
        verify_all ? Content::SourceVerification::kFull
                   : Content::SourceVerification::kCached);
  }
  if (!opened) {
    VS::Core::LogError("boot", "{}", opened.error());
    if constexpr (!kEnableDetailedGameLogging) {
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Game data unavailable",
                               opened.error().c_str(), nullptr);
    }
    return 1;
  }
  if (trace != nullptr) {
    trace->Event("content.data",
                 {{"data_root", fs::absolute(*data_root).string()}});
  }
  return RunGame(ParseRunSettings(argc, argv), trace);
}

}  // namespace

int main(int argc, char** argv) try {
  if constexpr (!kEnableDetailedGameLogging) {
    Core::SetLogLevel(Core::LogLevel::Off);
    Core::SetConsoleLogLevel(Core::LogLevel::Off);
  }
  std::unique_ptr<Game::GameplayTrace> trace;
  const auto trace_options = Game::ChooseTraceOptions(argc, argv);
  if (trace_options.FramesEnabled() && !kEnableDetailedGameLogging) {
    throw std::runtime_error(
        "frame/player/verification tracing requires detailed logging");
  }
  if (kEnableDetailedGameLogging) {
    const auto directory = Platform::ExecutableDir();
    trace = std::make_unique<Game::GameplayTrace>(
        directory / "game-logs", "desktop", directory / "vs-native.log",
        trace_options);
    const auto source = Game::TraceSourceProvenance(directory);
    Game::WriteTraceManifest(
        trace->Directory(),
        {{"schema", 1},
         {"host", "desktop"},
         {"detailed_logging", true},
         {"verification_log", trace_options.verification_log},
         {"frame_logging", trace->FramesEnabled()},
         {"gpu_validation_requested",
          Render::ChooseGpuValidation(argc, argv, kGpuValidationDefault)},
         {"build", __DATE__ " " __TIME__},
         {"revision", source.at("revision")},
         {"worktree", source.at("worktree")},
         {"source_status", source.at("status")},
         {"arguments", std::vector<std::string>(argv, argv + argc)},
         {"compatibility_log", (directory / "vs-native.log").string()}});
  }
  int result = 1;
  try {
    if (ConfigureLogging(argc, argv, trace.get())) {
      if (trace != nullptr) {
        VS::Core::LogInfo("diagnostics", "detailed logs: {}",
                          trace->Directory().string());
        trace->Event("host.start", {{"detailed_logging", true}});
      }
      result = RunDesktop(argc, argv, trace.get());
    }
  } catch (const std::exception& error) {
    VS::Core::LogError("boot", "{}", error.what());
    if constexpr (!kEnableDetailedGameLogging) {
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Game startup failed",
                               error.what(), nullptr);
    }
    if (trace != nullptr) trace->Event("fatal", {{"message", error.what()}});
  }
  if (trace != nullptr) {
    trace->Event("host.result",
                 {{"exit_code", result}, {"engine_errors", trace->Errors()}});
    if (trace->Failed()) return 1;
  }
  return result;
} catch (const std::exception& error) {
  std::fprintf(stderr, "Cannot initialize game diagnostics: %s\n",
               error.what());
  return 1;
}
