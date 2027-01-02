#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <future>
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
#include "Battle/HudLayout.hpp"
#include "Boot/GameApp.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/Disc.hpp"
#include "Core/FrameClock.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Log.hpp"
#include "Diagnostics/GameplayTrace.hpp"
#include "Event/EventSceneTransitionLive.hpp"
#include "Field/CameraLive.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Input/Bindings.hpp"
#include "Input/Pad.hpp"
#include "Items/GearShortcuts.hpp"
#include "Movie/IntroPlayerLive.hpp"
#include "Platform/App.hpp"
#include "Platform/CrashHandler.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/Paths.hpp"
#include "Render/Device.hpp"
#include "Render/EffectPathTrace.hpp"
#include "Render/FieldText.hpp"
#include "Render/NativeRenderer.hpp"
#include "Render/RoomDrawLive.hpp"

namespace fs = std::filesystem;
using VS::i32;
using VS::u32;
using VS::u64;
using VS::usize;
namespace Audio = VS::Audio;
namespace Boot = VS::Boot;
namespace Content = VS::Content;
namespace Core = VS::Core;
namespace Field = VS::Field;
namespace Game = VS::Game;
namespace Input = VS::Input;
namespace Items = VS::Items;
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

// Disc inspection is opt-in. A runtime data tree never needs the source image.
std::optional<fs::path> LocateDisc(int argc, char** argv) {
  if (auto opt = Option(argc, argv, "--disc")) {
    return Platform::Utf8Path(*opt);
  }
  if (const char* env = SDL_getenv("VS_DISC")) {
    return Platform::Utf8Path(env);
  }
  return std::nullopt;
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
    const auto* renderer = Render::LiveNativeRenderer();
    if (!renderer) throw std::logic_error("clear capture without a renderer");
    const auto scale = static_cast<i32>(renderer->ResolutionScale());
    const auto width = kClearWidth * scale;
    const auto height = kClearHeight * scale;
    const std::vector<u32> black(static_cast<usize>(width) * height,
                                 kOpaqueBlack);
    Write(tick, black, width, height);
  }

  void WriteNative(u64 tick, Render::NativeTargetHandle target,
                   std::string_view kind = "frame") const {
    if (dir.empty() || !Selects(tick)) return;
    const auto pixels = ReadNativeFrame(target);
    Write(tick, pixels.rgba, static_cast<i32>(pixels.size.width),
          static_cast<i32>(pixels.size.height), kind);
  }

  void Write(u64 tick, const std::vector<u32>& rgba, i32 w, i32 h,
             std::string_view kind = "frame") const {
    if (dir.empty() || !Selects(tick)) {
      return;
    }
    fs::create_directories(dir);
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888,
                              const_cast<u32*>(rgba.data()),
                              w * static_cast<i32>(sizeof(u32))),
        SDL_DestroySurface);
    const fs::path file = dir / std::format("{}_{}.bmp", kind, tick);
    if (!surface || !SDL_SaveBMP(surface.get(), file.string().c_str())) {
      VS::Core::LogError("capture", "{}: {}", file.string(), SDL_GetError());
    } else {
      VS::Core::LogInfo("capture", "{} ({}x{})", file.string(), w, h);
    }
  }
};

Capture ParseCapture(int argc, char** argv) {
  Capture c;
  if (std::any_of(argv + 1, argv + argc, [](const char* argument) {
        return std::string_view(argument) == "--capture-pages";
      })) {
    throw std::invalid_argument(
        "--capture-pages was retired; use --capture for the presented image");
  }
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
  int frame_tick_step = Core::kGameWorkStep;
  bool devices = true;
  bool gpu_validation = false;
  bool enhanced = false;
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
    if (option == "--enhanced") {
      settings.enhanced = true;
      continue;
    }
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
  Render::FieldEffectTrace().ConfigureEffectPathTrace(settings.effect_paths);
  if (settings.effect_paths && trace != nullptr) {
    trace->Event("effect.paths.settings",
                 {{"first", settings.effect_paths->first},
                  {"last", settings.effect_paths->last},
                  {"speed", 1}});
  }
}

void BeginLogicalTick(u64 tick, bool trace_frames) {
  Core::SetLogTick(tick);
  Render::FieldEffectTrace().SetEffectPathTraceTick(tick);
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

using Render::PresentedFrame;

bool UpdatePresentedFrame(PresentedFrame& frame) {
  frame.native.reset();
  frame.vertical_inset = 0;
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
    if (auto* field = Render::LiveFieldText();
        field && field->DisplayedSide() > 0) {
      const auto view = field->DisplayedWindow();
      frame.aspect = view.aspect;
      frame.vertical_inset = view.top * renderer->ResolutionScale();
    }
    frame.native = presentation->target;
    return presentation->enabled;
  }
  frame.pixels.clear();
  frame.width = frame.height = 0;
  return false;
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
  HostEnhancements(const RunSettings& run, Game::GameplayTrace* trace,
                   Render::Device& gpu, Platform::App& app,
                   Render::FieldText& field, Input::InputSystem& input)
      : settings_(kDevelopmentEnhancements, std::span(&kProbeFeature, 1)),
        field_(field),
        input_(input),
        window_(app.Window()),
        preferences_(run.enhancement_config),
        switches_(run.development_switches),
        trace_(trace) {
    if constexpr (kDevelopmentEnhancements) {
      auto attached = settings_.Attach(
          kProbeFeature.id, {"off", "on", "broken"}, probe_.Applier());
      if (!attached) throw std::logic_error(attached.error());
    }
    if (!run.enhanced) return;
    AttachInput();
    AttachCamera();
    AttachGear();
    VS::Battle::LiveHudEditor().Load(
        preferences_ ? preferences_->parent_path() / "hud-layout.json"
                     : fs::path{});
    const auto layout = settings_.Attach(
        "hud-layout", {"off", "on"}, [](std::string_view, std::string_view to) {
          return VS::Battle::LiveHudEditor().Enable(to == "on");
        });
    if (!layout) throw std::logic_error(layout.error());
    for (const auto* id :
         {"control-help", "boss-intro-skip", "data-shortcut", "quick-files"}) {
      const auto option = settings_.Attach(
          id, {"off", "on"}, [](std::string_view, std::string_view) {
            return std::expected<void, std::string>{};
          });
      if (!option) throw std::logic_error(option.error());
    }
    const auto window_mode = settings_.Attach(
        "window-mode", Platform::DisplayModes("window-mode"),
        [&app](std::string_view, std::string_view to) {
          using Mode = Platform::WindowMode;
          return app.SetWindowMode(to == "fullscreen"   ? Mode::kFullscreen
                                   : to == "borderless" ? Mode::kBorderless
                                                        : Mode::kWindowed);
        });
    if (!window_mode) throw std::logic_error(window_mode.error());
    AttachDisplay(gpu);
    const auto interpolation = settings_.Attach(
        "frame-interpolation", Platform::DisplayModes("frame-interpolation"),
        [&field](std::string_view, std::string_view to) {
          return field.SetInterpolation(to == "on");
        });
    if (!interpolation) throw std::logic_error(interpolation.error());
    const auto loading = settings_.Attach(
        "loading-prefetch", {"off", "on"},
        [](std::string_view,
           std::string_view to) -> std::expected<void, std::string> {
          VS::Field::SetLiveRoomPrefetch(to == "on");
          return {};
        });
    if (!loading) throw std::logic_error(loading.error());
    if (!preferences_) return;
    const auto problems =
        Platform::LoadEnhancementPreferences(settings_, *preferences_);
    if (!problems.empty()) {
      controls_.notice = "Check saved settings.";
      protect_preferences_ = true;
    }
    if (trace_ != nullptr) {
      trace_->Event("enhancement.preferences",
                    {{"path", Platform::PathText(*preferences_)},
                     {"problems", problems}});
    }
  }
  HostEnhancements(const HostEnhancements&) = delete;
  HostEnhancements& operator=(const HostEnhancements&) = delete;
  ~HostEnhancements() {
    input_.EnableDevicePrompts(false);
    if (SDL_GetWindowRelativeMouseMode(window_) &&
        !SDL_SetWindowRelativeMouseMode(window_, false)) {
      SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Mouse release: %s", SDL_GetError());
    }
    VS::Battle::LiveHudEditor() = {};
    auto& gear = Items::LiveGear();
    gear.Reset();
    gear.enabled = gear.armor = gear.walk = false;
    VS::Field::LiveCameraControls() = {};
    VS::Field::ResetModernZoom();
    VS::Field::SetLiveRoomPrefetch(false);
    Render::LiveRoomClipState().full_detail = false;
  }

  void ApplyAt(u64 tick) {
    if (bindings_ && bindings_->TakeChange() &&
        !settings_.IsBase("control-remapping")) {
      input_.SetBindings(
          bindings_->Effective(true, !settings_.IsBase("mouse-controls")));
    }
    for (; !switches_.empty() && switches_.front().tick <= tick;
         switches_ = switches_.subspan(1)) {
      Request(switches_.front(), tick);
    }
    for (const auto& change : settings_.ApplyPending()) {
      Report(change, tick);
      if (change.error) {
        controls_.notice = "Could not apply setting.";
        if (change.source == Platform::EnhancementSource::kPreferences) {
          protect_preferences_ = true;
        }
      } else {
        if (change.from != change.to) field_.DiscardMotion();
        if (change.source == Platform::EnhancementSource::kPlayer) Save();
      }
    }
  }

  Platform::EnhancementControls& Controls() { return controls_; }

  bool Pump(Platform::App& app, Render::Device& gpu, Audio::AudioDevice& audio,
            Core::FrameClock& clock, bool devices) {
    if (devices) MouseContext();
    if (!app.PumpEvents([&](const SDL_Event& event) {
          audio.HandleEvent(event);
          input_.HandleEvent(event);
          HandleEvent(event, gpu, devices);
        })) {
      return false;
    }
    if (devices) {
      input_.SetFocused(app.HasInputFocus());
      MouseContext();
      Game::SetHostPaused(clock, audio, input_, input_.ShouldPause(),
                          SDL_GetTicksNS());
      if (clock.Paused()) ResetMeter();
    }
    return true;
  }

  void MouseContext() {
    const bool enabled = !settings_.IsBase("mouse-controls");
    input_.SetMouseContext(enabled ? Boot::LiveMouseContext()
                                   : Input::MouseContext::kOff);
    const bool relative = input_.WantsRelativeMouse();
    if (relative != SDL_GetWindowRelativeMouseMode(window_) &&
        !SDL_SetWindowRelativeMouseMode(window_, relative)) {
      Core::LogWarn("input", "Relative mouse mode: {}", SDL_GetError());
      controls_.notice = "Mouse capture unavailable.";
    }
  }

  void HandleEvent(const SDL_Event& event, Render::Device& gpu, bool devices) {
    if (devices && VS::Battle::LiveHudEditor().Editing()) {
      HudPointer(event, gpu);
    }
    if (event.type != SDL_EVENT_WINDOW_DISPLAY_CHANGED &&
        event.type != SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
      return;
    }
    if (settings_.Mode("frame-pacing") != "vrr") return;
    if (auto result = UpdateVariableLimit(); !result) {
      controls_.notice = "Kept previous VRR cap.";
      Core::LogWarn("enhancement", "{}", result.error());
    }
  }

  void WaitForFrame() {
    if (const auto delay = pacer_.Delay(SDL_GetTicksNS()); delay != 0) {
      SDL_DelayPrecise(delay);
    }
  }

  Render::Presentation Present(Render::Device& gpu, const PresentedFrame& base,
                               bool shown, u64 tick, float fraction,
                               const Capture& capture) {
    PresentedFrame intermediate;
    if (shown && base.native) {
      intermediate.native = field_.Sample(*base.native, fraction);
      intermediate.aspect = base.aspect;
      intermediate.vertical_inset = base.vertical_inset;
    } else {
      field_.DiscardMotion();
    }
    const bool sampled =
        intermediate.native && intermediate.native != base.native;
    const auto notice = input_.ControllerNotice();
    gpu.SetNotice(notice.empty() ? std::string_view(counter_) : notice,
                  notice.empty());
    // Pace completed pictures, not the start of variable-cost game ticks.
    WaitForFrame();
    const auto result = (sampled ? intermediate : base).Present(gpu, shown);
    if (result != Render::Presentation::kTemporarilyUnavailable) {
      Presented(tick, sampled);
      if (sampled && intermediate.native && sampled_tick_ != tick) {
        capture.WriteNative(tick, *intermediate.native, "presented");
        sampled_tick_ = tick;
      }
      if (gpu.NoticeTarget() != Render::NativeTargetHandle::kNone &&
          notice_tick_ != tick) {
        capture.WriteNative(tick, gpu.NoticeTarget(), "notice");
        notice_tick_ = tick;
      }
    } else {
      ResetMeter();
    }
    return result;
  }

  void ResetMeter() {
    meter_ = {};
    counter_.clear();
  }

  void Presented(u64 tick, bool intermediate) {
    if (!trace_ && !show_stats_) return;
    const auto stats = meter_.Record(SDL_GetTicksNS(), intermediate);
    if (!stats) return;
    if (show_stats_) {
      constexpr double kNsPerMs = 1'000'000;
      constexpr double kMsPerSecond = 1000;
      const double elapsed = static_cast<double>(stats->elapsed_ns) / kNsPerMs;
      const double count = static_cast<double>(stats->intervals);
      counter_ = std::format("{:.0f} FPS   {:.1f}MS   MAX {:.1f}   I:{}",
                             count * kMsPerSecond / elapsed, elapsed / count,
                             static_cast<double>(stats->longest_ns) / kNsPerMs,
                             stats->interpolated);
    }
    if (!trace_) return;
    trace_->Event("host.presentation",
                  {{"intervals", stats->intervals},
                   {"interpolated", stats->interpolated},
                   {"elapsed_ns", stats->elapsed_ns},
                   {"longest_ns", stats->longest_ns},
                   {"enhancements", ActiveModes()}},
                  tick);
  }

  void Mark(PresentedFrame& frame) const { probe_.Mark(frame); }

  nlohmann::json ActiveModes() const {
    auto modes = nlohmann::json::object();
    for (const auto& feature : Platform::PhaseTwoEnhancements()) {
      const auto mode = settings_.Mode(feature.id);
      if (!mode.empty()) modes[feature.id] = mode;
    }
    if (!settings_.IsBase(kProbeFeature.id)) {
      modes[kProbeFeature.id] = settings_.Mode(kProbeFeature.id);
    }
    return modes;
  }

 private:
  std::expected<void, std::string> UpdateVariableLimit() {
    const auto display = SDL_GetDisplayForWindow(window_);
    const auto* mode = display ? SDL_GetCurrentDisplayMode(display) : nullptr;
    if (!mode) {
      return std::unexpected(std::string("Display mode: ") + SDL_GetError());
    }
    const auto rate = pacer_.SetVariableLimit(mode->refresh_rate);
    if (!rate) return std::unexpected(rate.error());
    Core::LogInfo("enhancement", "VRR cap {} FPS for {} Hz", *rate,
                  mode->refresh_rate);
    return {};
  }

  fs::path GearFile() const {
    return preferences_ ? preferences_->parent_path() / "gear-shortcuts.json"
                        : fs::path{};
  }

  void AttachGear() {
    auto weapons = settings_.Attach(
        "weapon-shortcut", {"off", "on"},
        [this](std::string_view, std::string_view to) {
          return Items::LiveGear().Configure(GearFile(), to == "on",
                                             settings_.Mode("armor-shortcut"));
        });
    if (!weapons) throw std::logic_error(weapons.error());
    auto armor = settings_.Attach(
        "armor-shortcut", {"off", "on", "walk"},
        [this](std::string_view, std::string_view to) {
          return Items::LiveGear().Configure(
              GearFile(), !settings_.IsBase("weapon-shortcut"), to);
        });
    if (!armor) throw std::logic_error(armor.error());
  }

  void AttachCamera() {
    const auto mode = settings_.Attach(
        "free-look", {"off", "on"}, [](std::string_view, std::string_view to) {
          Field::LiveCameraControls().modern = to == "on";
          Field::ResetModernZoom();
          return std::expected<void, std::string>{};
        });
    if (!mode) throw std::logic_error(mode.error());
    const auto speed = settings_.Attach(
        "camera-speed", {"normal", "fast", "very-fast", "slow"},
        [](std::string_view, std::string_view to) {
          using Speed = Field::CameraSpeed;
          Field::LiveCameraControls().speed = to == "slow"   ? Speed::kSlow
                                              : to == "fast" ? Speed::kFast
                                              : to == "very-fast"
                                                  ? Speed::kVeryFast
                                                  : Speed::kNormal;
          return std::expected<void, std::string>{};
        });
    if (!speed) throw std::logic_error(speed.error());
    const auto invert =
        settings_.Attach("camera-invert", {"off", "y", "x", "both"},
                         [](std::string_view, std::string_view to) {
                           auto& camera = Field::LiveCameraControls();
                           camera.invert_x = to == "x" || to == "both";
                           camera.invert_y = to == "y" || to == "both";
                           return std::expected<void, std::string>{};
                         });
    if (!invert) throw std::logic_error(invert.error());
  }

  void HudPointer(const SDL_Event& event, Render::Device& gpu) {
    auto& editor = VS::Battle::LiveHudEditor();
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        event.type == SDL_EVENT_WINDOW_RESIZED ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
      editor.Release();
      return;
    }
    if (!(SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS)) return;
    if (event.type == SDL_EVENT_MOUSE_WHEEL) {
      const auto y = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED
                         ? -event.wheel.y
                         : event.wheel.y;
      if (y != 0) editor.Resize(y > 0);
      return;
    }
    const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                      event.button.button == SDL_BUTTON_LEFT;
    if (!down && event.type != SDL_EVENT_MOUSE_MOTION) return;
    int width = 0, height = 0;
    if (!SDL_GetWindowSize(window_, &width, &height) || width <= 0 ||
        height <= 0) {
      editor.Release();
      return;
    }
    constexpr u32 kHeight = 240, kMargin = 8;
    const auto picture = field_.DisplayedWindow();
    const Render::NativeRect field{0, kMargin, picture.width,
                                   kHeight - 2 * kMargin};
    const auto view =
        gpu.Native().InterfaceViewport(gpu.Native().PhysicalRect(field));
    const auto physical = gpu.Native().PhysicalRect(
        {0, picture.top, picture.width, picture.height});
    const auto area =
        gpu.LayoutFor({physical.width, physical.height},
                      {static_cast<u32>(width), static_cast<u32>(height)},
                      picture.aspect)
            .destination;
    if (!area.width || !area.height) return;
    const double x = down ? event.button.x : event.motion.x;
    const double y = down ? event.button.y : event.motion.y;
    const auto px =
        static_cast<int>(((x - area.x) * physical.width / area.width - view.x) *
                         field.width / view.width);
    const auto py = static_cast<int>(
        ((y - area.y) * physical.height / area.height + physical.y - view.y) *
        field.height / view.height);
    if (down) {
      editor.Grab(px, py);
    } else {
      editor.Drag(px, py);
    }
  }

  void AttachInput() {
    const auto prompts =
        settings_.Attach("device-prompts", {"off", "on"},
                         [this](std::string_view, std::string_view to) {
                           input_.EnableDevicePrompts(to == "on");
                           return std::expected<void, std::string>{};
                         });
    if (!prompts) throw std::logic_error(prompts.error());
    const auto zone = settings_.Attach(
        "stick-dead-zone", {"off", "10", "15", "20", "25", "30"},
        [this](std::string_view,
               std::string_view to) -> std::expected<void, std::string> {
          const auto percent = to == "off" ? 0 : ParseTick(to);
          if (!percent) return std::unexpected("Unknown stick dead zone");
          return input_.SetStickDeadZone(static_cast<u32>(*percent));
        });
    if (!zone) throw std::logic_error(zone.error());
    const auto background =
        settings_.Attach("background-input", {"off", "on"},
                         [this](std::string_view, std::string_view to) {
                           return input_.AllowBackgroundPad(to == "on");
                         });
    if (!background) throw std::logic_error(background.error());
    const auto notices =
        settings_.Attach("controller-notices", {"off", "on"},
                         [this](std::string_view, std::string_view to) {
                           input_.EnableControllerNotices(to == "on");
                           return std::expected<void, std::string>{};
                         });
    if (!notices) throw std::logic_error(notices.error());
    const auto file = preferences_
                          ? preferences_->parent_path() / "input-custom.json"
                          : fs::path{};
    bindings_.emplace(input_.CurrentBindings(), file);
    controls_.bindings = &*bindings_;
    controls_.input = &input_;
    const auto remap = settings_.Attach(
        "control-remapping", {"off", "on"},
        [this](std::string_view,
               std::string_view to) -> std::expected<void, std::string> {
          auto& profile = *controls_.bindings;
          if (to == "on") {
            if (auto valid = profile.Validate(); !valid) {
              return valid;
            }
          }
          input_.SetBindings(profile.Effective(
              to == "on", !settings_.IsBase("mouse-controls")));
          return {};
        });
    if (!remap) throw std::logic_error(remap.error());
    const auto mouse = settings_.Attach(
        "mouse-controls", {"off", "on"},
        [this](std::string_view,
               std::string_view to) -> std::expected<void, std::string> {
          if (to == "off" && SDL_GetWindowRelativeMouseMode(window_) &&
              !SDL_SetWindowRelativeMouseMode(window_, false)) {
            return std::unexpected(std::string("Release mouse: ") +
                                   SDL_GetError());
          }
          input_.SetMouseContext(Input::MouseContext::kOff);
          Field::ResetModernZoom();
          input_.SetBindings(controls_.bindings->Effective(
              !settings_.IsBase("control-remapping"), to == "on"));
          return {};
        });
    if (!mouse) throw std::logic_error(mouse.error());
  }

  std::expected<void, std::string> SetFieldAspect(std::string_view mode,
                                                  bool fill) {
    using Aspect = Render::FieldAspect;
    if (mode == "16:9") {
      return field_.SetAspect(fill ? Aspect::kFill16x9 : Aspect::k16x9);
    }
    return field_.SetAspect(mode == "16:10"  ? Aspect::k16x10
                            : mode == "21:9" ? Aspect::k21x9
                                             : Aspect::kOriginal);
  }

  void AttachFilters(Render::Device& gpu) {
    const auto text =
        settings_.Attach("hd-text", Platform::DisplayModes("hd-text"),
                         [this, &gpu](std::string_view, std::string_view to) {
                           auto result = gpu.Native().SetHdText(to == "on");
                           if (result) field_.DiscardMotion();
                           return result;
                         });
    if (!text) throw std::logic_error(text.error());
    auto filter = settings_.Attach(
        "image-filtering", Platform::DisplayModes("image-filtering"),
        [&gpu](std::string_view,
               std::string_view to) -> std::expected<void, std::string> {
          gpu.SetImageFilter(to == "off"    ? Render::ImageFilter::kNearest
                             : to == "auto" ? Render::ImageFilter::kAuto
                                            : Render::ImageFilter::kLinear);
          return {};
        });
    if (!filter) throw std::logic_error(filter.error());
    const auto edges = settings_.Attach(
        "edge-smoothing", Platform::DisplayModes("edge-smoothing"),
        [this, &gpu](std::string_view, std::string_view to) {
          auto result = gpu.Native().SetAntialiasing(to == "on");
          if (result) field_.DiscardMotion();
          return result;
        });
    if (!edges) throw std::logic_error(edges.error());
    const auto anisotropy = settings_.Attach(
        "anisotropy", Platform::DisplayModes("anisotropy"),
        [this, &gpu](std::string_view, std::string_view to) {
          auto result = gpu.Native().SetAnisotropy(
              to == "off" ? 0U : static_cast<unsigned>(to.front() - '0'));
          if (result) field_.DiscardMotion();
          return result;
        });
    if (!anisotropy) throw std::logic_error(anisotropy.error());
    const auto crt =
        settings_.Attach("crt", Platform::DisplayModes("crt"),
                         [&gpu](std::string_view, std::string_view to) {
                           return gpu.SetCrt(to == "on");
                         });
    if (!crt) throw std::logic_error(crt.error());
  }

  void AttachDisplay(Render::Device& gpu) {
    AttachFilters(gpu);
    const auto aspect = settings_.Attach(
        "aspect-ratio", Platform::DisplayModes("aspect-ratio"),
        [this](std::string_view, std::string_view to) {
          return SetFieldAspect(to, !settings_.IsBase("field-fit"));
        });
    if (!aspect) throw std::logic_error(aspect.error());
    const auto fit = settings_.Attach(
        "field-fit", Platform::DisplayModes("field-fit"),
        [this](std::string_view, std::string_view to) {
          return SetFieldAspect(settings_.Mode("aspect-ratio"), to == "fill");
        });
    if (!fit) throw std::logic_error(fit.error());
    const auto scenes =
        settings_.Attach("wide-scenes", Platform::DisplayModes("wide-scenes"),
                         [](std::string_view, std::string_view) {
                           return std::expected<void, std::string>{};
                         });
    if (!scenes) throw std::logic_error(scenes.error());
    const auto edges =
        settings_.Attach("scene-edges", Platform::DisplayModes("scene-edges"),
                         [this](std::string_view, std::string_view to) {
                           field_.SetSharpSceneEdges(to == "sharp");
                           return std::expected<void, std::string>{};
                         });
    if (!edges) throw std::logic_error(edges.error());
    const auto loading =
        settings_.Attach("room-loading", Platform::DisplayModes("room-loading"),
                         [this](std::string_view, std::string_view to) {
                           field_.SetBlackRoomLoading(to == "black");
                           return std::expected<void, std::string>{};
                         });
    if (!loading) throw std::logic_error(loading.error());
    const auto stats =
        settings_.Attach("frame-stats", Platform::DisplayModes("frame-stats"),
                         [this](std::string_view, std::string_view to) {
                           show_stats_ = to == "on";
                           return std::expected<void, std::string>{};
                         });
    if (!stats) throw std::logic_error(stats.error());
    auto scale = settings_.Attach(
        "resolution-scale", Platform::DisplayModes("resolution-scale"),
        [&gpu](std::string_view, std::string_view to) {
          const u32 factor =
              to == "off" ? 1U : static_cast<u32>(to.front() - '0');
          return gpu.Native().SetResolutionScale(factor);
        });
    if (!scale) throw std::logic_error(scale.error());
    const auto detail = settings_.Attach(
        "room-detail", Platform::DisplayModes("room-detail"),
        [](std::string_view,
           std::string_view to) -> std::expected<void, std::string> {
          Render::LiveRoomClipState().full_detail = to == "high";
          return {};
        });
    if (!detail) throw std::logic_error(detail.error());
    const auto stability = settings_.Attach(
        "texture-stability", Platform::DisplayModes("texture-stability"),
        [this](std::string_view, std::string_view to) {
          field_.SetTextureStability(to == "on");
          return std::expected<void, std::string>{};
        });
    if (!stability) throw std::logic_error(stability.error());
    auto interface_size = settings_.Attach(
        "interface-scale", Platform::DisplayModes("interface-scale"),
        [&gpu](std::string_view, std::string_view to) {
          return gpu.Native().SetInterfaceScale(
              to == "off"    ? Render::InterfaceScale::kOriginal
              : to == "safe" ? Render::InterfaceScale::kSafe
                             : Render::InterfaceScale::kCompact);
        });
    if (!interface_size) throw std::logic_error(interface_size.error());
    auto sync = settings_.Attach("vsync", Platform::DisplayModes("vsync"),
                                 [&gpu](std::string_view, std::string_view to) {
                                   return gpu.SetVSync(to == "on");
                                 });
    if (!sync) throw std::logic_error(sync.error());
    auto limit = settings_.Attach(
        "frame-pacing", Platform::DisplayModes("frame-pacing"),
        [this](std::string_view,
               std::string_view to) -> std::expected<void, std::string> {
          if (to == "vrr") return UpdateVariableLimit();
          const auto rate = to == "off" ? 0 : ParseTick(to);
          if (!rate) return std::unexpected("Unknown frame limit");
          pacer_.SetLimit(static_cast<u32>(*rate));
          return {};
        });
    if (!limit) throw std::logic_error(limit.error());
  }

  void Save() {
    if (protect_preferences_) {
      controls_.notice = "Check file. Not saved.";
      return;
    }
    controls_.notice = {};
    if (!preferences_) return;
    if (const auto saved =
            Platform::SaveEnhancementPreferences(settings_, *preferences_);
        !saved) {
      controls_.notice = "Changed but not saved.";
      Core::LogWarn("enhancement", "saving preferences: {}", saved.error());
    }
  }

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
      ResetMeter();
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
  Render::FieldText& field_;
  Input::InputSystem& input_;
  std::optional<Input::BindingProfile> bindings_;
  SDL_Window* window_;
  Platform::EnhancementControls controls_{settings_};
  std::optional<fs::path> preferences_;
  bool protect_preferences_ = false;
  Render::FramePacer pacer_;
  Render::PresentationMeter meter_;
  bool show_stats_ = false;
  std::string counter_;
  u64 sampled_tick_ = 0;
  u64 notice_tick_ = 0;
  PresentationProbe probe_;
  std::span<const DevelopmentSwitch> switches_;
  Game::GameplayTrace* trace_ = nullptr;
};

// Reads the player's key and gamepad bindings. A rejected file leaves the
// defaults in force; the player hears why from the log, or from a warning in a
// build without one.
void LoadInputBindings(Input::InputSystem& input, const RunSettings& settings,
                       Game::GameplayTrace* trace, SDL_Window* window) {
  if (!settings.devices) {
    input.SetDevicesEnabled(false);
    VS::Core::LogInfo("input", "--scripted: keyboard and gamepad ignored");
    return;
  }
  const auto& path = settings.input_config;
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
                    PresentedFrame& frame, u64 field_end_ns) {
  watchdog.Pulse(game.Ticks() + 1);
  const bool trace_frames = trace != nullptr && trace->FramesEnabled();
  BeginLogicalTick(game.Ticks() + 1, trace_frames);
  enhancements.ApplyAt(game.Ticks() + 1);
  input.Inject(settings.script.MaskAt(game.Ticks() + 1));
  for (usize index = 0; index < zone_jumps.size(); ++index) {
    zone_jumps[index].Poll(game.Ticks() + 1, settings.capture.dir, index);
  }
  input.RequestRumble(game.Rumble());
  const auto& pad = input.UpdateThrough(field_end_ns);
  if (pad.pressed) {
    VS::Core::LogInfo("input", "pressed {}",
                      Input::DescribeButtons(pad.pressed));
  }
  game.Tick(pad, true);
  if (game.Finished()) return false;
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

void RecordSessionExit(Game::GameplayTrace& trace, const Game::GameApp& game,
                       u64 skipped_presentations) {
  const auto mode = game.CurrentMode();
  trace.Event("host.exit",
              {{"ticks", game.Ticks()},
               {"skipped_presentations", skipped_presentations},
               {"game_finished", game.Finished()},
               {"mode", mode ? Boot::ModeName(*mode) : "none"}},
              game.Ticks());
}

void ConfigureGameRun(const RunSettings& settings, Game::GameplayTrace* trace) {
  ConfigureEffectPathTrace(settings, trace);
  Core::StepFrameCounterTicks(settings.frame_tick_step);
  Core::LogInfo("boot", "deterministic frame budget: step={}",
                settings.frame_tick_step);
  VS::Core::LogInfo("boot", "run: tick limit={}, speed={}, scripted presses={}",
                    settings.max_ticks, settings.speed,
                    settings.script.presses.size());
}

bool OpenDisplay(Platform::App& app, Render::Device& gpu,
                 const RunSettings& settings, Game::GameplayTrace* trace) {
  if (auto r = app.Init({}); !r) {
    ReportStartupFailure("Window initialization failed", r.error(), nullptr);
    return false;
  }
  if (auto r = gpu.Init(app.Window(), settings.gpu_validation); !r) {
    ReportStartupFailure("Graphics initialization failed", r.error(),
                         app.Window());
    return false;
  }
  if (trace != nullptr) {
    trace->Event("render.gpu",
                 {{"backend", gpu.BackendName()},
                  {"validation", Render::GpuValidationName(gpu.Validation())}});
  }
  settings.capture.WriteManifest(gpu, settings.arguments);
  return true;
}

int RunGame(const RunSettings& settings, HostEnhancements& enhancements,
            Game::GameplayTrace* trace, Platform::App& app, Render::Device& gpu,
            Render::FieldText& field_text, Input::InputSystem& input) {
  ConfigureGameRun(settings, trace);
  Audio::AudioDevice audio(settings.speed == 1);
  if (auto r = audio.Open(); !r) {
    VS::Core::LogWarn("boot", "{} (continuing without audio)", r.error());
  }
  struct MovieScope {
    ~MovieScope() { VS::Movie::Intro::StopLive(); }
  } movie_scope;

  Game::GameApp game({.save_directory = settings.save_directory,
                      .enhanced = settings.enhanced,
                      .controls = &enhancements.Controls()});
  Platform::ProgressWatchdog watchdog(settings.max_ticks != 0);
  Core::FrameClock clock(SDL_GetTicksNS());
  PresentedFrame frame;
  bool shown = false;
  u64 skipped_presentations = 0;
  std::vector<DebugZoneJump> zone_jumps = settings.zone_jumps;

  const auto pump = [&] {
    return enhancements.Pump(app, gpu, audio, clock, settings.devices);
  };
  bool running = true;
  while (running) {
    if (!pump()) break;
    if (clock.Paused()) {
      field_text.DiscardMotion();
      watchdog.Pulse(game.Ticks());
      SDL_Delay(Platform::App::kInactivePollMs);
      continue;
    }
    const bool skipping = game.SkippingBossIntro();
    if (auto result = audio.SetSkipping(skipping); !result) {
      throw std::runtime_error(result.error());
    }
    const u32 fields = clock.AdvanceTo(SDL_GetTicksNS());
    if (fields == Core::FrameClock::kDefaultCatchUpTicks) {
      field_text.DiscardMotion();
    }
    // During an intro skip, execute every tick without display pacing.
    // Recheck the event after each tick so combat never runs accelerated.
    const u32 ticks = skipping ? 1U : fields * settings.speed;
    for (u32 index = 0; index < ticks && (settings.max_ticks == 0 ||
                                          game.Ticks() < settings.max_ticks);
         ++index) {
      // The PS1 samples the pad every vertical blank. Catch-up and accelerated
      // batches pump events before each tick so a short press or release is
      // sampled on the next tick rather than at the end of the whole batch.
      if (index != 0) {
        running = pump();
        if (!running || clock.Paused()) break;
      }
      const u32 remaining = (ticks - index - 1) / settings.speed;
      shown = RunLogicalTick(game, input, watchdog, settings, zone_jumps,
                             enhancements, trace, frame,
                             clock.FieldBoundary(remaining));
      if (game.Finished() || game.SkippingBossIntro()) break;
    }
    if (!running || game.Finished()) break;
    if (clock.Paused()) continue;
    if (game.SkippingBossIntro() &&
        (!settings.max_ticks || game.Ticks() < settings.max_ticks)) {
      if (!skipping) {
        field_text.DiscardMotion();
        enhancements.ResetMeter();
        Render::RequirePresentation(gpu.PresentClear({}));
      }
      continue;
    }
    if (enhancements.Present(gpu, frame, shown, game.Ticks(),
                             clock.FieldFraction(), settings.capture) ==
        Render::Presentation::kTemporarilyUnavailable) {
      ++skipped_presentations;
      SDL_Delay(Platform::App::kInactivePollMs);
    }
    if (settings.max_ticks != 0 && game.Ticks() >= settings.max_ticks) {
      VS::Core::LogInfo("boot", "stopping after {} ticks (--frames)",
                        game.Ticks());
      break;
    }
  }
  if (trace != nullptr) RecordSessionExit(*trace, game, skipped_presentations);
  return 0;
}

void RecordSessionStart(Game::GameplayTrace& trace,
                        const Game::TraceOptions& options,
                        const RunSettings& settings,
                        const HostEnhancements& enhancements) {
  const auto directory = Platform::ExecutableDir();
  const auto source = Game::TraceSourceProvenance(directory);
  const auto preset = settings.enhanced ? "enhanced" : "vanilla";
  const auto modes = enhancements.ActiveModes();
  Game::WriteTraceManifest(
      trace.Directory(),
      {{"schema", 1},
       {"host", "desktop"},
       {"detailed_logging", true},
       {"verification_log", options.verification_log},
       {"frame_logging", trace.FramesEnabled()},
       {"gpu_validation_requested", settings.gpu_validation},
       {"preset", preset},
       {"enhancements", modes},
       {"build", __DATE__ " " __TIME__},
       {"revision", source.at("revision")},
       {"worktree", source.at("worktree")},
       {"source_status", source.at("status")},
       {"arguments", settings.arguments},
       {"compatibility_log", (directory / "vs-native.log").string()}});
  Core::LogInfo("diagnostics", "detailed logs: {}", trace.Directory().string());
  Core::LogInfo("enhancement", "preset={} enhancements={}", preset,
                modes.dump());
  trace.Event("host.start", {{"detailed_logging", true},
                             {"preset", preset},
                             {"enhancements", modes}});
}

std::expected<void, std::string> OpenGameData(const fs::path& root,
                                              bool verify_all) {
  auto opened = Content::DataStore::Open(root);
  if (opened) opened = Content::DataStore::Get()->RequireCatalog();
  if (opened) {
    opened = Content::DataStore::Get()->RequireConversions(
        verify_all ? Content::SourceVerification::kFull
                   : Content::SourceVerification::kCached);
  }
  return opened;
}

// Only the worker touches the data store until get() joins it. SDL event
// handling stays on the video thread; no game tick elapses during setup.
std::expected<bool, std::string> PrepareGameData(
    const fs::path& root, bool verify_all, Platform::App& app,
    Render::Device& gpu, Input::InputSystem& input,
    HostEnhancements& enhancements, Game::GameplayTrace* trace) {
  const std::string title = SDL_GetWindowTitle(app.Window());
  if (!SDL_SetWindowTitle(app.Window(),
                          "Vagrant Story - Preparing game data...")) {
    return std::unexpected(SDL_GetError());
  }
  if (auto clear = gpu.PresentClear({}); !clear) {
    return std::unexpected(clear.error());
  }
  input.Suspend();
  auto ready = std::async(std::launch::async, OpenGameData, root, verify_all);
  constexpr auto kPoll = std::chrono::milliseconds(16);
  bool running = true;
  u64 last = SDL_GetTicks();
  u64 longest = 0;
  do {
    const auto now = SDL_GetTicks();
    longest = std::max(longest, now - last);
    last = now;
    if (!app.PumpEvents([&](const SDL_Event& event) {
          input.HandleEvent(event);
          enhancements.HandleEvent(event, gpu, false);
        }) &&
        running) {
      running = false;
      if (!SDL_HideWindow(app.Window())) {
        Core::LogWarn("boot", "{}", SDL_GetError());
      }
    }
  } while (ready.wait_for(kPoll) != std::future_status::ready);
  const auto result = ready.get();
  if (trace) {
    trace->Event("boot.prepare",
                 {{"max_pump_gap_ms", longest}, {"closed", !running}});
  }
  if (!running) {
    if (!result) Core::LogError("boot", "{}", result.error());
    return false;
  }
  if (!result) return std::unexpected(result.error());
  if (!SDL_SetWindowTitle(app.Window(), title.c_str())) {
    return std::unexpected(SDL_GetError());
  }
  input.SetFocused(app.HasInputFocus());
  input.Resume();
  return true;
}

int RunDesktop(int argc, char** argv, Game::GameplayTrace* trace,
               const Game::TraceOptions& options) {
  Platform::InstallCrashHandler();
  const auto settings = ParseRunSettings(argc, argv);
  Platform::App app;
  Render::Device gpu;
  if (!OpenDisplay(app, gpu, settings, trace)) return 1;
  const Render::ScopedNativeRenderer native_scope(gpu.Native());
  Render::FieldText field_text(gpu.Native());
  Input::InputSystem input;
  LoadInputBindings(input, settings, trace, app.Window());
  HostEnhancements enhancements(settings, trace, gpu, app, field_text, input);
  enhancements.ApplyAt(0);
  if (trace != nullptr) {
    RecordSessionStart(*trace, options, settings, enhancements);
  }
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
#ifdef _WIN32
    VS::Core::LogError("boot",
                       "no extracted data; run VS.Extract extract <disc> "
                       "Native\\data, or pass --data <dir>");
    if constexpr (!kEnableDetailedGameLogging) {
      SDL_ShowSimpleMessageBox(
          SDL_MESSAGEBOX_ERROR, "Game data not prepared",
          "Open VS.Launcher.exe and press Play to prepare your own game disc.",
          nullptr);
    }
#else
    ReportStartupFailure(
        "Game data not prepared",
        "Run VS.Extract pipeline <disc.cue> <stage> <data> with your own "
        "disc, then start VS.Desktop with --data <data>.",
        app.Window());
#endif
    return 1;
  }
  const bool verify_all =
      std::any_of(argv + 1, argv + argc, [](const char* argument) {
        return std::string_view(argument) == "--verify-all";
      });
  const auto opened = PrepareGameData(*data_root, verify_all, app, gpu, input,
                                      enhancements, trace);
  if (!opened) {
    ReportStartupFailure("Game data unavailable", opened.error(), app.Window());
    return 1;
  }
  if (!*opened) return 0;
  if (trace != nullptr) {
    trace->Event("content.data",
                 {{"data_root", Platform::PathText(fs::absolute(*data_root))}});
  }
  return RunGame(settings, enhancements, trace, app, gpu, field_text, input);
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
  }
  int result = 1;
  try {
    if (ConfigureLogging(argc, argv, trace.get())) {
      result = RunDesktop(argc, argv, trace.get(), trace_options);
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
