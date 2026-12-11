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
  bytes_.resize(static_cast<std::size_t>(file.bytes));
  static_cast<void>(read_.Allocate(file));
  return read_.Request();
}

bool DiscImage::Enqueue(DiscQueueSlot* request, bool priority) {
  if (!Matches(request)) {
    Core::LogError("content", "disc image enqueue refused: invalid read");
    return false;
  }
  return read_.Enqueue(read_.Token(), bytes_, priority);
}

DiscQueueSlot* DiscImage::CompleteRefused() {
  if (read_.CompleteRefused(bytes_) == 0) return nullptr;
  return read_.Request();
}

DiscRequestState DiscImage::Status(const DiscQueueSlot* request) const {
  if (!Matches(request)) {
    Core::LogError("content", "disc image poll refused: missing or stale read");
    return DiscRequestState::kError;
  }
  return read_.Status(read_.Token());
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
  return read_.Release(read_.Token());
}

void DiscImage::Reset() {
  read_.Reset();
  if (!bytes_.empty()) {
    static_cast<void>(CancelLiveDiscWrites(bytes_));
  }
  std::vector<std::byte>().swap(bytes_);
}

bool DiscImage::Matches(const DiscQueueSlot* request) const {
  return request != nullptr && request == read_.Request() && read_.Token() != 0;
}

}  // namespace VS::Content
