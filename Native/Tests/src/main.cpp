#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include "Content/DataStore.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Platform/CrashHandler.hpp"
#include "Render/DepthCueLive.hpp"
#include "Render/FrameProjection.hpp"

namespace {
char runningTest[256];
bool bridgeCallsInOwnedFrames = false;

// A production abort() (a missing catalog, for example) ends the process
// without a Catch2 report, so name the test case that was running.
void ReportAbortedTest(int) {
  std::fputs("\nVS.Tests aborted while running: ", stderr);
  std::fputs(runningTest, stderr);
  std::fputs("\n", stderr);
  VS::Platform::LogCallStack(runningTest);
  std::_Exit(134);
}

// Every test case starts without a data store and restores whatever it left
// behind, so a test that needs a catalog must publish its own instead of
// depending on the store an earlier test happened to leave active.
class DataStoreIsolation final : public Catch::EventListenerBase {
 public:
  explicit DataStoreIsolation(const Catch::IConfig* config)
      : Catch::EventListenerBase(config) {
#ifdef _WIN32
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportHook([](int report_type, char*, int*) {
      if (report_type == _CRT_ASSERT) {
        VS::Platform::LogCallStack(runningTest);
      }
      return 0;
    });
#endif
    std::signal(SIGABRT, ReportAbortedTest);
  }
  void testCaseStarting(const Catch::TestCaseInfo& info) override {
    std::snprintf(runningTest, sizeof(runningTest), "%s", info.name.c_str());
    guard_.emplace();
  }
  void testCaseEnded(const Catch::TestCaseStats&) override { guard_.reset(); }

 private:
  std::optional<VS::Content::DataStore::ScopedOverride> guard_;
};

// The owned screens act on their own contexts, so no test case may leave a
// menu frame or submenu run having entered a context-free Live entry; such a
// case is named and fails the run.
class OwnedFrameBridgeCheck final : public Catch::EventListenerBase {
 public:
  using Catch::EventListenerBase::EventListenerBase;

  void testCaseStarting(const Catch::TestCaseInfo&) override {
    before_ = VS::Menu::Framework::LiveBridgeCallsInOwnedFrames();
  }
  void testCaseEnded(const Catch::TestCaseStats& stats) override {
    if (VS::Menu::Framework::LiveBridgeCallsInOwnedFrames() == before_) {
      return;
    }
    std::fprintf(stderr,
                 "\nA menu frame entered a context-free Live entry in: %s\n",
                 stats.testInfo->name.c_str());
    bridgeCallsInOwnedFrames = true;
  }

 private:
  std::uint64_t before_ = 0;
};

// Every run through a test case starts with the default frame projection and a
// black far colour, so no test draws with the state an earlier test left.
class FrameProjectionIsolation final : public Catch::EventListenerBase {
 public:
  using Catch::EventListenerBase::EventListenerBase;

  void testCasePartialStarting(const Catch::TestCaseInfo&,
                               std::uint64_t) override {
    VS::Render::LiveFrameProjection() = {};
    VS::Render::LiveFarColor() = {};
  }
};
}  // namespace

// NOLINTNEXTLINE(bugprone-throwing-static-initialization): Catch2 registrar.
CATCH_REGISTER_LISTENER(DataStoreIsolation)
// NOLINTNEXTLINE(bugprone-throwing-static-initialization): Catch2 registrar.
CATCH_REGISTER_LISTENER(OwnedFrameBridgeCheck)
// NOLINTNEXTLINE(bugprone-throwing-static-initialization): Catch2 registrar.
CATCH_REGISTER_LISTENER(FrameProjectionIsolation)

int main(int argc, char** argv) {
  const int result = Catch::Session().run(argc, argv);
  return result == 0 && bridgeCallsInOwnedFrames ? 1 : result;
}
