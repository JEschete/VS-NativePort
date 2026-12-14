#include "Event/ScriptSources.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace VS::Event {
namespace {
bool IsRegion(ScriptRegion region) noexcept {
  return region == ScriptRegion::kEventScript ||
         region == ScriptRegion::kDoorEvents ||
         region == ScriptRegion::kSubroutine;
}

std::optional<std::size_t> RegionIndex(ScriptRegion region) noexcept {
  switch (region) {
    case ScriptRegion::kEventScript:
      return 0;
    case ScriptRegion::kDoorEvents:
      return 1;
    case ScriptRegion::kSubroutine:
      return 2;
    case ScriptRegion::kNone:
      return std::nullopt;
  }
  return std::nullopt;
}
}  // namespace

std::expected<std::uint64_t, ScriptSourceError> NextScriptSourceGeneration(
    std::uint64_t& serial) noexcept {
  if (serial == std::numeric_limits<std::uint64_t>::max()) {
    return std::unexpected(ScriptSourceError::kGenerationExhausted);
  }
  return ++serial;
}

ScriptSource::ScriptSource(ScriptRegion region, ScriptProgramLease program,
                           std::uint64_t generation) noexcept {
  region_ = region;
  program_ = std::move(program);
  generation_ = generation;
}

ScriptSource::ScriptSource(ScriptSource&& other) noexcept {
  *this = std::move(other);
}

ScriptSource& ScriptSource::operator=(ScriptSource&& other) noexcept {
  if (this != &other) {
    region_ = std::exchange(other.region_, ScriptRegion::kNone);
    program_ = std::move(other.program_);
    generation_ = std::exchange(other.generation_, 0);
  }
  return *this;
}

std::expected<ScriptSource, ScriptSourceError> ScriptSource::FromProgram(
    ScriptRegion region, ScriptProgramLease program,
    std::uint64_t& serial) noexcept {
  if (!IsRegion(region)) {
    return std::unexpected(ScriptSourceError::kRegion);
  }
  if (!program) {
    return std::unexpected(ScriptSourceError::kMissingOwner);
  }
  if (program->commands.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(ScriptSourceError::kExtent);
  }
  const auto generation = NextScriptSourceGeneration(serial);
  if (!generation) {
    return std::unexpected(generation.error());
  }
  return ScriptSource(region, std::move(program), *generation);
}

std::expected<ScriptSource, ScriptSourceError> ScriptSource::FromRoomEntry(
    RoomEventLease room, std::uint64_t& serial) noexcept {
  if (!room) {
    return std::unexpected(ScriptSourceError::kMissingOwner);
  }
  const ScriptProgram* program = room->EntryProgram();
  if (program == nullptr) {
    return std::unexpected(ScriptSourceError::kMissingScript);
  }
  return FromProgram(ScriptRegion::kEventScript,
                     ScriptProgramLease(std::move(room), program), serial);
}

std::expected<ScriptSource, ScriptSourceError> ScriptSource::FromRoomDoor(
    RoomEventLease room, std::size_t entry, std::uint64_t& serial) noexcept {
  if (!room) {
    return std::unexpected(ScriptSourceError::kMissingOwner);
  }
  const ScriptProgram* program = room->DoorProgram(entry);
  if (program == nullptr) {
    return std::unexpected(ScriptSourceError::kMissingScript);
  }
  return FromProgram(ScriptRegion::kDoorEvents,
                     ScriptProgramLease(std::move(room), program), serial);
}

std::optional<ScriptLocation> ScriptSource::At(
    std::uint32_t index) const noexcept {
  if (!program_ || index >= program_->commands.size()) {
    return std::nullopt;
  }
  return ScriptLocation{
      .region = region_, .index = index, .generation = generation_};
}

const ScriptCommand* ScriptSource::View(
    ScriptLocation location) const noexcept {
  if (!program_ || location.region != region_ ||
      location.generation != generation_ ||
      location.index >= program_->commands.size()) {
    return nullptr;
  }
  return &program_->commands[location.index];
}

PreparedScriptSource::PreparedScriptSource(ScriptSourceMounts* origin,
                                           ScriptRegion region,
                                           ScriptSource source) noexcept {
  origin_ = origin;
  region_ = region;
  source_ = std::move(source);
}

PreparedScriptSource::PreparedScriptSource(
    PreparedScriptSource&& other) noexcept {
  *this = std::move(other);
}

PreparedScriptSource& PreparedScriptSource::operator=(
    PreparedScriptSource&& other) noexcept {
  if (this != &other) {
    origin_ = std::exchange(other.origin_, nullptr);
    region_ = std::exchange(other.region_, ScriptRegion::kNone);
    source_ = std::move(other.source_);
  }
  return *this;
}

std::expected<PreparedScriptSource, ScriptSourceError>
ScriptSourceMounts::PrepareProgram(ScriptRegion region,
                                   ScriptProgramLease program) noexcept {
  auto source = ScriptSource::FromProgram(region, std::move(program), serial_);
  if (!source) {
    return std::unexpected(source.error());
  }
  return PreparedScriptSource(this, region, std::move(*source));
}

std::expected<PreparedScriptSource, ScriptSourceError>
ScriptSourceMounts::PrepareRoomEntry(RoomEventLease room) noexcept {
  auto source = ScriptSource::FromRoomEntry(std::move(room), serial_);
  if (!source) {
    return std::unexpected(source.error());
  }
  return PreparedScriptSource(this, ScriptRegion::kEventScript,
                              std::move(*source));
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::Publish(
    PreparedScriptSource&& prepared) noexcept {
  const auto index = RegionIndex(prepared.region_);
  if (prepared.origin_ != this || !index ||
      prepared.source_.Generation() <= reset_serial_) {
    return std::unexpected(ScriptSourceError::kPreparedSource);
  }
  mounted_[*index] = std::move(prepared.source_);
  prepared.origin_ = nullptr;
  prepared.region_ = ScriptRegion::kNone;
  return {};
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::MountProgram(
    ScriptRegion region, ScriptProgramLease program) noexcept {
  auto prepared = PrepareProgram(region, std::move(program));
  if (!prepared) {
    return std::unexpected(prepared.error());
  }
  return Publish(std::move(*prepared));
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::MountRoomEntry(
    RoomEventLease room) noexcept {
  auto prepared = PrepareRoomEntry(std::move(room));
  if (!prepared) {
    return std::unexpected(prepared.error());
  }
  return Publish(std::move(*prepared));
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::MountRoomDoor(
    RoomEventLease room, std::size_t entry) noexcept {
  auto source = ScriptSource::FromRoomDoor(std::move(room), entry, serial_);
  if (!source) {
    return std::unexpected(source.error());
  }
  return Publish(PreparedScriptSource(this, ScriptRegion::kDoorEvents,
                                      std::move(*source)));
}

std::expected<ScriptSource, ScriptSourceError> ScriptSourceMounts::Lease(
    ScriptRegion region) const noexcept {
  const auto index = RegionIndex(region);
  if (!index) {
    return std::unexpected(ScriptSourceError::kRegion);
  }
  if (mounted_[*index].Generation() == 0) {
    return std::unexpected(ScriptSourceError::kMissingOwner);
  }
  return mounted_[*index];
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::Clear(
    ScriptRegion region) noexcept {
  const auto index = RegionIndex(region);
  if (!index) {
    return std::unexpected(ScriptSourceError::kRegion);
  }
  mounted_[*index] = {};
  return {};
}

void ScriptSourceMounts::Reset() noexcept {
  reset_serial_ = serial_;
  mounted_.fill({});
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::BeginUse() noexcept {
  if (use_depth_ == std::numeric_limits<std::size_t>::max()) {
    return std::unexpected(ScriptSourceError::kUseDepth);
  }
  ++use_depth_;
  return {};
}

std::expected<const ScriptProgram*, ScriptSourceError>
ScriptSourceMounts::Borrow(ScriptRegion region) noexcept {
  if (use_depth_ == 0) {
    return std::unexpected(ScriptSourceError::kNoActiveUse);
  }
  const auto source = Lease(region);
  if (!source) {
    return std::unexpected(source.error());
  }
  if (std::ranges::find(retained_, source->Generation(),
                        &ScriptSource::Generation) == retained_.end()) {
    try {
      retained_.push_back(*source);
    } catch (const std::bad_alloc&) {
      return std::unexpected(ScriptSourceError::kRetentionAllocation);
    }
  }
  return source->Program();
}

std::expected<void, ScriptSourceError> ScriptSourceMounts::EndUse() noexcept {
  if (use_depth_ == 0) {
    return std::unexpected(ScriptSourceError::kNoActiveUse);
  }
  --use_depth_;
  if (use_depth_ == 0) {
    retained_.clear();
  }
  return {};
}

void ScriptSourceMounts::AbandonUses() noexcept {
  use_depth_ = 0;
  retained_.clear();
}

}  // namespace VS::Event
