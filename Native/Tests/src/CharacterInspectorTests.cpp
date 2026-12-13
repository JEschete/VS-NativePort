#include <lodepng.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "CombatLab/CharacterInspector.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Diagnostics/CharacterInspection.hpp"
#include "Render/TextureInstance.hpp"
#include "nlohmann/json.hpp"

namespace {
struct CharacterExportWorld {
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("vs-character-inspection-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));

  // NOLINTNEXTLINE(bugprone-exception-escape): errors use the error_code API.
  ~CharacterExportWorld() {
    std::error_code error;
    std::filesystem::remove_all(directory, error);
  }
};

VS::Game::CharacterInspection Character() {
  auto image = std::make_shared<VS::Content::NativeImage>();
  image->depth = VS::Content::ImageDepth::kIndexed4;
  image->width = 8;
  image->height = 2;
  image->indices = {0, 1, 2, 3, 3, 2, 1, 0, 0, 1, 2, 3, 3, 2, 1, 0};
  image->palettes = std::vector<std::vector<std::uint16_t>>(
      2, std::vector<std::uint16_t>(16));
  image->palettes[0][1] = 0x1F;
  image->palettes[1][1] = 0x3E0;
  for (auto& palette : image->palettes) {
    palette[2] = 0x7C00;
    palette[3] = 0x8000;
  }
  auto texture = VS::Render::TextureInstance::Create(image);
  if (!texture) throw std::logic_error(texture.error());
  VS::Game::CharacterInspection character{.texture = *std::move(texture),
                                          .actor_slot = 3,
                                          .model_source = "fixture-body",
                                          .texture_source = "fixture-lender"};
  auto source = std::make_shared<VS::Content::ImageDocument>();
  source->id = "image.fixture.expression";
  source->image = *image;
  character.channels[0] = {
      .playback = {.timeline = 1, .current_frame = 2},
      .sheet = VS::Actors::TextureCellSheet{.overlay = 1, .columns = 2},
      .overlay = {.width = 4, .height = 1},
      .source = std::make_shared<VS::Content::AnimationSetTextureSource>(
          VS::Content::AnimationSetTextureSource{.image = source,
                                                 .origin_y = 1})};
  return character;
}

std::vector<unsigned char> ReadBytes(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("missing inspection output");
  return {std::istreambuf_iterator<char>(file), {}};
}

nlohmann::json Metadata(const std::filesystem::path& directory) {
  std::ifstream file(directory / "capture.json");
  if (!file) throw std::runtime_error("missing inspection metadata");
  return nlohmann::json::parse(file);
}
}  // namespace

TEST_CASE(
    "Character export labels exact indices and selected-palette derivatives",
    "[character-inspection][combat-lab]") {
  CharacterExportWorld world;
  const auto character = Character();
  REQUIRE(VS::combat_lab::ExportCharacterInspection(character, 1, 37,
                                                    world.directory));
  CHECK(ReadBytes(world.directory / "atlas.indices.u8") ==
        character.texture.Image().indices);
  const auto metadata = Metadata(world.directory);
  CHECK(metadata.at("palette") == "pulsed");
  CHECK(metadata.at("expressions").front().at("frame") == 1);
  CHECK(ReadBytes(world.directory / "channel-0-frame-1.indices.u8") ==
        std::vector<unsigned char>{3, 2, 1, 0});
  std::vector<unsigned char> rgba;
  unsigned width = 0, height = 0;
  REQUIRE(lodepng::decode(rgba, width, height,
                          ReadBytes(world.directory / "atlas.png")) == 0);
  CHECK(width == 8);
  CHECK(height == 2);
  CHECK(std::vector<unsigned char>(rgba.begin(), rgba.begin() + 8) ==
        std::vector<unsigned char>{0, 0, 0, 0, 0, 255, 0, 255});
}

TEST_CASE(
    "Character export refuses invalid expressions before publishing files",
    "[character-inspection][combat-lab]") {
  CharacterExportWorld world;
  auto character = Character();
  character.channels[0].playback.current_frame = 100;
  CHECK_FALSE(VS::combat_lab::ExportCharacterInspection(character, 0, 12,
                                                        world.directory));
  CHECK_FALSE(std::filesystem::exists(world.directory));
}

TEST_CASE("Character export preserves peer playback and unknown ownership",
          "[character-inspection][combat-lab]") {
  CharacterExportWorld world;
  auto character = Character();
  character.shared_banks.push_back(
      {.slot = 0,
       .source = "fixture-set",
       .source_selector = 4,
       .playing = true,
       .peers = {{.actor_slot = 5,
                  .shared_slots = {0, 1},
                  .playing = true,
                  .clip = 1,
                  .pose_frame = 7,
                  .shares_texture_instance = false},
                 {.actor_slot = 6, .shared_slots = {0}}}});
  REQUIRE(VS::combat_lab::ExportCharacterInspection(character, 0, 37,
                                                    world.directory));
  const auto peers =
      Metadata(world.directory).at("shared_banks").front().at("peers");
  CHECK(peers ==
        nlohmann::json::array({{{"actor_slot", 5},
                                {"shared_slots", {0, 1}},
                                {"playing", true},
                                {"clip", 1},
                                {"pose_frame", 7},
                                {"shares_texture_instance", false}},
                               {{"actor_slot", 6},
                                {"shared_slots", {0}},
                                {"playing", false},
                                {"clip", nullptr},
                                {"pose_frame", nullptr},
                                {"shares_texture_instance", nullptr}}}));
}

TEST_CASE("Character export verifies an entry that has no source selector",
          "[character-inspection][combat-lab]") {
  CharacterExportWorld world;
  auto character = Character();
  character.shared_banks.push_back(
      {.slot = 0, .source = "fixture-set", .entry = 1});
  REQUIRE(VS::combat_lab::ExportCharacterInspection(character, 0, 38,
                                                    world.directory));
  const auto bank = Metadata(world.directory).at("shared_banks").front();
  CHECK(bank.at("association_verified") == true);
  CHECK(bank.at("entry") == 1);
  CHECK(bank.at("source_selector").is_null());
}

TEST_CASE("Character inspection reports which archetype parts are bound",
          "[character-inspection][combat-lab]") {
  namespace content = VS::Content;
  content::ActorArchetypeDefinition archetype;
  archetype.id = "archetype.fixture";
  archetype.source = "MAP/Z099U00.ZUD";
  auto body = std::make_shared<content::ShpModelDocument>();
  body->id = "model.actor.fixture";
  body->source = "fixture-body";
  archetype.body = body;
  archetype.body_model_id = "model.actor.fixture";
  auto weapon = std::make_shared<content::WepModelDocument>();
  weapon->id = "model.weapon.fixture";
  archetype.weapon = weapon;
  auto shield = std::make_shared<content::WepModelDocument>();
  shield->id = "model.shield.fixture";
  archetype.shield = shield;
  archetype.common_animation = std::make_shared<content::SeqFile>();
  archetype.common_animation_id = "animation.common.fixture";
  archetype.battle_animation = std::make_shared<content::SeqFile>();
  // A deduplicated copy of the weapon binds; other content does not.
  const content::WepModelDocument same_weapon = *weapon;
  content::WepModelDocument other_shield;
  other_shield.id = "model.shield.other";

  auto character = Character();
  character.archetype = VS::Game::InspectCharacterArchetype(
      archetype, "enemy.fixture",
      {.body = body.get(),
       .weapon = &same_weapon,
       .shield = &other_shield,
       .common_animation = &archetype.common_animation->bank});

  CharacterExportWorld world;
  REQUIRE(VS::combat_lab::ExportCharacterInspection(character, 0, 12,
                                                    world.directory));
  const auto inspected = Metadata(world.directory).at("archetype");
  CHECK(inspected.at("enemy_id") == "enemy.fixture");
  CHECK(inspected.at("id") == "archetype.fixture");
  CHECK(inspected.at("source") == "MAP/Z099U00.ZUD");
  const auto part = [](std::string_view role, const char* declared,
                       const char* resource, const char* source, bool bound) {
    const auto text = [](const char* value) {
      return value == nullptr ? nlohmann::json(nullptr) : nlohmann::json(value);
    };
    return nlohmann::json{{"role", role},
                          {"declared_id", text(declared)},
                          {"resource_id", text(resource)},
                          {"source", text(source)},
                          {"bound", bound}};
  };
  CHECK(inspected.at("parts") ==
        nlohmann::json::array(
            {part("body", "model.actor.fixture", "model.actor.fixture",
                  "fixture-body", true),
             part("weapon", nullptr, "model.weapon.fixture", nullptr, true),
             part("shield", nullptr, "model.shield.fixture", nullptr, false),
             part("common", "animation.common.fixture", nullptr, nullptr, true),
             part("battle", nullptr, nullptr, nullptr, false)}));
}

TEST_CASE("Character export never overwrites an existing capture",
          "[character-inspection][combat-lab]") {
  CharacterExportWorld world;
  const auto character = Character();
  REQUIRE(VS::combat_lab::ExportCharacterInspection(character, 0, 12,
                                                    world.directory));
  const auto metadata = Metadata(world.directory);
  CHECK_FALSE(VS::combat_lab::ExportCharacterInspection(character, 1, 13,
                                                        world.directory));
  CHECK(Metadata(world.directory) == metadata);
}
