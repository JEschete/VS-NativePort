// Hand-maintained tests for binding converted effect packages (#216): the
// runtime records a package binds are built from its typed definitions, with
// no legacy byte form between the document and the consumers.
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/SoundBanksLive.hpp"
#include "Audio/StreamControlLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ModuleData.hpp"
#include "Effects/ActionRequest.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/Instance.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageBinding.hpp"
#include "Effects/ParticleTextureAnimationLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/TransformsLive.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "TestSupport/EffectDrawReference.hpp"

namespace {
namespace content = VS::Content;
namespace effects = VS::Effects;
namespace reference = VS::test_support::effect_reference;

using Document = content::SharedEffectDocument;

// The action package bound fresh for Gravity (effect 84) as the current
// package; restored afterwards.
struct BindingFixture {
  effects::LiveEffectPackage saved_primary = effects::actionPackage;
  effects::LiveEffectPackage* saved_package = effects::package;
  decltype(effects::actionRequest.effect_id) saved_effect =
      effects::actionRequest.effect_id;

  BindingFixture() {
    effects::actionPackage = {};
    effects::package = &effects::actionPackage;
    effects::actionRequest.effect_id = effects::kGravityEffectId;
  }
  BindingFixture(const BindingFixture&) = delete;
  BindingFixture& operator=(const BindingFixture&) = delete;
  BindingFixture(BindingFixture&&) = delete;
  BindingFixture& operator=(BindingFixture&&) = delete;
  ~BindingFixture() {
    effects::actionPackage = saved_primary;
    effects::actionRequest.effect_id = saved_effect;
    effects::package = saved_package;
  }
};

constexpr std::uint8_t kSpritePage = 7;

// A 4-bit sprite on VRAM page 7 sampling the palette at (x, row).
content::EffectSprite Sprite(
    std::uint8_t u, std::uint16_t x = content::kEffectPaletteX,
    std::uint16_t row = content::kEffectPaletteFirstRow,
    content::EffectTextureDepth depth =
        content::EffectTextureDepth::kIndexed4) {
  return {.page = content::EffectVramPage{kSpritePage},
          .u = u,
          .v = 32,
          .width = 8,
          .height = 8,
          .depth = depth,
          .palette = content::EffectVramPalette{.vram_x = x, .vram_y = row},
          .corners = {}};
}

// One sprite per frame of channel 0, and the channels after it.
content::EffectSprites Sprites(std::size_t channels = 1) {
  content::EffectSprites sprites;
  sprites.sprites = {Sprite(16), Sprite(48)};
  sprites.channels.resize(channels);
  sprites.channels[0].frames = {{.first = 0, .count = 1},
                                {.first = 1, .count = 1}};
  for (std::size_t channel = 1; channel < channels; ++channel) {
    sprites.channels[channel].frames = {
        {.first = static_cast<std::uint16_t>(channel % 2), .count = 1}};
  }
  return sprites;
}

Document Shared(content::EffectPackage package, std::string id = "test") {
  return std::make_shared<const content::EffectDocument>(
      content::EffectDocument{.id = std::move(id),
                              .origin = std::nullopt,
                              .package = std::move(package)});
}

Document SpriteDocument(std::size_t channels = 1) {
  content::EffectPackage package;
  package.sprites = Sprites(channels);
  return Shared(std::move(package));
}

[[nodiscard]] bool Bind(
    effects::LiveEffectPackage& package, const Document& document,
    effects::EffectPaletteRows rows = effects::kAllEffectPaletteRows) {
  return effects::BindLiveEffectPackage(package, document, rows);
}

constexpr std::uint16_t Clut(std::uint32_t x, std::uint32_t row) {
  return static_cast<std::uint16_t>((row << 6) | (x / 16));
}

// The draw record of a sprite sampling the palette at (x, row).
effects::LivePackageTexture Texture(
    std::uint16_t x, std::uint16_t row,
    content::EffectTextureDepth depth =
        content::EffectTextureDepth::kIndexed4) {
  const auto texture = effects::PackageTextureOf(Sprite(0, x, row, depth), {});
  REQUIRE(texture.has_value());
  if (!texture) return {};
  CHECK(reference::Sprite(*texture).clut == Clut(x, row));
  return *texture;
}

effects::PaletteFault FaultOf(
    std::uint16_t x, std::uint16_t row,
    content::EffectTextureDepth depth = content::EffectTextureDepth::kIndexed4,
    effects::EffectPaletteRows rows = effects::kAllEffectPaletteRows) {
  return effects::PaletteFaultOf(Texture(x, row, depth), rows);
}

// An identity rotation with the given translation.
void SetTranslatedViewMatrix(const std::array<std::int32_t, 3>& translation) {
  VS::Render::FrameScratchpad().view_matrix = {};
  for (std::size_t axis = 0; axis < translation.size(); ++axis) {
    VS::Render::FrameScratchpad().view_matrix.m[axis][axis] = 4096;
    VS::Render::FrameScratchpad().view_matrix.t[axis] = translation[axis];
  }
}

using Frames = std::span<const content::EffectSpriteFrame>;

// Channel `channel`'s authored frames; empty when the package has none.
Frames FramesOf(const Document& document, std::size_t channel = 0) {
  const auto& sprites = document->package.sprites;
  if (!sprites || channel >= sprites->channels.size()) return {};
  return sprites->channels[channel].frames;
}

// `table` is `frames` itself, not a copy.
void CheckSharesFrames(Frames table, Frames frames) {
  CHECK(table.data() == frames.data());
  CHECK(table.size() == frames.size());
}

// `package` binds one channel; every table after it is empty.
void CheckOneChannel(const effects::LiveEffectPackage& package) {
  CHECK(package.texture_table_count == 1);
  for (std::size_t channel = 1; channel < package.texture_tables.size();
       ++channel) {
    CAPTURE(channel);
    CHECK(package.texture_tables[channel].empty());
  }
}

std::expected<std::vector<std::byte>, std::string> NoStream(
    std::string_view /*id*/) {
  return {};
}

// A program that moves by (3, 2), then holds frame 1 for 4 ticks and ends.
Document HeldFrameDocument() {
  content::EffectPackage package;
  package.sprites = Sprites();
  package.sprite_programs = {
      {.steps = {content::EffectMoveSprite{.x = 3, .y = 2},
                 content::EffectShowFrame{.frame = 1, .hold = 4, .depth = 0},
                 content::EffectStopProgram{}}}};
  return Shared(std::move(package));
}

// Page "page-a" in slot 2 and palette "palette-a" in slot 1.
content::EffectTextureBinding ImageBinding() {
  return {.pages = {{.slot = 2, .image = "page-a"}},
          .palette =
              content::EffectPaletteBinding{.slot = 1, .image = "palette-a"}};
}

// An additive 8-bit sprite on "page-a" sampling row 1, entry 32 of
// "palette-a".
content::EffectSprite ImageSprite() {
  content::EffectSprite sprite = Sprite(0);
  sprite.page = content::EffectImagePage{"page-a"};
  sprite.palette =
      content::EffectImagePalette{.image = "palette-a", .row = 1, .entry = 32};
  sprite.blend = content::EffectBlend::kAdd;
  sprite.depth = content::EffectTextureDepth::kIndexed8;
  sprite.corners = {-4, -5, 4, -5, -4, 5, 4, 6};
  return sprite;
}

// The action package still binds what `before` bound.
void CheckUnchanged(const effects::LiveEffectPackage& before) {
  CHECK(effects::actionPackage.source == before.source);
  CHECK(effects::actionPackage.textures.data() == before.textures.data());
  CHECK(effects::actionPackage.texture_tables[0].data() ==
        before.texture_tables[0].data());
  CHECK(effects::actionPackage.particle_definitions.empty());
  CHECK(effects::actionPackage.sound_bank == nullptr);
}

// Binding `package` as the action package is refused and changes nothing.
void CheckRefused(
    content::EffectPackage package, const effects::LiveEffectPackage& before,
    effects::EffectPaletteRows rows = effects::kAllEffectPaletteRows) {
  CHECK_FALSE(Bind(effects::actionPackage, Shared(std::move(package)), rows));
  CheckUnchanged(before);
}

// 3000 sprites: their block would outgrow the byte form's 16-bit size.
constexpr std::size_t kLargeSprites = 3000;

// One channel that shows the last of kLargeSprites sprites.
content::EffectPackage LargePackage() {
  content::EffectPackage package;
  content::EffectSprites& sprites = package.sprites.emplace();
  for (std::size_t index = 0; index < kLargeSprites; ++index) {
    sprites.sprites.push_back(Sprite(static_cast<std::uint8_t>(index)));
  }
  sprites.channels = {{.frames = {{.first = kLargeSprites - 1, .count = 1}}}};
  package.sprite_programs = {
      {.steps = {content::EffectShowFrame{.frame = 0, .hold = 2, .depth = 0},
                 content::EffectStopProgram{}}}};
  return package;
}

void CheckByteFormRefuses(const content::EffectPackage& package) {
  const auto encoded =
      content::EncodeEffectPackage(package, nullptr, NoStream, "large");
  REQUIRE_FALSE(encoded.has_value());
  if (!encoded) CHECK(encoded.error().contains("the byte form holds at most"));
}

// One animated transform attached to the request origin (actor 0x12) at
// unit scale.
Document AttachedTransformDocument() {
  content::EffectPackage package;
  package.parameters =
      content::EffectParameters{.gravity = {},
                                .drag = {},
                                .track_count = 0,
                                .timeline_map = {std::nullopt, std::nullopt},
                                .transform_count = std::nullopt};
  content::EffectTransform transform{};
  transform.animated = true;
  transform.attached = true;
  transform.keep_endpoint_bone = true;
  transform.attach_actor = 0x12;
  transform.scale.axes = {
      .x = {4096, 4096}, .y = {4096, 4096}, .z = {4096, 4096}};
  package.transforms = std::vector{transform};
  return Shared(std::move(package));
}

void CheckTranslation(const VS::Core::Math::MATRIX& matrix,
                      const std::array<std::int32_t, 3>& expected) {
  for (std::size_t axis = 0; axis < expected.size(); ++axis) {
    CAPTURE(axis);
    CHECK(matrix.t[axis] == expected[axis]);
  }
}
}  // namespace

TEST_CASE("Gravity material channels resolve only to its own authored channel",
          "[effects][package-binding][gravity-material]") {
  const BindingFixture fixture;
  const Document document = SpriteDocument();
  REQUIRE(Bind(effects::actionPackage, document));
  CHECK(effects::actionPackage.source == &document->package);
  CHECK(effects::actionPackage.texture_table_count == 2);
  CheckSharesFrames(effects::actionPackage.texture_tables[0],
                    FramesOf(document));
  CheckSharesFrames(effects::actionPackage.texture_tables[1],
                    FramesOf(document));
  REQUIRE(effects::actionPackage.textures.size() == 2);
  CHECK(effects::actionPackage.textures[1].u == 48);
}

TEST_CASE("Gravity's own channel binds only for its primary package",
          "[effects][package-binding][gravity-material]") {
  const BindingFixture fixture;
  const Document document = SpriteDocument();
  // Gravity bound as a secondary package keeps one channel.
  effects::LiveEffectPackage secondary{};
  REQUIRE(Bind(secondary, document));
  CheckOneChannel(secondary);
  // So does another effect, after Gravity's primary binding.
  REQUIRE(Bind(effects::actionPackage, document));
  effects::actionRequest.effect_id = 53;
  REQUIRE(Bind(effects::actionPackage, document));
  CheckOneChannel(effects::actionPackage);
}

TEST_CASE("Effect material reentry clears channels the new package lacks",
          "[effects][package-binding]") {
  const BindingFixture fixture;
  effects::actionRequest.effect_id = 53;
  const Document wide = SpriteDocument(4);
  REQUIRE(Bind(effects::actionPackage, wide));
  CHECK(effects::actionPackage.texture_table_count == 4);
  CHECK(effects::actionPackage.texture_tables[1].size() == 1);
  CHECK(effects::actionPackage.texture_tables[1][0].first == 1);
  CHECK(effects::actionPackage.texture_tables[2][0].first == 0);

  const Document narrow = SpriteDocument();
  REQUIRE(Bind(effects::actionPackage, narrow));
  CheckOneChannel(effects::actionPackage);
}

TEST_CASE("Packages replace only the blocks they hold",
          "[effects][package-binding]") {
  const BindingFixture fixture;
  content::EffectPackage first;
  first.sprites = Sprites();
  first.sprite_programs = {{.steps = {content::EffectStopProgram{}}}};
  first.particles = std::vector<content::EffectParticle>(3);
  const Document with_particles = Shared(std::move(first), "first");
  REQUIRE(Bind(effects::actionPackage, with_particles));
  CHECK(effects::actionPackage.particle_definitions.size() == 3);

  content::EffectPackage second;
  second.sprite_programs = {{.steps = {content::EffectStopProgram{}}},
                            {.steps = {content::EffectStopProgram{}}}};
  const Document programs_only = Shared(std::move(second), "second");
  REQUIRE(Bind(effects::actionPackage, programs_only));
  CHECK(effects::actionPackage.source == &programs_only->package);
  CHECK(effects::actionPackage.sprite_programs.size() == 2);
  // The first package's sprites and particles stay bound.
  CHECK(effects::actionPackage.particle_definitions.size() == 3);
  CHECK(effects::actionPackage.texture_tables[0].data() ==
        FramesOf(with_particles).data());
  CHECK(effects::actionPackage.textures.size() == 2);
}

TEST_CASE("Gravity animation keeps authored holds, offsets and ended frames",
          "[effects][package-binding][gravity-material]") {
  const BindingFixture fixture;
  const Document document = HeldFrameDocument();
  REQUIRE(Bind(effects::actionPackage, document));
  effects::LiveParticleTextureAnimation animation{};
  effects::LiveInitializeParticleTextureAnimation(&animation, 1, 0);
  REQUIRE(animation.program == &effects::actionPackage.sprite_programs[0]);
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  // Channel 1 shares channel 0's frames.
  CHECK(animation.texture_info == &effects::actionPackage.texture_tables[0][1]);
  CHECK(animation.frame_offset_x == 3);
  CHECK(animation.frame_offset_y == 2);
  CHECK(animation.frame_timer == 4);
  CHECK(animation.cursor == 2);
}

TEST_CASE("Gravity animation draws a held frame until its hold runs out",
          "[effects][package-binding][gravity-material]") {
  const BindingFixture fixture;
  const Document document = HeldFrameDocument();
  REQUIRE(Bind(effects::actionPackage, document));
  effects::LiveParticleTextureAnimation animation{};
  effects::LiveInitializeParticleTextureAnimation(&animation, 1, 0);
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  const auto* frame = animation.texture_info;
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  CHECK(animation.texture_info == frame);
  CHECK(animation.frame_timer == 2);
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  CHECK(animation.texture_info == frame);
  CHECK(animation.frame_timer == 0);
  CHECK(animation.cursor == 2);
}

TEST_CASE("Ended and delayed sprite programs keep the explicit frame state",
          "[effects][package-binding]") {
  const BindingFixture fixture;
  content::EffectPackage package;
  package.sprites = Sprites();
  package.sprite_programs = {{.steps = {content::EffectStopProgram{}}}};
  const Document document = Shared(std::move(package));
  REQUIRE(Bind(effects::actionPackage, document));
  effects::LiveParticleTextureAnimation animation{};
  effects::LiveInitializeParticleTextureAnimation(&animation, 1, 0);
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  CHECK(animation.texture_info == nullptr);
  CHECK(animation.cursor == 0);
  animation.texture_info = &effects::actionPackage.texture_tables[1][0];
  animation.frame_timer = 4;
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  CHECK(animation.texture_info == &effects::actionPackage.texture_tables[0][0]);
  CHECK(animation.frame_timer == 2);
  CHECK(animation.cursor == 0);
}

TEST_CASE("Sprites resolve their bound page and palette images",
          "[effects][package-binding][effect-palette]") {
  const auto texture = effects::PackageTextureOf(ImageSprite(), ImageBinding());
  REQUIRE(texture.has_value());
  if (!texture) return;
  // Page 24 + slot 2 is column 10 of the second row.
  CHECK(reference::Sprite(*texture).tpage ==
        (10U | (1U << 4) | (1U << 5) | (1U << 7)));
  CHECK(reference::Sprite(*texture).clut == Clut(768 + 32, 240 + 1 + 1));
  CHECK(texture->material ==
        effects::EffectMaterial{
            .surface = {.sheet = 2,
                        .row = 2,
                        .first_color = 32,
                        .depth = content::ImageDepth::kIndexed8},
            .blend = VS::Render::BlendMode::kAdd});
  CHECK(texture->corners[3].x == 4);
  CHECK(texture->corners[3].y == 6);
  // A semi-transparent sprite sets CLUT bit 15 for the particle quad.
  content::EffectSprite blended = ImageSprite();
  blended.semi_transparent = true;
  const auto semi = effects::PackageTextureOf(blended, ImageBinding());
  REQUIRE(semi.has_value());
  if (semi) {
    CHECK(reference::Sprite(*semi).clut ==
          (Clut(768 + 32, 240 + 1 + 1) | 0x8000U));
  }
}

TEST_CASE("Sprites refuse page and palette images their package lacks",
          "[effects][package-binding][effect-palette]") {
  content::EffectSprite unbound_page = ImageSprite();
  unbound_page.page = content::EffectImagePage{"page-b"};
  const auto page = effects::PackageTextureOf(unbound_page, ImageBinding());
  REQUIRE_FALSE(page.has_value());
  if (!page) CHECK(page.error().contains("page-b"));
  content::EffectSprite unbound_palette = ImageSprite();
  unbound_palette.palette =
      content::EffectImagePalette{.image = "palette-b", .row = 0, .entry = 0};
  const auto palette =
      effects::PackageTextureOf(unbound_palette, ImageBinding());
  REQUIRE_FALSE(palette.has_value());
  if (!palette) CHECK(palette.error().contains("palette-b"));
}

TEST_CASE("Effect sprites sample loaded effect CLUT rows",
          "[effects][package-binding][effect-palette]") {
  using enum effects::PaletteFault;
  using Depth = content::EffectTextureDepth;
  CHECK(FaultOf(1008, 244) == kNone);
  CHECK(FaultOf(768, 241, Depth::kIndexed8) == kNone);
  CHECK(FaultOf(0, 0, Depth::kDirect16) == kNone);
  CHECK(FaultOf(768, 240, Depth::kIndexed4, effects::kSystemPaletteRows) ==
        kNone);
  // Bit 15 is the semi-transparency hint, not part of the row.
  effects::LivePackageTexture hinted = Texture(768, 241);
  hinted.material.semi_transparent = true;
  CHECK(effects::PaletteFaultOf(hinted, effects::kAllEffectPaletteRows) ==
        kNone);
}

TEST_CASE("Effect sprites outside their loaded palette are refused",
          "[effects][package-binding][effect-palette]") {
  using enum effects::PaletteFault;
  using Depth = content::EffectTextureDepth;
  CHECK(FaultOf(752, 241) == kColumn);
  CHECK(FaultOf(784, 241, Depth::kIndexed8) == kColumn);
  CHECK(FaultOf(768, 239) == kRow);
  CHECK(FaultOf(768, 245, Depth::kIndexed8) == kRow);
  CHECK(FaultOf(768, 241, Depth::kIndexed4, effects::kSystemPaletteRows) ==
        kUnbound);
  // The first refused sprite is reported.
  const std::array textures{Texture(768, 240), Texture(768, 245)};
  CHECK(effects::CheckPaletteReferences(textures, 0) ==
        effects::PaletteCheck{.fault = kUnbound, .texture = 0});
  CHECK(effects::DescribePaletteFault(kUnbound).find("row") !=
        std::string_view::npos);
}

TEST_CASE("A refused package binds nothing",
          "[effects][package-binding][effect-palette]") {
  const BindingFixture fixture;
  const Document bound = SpriteDocument();
  REQUIRE(Bind(effects::actionPackage, bound));
  const effects::LiveEffectPackage before = effects::actionPackage;

  // A sprite on row 241, which only the system palette's row 240 misses.
  content::EffectPackage unloaded_row;
  unloaded_row.sprites = Sprites();
  unloaded_row.sprites->sprites[1] = Sprite(48, 768, 241);
  unloaded_row.particles = std::vector<content::EffectParticle>(2);
  CheckRefused(std::move(unloaded_row), before, effects::kSystemPaletteRows);

  // A frame that draws past the last sprite.
  content::EffectPackage past_sprites;
  past_sprites.sprites = Sprites();
  past_sprites.sprites->channels[0].frames[1] = {.first = 1, .count = 2};
  past_sprites.particles = std::vector<content::EffectParticle>(2);
  CheckRefused(std::move(past_sprites), before);

  // Neither an unresolved authoring reference nor an offline byte program
  // can stand in for a loaded sound.
  content::EffectPackage unresolved;
  unresolved.sound_sequences = content::EffectSoundSequences{
      std::nullopt, content::EmbeddedAudio{"sequence.sfx.sample", {}}};
  CheckRefused(std::move(unresolved), before);
  content::EffectPackage set_start;
  set_start.sound_programs =
      std::vector<content::EffectSoundProgram>{std::vector<std::byte>(16)};
  CheckRefused(std::move(set_start), before);
  content::EffectPackage headerless;
  headerless.sound_programs = std::vector<content::EffectSoundProgram>{
      std::nullopt, std::vector<std::byte>(4)};
  CheckRefused(std::move(headerless), before);

  // An audio stream without a store to convert it from.
  {
    const content::DataStore::ScopedOverride no_store;
    content::EffectPackage streamed;
    streamed.audio_stream = "missing";
    CheckRefused(std::move(streamed), before);
  }
  CHECK_FALSE(effects::BindLiveEffectPackage(effects::actionPackage, nullptr,
                                             effects::kAllEffectPaletteRows));
  CheckUnchanged(before);
}

TEST_CASE("Packages bind content the byte form cannot hold",
          "[effects][package-binding]") {
  const BindingFixture fixture;
  effects::actionRequest.effect_id = 53;
  content::EffectPackage package = LargePackage();
  REQUIRE(content::ValidateEffectPackage(package, "large").has_value());
  CheckByteFormRefuses(package);

  const Document document = Shared(std::move(package));
  REQUIRE(Bind(effects::actionPackage, document));
  REQUIRE(effects::actionPackage.textures.size() == kLargeSprites);
  effects::LiveParticleTextureAnimation animation{};
  effects::LiveInitializeParticleTextureAnimation(&animation, 0, 0);
  effects::LiveAdvanceParticleTextureAnimation(&animation);
  REQUIRE(animation.texture_info != nullptr);
  CHECK(animation.texture_info->first == kLargeSprites - 1);
  CHECK(effects::actionPackage.textures[animation.texture_info->first].u ==
        static_cast<std::uint8_t>(kLargeSprites - 1));
}

TEST_CASE("Effect origin is the canonical primary request focus position",
          "[effects][gravity-placement][placement-red]") {
  // D_800F5310, the original's effect origin, is the request's focus point.
  constexpr std::uint32_t kRequestAddress = 0x800F5230;
  constexpr std::uint32_t kOriginAddress = 0x800F5310;
  STATIC_CHECK(offsetof(effects::LiveActionEffectRequest, position) ==
               kOriginAddress - kRequestAddress);
  const auto symbols = content::ModuleSymbols();
  CHECK(content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                      kOriginAddress) == nullptr);
  CHECK(content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                      kRequestAddress) ==
        &effects::actionRequest);
}

TEST_CASE("The retired package binders have no original module address",
          "[effects][package-binding]") {
  const auto symbols = content::ModuleSymbols();
  // func_800D7A14 (texture tables) and func_800D8060 (package blocks).
  CHECK(content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                      0x800D7A14U) == nullptr);
  CHECK(content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                      0x800D8060U) == nullptr);
}

TEST_CASE(
    "Authored Gravity origin attachment projects the actual request target",
    "[effects][gravity-placement][placement-red]") {
  const BindingFixture fixture;
  const auto saved_request = effects::actionRequest;
  const auto saved_view = VS::Render::FrameScratchpad().view_matrix;
  const Document document = AttachedTransformDocument();
  REQUIRE(Bind(effects::actionPackage, document));
  REQUIRE(effects::actionPackage.transform_count == 1);

  effects::LiveEffectInstance instance{};
  effects::actionRequest.position = {1200, -384, 900, 0};
  SetTranslatedViewMatrix({-100, 200, 600});
  effects::LiveInitializeTransformStates(&instance);
  effects::LiveUpdateEffectTransforms(&instance);
  CheckTranslation(instance.transforms[0].world, {1200, -384, 900});
  CheckTranslation(instance.transforms[0].view, {1100, -184, 1500});
  effects::actionRequest = saved_request;
  VS::Render::FrameScratchpad().view_matrix = saved_view;
}

namespace {
constexpr std::size_t kPackageCount = 290;
constexpr std::size_t kWordBytes = 4;
constexpr unsigned kByteBits = 8;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr std::uint32_t kSpriteBlock = 1;
constexpr std::uint32_t kParticleBlock = 5;
constexpr std::size_t kDescriptorOffsetAt = 2;

// The little-endian value of `bytes`.
std::uint32_t Little(std::span<const std::byte> bytes) {
  std::uint32_t value = 0;
  for (auto byte = bytes.rbegin(); byte != bytes.rend(); ++byte) {
    value = (value << kByteBits) | std::to_integer<std::uint32_t>(*byte);
  }
  return value;
}

// Block `type`'s payload in an encoded package; empty when it has none.
std::span<const std::byte> BlockPayload(std::span<const std::byte> package,
                                        std::uint32_t type) {
  std::size_t at = 0;
  while (at + kWordBytes <= package.size()) {
    const std::uint32_t header = Little(package.subspan(at, kWordBytes));
    const std::size_t size = header & kBlockSizeMask;
    if ((header >> kBlockTypeShift) == 0 || size < kWordBytes ||
        size > package.size() - at) {
      break;
    }
    if ((header >> kBlockTypeShift) == type) {
      return package.subspan(at + kWordBytes, size - kWordBytes);
    }
    at += size;
  }
  return {};
}

content::ImageFileReader EffectFiles() {
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (!store) return {};
  return content::DirectoryFileReader(store->Root());
}

// The byte form of `effect` the retired parser read, its stream empty.
std::vector<std::byte> LegacyBytes(const content::EffectDocument& effect) {
  auto encoded = content::EncodeEffectPackage(effect.package, nullptr, NoStream,
                                              effect.id, EffectFiles());
  INFO((encoded ? std::string{} : encoded.error()));
  REQUIRE(encoded.has_value());
  if (!encoded) return {};
  return *std::move(encoded);
}

template <std::size_t Bytes, typename Record>
void CheckRecords(std::span<const Record> records,
                  std::span<const std::byte> block) {
  REQUIRE(block.size() >= records.size() * Bytes);
  for (std::size_t index = 0; index < records.size(); ++index) {
    CAPTURE(index);
    const auto record = block.subspan(index * Bytes).template first<Bytes>();
    CHECK(std::ranges::equal(
        std::bit_cast<std::array<std::byte, Bytes>>(records[index]), record));
  }
}

// The bound runtime records match, field for field, the records the retired
// byte parser read from the package's sprite and particle blocks.
void CheckRuntimeRecords(const content::EffectDocument& effect,
                         const effects::LiveEffectPackage& package) {
  const std::vector<std::byte> bytes = LegacyBytes(effect);
  if (effect.package.sprites) {
    const auto block = BlockPayload(bytes, kSpriteBlock);
    REQUIRE(block.size() >= kWordBytes);
    const std::size_t descriptors =
        Little(block.subspan(kDescriptorOffsetAt, 2));
    REQUIRE(descriptors <= block.size());
    std::vector<reference::SpriteRecord> records;
    records.reserve(package.textures.size());
    for (const auto& texture : package.textures) {
      records.push_back(reference::Sprite(texture));
    }
    CheckRecords<sizeof(reference::SpriteRecord)>(
        std::span<const reference::SpriteRecord>(records),
        block.subspan(descriptors));
  }
  if (effect.package.particles) {
    const auto block = BlockPayload(bytes, kParticleBlock);
    REQUIRE(block.size() >= kWordBytes);
    CHECK(Little(block.first(kWordBytes)) ==
          package.particle_definitions.size());
    CheckRecords<sizeof(effects::LiveParticleDefinition)>(
        std::span<const effects::LiveParticleDefinition>(
            package.particle_definitions),
        block.subspan(kWordBytes));
  }
}

// Each bound material retains the authoring transparency flag.
std::size_t CheckSemiTransparentSprites(
    const content::EffectSprites& sprites,
    const effects::LiveEffectPackage& package) {
  CHECK(package.textures.size() == sprites.sprites.size());
  CHECK(std::cmp_equal(package.texture_table_count, sprites.channels.size()));
  std::size_t semi_transparent = 0;
  std::size_t mismatched = 0;
  for (std::size_t index = 0;
       index < package.textures.size() && index < sprites.sprites.size();
       ++index) {
    const bool bound = package.textures[index].material.semi_transparent;
    semi_transparent += bound ? 1 : 0;
    mismatched += bound != sprites.sprites[index].semi_transparent ? 1 : 0;
  }
  CHECK(mismatched == 0);
  return semi_transparent;
}

// The sprite, program, timeline, curve and script blocks `package` binds;
// returns how many sprites it binds as semi-transparent.
std::size_t CheckBoundSprites(const content::EffectPackage& source,
                              const effects::LiveEffectPackage& package) {
  CHECK(package.source == &source);
  const std::size_t semi_transparent =
      source.sprites ? CheckSemiTransparentSprites(*source.sprites, package)
                     : 0;
  if (source.sprite_programs) {
    CHECK(package.sprite_programs.data() == source.sprite_programs->data());
  }
  if (source.timelines) {
    CHECK(package.timelines.data() == source.timelines->data());
  }
  if (source.curves) CHECK(package.curves == &*source.curves);
  if (source.script) CHECK(package.script == &*source.script);
  return semi_transparent;
}

// The particle, transform, parameter, vibration and sound blocks `package`
// binds.
void CheckBoundRecords(const content::EffectPackage& source,
                       const effects::LiveEffectPackage& package) {
  if (source.particles) {
    CHECK(package.particle_definitions.size() == source.particles->size());
  }
  if (source.transforms) {
    CHECK(package.transform_definitions.size() == source.transforms->size());
  }
  if (source.parameters) CHECK(package.parameters == &*source.parameters);
  if (source.vibrations) {
    CHECK(package.vibrations.data() == source.vibrations->data());
  }
  CHECK_FALSE(source.sound_programs);
  if (source.sound_sequences) CHECK(package.sound_bank != nullptr);
  if (source.audio_stream) {
    CHECK(package.auxiliary_sound != nullptr);
    CHECK(package.auxiliary_sound_handle != 0);
  }
}

// The extracted data's converted effects, from the shared store.
class ExtractedEffects {
 public:
  ExtractedEffects() {
    if (!content::DataStore::OpenShared("Native/data")) {
      SKIP("Extracted Native/data is unavailable");
    }
    const content::DataStore* store = content::DataStore::Get();
    REQUIRE(store != nullptr);
    if (store == nullptr) return;
    const auto required = store->RequireConversions();
    INFO((required ? std::string{} : required.error()));
    REQUIRE(required.has_value());
    auto loaded = content::LoadEffectPackages(*store);
    INFO((loaded ? std::string{} : loaded.error()));
    REQUIRE(loaded.has_value());
    if (loaded) catalog_ = *std::move(loaded);
  }

  // Effect `effect` sharing the catalog's lifetime.
  [[nodiscard]] Document Shared(const content::EffectDocument& effect) const {
    return {catalog_, &effect};
  }
  [[nodiscard]] const content::EffectPackageCatalog& Catalog() const {
    REQUIRE(catalog_ != nullptr);
    return *catalog_;
  }

 private:
  content::SharedEffectPackages catalog_;
};

// The rows package `number` samples: E000 the system palette, any other the
// rows its configured CLUT fills.
effects::EffectPaletteRows PaletteRowsOf(const content::EffectPackage& package,
                                         std::uint32_t number) {
  if (number == 0) return effects::kSystemPaletteRows;
  effects::EffectResourceState state{};
  REQUIRE(effects::ConfigureTextureLoads(state, &package) ==
          effects::EffectConfigurationRefusal::kNone);
  return effects::BoundEffectPaletteRows(state.textures);
}

// Releases the room sound bank and stream bound packages leave behind.
struct AudioRelease {
  AudioRelease() = default;
  AudioRelease(const AudioRelease&) = delete;
  AudioRelease& operator=(const AudioRelease&) = delete;
  AudioRelease(AudioRelease&&) = delete;
  AudioRelease& operator=(AudioRelease&&) = delete;
  ~AudioRelease() {
    static_cast<void>(VS::Audio::UnbindLiveRoomCutsceneStream());
    static_cast<void>(VS::Audio::LiveUnbindRoomSfxBank());
  }
};

// `effect` binds, and its records match those of its byte form.
std::size_t CheckBindsFromDefinitions(const ExtractedEffects& data,
                                      const content::EffectDocument& effect) {
  INFO(effect.id);
  REQUIRE(effect.origin.has_value());
  if (!effect.origin) return 0;
  const auto number = content::EffectPackageNumber(effect.origin->source);
  REQUIRE(number.has_value());
  if (!number) return 0;
  effects::LiveEffectPackage package{};
  REQUIRE(effects::BindLiveEffectPackage(
      package, data.Shared(effect), PaletteRowsOf(effect.package, *number)));
  const std::size_t semi_transparent =
      CheckBoundSprites(effect.package, package);
  CheckBoundRecords(effect.package, package);
  CheckRuntimeRecords(effect, package);
  static_cast<void>(VS::Audio::UnbindLiveRoomCutsceneStream());
  return semi_transparent;
}

// The counted blocks of E000, the resident package every battle binds.
void CheckResidentBlocks(const effects::LiveEffectPackage& package) {
  CHECK(package.texture_table_count == 1);
  CHECK(package.sprite_programs.size() == 19);
  CHECK(package.timelines.size() == 49);
  CHECK(package.particle_definitions.size() == 46);
  CHECK(package.parameters != nullptr);
  CHECK_FALSE(package.transform_definitions.empty());
  CHECK_FALSE(package.vibrations.empty());
}

// `effect` with its first sprite and particle edited.
content::EffectDocument EditFirstRecords(
    const content::EffectDocument& effect) {
  content::EffectDocument edited = effect;
  auto& sprites = edited.package.sprites;
  auto& particles = edited.package.particles;
  REQUIRE(sprites.has_value());
  REQUIRE(particles.has_value());
  if (!sprites || !particles) return edited;
  REQUIRE_FALSE(sprites->sprites.empty());
  REQUIRE_FALSE(particles->empty());
  content::EffectSprite& sprite = sprites->sprites.front();
  sprite.u = static_cast<std::uint8_t>(sprite.u + 1);
  sprite.corners[0] = static_cast<std::int16_t>(sprite.corners[0] - 7);
  content::EffectParticle& particle = particles->front();
  particle.ring_segments =
      static_cast<std::uint8_t>(particle.ring_segments + 3);
  return edited;
}

// `effect` parsed back from its text form.
Document ThroughText(const content::EffectDocument& effect) {
  const std::string text = content::FormatEffectDocument(effect);
  auto parsed = content::ParseEffectDocument(std::as_bytes(std::span(text)),
                                             "edited", EffectFiles());
  INFO((parsed ? std::string{} : parsed.error()));
  REQUIRE(parsed.has_value());
  if (!parsed) return nullptr;
  return std::make_shared<const content::EffectDocument>(*std::move(parsed));
}

// `package` holds the edited first sprite and particle of `edited`.
void CheckEditedRecords(const content::EffectPackage& edited,
                        const effects::LiveEffectPackage& package) {
  REQUIRE(edited.sprites.has_value());
  REQUIRE(edited.particles.has_value());
  if (!edited.sprites || !edited.particles) return;
  REQUIRE_FALSE(package.textures.empty());
  REQUIRE_FALSE(package.particle_definitions.empty());
  const content::EffectSprite& sprite = edited.sprites->sprites.front();
  CHECK(package.textures[0].u == sprite.u);
  CHECK(package.textures[0].corners[0].x == sprite.corners[0]);
  CHECK(package.particle_definitions[0].ring_segments ==
        edited.particles->front().ring_segments);
}
}  // namespace

TEST_CASE("Every converted effect package binds from its typed definitions",
          "[effects][package-binding][extract]") {
  const ExtractedEffects data;
  const content::EffectPackageCatalog& catalog = data.Catalog();
  REQUIRE(catalog.Effects().size() == kPackageCount);
  const BindingFixture fixture;
  const AudioRelease release;
  std::size_t semi_transparent = 0;
  for (const content::EffectDocument& effect : catalog.Effects()) {
    semi_transparent += CheckBindsFromDefinitions(data, effect);
  }
  // The disc's sprite records set CLUT bit 15 on 13,088 of 13,348 sprites.
  CHECK(semi_transparent == 13088);
}

TEST_CASE("The resident effect package binds the blocks every battle uses",
          "[effects][package-binding][extract]") {
  const ExtractedEffects data;
  const content::EffectDocument* resident = data.Catalog().FindPackage(0);
  REQUIRE(resident != nullptr);
  if (resident == nullptr) return;
  const BindingFixture fixture;
  const AudioRelease release;
  effects::LiveEffectPackage package{};
  REQUIRE(effects::BindLiveEffectPackage(package, data.Shared(*resident),
                                         effects::kSystemPaletteRows));
  CheckResidentBlocks(package);
  REQUIRE(package.curves != nullptr);
  CHECK(package.curves->size() == 32);
}

// Every renderer behavior a converted package names is a native behavior;
// the two stat-item effects share PLG198's ring in their first slot.
TEST_CASE("Converted effect packages name only native renderer behaviors",
          "[effects][package-binding][extract]") {
  const ExtractedEffects data;
  std::size_t named = 0;
  for (const content::EffectDocument& effect : data.Catalog().Effects()) {
    INFO(effect.id);
    CHECK(effect.package.behaviors.size() <= content::kEffectBehaviorBudget);
    for (const std::optional<std::string>& behavior :
         effect.package.behaviors) {
      if (!behavior) continue;
      INFO(*behavior);
      CHECK(effects::FindBehavior(*behavior).has_value());
      ++named;
    }
  }
  CHECK(named > 0);
  for (const std::uint32_t number : {198U, 199U}) {
    INFO("package " << number);
    const content::EffectDocument* effect = data.Catalog().FindPackage(number);
    REQUIRE(effect != nullptr);
    if (effect == nullptr) continue;
    const auto& behaviors = effect->package.behaviors;
    REQUIRE_FALSE(behaviors.empty());
    CHECK(behaviors.front() == std::optional<std::string>{"PLG198.Ring"});
  }
}

// An authored edit to the native document is what binds; nothing encodes or
// repacks the original package.
TEST_CASE("An edited effect document binds without repacking",
          "[effects][package-binding][extract]") {
  const ExtractedEffects data;
  const content::EffectDocument* effect =
      data.Catalog().Find("effect.recover-50-hp");
  REQUIRE(effect != nullptr);
  if (effect == nullptr) return;
  const content::EffectDocument edited = EditFirstRecords(*effect);
  const Document document = ThroughText(edited);
  REQUIRE(document != nullptr);

  const BindingFixture fixture;
  const AudioRelease release;
  effects::LiveEffectPackage package{};
  REQUIRE(Bind(package, document));
  CheckEditedRecords(edited.package, package);
}
