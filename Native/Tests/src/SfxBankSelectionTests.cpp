#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/Control/SoundControl.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/MixControlLive.hpp"
#include "Audio/Mixer/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Playback/SoundPlayback.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundControlLive.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundEffectPrograms.hpp"
#include "Audio/SoundEffectProgramsLive.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/SoundPlayback.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Audio/SoundState.hpp"
#include "Core/Gte.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"
#include "TestSupport/LiveGteState.hpp"

namespace {
namespace Core = VS::Core;
namespace Memory = VS::Core::Memory;

struct TaggedSfxBank {
  std::uint32_t count = 2;
  std::array<std::uint32_t, 2> offsets{};
  VS::Audio::SfxProgramHeader program{};
  VS::Audio::SfxProgramHeader second_program{};

  TaggedSfxBank() {
    offsets = {offsetof(TaggedSfxBank, program),
               offsetof(TaggedSfxBank, second_program)};
    // No AKAO magic: test offset/tag routing without starting mixer voices.
    program.flags = 0x80;
  }
};

struct SfxSelectionFixture {
  VS::Audio::SoundState saved = VS::Audio::soundState;
  VS::Audio::LegacyCommandArguments saved_arguments =
      VS::Audio::Driver::commandArguments;
  VS::Audio::CommandParams saved_params = VS::Audio::Mixer::commandParams;
  VS::Audio::VoiceScheduler saved_scheduler = VS::Audio::Mixer::voiceScheduler;
  VS::Audio::DriverFlags saved_flags = VS::Audio::Driver::controlLatches;
  std::array<VS::Audio::SeqChannel, 2> saved_voices{
      VS::Audio::SoundEffects::channels[0],
      VS::Audio::SoundEffects::channels[1]};
  std::array<VS::Audio::CommandHandler, 4> saved_handlers{
      VS::Audio::Mixer::kCommandHandlers[0x21],
      VS::Audio::Mixer::kCommandHandlers[0xA1],
      VS::Audio::Mixer::kCommandHandlers[0xA3],
      VS::Audio::Mixer::kCommandHandlers[0xA5]};
  int saved_channel = VS::Audio::nextSfxChannelGroupFF000;
  int saved_room_channel = VS::Audio::nextSfxChannelGroupF00000;
  Core::LogObserver observer = Core::SetLogObserver({});
  std::vector<Core::LogLevel> levels;
  std::vector<std::string> messages;
  // SFX banks live in game heap blocks, the sequence memory whose programs
  // the playback rules read (SeqRecordsLive.hpp LiveProgramRegion).
  alignas(Memory::kHeapUnitBytes) std::array<std::byte, 512> arena{};
  Memory::ScopedLiveGameHeap heap{arena};
  TaggedSfxBank& bank = *new (HeapBankBlock()) TaggedSfxBank{};

  static void* HeapBankBlock() {
    void* const block = Memory::AllocateLiveFromLowEnd(sizeof(TaggedSfxBank));
    REQUIRE(block != nullptr);
    return block;
  }

  // A one-entry blob (func_8001733C) in a heap block: entry 0 at byte 0x20
  // starts one program at byte 0x24 on bank selector 5.
  static std::byte* HeapBlob() {
    namespace Effects = VS::Audio::SoundEffects;
    constexpr std::size_t kBytes = 0x40;
    auto* const blob =
        static_cast<std::byte*>(Memory::AllocateLiveFromLowEnd(kBytes));
    REQUIRE(blob != nullptr);
    std::fill_n(blob, kBytes, std::byte{0});
    const auto put = [blob](std::size_t at, auto value) {
      std::memcpy(blob + at, &value, sizeof value);
    };
    put(Effects::kBlobCountWord * sizeof(std::uint32_t), std::uint32_t{1});
    put(Effects::kBlobSelectorWord * sizeof(std::uint32_t), std::uint32_t{5});
    put(Effects::kBlobOffsetsStart, std::uint32_t{0});
    put(Effects::kBlobEntriesStart, std::uint16_t{0});
    put(Effects::kBlobEntriesStart + sizeof(std::uint16_t),
        Effects::kNoProgram);
    return blob;
  }

  SfxSelectionFixture() {
    VS::Audio::soundState = {};
    VS::Audio::Driver::commandArguments = {};
    VS::Audio::Mixer::commandParams = {};
    VS::Audio::Mixer::voiceScheduler = {};
    VS::Audio::SoundEffects::channels[0] = {};
    VS::Audio::SoundEffects::channels[1] = {};
    VS::Audio::Mixer::kCommandHandlers[0x21] =
        VS::Audio::SoundEffects::LiveStopPrograms;
    VS::Audio::Mixer::kCommandHandlers[0xA1] =
        VS::Audio::SoundEffects::LiveFadeProgramVolume;
    VS::Audio::Mixer::kCommandHandlers[0xA3] =
        VS::Audio::SoundEffects::LiveFadeProgramPan;
    VS::Audio::Mixer::kCommandHandlers[0xA5] =
        VS::Audio::Mixer::LiveSlideSoundEffectPitchScale;
    VS::Audio::nextSfxChannelGroupFF000 = 0x1000;
    VS::Audio::nextSfxChannelGroupF00000 = 0x100000;
    Core::SetLogLevel(Core::LogLevel::Trace);
    Core::SetLogChannels("*");
    Core::SetLogObserver([this](const Core::LogRecord& record) {
      if (record.channel != "audio.sfx") return;
      levels.push_back(record.level);
      messages.emplace_back(record.message);
    });
  }

  ~SfxSelectionFixture() {
    VS::Audio::soundState = saved;
    VS::Audio::Driver::commandArguments = saved_arguments;
    VS::Audio::Mixer::commandParams = saved_params;
    VS::Audio::Mixer::voiceScheduler = saved_scheduler;
    VS::Audio::Driver::controlLatches = saved_flags;
    VS::Audio::SoundEffects::channels[0] = saved_voices[0];
    VS::Audio::SoundEffects::channels[1] = saved_voices[1];
    VS::Audio::Mixer::kCommandHandlers[0x21] = saved_handlers[0];
    VS::Audio::Mixer::kCommandHandlers[0xA1] = saved_handlers[1];
    VS::Audio::Mixer::kCommandHandlers[0xA3] = saved_handlers[2];
    VS::Audio::Mixer::kCommandHandlers[0xA5] = saved_handlers[3];
    VS::Audio::nextSfxChannelGroupFF000 = saved_channel;
    VS::Audio::nextSfxChannelGroupF00000 = saved_room_channel;
    Core::SetLogObserver(std::move(observer));
    Core::SetLogLevel(Core::LogLevel::Info);
    Core::SetLogChannels("*");
  }

  std::intptr_t SelectProgram() {
    VS::Audio::soundState.current_sfx_bank = 1;
    VS::Audio::soundState.sfx_bank_data[0] = &bank;
    return reinterpret_cast<std::intptr_t>(&bank.second_program);
  }

  void ActivateDistinctHighAddresses(std::intptr_t program) {
    VS::Audio::Mixer::voiceScheduler.active_voices = 0x3000;
    VS::Audio::SoundEffects::channels[0].effect_id = program;
    VS::Audio::SoundEffects::channels[1].effect_id =
        program + (std::intptr_t{1} << 32);
    for (unsigned index = 0; index < 2; ++index) {
      VS::Audio::SoundEffects::channels[index].update_flags = 0x100000;
    }
  }
};

void CheckFadeLengths(const VS::Audio::SeqChannel& channel, int operation,
                      int duration) {
  CHECK(channel.effect_volume_slide_length == (operation == 0 ? duration : 0));
  CHECK(channel.effect_pan_slide_length == (operation == 1 ? duration : 0));
  CHECK(channel.effect_pitch_scale_slide_length ==
        (operation == 2 ? duration : 0));
}

namespace Gte = VS::Core::Gte;

struct WorldSfxFixture {
  SfxSelectionFixture sound;
  Gte::MATRIX saved_view = VS::Render::FrameScratchpad().view_matrix;
  Core::Math::PerspectiveProjection saved_projection =
      VS::Render::LiveFrameProjection();
  VS::Audio::CommandHandler saved_handler =
      VS::Audio::Mixer::kCommandHandlers[0x24];

  WorldSfxFixture() {
    sound.bank.program.reserved0 = VS::Audio::Playback::kAkaoMagic;
    sound.bank.program.flags = 0;
    VS::Audio::soundState.current_sfx_bank = 1;
    VS::Audio::soundState.sfx_bank_data[0] = &sound.bank;
    VS::Audio::Mixer::kCommandHandlers[0x24] = [](VS::Audio::CommandParams*) {};
    Gte::Reset();
    VS::test_support::SetScreenOffset(160, 120);
    VS::Render::FrameScratchpad().view_matrix = {
        {{0, 0, 4096}, {0, 4096, 0}, {-4096, 0, 0}}, {100, -55, 0}};
  }

  ~WorldSfxFixture() {
    VS::Audio::Mixer::kCommandHandlers[0x24] = saved_handler;
    VS::Render::FrameScratchpad().view_matrix = saved_view;
    Gte::Reset();
    VS::test_support::SetProjection(saved_projection);
  }
  WorldSfxFixture(const WorldSfxFixture&) = delete;
  WorldSfxFixture& operator=(const WorldSfxFixture&) = delete;
  WorldSfxFixture(WorldSfxFixture&&) = delete;
  WorldSfxFixture& operator=(WorldSfxFixture&&) = delete;

  VS::Audio::SfxMix Play(Gte::SVECTOR point) {
    auto& arguments = VS::Audio::Driver::commandArguments;
    arguments.param3 = -1;
    arguments.param4 = -1;
    VS::Audio::LivePlayWorldSfx(VS::Audio::kSfxBankEffectTags, 0, &point);
    return {.pan = arguments.param3, .volume = arguments.param4};
  }
};

VS::Audio::SfxMix ReferenceWorldMix(Gte::SVECTOR point) {
  const auto& view = VS::Render::FrameScratchpad().view_matrix;
  Gte::SetRotMatrix(&view);
  Gte::SetTransMatrix(&view);
  Gte::Word screen = 0;
  Gte::Word interpolation = 0;
  Gte::Word flags = 0;
  const auto depth = Gte::RotTransPers(&point, &screen, &interpolation, &flags);
  return VS::Audio::SfxPanAndVolume({.screen_xy = screen, .depth = depth});
}
}  // namespace

TEST_CASE("World SFX preserve frame projection mixes without register writes",
          "[audio][sfx-selection][sfx-explicit-projection]") {
  WorldSfxFixture fixture;
  const auto distance = GENERATE(0L, 256L, 65535L);
  const auto translation = GENERATE(-16L, 800L, 32767L, 2147483647L);
  const auto point = GENERATE(Gte::SVECTOR{12, -30, 70, 0},
                              Gte::SVECTOR{-32768, 32767, 32767, 0});
  VS::test_support::SetProjectionDistance(distance);
  VS::Render::FrameScratchpad().view_matrix.t[2] = translation;
  const auto expected = ReferenceWorldMix(point);
  const auto projection = VS::Render::LiveFrameProjection();
  const Gte::MATRIX unrelated{{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                              {27, 13, 400}};
  Gte::SetRotMatrix(&unrelated);
  Gte::SetTransMatrix(&unrelated);
  Gte::SVECTOR probe{3, 5, 7, 0};
  Gte::Word screen = 0;
  Gte::Word interpolation = 0;
  Gte::Word flags = 0;
  Gte::RotTransPers(&probe, &screen, &interpolation, &flags);
  const auto actual = fixture.Play(point);
  CHECK(actual == (expected.volume > 0
                       ? expected
                       : VS::Audio::SfxMix{.pan = -1, .volume = -1}));
  Gte::Word retained_screen = 0;
  Gte::StoreSxy2(&retained_screen);
  CHECK(retained_screen == screen);
  Gte::VECTOR retained{};
  const Core::Math::Vec3 expected_vector{30, 18, 407};
  Gte::StoreLvnl(&retained);
  CHECK(Core::Math::VectorOf(retained) == expected_vector);
  Gte::RotTrans(&probe, &retained, &flags);
  CHECK(Core::Math::VectorOf(retained) == expected_vector);
  CHECK(VS::Render::LiveFrameProjection() == projection);
  CHECK(fixture.sound.messages.empty());
}

TEST_CASE("World SFX recapture camera changes between requests",
          "[audio][sfx-selection][sfx-explicit-projection]") {
  WorldSfxFixture fixture;
  const Gte::SVECTOR point{12, -30, 70, 0};
  VS::test_support::SetProjectionDistance(256);
  auto& view = VS::Render::FrameScratchpad().view_matrix;
  view.t[2] = 800;
  const auto first = fixture.Play(point);
  CHECK(first == ReferenceWorldMix(point));
  view.t[0] = -500;
  view.t[2] = 4096;
  VS::test_support::SetScreenOffset(-64, 120);
  const auto second = fixture.Play(point);
  CHECK(second == ReferenceWorldMix(point));
  CHECK(second != first);
  CHECK(fixture.sound.messages.empty());
}

TEST_CASE(
    "Selected private SFX banks retain serialized routing and channel rotation",
    "[audio][sfx-selection]") {
  for (unsigned slot = 1; slot <= 3; ++slot) {
    SfxSelectionFixture fixture;
    VS::Audio::soundState.current_sfx_bank = slot;
    VS::Audio::soundState.sfx_bank_data[slot - 1] = &fixture.bank;
    VS::Audio::LivePlaySfx(0xFF000, 0, 128, 127);
    CHECK(VS::Audio::nextSfxChannelGroupFF000 == 0x2000);
    CHECK(VS::Audio::soundState.current_sfx_bank == slot);
    CHECK(fixture.levels.empty());
  }
}

TEST_CASE("Banked SFX resolution preserves actual native program addresses",
          "[audio][sfx-selection][sfx-reference-width]") {
  SfxSelectionFixture fixture;
  const auto group = GENERATE(0xFF000, 0xF00000);
  const auto slot = GENERATE(1U, 2U, 3U);
  VS::Audio::soundState.current_sfx_bank = slot;
  VS::Audio::soundState.sfx_bank_data[slot - 1] = &fixture.bank;
  const auto expected = reinterpret_cast<std::uintptr_t>(&fixture.bank.program);
  REQUIRE(expected > std::numeric_limits<std::uint32_t>::max());
  CHECK(static_cast<std::uintptr_t>(
            VS::Audio::LiveResolveSfxProgram(group, 0)) == expected);
}

TEST_CASE("Banked stop selects the exact voice rather than its low32-bit alias",
          "[audio][sfx-selection][sfx-native-dispatch]") {
  SfxSelectionFixture fixture;
  const auto program = fixture.SelectProgram();
  fixture.ActivateDistinctHighAddresses(program);
  VS::Audio::LiveStopSfx(0xFF000, 1);
  CHECK(VS::Audio::Mixer::commandParams.param1 ==
        static_cast<std::uintptr_t>(program));
  CHECK((VS::Audio::SoundEffects::channels[0].update_flags & 0x200000) != 0);
  CHECK((VS::Audio::SoundEffects::channels[1].update_flags & 0x200000) == 0);
}

TEST_CASE("Banked fades retain the exact selector through the real mixer",
          "[audio][sfx-selection][sfx-native-dispatch]") {
  const auto operation = GENERATE(0, 1, 2);
  const std::array<void (*)(int, int, int, int), 3> fades{
      VS::Audio::LiveFadeSfxVolume, VS::Audio::LiveFadeSfxPan,
      VS::Audio::LiveFadeSfxPitch};
  SfxSelectionFixture fixture;
  const auto program = fixture.SelectProgram();
  fixture.ActivateDistinctHighAddresses(program);
  fades[operation](0xFF000, 1, 27, 17);
  CHECK(VS::Audio::Mixer::commandParams.param1 ==
        static_cast<std::uintptr_t>(program));
  CheckFadeLengths(VS::Audio::SoundEffects::channels[0], operation, 17);
  CheckFadeLengths(VS::Audio::SoundEffects::channels[1], -1, 0);
}

TEST_CASE("Banked channel queries preserve full program identity",
          "[audio][sfx-selection][sfx-native-dispatch]") {
  SfxSelectionFixture fixture;
  const auto program = fixture.SelectProgram();
  fixture.ActivateDistinctHighAddresses(program);
  VS::Audio::SoundEffects::channels[0].effect_tags = 0x1000;
  CHECK(VS::Audio::Playback::LiveSoundEffectIdForTag(0x1000) == program);
  std::array<std::intptr_t, 12> identities{};
  CHECK(VS::Audio::Control::LiveSoundEffectChannelIds(identities.data()) ==
        0x3000);
  CHECK(identities[0] == program);
  CHECK(identities[1] == program + (std::intptr_t{1} << 32));
}

TEST_CASE("Program release stops the blobs channels started on, not addresses",
          "[audio][sfx-selection][sfx-native-dispatch]") {
  SfxSelectionFixture fixture;
  const auto saved_channels = std::to_array(VS::Audio::SoundEffects::channels);
  const auto saved_owners = std::to_array(VS::Audio::Mixer::voiceOwners);
  std::byte* const blob = fixture.HeapBlob();
  const auto blob_address = reinterpret_cast<std::uintptr_t>(blob);
  // Channel 0 plays a shared effect; channel 1's word names the blob without
  // having started on it (#291: the kind decides, not the value).
  VS::Audio::Mixer::voiceScheduler.active_voices = 0x3000;
  VS::Audio::SoundEffects::channels[0].effect_id = 42;
  VS::Audio::SoundEffects::channels[1].effect_id = blob_address;
  VS::Audio::CommandParams params{};
  params.param1 = blob_address;
  VS::Audio::SoundEffects::LivePlayBlobPrograms(&params);
  constexpr std::uint32_t kStartedVoice = 0x1000U << 10;
  CHECK((VS::Audio::Mixer::voiceScheduler.active_voices & kStartedVoice) != 0);
  CHECK(VS::Audio::SoundEffects::channels[10].effect_id == blob_address);
  VS::Audio::Playback::LiveStopSoundEffects(-1, 0);
  CHECK((VS::Audio::Mixer::voiceScheduler.active_voices & kStartedVoice) == 0);
  CHECK((VS::Audio::Mixer::voiceScheduler.pending_key_off & kStartedVoice) !=
        0);
  CHECK((VS::Audio::Mixer::voiceScheduler.active_voices & 0x3000U) == 0x3000U);
  std::ranges::copy(saved_channels,
                    std::begin(VS::Audio::SoundEffects::channels));
  std::ranges::copy(saved_owners, std::begin(VS::Audio::Mixer::voiceOwners));
}

TEST_CASE("Rejected SFX bindings do not dispatch a built-in fallback",
          "[audio][sfx-invalid-selection][sfx-native-dispatch]") {
  SfxSelectionFixture fixture;
  const auto program = fixture.SelectProgram();
  VS::Audio::Driver::commandArguments.param1 = reinterpret_cast<void*>(program);
  const auto invalid = GENERATE(0, 1, 2, 3, 4);
  const auto operation = GENERATE(0, 1, 2, 3);
  if (invalid == 0) VS::Audio::soundState.current_sfx_bank = 0;
  if (invalid == 1) VS::Audio::soundState.current_sfx_bank = 4;
  if (invalid == 2) VS::Audio::soundState.sfx_bank_data[0] = nullptr;
  const int effect = invalid == 3 ? -1 : invalid == 4 ? 2 : 1;
  if (operation == 0) VS::Audio::LiveStopSfx(0xFF000, effect);
  if (operation == 1) VS::Audio::LiveFadeSfxVolume(0xFF000, effect, 27, 17);
  if (operation == 2) VS::Audio::LiveFadeSfxPan(0xFF000, effect, 27, 17);
  if (operation == 3) VS::Audio::LiveFadeSfxPitch(0xFF000, effect, 27, 17);
  CHECK(VS::Audio::Driver::commandArguments.param1 ==
        reinterpret_cast<void*>(program));
  REQUIRE(fixture.levels.size() == 1);
  CHECK(fixture.levels.front() == Core::LogLevel::Error);
}

TEST_CASE("Built-in and whole-group SFX stops keep their distinct selection",
          "[audio][sfx-selection][sfx-native-dispatch]") {
  SfxSelectionFixture fixture;
  fixture.ActivateDistinctHighAddresses(17);
  VS::Audio::SoundEffects::channels[0].effect_tags = 0x1000;
  VS::Audio::SoundEffects::channels[1].effect_tags = 2;
  SECTION("built-in identifier") { VS::Audio::LiveStopSfx(0x7E, 17); }
  SECTION("private tag group without a selected bank") {
    VS::Audio::LiveStopSfx(0xFF000, 0);
  }
  CHECK((VS::Audio::SoundEffects::channels[0].update_flags & 0x200000) != 0);
  CHECK((VS::Audio::SoundEffects::channels[1].update_flags & 0x200000) == 0);
  CHECK(fixture.levels.empty());
}

TEST_CASE(
    "Unselected private SFX do not index before the bank array or choose a "
    "fallback",
    "[audio][sfx-unselected]") {
  SfxSelectionFixture fixture;
  VS::Audio::soundState.sfx_bank_data[0] = &fixture.bank;
  VS::Audio::LivePlaySfx(0xFF000, 0, 128, 127);
  CHECK(VS::Audio::nextSfxChannelGroupFF000 == 0x1000);
  REQUIRE(fixture.levels.size() == 1);
  CHECK(fixture.levels.front() == Core::LogLevel::Warn);
  CHECK_FALSE(fixture.messages.front().empty());
}

TEST_CASE("Invalid private SFX selections surface errors before lookup",
          "[audio][sfx-invalid-selection]") {
  const auto slot = GENERATE(1U, 4U, std::numeric_limits<unsigned>::max());
  SfxSelectionFixture fixture;
  VS::Audio::soundState.current_sfx_bank = slot;
  VS::Audio::LivePlaySfx(0xFF000, 0, 128, 127);
  CHECK(VS::Audio::nextSfxChannelGroupFF000 == 0x1000);
  REQUIRE(fixture.levels.size() == 1);
  CHECK(fixture.levels.front() == Core::LogLevel::Error);
}

TEST_CASE("Room SFX bank absence and tagged routing remain explicit",
          "[audio][sfx-selection]") {
  SfxSelectionFixture fixture;
  SECTION("absent room bank never falls back to a private bank") {
    VS::Audio::soundState.sfx_bank_data[0] = &fixture.bank;
    VS::Audio::LivePlaySfx(0xF00000, 0, 128, 127);
    CHECK(VS::Audio::nextSfxChannelGroupF00000 == 0x100000);
    REQUIRE(fixture.levels.size() == 1);
    CHECK(fixture.levels.front() == Core::LogLevel::Warn);
  }
  SECTION("present room bank retains its distinct channel group") {
    VS::Audio::soundState.sfx_bank_data[2] = &fixture.bank;
    VS::Audio::LivePlaySfx(0xF00000, 0, 128, 127);
    CHECK(VS::Audio::nextSfxChannelGroupF00000 == 0x200000);
    CHECK(fixture.levels.empty());
  }
}

TEST_CASE("Negative banked SFX IDs are rejected before serialized offsets",
          "[audio][sfx-invalid-selection]") {
  SfxSelectionFixture fixture;
  VS::Audio::soundState.current_sfx_bank = 1;
  VS::Audio::soundState.sfx_bank_data[0] = &fixture.bank;
  VS::Audio::soundState.sfx_bank_data[2] = &fixture.bank;
  const auto category = GENERATE(0xFF000, 0xF00000);
  VS::Audio::LivePlaySfx(category, -1, 128, 127);
  REQUIRE(fixture.levels.size() == 1);
  CHECK(fixture.levels.front() == Core::LogLevel::Error);
  CHECK(VS::Audio::nextSfxChannelGroupFF000 == 0x1000);
  CHECK(VS::Audio::nextSfxChannelGroupF00000 == 0x100000);
}

namespace {
// The blob plays (command 0x24) a test dispatches, in order.
std::vector<VS::Audio::CommandParams>& BlobPlays() {
  static std::vector<VS::Audio::CommandParams> plays;
  return plays;
}

void CaptureBlobPlay(VS::Audio::CommandParams* params) {
  BlobPlays().push_back(*params);
}

std::uintptr_t AddressOf(const void* byte) {
  return reinterpret_cast<std::uintptr_t>(byte);
}

// Records the blob plays a test dispatches and restores the play handler and
// the sound bank channel cursor afterwards.
class CapturedBlobPlays {
 public:
  CapturedBlobPlays() {
    VS::Audio::Mixer::kCommandHandlers[0x24] = CaptureBlobPlay;
    VS::Audio::nextSfxChannelGroup200 = 0x200;
    BlobPlays().clear();
  }
  ~CapturedBlobPlays() {
    VS::Audio::Mixer::kCommandHandlers[0x24] = saved_play_;
    VS::Audio::nextSfxChannelGroup200 = saved_cursor_;
  }
  CapturedBlobPlays(const CapturedBlobPlays&) = delete;
  CapturedBlobPlays& operator=(const CapturedBlobPlays&) = delete;
  CapturedBlobPlays(CapturedBlobPlays&&) = delete;
  CapturedBlobPlays& operator=(CapturedBlobPlays&&) = delete;

 private:
  VS::Audio::CommandHandler saved_play_ =
      VS::Audio::Mixer::kCommandHandlers[0x24];
  int saved_cursor_ = VS::Audio::nextSfxChannelGroup200;
};

// The count and three offset words, then each effect's 16-byte AKAO header
// and programs.
constexpr std::size_t kFirstProgramBytes = 4;
constexpr std::size_t kSecondProgramBytes = 2;
constexpr std::size_t kFirstEffect = 16;
constexpr std::size_t kSecondEffect = kFirstEffect + 16 + kFirstProgramBytes;
constexpr std::size_t kBankBytes = kSecondEffect + 16 + kSecondProgramBytes;

std::unique_ptr<const VS::Audio::SoundEffectBank> TwoEffectBank() {
  constexpr std::array<std::byte, kFirstProgramBytes> kFirstPrograms{
      std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40}};
  constexpr std::array<std::byte, kSecondProgramBytes> kSecondPrograms{
      std::byte{0xA0}, std::byte{0xA1}};
  const std::array effects{
      VS::Audio::SoundBankEffect{
          .sample_bank = 200, .entries = 1, .programs = kFirstPrograms},
      VS::Audio::SoundBankEffect{
          .sample_bank = 201, .entries = 2, .programs = kSecondPrograms}};
  return VS::Audio::SoundEffectBank::Build(effects);
}

void CheckBlobPlay(const VS::Audio::CommandParams& play, std::uintptr_t program,
                   std::uint32_t pan, std::uint32_t volume) {
  CHECK(play.param1 == program);
  CHECK(play.param3 == pan);
  CHECK(play.param4 == volume);
}
}  // namespace

TEST_CASE("A native sound bank is sequence memory while it lives",
          "[audio][sfx-selection][sound-effect-bank]") {
  SfxSelectionFixture fixture;
  auto bank = TwoEffectBank();
  REQUIRE(bank != nullptr);
  if (bank == nullptr) {
    return;
  }
  const std::span<const std::byte> bytes = bank->Bytes();
  CHECK(bytes.size() == kBankBytes);
  const std::uintptr_t start = AddressOf(bytes.data());
  // The sequencer reads the bank's memory as one block.
  const auto region =
      VS::Audio::Seq::LiveProgramRegion(const_cast<std::uint8_t*>(
          reinterpret_cast<const std::uint8_t*>(bytes.data() + kSecondEffect)));
  REQUIRE(region.has_value());
  if (!region) {
    return;
  }
  CHECK(AddressOf(region->base) == start);
  CHECK(region->size == bytes.size());
  bank.reset();
  CHECK_FALSE(
      VS::Audio::Seq::LiveProgramRegion(reinterpret_cast<std::uint8_t*>(start))
          .has_value());
}

TEST_CASE("A native sound bank's effects play from its own memory",
          "[audio][sfx-selection][sound-effect-bank]") {
  SfxSelectionFixture fixture;
  const CapturedBlobPlays captured;
  const auto bank = TwoEffectBank();
  REQUIRE(bank != nullptr);
  if (bank == nullptr) {
    return;
  }
  const std::uintptr_t start = AddressOf(bank->Bytes().data());
  bank->PlayCentered(0x200, 2);
  bank->Play(0x200, 1, {.pan = 0x40, .volume = 0x20});
  // Index 3 lies past the bank's count, so it plays nothing.
  bank->PlayCentered(0x200, 3);
  REQUIRE(BlobPlays().size() == 2);
  CHECK(BlobPlays()[0].param2 == 0x200);
  CheckBlobPlay(BlobPlays()[0], start + kSecondEffect, 0x80, 0x7F);
  CheckBlobPlay(BlobPlays()[1], start + kFirstEffect, 0x40, 0x20);
  CHECK(fixture.levels.empty());
}

TEST_CASE("A native sound bank stops and fades its own effects",
          "[audio][sfx-selection][sound-effect-bank]") {
  SfxSelectionFixture fixture;
  const CapturedBlobPlays captured;
  const auto bank = TwoEffectBank();
  REQUIRE(bank != nullptr);
  if (bank == nullptr) {
    return;
  }
  const std::uintptr_t start = AddressOf(bank->Bytes().data());
  bank->Stop(0x200, 2);
  CHECK(VS::Audio::Mixer::commandParams.param1 == start + kSecondEffect);
  bank->FadeVolume(0x200, 1, {.target = 27, .ticks = 17});
  CHECK(VS::Audio::Mixer::commandParams.param1 == start + kFirstEffect);
  CHECK(fixture.levels.empty());
}

TEST_CASE("A copy of a sound bank the sequencer was never given is refused",
          "[audio][sfx-selection][sound-effect-bank]") {
  SfxSelectionFixture fixture;
  const CapturedBlobPlays captured;
  const auto bank = TwoEffectBank();
  REQUIRE(bank != nullptr);
  if (bank == nullptr) {
    return;
  }
  std::vector<std::byte> copy(bank->Bytes().begin(), bank->Bytes().end());
  VS::Audio::LivePlayBankSfxCentered(0x200, copy.data(), 1);
  CHECK(BlobPlays().empty());
  REQUIRE(fixture.levels.size() == 1);
  CHECK(fixture.levels.front() == Core::LogLevel::Error);
}
