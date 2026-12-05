#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <optional>

#include "Content/RoomEffects.hpp"
#include "Render/RoomLighting.hpp"

// The room's light on actors, sampled from the room instance's typed lighting
// records (Content::RoomLighting, #198) with the original triangle
// interpolation (Render/RoomLighting.hpp).
namespace VS::Field {

// Samples `layer` of the room's lighting at `point`. The first triangle of the
// layer whose corners' bounding box holds the point and that interpolates a
// colour gives that colour, otherwise the fallback colour; either keeps
// `current`'s code byte. A room without lighting gives grey 0x808080 with
// code 0.
[[nodiscard]] Render::RoomLightColor SampleRoomLighting(
    const std::optional<Content::RoomLighting>& lighting,
    Render::RoomLightPoint point, Render::RoomLightLayer layer,
    Render::RoomLightColor current);

}  // namespace VS::Field
