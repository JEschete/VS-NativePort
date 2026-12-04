// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomLightingLive.hpp"

#include <cstdint>
#include <optional>

#include "Field/LoadedRoom.hpp"
#include "Field/RoomLighting.hpp"
#include "Render/Palette.hpp"
#include "Render/RoomLighting.hpp"

namespace VS::Field {

void SampleLiveRoomLighting(std::uint32_t packed_position,
                            Render::RoomLightLayer layer,
                            VS::Render::ColorCode* color) {
  if (color == nullptr) return;
  const RoomInstance* instance = CurrentRoomInstance();
  const Render::RoomLightPoint point =
      Render::UnpackRoomLightPoint(packed_position);
  const Render::RoomLightColor current{color->red, color->green, color->blue,
                                       color->code};
  const Render::RoomLightColor sample =
      instance != nullptr
          ? SampleRoomLighting(instance->room.effects.lighting, point, layer,
                               current)
          : SampleRoomLighting(std::nullopt, point, layer, current);
  color->red = sample.red;
  color->green = sample.green;
  color->blue = sample.blue;
  color->code = sample.code;
}

void SampleLiveRoomLighting(int packed_position, int layer,
                            VS::Render::ColorCode* color) {
  SampleLiveRoomLighting(static_cast<std::uint32_t>(packed_position),
                         layer != 0 ? Render::RoomLightLayer::kCeiling
                                    : Render::RoomLightLayer::kFloor,
                         color);
}

}  // namespace VS::Field
