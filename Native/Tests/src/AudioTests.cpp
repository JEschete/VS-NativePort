#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/AudioDevice.hpp"
#include "Audio/LfoWaveforms.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SeqVoiceCommands.hpp"
#include "Audio/SeqVoiceCommandsLive.hpp"
#include "Audio/StreamControlLive.hpp"
#include "Audio/VoiceEngine.hpp"
#include "Audio/VoiceMixerLive.hpp"
#include "Audio/VoiceOutputLive.hpp"
#include "Audio/XaMixLive.hpp"
#include "Audio/XaPlayback.hpp"
#include "Content/AudioBank.hpp"
#include "Content/AudioBankJson.hpp"
#include "Content/AudioStream.hpp"
#include "Content/AudioStreamJson.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscReader.hpp"
#include "Content/JsonText.hpp"
#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/App.hpp"
#include "Platform/Paths.hpp"
#include "nlohmann/json.hpp"

int TestsZoneMusicCanonicalState(void);
void TestsNativeNoiseChannel(void);
void TestsNativeMonoOutput(int enabled);
int TestsMenuSoundDispatch(void);
void TestsPrepareStreamPlayback(void);
void TestsRestoreStreamPlayback(void);
int TestsPlayStreamSlot(int slot, int pan, int volume);
void TestsAdvanceStreamTick(void);
void TestsStreamControl(int command, int value, int target);
unsigned TestsStreamVoiceMask(void);
unsigned TestsStreamVolume(void);
int TestsStreamSlotIsEmpty(void);
void TestsPrepareXaPlayback(void);
void TestsRestoreXaPlayback(void);
int TestsXaCommand(int command, int first, int second, int third);
int TestsSavedMusicVoiceConflicts(void);
int TestsNativeMusicSnapshot(void);
int TestsPendingModulationSlides(int effect, int kind);
int TestsCancelQueuedMusic(int queued, int secondary);

namespace {
void CheckMusicCancellation(int result) {
  for (int bit = 0; bit < 5; ++bit) {
    CAPTURE(bit);
    CHECK((result & (1 << bit)) != 0);
  }
}
}  // namespace

TEST_CASE("Music cancellation clears the entire native queued sequence pointer",
          "[audio][music-state][music-cancel]") {
  for (int queued = 0; queued < 2; ++queued) {
    for (int secondary = 0; secondary < 2; ++secondary) {
      CAPTURE(queued, secondary);
      CheckMusicCancellation(TestsCancelQueuedMusic(queued, secondary));
    }
  }
}

TEST_CASE("Unconfigured modulation slides wait for their first waveform sample",
          "[audio][modulation]") {
  for (int effect = 0; effect < 2; ++effect) {
    for (int kind = 0; kind < 3; ++kind) {
      CAPTURE(effect, kind);
      CHECK(TestsPendingModulationSlides(effect, kind) == 0);
    }
  }
}

TEST_CASE("Music layer conflicts release only unreserved displaced voices",
          "[audio][music-state]") {
  CHECK(TestsSavedMusicVoiceConflicts() == 0);
}

TEST_CASE("Music snapshots preserve native channel arrays and trailing timing",
          "[audio][music-state]") {
  const int result = TestsNativeMusicSnapshot();
  CHECK((result & 1) != 0);
  CHECK((result & 2) != 0);
  CHECK((result & 4) != 0);
  CHECK((result & 8) != 0);
}

TEST_CASE("In-game menu sounds dispatch original IDs and channel tags",
          "[audio][menu-sfx]") {
  const int result = TestsMenuSoundDispatch();
  for (int action = 0; action < 5; ++action) {
    CHECK((result & (1 << action)) != 0);
  }
}

TEST_CASE("Zone music consumers read the initialized canonical zone state",
          "[audio][music-state]") {
  const int result = TestsZoneMusicCanonicalState();
  CHECK((result & 1) != 0);
  CHECK((result & 2) != 0);
  CHECK((result & 4) != 0);
  CHECK((result & 8) != 0);
  CHECK((result & 16) != 0);
  CHECK((result & 32) != 0);
}

namespace {
using VS::i16;
using VS::u16;
using VS::u32;
using VS::u64;
using VS::u8;
using VS::usize;
namespace Audio = VS::Audio;
namespace Content = VS::Content;

struct AudioSubsystem {
  std::optional<std::string> previous_driver;
  bool set_dummy = SDL_WasInit(SDL_INIT_AUDIO) == 0;
  bool ready = false;

  AudioSubsystem() {
    if (set_dummy) {
      if (const auto* driver = SDL_GetHint(SDL_HINT_AUDIO_DRIVER)) {
        previous_driver = driver;
      }
      REQUIRE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
    }
    ready = SDL_InitSubSystem(SDL_INIT_AUDIO);
  }

  ~AudioSubsystem() {
    if (ready) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (set_dummy) {
      SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
      if (previous_driver &&
          !SDL_SetHint(SDL_HINT_AUDIO_DRIVER, previous_driver->c_str())) {
        std::fputs("audio driver hint could not be restored\n", stderr);
        std::abort();
      }
    }
  }
};

struct AudioDeviceFixture {
  AudioSubsystem subsystem;
  Audio::AudioDevice device;
  std::unique_ptr<SDL_AudioStream, decltype(&Audio::AudioDevice::CloseSource)>
      source{nullptr, Audio::AudioDevice::CloseSource};

  explicit AudioDeviceFixture(bool realtime = true) : device(realtime) {
    REQUIRE(subsystem.ready);
    REQUIRE(device.Open());
    Pause();
  }

  void Pause() {
    source.reset(device.OpenSource(37800, 1));
    REQUIRE(source != nullptr);
    REQUIRE(SDL_PauseAudioStreamDevice(source.get()));
  }

  void Reopen() {
    source.reset();
    device.Close();
    REQUIRE(device.Open());
    Pause();
  }
};

struct OutputProbe {
  std::vector<float> samples =
      std::vector<float>(static_cast<usize>(Audio::AudioDevice::SampleRate) *
                         Audio::AudioDevice::Channels);
  std::unique_ptr<SDL_Semaphore, decltype(&SDL_DestroySemaphore)> completed{
      SDL_CreateSemaphore(0), SDL_DestroySemaphore};
  SDL_AudioDeviceID device = 0;
  usize count = 0;
  bool format_ok = true;

  explicit OutputProbe(SDL_AudioStream* source) {
    REQUIRE(completed != nullptr);
    device = SDL_GetAudioStreamDevice(source);
    REQUIRE(device != 0);
    REQUIRE(SDL_SetAudioPostmixCallback(device, Receive, this));
  }

  ~OutputProbe() {
    if (!SDL_SetAudioPostmixCallback(device, nullptr, nullptr)) {
      std::fputs("audio probe could not detach\n", stderr);
      std::abort();
    }
  }

  static void SDLCALL Receive(void* context, const SDL_AudioSpec* spec,
                              float* data, int bytes) {
    auto& probe = *static_cast<OutputProbe*>(context);
    if (probe.count == probe.samples.size()) return;
    if (spec->freq != Audio::AudioDevice::SampleRate ||
        spec->channels != Audio::AudioDevice::Channels || bytes < 0) {
      probe.format_ok = false;
      SDL_SignalSemaphore(probe.completed.get());
      return;
    }
    const auto amount = std::min(static_cast<usize>(bytes) / sizeof(float),
                                 probe.samples.size() - probe.count);
    std::memcpy(probe.samples.data() + probe.count, data,
                amount * sizeof(float));
    probe.count += amount;
    if (probe.count == probe.samples.size()) {
      SDL_SignalSemaphore(probe.completed.get());
    }
  }

  void Wait() {
    REQUIRE(SDL_ResumeAudioDevice(device));
    const bool completed_in_time =
        SDL_WaitSemaphoreTimeout(completed.get(), 5000);
    REQUIRE(SDL_PauseAudioDevice(device));
    REQUIRE(completed_in_time);
    REQUIRE(format_ok);
    REQUIRE(count == samples.size());
  }
};

constexpr usize kFrameBytes = Audio::AudioDevice::Channels * sizeof(float);
constexpr usize kBufferBytes = Audio::AudioDevice::kBufferFrames * kFrameBytes;

void Put32(std::span<u8> bytes, usize offset, u32 value) {
  for (usize index = 0; index < 4; ++index) {
    bytes[offset + index] = static_cast<u8>(value >> (index * 8));
  }
}

std::array<u8, 112> BankBytes() {
  std::array<u8, 112> bytes{};
  Put32(bytes, 0, 0x4F414B41);
  Put32(bytes, 16, 0x3100);
  Put32(bytes, 20, 32);
  Put32(bytes, 28, 1);
  Put32(bytes, 68, 16);
  bytes[80] = 12;
  bytes[82] = 0x17;
  bytes[96] = 12;
  bytes[97] = 7;
  bytes[98] = 0xF8;
  return bytes;
}

std::array<u8, 160> LegacyBankBytes() {
  std::array<u8, 160> bytes{};
  const auto normal = BankBytes();
  std::copy_n(normal.begin(), 64, bytes.begin());
  Put32(bytes, 68, 16);
  for (usize note = 0; note < 12; ++note) {
    Put32(bytes, 72 + note * 4,
          static_cast<u32>(std::lround(
              1048576 * std::exp2(static_cast<double>(note) / 12.0))));
  }
  const std::array<u8, 8> envelope{0, 15, 15, 127, 7, 1, 3, 3};
  std::ranges::copy(envelope, bytes.begin() + 120);
  std::copy_n(normal.begin() + 80, 32, bytes.begin() + 128);
  return bytes;
}

// The articulation `instrument` holds, or null.
const Content::AudioLegacyArticulation* Articulation(
    const Content::AudioInstrument& instrument) {
  return instrument.legacy_articulation ? &*instrument.legacy_articulation
                                        : nullptr;
}

// The bank Native/Tests/data/audio/sample-sound-bank.json describes.
Content::AudioBank SampleSoundBank() {
  Content::AudioBank bank;
  bank.id = 5;
  bank.first_instrument = 64;
  bank.source_destination = 0x35100;
  bank.instruments = {
      {.sample_offset = 0,
       .loop_offset = 32,
       .fine_tune = 10800,
       .root_note = 60,
       .adsr_lower = 0x00FF,
       .adsr_upper = 0x5FC4},
      {.sample_offset = 64,
       .loop_offset = 64,
       .adsr_lower = 0xBA39,
       .adsr_upper = 0x857F,
       .available = false},
      {.sample_offset = 128,
       .loop_offset = 144,
       .fine_tune = -32768,
       .root_note = 72,
       .adsr_lower = 0x00FF,
       .adsr_upper = 0x5FC7,
       .legacy_articulation =
           Content::AudioLegacyArticulation{
               .pitch_table = {524288, 555392, 588416, 623360, 660480, 699776,
                               741376, 785536, 832256, 881664, 934144, 989696},
               .attack_mode = 1,
               .sustain_mode = 3,
               .release_mode = 3}},
  };
  return bank;
}

// The schema fixture `file` under Native/Tests/data/audio.
Content::JsonDocument AudioFixtureJson(std::string_view file) {
  std::ifstream in(std::filesystem::path(SDL_GetBasePath()) / ".." / ".." /
                       "Native" / "Tests" / "data" / "audio" / file,
                   std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(in), {}};
  auto json = Content::ParseJsonText(std::as_bytes(std::span(text)), file);
  REQUIRE(json);
  return *json;
}

std::vector<u8> StreamBytes(bool stereo = false) {
  constexpr usize kChunk = 2048;
  constexpr u32 kChannelBytes = 2080;
  const usize channels = stereo ? 2 : 1;
  std::vector<u8> bytes(64 + (stereo ? 4 * kChunk : kChannelBytes));
  Put32(bytes, 0, 0x4F414B41);
  Put32(bytes, 16, kChannelBytes);
  Put32(bytes, 24, stereo ? 1 : 0);
  Put32(bytes, 28, 2048);
  Put32(bytes, 32, 2048);
  for (usize channel = 0; channel < channels; ++channel) {
    for (usize byte = 0; byte < kChannelBytes; byte += 16) {
      const usize offset =
          64 + (byte / kChunk * channels + channel) * kChunk + byte % kChunk;
      bytes[offset] = byte < kChunk ? 12 : 0x1C;
      bytes[offset + 1] = byte % kChunk == kChunk - 16 ? 3 : 2;
      const u8 packed = byte >= kChunk ? 0 : (channel == 0 ? 0x11 : 0xFF);
      std::ranges::fill(std::span(bytes).subspan(offset + 2, 14), packed);
    }
  }
  return bytes;
}

struct AudioFixture {
  std::filesystem::path root =
      std::filesystem::temp_directory_path() /
      ("vs-audio-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  Content::AudioBank bank;

  explicit AudioFixture(bool unicode_path = false) {
    if (unicode_path) root += L"-\u6E2C\u8A66";
    bank.instruments.push_back({0, 0, 0, 60, 0x00FF, 0x5FC4});
    Content::AudioSample sample;
    sample.repeat = true;
    sample.pcm.resize(441);
    for (usize index = 0; index < sample.pcm.size(); ++index) {
      sample.pcm[index] = static_cast<i16>(
          12000 * std::sin(2 * std::numbers::pi * static_cast<double>(index) /
                           441.0 * 4));
    }
    bank.samples.push_back(std::move(sample));
  }

  // Scanners and indexers briefly open files just written to the temporary
  // directory (#490), so a removal that meets one is retried before the
  // leftover directory fails the test.
  ~AudioFixture() noexcept(false) {
    std::error_code error;
    for (int attempt = 0; attempt < kCleanupAttempts; ++attempt) {
      std::filesystem::remove_all(root, error);
      if (!error) return;
      std::this_thread::sleep_for(kCleanupRetryDelay);
    }
    FAIL_CHECK("audio fixture could not remove "
               << VS::Platform::PathText(root) << ": " << error.message()
               << " (" << error.value() << ")");
  }
  AudioFixture(const AudioFixture&) = delete;
  AudioFixture& operator=(const AudioFixture&) = delete;
  AudioFixture(AudioFixture&&) = delete;
  AudioFixture& operator=(AudioFixture&&) = delete;

  static constexpr int kCleanupAttempts = 40;
  static constexpr std::chrono::milliseconds kCleanupRetryDelay{50};

  Audio::VoiceControls Controls() const {
    Audio::VoiceControls controls;
    controls.instrument = Content::AudioInstrumentPath(root, 0, 0);
    controls.envelope = Audio::DecodeAkaoEnvelope(0x00FF, 0x5FC4);
    return controls;
  }
};

std::filesystem::path ExportedBankMetadata(const AudioFixture& fixture) {
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  return Content::AudioInstrumentPath(fixture.root, 0, 0).parent_path() /
         "bank.json";
}

Content::JsonDocument ReadJsonFile(const std::filesystem::path& path) {
  std::ifstream in(path);
  return Content::JsonDocument::parse(in);
}

// An exported fixture bank whose bank.json a test breaks before loading it.
struct BankMetadataFixture {
  AudioFixture audio;
  std::filesystem::path path = ExportedBankMetadata(audio);
  Content::JsonDocument metadata = ReadJsonFile(path);

  std::string LoadError() const {
    std::ofstream out(path);
    out << metadata;
    out.close();
    REQUIRE(out.good());
    const auto loaded = Content::LoadAudioBank(audio.root, 0);
    REQUIRE_FALSE(loaded);
    return loaded.error();
  }
};

struct StreamFixture {
  AudioFixture files;
  Content::AudioStreamInfo info;
  // The identity the effect package binds the stream under.
  std::byte identity{};

  explicit StreamFixture(bool stereo = false, bool repeat = false,
                         bool unicode_path = false)
      : files(unicode_path) {
    auto bytes = StreamBytes(stereo);
    if (repeat) Put32(bytes, 24, stereo ? 3 : 2);
    for (usize offset = 64; offset < bytes.size(); offset += 16) {
      bytes[offset] &= 0xF0;
    }
    const auto stream = Content::DecodeAudioStream(bytes);
    REQUIRE(stream);
    REQUIRE(Content::ExportAudioStream(*stream, files.root));
    std::ofstream manifest(files.root / Content::DataStore::ManifestName);
    manifest << "lba\tsize\tform\tpath\n";
    manifest.close();
    REQUIRE(manifest.good());
    REQUIRE(Content::DataStore::Open(files.root));
    info = stream->info;
    TestsPrepareStreamPlayback();
  }

  ~StreamFixture() { TestsRestoreStreamPlayback(); }

  void BindAndPlay(int pan = 128) {
    REQUIRE(VS::Audio::BindLiveRoomCutsceneStream(info, &identity) == 3);
    REQUIRE_FALSE(TestsStreamSlotIsEmpty());
    REQUIRE(TestsPlayStreamSlot(3, pan, 127) == 1);
    REQUIRE(TestsStreamVoiceMask() == 0xC00000);
  }

  static void Tick(int count = 1) {
    for (int tick = 0; tick < count; ++tick) TestsAdvanceStreamTick();
  }
};

struct XaFixture {
  static constexpr int kSector = 270000;
  static constexpr std::string_view kSource = "ENDING/ENDING.XA";
  static constexpr std::string_view kTrack = "audio.xa.ending";
  AudioFixture files;
  std::filesystem::path asset = Content::XaAudioPath(files.root, kSource);

  explicit XaFixture(bool stereo, bool unicode_path = false)
      : files(unicode_path) {
    const auto source = std::filesystem::path(SDL_GetBasePath()) / ".." / ".." /
                        "Native" / "Tests" / "data" / "audio" /
                        (stereo ? "stereo-tone.flac" : "mono-tone.flac");
    std::filesystem::create_directories(asset.parent_path());
    REQUIRE(std::filesystem::copy_file(source, asset));
    std::ofstream manifest(files.root / Content::DataStore::ManifestName);
    manifest << "lba\tsize\tform\tpath\n"
             << kSector << "\t614400\tstream\t" << kSource << "\n";
    manifest.close();
    REQUIRE(manifest.good());
    Content::ConversionManifest conversions;
    conversions.converters.emplace(Content::kXaFlacConverterName,
                                   Content::kXaFlacConverterVersion);
    conversions.outputs.push_back(
        {.id = std::string(kTrack),
         .source = std::string(kSource),
         .source_sha256 = std::string(VS::Core::kSha256DigestBytes * 2, 'a'),
         .converter = std::string(Content::kXaFlacConverterName),
         .files = {Content::XaAudioFile(kSource)},
         .dependencies = {},
         .note = {},
         .alias_of = {}});
    const auto written =
        VS::Extract::WriteConversionManifest(files.root, conversions);
    INFO((written ? std::string{} : written.error()));
    REQUIRE(written.has_value());
    REQUIRE(Content::DataStore::Open(files.root));
    TestsPrepareXaPlayback();
  }

  ~XaFixture() { TestsRestoreXaPlayback(); }

  static int Command(int command, int first = 0, int second = 0,
                     int third = 0) {
    return TestsXaCommand(command, first, second, third);
  }

  // Starts the track `start` into it through the production disc queue.
  static void Start(int volume = 0x7FFF, std::chrono::milliseconds start = {}) {
    REQUIRE(Command(0, static_cast<int>(start.count()), volume) == 1);
    REQUIRE(Command(1) == 7);
    REQUIRE(VS::Audio::XaStreamStatus() == 1);
  }

  static void Stop() {
    REQUIRE(Command(2) == 1);
    REQUIRE(Command(1) == 0);
    REQUIRE(VS::Audio::XaStreamStatus() == 0);
  }

  static std::vector<float> CaptureAt(SDL_AudioStream* source,
                                      std::chrono::milliseconds start) {
    Start(0x7FFF, start);
    OutputProbe probe(source);
    probe.Wait();
    return probe.samples;
  }
};

double Energy(std::span<const float> frames, usize channel) {
  double energy = 0;
  for (usize index = channel; index < frames.size(); index += 2) {
    energy += frames[index] * frames[index];
  }
  return energy;
}

void CheckStereoAudible(std::span<const float> frames) {
  CHECK(Energy(frames, 0) > 0.01);
  CHECK(Energy(frames, 1) > 0.01);
}

void RenderTick(
    Audio::VoiceEngine& engine,
    std::span<float, Audio::VoiceEngine::kFramesPerTick * 2> frames) {
  engine.CommitTick();
  engine.Render(frames);
}

void StartVoice(Audio::VoiceEngine& engine, usize voice,
                const Audio::VoiceControls& controls) {
  engine.Configure(voice, controls);
  REQUIRE(engine.NoteOn(voice));
}

void StartStereoPair(Audio::VoiceEngine& engine, const AudioFixture& fixture) {
  auto controls = fixture.Controls();
  controls.right = 0;
  StartVoice(engine, 0, controls);
  controls.left = 0;
  controls.right = 1;
  controls.rate = 2;
  StartVoice(engine, 1, controls);
}
constexpr usize kXaSectorBytes = 2352;

std::vector<u8> XaSectors() {
  std::vector<u8> sectors(8 * kXaSectorBytes);
  for (usize index = 0; index < 8; ++index) {
    auto sector =
        std::span(sectors).subspan(index * kXaSectorBytes, kXaSectorBytes);
    sector[15] = 2;
    sector[16] = sector[20] = 1;
    sector[18] = sector[22] = 0x64;
    sector[19] = sector[23] = 1;
    std::fill(sector.begin() + 24, sector.begin() + 2328,
              index < 4 ? 0x11 : 0x22);
  }
  return sectors;
}

void CheckXaVolumeFades() {
  CHECK(XaFixture::Command(6) == 0x4000);
  XaFixture::Command(4, 4, 0);
  StreamFixture::Tick(2);
  CHECK(XaFixture::Command(6) == 0x2000);
  StreamFixture::Tick(2);
  CHECK(XaFixture::Command(6) == 0);
  XaFixture::Command(5, 4, 0, 0x4000);
  StreamFixture::Tick(2);
  CHECK(XaFixture::Command(6) == 0x2000);
  StreamFixture::Tick(2);
  CHECK(XaFixture::Command(6) == 0x4000);
}

void CheckStreamVoicesStopped() {
  CHECK(TestsStreamVoiceMask() == 0);
  CHECK_FALSE(VS::Audio::Driver::OutputVoiceActive(22));
  CHECK_FALSE(VS::Audio::Driver::OutputVoiceActive(23));
}

void CheckStreamPauseToCompletion() {
  StreamFixture::Tick(5);
  CHECK(VS::Audio::Driver::OutputVoiceActive(22));
  const int envelope = VS::Audio::Driver::OutputVoiceEnvelope(22);
  TestsStreamControl(3, 1, 0);
  StreamFixture::Tick(100);
  CHECK(TestsStreamVoiceMask() == 0xC00000);
  CHECK(VS::Audio::Driver::OutputVoiceEnvelope(22) == envelope);
  TestsStreamControl(3, 0, 0);
  StreamFixture::Tick(100);
  CheckStreamVoicesStopped();
}

void CheckStreamMetadata(const Content::AudioStreamInfo& info, bool stereo,
                         std::span<const u8> source) {
  CHECK(info.channels == (stereo ? 2 : 1));
  CHECK(info.sample_rate == 22050);
  CHECK(info.source_pitch == 2048);
  CHECK(info.frames == 3640);
  CHECK_FALSE(info.repeat);
  CHECK(info.start_page == 2048);
  const auto header = Content::AudioStreamHeaderOf(info);
  if (!header) FAIL(header.error());
  CHECK(std::ranges::equal(*header,
                           source.first(Content::kAudioStreamHeaderBytes)));
}

void CheckStreamVolumeFade() {
  TestsStreamControl(1, 7, 0);
  StreamFixture::Tick(6);
  CHECK(TestsStreamVolume() > 0);
  StreamFixture::Tick();
  CHECK(TestsStreamVolume() == 0);
  CHECK(VS::Audio::Driver::OutputVoiceActive(22));
  TestsStreamControl(0, 127, 0);
  CHECK(TestsStreamVolume() == 0x7F00);
}
}  // namespace

TEST_CASE("XA import preserves playback cadence rather than duplicate sectors",
          "[audio][xa-import]") {
  auto sectors = XaSectors();
  const auto selected = Content::SelectXaAudioSectors(sectors);
  REQUIRE(selected);
  REQUIRE(selected->size() == 2 * kXaSectorBytes);
  CHECK((*selected)[24] == 0x11);
  CHECK((*selected)[kXaSectorBytes + 24] == 0x22);
  for (usize index = 4; index < 8; ++index) {
    std::ranges::fill(
        std::span(sectors).subspan(index * kXaSectorBytes + 24, 2304), 0x11);
  }
  const auto silence = Content::SelectXaAudioSectors(sectors);
  REQUIRE(silence);
  CHECK(silence->size() == 2 * kXaSectorBytes);
}

TEST_CASE("XA import rejects invalid sectors and timing",
          "[audio][xa-import]") {
  auto sectors = XaSectors();
  SECTION("truncated sector") { sectors.pop_back(); }
  SECTION("truncated playback period") { sectors.resize(7 * kXaSectorBytes); }
  SECTION("mismatched subheader") { sectors[20] = 2; }
  SECTION("invalid coding") { sectors[19] = sectors[23] = 0xAA; }
  SECTION("nonredundant skipped audio") { sectors[kXaSectorBytes + 24] ^= 1; }
  SECTION("missing selected channel") { sectors[16] = sectors[20] = 2; }
  SECTION("channel timing gap") {
    sectors[4 * kXaSectorBytes + 16] = sectors[4 * kXaSectorBytes + 20] = 2;
  }
  CHECK_FALSE(Content::SelectXaAudioSectors(sectors));
}

TEST_CASE("XA native output preserves stereo and mono volume controls",
          "[audio][xa-playback]") {
  AudioDeviceFixture device;
  const bool unicode_path = GENERATE(false, true);
  XaFixture fixture(true, unicode_path);
  auto capture = [&](int volume, bool mono, unsigned mix) {
    TestsNativeMonoOutput(mono ? 1 : 0);
    XaFixture::Start(volume);
    REQUIRE(VS::Audio::Control::SetLiveDiscMixVolume(mix));
    OutputProbe probe(device.source.get());
    probe.Wait();
    XaFixture::Stop();
    return probe.samples;
  };
  const auto full = capture(0x7FFF, false, 127);
  CheckStereoAudible(full);
  CHECK(std::abs(Energy(full, 0) / Energy(full, 1) - 4) < 0.01);
  const auto half = capture(0x4000, false, 127);
  CHECK(std::abs(Energy(half, 0) / Energy(full, 0) - 0.25) < 0.005);
  const auto mono = capture(0x7FFF, true, 127);
  CheckStereoAudible(mono);
  for (usize frame = 0; frame < mono.size(); frame += 2) {
    REQUIRE(mono[frame] == mono[frame + 1]);
  }
  const auto muted = capture(0x7FFF, false, 0);
  CHECK(Energy(muted, 0) == 0);
  CHECK(Energy(muted, 1) == 0);
}

TEST_CASE(
    "XA queue observes natural completion and supports repeated mono playback",
    "[audio][xa-playback]") {
  AudioDeviceFixture device;
  XaFixture fixture(false);
  for (int pass = 0; pass < 2; ++pass) {
    XaFixture::Start();
    CHECK(XaFixture::Command(0, 0, 0x7FFF) == 0);
    OutputProbe probe(device.source.get());
    probe.Wait();
    CheckStereoAudible(probe.samples);
    for (usize frame = 0; frame < probe.samples.size(); frame += 2) {
      REQUIRE(probe.samples[frame] == probe.samples[frame + 1]);
    }
    CHECK(VS::Audio::XaStreamStatus() == 0);
    CHECK(XaFixture::Command(1) == 0);
    CHECK(XaFixture::Command(2) == 0);
  }
}

TEST_CASE("XA fades reset and device re-entry use the production control path",
          "[audio][xa-playback]") {
  AudioDeviceFixture device;
  XaFixture fixture(true);
  XaFixture::Start(0x4000);
  CheckXaVolumeFades();
  SECTION("driver reset") { CHECK(XaFixture::Command(7) == 0); }
  SECTION("disc reset") { CHECK(XaFixture::Command(8) == 0); }
  SECTION("device close") { device.Reopen(); }
  CHECK(VS::Audio::XaStreamStatus() == 0);
  XaFixture::Start();
  OutputProbe probe(device.source.get());
  probe.Wait();
  CheckStereoAudible(probe.samples);
  XaFixture::Stop();
}

TEST_CASE("Installed ending XA reaches native output and drains at EOF",
          "[audio][xa-playback][disc]") {
  const auto root = std::filesystem::path(SDL_GetBasePath()) / ".." / ".." /
                    "Native" / "data";
  if (!std::filesystem::exists(
          Content::XaAudioPath(root, "ENDING/ENDING.XA"))) {
    SKIP("Converted ending XA is unavailable");
  }
  AudioDeviceFixture device;
  XaFixture fixture(true);
  REQUIRE(Content::DataStore::OpenShared(root));
  const auto* entry = Content::DataStore::Get()->Find("ENDING/ENDING.XA");
  REQUIRE(entry != nullptr);
  // 33,264 sectors at 75 a second: 443.52 seconds.
  REQUIRE(entry->SectorCount() == 33264);
  constexpr std::chrono::milliseconds kLength{443'520};
  // The last 50 sectors.
  constexpr std::chrono::milliseconds kTail{667};
  CheckStereoAudible(XaFixture::CaptureAt(device.source.get(), {}));
  XaFixture::Stop();
  CheckStereoAudible(
      XaFixture::CaptureAt(device.source.get(), std::chrono::seconds(30)));
  XaFixture::Stop();
  const auto tail = XaFixture::CaptureAt(device.source.get(), kLength - kTail);
  const bool finite = std::ranges::all_of(
      tail, [](float sample) { return std::isfinite(sample); });
  CHECK(finite);
  CHECK(VS::Audio::XaStreamStatus() == 0);
  CHECK(XaFixture::Command(1) == 0);
}

TEST_CASE("XA requests that cannot start are refused and leave XA stopped",
          "[audio][xa-playback]") {
  AudioDeviceFixture device;
  XaFixture fixture(true);
  Content::DiscXaRequest request{.stream = std::string(XaFixture::kTrack),
                                 .volume = 0x7FFF};
  SECTION("unknown track") { request.stream = "audio.xa.missing"; }
  SECTION("invalid initial volume") { request.volume = 0x8000; }
  SECTION("negative start") { request.start = std::chrono::milliseconds(-1); }
  SECTION("start past the end") { request.start = std::chrono::hours(1); }
  CHECK_FALSE(VS::Audio::StartXaStream(request));
  CHECK(VS::Audio::XaStreamStatus() == 0);
}

TEST_CASE("XA failures reach the disc error state rather than false success",
          "[audio][xa-playback]") {
  AudioDeviceFixture device;
  XaFixture fixture(true);
  // The request is armed; its file goes bad before the drive starts it.
  REQUIRE(XaFixture::Command(0, 0, 0x7FFF) == 1);
  SECTION("missing converted file") {
    REQUIRE(std::filesystem::remove(fixture.asset));
  }
  SECTION("malformed converted file") {
    std::ofstream corrupt(fixture.asset, std::ios::binary);
    corrupt << "not a FLAC";
  }
  SECTION("truncated converted file") {
    std::filesystem::resize_file(fixture.asset,
                                 std::filesystem::file_size(fixture.asset) / 2);
  }
  CHECK(XaFixture::Command(1) == 4);
  CHECK(XaFixture::Command(9) == 1);
  CHECK(VS::Audio::XaStreamStatus() == 0);
}

TEST_CASE("Native mix reset preserves scheduling headroom and movie sources",
          "[audio][device]") {
  AudioDeviceFixture fixture;
  std::array<i16, 200> movie{};
  REQUIRE(SDL_PutAudioStreamData(fixture.source.get(), movie.data(),
                                 sizeof(movie)));
  fixture.device.Clear();
  CHECK(fixture.device.QueuedBytes() == kBufferBytes);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  fixture.device.Submit(frames);
  CHECK(fixture.device.QueuedBytes() == kBufferBytes + sizeof(frames));
  fixture.device.Clear();
  CHECK(fixture.device.QueuedBytes() == kBufferBytes);
  CHECK(SDL_GetAudioStreamQueued(fixture.source.get()) == sizeof(movie));
}

TEST_CASE("Native audio device closes and reopens without stale queued output",
          "[audio][device]") {
  AudioDeviceFixture fixture;
  CHECK_FALSE(fixture.device.Open());
  fixture.source.reset();
  fixture.device.Close();
  CHECK_FALSE(fixture.device.IsOpen());
  CHECK(fixture.device.QueuedBytes() == 0);
  REQUIRE(fixture.device.Open());
  fixture.Pause();
  fixture.device.Clear();
  CHECK(fixture.device.QueuedBytes() == kBufferBytes);
}

TEST_CASE("Discarding stale native audio retains the scheduling buffer",
          "[audio][device]") {
  AudioDeviceFixture fixture;
  fixture.device.Clear();
  std::vector<float> stale(Audio::AudioDevice::SampleRate *
                           Audio::AudioDevice::Channels / 4);
  fixture.device.Submit(stale);
  CHECK(fixture.device.QueuedBytes() ==
        kBufferBytes + stale.size() * sizeof(float));
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  fixture.device.Submit(frames);
  CHECK(fixture.device.QueuedBytes() == kBufferBytes + sizeof(frames));
}

TEST_CASE("AKAO wave import validates boundaries and decodes loop markers",
          "[audio][bank]") {
  auto bytes = BankBytes();
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  REQUIRE(bank->samples.size() == 1);
  CHECK(bank->samples[0].pcm.size() == 56);
  CHECK(bank->samples[0].pcm[0] == 7);
  CHECK(bank->samples[0].pcm[1] == 1);
  CHECK(bank->samples[0].pcm[28] == -8);
  CHECK(bank->samples[0].pcm[29] == -1);
  CHECK(bank->samples[0].repeat);
  CHECK(bank->samples[0].loop_frame == 28);
}

TEST_CASE("Cutscene streams preserve channel history across buffer end flags",
          "[audio][stream-import]") {
  for (const bool stereo : {false, true}) {
    const auto bytes = StreamBytes(stereo);
    const auto stream = Content::DecodeAudioStream(bytes);
    REQUIRE(stream);
    CheckStreamMetadata(stream->info, stereo, bytes);
    for (usize channel = 0; channel < stream->channels.size(); ++channel) {
      const auto& pcm = stream->channels[channel].pcm;
      REQUIRE(pcm.size() == 3640);
      const bool samples_match = std::ranges::all_of(pcm, [channel](i16 value) {
        return value == (channel == 0 ? 1 : -1);
      });
      CHECK(samples_match);
    }
    const auto repeated = Content::InspectAudioStream(bytes);
    REQUIRE(repeated);
    CHECK(repeated->id == stream->info.id);
  }
}

TEST_CASE("Cutscene stream validation rejects invalid headers and payloads",
          "[audio][stream-import]") {
  auto bytes = StreamBytes();
  SECTION("short header") { bytes.resize(63); }
  SECTION("magic") { bytes[0] = 0; }
  SECTION("zero length") { Put32(bytes, 16, 0); }
  SECTION("unaligned length") { Put32(bytes, 16, 17); }
  SECTION("truncated payload") { bytes.pop_back(); }
  SECTION("oversized payload") { Put32(bytes, 16, 0xFFFFFFF0); }
  CHECK_FALSE(Content::DecodeAudioStream(bytes));
}

TEST_CASE("Cutscene stream validation rejects invalid flags and pitch",
          "[audio][stream-import]") {
  auto bytes = StreamBytes();
  SECTION("unknown flags") { Put32(bytes, 24, 4); }
  SECTION("zero pitch") { Put32(bytes, 28, 0); }
  SECTION("excessive pitch") { Put32(bytes, 28, 16385); }
  CHECK_FALSE(Content::DecodeAudioStream(bytes));
}

// Sound_Cutscene_StartStream reads header words +16 to +32 and the loop at
// +20 only when the stream repeats, so stream.json can name every header byte.
TEST_CASE("Cutscene stream headers refuse words the player does not read",
          "[audio][stream-import]") {
  auto bytes = StreamBytes();
  usize word = 0;
  SECTION("after the magic") { word = 4; }
  SECTION("after the start page") { word = 40; }
  SECTION("the last word") { word = 60; }
  SECTION("a loop when the stream does not repeat") { word = 20; }
  Put32(bytes, word, 28);
  const auto info = Content::InspectAudioStream(bytes);
  REQUIRE_FALSE(info);
  CHECK(info.error() ==
        std::format(
            "stream header word +{} is not zero; the player does not read it",
            word));
}

TEST_CASE("Cutscene stream validation rejects invalid ADPCM",
          "[audio][stream-import]") {
  auto bytes = StreamBytes();
  SECTION("invalid predictor") { bytes[64] = 0x5C; }
  SECTION("invalid shift") { bytes[64] = 13; }
  CHECK_FALSE(Content::DecodeAudioStream(bytes));
}

TEST_CASE("Cutscene stream loops are native frame positions, not buffer loops",
          "[audio][stream-import]") {
  for (const bool stereo : {false, true}) {
    auto bytes = StreamBytes(stereo);
    Put32(bytes, 24, stereo ? 3 : 2);
    Put32(bytes, 20, stereo ? 4096 : 2048);
    const auto stream = Content::DecodeAudioStream(bytes);
    REQUIRE(stream);
    CHECK(stream->info.repeat);
    CHECK(stream->info.loop_frame == 3584);
    for (const auto& channel : stream->channels) {
      CHECK(channel.repeat);
      CHECK(channel.loop_frame == 3584);
    }
    Put32(bytes, 20, stereo ? 2048 : 17);
    CHECK_FALSE(Content::DecodeAudioStream(bytes));
    Put32(bytes, 20, 8192);
    CHECK_FALSE(Content::DecodeAudioStream(bytes));
  }
}

namespace {
std::vector<u8> StreamPackage(const std::vector<u8>& bytes) {
  std::vector<u8> package(bytes.size() + 8);
  Put32(package, 0, 0xD0000 | static_cast<u32>(bytes.size() + 4));
  std::ranges::copy(bytes, package.begin() + 4);
  return package;
}

int ConvertStreamFixture(const AudioFixture& fixture, bool force) {
  const auto exe = VS::Platform::ExecutableDir() / "VS.Extract.exe";
  std::vector<std::string> args{VS::Platform::PathText(exe), "streams",
                                VS::Platform::PathText(fixture.root / "source"),
                                VS::Platform::PathText(fixture.root / "out")};
  if (force) args.emplace_back("--force");
  auto result = VS::Platform::RunProcess(args, fixture.root / "import.log");
  if (!result) FAIL(result.error());
  return *result;
}
}  // namespace

TEST_CASE("Effect stream discovery respects block bounds and termination",
          "[audio][stream-import]") {
  const auto bytes = StreamBytes();
  auto package = StreamPackage(bytes);
  const auto found = Content::FindEffectAudioStreams(package);
  REQUIRE(found);
  REQUIRE(found->size() == 1);
  CHECK(found->front().offset == 4);
  CHECK(found->front().bytes.size() == bytes.size());
  REQUIRE(Content::DecodeAudioStream(found->front().bytes));
  SECTION("short block") { Put32(package, 0, 0xD0003); }
  SECTION("oversized block") { Put32(package, 0, 0xDFFFF); }
  SECTION("missing terminator") { package.resize(package.size() - 4); }
  CHECK_FALSE(Content::FindEffectAudioStreams(package));
}

namespace {
Content::AudioStreamInfo ImportStereoFixture(const AudioFixture& fixture) {
  const auto source = fixture.root / "source" / "EFFECT";
  std::filesystem::create_directories(source);
  const auto bytes = StreamBytes(true);
  const auto package = StreamPackage(bytes);
  std::ofstream(source / "E001.P", std::ios::binary)
      .write(reinterpret_cast<const char*>(package.data()),
             static_cast<std::streamsize>(package.size()));
  REQUIRE(ConvertStreamFixture(fixture, false) == 0);
  const auto info = Content::InspectAudioStream(bytes);
  if (!info) FAIL(info.error());
  return *info;
}
}  // namespace

TEST_CASE("Stereo stream repair cannot replace an edited companion",
          "[extract][media-publication]") {
  const AudioFixture fixture;
  const auto info = ImportStereoFixture(fixture);
  const auto out = fixture.root / "out";
  const auto first = Content::AudioStreamInstrumentPath(out, info, 0);
  const auto missing = first.parent_path() / "1.wav";
  const auto read = [&] {
    std::ifstream input(first, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
  };
  const auto original = read();
  std::ofstream(first, std::ios::app) << "\n// authored\n";
  const auto edited = read();
  REQUIRE(edited != original);
  REQUIRE(std::filesystem::remove(missing));
  CHECK(ConvertStreamFixture(fixture, false) == 1);
  CHECK(read() == edited);
  CHECK_FALSE(std::filesystem::exists(missing));
  REQUIRE(ConvertStreamFixture(fixture, true) == 0);
  CHECK(read() == original);
  CHECK(Content::ValidateAudioStreamAssets(info, out));
}

TEST_CASE("Native stream assets retain provenance and regenerate identically",
          "[audio][stream-import]") {
  AudioFixture fixture;
  const auto stream = Content::DecodeAudioStream(StreamBytes(true));
  REQUIRE(stream);
  REQUIRE(Content::ExportAudioStream(*stream, fixture.root));
  REQUIRE(Content::ValidateAudioStreamAssets(stream->info, fixture.root));
  const auto instrument =
      Content::AudioStreamInstrumentPath(fixture.root, stream->info, 0);
  const auto metadata_path = instrument.parent_path() / "stream.json";
  std::ifstream first(metadata_path);
  const std::string before{std::istreambuf_iterator<char>(first), {}};
  first.close();
  REQUIRE(Content::ExportAudioStream(*stream, fixture.root));
  std::ifstream second(metadata_path);
  const std::string after{std::istreambuf_iterator<char>(second), {}};
  second.close();
  CHECK(before == after);
  CHECK(std::filesystem::file_size(instrument.parent_path() / "0.wav") ==
        44 + 3640 * 2);
  auto changed = StreamBytes(true);
  changed[66] = 0x22;
  const auto other = Content::InspectAudioStream(changed);
  REQUIRE(other);
  CHECK(other->id != stream->info.id);
}

TEST_CASE("Native stream assets reject mismatches and missing channels",
          "[audio][stream-import]") {
  AudioFixture fixture;
  const auto stream = Content::DecodeAudioStream(StreamBytes(true));
  REQUIRE(stream);
  REQUIRE(Content::ExportAudioStream(*stream, fixture.root));
  const auto directory =
      Content::AudioStreamInstrumentPath(fixture.root, stream->info, 0)
          .parent_path();
  const auto metadata_path = directory / "stream.json";
  std::string_view reason;
  const auto edit = [&metadata_path](const char* key, int value) {
    std::ifstream input(metadata_path);
    auto metadata = nlohmann::ordered_json::parse(input);
    input.close();
    metadata[key] = value;
    std::ofstream output(metadata_path);
    output << metadata;
  };
  SECTION("another stream's metadata") {
    edit("frames", 3612);
    reason = "differs from the stream its effect package holds";
  }
  SECTION("invalid metadata") {
    edit("frames", -1);
    reason = ".frames must be";
  }
  SECTION("missing channel") {
    REQUIRE(std::filesystem::remove(directory / "1.wav"));
    reason = "stream channel asset is missing";
  }
  const auto checked =
      Content::ValidateAudioStreamAssets(stream->info, fixture.root);
  REQUIRE_FALSE(checked);
  CAPTURE(checked.error());
  CHECK(checked.error().contains(reason));
}

// The stream sample-audio-stream.json describes: stereo, repeating from frame
// 3,584 of 3,640.
Content::AudioStreamInfo SampleAudioStream() {
  auto bytes = StreamBytes(true);
  Put32(bytes, 24, 3);
  Put32(bytes, 20, 4096);
  const auto info = Content::InspectAudioStream(bytes);
  REQUIRE(info);
  return *info;
}

TEST_CASE("Effect stream documents match their schema fixture both ways",
          "[audio][stream-import]") {
  const auto info = SampleAudioStream();
  const auto fixture = AudioFixtureJson("sample-audio-stream.json");
  CHECK(Content::AudioStreamJson(info) == fixture);
  const auto read = Content::AudioStreamInfoOf(fixture, "sample stream");
  INFO((read ? std::string{} : read.error()));
  REQUIRE(read);
  CHECK(*read == info);
}

TEST_CASE("Effect stream documents name the member a header cannot hold",
          "[audio][stream-import]") {
  auto json = Content::AudioStreamJson(SampleAudioStream());
  std::string_view reason;
  SECTION("a version 1 document") {
    json = {{"version", 1}, {"id", json["id"]}};
    reason = "stream is a version 1 audio stream; run VS.Extract authoring";
  }
  SECTION("an id that is not FNV-1a hexadecimal") {
    json["id"] = "0123456789ABCDEF";
    reason = "stream.id must be 16 lowercase hexadecimal digits";
  }
  SECTION("empty stream") {
    json["frames"] = 0;
    reason = "stream.frames must be";
  }
  SECTION("a rate its pitch does not play") {
    json["sample_rate"] = 22051;
    reason = "stream.sample_rate must be 22050";
  }
  SECTION("a loop past the final frame") {
    json["loop_frame"] = json["frames"];
    reason =
        "stream.loop_frame must be 0 for a stream that does not repeat, "
        "and otherwise before frames";
  }
  SECTION("a loop on a stream that does not repeat") {
    json["repeat"] = false;
    reason = "stream.loop_frame must be 0";
  }
  SECTION("the header bytes version 1 kept") {
    json["source_header"] = Content::JsonDocument::array();
    reason = "stream has an unknown member 'source_header'";
  }
  const auto read = Content::AudioStreamInfoOf(json, "stream");
  REQUIRE_FALSE(read);
  CAPTURE(read.error());
  CHECK(read.error().contains(reason));
}

void AuthorNativeLoop(StreamFixture& fixture, bool stereo) {
  auto stream = Content::DecodeAudioStream(StreamBytes(stereo));
  if (!stream) FAIL(stream.error());
  ++stream->info.frames;
  stream->info.repeat = true;
  stream->info.loop_frame = stereo ? 28 : 14;
  for (auto& sample : stream->channels) {
    sample.pcm.push_back(0);
    sample.repeat = true;
    sample.loop_frame = stream->info.loop_frame;
  }
  CHECK_FALSE(Content::AudioStreamHeaderOf(stream->info));
  REQUIRE(Content::ExportAudioStream(*stream, fixture.files.root));
  const auto loaded =
      Content::LoadAudioStreamInfo(fixture.files.root, stream->info.id);
  if (!loaded) FAIL(loaded.error());
  CHECK(*loaded == stream->info);
  fixture.info = *loaded;
}

TEST_CASE("Native stream loops play across partial ADPCM blocks and chunks",
          "[audio][stream-playback][stream-native]") {
  for (const bool stereo : {false, true}) {
    StreamFixture fixture(stereo);
    AuthorNativeLoop(fixture, stereo);
    fixture.BindAndPlay();
    StreamFixture::Tick(100);
    CHECK(VS::Audio::Driver::OutputVoiceActive(22));
    CHECK(VS::Audio::Driver::OutputVoiceActive(23));
    CHECK(VS::Audio::UnbindLiveRoomCutsceneStream() == 1);
    CHECK(TestsStreamSlotIsEmpty());
    fixture.BindAndPlay();
  }
}

TEST_CASE("Native voice pause freezes the first sample and envelope",
          "[audio][stream-playback]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine paused;
  Audio::VoiceEngine reference;
  auto controls = fixture.Controls();
  StartVoice(reference, 0, controls);
  controls.paused = true;
  StartVoice(paused, 0, controls);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> actual{};
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> expected{};
  CHECK(paused.IsActive(0));
  for (int tick = 0; tick < 10; ++tick) {
    RenderTick(paused, actual);
    CHECK(Energy(actual, 0) == 0);
    CHECK(paused.IsActive(0));
    CHECK(paused.EnvelopeLevel(0) == 0);
  }
  controls.paused = false;
  paused.Configure(0, controls);
  RenderTick(paused, actual);
  RenderTick(reference, expected);
  CHECK(actual == expected);
  CheckStereoAudible(actual);
  paused.Stop(0);
  CHECK_FALSE(paused.IsActive(0));
}

TEST_CASE("Native final output preserves quiet additive mixes",
          "[audio][output-bounds]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine reference;
  Audio::VoiceEngine mixed;
  auto controls = fixture.Controls();
  controls.left = 0.2F;
  controls.right = -0.1F;
  StartVoice(reference, 0, controls);
  controls.left /= 2;
  controls.right /= 2;
  StartVoice(mixed, 0, controls);
  StartVoice(mixed, 1, controls);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> expected{};
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> actual{};
  for (int tick = 0; tick < 8; ++tick) {
    RenderTick(reference, expected);
    RenderTick(mixed, actual);
    for (usize sample = 0; sample < actual.size(); ++sample) {
      CHECK(std::abs(actual[sample] - expected[sample]) < 0.000001F);
    }
  }
}

TEST_CASE("Native final dry and wet mix preserves signed PCM output bounds",
          "[audio][output-bounds]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  for (const bool mono : {false, true}) {
    Audio::VoiceEngine engine;
    engine.SetMonoOutput(mono);
    engine.SetReverb({Audio::ReverbPreset::kHall, true, 1, 1});
    auto controls = fixture.Controls();
    controls.reverb = true;
    controls.right = 0.5F;
    for (usize voice = 0; voice < 8; ++voice) {
      StartVoice(engine, voice, controls);
    }
    std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
    constexpr float kMaximum = 32767.0F / 32768.0F;
    bool positive_limit = false;
    bool negative_limit = false;
    for (int tick = 0; tick < 120; ++tick) {
      RenderTick(engine, frames);
      const auto [low, high] = std::ranges::minmax_element(frames);
      REQUIRE(*low >= -1.0F);
      REQUIRE(*high <= kMaximum);
      positive_limit |= *high == kMaximum;
      negative_limit |= *low == -1.0F;
      CHECK((!mono || frames[0] == frames[1]));
    }
    CHECK(positive_limit);
    CHECK(negative_limit);
  }
}

TEST_CASE("Audio fixtures remove a directory whose file is briefly held open",
          "[audio][fixture]") {
  std::filesystem::path root;
  std::jthread holder;
  {
    const AudioFixture fixture;
    root = fixture.root;
    std::filesystem::create_directories(root);
    // The stream denies deletion while open, as a scanner's handle does.
    auto file = std::make_unique<std::ofstream>(root / "held.wav");
    REQUIRE(file->good());
    std::error_code held;
    CHECK_FALSE(std::filesystem::remove(root / "held.wav", held));
    CHECK(held);
    holder = std::jthread([file = std::move(file)]() mutable {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      file.reset();
    });
  }
  holder.join();
  CHECK_FALSE(std::filesystem::exists(root));
}

TEST_CASE(
    "Effect stream routing preserves native pointers and supports re-entry",
    "[audio][stream-playback]") {
  for (const bool stereo : {false, true}) {
    StreamFixture fixture(stereo);
    fixture.BindAndPlay();
    CHECK(VS::Audio::BindLiveRoomCutsceneStream(fixture.info,
                                                &fixture.identity) == 0);
    CheckStreamPauseToCompletion();
    CHECK_FALSE(TestsStreamSlotIsEmpty());
    REQUIRE(TestsPlayStreamSlot(3, 128, 127) == 1);
    StreamFixture::Tick(5);
    CHECK(VS::Audio::Driver::OutputVoiceActive(22));
    TestsStreamControl(4, 0, 0);
    StreamFixture::Tick(5);
    CheckStreamVoicesStopped();
    CHECK(VS::Audio::UnbindLiveRoomCutsceneStream() == 1);
    CHECK(TestsStreamSlotIsEmpty());
    CHECK(TestsPlayStreamSlot(3, 128, 127) == 0);
  }
}

TEST_CASE("Stream fades reach exact targets and reset releases borrowed data",
          "[audio][stream-playback]") {
  StreamFixture fixture(false, true);
  fixture.BindAndPlay();
  StreamFixture::Tick();
  CheckStreamVolumeFade();
  SECTION("driver reset") { TestsStreamControl(5, 0, 0); }
  SECTION("slot reset") { TestsStreamControl(6, 0, 0); }
  SECTION("unbind while paused") {
    TestsStreamControl(3, 1, 0);
    CHECK(VS::Audio::UnbindLiveRoomCutsceneStream() == 1);
  }
  StreamFixture::Tick(10);
  CheckStreamVoicesStopped();
  CHECK(TestsStreamSlotIsEmpty());
  fixture.BindAndPlay();
  StreamFixture::Tick(5);
  CHECK(VS::Audio::Driver::OutputVoiceActive(22));
}

TEST_CASE("Production stream pan and Mono settings reach actual device samples",
          "[audio][stream-playback][device]") {
  AudioDeviceFixture device;
  const bool unicode_path = GENERATE(false, true);
  StreamFixture fixture(false, true, unicode_path);
  // The original gain curve peaks at 64. Its mirrored peak is 191;
  // both outputs are silent at the two ends of the byte range.
  constexpr int kLeftPeak = 64;
  constexpr int kRightPeak = 255 - kLeftPeak;
  fixture.BindAndPlay(kLeftPeak);
  StreamFixture::Tick();
  VS::Audio::Driver::SetOutputReverbDepth(0, 0);
  VS::Audio::Driver::TickVoiceOutput();
  {
    OutputProbe output(device.source.get());
    output.Wait();
    CHECK(Energy(output.samples, 0) > 0.1);
    CHECK(Energy(output.samples, 1) == 0);
  }
  TestsStreamControl(2, kRightPeak, 0);
  StreamFixture::Tick();
  {
    OutputProbe output(device.source.get());
    output.Wait();
    const auto settled = std::span(output.samples).last(24000);
    CHECK(Energy(settled, 0) == 0);
    CHECK(Energy(settled, 1) > 0.1);
  }
  TestsNativeMonoOutput(1);
  StreamFixture::Tick();
  {
    OutputProbe output(device.source.get());
    output.Wait();
    const auto settled = std::span(output.samples).last(24000);
    CheckStereoAudible(settled);
    for (usize index = 0; index < settled.size(); index += 2) {
      REQUIRE(settled[index] == settled[index + 1]);
    }
  }
}

TEST_CASE("A production stream fade reaches silence in actual device samples",
          "[audio][stream-playback][device]") {
  AudioDeviceFixture device;
  StreamFixture fixture(false, true);
  fixture.BindAndPlay();
  StreamFixture::Tick();
  VS::Audio::Driver::SetOutputReverbDepth(0, 0);
  VS::Audio::Driver::TickVoiceOutput();
  const auto settled_energy = [&device] {
    OutputProbe output(device.source.get());
    output.Wait();
    const auto settled = std::span(output.samples).last(24000);
    return Energy(settled, 0) + Energy(settled, 1);
  };
  const double full = settled_energy();
  REQUIRE(full > 0.1);
  TestsStreamControl(1, 8, 0);
  StreamFixture::Tick(4);
  const double fading = settled_energy();
  // Four of the eight ticks leave half the amplitude.
  CHECK(std::abs(fading / full - 0.25) < 0.01);
  StreamFixture::Tick(5);
  CHECK(TestsStreamVolume() == 0);
  CHECK(VS::Audio::Driver::OutputVoiceActive(22));
  CHECK(settled_energy() == 0);
}

TEST_CASE("Wave import rejects truncated storage and instrument overflow",
          "[audio][bank]") {
  auto bytes = BankBytes();
  CHECK_FALSE(Content::DecodeAudioBank(std::span(bytes).first(63)));
  CHECK_FALSE(Content::DecodeAudioBank(std::span(bytes).first(111)));
  Put32(bytes, 24, 255);
  Put32(bytes, 28, 2);
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
}

TEST_CASE("Wave import rejects invalid ADPCM predictors and termination",
          "[audio][bank]") {
  auto bytes = BankBytes();
  SECTION("invalid predictor") {
    bytes[80] = 0x5C;
    CHECK_FALSE(Content::DecodeAudioBank(bytes));
  }
  SECTION("invalid shift") {
    bytes[80] = 13;
    CHECK_FALSE(Content::DecodeAudioBank(bytes));
  }
  SECTION("missing end block") {
    bytes[97] = 0;
    CHECK_FALSE(Content::DecodeAudioBank(bytes));
  }
  SECTION("repeat without a valid loop target") {
    bytes[97] = 3;
    Put32(bytes, 68, 32);
    CHECK_FALSE(Content::DecodeAudioBank(bytes));
  }
}

TEST_CASE("Unavailable padding records remain unavailable after export",
          "[audio][bank]") {
  auto bytes = BankBytes();
  Put32(bytes, 20, 64);
  Put32(bytes, 64, 32);
  Put32(bytes, 68, 32);
  const auto unavailable = Content::DecodeAudioBank(bytes);
  REQUIRE(unavailable);
  CHECK_FALSE(unavailable->instruments[0].available);
  CHECK(unavailable->samples[0].pcm.empty());
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(*unavailable, fixture.root));
  CHECK_FALSE(std::filesystem::exists(
      Content::AudioInstrumentPath(fixture.root, 0, 0)));
  const auto restored = Content::LoadAudioBank(fixture.root, 0);
  REQUIRE(restored);
  CHECK_FALSE(restored->instruments[0].available);
}

TEST_CASE("Omitted DMA padding never supplies missing sample bytes",
          "[audio][bank]") {
  auto bytes = BankBytes();
  Put32(bytes, 20, 64);
  CHECK(Content::DecodeAudioBank(bytes));
  bytes[97] = 0;
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
}

TEST_CASE("Unused instrument records can point exactly past the payload",
          "[audio][bank][bank-padding]") {
  auto bytes = BankBytes();
  Put32(bytes, 64, 32);
  Put32(bytes, 68, 32);
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  CHECK_FALSE(bank->instruments[0].available);
  CHECK(bank->samples[0].pcm.empty());
}

TEST_CASE("Unused instrument records recognize only erased DMA tail padding",
          "[audio][bank][bank-padding]") {
  std::array<u8, 144> bytes{};
  const auto original = BankBytes();
  std::ranges::copy(original, bytes.begin());
  Put32(bytes, 20, 64);
  Put32(bytes, 64, 16);
  Put32(bytes, 68, 16);
  std::fill(bytes.begin() + 96, bytes.end(), 0xFF);
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  CHECK_FALSE(bank->instruments[0].available);
  Put32(bytes, 20, 32);
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
  Put32(bytes, 20, 64);
  bytes.back() = 0xFE;
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
  Put32(bytes, 68, 0);
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
}

TEST_CASE("Legacy wave articulations preserve tuning and envelope provenance",
          "[audio][bank][legacy-bank]") {
  const auto bytes = LegacyBankBytes();
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  REQUIRE(bank->instruments.size() == 1);
  const auto& instrument = bank->instruments.front();
  CHECK(instrument.root_note == 72);
  CHECK(instrument.fine_tune == 0);
  CHECK(instrument.adsr_lower == 0x00FF);
  CHECK(instrument.adsr_upper == 0x5FC7);
  Content::AudioLegacyArticulation expected{
      .attack_mode = 1, .sustain_mode = 3, .release_mode = 3};
  for (usize note = 0; note < expected.pitch_table.size(); ++note) {
    expected.pitch_table[note] = static_cast<u32>(
        std::lround(1048576 * std::exp2(static_cast<double>(note) / 12.0)));
  }
  CHECK(instrument.legacy_articulation == expected);
  CHECK(bank->samples[0].pcm.size() == 56);
}

TEST_CASE("Exported legacy instrument provenance survives metadata loading",
          "[audio][bank][legacy-bank]") {
  const auto bank = Content::DecodeAudioBank(LegacyBankBytes());
  REQUIRE(bank);
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(*bank, fixture.root));
  const auto restored = Content::LoadAudioBank(fixture.root, 0);
  REQUIRE(restored);
  CHECK(restored->instruments == bank->instruments);
  CHECK(Articulation(restored->instruments[0]) != nullptr);
}

TEST_CASE("Legacy zero-pitch articulations are explicitly unavailable",
          "[audio][bank][legacy-bank]") {
  auto bytes = LegacyBankBytes();
  std::fill(bytes.begin() + 72, bytes.begin() + 120, 0);
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  CHECK_FALSE(bank->instruments[0].available);
  CHECK(bank->instruments[0].legacy_articulation ==
        Content::AudioLegacyArticulation{
            .attack_mode = 1, .sustain_mode = 3, .release_mode = 3});
  CHECK(bank->samples[0].pcm.empty());
  Put32(bytes, 76, 1048576);
  CHECK_FALSE(Content::DecodeAudioBank(bytes));
}

TEST_CASE("Equal sample and loop offsets do not discard valid ADPCM",
          "[audio][bank][bank-padding]") {
  auto bytes = BankBytes();
  Put32(bytes, 68, 0);
  const auto bank = Content::DecodeAudioBank(bytes);
  REQUIRE(bank);
  CHECK(bank->instruments[0].available);
  CHECK(bank->samples[0].pcm.size() == 56);
}

TEST_CASE("ADPCM predictors round feedback and saturate signed samples",
          "[audio][bank]") {
  auto bytes = BankBytes();
  const std::array<std::array<i16, 3>, 4> expected{
      {{7, 8, 8}, {7, 14, 19}, {7, 12, 12}, {7, 14, 20}}};
  for (usize predictor = 1; predictor <= expected.size(); ++predictor) {
    bytes[80] = static_cast<u8>((predictor << 4) | 12);
    const auto bank = Content::DecodeAudioBank(bytes);
    REQUIRE(bank);
    for (usize sample = 0; sample < expected[predictor - 1].size(); ++sample) {
      CHECK(bank->samples[0].pcm[sample] == expected[predictor - 1][sample]);
    }
  }
}

TEST_CASE("ADPCM feedback saturates both signed sample extremes",
          "[audio][bank]") {
  auto bytes = BankBytes();
  bytes[80] = 0x10;
  bytes[82] = 0x77;
  const auto positive = Content::DecodeAudioBank(bytes);
  REQUIRE(positive);
  CHECK(positive->samples[0].pcm[0] == 28672);
  CHECK(positive->samples[0].pcm[1] == 32767);
  bytes[82] = 0x88;
  const auto negative = Content::DecodeAudioBank(bytes);
  REQUIRE(negative);
  CHECK(negative->samples[0].pcm[0] == -32768);
  CHECK(negative->samples[0].pcm[1] == -32768);
}

TEST_CASE("Exported native bank assets round-trip and regenerate identically",
          "[audio][bank]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  const auto path = Content::AudioInstrumentPath(fixture.root, 0, 0);
  std::ifstream first(path);
  const std::string before{std::istreambuf_iterator<char>(first), {}};
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  std::ifstream second(path);
  const std::string after{std::istreambuf_iterator<char>(second), {}};
  CHECK(before == after);
  const auto restored = Content::LoadAudioBank(fixture.root, 0);
  REQUIRE(restored);
  CHECK(restored->instruments.size() == 1);
  CHECK(restored->instruments[0].root_note == 60);
  CHECK(restored->instruments[0].adsr_upper == 0x5FC4);
  CHECK(std::filesystem::file_size(path.parent_path() / "0.wav") ==
        44 + 441 * 2);
}

TEST_CASE("Native envelope sustains, releases and restarts without old state",
          "[audio][envelope]") {
  Audio::VoiceEnvelope envelope;
  envelope.Start(Audio::DecodeAkaoEnvelope(0x00FF, 0x5FC4));
  for (int frame = 0; frame < 48000; ++frame) envelope.Advance();
  CHECK(envelope.Level() == 32767);
  CHECK_FALSE(envelope.Finished());
  envelope.Release();
  int release_frames = 0;
  while (!envelope.Finished() && release_frames < 48000) {
    envelope.Advance();
    ++release_frames;
  }
  CHECK(release_frames > 1);
  CHECK(release_frames < 100);
  CHECK(envelope.Level() == 0);
  envelope.Start(Audio::DecodeAkaoEnvelope(0x00FF, 0x5FC4));
  CHECK(envelope.Level() == 0);
  CHECK_FALSE(envelope.Finished());
}

TEST_CASE("Native bank metadata rejects malformed bank members",
          "[audio][bank]") {
  BankMetadataFixture bank;
  auto& metadata = bank.metadata;
  std::string_view expected;
  SECTION("version 1 bank") {
    metadata.erase("schema");
    metadata.erase("schema_version");
    metadata["version"] = 1;
    expected = "run VS.Extract authoring";
  }
  SECTION("newer schema version") {
    metadata["schema_version"] = 3;
    expected = "this build reads vs.audio-bank version 2";
  }
  SECTION("bank ID overflow") {
    metadata["bank_id"] = std::numeric_limits<u64>::max();
    expected = "bank_id must be a whole number from 0 to 4294967295";
  }
  SECTION("negative unsigned provenance") {
    metadata["source_destination"] = -1;
    expected = "source_destination must be a whole number";
  }
  SECTION("non-array instruments") {
    metadata["instruments"] = Content::JsonDocument::object();
    expected = "instruments must hold 1 to 256 instruments";
  }
  SECTION("instruments past slot 255") {
    metadata["first_instrument"] = 255;
    metadata["instruments"].push_back(
        Content::JsonDocument(metadata["instruments"][0]));
    expected = "instruments must hold 1 to 1 instruments";
  }
  SECTION("missing field") {
    metadata.erase("first_instrument");
    expected = "first_instrument is missing";
  }
  SECTION("another bank's ID") {
    metadata["bank_id"] = 1;
    expected = "bank_id is 1, not its directory's 0";
  }
  SECTION("non-object metadata") {
    metadata = Content::JsonDocument::array();
    expected = "bank.json must be an object";
  }
  const auto error = bank.LoadError();
  CAPTURE(error);
  CHECK(error.contains(expected));
}

TEST_CASE("Native bank metadata rejects malformed instruments and overflow",
          "[audio][bank]") {
  BankMetadataFixture bank;
  auto& instrument = bank.metadata["instruments"][0];
  auto& envelope = instrument["envelope"];
  std::string_view expected;
  SECTION("signed instrument overflow") {
    instrument["fine_tune"] = 32768;
    expected = "instruments[0].fine_tune must be a whole number from -32768";
  }
  SECTION("signed instrument underflow") {
    instrument["root_note"] = -32769;
    expected = "root_note must be a whole number";
  }
  SECTION("fractional instrument") {
    instrument["root_note"] = 1.5;
    expected = "root_note must be a whole number";
  }
  SECTION("envelope rate overflow") {
    envelope["attack_rate"] = 128;
    expected = "envelope.attack_rate must be a whole number from 0 to 127";
  }
  SECTION("unknown envelope curve") {
    envelope["release_curve"] = "logarithmic";
    expected = "release_curve must be linear or exponential";
  }
  SECTION("numbered envelope direction") {
    envelope["sustain_direction"] = 1;
    expected = "sustain_direction must be a string";
  }
  SECTION("packed envelope word") {
    instrument["adsr_upper"] = 0x5FC4;
    expected = "has an unknown member 'adsr_upper'";
  }
  SECTION("non-boolean availability") {
    instrument["available"] = 1;
    expected = "available must be true or false";
  }
  SECTION("short pitch table") {
    instrument["akao3_articulation"] = {
        {"pitch_table", std::vector<u32>(11, 1048576)},
        {"attack_mode", "linear-increase"},
        {"sustain_mode", "linear-decrease"},
        {"release_mode", "linear-decrease"}};
    expected = "pitch_table must hold 12 whole numbers";
  }
  SECTION("unknown articulation mode") {
    instrument["akao3_articulation"] = {
        {"pitch_table", std::vector<u32>(12, 1048576)},
        {"attack_mode", "linear-increase"},
        {"sustain_mode", "linear-decrease"},
        {"release_mode", "fast"}};
    expected = "release_mode must be direct, linear-increase";
  }
  const auto error = bank.LoadError();
  CAPTURE(error);
  CHECK(error.contains(expected));
}

TEST_CASE("Sound bank envelopes name every ADSR bit the SPU reads",
          "[audio][bank]") {
  Content::AudioBank bank;
  bank.instruments.resize(1);
  auto& instrument = bank.instruments.front();
  for (int bit = 0; bit < 32; ++bit) {
    CAPTURE(bit);
    instrument.adsr_lower = bit < 16 ? static_cast<u16>(1U << bit) : 0;
    instrument.adsr_upper = bit < 16 ? 0 : static_cast<u16>(1U << (bit - 16));
    const auto json = Content::AudioBankJson(bank);
    if (bit == 16 + 13) {
      REQUIRE_FALSE(json);
      CHECK(json.error().contains("sets bit 13, which has no member"));
      continue;
    }
    REQUIRE(json);
    const auto restored = Content::AudioBankOf(*json, "bank");
    REQUIRE(restored);
    CHECK(restored->instruments == bank.instruments);
  }
}

TEST_CASE("Sound bank documents match their schema fixture both ways",
          "[audio][bank]") {
  const auto bank = SampleSoundBank();
  const auto fixture = AudioFixtureJson("sample-sound-bank.json");
  const auto written = Content::AudioBankJson(bank);
  REQUIRE(written);
  CHECK(*written == fixture);
  const auto read = Content::AudioBankOf(fixture, "sample bank");
  REQUIRE(read);
  CHECK(read->id == bank.id);
  CHECK(read->first_instrument == bank.first_instrument);
  CHECK(read->source_destination == bank.source_destination);
  CHECK(read->instruments == bank.instruments);
}

TEST_CASE("Noise is shared, pitch independent, and needs no sample program",
          "[audio][noise]") {
  Audio::VoiceEngine engine;
  Audio::VoiceControls controls;
  controls.noise = true;
  controls.envelope = Audio::DecodeAkaoEnvelope(0x00FF, 0x5FC4);
  controls.right = 0;
  controls.rate = 0;
  StartVoice(engine, 0, controls);
  controls.left = 0;
  controls.right = 1;
  controls.rate = 4;
  StartVoice(engine, 1, controls);
  engine.SetNoiseClock(63);
  std::array<float, 400> frames{};
  RenderTick(engine, frames);
  CheckStereoAudible(frames);
  for (usize frame = 0; frame < 200; ++frame) {
    CHECK(frames[frame * 2] == frames[frame * 2 + 1]);
  }
  CHECK(engine.EnvelopeLevel(0) > 0);
  engine.NoteOff(0);
  engine.NoteOff(1);
  for (int tick = 0; tick < 20; ++tick) RenderTick(engine, frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) == 0);
}

TEST_CASE("Noise reset and clock changes are deterministic", "[audio][noise]") {
  Audio::VoiceEngine engine;
  Audio::VoiceControls controls;
  controls.noise = true;
  controls.envelope = Audio::DecodeAkaoEnvelope(0x00FF, 0x5FC4);
  std::array<float, 400> first{}, reset{}, slow{};
  StartVoice(engine, 0, controls);
  engine.SetNoiseClock(63);
  RenderTick(engine, first);
  engine.Reset();
  StartVoice(engine, 0, controls);
  engine.SetNoiseClock(63);
  RenderTick(engine, reset);
  CHECK(first == reset);
  engine.SetNoiseClock(0);
  RenderTick(engine, slow);
  CHECK(first != slow);
}

TEST_CASE("Production noise and reverb remain audible through a control stall",
          "[audio][noise][reverb][device]") {
  AudioDeviceFixture fixture;
  TestsNativeNoiseChannel();
  {
    OutputProbe probe(fixture.source.get());
    probe.Wait();
    const auto tail = std::span(probe.samples).last(4800);
    CheckStereoAudible(tail);
    CHECK(std::ranges::all_of(tail, [](float sample) {
      return std::isfinite(sample) && std::abs(sample) < 1;
    }));
  }
  CHECK(VS::Audio::Driver::OutputVoiceEnvelope(0) > 0);
  VS::Audio::Driver::ResetVoiceOutput();
}

TEST_CASE("FM uses the preceding envelope-scaled voice before speaker gains",
          "[audio][fm]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine modulated, audible, dry;
  auto source = fixture.Controls();
  source.left = source.right = 0;
  StartVoice(modulated, 0, source);
  StartVoice(dry, 0, source);
  source.right = 1;
  StartVoice(audible, 0, source);
  auto carrier = fixture.Controls();
  carrier.right = 0;
  StartVoice(dry, 1, carrier);
  carrier.frequency_modulation = true;
  StartVoice(modulated, 1, carrier);
  StartVoice(audible, 1, carrier);
  std::array<float, 400> fm{}, speaker{}, unmodulated{};
  for (int tick = 0; tick < 10; ++tick) {
    RenderTick(modulated, fm);
    RenderTick(audible, speaker);
    RenderTick(dry, unmodulated);
  }
  double difference = 0;
  for (usize frame = 0; frame < 200; ++frame) {
    CHECK(fm[frame * 2] == speaker[frame * 2]);
    difference += std::abs(fm[frame * 2] - unmodulated[frame * 2]);
  }
  CHECK(difference > 1);
  CHECK(Energy(fm, 0) > 0.01);
  CHECK(Energy(fm, 1) == 0);
}

TEST_CASE("Production mono includes reverb and can restore stereo tails",
          "[audio][reverb][mono]") {
  AudioDeviceFixture fixture;
  TestsNativeNoiseChannel();
  TestsNativeMonoOutput(1);
  {
    OutputProbe probe(fixture.source.get());
    probe.Wait();
    const auto tail = std::span(probe.samples).last(4800);
    double difference = 0;
    for (usize frame = 0; frame < tail.size(); frame += 2) {
      difference += std::abs(tail[frame] - tail[frame + 1]);
    }
    CheckStereoAudible(tail);
    CHECK(difference == 0);
  }
  TestsNativeMonoOutput(0);
  {
    OutputProbe probe(fixture.source.get());
    probe.Wait();
    const auto tail = std::span(probe.samples).last(4800);
    double difference = 0;
    for (usize frame = 0; frame < tail.size(); frame += 2) {
      difference += std::abs(tail[frame] - tail[frame + 1]);
    }
    CHECK(difference > 0.01);
  }
  VS::Audio::Driver::ResetVoiceOutput();
}

TEST_CASE("Voice zero ignores FM and zero pitch holds the current sample",
          "[audio][fm]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine plain, modulated;
  auto controls = fixture.Controls();
  StartVoice(plain, 0, controls);
  controls.frequency_modulation = true;
  StartVoice(modulated, 0, controls);
  std::array<float, 400> first{}, second{};
  for (int tick = 0; tick < 10; ++tick) {
    RenderTick(plain, first);
    RenderTick(modulated, second);
  }
  CHECK(first == second);
  controls.rate = 0;
  modulated.Configure(0, controls);
  RenderTick(modulated, second);
  for (const auto value : second) CHECK(value == first.back());
  controls.rate = 1;
  modulated.Configure(0, controls);
  RenderTick(modulated, second);
  CHECK(second.front() != second.back());
}

TEST_CASE("FM clamps positive modulation at the original maximum pitch",
          "[audio][fm]") {
  AudioFixture fixture;
  fixture.bank.instruments.push_back(fixture.bank.instruments.front());
  auto constant = fixture.bank.samples.front();
  std::ranges::fill(constant.pcm, 32767);
  fixture.bank.samples.push_back(std::move(constant));
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine modulated, plain;
  auto source = fixture.Controls();
  source.instrument = Content::AudioInstrumentPath(fixture.root, 0, 1);
  source.left = source.right = 0;
  StartVoice(modulated, 0, source);
  auto carrier = fixture.Controls();
  carrier.rate = 4;
  StartVoice(plain, 1, carrier);
  carrier.frequency_modulation = true;
  StartVoice(modulated, 1, carrier);
  std::array<float, 400> first{}, second{};
  for (int tick = 0; tick < 10; ++tick) {
    RenderTick(plain, first);
    RenderTick(modulated, second);
    CHECK(first == second);
  }
}

TEST_CASE("Noise mode can toggle without losing a prepared sample or envelope",
          "[audio][noise]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine switched, plain;
  auto controls = fixture.Controls();
  StartVoice(switched, 0, controls);
  StartVoice(plain, 0, controls);
  std::array<float, 400> first{}, second{};
  RenderTick(switched, first);
  RenderTick(plain, second);
  CHECK(first == second);
  controls.noise = true;
  switched.Configure(0, controls);
  switched.SetNoiseClock(63);
  RenderTick(switched, first);
  RenderTick(plain, second);
  CHECK(first != second);
  controls.noise = false;
  switched.Configure(0, controls);
  RenderTick(switched, first);
  RenderTick(plain, second);
  CHECK(first == second);
  CHECK(switched.EnvelopeLevel(0) == plain.EnvelopeLevel(0));
}

TEST_CASE("Every shipped reverb preset has a finite, distinct impulse response",
          "[audio][reverb]") {
  std::array<double, 10> energy{};
  for (usize preset = 1; preset < energy.size(); ++preset) {
    auto reverb = std::make_unique<Audio::Reverb>();
    reverb->Configure({static_cast<Audio::ReverbPreset>(preset), true, 1, 1},
                      true);
    bool finite = true;
    usize peak_frame = 0;
    float peak = 0;
    for (usize frame = 0; frame < 96000; ++frame) {
      const auto wet = reverb->Process({frame == 0 ? 0.5F : 0, 0});
      finite &= std::isfinite(wet.left) && std::isfinite(wet.right);
      energy[preset] += wet.left * wet.left + wet.right * wet.right;
      if (std::abs(wet.left) > peak) {
        peak = std::abs(wet.left);
        peak_frame = frame;
      }
    }
    CHECK(finite);
    CHECK(peak < 1);
    CHECK(energy[preset] > 0.001);
    if (preset == static_cast<usize>(Audio::ReverbPreset::kDelay)) {
      CHECK(peak_frame >= 35660);
      CHECK(peak_frame <= 35685);
    }
  }
  for (usize preset = 2; preset < energy.size(); ++preset) {
    CHECK(energy[preset] != energy[preset - 1]);
  }
}

TEST_CASE("Reverb depth is signed stereo gain and preset changes clear tails",
          "[audio][reverb]") {
  auto full = std::make_unique<Audio::Reverb>();
  auto scaled = std::make_unique<Audio::Reverb>();
  Audio::ReverbControls controls{Audio::ReverbPreset::kStudioSmall, true, 1, 1};
  full->Configure(controls, true);
  controls.left = 0.5F;
  controls.right = -0.25F;
  scaled->Configure(controls, true);
  double difference = 0;
  double energy = 0;
  for (usize frame = 0; frame < 16000; ++frame) {
    const Audio::StereoSample input{frame < 100 ? 0.2F : 0, 0};
    const auto original = full->Process(input);
    const auto wet = scaled->Process(input);
    difference += std::abs(wet.left - original.left * 0.5F) +
                  std::abs(wet.right + original.right * 0.25F);
    energy += wet.left * wet.left + wet.right * wet.right;
  }
  CHECK(difference == 0);
  CHECK(energy > 0.01);
  controls.preset = Audio::ReverbPreset::kHall;
  scaled->Configure(controls, false);
  double stale = 0;
  for (int frame = 0; frame < 48000; ++frame) {
    const auto wet = scaled->Process({});
    stale += wet.left * wet.left + wet.right * wet.right;
  }
  CHECK(stale == 0);
}

TEST_CASE("Disabled reverb cannot record new input into its delay network",
          "[audio][reverb]") {
  auto reverb = std::make_unique<Audio::Reverb>();
  Audio::ReverbControls controls{Audio::ReverbPreset::kHall, false, 1, 1};
  reverb->Configure(controls, true);
  double energy = 0;
  for (int frame = 0; frame < 48000; ++frame) {
    const auto wet = reverb->Process({frame < 1000 ? 0.5F : 0, 0});
    energy += wet.left * wet.left + wet.right * wet.right;
  }
  CHECK(energy == 0);
  controls.enabled = true;
  reverb->Configure(controls, false);
  for (int frame = 0; frame < 48000; ++frame) {
    const auto wet = reverb->Process({});
    energy += wet.left * wet.left + wet.right * wet.right;
  }
  CHECK(energy == 0);
}

TEST_CASE("Native reverb sends survive note stops but never playback reset",
          "[audio][reverb]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  engine.SetReverb({Audio::ReverbPreset::kStudioSmall, true, 0.5F, 0.5F});
  auto controls = fixture.Controls();
  controls.reverb = true;
  StartVoice(engine, 0, controls);
  std::array<float, 400> frames{};
  for (int tick = 0; tick < 30; ++tick) RenderTick(engine, frames);
  engine.Stop(0);
  RenderTick(engine, frames);
  CheckStereoAudible(frames);
  engine.Reset();
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) == 0);
  VS::Audio::Driver::ResetVoiceOutput();
  VS::Audio::Driver::SetOutputReverbMode(4);
  CHECK(VS::Audio::Driver::OutputReverbMode() == 4);
  VS::Audio::Driver::ResetVoiceOutput();
  CHECK(VS::Audio::Driver::OutputReverbMode() == 0);
}

TEST_CASE("sfizz preserves measured pitch, loop playback and the output clock",
          "[audio][synth]") {
  const bool unicode_path = GENERATE(false, true);
  AudioFixture fixture(unicode_path);
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartStereoPair(engine, fixture);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  for (int tick = 0; tick < 24; ++tick) RenderTick(engine, frames);
  std::array<int, 2> crossings{};
  std::array<float, 2> previous{};
  usize rendered_frames = 0;
  usize nonfinite_samples = 0;
  for (int tick = 0; tick < 240; ++tick) {
    RenderTick(engine, frames);
    rendered_frames += frames.size() / 2;
    for (usize index = 0; index < frames.size(); ++index) {
      const auto channel = index % 2;
      if (previous[channel] <= 0 && frames[index] > 0) ++crossings[channel];
      previous[channel] = frames[index];
      if (!std::isfinite(frames[index])) ++nonfinite_samples;
    }
  }
  CHECK(rendered_frames == Audio::VoiceEngine::kSampleRate);
  CHECK(nonfinite_samples == 0);
  CHECK(std::abs(crossings[0] - 400) <= 1);
  CHECK(std::abs(crossings[1] - 800) <= 1);
}

TEST_CASE("Device demand sustains real voices while the control thread waits",
          "[audio][device][stall]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartVoice(engine, 0, fixture.Controls());
  AudioDeviceFixture output;
  OutputProbe probe(output.source.get());
  bool demand = true;
  SECTION("device renders during a one-second control-thread stall") {
    REQUIRE(output.device.RenderFrom(engine));
    engine.CommitTick();
  }
  SECTION("push-only negative control runs out of samples") {
    demand = false;
    std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
    RenderTick(engine, frames);
    output.device.Submit(frames);
  }
  probe.Wait();
  constexpr usize kWarmupSamples =
      static_cast<usize>(Audio::AudioDevice::SampleRate) / 10 * 2;
  constexpr usize kBlockSamples = Audio::VoiceEngine::kFramesPerTick * 2;
  for (usize offset = kWarmupSamples; offset + kBlockSamples <= probe.count;
       offset += kBlockSamples) {
    const auto block = std::span(probe.samples).subspan(offset, kBlockSamples);
    if (demand) {
      CheckStereoAudible(block);
    } else {
      CHECK(Energy(block, 0) == 0);
      CHECK(Energy(block, 1) == 0);
    }
  }
}

TEST_CASE("Voice commands preserve tick boundaries and pending envelopes",
          "[audio][synth][commands]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartVoice(engine, 0, fixture.Controls());
  engine.CommitTick();
  CHECK(engine.EnvelopeLevel(0) > 0);
  engine.Stop(0);
  engine.CommitTick();
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  engine.Render(frames);
  CheckStereoAudible(frames);
  engine.Render(frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) == 0);
}

TEST_CASE("Preparing replacement programs does not interrupt another voice",
          "[audio][device][stall]") {
  AudioFixture fixture;
  fixture.bank.instruments.push_back(fixture.bank.instruments.front());
  fixture.bank.samples.push_back(fixture.bank.samples.front());
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartStereoPair(engine, fixture);
  engine.CommitTick();
  AudioDeviceFixture output;
  REQUIRE(output.device.RenderFrom(engine));
  OutputProbe probe(output.source.get());
  REQUIRE(SDL_ResumeAudioDevice(probe.device));
  auto controls = fixture.Controls();
  controls.right = 0;
  for (usize index = 0; index < 50; ++index) {
    controls.instrument =
        Content::AudioInstrumentPath(fixture.root, 0, index % 2);
    StartVoice(engine, 0, controls);
    engine.CommitTick();
  }
  probe.Wait();
  for (usize offset = 9600; offset + 400 <= probe.count; offset += 400) {
    CHECK(Energy(std::span(probe.samples).subspan(offset, 400), 1) > 0.01);
  }
}

TEST_CASE("Rendering never consumes a partially prepared control tick",
          "[audio][synth][commands]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  StartVoice(engine, 0, fixture.Controls());
  engine.Render(frames);
  CHECK(Energy(frames, 0) == 0);
  RenderTick(engine, frames);
  CheckStereoAudible(frames);
  engine.Stop(0);
  engine.Render(frames);
  CheckStereoAudible(frames);
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) == 0);
}

TEST_CASE("Demand rendering resets and reopens without stale voices",
          "[audio][device][stall]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartVoice(engine, 0, fixture.Controls());
  engine.CommitTick();
  AudioDeviceFixture output;
  REQUIRE(output.device.RenderFrom(engine));
  {
    OutputProbe probe(output.source.get());
    probe.Wait();
    CHECK(Energy(std::span(probe.samples).subspan(9600), 0) > 1);
    engine.Reset();
    output.device.Clear();
    probe.count = 0;
    probe.Wait();
    CHECK(Energy(probe.samples, 0) == 0);
    CHECK(Energy(probe.samples, 1) == 0);
  }
  output.Reopen();
  StartVoice(engine, 0, fixture.Controls());
  engine.CommitTick();
  REQUIRE(output.device.RenderFrom(engine));
  OutputProbe restarted(output.source.get());
  restarted.Wait();
  CHECK(Energy(std::span(restarted.samples).subspan(9600), 0) > 1);
}

namespace {
SDL_Event AudioDeviceEvent(SDL_EventType type, SDL_AudioDeviceID which,
                           bool recording = false) {
  SDL_Event event{};
  event.adevice.type = type;
  event.adevice.which = which;
  event.adevice.recording = recording;
  return event;
}

// Points the native mix capture at a path that cannot be created, so the next
// AudioDevice::Open fails, and clears it afterwards.
struct FailingCapture {
  FailingCapture() {
    const auto path = std::filesystem::temp_directory_path() /
                      "vs-audio-missing-directory" / "capture.f32";
    REQUIRE(_putenv_s("VS_AUDIO_CAPTURE", path.string().c_str()) == 0);
  }
  ~FailingCapture() {
    if (_putenv_s("VS_AUDIO_CAPTURE", "") != 0) {
      std::fputs("audio capture override could not be cleared\n", stderr);
      std::abort();
    }
  }
  FailingCapture(const FailingCapture&) = delete;
  FailingCapture& operator=(const FailingCapture&) = delete;
};

// Removes the source's output, after a foreign removal that must be ignored,
// and checks that the device reopened and unbound the source.
void RemoveAndCheckReopened(AudioDeviceFixture& output) {
  const SDL_AudioDeviceID removed =
      SDL_GetAudioStreamDevice(output.source.get());
  REQUIRE(removed != 0);
  output.device.HandleEvent(
      AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, removed + 1000));
  CHECK(SDL_GetAudioStreamDevice(output.source.get()) == removed);
  output.device.HandleEvent(
      AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, removed));
  REQUIRE(output.device.IsOpen());
  CHECK_FALSE(output.device.IsLost());
  CHECK(Audio::AudioDevice::Primary() == &output.device);
  // Sources bound to the removed output are unbound, not left dangling.
  CHECK(SDL_GetAudioStreamDevice(output.source.get()) == 0);
  output.Pause();
  CHECK(SDL_GetAudioStreamDevice(output.source.get()) != removed);
}

void CheckLostOutputIsInert(Audio::AudioDevice& device) {
  REQUIRE_FALSE(device.IsOpen());
  CHECK(device.IsLost());
  CHECK(Audio::AudioDevice::Primary() == nullptr);
  CHECK(device.OpenSource(37800, 1) == nullptr);
  const std::array<float, Audio::AudioDevice::Channels> silence{};
  device.Submit(silence);
  device.Pump();
  device.Clear();
  CHECK(device.QueuedBytes() == 0);
}

// A deliberate close is not a loss: teardown is final and repeatable.
void CheckCloseIsFinal(AudioDeviceFixture& output) {
  output.source.reset();
  output.device.Close();
  output.device.Close();
  CHECK(Audio::AudioDevice::Primary() == nullptr);
  output.device.HandleEvent(AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_ADDED, 1));
  CHECK_FALSE(output.device.IsOpen());
}
}  // namespace

TEST_CASE("A replacement device stays suspended until focus returns",
          "[audio][device][loss][cadence]") {
  AudioDeviceFixture output;
  REQUIRE(output.device.SetPaused(true));
  const auto removed = SDL_GetAudioStreamDevice(output.source.get());
  output.device.HandleEvent(
      AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, removed));
  output.source.reset(output.device.OpenSource(37800, 1));
  REQUIRE(output.source != nullptr);
  const auto replacement = SDL_GetAudioStreamDevice(output.source.get());
  REQUIRE(replacement != removed);
  CHECK(SDL_AudioDevicePaused(replacement));
  REQUIRE(output.device.SetPaused(false));
  CHECK_FALSE(SDL_AudioDevicePaused(replacement));
}

TEST_CASE("A removed output reopens and keeps the voice engine playing",
          "[audio][device][loss]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartVoice(engine, 0, fixture.Controls());
  engine.CommitTick();
  AudioDeviceFixture output;
  REQUIRE(output.device.RenderFrom(engine));
  RemoveAndCheckReopened(output);
  // TickVoiceOutput reattaches the renderer; the voice was not reset.
  REQUIRE(output.device.RenderFrom(engine));
  OutputProbe probe(output.source.get());
  probe.Wait();
  CHECK(Energy(std::span(probe.samples).subspan(9600), 0) > 1);
}

TEST_CASE("An output that cannot reopen waits for an added playback device",
          "[audio][device][loss]") {
  AudioDeviceFixture output;
  const SDL_AudioDeviceID removed =
      SDL_GetAudioStreamDevice(output.source.get());
  REQUIRE(removed != 0);
  {
    const FailingCapture failing;
    output.device.HandleEvent(
        AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED, removed));
  }
  CheckLostOutputIsInert(output.device);
  output.device.HandleEvent(
      AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_ADDED, 1, true));
  CHECK_FALSE(output.device.IsOpen());
  output.device.HandleEvent(AudioDeviceEvent(SDL_EVENT_AUDIO_DEVICE_ADDED, 1));
  REQUIRE(output.device.IsOpen());
  CHECK_FALSE(output.device.IsLost());
  CHECK(Audio::AudioDevice::Primary() == &output.device);
  CHECK_FALSE(output.device.Open());
  CheckCloseIsFinal(output);
}

TEST_CASE("Skipped intros drain voice commands before returning to SDL demand",
          "[audio][device][boss-intro]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  AudioDeviceFixture output;
  REQUIRE(output.device.RenderFrom(engine));
  REQUIRE(output.device.SetSkipping(true));
  const auto queued = output.device.QueuedBytes();
  StartVoice(engine, 0, fixture.Controls());
  for (int tick = 0; tick < 4200; ++tick) {
    engine.CommitTick();
    output.device.Pump();
  }
  CHECK(output.device.QueuedBytes() == queued);
  REQUIRE(output.device.SetSkipping(false));
  OutputProbe probe(output.source.get());
  probe.Wait();
  CHECK(Energy(std::span(probe.samples).subspan(9600), 0) > 1);
}

TEST_CASE("Reset discards queued programs and supports command-ring reuse",
          "[audio][synth][commands]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  StartVoice(engine, 0, fixture.Controls());
  engine.CommitTick();
  engine.Reset();
  engine.Render(frames);
  CHECK(Energy(frames, 0) == 0);
  StartVoice(engine, 0, fixture.Controls());
  for (int tick = 0; tick < 4200; ++tick) {
    engine.CommitTick();
    engine.Render(frames);
  }
  CheckStereoAudible(frames);
}

TEST_CASE("sfizz overlapping voices release independently", "[audio][synth]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  StartStereoPair(engine, fixture);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  RenderTick(engine, frames);
  RenderTick(engine, frames);
  CheckStereoAudible(frames);
  for (int tick = 0; tick < 240; ++tick) RenderTick(engine, frames);
  CheckStereoAudible(frames);
  CHECK(engine.EnvelopeLevel(0) > 0);
  engine.NoteOff(0);
  RenderTick(engine, frames);
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) > 0.01);
  CHECK(engine.EnvelopeLevel(0) == 0);
}

TEST_CASE("Native voice reset clears playback and can restart with mono gains",
          "[audio][synth]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  auto controls = fixture.Controls();
  controls.right = 0;
  StartVoice(engine, 0, controls);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  RenderTick(engine, frames);
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) > 0.01);
  CHECK(Energy(frames, 1) == 0);
  engine.Reset();
  engine.Render(frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) == 0);

  controls.left = controls.right = 1;
  StartVoice(engine, 0, controls);
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) > 0.01);
  CHECK(Energy(frames, 0) == Energy(frames, 1));
}

TEST_CASE("Missing SFZ fails instead of replaying the previous instrument",
          "[audio][synth]") {
  AudioFixture fixture;
  REQUIRE(Content::ExportAudioBank(fixture.bank, fixture.root));
  Audio::VoiceEngine engine;
  auto controls = fixture.Controls();
  StartVoice(engine, 0, controls);
  std::array<float, Audio::VoiceEngine::kFramesPerTick * 2> frames{};
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) > 0.01);
  controls.instrument = fixture.root / "missing.sfz";
  engine.Configure(0, controls);
  CHECK_FALSE(engine.NoteOn(0));
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) == 0);
  CHECK(Energy(frames, 1) == 0);
  StartVoice(engine, 0, fixture.Controls());
  RenderTick(engine, frames);
  CHECK(Energy(frames, 0) > 0.01);
}

TEST_CASE("Accelerated native audio drains every tick and bounds speaker PCM",
          "[audio][device][accelerated]") {
  bool stereo = false;
  SECTION("mono source") {}
  SECTION("stereo source") { stereo = true; }
  AudioDeviceFixture output(false);
  StreamFixture fixture(stereo, true);
  CHECK_FALSE(output.device.IsRealtime());
  fixture.BindAndPlay();
  constexpr int kTicks = 4096;
  VS::i32 maximum_queued = 0;
  for (int tick = 0; tick < kTicks; ++tick) {
    StreamFixture::Tick();
    const auto queued = output.device.QueuedBytes();
    REQUIRE(queued >= 0);
    maximum_queued = std::max(maximum_queued, queued);
  }
  constexpr usize kMaximumFrames =
      Audio::AudioDevice::SampleRate / 4 + Audio::VoiceEngine::kFramesPerTick;
  constexpr auto kMaximumBytes =
      static_cast<VS::i32>(kMaximumFrames * kFrameBytes);
  CHECK(maximum_queued <= kMaximumBytes);
  CHECK(VS::Audio::Driver::OutputVoiceActive(22));
  CHECK(VS::Audio::Driver::OutputVoiceActive(23));
  OutputProbe probe(output.source.get());
  probe.Wait();
  CHECK(Energy(probe.samples, 0) > 0.1);
  CHECK(Energy(probe.samples, 1) > 0.1);
}

namespace {
struct LfoSourceFixture {
  decltype(std::to_array(VS::Audio::Seq::kLfoWaveforms)) saved =
      std::to_array(VS::Audio::Seq::kLfoWaveforms);
  VS::Audio::MusicConfig* saved_config = VS::Audio::Seq::activeMusicConfig;
  VS::Core::LogObserver saved_observer = VS::Core::SetLogObserver({});
  VS::Audio::MusicConfig config{};
  VS::Audio::SeqChannel channel{};
  std::array<std::int16_t, 5> wave{1000, -1000, 0, 0, -2};
  std::array<unsigned char, 3> command{};

  LfoSourceFixture() {
    config.master_volume = 0x7F0000;
    VS::Audio::Seq::activeMusicConfig = &config;
    for (const int shape : {65, 128, 255}) {
      VS::Audio::Seq::kLfoWaveforms[shape] = wave.data();
    }
    Reset();
  }

  ~LfoSourceFixture() {
    std::copy(saved.begin(), saved.end(), VS::Audio::Seq::kLfoWaveforms);
    VS::Audio::Seq::activeMusicConfig = saved_config;
    VS::Core::SetLogObserver(std::move(saved_observer));
  }

  void Reset() {
    channel = {};
    channel.volume = 0x40000000;
    channel.volume_balance = 0x7F00;
    channel.pitch_base = 0x1000;
    channel.vibrato_depth = 0x4000;
  }

  void Enable(int kind, int shape, int rate) {
    command = {255, static_cast<unsigned char>(rate),
               static_cast<unsigned char>(shape)};
    if (kind == 2) {
      command = {static_cast<unsigned char>(rate),
                 static_cast<unsigned char>(shape), 0};
    }
    channel.program_counter = command.data();
    if (kind == 0) {
      VS::Audio::Seq::LiveEnableVibrato(&channel, 1);
    } else if (kind == 1) {
      VS::Audio::Seq::LiveEnableTremolo(&channel, 1);
    } else {
      VS::Audio::Seq::LiveEnableAutoPan(&channel, 1);
    }
  }

  std::array<int, 4> Settings(int kind) const {
    if (kind == 0) {
      return {channel.vibrato_delay, channel.vibrato_rate,
              channel.vibrato_rate_counter, channel.vibrato_shape};
    }
    if (kind == 1) {
      return {channel.tremolo_delay, channel.tremolo_rate,
              channel.tremolo_rate_counter, channel.tremolo_shape};
    }
    return {0, channel.auto_pan_rate, channel.auto_pan_rate_counter,
            channel.auto_pan_shape};
  }

  std::int16_t* Cursor(int kind) const {
    if (kind == 0) return channel.vibrato_wave;
    if (kind == 1) return channel.tremolo_wave;
    return channel.auto_pan_wave;
  }

  void CheckEnabled(int kind, int shape, int rate) const {
    const std::array<int, 4> expected{kind == 2 ? 0 : 255,
                                      rate == 0 ? 256 : rate, 1, shape};
    CHECK(Settings(kind) == expected);
    CHECK(Cursor(kind) == wave.data());
    CHECK(channel.update_flags == (1u << kind));
    CHECK(channel.program_counter == command.data() + (kind == 2 ? 2 : 3));
  }

  void CheckRefused(int kind, const std::array<int, 4>& before,
                    std::int16_t* cursor) const {
    CHECK(Settings(kind) == before);
    CHECK(Cursor(kind) == cursor);
    CHECK(channel.update_flags == 0x1000);
    CHECK(channel.program_counter == command.data() + (kind == 2 ? 2 : 3));
  }

  void Step() { VS::Audio::Mixer::LiveUpdateMusicChannelModulation(&channel); }

  void CheckPhase(int step, int depth) const {
    CHECK(channel.auto_pan_wave == wave.data() + ((step & 1) ? 2 : 1));
    CHECK(channel.auto_pan_offset == (depth == 0 ? 0 : ((step & 1) ? -4 : 3)));
  }

  void CheckDisabled() {
    auto* cursor = channel.auto_pan_wave;
    VS::Audio::Seq::LiveDisableAutoPan(&channel, 1);
    CHECK((channel.update_flags & VS::Audio::Seq::kAutoPanActive) == 0);
    CHECK(channel.auto_pan_offset == 0);
    Step();
    CHECK(channel.auto_pan_wave == cursor);
  }
};
}  // namespace

TEST_CASE("All LFO enables preserve unsigned byte selectors and timing",
          "[audio][modulation][lfo-source]") {
  LfoSourceFixture fixture;
  const int parameters[][2] = {{65, 0}, {128, 128}, {255, 255}};
  for (int kind = 0; kind < 3; ++kind) {
    for (const auto& parameter : parameters) {
      CAPTURE(kind, parameter[0], parameter[1]);
      fixture.Reset();
      fixture.Enable(kind, parameter[0], parameter[1]);
      fixture.CheckEnabled(kind, parameter[0], parameter[1]);
    }
  }
}

TEST_CASE(
    "LFO loops retain phase at zero depth and across disable and re-enable",
    "[audio][modulation][lfo-source]") {
  LfoSourceFixture fixture;
  int depth = 0;
  SECTION("zero depth still advances the original cursor") {}
  SECTION("nonzero depth retains the actual sample signal") { depth = 127; }
  fixture.Enable(2, 65, 1);
  fixture.channel.auto_pan_depth = static_cast<std::uint16_t>(depth << 8);
  for (int step = 0; step < 8; ++step) {
    fixture.Step();
    fixture.CheckPhase(step, depth);
  }
  fixture.CheckDisabled();
  fixture.Enable(2, 65, 1);
  fixture.CheckEnabled(2, 65, 1);
}

TEST_CASE("Unavailable LFO selections error before changing active modulation",
          "[audio][modulation][lfo-source]") {
  int errors = 0;
  LfoSourceFixture fixture;
  VS::Core::SetLogObserver([&errors](const VS::Core::LogRecord& record) {
    if (record.channel == "audio.lfo" &&
        record.level == VS::Core::LogLevel::Error) {
      ++errors;
    }
  });
  VS::Audio::Seq::kLfoWaveforms[65] = nullptr;
  for (int kind = 0; kind < 3; ++kind) {
    fixture.Reset();
    fixture.channel.update_flags = 0x1000;
    fixture.channel.vibrato_wave = fixture.channel.tremolo_wave =
        fixture.channel.auto_pan_wave = fixture.wave.data() + 1;
    const auto before = fixture.Settings(kind);
    auto* cursor = fixture.Cursor(kind);
    fixture.Enable(kind, 65, 1);
    fixture.CheckRefused(kind, before, cursor);
  }
  CHECK(VS::Audio::Seq::LfoWaveform(256) == nullptr);
  CHECK(errors == 4);
}
