#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds the typed room lighting sampler (Field/RoomLighting.hpp) to the
// current room instance and the generated callers' colour codes.

#include <cstdint>

#include "Render/RoomLighting.hpp"

namespace VS::Render {
struct ColorCode;
}  // namespace VS::Render

namespace VS::Field {

// Samples the current room instance's `layer` lighting for a packed
// (z << 16 | x) position and writes the colour code; a null colour is
// ignored. Without a loaded room the colour is the neutral grey.
void SampleLiveRoomLighting(std::uint32_t packed_position,
                            Render::RoomLightLayer layer,
                            VS::Render::ColorCode* color);

// The generated callers' shape: layer 0 is the floor and any other the
// ceiling.
void SampleLiveRoomLighting(int packed_position, int layer,
                            VS::Render::ColorCode* color);

}  // namespace VS::Field
