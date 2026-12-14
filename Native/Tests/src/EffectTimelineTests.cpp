#include <array>
#include <cstddef>

#include "Content/EffectPackage.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Timeline.hpp"
#include "Effects/TimelinePlaybackLive.hpp"

// 5BF94.c:7436 used PS1 header-sized pointer arithmetic instead of indexing
// native tracks.
int Tests_EffectTimelineTrackStride(void) {
  constexpr std::size_t kTracks = 2;
  alignas(VS::Effects::LiveTimelineTrack)
      std::array<std::byte, VS::Effects::LiveEffectTimeline::Bytes(kTracks)>
          storage{};
  VS::Effects::LiveEffectInstance effect{};
  auto* timeline =
      reinterpret_cast<VS::Effects::LiveEffectTimeline*>(storage.data());
  const VS::Content::EffectTrack first_track =
      VS::Content::EffectSoundTrack{.keys = {{.due = 10}}};
  const VS::Content::EffectTrack second_track =
      VS::Content::EffectSoundTrack{.keys = {{.due = 20}}};
  effect.context.timeline = timeline;
  timeline->track_count = kTracks;
  timeline->active_tracks = 3;
  const auto tracks = timeline->Tracks();
  tracks[0].definition = &first_track;
  tracks[1].definition = &second_track;
  for (VS::Effects::LiveTimelineTrack& track : tracks) {
    track.header.kind = 2;
    track.header.key_count = 1;
  }
  // Both sound keys lie in the future: no audio side effects, but both native
  // track definitions are read.
  VS::Effects::LiveTickEffectTimeline(&effect, 0);
  return static_cast<int>(timeline->frame == 1 &&
                          timeline->active_tracks == 3 &&
                          tracks[0].definition == &first_track &&
                          tracks[1].definition == &second_track &&
                          tracks[0].key_index == 0 && tracks[1].key_index == 0);
}
