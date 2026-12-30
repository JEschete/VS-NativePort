#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/Hud.hpp"
#include "Battle/TargetingState.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/CdDrive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscImage.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReadLease.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/ModuleData.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Event/ScriptActors.hpp"
#include "Event/ScriptAudio.hpp"
#include "Event/ScriptEffectCommandsLive.hpp"
#include "Event/ScriptEffects.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/DoorMatchList.hpp"
#include "Field/Doors.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/EnvironmentLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Minimap.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/TextBox.hpp"
#include "Platform/GameFiber.hpp"
#include "Render/GameFontLive.hpp"
#include "State/PlayTime.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace Content = VS::Content;
using Content::DiscDestination;
using Content::DiscDriveState;
using Content::DiscFileExtent;
using Content::DiscInterrupt;
using Content::DiscReadResult;
using Content::DiscRequestState;

struct DiscRead {
  DiscFileExtent file;
  DiscDestination destination = DiscDestination::kNone;
};

// A drive that records the queue's reads. A started read keeps the drive in
// `read_state` for `read_frames` waited frames, then returns it to idle.
class FakeDiscQueueHost final : public Content::DiscQueueHost {
 public:
  [[nodiscard]] DiscDriveState DriveState() const override { return state; }
  bool BeginRead(const DiscFileExtent& file,
                 DiscDestination destination) override {
    reads.push_back({file, destination});
    if (accept_reads) {
      read_canceled = false;
      active_destination = destination;
      active_request.reset();
    }
    if (accept_reads && read_frames != 0) {
      state = read_state;
      frames_left = read_frames;
    }
    return accept_reads;
  }
  bool ReadCompleted() const override {
    return state == DiscDriveState::kIdle && !read_canceled;
  }
  bool BeginQueuedRead(std::size_t index, const DiscFileExtent& file,
                       DiscDestination destination) override {
    if (!BeginRead(file, destination)) return false;
    active_request = index;
    return true;
  }
  std::optional<std::size_t> FailedRequest() const override {
    return state == DiscDriveState::kReadError ||
                   state == DiscDriveState::kCommandFailed
               ? active_request
               : std::nullopt;
  }
  void ClearReadFailure() override {
    ++cleared_failures;
    state = DiscDriveState::kIdle;
    read_canceled = true;
    active_request.reset();
  }
  void CancelRead(DiscDestination destination) override {
    if (cancel_observer) cancel_observer();
    cancellations.push_back(destination);
    if (active_destination == destination) {
      read_canceled = true;
      active_destination = DiscDestination::kNone;
      active_request.reset();
      state = DiscDriveState::kIdle;
    }
  }
  void UpdateCommands() override { ++commands; }
  void CountFrameSinceRead() override { ++counted_frames; }
  void RestartFramesSinceRead() override { ++restarts; }
  void WaitFrame() override {
    ++waited_frames;
    if (frame_observer) frame_observer();
    if (frames_left == 0) return;
    --frames_left;
    if (frames_left == 0) state = DiscDriveState::kIdle;
  }

  DiscDriveState state = DiscDriveState::kIdle;
  bool accept_reads = true;
  bool read_canceled = false;
  DiscDriveState read_state = DiscDriveState::kReadInit;
  std::uint32_t read_frames = 0;
  std::uint32_t frames_left = 0;
  DiscDestination active_destination = DiscDestination::kNone;
  std::optional<std::size_t> active_request;
  std::vector<DiscDestination> cancellations;
  int cleared_failures = 0;
  std::function<void()> cancel_observer;
  std::function<void()> frame_observer;
  std::vector<DiscRead> reads;
  int commands = 0;
  int counted_frames = 0;
  int restarts = 0;
  std::uint32_t waited_frames = 0;
};

class FakeDiscInterruptHost final : public Content::DiscInterruptHost {
 public:
  void ReceiveSector(std::uint32_t sector) override {
    direct_sectors.push_back(sector);
  }
  void ReceiveRingSector(std::uint32_t slot) override {
    ring_slots.push_back(slot);
  }
  void StartSectorDelivery() override { ++delivery_starts; }
  void ClearReadyCallback() override { ++ready_clears; }
  void EndSectorDelivery() override { ++delivery_ends; }
  void RecordXaSector(const Content::XaSectorInfo& info) override {
    xa_sectors.push_back(info);
  }

  std::vector<std::uint32_t> direct_sectors;
  std::vector<std::uint32_t> ring_slots;
  std::vector<Content::XaSectorInfo> xa_sectors;
  int delivery_starts = 0;
  int ready_clears = 0;
  int delivery_ends = 0;
};

// DiscDestination is an opaque address handle; any address is valid.
DiscDestination DestinationAt(std::uintptr_t address) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<DiscDestination>(address);
}

bool IsFree(const Content::DiscRequest& request) {
  return request.state == DiscRequestState::kFree;
}

bool IsLoaded(const VS::Content::DiscQueueSlot& slot) {
  return slot.state == VS::Content::DiscRequestState::kLoaded;
}

std::pair<int, int> Counts(const Content::DiscRequestQueue& queue) {
  return {queue.reading, queue.waiting};
}

bool SameRead(const DiscRead& read, const DiscFileExtent& file,
              DiscDestination destination) {
  return read.file.sector == file.sector && read.file.bytes == file.bytes &&
         read.destination == destination;
}

// Two allocated requests (sectors 10 and 20) waiting in order.
Content::DiscRequestQueue TwoWaitingRequests() {
  Content::DiscRequestQueue queue;
  queue.requests[0].file = {.sector = 10, .bytes = 2048};
  queue.requests[1].file = {.sector = 20, .bytes = 4096};
  REQUIRE(Content::EnqueueDiscRequest(queue, 0, DestinationAt(0x100)));
  REQUIRE(Content::EnqueueDiscRequest(queue, 1, DestinationAt(0x200)));
  return queue;
}

// A ring transfer of 100 sectors in `mode`.
Content::DiscTransfer RingTransfer(Content::DiscBufferMode mode) {
  Content::DiscTransfer ring;
  ring.buffer_mode = mode;
  ring.sector_count = 100;
  return ring;
}

bool SameQueue(const Content::DiscRequestQueue& left,
               const Content::DiscRequestQueue& right) {
  const auto same_request = [](const Content::DiscRequest& a,
                               const Content::DiscRequest& b) {
    return a.state == b.state && a.priority == b.priority &&
           a.file.sector == b.file.sector && a.file.bytes == b.file.bytes &&
           a.reserved == b.reserved && a.destination == b.destination;
  };
  return std::ranges::equal(left.requests, right.requests, same_request) &&
         left.reading == right.reading && left.waiting == right.waiting;
}

// Saves the live request array, counts and drive record, leaving the drive
// idle and every request free.
struct LiveDiscQueueFixture {
  std::array<VS::Content::DiscQueueSlot, 32> saved_slots{};
  VS::Content::DiscRequestCounts saved_counts = VS::Content::discRequestCounts;
  VS::Content::DiscDrive saved_drive = VS::Content::discDriveState;
  VS::State::PlayTime saved_play_time = VS::State::playTime;
  decltype(VS::Content::legacyDiscReadBuffer) saved_read_buffer =
      VS::Content::legacyDiscReadBuffer;

  LiveDiscQueueFixture() {
    std::memcpy(saved_slots.data(), VS::Content::discRequestSlots.data(),
                sizeof VS::Content::discRequestSlots);
    std::memset(VS::Content::discRequestSlots.data(), 0,
                sizeof VS::Content::discRequestSlots);
    VS::Content::discRequestCounts = VS::Content::DiscRequestCounts{};
    VS::Content::discDriveState.state = VS::Content::DiscDriveState::kIdle;
  }
  ~LiveDiscQueueFixture() {
    std::memcpy(VS::Content::discRequestSlots.data(), saved_slots.data(),
                sizeof VS::Content::discRequestSlots);
    VS::Content::discRequestCounts = saved_counts;
    VS::Content::discDriveState = saved_drive;
    VS::State::playTime = saved_play_time;
    VS::Content::legacyDiscReadBuffer = saved_read_buffer;
  }
  LiveDiscQueueFixture(const LiveDiscQueueFixture&) = delete;
  LiveDiscQueueFixture& operator=(const LiveDiscQueueFixture&) = delete;
  LiveDiscQueueFixture(LiveDiscQueueFixture&&) = delete;
  LiveDiscQueueFixture& operator=(LiveDiscQueueFixture&&) = delete;
};

VS::Content::DiscQueueSlot* QueueLiveRead(const VS::Content::DiscFile& file,
                                          std::span<std::byte> destination) {
  auto* request = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(request != nullptr);
  Content::EnqueueLiveDiscRequest(request, destination.data());
  return request;
}
}  // namespace

TEST_CASE(
    "Disc queue initialization frees every request and clears both counts",
    "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue;
  queue.requests[0].state = DiscRequestState::kReading;
  queue.requests[0].file = {.sector = 40, .bytes = 2048};
  queue.requests[31].state = DiscRequestState::kDispatched;
  queue.requests[31].priority = 9;
  queue.reading = 1;
  queue.waiting = 3;
  Content::InitializeDiscQueue(queue);
  CHECK(std::ranges::all_of(queue.requests, IsFree));
  CHECK(queue.reading == 0);
  CHECK(queue.waiting == 0);
  // _initCdQueue stores only the state halfword.
  CHECK(queue.requests[0].file.sector == 40);
  CHECK(queue.requests[31].priority == 9);
}

TEST_CASE("Disc request allocation records the file in the first free request",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue;
  const DiscFileExtent file{.sector = 0x1234, .bytes = 5000};
  REQUIRE(Content::AllocateDiscRequest(queue, file) == std::size_t{0});
  CHECK(queue.requests[0].state == DiscRequestState::kAllocated);
  CHECK(queue.requests[0].file.sector == 0x1234);
  CHECK(queue.requests[0].file.bytes == 5000);
  queue.requests[1].state = DiscRequestState::kLoaded;
  queue.requests[3].state = DiscRequestState::kError;
  CHECK(Content::AllocateDiscRequest(queue, file) == std::size_t{2});
  CHECK(Content::AllocateDiscRequest(queue, file) == std::size_t{4});
}

TEST_CASE(
    "Disc request allocation takes the first free request and refuses a full "
    "queue",
    "[content-slice][content][disc-queue][issue-282]") {
  Content::DiscRequestQueue queue;
  const DiscFileExtent file{.sector = 0x1234, .bytes = 5000};
  queue.requests[1].state = DiscRequestState::kLoaded;
  queue.requests[3].state = DiscRequestState::kError;
  for (std::size_t i = 0; i < Content::kDiscRequestCapacity; ++i) {
    if (i == 1 || i == 3) continue;
    REQUIRE(Content::AllocateDiscRequest(queue, file) == i);
  }
  // #282: the original fell off the end here; now nothing changes and the
  // refusal is a defined empty result.
  const Content::DiscRequestQueue full = queue;
  CHECK_FALSE(Content::AllocateDiscRequest(queue, {.sector = 9, .bytes = 1})
                  .has_value());
  CHECK(SameQueue(queue, full));
  CHECK(Content::ReleaseDiscRequest(queue, 17));
  CHECK(Content::AllocateDiscRequest(queue, file) == std::size_t{17});
}

TEST_CASE("Disc request release frees busy requests and leaves the counts",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue;
  queue.requests[2].state = DiscRequestState::kReading;
  queue.requests[3].state = DiscRequestState::kEnqueued;
  queue.requests[4].state = DiscRequestState::kLoaded;
  queue.requests[4].file = {.sector = 77, .bytes = 1};
  queue.reading = 1;
  queue.waiting = 1;
  CHECK(Content::ReleaseDiscRequest(queue, 2));
  CHECK(Content::ReleaseDiscRequest(queue, 3));
  CHECK(Content::ReleaseDiscRequest(queue, 4));
  CHECK(std::ranges::all_of(queue.requests, IsFree));
  CHECK(queue.requests[4].file.sector == 77);
  // The original leaves the counts to the queue update.
  CHECK(Counts(queue) == std::pair{1, 1});
}

TEST_CASE("Disc request operations refuse an index outside the queue",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  const Content::DiscRequestQueue before = queue;
  CHECK_FALSE(
      Content::ReleaseDiscRequest(queue, Content::kDiscRequestCapacity));
  CHECK_FALSE(Content::EnqueueDiscRequest(queue, 40, DestinationAt(8)));
  CHECK_FALSE(Content::EnqueuePriorityDiscRequest(queue, 99, DestinationAt(8)));
  CHECK(SameQueue(queue, before));
}

TEST_CASE("Disc request enqueues record the destination and wait their turn",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue;
  queue.requests[0].reserved = 0x55;
  queue.requests[1].state = DiscRequestState::kAllocated;
  REQUIRE(Content::EnqueueDiscRequest(queue, 0, DestinationAt(0x100)));
  REQUIRE(Content::EnqueueDiscRequest(queue, 1, DestinationAt(0x200)));
  CHECK(queue.requests[0].state == DiscRequestState::kEnqueued);
  CHECK(queue.requests[0].priority == 0);
  CHECK(queue.requests[0].reserved == 0);
  CHECK(queue.requests[0].destination == DestinationAt(0x100));
  CHECK(queue.requests[1].priority == 1);
  CHECK(queue.waiting == 2);
}

TEST_CASE("Priority disc request enqueues go before every waiting request",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  queue.requests[5].state = DiscRequestState::kReading;
  queue.requests[5].priority = 7;
  REQUIRE(Content::EnqueuePriorityDiscRequest(queue, 2, DestinationAt(0x300)));
  CHECK(queue.requests[2].priority == 0);
  CHECK(queue.requests[2].destination == DestinationAt(0x300));
  CHECK(queue.requests[0].priority == 1);
  CHECK(queue.requests[1].priority == 2);
  // Only enqueued requests move back.
  CHECK(queue.requests[5].priority == 7);
  CHECK(queue.waiting == 3);
}

TEST_CASE("Disc queue updates wait while the drive is busy",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.state = DiscDriveState::kReadReady;
  Content::UpdateDiscQueue(queue, host);
  CHECK(host.counted_frames == 1);
  CHECK(host.commands == 1);
  CHECK(host.reads.empty());
  CHECK(queue.requests[1].priority == 1);
}

TEST_CASE("Disc queue updates start the first waiting read on an idle drive",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  Content::UpdateDiscQueue(queue, host);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], {.sector = 10, .bytes = 2048},
                 DestinationAt(0x100)));
  CHECK(host.restarts == 1);
  CHECK(queue.requests[0].state == DiscRequestState::kReading);
  CHECK(queue.requests[1].state == DiscRequestState::kEnqueued);
  CHECK(queue.requests[1].priority == 0);
  CHECK(Counts(queue) == std::pair{1, 1});
}

TEST_CASE("Disc queue updates load finished reads and start the next one",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  Content::UpdateDiscQueue(queue, host);
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[0].state == DiscRequestState::kLoaded);
  CHECK(queue.requests[1].state == DiscRequestState::kReading);
  CHECK(host.reads.size() == 2);
  CHECK(Counts(queue) == std::pair{1, 0});
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[1].state == DiscRequestState::kLoaded);
  CHECK(Counts(queue) == std::pair{0, 0});
}

TEST_CASE("Disc queue updates skip the scan while both counts are zero",
          "[content-slice][content][disc-queue]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  for (int i = 0; i < 3; ++i) Content::UpdateDiscQueue(queue, host);
  REQUIRE(Counts(queue) == std::pair{0, 0});
  queue.requests[9].state = DiscRequestState::kEnqueued;
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[9].state == DiscRequestState::kEnqueued);
  CHECK(host.reads.size() == 2);
  CHECK(host.counted_frames == 4);
  CHECK(host.commands == 4);
}

TEST_CASE("Rejected queued disc reads never become loaded",
          "[content][disc-queue][disc-failure]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.accept_reads = false;
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(Counts(queue) == std::pair{0, 1});
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(queue.requests[1].state == DiscRequestState::kError);
  CHECK(Counts(queue) == std::pair{0, 0});
}

TEST_CASE("Queued disc read errors become terminal instead of waiting forever",
          "[content][disc-queue][disc-failure]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.read_frames = 1;
  host.read_state = DiscDriveState::kReadError;
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(queue.requests[1].state == DiscRequestState::kEnqueued);
  CHECK(Counts(queue) == std::pair{0, 1});
}

TEST_CASE("Blocking disc reads report read failure rather than acceptance",
          "[content][disc-queue][disc-failure]") {
  FakeDiscQueueHost host;
  host.read_frames = 1;
  host.read_state = DiscDriveState::kReadError;
  CHECK(Content::ReadDiscFileBlocking(host, {.sector = 30, .bytes = 2048},
                                      DestinationAt(8)) ==
        DiscReadResult::kFailed);
  CHECK(host.state == DiscDriveState::kReadError);
}

TEST_CASE("Disc read failures do not consume an unrelated blocking read error",
          "[content][disc-queue][disc-failure]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  Content::UpdateDiscQueue(queue, host);
  host.read_frames = 1;
  host.read_state = DiscDriveState::kReadError;
  REQUIRE(host.BeginRead({.sector = 99, .bytes = 8}, DestinationAt(0x900)));
  CHECK_FALSE(Content::ResolveFailedDiscRequest(queue, host));
  CHECK(queue.requests[0].state == DiscRequestState::kReading);
  CHECK(host.state == DiscDriveState::kReadError);
  CHECK(host.cleared_failures == 0);
}

TEST_CASE("Disc failed requests permit later independent requests to complete",
          "[content][disc-queue][disc-failure]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.read_frames = 1;
  host.read_state = DiscDriveState::kReadError;
  Content::UpdateDiscQueue(queue, host);
  REQUIRE(queue.requests[0].state == DiscRequestState::kError);
  CHECK(host.state == DiscDriveState::kIdle);
  CHECK(host.cleared_failures == 1);
  host.read_frames = 0;
  Content::UpdateDiscQueue(queue, host);
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[1].state == DiscRequestState::kLoaded);
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(Counts(queue) == std::pair{0, 0});
}

TEST_CASE("Disc cancellation stops the destination before changing requests",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.read_frames = 1;
  Content::UpdateDiscQueue(queue, host);
  host.cancel_observer = [&queue] {
    CHECK(queue.requests[0].state == DiscRequestState::kReading);
    CHECK(Counts(queue) == std::pair{1, 1});
  };
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x100), host));
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(queue.requests[1].state == DiscRequestState::kEnqueued);
  CHECK(host.state == DiscDriveState::kIdle);
  CHECK(host.active_destination == DiscDestination::kNone);
  CHECK(Counts(queue) == std::pair{0, 1});
}

TEST_CASE("Disc cancellation repairs waiting priorities for later reads",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  REQUIRE(Content::EnqueueDiscRequest(queue, 2, DestinationAt(0x300)));
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x200), host));
  CHECK(queue.requests[1].state == DiscRequestState::kError);
  CHECK(queue.requests[0].priority == 0);
  CHECK(queue.requests[2].priority == 1);
  CHECK(Counts(queue) == std::pair{0, 2});
  Content::UpdateDiscQueue(queue, host);
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[0].state == DiscRequestState::kLoaded);
  CHECK(queue.requests[2].state == DiscRequestState::kReading);
}

TEST_CASE("Disc cancellation is repeatable without changing terminal requests",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x200), host));
  const auto once = queue;
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x200), host));
  CHECK(SameQueue(queue, once));
}

TEST_CASE("Disc cancellation keeps another active destination untouched",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  host.read_frames = 1;
  Content::UpdateDiscQueue(queue, host);
  const auto first = queue.requests[0];
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x200), host));
  CHECK(queue.requests[0].state == first.state);
  CHECK(queue.requests[0].destination == first.destination);
  CHECK(host.state == DiscDriveState::kReadInit);
  CHECK(host.active_destination == DestinationAt(0x100));
  CHECK(Counts(queue) == std::pair{1, 0});
}

TEST_CASE("Disc cancellation only marks pending requests and recounts them",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  queue.requests[1].destination = DestinationAt(0x100);
  queue.requests[2].destination = DestinationAt(0x100);
  queue.requests[2].state = DiscRequestState::kLoaded;
  queue.requests[3].destination = DestinationAt(0x100);
  queue.requests[3].state = DiscRequestState::kAllocated;
  queue.reading = queue.waiting = 0;
  REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(0x100), host));
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(queue.requests[1].state == DiscRequestState::kError);
  CHECK(queue.requests[2].state == DiscRequestState::kLoaded);
  CHECK(queue.requests[3].state == DiscRequestState::kAllocated);
  CHECK(Counts(queue) == std::pair{0, 0});
}

TEST_CASE(
    "Disc cancellation refuses an absent destination without side effects",
    "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  const auto before = queue;
  FakeDiscQueueHost host;
  CHECK_FALSE(Content::CancelDiscWrites(queue, DiscDestination::kNone, host));
  CHECK(SameQueue(queue, before));
  CHECK(host.cancellations.empty());
}

TEST_CASE("Disc request cancellation fails one waiting request and its gap",
          "[content][disc-queue][disc-cancel][issue-61]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  FakeDiscQueueHost host;
  REQUIRE(Content::EnqueueDiscRequest(queue, 2, DiscDestination::kNone));
  REQUIRE(Content::CancelDiscRequest(queue, 1, host));
  CHECK(host.cancellations.empty());
  CHECK(queue.requests[1].state == DiscRequestState::kError);
  CHECK(queue.requests[1].destination == DiscDestination::kNone);
  CHECK(queue.requests[2].priority == 1);
  CHECK(Counts(queue) == std::pair{0, 2});
  REQUIRE(Content::ReleaseDiscRequest(queue, 1));
  CHECK(Counts(queue) == std::pair{0, 2});
}

TEST_CASE("Disc request cancellation stops a read in flight",
          "[content][disc-queue][disc-cancel][issue-61]") {
  Content::DiscRequestQueue queue;
  REQUIRE(Content::EnqueueDiscRequest(queue, 0, DestinationAt(0x100)));
  REQUIRE(Content::EnqueueDiscRequest(queue, 1, DiscDestination::kNone));
  FakeDiscQueueHost host;
  host.read_frames = 1;
  Content::UpdateDiscQueue(queue, host);
  REQUIRE(queue.requests[0].state == DiscRequestState::kReading);
  REQUIRE(Content::CancelDiscRequest(queue, 0, host));
  CHECK(host.cancellations == std::vector{DestinationAt(0x100)});
  CHECK(host.state == DiscDriveState::kIdle);
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(Counts(queue) == std::pair{0, 1});
  Content::UpdateDiscQueue(queue, host);
  CHECK(queue.requests[1].state == DiscRequestState::kReading);
}

TEST_CASE("Disc request cancellation fails a null read in flight",
          "[content][disc-queue][disc-cancel][issue-61]") {
  Content::DiscRequestQueue queue;
  REQUIRE(Content::EnqueueDiscRequest(queue, 0, DiscDestination::kNone));
  FakeDiscQueueHost host;
  host.read_frames = 1;
  Content::UpdateDiscQueue(queue, host);
  REQUIRE(queue.requests[0].state == DiscRequestState::kReading);
  REQUIRE(Content::CancelDiscRequest(queue, 0, host));
  CHECK(host.cancellations.empty());
  CHECK(queue.requests[0].state == DiscRequestState::kError);
  CHECK(Counts(queue) == std::pair{0, 0});
}

TEST_CASE(
    "Disc request cancellation leaves finished requests and refuses "
    "an index outside the queue",
    "[content][disc-queue][disc-cancel][issue-61]") {
  Content::DiscRequestQueue queue = TwoWaitingRequests();
  queue.requests[0].state = DiscRequestState::kLoaded;
  queue.requests[2].state = DiscRequestState::kAllocated;
  FakeDiscQueueHost host;
  REQUIRE(Content::CancelDiscRequest(queue, 0, host));
  REQUIRE(Content::CancelDiscRequest(queue, 2, host));
  CHECK(queue.requests[0].state == DiscRequestState::kLoaded);
  CHECK(queue.requests[2].state == DiscRequestState::kAllocated);
  CHECK_FALSE(Content::CancelDiscRequest(queue, queue.requests.size(), host));
  CHECK(host.cancellations.empty());
  CHECK(Counts(queue) == std::pair{0, 1});
}

TEST_CASE("Cancellation during a blocking frame is not successful completion",
          "[content][disc-queue][disc-cancel]") {
  Content::DiscRequestQueue queue;
  FakeDiscQueueHost host;
  host.read_frames = 1;
  host.frame_observer = [&queue, &host] {
    REQUIRE(Content::CancelDiscWrites(queue, DestinationAt(8), host));
  };
  CHECK(Content::ReadDiscFileBlocking(host, {.sector = 30, .bytes = 8},
                                      DestinationAt(8)) ==
        DiscReadResult::kFailed);
  CHECK(host.state == DiscDriveState::kIdle);
  CHECK(host.waited_frames == 1);
}

TEST_CASE("Queue exhaustion fallback does not turn a read error into success",
          "[content][disc-queue][disc-failure]") {
  FakeDiscQueueHost host;
  host.read_frames = 1;
  host.read_state = DiscDriveState::kReadError;
  CHECK_FALSE(Content::ReadRefusedDiscFile(host, {.sector = 30, .bytes = 2048},
                                           DestinationAt(8), 0));
  CHECK(host.state == DiscDriveState::kReadError);
}

TEST_CASE(
    "Blocking disc reads wait while the drive reads and fail when it refuses",
    "[content-slice][content][disc-queue]") {
  FakeDiscQueueHost host;
  const DiscFileExtent file{.sector = 1387, .bytes = 188416};
  host.read_frames = 3;
  CHECK(Content::ReadDiscFileBlocking(host, file, DestinationAt(0x40)) ==
        DiscReadResult::kComplete);
  CHECK(host.waited_frames == 3);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], file, DestinationAt(0x40)));
  // The native result distinguishes a failed accepted read from completion.
  host.read_state = DiscDriveState::kReadError;
  CHECK(Content::ReadDiscFileBlocking(host, file, DestinationAt(0x40)) ==
        DiscReadResult::kFailed);
  CHECK(host.waited_frames == 3);
  host.state = DiscDriveState::kIdle;
  host.accept_reads = false;
  CHECK(Content::ReadDiscFileBlocking(host, file, DestinationAt(0x40)) ==
        DiscReadResult::kRefused);
  CHECK(host.waited_frames == 3);
}

TEST_CASE("Refused disc reads wait for an idle drive within their frame limit",
          "[content-slice][content][disc-queue][issue-282]") {
  FakeDiscQueueHost host;
  const DiscFileExtent file{.sector = 30, .bytes = 2048};
  host.state = DiscDriveState::kStreamXa;
  CHECK_FALSE(Content::ReadRefusedDiscFile(host, file, DestinationAt(8), 4));
  CHECK(host.waited_frames == 4);
  CHECK(host.reads.empty());
  // A drive that goes idle within the limit reads the file.
  host.frames_left = 2;
  host.waited_frames = 0;
  host.read_frames = 1;
  CHECK(Content::ReadRefusedDiscFile(host, file, DestinationAt(8), 4));
  CHECK(host.waited_frames == 3);
  REQUIRE(host.reads.size() == 1);
  CHECK(SameRead(host.reads[0], file, DestinationAt(8)));
  CHECK(host.state == DiscDriveState::kIdle);
}

TEST_CASE("Refused disc reads fail when the drive refuses the read",
          "[content-slice][content][disc-queue][issue-282]") {
  FakeDiscQueueHost host;
  host.accept_reads = false;
  CHECK_FALSE(Content::ReadRefusedDiscFile(host, {.sector = 30, .bytes = 2048},
                                           DestinationAt(8), 0));
  CHECK(host.reads.size() == 1);
  CHECK(host.waited_frames == 0);
}

TEST_CASE("Disc sector interrupts fill the direct destination until it ends",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer direct;
  direct.sector_count = 2;
  direct.state = DiscDriveState::kReadInit;
  Content::ReadSectorCallback(direct, DiscInterrupt::kComplete, host);
  CHECK(direct.state == DiscDriveState::kReadInit);
  Content::ReadSectorCallback(direct, DiscInterrupt::kDataReady, host);
  CHECK(direct.state == DiscDriveState::kReadReady);
  Content::ReadSectorCallback(direct, DiscInterrupt::kDataReady, host);
  CHECK(host.direct_sectors == std::vector<std::uint32_t>{0, 1});
  CHECK(direct.state == DiscDriveState::kIdle);
  CHECK(direct.sectors_received == 2);
  CHECK(host.delivery_ends == 1);
}

TEST_CASE("Disc sector interrupts fill and wrap the buffered ring",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer ring = RingTransfer(Content::DiscBufferMode::kBuffered);
  ring.ring_write_index = Content::kDiscRingSectors - 1;
  ring.buffered_sectors = -1;
  Content::ReadSectorCallback(ring, DiscInterrupt::kDataReady, host);
  CHECK(host.ring_slots == std::vector<std::uint32_t>{15});
  CHECK(ring.ring_write_index == 0);
  CHECK(ring.buffered_sectors == 0);
  CHECK(ring.ring_sectors_written == 1);
  CHECK(host.delivery_ends == 0);
}

TEST_CASE("Disc sector interrupts wrap the manual ring read index",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer ring = RingTransfer(Content::DiscBufferMode::kManual);
  ring.ring_read_index = Content::kDiscRingSectors - 1;
  ring.buffered_sectors = 3;
  Content::ReadSectorCallback(ring, DiscInterrupt::kDataReady, host);
  CHECK(host.ring_slots == std::vector<std::uint32_t>{0});
  CHECK(ring.ring_write_index == 1);
  CHECK(ring.ring_read_index == 0);
  CHECK(ring.buffered_sectors == 3);
  CHECK(ring.ring_sectors_written == 1);
}

TEST_CASE("Disc sector interrupts stop delivery after a disk error",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer ring = RingTransfer(Content::DiscBufferMode::kManual);
  Content::ReadSectorCallback(ring, DiscInterrupt::kDiskError, host);
  CHECK(ring.state == DiscDriveState::kReadError);
  CHECK(host.ready_clears == 1);
  CHECK(host.delivery_ends == 1);
  // Once in error every interrupt ends delivery again.
  Content::ReadSectorCallback(ring, DiscInterrupt::kDataReady, host);
  CHECK(host.ring_slots.empty());
  CHECK(host.delivery_ends == 2);
  CHECK(ring.ring_sectors_written == 0);
}

TEST_CASE("Disc read command interrupts start delivery or report a failure",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kReadInit;
  Content::ReadCommandCallback(drive, DiscInterrupt::kComplete, host);
  CHECK(host.delivery_starts == 1);
  Content::ReadCommandCallback(drive, DiscInterrupt::kNoResult, host);
  Content::ReadCommandCallback(drive, DiscInterrupt::kNone, host);
  CHECK(drive.state == DiscDriveState::kReadInit);
  Content::ReadCommandCallback(drive, DiscInterrupt::kDataReady, host);
  CHECK(drive.state == DiscDriveState::kReadError);
  CHECK(host.delivery_starts == 1);
}

TEST_CASE("Disc seek command interrupts finish the seek or report an error",
          "[content-slice][content][disc-queue]") {
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kSeekReady;
  Content::SeekCommandCallback(drive, DiscInterrupt::kNoResult);
  CHECK(drive.state == DiscDriveState::kSeekReady);
  Content::SeekCommandCallback(drive, DiscInterrupt::kComplete);
  CHECK(drive.state == DiscDriveState::kIdle);
  Content::SeekCommandCallback(drive, DiscInterrupt::kDiskError);
  CHECK(drive.state == DiscDriveState::kReadError);
}

TEST_CASE("Disc read errors clear to idle and other states stay",
          "[content-slice][content][disc-queue]") {
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kReadError;
  CHECK(Content::DiscState(drive) == DiscDriveState::kReadError);
  Content::ClearDiscReadError(drive);
  CHECK(Content::DiscState(drive) == DiscDriveState::kIdle);
  drive.state = DiscDriveState::kCommandFailed;
  Content::ClearDiscReadError(drive);
  CHECK(drive.state == DiscDriveState::kCommandFailed);
}

TEST_CASE("XA ready interrupts decode the sub-header",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kStreamXa;
  const std::array<std::uint8_t, 8> result{0,    0x59, 0,    0xAB,
                                           0x7F, 0,    0x12, 0x34};
  CHECK(
      Content::XaReadyCallback(drive, DiscInterrupt::kDataReady, result, host));
  REQUIRE(host.xa_sectors.size() == 1);
  CHECK(host.xa_sectors[0].bcd_field == 59);
  CHECK(host.xa_sectors[0].byte_three == 0xAB);
  CHECK(host.xa_sectors[0].byte_four == 0x7F);
  CHECK(host.xa_sectors[0].metadata == 0x1234);
  CHECK(drive.state == DiscDriveState::kStreamXa);
}

TEST_CASE(
    "XA ready interrupts skip missing sub-headers and refuse short results",
    "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kStreamXa;
  std::array<std::uint8_t, 8> no_subheader{0, 0x59, 0, 0xAB, 0x80, 0, 0, 0};
  CHECK(Content::XaReadyCallback(drive, DiscInterrupt::kDataReady, no_subheader,
                                 host));
  no_subheader[4] = 0x7F;
  CHECK_FALSE(Content::XaReadyCallback(drive, DiscInterrupt::kDataReady,
                                       std::span(no_subheader).first(7), host));
  CHECK(host.xa_sectors.empty());
  CHECK(drive.state == DiscDriveState::kStreamXa);
  CHECK(host.ready_clears == 0);
}

TEST_CASE("XA ready interrupts end the stream on completion or a disk error",
          "[content-slice][content][disc-queue]") {
  FakeDiscInterruptHost host;
  Content::DiscTransfer drive;
  drive.state = DiscDriveState::kStreamXa;
  CHECK(Content::XaReadyCallback(drive, DiscInterrupt::kDiskError, {}, host));
  CHECK(drive.state == DiscDriveState::kCommandFailed);
  CHECK(Content::XaReadyCallback(drive, DiscInterrupt::kComplete, {}, host));
  CHECK(drive.state == DiscDriveState::kIdle);
  CHECK(host.ready_clears == 2);
}

TEST_CASE("Live disc requests refuse a full queue and complete a refused read",
          "[content-slice][content][disc-queue][issue-282]") {
  const LiveDiscQueueFixture fixture;
  // A size the drive refuses, so the refused read fails without the disc.
  const VS::Content::DiscFile file{.lba = 2, .size = -1};
  for (auto& slot : VS::Content::discRequestSlots) {
    slot.state = VS::Content::DiscRequestState::kLoaded;
  }
  const std::uint64_t refusals = Content::LiveDiscRequestRefusals();
  CHECK(Content::AllocateLiveDiscRequest(&file) == nullptr);
  CHECK(Content::LiveDiscRequestRefusals() == refusals + 1);
  CHECK(std::ranges::all_of(VS::Content::discRequestSlots, IsLoaded));
  VS::Content::DiscQueueSlot* const record =
      Content::CompleteLiveRefusedDiscRequest(&file, nullptr);
  REQUIRE(record != nullptr);
  CHECK(record->state == VS::Content::DiscRequestState::kError);
  CHECK(record->file.lba == 2);
  Content::ReleaseLiveDiscRequest(record);
}

TEST_CASE("Live refused disc records stay out of the queue and are reused",
          "[content-slice][content][disc-queue][issue-282]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 2, .size = -1};
  const std::size_t in_use = Content::LiveRefusedDiscRecordsInUse();
  VS::Content::DiscQueueSlot* const record =
      Content::CompleteLiveRefusedDiscRequest(&file, nullptr);
  REQUIRE(record != nullptr);
  CHECK(Content::LiveRefusedDiscRecordsInUse() == in_use + 1);
  // A record is not a queue slot: enqueueing it changes nothing.
  Content::EnqueueLiveDiscRequest(record, nullptr);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(record->state == VS::Content::DiscRequestState::kError);
  Content::ReleaseLiveDiscRequest(record);
  CHECK(record->state == VS::Content::DiscRequestState::kFree);
  CHECK(Content::LiveRefusedDiscRecordsInUse() == in_use);
  VS::Content::DiscQueueSlot* const reused =
      Content::CompleteLiveRefusedDiscRequest(&file, nullptr);
  CHECK(reused == record);
  Content::ReleaseLiveDiscRequest(reused);
}

TEST_CASE("Live disc request bindings refuse null records and reuse a slot",
          "[content-slice][content][disc-queue][issue-282]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 2, .size = -1};
  const std::size_t in_use = Content::LiveRefusedDiscRecordsInUse();
  Content::ReleaseLiveDiscRequest(nullptr);
  CHECK(Content::CompleteLiveRefusedDiscRequest(nullptr, nullptr) == nullptr);
  CHECK(Content::ReadLiveRefusedDiscFile(nullptr, nullptr) == 0);
  CHECK(Content::LiveRefusedDiscRecordsInUse() == in_use);
  CHECK(Content::AllocateLiveDiscRequest(&file) ==
        &VS::Content::discRequestSlots[0]);
  for (auto& slot : VS::Content::discRequestSlots) {
    slot.state = VS::Content::DiscRequestState::kLoaded;
  }
  const std::uint64_t refusals = Content::LiveDiscRequestRefusals();
  Content::ReleaseLiveDiscRequest(&VS::Content::discRequestSlots[5]);
  CHECK(Content::AllocateLiveDiscRequest(&file) ==
        &VS::Content::discRequestSlots[5]);
  CHECK(Content::LiveDiscRequestRefusals() == refusals);
}

TEST_CASE("Live disc queue binding allocates requests in slot order",
          "[content-slice][content][disc-queue]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 300, .size = 4096};
  VS::Content::DiscQueueSlot* const first =
      Content::AllocateLiveDiscRequest(&file);
  VS::Content::DiscQueueSlot* const second =
      Content::AllocateLiveDiscRequest(&file);
  REQUIRE(first == &VS::Content::discRequestSlots[0]);
  REQUIRE(second == &VS::Content::discRequestSlots[1]);
  CHECK(first->state == VS::Content::DiscRequestState::kAllocated);
  CHECK(first->file.lba == 300);
  Content::ReleaseLiveDiscRequest(first);
  CHECK(first->state == VS::Content::DiscRequestState::kFree);
  CHECK(second->state == VS::Content::DiscRequestState::kAllocated);
}

TEST_CASE("Live rejected disc requests become Error without being loaded",
          "[content][disc-queue][disc-failure]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 2, .size = -1};
  std::array<std::byte, 8> bytes{};
  auto* request = QueueLiveRead(file, bytes);
  Content::UpdateLiveDiscQueue();
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(VS::Content::discRequestCounts.reading == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  Content::UpdateLiveDiscQueue();
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  Content::ReleaseLiveDiscRequest(request);
  CHECK(request->state == VS::Content::DiscRequestState::kFree);
}

TEST_CASE("Live deferred read failures reach their request before polling",
          "[content][disc-queue][disc-failure]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile absent{.lba = -1, .size = 1};
  const VS::Content::DiscFile empty{.lba = 0, .size = 0};
  std::array<std::byte, 2> bytes{std::byte{0x7F}, std::byte{0x7F}};
  auto* failed = QueueLiveRead(absent, bytes);
  auto* following = QueueLiveRead(empty, bytes);
  Content::UpdateLiveDiscQueue();
  CHECK(failed->state == VS::Content::DiscRequestState::kError);
  CHECK_FALSE(
      Content::LiveDiscReadCompleted(Content::LiveDiscReadGeneration()));
  CHECK(following->state == VS::Content::DiscRequestState::kEnqueued);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
  CHECK(bytes[1] == std::byte{0x7F});
  Content::UpdateLiveDiscQueue();
  Content::UpdateLiveDiscQueue();
  CHECK(following->state == VS::Content::DiscRequestState::kLoaded);
  CHECK(failed->state == VS::Content::DiscRequestState::kError);
  CHECK(VS::Content::discRequestCounts.reading == 0);
}

TEST_CASE("Live cancellation prevents a deferred destination write",
          "[content][disc-queue][disc-cancel]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = -1, .size = 8};
  std::array<std::byte, 8> bytes{};
  bytes.fill(std::byte{0x7F});
  const auto before = bytes;
  auto* request = QueueLiveRead(file, bytes);
  REQUIRE(Content::BeginLiveDiscRead(file.lba, file.size, bytes.data()));
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
  CHECK(VS::Content::discDriveState.destination == nullptr);
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(request->destination == nullptr);
  Content::UpdateLiveDiscCommands();
  CHECK(bytes == before);
  CHECK(VS::Content::discDriveState.failure_count == 0);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
}

TEST_CASE(
    "Live request cancellation fails a null-destination request so it "
    "releases without a stale count",
    "[content][disc-queue][disc-cancel][issue-61]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  auto* request = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(request != nullptr);
  Content::EnqueueLiveDiscRequest(request, nullptr);
  REQUIRE(VS::Content::discRequestCounts.waiting == 1);
  Content::CancelLiveDiscRequest(request);
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  Content::CancelLiveDiscRequest(request);
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  Content::ReleaseLiveDiscRequest(request);
  CHECK(request->state == VS::Content::DiscRequestState::kFree);
  CHECK(VS::Content::discRequestCounts.reading == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  Content::CancelLiveDiscRequest(nullptr);
}

TEST_CASE("Live request generations distinguish reused queue slots",
          "[content][disc-queue][disc-lifetime]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  auto* first = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(first != nullptr);
  const auto generation = Content::LiveDiscRequestGeneration(first);
  REQUIRE(generation != 0);
  Content::ReleaseLiveDiscRequest(first);
  CHECK(Content::LiveDiscRequestGeneration(first) == 0);
  auto* next = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(next == first);
  CHECK(Content::LiveDiscRequestGeneration(next) > generation);
}

TEST_CASE("Live request generations survive targeted destination cancellation",
          "[content][disc-queue][disc-lifetime]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = -1, .size = 8};
  std::array<std::byte, 8> bytes{};
  auto* request = QueueLiveRead(file, bytes);
  const auto generation = Content::LiveDiscRequestGeneration(request);
  REQUIRE(generation != 0);
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(request->destination == nullptr);
  CHECK(Content::LiveDiscRequestGeneration(request) == generation);
}

TEST_CASE("Live request generations do not repeat across queue resets",
          "[content][disc-queue][disc-lifetime]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  auto* first = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(first != nullptr);
  const auto generation = Content::LiveDiscRequestGeneration(first);
  REQUIRE(generation != 0);
  Content::InitializeLiveDiscQueue();
  CHECK(Content::LiveDiscRequestGeneration(first) == 0);
  auto* next = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(next == first);
  CHECK(Content::LiveDiscRequestGeneration(next) > generation);
}

TEST_CASE("Live fallback request generations distinguish stable record reuse",
          "[content][disc-queue][disc-lifetime]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  std::array<std::byte, 1> bytes{};
  auto* first = Content::CompleteLiveRefusedDiscRequest(&file, bytes.data());
  REQUIRE(first != nullptr);
  const auto generation = Content::LiveDiscRequestGeneration(first);
  REQUIRE(generation != 0);
  Content::ReleaseLiveDiscRequest(first);
  CHECK(Content::LiveDiscRequestGeneration(first) == 0);
  auto* next = Content::CompleteLiveRefusedDiscRequest(&file, bytes.data());
  REQUIRE(next == first);
  CHECK(Content::LiveDiscRequestGeneration(next) > generation);
  Content::ReleaseLiveDiscRequest(next);
}

TEST_CASE("Live blocking reads report completion rather than acceptance",
          "[content][disc-queue][disc-failure]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 1> bytes{};
  CHECK(Content::ReadLiveDiscFileBlocking(-1, 1, bytes.data()) == 0);
  CHECK_FALSE(
      Content::LiveDiscReadCompleted(Content::LiveDiscReadGeneration()));
  Content::ClearLiveDiscReadError();
  CHECK(Content::ReadLiveDiscFileBlocking(0, 0, bytes.data()) == 1);
  CHECK(Content::LiveDiscReadCompleted(Content::LiveDiscReadGeneration()));
  CHECK(Content::ReadLiveDiscFileBlocking(0, -1, bytes.data()) == 0);
}

TEST_CASE("Live fallback records distinguish failure from completion",
          "[content][disc-queue][disc-failure]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 1> bytes{};
  const VS::Content::DiscFile absent{.lba = -1, .size = 1};
  auto* failed = Content::CompleteLiveRefusedDiscRequest(&absent, bytes.data());
  REQUIRE(failed != nullptr);
  CHECK(failed->state == VS::Content::DiscRequestState::kError);
  Content::ReleaseLiveDiscRequest(failed);
  Content::ClearLiveDiscReadError();
  const VS::Content::DiscFile empty{.lba = 0, .size = 0};
  auto* completed =
      Content::CompleteLiveRefusedDiscRequest(&empty, bytes.data());
  REQUIRE(completed != nullptr);
  CHECK(completed->state == VS::Content::DiscRequestState::kLoaded);
  Content::ReleaseLiveDiscRequest(completed);
}

namespace {
Content::DiscQueueSlot* QueueImage(Content::DiscImage& image, int bytes) {
  auto* request = image.Allocate({.sector = 0, .bytes = bytes});
  REQUIRE(request != nullptr);
  REQUIRE(image.Enqueue(request));
  return request;
}

void CompleteImage(Content::DiscImage& image, int bytes, std::byte value) {
  auto* request = QueueImage(image, bytes);
  REQUIRE(image.Bytes().size() == static_cast<std::size_t>(bytes));
  std::fill_n(static_cast<std::byte*>(request->destination), bytes, value);
  request->state = DiscRequestState::kLoaded;
  --Content::discRequestCounts.waiting;
  REQUIRE(image.Loaded(request));
  REQUIRE(image.ReleaseRead(request));
}

void ArmImageWrite(Content::DiscQueueSlot& request) {
  REQUIRE(Content::BeginLiveDiscRead(
      request.file.lba, static_cast<std::uint32_t>(request.file.size),
      request.destination));
  request.state = DiscRequestState::kReading;
  --Content::discRequestCounts.waiting;
  ++Content::discRequestCounts.reading;
}

void CheckForeignImageRequest(const Content::DiscQueueSlot& request,
                              std::uint64_t generation,
                              const void* destination) {
  CHECK(request.state == DiscRequestState::kEnqueued);
  CHECK(request.destination == destination);
  CHECK(Content::LiveDiscRequestGeneration(&request) == generation);
  CHECK(Content::discRequestCounts.waiting == 1);
  CHECK(Content::discRequestCounts.reading == 0);
  CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
  CHECK(Content::discDriveState.destination == nullptr);
}

std::array<std::uint64_t, Content::kDiscRequestCapacity>
ReserveImageForeignRequests() {
  std::array<std::uint64_t, Content::kDiscRequestCapacity> generations{};
  const Content::DiscFile file{.lba = 0, .size = 8};
  for (auto& generation : generations) {
    auto* request = Content::AllocateLiveDiscRequest(&file);
    REQUIRE(request != nullptr);
    generation = Content::LiveDiscRequestGeneration(request);
  }
  return generations;
}

void ReleaseImageForeignRequests(std::span<const std::uint64_t> generations) {
  for (std::size_t index = 0; index < generations.size(); ++index) {
    auto* request = &Content::discRequestSlots[index];
    CHECK(request->state == DiscRequestState::kAllocated);
    CHECK(Content::LiveDiscRequestGeneration(request) == generations[index]);
    Content::ReleaseLiveDiscRequest(request);
  }
}

Content::DiscQueueSlot* CurrentModuleImage(Content::disc::FileExtent file) {
  const auto found = std::ranges::find_if(
      Content::discRequestSlots, [](const Content::DiscQueueSlot& request) {
        return request.state != DiscRequestState::kFree;
      });
  REQUIRE(found != Content::discRequestSlots.end());
  CHECK(found->file.lba == file.lba);
  CHECK(found->file.size == file.size);
  REQUIRE(found->destination != nullptr);
  return &*found;
}

void CompleteModuleImage(Content::DiscQueueSlot& request) {
  Content::CancelLiveDiscRequest(&request);
  request.state = DiscRequestState::kLoaded;
}

Content::DiscQueueSlot* BeginModuleImage(VS::Platform::GameFiber& fiber,
                                         bool initialization) {
  REQUIRE(fiber.Resume());
  auto* request =
      CurrentModuleImage(Content::disc::Locate("BATTLE/BATTLE.PRG"));
  if (initialization) {
    CompleteModuleImage(*request);
    REQUIRE(fiber.Resume());
    request = CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG"));
  }
  return request;
}

void CheckCancelledModuleImage(const Content::DiscQueueSlot& request,
                               bool reading) {
  CHECK(Content::discRequestCounts.waiting == 0);
  CHECK(Content::discRequestCounts.reading == 0);
  CHECK(Content::LiveDiscRequestGeneration(&request) == 0);
  if (reading) {
    CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
    CHECK(Content::discDriveState.destination == nullptr);
  }
}

struct LiveEffectResourceFixture {
  LiveDiscQueueFixture disc;
  VS::Effects::EffectResourceState saved =
      VS::Effects::LoadLiveEffectResourceState();
  char owner = Content::overlayWorkspaceOwner;

  LiveEffectResourceFixture() {
    REQUIRE(saved.texture_buffer.id == VS::Effects::EffectBufferId::kNone);
    VS::Effects::StoreLiveEffectResourceState({});
    Content::overlayWorkspaceOwner = 0;
  }
  ~LiveEffectResourceFixture() {
    VS::Effects::LiveAbandonEffectResourceLoads();
    VS::Effects::StoreLiveEffectResourceState(saved);
    Content::overlayWorkspaceOwner = owner;
  }
  LiveEffectResourceFixture(const LiveEffectResourceFixture&) = delete;
  LiveEffectResourceFixture& operator=(const LiveEffectResourceFixture&) =
      delete;
  LiveEffectResourceFixture(LiveEffectResourceFixture&&) = delete;
  LiveEffectResourceFixture& operator=(LiveEffectResourceFixture&&) = delete;
};

// Dirties every BATTLE.PRG-image weather owner the reload restores (#615).
void DirtyBattleProgramWeather(VS::Field::WeatherParticleRecord& particles) {
  VS::Event::StoreLiveWeatherTween({.elapsed = 3,
                                    .duration = 40,
                                    .wind_direction = 111,
                                    .wind_strength = -111,
                                    .intensity = 15,
                                    .start_intensity = 4,
                                    .delta_intensity = 11});
  VS::Event::SetLiveSplashTween(
      5, {.easing_mode = 1, .elapsed = 2, .duration = 9, .start_x = 7});
  std::ranges::fill(VS::Field::weatherParameters, std::int16_t{-20});
  VS::Field::StoreLiveRoomWeatherState({.wind_strength = 111,
                                        .intensity_scale = 8,
                                        .ambient_sound_id = -2,
                                        .particle_count = 120,
                                        .particle_capacity = 128,
                                        .intensity = 15,
                                        .kind = 1,
                                        .variation_enabled = 1});
  VS::Field::weatherParticles = &particles;
  VS::Field::screenWeatherFade = 0x40;
}

void CheckEventWeatherTweensRestored() {
  const VS::Event::WeatherTween tween = VS::Event::LiveWeatherTween();
  CHECK(tween.duration == 0);
  CHECK(tween.wind_direction == 0);
  CHECK(tween.wind_strength == 0);
  CHECK(tween.intensity == 0);
  CHECK(tween.start_intensity == 0);
  CHECK(tween.delta_intensity == 0);
  CHECK(VS::Event::LiveSplashTween(5).duration == 0);
  CHECK(VS::Event::LiveSplashTween(5).start_x == 0);
}

template <typename Global>
std::span<std::byte> GlobalBytes(Global& global) {
  return std::as_writable_bytes(std::span(&global, 1));
}

// BATTLE.PRG's zero-filed scalars the symbol map restores on reload (#616).
std::array<std::span<std::byte>, 30> BattleProgramScalarGlobals() {
  return {GlobalBytes(VS::Content::modelParseResetFlag),
          GlobalBytes(VS::Battle::targetSelectionStep),
          GlobalBytes(VS::Battle::hudStatusIconsHidden),
          GlobalBytes(VS::Battle::hudHidden),
          GlobalBytes(VS::Battle::battleModeIndicatorStep),
          GlobalBytes(VS::Field::snapshotDoorFlagSource),
          GlobalBytes(VS::Field::enteredDoorId),
          GlobalBytes(VS::Field::isMinimapVisible),
          GlobalBytes(VS::Field::pendingGimmickAnimationCount),
          GlobalBytes(VS::Field::areMovingPlatformsPaused),
          GlobalBytes(VS::Field::isPlatformFreezeTintActive),
          GlobalBytes(VS::Field::backgroundOffsetY),
          GlobalBytes(VS::Field::backgroundParallaxScaleYFixed12),
          GlobalBytes(VS::Field::isSolidBackground),
          GlobalBytes(VS::Field::isTiledBackgroundEnabled),
          GlobalBytes(VS::Battle::abilityTimingCueFrames),
          GlobalBytes(VS::Battle::ashleyStatusLabelsSuppressed),
          GlobalBytes(VS::Battle::floatingLabelCount),
          GlobalBytes(VS::Actors::pushedGimmickIndex),
          GlobalBytes(VS::Event::isFieldCameraRestoreScripted),
          GlobalBytes(VS::Event::isEffectWaitPending),
          GlobalBytes(VS::Event::roomChangeState),
          GlobalBytes(VS::Event::weaponTransitionPending),
          GlobalBytes(VS::Event::eventId),
          GlobalBytes(VS::Event::musicSlot),
          GlobalBytes(VS::Event::isScriptBackdropEnabled),
          GlobalBytes(VS::Battle::firstColumnEntryCount),
          GlobalBytes(VS::Battle::secondColumnGroupCount),
          GlobalBytes(VS::Battle::firstColumnGroupCount),
          GlobalBytes(VS::Menu::sceneNotificationTimed)};
}

void CheckRoomWeatherRestored() {
  CHECK(std::ranges::all_of(VS::Field::weatherParameters,
                            [](std::int16_t word) { return word == 0; }));
  CHECK(VS::Field::LoadLiveRoomWeatherState() == VS::Field::RoomWeatherState{});
  CHECK(VS::Field::weatherParticles == nullptr);
  CHECK(VS::Field::screenWeatherFade == 0);
}

void FillGlobals(std::span<const std::span<std::byte>> globals,
                 std::byte value) {
  for (const std::span<std::byte> global : globals) {
    std::ranges::fill(global, value);
  }
}

void CheckGlobalsZero(std::span<const std::span<std::byte>> globals) {
  for (std::size_t index = 0; index < globals.size(); ++index) {
    CAPTURE(index);
    CHECK(std::ranges::all_of(
        globals[index], [](std::byte value) { return value == std::byte{0}; }));
  }
}

// A previous session's shortcut, unlock notices, restrictions, loot and glyph
// style; vs_battle_initUi resets none of them.
void DirtyBattleProgramMenuState() {
  auto& state = VS::Menu::Framework::SessionState();
  state.shortcut_invoked = 2;
  state.opened_without_main_menu = 1;
  state.unlocked_break_art = 3;
  state.unlocked_battle_ability = 4;
  state.save_location_id = 5;
  state.action_restrictions = 0x40;
  state.main_menu_cursor_animation = 7;
  state.loot_lists = VS::Menu::Framework::LootListId{8};
  state.loot_entry = VS::Menu::Framework::LootEntryId{9};
  VS::Render::LiveFontStyle() = {.table_select = 1,
                                 .palette_offset = 2,
                                 .color = VS::Render::kMenuFontColor};
}

void CheckBattleProgramMenuStateCleared() {
  const auto& state = VS::Menu::Framework::SessionState();
  CHECK(state.shortcut_invoked == 0);
  CHECK(state.opened_without_main_menu == 0);
  CHECK(state.unlocked_break_art == 0);
  CHECK(state.unlocked_battle_ability == 0);
  CHECK(state.save_location_id == 0);
  CHECK(state.action_restrictions == 0);
  CHECK(state.main_menu_cursor_animation == 0);
  CHECK(state.loot_lists == VS::Menu::Framework::LootListId{});
  CHECK(state.loot_entry == VS::Menu::Framework::LootEntryId{});
}

void CheckFontStyleCleared() {
  const VS::Render::FontStyle& style = VS::Render::LiveFontStyle();
  CHECK(style.table_select == 0);
  CHECK(style.palette_offset == 0);
  CHECK(style.color == 0);
}

void CheckPurgeOverlayLoaded() {
  CHECK(VS::Effects::LiveLoadEffectPurgeOverlay() ==
        VS::Effects::LoadProgress::kDone);
  CHECK(VS::Effects::LoadLiveEffectResourceState().purge_overlay_loaded);
  CHECK(Content::overlayWorkspaceOwner != 0);
}

// Checks plugin 2 loads with no disc request left waiting or reading.
void CheckPluginLoadedWithoutDisc() {
  auto state = VS::Effects::LoadLiveEffectResourceState();
  VS::Effects::ConfigureEffectPluginLoad(state, 2);
  VS::Effects::SetEffectPluginLoadState(
      state, VS::Effects::PluginLoadState::kAcquireOverlay);
  VS::Effects::StoreLiveEffectResourceState(state);
  CHECK(VS::Effects::LiveUpdateEffectPluginLoading() ==
        VS::Effects::LoadProgress::kDone);
  CHECK(VS::Effects::LoadLiveEffectResourceState().plugin_state ==
        VS::Effects::PluginLoadState::kLoaded);
  CHECK(Content::discRequestCounts.waiting == 0);
  CHECK(Content::discRequestCounts.reading == 0);
  CHECK(Content::discDriveState.destination == nullptr);
}
}  // namespace

TEST_CASE("Live effect overlays and plugins load without a disc read",
          "[effect-overlay-images]") {
  const LiveEffectResourceFixture fixture;
  for (int visit = 0; visit < 2; ++visit) {
    CAPTURE(visit);
    CheckPurgeOverlayLoaded();
    CheckPluginLoadedWithoutDisc();
    VS::Effects::LiveAbandonEffectResourceLoads();
    CHECK_FALSE(
        VS::Effects::LoadLiveEffectResourceState().purge_overlay_loaded);
    CHECK(Content::overlayWorkspaceOwner == 0);
  }
}

TEST_CASE("Retired overlay slots cannot be resolved as module data",
          "[session][overlay-retirement]") {
  CHECK(Content::ResolveModuleAddress(Content::ModuleSymbols(), "SLUS_010.40",
                                      0x80010000U) == nullptr);
}

TEST_CASE("Live BATTLE.PRG reload restores its zero weather state",
          "[session][module-images][battle-image]") {
  const LiveDiscQueueFixture fixture;
  VS::Field::WeatherParticleRecord particles{};
  DirtyBattleProgramWeather(particles);
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* battle = BeginModuleImage(fiber, false);
  // The original's state changes only when the read lands.
  CHECK(VS::Event::LiveWeatherTween().intensity == 15);
  CHECK(VS::Field::weatherParticles == &particles);
  CompleteModuleImage(*battle);
  REQUIRE(fiber.Resume());
  auto* initialization =
      CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG"));
  CheckEventWeatherTweensRestored();
  CheckRoomWeatherRestored();
  CompleteModuleImage(*initialization);
  CHECK_FALSE(fiber.Resume());
  CHECK(fiber.Finished());
}

namespace {
struct BattleReloadFixture : LiveDiscQueueFixture {
  bool gameplay = VS::Boot::LiveSessionState().gameplay_active;
  decltype(VS::Battle::actors) actors = VS::Battle::actors;
  VS::Battle::Actor actor{};
  VS::Actors::SpawnedActor InstallActor() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors[2] = nullptr;
    REQUIRE(Content::CaptureModuleImageState() > 0);
    VS::Boot::LiveSessionState().gameplay_active = true;
    actor.id = 2;
    return VS::Actors::InstallLiveActorInstance(
        2, &actor, VS::Actors::ActorShape::kEquipped);
  }
  ~BattleReloadFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = actors;
    VS::Boot::LiveSessionState().gameplay_active = gameplay;
  }
};
}  // namespace

TEST_CASE("A battle reload cancels actor ownership before replacing slot data",
          "[session][module-images][battle-image][actor-reload]") {
  BattleReloadFixture fixture;
  const auto id = fixture.InstallActor();
  REQUIRE(id != VS::Actors::SpawnedActor::kNone);
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* battle = BeginModuleImage(fiber, false);
  CHECK(VS::Actors::ResolveLiveActorAllocation(id) == &fixture.actor);
  const VS::test_support::ChannelWarnings warnings("actors");
  CompleteModuleImage(*battle);
  REQUIRE(fiber.Resume());
  CHECK(VS::Actors::ResolveLiveActorAllocation(id) == nullptr);
  CHECK(VS::Battle::actors[2] == nullptr);
  CHECK(warnings.messages.empty());
  CompleteModuleImage(
      *CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG")));
  CHECK_FALSE(fiber.Resume());
}

TEST_CASE("Live BATTLE.PRG load restores the captured image state",
          "[session][module-images][battle-image]") {
  const LiveDiscQueueFixture fixture;
  VS::Field::roomAnimationTicks = 0;
  std::ranges::fill(VS::Event::scriptControlledActors, char{0});
  VS::Field::matchingDoorRecords.doors.clear();
  REQUIRE(Content::CaptureModuleImageState() > 0);
  // State a previous session left: the weather drift clock, script-held
  // actors and a door match.
  VS::Field::roomAnimationTicks = 0x53E;
  VS::Event::scriptControlledActors[2] = 1;
  VS::Field::matchingDoorRecords.doors.emplace_back();
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* battle = BeginModuleImage(fiber, false);
  CHECK(VS::Field::roomAnimationTicks == 0x53E);
  CompleteModuleImage(*battle);
  REQUIRE(fiber.Resume());
  auto* initialization =
      CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG"));
  CHECK(VS::Field::roomAnimationTicks == 0);
  CHECK(std::ranges::all_of(VS::Event::scriptControlledActors,
                            [](char held) { return held == 0; }));
  CHECK(VS::Field::matchingDoorRecords.doors.empty());
  CompleteModuleImage(*initialization);
  CHECK_FALSE(fiber.Resume());
  CHECK(fiber.Finished());
}

TEST_CASE("Live BATTLE.PRG load restores its live scalar globals",
          "[session][module-images][battle-image]") {
  const LiveDiscQueueFixture fixture;
  const auto globals = BattleProgramScalarGlobals();
  FillGlobals(globals, std::byte{0});
  const auto frame_styles = std::to_array(VS::Event::textBoxFrameStyles);
  REQUIRE(Content::CaptureModuleImageState() > 0);
  // A previous session's door, minimap, HUD, script and targeting values.
  FillGlobals(globals, std::byte{0x5A});
  std::uint8_t event_frame = 0;
  std::ranges::fill(VS::Event::textBoxFrameStyles, &event_frame);
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* battle = BeginModuleImage(fiber, false);
  CHECK(VS::Event::eventId == 0x5A5A);
  CompleteModuleImage(*battle);
  REQUIRE(fiber.Resume());
  auto* initialization =
      CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG"));
  CheckGlobalsZero(globals);
  CHECK(std::ranges::equal(VS::Event::textBoxFrameStyles, frame_styles));
  CompleteModuleImage(*initialization);
  CHECK_FALSE(fiber.Resume());
  CHECK(fiber.Finished());
}

TEST_CASE("Live BATTLE.PRG load clears the menu state its image held",
          "[session][module-images][battle-image]") {
  const LiveDiscQueueFixture fixture;
  REQUIRE(Content::CaptureModuleImageState() > 0);
  DirtyBattleProgramMenuState();
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* battle = BeginModuleImage(fiber, false);
  CHECK(VS::Menu::Framework::SessionState().action_restrictions == 0x40);
  CompleteModuleImage(*battle);
  REQUIRE(fiber.Resume());
  auto* initialization =
      CurrentModuleImage(Content::disc::Locate("BATTLE/INITBTL.PRG"));
  CheckBattleProgramMenuStateCleared();
  CheckFontStyleCleared();
  CompleteModuleImage(*initialization);
  CHECK_FALSE(fiber.Resume());
  CHECK(fiber.Finished());
}

TEST_CASE("Live module image cancellation retires queued and active writes",
          "[session][module-images]") {
  const bool initialization = GENERATE(false, true);
  const bool reading = GENERATE(false, true);
  const LiveDiscQueueFixture fixture;
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* request = BeginModuleImage(fiber, initialization);
  if (reading) ArmImageWrite(*request);
  fiber.Cancel();
  CHECK(fiber.Cancelled());
  CheckCancelledModuleImage(*request, reading);
  Content::CancelLiveDiscRequest(request);
  Content::ReleaseLiveDiscRequest(request);
}

TEST_CASE("Live module image reads complete in order on repeated entry",
          "[session][module-images]") {
  const LiveDiscQueueFixture fixture;
  for (int visit = 0; visit < 2; ++visit) {
    VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
    auto* request = BeginModuleImage(fiber, true);
    CompleteModuleImage(*request);
    CHECK_FALSE(fiber.Resume());
    CHECK(fiber.Finished());
    CheckCancelledModuleImage(*request, false);
  }
}

TEST_CASE("Live module image cancellation preserves a reused request",
          "[session][module-images]") {
  const bool initialization = GENERATE(false, true);
  const LiveDiscQueueFixture fixture;
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* previous = BeginModuleImage(fiber, initialization);
  ArmImageWrite(*previous);
  Content::ReleaseLiveDiscRequest(previous);
  const Content::DiscFile file{.lba = 0, .size = 8};
  auto* other = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(other == previous);
  std::array<std::byte, 8> bytes{};
  Content::EnqueueLiveDiscRequest(other, bytes.data());
  const auto generation = Content::LiveDiscRequestGeneration(other);
  fiber.Cancel();
  CheckForeignImageRequest(*other, generation, bytes.data());
  Content::CancelLiveDiscRequest(other);
  Content::ReleaseLiveDiscRequest(other);
  if (Content::discDriveState.destination != nullptr) {
    Content::CancelLiveDiscRead(Content::discDriveState.destination);
  }
}

TEST_CASE("Live module images reject a reused loaded request",
          "[session][module-images]") {
  const bool initialization = GENERATE(false, true);
  const LiveDiscQueueFixture fixture;
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* previous = BeginModuleImage(fiber, initialization);
  Content::CancelLiveDiscRequest(previous);
  Content::ReleaseLiveDiscRequest(previous);
  const Content::DiscFile file{.lba = 0, .size = 8};
  auto* other = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(other == previous);
  other->state = DiscRequestState::kLoaded;
  const auto generation = Content::LiveDiscRequestGeneration(other);
  CHECK_THROWS_AS(fiber.Resume(), std::runtime_error);
  CHECK(Content::LiveDiscRequestGeneration(other) == generation);
  CHECK(other->state == DiscRequestState::kLoaded);
  fiber.Cancel();
  Content::CancelLiveDiscRequest(other);
  Content::ReleaseLiveDiscRequest(other);
}

TEST_CASE("Live module read failures unwind the owned request",
          "[session][module-images]") {
  const bool initialization = GENERATE(false, true);
  const LiveDiscQueueFixture fixture;
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  auto* request = BeginModuleImage(fiber, initialization);
  Content::CancelLiveDiscRequest(request);
  CHECK_THROWS_AS(fiber.Resume(), std::runtime_error);
  CHECK(fiber.Finished());
  CheckCancelledModuleImage(*request, false);
}

TEST_CASE("Live module fallback cancellation preserves the full queue",
          "[session][module-images]") {
  const LiveDiscQueueFixture fixture;
  const auto generations = ReserveImageForeignRequests();
  const auto records = Content::LiveRefusedDiscRecordsInUse();
  VS::Platform::GameFiber fiber(VS::Boot::LoadBattleOverlaysLive);
  REQUIRE(fiber.Resume());
  CHECK(Content::LiveDiscState() == DiscDriveState::kReadInit);
  CHECK(Content::discDriveState.destination != nullptr);
  fiber.Cancel();
  CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
  CHECK(Content::discDriveState.destination == nullptr);
  CHECK(Content::LiveRefusedDiscRecordsInUse() == records);
  ReleaseImageForeignRequests(generations);
  Content::ClearLiveDiscReadError();
}

TEST_CASE("Disc images retain independent completed bytes",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscImage first;
  Content::DiscImage second;
  CompleteImage(first, 8, std::byte{0x23});
  CompleteImage(second, 16, std::byte{0x55});
  CHECK(std::ranges::all_of(
      first.Bytes(), [](std::byte value) { return value == std::byte{0x23}; }));
  first.Reset();
  CHECK(first.Bytes().empty());
  CHECK(second.Bytes().size() == 16);
  CHECK(std::ranges::all_of(second.Bytes(), [](std::byte value) {
    return value == std::byte{0x55};
  }));
  CHECK(Content::discRequestCounts.waiting == 0);
}

TEST_CASE("Disc read tokens reject a replaced lease",
          "[content][disc-image][disc-read-lease]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 8> first{};
  std::array<std::byte, 8> second{};
  Content::DiscReadLease read;
  const auto previous = read.Allocate({.bytes = 8});
  REQUIRE(read.Enqueue(previous, first));
  auto* request = read.Request();
  REQUIRE(request != nullptr);
  ArmImageWrite(*request);
  const auto current = read.Allocate({.bytes = 8});
  REQUIRE(current > previous);
  REQUIRE(read.Enqueue(current, second));
  CHECK(read.Status(previous) == DiscRequestState::kError);
  CHECK_FALSE(read.Release(previous));
  CHECK(read.Status(current) == DiscRequestState::kEnqueued);
  CHECK(Content::discRequestCounts.waiting == 1);
}

TEST_CASE("Disc read leases reject undersized destinations before writes",
          "[content][disc-image][disc-read-lease]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscReadLease read;
  std::array<std::byte, 4> bytes{};
  SECTION("queued") {
    const auto token = read.Allocate({.bytes = 8});
    REQUIRE(token != 0);
    CHECK_FALSE(read.Enqueue(token, bytes));
    CHECK(read.Status(token) == DiscRequestState::kAllocated);
  }
  SECTION("full queue") {
    const auto generations = ReserveImageForeignRequests();
    REQUIRE(read.Allocate({.bytes = 8}) == 0);
    CHECK(read.CompleteRefused(bytes) == 0);
    ReleaseImageForeignRequests(generations);
  }
  CHECK(Content::discRequestCounts.waiting == 0);
  CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
}

TEST_CASE("Disc image replacement stops a deferred write before resizing",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscImage image;
  auto* previous = QueueImage(image, 8);
  const auto generation = Content::LiveDiscRequestGeneration(previous);
  ArmImageWrite(*previous);
  auto* next = image.Allocate({.sector = 0, .bytes = 64});
  REQUIRE(next != nullptr);
  CHECK(Content::LiveDiscRequestGeneration(next) > generation);
  CHECK(image.Bytes().size() == 64);
  CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
  CHECK(Content::discDriveState.destination == nullptr);
  CHECK(Content::discRequestCounts.reading == 0);
  CHECK(Content::discRequestCounts.waiting == 0);
  REQUIRE(image.Enqueue(next, true));
  CHECK(Content::discRequestCounts.waiting == 1);
}

TEST_CASE("Disc image cleanup stops its write without releasing a reused slot",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscImage image;
  auto* previous = QueueImage(image, 8);
  ArmImageWrite(*previous);
  Content::ReleaseLiveDiscRequest(previous);
  const Content::DiscFile file{.lba = 0, .size = 8};
  auto* other = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(other != nullptr);
  REQUIRE(other == previous);
  const auto generation = Content::LiveDiscRequestGeneration(other);
  std::array<std::byte, 8> destination{};
  Content::EnqueueLiveDiscRequest(other, destination.data());
  CHECK_FALSE(image.Loaded(previous));
  CHECK_FALSE(image.ReleaseRead(previous));
  image.Reset();
  CheckForeignImageRequest(*other, generation, destination.data());
  Content::CancelLiveDiscRequest(other);
  Content::ReleaseLiveDiscRequest(other);
}

TEST_CASE("Disc images refuse invalid extents without queueing a write",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscImage image;
  for (const DiscFileExtent file : {DiscFileExtent{.bytes = -1},
                                    DiscFileExtent{.sector = -1, .bytes = 8}}) {
    CHECK(image.Allocate(file) == nullptr);
    CHECK(image.Bytes().empty());
    CHECK(Content::discRequestCounts.waiting == 0);
    CHECK(image.CompleteRefused() == nullptr);
  }
}

TEST_CASE("Disc images preserve empty module read completion",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  Content::DiscImage image;
  auto* request = QueueImage(image, 0);
  Content::UpdateLiveDiscQueue();
  Content::UpdateLiveDiscQueue();
  CHECK(image.Loaded(request));
  CHECK(image.Bytes().empty());
  CHECK(image.ReleaseRead(request));
  CHECK(Content::discRequestCounts.waiting == 0);
  CHECK(Content::discRequestCounts.reading == 0);
}

TEST_CASE("Disc image refusal records retire without freeing full queue slots",
          "[content][disc-image]") {
  const LiveDiscQueueFixture fixture;
  const auto generations = ReserveImageForeignRequests();
  const auto records = Content::LiveRefusedDiscRecordsInUse();
  Content::DiscImage image;
  REQUIRE(image.Allocate({.sector = 0, .bytes = 0}) == nullptr);
  auto* refused = image.CompleteRefused();
  REQUIRE(refused != nullptr);
  CHECK(image.Loaded(refused));
  CHECK(Content::LiveRefusedDiscRecordsInUse() == records + 1);
  image.Reset();
  CHECK(Content::LiveRefusedDiscRecordsInUse() == records);
  ReleaseImageForeignRequests(generations);
  Content::ClearLiveDiscReadError();
}

namespace {
namespace menu = VS::Menu::Framework;
namespace distortion = VS::Effects::ScreenDistortion;
enum class OverlayTarget : std::uint8_t { kMain = 0, kSubmenu = 3, kScreen };

struct LiveOverlayFixture {
  LiveDiscQueueFixture queue;
  menu_session_tests::SavedMenuState state;
  menu_session_tests::SavedWorkspace workspace;
  VS::Effects::LiveScreenEffectOverlay defaults =
      VS::Effects::screenEffectDefaults;
  VS::Effects::LiveScreenEffectOverlay* active =
      VS::Effects::screenEffectOverlay;
  char owner = Content::overlayWorkspaceOwner;
  // No mounted data on the first attempt. Mount just the requested sectors
  // on retry so both completions come from the actual deferred drive.
  VS::test_support::ScratchDataRoot data{"test-overlay-retry"};
  OverlayTarget target;

  explicit LiveOverlayFixture(OverlayTarget requested) : target(requested) {
    menu::SessionWorkspace() = {};
    VS::Effects::screenEffectOverlay = nullptr;
    menu::ResetLiveBattleProgramState();
    menu::SessionState().loaded_sub_menu = -1;
    Content::overlayWorkspaceOwner = 0;
  }
  LiveOverlayFixture(const LiveOverlayFixture&) = delete;
  LiveOverlayFixture& operator=(const LiveOverlayFixture&) = delete;
  LiveOverlayFixture(LiveOverlayFixture&&) = delete;
  LiveOverlayFixture& operator=(LiveOverlayFixture&&) = delete;
  ~LiveOverlayFixture() {
    menu::ResetLiveBattleProgramState();
    VS::Effects::screenEffectOverlay = active;
    VS::Effects::screenEffectDefaults = defaults;
    Content::overlayWorkspaceOwner = owner;
  }

  Content::DiscQueueSlot* Begin() const {
    if (target == OverlayTarget::kScreen) {
      distortion::AcquireLiveScreenOverlay();
      return VS::Effects::screenEffectDefaults.slot;
    }
    auto& session = menu::SessionState();
    session.control.current_menu = static_cast<std::uint8_t>(target);
    session.opened_without_main_menu = 1;
    session.action_selection.menu_status = 1;
    REQUIRE(menu::LoadLiveMenuOverlay(static_cast<int>(target)) == 0);
    return menu::MenuOverlayRequest();
  }

  void Poll(bool success) const {
    if (target == OverlayTarget::kScreen) {
      distortion::DrawLiveScreenOverlay();
      CHECK((VS::Effects::screenEffectOverlay != nullptr) == success);
      CHECK(VS::Effects::screenEffectDefaults.loading == 0);
      CHECK(VS::Effects::screenEffectDefaults.slot == nullptr);
    } else {
      CHECK(menu::LoadLiveMenuOverlay(static_cast<int>(target)) ==
            (success ? 1 : -1));
      CHECK(menu::SessionState().control.loading == 0);
      CHECK(menu::MenuOverlayRequest() == nullptr);
    }
  }

  void MountImage() const {
    const auto file = target == OverlayTarget::kScreen
                          ? Content::disc::Locate("GIM/SCREFF2.PRG")
                          : (target == OverlayTarget::kMain
                                 ? Content::disc::Locate("MENU/MAINMENU.PRG")
                                 : Content::disc::Locate("MENU/MENU2.PRG"));
    data.Write(Content::DataStore::ManifestName,
               std::format("lba\tsize\tform\tpath\n{}\t{}\traw\tTEST.BIN\n",
                           file.lba, file.size));
    data.Write("disc/TEST.BIN",
               std::string(static_cast<std::size_t>(file.size), 'x'));
    data.Open();
  }

  void Retry(const Content::DiscFile& file, std::uint64_t previous) const {
    MountImage();
    auto* request = Begin();
    REQUIRE(request != nullptr);
    CHECK(Content::LiveDiscRequestGeneration(request) > previous);
    CHECK(request->file.lba == file.lba);
    Content::UpdateLiveDiscQueue();
    Content::UpdateLiveDiscQueue();
    REQUIRE(request->state == DiscRequestState::kLoaded);
    Poll(true);
    CheckCancelledModuleImage(*request, true);
  }

  void FullQueueRead(bool success) const {
    const auto records = Content::LiveRefusedDiscRecordsInUse();
    if (target == OverlayTarget::kScreen) {
      auto* fallback = Begin();
      REQUIRE(fallback != nullptr);
      REQUIRE(fallback->state ==
              (success ? DiscRequestState::kLoaded : DiscRequestState::kError));
      CHECK(Content::LiveRefusedDiscRecordsInUse() == records + 1);
      Poll(success);
      CHECK(Content::LiveDiscRequestGeneration(fallback) == 0);
    } else {
      // Menus poll the blocking fallback on the same frame it begins.
      menu::SessionState().opened_without_main_menu = 1;
      Poll(success);
      CHECK(menu::SessionState().loaded_sub_menu ==
            (success ? static_cast<int>(target) : -1));
    }
    CHECK(Content::LiveRefusedDiscRecordsInUse() == records);
  }
};
}  // namespace

TEST_CASE("Live overlays retire a deferred read error and retry the same file",
          "[disc-failure][overlay-failure]") {
  const auto target = GENERATE(OverlayTarget::kMain, OverlayTarget::kSubmenu,
                               OverlayTarget::kScreen);
  const LiveOverlayFixture fixture(target);
  auto* request = fixture.Begin();
  REQUIRE(request != nullptr);
  const auto generation = Content::LiveDiscRequestGeneration(request);
  const auto file = request->file;
  REQUIRE(request->state == DiscRequestState::kEnqueued);
  Content::UpdateLiveDiscQueue();
  REQUIRE(request->state == DiscRequestState::kError);
  fixture.Poll(false);
  CHECK(Content::overlayWorkspaceOwner == 0);
  CheckCancelledModuleImage(*request, true);
  fixture.Retry(file, generation);
}

TEST_CASE("Failed full-queue overlays retire only their fallback record",
          "[disc-failure][overlay-failure]") {
  const auto target = GENERATE(OverlayTarget::kMain, OverlayTarget::kSubmenu,
                               OverlayTarget::kScreen);
  const LiveOverlayFixture fixture(target);
  const auto generations = ReserveImageForeignRequests();
  const auto refusals = Content::LiveDiscRequestRefusals();
  fixture.FullQueueRead(false);
  CHECK(Content::LiveDiscRequestRefusals() == refusals + 1);
  CHECK(Content::LiveDiscState() == DiscDriveState::kIdle);
  CHECK(Content::discDriveState.destination == nullptr);
  fixture.MountImage();
  fixture.FullQueueRead(true);
  CHECK(Content::LiveDiscRequestRefusals() == refusals + 2);
  CHECK(Content::discRequestCounts.waiting == 0);
  CHECK(Content::discRequestCounts.reading == 0);
  ReleaseImageForeignRequests(generations);
}

TEST_CASE("Overlay reset stops a deferred write even after slot reuse",
          "[disc-cancel][overlay-failure]") {
  const auto target = GENERATE(OverlayTarget::kMain, OverlayTarget::kSubmenu,
                               OverlayTarget::kScreen);
  const bool reuse = GENERATE(false, true);
  const LiveOverlayFixture fixture(target);
  auto* request = fixture.Begin();
  REQUIRE(request != nullptr);
  ArmImageWrite(*request);
  std::array<std::byte, 8> bytes{};
  if (reuse) {
    Content::ReleaseLiveDiscRequest(request);
    REQUIRE(QueueLiveRead({.lba = 0, .size = 8}, bytes) == request);
  }
  const auto generation = Content::LiveDiscRequestGeneration(request);
  menu::ResetLiveBattleProgramState();
  menu::ResetLiveBattleProgramState();
  Content::UpdateLiveDiscCommands();
  CHECK(menu::MenuOverlayRequest() == nullptr);
  CHECK(menu::SessionState().control.loading == 0);
  CHECK(VS::Effects::screenEffectOverlay == nullptr);
  CHECK(Content::overlayWorkspaceOwner == 0);
  if (reuse) {
    CheckForeignImageRequest(*request, generation, bytes.data());
    Content::CancelLiveDiscRequest(request);
    Content::ReleaseLiveDiscRequest(request);
  } else {
    CheckCancelledModuleImage(*request, true);
  }
}

TEST_CASE("Live cancellation leaves another deferred destination armed",
          "[content][disc-queue][disc-cancel]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 8> canceled{};
  std::array<std::byte, 8> other{};
  const VS::Content::DiscFile file{.lba = -1, .size = 8};
  auto* request = QueueLiveRead(file, canceled);
  REQUIRE(Content::BeginLiveDiscRead(file.lba, file.size, other.data()));
  REQUIRE(Content::CancelLiveDiscWrites(canceled));
  CHECK(request->state == VS::Content::DiscRequestState::kError);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kReadInit);
  CHECK(VS::Content::discDriveState.destination == other.data());
  CHECK(VS::Content::discDriveState.byte_count == file.size);
  CHECK(VS::Content::discDriveState.sector_count == 1);
}

TEST_CASE("Live repeated cancellation preserves completed handles and counts",
          "[content][disc-queue][disc-cancel]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 8> bytes{};
  const VS::Content::DiscFile file{.lba = 0, .size = 0};
  auto* completed = QueueLiveRead(file, bytes);
  auto* pending = Content::AllocateLiveDiscRequest(&file);
  REQUIRE(pending != nullptr);
  Content::UpdateLiveDiscQueue();
  Content::UpdateLiveDiscQueue();
  REQUIRE(completed->state == VS::Content::DiscRequestState::kLoaded);
  Content::EnqueueLiveDiscRequest(pending, bytes.data());
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  CHECK(completed->state == VS::Content::DiscRequestState::kLoaded);
  CHECK(pending->state == VS::Content::DiscRequestState::kError);
  CHECK(VS::Content::discRequestCounts.reading == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 0);
}

TEST_CASE("Live cancellation drops an old destination without stopping XA",
          "[content][disc-queue][disc-cancel]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 8> bytes{};
  VS::Content::discDriveState.destination = bytes.data();
  VS::Content::discDriveState.state = VS::Content::DiscDriveState::kStreamXa;
  VS::Content::discDriveState.byte_count = 99;
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kStreamXa);
  CHECK(VS::Content::discDriveState.destination == nullptr);
  CHECK(VS::Content::discDriveState.byte_count == 99);
  CHECK_FALSE(Content::CancelLiveDiscWrites({}));
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kStreamXa);
}

TEST_CASE("Live completion belongs to one generation and excludes cancellation",
          "[content][disc-queue][disc-cancel]") {
  const LiveDiscQueueFixture fixture;
  std::array<std::byte, 1> bytes{};
  REQUIRE(Content::BeginLiveDiscRead(0, 0, bytes.data()));
  const auto first = Content::LiveDiscReadGeneration();
  CHECK_FALSE(Content::LiveDiscReadCompleted(first));
  Content::UpdateLiveDiscCommands();
  CHECK(Content::LiveDiscReadCompleted(first));
  REQUIRE(Content::BeginLiveDiscRead(0, 0, bytes.data()));
  const auto second = Content::LiveDiscReadGeneration();
  CHECK(second != first);
  CHECK_FALSE(Content::LiveDiscReadCompleted(first));
  REQUIRE(Content::CancelLiveDiscWrites(bytes));
  Content::UpdateLiveDiscCommands();
  CHECK_FALSE(Content::LiveDiscReadCompleted(second));
}

TEST_CASE("Live nonempty reads refuse a null destination without arming",
          "[content][disc-queue][disc-failure]") {
  const LiveDiscQueueFixture fixture;
  const auto generation = Content::LiveDiscReadGeneration();
  CHECK_FALSE(Content::BeginLiveDiscRead(0, 1, nullptr));
  CHECK(Content::LiveDiscReadGeneration() == generation);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
}

TEST_CASE("Live disc queue binding commits enqueues and initialization",
          "[content-slice][content][disc-queue]") {
  const LiveDiscQueueFixture fixture;
  const VS::Content::DiscFile file{.lba = 300, .size = 4096};
  std::array<std::uint8_t, 16> buffer{};
  VS::Content::DiscQueueSlot* const first =
      Content::AllocateLiveDiscRequest(&file);
  VS::Content::DiscQueueSlot* const second =
      Content::AllocateLiveDiscRequest(&file);
  REQUIRE(first == &VS::Content::discRequestSlots[0]);
  REQUIRE(second == &VS::Content::discRequestSlots[1]);
  Content::EnqueueLiveDiscRequest(first, buffer.data());
  Content::EnqueueLivePriorityDiscRequest(second, nullptr);
  CHECK(first->state == VS::Content::DiscRequestState::kEnqueued);
  CHECK(first->destination == buffer.data());
  CHECK(first->priority == 1);
  CHECK(second->priority == 0);
  CHECK(VS::Content::discRequestCounts.waiting == 2);
  Content::InitializeLiveDiscQueue();
  CHECK(VS::Content::discRequestCounts.waiting == 0);
  CHECK(first->state == VS::Content::DiscRequestState::kFree);
}

TEST_CASE("Live disc drive binding commits seek, read and XA interrupts",
          "[content-slice][content][disc-queue]") {
  const LiveDiscQueueFixture fixture;
  VS::Content::discDriveState.state = VS::Content::DiscDriveState::kSeekReady;
  Content::HandleLiveSeekCommandInterrupt(2);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
  Content::HandleLiveReadCommandInterrupt(5);
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kReadError);
  Content::ClearLiveDiscReadError();
  CHECK(Content::LiveDiscState() == VS::Content::DiscDriveState::kIdle);
  const std::array<std::uint8_t, 8> result{0, 0x12, 0, 3, 4, 0, 0, 9};
  const std::array<int, 4> saved_xa{
      VS::Content::legacyXaReadyBcdField, VS::Content::legacyXaReadyByteThree,
      VS::Content::legacyXaReadyByteFour, VS::Content::xaReadyMetadataWord};
  Content::HandleLiveXaReadyInterrupt(1, result);
  CHECK(VS::Content::legacyXaReadyBcdField == 12);
  CHECK(VS::Content::xaReadyMetadataWord == 9);
  VS::Content::legacyXaReadyBcdField = saved_xa[0];
  VS::Content::legacyXaReadyByteThree = saved_xa[1];
  VS::Content::legacyXaReadyByteFour = saved_xa[2];
  VS::Content::xaReadyMetadataWord = saved_xa[3];
}
