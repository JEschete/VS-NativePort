#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <span>

#include "Core/Math/Distance.hpp"
#include "Core/Math/Records.hpp"
#include "Render/ModelGeometry.hpp"

namespace VS::Actors {
struct ActorRecord;
}
namespace VS::Actors {
struct WeaponModel;
}
namespace VS::Field {
struct GimmickInstance;
}

// Project owned meshes and bounded gimmick geometry into the field scene.
namespace VS::Render {
// Record the world anchor for a model or its shadow in this field plan.
void TrackActorMotion(std::uint32_t generation, Core::Math::Position3 position);

// Records that `model` holds `bytes` bytes of SHP data, replacing any
// extent that overlaps it.
void RecordLiveModelExtent(const void* model, std::size_t bytes);
// Gives `destination` the extent of the model it was copied from, limited to
// the `capacity` bytes copied.
void RecordLiveModelCopy(const void* destination, const void* source,
                         std::size_t capacity);
void ForgetLiveModelExtent(const void* model);
// The recorded bytes of `model`, or nothing when no loader recorded it.
[[nodiscard]] std::span<const std::byte> LiveModelBytes(const void* model);

// Whether the actor's recorded model data holds every section and polygon
// its counts claim.
[[nodiscard]] bool ValidateLiveActorModel(
    const VS::Actors::ActorRecord& geometry);
// MoveModelVertex over the actor's model and its recorded size; false when
// the actor has no model or the vertex lies outside its vertex section.
[[nodiscard]] bool MoveLiveActorModelVertex(VS::Actors::ActorRecord& actor,
                                            std::size_t vertex,
                                            const ModelVertex& delta);
// Projects the actor model's vertices through `matrices` into the render
// context; false when nothing was projected or every depth was zero.
[[nodiscard]] bool ProjectLiveActorModel(
    const VS::Actors::ActorRecord& geometry,
    std::span<const VS::Core::Math::MATRIX> matrices);
void DrawLiveActorPolygons(const VS::Actors::ActorRecord& geometry,
                           const VS::Core::Math::CVECTOR& tint,
                           const ModelOverrides& overrides = {},
                           int depth_bias = 0);
// Writes the shadow anchor to the actor's sound position.
void DrawLiveActorGroundShadow(VS::Actors::ActorRecord& actor,
                               const VS::Core::Math::MATRIX& camera,
                               const VS::Core::Math::SVECTOR& root_offset,
                               int depth_bias = 0);

[[nodiscard]] bool ProjectLiveGimmickModel(
    const VS::Field::GimmickInstance& object);
void DrawLiveGimmickGouraudPolygons(const VS::Field::GimmickInstance& object,
                                    int depth_bias);
void DrawLiveGimmickGouraudPolygonsWithOverrides(
    const VS::Field::GimmickInstance& object, int depth_bias);

[[nodiscard]] bool ProjectLiveWeaponModel(
    const VS::Actors::WeaponModel& weapon);
[[nodiscard]] ModelOverrides WeaponOverrides(
    const VS::Actors::WeaponModel& weapon);
void DrawLiveWeaponFlatPolygons(const VS::Actors::WeaponModel& weapon,
                                const VS::Core::Math::CVECTOR& tint,
                                const ModelOverrides& overrides = {},
                                int depth_bias = 0);
}  // namespace VS::Render
