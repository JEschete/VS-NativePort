#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/Location.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectStyles.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/BoneTrailLiveState.hpp"
#include "Effects/Camera.hpp"
#include "Effects/CameraLive.hpp"
#include "Effects/CameraLiveState.hpp"
#include "Effects/Curves.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/EffectScript.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/EffectTransformDefinitions.hpp"
#include "Effects/Package.hpp"
#include "Effects/ParticleRender.hpp"
#include "Effects/ParticleTextureAnimation.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SecondaryEffectRequestsLive.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Effects/Transforms.hpp"
#include "Effects/TransformsLive.hpp"
#include "Extract/EffectTemplateConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/TextureInstance.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace Effects = VS::Effects;
namespace Math = VS::Core::Math;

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

template <typename T>
T& Required(std::expected<T, std::string>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

// ---------------------------------------------------------------- curves --

// Curve 1 is {10, 20, 30}; 2 and 3 are empty and 4 is {10}. The package
// holds five, of which the runtime binds four.
struct CurveFixture {
  std::array<std::vector<std::uint8_t>, 4> curves{
      std::vector<std::uint8_t>{10, 20, 30}, std::vector<std::uint8_t>{},
      std::vector<std::uint8_t>{}, std::vector<std::uint8_t>{10}};

  [[nodiscard]] Effects::EffectCurveBlock Block() const {
    return {.header_count = 5, .curves = curves};
  }
};

// One segmented curve (pattern 0's large motor): 4 frames from 10, then 30.
std::vector<VS::Content::EffectVibrationPattern> SegmentedPatterns() {
  VS::Content::EffectVibrationPattern pattern;
  pattern.large_motor.steps = {{.frames = 4, .level = 10}};
  pattern.large_motor.end_level = 30;
  return {pattern};
}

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
  Math::MATRIX matrix{};
  Math::StoreTransform(matrix, transform);
  return VS::test_support::RotateTranslateThrough(
      matrix,
      {static_cast<std::int16_t>(point.x), static_cast<std::int16_t>(point.y),
       static_cast<std::int16_t>(point.z)});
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

class FakeResourceHost final : public Effects::EffectResourceHost {
 public:
  std::vector<std::size_t> allocations;
  std::vector<Effects::EffectBufferId> freed;
  int overlay_acquired = 0;
  int overlay_released = 0;
  std::vector<std::uint32_t> reserved;
  std::vector<std::uint32_t> retired;
  std::vector<std::pair<Effects::VramRect, std::vector<std::uint16_t>>> uploads;
  static VS::Content::NativeImage Sheet(std::size_t words) {
    VS::Content::NativeImage image;
    image.width = 128;
    image.height = 256;
    image.palettes.emplace_back(256);
    for (std::size_t i = 0; i < words; ++i) {
      image.indices.push_back(static_cast<std::uint8_t>(i));
      image.indices.push_back(static_cast<std::uint8_t>(i >> 8U));
    }
    return image;
  }
  std::optional<VS::Content::NativeImage> texture =
      Sheet(std::size_t{64} * 256);
  std::vector<std::string> texture_requests;
  // One palette row whose words count up from 0x8001.
  std::optional<std::vector<std::uint16_t>> palette = [] {
    std::vector<std::uint16_t> row(256);
    for (std::size_t i = 0; i < row.size(); ++i) {
      row[i] = static_cast<std::uint16_t>(0x8001 + i);
    }
    return row;
  }();
  std::vector<std::string> palette_requests;
  std::vector<std::pair<Effects::VramRect, std::vector<std::uint16_t>>>
      palette_uploads;
  // When set, palette uploads also land here, as the live host's land in
  // the game's pages.
  VS::Render::PageSpace* pages = nullptr;
  std::uintptr_t next_id = 0x100;

  Effects::EffectBuffer AllocateBuffer(std::size_t bytes) override {
    allocations.push_back(bytes);
    return {.id = BufferId(next_id++), .capacity = bytes};
  }
  void FreeBuffer(Effects::EffectBufferId buffer) override {
    freed.push_back(buffer);
  }
  void AcquirePurgeOverlayWorkspace() override { ++overlay_acquired; }
  void ReleasePurgeOverlayWorkspace() override { ++overlay_released; }
  void ReserveTexturePage(std::uint32_t page) override {
    reserved.push_back(page);
  }
  void RetireTexturePage(std::uint32_t page) override {
    retired.push_back(page);
  }
  std::optional<VS::Content::NativeImage> LoadTexturePage(
      std::string_view image) override {
    texture_requests.emplace_back(image);
    return texture;
  }
  void UploadImage(const Effects::VramRect& area,
                   const VS::Content::NativeImage& image) override {
    uploads.emplace_back(area, VS::Content::PackedWords(image));
  }
  std::optional<std::vector<std::uint16_t>> LoadPalette(
      std::string_view image) override {
    palette_requests.emplace_back(image);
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
  // As many instructions as the byte program it replaced held bytes, so any
  // spawn index the producer starts from lies in the script.
  VS::Effects::LiveEffectScript script =
      VS::Effects::LiveEffectScript(std::size_t{256});

  TrapTileProducerScope() {
    VS::Effects::secondaryPackage = {};
    VS::Effects::secondaryPackage.script = &script;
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
  CHECK(Effects::SampleEffectCurve(block, 5, 1).status ==
        Status::kUnboundCurve);
  CHECK(Effects::SampleEffectCurve(block, 2, 1).status == Status::kEmptyCurve);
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
  const auto patterns = SegmentedPatterns();
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 0).value == 10);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 2).value == 20);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 4).value == 30);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 5).value == -1);
  CHECK(Effects::SegmentedEffectCurveDuration(patterns, 0).value == 5);
}

TEST_CASE("Segmented effect curves refuse what the table lacks",
          "[effects][effects-resources-transforms]") {
  using Status = Effects::CurveSampleStatus;
  const auto patterns = SegmentedPatterns();
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 1, 0).status ==
        Status::kNoCurve);
  CHECK(Effects::SegmentedEffectCurveDuration(patterns, 1).status ==
        Status::kNoCurve);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, -1, 0).status ==
        Status::kNegativeCurve);
  CHECK(Effects::SampleSegmentedEffectCurve({}, 0, 0).status ==
        Status::kNoBlock);
}

TEST_CASE("Segmented effect curves end at a step of no frames",
          "[effects][effects-resources-transforms]") {
  // The byte form's end marker: {4, 10}, {0, 20} ends there at 20.
  auto patterns = SegmentedPatterns();
  patterns[0].large_motor.steps.push_back({.frames = 0, .level = 20});
  patterns[0].large_motor.steps.push_back({.frames = 9, .level = 90});
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 2).value == 15);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 4).value == 20);
  CHECK(Effects::SampleSegmentedEffectCurve(patterns, 0, 5).value == -1);
  CHECK(Effects::SegmentedEffectCurveDuration(patterns, 0).value == 5);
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
  host.segmented = {.value = 0, .status = Effects::CurveSampleStatus::kNoBlock};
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
// A transform setting every field to a value distinct from its neighbours'.
VS::Content::EffectTransform DistinctTransform() {
  using Source = VS::Content::EffectAttachSource;
  return {
      .animated = true,
      .attached = false,
      .keep_endpoint_bone = true,
      .attach_source = Source::kReceiver,
      .track_attachment = true,
      .absolute = false,
      .targeted = true,
      .track_target = false,
      .keep_target_bone = true,
      .target_source = Source::kEmitter,
      .motion = VS::Content::EffectTransformMotion::kSpline,
      .facing = VS::Content::EffectTransformFacing::kSavedTarget,
      .attach_actor = 0x12,
      .attach_bone = 0x34,
      .target_actor = 0x15,
      .target_bone = 0xA7,
      .easing = VS::Content::EffectTransformEasing::kCosine,
      .from_saved_target = true,
      .motion_curve = 9,
      .steps = 0x2C,
      .radius = 3,
      .radius_jitter = 7,
      .angle = 0xB,
      .angle_jitter = 4,
      .control_depth1 = 0xD,
      .control_depth2 = 6,
      .rotation_x = 0x0102,
      .rotation_y = 0x0304,
      .rotation_z = 0x0506,
      .rotation = {.curve = 2,
                   .axes = {.x = {-5, 100}, .y = {7, -8}, .z = {9, 10}}},
      .translation = {.curve = 0,
                      .axes = {.x = {-0x8000, 0x7FFF},
                               .y = {11, 12},
                               .z = {-13, 14}}},
      .scale = {.curve = std::nullopt,
                .axes = {.x = {4096, 2048}, .y = {15, 16}, .z = {17, -18}}}};
}
}  // namespace

TEST_CASE("Transform definitions pack the typed flags, mode and shape",
          "[effects][effects-resources-transforms]") {
  const auto definition = Effects::TransformDefinitionOf(DistinctTransform());
  CHECK(definition.flags == 0x66B5);
  CHECK(definition.mode == 0xA7B5);
  CHECK(definition.shape == 0x6D4B);
  CHECK(definition.limit == 0x2C);
  CHECK(definition.radius == 3);
  CHECK(definition.radius_jitter == 7);
}

TEST_CASE("Transform definitions copy the attachment and the fixed rotations",
          "[effects][effects-resources-transforms]") {
  const auto definition = Effects::TransformDefinitionOf(DistinctTransform());
  CHECK(definition.attach_actor == 0x12);
  CHECK(definition.attach_bone == 0x34);
  CHECK(definition.rotation_x == 0x0102);
  CHECK(definition.rotation_y == 0x0304);
  CHECK(definition.rotation_z == 0x0506);
}

TEST_CASE("Transform definitions store curves plus one and copy the ranges",
          "[effects][effects-resources-transforms]") {
  const auto definition = Effects::TransformDefinitionOf(DistinctTransform());
  CHECK(definition.curve == 9);
  CHECK(definition.rotation_curve == 3);
  CHECK(definition.translation_curve == 1);
  CHECK(definition.scale_curve == 0);
  using Span = Math::ScalarSpan;
  CHECK(definition.rotation_range == std::array{Span{.start = -5, .end = 100},
                                                Span{.start = 7, .end = -8},
                                                Span{.start = 9, .end = 10}});
  CHECK(definition.translation_range ==
        std::array{Span{.start = -0x8000, .end = 0x7FFF},
                   Span{.start = 11, .end = 12},
                   Span{.start = -13, .end = 14}});
  CHECK(definition.scale_range == std::array{Span{.start = 4096, .end = 2048},
                                             Span{.start = 15, .end = 16},
                                             Span{.start = 17, .end = -18}});
}

TEST_CASE("Transform definitions keep each field within its bits",
          "[effects][effects-resources-transforms]") {
  using Source = VS::Content::EffectAttachSource;
  // The other value of every flag, and values wider than their fields.
  VS::Content::EffectTransform complement{};
  complement.attached = true;
  complement.attach_source = Source::kEmitter;
  complement.absolute = true;
  complement.track_target = true;
  complement.target_source = Source::kReceiver;
  complement.motion = VS::Content::EffectTransformMotion::kLinear;
  complement.facing = VS::Content::EffectTransformFacing::kTarget;
  complement.target_actor = 0xFF;
  complement.target_bone = 0x5A;
  complement.easing = VS::Content::EffectTransformEasing::kCurve;
  complement.radius = 0x1F;
  complement.radius_jitter = 0x20;
  complement.angle = 0x1A;
  const auto definition = Effects::TransformDefinitionOf(complement);
  CHECK(definition.flags == 0x994A);
  CHECK((definition.flags |
         Effects::TransformDefinitionOf(DistinctTransform()).flags) == 0xFFFF);
  CHECK(definition.mode == 0x5A5F);
  CHECK(definition.radius == 0xF);
  CHECK(definition.radius_jitter == 0);
  CHECK(definition.shape == 0xA);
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
    const VS::test_support::FrameViewProbe independent;
    CHECK(Effects::LiveTransformHost().RotateTranslate(transform, point) ==
          expected);
    independent.Check();
  }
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
    const VS::test_support::FrameViewProbe independent;
    CHECK(Effects::ResolveTransformAttachment(state,
                                              Effects::LiveTransformHost()) ==
          Effects::TransformStatus::kApplied);
    CHECK(state.attachment.translation == expected);
    CHECK(state.attachment.rotation == frame.rotation);
    independent.Check();
  }
  camera = saved;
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
  const VS::test_support::FrameViewProbe independent;
  Effects::BuildTransformSplineControls(definition, state,
                                        Effects::LiveTransformHost());
  const Math::Vec3 first_point{state.control0.x, state.control0.y,
                               state.control0.z};
  const Math::Vec3 second_point{state.control1.x, state.control1.y,
                                state.control1.z};
  CHECK(first_point == first);
  CHECK(second_point == second);
  independent.Check();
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

TEST_CASE("Effect resource initialisation clears buffers and pages",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceContext context{.action = PackageId(1),
                                         .secondary = PackageId(2)};
  Effects::EffectResourceState state{
      .texture_buffer = {.id = BufferId(6), .capacity = 8},
      .purge_overlay_loaded = true,
      .loaded_texture_pages = 1U << 24};
  FakeLifecycleHost host;
  Effects::InitializeEffectResources(state, context, host);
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
// Gravity on curve 0 and drag {0, 128} on curve 1.
VS::Content::EffectParameters ForceParameters() {
  VS::Content::EffectParameters parameters;
  parameters.gravity = {
      .curve = 0, .axes = {.x = {-100, 100}, .y = {0, 200}, .z = {50, 50}}};
  parameters.drag = {.curve = 1, .value = {0, 128}};
  return parameters;
}
}  // namespace

TEST_CASE("Package parameters drive the particle gravity and drag",
          "[effects][effects-resources-transforms]") {
  const VS::Content::EffectParameters parameters = ForceParameters();
  FakeForceHost host;
  using Status = Effects::ParticleForceStatus;
  // Curve n weighs by sample n + 1.
  const std::array<std::int32_t, 3> samples{0, 64, 128};
  CHECK(Effects::UpdateParticleGravityAndDrag(&parameters, samples, host) ==
        Status::kApplied);
  CHECK(host.gravity == std::vector{Math::Vec3{.x = 0, .y = 100, .z = 50}});
  CHECK(host.drag == std::vector<std::int32_t>{128});
  CHECK(Effects::UpdateParticleGravityAndDrag(&parameters,
                                              std::span(samples).first(2),
                                              host) == Status::kCurveIndex);
  CHECK(Effects::UpdateParticleGravityAndDrag(nullptr, samples, host) ==
        Status::kNoParameters);
  CHECK(host.gravity.size() == 1);
}

TEST_CASE("Package parameters without a curve weigh by the first sample",
          "[effects][effects-resources-transforms]") {
  VS::Content::EffectParameters parameters = ForceParameters();
  parameters.gravity.curve = std::nullopt;
  parameters.drag.curve = std::nullopt;
  FakeForceHost host;
  using Status = Effects::ParticleForceStatus;
  const std::array<std::int32_t, 1> samples{128};
  CHECK(Effects::UpdateParticleGravityAndDrag(&parameters, samples, host) ==
        Status::kApplied);
  CHECK(host.gravity == std::vector{Math::Vec3{.x = 100, .y = 200, .z = 50}});
  CHECK(host.drag == std::vector<std::int32_t>{128});
  CHECK(Effects::UpdateParticleGravityAndDrag(&parameters,
                                              std::span<const std::int32_t>{},
                                              host) == Status::kCurveIndex);
  CHECK(host.gravity.size() == 1);
}

TEST_CASE("Effect load progress fails only on a state the loader lacks",
          "[effects][effects-resources-transforms][issue-61]") {
  using Refusal = Effects::ResourceRefusal;
  using Progress = Effects::LoadProgress;
  CHECK(Effects::ProgressOf({.pending = true}) == Progress::kPending);
  CHECK(Effects::ProgressOf(
            {.pending = true, .refusal = Refusal::kUnknownState}) ==
        Progress::kPending);
  CHECK(Effects::ProgressOf({}) == Progress::kDone);
  const auto [refusal, progress] =
      GENERATE(std::pair{Refusal::kUnknownState, Progress::kFailed},
               std::pair{Refusal::kAssetIndex, Progress::kDone},
               std::pair{Refusal::kTextureMissing, Progress::kDone});
  CHECK(Effects::ProgressOf({.refusal = refusal}) == progress);
}

namespace {
// The purge overlay, a texture buffer and page, and plugins loading, as a
// replaced action effect holds them, then abandoned.
struct AbandonedLoads {
  Effects::EffectResourceState state{};
  FakeResourceHost host;

  AbandonedLoads() {
    static_cast<void>(Effects::LoadEffectPurgeOverlay(state, host));
    state.texture_buffer = {.id = BufferId(0x700), .capacity = 0x8000};
    state.texture_index = 2;
    state.texture_state = Effects::TextureLoadState::kLoading;
    state.plugin_state = Effects::PluginLoadState::kAcquireOverlay;
    state.loaded_texture_pages = 1U << 25;
    Effects::AbandonEffectResourceLoads(state, host);
  }
};
}  // namespace

TEST_CASE("Abandoned effect loads free what they hold once",
          "[effects][effects-resources-transforms][issue-61]") {
  AbandonedLoads loads;
  const FakeResourceHost& host = loads.host;
  CHECK(host.overlay_released == 1);
  CHECK(host.freed == std::vector{BufferId(0x700)});
  CHECK(host.retired == std::vector<std::uint32_t>{25});

  Effects::AbandonEffectResourceLoads(loads.state, loads.host);
  CHECK(host.overlay_released == 1);
  CHECK(host.freed.size() == 1);
  CHECK(host.retired.size() == 1);
}

TEST_CASE("Abandoned effect loads leave the loader idle",
          "[effects][effects-resources-transforms][issue-61]") {
  const AbandonedLoads loads;
  const Effects::EffectResourceState& state = loads.state;
  CHECK(state.texture_buffer == Effects::EffectBuffer{});
  CHECK_FALSE(state.purge_overlay_loaded);
  CHECK(state.texture_index == 0);
  CHECK(state.texture_state == Effects::TextureLoadState::kIdle);
  CHECK(state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(state.loaded_texture_pages == 0);
}

TEST_CASE("Effect packages release their texture pages",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  state.loaded_texture_pages = (1U << 24) | (1U << 30) | (1U << 5);
  Effects::ReleaseEffectPackageResources(state, host);
  CHECK(host.retired == std::vector<std::uint32_t>{24, 30});
  CHECK(state.loaded_texture_pages == (1U << 5));
  CHECK(host.freed.empty());
}

TEST_CASE("Effect purge overlays take the workspace once, without a read",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  CHECK_FALSE(Effects::LoadEffectPurgeOverlay(state, host).pending);
  CHECK_FALSE(Effects::LoadEffectPurgeOverlay(state, host).pending);
  CHECK(state.purge_overlay_loaded);
  CHECK(host.overlay_acquired == 1);
  CHECK(host.allocations.empty());
}

namespace {
constexpr std::string_view kClutImage = "image.effect.e001_0.palette";
constexpr std::string_view kPageImage = "image.effect.e001_1";

// A CLUT for slot 2, then a texture page for slot 3 (page 27).
void ConfigureClutAndPage(Effects::EffectResourceState& state) {
  Effects::SetEffectTextureAssetCount(state, 2);
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state, {.image = std::string{kClutImage}, .slot = 2, .is_clut = true},
      0));
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state, {.image = std::string{kPageImage}, .slot = 3, .is_clut = false},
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
  CHECK_FALSE(Effects::ConfigureEffectTextureAsset(
      state, {}, static_cast<std::int32_t>(Effects::kTextureAssetCapacity)));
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
  CHECK(host.uploads[0].second ==
        VS::Content::PackedWords(Required(host.texture)));
  CHECK(host.reserved == std::vector<std::uint32_t>{27});
  CHECK(state.loaded_texture_pages == (1U << 27));
}

TEST_CASE("Effect materials retain joined sheets and colors across release",
          "[effects][effect-images]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  const Effects::EffectSurface surface{
      .sheet = 3, .row = 2, .depth = VS::Content::ImageDepth::kIndexed8};
  using enum VS::Render::BlendMode;
  auto single = state.images.Bind(surface, kAdd);
  CHECK(Required(single).texture->Image().width == 128);
  auto next = Required(host.texture);
  next.indices.at(128) = 46;
  REQUIRE(state.images.SetSheet(4, std::move(next)));
  auto pair = state.images.Bind(surface, kSubtract);
  const auto image = Required(pair).texture;
  CHECK(image->Image().width == 256);
  CHECK(image->Image().indices.at(256 + 128) == 46);
  CHECK(image->Image().indices.at(256) ==
        Required(host.texture).indices.at(128));
  auto alternate = state.images.Bind(surface, kAverage);
  CHECK(Required(alternate).texture == image);
  Effects::ReleaseEffectPackageResources(state, host);
  CHECK_FALSE(state.images.Bind(surface, kAdd));
  CHECK(image->Image().palettes.front() == Required(host.palette));
}

TEST_CASE(
    "Effect color replacement is bounded and leaves existing draws intact",
    "[effects][effect-images]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  using enum VS::Render::BlendMode;
  const auto depth = VS::Content::ImageDepth::kIndexed8;
  const Effects::EffectSurface surface{.sheet = 3, .row = 2, .depth = depth};
  auto old = state.images.Bind(surface, kAddQuarter);
  const auto previous = Required(old).texture;
  CHECK_FALSE(state.images.Bind({.sheet = 3, .row = 2}, kAdd));
  CHECK_FALSE(state.images.Bind({.sheet = 3, .row = 1, .depth = depth}, kAdd));
  CHECK_FALSE(state.images.Bind({3, 2, 1, depth}, kAdd));
  CHECK_FALSE(
      state.images.SetColors(2, std::span(Required(host.palette)).first(255)));
  auto same = state.images.Bind(surface, kAdd);
  CHECK(Required(same).texture == previous);
  const std::vector<std::uint16_t> colors(256, 0x83E0);
  REQUIRE(state.images.SetColors(2, colors));
  auto changed = state.images.Bind(surface, kSubtract);
  CHECK(Required(changed).texture->Image().palettes.front() == colors);
  CHECK(previous->Image().palettes.front() == Required(host.palette));
}

TEST_CASE("Effect textures read converted images, not the disc",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  LoadClutAndPage(state, host);
  CHECK(host.palette_requests == std::vector{std::string{kClutImage}});
  CHECK(host.texture_requests == std::vector{std::string{kPageImage}});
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
}

TEST_CASE("Effect textures refuse a missing, empty or oversized palette",
          "[effects][effects-resources-transforms]") {
  // The poll's refusal and how many palettes it uploaded.
  const auto load = [](std::optional<std::vector<std::uint16_t>> words) {
    Effects::EffectResourceState state{};
    FakeResourceHost host;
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
  if (words) {
    host.texture = FakeResourceHost::Sheet(words->size());
  } else {
    host.texture.reset();
  }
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
  REQUIRE(Effects::ConfigureEffectTextureAsset(
      state,
      {.image = "image.effect.e001_1.palette",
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
  // Convert the reference descriptor's bit 15 to the native coverage rule.
  Effects::ParticleTexture descriptor{};
  descriptor.corners = {{{0, 0}, {width, 0}, {0, rows}, {width, rows}}};
  descriptor.w = width;
  descriptor.h = rows;
  descriptor.material.semi_transparent = (clut & kSemiTransparentClut) != 0;
  const auto page = static_cast<std::uint16_t>(
      kIndexedPage | (eight_bit ? (1U << 7U) : kLowerPages) |
      (static_cast<unsigned>(mode) << 5U));
  const Effects::ParticleQuad quad = Effects::BuildParticleQuad(
      descriptor, {.x = 0, .y = y}, kUnitCosine, 0, kNeutralColor);
  Render::DrawPolygon strip;
  // Drawn raw so the texels are the palette words; production sprites also
  // modulate by the particle colour and dither.
  strip.material = {.gouraud = false,
                    .textured = true,
                    .semi_transparent = quad.material.semi_transparent,
                    .raw_texture = true,
                    .page = {page},
                    .palette = {clut}};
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
  // one texture region.
  const VS::Content::EffectSpriteProgram program{
      .steps = {VS::Content::EffectShowFrame{.frame = 0, .hold = 4},
                VS::Content::EffectShowFrame{.frame = 1, .hold = 2},
                VS::Content::EffectRestartProgram{}}};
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
      state,
      {.image = "image.effect.e001_1.palette", .slot = slot, .is_clut = true},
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
      Effects::ConfigureEffectTextureAsset(state, {.image = {}, .slot = 8}, 0));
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
  using Load = Effects::TextureLoadState;
  Effects::SetEffectTextureLoadState(state, Load::kLoading);
  state.texture_index =
      static_cast<std::int32_t>(Effects::kTextureAssetCapacity);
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

TEST_CASE("Effect plugins take the overlay workspace and load at once",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  using Plugin = Effects::PluginLoadState;
  Effects::ConfigureEffectPluginLoad(state, 2);
  Effects::SetEffectPluginLoadState(state, Plugin::kAcquireOverlay);
  CHECK_FALSE(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(host.overlay_acquired == 1);
  CHECK(state.purge_overlay_loaded);
  CHECK(state.plugin_state == Plugin::kLoaded);
  CHECK(state.plugin_entry_count == 2);
  // The behaviors are native: nothing is read into a buffer.
  CHECK(host.allocations.empty());
  CHECK_FALSE(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(host.overlay_acquired == 1);
}

TEST_CASE("Effect plugins idle without a load and refuse unknown states",
          "[effects][effects-resources-transforms]") {
  Effects::EffectResourceState state{};
  FakeResourceHost host;
  using Plugin = Effects::PluginLoadState;
  CHECK_FALSE(Effects::UpdateEffectPluginLoading(state, host).pending);
  CHECK(state.plugin_state == Plugin::kIdle);
  CHECK(host.overlay_acquired == 0);

  // A state the original's switch has no case for.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  Effects::SetEffectPluginLoadState(state, static_cast<Plugin>(9));
  const auto unknown = Effects::UpdateEffectPluginLoading(state, host);
  CHECK(unknown.refusal == Effects::ResourceRefusal::kUnknownState);
  CHECK(Effects::ProgressOf(unknown) == Effects::LoadProgress::kFailed);
}

namespace {
namespace Content = VS::Content;
using Configuration = Effects::EffectConfigurationRefusal;

// Effect 0's palette (slot 0), pages (slots 0 and 1) and behaviors, the
// second slot without one.
constexpr std::string_view kFirstPalette = "image.effect.e000_0.palette";
constexpr std::string_view kFirstPage = "image.effect.e000_0";
constexpr std::string_view kSecondPage = "image.effect.e000_1";
constexpr std::array kFirstPages{kFirstPage, kSecondPage};
constexpr std::string_view kFirstBehavior = "PLG000.Ring";
// Effect 2's palette (slot 2); it has neither pages nor behaviors.
constexpr std::string_view kThirdPalette = "image.effect.e002_0.palette";

Content::EffectPackage PackageOf(
    std::optional<Content::EffectPaletteBinding> palette,
    std::vector<Content::EffectTexturePage> pages,
    std::vector<std::optional<std::string>> behaviors) {
  Content::EffectPackage package;
  package.texture_binding = {.pages = std::move(pages),
                             .palette = std::move(palette)};
  package.behaviors = std::move(behaviors);
  return package;
}

// Three packages: 0 binds a palette, two pages and two renderer slots, 1 a
// page without a palette and one slot, 2 only a palette.
struct PackageFixture {
  std::array<Content::EffectPackage, 3> packages{
      PackageOf(
          Content::EffectPaletteBinding{.slot = 0,
                                        .image = std::string{kFirstPalette}},
          {{.slot = 0, .image = std::string{kFirstPages[0]}},
           {.slot = 1, .image = std::string{kFirstPages[1]}}},
          {std::string{kFirstBehavior}, std::nullopt}),
      PackageOf(std::nullopt, {{.slot = 3, .image = "image.effect.e001_0"}},
                {std::string{"PLG001.Ring"}}),
      PackageOf(
          Content::EffectPaletteBinding{.slot = 2,
                                        .image = std::string{kThirdPalette}},
          {}, {})};
  Effects::EffectResourceState state{};
  Effects::EffectRendererTable renderers{};
  FakeLifecycleHost host;

  // Configuration resets a finished texture load to idle.
  PackageFixture() { state.texture_state = Effects::TextureLoadState::kLoaded; }
  PackageFixture(const PackageFixture&) = delete;
  PackageFixture& operator=(const PackageFixture&) = delete;
  PackageFixture(PackageFixture&&) = delete;
  PackageFixture& operator=(PackageFixture&&) = delete;
  ~PackageFixture() = default;

  Effects::EffectConfiguration Configure(std::size_t effect) {
    return Effects::ConfigureEffectResources(state, renderers,
                                             &packages.at(effect), host);
  }
};
}  // namespace

TEST_CASE("Effect packages configure textures and behaviors",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  const auto configuration = fixture.Configure(0);
  CHECK(configuration.textures == Configuration::kNone);
  CHECK(configuration.plugins == Configuration::kNone);
  CHECK(fixture.host.pools == std::vector<std::int32_t>{255});
  CHECK(fixture.host.cleared == 1);
}

TEST_CASE("Effect packages list the palette, then the pages",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  const auto& textures = fixture.state.textures;
  CHECK(fixture.state.texture_state == Effects::TextureLoadState::kIdle);
  CHECK(textures.asset_count == 3);
  CHECK(textures.assets[0] ==
        Effects::TextureAsset{
            .image = std::string{kFirstPalette}, .slot = 0, .is_clut = true});
  CHECK(textures.assets[1] ==
        Effects::TextureAsset{.image = std::string{kFirstPages[0]}, .slot = 0});
  CHECK(textures.assets[2] ==
        Effects::TextureAsset{.image = std::string{kFirstPages[1]}, .slot = 1});
}

TEST_CASE("Effect packages without a palette load their pages from index 0",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  static_cast<void>(fixture.Configure(1));
  const auto& textures = fixture.state.textures;
  CHECK(textures.asset_count == 1);
  CHECK(textures.assets[0] ==
        Effects::TextureAsset{.image = "image.effect.e001_0", .slot = 3});
  // Effect 0's assets past the new count are cleared, not left behind.
  CHECK(textures.assets[1] == Effects::TextureAsset{});
}

TEST_CASE("An effect nothing converted configures no texture or behavior",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  Effects::EffectRendererTable untouched{};
  const auto configuration = Effects::ConfigureEffectResources(
      fixture.state, untouched, nullptr, fixture.host);
  CHECK(configuration.textures == Configuration::kNone);
  CHECK(configuration.plugins == Configuration::kNone);
  CHECK(fixture.state.textures.asset_count == 0);
  CHECK(fixture.state.plugin_entry_count == 0);
  CHECK(fixture.state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(untouched == Effects::EffectRendererTable{});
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
        std::vector{std::string{kFirstPalette}, std::string{kThirdPalette}});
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

// Every staging buffer is freed once loading finishes.
void CheckTextureLoadReleased(const PackageFixture& fixture,
                              const FakeResourceHost& host) {
  CHECK(host.freed.size() == host.allocations.size());
  CHECK(fixture.state.texture_buffer == Effects::EffectBuffer{});
}
}  // namespace

TEST_CASE("An effect configured after a finished load uploads its palette",
          "[effects][effects-resources-transforms][effect-palette]") {
  PackageFixture fixture;
  FakeResourceHost host;
  const std::vector<std::uint16_t> second(256, 0x7C00);
  static_cast<void>(fixture.Configure(0));
  FinishTextureLoad(fixture.state, host);
  CHECK(host.uploads.size() == 2);
  host.palette = second;
  static_cast<void>(fixture.Configure(2));
  FinishTextureLoad(fixture.state, host);
  // Effect 2 has no pages.
  CHECK(host.uploads.size() == 2);
  CheckBothEffectPalettes(host, second);
  CheckTextureLoadReleased(fixture, host);
}

TEST_CASE("An effect reconfigured before its pages load drops them",
          "[effects][effects-resources-transforms][effect-palette]") {
  PackageFixture fixture;
  FakeResourceHost host;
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

TEST_CASE("Effect packages name the behavior each renderer slot runs",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  const auto& state = fixture.state;
  CHECK(state.plugin_entry_count == 2);
  CHECK(state.plugin_state == Effects::PluginLoadState::kAcquireOverlay);
  CHECK(fixture.renderers[0] == Effects::RendererEntry{kFirstBehavior});
  // A null behavior writes its slot empty, as the original's null entry.
  CHECK(fixture.renderers[1] == Effects::RendererEntry{std::string_view{}});
  CHECK_FALSE(fixture.renderers[2].has_value());
}

TEST_CASE("Effect packages without behaviors need no plugin load",
          "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  Effects::EffectRendererTable untouched{};
  CHECK(Effects::ConfigurePluginLoad(fixture.state, untouched,
                                     &fixture.packages[2]) ==
        Configuration::kNone);
  CHECK(fixture.state.plugin_entry_count == 0);
  CHECK(fixture.state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(untouched == Effects::EffectRendererTable{});
}

TEST_CASE("Effect packages fill every texture page and renderer slot",
          "[effects][effects-resources-transforms]") {
  std::vector<Content::EffectTexturePage> pages;
  std::vector<std::optional<std::string>> behaviors;
  for (std::uint8_t slot = 0; slot < Effects::kEffectTexturePageCount; ++slot) {
    pages.push_back({.slot = slot, .image = "image.effect.e010_0"});
    behaviors.emplace_back("PLG010.Ring");
  }
  const Content::EffectPackage full = PackageOf(
      Content::EffectPaletteBinding{.slot = 0, .image = "image.effect.p"},
      pages, behaviors);
  Effects::EffectResourceState state{};
  Effects::EffectRendererTable renderers{};
  FakeLifecycleHost host;
  const auto configuration =
      Effects::ConfigureEffectResources(state, renderers, &full, host);
  CHECK(configuration.textures == Configuration::kNone);
  CHECK(configuration.plugins == Configuration::kNone);
  CHECK(state.textures.asset_count ==
        static_cast<std::int32_t>(Effects::kTextureAssetCapacity));
  CHECK(state.plugin_entry_count ==
        static_cast<std::int32_t>(Effects::kEffectRendererCapacity));
  CHECK(std::ranges::all_of(renderers, [](const Effects::RendererEntry& entry) {
    return entry == Effects::RendererEntry{"PLG010.Ring"};
  }));
}

TEST_CASE(
    "Effect packages refuse more pages or behaviors than the loader holds",
    "[effects][effects-resources-transforms]") {
  PackageFixture fixture;
  static_cast<void>(fixture.Configure(0));
  Content::EffectPackage& over = fixture.packages[1];
  over.texture_binding.palette =
      Content::EffectPaletteBinding{.slot = 0, .image = "image.effect.p"};
  over.texture_binding.pages.assign(Effects::kEffectTexturePageCount + 1,
                                    {.slot = 0, .image = "image.effect.e"});
  over.behaviors.assign(Effects::kEffectRendererCapacity + 1, std::nullopt);
  Effects::EffectRendererTable untouched{};
  const auto configuration = Effects::ConfigureEffectResources(
      fixture.state, untouched, &over, fixture.host);
  CHECK(configuration.textures == Configuration::kTextureRange);
  CHECK(configuration.plugins == Configuration::kPluginRange);
  CHECK(fixture.state.textures.asset_count == 0);
  CHECK(fixture.state.plugin_entry_count == 0);
  CHECK(fixture.state.plugin_state == Effects::PluginLoadState::kIdle);
  CHECK(untouched == Effects::EffectRendererTable{});
}

TEST_CASE("Effect renderer and plugin tables refuse entries past their ends",
          "[effects][effects-resources-transforms]") {
  Effects::EffectRendererTable renderers{};
  CHECK(Effects::SetEffectRenderer(renderers, kFirstBehavior, 7));
  CHECK(renderers[7] == Effects::RendererEntry{kFirstBehavior});
  CHECK_FALSE(Effects::SetEffectRenderer(renderers, kFirstBehavior, 8));
  CHECK_FALSE(Effects::SetEffectRenderer(renderers, kFirstBehavior, -1));

  FakePluginHost host;
  host.present = {true, false, true, true};
  const auto sweep = Effects::InvokeAllPluginUpdates(host);
  CHECK(sweep.updated == 3);
  CHECK(sweep.result == 30);
  CHECK(host.calls == std::vector<std::size_t>{0, 2, 3});
}

namespace {
// The extracted data, with its conversions current, opened as the game does,
// and its converted effect packages.
class ExtractedEffectData {
 public:
  ExtractedEffectData() {
    if (!Content::DataStore::OpenShared("Native/data")) {
      SKIP("Extracted Native/data is unavailable");
    }
    store_ = Content::DataStore::Get();
    REQUIRE(store_ != nullptr);
    const auto required = store_->RequireConversions();
    INFO((required ? std::string{} : required.error()));
    REQUIRE(required.has_value());
    auto catalog = Content::LoadEffectPackages(*store_);
    INFO((catalog ? std::string{} : catalog.error()));
    packages_ = std::move(Required(catalog));
    REQUIRE(packages_ != nullptr);
  }

  [[nodiscard]] const Content::DataStore& Store() const { return *store_; }
  [[nodiscard]] std::span<const Content::EffectDocument> Documents() const {
    if (packages_ == nullptr) return {};
    return packages_->Effects();
  }

 private:
  Content::DataStore::ScopedOverride restore_;
  const Content::DataStore* store_ = nullptr;
  Content::SharedEffectPackages packages_;
};

// The FBT file `image` was converted from (EFFECT/ENNN_K.FBT for
// image.effect.ennn_k), as its little-endian words.
std::vector<std::uint16_t> ExtractedPageWords(const ExtractedEffectData& data,
                                              std::string_view image) {
  constexpr std::string_view kPrefix = "image.effect.";
  REQUIRE(image.starts_with(kPrefix));
  std::string path{"EFFECT/"};
  for (const char c : image.substr(kPrefix.size())) {
    path.push_back(
        static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
  }
  path.append(".FBT");
  INFO(path);
  const auto* entry = data.Store().Find(path);
  REQUIRE(entry != nullptr);
  auto bytes = data.Store().ReadAll(*entry);
  REQUIRE(bytes.has_value());
  std::vector<std::uint16_t> words(bytes->size() / 2);
  for (std::size_t i = 0; i < words.size(); ++i) {
    words[i] = static_cast<std::uint16_t>((*bytes)[2 * i] |
                                          ((*bytes)[(2 * i) + 1] << 8U));
  }
  return words;
}

// Loads `texture`'s palette or page from its converted image into `host`.
void LoadExtractedAsset(const ExtractedEffectData& data,
                        const Effects::TextureAsset& texture,
                        FakeResourceHost& host) {
  INFO(texture.image);
  if (texture.is_clut) {
    auto palette = Effects::LoadLiveEffectPalette(texture.image);
    INFO((palette ? std::string{} : palette.error()));
    REQUIRE(palette.has_value());
    if (palette) host.palette = std::move(*palette);
    return;
  }
  auto page = Effects::LoadLiveEffectTexture(texture.image);
  INFO((page ? std::string{} : page.error()));
  REQUIRE(page.has_value());
  if (!page) return;
  // The converted image packs back to the FBT's bytes.
  CHECK(Content::PackedWords(*page) == ExtractedPageWords(data, texture.image));
  host.texture = std::move(*page);
}

// Checks `host` received `package`'s palette in its CLUT row and whole pages.
void CheckTextureUploads(const FakeResourceHost& host,
                         const Content::EffectPackage& package) {
  const auto& binding = package.texture_binding;
  CHECK(host.palette_uploads.size() == (binding.palette ? 1U : 0U));
  if (binding.palette && !host.palette_uploads.empty()) {
    CHECK(host.palette_uploads[0].first.y ==
          Effects::kEffectClutFirstRow + binding.palette->slot);
  }
  CHECK(std::ranges::all_of(host.uploads, [](const auto& upload) {
    return upload.second.size() == std::size_t{64} * 256;
  }));
}

// Loads `package`'s textures through the loader, its host loading each
// palette and page from the converted images; the pages it uploaded.
std::size_t LoadExtractedTextures(const ExtractedEffectData& data,
                                  const Content::EffectPackage& package) {
  Effects::EffectResourceState state{};
  REQUIRE(Effects::ConfigureTextureLoads(state, &package) ==
          Configuration::kNone);
  FakeResourceHost host;
  for (std::int32_t asset = 0; asset < state.textures.asset_count; ++asset) {
    LoadExtractedAsset(
        data, state.textures.assets[static_cast<std::size_t>(asset)], host);
    REQUIRE(Effects::UpdateEffectTextureLoading(state, host).refusal ==
            Effects::ResourceRefusal::kNone);
  }
  CheckTextureUploads(host, package);
  return host.uploads.size();
}
}  // namespace

TEST_CASE("Effect packages load every extracted palette and page",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  std::size_t pages = 0;
  std::size_t palettes = 0;
  for (const Content::EffectDocument& effect : data.Documents()) {
    INFO(effect.id);
    pages += LoadExtractedTextures(data, effect.package);
    palettes += effect.package.texture_binding.palette ? 1 : 0;
  }
  CHECK(palettes > 0);
  // Every FBT on the disc.
  CHECK(pages == 755);
}

TEST_CASE("Every extracted effect package configures without a refusal",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  std::size_t configured = 0;
  for (const Content::EffectDocument& effect : data.Documents()) {
    INFO(effect.id);
    const Content::EffectPackage& package = effect.package;
    Effects::EffectResourceState state{};
    Effects::EffectRendererTable renderers{};
    FakeLifecycleHost host;
    const auto configuration =
        Effects::ConfigureEffectResources(state, renderers, &package, host);
    CHECK(configuration.textures == Configuration::kNone);
    CHECK(configuration.plugins == Configuration::kNone);
    const auto& binding = package.texture_binding;
    CHECK(state.textures.asset_count ==
          static_cast<std::int32_t>(binding.pages.size() +
                                    (binding.palette ? 1U : 0U)));
    REQUIRE(package.behaviors.size() <= renderers.size());
    CHECK(state.plugin_entry_count ==
          static_cast<std::int32_t>(package.behaviors.size()));
    for (std::size_t slot = 0; slot < package.behaviors.size(); ++slot) {
      const auto& behavior = package.behaviors[slot];
      CHECK(renderers.at(slot) ==
            Effects::RendererEntry{behavior ? std::string_view{*behavior}
                                            : std::string_view{}});
    }
    ++configured;
  }
  CHECK(configured == 290);
}

namespace {
// The legacy package's blocks: a word holding the block's bytes, header
// included, with its type above; type 0 ends the package.
constexpr std::size_t kBlockHeaderBytes = 4;
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::uint32_t kTransformBlockType = 10;
constexpr std::size_t kByteBits = 8;

// A block-10 record's fields by byte offset, as the retired
// LiveTransformDefinition laid them out.
constexpr std::size_t kTransformRecordBytes = 0x38;
constexpr std::size_t kRecordFlags = 0x00;
constexpr std::size_t kRecordAttachActor = 0x02;
constexpr std::size_t kRecordAttachBone = 0x03;
constexpr std::size_t kRecordTranslationCurve = 0x04;
constexpr std::size_t kRecordCurve = 0x05;
constexpr std::size_t kRecordRotationCurve = 0x06;
constexpr std::size_t kRecordScaleCurve = 0x07;
constexpr std::size_t kRecordRotationX = 0x08;
constexpr std::size_t kRecordMode = 0x0A;
constexpr std::size_t kRecordRotationY = 0x0C;
constexpr std::size_t kRecordLimit = 0x0E;
// The radius in the low nibble, its jitter in the high one.
constexpr std::size_t kRecordRadius = 0x0F;
constexpr std::size_t kRecordRotationZ = 0x10;
constexpr std::size_t kRecordShape = 0x12;
constexpr std::size_t kRecordRotationRange = 0x14;
constexpr std::size_t kRecordTranslationRange = 0x20;
constexpr std::size_t kRecordScaleRange = 0x2C;
// A range axis: its start halfword, then its end.
constexpr std::size_t kRecordAxisBytes = 4;
constexpr std::size_t kRecordAxisEnd = 2;
constexpr unsigned kNibbleBits = 4;
constexpr std::uint8_t kNibbleMask = 0xF;

using TransformRecord = std::span<const std::byte, kTransformRecordBytes>;

std::uint32_t LittleEndianAt(std::span<const std::byte> bytes, std::size_t at,
                             std::size_t width) {
  std::uint32_t value = 0;
  for (std::size_t i = 0; i < width; ++i) {
    value |= std::to_integer<std::uint32_t>(bytes[at + i]) << (kByteBits * i);
  }
  return value;
}

std::uint8_t RecordByte(TransformRecord record, std::size_t at) {
  return std::to_integer<std::uint8_t>(record[at]);
}

std::uint16_t RecordHalfword(TransformRecord record, std::size_t at) {
  return static_cast<std::uint16_t>(
      LittleEndianAt(record, at, sizeof(std::uint16_t)));
}

std::array<Math::ScalarSpan, Math::kMatrixOrder> RecordRanges(
    TransformRecord record, std::size_t at) {
  std::array<Math::ScalarSpan, Math::kMatrixOrder> ranges{};
  for (std::size_t axis = 0; axis < ranges.size(); ++axis) {
    const std::size_t start = at + (axis * kRecordAxisBytes);
    ranges.at(axis) = {
        .start = std::bit_cast<std::int16_t>(RecordHalfword(record, start)),
        .end = std::bit_cast<std::int16_t>(
            RecordHalfword(record, start + kRecordAxisEnd))};
  }
  return ranges;
}

// The definition a block-10 record held.
Effects::TransformDefinition LegacyDefinition(TransformRecord record) {
  const std::uint8_t radius = RecordByte(record, kRecordRadius);
  return {.flags = RecordHalfword(record, kRecordFlags),
          .attach_actor = RecordByte(record, kRecordAttachActor),
          .attach_bone = RecordByte(record, kRecordAttachBone),
          .translation_curve = RecordByte(record, kRecordTranslationCurve),
          .curve = RecordByte(record, kRecordCurve),
          .rotation_curve = RecordByte(record, kRecordRotationCurve),
          .scale_curve = RecordByte(record, kRecordScaleCurve),
          .rotation_x = RecordHalfword(record, kRecordRotationX),
          .mode = RecordHalfword(record, kRecordMode),
          .rotation_y = RecordHalfword(record, kRecordRotationY),
          .limit = RecordByte(record, kRecordLimit),
          .radius = static_cast<std::uint8_t>(radius & kNibbleMask),
          .radius_jitter = static_cast<std::uint8_t>(radius >> kNibbleBits),
          .rotation_z = RecordHalfword(record, kRecordRotationZ),
          .shape = RecordHalfword(record, kRecordShape),
          .rotation_range = RecordRanges(record, kRecordRotationRange),
          .translation_range = RecordRanges(record, kRecordTranslationRange),
          .scale_range = RecordRanges(record, kRecordScaleRange)};
}

// Block 10's payload in an encoded package; empty when it has none.
std::span<const std::byte> TransformBlock(std::span<const std::byte> package) {
  std::size_t at = 0;
  while (at + kBlockHeaderBytes <= package.size()) {
    const std::uint32_t header = LittleEndianAt(package, at, kBlockHeaderBytes);
    const std::size_t size = header & kBlockSizeMask;
    const std::uint32_t type = header >> kBlockTypeShift;
    if (type == 0 || size < kBlockHeaderBytes || size > package.size() - at) {
      break;
    }
    if (type == kTransformBlockType) {
      return package.subspan(at + kBlockHeaderBytes, size - kBlockHeaderBytes);
    }
    at += size;
  }
  return {};
}

// The canonical encoding of `effect`, its audio stream empty.
std::vector<std::byte> LegacyBytes(const VS::Content::EffectDocument& effect) {
  const VS::Content::EffectStreamBytes no_stream = [](std::string_view /*id*/)
      -> std::expected<std::vector<std::byte>, std::string> {
    return std::vector<std::byte>{};
  };
  const auto* store = VS::Content::DataStore::Get();
  if (!store) FAIL("missing effect data");
  auto encoded = VS::Content::EncodeEffectPackage(
      effect.package, nullptr, no_stream, effect.id,
      VS::Content::DirectoryFileReader(store->Root()));
  INFO((encoded ? std::string{} : encoded.error()));
  return std::move(Required(encoded));
}

// Checks each of `effect`'s transforms against its encoded record; how many.
std::size_t CheckLegacyTransforms(const VS::Content::EffectDocument& effect) {
  if (!effect.package.transforms) return 0;
  const std::vector<VS::Content::EffectTransform>& transforms =
      *effect.package.transforms;
  const std::vector<std::byte> bytes = LegacyBytes(effect);
  const std::span<const std::byte> block = TransformBlock(bytes);
  REQUIRE(block.size() == transforms.size() * kTransformRecordBytes);
  for (std::size_t i = 0; i < transforms.size(); ++i) {
    CAPTURE(i);
    const TransformRecord record =
        block.subspan(i * kTransformRecordBytes).first<kTransformRecordBytes>();
    CHECK(Effects::TransformDefinitionOf(transforms[i]) ==
          LegacyDefinition(record));
  }
  return transforms.size();
}
}  // namespace

// The runtime's definitions from the typed transforms are the records the
// legacy encoder lays out in block 10, field by field.
TEST_CASE("Converted effect transforms bind as their block-10 records",
          "[effects][effects-resources-transforms][extract]") {
  const ExtractedEffectData data;
  std::size_t checked = 0;
  for (const VS::Content::EffectDocument& effect : data.Documents()) {
    INFO(effect.id);
    checked += CheckLegacyTransforms(effect);
  }
  CHECK(checked > 0);
}

TEST_CASE("Effect palette rows follow the configured CLUT's slot",
          "[effects][effects-resources-transforms][effect-palette]") {
  const auto rows = [](std::int32_t count, std::uint16_t slot, bool is_clut) {
    Effects::TextureLoadList textures{.asset_count = count};
    textures.assets[0] = {.image = {}, .slot = slot, .is_clut = is_clut};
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
  const VS::test_support::FrameViewProbe independent;
  Effects::LiveInitializeTransformStates(nullptr);
  Effects::LiveUpdateEffectTransforms(nullptr);
  independent.Check();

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
// The running colour-curve instruction: definition 2 with red 45, green 51
// and blue 38.
VS::Effects::LiveEffectScript ColorCurveScript() {
  const auto* spec = VS::Content::FindEffectOpcode("set_particle_color_curves");
  REQUIRE(spec != nullptr);
  if (spec == nullptr) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return {VS::Content::EffectInstruction{.opcode = spec->opcode,
                                         .operands = {2, 45, 51, 38}}};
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
  PresetScope() = default;
  PresetScope(const PresetScope&) = delete;
  PresetScope& operator=(const PresetScope&) = delete;
  PresetScope(PresetScope&&) = delete;
  PresetScope& operator=(PresetScope&&) = delete;
  ~PresetScope() {
    VS::Effects::pairedParticleColorPresets[0] = paired_;
    VS::Effects::particleColorPresetTable[0] = table_;
  }

 private:
  VS::Effects::PairedColorPreset paired_ =
      VS::Effects::pairedParticleColorPresets[0];
  VS::Effects::ColorPresetTable table_ =
      VS::Effects::particleColorPresetTable[0];
};
}  // namespace

TEST_CASE("Live effect script vertical offsets move the package's transforms",
          "[effect-script]") {
  LivePackageScope scope;
  VS::Effects::actionPackage.transform_count = 2;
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
  VS::Effects::actionPackage.transform_count = 40;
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
  std::array<VS::Effects::LiveParticleDefinition, 3> definitions{};
  VS::Effects::actionPackage.particle_definitions = definitions;
  const VS::Effects::LiveEffectScript script = ColorCurveScript();
  VS::Effects::LiveEffectInstance instance{};
  instance.script = &script;
  // While an opcode runs, the index is already past it.
  instance.script_index = 1;
  CHECK(Effects::LiveSetParticleColorCurvesFromScript(&instance) == 1);
  CHECK(instance.script_index == 1);
  CHECK(CurvesOf(definitions[2]) == Rgb{45, 51, 38});
  CHECK(CurvesOf(definitions[1]) == Rgb{});
}

TEST_CASE(
    "Live effect script colour curves end on definitions past the "
    "package",
    "[effect-script]") {
  LivePackageScope scope;
  std::array<VS::Effects::LiveParticleDefinition, 2> definitions{};
  VS::Effects::actionPackage.particle_definitions = definitions;
  const VS::Effects::LiveEffectScript script = ColorCurveScript();
  VS::Effects::LiveEffectInstance instance{};
  instance.script = &script;
  instance.script_index = 1;
  CHECK(Effects::LiveSetParticleColorCurvesFromScript(&instance) == 2);
  CHECK(instance.script_index == 1);
  CHECK(std::ranges::all_of(definitions, [](const auto& definition) {
    return CurvesOf(definition) == Rgb{};
  }));
}

namespace {
using VS::Content::EffectStyles;

struct StyleScope {
  EffectStyles previous{Effects::trailAdditiveColors, Effects::trailColors,
                        Effects::actionVariantValues,
                        Effects::pairedParticleColorPresets,
                        Effects::particleColorPresetTable};
  std::uint8_t variant = Effects::actionVariant;
  ~StyleScope() {
    Effects::actionVariant = variant;
    Effects::BindLiveEffectStyles(previous);
  }
};

void CheckStyleSource(const EffectStyles& styles) {
  const auto image =
      VS::test_support::ReadTestFile("Native\\data\\disc\\BATTLE\\BATTLE.PRG");
  const auto bytes = std::as_bytes(std::span(image));
  auto encoded = VS::Extract::EncodeEffectStyles(styles);
  if (!encoded) FAIL(encoded.error());
  const auto result = std::span(*encoded);
  REQUIRE(result.size() ==
          VS::Extract::kTrailBytes + VS::Extract::kScriptStyleBytes);
  REQUIRE(bytes.size() >=
          VS::Extract::kScriptStyleOffset + VS::Extract::kScriptStyleBytes);
  CHECK(std::ranges::equal(
      result.first(VS::Extract::kTrailBytes),
      bytes.subspan(VS::Extract::kTrailOffset, VS::Extract::kTrailBytes)));
  CHECK(std::ranges::equal(result.subspan(VS::Extract::kTrailBytes),
                           bytes.subspan(VS::Extract::kScriptStyleOffset,
                                         VS::Extract::kScriptStyleBytes)));
}

EffectStyles EditedStyles() {
  const auto path =
      std::filesystem::path("Native\\data") / VS::Content::kEffectStylesPath;
  if (!std::filesystem::exists(path)) SKIP("Extracted styles unavailable");
  const auto text = VS::test_support::ReadTestFile(path);
  const auto data = std::as_bytes(std::span(text));
  auto original = VS::Content::ParseEffectStyles(data, "stock");
  CheckStyleSource(Required(original));
  auto parsed = VS::Content::ParseJsonText(data, "styles");
  auto& json = Required(parsed);
  for (auto slot : {5, 7, 1, 3, 2}) {
    json.at("additive_trail").at(slot).at("red") = 73;
  }
  for (auto slot : {5, 3, 1, 2, 6}) {
    json.at("distortion_trail").at(slot).at("blue") = 89;
  }
  json.at("register_by_action_variant") = {17, 18, 19, 20};
  auto& presets = json.at("particle_presets");
  for (const auto* affinity : {"water", "light", "earth", "air", "dark"}) {
    presets.at(affinity).at("paired").at(0).at("red_curve") = nullptr;
  }
  for (const auto* affinity : {"fire", "dark", "water", "physical", "light"}) {
    presets.at(affinity).at("assignments").at(0).at("definition") = 300;
  }
  const auto edited = VS::Content::FormatJsonText(json);
  auto styles = VS::Content::ParseEffectStyles(std::as_bytes(std::span(edited)),
                                               "edited");
  return Required(styles);
}

void CheckTrailEdits() {
  const Effects::TrailPalettes palettes{Effects::trailAdditiveColors,
                                        Effects::trailColors};
  for (auto slot : {5, 7, 1, 3, 2}) {
    auto tint = Effects::TrailPaletteColor(
        palettes, Effects::TrailPalette::kAdditive, slot);
    CHECK(Required(tint).r == 73);
  }
  for (auto slot : {5, 3, 1, 2, 6}) {
    auto tint = Effects::TrailPaletteColor(
        palettes, Effects::TrailPalette::kDistortion, slot);
    CHECK(Required(tint).b == 89);
  }
}

void CheckStyleOpcodes(const EffectStyles& styles) {
  LivePackageScope package;
  std::vector<Effects::LiveParticleDefinition> definitions(301);
  Effects::actionPackage.particle_definitions = definitions;
  Effects::LiveEffectInstance instance{};
  for (auto variant : {3, 2, 1, 0}) {
    Effects::actionVariant = static_cast<std::uint8_t>(variant);
    CHECK(Effects::LiveLoadActionVariantRegister(&instance) == 1);
    CHECK(instance.registers[Effects::kActionVariantRegister] == 17 + variant);
  }
  for (auto preset : {4, 5, 3, 1, 6}) {
    instance.context.target.color_preset = static_cast<std::uint16_t>(preset);
    definitions[0].r_curve = 42;
    CHECK(Effects::LiveApplyPairedParticleColorPreset(&instance) == 1);
    CHECK(definitions[0].r_curve == 0);
  }
  for (auto preset : {2, 6, 4, 0, 5}) {
    instance.context.target.color_preset = static_cast<std::uint16_t>(preset);
    definitions[300].r_curve = 0;
    CHECK(Effects::LiveApplyParticleColorPresetTable(&instance) == 1);
    CHECK(definitions[300].r_curve ==
          styles.tables.at(preset).front().curves.red);
  }
}
}  // namespace

TEST_CASE(
    "Shared battle styles round trip and drive native trails and script "
    "presets",
    "[effect-styles][extract]") {
  const StyleScope restore;
  const auto styles = EditedStyles();
  CHECK_FALSE(VS::Extract::EncodeEffectStyles(styles));
  Effects::BindLiveEffectStyles(styles);
  CheckTrailEdits();
  CheckStyleOpcodes(styles);
}

TEST_CASE("Live effect script presets read the module's preset tables",
          "[effect-script]") {
  LivePackageScope scope;
  const PresetScope presets;
  std::array<VS::Effects::LiveParticleDefinition, 3> definitions{};
  VS::Effects::actionPackage.particle_definitions = definitions;
  VS::Effects::pairedParticleColorPresets[0] = {{{1, 2, 3}, {4, 5, 6}}};
  VS::Effects::LiveEffectInstance instance{};
  CHECK(Effects::LiveApplyPairedParticleColorPreset(&instance) == 1);
  CHECK(CurvesOf(definitions[0]) == Rgb{1, 2, 3});
  CHECK(CurvesOf(definitions[1]) == Rgb{4, 5, 6});

  VS::Effects::particleColorPresetTable[0].fill({{7, 8, 9}, 2});
  CHECK(Effects::LiveApplyParticleColorPresetTable(&instance) == 1);
  CHECK(CurvesOf(definitions[2]) == Rgb{7, 8, 9});
  instance.context.target.color_preset = Effects::kParticleColorPresets;
  CHECK(Effects::LiveApplyParticleColorPresetTable(&instance) == 2);
}
