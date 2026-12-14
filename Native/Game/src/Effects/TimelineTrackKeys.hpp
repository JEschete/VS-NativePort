#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>

#include "Content/EffectPackage.hpp"
#include "Core/Log.hpp"
#include "Effects/Timeline.hpp"

// The effect timeline Live bindings' refusal report and typed track and
// current-key views (TimelineTracksLive.cpp, TimelinePlaybackLive.cpp,
// TimelineCommandsLive.cpp).
namespace VS::Effects {
// Reports a refused timeline call; the first refusal and each power of two
// after it are logged.
inline void RefuseTimelineCall(std::string_view call,
                               std::string_view missing) {
  static std::uint64_t refusals = 0;
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("effects", "timeline {} refused: {} ({} refusals)", call,
                      missing, refusals);
  }
}

// The typed track `track` runs, or null (refused) without a track or its
// definition, or when the definition is another kind of track.
template <typename Track>
[[nodiscard]] const Track* TimelineTrackOf(const LiveTimelineTrack* track,
                                           std::string_view call) {
  if (track == nullptr || track->definition == nullptr) {
    RefuseTimelineCall(call, "no track definition");
    return nullptr;
  }
  const auto* typed = std::get_if<Track>(track->definition);
  if (typed == nullptr) RefuseTimelineCall(call, "a track of another kind");
  return typed;
}

// The key type of a typed track with keys.
template <typename Track>
using TimelineKeyOf = typename decltype(Track::keys)::value_type;

// The track's current key, or null (refused) without a typed track of this
// kind or a current key inside both the header's count and the track's keys.
template <typename Track>
[[nodiscard]] const TimelineKeyOf<Track>* CurrentTimelineKey(
    const LiveTimelineTrack* track, std::string_view call) {
  const Track* typed = TimelineTrackOf<Track>(track, call);
  if (typed == nullptr) return nullptr;
  const int index = track->key_index;
  if (index < 0 || index >= track->header.key_count ||
      static_cast<std::size_t>(index) >= typed->keys.size()) {
    RefuseTimelineCall(call, "no current key");
    return nullptr;
  }
  return &typed->keys[static_cast<std::size_t>(index)];
}

// The action request's first `count` entries, at most all of them; more are
// refused.
template <typename Entry, std::size_t kSize>
[[nodiscard]] std::span<const Entry> FirstActionEntries(
    const std::array<Entry, kSize>& entries, std::size_t count,
    std::string_view call) {
  if (count > kSize) {
    RefuseTimelineCall(call, "action entries past the request's sixteen");
    count = kSize;
  }
  return std::span(entries).first(count);
}
}  // namespace VS::Effects
