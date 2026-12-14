#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <vector>

#include "Event/RoomTriggers.hpp"
#include "Event/ScriptProgram.hpp"

namespace VS::Event {

enum class ScriptSourceError : std::uint8_t {
  kRegion,
  kMissingOwner,
  kExtent,
  kGenerationExhausted,
  kNoActiveUse,
  kUseDepth,
  kRetentionAllocation,
  kPreparedSource,
  kMissingScript,
};

// Keep this counter outside resettable module data; clearing a mount does not
// make any previously issued generation reusable.
[[nodiscard]] std::expected<std::uint64_t, ScriptSourceError>
NextScriptSourceGeneration(std::uint64_t& serial) noexcept;

using ScriptProgramLease = std::shared_ptr<const ScriptProgram>;

// Retains the program behind a mounted generation, including through an
// opcode callback which replaces the mount. Copies retain the same source;
// every newly prepared mount receives a fresh generation.
class ScriptSource {
 public:
  ScriptSource() = default;
  ScriptSource(const ScriptSource&) = default;
  ScriptSource& operator=(const ScriptSource&) = default;
  ScriptSource(ScriptSource&& other) noexcept;
  ScriptSource& operator=(ScriptSource&& other) noexcept;
  ~ScriptSource() = default;

  [[nodiscard]] static std::expected<ScriptSource, ScriptSourceError>
  FromProgram(ScriptRegion region, ScriptProgramLease program,
              std::uint64_t& serial) noexcept;
  // The room's entry script, in kEventScript; refuses a room without one.
  [[nodiscard]] static std::expected<ScriptSource, ScriptSourceError>
  FromRoomEntry(RoomEventLease room, std::uint64_t& serial) noexcept;
  // The room's door script at `entry`, in kDoorEvents; refuses an entry
  // without one.
  [[nodiscard]] static std::expected<ScriptSource, ScriptSourceError>
  FromRoomDoor(RoomEventLease room, std::size_t entry,
               std::uint64_t& serial) noexcept;

  // Null for an empty source.
  [[nodiscard]] const ScriptProgram* Program() const noexcept {
    return program_.get();
  }
  // The program, kept alive with its room sections.
  [[nodiscard]] const ScriptProgramLease& SharedProgram() const noexcept {
    return program_;
  }
  [[nodiscard]] std::uint64_t Generation() const noexcept {
    return generation_;
  }
  // Instruction `index` of this generation, or nothing past its end.
  [[nodiscard]] std::optional<ScriptLocation> At(
      std::uint32_t index) const noexcept;
  // The command at `location`, or null for another region or generation or
  // an index past the end.
  [[nodiscard]] const ScriptCommand* View(
      ScriptLocation location) const noexcept;

 private:
  ScriptSource(ScriptRegion region, ScriptProgramLease program,
               std::uint64_t generation) noexcept;
  ScriptRegion region_ = ScriptRegion::kNone;
  // A room's programs alias the complete room lease.
  ScriptProgramLease program_;
  std::uint64_t generation_ = 0;
};

class ScriptSourceMounts;

// A single-use publication token. It must not outlive its originating mounts;
// reset invalidates unpublished tokens without revoking their owned bytes.
class PreparedScriptSource {
 public:
  PreparedScriptSource() = default;
  PreparedScriptSource(const PreparedScriptSource&) = delete;
  PreparedScriptSource& operator=(const PreparedScriptSource&) = delete;
  PreparedScriptSource(PreparedScriptSource&& other) noexcept;
  PreparedScriptSource& operator=(PreparedScriptSource&& other) noexcept;
  ~PreparedScriptSource() = default;

 private:
  friend class ScriptSourceMounts;
  PreparedScriptSource(ScriptSourceMounts* origin, ScriptRegion region,
                       ScriptSource source) noexcept;
  ScriptSourceMounts* origin_ = nullptr;
  ScriptRegion region_ = ScriptRegion::kNone;
  ScriptSource source_;
};

// Keep this state outside module-image resets. Explicit use boundaries retain
// every exposed generation through nested callbacks without automatic owning
// guards that a non-returning session transition could skip.
class ScriptSourceMounts {
 public:
  ScriptSourceMounts() = default;
  ScriptSourceMounts(const ScriptSourceMounts&) = delete;
  ScriptSourceMounts& operator=(const ScriptSourceMounts&) = delete;
  ScriptSourceMounts(ScriptSourceMounts&&) = delete;
  ScriptSourceMounts& operator=(ScriptSourceMounts&&) = delete;
  ~ScriptSourceMounts() = default;

  // Preparation issues a fresh generation without changing a mount. Publish
  // consumes only a valid token from this instance; no allocation is needed.
  [[nodiscard]] std::expected<PreparedScriptSource, ScriptSourceError>
  PrepareProgram(ScriptRegion region, ScriptProgramLease program) noexcept;
  [[nodiscard]] std::expected<PreparedScriptSource, ScriptSourceError>
  PrepareRoomEntry(RoomEventLease room) noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> Publish(
      PreparedScriptSource&& prepared) noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> MountProgram(
      ScriptRegion region, ScriptProgramLease program) noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> MountRoomEntry(
      RoomEventLease room) noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> MountRoomDoor(
      RoomEventLease room, std::size_t entry) noexcept;
  // A persistent lease for UI/data consumers, not an automatic callback guard.
  [[nodiscard]] std::expected<ScriptSource, ScriptSourceError> Lease(
      ScriptRegion region) const noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> Clear(
      ScriptRegion region) noexcept;
  // Invalidate mounts without revoking bytes already borrowed by active uses.
  // Neither reset nor abandonment reuses a generation.
  void Reset() noexcept;

  [[nodiscard]] std::expected<void, ScriptSourceError> BeginUse() noexcept;
  // The mounted program, retained until the outermost use ends.
  [[nodiscard]] std::expected<const ScriptProgram*, ScriptSourceError> Borrow(
      ScriptRegion region) noexcept;
  [[nodiscard]] std::expected<void, ScriptSourceError> EndUse() noexcept;
  // Only after every active user has unwound, or immediately before a
  // non-returning transition which abandons them. Normal callbacks use Reset.
  void AbandonUses() noexcept;

 private:
  static constexpr std::size_t kRegionCount = 3;
  std::array<ScriptSource, kRegionCount> mounted_{};
  std::vector<ScriptSource> retained_;
  std::uint64_t serial_ = 0;
  std::uint64_t reset_serial_ = 0;
  std::size_t use_depth_ = 0;
};

}  // namespace VS::Event
