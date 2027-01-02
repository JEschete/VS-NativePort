#include "Audio/XaPlayback.hpp"

#include <SDL3/SDL.h>
#include <dr_flac.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Audio/Control/SoundControl.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/SoundControlLive.hpp"
#include "Audio/XaMix.hpp"
#include "Audio/XaMixLive.hpp"
#include "Content/AudioStream.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReader.hpp"
#include "Core/Log.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/Paths.hpp"

namespace {
constexpr unsigned kMaximumVolume = 0x7FFF;
constexpr unsigned kMono = 2;
constexpr unsigned kInactiveMarker = 128;
constexpr unsigned kSampleBits = 16;
constexpr unsigned kMinimumRate = 8000;
constexpr unsigned kMaximumRate = 192000;
constexpr VS::usize kBlockFrames = 1024;
constexpr float kVolumeUnity = 32768;
constexpr float kMixUnity = 128;
constexpr unsigned kRouteBits = 8;
constexpr unsigned kRouteMask = 0xFF;
constexpr unsigned kVolumeShift = 32;
// Byte positions of the four routes in the packed controls.
constexpr unsigned kLeftToLeft = 0;
constexpr unsigned kLeftToRight = 1;
constexpr unsigned kRightToLeft = 2;
constexpr unsigned kRightToRight = 3;
std::uint32_t discMixVolume = VS::Audio::kDefaultDiscMixVolume;

// Volume in bits 32-47 and the four routes in bits 0-31, so the audio thread
// reads one consistent set.
std::uint64_t PackControls(std::int16_t volume,
                           const VS::Audio::DiscMixMatrix& mix) {
  return (static_cast<std::uint64_t>(static_cast<std::uint16_t>(volume))
          << kVolumeShift) |
         (static_cast<std::uint32_t>(mix.left_to_left)
          << (kRouteBits * kLeftToLeft)) |
         (static_cast<std::uint32_t>(mix.left_to_right)
          << (kRouteBits * kLeftToRight)) |
         (static_cast<std::uint32_t>(mix.right_to_left)
          << (kRouteBits * kRightToLeft)) |
         (static_cast<std::uint32_t>(mix.right_to_right)
          << (kRouteBits * kRightToRight));
}

class XaPlayback {
 public:
  bool Start(const std::filesystem::path& path,
             std::chrono::milliseconds start) {
    Stop();
    auto* device = VS::Audio::AudioDevice::Primary();
    if (!device || !device->IsOpen()) {
      VS::Core::LogError("audio", "XA playback requires an open audio device");
      return false;
    }
#ifdef _WIN32
    const auto open = drflac_open_file_w;
#else
    const auto open = drflac_open_file;
#endif
    const std::unique_ptr<drflac, decltype(&drflac_close)> decoder(
        open(path.c_str(), nullptr), drflac_close);
    if (!decoder) {
      VS::Core::LogError("audio",
                         "cannot decode XA FLAC {}; run VS.Extract streams",
                         VS::Platform::PathText(path));
      return false;
    }
    const auto frames = decoder->totalPCMFrameCount;
    const unsigned channels = decoder->channels;
    const unsigned rate = decoder->sampleRate;
    if (decoder->bitsPerSample != kSampleBits ||
        (channels != 1 && channels != 2) || rate < kMinimumRate ||
        rate > kMaximumRate || frames == 0 ||
        frames >
            std::numeric_limits<int>::max() / (channels * sizeof(VS::i16))) {
      VS::Core::LogError("audio",
                         "XA asset must be nonempty mono/stereo PCM16: {}",
                         VS::Platform::PathText(path));
      return false;
    }
    m_channels_ = channels;
    m_frames_ = frames;
    const auto first_frame = static_cast<VS::u64>(start.count()) * rate /
                             std::chrono::milliseconds::period::den;
    if (first_frame >= m_frames_) {
      VS::Core::LogError("audio", "XA start {} ms is past decoded EOF: {}",
                         start.count(), VS::Platform::PathText(path));
      return false;
    }
    m_samples_.resize(frames * channels);
    if (drflac_read_pcm_frames_s16(decoder.get(), frames, m_samples_.data()) !=
        frames) {
      VS::Core::LogError("audio",
                         "XA FLAC ended before its declared frame count: {}",
                         VS::Platform::PathText(path));
      Stop();
      return false;
    }
    m_position_ = first_frame;
    m_failed_ = false;
    m_stream_ = device->OpenSource(static_cast<int>(rate), 2);
    if (!m_stream_ ||
        !SDL_SetAudioStreamGetCallback(
            m_stream_,
            [](void* context, SDL_AudioStream*, int additional, int) {
              static_cast<XaPlayback*>(context)->Supply(additional);
            },
            this)) {
      VS::Core::LogError("audio", "starting XA output: {}", SDL_GetError());
      Stop();
      return false;
    }
    VS::Core::LogInfo("audio",
                      "XA start: {} at={}ms rate={} channels={} frames={}",
                      VS::Platform::PathText(path), start.count(), rate,
                      m_channels_, m_frames_);
    return true;
  }

  void Stop() {
    // Destroying the stream waits for its callback before releasing the PCM.
    VS::Audio::AudioDevice::CloseSource(m_stream_);
    m_stream_ = nullptr;
    std::vector<VS::i16>().swap(m_samples_);
    m_frames_ = 0;
    m_position_ = 0;
    m_failed_ = false;
  }

  int Status() const {
    if (!m_stream_) return 0;
    if (m_failed_.load()) return -1;
    if (m_position_.load() < m_frames_) return 1;
    const int available = SDL_GetAudioStreamAvailable(m_stream_);
    const int queued = SDL_GetAudioStreamQueued(m_stream_);
    if (available < 0 || queued < 0) return -1;
    return available != 0 || queued != 0 ? 1 : 0;
  }

  void Configure(std::int16_t volume, const VS::Audio::DiscMixMatrix& mix) {
    m_controls_.store(PackControls(volume, mix));
  }

 private:
  void Supply(int additional) {
    std::array<VS::i16, kBlockFrames * 2> output{};
    const auto controls = m_controls_.load();
    const float gain =
        static_cast<float>(static_cast<VS::i16>(controls >> kVolumeShift)) /
        kVolumeUnity / kMixUnity;
    const auto route = [&](unsigned index) {
      return static_cast<float>((controls >> (kRouteBits * index)) &
                                kRouteMask) *
             gain;
    };
    const float left_to_left = route(kLeftToLeft);
    const float left_to_right = route(kLeftToRight);
    const float right_to_left = route(kRightToLeft);
    const float right_to_right = route(kRightToRight);
    auto position = m_position_.load();
    while (additional > 0 && position < m_frames_ && !m_failed_.load()) {
      const auto frames =
          std::min<VS::u64>(output.size() / 2, m_frames_ - position);
      for (VS::u64 frame = 0; frame < frames; ++frame) {
        const auto source = (position + frame) * m_channels_;
        const float input_left = m_samples_[source];
        const float input_right = m_samples_[source + m_channels_ - 1];
        const float left =
            input_left * left_to_left + input_right * right_to_left;
        const float right =
            input_left * left_to_right + input_right * right_to_right;
        constexpr float kMinimumSample = std::numeric_limits<VS::i16>::min();
        constexpr float kMaximumSample = std::numeric_limits<VS::i16>::max();
        output[frame * 2] = static_cast<VS::i16>(
            std::clamp(left, kMinimumSample, kMaximumSample));
        output[frame * 2 + 1] = static_cast<VS::i16>(
            std::clamp(right, kMinimumSample, kMaximumSample));
      }
      const auto count = static_cast<int>(frames * 2 * sizeof(VS::i16));
      if (!SDL_PutAudioStreamData(m_stream_, output.data(), count)) {
        m_failed_ = true;
        return;
      }
      position += frames;
      additional -= count;
      if (position == m_frames_ && !SDL_FlushAudioStream(m_stream_)) {
        m_failed_ = true;
        return;
      }
      m_position_ = position;
    }
  }

  SDL_AudioStream* m_stream_ = nullptr;
  std::vector<VS::i16> m_samples_;
  VS::u64 m_frames_ = 0;
  unsigned m_channels_ = 0;
  std::atomic<VS::u64> m_position_{0};
  std::atomic<std::uint64_t> m_controls_{0};
  std::atomic<bool> m_failed_{false};
};

XaPlayback& XaOutput() {
  static XaPlayback playback;
  return playback;
}
}  // namespace

// decomp: func_800443CC, diskReadXaInit (SLUS_010.40/main.c:9164).
// The request names the converted track; the original's sector and its
// byte-count word, which held the initial CD volume, are not used (#623).
bool VS::Audio::StartXaStream(const VS::Content::DiscXaRequest& request) {
  const auto* store = VS::Content::DataStore::Get();
  if (store == nullptr) {
    VS::Core::LogError("audio", "XA track {} refused: no data is open",
                       request.stream);
    return false;
  }
  const auto source = VS::Content::ResolveXaStream(*store, request.stream);
  if (!source) {
    VS::Core::LogError("audio", "{}", source.error());
    return false;
  }
  if (request.volume < 0 ||
      static_cast<unsigned>(request.volume) > kMaximumVolume ||
      request.start.count() < 0) {
    VS::Core::LogError("audio", "invalid XA request: {} volume={} start={}ms",
                       request.stream, request.volume, request.start.count());
    return false;
  }
  VS::Audio::Control::LiveSetDiscVolume(request.volume);
  VS::Audio::Control::SetLiveDiscMixVolume(VS::Audio::kDefaultDiscMixVolume);
  return XaOutput().Start(store->Root() / VS::Platform::Utf8Path(source->file),
                          request.start);
}

void VS::Audio::StopXaStream(void) {
  XaOutput().Stop();
  auto& drive = VS::Content::discDriveState;
  if (drive.state == VS::Content::DiscDriveState::kReadXaInit ||
      drive.state == VS::Content::DiscDriveState::kStreamXa ||
      drive.state == VS::Content::DiscDriveState::kStreamXaEnd) {
    VS::Audio::Seq::discVolume = 0;
    VS::Audio::Seq::discVolumeFadeLength = 0;
    drive.xa_mode_marker = kInactiveMarker;
    drive.position.minute = kInactiveMarker;
    drive.state = VS::Content::DiscDriveState::kIdle;
  }
}

int VS::Audio::XaStreamStatus(void) {
  const int status = XaOutput().Status();
  if (status < 0) {
    VS::Core::LogError("audio",
                       "XA output failed while supplying or draining PCM");
    XaOutput().Stop();
  }
  return status;
}

void VS::Audio::UpdateXaControls(void) {
  const bool mono =
      (VS::Audio::Driver::controlLatches.mix_behavior & kMono) != 0;
  XaOutput().Configure(
      VS::Audio::Seq::WriteDiscVolume(VS::Audio::Seq::discVolume),
      VS::Audio::Control::SetDiscMixVolume(discMixVolume, mono)
          .value_or(VS::Audio::DiscMixMatrix{}));
}

namespace VS::Audio::Control {
bool SetLiveDiscMixVolume(std::uint32_t volume) {
  if (!SetDiscMixVolume(volume, false)) {
    VS::Core::LogError("audio", "invalid XA mix attenuation: {}", volume);
    return false;
  }
  discMixVolume = volume;
  VS::Audio::UpdateXaControls();
  return true;
}
}  // namespace VS::Audio::Control

namespace VS::Audio::Seq {
void WriteLiveDiscVolume() { VS::Audio::UpdateXaControls(); }
}  // namespace VS::Audio::Seq
