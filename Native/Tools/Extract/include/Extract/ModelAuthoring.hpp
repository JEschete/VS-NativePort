#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>

#include "Content/JsonText.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"

namespace VS::Extract {

// The shp-gltf and vs.shp-model, and the wep-gltf and vs.wep-model, versions
// that wrote polygon entries as [ordinal, corners, flags, extra] arrays,
// polygon_counts as an array and limb_ranges as 24 numbers.
inline constexpr std::uint32_t kNumberedPolygonShpVersion = 3;
inline constexpr std::uint32_t kNumberedPolygonWepVersion = 1;
// The versions (shp-gltf and zud-archetype, vs.shp-model; wep-gltf and
// vs.wep-model) that wrote the layout's every byte, the sequence bank IDs by
// slot number, a bone's limb nibbles as one limb_ids byte, the palette as
// palette_words and a lender by number, which the readable form replaces.
inline constexpr std::uint32_t kByteLayoutShpVersion = 6;
inline constexpr std::uint32_t kByteLayoutWepVersion = 2;
// The vs.wep-model version that kept each bone rotation's pad halfword
// beside its angles, which the readable form moves under "unread".
inline constexpr std::uint32_t kStoredPadWepSchemaVersion = 3;

struct ModelAuthoringReport {
  std::size_t models = 0;    // model payloads moved to the current version
  std::size_t polygons = 0;  // polygon entries rewritten in their named form
  std::size_t written = 0;   // files written, with the manifest
  std::size_t motion_documents = 0;  // named-motion and gimmick transitions
  std::size_t readable = 0;  // payloads moved to the readable layout and bones
  std::size_t named = 0;     // models and banks given their semantic ids
};

// Reads the header of the model payload `payload` as
// Content::ReadShpModelHeader does, accepting bones in the form
// kByteLayoutShpVersion wrote, which older payloads hold while they upgrade.
[[nodiscard]] std::expected<Content::ShpPolygonCounts, std::string>
ReadUpgradingModelHeader(const Content::JsonDocument& payload,
                         const std::string& where, Content::ShpModel& model);

// Rewrites the polygon entries, polygon counts, body part polygons and
// preview material names of existing character, weapon and ZUD body model
// outputs in their named form (Content/ShpModelFiles.hpp), then their layout,
// sequence slots, bones and texture in the readable form, without
// reconverting source assets or replacing authored values. Each polygon
// entry, payload header, layout and slot is checked to read back as the same
// values; the converter versions are published last, and a file whose
// payload is already current is left as it is, so an interrupted run
// resumes. A material whose name is not the numbered flags_<hex> form keeps
// it. Then the models and banks take their semantic ids (UpgradeModelIds);
// next, each weapon rotation's pad halfword moves under "unread"
// (Content::WepBoneRotationsJson); then the banks and archetypes name their
// gimmick commands (UpgradeGimmickAuthoring); last, the archetypes take their
// semantic ids and name their items (UpgradeModelIds again).
[[nodiscard]] std::expected<ModelAuthoringReport, std::string>
UpgradeModelAuthoring(const std::filesystem::path& root);

}  // namespace VS::Extract
