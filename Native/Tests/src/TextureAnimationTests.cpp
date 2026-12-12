#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorTexture.hpp"
#include "Actors/Animation.hpp"
#include "Actors/TextureAnimation.hpp"
#include "Actors/TextureAnimationLive.hpp"
#include "Actors/TextureAnimationRecords.hpp"
#include "Actors/Textures.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ChannelWarnings.hpp"

using VS::Legacy::ClearOTagR;

// Contracts of the #276 row 22 texture animation: the keyed channels, the
// frame and scripted cell copies and the scrolling regions (BATTLE.PRG
// 40564.c:1301-1640).
namespace {
namespace actors = VS::Actors;
using actors::TextureAnimationCommand;
using actors::TextureAnimationKey;
using actors::TextureAnimationMode;
using actors::TextureAnimationSlot;
using actors::TextureDepth;
using actors::TextureMove;
using VS::test_support::ChannelWarnings;
using VS::test_support::Refused;

// One timeline per channel; the keys past the list have no frame.
class TestKeys final : public actors::TextureAnimationKeys {
 public:
  int timeline = 1;
  std::array<std::vector<TextureAnimationKey>,
             actors::kTextureAnimationChannels>
      channels;

  [[nodiscard]] TextureAnimationKey Key(int channel, int requested,
                                        int index) const override {
    const auto& keys = channels.at(static_cast<std::size_t>(channel));
    if (requested != timeline || index < 0 ||
        static_cast<std::size_t>(index) >= keys.size()) {
      return {};
    }
    return keys.at(static_cast<std::size_t>(index));
  }
};

// A channel playing timeline 1.
constexpr TextureAnimationSlot kPlaying = [] {
  TextureAnimationSlot slot;
  slot.timeline = 1;
  slot.mode = TextureAnimationMode::kPlaying;
  return slot;
}();

// The frame's primitive buffer and ordering tables, replaced for one test.
struct LiveFrame {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_table = VS::Render::legacyOrderingTables[0];
  void* saved_overlay_table = VS::Render::legacyCurrentOrderingTable;
  int saved_framebuffer = VS::Render::frameBuf;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x20000 / 4, 0xDEADBEEF);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(0x2088 / 4);

  LiveFrame() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyCurrentOrderingTable = ordering.data();
    VS::Render::FrameScratchpad().primitive_cursor = storage.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 18;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
  LiveFrame(const LiveFrame&) = delete;
  LiveFrame& operator=(const LiveFrame&) = delete;
  LiveFrame(LiveFrame&&) = delete;
  LiveFrame& operator=(LiveFrame&&) = delete;
  ~LiveFrame() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_table;
    VS::Render::legacyCurrentOrderingTable = saved_overlay_table;
    VS::Render::frameBuf = saved_framebuffer;
  }

  // The queued moves as their source, destination and size words.
  struct Move {
    std::uint32_t source = 0;
    std::uint32_t destination = 0;
    std::uint32_t size = 0;

    friend bool operator==(const Move&, const Move&) = default;
  };

  [[nodiscard]] std::vector<Move> Moves() const {
    const auto* cursor = static_cast<const std::uint32_t*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const auto words = static_cast<std::size_t>(cursor - storage.data());
    std::vector<Move> moves;
    for (std::size_t packet = 0;
         packet + VS::Render::kTextureMovePacketWords <= words;
         packet += VS::Render::kTextureMovePacketWords) {
      moves.push_back(
          {.source = static_cast<std::uint32_t>(storage[packet + 3]),
           .destination = static_cast<std::uint32_t>(storage[packet + 4]),
           .size = static_cast<std::uint32_t>(storage[packet + 5])});
    }
    return moves;
  }
};

[[nodiscard]] constexpr std::uint32_t Packed(std::uint32_t x, std::uint32_t y) {
  return (y << 16) | x;
}

// The actor table, the shared bank, the slot tables, the key tables and the
// tick speed, set for one test and then restored. Slot 0 sits at column 4,
// page 0, row 1; the shared bank is 0 with sheet page 0x1A.
struct LiveTextureState {
  decltype(VS::Actors::actorRecords) saved_actors = VS::Actors::actorRecords;
  std::uint8_t saved_bank = VS::Actors::sharedSequenceBankIndex;
  std::array<std::uint8_t, 4> saved_pages{};
  decltype(VS::Actors::textureSlotOrigins) saved_origins =
      VS::Actors::textureSlotOrigins;
  decltype(VS::Actors::textureSlotRowOffsets) saved_rows =
      VS::Actors::textureSlotRowOffsets;
  decltype(VS::Actors::sheathedWeaponAnimationBases) saved_channel0_keys =
      VS::Actors::sheathedWeaponAnimationBases;
  std::remove_cvref_t<decltype(VS::Actors::secondarySlotSequences[2])>
      saved_channel1_keys = VS::Actors::secondarySlotSequences[2];
  int saved_tick_speed = VS::State::tickSpeed;
  std::vector<std::unique_ptr<VS::Actors::ActorRecord>> records;

  LiveTextureState() {
    std::copy_n(std::begin(VS::Actors::sharedSequenceBankTexturePages),
                saved_pages.size(), saved_pages.begin());
    std::fill(std::begin(VS::Actors::actorRecords),
              std::end(VS::Actors::actorRecords), nullptr);
    VS::Actors::sharedSequenceBankIndex = 0;
    VS::Actors::sharedSequenceBankTexturePages[0] = 0x1A;
    const std::array<std::uint8_t, 4> origin{4, 0, 0, 0};
    std::ranges::copy(origin, std::begin(VS::Actors::textureSlotOrigins));
    VS::Actors::textureSlotRowOffsets[0] = 1;
  }
  LiveTextureState(const LiveTextureState&) = delete;
  LiveTextureState& operator=(const LiveTextureState&) = delete;
  LiveTextureState(LiveTextureState&&) = delete;
  LiveTextureState& operator=(LiveTextureState&&) = delete;
  ~LiveTextureState() {
    std::ranges::copy(saved_actors, std::begin(VS::Actors::actorRecords));
    VS::Actors::sharedSequenceBankIndex = saved_bank;
    std::ranges::copy(saved_pages,
                      std::begin(VS::Actors::sharedSequenceBankTexturePages));
    std::ranges::copy(saved_origins,
                      std::begin(VS::Actors::textureSlotOrigins));
    std::ranges::copy(saved_rows,
                      std::begin(VS::Actors::textureSlotRowOffsets));
    std::ranges::copy(saved_channel0_keys,
                      std::begin(VS::Actors::sheathedWeaponAnimationBases));
    std::ranges::copy(saved_channel1_keys,
                      std::begin(VS::Actors::secondarySlotSequences[2]));
    VS::State::tickSpeed = saved_tick_speed;
  }

  // A 4-bit actor in slot 0 with bank 0's row 7 and overlay 0 at (16, 20),
  // 32x12, whose channels copy cells of two columns from (32, 5) over it.
  VS::Actors::ActorRecord& AddActor(int actor_id) {
    records.push_back(std::make_unique<VS::Actors::ActorRecord>());
    VS::Actors::ActorRecord& actor = *records.back();
    actor.instance.slot = static_cast<std::uint8_t>(actor_id);
    actor.texture_slot = 0;
    actor.texture_row_offsets[0] = 7;
    actor.texture_overlays[0] = {.x = 16, .y = 20, .width = 32, .height = 12};
    for (VS::Actors::TextureAnimationFrame& frames :
         actor.texture_animation_frames) {
      frames = {
          .overlay_index = 1, .source_x = 32, .source_y = 5, .columns = 2};
    }
    VS::Actors::actorRecords[actor_id] = &actor;
    return actor;
  }
};

// The move of the 4-bit cell `frame` of LiveTextureState::AddActor's sheet.
[[nodiscard]] LiveFrame::Move ActorFrameMove(std::uint32_t frame) {
  return {.source = Packed(640 + 8 + ((frame % 2) * 8),
                           256 + 5 + 7 + ((frame / 2) * 12)),
          .destination = Packed(256 + 4, 64 + 20),
          .size = Packed(8, 12)};
}
}  // namespace

TEST_CASE("Texture animation play starts a timeline at its first key",
          "[actors-appearance-rendering][actors]") {
  TextureAnimationSlot slot{.current_frame = 4, .key_index = 6, .ticks = 9};
  actors::SetTextureAnimation(slot, 0, 3, 5, TextureAnimationCommand::kPlay);
  CHECK(slot == TextureAnimationSlot{.timeline = 5,
                                     .mode = TextureAnimationMode::kPlaying,
                                     .current_frame = 4});

  // Channel 1 starts ten ticks per actor id along, keeping the low byte.
  TextureAnimationSlot second;
  actors::SetTextureAnimation(second, 1, 3, 5, TextureAnimationCommand::kPlay);
  CHECK(second.ticks == 30);
  actors::SetTextureAnimation(second, 1, 30, 6, TextureAnimationCommand::kPlay);
  CHECK(second.ticks == 300 % 256);

  // The record keeps four bits of the timeline.
  TextureAnimationSlot masked;
  actors::SetTextureAnimation(masked, 0, 0, 0x13,
                              TextureAnimationCommand::kPlay);
  CHECK(masked.timeline == 3);
}

TEST_CASE("Playing timeline 0 or the timeline already playing keeps its place",
          "[actors-appearance-rendering][actors]") {
  const TextureAnimationSlot playing{.timeline = 5,
                                     .mode = TextureAnimationMode::kPlaying,
                                     .current_frame = 2,
                                     .key_index = 3,
                                     .ticks = 4};
  TextureAnimationSlot slot = playing;
  actors::SetTextureAnimation(slot, 0, 1, 5, TextureAnimationCommand::kPlay);
  CHECK(slot == playing);
  actors::SetTextureAnimation(slot, 0, 1, 0, TextureAnimationCommand::kPlay);
  CHECK(slot == playing);

  // A paused timeline played again restarts.
  slot.mode = TextureAnimationMode::kPaused;
  actors::SetTextureAnimation(slot, 0, 1, 5, TextureAnimationCommand::kPlay);
  CHECK(slot == TextureAnimationSlot{.timeline = 5,
                                     .mode = TextureAnimationMode::kPlaying,
                                     .current_frame = 2});
}

TEST_CASE("Texture animation stop and pause toggle only change the mode",
          "[actors-appearance-rendering][actors]") {
  TextureAnimationSlot slot{.timeline = 5,
                            .mode = TextureAnimationMode::kPlaying,
                            .current_frame = 2,
                            .key_index = 3,
                            .ticks = 4};
  TextureAnimationSlot expected = slot;
  actors::SetTextureAnimation(slot, 0, 0, 7,
                              TextureAnimationCommand::kTogglePause);
  expected.mode = TextureAnimationMode::kPaused;
  CHECK(slot == expected);
  actors::SetTextureAnimation(slot, 0, 0, 7,
                              TextureAnimationCommand::kTogglePause);
  expected.mode = TextureAnimationMode::kPlaying;
  CHECK(slot == expected);
  actors::SetTextureAnimation(slot, 0, 0, 7, TextureAnimationCommand::kStop);
  expected.mode = TextureAnimationMode::kStopping;
  CHECK(slot == expected);
  // A stopping timeline is not paused.
  actors::SetTextureAnimation(slot, 0, 0, 7,
                              TextureAnimationCommand::kTogglePause);
  CHECK(slot == expected);
}

TEST_CASE("Texture animation steps through its keys by duration and wraps",
          "[actors-appearance-rendering][actors]") {
  TestKeys keys;
  keys.channels[0] = {{.frame = 3, .duration = 1}, {.frame = 5}};
  std::array<TextureAnimationSlot, 2> slots{kPlaying, {}};

  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{2, std::nullopt});
  CHECK(slots[0] == TextureAnimationSlot{.timeline = 1,
                                         .mode = TextureAnimationMode::kPlaying,
                                         .current_frame = 3,
                                         .ticks = 1});
  // Past key 0's duration of one tick.
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{4, std::nullopt});
  CHECK(slots[0].key_index == 1);
  CHECK(slots[0].ticks == 0);
  // Key 2 has no frame, so the timeline wraps to key 0.
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{2, std::nullopt});
  CHECK(slots[0].key_index == 0);
}

TEST_CASE("A due key without a frame ends the texture animation update",
          "[actors-appearance-rendering][actors]") {
  TestKeys keys;
  keys.channels[1] = {{.frame = 2}};
  std::array<TextureAnimationSlot, 2> slots{kPlaying, kPlaying};

  // Channel 0's timeline has no frames: channel 1 neither steps nor copies.
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{});
  CHECK(slots[1] == kPlaying);
  CHECK(slots[0].ticks == 0);

  // Channel 0 copies before channel 1 ends the update.
  keys.channels = {
      std::vector<TextureAnimationKey>{{.frame = 6, .duration = 9}},
      std::vector<TextureAnimationKey>{}};
  slots = {kPlaying, kPlaying};
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{5, std::nullopt});
}

TEST_CASE("Stopping texture animations end at frame 1 and paused ones hold",
          "[actors-appearance-rendering][actors]") {
  TestKeys keys;
  keys.channels[0] = {{.frame = 1, .duration = 9}};
  keys.channels[1] = {{.frame = 4, .duration = 9}};
  std::array<TextureAnimationSlot, 2> slots{
      TextureAnimationSlot{.timeline = 1,
                           .mode = TextureAnimationMode::kStopping,
                           .current_frame = 2},
      TextureAnimationSlot{.timeline = 1,
                           .mode = TextureAnimationMode::kPaused,
                           .current_frame = 3}};
  const TextureAnimationSlot paused = slots[1];

  // Stopping plays on until the shown frame is 1.
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{0, std::nullopt});
  CHECK(slots[1] == paused);
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{});
  CHECK(slots[0].timeline == 0);

  // Another mode copies the shown frame without stepping.
  slots[1].mode = std::bit_cast<TextureAnimationMode>(std::uint8_t{5});
  CHECK(actors::StepTextureAnimations(slots, keys) ==
        actors::TextureAnimationFrames{std::nullopt, 2});
  CHECK(slots[1].ticks == 0);
}

TEST_CASE("A channel without sheet columns falls back on its cell origin",
          "[actors-appearance-rendering][actors]") {
  const actors::TextureCellSheet sheet{
      .overlay = 2, .source_x = 8, .source_y = 9, .columns = 3};
  const actors::TextureCellOrigin origin{.x = 4, .y = 6, .columns = 2};
  CHECK(actors::ChannelCellSheet(sheet, origin, 1) == sheet);
  CHECK(actors::ChannelCellSheet({}, origin, 0) ==
        actors::TextureCellSheet{
            .overlay = 5, .source_x = 4, .source_y = 6, .columns = 2});
  CHECK(actors::ChannelCellSheet({}, origin, 1) ==
        actors::TextureCellSheet{
            .overlay = 7, .source_x = 4, .source_y = 6, .columns = 2});
  CHECK_FALSE(actors::ChannelCellSheet({}, {}, 0).has_value());
}

TEST_CASE("Texture frames copy the sheet cell over the overlay",
          "[actors-appearance-rendering][actors]") {
  const actors::TextureCellSheet sheet{
      .overlay = 1, .source_x = 32, .source_y = 5, .columns = 2};
  const actors::TextureOverlay overlay{
      .x = 16, .y = 20, .width = 32, .height = 12};
  actors::ActorTextureLayout layout{.depth = TextureDepth::k8Bit,
                                    .sheet_page = 10,
                                    .sheet_row = 7,
                                    .slot_x = 4,
                                    .slot_row = 1};
  // Frame 3 is column 1 of sheet row 1, in halfwords of two texels.
  CHECK(actors::TextureFrameMove(sheet, overlay, layout, 3) ==
        TextureMove{.source = {.x = 640 + 16 + 16,
                               .y = 256 + 5 + 12 + 7,
                               .width = 16,
                               .height = 12},
                    .x = 256 + 8,
                    .y = 64 + 20});
  layout.depth = TextureDepth::k4Bit;
  CHECK(actors::TextureFrameMove(sheet, overlay, layout, 3) ==
        TextureMove{.source = {.x = 640 + 8 + 8,
                               .y = 256 + 5 + 12 + 7,
                               .width = 8,
                               .height = 12},
                    .x = 256 + 4,
                    .y = 64 + 20});
}

TEST_CASE("Reloading the shared bank restarts actors with a sheet row",
          "[actors-appearance-rendering][actors]") {
  CHECK(actors::RestartsTextureFrames(1, 1, 0));
  CHECK(actors::RestartsTextureFrames(2, 2, 0xFE));
  // No row in the bank.
  CHECK_FALSE(actors::RestartsTextureFrames(1, 1, actors::kNoTextureRow));
  // Another bank is not the shared one.
  CHECK_FALSE(actors::RestartsTextureFrames(0, 1, 0));
}

TEST_CASE("Native facial cells quantize their origin and stride independently",
          "[actors-appearance-rendering][native-texture-cells]") {
  const auto depth = GENERATE(TextureDepth::k4Bit, TextureDepth::k8Bit);
  const actors::TextureCellSheet sheet{
      .overlay = 1, .source_x = 7, .source_y = 9, .columns = 3};
  const actors::TextureOverlay overlay{
      .x = 13, .y = 17, .width = 7, .height = 5};
  const bool eight_bit = depth == TextureDepth::k8Bit;
  CHECK(actors::TextureFramePixels(sheet, overlay, depth, 5) ==
        actors::TexturePixelMove{.source_x = eight_bit ? 18 : 12,
                                 .source_y = 14,
                                 .target_x = 12,
                                 .target_y = 17,
                                 .width = eight_bit ? 6 : 4,
                                 .height = 5});
  CHECK(actors::TextureOverlayPixels(7, 9, overlay, depth) ==
        actors::TexturePixelMove{.source_x = eight_bit ? 6 : 4,
                                 .source_y = 9,
                                 .target_x = 12,
                                 .target_y = 17,
                                 .width = eight_bit ? 6 : 4,
                                 .height = 5});
  const actors::ActorTextureLayout layout{.depth = depth,
                                          .sheet_page = 3,
                                          .sheet_row = 23,
                                          .slot_x = 4,
                                          .slot_y = 1,
                                          .slot_row = 2};
  TextureMove packed{.source = {.x = 195, .y = 293, .width = 1, .height = 5},
                     .x = 259,
                     .y = 401};
  if (eight_bit) {
    packed.source.x = 201;
    packed.source.width = 3;
    packed.x = 262;
  }
  CHECK(actors::TextureFrameMove(sheet, overlay, layout, 5) == packed);
}

TEST_CASE("Scripted texture copies take the cell at their own position",
          "[actors-appearance-rendering][actors]") {
  const actors::TextureOverlay overlay{
      .x = 8, .y = 4, .width = 16, .height = 8};
  const actors::ActorTextureLayout layout{
      .sheet_page = 2, .sheet_row = 5, .slot_x = 1, .slot_y = 1, .slot_row = 2};
  CHECK(
      actors::TextureOverlayMove(40, 3, overlay, layout) ==
      TextureMove{
          .source = {.x = 128 + 10, .y = 256 + 3 + 5, .width = 4, .height = 8},
          .x = 64 + 2,
          .y = 256 + 128 + 4});
}

TEST_CASE("Texture scrolling steps a layer once its timer passes the interval",
          "[actors-appearance-rendering][actors]") {
  actors::TextureScrolling scrolling;
  scrolling.bounds[0] = {.width = 16, .height = 8};
  scrolling.states[0] = {
      .x = 2, .y = 1, .step_x = 2, .step_y = 1, .interval = 2};
  scrolling.overlays[0] = {.x = 4, .y = 6, .width = 8, .height = 4};
  // Layer 1 has no width and never runs.
  scrolling.states[1] = {.interval = 0, .timer = 9};
  const actors::ActorTextureLayout layout{.slot_x = 1, .slot_row = 1};

  CHECK(actors::StepTextureScrolling(scrolling, layout, 4,
                                     actors::kNoCarriedScrollHeight) ==
        actors::TextureScrollMoves{});
  CHECK(scrolling.states[0].timer == 2);
  CHECK(scrolling.states[1].timer == 9);
  // The window steps and is copied over the overlay, in 4-bit halfwords.
  CHECK(actors::StepTextureScrolling(scrolling, layout, 4,
                                     actors::kNoCarriedScrollHeight) ==
        actors::TextureScrollMoves{TextureMove{
            .source = {.x = 64 + 1, .y = 64 + 2, .width = 2, .height = 4},
            .x = 64 + 1,
            .y = 64 + 6}});
  CHECK(scrolling.states[0] ==
        actors::TextureScrollState{
            .x = 4, .y = 2, .step_x = 2, .step_y = 1, .interval = 2});
}

TEST_CASE("Texture scroll windows snap back or bounce at their bounds",
          "[actors-appearance-rendering][actors]") {
  actors::TextureScrolling scrolling;
  scrolling.bounds[0] = {.x = 2, .y = 2, .width = 16, .height = 8};
  scrolling.states[0] = {.x = 8, .y = 5, .step_x = 3, .step_y = -4};
  scrolling.overlays[0] = {.width = 8, .height = 4};
  actors::TextureScrolling bouncing = scrolling;
  bouncing.bounds[0].bounces = true;

  (void)actors::StepTextureScrolling(scrolling, {}, 2,
                                     actors::kNoCarriedScrollHeight);
  CHECK(scrolling.states[0] ==
        actors::TextureScrollState{.x = 2, .y = 2, .step_x = 3, .step_y = -4});
  // Bouncing steps back by the step and reverses it.
  (void)actors::StepTextureScrolling(bouncing, {}, 2,
                                     actors::kNoCarriedScrollHeight);
  CHECK(bouncing.states[0] ==
        actors::TextureScrollState{.x = 5, .y = 9, .step_x = -3, .step_y = 4});
}

TEST_CASE("Native scroll rectangles keep pixel coordinates and copy cadence",
          "[actors-appearance-rendering][native-texture-scroll]") {
  const auto depth = GENERATE(TextureDepth::k4Bit, TextureDepth::k8Bit);
  actors::TextureScrolling scrolling;
  scrolling.bounds[0] = {.width = 16, .height = 16};
  scrolling.states[0] = {.x = 5, .y = 2, .step_x = 1, .interval = 1};
  scrolling.overlays[0] = {.x = 7, .y = 8, .width = 7, .height = 3};
  CHECK(actors::StepTextureScrollingPixels(scrolling, depth, 2, -1) ==
        actors::ScrollPixelMoves{});
  const auto moves =
      actors::StepTextureScrollingPixels(scrolling, depth, 2, -1);
  const bool eight_bit = depth == TextureDepth::k8Bit;
  CHECK(moves == actors::ScrollPixelMoves{
                     actors::TexturePixelMove{.source_x = eight_bit ? 6 : 4,
                                              .source_y = 2,
                                              .target_x = eight_bit ? 6 : 4,
                                              .target_y = 8,
                                              .width = eight_bit ? 6 : 4,
                                              .height = 3}});
  CHECK(scrolling.states[0].x == 6);
  CHECK(scrolling.states[0].timer == 0);
}

TEST_CASE(
    "Texture scrolling skips a due layer whose width is the carried height",
    "[actors-appearance-rendering][actors]") {
  actors::TextureScrolling scrolling;
  for (std::size_t layer = 0; layer < actors::kTextureScrollLayers; ++layer) {
    scrolling.bounds.at(layer) = {.width = 16, .height = 16};
    scrolling.states.at(layer) = {.step_x = 1};
    scrolling.overlays.at(layer) = {.width = 4, .height = 4};
  }
  // The caller's 16 skips layer 0. Layer 1 copies a window 4 high, so layer
  // 2, 4 wide, is skipped; the skip carries nothing, so layer 3 runs.
  scrolling.bounds[1].width = 8;
  scrolling.bounds[2].width = 4;
  scrolling.states[2].timer = 7;
  const actors::TextureScrollMoves moves =
      actors::StepTextureScrolling(scrolling, {}, 2, 16);
  CHECK(std::array<bool, 4>{moves[0].has_value(), moves[1].has_value(),
                            moves[2].has_value(), moves[3].has_value()} ==
        std::array<bool, 4>{false, true, false, true});
  CHECK(std::array<int, 4>{scrolling.states[0].x, scrolling.states[1].x,
                           scrolling.states[2].x, scrolling.states[3].x} ==
        std::array<int, 4>{0, 1, 0, 1});
  // A skipped layer still restarts its timer.
  CHECK(scrolling.states[2] == actors::TextureScrollState{.step_x = 1});
}

TEST_CASE("The texture depth flag is bit 27 of the word before sequenceFlags",
          "[actors-appearance-rendering][actors]") {
  // The original tested bit 27 of the word eight bytes before the sequence
  // flags; the record names that bit is_8bit_texture.
  auto actor = std::make_unique<VS::Actors::ActorRecord>();
  actor->is_8bit_texture = 1;
  const auto bytes =
      std::bit_cast<std::array<std::byte, sizeof(VS::Actors::ActorRecord)>>(
          *actor);
  std::uint32_t word = 0;
  std::memcpy(
      &word,
      std::span(bytes)
          .subspan(offsetof(VS::Actors::ActorRecord, common_entry_count) - 8,
                   sizeof word)
          .data(),
      sizeof word);
  CHECK(word == (1U << 27));
}

TEST_CASE("Live texture animation commands bind the actor's channel",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  ChannelWarnings warnings{"actors"};
  VS::Actors::ActorRecord& actor = state.AddActor(2);

  CHECK(actors::SetLiveActorTextureAnimation(2, 1, 3, 1) == 0);
  const VS::Actors::TextureAnimationSlotRecord& slot =
      actor.texture_animation_slots[1];
  CHECK(std::array<int, 5>{slot.timeline, slot.mode, slot.current_frame,
                           slot.key_index,
                           slot.ticks} == std::array<int, 5>{3, 1, 0, 0, 20});
  // Another command changes nothing.
  CHECK(actors::SetLiveActorTextureAnimation(2, 1, 3, 3) == 0);
  CHECK(slot.mode == 1);
  // An empty slot or a channel past 1 is -1, as in the original.
  CHECK(actors::SetLiveActorTextureAnimation(4, 0, 3, 1) == -1);
  CHECK(actors::SetLiveActorTextureAnimation(2, 2, 3, 1) == -1);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Live texture animation commands refuse a negative channel or id",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  ChannelWarnings warnings{"actors"};
  state.AddActor(2);

  CHECK(actors::SetLiveActorTextureAnimation(2, -1, 3, 1) == -1);
  CHECK(actors::SetLiveActorTextureAnimation(17, 0, 3, 1) == -1);
  const std::string operation = "SetActorTextureAnimation";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(operation, "channel -1 is negative"),
            Refused(operation, "actor id 17 is outside the actor table")});
}

TEST_CASE("Live texture animation updates copy both channels' key frames",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  VS::Actors::ActorRecord& actor = state.AddActor(1);
  // Timeline 2: channel 0 keys sit 28 apart, channel 1 keys 8 apart.
  constexpr std::size_t kChannel0Key = std::size_t{2} * 28 * 2;
  VS::Actors::sheathedWeaponAnimationBases[kChannel0Key] = 3;
  VS::Actors::sheathedWeaponAnimationBases[kChannel0Key + 1] = 4;
  VS::Actors::secondarySlotSequences[2][0] = {.frame = 2, .duration = 4};
  for (VS::Actors::TextureAnimationSlotRecord& slot :
       actor.texture_animation_slots) {
    slot.timeline = 2;
    slot.mode = 1;
  }

  actors::UpdateLiveActorTextureAnimations(&actor);
  CHECK(frame.Moves() ==
        std::vector<LiveFrame::Move>{ActorFrameMove(2), ActorFrameMove(1)});
  CHECK(actor.texture_animation_slots[0].current_frame == 3);
  CHECK(actor.texture_animation_slots[1].current_frame == 2);
  CHECK(actor.texture_animation_slots[1].ticks == 1);

  // Without a sheet page nothing steps.
  VS::Actors::sharedSequenceBankTexturePages[0] = 0;
  actors::UpdateLiveActorTextureAnimations(&actor);
  CHECK(frame.Moves().size() == 2);
  CHECK(actor.texture_animation_slots[1].ticks == 1);
}

TEST_CASE("Live texture frames copy the sheet cell unless the row is unset",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  VS::Actors::ActorRecord& actor = state.AddActor(1);

  actors::UploadLiveActorTextureFrame(&actor, 0, 3);
  CHECK(frame.Moves() == std::vector<LiveFrame::Move>{ActorFrameMove(3)});
  // An unset row copies nothing, as in the original.
  actor.texture_row_offsets[0] = 0xFF;
  actors::UploadLiveActorTextureFrame(&actor, 0, 3);
  CHECK(frame.Moves().size() == 1);
}

TEST_CASE("Live texture frames are refused outside the record's tables",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  ChannelWarnings warnings{"actors"};
  VS::Actors::ActorRecord& actor = state.AddActor(1);

  actor.texture_animation_frames[0].overlay_index = 9;
  actors::UploadLiveActorTextureFrame(&actor, 0, 3);
  actor.texture_animation_frames[0].overlay_index = 1;
  actor.texture_slot = 38;
  actors::UploadLiveActorTextureFrame(&actor, 0, 3);
  VS::Actors::sharedSequenceBankIndex = 3;
  actors::UploadLiveActorTextureFrame(&actor, 0, 3);
  actors::UploadLiveActorTextureFrame(&actor, 2, 3);
  actors::UploadLiveActorTextureFrame(nullptr, 0, 3);
  CHECK(frame.Moves().empty());
  const std::string operation = "UploadActorTextureFrame";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(operation, "sheet overlay 9 is outside 1..8"),
            Refused(operation, "texture slot 38 is outside the slot tables"),
            Refused(operation, "sequence bank 3 has no texture row"),
            Refused(operation, "channel 2 is outside the channels"),
            Refused(operation, "null actor")});
}

TEST_CASE("Live texture frame resets copy frame 0 for the shared bank's actors",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  state.AddActor(1);
  state.AddActor(5).texture_row_offsets[0] = 0xFF;
  VS::Actors::ActorRecord& eight_bit = state.AddActor(9);
  eight_bit.is_8bit_texture = 1;

  // Another bank is not the shared one.
  actors::ResetLiveActorTextureFrames(1);
  CHECK(frame.Moves().empty());
  actors::ResetLiveActorTextureFrames(0);
  const LiveFrame::Move wide{.source = Packed(640 + 16, 256 + 5 + 7),
                             .destination = Packed(256 + 8, 64 + 20),
                             .size = Packed(16, 12)};
  CHECK(frame.Moves() == std::vector<LiveFrame::Move>{
                             ActorFrameMove(0), ActorFrameMove(0), wide, wide});
}

TEST_CASE("Live scripted texture copies take the actor's overlay",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  ChannelWarnings warnings{"actors"};
  VS::Actors::ActorRecord& actor = state.AddActor(3);
  // A scripted copy adds even an unset row.
  actor.texture_row_offsets[0] = 0xFF;

  actors::UploadLiveActorTextureOverlay(
      3, {.overlay = 0, .source_x = 40, .source_y = 3});
  CHECK(frame.Moves() ==
        std::vector<LiveFrame::Move>{{.source = Packed(640 + 10, 256 + 3 + 255),
                                      .destination = Packed(256 + 4, 64 + 20),
                                      .size = Packed(8, 12)}});
  actors::UploadLiveActorTextureOverlay(3, {.overlay = 8});
  actors::UploadLiveActorTextureOverlay(4, {});
  actors::UploadLiveActorTextureOverlay(17, {});
  VS::Actors::sharedSequenceBankTexturePages[0] = 0;
  actors::UploadLiveActorTextureOverlay(17, {});
  CHECK(frame.Moves().size() == 1);
  const std::string operation = "UploadActorTextureOverlay";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(operation, "overlay 8 is outside 0..7"),
            Refused(operation, "empty actor slot"),
            Refused(operation, "actor id 17 is outside the actor table")});
}

TEST_CASE("Live texture scrolling runs its timers without a usable slot",
          "[actors-appearance-rendering][actors]") {
  LiveTextureState state;
  LiveFrame frame;
  ChannelWarnings warnings{"actors"};
  VS::Actors::ActorRecord& actor = state.AddActor(1);
  VS::State::tickSpeed = 2;
  actor.texture_scroll_bounds[0].width = 16;
  actor.texture_scroll_bounds[0].height = 16;
  actor.texture_scroll[0].step_x = 1;
  actor.texture_overlays[0] = {.x = 8, .y = 0, .width = 4, .height = 4};

  actors::UpdateLiveActorTextureScrolling(&actor);
  CHECK(frame.Moves() ==
        std::vector<LiveFrame::Move>{{.source = Packed(256, 64),
                                      .destination = Packed(256 + 2, 64),
                                      .size = Packed(1, 4)}});
  CHECK(actor.texture_scroll[0].x == 1);
  actor.texture_slot = 0xFF;
  actors::UpdateLiveActorTextureScrolling(&actor);
  CHECK(actor.texture_scroll[0].x == 2);
  CHECK(frame.Moves().size() == 1);
  actors::UpdateLiveActorTextureScrolling(nullptr);
  const std::string operation = "UpdateActorTextureScrolling";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused(operation, "texture slot 255 is outside the slot tables"),
            Refused(operation, "null actor")});
}

TEST_CASE("Texture animation bindings retire the module entries they replace",
          "[actors-appearance-rendering][actors][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  // The texture animation is typed C++ now; no BATTLE.PRG image or table
  // stores these addresses.
  constexpr std::array<unsigned, 6> kRetired{0x800AAD4Cu, 0x800AAE9Cu,
                                             0x800AB098u, 0x800AB2ACu,
                                             0x800AB358u, 0x800AB4F0u};
  for (const auto address : kRetired) {
    INFO("address " << address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}

namespace {
using VS::Content::ImageDepth;
using VS::Content::NativeImage;
using VS::Render::TextureInstance;
using VS::Render::TexturePatch;

std::shared_ptr<NativeImage> TextureBase(ImageDepth depth) {
  auto image = std::make_shared<NativeImage>();
  image->depth = depth;
  image->width = 8;
  image->height = 2;
  image->indices = {0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3};
  image->palettes = {{0, 0x8000, 0x001F, 0x83E0}, {0, 0x8000, 0x7C00, 0xFFFF}};
  return image;
}

std::shared_ptr<NativeImage> TextureSource(ImageDepth depth) {
  auto image = TextureBase(depth);
  image->indices = {3, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1, 1, 0, 0, 0, 0};
  image->palettes[0][3] = 0x7FFF;
  return image;
}

TexturePatch FirstPatch(std::shared_ptr<const NativeImage> source) {
  return {.source = std::move(source),
          .source_x = 1,
          .width = 3,
          .height = 1,
          .target_x = 1};
}

TexturePatch ExtraIndexPatch(ImageDepth depth) {
  const auto source = TextureSource(depth);
  const auto entries = VS::Content::PaletteCapacity(depth);
  source->indices[0] = static_cast<std::uint8_t>(entries - 1);
  for (auto& palette : source->palettes) palette.resize(entries);
  return {.source = source, .width = 1, .height = 1};
}

void CheckTexturePixels(const TextureInstance& instance,
                        const NativeImage& base,
                        std::vector<std::uint8_t> indices) {
  auto expected = base;
  expected.indices = std::move(indices);
  CHECK(instance.Image() == expected);
}

std::shared_ptr<VS::Content::ShpModelDocument> TextureModel(ImageDepth depth) {
  auto definition = std::make_shared<VS::Content::ShpModelDocument>();
  definition->id = "model.test.texture";
  definition->shp.colored = depth == ImageDepth::kIndexed4;
  VS::Content::ShpTexture texture;
  texture.flags = definition->shp.colored ? VS::Content::kShp4BitTexture
                                          : VS::Content::kShp8BitTexture;
  texture.width_byte = definition->shp.colored ? 2 : 4;
  texture.height_byte = 1;
  texture.palette_words = 2;
  texture.palettes = {0, 0x8000, 0xFFFF, 0x001F};
  texture.pixels = definition->shp.colored
                       ? std::vector<std::uint8_t>{0x10, 0x32, 0x10, 0x32,
                                                   0x10, 0x32, 0x10, 0x32}
                       : TextureBase(depth)->indices;
  definition->shp.texture = std::move(texture);
  return definition;
}

std::shared_ptr<const actors::ActorTextureResource> ActorTextureResourceFor(
    ImageDepth depth) {
  auto resource = actors::BuildActorTexture(TextureModel(depth));
  if (!resource) throw std::logic_error(resource.error());
  return std::move(*resource);
}

std::shared_ptr<actors::ActorTextureInstance> ActorTextureFor(
    std::shared_ptr<const actors::ActorTextureResource> resource) {
  auto instance = actors::ActorTextureInstance::Create(std::move(resource));
  if (!instance) throw std::logic_error(instance.error());
  return std::make_shared<actors::ActorTextureInstance>(std::move(*instance));
}

constexpr std::array<std::uint16_t, 4> kActorColors{0, 0x8000, 0x001F, 0x83E0};
constexpr auto kNormalPalette = actors::ActorTexturePalette::kNormal;
constexpr auto kPulsedPalette = actors::ActorTexturePalette::kPulsed;
constexpr auto kActorBlend = VS::Render::BlendMode::kAverage;
}  // namespace

TEST_CASE("Native texture patches isolate actors sharing the same base",
          "[texture-instance][native-actor-textures]") {
  for (const auto depth : {ImageDepth::kIndexed4, ImageDepth::kIndexed8}) {
    DYNAMIC_SECTION("depth " << static_cast<int>(depth)) {
      const auto base = TextureBase(depth);
      const auto original = *base;
      auto first = TextureInstance::Create(base);
      auto second = TextureInstance::Create(base);
      REQUIRE(first.has_value());
      REQUIRE(second.has_value());
      if (!first || !second) return;
      const auto source = TextureSource(depth);
      const auto patch = FirstPatch(source);
      const TexturePatch other{.source = source,
                               .source_x = 4,
                               .source_y = 1,
                               .width = 3,
                               .height = 1,
                               .target_x = 5,
                               .target_y = 1};
      REQUIRE(first->ReplacePatches(std::span(&patch, 1)));
      REQUIRE(second->ReplacePatches(std::span(&other, 1)));
      CheckTexturePixels(*first, original,
                         {0, 3, 3, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3});
      CheckTexturePixels(*second, original,
                         {0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 0, 0, 0});
      CHECK(*base == original);
    }
  }
}

TEST_CASE("Replacing native texture patches restores old footprints",
          "[texture-instance][native-actor-textures]") {
  const auto base = TextureBase(ImageDepth::kIndexed4);
  auto instance = TextureInstance::Create(base);
  REQUIRE(instance.has_value());
  if (!instance) return;
  auto patch = FirstPatch(TextureSource(ImageDepth::kIndexed4));
  auto overlap = patch;
  overlap.source_x = 0;
  overlap.source_y = 1;
  overlap.width = 1;
  overlap.target_x = 2;
  REQUIRE(instance->ReplacePatches(std::array{patch, overlap}));
  CheckTexturePixels(*instance, *base,
                     {0, 3, 1, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3});
  patch.target_x = 5;
  patch.target_y = 1;
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  CheckTexturePixels(*instance, *base,
                     {0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 3, 3, 3});
  SECTION("removing all patches") { REQUIRE(instance->ReplacePatches({})); }
  SECTION("repeated restoration") {
    instance->Restore();
    instance->Restore();
  }
  CHECK(instance->Image() == *base);
}

TEST_CASE("Native texture patch bounds refuse overflow without partial writes",
          "[texture-instance][native-actor-textures]") {
  auto instance = TextureInstance::Create(TextureBase(ImageDepth::kIndexed8));
  REQUIRE(instance.has_value());
  if (!instance) return;
  const auto patch = FirstPatch(TextureSource(ImageDepth::kIndexed8));
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  const auto before = instance->Image();
  for (const auto member : {&TexturePatch::source_x, &TexturePatch::source_y,
                            &TexturePatch::target_x, &TexturePatch::target_y,
                            &TexturePatch::width, &TexturePatch::height}) {
    auto invalid = patch;
    invalid.*member = std::numeric_limits<std::uint32_t>::max();
    const auto result = instance->ReplacePatches(std::array{
        TexturePatch{.source = patch.source, .width = 1, .height = 1},
        invalid});
    REQUIRE_FALSE(result.has_value());
    if (result) return;
    CHECK(result.error().starts_with("texture patch 1:"));
    CHECK(instance->Image() == before);
  }
}

TEST_CASE("Native texture patches validate image and palette bindings",
          "[texture-instance][native-actor-textures]") {
  auto instance = TextureInstance::Create(TextureBase(ImageDepth::kIndexed4));
  REQUIRE(instance.has_value());
  if (!instance) return;
  const auto source = TextureSource(ImageDepth::kIndexed4);
  auto patch = FirstPatch(source);
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  const auto before = instance->Image();
  SECTION("missing source") { patch.source.reset(); }
  SECTION("incompatible depth") { source->depth = ImageDepth::kIndexed8; }
  SECTION("truncated upload") { source->indices.pop_back(); }
  SECTION("empty width") { patch.width = 0; }
  SECTION("empty height") { patch.height = 0; }
  SECTION("unbound palette index") {
    for (auto& row : source->palettes) row.push_back(0x0010);
    source->indices[1] = 4;
  }
  CHECK_FALSE(instance->ReplacePatches(std::span(&patch, 1)));
  CHECK(instance->Image() == before);
}

TEST_CASE("Native texture creation rejects missing and incomplete bases",
          "[texture-instance][native-actor-textures]") {
  CHECK_FALSE(TextureInstance::Create(nullptr));
  const auto base = TextureBase(ImageDepth::kIndexed4);
  base->indices.pop_back();
  CHECK_FALSE(TextureInstance::Create(base));
}

TEST_CASE("Native direct texture patches preserve color words and ownership",
          "[texture-instance][native-actor-textures]") {
  auto base = std::make_shared<NativeImage>();
  base->depth = ImageDepth::kDirect16;
  base->width = 4;
  base->height = 1;
  base->texels = {0x8000, 0x001F, 0x03E0, 0x7C00};
  const auto original = *base;
  auto instance = TextureInstance::Create(base);
  REQUIRE(instance.has_value());
  if (!instance) return;
  auto source = std::make_shared<NativeImage>(*base);
  source->texels = {0x0000, 0x8000, 0xFFFF, 0x1234};
  const TexturePatch patch{
      .source = source, .width = 3, .height = 1, .target_x = 1};
  base.reset();
  source.reset();
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  CHECK(instance->Image().texels ==
        std::vector<std::uint16_t>{0x8000, 0x0000, 0x8000, 0xFFFF});
  instance->Restore();
  CHECK(instance->Image() == original);
  CHECK_FALSE(instance->ReplacePalettes(
      std::array{std::vector<std::uint16_t>{0x001F, 0x8000, 0xFFFF, 0}}));
  CHECK_FALSE(instance->ResetPalettes(1));
}

TEST_CASE("Native palette replacement owns exact actor-local color words",
          "[texture-instance][native-actor-textures][native-palette-state]") {
  const auto depth = GENERATE(ImageDepth::kIndexed4, ImageDepth::kIndexed8);
  const auto base = TextureBase(depth);
  const auto original = *base;
  auto first = TextureInstance::Create(base);
  auto second = TextureInstance::Create(base);
  REQUIRE(first.has_value());
  REQUIRE(second.has_value());
  if (!first || !second) return;
  auto palettes = original.palettes;
  palettes[0] = {0x8000, 0, 0xFFFF, 0x001F};
  palettes.push_back({0x83E0, 0x7C00, 0x8000, 0});
  auto expected = original;
  expected.palettes = palettes;
  REQUIRE(first->ReplacePalettes(palettes));
  palettes[0][0] = 0x7FFF;
  REQUIRE(first->ReplacePalettes(first->Image().palettes));
  CHECK(first->Image() == expected);
  CHECK(second->Image() == original);
  CHECK(*base == original);
}

TEST_CASE("Pixel replacement and restoration retain animated palettes",
          "[texture-instance][native-actor-textures][native-palette-state]") {
  const auto base = TextureBase(ImageDepth::kIndexed8);
  auto instance = TextureInstance::Create(base);
  REQUIRE(instance.has_value());
  if (!instance) return;
  auto expected = *base;
  expected.palettes = {{0x8000, 0, 0x001F, 0xFFFF}};
  const auto patch = FirstPatch(TextureSource(ImageDepth::kIndexed8));
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  REQUIRE(instance->ReplacePalettes(expected.palettes));
  auto moved = patch;
  moved.target_x = 5;
  REQUIRE(instance->ReplacePatches(std::span(&moved, 1)));
  CheckTexturePixels(*instance, expected,
                     {0, 1, 2, 3, 0, 3, 3, 3, 0, 1, 2, 3, 0, 1, 2, 3});
  SECTION("removing patches") { REQUIRE(instance->ReplacePatches({})); }
  SECTION("restoring repeatedly") {
    instance->Restore();
    instance->Restore();
  }
  CHECK(instance->Image() == expected);
}

TEST_CASE("Palette replacement validates every row before publication",
          "[texture-instance][native-actor-textures][native-palette-state]") {
  const auto base = TextureBase(ImageDepth::kIndexed4);
  auto instance = TextureInstance::Create(base);
  REQUIRE(instance.has_value());
  if (!instance) return;
  const auto patch = FirstPatch(TextureSource(ImageDepth::kIndexed4));
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  const auto before = instance->Image();
  auto palettes = before.palettes;
  palettes[0][0] = 0x7FFF;
  SECTION("no rows") { palettes.clear(); }
  SECTION("short late row") { palettes.back().pop_back(); }
  SECTION("long late row") { palettes.back().push_back(0x001F); }
  const auto result = instance->ReplacePalettes(palettes);
  REQUIRE_FALSE(result.has_value());
  if (result) return;
  CHECK(result.error().starts_with("texture palette"));
  CHECK(instance->Image() == before);
}

TEST_CASE("Actor texture resources refuse incomplete definitions",
          "[actor-texture-binding][native-actor-textures]") {
  auto definition = TextureModel(ImageDepth::kIndexed8);
  SECTION("missing definition") { definition.reset(); }
  SECTION("unresolved lender") { definition->shp.texture.reset(); }
  SECTION("truncated palette") {
    if (!definition->shp.texture) return;
    definition->shp.texture->palettes.pop_back();
  }
  SECTION("truncated pixels") {
    if (!definition->shp.texture) return;
    definition->shp.texture->pixels.pop_back();
  }
  const auto result = actors::BuildActorTexture(definition);
  REQUIRE_FALSE(result.has_value());
  if (result) return;
  CHECK_FALSE(result.error().empty());
}

TEST_CASE("Actor texture palettes never authorize imported preview padding",
          "[actor-texture-binding][native-actor-textures]") {
  const auto depth = GENERATE(ImageDepth::kIndexed4, ImageDepth::kIndexed8);
  const auto instance = ActorTextureFor(ActorTextureResourceFor(depth));
  REQUIRE_FALSE(actors::BindActorTextureSurface(instance, false, kActorBlend));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0,
                                  std::span(kActorColors).first(2)));
  const auto missing =
      actors::BindActorTextureSurface(instance, false, kActorBlend);
  REQUIRE_FALSE(missing.has_value());
  if (missing) return;
  CHECK(
      missing.error() ==
      "actor model.test.texture: texture palette 0 has no binding for index 2");
  REQUIRE(instance->UpdatePalette(kNormalPalette, 2,
                                  std::span(kActorColors).subspan(2)));
  CHECK(actors::BindActorTextureSurface(instance, false, kActorBlend));
}

TEST_CASE("Actor texture pulse colors have an independent binding",
          "[actor-texture-binding][native-actor-textures]") {
  const auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed8));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  REQUIRE(actors::BindActorTextureSurface(instance, false, kActorBlend));
  REQUIRE_FALSE(actors::BindActorTextureSurface(instance, true, kActorBlend));
  const std::array<std::uint16_t, 4> pulse{0x8000, 0xFFFF, 0, 0x7C00};
  REQUIRE(instance->UpdatePalette(kPulsedPalette, 0, pulse));
  const auto surface =
      actors::BindActorTextureSurface(instance, true, kActorBlend);
  REQUIRE(surface.has_value());
  if (!surface) return;
  const auto& palettes = surface->texture.texture->Image().palettes;
  CHECK(std::ranges::equal(std::span(palettes[0]).first(4), kActorColors));
  CHECK(std::ranges::equal(
      std::span(palettes[surface->pulsed_palette_row]).first(4), pulse));
}

TEST_CASE("Actor palette updates are bounded and transactional",
          "[actor-texture-binding][native-actor-textures]") {
  const auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed4));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  const auto before = instance->Texture().Image();
  std::size_t first = 0;
  auto row = kNormalPalette;
  std::span<const std::uint16_t> colors(kActorColors);
  SECTION("range overrun") { first = 15; }
  SECTION("arithmetic overflow") {
    first = std::numeric_limits<std::size_t>::max();
  }
  SECTION("empty update") { colors = {}; }
  SECTION("unknown role") {
    row = std::bit_cast<actors::ActorTexturePalette>(std::uint8_t{2});
  }
  CHECK_FALSE(instance->UpdatePalette(row, first, colors));
  CHECK(instance->Texture().Image() == before);
  CHECK(actors::BindActorTextureSurface(instance, false, kActorBlend));
}

TEST_CASE("Actor palette snapshots isolate shared resources and own updates",
          "[actor-texture-binding][native-actor-textures]") {
  const auto resource = ActorTextureResourceFor(ImageDepth::kIndexed8);
  const auto first = ActorTextureFor(resource);
  const auto second = ActorTextureFor(resource);
  const auto original = *resource->image;
  REQUIRE(first->UpdatePalette(kNormalPalette, 0, kActorColors));
  const auto colors = std::span(first->Texture().Image().palettes[0]).first(3);
  REQUIRE(first->UpdatePalette(kNormalPalette, 1, colors));
  const std::array<std::uint16_t, 4> shifted{0, 0, 0x8000, 0x001F};
  CHECK(std::ranges::equal(
      std::span(first->Texture().Image().palettes[0]).first(4), shifted));
  CHECK_FALSE(actors::BindActorTextureSurface(second, false, kActorBlend));
  REQUIRE(second->UpdatePalette(kNormalPalette, 0, kActorColors));
  CHECK(std::ranges::equal(
      std::span(second->Texture().Image().palettes[0]).first(4), kActorColors));
  CHECK(*resource->image == original);
}

TEST_CASE("Retained actor materials revalidate new patch palette dependencies",
          "[actor-texture-binding][native-actor-textures]") {
  const auto depth = GENERATE(ImageDepth::kIndexed4, ImageDepth::kIndexed8);
  const auto instance = ActorTextureFor(ActorTextureResourceFor(depth));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  const auto surface =
      actors::BindActorTextureSurface(instance, false, kActorBlend);
  REQUIRE(surface.has_value());
  if (!surface) return;
  const auto entries = VS::Content::PaletteCapacity(depth);
  const auto patch = ExtraIndexPatch(depth);
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  CHECK_FALSE(surface->texture.Validate());
  REQUIRE(instance->UpdatePalette(kNormalPalette, entries - 1,
                                  std::span(kActorColors).last(1)));
  CHECK(surface->texture.Validate());
}

TEST_CASE("Restoring actor pixels removes patch-only palette dependencies",
          "[actor-texture-binding][native-actor-textures]") {
  const auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed8));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  const auto patch = ExtraIndexPatch(ImageDepth::kIndexed8);
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  CHECK_FALSE(instance->ValidatePalette(kNormalPalette));
  instance->Restore();
  CHECK(instance->ValidatePalette(kNormalPalette));
  CHECK(instance->Texture().Image().indices ==
        TextureBase(ImageDepth::kIndexed8)->indices);
}

TEST_CASE("Actor material owners survive binding release",
          "[actor-texture-binding][native-actor-textures]") {
  auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed4));
  const std::weak_ptr<actors::ActorTextureInstance> retained = instance;
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  auto surface = actors::BindActorTextureSurface(instance, false, kActorBlend);
  REQUIRE(surface.has_value());
  if (!surface) return;
  instance.reset();
  CHECK_FALSE(retained.expired());
  CHECK(surface->texture.Validate());
  surface->texture.texture.reset();
  CHECK(retained.expired());
}

TEST_CASE("Palette merging preserves colors absent from the source binding",
          "[actor-texture-binding][native-actor-textures]") {
  const auto resource = ActorTextureResourceFor(ImageDepth::kIndexed8);
  const auto source = ActorTextureFor(resource);
  const auto target = ActorTextureFor(resource);
  REQUIRE(source->UpdatePalette(kPulsedPalette, 0,
                                std::span(kActorColors).first(2)));
  REQUIRE(target->UpdatePalette(kNormalPalette, 2,
                                std::span(kActorColors).subspan(2)));
  REQUIRE(target->MergePalette(kNormalPalette, *source, kPulsedPalette));
  CHECK(target->ValidatePalette(kNormalPalette));
  CHECK(std::ranges::equal(
      std::span(target->Texture().Image().palettes[0]).first(4), kActorColors));
}

TEST_CASE("Palette merging does not authorize unbound source padding",
          "[actor-texture-binding][native-actor-textures]") {
  const auto resource = ActorTextureResourceFor(ImageDepth::kIndexed8);
  const auto source = ActorTextureFor(resource);
  const auto target = ActorTextureFor(resource);
  REQUIRE(source->UpdatePalette(kNormalPalette, 0, kActorColors));
  REQUIRE(target->MergePalette(kNormalPalette, *source, kNormalPalette));
  const auto patch = ExtraIndexPatch(ImageDepth::kIndexed8);
  REQUIRE(target->ReplacePatches(std::span(&patch, 1)));
  CHECK_FALSE(target->ValidatePalette(kNormalPalette));
  const std::array<std::uint16_t, 1> transparent{0};
  REQUIRE(source->UpdatePalette(kNormalPalette, 255, transparent));
  REQUIRE(target->MergePalette(kNormalPalette, *source, kNormalPalette));
  CHECK(target->ValidatePalette(kNormalPalette));
}

TEST_CASE("Reset palette binding state is independent of pixel restoration",
          "[texture-instance][actor-texture-binding]") {
  auto instance = TextureInstance::Create(TextureBase(ImageDepth::kIndexed4));
  REQUIRE(instance.has_value());
  if (!instance) return;
  REQUIRE(instance->ResetPalettes(1));
  instance->Restore();
  CHECK_FALSE(instance->ValidatePalette(0));
  REQUIRE(
      instance->ReplacePalettes(TextureBase(ImageDepth::kIndexed4)->palettes));
  CHECK(instance->ValidatePalette(0));
  const auto before = instance->Image();
  CHECK_FALSE(instance->ResetPalettes(0));
  CHECK(instance->Image() == before);
}

TEST_CASE("Palette presentation refreshes bindings without authorizing padding",
          "[texture-instance][actor-texture-binding]") {
  const auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed8));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  std::array<std::uint16_t, 256> presented{};
  presented.fill(0x1234);
  REQUIRE(instance->RefreshPalette(kNormalPalette, {presented, {}}));
  CHECK(instance->Texture().Image().palettes[0][1] == 0x1234);
  const auto patch = ExtraIndexPatch(ImageDepth::kIndexed8);
  REQUIRE(instance->ReplacePatches(std::span(&patch, 1)));
  CHECK_FALSE(instance->ValidatePalette(kNormalPalette));
  TextureInstance::IndexMask supplied;
  supplied.set(255);
  presented[255] = 0;
  REQUIRE(instance->RefreshPalette(kNormalPalette, {presented, supplied}));
  CHECK(instance->ValidatePalette(kNormalPalette));
  CHECK(instance->Texture().Image().palettes[0][255] == 0);
}

TEST_CASE("Palette presentation rejects incomplete sources without changes",
          "[texture-instance][actor-texture-binding]") {
  const auto instance =
      ActorTextureFor(ActorTextureResourceFor(ImageDepth::kIndexed4));
  REQUIRE(instance->UpdatePalette(kNormalPalette, 0, kActorColors));
  const auto before = instance->Texture().Image();
  TextureInstance::IndexMask supplied;
  supplied.set();
  CHECK_FALSE(
      instance->RefreshPalette(kNormalPalette, {kActorColors, supplied}));
  CHECK(instance->Texture().Image() == before);
  CHECK_FALSE(instance->ValidatePalette(kPulsedPalette));
}
