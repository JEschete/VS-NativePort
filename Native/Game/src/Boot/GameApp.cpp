#include "Boot/GameApp.hpp"

#include <memory>
#include <stdexcept>

#include "Audio/AudioDevice.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/CompactFont.hpp"
#include "Content/DataAccess.hpp"
#include "Content/VariableFont.hpp"
#include "Core/FrameClock.hpp"
#include "Core/Log.hpp"
#include "Event/CutsceneLifecycle.hpp"
#include "Event/ScriptProgram.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Input/Controller.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Movie/IntroPlayerLive.hpp"
#include "Platform/Enhancements.hpp"
#include "Platform/GameFiber.hpp"
#include "Render/GameFontLive.hpp"
#include "Save/NativeMenu.hpp"

namespace VS::Game {
namespace {
Content::CompactFont ReadCompactFont() {
  auto font = Content::LoadLiveCompactFont();
  if (!font) throw std::runtime_error(font.error());
  return font->metrics;
}

Content::VariableFontAdvances ReadVariableFont() {
  const auto font = Content::LoadLiveVariableFont();
  if (!font) throw std::runtime_error(font.error());
  return *font;
}
}  // namespace

void SetHostPaused(Core::FrameClock& clock, Audio::AudioDevice& audio,
                   Input::InputSystem& input, bool paused, u64 now_ns) {
  if (clock.Paused() == paused) return;
  if (auto result = audio.SetPaused(paused); !result) {
    throw std::runtime_error(result.error());
  }
  if (paused) {
    input.Suspend();
  } else {
    input.Resume();
    Movie::Intro::ResumeLiveClock();
  }
  clock.SetPaused(paused, now_ns);
  Core::LogInfo("clock", "focus: {}", paused ? "suspended" : "resumed");
}

// The session from boot (vs_main_exec), run on the game fiber.
struct GameApp::Runner {
  Event::BossIntroSkip intro;
  const Content::CompactFont metrics = ReadCompactFont();
  Render::ScopedLiveCompactFont font{metrics};
  const Content::VariableFontAdvances advances = ReadVariableFont();
  Render::ScopedLiveVariableFont variable_font{advances};
  bool wait_for_release = false;
  Platform::GameFiber fiber{&VS::Boot::RunLiveGame};
};

GameApp::GameApp(Services services) : m_services_(services) {
  if (m_services_.save_directory) {
    Save::ConfigureDirectory(*m_services_.save_directory);
  }
  if (const int failed = VS::Content::LoadModuleData(); failed != 0) {
    VS::Core::LogError(
        "boot",
        "{} required module data entries failed; game execution was "
        "not started",
        failed);
    throw std::runtime_error("Required module data initialization failed");
  }
  m_runner_ = std::make_unique<Runner>();
  Boot::SetLiveEnhancedMenu(services.enhanced, services.controls);
}

GameApp::~GameApp() {
  // Unwind the game first: its frames' destructors still use the session.
  m_runner_.reset();
  Field::LiveForgetFileReads();
  Boot::SetLiveEnhancedMenu(false, nullptr);
  Save::ShutdownFileMenus();
  VS::Boot::ResetGameplayInspection();
  Input::ResetLivePadLinks();
}

bool GameApp::Finished() const { return m_runner_->fiber.Finished(); }

std::optional<Boot::Mode> GameApp::CurrentMode() const {
  return VS::Boot::LiveSessionMode();
}

Input::Rumble GameApp::Rumble() const {
  return Finished() ? Input::Rumble{}
                    : Input::LiveRumble(Input::ControllerPort::kFirst);
}

bool GameApp::SkippingBossIntro() const { return m_runner_->intro.Active(); }

void GameApp::Tick(const Input::PadState& pad, bool pad_connected) {
  if (Boot::LiveSessionState().return_to_title_menu) {
    m_runner_->wait_for_release = true;
  }
  if (pad.held == 0) m_runner_->wait_for_release = false;
  Input::SubmitLivePad(Input::ControllerPort::kFirst,
                       m_runner_->wait_for_release ? Input::PadState{} : pad,
                       pad_connected);
  if (!m_runner_->fiber.Resume()) {
    Core::LogInfo("boot", "Game session finished");
  }
  ++m_ticks_;
  auto& intro = m_runner_->intro;
  if (!m_services_.enhanced || !m_services_.controls ||
      m_services_.controls->settings.IsBase("boss-intro-skip") ||
      CurrentMode() != Boot::Mode::kGameplay) {
    intro = {};
    return;
  }
  const auto& vm = Event::LiveScriptVm();
  if (vm.Source() != Event::EventSource::kEventFile ||
      vm.Phase() != Event::PlaybackPhase::kRunning ||
      vm.SkipState() != Event::CutsceneSkip::kNone || vm.MainThreadFinished()) {
    intro = {};
    return;
  }
  const auto source =
      Event::LeaseLiveScriptSource(Event::ScriptRegion::kEventScript);
  if (!source || !source->Program()->dialog.empty()) {
    intro = {};
    return;
  }
  const bool previous = intro.Active();
  intro.Update(vm.EventId(), source->Generation(),
               (pad.pressed & Input::Start) != 0,
               (pad.held & Input::Start) != 0);
  if (!previous && intro.Active()) {
    Core::LogInfo("event", "Skip boss intro {}", vm.EventId());
  }
}

}  // namespace VS::Game
