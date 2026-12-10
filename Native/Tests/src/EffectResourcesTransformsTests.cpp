#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/Location.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Gte.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/Camera.hpp"
#include "Effects/CameraLive.hpp"
#include "Effects/CameraLiveState.hpp"
#include "Effects/Curves.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/EffectScript.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageExtents.hpp"
#include "Effects/ParticleRender.hpp"
#include "Effects/ParticleTextureAnimation.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SecondaryEffectRequestsLive.hpp"
#include "Effects/TextureBindings.hpp"
#include "Effects/Transforms.hpp"
#include "Effects/TransformsLive.hpp"
#include "Extract/ImageConversion.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "TestSupport/EffectProgramScope.hpp"

namespace {
namespace Effects = VS::Effects;
namespace Math = VS::Core::Math;
namespace Gte = VS::Core::Gte;

// {u32 size | type << 16, payload} blocks, then a zero terminator.
struct Block {
  std::uint32_t type{};
  std::vector<std::uint8_t> payload;
};

std::vector<std::byte> BuildPackage(std::initializer_list<Block> blocks,
                                    bool terminate = true) {
  std::vector<std::byte> package;
  const auto put_word = [&package](std::uint32_t word) {
    for (int i = 0; i < 4; ++i) {
      package.push_back(static_cast<std::byte>((word >> (i * 8)) & 0xFFU));
    }
  };
  for (const Block& block : blocks) {
    put_word(static_cast<std::uint32_t>(block.payload.size() + 4) |
             (block.type << 16));
    for (const std::uint8_t value : block.payload) {
      package.push_back(static_cast<std::byte>(value));
    }
  }
  if (terminate) put_word(0);
  return package;
}

std::vector<std::uint8_t> Bytes(std::span<const std::byte> view) {
  std::vector<std::uint8_t> bytes;
  for (const std::byte value : view) {
    bytes.push_back(std::to_integer<std::uint8_t>(value));
  }
  return bytes;
}

// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the accesses through it.
template <typename T>
T& Required(std::optional<T>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

void PutHalfword(std::span<std::byte> bytes, std::size_t at,
                 std::uint16_t value) {
  bytes[at] = static_cast<std::byte>(value & 0xFFU);
  bytes[at + 1] = static_cast<std::byte>(value >> 8);
}

// ---------------------------------------------------------------- curves --

// Curve 1 is {10, 20, 30}; 2 is unbound, 3 is empty and 4 is {10}.
struct CurveFixture {
  std::array<std::uint8_t, 3> first{10, 20, 30};
  std::array<std::span<const std::uint8_t>, 4> curves{
      std::span<const std::uint8_t>(first), std::span<const std::uint8_t>{},
      std::span<const std::uint8_t>(first).first(0),
      std::span<const std::uint8_t>(first).first(1)};

  [[nodiscard]] Effects::EffectCurveBlock Block() const {
    return {.header_count = 5, .curves = curves};
  }
};

// One segmented curve: {step 4, value 10}, {step 0, value 30}.
using SegmentedBytes = std::array<std::uint8_t, 11>;
constexpr SegmentedBytes kSegmentedTable{1, 0, 0, 0, 6, 0, 1, 4, 10, 0, 30};

// ---------------------------------------------------------------- camera --

class FakeCameraHost final : public Effects::EffectCameraHost {
 public:
  Effects::FieldCameraSnapshot field{};
  std::vector<Effects::AppliedEffectCamera> applied;
  Effects::CurveSample curve{};
  Effects::CurveSample segmented{};
  std::int32_t random = 0;
  int random_calls = 0;

  Effects::FieldCameraSnapshot CurrentCamera() override { return field; }
  void ApplyCamera(const Effects::AppliedEffectCamera& camera) override {
    applied.push_back(camera);
  }
  Effects::CurveSample SampleCurve(std::int32_t /*curve_id*/,
                                   std::int32_t /*distance*/) override {
    return curve;
  }
  Effects::CurveSample SampleSegmentedCurve(
      std::int32_t /*curve_index*/, std::int32_t /*distance*/) override {
    return segmented;
  }
  std::int32_t Random() override {
    ++random_calls;
    return random;
  }
};

// ------------------------------------------------------------ transforms --

constexpr std::uint16_t kAnimatedLocal = 0x1;
constexpr std::uint16_t kAttached = 0x2;
constexpr std::uint16_t kKeepEndpointBone = 0x4;
constexpr std::uint16_t kAttachToReceiver = 0x10;
constexpr std::uint16_t kTargeted = 0x80;
constexpr std::uint16_t kTargetEmitter = 0x400;
constexpr std::uint16_t kLinearMotion = 0x1000;
constexpr std::uint16_t kFrameAdvances = 0x4;
constexpr std::uint16_t kFromSavedTarget = 0x80;

class FakeTransformHost final : public Effects::TransformHost {
 public:
  std::vector<std::int32_t> samples = std::vector<std::int32_t>(8, 0);
  std::optional<std::int16_t> facing = std::int16_t{0x400};
  Math::Transform3 anchor{.rotation = Math::IdentityRotation(),
                          .translation = {.x = 1, .y = 2, .z = 3}};
  Effects::TransformPoint bone{.x = 7, .y = 8, .z = 9, .pad = 0};
  Effects::TransformPoint origin{.x = 100, .y = 200, .z = 300, .pad = 0};
  Effects::TransformCameraView camera{};
  Effects::CurveSample curve{};
  std::vector<std::int32_t> curve_ids;
  int anchor_calls = 0;

  void ActorAnchorMatrix(std::uint8_t /*actor*/, std::uint8_t /*bone*/,
                         Math::Transform3& attachment) override {
    ++anchor_calls;
    attachment = anchor;
  }
  std::optional<std::int16_t> ActorFacing(std::uint8_t /*actor*/) override {
    return facing;
  }
  void ActorBonePosition(std::uint8_t /*actor*/, std::uint8_t /*bone*/,
                         Effects::TransformPoint& position) override {
    position.x = bone.x;
    position.y = bone.y;
    position.z = bone.z;
  }
  Effects::TransformCameraView FrameCamera() override { return camera; }
  Math::Transform3 ViewMatrix() override {
    return {.rotation = Math::IdentityRotation(), .translation = {}};
  }
  Effects::TransformPoint EffectOrigin() override { return origin; }
  std::span<const std::int32_t> CurveSamples() override { return samples; }
  Effects::CurveSample SampleCurve(std::int32_t curve_id,
                                   std::int32_t /*distance*/) override {
    curve_ids.push_back(curve_id);
    return curve;
  }
  std::int32_t Random() override { return 0; }
  Math::Vec3 RotateTranslate(const Math::Transform3& transform,
                             Math::Vec3 point) override {
    return {.x = transform.translation.x + point.x,
            .y = transform.translation.y + point.y,
            .z = transform.translation.z + point.z};
  }
};

Math::Vec3 ReferenceEffectTransform(const Math::Transform3& transform,
                                    Math::Vec3 point) {
  Gte::MATRIX matrix{};
  Math::StoreTransform(matrix, transform);
  Gte::SVECTOR input{static_cast<std::int16_t>(point.x),
                     static_cast<std::int16_t>(point.y),
                     static_cast<std::int16_t>(point.z), 0};
  Gte::VECTOR output{};
  Gte::Word flags = 0;
  Gte::SetRotMatrix(&matrix);
  Gte::SetTransMatrix(&matrix);
  Gte::RotTrans(&input, &output, &flags);
  return Math::VectorOf(output);
}

void LoadIndependentEffectTransform() {
  const Math::Transform3 transform{
      .rotation = {.m = {{{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}}}},
      .translation = {27, 13, 400}};
  static_cast<void>(ReferenceEffectTransform(transform, {3, 5, 7}));
}

void CheckIndependentEffectTransform() {
  const Math::Vec3 expected{34, 18, 397};
  Gte::VECTOR result{};
  Gte::SVECTOR saturated{};
  Gte::StoreLvnl(&result);
  Gte::StoreIr(&saturated);
  CHECK(Math::VectorOf(result) == expected);
  CHECK(Math::VectorOf(saturated) == expected);
  Gte::Rtv0Tr();
  Gte::StoreLvnl(&result);
  CHECK(Math::VectorOf(result) == expected);
  Gte::SVECTOR probe{3, 5, 7, 0};
  Gte::Word flags = 0;
  Gte::RotTrans(&probe, &result, &flags);
  CHECK(Math::VectorOf(result) == expected);
}

// ------------------------------------------------------------- resources --

// The ids name only kNone; the fakes hand out opaque values for the rest.
constexpr Effects::EffectBufferId BufferId(std::uintptr_t id) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Effects::EffectBufferId>(id);
}

constexpr Effects::EffectPackageId PackageId(std::uintptr_t id) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Effects::EffectPackageId>(id);
}

constexpr Effects::DiscReadId ReadId(std::uintptr_t id) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Effects::DiscReadId>(id);
}

class FakeResourceHost final : public Effects::EffectResourceHost {
 public:
  Effects::EffectDiscLayout layout{.package_base_lba = 1000,
                                   .purge_overlay = {.lba = 50, .size = 0x800},
                                   .texture_staging_bytes = 0x8000};
  std::vector<Effects::DiscRead> requested;
  std::vector<std::pair<Effects::DiscReadId, Effects::EffectBufferId>> enqueued;
  bool queue_full = false;
  int refused_completions = 0;
  bool loaded = false;
  bool failed = false;
  bool start_failed = false;
  std::vector<Effects::DiscReadId> cancelled;
  std::vector<Effects::DiscReadId> released;
  std::vector<std::size_t> allocations;
  std::vector<Effects::EffectBufferId> freed;
  int overlay_acquired = 0;
  int overlay_released = 0;
  std::vector<std::size_t> overlay_allocations;
  Effects::EffectBuffer overlay{.id = BufferId(0x500), .capacity = 0x10000};
  std::vector<std::uint32_t> reserved;
  std::vector<std::uint32_t> retired;
  std::vector<std::pair<Effects::VramRect, std::vector<std::uint16_t>>> uploads;
  // One texture page whose words count up.
  std::optional<std::vector<std::uint16_t>> texture = [] {
    std::vector<std::uint16_t> page(std::size_t{64} * 256);
    for (std::size_t i = 0; i < page.size(); ++i) {
      page[i] = static_cast<std::uint16_t>(i);
    }
    return page;
  }();
  std::vector<Effects::DiscRead> texture_requests;
  // One palette row whose words count up from 0x8001.
  std::optional<std::vector<std::uint16_t>> palette = [] {
    std::vector<std::uint16_t> row(256);
    for (std::size_t i = 0; i < row.size(); ++i) {
      row[i] = static_cast<std::uint16_t>(0x8001 + i);
    }
    return row;
  }();
  std::vector<Effects::DiscRead> palette_requests;
  std::vector<std::pair<Effects::VramRect, std::vector<std::uint16_t>>>
      palette_uploads;
  // When set, palette uploads also land here, as the live host's land in
  // the game's pages.
  VS::Render::PageSpace* pages = nullptr;
  std::uintptr_t next_id = 0x100;

  Effects::EffectDiscLayout DiscLayout() override { return layout; }
  Effects::DiscReadId AllocateRead(Effects::DiscRead read) override {
    requested.push_back(read);
    if (queue_full) return Effects::DiscReadId::kNone;
    return ReadId(next_id++);
  }
  bool EnqueueRead(Effects::DiscReadId read,
                   Effects::EffectBufferId destination) override {
    enqueued.emplace_back(read, destination);
    return !start_failed;
  }
  Effects::DiscReadId CompleteRefusedRead(
      Effects::DiscRead /*read*/,
      Effects::EffectBufferId /*destination*/) override {
    ++refused_completions;
    return start_failed ? Effects::DiscReadId::kNone : ReadId(0x900);
  }
  Effects::DiscReadStatus ReadStatus(Effects::DiscReadId /*read*/) override {
    if (failed) return Effects::DiscReadStatus::kFailed;
    return loaded ? Effects::DiscReadStatus::kLoaded
                  : Effects::DiscReadStatus::kPending;
  }
  void AbandonRead(Effects::DiscReadId read) override {
    if (read != Effects::DiscReadId::kNone) {
      cancelled.push_back(read);
      released.push_back(read);
    }
  }
  void ReleaseRead(Effects::DiscReadId read) override {
    released.push_back(read);
  }
  Effects::EffectBuffer AllocateBuffer(std::size_t bytes) override {
    allocations.push_back(bytes);
    return {.id = BufferId(next_id++), .capacity = bytes};
  }
  void FreeBuffer(Effects::EffectBufferId buffer) override {
    freed.push_back(buffer);
  }
  void AcquirePurgeOverlayWorkspace() override { ++overlay_acquired; }
  void ReleasePurgeOverlayWorkspace() override { ++overlay_released; }
  Effects::EffectBuffer AllocatePurgeBuffer(std::size_t bytes) override {
    overlay_allocations.push_back(bytes);
    return overlay;
  }
  void ReserveTexturePage(std::uint32_t page) override {
    reserved.push_back(page);
  }
  void RetireTexturePage(std::uint32_t page) override {
    retired.push_back(page);
  }
  std::optional<std::vector<std::uint16_t>> LoadTexturePage(
      Effects::DiscRead source) override {
    texture_requests.push_back(source);
    return texture;
  }
  void UploadImage(const Effects::VramRect& area,
                   std::span<const std::uint16_t> words) override {
    uploads.emplace_back(
        area, std::vector<std::uint16_t>(words.begin(), words.end()));
  }
  std::optional<std::vector<std::uint16_t>> LoadPalette(
      Effects::DiscRead source) override {
    palette_requests.push_back(source);
    return palette;
  }
  void UploadPalette(const Effects::VramRect& area,
                     std::span<const std::uint16_t> words) override {
    palette_uploads.emplace_back(
        area, std::vector<std::uint16_t>(words.begin(), words.end()));
    if (pages != nullptr) {
      pages->Upload({.x = area.x, .y = area.y, .w = area.w, .h = area.h},
                    words.data());
    }
  }
};

class FakeLifecycleHost final : public Effects::EffectLifecycleHost {
 public:
  int resets = 0;
  std::vector<Effects::EffectPackageId> empty_bindings;
  std::vector<std::int32_t> pools;
  int cleared = 0;

  void ResetPackageRequests() override { ++resets; }
  void BindEmptyPackage(Effects::EffectPackageId package) override {
    empty_bindings.push_back(package);
  }
  void AcquireParticlePool(std::int32_t count) override {
    pools.push_back(count);
  }
  void ClearReloadedBlocks() override { ++cleared; }
};

class FakePackageHost final : public Effects::EffectPackageHost {
 public:
  std::vector<std::size_t> texture_tables;
  std::vector<std::size_t> sound_banks;
  std::vector<std::size_t> auxiliary;

  void BindTextureTables(std::span<std::byte> block) override {
    texture_tables.push_back(block.size());
  }
  void BindSoundBank(std::span<std::byte> block) override {
    sound_banks.push_back(block.size());
  }
  std::int32_t BindAuxiliarySound(std::span<std::byte> block) override {
    auxiliary.push_back(block.size());
    return 77;
  }
};

class FakeForceHost final : public Effects::ParticleForceHost {
 public:
  std::vector<Math::Vec3> gravity;
  std::vector<std::int32_t> drag;

  void SetParticleGravity(Math::Vec3 value) override {
    gravity.push_back(value);
  }
  void SetParticleDrag(std::int32_t value) override { drag.push_back(value); }
};

class FakePluginHost final : public Effects::PluginUpdateHost {
 public:
  std::vector<bool> present;
  std::vector<std::size_t> calls;

  std::size_t EntryCount() override { return present.size(); }
  bool HasPluginEntry(std::size_t entry) override { return present[entry]; }
  std::int32_t UpdatePlugin(std::size_t entry) override {
    calls.push_back(entry);
    return static_cast<std::int32_t>(entry * 10);
  }
};

// The current package bound to the action package record for one test;
// the package pointers, the action record and the curve samples are
// restored afterwards.
struct LivePackageScope {
  VS::Effects::LiveEffectPackage saved_action = VS::Effects::actionPackage;
  VS::Effects::LiveEffectPackage* saved_package = VS::Effects::package;
  VS::Effects::LiveEffectPackage* saved_saved = VS::Effects::savedPackage;
  std::vector<std::int32_t> saved_samples;

  LivePackageScope() {
    const auto samples = Effects::LiveEffectCurveSamples();
    saved_samples.assign(samples.begin(), samples.end());
    VS::Effects::actionPackage = {};
    VS::Effects::package = &VS::Effects::actionPackage;
  }
  LivePackageScope(const LivePackageScope&) = delete;
  LivePackageScope& operator=(const LivePackageScope&) = delete;
  LivePackageScope(LivePackageScope&&) = delete;
  LivePackageScope& operator=(LivePackageScope&&) = delete;
  ~LivePackageScope() {
    VS::Effects::package = &VS::Effects::actionPackage;
    Effects::ForgetLivePackageExtents();
    VS::Effects::actionPackage = saved_action;
    VS::Effects::package = saved_package;
    VS::Effects::savedPackage = saved_saved;
    std::ranges::copy(saved_samples, Effects::LiveEffectCurveSamples().begin());
  }
};

struct TrapTileProducerScope {
  LivePackageScope package;
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, std::size_t{256} * 1024> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  decltype(VS::Effects::secondaryPackage) saved_secondary =
      VS::Effects::secondaryPackage;
  decltype(VS::Effects::secondaryRequest) saved_request =
      VS::Effects::secondaryRequest;
  decltype(VS::Effects::savedActionCamera) saved_camera =
      VS::Effects::savedActionCamera;
  decltype(VS::Effects::effectCamera) saved_effect_camera =
      VS::Effects::effectCamera;
  VS::Effects::LiveEffectInstance* saved_instances =
      VS::Effects::secondaryInstances;
  int saved_busy = VS::Effects::effectBusyFlags;
  decltype(std::to_array(VS::Effects::tokenBitmaps)) saved_tokens =
      std::to_array(VS::Effects::tokenBitmaps);
  std::array<char, 256> script{};

  TrapTileProducerScope() {
    VS::Effects::secondaryPackage = {};
    VS::Effects::secondaryPackage.programs = script.data();
    VS::Effects::secondaryRequest = {};
    VS::Effects::secondaryInstances = nullptr;
    VS::Effects::effectBusyFlags = 0;
    std::ranges::fill(VS::Effects::tokenBitmaps, 0);
  }
  ~TrapTileProducerScope() {
    VS::Effects::secondaryPackage = saved_secondary;
    VS::Effects::secondaryRequest = saved_request;
    VS::Effects::savedActionCamera = saved_camera;
    VS::Effects::effectCamera = saved_effect_camera;
    VS::Effects::secondaryInstances = saved_instances;
    VS::Effects::effectBusyFlags = saved_busy;
    std::ranges::copy(saved_tokens, VS::Effects::tokenBitmaps);
  }
};

void CheckTrapTileRequestHeader(
    const VS::Effects::LiveActionEffectRequest& request) {
  CHECK(request.effect_id == 33);
  CHECK(request.count == 1);
  CHECK(request.other_count == 0);
  CHECK(request.source.type == 4);
  CHECK(request.source.Actor().actor == 0);
  CHECK(request.source.Actor().part == 0);
}

void CheckTrapTileTarget(const VS::Effects::LiveActionEffectTarget& target) {
  CHECK(target.type == 5);
  CHECK(target.position.vx == 320);
  CHECK(target.position.vz == 448);
  CHECK(target.position.vy == -12);
  CHECK(target.position.pad == 0);
}
}  // namespace

TEST_CASE("Trap tile producer initializes copied actor endpoint and busy gate",
          "[trap-tile-initialization][effects]") {
  TrapTileProducerScope fixture;
  VS::Actors::ActorLocation location{};
  location.packed_tile.target = {
      .tile_x = 2, .tile_layer = 0, .tile_z = 3, .facing = 0};
  location.position.vy = -12;
  using LocationBytes =
      std::array<std::byte, sizeof(VS::Actors::ActorLocation)>;
  const auto before = std::bit_cast<LocationBytes>(location);
  VS::Effects::LiveSpawnTrapTileEffect(&location);
  CheckTrapTileRequestHeader(VS::Effects::secondaryRequest);
  CheckTrapTileTarget(VS::Effects::secondaryRequest.targets[0]);
  CHECK(std::bit_cast<LocationBytes>(location) == before);
  VS::Effects::effectBusyFlags = 2;
  VS::Effects::secondaryRequest.effect_id = 77;
  VS::Effects::LiveSpawnTrapTileEffect(&location);
  CHECK(VS::Effects::secondaryRequest.effect_id == 77);
}

TEST_CASE("Effect curves sample by id",
          "[effects][effects-resources-transforms]") {
  const CurveFixture fixture;
  const Effects::EffectCurveBlock block = fixture.Block();
  using Status = Effects::CurveSampleStatus;
  CHECK(Effects::SampleEffectCurve(block, 1, 4).value == 20);
  CHECK(Effects::SampleEffectCurve(block, 1, 4).status == Status::kSampled);
  CHECK(Effects::SampleEffectCurve(block, 4, 9).value == 10);
  const auto negative = Effects::SampleEffectCurve(block, 1, -1);
  CHECK(negative.status == Status::kNegativeDistance);
  CHECK(negative.value == 0);
  CHECK(Effects::IsCurveRefusal(Status::kUnboundCurve));
  CHECK_FALSE(Effects::IsCurveRefusal(Status::kNoCurve));
}

TEST_CASE("Effect curves refuse what the block lacks",
          "[effects][effects-resources-transforms]") {
  const CurveFixture fixture;
  const Effects::EffectCurveBlock block = fixture.Block();
  using Status = Effects::CurveSampleStatus;
  CHECK(Effects::SampleEffectCurve(block, 0, 1).status == Status::kNoCurve);
  CHECK(Effects::SampleEffectCurve(block, 6, 1).status == Status::kNoCurve);
  CHECK(Effects::SampleEffectCurve(block, -1, 1).status ==
        Status::kNegativeCurve);
  CHECK(Effects::SampleEffectCurve(block, 2, 1).status ==
        Status::kUnboundCurve);
  CHECK(Effects::SampleEffectCurve(block, 5, 1).status ==
        Status::kUnboundCurve);
  CHECK(Effects::SampleEffectCurve(block, 3, 1).status == Status::kEmptyCurve);
}

TEST_CASE("Effect curve sweeps write only the curves the block holds",
          "[effects][effects-resources-transforms]") {
  const CurveFixture fixture;
  const Effects::EffectCurveBlock block = fixture.Block();
  std::array<std::int32_t, 5> samples{-1, -1, -1, -1, -1};
  const auto sweep = Effects::SampleAllEffectCurves(block, 2, samples);
  CHECK(sweep.written == 2);
  CHECK(sweep.refused == 3);
  CHECK(samples == std::array<std::int32_t, 5>{-1, 30, -1, -1, 10});

  // Slots past the sample table are refused rather than written.
  std::array<std::int32_t, 2> short_samples{};
  const auto clipped = Effects::SampleAllEffectCurves(block, 0, short_samples);
  CHECK(clipped.written == 1);
  CHECK(clipped.refused == 4);
  CHECK(short_samples[1] == 10);
}

TEST_CASE("Segmented effect curves interpolate their steps",
          "[effects][effects-resources-transforms]") {
  const std::span<const std::uint8_t> table = kSegmentedTable;
  CHECK(Effects::SampleSegmentedEffectCurve(table, 0, 0).value == 10);
  CHECK(Effects::SampleSegmentedEffectCurve(table, 0, 2).value == 20);
  CHECK(Effects::SampleSegmentedEffectCurve(table, 0, 4).value == 30);
  CHECK(Effects::SampleSegmentedEffectCurve(table, 0, 5).value == -1);
  CHECK(Effects::SegmentedEffectCurveDuration(table, 0).value == 5);
}

TEST_CASE("Segmented effect curves refuse what the table lacks",
          "[effects][effects-resources-transforms]") {
  using Status = Effects::CurveSampleStatus;
  const std::span<const std::uint8_t> table = kSegmentedTable;
  CHECK(Effects::SampleSegmentedEffectCurve(table, 1, 0).status ==
        Status::kNoCurve);
  CHECK(Effects::SegmentedEffectCurveDuration(table, 1).status ==
        Status::kNoCurve);
  CHECK(Effects::SampleSegmentedEffectCurve(table, -1, 0).status ==
        Status::kNegativeCurve);
  CHECK(Effects::SampleSegmentedEffectCurve(table.first(3), 0, 0).status ==
        Status::kNoBlock);
}

TEST_CASE("Segmented effect curves refuse steps that leave the table",
          "[effects][effects-resources-transforms]") {
  using Status = Effects::CurveSampleStatus;
  const std::span<const std::uint8_t> table = kSegmentedTable;
  // A curve whose steps run off the table is refused, not read past.
  CHECK(Effects::SampleSegmentedEffectCurve(table.first(9), 0, 9).status ==
        Status::kLeavesBlock);
  CHECK(Effects::SegmentedEffectCurveDuration(table.first(9), 0).status ==
        Status::kLeavesBlock);
  auto bad_offset = kSegmentedTable;
  bad_offset[4] = 0x40;
  CHECK(Effects::SampleSegmentedEffectCurve(bad_offset, 0, 0).status ==
        Status::kLeavesBlock);
}

namespace {
// The mask 0x15 starts channels 0 and 2; bit 4 is past the four channels.
Effects::CameraShakeChannel StartedChannel() {
  return {.phase = 0,
          .shape_curve = 3,
          .step_uses_curve = false,
          .random_step_uses_curve = false,
          .step_curve = 7,
          .random_step_curve = 10,
          .amplitude = 0x80,
          .angle = 3};
}

void StartShakeChannels(Effects::EffectCameraState& state,
                        FakeCameraHost& host) {
  host.random = 23;
  Effects::StartCameraShakeChannels(state, host, 0x15,
                                    {.shape_curve = 0x23,
                                     .amplitude = 0x180,
                                     .step_uses_curve = 2,
                                     .step_curve_or_value = 7,
                                     .random_step_uses_curve = 0,
                                     .random_step_curve_or_value = 10});
}
}  // namespace

TEST_CASE("Effect camera shake channels start by mask",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host;
  StartShakeChannels(state, host);
  CHECK(state.channels[0] == StartedChannel());
  CHECK(state.channels[1] == Effects::CameraShakeChannel{});
  CHECK(state.channels[2] == StartedChannel());
  CHECK(state.enabled_channels == 0x5);
}

TEST_CASE("Effect camera shake phase steps sample their curves",
          "[effects][effects-resources-transforms]") {
  FakeCameraHost host;
  host.random = 23;
  // A zero random limit draws nothing.
  CHECK(Effects::RandomCameraShakePhaseStep(Effects::CameraShakeChannel{},
                                            host) == 0);
  CHECK(host.random_calls == 0);
  host.curve = {.value = 300};
  const Effects::CameraShakeChannel sampled{.step_uses_curve = true,
                                            .random_step_uses_curve = true};
  CHECK(Effects::CameraShakePhaseStep(sampled, host) == 44);
  CHECK(Effects::RandomCameraShakePhaseStep(sampled, host) == 23);
}

TEST_CASE("Effect camera shake channels stop, enable and disable by mask",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host;
  StartShakeChannels(state, host);
  Effects::StopCameraShakeChannels(state, 0x4);
  CHECK(state.channels[2].phase == 0xFF);
  CHECK(state.enabled_channels == 0x1);
  Effects::EnableCameraShakeChannels(state, 0xA);
  CHECK(state.enabled_channels == 0xB);
  Effects::DisableCameraShakeChannels(state, 0x2);
  CHECK(state.enabled_channels == 0x9);
  Effects::DisableCameraShakeChannels(state, 0);
  CHECK(state.enabled_channels == 0);
}

TEST_CASE("Effect camera motion resets every shake channel",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host;
  StartShakeChannels(state, host);
  state.motion_frame = 3;
  state.motion_duration = 9;
  state.transition_mode = 2;
  state.enabled_channels = 0xF;
  Effects::ResetEffectCameraMotion(state);
  CHECK(state.enabled_channels == 0);
  CHECK(state.transition_mode == 0);
  CHECK(state.motion_frame == 0);
  CHECK(state.motion_duration == 0);
  for (const auto& channel : state.channels) CHECK(channel.phase == 0xFF);
}

TEST_CASE("Effect camera shake follows its shape curve until it ends",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host;
  const Effects::CameraShakeChannel channel{
      .phase = 0, .step_curve = 7, .amplitude = 0x80, .angle = 32};
  state.channels[0] = channel;
  state.channels[3] = channel;
  state.enabled_channels = 0x9;
  host.segmented = {.value = 64};
  Effects::UpdateCameraShakeChannels(state, host);
  // A quarter turn at full shape and half amplitude.
  CHECK(state.camera.shake_lateral == 0x20000);
  CHECK(state.camera.shake_roll == 0x20);
  CHECK(state.channels[0].angle == 39);
  CHECK(state.channels[0].phase == 1);

  // The curve's end stops a channel; a refused curve stops it as well.
  host.segmented = {.value = -1};
  state.enabled_channels = 0x1;
  Effects::UpdateCameraShakeChannels(state, host);
  CHECK(state.channels[0].phase == 0xFF);
  CHECK(state.enabled_channels == 0);
  host.segmented = {.value = 0,
                    .status = Effects::CurveSampleStatus::kLeavesBlock};
  state.enabled_channels = 0x8;
  Effects::UpdateCameraShakeChannels(state, host);
  CHECK(state.channels[3].phase == 0xFF);
  CHECK(state.enabled_channels == 0);
}

TEST_CASE("Effect camera transitions hold, then finish and stop applying",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host;
  state.motion_ends[0] = {.position = {.x = 0, .y = 0, .z = 10 << 12},
                          .look_at = {},
                          .shake_lateral = 99,
                          .roll = 0x8000 + 100,
                          .near_clip = 5,
                          .projection_distance = 256,
                          .far_clip = 900};
  state.motion_duration = 2;
  state.transition_mode =
      static_cast<std::uint32_t>(Effects::CameraTransition::kHold);
  for (int frame = 0; frame < 4; ++frame) {
    Effects::UpdateEffectCameraMotion(state, host);
  }
  REQUIRE(host.applied.size() == 3);
  const Effects::AppliedEffectCamera expected{
      .position = {.x = 0, .y = 0, .z = 10 << 12},
      .look_at = {},
      .roll = 100,
      .near_clip = 5,
      .projection_distance = 256,
      .far_clip = 900,
      .texture_lod_hint = 0};
  CHECK(host.applied[0] == expected);
  CHECK(host.applied[2] == expected);
  CHECK(state.camera.shake_lateral == 0);
  CHECK(state.transition_mode == 0);
  CHECK(state.motion_duration == 0);
  CHECK(state.motion_frame == 0);
}

namespace {
FakeCameraHost FieldCameraHost() {
  FakeCameraHost host;
  host.field = {.position = {.x = 1, .y = 2, .z = 3},
                .look_at = {.x = 4, .y = 5, .z = 6},
                .roll = 10,
                .near_clip = 20,
                .projection_distance = 30,
                .far_clip = 40};
  return host;
}
}  // namespace

TEST_CASE("Effect camera capture keeps the shake and offsets the roll",
          "[effects][effects-resources-transforms]") {
  FakeCameraHost host = FieldCameraHost();
  Effects::EffectCameraPose pose{.shake_lateral = 77};
  Effects::CaptureEffectCamera(host, pose);
  CHECK(pose.shake_lateral == 77);
  CHECK(pose.roll == 0x8000 + 10);
  CHECK(pose.position == Math::Vec3{.x = 1, .y = 2, .z = 3});
}

TEST_CASE("Effect camera focus eases from the captured camera",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host = FieldCameraHost();
  Effects::FocusCameraOnEffectTransform(state, host, {.x = 7, .y = 8, .z = 9},
                                        0);
  CHECK(state.motion_ends[0].look_at == Math::Vec3{.x = 4, .y = 5, .z = 6});
  CHECK(state.motion_ends[1].look_at ==
        Math::Vec3{.x = 7 << 12, .y = 8 << 12, .z = 9 << 12});
  CHECK(state.motion_ends[1].far_clip == 40);
  CHECK(state.motion_duration == 1);
  CHECK(state.motion_frame == 0);
  CHECK(state.transition_mode == 2);
}

TEST_CASE("Effect camera restore eases back to the saved action camera",
          "[effects][effects-resources-transforms]") {
  Effects::EffectCameraState state{};
  FakeCameraHost host = FieldCameraHost();
  Effects::FocusCameraOnEffectTransform(state, host, {.x = 7, .y = 8, .z = 9},
                                        0);
  state.saved_action_camera.roll = 1234;
  Effects::RestoreActionEffectCamera(state, host, 5);
  CHECK(state.motion_ends[1] == state.saved_action_camera);
  CHECK(state.motion_duration == 5);
}

namespace {
// Two block-10 records and a partial third; the first sets every field.
std::vector<std::byte> TransformDefinitionBlock() {
  std::vector<std::byte> block((2 * Effects::kTransformDefinitionBytes) + 10);
  PutHalfword(block, 0x00, 0x1234);
  block[0x02] = std::byte{5};
  block[0x03] = std::byte{6};
  block[0x04] = std::byte{1};
  block[0x05] = std::byte{2};
  block[0x06] = std::byte{3};
  block[0x07] = std::byte{4};
  PutHalfword(block, 0x08, 0x0102);
  PutHalfword(block, 0x0A, 0x0A0B);
  PutHalfword(block, 0x0C, 0x0304);
  block[0x0E] = std::byte{9};
  block[0x0F] = std::byte{0x73};
  PutHalfword(block, 0x10, 0x0506);
  PutHalfword(block, 0x12, 0x0708);
  PutHalfword(block, 0x14, 0xFFFB);
  PutHalfword(block, 0x16, 100);
  PutHalfword(block, 0x2C, 4096);
  PutHalfword(block, 0x36, 0x8000);
  PutHalfword(block, Effects::kTransformDefinitionBytes, 0xBEEF);
  return block;
}

std::array<Effects::TransformDefinition, 4> DecodedTransformDefinitions() {
  std::array<Effects::TransformDefinition, 4> definitions{};
  REQUIRE(Effects::ReadTransformDefinitions(TransformDefinitionBlock(),
                                            definitions) == 2);
  return definitions;
}
}  // namespace

TEST_CASE("Transform definitions decode the attachment and curve ids",
          "[effects][effects-resources-transforms]") {
  const auto definitions = DecodedTransformDefinitions();
  const auto& first = definitions[0];
  CHECK(first.flags == 0x1234);
  CHECK(first.attach_actor == 5);
  CHECK(first.attach_bone == 6);
  CHECK(first.translation_curve == 1);
  CHECK(first.curve == 2);
  CHECK(first.rotation_curve == 3);
  CHECK(first.scale_curve == 4);
}

TEST_CASE("Transform definitions decode the rotation, mode and radius",
          "[effects][effects-resources-transforms]") {
  const auto definitions = DecodedTransformDefinitions();
  const auto& first = definitions[0];
  CHECK(first.rotation_x == 0x0102);
  CHECK(first.mode == 0x0A0B);
  CHECK(first.rotation_y == 0x0304);
  CHECK(first.limit == 9);
  CHECK(first.radius == 3);
  CHECK(first.radius_jitter == 7);
  CHECK(first.rotation_z == 0x0506);
}

TEST_CASE("Transform definitions decode the ranges and whole records",
          "[effects][effects-resources-transforms]") {
  const auto definitions = DecodedTransformDefinitions();
  const auto& first = definitions[0];
  CHECK(first.shape == 0x0708);
  CHECK(first.rotation_range[0] == Math::ScalarSpan{.start = -5, .end = 100});
  CHECK(first.scale_range[0].start == 4096);
  CHECK(first.scale_range[2].end == -0x8000);
  CHECK(definitions[1].flags == 0xBEEF);
  CHECK(definitions[2] == Effects::TransformDefinition{});
}

TEST_CASE("Transform definitions read only whole records that fit",
          "[effects][effects-resources-transforms]") {
  const auto block = TransformDefinitionBlock();
  std::array<Effects::TransformDefinition, 1> one{};
  CHECK(Effects::ReadTransformDefinitions(block, one) == 1);
  std::array<Effects::TransformDefinition, 4> definitions{};
  CHECK(Effects::ReadTransformDefinitions(
            std::span(block).first(Effects::kTransformDefinitionBytes - 1),
            definitions) == 0);
}

namespace {
// A state the initialisation must overwrite.
Effects::TransformState DirtyTransformState() {
  Effects::TransformState state{};
  state.flags = 0xF;
  state.frame = 9;
  state.position = {.x = 1, .y = 1, .z = 1};
  return state;
}

// Two definitions initialised over three dirty states.
std::array<Effects::TransformState, 3> InitializedTransformStates() {
  std::array<Effects::TransformDefinition, 2> definitions{};
  definitions[0] = {.flags = static_cast<std::uint16_t>(
                        kAttached | kAttachToReceiver | kKeepEndpointBone |
                        kTargeted | kTargetEmitter),
                    .attach_bone = 9,
                    .rotation_x = 0xFFFF,
                    .mode = 0x0500,
                    .rotation_y = 2,
                    .rotation_z = 3};
  definitions[1] = {.flags = static_cast<std::uint16_t>(kAttached | kTargeted),
                    .attach_actor = 0x12,
                    .attach_bone = 2,
                    .mode = 0x0311};
  const Effects::TransformEndpoints endpoints{
      .emit_from = {.type = 1,
                    .position = {.x = 10, .y = 20, .z = 30, .pad = 0}},
      .emit_to = {.type = Effects::kActorPartEndpoint, .actor = 3, .part = 7}};
  std::array<Effects::TransformState, 3> states{};
  states.fill(DirtyTransformState());
  REQUIRE(Effects::InitializeTransformStates(definitions, endpoints, states) ==
          2);
  return states;
}
}  // namespace

TEST_CASE("Transform states reset and take the definition's rotation",
          "[effects][effects-resources-transforms]") {
  const auto states = InitializedTransformStates();
  CHECK(states[0].rotation == std::array<std::int16_t, 3>{-1, 2, 3});
  CHECK(states[0].flags == 0);
  CHECK(states[0].frame == 0);
  CHECK(states[0].position == Math::Vec3{});
  CHECK(states[0].facing.rotation == Math::IdentityRotation());
}

TEST_CASE("Transform states attach to the receiver and target the emitter",
          "[effects][effects-resources-transforms]") {
  const auto states = InitializedTransformStates();
  CHECK(states[0].actor == 3);
  CHECK(states[0].bone == 7);
  CHECK(states[0].target_actor == Effects::kNoAttachment);
  CHECK(states[0].target_bone == 5);
  CHECK(states[0].saved ==
        Effects::TransformPoint{.x = 10, .y = 20, .z = 30, .pad = 0});
}

TEST_CASE("Transform states resolve the origin and camera-offset ids",
          "[effects][effects-resources-transforms]") {
  const auto states = InitializedTransformStates();
  CHECK(states[1].actor == Effects::kOriginAttachment);
  CHECK(states[1].bone == 2);
  CHECK(states[1].target_actor == Effects::kCameraOffsetAttachment);
  CHECK(states[1].target_bone == 3);
  CHECK(states[2] == DirtyTransformState());
}

TEST_CASE("Animated local transforms refuse curve ids past the samples",
          "[effects][effects-resources-transforms]") {
  std::array<std::int16_t, 3> rotation{1, 2, 3};
  Effects::TransformDefinition definition{};
  auto still = Effects::BuildAnimatedLocalTransform(
      definition, rotation, std::span<const std::int32_t>{});
  const auto& still_transform = Required(still);
  CHECK(still_transform.rotation == Math::IdentityRotation());
  CHECK(still_transform.translation == Math::Vec3{});

  definition.flags = kAnimatedLocal;
  definition.rotation_curve = 1;
  definition.translation_curve = 2;
  definition.scale_curve = 0;
  definition.rotation_range[0] = {.start = 0, .end = 100};
  definition.translation_range[0] = {.start = 0, .end = 256};
  for (auto& scale : definition.scale_range) scale = {4096, 4096};
  const std::array<std::int32_t, 3> samples{0, 128, 64};
  auto animated =
      Effects::BuildAnimatedLocalTransform(definition, rotation, samples);
  const auto& animated_transform = Required(animated);
  CHECK(rotation == std::array<std::int16_t, 3>{101, 2, 3});
  CHECK(animated_transform.translation == Math::Vec3{.x = 128, .y = 0, .z = 0});

  definition.scale_curve = 3;
  CHECK_FALSE(
      Effects::BuildAnimatedLocalTransform(definition, rotation, samples)
          .has_value());
  CHECK(rotation == std::array<std::int16_t, 3>{101, 2, 3});
}

namespace {
// A targeted linear motion over three steps from a saved target.
Effects::TransformDefinition TargetedLinearMotion() {
  return {.flags = static_cast<std::uint16_t>(kTargeted | kLinearMotion),
          .curve = 4,
          .limit = 3};
}

Effects::TransformState SavedTargetState(std::int16_t frame) {
  Effects::TransformState state{};
  state.saved = {.x = 400, .y = 800, .z = -400, .pad = 0};
  state.frame = frame;
  return state;
}
}  // namespace

TEST_CASE("Transform motion moves along the target line",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  Effects::TransformDefinition definition = TargetedLinearMotion();
  Effects::TransformState state = SavedTargetState(2);
  using Status = Effects::TransformStatus;
  CHECK(Effects::InterpolateTransformPosition(definition, state, host) ==
        Status::kApplied);
  CHECK(state.position == Math::Vec3{.x = 200, .y = 400, .z = -200});

  definition.mode = kFromSavedTarget;
  state.frame = 1;
  CHECK(Effects::InterpolateTransformPosition(definition, state, host) ==
        Status::kApplied);
  CHECK(state.position == Math::Vec3{.x = 300, .y = 600, .z = -300});
}

TEST_CASE("Transform motion eases along the definition's curve",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  Effects::TransformDefinition definition = TargetedLinearMotion();
  Effects::TransformState state = SavedTargetState(1);
  // Curve easing samples the definition's curve (1-based) at the frame.
  definition.mode = 2 << 5;
  host.curve = {.value = 64};
  CHECK(Effects::InterpolateTransformPosition(definition, state, host) ==
        Effects::TransformStatus::kApplied);
  CHECK(state.position == Math::Vec3{.x = 200, .y = 400, .z = -200});
  CHECK(host.curve_ids == std::vector<std::int32_t>{5});
}

TEST_CASE("Transform motion keeps the position for an unknown easing",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  Effects::TransformDefinition definition = TargetedLinearMotion();
  Effects::TransformState state = SavedTargetState(1);
  state.position = {.x = 200, .y = 400, .z = -200};
  using Status = Effects::TransformStatus;
  // Easing 3 has no interpolation: the position is kept.
  definition.mode = 3 << 5;
  CHECK(Effects::InterpolateTransformPosition(definition, state, host) ==
        Status::kUnknownEasing);
  CHECK(Effects::InterpolateTransformSpline(definition, state, host) ==
        Status::kUnknownEasing);
  CHECK(state.position == Math::Vec3{.x = 200, .y = 400, .z = -200});
}

TEST_CASE("Transform motion frames advance while the limit allows",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  const Effects::TransformDefinition definition = TargetedLinearMotion();
  Effects::TransformState state = SavedTargetState(3);
  // The frame advances while the state asks and the limit allows.
  state.flags = kFrameAdvances;
  CHECK(Effects::AdvanceTransformMotion(definition, state, host) ==
        Effects::TransformStatus::kApplied);
  CHECK(state.frame == 4);
  static_cast<void>(Effects::AdvanceTransformMotion(definition, state, host));
  CHECK(state.frame == 4);
}

TEST_CASE("Transform attachments resolve actors through their anchors",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  using Status = Effects::TransformStatus;
  Effects::TransformState state{};
  state.actor = 2;
  CHECK(Effects::ResolveTransformAttachment(state, host) == Status::kApplied);
  CHECK(host.anchor_calls == 1);
  CHECK(state.attachment == host.anchor);
  CHECK(state.saved.pad == 0x400);

  host.facing.reset();
  state.saved.pad = 7;
  CHECK(Effects::ResolveTransformAttachment(state, host) ==
        Status::kNoPlacement);
  CHECK(state.saved.pad == 7);
}

TEST_CASE("Transform attachments resolve the origin and the camera",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  using Status = Effects::TransformStatus;
  Effects::TransformState state{};
  state.actor = Effects::kOriginAttachment;
  CHECK(Effects::ResolveTransformAttachment(state, host) == Status::kApplied);
  CHECK(state.attachment.rotation == Math::IdentityRotation());
  CHECK(state.attachment.translation ==
        Math::Vec3{.x = 100, .y = 200, .z = 300});

  host.camera = {.position = {.x = 5 << 12, .y = 0, .z = 100 << 12},
                 .look_at = {.x = 5 << 12, .y = 0, .z = 0}};
  state.actor = Effects::kCameraAttachment;
  CHECK(Effects::ResolveTransformAttachment(state, host) == Status::kApplied);
  CHECK(state.attachment.translation == Math::Vec3{.x = 5, .y = 0, .z = 0});
}

TEST_CASE("Transform attachments keep the attachment for other ids",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  Effects::TransformState state{};
  state.attachment = host.anchor;
  // Other ids past the actors leave the attachment as it was.
  const Math::Transform3 before = state.attachment;
  state.actor = 0x13;
  CHECK(Effects::ResolveTransformAttachment(state, host) ==
        Effects::TransformStatus::kApplied);
  CHECK(state.attachment == before);
  CHECK(Effects::BuildEffectOriginAttachment(host).translation ==
        Math::Vec3{.x = 100, .y = 200, .z = 300});
}

TEST_CASE(
    "Live effect transforms preserve arithmetic without register writes",
    "[effects][effects-resources-transforms][effect-transform-explicit]") {
  constexpr auto kLow = std::numeric_limits<std::int32_t>::min();
  constexpr auto kHigh = std::numeric_limits<std::int32_t>::max();
  const auto point = GENERATE(Math::Vec3{}, Math::Vec3{32767, -32768, 17},
                              Math::Vec3{32768, -32769, 65535},
                              Math::Vec3{65536, kLow, kHigh});
  const std::array transforms{
      Math::Transform3{.rotation = Math::IdentityRotation(),
                       .translation = {100, -200, 300}},
      Math::Transform3{
          .rotation = {.m = {{{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}}}},
          .translation = {-900, 17, -300}},
      Math::Transform3{.rotation = {.m = {{{32767, 32767, 32767},
                                           {-32768, -32768, -32768},
                                           {32767, -32768, 32767}}}},
                       .translation = {kHigh, kLow, kHigh}}};
  for (const auto& transform : transforms) {
    const auto expected = ReferenceEffectTransform(transform, point);
    LoadIndependentEffectTransform();
    CHECK(Effects::LiveTransformHost().RotateTranslate(transform, point) ==
          expected);
    CheckIndependentEffectTransform();
  }
  Gte::Reset();
}

TEST_CASE(
    "Live camera attachments preserve independent transform state",
    "[effects][effects-resources-transforms][effect-transform-explicit]") {
  auto& camera = VS::Render::FrameScratchpad().camera;
  const auto saved = camera;
  const Math::Vec3 start{100, 200, 300};
  const auto distance = Math::SquareRootInteger(2000 * 2000);
  for (const auto end :
       {Math::Vec3{100, 200, 2300}, Math::Vec3{2100, 200, 300}}) {
    Math::StoreVector(camera.look_at, {100 * 4096, 200 * 4096, 300 * 4096});
    Math::StoreVector(camera.position,
                      {end.x * 4096, end.y * 4096, end.z * 4096});
    const Math::Transform3 frame{
        .rotation = Math::BuildLookAtOrientation(start, end),
        .translation = start};
    const auto expected =
        ReferenceEffectTransform(frame, {0, 0, distance - 1536});
    Effects::TransformState state{};
    state.actor = Effects::kCameraOffsetAttachment;
    LoadIndependentEffectTransform();
    CHECK(Effects::ResolveTransformAttachment(state,
                                              Effects::LiveTransformHost()) ==
          Effects::TransformStatus::kApplied);
    CHECK(state.attachment.translation == expected);
    CHECK(state.attachment.rotation == frame.rotation);
    CheckIndependentEffectTransform();
  }
  camera = saved;
  Gte::Reset();
}

TEST_CASE(
    "Live spline controls preserve independent transform state",
    "[effects][effects-resources-transforms][effect-transform-explicit]") {
  const bool reverse = GENERATE(false, true);
  Effects::TransformDefinition definition{};
  definition.mode = reverse ? kFromSavedTarget : 0;
  definition.radius = 3;
  definition.shape = 0xC400;
  Effects::TransformState state{};
  state.world.translation = {100, 200, 300};
  state.saved = {.x = 100, .y = 200, .z = 2300};
  const Math::Vec3 saved{100, 200, 2300};
  const auto start = reverse ? saved : state.world.translation;
  const auto end = reverse ? state.world.translation : saved;
  const Math::Transform3 frame{
      .rotation = Math::BuildLookAtOrientation(start, end),
      .translation = start};
  const auto distance = Math::SquareRootInteger(2000 * 2000);
  const auto first = ReferenceEffectTransform(frame, {96, 0, -distance / 2});
  const auto second =
      ReferenceEffectTransform(frame, {96, 0, distance + distance / 2});
  LoadIndependentEffectTransform();
  Effects::BuildTransformSplineControls(definition, state,
                                        Effects::LiveTransformHost());
  const Math::Vec3 first_point{state.control0.x, state.control0.y,
                               state.control0.z};
  const Math::Vec3 second_point{state.control1.x, state.control1.y,
                                state.control1.z};
  CHECK(first_point == first);
  CHECK(second_point == second);
  CheckIndependentEffectTransform();
  Gte::Reset();
}

TEST_CASE("Effect transform updates skip a frame for a curve past the samples",
          "[effects][effects-resources-transforms]") {
  FakeTransformHost host;
  std::array<Effects::TransformDefinition, 2> definitions{};
  definitions[0].flags = kAnimatedLocal;
  definitions[0].scale_curve = 20;
  std::array<Effects::TransformState, 2> states{};
  states[0].frame = 6;
  states[1].world.translation = {.x = 9, .y = 9, .z = 9};
  const Effects::TransformState refused = states[0];
  const auto pass = Effects::UpdateEffectTransforms(definitions, states, host);
  CHECK(pass.applied == 1);
  CHECK(pass.refused == 1);
  CHECK(states[0] == refused);
  CHECK(states[1].world.rotation == Math::IdentityRotation());
  CHECK(states[1].world.translation == Math::Vec3{});
  CHECK(states[1].view == states[1].world);
  CHECK(Effects::UpdateEffectTransforms(
            std::span<const Effects::TransformDefinition>{}, states, host)
            .applied == 0);
}

TEST_CASE("Effect resource contexts select, save and restore packages",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceContext context{.action = PackageId(1),
                                         .secondary = PackageId(2)};
  Effects::SelectEffectResourceContext(context, 7);
  CHECK(context.current == PackageId(1));
  Effects::SaveEffectResourceContext(context);
  Effects::SelectEffectResourceContext(context, 0);
  CHECK(context.current == PackageId(2));
  Effects::RestoreEffectResourceContext(context);
  CHECK(context.current == PackageId(1));
}

TEST_CASE("Effect resource initialisation clears reads, buffers and pages",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceContext context{.action = PackageId(1),
                                         .secondary = PackageId(2)};
  Effects::EffectResourceState state{
      .read = ReadId(4),
      .package_buffer = {.id = BufferId(5), .capacity = 8},
      .texture_buffer = {.id = BufferId(6), .capacity = 8},
      .purge_overlay_loaded = true,
      .loaded_texture_pages = 1U << 24};
  FakeLifecycleHost host;
  Effects::InitializeEffectResources(state, context, host);
  CHECK(state.read == Effects::DiscReadId::kNone);
  CHECK(state.package_buffer == Effects::EffectBuffer{});
  CHECK(state.texture_buffer == Effects::EffectBuffer{});
  CHECK_FALSE(state.purge_overlay_loaded);
  CHECK(state.loaded_texture_pages == 0);
}

TEST_CASE("Effect resource initialisation binds the secondary package",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceContext context{.action = PackageId(1),
                                         .secondary = PackageId(2)};
  Effects::SelectEffectResourceContext(context, 7);
  Effects::EffectResourceState state{};
  FakeLifecycleHost host;
  Effects::InitializeEffectResources(state, context, host);
  CHECK(host.resets == 1);
  CHECK(context.current == PackageId(2));
  CHECK(host.empty_bindings == std::vector{PackageId(2)});
}

namespace {
Effects::EffectPackageBlocks BlocksWithParameters(
    std::span<std::byte> parameters) {
  Effects::EffectPackageBlocks blocks{};
  blocks.parameters = parameters;
  return blocks;
}

// Blocks 2, 4, 7, 12 and 13 bound over a previous package's parameters.
struct KnownBlockWalk {
  std::vector<std::byte> package = BuildPackage({
      {.type = 2, .payload = {2, 0, 0, 0, 8, 0, 9, 0, 0xAA, 0xBB, 0, 0}},
      {.type = 4, .payload = {2, 0, 6, 0, 2, 3, 10, 11, 20, 21, 22, 0}},
      {.type = 7, .payload = {1, 2, 3, 4}},
      {.type = 12, .payload = {5, 6, 7, 8}},
      {.type = 13, .payload = {9, 9, 9, 9, 9, 9, 9, 9}},
  });
  std::array<std::byte, 4> previous{};
  Effects::EffectPackageBlocks blocks = BlocksWithParameters(previous);
  FakePackageHost host;
  Effects::PackageWalk walk =
      Effects::BindEffectPackageBlocks(package, blocks, host);

  KnownBlockWalk() = default;
  KnownBlockWalk(const KnownBlockWalk&) = delete;
  KnownBlockWalk& operator=(const KnownBlockWalk&) = delete;
  KnownBlockWalk(KnownBlockWalk&&) = delete;
  KnownBlockWalk& operator=(KnownBlockWalk&&) = delete;
  ~KnownBlockWalk() = default;
};
}  // namespace

TEST_CASE("Effect package walks bind known blocks until the terminator",
          "[effects][effects-resources-transforms]") {
  const KnownBlockWalk fixture;
  const auto& walk = fixture.walk;
  using Type = Effects::PackageBlockType;
  CHECK(walk.status == Effects::PackageWalkStatus::kEnded);
  CHECK(walk.blocks == 5);
  CHECK(walk.bound_types == (Effects::PackageBlockBit(Type::kAnimationTable) |
                             Effects::PackageBlockBit(Type::kCurves) |
                             Effects::PackageBlockBit(Type::kSoundBank) |
                             Effects::PackageBlockBit(Type::kAuxiliarySound)));
  CHECK(walk.curves.header_count == 2);
  CHECK(walk.curves.bound == 2);
  CHECK(walk.curves.refused == 0);
}

TEST_CASE("Effect package walks bind each curve's bytes",
          "[effects][effects-resources-transforms]") {
  const KnownBlockWalk fixture;
  CHECK(Bytes(fixture.blocks.curves[0]) == std::vector<std::uint8_t>{10, 11});
  CHECK(Bytes(fixture.blocks.curves[1]) ==
        std::vector<std::uint8_t>{20, 21, 22});
  CHECK(fixture.blocks.animation_count == 2);
}

TEST_CASE("Effect package walks bind the particle animations",
          "[effects][effects-resources-transforms]") {
  const KnownBlockWalk fixture;
  auto first = Effects::ParticleAnimationData(fixture.blocks, 0);
  CHECK(Bytes(Required(first)) == std::vector<std::uint8_t>{0xAA, 0xBB, 0, 0});
  auto second = Effects::ParticleAnimationData(fixture.blocks, 1);
  CHECK(Required(second).size() == 3);
  CHECK_FALSE(Effects::ParticleAnimationData(fixture.blocks, 2).has_value());
  CHECK_FALSE(Effects::ParticleAnimationData(fixture.blocks, -1).has_value());
}

TEST_CASE("Effect package walks bind sounds and keep views the package lacks",
          "[effects][effects-resources-transforms]") {
  const KnownBlockWalk fixture;
  CHECK(fixture.host.sound_banks == std::vector<std::size_t>{4});
  CHECK(fixture.host.auxiliary == std::vector<std::size_t>{8});
  CHECK(fixture.blocks.auxiliary_sound_handle == 77);
  // A block the package lacks keeps the previous package's view.
  CHECK(fixture.blocks.parameters.data() == fixture.previous.data());
}

TEST_CASE("Effect package walks refuse short, overlong and open packages",
          "[effects][effects-resources-transforms]") {
  Effects::EffectPackageBlocks blocks{};
  FakePackageHost host;
  using Status = Effects::PackageWalkStatus;
  auto short_block = BuildPackage({});
  short_block[0] = std::byte{2};
  short_block[2] = std::byte{3};
  CHECK(Effects::BindEffectPackageBlocks(short_block, blocks, host).status ==
        Status::kShortBlock);
  auto leaving = BuildPackage({{.type = 3, .payload = {1, 2, 3, 4}}});
  leaving[0] = std::byte{0x20};
  CHECK(Effects::BindEffectPackageBlocks(leaving, blocks, host).status ==
        Status::kLeavesPackage);
  auto unterminated =
      BuildPackage({{.type = 3, .payload = {1, 2, 3, 4}}}, false);
  CHECK(Effects::BindEffectPackageBlocks(unterminated, blocks, host).status ==
        Status::kNoTerminator);
  CHECK(Effects::BindEffectPackageBlocks({}, blocks, host).status ==
        Status::kNoTerminator);
}

TEST_CASE("Effect curve binding refuses curves past the block",
          "[effects][effects-resources-transforms]") {
  Effects::EffectPackageBlocks blocks{};
  std::array<std::byte, 10> clipped{};
  const std::array<std::uint8_t, 10> clipped_bytes{3, 0, 7, 0, 2,
                                                   2, 9, 1, 2, 3};
  std::ranges::transform(clipped_bytes, clipped.begin(),
                         [](std::uint8_t value) { return std::byte{value}; });
  const auto binding = Effects::BindEffectCurves(blocks, clipped);
  CHECK(binding.header_count == 3);
  CHECK(binding.bound == 1);
  CHECK(binding.refused == 2);
  CHECK(Bytes(blocks.curves[0]) == std::vector<std::uint8_t>{1, 2});
  CHECK(blocks.curves[1].empty());
  CHECK(blocks.curves[2].empty());
}

TEST_CASE("Effect curve binding refuses curves past its capacity",
          "[effects][effects-resources-transforms]") {
  Effects::EffectPackageBlocks blocks{};
  std::vector<std::byte> crowded(44);
  crowded[0] = std::byte{40};
  crowded[2] = std::byte{44};
  const auto capped = Effects::BindEffectCurves(blocks, crowded);
  CHECK(capped.header_count == 40);
  CHECK(capped.bound == 32);
  CHECK(capped.refused == 8);

  std::array<std::byte, 3> tiny{};
  CHECK(Effects::BindEffectCurves(blocks, tiny).refused == 1);
}

namespace {
constexpr std::array<std::int16_t, 6> kGravity{-100, 100, 0, 200, 50, 50};

// Gravity on curve 1, drag {0, 128} on curve 2, 30 frames, two transforms
// and timeline ids 1-4.
std::vector<std::byte> PackageParameterBytes() {
  std::vector<std::byte> parameters(Effects::kPackageParametersBytes);
  for (std::size_t i = 0; i < kGravity.size(); ++i) {
    PutHalfword(parameters, i * 2, static_cast<std::uint16_t>(kGravity[i]));
  }
  PutHalfword(parameters, 0xC, 0);
  PutHalfword(parameters, 0xE, 128);
  parameters[0x12] = std::byte{1};
  parameters[0x13] = std::byte{2};
  parameters[0x14] = std::byte{30};
  parameters[0x15] = std::byte{2};
  for (std::size_t i = 0; i < 4; ++i) {
    parameters[0x16 + i] = static_cast<std::byte>(i + 1);
  }
  return parameters;
}
}  // namespace

TEST_CASE("Package parameters read the ranges, counts and timelines",
          "[effects][effects-resources-transforms]") {
  const auto parameters = PackageParameterBytes();
  auto read = Effects::ReadPackageParameters(parameters);
  const auto& full = Required(read);
  CHECK(full.gravity_range == kGravity);
  CHECK(full.drag_range == std::array<std::int16_t, 2>{0, 128});
  CHECK(full.track_count == 30);
  CHECK(full.transform_count == 2);
  CHECK(full.timeline_ids == std::array<std::uint8_t, 4>{1, 2, 3, 4});
}

TEST_CASE("Package parameters accept a block 9 trimmed after two timelines",
          "[effects][effects-resources-transforms]") {
  const auto parameters = PackageParameterBytes();
  // Sixteen shipped packages end block 9 after two timeline ids.
  auto trimmed = Effects::ReadPackageParameters(
      std::span(parameters)
          .first(Effects::kPackageParametersRequiredBytes + 2));
  CHECK(Required(trimmed).timeline_ids ==
        std::array<std::uint8_t, 4>{1, 2, 0, 0});
  CHECK_FALSE(Effects::ReadPackageParameters(
                  std::span(parameters)
                      .first(Effects::kPackageParametersRequiredBytes - 1))
                  .has_value());
}

TEST_CASE("Package parameters drive the particle gravity and drag",
          "[effects][effects-resources-transforms]") {
  const auto parameters = PackageParameterBytes();
  FakeForceHost host;
  using Status = Effects::ParticleForceStatus;
  const std::array<std::int32_t, 3> samples{0, 64, 128};
  CHECK(Effects::UpdateParticleGravityAndDrag(parameters, samples, host) ==
        Status::kApplied);
  CHECK(host.gravity == std::vector{Math::Vec3{.x = 0, .y = 100, .z = 50}});
  CHECK(host.drag == std::vector<std::int32_t>{128});
  CHECK(Effects::UpdateParticleGravityAndDrag(parameters,
                                              std::span(samples).first(2),
                                              host) == Status::kCurveIndex);
  CHECK(Effects::UpdateParticleGravityAndDrag({}, samples, host) ==
        Status::kNoParameters);
  CHECK(host.gravity.size() == 1);
}

namespace {
constexpr Effects::DiscRead kResourceRead{.lba = 5, .size = 0x80};

Effects::EffectBuffer ReadDestination() {
  return {.id = BufferId(0x10), .capacity = 0x100};
}
}  // namespace

TEST_CASE("Effect resource reads issue once into their destination",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  const auto poll = Effects::PollEffectResourceRead(state, host, kResourceRead,
                                                    ReadDestination());
  CHECK(poll.pending);
  CHECK(poll.refusal == Effects::ResourceRefusal::kNone);
  CHECK(host.requested == std::vector{kResourceRead});
  REQUIRE(host.enqueued.size() == 1);
  CHECK(host.enqueued[0].second == BufferId(0x10));
}

TEST_CASE("Effect resource reads report pending until loaded",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  const auto destination = ReadDestination();
  static_cast<void>(
      Effects::PollEffectResourceRead(state, host, kResourceRead, destination));
  const auto issued = state.read;
  CHECK(issued != Effects::DiscReadId::kNone);
  CHECK(Effects::PollEffectResourceRead(state, host, kResourceRead, destination)
            .pending);
  CHECK(host.requested.size() == 1);
  host.loaded = true;
  const auto poll =
      Effects::PollEffectResourceRead(state, host, kResourceRead, destination);
  CHECK_FALSE(poll.pending);
  CHECK(host.released == std::vector{issued});
  CHECK(state.read == Effects::DiscReadId::kNone);
}

TEST_CASE("Effect resource reads refuse a missing buffer or oversized read",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  const auto destination = ReadDestination();
  using Refusal = Effects::ResourceRefusal;
  auto poll = Effects::PollEffectResourceRead(state, host, kResourceRead, {});
  CHECK_FALSE(poll.pending);
  CHECK(poll.refusal == Refusal::kNoBuffer);
  poll = Effects::PollEffectResourceRead(state, host, {.lba = 5, .size = 0x101},
                                         destination);
  CHECK(poll.refusal == Refusal::kReadTooLarge);
  poll = Effects::PollEffectResourceRead(state, host, {.lba = 5, .size = -1},
                                         destination);
  CHECK(poll.refusal == Refusal::kReadTooLarge);
  CHECK(host.requested.empty());
}

TEST_CASE("Effect resource reads complete a read the queue refuses",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.queue_full = true;
  CHECK(Effects::PollEffectResourceRead(state, host, kResourceRead,
                                        ReadDestination())
            .pending);
  CHECK(host.refused_completions == 1);
  CHECK(state.read == ReadId(0x900));
}

TEST_CASE("Effect resource reads release and refuse a failed read",
          "[effects][effects-resources-transforms][issue-61]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  const auto destination = ReadDestination();
  static_cast<void>(
      Effects::PollEffectResourceRead(state, host, kResourceRead, destination));
  const auto issued = state.read;
  host.failed = true;
  const auto poll =
      Effects::PollEffectResourceRead(state, host, kResourceRead, destination);
  CHECK_FALSE(poll.pending);
  CHECK(poll.refusal == Effects::ResourceRefusal::kReadFailed);
  CHECK(Effects::ProgressOf(poll) == Effects::LoadProgress::kFailed);
  CHECK(host.released == std::vector{issued});
  CHECK(state.read == Effects::DiscReadId::kNone);
}

TEST_CASE("Effect resource reads report a failed enqueue or fallback",
          "[effects][effects-resources-transforms][effect-overlay-images]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.queue_full = GENERATE(false, true);
  host.start_failed = true;
  const auto poll = Effects::PollEffectResourceRead(state, host, kResourceRead,
                                                    ReadDestination());
  CHECK(Effects::ProgressOf(poll) == Effects::LoadProgress::kFailed);
  CHECK(poll.refusal == Effects::ResourceRefusal::kReadFailed);
  CHECK(state.read == Effects::DiscReadId::kNone);
  CHECK(host.released.size() == (host.queue_full ? 0 : 1));
}

TEST_CASE("Effect load progress fails only on a missing buffer or read",
          "[effects][effects-resources-transforms][issue-61]") {
  using Refusal = Effects::ResourceRefusal;
  using Progress = Effects::LoadProgress;
  CHECK(Effects::ProgressOf({.pending = true}) == Progress::kPending);
  CHECK(Effects::ProgressOf({.pending = true, .refusal = Refusal::kNoBuffer}) ==
        Progress::kPending);
  CHECK(Effects::ProgressOf({}) == Progress::kDone);
  const auto [refusal, progress] =
      GENERATE(std::pair{Refusal::kNoBuffer, Progress::kFailed},
               std::pair{Refusal::kReadTooLarge, Progress::kFailed},
               std::pair{Refusal::kReadFailed, Progress::kFailed},
               std::pair{Refusal::kUnknownState, Progress::kFailed},
               std::pair{Refusal::kAssetIndex, Progress::kDone},
               std::pair{Refusal::kTextureMissing, Progress::kDone});
  CHECK(Effects::ProgressOf({.refusal = refusal}) == progress);
}

namespace {
// A package read in flight, a texture buffer and page, and plugins loading,
// as a replaced action effect holds them, then abandoned.
struct AbandonedLoads {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  Effects::DiscReadId read = Effects::DiscReadId::kNone;
  Effects::EffectBufferId package = Effects::EffectBufferId::kNone;

  AbandonedLoads() {
    Effects::ConfigureEffectPackageLoad(state, {.lba = 3, .size = 0x1800});
    static_cast<void>(Effects::LoadEffectPackage(state, host));
    read = state.read;
    package = state.package_buffer.id;
    state.texture_buffer = {.id = BufferId(0x700), .capacity = 0x8000};
    state.texture_index = 2;
    state.texture_state = Effects::TextureLoadState::kLoading;
    state.plugin_state = Effects::PluginLoadState::kLoading;
    state.loaded_texture_pages = 1U << 25;
    Effects::AbandonEffectResourceLoads(state, host);
  }
};
}  // namespace

TEST_CASE("Abandoned effect loads free what they hold once",
          "[effects][effects-resources-transforms][issue-61]") {
  AbandonedLoads loads;
  const FakeResourceHost& host = loads.host;
  CHECK(host.cancelled == std::vector{loads.read});
  CHECK(host.released == std::vector{loads.read});
  CHECK(host.freed == std::vector{BufferId(0x700), loads.package});
  CHECK(host.retired == std::vector<std::uint32_t>{25});

  Effects::AbandonEffectResourceLoads(loads.state, loads.host);
  CHECK(host.cancelled.size() == 1);
  CHECK(host.released.size() == 1);
  CHECK(host.freed.size() == 2);
  CHECK(host.retired.size() == 1);
}

TEST_CASE("Abandoned effect loads leave the loader idle",
          "[effects][effects-resources-transforms][issue-61]") {
  const AbandonedLoads loads;
  const Effects::EffectResourceState& state = loads.state;
  CHECK(state.read == Effects::DiscReadId::kNone);
  CHECK(state.texture_buffer == Effects::EffectBuffer{});
  CHECK(state.package_buffer == Effects::EffectBuffer{});
  CHECK(state.texture_index == 0);
  CHECK(state.texture_state == Effects::TextureLoadState::kIdle);
  CHECK(state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(state.loaded_texture_pages == 0);
}

TEST_CASE("Effect packages load into a buffer",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  Effects::ConfigureEffectPackageLoad(state, {.lba = 3, .size = 0x1800});
  CHECK(Effects::LoadEffectPackage(state, host).pending);
  CHECK(host.allocations == std::vector<std::size_t>{0x1800});
  CHECK(host.requested ==
        std::vector{Effects::DiscRead{.lba = 1003, .size = 0x1800}});
  CHECK(state.package_buffer.id != Effects::EffectBufferId::kNone);
  host.loaded = true;
  CHECK_FALSE(Effects::LoadEffectPackage(state, host).pending);
  CHECK(host.allocations.size() == 1);
}

TEST_CASE("Effect packages release their pages and buffer",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  Effects::ConfigureEffectPackageLoad(state, {.lba = 3, .size = 0x1800});
  static_cast<void>(Effects::LoadEffectPackage(state, host));
  host.loaded = true;
  static_cast<void>(Effects::LoadEffectPackage(state, host));
  const auto buffer = state.package_buffer.id;
  state.loaded_texture_pages = (1U << 24) | (1U << 30) | (1U << 5);
  Effects::ReleaseEffectPackageResources(state, host);
  CHECK(host.retired == std::vector<std::uint32_t>{24, 30});
  CHECK(state.loaded_texture_pages == (1U << 5));
  CHECK(host.freed == std::vector{buffer});
  CHECK(state.package_buffer == Effects::EffectBuffer{});
}

TEST_CASE("Effect purge overlays load once",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.loaded = true;
  CHECK(Effects::LoadEffectPurgeOverlay(state, host).pending);
  CHECK_FALSE(Effects::LoadEffectPurgeOverlay(state, host).pending);
  CHECK(host.overlay_acquired == 1);
  CHECK(host.requested.back() == host.layout.purge_overlay);
}

namespace {
// A CLUT for slot 2, then a texture page for slot 3 (page 27).
void ConfigureClutAndPage(Effects::EffectResourceState& state) {
  Effects::SetEffectTextureAssetCount(state, 2);
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state, {.file = {.lba = 1, .size = 0x200}, .slot = 2, .is_clut = true},
      0));
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state, {.file = {.lba = 4, .size = 0x8000}, .slot = 3, .is_clut = false},
      1));
}

// The two polls that load both assets, each ready at once.
void LoadClutAndPage(Effects::EffectResourceState& state,
                     FakeResourceHost& host) {
  ConfigureClutAndPage(state);
  for (int poll = 0; poll < 2; ++poll) {
    static_cast<void>(Effects::UpdateEffectTextureLoading(state, host));
  }
}
}  // namespace

TEST_CASE("Effect textures load the CLUT, then each texture page",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  ConfigureClutAndPage(state);
  CHECK_FALSE(Effects::ConfigureEffectTextureAsset(state, {}, 8));
  for (int poll = 0; poll < 2; ++poll) {
    const auto result = Effects::UpdateEffectTextureLoading(state, host);
    CHECK(result.pending);
    CHECK(result.refusal == Effects::ResourceRefusal::kNone);
  }
  CHECK(Effects::EffectTextureLoadState(state) ==
        Effects::TextureLoadState::kLoaded);
  CHECK(host.palette_uploads.size() == 1);
  CHECK(host.uploads.size() == 1);
}

TEST_CASE("Effect textures zero-fill the CLUT slot past the palette's rows",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.loaded = true;
  LoadClutAndPage(state, host);
  REQUIRE(host.palette_uploads.size() == 1);
  const auto& [clut_area, clut_words] = host.palette_uploads[0];
  CHECK(clut_area == Effects::VramRect{.x = 768, .y = 242, .w = 256, .h = 3});
  REQUIRE(clut_words.size() == std::size_t{256} * 3);
  const auto& palette = Required(host.palette);
  CHECK(std::equal(palette.begin(), palette.end(), clut_words.begin()));
  // The rows past the file's are zero, as the sector padding after it was.
  CHECK(std::all_of(clut_words.begin() + 256, clut_words.end(),
                    [](std::uint16_t word) { return word == 0; }));
}

TEST_CASE("Effect textures upload and reserve each texture page",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  REQUIRE(host.uploads.size() == 1);
  CHECK(host.uploads[0].first ==
        Effects::VramRect{.x = 704, .y = 256, .w = 64, .h = 256});
  CHECK(host.uploads[0].second == Required(host.texture));
  CHECK(host.reserved == std::vector<std::uint32_t>{27});
  CHECK(state.loaded_texture_pages == (1U << 27));
}

TEST_CASE("Effect textures read converted images, not the disc",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  CHECK(host.palette_requests ==
        std::vector{Effects::DiscRead{.lba = 1001, .size = 0x200}});
  CHECK(host.texture_requests ==
        std::vector{Effects::DiscRead{.lba = 1004, .size = 0x8000}});
  CHECK(host.requested.empty());
  // The staging buffer is still allocated at the first asset, the CLUT.
  CHECK(host.allocations == std::vector<std::size_t>{0x8000});
}

TEST_CASE("Effect textures allocate the staging buffer at a leading CLUT",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  ConfigureClutAndPage(state);
  CHECK(Effects::UpdateEffectTextureLoading(state, host).pending);
  CHECK(host.allocations == std::vector<std::size_t>{0x8000});
  CHECK(host.palette_uploads.size() == 1);
  CHECK(host.requested.empty());
}

TEST_CASE("Effect textures refuse a missing, empty or oversized palette",
          "[effects][effects-resources-transforms]") {
  // The poll's refusal and how many palettes it uploaded.
  const auto load = [](std::optional<std::vector<std::uint16_t>> words) {
    Effects::EffectResourceState state{};
    FakeResourceHost host;
    host.loaded = true;
    host.palette = std::move(words);
    ConfigureClutAndPage(state);
    const auto result = Effects::UpdateEffectTextureLoading(state, host);
    CHECK(result.pending);
    // The page after the CLUT loads either way.
    CHECK(state.texture_index == 1);
    return std::pair{result.refusal, host.palette_uploads.size()};
  };
  using Effects::ResourceRefusal;
  const auto refused = [](ResourceRefusal refusal) {
    return std::pair{refusal, std::size_t{0}};
  };
  CHECK(load(std::nullopt) == refused(ResourceRefusal::kPaletteMissing));
  CHECK(load(std::vector<std::uint16_t>{}) ==
        refused(ResourceRefusal::kPaletteRows));
  // Not whole 256-word rows.
  CHECK(load(std::vector<std::uint16_t>(300)) ==
        refused(ResourceRefusal::kPaletteRows));
  // Four rows, past slot 2's three.
  CHECK(load(std::vector<std::uint16_t>(std::size_t{256} * 4)) ==
        refused(ResourceRefusal::kPaletteSlot));
  CHECK(load(std::vector<std::uint16_t>(std::size_t{256} * 3)) ==
        std::pair{ResourceRefusal::kNone, std::size_t{1}});
}

namespace {
struct PageLoadResult {
  Effects::ResourceRefusal refusal = Effects::ResourceRefusal::kNone;
  bool loaded = false;
  bool uploaded = false;
  bool reservations_match = false;
};

PageLoadResult LoadPage(std::optional<std::vector<std::uint16_t>> words) {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.texture = std::move(words);
  ConfigureClutAndPage(state);
  static_cast<void>(Effects::UpdateEffectTextureLoading(state, host));
  const auto result = Effects::UpdateEffectTextureLoading(state, host);
  const bool uploaded = !host.uploads.empty();
  return {.refusal = result.refusal,
          .loaded = Effects::EffectTextureLoadState(state) ==
                    Effects::TextureLoadState::kLoaded,
          .uploaded = uploaded,
          .reservations_match = uploaded == !host.reserved.empty() &&
                                uploaded == (state.loaded_texture_pages != 0)};
}

void CheckRefusedPageSize(std::vector<std::uint16_t> words) {
  const auto page = LoadPage(std::move(words));
  CHECK(page.refusal == Effects::ResourceRefusal::kTextureSize);
  CHECK_FALSE(page.uploaded);
  CHECK(page.reservations_match);
}
}  // namespace

TEST_CASE("Effect textures refuse a missing page",
          "[effects][effects-resources-transforms]") {
  using Effects::ResourceRefusal;
  const auto missing = LoadPage(std::nullopt);
  CHECK(missing.refusal == ResourceRefusal::kTextureMissing);
  CHECK(missing.loaded);
  CHECK_FALSE(missing.uploaded);
  CHECK(missing.reservations_match);
}

TEST_CASE("Effect textures refuse an invalid page size",
          "[effects][effects-resources-transforms]") {
  CheckRefusedPageSize({});
  CheckRefusedPageSize(std::vector<std::uint16_t>(std::size_t{64} * 255));
  CheckRefusedPageSize(std::vector<std::uint16_t>(std::size_t{128} * 256));
  const auto complete =
      LoadPage(std::vector<std::uint16_t>(std::size_t{64} * 256));
  CHECK(complete.refusal == Effects::ResourceRefusal::kNone);
}

namespace {
namespace Render = VS::Render;

constexpr std::size_t kSlotRowWords = 256;
// Slot 1 (rows 241-244) holding a two-row FBC; rows 243-244 are past it.
constexpr std::uint16_t kCompositeSlot = 1;
constexpr std::size_t kCompositeFbcRows = 2;
constexpr std::size_t kCompositeSlotRows = 4;
constexpr std::int16_t kCompositeFirstRow = 241;
constexpr std::uint16_t kBackground = 0x1110;  // r 16, g 8, b 4
constexpr std::uint16_t kSemiTransparentClut = 0x8000;
constexpr std::uint16_t kEffectClutColumn = 768 / 16;
// The indexed textures at page 10: 8-bit indices 0-255 as two rows of 128
// texels at y 0, and 4-bit indices 0-15 as one row at y 256.
constexpr std::uint16_t kIndexedPage = 10;
constexpr std::uint16_t kLowerPages = 0x10;
constexpr std::int16_t kStripY = 300;
constexpr std::int16_t kUnitCosine = 4096;
constexpr std::uint32_t kNeutralColor = 0x808080;

// Row 0 is the composite words, then non-zero greys alternating STP; row 1
// is row 0 moved one entry left, so no entry repeats row 0's and its last is
// 0x0000.
std::vector<std::uint16_t> CompositePaletteWords() {
  // The words each draw treats differently: 0x0000 is never drawn, bit 15
  // (STP) selects the texels a semi-transparent draw blends, and the blacks
  // and near-blacks are drawn like any other colour.
  constexpr std::array<std::uint16_t, 12> kCompositeWords = {
      0x0000, 0x8000, 0x0001, 0x8001, 0x001F, 0x801F,
      0x7FFF, 0xFFFF, 0x03E0, 0x83E0, 0x7C00, 0xFC00};
  std::vector<std::uint16_t> row(kSlotRowWords);
  std::ranges::copy(kCompositeWords, row.begin());
  for (std::size_t index = kCompositeWords.size(); index < row.size();
       ++index) {
    const auto grey = static_cast<std::uint16_t>(0x0421U * (1U + index % 31U));
    row[index] = static_cast<std::uint16_t>(grey | ((index & 1U) << 15U));
  }
  std::vector<std::uint16_t> words;
  for (std::size_t source = 0; source < kCompositeFbcRows; ++source) {
    for (std::size_t index = 0; index < row.size(); ++index) {
      words.push_back(row[(index + source) % row.size()]);
    }
  }
  return words;
}

std::vector<std::byte> LittleEndianBytes(std::span<const std::uint16_t> words) {
  std::vector<std::byte> bytes;
  for (const std::uint16_t word : words) {
    bytes.push_back(static_cast<std::byte>(word & 0xFFU));
    bytes.push_back(static_cast<std::byte>(word >> 8U));
  }
  return bytes;
}

// The slot the effect loader uploads from `fbc`'s converted palette files.
std::vector<std::uint16_t> ConvertedSlot(const std::vector<std::byte>& fbc) {
  const auto converted = VS::Extract::ConvertFbcPalette(
      {.path = "EFFECT/E001_1.FBC", .bytes = fbc});
  REQUIRE(converted.has_value());
  const std::vector<VS::Content::ImageFile>& files = converted->files;
  const auto document = VS::Content::DecodeImageFiles(
      converted->location.stem, [&files](const std::string& name) {
        const auto found =
            std::ranges::find(files, name, &VS::Content::ImageFile::name);
        return found == files.end() ? VS::Content::ImageFileBytes{}
                                    : VS::Content::ImageFileBytes{found->bytes};
      });
  REQUIRE(document.has_value());
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.palette = document->image.texels;
  Effects::SetEffectTextureAssetCount(state, 1);
  REQUIRE(
      Effects::ConfigureEffectTextureAsset(state,
                                           {.file = {.lba = 1, .size = 0x800},
                                            .slot = kCompositeSlot,
                                            .is_clut = true},
                                           0));
  CHECK(Effects::UpdateEffectTextureLoading(state, host).refusal ==
        Effects::ResourceRefusal::kNone);
  REQUIRE(host.palette_uploads.size() == 1);
  CHECK(host.palette_uploads[0].first ==
        Effects::VramRect{.x = 768,
                          .y = kCompositeFirstRow,
                          .w = 256,
                          .h = static_cast<std::int16_t>(kCompositeSlotRows)});
  return host.palette_uploads[0].second;
}

// A descriptor CLUT word for `row`: bit 15 makes the draw semi-transparent,
// as ParticleRender reads it.
constexpr std::uint16_t DescriptorClut(std::int16_t row, bool semi) {
  return static_cast<std::uint16_t>((static_cast<unsigned>(row) << 6U) |
                                    kEffectClutColumn |
                                    (semi ? kSemiTransparentClut : 0U));
}

// The descriptor quad's corner `index` as the renderer receives it.
Render::DrawCorner QuadCorner(const Effects::ParticleQuad& quad,
                              std::size_t index) {
  Render::DrawCorner corner;
  corner.x = quad.vertices.at(index).x;
  corner.y = quad.vertices.at(index).y;
  corner.u = static_cast<std::uint8_t>(quad.uv.at(index) & 0xFFU);
  corner.v = static_cast<std::uint8_t>((quad.uv.at(index) >> 8U) & 0xFFU);
  return corner;
}

// Pages that hold `slot` in the effect CLUT rows and the indexed textures.
void PrepareIndexedPages(Render::PageSpace& pages,
                         std::span<const std::uint16_t> slot) {
  pages.SetDrawArea(0, 0, Render::PageSpace::Width - 1,
                    Render::PageSpace::Height - 1);
  pages.SetDrawOffset(0, 0);
  pages.Upload({.x = 768,
                .y = kCompositeFirstRow,
                .w = 256,
                .h = static_cast<std::int32_t>(kCompositeSlotRows)},
               slot.data());
  for (const bool eight_bit : {false, true}) {
    const unsigned width = eight_bit ? 128U : 16U;
    const unsigned rows = eight_bit ? 2U : 1U;
    std::vector<std::uint16_t> texture;
    for (unsigned index = 0; index < width * rows;
         index += eight_bit ? 2U : 4U) {
      texture.push_back(static_cast<std::uint16_t>(
          eight_bit ? index | ((index + 1) << 8U)
                    : index | ((index + 1) << 4U) | ((index + 2) << 8U) |
                          ((index + 3) << 12U)));
    }
    pages.Upload({.x = kIndexedPage * 64,
                  .y = eight_bit ? 0 : 256,
                  .w = static_cast<std::int32_t>(texture.size() / rows),
                  .h = static_cast<std::int32_t>(rows)},
                 texture.data());
  }
}

std::uint8_t IndexedWidth(bool eight_bit) { return eight_bit ? 128 : 16; }
std::uint8_t IndexedRows(bool eight_bit) { return eight_bit ? 2 : 1; }

// Draws every index of the 8-bit (256) or 4-bit (16) texture over the
// background at row `y` from a descriptor with CLUT word `clut` and the
// tpage's semi-transparency `mode`.
void DrawIndices(Render::PageSpace& pages, bool eight_bit, std::uint16_t clut,
                 std::uint16_t mode, std::int16_t y) {
  const std::uint8_t width = IndexedWidth(eight_bit);
  const std::uint8_t rows = IndexedRows(eight_bit);
  pages.Fill({.x = 0, .y = y, .w = width, .h = rows}, 128, 64, 32);
  // One unrotated descriptor over the whole texture; BuildParticleQuad
  // takes the draw's semi-transparency from the CLUT word's bit 15.
  Effects::ParticleTexture descriptor{};
  descriptor.corners = {{{0, 0}, {width, 0}, {0, rows}, {width, rows}}};
  descriptor.w = width;
  descriptor.h = rows;
  descriptor.clut = clut;
  descriptor.tpage = static_cast<std::uint16_t>(
      kIndexedPage | (eight_bit ? (1U << 7U) : kLowerPages) |
      (static_cast<unsigned>(mode) << 5U));
  const Effects::ParticleQuad quad = Effects::BuildParticleQuad(
      descriptor, {.x = 0, .y = y}, kUnitCosine, 0, kNeutralColor);
  Render::DrawPolygon strip;
  // Drawn raw so the texels are the palette words; production sprites also
  // modulate by the particle colour and dither.
  strip.material = {.gouraud = false,
                    .textured = true,
                    .semi_transparent = quad.semi_transparent,
                    .raw_texture = true,
                    .page = {quad.tpage},
                    .palette = {quad.clut}};
  strip.corner_count = Render::kDrawQuadCorners;
  strip.corners = {QuadCorner(quad, 0), QuadCorner(quad, 1),
                   QuadCorner(quad, 2), QuadCorner(quad, 3)};
  REQUIRE(pages.Draw(strip));
}

// The pixels DrawIndices drew at row `y`, one per index.
std::vector<std::uint16_t> DrawnIndices(const Render::PageSpace& pages,
                                        bool eight_bit, std::int16_t y) {
  const auto bottom = static_cast<std::int16_t>(y + IndexedRows(eight_bit));
  std::vector<std::uint16_t> drawn;
  for (std::int16_t row = y; row < bottom; ++row) {
    for (std::int16_t x = 0; x < IndexedWidth(eight_bit); ++x) {
      drawn.push_back(pages.At(x, row));
    }
  }
  return drawn;
}

// Every index drawn alone with `slot` in the effect CLUT rows.
std::vector<std::uint16_t> CompositeIndices(std::span<const std::uint16_t> slot,
                                            bool eight_bit, std::uint16_t clut,
                                            std::uint16_t mode) {
  Render::PageSpace pages;
  PrepareIndexedPages(pages, slot);
  DrawIndices(pages, eight_bit, clut, mode, kStripY);
  return DrawnIndices(pages, eight_bit, kStripY);
}

// Each drawn index against its word in the slot row: 0x0000 leaves the
// background, an opaque draw or a word without STP is copied exactly, and a
// semi-transparent draw blends STP words while keeping the bit.
void CheckCompositedWords(std::span<const std::uint16_t> slot,
                          std::size_t slot_row, bool semi,
                          std::span<const std::uint16_t> drawn) {
  for (std::size_t index = 0; index < drawn.size(); ++index) {
    CAPTURE(index);
    // Indices read entries 0-15 or 0-255 of the descriptor's row only.
    const std::uint16_t word = slot[(slot_row * kSlotRowWords) + index];
    if (word == 0) {
      CHECK(drawn[index] == kBackground);
    } else if (!semi || (word & 0x8000U) == 0) {
      CHECK(drawn[index] == word);
    } else {
      CHECK((drawn[index] & 0x8000U) != 0);
    }
  }
}
}  // namespace

TEST_CASE("Converted effect palettes fill the CLUT slot as the FBC read did",
          "[effects][effects-resources-transforms][render]") {
  const std::vector<std::uint16_t> words = CompositePaletteWords();
  // The original uploaded the slot from its one-sector read: the file's rows,
  // then the sector's zero padding.
  std::vector<std::uint16_t> original(kCompositeSlotRows * kSlotRowWords, 0);
  std::ranges::copy(words, original.begin());
  CHECK(ConvertedSlot(LittleEndianBytes(words)) == original);
}

TEST_CASE("Converted effect palettes composite indexed textures by word",
          "[effects][effects-resources-transforms][render]") {
  const std::vector<std::uint16_t> slot =
      ConvertedSlot(LittleEndianBytes(CompositePaletteWords()));
  const bool eight_bit = GENERATE(false, true);
  const auto slot_row = static_cast<std::size_t>(GENERATE(0, 1, 2, 3));
  const bool semi = GENERATE(false, true);
  const auto mode = static_cast<std::uint16_t>(GENERATE(0, 1, 2, 3));
  CAPTURE(eight_bit, slot_row, semi, mode);
  const auto row = static_cast<std::int16_t>(kCompositeFirstRow + slot_row);
  const std::vector<std::uint16_t> drawn =
      CompositeIndices(slot, eight_bit, DescriptorClut(row, semi), mode);
  REQUIRE(drawn.size() == (eight_bit ? std::size_t{256} : std::size_t{16}));
  CheckCompositedWords(slot, slot_row, semi, drawn);
  if (slot_row >= kCompositeFbcRows) {
    // Rows past the file hold the read's zero padding, so nothing is drawn.
    CHECK(std::ranges::all_of(
        drawn, [](std::uint16_t pixel) { return pixel == kBackground; }));
  }
}

TEST_CASE("Converted effect palettes blend STP words by the page's rule",
          "[effects][effects-resources-transforms][render]") {
  const std::vector<std::uint16_t> slot =
      ConvertedSlot(LittleEndianBytes(CompositePaletteWords()));
  const bool eight_bit = GENERATE(false, true);
  const auto mode = static_cast<std::uint16_t>(GENERATE(0, 1, 2, 3));
  CAPTURE(eight_bit, mode);
  const std::vector<std::uint16_t> drawn = CompositeIndices(
      slot, eight_bit, DescriptorClut(kCompositeFirstRow, true), mode);
  // Black, red and white with STP (indices 1, 5 and 7) over r 16, g 8, b 4:
  // (b + f) / 2, b + f, b - f and b + f / 4 per channel, clamped to 0-31.
  constexpr std::array<std::array<std::uint16_t, 3>, 4> kBlended = {{
      {0x8888, 0x8897, 0xC677},
      {0x9110, 0x911F, 0xFFFF},
      {0x9110, 0x9100, 0x8000},
      {0x9110, 0x9117, 0xADF7},
  }};
  REQUIRE(drawn.size() > 7);
  CHECK(drawn[1] == kBlended.at(mode)[0]);
  CHECK(drawn[5] == kBlended.at(mode)[1]);
  CHECK(drawn[7] == kBlended.at(mode)[2]);
}

TEST_CASE("Effect texture animations switch palette rows on their frames",
          "[effects][effects-resources-transforms][render]") {
  const std::vector<std::uint16_t> slot =
      ConvertedSlot(LittleEndianBytes(CompositePaletteWords()));
  // Frame 0 (row 241) holds 4 ticks, frame 1 (row 242) 2, then the program
  // restarts; real tables (E046, E077-E080, E157...) swap rows like this over
  // one texture region. The words are 0x00040000, 0x00020001 and 0x20000000.
  const std::vector<std::byte> program =
      LittleEndianBytes(std::array<std::uint16_t, 6>{0x0000, 0x0004, 0x0001,
                                                     0x0002, 0x0000, 0x2000});
  const std::array<std::uint16_t, 2> frame_cluts = {
      DescriptorClut(kCompositeFirstRow, false),
      DescriptorClut(static_cast<std::int16_t>(kCompositeFirstRow + 1), false)};
  Effects::TextureAnimationState state{};
  Effects::RestartTextureAnimation(state, 0);
  std::uint16_t frame = 0;
  std::vector<std::uint16_t> shown;
  for (int step = 0; step < 6; ++step) {
    const auto advance = Effects::AdvanceTextureAnimation(state, program);
    REQUIRE(advance.step != Effects::TextureAnimationStep::kRefused);
    if (advance.step == Effects::TextureAnimationStep::kFrame) {
      frame = advance.frame;
    }
    shown.push_back(
        CompositeIndices(slot, false, frame_cluts.at(frame), 0).at(4));
  }
  // Index 4 is 0x001F in row 241 and row 241's entry 5, 0x801F, in row 242.
  CHECK(shown == std::vector<std::uint16_t>{0x001F, 0x001F, 0x801F, 0x001F,
                                            0x001F, 0x801F});
}

namespace {
constexpr std::int16_t kSystemPaletteRow = 240;

// Row 240's words: non-zero, alternating STP and unlike any word in
// CompositePaletteWords' rows.
std::vector<std::uint16_t> SystemPaletteWords() {
  std::vector<std::uint16_t> row(kSlotRowWords);
  for (std::size_t index = 0; index < row.size(); ++index) {
    row[index] =
        static_cast<std::uint16_t>(0x0200U | index | ((index & 1U) << 15U));
  }
  return row;
}

// Loads `palette` as the CLUT of an effect in `slot` through the texture
// loader, whose host uploads it into `pages`.
void LoadEffectClut(Render::PageSpace& pages,
                    std::vector<std::uint16_t> palette, std::uint16_t slot) {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.pages = &pages;
  host.palette = std::move(palette);
  Effects::SetEffectTextureAssetCount(state, 1);
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state, {.file = {.lba = 1, .size = 0x800}, .slot = slot, .is_clut = true},
      0));
  REQUIRE(Effects::UpdateEffectTextureLoading(state, host).refusal ==
          Effects::ResourceRefusal::kNone);
}

// Writes `words`, whole rows, into `vram`'s effect CLUT columns from `row`.
void PutClutRows(std::vector<std::uint16_t>& vram, std::int32_t row,
                 std::span<const std::uint16_t> words) {
  for (std::size_t offset = 0; offset < words.size(); offset += kSlotRowWords) {
    const auto line = static_cast<std::size_t>(row) + (offset / kSlotRowWords);
    std::ranges::copy(
        words.subspan(offset, kSlotRowWords),
        vram.begin() + static_cast<std::ptrdiff_t>(
                           (line * Render::PageSpace::Width) + 768));
  }
}

// The first word where `pages` differs from `expected`, or the word count.
std::size_t FirstDifference(const Render::PageSpace& pages,
                            std::span<const std::uint16_t> expected) {
  const std::span<const std::uint16_t> pixels = pages.Pixels();
  return static_cast<std::size_t>(std::ranges::mismatch(pixels, expected).in1 -
                                  pixels.begin());
}
}  // namespace

TEST_CASE("Later effect CLUTs replace their slot's rows and nothing else",
          "[effects][effects-resources-transforms][render][effect-palette]") {
  Render::PageSpace pages;
  // Non-zero sentinels everywhere, the system palette row 240 included.
  std::vector<std::uint16_t> expected(
      static_cast<std::size_t>(Render::PageSpace::Width) *
      Render::PageSpace::Height);
  for (std::size_t index = 0; index < expected.size(); ++index) {
    expected[index] = static_cast<std::uint16_t>(1U + (index % 0xFFFFU));
  }
  pages.Upload({.x = 0,
                .y = 0,
                .w = Render::PageSpace::Width,
                .h = Render::PageSpace::Height},
               expected.data());
  // As E206 then E207 load: a two-row CLUT in slot 1, then a one-row CLUT in
  // the same slot, whose zero fill leaves none of the first's rows behind.
  const std::vector<std::uint16_t> first = CompositePaletteWords();
  const std::vector<std::uint16_t> second(
      first.rbegin(),
      first.rbegin() + static_cast<std::ptrdiff_t>(kSlotRowWords));
  std::vector<std::uint16_t> slot(kCompositeSlotRows * kSlotRowWords, 0);
  LoadEffectClut(pages, first, kCompositeSlot);
  std::ranges::copy(first, slot.begin());
  PutClutRows(expected, kCompositeFirstRow, slot);
  CHECK(FirstDifference(pages, expected) == expected.size());
  LoadEffectClut(pages, second, kCompositeSlot);
  std::ranges::fill(slot, std::uint16_t{0});
  std::ranges::copy(second, slot.begin());
  PutClutRows(expected, kCompositeFirstRow, slot);
  CHECK(FirstDifference(pages, expected) == expected.size());
  // A slot-3 CLUT writes rows 243-244 only; rows 241-242 keep the earlier
  // words, which its descriptors may not name (BoundEffectPaletteRows).
  LoadEffectClut(pages, first, 3);
  PutClutRows(expected, kCompositeFirstRow + 2, first);
  CHECK(FirstDifference(pages, expected) == expected.size());
}

TEST_CASE("Effect descriptors sharing a texture draw their own rows together",
          "[effects][effects-resources-transforms][render][effect-palette]") {
  const std::vector<std::uint16_t> slot =
      ConvertedSlot(LittleEndianBytes(CompositePaletteWords()));
  const std::vector<std::uint16_t> system = SystemPaletteWords();
  const bool eight_bit = GENERATE(false, true);
  CAPTURE(eight_bit);
  Render::PageSpace pages;
  PrepareIndexedPages(pages, slot);
  pages.Upload({.x = 768, .y = kSystemPaletteRow, .w = 256, .h = 1},
               system.data());
  // The resident package's row 240 and both of the effect's rows, the last
  // blended, each drawn from the one texture before any is read back.
  struct Strip {
    std::span<const std::uint16_t> palette;
    std::int16_t row = 0;
    bool semi = false;
    std::int16_t y = 0;
  };
  const std::span<const std::uint16_t> rows = slot;
  const auto below = [](std::int16_t value, int step) {
    return static_cast<std::int16_t>(value + step);
  };
  const std::array<Strip, 3> strips = {{
      {.palette = system,
       .row = kSystemPaletteRow,
       .semi = false,
       .y = kStripY},
      {.palette = rows.first(kSlotRowWords),
       .row = kCompositeFirstRow,
       .semi = false,
       .y = below(kStripY, 4)},
      {.palette = rows.subspan(kSlotRowWords, kSlotRowWords),
       .row = below(kCompositeFirstRow, 1),
       .semi = true,
       .y = below(kStripY, 8)},
  }};
  for (const Strip& strip : strips) {
    DrawIndices(pages, eight_bit, DescriptorClut(strip.row, strip.semi), 1,
                strip.y);
  }
  for (const Strip& strip : strips) {
    CAPTURE(strip.row);
    CheckCompositedWords(strip.palette, 0, strip.semi,
                         DrawnIndices(pages, eight_bit, strip.y));
  }
  // Drawing left every palette row as it was uploaded.
  std::vector<std::uint16_t> cluts(kSlotRowWords * (1 + kCompositeSlotRows));
  pages.Download({.x = 768,
                  .y = kSystemPaletteRow,
                  .w = 256,
                  .h = static_cast<std::int32_t>(1 + kCompositeSlotRows)},
                 cluts.data());
  CHECK(std::equal(system.begin(), system.end(), cluts.begin()));
  CHECK(std::equal(slot.begin(), slot.end(),
                   cluts.begin() + static_cast<std::ptrdiff_t>(kSlotRowWords)));
}

TEST_CASE("Effect textures free the staging buffer after the last page",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  const auto staging = state.texture_buffer.id;
  CHECK_FALSE(Effects::UpdateEffectTextureLoading(state, host).pending);
  CHECK(host.freed == std::vector{staging});
  CHECK(state.texture_buffer == Effects::EffectBuffer{});
}

TEST_CASE("Effect textures refuse and skip a slot past pages 24-31",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  Effects::SetEffectTextureAssetCount(state, 1);
  REQUIRE(
      Effects::ConfigureEffectTextureAsset(state, {.file = {}, .slot = 8}, 0));
  const auto refused = Effects::UpdateEffectTextureLoading(state, host);
  CHECK(refused.pending);
  CHECK(refused.refusal == Effects::ResourceRefusal::kTextureSlot);
  CHECK(Effects::EffectTextureLoadState(state) ==
        Effects::TextureLoadState::kLoaded);
  CHECK(host.texture_requests.empty());
  CHECK(host.uploads.empty());
}

TEST_CASE("Effect textures refuse an asset index or state they lack",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  host.loaded = true;
  using Load = Effects::TextureLoadState;
  Effects::SetEffectTextureLoadState(state, Load::kLoading);
  state.texture_index = 8;
  CHECK(Effects::UpdateEffectTextureLoading(state, host).refusal ==
        Effects::ResourceRefusal::kAssetIndex);
  CHECK(Effects::EffectTextureLoadState(state) == Load::kLoaded);
  // A state the original's switch has no case for.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  Effects::SetEffectTextureLoadState(state, static_cast<Load>(7));
  const auto unknown = Effects::UpdateEffectTextureLoading(state, host);
  CHECK_FALSE(unknown.pending);
  CHECK(unknown.refusal == Effects::ResourceRefusal::kUnknownState);
}

TEST_CASE("Effect plugins load into owned purge storage",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  Effects::ConfigureEffectPluginLoad(state, {.lba = 9, .size = 0x400}, 2);
  Effects::SetEffectPluginLoadState(state,
                                    Effects::PluginLoadState::kAcquireOverlay);
  CHECK(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(host.overlay_acquired == 1);
  CHECK(state.purge_overlay_loaded);
  CHECK(host.requested ==
        std::vector{Effects::DiscRead{.lba = 1009, .size = 0x400}});
  REQUIRE(host.enqueued.size() == 1);
  CHECK(host.enqueued[0].second == host.overlay.id);
  CHECK(host.overlay_allocations == std::vector<std::size_t>{0x400});
}

TEST_CASE("Effect plugins finish loading once and refuse unknown states",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  using Plugin = Effects::PluginLoadState;
  Effects::ConfigureEffectPluginLoad(state, {.lba = 9, .size = 0x400}, 2);
  Effects::SetEffectPluginLoadState(state, Plugin::kAcquireOverlay);
  static_cast<void>(Effects::UpdateEffectPluginLoading(state, host));
  host.loaded = true;
  CHECK_FALSE(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(state.plugin_state == Plugin::kLoaded);
  CHECK_FALSE(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(host.requested.size() == 1);
  CHECK(state.plugin_entry_count == 2);

  // A state the original's switch has no case for.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  Effects::SetEffectPluginLoadState(state, static_cast<Plugin>(9));
  CHECK(Effects::UpdateEffectPluginLoading(state, host).refusal ==
        Effects::ResourceRefusal::kUnknownState);
}

TEST_CASE("Effect plugins idle when their read fails",
          "[effects][effects-resources-transforms][issue-61]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  using Plugin = Effects::PluginLoadState;
  Effects::ConfigureEffectPluginLoad(state, {.lba = 9, .size = 0x400}, 2);
  Effects::SetEffectPluginLoadState(state, Plugin::kAcquireOverlay);
  static_cast<void>(Effects::UpdateEffectPluginLoading(state, host));
  host.failed = true;
  const auto poll = Effects::UpdateEffectPluginLoading(state, host);
  CHECK(poll.refusal == Effects::ResourceRefusal::kReadFailed);
  CHECK(state.plugin_state == Plugin::kIdle);
  CHECK(state.plugin_entry_count == 0);
  CHECK(state.purge_overlay_loaded);
}

namespace {
using Extent = Effects::EffectFileExtent;

// Three effects: 0 has two FBTs and two plugin entries, 1 has no textures
// and one entry, 2 has neither entries nor FBTs.
struct PurgeTableFixture {
  std::array<std::uint8_t, 3> clut_rows{1, 0, 1};
  std::array<Extent, 3> cluts{Extent{10, 0x200}, Extent{11, 0x200},
                              Extent{12, 0x200}};
  std::array<std::uint8_t, 3> clut_slots{0, 1, 2};
  std::array<std::uint8_t, 3> counts{2, 1, 0};
  std::array<Extent, 3> textures{Extent{20, 0x8000}, Extent{21, 0x8000},
                                 Extent{22, 0x8000}};
  std::array<std::uint8_t, 3> texture_slots{0, 1, 2};
  std::array<Extent, 3> packages{Extent{30, 0x1000}, Extent{31, 0x2000},
                                 Extent{32, 0x3000}};
  std::array<Extent, 2> plugins{Extent{40, 0x800}, Extent{41, 0x800}};
  std::array<std::uint16_t, 4> entries{0, 2, 3, 3};
  Effects::EffectPurgeTables tables{.clut_rows = clut_rows,
                                    .clut_files = cluts,
                                    .clut_slots = clut_slots,
                                    .texture_counts = counts,
                                    .texture_files = textures,
                                    .texture_slots = texture_slots,
                                    .package_files = packages,
                                    .plugin_files = plugins,
                                    .entry_point_indices = entries,
                                    .entry_point_count = 3};
  Effects::EffectResourceState state{};
  Effects::EffectRendererTable renderers{};
  FakeLifecycleHost host;

  // Configuration resets a finished texture load to idle.
  PurgeTableFixture() {
    state.texture_state = Effects::TextureLoadState::kLoaded;
  }
  PurgeTableFixture(const PurgeTableFixture&) = delete;
  PurgeTableFixture& operator=(const PurgeTableFixture&) = delete;
  PurgeTableFixture(PurgeTableFixture&&) = delete;
  PurgeTableFixture& operator=(PurgeTableFixture&&) = delete;
  ~PurgeTableFixture() = default;

  Effects::EffectPurgeConfiguration Configure(std::int32_t effect_id) {
    return Effects::ConfigureEffectResources(state, renderers, tables,
                                             effect_id, host);
  }

  // Effect 0, then effects 1 and 2 reconfigured, as the refusals follow.
  void ConfigureBeforeRefusedEffect() {
    static_cast<void>(Configure(0));
    static_cast<void>(Effects::ConfigureTextureLoads(state, tables, 1));
    Effects::EffectRendererTable untouched{};
    static_cast<void>(
        Effects::ConfigurePluginLoad(state, untouched, tables, 2));
  }
};
}  // namespace

TEST_CASE("Effect purge tables configure textures, plugins and the package",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  using Refusal = Effects::PurgeTableRefusal;
  const auto configuration = fixture.Configure(0);
  CHECK(configuration.textures == Refusal::kNone);
  CHECK(configuration.plugins == Refusal::kNone);
  CHECK(configuration.package == Refusal::kNone);
  CHECK(fixture.state.package_file == fixture.packages[0]);
  CHECK(fixture.host.pools == std::vector<std::int32_t>{255});
  CHECK(fixture.host.cleared == 1);
}

TEST_CASE("Effect purge tables list the CLUT, then the effect's FBTs",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  static_cast<void>(fixture.Configure(0));
  const auto& textures = fixture.state.textures;
  CHECK(fixture.state.texture_state == Effects::TextureLoadState::kIdle);
  CHECK(textures.asset_count == 3);
  CHECK(textures.assets[0] == Effects::TextureAsset{.file = fixture.cluts[0],
                                                    .slot = 0,
                                                    .is_clut = true});
  CHECK(textures.assets[1] ==
        Effects::TextureAsset{.file = fixture.textures[0], .slot = 0});
  CHECK(textures.assets[2] ==
        Effects::TextureAsset{.file = fixture.textures[1], .slot = 1});
}

namespace {
// Polls the texture loader until nothing is pending, requiring each poll to
// succeed.
void FinishTextureLoad(Effects::EffectResourceState& state,
                       FakeResourceHost& host) {
  for (int poll = 0; poll < 16; ++poll) {
    const auto result = Effects::UpdateEffectTextureLoading(state, host);
    REQUIRE(result.refusal == Effects::ResourceRefusal::kNone);
    if (!result.pending) return;
  }
  FAIL("the texture load never finished");
}

// Effect 0's palette, then effect 2's (`second`) in its own slot.
void CheckBothEffectPalettes(const FakeResourceHost& host,
                             const std::vector<std::uint16_t>& second) {
  CHECK(host.palette_requests ==
        std::vector{Effects::DiscRead{.lba = 1010, .size = 0x200},
                    Effects::DiscRead{.lba = 1012, .size = 0x200}});
  REQUIRE(host.palette_uploads.size() == 2);
  CHECK(host.palette_uploads[0].first ==
        Effects::VramRect{.x = 768, .y = 240, .w = 256, .h = 5});
  const auto& [area, words] = host.palette_uploads[1];
  CHECK(area == Effects::VramRect{.x = 768, .y = 242, .w = 256, .h = 3});
  REQUIRE(words.size() == std::size_t{256} * 3);
  CHECK(std::equal(second.begin(), second.end(), words.begin()));
  CHECK(std::all_of(words.begin() + 256, words.end(),
                    [](std::uint16_t word) { return word == 0; }));
}

// Every staging buffer is freed and no read is left once loading finishes.
void CheckTextureLoadReleased(const PurgeTableFixture& fixture,
                              const FakeResourceHost& host) {
  CHECK(host.freed.size() == host.allocations.size());
  CHECK(fixture.state.texture_buffer == Effects::EffectBuffer{});
  CHECK(fixture.state.read == Effects::DiscReadId::kNone);
}
}  // namespace

TEST_CASE("An effect configured after a finished load uploads its palette",
          "[effects][effects-resources-transforms][effect-palette]") {
  PurgeTableFixture fixture;
  FakeResourceHost host;
  host.loaded = true;
  const std::vector<std::uint16_t> second(256, 0x7C00);
  static_cast<void>(fixture.Configure(0));
  FinishTextureLoad(fixture.state, host);
  CHECK(host.uploads.size() == 2);
  host.palette = second;
  static_cast<void>(fixture.Configure(2));
  FinishTextureLoad(fixture.state, host);
  // Effect 2 has no FBTs.
  CHECK(host.uploads.size() == 2);
  CheckBothEffectPalettes(host, second);
  CheckTextureLoadReleased(fixture, host);
}

TEST_CASE("An effect reconfigured before its pages load drops them",
          "[effects][effects-resources-transforms][effect-palette]") {
  PurgeTableFixture fixture;
  FakeResourceHost host;
  host.loaded = true;
  const std::vector<std::uint16_t> second(256, 0x7C00);
  static_cast<void>(fixture.Configure(0));
  REQUIRE(Effects::UpdateEffectTextureLoading(fixture.state, host).pending);
  REQUIRE(host.palette_uploads.size() == 1);
  host.palette = second;
  static_cast<void>(fixture.Configure(2));
  FinishTextureLoad(fixture.state, host);
  // Effect 0's pages never load; its staging buffer serves effect 2.
  CHECK(host.uploads.empty());
  CHECK(host.reserved.empty());
  CHECK(host.allocations.size() == 1);
  CheckBothEffectPalettes(host, second);
  CheckTextureLoadReleased(fixture, host);
}

TEST_CASE("Effect purge tables load the plugin file and its entries",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  static_cast<void>(fixture.Configure(0));
  const auto& state = fixture.state;
  CHECK(state.plugin_file == fixture.plugins[0]);
  CHECK(state.plugin_entry_count == 2);
  CHECK(state.plugin_state == Effects::PluginLoadState::kAcquireOverlay);
  CHECK(fixture.renderers[0] == static_cast<Effects::PluginEntry>(0));
  CHECK(fixture.renderers[1] == static_cast<Effects::PluginEntry>(1));
  CHECK_FALSE(fixture.renderers[2].has_value());
}

TEST_CASE("Effect purge tables drop the last FBT of an effect without textures",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  static_cast<void>(fixture.Configure(0));
  // An effect without textures loads its CLUT and drops its last FBT.
  CHECK(Effects::ConfigureTextureLoads(fixture.state, fixture.tables, 1) ==
        Effects::PurgeTableRefusal::kNone);
  CHECK(fixture.state.textures.asset_count == 1);
  CHECK(fixture.state.textures.assets[1] ==
        Effects::TextureAsset{.file = fixture.textures[2], .slot = 2});
}

TEST_CASE("Effect purge tables need no plugin file for an effect without one",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  static_cast<void>(fixture.Configure(0));
  // An effect without plugins needs no plugin file.
  Effects::EffectRendererTable untouched{};
  CHECK(Effects::ConfigurePluginLoad(fixture.state, untouched, fixture.tables,
                                     2) == Effects::PurgeTableRefusal::kNone);
  CHECK(fixture.state.plugin_entry_count == 0);
  CHECK(fixture.state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(untouched == Effects::EffectRendererTable{});
}

TEST_CASE("Effect purge tables refuse an effect id past the tables",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  using Refusal = Effects::PurgeTableRefusal;
  fixture.ConfigureBeforeRefusedEffect();
  const auto configuration = fixture.Configure(3);
  CHECK(configuration.textures == Refusal::kEffectId);
  CHECK(configuration.plugins == Refusal::kEffectId);
  CHECK(configuration.package == Refusal::kEffectId);
  CHECK(fixture.state.textures.asset_count == 0);
  CHECK(fixture.state.package_file == Extent{});
  CHECK(fixture.state.plugin_state == Effects::PluginLoadState::kIdle);
}

TEST_CASE("Effect purge tables refuse plugin and texture ranges past the files",
          "[effects][effects-resources-transforms]") {
  PurgeTableFixture fixture;
  using Refusal = Effects::PurgeTableRefusal;
  fixture.ConfigureBeforeRefusedEffect();
  static_cast<void>(fixture.Configure(3));
  fixture.tables.entry_point_count = 2;
  CHECK(Effects::ConfigurePluginLoad(fixture.state, fixture.renderers,
                                     fixture.tables,
                                     1) == Refusal::kPluginRange);
  CHECK(fixture.state.plugin_file == Extent{});
  fixture.tables.texture_files = std::span(fixture.textures).first(2);
  CHECK(Effects::ConfigureTextureLoads(fixture.state, fixture.tables, 1) ==
        Refusal::kTextureRange);
  CHECK(fixture.state.textures.asset_count == 0);
}

TEST_CASE("Effect renderer and plugin tables refuse entries past their ends",
          "[effects][effects-resources-transforms]") {
  Effects::EffectRendererTable renderers{};
  const auto entry = static_cast<Effects::PluginEntry>(12);
  CHECK(Effects::SetEffectRenderer(renderers, entry, 7));
  CHECK(renderers[7] == entry);
  CHECK_FALSE(Effects::SetEffectRenderer(renderers, entry, 8));
  CHECK_FALSE(Effects::SetEffectRenderer(renderers, entry, -1));

  FakePluginHost host;
  host.present = {true, false, true, true};
  const auto sweep = Effects::InvokeAllPluginUpdates(host);
  CHECK(sweep.updated == 3);
  CHECK(sweep.result == 30);
  CHECK(host.calls == std::vector<std::size_t>{0, 2, 3});

  CHECK_FALSE(Effects::LiveSetEffectRenderer(
      static_cast<Effects::PluginEntry>(0xFFFF), 0));
  CHECK_FALSE(
      Effects::LiveSetEffectRenderer(static_cast<Effects::PluginEntry>(0), 8));
}

namespace {
// The texture block (1) the production block walk binds.
class TextureBlockCapture final : public Effects::EffectPackageHost {
 public:
  std::span<std::byte> texture_tables;

  void BindTextureTables(std::span<std::byte> block) override {
    texture_tables = block;
  }
  void BindSoundBank(std::span<std::byte> /*block*/) override {}
  std::int32_t BindAuxiliarySound(std::span<std::byte> /*block*/) override {
    return 0;
  }
};

// An effect's CLUT, as the purge tables list it, and its converted palette.
struct ExtractedClut {
  int effect{};
  Effects::TextureAsset asset;
  Effects::DiscRead read;
  std::vector<std::uint16_t> palette;
};

// The extracted data, with its conversions current, opened as the game does.
class ExtractedEffectData {
 public:
  ExtractedEffectData() {
    if (!VS::Content::DataStore::OpenShared("Native/data")) {
      SKIP("Extracted Native/data is unavailable");
    }
    store_ = VS::Content::DataStore::Get();
    REQUIRE(store_ != nullptr);
    const auto required = store_->RequireConversions();
    INFO((required ? std::string{} : required.error()));
    REQUIRE(required.has_value());
    const auto* package_base = store_->Find("EFFECT/E000.P");
    REQUIRE(package_base != nullptr);
    base_lba_ = static_cast<std::int32_t>(package_base->lba);
  }

  [[nodiscard]] const VS::Content::DataStore& Store() const { return *store_; }
  [[nodiscard]] std::int32_t BaseLba() const { return base_lba_; }

  // Every effect that loads a CLUT, with the palette the live host loads.
  [[nodiscard]] std::vector<ExtractedClut> Cluts() const {
    const auto tables = Effects::LiveEffectPurgeTables();
    std::vector<ExtractedClut> cluts;
    for (std::size_t effect = 0; effect < tables.clut_rows.size(); ++effect) {
      INFO("effect " << effect);
      Effects::EffectResourceState state{};
      CHECK(Effects::ConfigureTextureLoads(state, tables,
                                           static_cast<std::int32_t>(effect)) ==
            Effects::PurgeTableRefusal::kNone);
      const auto& first = state.textures.assets[0];
      if (state.textures.asset_count == 0 || !first.is_clut) continue;
      const Effects::DiscRead read{.lba = first.file.lba + base_lba_,
                                   .size = first.file.size};
      auto palette = Effects::LoadLiveEffectPalette(read);
      INFO((palette ? std::string{} : palette.error()));
      REQUIRE(palette.has_value());
      CHECK(palette->size() ==
            static_cast<std::size_t>(tables.clut_rows[effect]) *
                static_cast<std::size_t>(Effects::kEffectClutWidth));
      cluts.push_back({.effect = static_cast<int>(effect),
                       .asset = first,
                       .read = read,
                       .palette = std::move(*palette)});
    }
    return cluts;
  }

 private:
  VS::Content::DataStore::ScopedOverride restore_;
  const VS::Content::DataStore* store_ = nullptr;
  std::int32_t base_lba_ = 0;
};

// An effect package read from the extracted data, and the texture block the
// production block walk binds in it (empty without one). The block views
// `package`, whose buffer moves with it.
struct ExtractedTextureBlock {
  std::vector<std::uint8_t> package;
  std::span<const std::byte> block;
};

ExtractedTextureBlock ReadTextureBlock(const ExtractedEffectData& data,
                                       const Extent& package) {
  const auto lba = static_cast<std::uint32_t>(package.lba + data.BaseLba());
  const auto* entry = data.Store().FindBySector(lba);
  REQUIRE(entry != nullptr);
  CHECK(entry->lba == lba);
  auto bytes = data.Store().ReadAll(*entry);
  REQUIRE(bytes.has_value());
  ExtractedTextureBlock read{.package = std::move(*bytes), .block = {}};
  Effects::EffectPackageBlocks blocks;
  TextureBlockCapture capture;
  static_cast<void>(Effects::BindEffectPackageBlocks(
      std::as_writable_bytes(std::span(read.package)), blocks, capture));
  read.block = capture.texture_tables;
  return read;
}

// The descriptors of `clut`'s effect package whose CLUT row lies in its slot
// but past its palette's rows.
std::vector<std::pair<int, std::size_t>> DescriptorsPastPalette(
    const ExtractedEffectData& data, const ExtractedClut& clut) {
  const auto tables = Effects::LiveEffectPurgeTables();
  const auto read = ReadTextureBlock(
      data, tables.package_files[static_cast<std::size_t>(clut.effect)]);
  std::vector<std::pair<int, std::size_t>> past;
  if (read.block.empty()) return past;
  const std::span<const std::byte> block = read.block;
  const auto layout = Effects::BindEffectTextureTables(block, {});
  const std::size_t rows =
      clut.palette.size() / static_cast<std::size_t>(Effects::kEffectClutWidth);
  const std::size_t first_past =
      static_cast<std::size_t>(Effects::kEffectClutFirstRow) + clut.asset.slot +
      rows;
  const std::size_t end =
      static_cast<std::size_t>(Effects::kEffectClutFirstRow) +
      static_cast<std::size_t>(Effects::kEffectClutRows);
  for (std::size_t offset = layout.descriptor_offset, index = 0;
       offset + Effects::kTextureDescriptorBytes <= block.size();
       offset += Effects::kTextureDescriptorBytes, ++index) {
    const auto word = static_cast<std::uint16_t>(
        std::to_integer<std::uint32_t>(block[offset]) |
        (std::to_integer<std::uint32_t>(block[offset + 1]) << 8U));
    // A CLUT id is (y << 6) | (x >> 4); bit 15 is the native STP flag.
    const std::size_t row = (word >> 6U) & 0x1FFU;
    if (row >= first_past && row < end) past.emplace_back(clut.effect, index);
  }
  return past;
}
}  // namespace

TEST_CASE("Effect CLUTs load every extracted palette through the loader",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  const auto cluts = data.Cluts();
  CHECK_FALSE(cluts.empty());
  for (const ExtractedClut& clut : cluts) {
    INFO("effect " << clut.effect);
    Effects::EffectResourceState state{};
    CHECK(Effects::ConfigureTextureLoads(
              state, Effects::LiveEffectPurgeTables(), clut.effect) ==
          Effects::PurgeTableRefusal::kNone);
    FakeResourceHost host;
    host.layout.package_base_lba = data.BaseLba();
    host.palette = clut.palette;
    const auto poll = Effects::UpdateEffectTextureLoading(state, host);
    CHECK(poll.refusal == Effects::ResourceRefusal::kNone);
    CHECK(host.palette_requests == std::vector{clut.read});
    CHECK(host.requested.empty());
    REQUIRE(host.palette_uploads.size() == 1);
    CHECK(host.palette_uploads[0].first.y ==
          Effects::kEffectClutFirstRow + clut.asset.slot);
  }
}

namespace {
// The FBT `read` names, as the extracted file's little-endian words.
std::vector<std::uint16_t> ExtractedPageWords(const ExtractedEffectData& data,
                                              const Effects::DiscRead& read) {
  const auto* entry =
      data.Store().FindBySector(static_cast<std::uint32_t>(read.lba));
  REQUIRE(entry != nullptr);
  auto bytes = data.Store().ReadAll(*entry);
  REQUIRE(bytes.has_value());
  REQUIRE(bytes->size() == static_cast<std::size_t>(read.size));
  std::vector<std::uint16_t> words(bytes->size() / 2);
  for (std::size_t i = 0; i < words.size(); ++i) {
    words[i] = static_cast<std::uint16_t>((*bytes)[2 * i] |
                                          ((*bytes)[(2 * i) + 1] << 8U));
  }
  return words;
}

// Loads effect `effect`'s textures through the loader, its host loading
// each page from the converted images; the pages it uploaded.
std::size_t LoadExtractedPages(const ExtractedEffectData& data,
                               std::int32_t effect) {
  Effects::EffectResourceState state{};
  REQUIRE(Effects::ConfigureTextureLoads(
              state, Effects::LiveEffectPurgeTables(), effect) ==
          Effects::PurgeTableRefusal::kNone);
  FakeResourceHost host;
  host.layout.package_base_lba = data.BaseLba();
  for (std::int32_t asset = 0; asset < state.textures.asset_count; ++asset) {
    const auto& texture =
        state.textures.assets[static_cast<std::size_t>(asset)];
    if (texture.is_clut) {
      host.palette = std::vector<std::uint16_t>(
          static_cast<std::size_t>(Effects::kEffectClutWidth));
    } else {
      const Effects::DiscRead read{.lba = texture.file.lba + data.BaseLba(),
                                   .size = texture.file.size};
      auto page = Effects::LoadLiveEffectTexture(read);
      INFO((page ? std::string{} : page.error()));
      REQUIRE(page.has_value());
      // The converted image packs back to the FBT's bytes.
      CHECK(*page == ExtractedPageWords(data, read));
      host.texture = std::move(*page);
    }
    REQUIRE(Effects::UpdateEffectTextureLoading(state, host).refusal ==
            Effects::ResourceRefusal::kNone);
  }
  CHECK(std::ranges::all_of(host.uploads, [](const auto& upload) {
    return upload.second.size() == std::size_t{64} * 256;
  }));
  return host.uploads.size();
}
}  // namespace

TEST_CASE("Effect textures load every extracted page through the loader",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  const auto tables = Effects::LiveEffectPurgeTables();
  std::size_t pages = 0;
  for (std::size_t effect = 0; effect < tables.texture_counts.size();
       ++effect) {
    if (tables.texture_counts[effect] == 0) continue;
    INFO("effect " << effect);
    pages += LoadExtractedPages(data, static_cast<std::int32_t>(effect));
  }
  // Every FBT on the disc.
  CHECK(pages == 755);
}

namespace {
// How the loaded effect packages' descriptors sample palette rows.
struct PaletteReferenceSurvey {
  std::size_t loaded = 0;
  std::size_t textured = 0;
  std::size_t refused = 0;
  std::size_t on_foreign_rows = 0;
};

// Mirrors FinishPurgeOverlay (EffectRuntime.cpp): an action effect whose
// package names E000.P's offset (E252-E399's placeholders) plays without
// loading a package.
bool LoadsOwnPackage(std::size_t effect, const Extent& package) {
  return package.size != 0 && (effect == 0 || package.lba != 0);
}

PaletteReferenceSurvey SurveyPaletteReferences(
    const ExtractedEffectData& data) {
  const auto tables = Effects::LiveEffectPurgeTables();
  PaletteReferenceSurvey survey;
  for (std::size_t effect = 0; effect < tables.package_files.size(); ++effect) {
    INFO("effect " << effect);
    if (!LoadsOwnPackage(effect, tables.package_files[effect])) continue;
    ++survey.loaded;
    Effects::EffectResourceState state{};
    REQUIRE(Effects::ConfigureTextureLoads(state, tables,
                                           static_cast<std::int32_t>(effect)) ==
            Effects::PurgeTableRefusal::kNone);
    const auto read = ReadTextureBlock(data, tables.package_files[effect]);
    if (read.block.empty()) continue;
    ++survey.textured;
    const auto layout = Effects::BindEffectTextureTables(read.block, {});
    const auto rows = Effects::BoundEffectPaletteRows(state.textures);
    const auto check =
        Effects::CheckEffectPaletteReferences(read.block, layout, rows);
    INFO("descriptor " << check.descriptor << " CLUT " << check.clut);
    CHECK(check.fault == Effects::PaletteReferenceFault::kNone);
    if (check.fault != Effects::PaletteReferenceFault::kNone) ++survey.refused;
    // Only E000's slot-0 CLUT fills row 240; no other effect samples it.
    const auto own = effect == 0 ? rows
                                 : static_cast<Effects::EffectPaletteRows>(
                                       rows & ~Effects::kSystemPaletteRows);
    if (Effects::CheckEffectPaletteReferences(read.block, layout, own).fault !=
        Effects::PaletteReferenceFault::kNone) {
      ++survey.on_foreign_rows;
    }
  }
  return survey;
}
}  // namespace

TEST_CASE("Loaded effect descriptors sample only their own palette rows",
          "[effects][effects-resources-transforms][extract][effect-palette]") {
  const ExtractedEffectData data;
  const auto survey = SurveyPaletteReferences(data);
  CHECK(survey.loaded == 290);
  CHECK(survey.textured == 278);
  CHECK(survey.refused == 0);
  CHECK(survey.on_foreign_rows == 0);
  // The resident empty package is E000.P, bound with the system palette only.
  const auto tables = Effects::LiveEffectPurgeTables();
  const auto resident = ReadTextureBlock(data, tables.package_files[0]);
  REQUIRE_FALSE(resident.block.empty());
  CHECK(Effects::CheckEffectPaletteReferences(
            resident.block,
            Effects::BindEffectTextureTables(resident.block, {}),
            Effects::kSystemPaletteRows) == Effects::PaletteReferenceCheck{});
}

TEST_CASE("Effect palette rows follow the configured CLUT's slot",
          "[effects][effects-resources-transforms][effect-palette]") {
  const auto rows = [](std::int32_t count, std::uint16_t slot, bool is_clut) {
    Effects::TextureLoadList textures{.asset_count = count};
    textures.assets[0] = {.file = {}, .slot = slot, .is_clut = is_clut};
    return Effects::BoundEffectPaletteRows(textures);
  };
  // Slot 2 fills rows 242-244; the system palette holds row 240.
  CHECK(rows(1, 2, true) == 0b11101);
  CHECK(rows(1, 0, true) == Effects::kAllEffectPaletteRows);
  CHECK(rows(1, 4, true) == 0b10001);
  CHECK(rows(0, 2, true) == Effects::kSystemPaletteRows);
  CHECK(rows(1, 2, false) == Effects::kSystemPaletteRows);
  CHECK(rows(1, 5, true) == Effects::kSystemPaletteRows);
}

TEST_CASE("Effect descriptors sample past their palette only in E210",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  std::vector<std::pair<int, std::size_t>> past;
  for (const ExtractedClut& clut : data.Cluts()) {
    INFO("effect " << clut.effect);
    const auto found = DescriptorsPastPalette(data, clut);
    past.insert(past.end(), found.begin(), found.end());
  }
  // E210.P's descriptors 520-544 name CLUT row 242, past E210_1.FBC's one
  // row in slot 1. The original's read left that row as the sector's zero
  // padding, so they draw transparent, as the zero-filled slot does natively.
  std::vector<std::pair<int, std::size_t>> expected;
  for (std::size_t index = 520; index <= 544; ++index) {
    expected.emplace_back(210, index);
  }
  CHECK(past == expected);
}

namespace {
// Curve 1 is {7, 8, 9}; segmented curve 0 is {step 4, 10}, {step 0, 30}.
std::vector<std::byte> LiveTestPackage() {
  return BuildPackage({
      {.type = 4, .payload = {1, 0, 5, 0, 3, 7, 8, 9, 0, 0, 0, 0}},
      {.type = 9, .payload = std::vector<std::uint8_t>(0x1C, 0)},
      {.type = 11, .payload = {1, 0, 0, 0, 6, 0, 1, 4, 10, 0, 30, 0}},
  });
}
}  // namespace

TEST_CASE("Live effect packages bind typed views beside the legacy pointers",
          "[effects][effects-resources-transforms]") {
  LivePackageScope scope;
  auto package = LiveTestPackage();
  auto walk = Effects::BindLiveEffectPackage(package);
  CHECK(Required(walk).status == Effects::PackageWalkStatus::kEnded);
  REQUIRE(VS::Effects::actionPackage.curve_block != nullptr);
  CHECK(VS::Effects::actionPackage.curves[0][0] == 7);
  CHECK(Effects::LiveSampleEffectCurve(1, 4) == 8);
  CHECK(Effects::LiveSampleEffectCurve(2, 0) == 0);
  Effects::LiveSampleAllEffectCurves(2);
  CHECK(VS::Effects::curveSamples[1] == 9);
}

TEST_CASE("Live effect packages bind segmented curves and block views",
          "[effects][effects-resources-transforms]") {
  LivePackageScope scope;
  auto package = LiveTestPackage();
  auto walk = Effects::BindLiveEffectPackage(package);
  static_cast<void>(Required(walk));
  CHECK(Effects::LiveSegmentedEffectCurveDuration(0) == 5);
  CHECK(Effects::LiveSampleSegmentedEffectCurve(0, 2) == 20);
  CHECK(Effects::LiveBoundPackageBlock(Effects::PackageBlockType::kParameters)
            .size() == 0x1C);
  CHECK(Effects::LiveBoundPackageBlock(Effects::PackageBlockType::kTimelines)
            .empty());
}

TEST_CASE("Live effect package views follow the pointers the walk bound",
          "[effects][effects-resources-transforms]") {
  LivePackageScope scope;
  auto package = LiveTestPackage();
  auto walk = Effects::BindLiveEffectPackage(package);
  static_cast<void>(Required(walk));

  // The pointer a typed reader trusts must still be the one the walk bound.
  std::array<std::uint32_t, 2> other_curves{1, 2};
  VS::Effects::actionPackage.curve_block =
      reinterpret_cast<Effects::LiveCurveTable*>(other_curves.data());
  CHECK(Effects::LiveSampleEffectCurve(1, 0) == 0);
  VS::Effects::actionPackage.parameters = nullptr;
  CHECK(Effects::LiveBoundPackageBlock(Effects::PackageBlockType::kParameters)
            .empty());

  // Only the package buffer and the empty package walk through the C entry.
  Effects::LiveBindEffectPackageBlocks(package.data());
  CHECK(VS::Effects::actionPackage.parameters == nullptr);

  VS::Effects::package = nullptr;
  CHECK_FALSE(Effects::BindLiveEffectPackage(package).has_value());
}

TEST_CASE("Live effect resource contexts move between the package records",
          "[effects][effects-resources-transforms]") {
  LivePackageScope scope;
  Effects::LiveSelectEffectResourceContext(1);
  CHECK(VS::Effects::package == &VS::Effects::actionPackage);
  Effects::LiveSaveEffectResourceContext();
  CHECK(VS::Effects::savedPackage == &VS::Effects::actionPackage);
  Effects::LiveSelectEffectResourceContext(0);
  CHECK(VS::Effects::package == &VS::Effects::secondaryPackage);
  Effects::LiveRestoreEffectResourceContext();
  CHECK(VS::Effects::package == &VS::Effects::actionPackage);
}

namespace {
constexpr std::uint16_t kHitScriptOffset = 0x75;
constexpr std::size_t kProgramBytes = 0x80;
constexpr std::uint8_t kResidentMarker = 0x5A;
// More than the eight extents of each registry.
constexpr std::size_t kLoadedPackages = 10;

// A package with an empty block-2 animation table and a block-8 program
// holding `marker` where the refused hit script read (#442).
std::vector<std::byte> AnimatedProgramPackage(std::uint8_t marker) {
  std::vector<std::uint8_t> programs(kProgramBytes, 0);
  programs.at(kHitScriptOffset) = marker;
  return BuildPackage({
      {.type = 2, .payload = {0, 0, 0, 0}},
      {.type = 8, .payload = programs},
  });
}

// Binds a resident package to the secondary record, as
// InitializeEffectResources binds the empty package, then binds packages to
// the action record, each in its own buffer as LoadEffectPackage allocates
// one. The records are restored and every bound program and table withdrawn.
struct ResidentPackageScope {
  LivePackageScope action;
  VS::Effects::LiveEffectPackage saved_secondary =
      VS::Effects::secondaryPackage;
  std::vector<std::byte> resident = AnimatedProgramPackage(kResidentMarker);
  std::vector<std::vector<std::byte>> loaded;
  std::vector<const void*> programs;
  std::vector<const void*> tables;

  ResidentPackageScope() = default;
  ResidentPackageScope(const ResidentPackageScope&) = delete;
  ResidentPackageScope& operator=(const ResidentPackageScope&) = delete;
  ResidentPackageScope(ResidentPackageScope&&) = delete;
  ResidentPackageScope& operator=(ResidentPackageScope&&) = delete;
  ~ResidentPackageScope() {
    for (const void* program : programs) {
      Effects::ForgetLiveEffectPrograms(program);
    }
    for (const void* table : tables) Effects::ForgetLiveAnimationTable(table);
    VS::Effects::package = &VS::Effects::secondaryPackage;
    Effects::ForgetLivePackageExtents();
    VS::Effects::secondaryPackage = saved_secondary;
  }

  void Bind(VS::Effects::LiveEffectPackage& record,
            std::span<std::byte> package) {
    VS::Effects::package = &record;
    auto walk = Effects::BindLiveEffectPackage(package);
    CHECK(Required(walk).status == Effects::PackageWalkStatus::kEnded);
    programs.push_back(record.programs);
    tables.push_back(record.animation_table);
  }

  void BindResidentThenLoad() {
    VS::Effects::secondaryPackage = {};
    Bind(VS::Effects::secondaryPackage, resident);
    loaded.reserve(kLoadedPackages);
    for (std::size_t i = 0; i < kLoadedPackages; ++i) {
      loaded.push_back(AnimatedProgramPackage(static_cast<std::uint8_t>(i)));
      Bind(VS::Effects::actionPackage, loaded.back());
    }
  }
};
}  // namespace

TEST_CASE("Loaded effect packages keep the resident package's blocks recorded",
          "[effects][effects-resources-transforms][package-extents]") {
  ResidentPackageScope scope;
  scope.BindResidentThenLoad();

  CHECK(Effects::LiveEffectPrograms(VS::Effects::secondaryPackage.programs)
            .size() == kProgramBytes);
  CHECK(
      Effects::LiveAnimationTable(VS::Effects::secondaryPackage.animation_table)
          .size() == 4);
  // A melee hit's secondary script still reads its operand (#442).
  VS::Effects::LiveEffectInstance hit{};
  hit.script = VS::Effects::secondaryPackage.programs;
  hit.script_offset = kHitScriptOffset;
  CHECK(Effects::LiveReadScriptByte(&hit) == kResidentMarker);
  CHECK(hit.script_offset == kHitScriptOffset + 1);

  // The oldest loads no record binds make room: the resident package and the
  // last seven loads fill the eight extents.
  CHECK(Effects::LiveEffectPrograms(scope.programs.at(3)).empty());
  CHECK(Effects::LiveAnimationTable(scope.tables.at(3)).empty());
  CHECK(Effects::LiveEffectPrograms(scope.programs.at(4)).size() ==
        kProgramBytes);
  CHECK(Effects::LiveAnimationTable(scope.tables.at(4)).size() == 4);
  CHECK(
      Effects::LiveEffectPrograms(VS::Effects::actionPackage.programs).size() ==
      kProgramBytes);
}

TEST_CASE(
    "Live effect camera and transforms refuse a missing instance",
    "[effects][effects-resources-transforms][effect-transform-explicit]") {
  const Effects::EffectCameraState saved = Effects::LoadLiveEffectCameraState();
  Effects::LiveFocusCameraOnEffectTransform(nullptr, 0, 4);
  static VS::Effects::LiveEffectInstance storage{};
  storage = {};
  VS::Effects::LiveEffectInstance* const instance = &storage;
  Effects::LiveFocusCameraOnEffectTransform(instance, 16, 4);
  CHECK(Effects::LoadLiveEffectCameraState() == saved);
  Effects::LiveCaptureEffectCamera(nullptr);
  LoadIndependentEffectTransform();
  Effects::LiveInitializeTransformStates(nullptr);
  Effects::LiveUpdateEffectTransforms(nullptr);
  CheckIndependentEffectTransform();
  Gte::Reset();

  instance->transforms[3].world.t[0] = 1;
  instance->transforms[3].world.t[1] = 2;
  instance->transforms[3].world.t[2] = 3;
  Effects::LiveFocusCameraOnEffectTransform(instance, 3, 0);
  const Effects::EffectCameraState focused =
      Effects::LoadLiveEffectCameraState();
  CHECK(focused.motion_ends[1].look_at ==
        Math::Vec3{.x = 1 << 12, .y = 2 << 12, .z = 3 << 12});
  CHECK(focused.motion_duration == 1);
  CHECK(focused.transition_mode == 2);
  Effects::StoreLiveEffectCameraState(saved);
  CHECK(Effects::LoadLiveEffectCameraState() == saved);
}

TEST_CASE("Promoted effect resources and transforms leave no module binding",
          "[effects][effects-resources-transforms]") {
  const auto symbols = VS::Content::ModuleSymbols();
  // No module image stores these functions' addresses; callers use the
  // typed API through the Live entries. The four EFFPURGE.BIN functions
  // never had a module entry.
  constexpr std::array<std::uint32_t, 62> kRetired{
      0x800CFEF0u, 0x800D01E4u, 0x800D037Cu, 0x800D0548u, 0x800D05F4u,
      0x800D0984u, 0x800D0B08u, 0x800D0B30u, 0x800D0C60u, 0x800D0D08u,
      0x800D1104u, 0x800D118Cu, 0x800D11F4u, 0x800D12D8u, 0x800D1930u,
      0x800D1B18u, 0x800D1B80u, 0x800D1DE4u, 0x800D1DFCu, 0x800D1E20u,
      0x800D1E2Cu, 0x800D1E78u, 0x800D1EF0u, 0x800D1FECu, 0x800D206Cu,
      0x800D21C0u, 0x800D236Cu, 0x800D2518u, 0x800D2560u, 0x800D66FCu,
      0x800D67C4u, 0x800D7814u, 0x800D7890u, 0x800D78B8u, 0x800D78CCu,
      0x800D78E0u, 0x800D78F0u, 0x800D7980u, 0x800D7990u, 0x800D79E4u,
      0x800D79F4u, 0x800D7A04u, 0x800D7A74u, 0x800D7A90u, 0x800D7AB4u,
      0x800D7AC4u, 0x800D7AECu, 0x800D7B24u, 0x800D7BA4u, 0x800D7BF8u,
      0x800D7C5Cu, 0x800D7CFCu, 0x800D7EF4u, 0x800D7FB4u, 0x800D7FC8u,
      0x800D7FE4u, 0x800D7FFCu, 0x800D8008u, 0x800D8038u, 0x800D8044u,
      0x800D8054u, 0x800D8060u};
  for (const std::uint32_t address : kRetired) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}

namespace {
// Block 9 counting `transforms` and block 5 holding `definitions`.
std::vector<std::byte> ScriptPackage(std::uint8_t transforms,
                                     std::size_t definitions) {
  std::vector<std::uint8_t> parameters(Effects::kPackageParametersRequiredBytes,
                                       0);
  parameters.back() = transforms;
  return BuildPackage({
      {.type = 5,
       .payload = std::vector<std::uint8_t>(
           Effects::kParticleDefinitionHeaderBytes +
               (definitions * Effects::kParticleDefinitionBytes),
           0)},
      {.type = 9, .payload = parameters},
  });
}

std::span<VS::Effects::LiveParticleDefinition> BoundDefinitions() {
  return {VS::Effects::actionPackage.particle_definitions->Definitions(),
          Effects::LiveParticleDefinitionCount()};
}

struct Rgb {
  int red;
  int green;
  int blue;
  friend bool operator==(const Rgb&, const Rgb&) = default;
};

Rgb CurvesOf(const VS::Effects::LiveParticleDefinition& definition) {
  return {definition.r_curve, definition.g_curve, definition.b_curve};
}

// Restores the first preset of D_800EC330 and of D_800EC368.
class PresetScope {
 public:
  PresetScope() : paired_(Saved(Paired())), table_(Saved(Table())) {}
  PresetScope(const PresetScope&) = delete;
  PresetScope& operator=(const PresetScope&) = delete;
  PresetScope(PresetScope&&) = delete;
  PresetScope& operator=(PresetScope&&) = delete;
  ~PresetScope() {
    std::ranges::copy(paired_, Paired().begin());
    std::ranges::copy(table_, Table().begin());
  }

 private:
  static std::span<std::byte> Paired() {
    return std::as_writable_bytes(
        std::span{VS::Effects::pairedParticleColorPresets[0]});
  }
  static std::span<std::byte> Table() {
    return std::as_writable_bytes(
        std::span{VS::Effects::particleColorPresetTable[0]});
  }
  static std::vector<std::byte> Saved(std::span<const std::byte> bytes) {
    return {bytes.begin(), bytes.end()};
  }

  std::vector<std::byte> paired_;
  std::vector<std::byte> table_;
};
}  // namespace

TEST_CASE("Live effect script vertical offsets move the package's transforms",
          "[effect-script]") {
  LivePackageScope scope;
  auto package = ScriptPackage(2, 1);
  REQUIRE(Effects::BindLiveEffectPackage(package).has_value());
  auto instance = std::make_unique<VS::Effects::LiveEffectInstance>();
  for (auto& slot : instance->transforms) slot.position.vy = 9;
  instance->context.effect_id = 6;
  CHECK(Effects::LiveSetActionEffectVerticalOffset(instance.get()) == 1);
  CHECK(instance->transforms[0].position.vy == Effects::kLoweredEffectHeight);
  CHECK(instance->transforms[1].position.vy == Effects::kLoweredEffectHeight);
  CHECK(instance->transforms[2].position.vy == 9);

  instance->context.effect_id = 0x38;
  instance->registers[Effects::kActionVariantRegister] = 0x2B;
  CHECK(Effects::LiveSetActionEffectVerticalOffset(instance.get()) == 1);
  CHECK(instance->transforms[1].position.vy == Effects::kRaisedEffectHeight);
}

TEST_CASE("Live effect script vertical offsets clamp counts past the slots",
          "[effect-script]") {
  LivePackageScope scope;
  auto package = ScriptPackage(40, 1);
  REQUIRE(Effects::BindLiveEffectPackage(package).has_value());
  auto instance = std::make_unique<VS::Effects::LiveEffectInstance>();
  instance->context.effect_id = 0x24;
  CHECK(Effects::LiveSetActionEffectVerticalOffset(instance.get()) == 1);
  CHECK(std::ranges::all_of(instance->transforms, [](const auto& slot) {
    return slot.position.vy == Effects::kLoweredEffectHeight;
  }));
}

TEST_CASE("Live effect script colour curves set the operand's definition",
          "[effect-script]") {
  LivePackageScope scope;
  auto package = ScriptPackage(0, 3);
  REQUIRE(Effects::BindLiveEffectPackage(package).has_value());
  // Definition 2 with red 45, green 51 and blue 38.
  std::array program{std::byte{0x42}, std::byte{0x3B}, std::byte{0x9B}};
  const VS::test_support::EffectProgramScope recorded{program};
  VS::Effects::LiveEffectInstance instance{};
  instance.script = reinterpret_cast<char*>(program.data());
  CHECK(Effects::LiveSetParticleColorCurvesFromScript(&instance) == 1);
  CHECK(instance.script_offset == 3);
  CHECK(CurvesOf(BoundDefinitions()[2]) == Rgb{45, 51, 38});
  CHECK(CurvesOf(BoundDefinitions()[1]) == Rgb{});
}

TEST_CASE(
    "Live effect script colour curves end on definitions past the "
    "package",
    "[effect-script]") {
  LivePackageScope scope;
  auto package = ScriptPackage(0, 2);
  REQUIRE(Effects::BindLiveEffectPackage(package).has_value());
  std::array program{std::byte{0x42}, std::byte{0x3B}, std::byte{0x9B}};
  const VS::test_support::EffectProgramScope recorded{program};
  VS::Effects::LiveEffectInstance instance{};
  instance.script = reinterpret_cast<char*>(program.data());
  CHECK(Effects::LiveSetParticleColorCurvesFromScript(&instance) == 2);
  CHECK(instance.script_offset == 3);
  CHECK(std::ranges::all_of(BoundDefinitions(), [](const auto& definition) {
    return CurvesOf(definition) == Rgb{};
  }));
}

TEST_CASE("Live effect script presets read the module's preset tables",
          "[effect-script]") {
  LivePackageScope scope;
  const PresetScope presets;
  auto package = ScriptPackage(0, 3);
  REQUIRE(Effects::BindLiveEffectPackage(package).has_value());
  std::ranges::copy(std::array<std::uint8_t, 4>{1, 2, 3, 0},
                    std::begin(VS::Effects::pairedParticleColorPresets[0][0]));
  std::ranges::copy(std::array<std::uint8_t, 4>{4, 5, 6, 0},
                    std::begin(VS::Effects::pairedParticleColorPresets[0][1]));
  VS::Effects::LiveEffectInstance instance{};
  CHECK(Effects::LiveApplyPairedParticleColorPreset(&instance) == 1);
  CHECK(CurvesOf(BoundDefinitions()[0]) == Rgb{1, 2, 3});
  CHECK(CurvesOf(BoundDefinitions()[1]) == Rgb{4, 5, 6});

  for (auto& entry : VS::Effects::particleColorPresetTable[0]) {
    std::ranges::copy(std::array<std::uint8_t, 4>{7, 8, 9, 2},
                      std::begin(entry));
  }
  CHECK(Effects::LiveApplyParticleColorPresetTable(&instance) == 1);
  CHECK(CurvesOf(BoundDefinitions()[2]) == Rgb{7, 8, 9});
  instance.context.target.color_preset = Effects::kParticleColorPresets;
  CHECK(Effects::LiveApplyParticleColorPresetTable(&instance) == 2);
}
