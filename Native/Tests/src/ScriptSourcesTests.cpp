#include <algorithm>
#include <csetjmp>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Event/ScriptSources.hpp"
#include "TestSupport/RoomEvents.hpp"
#include "TestSupport/ScriptCommands.hpp"

namespace {
namespace event = VS::Event;
namespace test_support = VS::test_support;

std::shared_ptr<const event::ScriptProgram> MakeProgram() {
  return test_support::ProgramOf(
      {test_support::CommandFromBytes({0xF0, 0x10}),
       test_support::CommandFromBytes({0xF0, 0x20}),
       test_support::CommandFromBytes({0xF0, 0x30})});
}

template <typename T>
T Required(const std::optional<T>& value) {
  REQUIRE(value);
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

template <typename T, typename E>
T Required(const std::expected<T, E>& value) {
  REQUIRE(value);
  return value.value();
}

template <typename T, typename E>
void CheckError(const std::expected<T, E>& actual, E error) {
  REQUIRE_FALSE(actual);
  CHECK(actual.error() == error);
}

const event::ScriptProgram* StartMountedUse(
    event::ScriptSourceMounts& mounts, event::ScriptRegion region,
    const std::shared_ptr<const event::ScriptProgram>& program) {
  REQUIRE(mounts.MountProgram(region, program));
  REQUIRE(mounts.BeginUse());
  return Required(mounts.Borrow(region));
}

[[noreturn]] void TransferAfterSourceUse(event::ScriptSourceMounts& mounts,
                                         std::jmp_buf& boundary) {
  if (!mounts.BeginUse() || !mounts.Borrow(event::ScriptRegion::kEventScript)) {
    throw std::logic_error("Could not begin the source use");
  }
  mounts.Reset();
  mounts.AbandonUses();
  // No automatic owning objects cross this transition, as in SessionLive.
  // NOLINTNEXTLINE(cert-err52-cpp): exercises the explicit abandonment
  // boundary.
  std::longjmp(boundary, 1);
}

void CheckPrograms(const event::ScriptProgram* actual,
                   const event::ScriptProgram* expected) {
  REQUIRE(actual != nullptr);
  REQUIRE(expected != nullptr);
  CHECK(std::ranges::equal(actual->commands, expected->commands));
}

void CheckFreshMount(const event::ScriptSource& original,
                     const event::ScriptSource& replacement,
                     event::ScriptLocation cursor) {
  CHECK(replacement.Program() == original.Program());
  CHECK(replacement.SharedProgram() == original.SharedProgram());
  CHECK(replacement.Generation() != original.Generation());
  CHECK_FALSE(replacement.View(cursor));
}

void CheckOutsideIndices(const event::ScriptSource& source,
                         event::ScriptLocation cursor) {
  CHECK_FALSE(source.At(3));
  CHECK_FALSE(source.At(std::numeric_limits<std::uint32_t>::max()));
  cursor.index = 3;
  CHECK_FALSE(source.View(cursor));
}

void CheckRoomLeaseRegions(const event::ScriptSource& script,
                           const event::ScriptSource& door) {
  CHECK(Required(script.At(0)).region == event::ScriptRegion::kEventScript);
  CHECK(Required(door.At(0)).region == event::ScriptRegion::kDoorEvents);
}

void CheckRoomLeasePrograms(const event::ScriptSource& script,
                            const event::ScriptSource& door) {
  REQUIRE(script.Program() != nullptr);
  REQUIRE(door.Program() != nullptr);
  CHECK(test_support::ScriptTags(*script.Program()) ==
        std::vector<std::uint8_t>{0x11, 0x22});
  CHECK(test_support::ScriptTags(*door.Program()) ==
        std::vector<std::uint8_t>{0x33, 0x44, 0x55});
}

void CheckLargeSourceLease(const event::ScriptSource& source) {
  const auto cursor = Required(source.At(5000));
  CHECK(cursor.index == 5000);
  const auto* command = source.View(cursor);
  REQUIRE(command != nullptr);
  CHECK(command->opcode == test_support::kEndOpcode);
  CHECK_FALSE(source.At(5001));
}

void CheckLargeSourceBorrow(event::ScriptSourceMounts& mounts,
                            event::ScriptRegion region) {
  REQUIRE(mounts.BeginUse());
  const auto* borrowed = Required(mounts.Borrow(region));
  REQUIRE(borrowed != nullptr);
  CHECK(test_support::ScriptTags(*borrowed) ==
        std::vector<std::uint8_t>(5000, 1));
  REQUIRE(mounts.EndUse());
}
}  // namespace

TEST_CASE("Script leases retain replaced programs and reject stale locations",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 0;
  auto program = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> old_owner = program;
  auto first = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, program, serial);
  REQUIRE(first);
  const auto cursor = Required(first->At(1));
  const event::ScriptSource executing = *first;
  auto replacement = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, program, serial);
  REQUIRE(replacement);
  CheckFreshMount(*first, *replacement, cursor);
  first = std::move(replacement);
  program.reset();
  first = event::ScriptSource{};
  CHECK_FALSE(old_owner.expired());
  const auto* command = executing.View(cursor);
  REQUIRE(command != nullptr);
  CHECK(*command == test_support::CommandFromBytes({0xF0, 0x20}));
}

TEST_CASE("Script source moves revoke the moved-from view",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 0;
  auto prepared = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, MakeProgram(), serial);
  REQUIRE(prepared);
  const auto cursor = Required(prepared->At(0));
  event::ScriptSource moved(std::move(*prepared));
  CHECK(prepared->Program() == nullptr);
  CHECK(prepared->Generation() == 0);
  CHECK_FALSE(prepared->View(cursor));
  CHECK(moved.View(cursor) != nullptr);
  event::ScriptSource assigned;
  assigned = std::move(moved);
  // The custom move guarantees an empty source, not an unspecified state.
  // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
  CHECK(moved.Program() == nullptr);
  // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
  CHECK_FALSE(moved.View(cursor));
  CHECK(assigned.View(cursor) != nullptr);
}

TEST_CASE("Replacing a script mount releases only its unleased owner",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 0;
  auto program = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> old_owner = program;
  auto original = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, program, serial);
  REQUIRE(original);
  program.reset();
  auto mounted = std::move(original.value());
  auto replacement = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, MakeProgram(), serial);
  REQUIRE(replacement);
  mounted = std::move(replacement.value());
  CHECK(old_owner.expired());
  CHECK(replacement->Program() == nullptr);
  const auto cursor = Required(mounted.At(0));
  event::ScriptSource pinned;
  pinned = mounted;
  mounted = {};
  CHECK(pinned.View(cursor) != nullptr);
  CHECK_FALSE(mounted.View(cursor));
}

TEST_CASE("Script source indices and region identities are bounded",
          "[event-vm][script-sources]") {
  const auto region = GENERATE(event::ScriptRegion::kEventScript,
                               event::ScriptRegion::kDoorEvents,
                               event::ScriptRegion::kSubroutine);
  std::uint64_t serial = 0;
  const auto source =
      event::ScriptSource::FromProgram(region, MakeProgram(), serial);
  REQUIRE(source);
  const auto cursor = Required(source->At(2));
  CHECK(cursor.region == region);
  CHECK(cursor.index == 2);
  const auto* command = source->View(cursor);
  REQUIRE(command != nullptr);
  CHECK(*command == test_support::CommandFromBytes({0xF0, 0x30}));
  CheckOutsideIndices(*source, cursor);
  auto outside = cursor;
  outside.region = event::ScriptRegion::kNone;
  CHECK_FALSE(source->View(outside));
}

TEST_CASE("Room script leases retain their original door and entry programs",
          "[event-vm][script-sources]") {
  const auto entry = test_support::TaggedScript({0x11, 0x22});
  const auto doors = test_support::DoorScripts({{0x33, 0x44, 0x55}});
  auto room = event::RoomEventSections::Copy(
      {.entry_script = &entry, .door_scripts = doors});
  REQUIRE(room);
  const std::weak_ptr<const event::RoomEventSections> owner = *room;
  std::uint64_t serial = 0;
  auto script = event::ScriptSource::FromRoomEntry(*room, serial);
  auto door = event::ScriptSource::FromRoomDoor(*room, 0, serial);
  REQUIRE(script);
  REQUIRE(door);
  CheckRoomLeaseRegions(*script, *door);
  room->reset();
  CHECK_FALSE(owner.expired());
  CheckRoomLeasePrograms(*script, *door);
  script = event::ScriptSource{};
  CHECK_FALSE(owner.expired());
  door = event::ScriptSource{};
  CHECK(owner.expired());
}

TEST_CASE("Empty script sources own no readable position",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 0;
  const auto source = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, test_support::ProgramOf({}), serial);
  REQUIRE(source);
  REQUIRE(source->Program() != nullptr);
  CHECK(source->Program()->commands.empty());
  CHECK_FALSE(source->At(0));
  CHECK_FALSE(source->View(
      {.region = event::ScriptRegion::kEventScript, .generation = serial}));
  const event::ScriptSource absent;
  CHECK_FALSE(absent.At(0));
  CHECK_FALSE(absent.View({}));
}

TEST_CASE("Script sources mount programs past the legacy VM buffer limit",
          "[event-vm][script-sources]") {
  const auto program = event::MakeScriptProgram(
      test_support::ScriptOfInstructions(5000), "large source");
  REQUIRE(program);
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  REQUIRE(mounts.MountProgram(region, *program));
  const auto source = Required(mounts.Lease(region));
  CheckLargeSourceLease(source);
  CheckLargeSourceBorrow(mounts, region);
}

TEST_CASE("Invalid script source preparation does not consume a generation",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 7;
  const auto bad_region = event::ScriptSource::FromProgram(
      event::ScriptRegion::kNone, MakeProgram(), serial);
  REQUIRE_FALSE(bad_region);
  CHECK(bad_region.error() == event::ScriptSourceError::kRegion);
  const auto no_program = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, {}, serial);
  REQUIRE_FALSE(no_program);
  CHECK(no_program.error() == event::ScriptSourceError::kMissingOwner);
  CHECK(serial == 7);
}

TEST_CASE("Invalid room script sources do not consume a generation",
          "[event-vm][script-sources]") {
  std::uint64_t serial = 7;
  CheckError(event::ScriptSource::FromRoomEntry({}, serial),
             event::ScriptSourceError::kMissingOwner);
  CheckError(event::ScriptSource::FromRoomDoor({}, 0, serial),
             event::ScriptSourceError::kMissingOwner);
  const auto doors = test_support::DoorScripts({{0x33}});
  const auto room = event::RoomEventSections::Copy({.door_scripts = doors});
  REQUIRE(room);
  CheckError(event::ScriptSource::FromRoomDoor(*room, 1, serial),
             event::ScriptSourceError::kMissingScript);
  CheckError(event::ScriptSource::FromRoomEntry(*room, serial),
             event::ScriptSourceError::kMissingScript);
  CHECK(serial == 7);
}

TEST_CASE("Script source generation exhaustion never wraps or publishes",
          "[event-vm][script-sources]") {
  std::uint64_t serial = std::numeric_limits<std::uint64_t>::max() - 1;
  const auto last = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, MakeProgram(), serial);
  REQUIRE(last);
  CHECK(last->Generation() == std::numeric_limits<std::uint64_t>::max());
  const auto refused = event::ScriptSource::FromProgram(
      event::ScriptRegion::kEventScript, MakeProgram(), serial);
  REQUIRE_FALSE(refused);
  CHECK(refused.error() == event::ScriptSourceError::kGenerationExhausted);
  CHECK(serial == std::numeric_limits<std::uint64_t>::max());
  const auto retry = event::NextScriptSourceGeneration(serial);
  REQUIRE_FALSE(retry);
  CHECK(retry.error() == event::ScriptSourceError::kGenerationExhausted);
  REQUIRE(last->Program() != nullptr);
  CHECK(last->Program()->commands.front() ==
        test_support::CommandFromBytes({0xF0, 0x10}));
}

TEST_CASE("Script mounts keep every exposed generation through nested uses",
          "[event-vm][script-sources]") {
  const auto region = GENERATE(event::ScriptRegion::kEventScript,
                               event::ScriptRegion::kDoorEvents,
                               event::ScriptRegion::kSubroutine);
  event::ScriptSourceMounts mounts;
  auto first = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> first_owner = first;
  const auto outer = StartMountedUse(mounts, region, first);
  first.reset();
  auto second = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> second_owner = second;
  const auto inner = StartMountedUse(mounts, region, second);
  second.reset();
  mounts.Reset();
  REQUIRE(mounts.EndUse());
  REQUIRE_FALSE(first_owner.expired());
  REQUIRE_FALSE(second_owner.expired());
  CheckPrograms(outer, inner);
  REQUIRE(mounts.EndUse());
  CHECK(first_owner.expired());
  CHECK(second_owner.expired());
}

TEST_CASE("Script mount reset never reuses a same-address generation",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  const auto program = MakeProgram();
  REQUIRE(mounts.MountProgram(region, program));
  const auto first = Required(mounts.Lease(region));
  const auto cursor = Required(first.At(0));
  mounts.Reset();
  REQUIRE(mounts.MountProgram(region, program));
  const auto second = Required(mounts.Lease(region));
  CheckFreshMount(first, second, cursor);
  CHECK(second.Generation() == first.Generation() + 1);
}

TEST_CASE("Script mount borrowing requires an active use and a real source",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  CheckError(mounts.Borrow(region), event::ScriptSourceError::kNoActiveUse);
  CheckError(mounts.EndUse(), event::ScriptSourceError::kNoActiveUse);
  REQUIRE(mounts.BeginUse());
  CheckError(mounts.Borrow(region), event::ScriptSourceError::kMissingOwner);
  CheckError(mounts.Borrow(event::ScriptRegion::kNone),
             event::ScriptSourceError::kRegion);
  REQUIRE(mounts.EndUse());
}

TEST_CASE("Repeated script borrows retain each generation only once",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  auto program = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> owner = program;
  const auto first = StartMountedUse(mounts, region, program);
  REQUIRE(owner.use_count() == 3);
  for (int repeat = 0; repeat < 20; ++repeat) {
    CheckPrograms(Required(mounts.Borrow(region)), first);
  }
  CHECK(owner.use_count() == 3);
  program.reset();
  REQUIRE(mounts.Clear(region));
  CHECK_FALSE(owner.expired());
  REQUIRE(mounts.EndUse());
  CHECK(owner.expired());
}

TEST_CASE("Rejected script mounts preserve the current owner and generation",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  REQUIRE(mounts.MountProgram(region, MakeProgram()));
  const auto first = Required(mounts.Lease(region));
  CheckError(mounts.MountProgram(region, {}),
             event::ScriptSourceError::kMissingOwner);
  CheckError(mounts.MountProgram(event::ScriptRegion::kNone, MakeProgram()),
             event::ScriptSourceError::kRegion);
  CheckError(mounts.MountRoomEntry({}),
             event::ScriptSourceError::kMissingOwner);
  const auto room = Required(event::RoomEventSections::Copy({}));
  CheckError(mounts.MountRoomEntry(room),
             event::ScriptSourceError::kMissingScript);
  CheckError(mounts.MountRoomDoor(room, 0),
             event::ScriptSourceError::kMissingScript);
  CHECK(Required(mounts.Lease(region)).Generation() == first.Generation());
  REQUIRE(mounts.MountProgram(region, MakeProgram()));
  CHECK(Required(mounts.Lease(region)).Generation() == first.Generation() + 1);
}

TEST_CASE("Script mount abandonment releases uses without resetting serials",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  auto program = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> owner = program;
  static_cast<void>(StartMountedUse(mounts, region, program));
  const auto generation = Required(mounts.Lease(region)).Generation();
  program.reset();
  REQUIRE(mounts.BeginUse());
  mounts.Reset();
  CHECK_FALSE(owner.expired());
  mounts.AbandonUses();
  CHECK(owner.expired());
  CheckError(mounts.EndUse(), event::ScriptSourceError::kNoActiveUse);
  REQUIRE(mounts.MountProgram(region, MakeProgram()));
  CHECK(Required(mounts.Lease(region)).Generation() == generation + 1);
}

TEST_CASE("Mounted room sources keep independent entry and door leases",
          "[event-vm][script-sources]") {
  const auto entry = test_support::TaggedScript({0x11, 0x22});
  const auto doors = test_support::DoorScripts({{0x33, 0x44, 0x55}});
  auto room = Required(event::RoomEventSections::Copy(
      {.entry_script = &entry, .door_scripts = doors}));
  const std::weak_ptr<const event::RoomEventSections> owner = room;
  event::ScriptSourceMounts mounts;
  REQUIRE(mounts.MountRoomEntry(room));
  REQUIRE(mounts.MountRoomDoor(room, 0));
  room.reset();
  auto door = Required(mounts.Lease(event::ScriptRegion::kDoorEvents));
  REQUIRE(mounts.Clear(event::ScriptRegion::kEventScript));
  REQUIRE(door.Program() != nullptr);
  CHECK(test_support::ScriptTags(*door.Program()) ==
        std::vector<std::uint8_t>{0x33, 0x44, 0x55});
  mounts.Reset();
  CHECK_FALSE(owner.expired());
  door = {};
  CHECK(owner.expired());
}

TEST_CASE("Empty mounted sources differ from absent and invalid regions",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  REQUIRE(mounts.MountProgram(region, test_support::ProgramOf({})));
  REQUIRE(mounts.BeginUse());
  const auto* program = Required(mounts.Borrow(region));
  REQUIRE(program != nullptr);
  CHECK(program->commands.empty());
  CHECK(Required(mounts.Lease(region)).Generation() != 0);
  CheckError(mounts.Clear(event::ScriptRegion::kNone),
             event::ScriptSourceError::kRegion);
  CheckError(mounts.Lease(event::ScriptRegion::kNone),
             event::ScriptSourceError::kRegion);
  REQUIRE(mounts.Clear(region));
  CheckError(mounts.Lease(region), event::ScriptSourceError::kMissingOwner);
  REQUIRE(mounts.EndUse());
}

TEST_CASE("Script source uses release before an actual nonreturning transfer",
          "[event-vm][script-sources]") {
  const auto mounts = std::make_unique<event::ScriptSourceMounts>();
  const std::weak_ptr<const event::ScriptProgram> owner = [&] {
    const auto program = MakeProgram();
    REQUIRE(mounts->MountProgram(event::ScriptRegion::kEventScript, program));
    return std::weak_ptr<const event::ScriptProgram>(program);
  }();
  std::jmp_buf boundary;
  // The pointer and weak owner are unchanged across setjmp; only heap state
  // is mutated by the called function.
  if (setjmp(boundary) == 0) {
    TransferAfterSourceUse(*mounts, boundary);
  }
  CHECK(owner.expired());
  CheckError(mounts->EndUse(), event::ScriptSourceError::kNoActiveUse);
  REQUIRE(
      mounts->MountProgram(event::ScriptRegion::kEventScript, MakeProgram()));
  CHECK(
      Required(mounts->Lease(event::ScriptRegion::kEventScript)).Generation() ==
      2);
}

TEST_CASE("Script source preparation does not replace the published mount",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  REQUIRE(mounts.MountProgram(region, MakeProgram()));
  const auto previous = Required(mounts.Lease(region)).Generation();
  auto prepared = mounts.PrepareProgram(region, MakeProgram());
  REQUIRE(prepared);
  CHECK(Required(mounts.Lease(region)).Generation() == previous);
  REQUIRE(mounts.Publish(std::move(*prepared)));
  CHECK(Required(mounts.Lease(region)).Generation() == previous + 1);
  CheckError(mounts.Publish(std::move(*prepared)),
             event::ScriptSourceError::kPreparedSource);
  CHECK(Required(mounts.Lease(region)).Generation() == previous + 1);
}

TEST_CASE("Discarded script preparation releases its unpublished owner",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  auto program = MakeProgram();
  const std::weak_ptr<const event::ScriptProgram> owner = program;
  auto prepared =
      mounts.PrepareProgram(event::ScriptRegion::kEventScript, program);
  REQUIRE(prepared);
  program.reset();
  CHECK_FALSE(owner.expired());
  prepared = event::PreparedScriptSource{};
  CHECK(owner.expired());
  CheckError(mounts.Lease(event::ScriptRegion::kEventScript),
             event::ScriptSourceError::kMissingOwner);
}

TEST_CASE("Script source reset refuses a previously prepared publication",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  auto prepared = mounts.PrepareProgram(region, MakeProgram());
  REQUIRE(prepared);
  mounts.Reset();
  CheckError(mounts.Publish(std::move(*prepared)),
             event::ScriptSourceError::kPreparedSource);
  CheckError(mounts.Lease(region), event::ScriptSourceError::kMissingOwner);
  REQUIRE(mounts.MountProgram(region, MakeProgram()));
  CHECK(Required(mounts.Lease(region)).Generation() == 2);
}

TEST_CASE("Prepared script publication cannot target a different mount set",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts origin;
  event::ScriptSourceMounts other;
  const auto region = event::ScriptRegion::kEventScript;
  auto prepared = origin.PrepareProgram(region, MakeProgram());
  REQUIRE(prepared);
  CheckError(other.Publish(std::move(*prepared)),
             event::ScriptSourceError::kPreparedSource);
  CheckError(other.Lease(region), event::ScriptSourceError::kMissingOwner);
  REQUIRE(origin.Publish(std::move(*prepared)));
  CHECK(Required(origin.Lease(region)).Generation() == 1);
}

TEST_CASE("Prepared script moves transfer the single publication right",
          "[event-vm][script-sources]") {
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  auto prepared = mounts.PrepareProgram(region, MakeProgram());
  REQUIRE(prepared);
  event::PreparedScriptSource moved(std::move(*prepared));
  CheckError(mounts.Publish(std::move(*prepared)),
             event::ScriptSourceError::kPreparedSource);
  event::PreparedScriptSource assigned;
  assigned = std::move(moved);
  REQUIRE(mounts.Publish(std::move(assigned)));
  // Publication leaves an invalid token whose reuse must be refused.
  // NOLINTNEXTLINE(bugprone-use-after-move)
  CheckError(mounts.Publish(std::move(assigned)),
             event::ScriptSourceError::kPreparedSource);
  CHECK(Required(mounts.Lease(region)).Generation() == 1);
}

TEST_CASE("Room source preparation can precede nonallocating publication",
          "[event-vm][script-sources]") {
  const auto entry = test_support::TaggedScript({0x11, 0x22});
  auto room =
      Required(event::RoomEventSections::Copy({.entry_script = &entry}));
  const std::weak_ptr<const event::RoomEventSections> owner = room;
  event::ScriptSourceMounts mounts;
  const auto region = event::ScriptRegion::kEventScript;
  auto prepared = mounts.PrepareRoomEntry(room);
  REQUIRE(prepared);
  room.reset();
  CHECK_FALSE(owner.expired());
  CheckError(mounts.Lease(region), event::ScriptSourceError::kMissingOwner);
  REQUIRE(mounts.Publish(std::move(*prepared)));
  {
    const auto source = Required(mounts.Lease(region));
    REQUIRE(source.Program() != nullptr);
    CHECK(test_support::ScriptTags(*source.Program()) ==
          std::vector<std::uint8_t>{0x11, 0x22});
  }
  mounts.Reset();
  CHECK(owner.expired());
}
