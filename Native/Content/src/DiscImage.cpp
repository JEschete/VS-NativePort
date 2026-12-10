#include "Content/DiscImage.hpp"

#include <vector>

#include "Content/CdDriveLive.hpp"
#include "Core/Log.hpp"

namespace VS::Content {

DiscImage::~DiscImage() { Reset(); }

DiscQueueSlot* DiscImage::Allocate(DiscFileExtent file) {
  Reset();
  if (file.bytes < 0 || file.sector < 0 ||
      (file.asset.Valid() && file.sector != 0)) {
    Core::LogError("content", "disc image refused: invalid file extent");
    return nullptr;
  }
  file_ = file;
  bytes_.resize(static_cast<std::size_t>(file.bytes));
  Capture(AllocateLiveDiscRequest(file));
  refused_ = request_ == nullptr;
  return request_;
}

bool DiscImage::Enqueue(DiscQueueSlot* request, bool priority) {
  if (!Matches(request) ||
      LiveDiscRequestStatus(request) != DiscRequestState::kAllocated) {
    Core::LogError("content", "disc image enqueue refused: invalid read");
    return false;
  }
  if (priority) {
    EnqueueLivePriorityDiscRequest(request, bytes_.data());
  } else {
    EnqueueLiveDiscRequest(request, bytes_.data());
  }
  return true;
}

DiscQueueSlot* DiscImage::CompleteRefused() {
  if (!refused_) {
    Core::LogError("content", "disc image fallback refused: no refused read");
    return nullptr;
  }
  refused_ = false;
  return Capture(CompleteLiveRefusedDiscRequest(file_, bytes_.data()));
}

DiscRequestState DiscImage::Status(const DiscQueueSlot* request) const {
  if (!Matches(request)) {
    Core::LogError("content", "disc image poll refused: missing or stale read");
    return DiscRequestState::kError;
  }
  return LiveDiscRequestStatus(request);
}

bool DiscImage::Loaded(const DiscQueueSlot* request) const {
  return Status(request) == DiscRequestState::kLoaded;
}

bool DiscImage::ReleaseRead(DiscQueueSlot* request) {
  if (!Matches(request)) {
    Core::LogError("content",
                   "disc image release refused: missing or stale read");
    return false;
  }
  RetireRead();
  return true;
}

void DiscImage::Reset() {
  RetireRead();
  if (!bytes_.empty()) {
    static_cast<void>(CancelLiveDiscWrites(bytes_));
  }
  std::vector<std::byte>().swap(bytes_);
  file_ = {};
  refused_ = false;
}

bool DiscImage::Matches(const DiscQueueSlot* request) const {
  return request != nullptr && request == request_ && generation_ != 0 &&
         LiveDiscRequestGeneration(request) == generation_;
}

DiscQueueSlot* DiscImage::Capture(DiscQueueSlot* request) {
  request_ = request;
  generation_ = request != nullptr ? LiveDiscRequestGeneration(request) : 0;
  return request;
}

void DiscImage::RetireRead() {
  if (Matches(request_)) {
    CancelLiveDiscRequest(request_);
    ReleaseLiveDiscRequest(request_);
  }
  request_ = nullptr;
  generation_ = 0;
}

}  // namespace VS::Content
