#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "Content/CdDrive.hpp"

namespace VS::Content {

struct DiscQueueSlot;

// Owns a request, not its destination. The borrowed bytes must remain alive
// until Release or Reset has stopped every write to them.
class DiscReadLease final {
 public:
  DiscReadLease() = default;
  ~DiscReadLease();
  DiscReadLease(const DiscReadLease&) = delete;
  DiscReadLease& operator=(const DiscReadLease&) = delete;
  DiscReadLease(DiscReadLease&&) = delete;
  DiscReadLease& operator=(DiscReadLease&&) = delete;

  [[nodiscard]] std::uint64_t Allocate(DiscFileExtent file);
  [[nodiscard]] bool Enqueue(std::uint64_t token,
                             std::span<std::byte> destination,
                             bool priority = false);
  [[nodiscard]] std::uint64_t CompleteRefused(std::span<std::byte> destination);
  [[nodiscard]] DiscRequestState Status(std::uint64_t token) const;
  [[nodiscard]] bool Release(std::uint64_t token);
  void Reset();

  [[nodiscard]] std::uint64_t Token() const { return generation_; }
  [[nodiscard]] DiscQueueSlot* Request() const { return request_; }

 private:
  [[nodiscard]] bool Matches(std::uint64_t token) const;
  [[nodiscard]] bool SetDestination(std::span<std::byte> destination);
  std::uint64_t Capture(DiscQueueSlot* request);

  DiscFileExtent file_{};
  std::span<std::byte> destination_;
  DiscQueueSlot* request_ = nullptr;
  std::uint64_t generation_ = 0;
  bool refused_ = false;
};

}  // namespace VS::Content
