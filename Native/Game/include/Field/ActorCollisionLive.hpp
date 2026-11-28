#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Actors/ActorInstances.hpp"
#include "Field/ActorCollision.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Actors {
struct ActorRecord;
}

namespace VS::Field {
struct CollisionActorBinding {
  Actors::ActorRecord* record = nullptr;
  Actors::SpawnedActor identity = Actors::SpawnedActor::kNone;
};

struct CollisionActorBindings {
  std::array<CollisionActorBinding, kCollisionActorSlots> actors{};
  std::uint64_t room_generation = 0;
};

// Room inputs and probe work are owned. Actor changes commit only to the
// captured components while their room and actor generations remain valid.
class ActorCollisionContext final : public ActorCollisionHost {
 public:
  ActorCollisionContext(CollisionRoomInputs room,
                        CollisionActorBindings actors);

  [[nodiscard]] std::optional<CollisionCellRef> CellAt(
      std::int16_t world_x, std::int16_t world_z,
      std::int32_t layer) const override;
  [[nodiscard]] std::optional<std::uint32_t> CellWord(
      CollisionCellRef cell) const override;
  [[nodiscard]] std::int16_t FloorHeight(std::int32_t world_x,
                                         std::int32_t world_z) const override;
  [[nodiscard]] std::int16_t InterpolatedFloorHeight(
      std::int32_t world_x, std::int32_t world_z) const override;
  [[nodiscard]] std::int16_t CeilingHeight(std::int32_t world_x,
                                           std::int32_t world_z) const override;
  GimmickSupport SupportingGimmick(std::int32_t tile_x,
                                   std::int32_t tile_z) override;
  [[nodiscard]] std::int32_t GimmickSupportBelow(
      std::int32_t tile_x, std::int32_t tile_z,
      std::int32_t reference_height) const override;
  PlatformContactHeight PlatformContactAt(PlatformProbe probe) override;
  [[nodiscard]] std::optional<PlatformContact> VisiblePlatform(
      std::int32_t support_layer) const override;
  [[nodiscard]] std::uint8_t TileSurfaceId(
      std::uint32_t surface) const override;
  [[nodiscard]] std::optional<CollisionActor> Actor(
      std::size_t index) const override;
  void StoreActor(const CollisionActor& actor) override;
  [[nodiscard]] std::optional<GimmickTile> SupportGimmickTile(
      std::uint8_t slot) const override;
  void UpdatePlatformContact(std::int32_t actor_index,
                             std::int32_t mode) override;
  CollisionSamples& Samples() override { return samples_; }
  CollisionProbe& Probe() override { return probe_; }

  [[nodiscard]] CollisionActor LoadNamed(
      const Actors::ActorRecord& actor) const;
  void StoreNamed(const CollisionActor& actor, Actors::ActorRecord& record);
  [[nodiscard]] Actors::ActorRecord* BoundRecord(std::int32_t index) const;
  [[nodiscard]] bool IsCurrentActor(const Actors::ActorRecord* record) const;
  void RefreshActorInputs();
  void RefreshRoomInputs(CollisionRoomInputs room);
  [[nodiscard]] std::optional<GimmickSupportState> GimmickState(
      std::int32_t slot) const;
  [[nodiscard]] std::uint32_t ProbeCellWord() const;
  [[nodiscard]] std::int32_t TileSupportHeight(std::int32_t x,
                                               std::int32_t z) const;
  PlatformContactHeight QueryPlatformContact(PlatformProbe probe,
                                             std::int32_t mode);
  [[nodiscard]] PlatformContactHeight SupportingPlatform() const {
    return support_platform_;
  }
  [[nodiscard]] std::uint8_t SupportingGimmickIndex() const {
    return support_gimmick_;
  }
  void ClearSupportLayer() { support_platform_.supporting_layer = 0; }
  void SetContactSearchDepth(std::int32_t depth) {
    search_depth_ = static_cast<std::int16_t>(depth);
  }
  [[nodiscard]] std::int32_t PlatformCount() const;
  [[nodiscard]] std::int32_t PlatformBounceFrame(std::int32_t index) const;
  [[nodiscard]] bool IsPointOnPlatform(std::int32_t layer,
                                       MotionVector point) const;

 private:
  [[nodiscard]] bool SameRoom() const;
  [[nodiscard]] std::int32_t TableIndex(
      const Actors::ActorRecord* record) const;
  [[nodiscard]] std::vector<PlatformContact> VisiblePlatforms() const;

  CollisionRoomInputs room_;
  CollisionActorBindings bindings_;
  std::array<std::optional<CollisionActor>, kCollisionActorSlots> actors_{};
  CollisionSamples samples_;
  CollisionProbe probe_;
  PlatformContactHeight support_platform_;
  std::uint8_t support_gimmick_ = 0;
  std::int32_t search_depth_ = 0;
};

[[nodiscard]] ActorCollisionContext CaptureLiveActorCollisionContext();

// The first actor standing on a tile; nullptr when none (func_800A3C34).
VS::Actors::ActorRecord* LiveFindActorOccupyingTile(
    ActorCollisionContext& context, int tile_x, int tile_z, int minimum_height,
    int mode);
int LiveCheckPlatformActorObstruction(ActorCollisionContext& context, int layer,
                                      VS::Core::Gte::SVECTOR* point);
int LiveCanActorHangFromLedge(ActorCollisionContext& context,
                              VS::Actors::ActorRecord* actor,
                              VS::Core::Gte::SVECTOR* offset,
                              VS::Core::Gte::SVECTOR* motion);
int LiveHasActorLedgeSideSupport(ActorCollisionContext& context,
                                 VS::Actors::ActorRecord* actor);
// Modes outside 0 to 4 sample as mode 1, as in the original.
int LiveSampleActorSupportHeight(ActorCollisionContext& context,
                                 const VS::Core::Gte::SVECTOR* origin,
                                 int offset_x, int offset_z, int mode);
// The same sample from a position held as three halfwords (a gimmick's).
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
int LiveSampleSupportHeightAt(ActorCollisionContext& context, int x, int y,
                              int z, int offset_x, int offset_z, int mode);
void LiveSampleActorCollisionPerimeter(ActorCollisionContext& context,
                                       VS::Actors::ActorRecord* actor,
                                       int diagonal);
void LiveApplyActorWallRepulsion(ActorCollisionContext& context,
                                 VS::Actors::ActorRecord* actor,
                                 VS::Core::Gte::SVECTOR* motion);
// Writes `result` only when the motion reached a probe.
int LiveResolveActorTerrainMotion(ActorCollisionContext& context,
                                  VS::Actors::ActorRecord* actor,
                                  VS::Core::Gte::SVECTOR* motion, int* result,
                                  int probe_only);
int LiveCalcActorLedgeOffset(ActorCollisionContext& context,
                             VS::Actors::ActorRecord* actor,
                             VS::Core::Gte::SVECTOR* offset);
}  // namespace VS::Field
