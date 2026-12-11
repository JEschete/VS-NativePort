#include "Content/DiscReadLease.hpp"

#include "Content/CdDriveLive.hpp"
#include "Core/Log.hpp"

namespace VS::Content {

DiscReadLease::~DiscReadLease() { Reset(); }

std::uint64_t DiscReadLease::Allocate(DiscFileExtent file) {
  Reset();
  file_ = file;
  Capture(AllocateLiveDiscRequest(file));
  refused_ = request_ == nullptr;
  return generation_;
}

bool DiscReadLease::Enqueue(std::uint64_t token,
                            std::span<std::byte> destination, bool priority) {
  if (!Matches(token) ||
      LiveDiscRequestStatus(request_) != DiscRequestState::kAllocated) {
    Core::LogError("content", "disc read enqueue refused: invalid token");
    return false;
  }
  if (!SetDestination(destination)) return false;
  if (priority) {
    EnqueueLivePriorityDiscRequest(request_, destination_.data());
  } else {
    EnqueueLiveDiscRequest(request_, destination_.data());
  }
  return true;
}

std::uint64_t DiscReadLease::CompleteRefused(std::span<std::byte> destination) {
  if (!refused_) {
    Core::LogError("content", "disc read fallback refused: no refused read");
    return 0;
  }
  if (!SetDestination(destination)) return 0;
  refused_ = false;
  return Capture(CompleteLiveRefusedDiscRequest(file_, destination_.data()));
}

DiscRequestState DiscReadLease::Status(std::uint64_t token) const {
  if (!Matches(token)) {
    Core::LogError("content", "disc read poll refused: missing or stale token");
    return DiscRequestState::kError;
  }
  return LiveDiscRequestStatus(request_);
}

bool DiscReadLease::Release(std::uint64_t token) {
  if (token == 0 || token != generation_) {
    Core::LogError("content", "disc read release refused: invalid token");
    return false;
  }
  const bool matched = Matches(token);
  if (!matched) {
    Core::LogError("content", "disc read release refused: reused request");
  }
  Reset();
  return matched;
}

void DiscReadLease::Reset() {
  if (Matches(generation_)) {
    CancelLiveDiscRequest(request_);
    ReleaseLiveDiscRequest(request_);
  }
  if (!destination_.empty()) {
    static_cast<void>(CancelLiveDiscWrites(destination_));
  }
  request_ = nullptr;
  generation_ = 0;
  destination_ = {};
  file_ = {};
  refused_ = false;
}

bool DiscReadLease::Matches(std::uint64_t token) const {
  return request_ != nullptr && token != 0 && token == generation_ &&
         LiveDiscRequestGeneration(request_) == token;
}

bool DiscReadLease::SetDestination(std::span<std::byte> destination) {
  if (file_.bytes < 0 ||
      static_cast<std::size_t>(file_.bytes) > destination.size()) {
    Core::LogError("content", "disc read refused: destination is too small");
    return false;
  }
  destination_ = destination;
  return true;
}

std::uint64_t DiscReadLease::Capture(DiscQueueSlot* request) {
  request_ = request;
  generation_ = request != nullptr ? LiveDiscRequestGeneration(request) : 0;
  return generation_;
}

}  // namespace VS::Content
