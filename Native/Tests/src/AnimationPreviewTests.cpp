#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Diagnostics/AnimationPreview.hpp"
#include "TestSupport/ModelFixtures.hpp"

// glTF animation previews (#205, #206): the preview's rotations are the
// production Euler matrices, its bones pose as production draws them, and the
// re-export check accepts the native file but reports a stripped or altered
// marker and altered motion.
namespace {

namespace content = VS::Content;
namespace game = VS::Game;
namespace math = VS::Core::Math;
using Bytes = std::vector<std::uint8_t>;
using VS::test_support::Required;

constexpr std::size_t kGlbHeaderBytes = 12;
constexpr std::size_t kChunkHeaderBytes = 8;
constexpr std::uint8_t kJsonPadding = 0x20;

std::uint32_t WordAt(std::span<const std::uint8_t> bytes, std::size_t offset) {
  std::uint32_t word = 0;
  std::memcpy(&word, bytes.subspan(offset, sizeof word).data(), sizeof word);
  return word;
}

void PutWord(Bytes& bytes, std::size_t offset, std::uint32_t word) {
  std::memcpy(bytes.data() + offset, &word, sizeof word);
}

// The JSON chunk of a native preview, which writes JSON then BIN.
content::JsonDocument JsonOf(std::span<const std::uint8_t> glb) {
  const std::size_t length = WordAt(glb, kGlbHeaderBytes);
  return Required(content::ParseJsonText(
      std::as_bytes(glb.subspan(kGlbHeaderBytes + kChunkHeaderBytes, length)),
      "preview"));
}

Bytes WithJson(std::span<const std::uint8_t> glb,
               const content::JsonDocument& json) {
  const std::size_t length = WordAt(glb, kGlbHeaderBytes);
  const auto bin = glb.subspan(kGlbHeaderBytes + kChunkHeaderBytes + length);
  std::string text = json.dump();
  while (text.size() % sizeof(std::uint32_t) != 0) {
    text.push_back(static_cast<char>(kJsonPadding));
  }
  Bytes edited(glb.begin(), glb.begin() + kGlbHeaderBytes + kChunkHeaderBytes);
  edited.insert(edited.end(), text.begin(), text.end());
  edited.insert(edited.end(), bin.begin(), bin.end());
  PutWord(edited, sizeof(std::uint32_t) * 2,
          static_cast<std::uint32_t>(edited.size()));
  PutWord(edited, kGlbHeaderBytes, static_cast<std::uint32_t>(text.size()));
  return edited;
}

content::JsonDocument Checked(std::span<const std::uint8_t> reference,
                              std::span<const std::uint8_t> candidate,
                              bool passes) {
  const auto check =
      Required(game::CheckAnimationPreview(reference, candidate));
  INFO(check.report.dump(2));
  CHECK(check.passed == passes);
  return check.report;
}

// No payload bytes ride along: one embedded buffer, every view drawn from.
void CheckWritten(const content::JsonDocument& json, std::size_t clips) {
  CHECK(json.at("animations").size() == clips);
  CHECK(!json.at("asset").contains("extras"));
  CHECK(json.at("buffers").size() == 1);
  CHECK(!json.at("buffers").at(0).contains("uri"));
  std::vector<bool> drawn(json.at("bufferViews").size(), false);
  for (const char* const kind : {"accessors", "images"}) {
    for (const content::JsonDocument& item : json.at(kind)) {
      drawn.at(item.at("bufferView").get<std::size_t>()) = true;
    }
  }
  CHECK(std::ranges::count(drawn, false) == 0);
}

// Production truncates every Q12 product down the bone chain: each level adds
// its Euler matrix's error (at most 3/4096, checked above) and its truncated
// product with the parent (under 1/4096). Seven levels down, the deepest bone
// of Sydney (OBJ/83.SHP, a 560-unit model) measured 4.43 units and 6.8/4096,
// that of the zombie fighter (OBJ/13.SHP) 4.43 units and 8.6/4096.
void CheckFidelity(const game::AnimationPreview& preview,
                   std::span<const std::uint8_t> glb) {
  constexpr double kTranslationBound = 5.0;
  constexpr double kLevelBound = 4.0 / math::kQ12Unit;
  REQUIRE(preview.model != nullptr);
  if (preview.model == nullptr) return;
  const auto& bones = preview.model->shp.bones;
  std::vector<std::size_t> levels(bones.size(), 1);
  for (std::size_t bone = 1; bone < bones.size(); ++bone) {
    levels.at(bone) = levels.at(bones.at(bone).parent) + 1;
  }
  const double matrix_bound =
      kLevelBound * static_cast<double>(std::ranges::max(levels));
  const auto fidelity = Required(game::AnimationPreviewFidelity(preview, glb));
  INFO(fidelity.dump(2));
  CHECK(fidelity.at("frames").get<std::size_t>() > 0);
  CHECK(fidelity.at("max_translation_error").get<double>() <=
        kTranslationBound);
  CHECK(fidelity.at("max_matrix_error").get<double>() <= matrix_bound);
}

void CheckEditedExports(std::span<const std::uint8_t> glb,
                        const content::JsonDocument& json) {
  const content::JsonDocument intact = Checked(glb, glb, true);
  CHECK(intact.at("marker").at("status") == "intact");
  CHECK(intact.at("motion").at("joints").at("max_error") == 0.0);

  content::JsonDocument stripped = json;
  stripped.at("scenes").at(0).erase("extras");
  CHECK(
      Checked(glb, WithJson(glb, stripped), false).at("marker").at("status") ==
      "stripped");

  content::JsonDocument altered = json;
  altered.at("scenes").at(0).at("extras").at("vs").at("model") = "model.other";
  const content::JsonDocument report =
      Checked(glb, WithJson(glb, altered), false);
  CHECK(report.at("marker").at("status") == "altered");
  CHECK(report.at("marker").at("differences").at(0).at("field") == "model");

  // The root bone plays the next bone's rotation track.
  content::JsonDocument moved = json;
  content::JsonDocument& samplers = moved.at("animations").at(0).at("samplers");
  samplers.at(0).at("output") = samplers.at(2).at("output");
  const content::JsonDocument motion =
      Checked(glb, WithJson(glb, moved), false);
  CHECK(motion.at("marker").at("status") == "intact");
  CHECK(motion.at("motion").at("vertices").at("max_error").get<double>() >
        game::kAnimationPreviewTolerance);
}

void CheckPreview(const content::DataStore& store,
                  const game::AnimationPreviewSource& source,
                  std::optional<std::size_t> entry) {
  CAPTURE(source.model, source.animation);
  const auto preview = Required(game::SampleAnimationPreview(store, source));
  CHECK(preview.entry == entry);
  CHECK(preview.unplayable.empty());
  const Bytes glb = Required(game::WriteAnimationPreviewGlb(store, preview));
  const content::JsonDocument json = JsonOf(glb);
  CheckWritten(json, preview.clips.size());
  CheckFidelity(preview, glb);
  CheckEditedExports(glb, json);
}

// The largest element difference between the preview quaternion's matrix and
// the production Euler matrix.
double RotationError(math::Angles3 angles) {
  constexpr std::size_t kOrder = 3;
  const math::Mat3 expected = math::BuildEulerRotationMatrixQuadrant(angles);
  const auto [qx, qy, qz, qw] = game::PreviewRotation(angles);
  const std::array<std::array<double, kOrder>, kOrder> actual{{
      {1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw),
       2 * (qx * qz + qy * qw)},
      {2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz),
       2 * (qy * qz - qx * qw)},
      {2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw),
       1 - 2 * (qx * qx + qy * qy)},
  }};
  double error = 0.0;
  for (std::size_t row = 0; row < kOrder; ++row) {
    for (std::size_t column = 0; column < kOrder; ++column) {
      error = std::max(error,
                       std::abs(actual.at(row).at(column) -
                                static_cast<double>(expected.m[row][column]) /
                                    math::kQ12Unit));
    }
  }
  return error;
}

}  // namespace

TEST_CASE("Animation preview rotations are the actor Euler matrices",
          "[animation-preview]") {
  constexpr std::int32_t kStep = 371;
  constexpr std::int32_t kTurn = 4096;
  // The production matrix is three Q12 table rotations, each product
  // truncated.
  constexpr double kTolerance = 3.0 / math::kQ12Unit;
  double worst = 0.0;
  math::Angles3 worst_angles{};
  for (std::int32_t x = -kTurn; x <= kTurn; x += kStep) {
    for (std::int32_t y = 0; y < kTurn; y += kStep) {
      for (std::int32_t z = -kTurn / 2; z < kTurn; z += kStep) {
        const double error = RotationError({x, y, z});
        if (error > worst) {
          worst = error;
          worst_angles = {x, y, z};
        }
      }
    }
  }
  CAPTURE(worst_angles.x, worst_angles.y, worst_angles.z);
  CHECK(worst <= kTolerance);
}

TEST_CASE("The ending preview exposes both requests on one authored clip",
          "[animation-preview][ending-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  const auto preview = Required(game::SampleAnimationPreview(
      store,
      {.model = "model.character.secondary-residence-epilogue-actor",
       .animation = "animation-set.scene-secondary-residence-one-week-later"}));
  REQUIRE(preview.clips.size() == 1);
  CHECK(preview.clips.front().animations == std::vector<std::size_t>{0, 1});
  CHECK(preview.clips.front().frames.size() == 151);
  CHECK(preview.unplayable.empty());
}

TEST_CASE("Attract previews expose only the bound requests for each actor",
          "[animation-preview][attract-animation][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const auto& store = VS::test_support::ExtractedSharedStore(*models);
  const auto headquarters = Required(game::SampleAnimationPreview(
      store, {.model = "model.character.headquarters-night-shared-actor",
              .animation = "animation-set.scene-headquarters-night-2"}));
  REQUIRE(headquarters.clips.size() == 1);
  CHECK(headquarters.clips.front().animations ==
        std::vector<std::size_t>{1, 3});
  CHECK(headquarters.clips.front().frames.size() == 151);
  CHECK(headquarters.unplayable.empty());
  const auto demo = Required(game::SampleAnimationPreview(
      store, {.model = "model.character.dinas-walk-demo-actor",
              .animation = "animation-set.scene-demo-standoff"}));
  REQUIRE(demo.clips.size() == 1);
  CHECK(demo.clips.front().animations == std::vector<std::size_t>{0, 1});
  CHECK(demo.clips.front().frames.size() == 137);
  CHECK(demo.unplayable.empty());
}

TEST_CASE("Animation previews pose as production and catch edited exports",
          "[animation-preview][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  const content::DataStore* const store =
      &VS::test_support::ExtractedSharedStore(*models);
  // An own SEQ bank, then the shared animation set production binds.
  CheckPreview(*store,
               {.model = "model.character.sydney",
                .animation = "animation.sydney.sword"},
               std::nullopt);
  CheckPreview(*store,
               {.model = "model.character.sydney",
                .animation = "animation-set.scene-picnic-vision-3"},
               4);
  // An archetype's battle bank on its own body (#200); never another body.
  CheckPreview(*store,
               {.model = "model.character.zombie-fighter",
                .animation = "archetype.zombie-fighter"},
               std::nullopt);
  CHECK(!game::SampleAnimationPreview(*store,
                                      {.model = "model.character.sydney",
                                       .animation = "archetype.zombie-fighter"})
             .has_value());
}
