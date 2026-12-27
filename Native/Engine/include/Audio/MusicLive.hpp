#pragma once
// Hand-maintained (tools/port/owned.csv).

// Live music slots retain immutable catalog programs. Availability advances
// on loading updates, not polls; the slots have no heap or disc requests.
namespace VS::Audio {
int LiveSetZoneMusicSwitchEnabled(int enabled);
int LiveMusicBeatPosition();
void LiveSaveMusicPlaybackState();
void LiveSetMusicJumpThreshold(int threshold);
int LiveStopMusicSlotPlayback(int id);
int LiveResumeMusicSlot(int id);
int LiveCrossfadeMusicSlot(int id, int target_volume, unsigned fade_ticks);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LivePlayMusicSlot(int id, int target_volume, int fade_ticks);
int LiveCurrentMusicSlot();
int LiveCurrentMusicId();
int LiveLoadMusicSlot(int id, int target_slot);
int LiveLoadMusicIntoFreeSlot(int id);
int LivePollMusicSlotLoad(unsigned slot);
int LivePollMusicLoads();
int LiveLoadMusicSlotBlocking(int id, int target_slot);
int LiveLoadFreeMusicSlotBlocking(int id);
int LiveFreeMusicSlot(int id);
int LiveMusicSlotVolume(int id);
int LiveQueryMusicSlotVolume(int id);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LiveFadeMusicSlotVolume(int id, int target_volume, int fade_ticks);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LiveFadeMusicSlotTempo(int id, int target_scale, int fade_ticks);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LiveFadeMusicSlotPitch(int id, int target_scale, int fade_ticks);
void LiveStopAndFreeCurrentMusic();
}  // namespace VS::Audio
