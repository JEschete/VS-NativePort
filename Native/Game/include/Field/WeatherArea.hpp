#pragma once

#include <cstdint>

namespace VS::Field {
// The room's weather particle area. The room record holds a corner and the
// far corner in 128-unit cells (Content::RoomWeatherArea);
// InitializeRoomBackgroundColors turns them into a corner and a span in world
// units, which the weather reads.
struct WeatherArea {
  std::int16_t origin_x = 0;
  std::int16_t origin_z = 0;
  std::int16_t extent_x = 0;
  std::int16_t extent_z = 0;

  friend bool operator==(const WeatherArea&, const WeatherArea&) = default;
};
}  // namespace VS::Field
