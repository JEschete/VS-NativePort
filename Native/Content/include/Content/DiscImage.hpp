#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Content/CdDrive.hpp"

namespace VS::Content {

struct DiscQueueSlot;

// Owns a file-sized destination and its queued or refused read. Replacement
// and destruction stop the owned allocation before releasing its bytes.
class DiscImage final {
 public:
  DiscImage() = default;
  ~DiscImage();
  DiscImage(const DiscImage&) = delete;
  DiscImage& operator=(const DiscImage&) = delete;
  DiscImage(DiscImage&&) = delete;
  DiscImage& operator=(DiscImage&&) = delete;

  [[nodiscard]] DiscQueueSlot* Allocate(DiscFileExtent file);
  [[nodiscard]] bool Enqueue(DiscQueueSlot* request, bool priority = false);
  [[nodiscard]] DiscQueueSlot* CompleteRefused();
  // Missing or stale requests are failures, not pending reads.
  [[nodiscard]] DiscRequestState Status(const DiscQueueSlot* request) const;
  [[nodiscard]] bool Loaded(const DiscQueueSlot* request) const;
  [[nodiscard]] bool ReleaseRead(DiscQueueSlot* request);
  void Reset();

  // ReleaseRead retains the bytes; Allocate and Reset invalidate this view.
  [[nodiscard]] std::span<const std::byte> Bytes() const { return bytes_; }

 private:
  [[nodiscard]] bool Matches(const DiscQueueSlot* request) const;
  DiscQueueSlot* Capture(DiscQueueSlot* request);
  void RetireRead();

  std::vector<std::byte> bytes_;
  DiscFileExtent file_{};
  DiscQueueSlot* request_ = nullptr;
  std::uint64_t generation_ = 0;
  bool refused_ = false;
};

}  // namespace VS::Content
