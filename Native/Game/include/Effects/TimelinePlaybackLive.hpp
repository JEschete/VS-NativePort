#pragma once
// Hand-maintained (tools/port/owned.csv).

// Live binding for effect timeline playback (TimelinePlayback.hpp): the load
// points a game heap timeline's tracks at the package's typed timeline, and
// each tick reads the track's current typed key, the instance's timeline,
// endpoints and transforms and the package's action request, and performs the
// curve, particle, audio, renderer, controller, camera or child effect call.
// The entries keep the original signatures for the effect script and module
// pointers. A missing instance, timeline, track, track definition, current key,
// package or action request is refused with a diagnostic, as are a transform
// past the instance's sixteen, a vibration pattern past the package's and
// action targets past the request's sixteen.
namespace VS::Effects {
struct LiveEffectInstance;
struct LiveTimelineTrack;

// func_800D55A4 (5BF94.c:6879): replaces the instance's timeline with the
// package's timeline `timeline_index` and starts its tracks. The old timeline
// stays when the package lacks the timeline or has more tracks or keys than a
// timeline counts (refused); `unused` is ignored, as in the original.
void LiveLoadEffectTimeline(LiveEffectInstance* instance, int timeline_index,
                            int unused);
// The track ticks return 1 while the track runs and 0 once it has no more
// keys, or (refused) without an instance, timeline, track or current key.
// func_800D57FC (5BF94.c:6944).
int LiveTickParticleEmissionTrack(LiveEffectInstance* instance,
                                  LiveTimelineTrack* track);
// func_800D5904 (5BF94.c:6968).
int LiveTickEffectSoundTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track);
// func_800D5A98 (5BF94.c:6999): the track's key parameter holds its delay
// (low half) and next action target (high half); children run the package
// script from its instruction `child_script_index`. Refused without the
// package's action request.
int LiveTickChildEffectTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track, int child_script_index);
// func_800D5D74 (5BF94.c:7063).
int LiveTickEffectRendererTrack(LiveEffectInstance* instance,
                                LiveTimelineTrack* track);
// func_800D5E00 (5BF94.c:7075): refused without the package's action request.
int LiveTickControllerVibrationTrack(LiveEffectInstance* instance,
                                     LiveTimelineTrack* track);
// func_800D6A18 (5BF94.c:7416).
int LiveTickCameraShakeTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track);
// func_800D6AEC (5BF94.c:7436): ticks the instance's active tracks and
// advances its timeline frame; refused without an instance or timeline.
void LiveTickEffectTimeline(LiveEffectInstance* instance,
                            int child_script_index);
}  // namespace VS::Effects
