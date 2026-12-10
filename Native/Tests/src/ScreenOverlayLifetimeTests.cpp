#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/CdDriveLive.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Overlays.hpp"
#include "Effects/ScreenDistortion/RadialWarp.hpp"
#include "Effects/ScreenDistortion/ScreenOverlayLifetime.hpp"
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Legacy/Psx.hpp"

using VS::Content::disc::Locate;

namespace {
namespace sd = VS::Effects::ScreenDistortion;

// Records every port call in order as text.
class RecordingLoader final : public sd::ScreenOverlayLoader {
 public:
  void AcquireWorkspace(int owner_tag) override {
    calls.push_back("acquire " + std::to_string(owner_tag));
  }
  void ReleaseWorkspace(int owner_tag) override {
    calls.push_back("release workspace " + std::to_string(owner_tag));
  }
  VS::Content::DiscQueueSlot* AllocateOverlayRead() override {
    calls.emplace_back("allocate");
    return refuse ? nullptr : &queued;
  }
  void EnqueueOverlayRead(VS::Content::DiscQueueSlot* read) override {
    calls.emplace_back(read == &queued ? "enqueue queued" : "enqueue other");
  }
  VS::Content::DiscQueueSlot* CompleteRefusedOverlayRead() override {
    calls.emplace_back("complete refused");
    return &fallback;
  }
  bool OverlayReadLoaded(const VS::Content::DiscQueueSlot* read) override {
    calls.emplace_back(read == &queued ? "poll queued" : "poll other");
    return loaded;
  }
  void ReleaseOverlayRead(VS::Content::DiscQueueSlot* read) override {
    calls.emplace_back(read == &queued ? "release queued" : "release other");
  }
  void WaitForOverlayReady() override { calls.emplace_back("wait"); }

  bool refuse = false;
  bool loaded = false;
  VS::Content::DiscQueueSlot queued{};
  VS::Content::DiscQueueSlot fallback{};
  std::vector<std::string> calls;
};

class RecordingPainter final : public sd::ScreenOverlayPainter {
 public:
  void WarpPolygons(sd::RadialWarpSettings settings) override {
    calls.push_back("warp " + std::to_string(settings.scale) + " " +
                    std::to_string(settings.growth));
  }
  void DrawFeedbackTiles(std::uint16_t feedback_layer) override {
    calls.push_back("tiles " + std::to_string(feedback_layer));
  }
  void DrawVignette() override { calls.emplace_back("vignette"); }

  std::vector<std::string> calls;
};

class RecordingPages final : public sd::FeedbackTexturePages {
 public:
  void Reserve(const sd::TexturePageLease& /*lease*/) override { ++reserved; }
  void Retire(const sd::TexturePageLease& lease) override {
    feedback_lease = lease.first_page == 0x1B && lease.page_count == 5 &&
                     lease.owner_tag == 6;
    ++retired;
  }

  int reserved = 0;
  int retired = 0;
  bool feedback_lease = false;
};

using Calls = std::vector<std::string>;

sd::ScreenOverlayLifetime Attached() {
  sd::ScreenOverlayLifetime lifetime;
  sd::ResetScreenOverlay(lifetime);
  lifetime.attached = true;
  return lifetime;
}
}  // namespace

TEST_CASE("Screen overlay reset detaches and restores the neutral warp",
          "[screen-overlay-lifetime]") {
  VS::Content::DiscQueueSlot read{};
  sd::ScreenOverlayLifetime lifetime{
      .attached = true,
      .loading = 1,
      .controls = {.feedback_pages_reserved = 1,
                   .feedback_layer = 9,
                   .radial_warp = {.scale = 7, .growth = -3},
                   .vignette_enabled = 5},
      .read = &read};
  sd::ResetScreenOverlay(lifetime);
  CHECK_FALSE(lifetime.attached);
  CHECK(lifetime.loading == 0);
  CHECK(lifetime.controls.feedback_pages_reserved == 0);
  CHECK(lifetime.controls.feedback_layer == 0);
  CHECK(lifetime.controls.radial_warp.scale == 0x1000);
  CHECK(lifetime.controls.radial_warp.growth == 0);
  CHECK(lifetime.controls.vignette_enabled == 0);
  CHECK(lifetime.read == nullptr);
}

TEST_CASE("Screen overlay load queues the SCREFF2 read and marks loading",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  sd::ScreenOverlayLifetime lifetime = Attached();
  sd::LoadScreenOverlay(lifetime, 0x100, loader);
  CHECK(lifetime.loading == 1);
  CHECK(lifetime.read == &loader.queued);
  CHECK(loader.calls == Calls{"allocate", "enqueue queued"});
}

TEST_CASE("Screen overlay load completes a refused disc request at once",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  loader.refuse = true;
  sd::ScreenOverlayLifetime lifetime = Attached();
  sd::LoadScreenOverlay(lifetime, -1, loader);
  CHECK(lifetime.loading == 1);
  CHECK(lifetime.read == &loader.fallback);
  CHECK(loader.calls == Calls{"allocate", "complete refused"});
  loader.calls.clear();
  loader.loaded = true;
  sd::LoadScreenOverlay(lifetime, 0, loader);
  CHECK(lifetime.loading == 0);
  CHECK(loader.calls == Calls{"poll other", "release other", "wait"});
}

TEST_CASE("Screen overlay load poll waits for the read to land",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  sd::ScreenOverlayLifetime lifetime = Attached();
  lifetime.loading = 1;
  lifetime.read = &loader.queued;
  sd::LoadScreenOverlay(lifetime, 0, loader);
  CHECK(lifetime.loading == 1);
  CHECK(loader.calls == Calls{"poll queued"});
  loader.calls.clear();
  loader.loaded = true;
  sd::LoadScreenOverlay(lifetime, 0, loader);
  CHECK(lifetime.loading == 0);
  // The released request stays recorded, as in the original.
  CHECK(lifetime.read == &loader.queued);
  CHECK(loader.calls == Calls{"poll queued", "release queued", "wait"});
}

TEST_CASE("Screen overlay draw polls while loading and draws nothing",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  RecordingPainter painter;
  sd::ScreenOverlayLifetime lifetime = Attached();
  lifetime.loading = 2;
  lifetime.read = &loader.queued;
  lifetime.controls = {.feedback_layer = 4,
                       .radial_warp = {.scale = 1, .growth = 1},
                       .vignette_enabled = 1};
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(loader.calls == Calls{"poll queued"});
  CHECK(painter.calls.empty());
  loader.loaded = true;
  loader.calls.clear();
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(lifetime.loading == 0);
  CHECK(loader.calls == Calls{"poll queued", "release queued", "wait"});
  CHECK(painter.calls.empty());
}

TEST_CASE("Screen overlay draw selects the warp tiles and vignette in order",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  RecordingPainter painter;
  sd::ScreenOverlayLifetime lifetime = Attached();
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(painter.calls.empty());

  lifetime.controls.radial_warp.growth = -1;
  lifetime.controls.feedback_layer = 0x8000;
  lifetime.controls.vignette_enabled = -0x10000;
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(painter.calls == Calls{"warp 4096 -1", "tiles 32768", "vignette"});

  painter.calls.clear();
  lifetime.controls = {.radial_warp = {.scale = 0x1001}};
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(painter.calls == Calls{"warp 4097 0"});

  painter.calls.clear();
  lifetime.attached = false;
  lifetime.loading = 1;
  sd::DrawScreenOverlay(lifetime, loader, painter);
  CHECK(painter.calls.empty());
  CHECK(loader.calls.empty());
}

TEST_CASE("Screen overlay acquire attaches once and starts the read",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  sd::ScreenOverlayLifetime lifetime;
  sd::ResetScreenOverlay(lifetime);
  lifetime.controls.vignette_enabled = 3;
  sd::AcquireScreenOverlay(lifetime, loader);
  CHECK(lifetime.attached);
  CHECK(lifetime.loading == 1);
  CHECK(lifetime.read == &loader.queued);
  CHECK(lifetime.controls.vignette_enabled == 3);
  CHECK(loader.calls == Calls{"acquire 6", "allocate", "enqueue queued"});
  loader.calls.clear();
  lifetime.loading = 0;
  sd::AcquireScreenOverlay(lifetime, loader);
  CHECK(lifetime.loading == 0);
  CHECK(loader.calls.empty());
}

namespace {
void CheckReleasedLifetime(const sd::ScreenOverlayLifetime& released) {
  CHECK_FALSE(released.attached);
  CHECK(released.loading == 0);
  CHECK(released.read == nullptr);
  CHECK(released.controls.radial_warp.scale == 0x1000);
  CHECK(released.controls.feedback_layer == 0);
}
}  // namespace

TEST_CASE("Screen overlay release retires pages only for reservation byte one",
          "[screen-overlay-lifetime]") {
  for (const std::uint8_t reserved : {std::uint8_t{0}, std::uint8_t{1},
                                      std::uint8_t{2}, std::uint8_t{0xFF}}) {
    RecordingLoader loader;
    RecordingPages pages;
    sd::ScreenOverlayLifetime lifetime = Attached();
    lifetime.loading = 1;
    lifetime.read = &loader.queued;
    lifetime.controls = {.feedback_pages_reserved = reserved,
                         .feedback_layer = 6,
                         .radial_warp = {.scale = 3, .growth = 4},
                         .vignette_enabled = 1};
    sd::ReleaseScreenOverlay(lifetime, loader, pages);
    CHECK(loader.calls == Calls{"release workspace 6"});
    CHECK(pages.retired == (reserved == 1 ? 1 : 0));
    CHECK(pages.feedback_lease == (reserved == 1));
    CHECK(pages.reserved == 0);
    CheckReleasedLifetime(lifetime);
  }
}

TEST_CASE("Screen overlay release ignores a detached controller",
          "[screen-overlay-lifetime]") {
  RecordingLoader loader;
  RecordingPages pages;
  sd::ScreenOverlayLifetime detached;
  detached.controls.feedback_pages_reserved = 1;
  detached.controls.vignette_enabled = 7;
  sd::ReleaseScreenOverlay(detached, loader, pages);
  CHECK(loader.calls.empty());
  CHECK(pages.retired == 0);
  CHECK(detached.controls.vignette_enabled == 7);
}

namespace {
struct LiveLifetimeFixture {
  VS::Effects::LiveScreenEffectOverlay defaults =
      VS::Effects::screenEffectDefaults;
  VS::Effects::LiveScreenEffectOverlay* active =
      VS::Effects::screenEffectOverlay;
  decltype(VS::Content::discRequestSlots) requests =
      VS::Content::discRequestSlots;
  VS::Content::DiscRequestCounts counts = VS::Content::discRequestCounts;
  char owner = VS::Content::overlayWorkspaceOwner;

  LiveLifetimeFixture() {
    std::fill_n(VS::Content::discRequestSlots.begin(), requests.size(),
                VS::Content::DiscQueueSlot{});
    VS::Content::discRequestCounts = {};
    VS::Content::overlayWorkspaceOwner = 0;
    sd::ResetLiveScreenOverlay();
  }
  LiveLifetimeFixture(const LiveLifetimeFixture&) = delete;
  LiveLifetimeFixture& operator=(const LiveLifetimeFixture&) = delete;
  LiveLifetimeFixture(LiveLifetimeFixture&&) = delete;
  LiveLifetimeFixture& operator=(LiveLifetimeFixture&&) = delete;

  ~LiveLifetimeFixture() {
    VS::Effects::screenEffectOverlay = nullptr;
    sd::ResetLiveScreenOverlay();
    VS::Effects::screenEffectDefaults = defaults;
    VS::Effects::screenEffectOverlay = active;
    std::copy(requests.begin(), requests.end(),
              VS::Content::discRequestSlots.begin());
    VS::Content::discRequestCounts = counts;
    VS::Content::overlayWorkspaceOwner = owner;
  }
};

void CheckQueuedScreff2Read(const VS::Content::DiscQueueSlot& request) {
  CHECK(request.state == VS::Content::DiscRequestState::kEnqueued);
  CHECK(request.file.lba == Locate("GIM/SCREFF2.PRG").lba);
  CHECK(request.file.size == Locate("GIM/SCREFF2.PRG").size);
  CHECK(request.destination == VS::Core::kOverlaySlots[1]);
}

void CheckScreenCleanupLeavesRequest(VS::Content::DiscQueueSlot& request,
                                     bool reset) {
  const auto state = request.state;
  const auto destination = request.destination;
  const auto generation = VS::Content::LiveDiscRequestGeneration(&request);
  const auto waiting = VS::Content::discRequestCounts.waiting;
  sd::LoadLiveScreenOverlay(0);
  CHECK(VS::Effects::screenEffectDefaults.loading == 1);
  if (reset) {
    sd::ResetLiveScreenOverlay();
  } else {
    sd::ReleaseLiveScreenOverlay();
  }
  CHECK(request.state == state);
  CHECK(request.destination == destination);
  CHECK(VS::Content::LiveDiscRequestGeneration(&request) == generation);
  CHECK(VS::Content::discRequestCounts.waiting == waiting);
}
}  // namespace

TEST_CASE("Live screen overlay acquire queues the SCREFF2 read",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  REQUIRE(VS::Effects::screenEffectOverlay == nullptr);

  sd::AcquireLiveScreenOverlay();
  REQUIRE(VS::Effects::screenEffectOverlay ==
          &VS::Effects::screenEffectDefaults);
  const VS::Content::DiscQueueSlot* const request =
      &VS::Content::discRequestSlots[0];
  CHECK(VS::Effects::screenEffectDefaults.slot == request);
  CHECK(VS::Effects::screenEffectDefaults.loading == 1);
  CHECK(VS::Content::overlayWorkspaceOwner == 6);
  CheckQueuedScreff2Read(*request);
}

TEST_CASE("Live screen overlay acquire is ignored while attached",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  sd::AcquireLiveScreenOverlay();
  sd::AcquireLiveScreenOverlay();
  CHECK(VS::Content::discRequestCounts.waiting == 1);
  CHECK(VS::Content::discRequestSlots[1].state ==
        VS::Content::DiscRequestState::kFree);
}

TEST_CASE("Live screen overlay draw polls the read until loaded",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  sd::AcquireLiveScreenOverlay();
  VS::Content::DiscQueueSlot* const request = &VS::Content::discRequestSlots[0];
  REQUIRE(VS::Effects::screenEffectDefaults.slot == request);

  sd::DrawLiveScreenOverlay();
  CHECK(VS::Effects::screenEffectDefaults.loading == 1);
  request->state = VS::Content::DiscRequestState::kLoaded;
  sd::DrawLiveScreenOverlay();
  CHECK(VS::Effects::screenEffectDefaults.loading == 0);
  CHECK(request->state != VS::Content::DiscRequestState::kLoaded);
}

TEST_CASE("Live screen overlay release restores the defaults",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  sd::AcquireLiveScreenOverlay();
  REQUIRE(VS::Effects::screenEffectOverlay ==
          &VS::Effects::screenEffectDefaults);
  VS::Effects::screenEffectDefaults.vignette_enabled = 4;
  sd::ReleaseLiveScreenOverlay();
  CHECK(VS::Effects::screenEffectOverlay == nullptr);
  CHECK(VS::Content::overlayWorkspaceOwner == 0);
  CHECK(VS::Effects::screenEffectDefaults.vignette_enabled == 0);
  CHECK(VS::Effects::screenEffectDefaults.radial_warp_scale == 0x1000);
  CHECK(VS::Effects::screenEffectDefaults.slot == nullptr);
}

TEST_CASE("Live screen overlay cleanup retires its pending read",
          "[screen-overlay-lifetime][screen-overlay-cleanup]") {
  const LiveLifetimeFixture fixture;
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  sd::AcquireLiveScreenOverlay();
  auto* request = VS::Effects::screenEffectDefaults.slot;
  REQUIRE(request != nullptr);
  CHECK(VS::Content::discRequestCounts.waiting == 1);
  REQUIRE(VS::Content::LiveDiscRequestGeneration(request) != 0);
  SECTION("release") { sd::ReleaseLiveScreenOverlay(); }
  SECTION("reset") { sd::ResetLiveScreenOverlay(); }
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(request->state == VS::Content::DiscRequestState::kFree);
  CHECK(VS::Content::LiveDiscRequestGeneration(request) == 0);
}

TEST_CASE("Live screen overlay replacement retires the previous read",
          "[screen-overlay-lifetime][screen-overlay-cleanup]") {
  const LiveLifetimeFixture fixture;
  sd::AcquireLiveScreenOverlay();
  auto* previous = VS::Effects::screenEffectDefaults.slot;
  const auto generation = VS::Content::LiveDiscRequestGeneration(previous);
  REQUIRE(generation != 0);
  sd::LoadLiveScreenOverlay(1);
  auto* replacement = VS::Effects::screenEffectDefaults.slot;
  REQUIRE(replacement != nullptr);
  CHECK(VS::Content::LiveDiscRequestGeneration(replacement) > generation);
  CHECK(VS::Content::discRequestCounts.waiting == 1);
  CheckQueuedScreff2Read(*replacement);
  sd::ReleaseLiveScreenOverlay();
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(VS::Content::LiveDiscRequestGeneration(replacement) == 0);
}

TEST_CASE("Live screen overlay stale reads cannot affect a reused request",
          "[screen-overlay-lifetime][screen-overlay-cleanup]") {
  const bool loaded = GENERATE(false, true);
  const bool reset = GENERATE(false, true);
  const LiveLifetimeFixture fixture;
  sd::AcquireLiveScreenOverlay();
  auto* previous = VS::Effects::screenEffectDefaults.slot;
  const auto generation = VS::Content::LiveDiscRequestGeneration(previous);
  REQUIRE(generation != 0);
  VS::Content::CancelLiveDiscRequest(previous);
  VS::Content::ReleaseLiveDiscRequest(previous);

  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  auto* other = VS::Content::AllocateLiveDiscRequest(&file);
  REQUIRE(other != nullptr);
  REQUIRE(other == previous);
  const auto other_generation = VS::Content::LiveDiscRequestGeneration(other);
  REQUIRE(other_generation > generation);
  std::array<std::byte, 1> destination{};
  if (loaded) {
    other->state = VS::Content::DiscRequestState::kLoaded;
  } else {
    VS::Content::EnqueueLiveDiscRequest(other, destination.data());
  }
  CheckScreenCleanupLeavesRequest(*other, reset);
  VS::Content::CancelLiveDiscRequest(other);
  VS::Content::ReleaseLiveDiscRequest(other);
}

TEST_CASE("Live screen overlay load refuses a missing controller",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  sd::LoadLiveScreenOverlay(1);
  CHECK(VS::Effects::screenEffectOverlay == nullptr);
  CHECK(VS::Effects::screenEffectDefaults.loading == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(VS::Content::discRequestSlots[0].state ==
        VS::Content::DiscRequestState::kFree);
}

TEST_CASE("Live screen overlay load writes the attached controller",
          "[screen-overlay-lifetime]") {
  const LiveLifetimeFixture fixture;
  VS::Effects::LiveScreenEffectOverlay other{};
  other.vignette_enabled = 2;
  VS::Effects::screenEffectOverlay = &other;
  sd::LoadLiveScreenOverlay(1);
  CHECK(other.loading == 1);
  CHECK(other.slot == &VS::Content::discRequestSlots[0]);
  CHECK(other.vignette_enabled == 2);
  CHECK(VS::Effects::screenEffectDefaults.loading == 0);
  // A missing request is reported and stays pending.
  other.slot = nullptr;
  sd::LoadLiveScreenOverlay(0);
  CHECK(other.loading == 1);
}
