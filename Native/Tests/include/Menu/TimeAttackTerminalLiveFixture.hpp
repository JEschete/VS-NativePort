#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttack.hpp"
#include "Menu/Results/TimeAttackTerminal.hpp"
#include "Menu/Results/TimeAttackTerminalLive.hpp"
#include "Render/FramebufferEffects.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"

namespace time_attack_terminal_live_tests {
namespace results = VS::Menu::Results;
namespace content = VS::Content;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
namespace render = VS::Render;
using Asset = results::TimeAttackAsset;

inline constexpr std::size_t kPaletteBytes = 512;
inline constexpr std::size_t kImageBytes = std::size_t{64} * 256 * 2;
inline constexpr std::size_t kBlockHeader = 12;
inline constexpr std::size_t kImageBlock = 8 + kBlockHeader + kPaletteBytes;

inline int Initialize(results::ResultsScreen& screen, Asset asset) {
  return asset == Asset::kResults
             ? results::LiveInitializeTimeAttackResultsFor(screen)
             : results::LiveInitializeTimeAttackStartFor(screen);
}

inline void PutWord(std::span<std::byte> bytes, std::size_t offset,
                    std::uint32_t word) {
  std::memcpy(bytes.subspan(offset, sizeof(word)).data(), &word, sizeof(word));
}

inline std::uint32_t Word(std::span<const std::byte> bytes,
                          std::size_t offset) {
  std::uint32_t word = 0;
  std::memcpy(&word, bytes.subspan(offset, sizeof(word)).data(), sizeof(word));
  return word;
}

inline void PutTim(std::span<std::byte> bytes) {
  PutWord(bytes, 0, 0x10);
  PutWord(bytes, 4, 8);
  PutWord(bytes, 8, kBlockHeader + kPaletteBytes);
  PutWord(bytes, 12, 0);
  PutWord(bytes, 16, 0x00010100);
  std::ranges::fill(bytes.subspan(20, kPaletteBytes), std::byte{0x7F});
  PutWord(bytes, kImageBlock, kBlockHeader + kImageBytes);
  PutWord(bytes, kImageBlock + 4, 0);
  PutWord(bytes, kImageBlock + 8, 0x01000040);
}

inline VS::Content::DiscQueueSlot& RequestFor(Asset asset) {
  const auto file = asset == Asset::kResults ? results::DisFile::kTime
                                             : results::DisFile::kAttack;
  for (auto& request : VS::Content::discRequestSlots) {
    if (content::LiveDiscRequestGeneration(&request) != 0 &&
        request.file.lba == results::DiscFileFor(file).lba) {
      return request;
    }
  }
  FAIL("time-attack did not allocate its texture request");
  return VS::Content::discRequestSlots[0];
}

inline std::span<std::byte> InjectLoaded(Asset asset) {
  auto& request = RequestFor(asset);
  const auto capacity = memory::LivePayloadCapacity(request.destination);
  if (!capacity.has_value()) {
    FAIL("texture destination is not owned by the real heap");
    return {};
  }
  std::span bytes(static_cast<std::byte*>(request.destination), *capacity);
  const auto count = asset == Asset::kStart ? results::kTimeAttackStartTims : 1;
  for (std::size_t index = 0; index < count; ++index) {
    PutTim(bytes.subspan(index * results::kGameClearTimStride,
                         results::kGameClearTimStride));
  }
  // Controlled completion of the real request, not physical disc I/O.
  REQUIRE(request.state == VS::Content::DiscRequestState::kEnqueued);
  REQUIRE(VS::Content::discRequestCounts.waiting > 0);
  request.state = VS::Content::DiscRequestState::kLoaded;
  --VS::Content::discRequestCounts.waiting;
  return bytes;
}

inline void RestoreEffectSettings(
    const render::FramebufferEffectSettings& settings) {
  const VS::Render::FramebufferEffectTranslation scale{settings.scale.x,
                                                       settings.scale.y, 0, 0};
  const VS::Render::FramebufferEffectTranslation offset{
      settings.offset.x, settings.offset.y, 0, 0};
  const VS::Core::Math::CVECTOR tint{settings.tint.red, settings.tint.green,
                                     settings.tint.blue, 0};
  render::SetLiveFramebufferEffectRotation(settings.roll);
  render::SetLiveFramebufferEffectScale(&scale);
  render::SetLiveFramebufferEffectOffset(&offset);
  render::SetLiveFramebufferEffectTint(&tint);
  render::SetLiveFramebufferEffectBlendMode(settings.blend_mode);
  render::SetLiveFramebufferEffectDepth(settings.depth);
  render::SetLiveFramebufferPreviousFrame(settings.uses_previous_frame);
}

// Adds time-attack ownership to the shared genuine-service fixture. Owners and
// deferred Render packets must be quiesced before discarding their heap.
class TimeAttackFixture : public game_clear_live_tests::Fixture {
 private:
  game_clear_live_tests::SavedGlobals<VS::State::tickSpeed> saved_;
  render::FramebufferEffectSettings saved_effect_ =
      render::LiveFramebufferEffect().settings;

 public:
  TimeAttackFixture() {
    REQUIRE(fw::LiveResultsScreen() == nullptr);
    REQUIRE_FALSE(render::HasLiveFramebufferEffectPackets());
    REQUIRE(render::LiveFramebufferEffect().phase ==
            render::FramebufferEffectPhase::kOff);
  }
  ~TimeAttackFixture() {
    CHECK(results::CleanupLiveTimeAttackOwnedState(screen.resources));
    DrainEffect();
    CHECK_FALSE(render::HasLiveFramebufferEffectPackets());
    RestoreEffectSettings(saved_effect_);
  }
  TimeAttackFixture(const TimeAttackFixture&) = delete;
  TimeAttackFixture& operator=(const TimeAttackFixture&) = delete;

  void DrainEffect() {
    render::SetLiveFramebufferEffectEnabled(0);
    BeginFrame();
    render::DrawLiveFramebufferEffect(
        VS::Render::FrameScratchpad().ordering_table);
    BeginFrame();
    render::DrawLiveFramebufferEffect(
        VS::Render::FrameScratchpad().ordering_table);
  }

  void LoadThroughTextures(Asset asset) {
    REQUIRE(Initialize(screen, asset) == 0);
    static_cast<void>(InjectLoaded(asset));
    REQUIRE(Initialize(screen, asset) == 0);
    REQUIRE(VS::Battle::submenuState == 2);
  }
};
using Fixture = TimeAttackFixture;

// Ends the framework's screens however the test leaves them.
struct ScreensTeardown {
  ScreensTeardown() = default;
  ~ScreensTeardown() { fw::DestroyLiveMenuScreens(); }
  ScreensTeardown(const ScreensTeardown&) = delete;
  ScreensTeardown& operator=(const ScreensTeardown&) = delete;
};

// The framework's results screen, run frame by frame through the production
// submenu dispatch with vs_menuF_exec's caller byte. The fixture's own screen
// stays idle; production cleanup reaches only the framework's.
class OwnedResultsFixture : public TimeAttackFixture {
 private:
  menu_session_tests::SavedMenuState saved_states_;
  ScreensTeardown teardown_;

 public:
  static constexpr int kResultsScreen = 15;
  std::uint8_t phase = 1;

  explicit OwnedResultsFixture(results::ResultsPresentation presentation) {
    VS::State::stateFlags.menu_f_submenu =
        static_cast<std::uint8_t>(presentation);
  }

  int Frame() {
    fw::SessionState().submenu_states[kResultsScreen] =
        static_cast<char>(phase);
    const int result = fw::RunLiveSubmenu(
        static_cast<int>(fw::Submenu::kResults), kResultsScreen);
    phase = static_cast<std::uint8_t>(
        fw::SessionState().submenu_states[kResultsScreen]);
    return result;
  }

  static results::ResultsScreen& Owned() {
    auto* const owned = fw::LiveResultsScreen();
    if (owned == nullptr) {
      throw std::runtime_error("framework results screen was not entered");
    }
    return *owned;
  }

  // Starts the presentation's texture read through the framework's screen.
  results::ResultsScreen& Begin() {
    REQUIRE(Frame() == 0);
    REQUIRE(phase == 1);
    REQUIRE(VS::Battle::submenuState == 1);
    return Owned();
  }
};
}  // namespace time_attack_terminal_live_tests
