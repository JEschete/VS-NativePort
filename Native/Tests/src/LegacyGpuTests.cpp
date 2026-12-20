#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Legacy/Render/LibGpu.hpp"
#include "Render/Device.hpp"
#include "Render/Display.hpp"
#include "Render/DrawList.hpp"
#include "Render/DrawPolygon.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/RoomDrawLive.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;
using VS::Core::Math::VECTOR;
using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

using VS::Legacy::addPrim;
using VS::Legacy::ClearOTagR;
using VS::Legacy::DR_STP;
using VS::Legacy::DrawPrim;
using VS::Legacy::getaddr;
using VS::Legacy::GpuHandle;
using VS::Legacy::GpuWalkList;
using VS::Legacy::isendprim;
using VS::Legacy::nextPrim;
using VS::Legacy::POLY_G3;
using VS::Legacy::POLY_GT3;
using VS::Legacy::POLY_GT4;
using VS::Legacy::setaddr;
using VS::Legacy::SetDrawStp;
using VS::Legacy::setlen;
using VS::Legacy::termPrim;

namespace {

struct Packet {
  std::uint32_t tag;
  std::uint32_t body[3];
};

void SubmitThroughDrawPrim(Packet* packet) { DrawPrim(packet); }

std::vector<const void*> Walk(std::uint32_t* head) {
  std::vector<const void*> out;
  for (void* p = head; p != nullptr && out.size() < 64;
       p = isendprim(p) ? nullptr : nextPrim(p)) {
    out.push_back(p);
  }
  return out;
}

// Corner 0 at (-64, -64, 0) and corners 1 to 3 127 whole units along x, y
// and both from it, with the UVs 10 to 80 in corner order, page 0x15 and
// palette 0x1234; drawn from both sides.
VS::Content::RoomPolygon UvOrderPolygon() {
  VS::Content::RoomPolygon polygon;
  polygon.corners = {{{-64, -64, 0}, {63, -64, 0}, {-64, 63, 0}, {63, 63, 0}}};
  polygon.uvs = {{{.u = 10, .v = 20},
                  {.u = 30, .v = 40},
                  {.u = 50, .v = 60},
                  {.u = 70, .v = 80}}};
  polygon.colors.fill(VS::Content::RoomColor{.r = 128, .g = 128, .b = 128});
  polygon.double_sided = true;
  polygon.clut = 0x1234;
  polygon.texture_page = 0x15;
  return polygon;
}

// A whole-unit group holding the polygon as a triangle or as a quad.
VS::Content::RoomGeometryGroup UvOrderGroup(bool is_quad) {
  VS::Content::RoomGeometryGroup group;
  group.flags.full_precision = true;
  (is_quad ? group.quads : group.triangles).push_back(UvOrderPolygon());
  return group;
}

// Opens the gameplay draw list over `table` for a test frame and abandons it
// when the test leaves, even on a failed REQUIRE.
class SceneListFrame {
 public:
  explicit SceneListFrame(std::span<std::uint32_t> table) : table_(table) {
    Reopen();
  }
  ~SceneListFrame() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
  }
  SceneListFrame(const SceneListFrame&) = delete;
  SceneListFrame& operator=(const SceneListFrame&) = delete;
  SceneListFrame(SceneListFrame&&) = delete;
  SceneListFrame& operator=(SceneListFrame&&) = delete;

  // Starts a new frame, discarding the items of the last one.
  void Reopen() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    REQUIRE(VS::Render::GameFrameDrawList().Open(
        table_, VS::Render::DrawTarget{.surface = &VS::Render::GamePages()}));
  }

 private:
  std::span<std::uint32_t> table_;
};

}  // namespace

TEST_CASE("Ordering-table links survive 64-bit addresses", "[legacy][gpu]") {
  // Two packets exactly 16 MiB apart share their low 24 address bits: a raw
  // 24-bit link cannot tell them apart.
  std::vector<unsigned char> memory((16u << 20) + 2 * sizeof(Packet));
  auto* a = reinterpret_cast<Packet*>(memory.data());
  auto* b = reinterpret_cast<Packet*>(memory.data() + (16u << 20));
  std::memset(a, 0, sizeof *a);
  std::memset(b, 0, sizeof *b);
  setlen(a, 3);
  setlen(b, 3);

  std::uint32_t ot[4];
  ClearOTagR(ot, 4);
  addPrim(&ot[2], a);
  addPrim(&ot[1], b);

  // reverse table: drawing starts at the last entry and follows each link down
  // to entry 0
  const auto order = Walk(&ot[3]);
  REQUIRE(order.size() == 6);
  CHECK(order[0] == &ot[3]);
  CHECK(order[1] == &ot[2]);
  CHECK(order[2] == a);
  CHECK(order[3] == &ot[1]);
  CHECK(order[4] == b);
  CHECK(order[5] == &ot[0]);
  CHECK(GpuHandle(a) != GpuHandle(b));
  CHECK(GpuWalkList(&ot[3]) == 6);
}

TEST_CASE("setaddr accepts a packet pointer or a copied link word",
          "[legacy][gpu]") {
  Packet p{}, q{};
  setaddr(&p, &q);                        // pointer: registered as a handle
  setaddr(&q, getaddr(&p) | 0x05000000);  // link word (length bits included)
                                          // copied from another packet
  CHECK(nextPrim(&p) == &q);
  CHECK(getaddr(&q) == getaddr(&p));
  termPrim(&q);
  CHECK(isendprim(&q));
  CHECK(nextPrim(&q) == nullptr);
}

TEST_CASE("Packet traversal rejects cycles immediately", "[legacy][gpu]") {
  Packet first{}, second{};
  setaddr(&first, &second);
  setaddr(&second, &first);
  CHECK(GpuWalkList(&first) == -1);
  termPrim(&second);
  CHECK(GpuWalkList(&first) == 2);
}

TEST_CASE("Packet decoder validates complete polygon line and sprite commands",
          "[render][gpu]") {
  VS::Render::PageSpace pages;
  const unsigned cases[][2] = {{0x20, 4}, {0x28, 5}, {0x24, 7}, {0x2C, 9},
                               {0x30, 6}, {0x38, 8}, {0x34, 9}, {0x3C, 12},
                               {0x40, 3}, {0x50, 4}, {0x60, 3}, {0x64, 4},
                               {0x68, 2}, {0x6C, 3}, {0x74, 3}, {0x7C, 3}};
  for (const auto& entry : cases) {
    std::array<VS::u32, 12> words{};
    words[0] = entry[0] << 24;
    for (unsigned length = 1; length < entry[1]; ++length) {
      CAPTURE(entry[0], length);
      CHECK(pages.Execute(std::span(words).first(length)) == 0);
    }
    CHECK(pages.Execute(std::span(words).first(entry[1])) == entry[1]);
  }
}

TEST_CASE(
    "Framebuffer feedback mask packets set and clear the stored blend bit",
    "[render][gpu][framebuffer]") {
  VS::Render::PageSpace pages;
  DR_STP packet{};
  SetDrawStp(&packet, 1);
  CHECK((packet.tag >> 24) == 2);
  CHECK(packet.code[0] == 0xE6000001u);
  CHECK(packet.code[1] == 0);
  pages.Execute(std::span(reinterpret_cast<const VS::u32*>(packet.code), 2));
  const std::array<VS::u32, 2> red{0x680000FFu, 0};
  pages.Execute(red);
  CHECK(pages.At(0, 0) == 0x801F);
  SetDrawStp(&packet, 0);
  CHECK(packet.code[0] == 0xE6000000u);
  pages.Execute(std::span(reinterpret_cast<const VS::u32*>(packet.code), 2));
  const std::array<VS::u32, 2> blue{0x68FF0000u, 1};
  pages.Execute(blue);
  CHECK(pages.At(1, 0) == 0x7C00);
}

TEST_CASE("Room group views use the frame camera and turn camera-facing groups",
          "[render][room]") {
  auto* frame = &VS::Render::FrameScratchpad();
  const auto saved = *frame;
  frame->view_matrix = {};
  VS::Render::RoomGroupState placed;
  for (int axis = 0; axis < 3; ++axis) {
    frame->view_matrix.m[axis][axis] = 4096;
    frame->view_matrix.t[axis] = 10 * (axis + 1);
    placed.position.at(static_cast<std::size_t>(axis)) = 100 * (axis + 1);
  }
  frame->camera.far_clip = 4096;
  frame->camera.angles.vz = 1024;
  VS::Render::RoomGroupState facing;
  facing.flags.camera_facing = true;
  const VS::Render::RoomView first =
      VS::Render::RoomGroupView(placed, VS::Render::LiveRoomCamera());
  const VS::Render::RoomView second =
      VS::Render::RoomGroupView(facing, VS::Render::LiveRoomCamera());
  CHECK(first ==
        VS::Render::RoomView{
            .rotation = {.m = {{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}}},
            .translation = {110, 220, 330}});
  // Turned a quarter about z to face the viewer.
  CHECK(
      second.rotation ==
      VS::Core::Math::Mat3{.m = {{{0, -4096, 0}, {4096, 0, 0}, {0, 0, 4096}}}});
  frame->camera.far_clip = 8192;
  for (int axis = 0; axis < 3; ++axis) {
    frame->view_matrix.m[axis][axis] = 8192;
  }
  VECTOR position{100, 200, 300, 0}, angles{};
  MATRIX output{};
  VS::Render::BuildLiveScaleCompensatedRoomView(position, angles, output);
  CHECK(output.m[0][0] == 4096);
  CHECK(output.t[0] == 110);
  *frame = saved;
}

namespace {

constexpr std::size_t kFrameBufferBytes = 0x20000;
constexpr unsigned char kRoomBufferFill = 0xA5;

// Points the live room path at a guarded frame buffer filled with
// kRoomBufferFill and draws the UV-order group through it. It restores the
// room clip, frame buffer, frame scratchpad and GTE when the test leaves,
// even on a failed REQUIRE.
class RoomDrawRig {
 public:
  RoomDrawRig() {
    for (int axis = 0; axis < 3; ++axis) {
      view_.rotation.m[axis][axis] = 4096;
    }
    view_.translation.z = 1024;
    VS::Render::legacyPrimitiveBuffers[0] = buffer_;
    VS::Render::frameBuf = 0;
    frame_ = {};
    frame_.primitive_cursor = buffer_;
    frame_.ordering_table = ordering_.data();
    SetScreenOffset(160, 120);
    SetProjectionDistance(256);
    ClearOTagR(ordering_.data(), static_cast<int>(ordering_.size()));
    scene_.emplace(ordering_);
    VS::Render::SetRoomPolygonNearClip(clip_, 8);
    VS::Render::SetRoomTextureLodDepth(clip_, 512);
  }
  ~RoomDrawRig() {
    clip_ = saved_clip_;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer_;
    VS::Render::frameBuf = saved_frame_index_;
    frame_ = saved_frame_;
  }
  RoomDrawRig(const RoomDrawRig&) = delete;
  RoomDrawRig& operator=(const RoomDrawRig&) = delete;
  RoomDrawRig(RoomDrawRig&&) = delete;
  RoomDrawRig& operator=(RoomDrawRig&&) = delete;

  // The state's precision, first-person subdivision and depth bias.
  void SetState(bool full_precision, bool subdivided, int bias) {
    state_.flags.full_precision = full_precision;
    state_.flags.subdivision = subdivided ? 3 : 0;
    state_.depth_bias = static_cast<std::int16_t>(bias);
  }
  void SetRecord(VS::Content::RoomGeometryGroup record) {
    record_ = std::move(record);
  }
  // Each draw is a new frame, so item 0 is the first polygon it queued.
  void Draw(int mode) {
    if (scene_.has_value()) {
      scene_->Reopen();
    } else {
      FAIL("the rig opened no draw list frame");
    }
    static_cast<void>(
        VS::Render::DrawLiveRoomGroup(record_, state_, view_, mode));
  }
  void Rewind() { frame_.primitive_cursor = buffer_; }
  void ClearAndRewind() {
    ClearOTagR(ordering_.data(), static_cast<int>(ordering_.size()));
    Rewind();
  }
  void SetCursor(unsigned char* cursor) { frame_.primitive_cursor = cursor; }

  [[nodiscard]] const VS::Content::RoomGeometryGroup& Record() const {
    return record_;
  }
  [[nodiscard]] VS::Render::RoomView& View() { return view_; }
  [[nodiscard]] VS::Render::RoomClipState& Clip() { return clip_; }
  [[nodiscard]] VS::Render::FrameScratch& Frame() { return frame_; }
  [[nodiscard]] const void* Cursor() const { return frame_.primitive_cursor; }
  [[nodiscard]] unsigned char* Buffer() const { return buffer_; }
  [[nodiscard]] const std::vector<unsigned char>& Memory() const {
    return memory_;
  }

 private:
  VS::Content::RoomGeometryGroup record_ = UvOrderGroup(false);
  VS::Render::RoomGroupState state_ =
      VS::Render::InitialRoomGroupState(record_);
  VS::Render::RoomView view_;
  VS::Render::RoomClipState& clip_ = VS::Render::LiveRoomClipState();
  VS::Render::RoomClipState saved_clip_ = clip_;
  std::vector<unsigned char> memory_ =
      std::vector<unsigned char>(kFrameBufferBytes + 16, kRoomBufferFill);
  unsigned char* buffer_ = memory_.data() + 8;
  std::array<std::uint32_t, 2048> ordering_{};
  VS::Render::FrameScratch& frame_ = VS::Render::FrameScratchpad();
  VS::Render::FrameScratch saved_frame_ = frame_;
  void* saved_buffer_ = VS::Render::legacyPrimitiveBuffers[0];
  int saved_frame_index_ = VS::Render::frameBuf;
  std::optional<SceneListFrame> scene_;
};

// Sets the field's room tint, geometry draw mode and frame view for one field
// room draw, and restores them when it leaves.
class FieldTintScope {
 public:
  explicit FieldTintScope(VS::Render::FrameScratch& frame) : frame_(frame) {
    for (int axis = 0; axis < 3; ++axis) {
      frame_.view_matrix.m[axis][axis] = 4096;
    }
    frame_.view_matrix.t[2] = 1024;
    VS::Field::roomGeometryDrawMode = 0;
    VS::Render::ColorCode tint{1, 2, 3, 0};
    VS::Field::LiveSetRoomTint(&tint, 0);
  }
  ~FieldTintScope() {
    VS::Field::roomTint = saved_tint_;
    VS::Field::roomGeometryDrawMode = saved_mode_;
    frame_.view_matrix = saved_view_;
  }
  FieldTintScope(const FieldTintScope&) = delete;
  FieldTintScope& operator=(const FieldTintScope&) = delete;
  FieldTintScope(FieldTintScope&&) = delete;
  FieldTintScope& operator=(FieldTintScope&&) = delete;

 private:
  VS::Render::FrameScratch& frame_;
  VS::Field::RoomTintRecord saved_tint_ = VS::Field::roomTint;
  int saved_mode_ = VS::Field::roomGeometryDrawMode;
  MATRIX saved_view_ = frame_.view_matrix;
};

VS::Render::DrawPolygon FirstDrawn() {
  return render_tests::ListedItemAt(0).polygon;
}

// The bytes one whole draw of the UV-order group writes.
std::size_t FullDrawBytes(bool is_quad, int mode) {
  return mode == 0 ? (is_quad ? sizeof(POLY_GT4) : sizeof(POLY_GT3))
                   : (is_quad ? 4 * sizeof(POLY_GT4) + 4 * sizeof(POLY_GT3)
                              : 7 * sizeof(POLY_GT3));
}

void CheckTintedFieldDraw(RoomDrawRig& rig) {
  const FieldTintScope tint(rig.Frame());
  // An item another producer queued before the room keeps its colours.
  VS::Render::DrawPolygon earlier{.corner_count = 3};
  earlier.corners[0].red = 128;
  REQUIRE(VS::Render::GameFrameDrawList().Submit(earlier, 5).has_value());
  {
    VS::Content::RoomDefinition room;
    room.geometry.groups = {rig.Record()};
    const VS::test_support::ScopedRoomInstance instance(std::move(room));
    VS::Field::LiveDrawRoomGeometry();
  }
  CHECK(VS::Render::GameFrameDrawList().ItemCount() == 2);
  CHECK(render_tests::ListedItemAt(0).polygon == earlier);
  const VS::Render::DrawPolygon tinted = render_tests::ListedItemAt(1).polygon;
  CHECK(rig.Cursor() == rig.Buffer() + sizeof(POLY_GT3));
  CHECK(tinted.corners[0].red == 132);
  CHECK(tinted.corners[1].green == 136);
  CHECK(tinted.corners[2].blue == 140);
}

void CheckUvOrder(RoomDrawRig& rig) {
  const VS::Render::DrawMaterial room_material{
      .gouraud = true, .textured = true, .page = {0x15}, .palette = {0x1234}};
  rig.ClearAndRewind();
  rig.Draw(0);
  CHECK(rig.Cursor() == rig.Buffer() + sizeof(POLY_GT3));
  const auto [triangle, slot] = render_tests::ListedItemAt(0);
  CHECK(slot == 256);
  CHECK(triangle.corner_count == 3);
  CHECK(triangle.material == room_material);
  CHECK(triangle.corners[0].u == 10);
  CHECK(triangle.corners[1].v == 40);
  CHECK(triangle.corners[2].u == 50);
  CHECK(triangle.corners[2].v == 60);
}

void CheckPrecision(RoomDrawRig& rig) {
  for (bool full_precision : {false, true}) {
    rig.SetState(full_precision, false, 0);
    rig.ClearAndRewind();
    rig.Draw(0);
    const auto drawn = FirstDrawn();
    const std::array<std::int16_t, 6> coordinates{
        drawn.corners[0].x, drawn.corners[0].y, drawn.corners[1].x,
        drawn.corners[1].y, drawn.corners[2].x, drawn.corners[2].y};
    const std::array<std::int16_t, 6> expected =
        full_precision
            ? std::array<std::int16_t, 6>{144, 104, 175, 104, 144, 135}
            : std::array<std::int16_t, 6>{144, 104, 398, 104, 144, 358};
    CHECK(coordinates == expected);
  }
}

void CheckTextureLod(RoomDrawRig& rig) {
  VS::Render::SetRoomTextureLodDepth(rig.Clip(), 256);
  for (int bias : {-1, 0, 1}) {
    rig.SetState(true, false, bias);
    rig.ClearAndRewind();
    rig.Draw(0);
    CHECK(FirstDrawn().corners[2].u == (bias < 0 ? 50 : 25));
    CHECK(FirstDrawn().material.page.word == (bias < 0 ? 0x15 : 0x14));
  }
  rig.SetState(true, false, 0);
  rig.Rewind();
  VS::Render::SetRoomTextureLodDepth(rig.Clip(), 128);
  rig.Draw(0);
  CHECK(FirstDrawn().corners[2].u == 25);
  CHECK(FirstDrawn().corners[2].v == 30);
  CHECK(FirstDrawn().material.page.word == 0x14);
}

void CheckSubdividedTriangle(RoomDrawRig& rig) {
  rig.Rewind();
  VS::Render::SetRoomTextureLodDepth(rig.Clip(), 512);
  rig.SetState(true, true, 0);
  rig.Draw(1);
  CHECK(rig.Cursor() == rig.Buffer() + 7 * sizeof(POLY_GT3));
  CHECK(VS::Render::GameFrameDrawList().ItemCount() == 7);
  CHECK(FirstDrawn().corners[1].u == 20);
  CHECK(FirstDrawn().corners[1].v == 30);
  CHECK(FirstDrawn().corners[2].u == 30);
  CHECK(FirstDrawn().corners[2].v == 40);
}

void CheckQuad(RoomDrawRig& rig) {
  rig.SetState(true, false, 0);
  rig.Rewind();
  rig.SetRecord(UvOrderGroup(true));
  rig.Draw(0);
  CHECK(rig.Cursor() == rig.Buffer() + sizeof(POLY_GT4));
  CHECK(FirstDrawn().corner_count == 4);
  CHECK(FirstDrawn().corners[3].u == 70);
  CHECK(FirstDrawn().corners[3].v == 80);
}

void CheckSubdividedQuadCorners(const VS::Render::DrawPolygon& quad) {
  CHECK(quad.corner_count == 4);
  CHECK(quad.corners[1].u == 20);
  CHECK(quad.corners[1].v == 30);
  CHECK(quad.corners[2].u == 30);
  CHECK(quad.corners[2].v == 40);
  CHECK(quad.corners[3].u == 40);
  CHECK(quad.corners[3].v == 50);
}

void CheckSubdividedQuad(RoomDrawRig& rig) {
  rig.Rewind();
  rig.SetState(true, true, 0);
  rig.Draw(1);
  CHECK(rig.Cursor() ==
        rig.Buffer() + 4 * sizeof(POLY_GT4) + 4 * sizeof(POLY_GT3));
  CHECK(VS::Render::GameFrameDrawList().ItemCount() == 8);
  CheckSubdividedQuadCorners(FirstDrawn());
}

// A draw that would pass the end of the frame buffer writes nothing.
void CheckBufferOverflow(RoomDrawRig& rig) {
  rig.SetCursor(rig.Buffer() + kFrameBufferBytes - 4);
  rig.Draw(0);
  CHECK(rig.Cursor() == rig.Buffer() + kFrameBufferBytes - 4);
  CHECK(VS::Render::GameFrameDrawList().ItemCount() == 0);
}

void CheckFarClipBias(RoomDrawRig& rig, std::size_t emitted, int mode,
                      int bias) {
  struct FarDepthCase {
    int requested;
    int signed_halfword;
  };
  constexpr std::array kFarDepths{
      FarDepthCase{255, 255},     FarDepthCase{256, 256},
      FarDepthCase{257, 257},     FarDepthCase{258, 258},
      FarDepthCase{-1, -1},       FarDepthCase{0x10100, 256},
      FarDepthCase{0x10101, 257}, FarDepthCase{0x8000, -32768},
      FarDepthCase{32767, 32767}};
  rig.SetState(true, mode != 0, bias);
  for (const auto& cutoff : kFarDepths) {
    rig.ClearAndRewind();
    VS::Render::SetRoomPolygonFarClip(rig.Clip(), cutoff.requested);
    rig.Draw(mode);
    const std::size_t bytes = 256 + bias < cutoff.signed_halfword ? emitted : 0;
    CHECK(rig.Cursor() == rig.Buffer() + bytes);
  }
}

void CheckFarClip(RoomDrawRig& rig, bool is_quad, int mode) {
  const std::size_t emitted = FullDrawBytes(is_quad, mode);
  for (int bias : {-1, 0, 1}) {
    CheckFarClipBias(rig, emitted, mode, bias);
  }
  rig.SetState(true, mode != 0, 2047);
  rig.ClearAndRewind();
  VS::Render::SetRoomPolygonFarClip(rig.Clip(), 32767);
  rig.Draw(mode);
  CHECK(rig.Cursor() == rig.Buffer());
}

// 480 units down, the group lies below the screen bounds and draws nothing.
void CheckBelowScreen(RoomDrawRig& rig) {
  VS::Render::SetRoomPolygonFarClip(rig.Clip(), 2047);
  rig.View().translation.y = 480;
  for (bool is_quad : {false, true}) {
    rig.SetRecord(UvOrderGroup(is_quad));
    for (int mode : {0, 1}) {
      rig.SetState(true, mode != 0, 0);
      rig.ClearAndRewind();
      rig.Draw(mode);
      CHECK(rig.Cursor() == rig.Buffer());
    }
  }
  rig.View().translation.y = 0;
}

void CheckScreenBounds(RoomDrawRig& rig, bool is_quad, int mode) {
  enum class ClipResult { kHidden, kOverlap, kFull };
  struct ClipCase {
    int left;
    int top;
    int right;
    int bottom;
    ClipResult expected;
  };
  constexpr std::array kClipCases{
      ClipCase{0, 0, 320, 224, ClipResult::kFull},
      ClipCase{144, 104, 176, 136, ClipResult::kFull},
      ClipCase{175, 0, 320, 224, ClipResult::kOverlap},
      ClipCase{176, 0, 320, 224, ClipResult::kHidden},
      ClipCase{0, 0, 144, 224, ClipResult::kHidden},
      ClipCase{0, 0, 145, 224, ClipResult::kOverlap},
      ClipCase{0, 135, 320, 224, ClipResult::kOverlap},
      ClipCase{0, 136, 320, 224, ClipResult::kHidden},
      ClipCase{0, 0, 320, 104, ClipResult::kHidden},
      ClipCase{0, 0, 320, 105, ClipResult::kOverlap},
      ClipCase{0x10090, 0x10068, 0x100B0, 0x10088, ClipResult::kFull},
      ClipCase{0x8000, 0x8000, 32767, 32767, ClipResult::kFull},
      ClipCase{0, 0, 0x8000, 224, ClipResult::kHidden},
      ClipCase{0, 0, 320, 0x8000, ClipResult::kHidden}};
  rig.SetState(true, mode != 0, 0);
  const std::size_t full_bytes = FullDrawBytes(is_quad, mode);
  for (const auto& clip : kClipCases) {
    VS::Render::SetRoomPolygonScreenBounds(
        rig.Clip(), {clip.left, clip.top, clip.right, clip.bottom});
    rig.ClearAndRewind();
    rig.Draw(mode);
    if (clip.expected == ClipResult::kFull) {
      CHECK(rig.Cursor() == rig.Buffer() + full_bytes);
    } else if (clip.expected == ClipResult::kHidden) {
      CHECK(rig.Cursor() == rig.Buffer());
    } else {
      const auto* cursor = static_cast<const unsigned char*>(rig.Cursor());
      CHECK(cursor > rig.Buffer());
      CHECK(cursor <= rig.Buffer() + full_bytes);
    }
  }
  rig.View().translation.y = 480;
  VS::Render::SetRoomPolygonScreenBounds(rig.Clip(), {0, 0, 320, 240});
  rig.ClearAndRewind();
  rig.Draw(mode);
  CHECK(rig.Cursor() != rig.Buffer());
  rig.View().translation.y = 0;
}

}  // namespace

TEST_CASE("Room polygons preserve UV order and bound native frame packets",
          "[render][room]") {
  RoomDrawRig rig;
  CheckTintedFieldDraw(rig);
  CheckUvOrder(rig);
  CheckPrecision(rig);
  CheckTextureLod(rig);
  CheckSubdividedTriangle(rig);
  CheckQuad(rig);
  CheckSubdividedQuad(rig);
  CheckBufferOverflow(rig);
  for (bool is_quad : {false, true}) {
    rig.SetRecord(UvOrderGroup(is_quad));
    for (int mode : {0, 1}) {
      CheckFarClip(rig, is_quad, mode);
    }
  }
  CheckBelowScreen(rig);
  for (bool is_quad : {false, true}) {
    rig.SetRecord(UvOrderGroup(is_quad));
    for (int mode : {0, 1}) {
      CheckScreenBounds(rig, is_quad, mode);
    }
  }
  VS::Render::SetRoomPolygonScreenBounds(rig.Clip(), {0, 0, 320, 224});
  // No packet was written into the frame buffer.
  CHECK(std::ranges::all_of(rig.Memory(), [](unsigned char byte) {
    return byte == kRoomBufferFill;
  }));
}

namespace {

struct SkyVertex {
  SVECTOR position{};
  unsigned color = 0;
};
struct SkyDome {
  SkyVertex vertices[34];
  unsigned char triangles[64][4]{};
};
static_assert(sizeof(SkyDome) == VS::Render::kSkyDomeBytes);

// Vertices 0 to 2 form a blue, green and red triangle in front of the view;
// every other face repeats vertex 3, behind it.
SkyDome OneTriangleSky() {
  SkyDome sky{};
  for (auto& vertex : sky.vertices) vertex.position.vz = -100;
  sky.vertices[0] = {{-20, -20, 100, 0}, 0x0000FF};
  sky.vertices[1] = {{20, -20, 100, 0}, 0x00FF00};
  sky.vertices[2] = {{0, 20, 100, 0}, 0xFF0000};
  for (auto& face : sky.triangles) face[0] = face[1] = face[2] = 3;
  sky.triangles[0][0] = 0;
  sky.triangles[0][1] = 1;
  sky.triangles[0][2] = 2;
  return sky;
}

// Points the frame at a zeroed frame buffer and an ordering table, and
// restores the frame scratchpad and frame buffer when the test leaves.
class SkyDrawRig {
 public:
  SkyDrawRig() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = buffer_.data();
    frame_.primitive_cursor = buffer_.data();
    frame_.ordering_table = ordering_.data();
    ClearOTagR(ordering_.data(), 2048);
    scene_.emplace(ordering_);
  }
  ~SkyDrawRig() {
    frame_ = saved_frame_;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer_;
    VS::Render::frameBuf = saved_frame_index_;
  }
  SkyDrawRig(const SkyDrawRig&) = delete;
  SkyDrawRig& operator=(const SkyDrawRig&) = delete;
  SkyDrawRig(SkyDrawRig&&) = delete;
  SkyDrawRig& operator=(SkyDrawRig&&) = delete;

  [[nodiscard]] const void* Cursor() const { return frame_.primitive_cursor; }
  [[nodiscard]] const std::vector<unsigned char>& Buffer() const {
    return buffer_;
  }

 private:
  std::vector<unsigned char> buffer_ =
      std::vector<unsigned char>(kFrameBufferBytes);
  std::array<std::uint32_t, 2048> ordering_{};
  VS::Render::FrameScratch& frame_ = VS::Render::FrameScratchpad();
  VS::Render::FrameScratch saved_frame_ = frame_;
  void* saved_buffer_ = VS::Render::legacyPrimitiveBuffers[0];
  int saved_frame_index_ = VS::Render::frameBuf;
  std::optional<SceneListFrame> scene_;
};

void CheckSkyTriangle() {
  const auto [triangle, slot] = render_tests::ListedItemAt(0);
  CHECK(slot == 2047);
  CHECK(triangle.material == VS::Render::DrawMaterial{.gouraud = true});
  CHECK(triangle.corner_count == 3);
  CHECK(triangle.corners[0].x == 140);
  CHECK(triangle.corners[0].y == 100);
  CHECK(triangle.corners[0].red == 255);
  CHECK(triangle.corners[1].green == 255);
  CHECK(triangle.corners[2].blue == 255);
}

}  // namespace

TEST_CASE("Sky background emits visible colored triangles behind room geometry",
          "[render][room]") {
  const SkyDome sky = OneTriangleSky();
  const SkyDrawRig rig;
  VS::Core::Math::MATRIX view{};
  view.m[0][0] = view.m[1][1] = view.m[2][2] = 4096;
  CHECK(VS::Render::DrawLiveSkyDome(&sky, sizeof sky, view) ==
        VS::Render::RoomDrawStatus::kDrawn);
  CHECK(VS::Render::DrawLiveSkyDome(&sky, sizeof sky - 1, view) ==
        VS::Render::RoomDrawStatus::kInvalidGeometry);
  CHECK(rig.Cursor() == rig.Buffer().data() + sizeof(POLY_G3));
  CHECK(VS::Render::GameFrameDrawList().ItemCount() == 1);
  CheckSkyTriangle();
  CHECK(std::ranges::all_of(rig.Buffer(),
                            [](unsigned char byte) { return byte == 0; }));
}

TEST_CASE("GPU frame byte counts reject invalid and overflowing dimensions",
          "[render][upload]") {
  using VS::Render::Device;
  CHECK(Device::FrameByteCount(320, 240) == sizeof(VS::u32) * 320u * 240u);
  CHECK_FALSE(Device::FrameByteCount(0, 240).has_value());
  CHECK_FALSE(Device::FrameByteCount(-1, 1).has_value());
  CHECK_FALSE(Device::FrameByteCount(1, -1).has_value());
  CHECK_FALSE(Device::FrameByteCount(32768, 32768).has_value());
  CHECK_FALSE(Device::FrameByteCount(std::numeric_limits<VS::i32>::max(), 1)
                  .has_value());
  CHECK(Device::FrameByteCount(
            static_cast<VS::i32>(UINT32_MAX / sizeof(VS::u32)), 1) ==
        UINT32_MAX - (sizeof(VS::u32) - 1));
  Device device;
  const VS::u32 pixel = 0;
  CHECK_FALSE(device.PresentImage(&pixel, 32768, 32768));
  CHECK_FALSE(device.PresentImage(nullptr, 1, 1));
}

// Issue #267: SubmitPacket throws beneath DrawPrim, which copied code calls.
// The first opaque C++ call above it, like the host loop's, catches it with its
// reason. DrawPrim had C linkage until #441, so /EHsc gave its frame no
// cleanups; it now unwinds like any C++ frame.
TEST_CASE("Live failures cross DrawPrim with their reason", "[legacy][gpu]") {
  constexpr std::uint32_t kOneWordPacket = 1u << 24;
  constexpr std::uint32_t kFlatTriangle = 0x20u
                                          << 24;  // needs four command words
  Packet packet{.tag = kOneWordPacket, .body = {kFlatTriangle}};
  void (*volatile submit)(Packet*) = &SubmitThroughDrawPrim;
  CHECK_THROWS_WITH(submit(&packet), "Truncated render command");
}

// Issue #348: Release runs without SDL GPU validation unless asked, and the
// state SDL reported, not the request, is what a capture records.
TEST_CASE("GPU validation follows the build unless the command line overrides",
          "[legacy][gpu][gpu-validation]") {
  using VS::Render::ChooseGpuValidation;
  using VS::Render::GpuValidationByDefault;
#ifdef _DEBUG
  CHECK(GpuValidationByDefault());
#else
  CHECK_FALSE(GpuValidationByDefault());
#endif
  const std::array<const char*, 1> none{{"vs-native"}};
  CHECK(ChooseGpuValidation(static_cast<int>(none.size()), none.data()) ==
        GpuValidationByDefault());
  CHECK(ChooseGpuValidation(0, nullptr) == GpuValidationByDefault());
  CHECK(ChooseGpuValidation(0, nullptr, true));
  CHECK_FALSE(ChooseGpuValidation(0, nullptr, false));
  const std::array<const char*, 3> on{
      {"vs-native", "--no-gpu-validation", "--gpu-validation"}};
  CHECK(ChooseGpuValidation(static_cast<int>(on.size()), on.data()));
  CHECK(ChooseGpuValidation(static_cast<int>(on.size()), on.data(), false));
  const std::array<const char*, 4> off{
      {"vs-native", "--gpu-validation", "--frames", "--no-gpu-validation"}};
  CHECK_FALSE(ChooseGpuValidation(static_cast<int>(off.size()), off.data()));
  CHECK_FALSE(
      ChooseGpuValidation(static_cast<int>(off.size()), off.data(), true));
}

TEST_CASE("GPU validation state comes from what SDL reported",
          "[legacy][gpu][gpu-validation]") {
  using VS::Render::ClassifyGpuValidation;
  using VS::Render::GpuValidation;
  const std::vector<std::string> enabled{
      "D3D12: Validation layers enabled, expect debug level performance!"};
  const std::vector<std::string> partial{
      "Validation layers partially enabled, some warnings may not be "
      "available"};
  const std::vector<std::string> missing{
      "Validation layers not found, continuing without validation"};
  const std::vector<std::string> silent{"D3D12: unrelated driver notice"};
  CHECK(ClassifyGpuValidation(false, enabled) == GpuValidation::kOff);
  CHECK(ClassifyGpuValidation(true, enabled) == GpuValidation::kOn);
  CHECK(ClassifyGpuValidation(true, partial) == GpuValidation::kPartial);
  CHECK(ClassifyGpuValidation(true, missing) == GpuValidation::kUnavailable);
  CHECK(ClassifyGpuValidation(true, silent) == GpuValidation::kUnreported);
}

TEST_CASE("GPU validation states have stable manifest names",
          "[legacy][gpu][gpu-validation]") {
  using VS::Render::GpuValidation;
  using VS::Render::GpuValidationName;
  CHECK(GpuValidationName(GpuValidation::kOff) == "off");
  CHECK(GpuValidationName(GpuValidation::kOn) == "on");
  CHECK(GpuValidationName(GpuValidation::kPartial) == "partial");
  CHECK(GpuValidationName(GpuValidation::kUnavailable) == "unavailable");
  CHECK(GpuValidationName(GpuValidation::kUnreported) == "unreported");
}

namespace {

namespace gpu = VS::Legacy;

struct PacketHeader {
  const char* name;
  void (*set)(Packet*);
  unsigned length;
  unsigned code;
};

}  // namespace

TEST_CASE("setlen, setaddr and setcode pack the libgpu tag and code bytes",
          "[legacy][gpu]") {
  // the tag word holds the link in bits 0-23 and the length in bits 24-31;
  // the command code is the top byte of the first command word
  Packet packet{};
  gpu::setaddr(&packet, 0x00ABCDEFu);
  gpu::setlen(&packet, 0x1FF);  // truncated to its 8 bits
  CHECK(packet.tag == 0xFFABCDEFu);
  gpu::setcode(&packet, 0x12C);
  CHECK(packet.body[0] >> 24 == 0x2C);
  CHECK(gpu::getcode(&packet) == 0x2C);
  gpu::setlen(&packet, 3);
  CHECK(gpu::getaddr(&packet) == 0xABCDEFu);
  static_assert(std::is_same_v<decltype(gpu::getcode(&packet)), std::uint8_t>);
  static_assert(std::is_same_v<decltype(gpu::getaddr(&packet)), std::uint32_t>);
}

TEST_CASE("setSemiTrans and setShadeTex toggle their command code bits",
          "[legacy][gpu]") {
  Packet packet{};
  gpu::setcode(&packet, 0x2C);
  gpu::setSemiTrans(&packet, 1);
  CHECK(gpu::getcode(&packet) == 0x2E);
  gpu::setShadeTex(&packet, 1);
  CHECK(gpu::getcode(&packet) == 0x2F);
  gpu::setSemiTrans(&packet, 0);
  gpu::setShadeTex(&packet, 0);
  CHECK(gpu::getcode(&packet) == 0x2C);
}

TEST_CASE("Primitive initializers set the libgpu length and command code",
          "[legacy][gpu]") {
  const std::array<PacketHeader, 11> headers{{
      {"setPolyF3", [](Packet* p) { gpu::setPolyF3(p); }, 4, 0x20},
      {"setPolyF4", [](Packet* p) { gpu::setPolyF4(p); }, 5, 0x28},
      {"setPolyFT4", [](Packet* p) { gpu::setPolyFT4(p); }, 9, 0x2C},
      {"setPolyG3", [](Packet* p) { gpu::setPolyG3(p); }, 6, 0x30},
      {"setPolyG4", [](Packet* p) { gpu::setPolyG4(p); }, 8, 0x38},
      {"setPolyGT4", [](Packet* p) { gpu::setPolyGT4(p); }, 12, 0x3C},
      {"setSprt", [](Packet* p) { gpu::setSprt(p); }, 4, 0x64},
      {"setSprt8", [](Packet* p) { gpu::setSprt8(p); }, 3, 0x74},
      {"setTile", [](Packet* p) { gpu::setTile(p); }, 3, 0x60},
      {"setLineF2", [](Packet* p) { gpu::setLineF2(p); }, 3, 0x40},
      {"setLineG2", [](Packet* p) { gpu::setLineG2(p); }, 4, 0x50},
  }};
  for (const auto& header : headers) {
    CAPTURE(header.name);
    Packet packet{};
    header.set(&packet);
    CHECK(packet.tag >> 24 == header.length);
    CHECK(gpu::getcode(&packet) == header.code);
  }
}

TEST_CASE("setLineG4 writes the polyline terminator and clears the pads",
          "[legacy][gpu]") {
  gpu::LINE_G4 line{};
  line.p2 = line.p3 = 0xFF;
  gpu::setLineG4(&line);
  CHECK(line.tag >> 24 == 9);
  CHECK(line.code == 0x5C);
  CHECK(line.pad == 0x55555555u);
  CHECK(line.p2 == 0);
  CHECK(line.p3 == 0);
}

TEST_CASE("getTPage keeps the libgpu texture page bit layout",
          "[legacy][gpu]") {
  // mode in bits 7-8, blend rate in 5-6, x / 64 in 0-3, y / 256 in bits 4 and
  // 11; each field is masked before it is shifted
  static_assert(gpu::getTPage(0, 0, 640, 0) == 10);
  CHECK(gpu::getTPage(1, 2, 640, 256) == 0xDA);
  CHECK(gpu::getTPage(2, 3, 960, 768) == 0x97F);
  CHECK(gpu::getTPage(7, 7, 0x7FF, 0) == 0x1EF);
  CHECK(gpu::GetTPage(2, 3, 960, 768) == 0x97F);
  static_assert(std::is_same_v<decltype(gpu::getTPage(0, 0, 0, 0)), int>);
  static_assert(
      std::is_same_v<decltype(gpu::getTPage(std::uint32_t{}, 0, 0, 0)),
                     std::uint32_t>);
  gpu::POLY_FT4 poly{};
  gpu::setTPage(&poly, 2, 3, 960, 768);
  CHECK(poly.tpage == 0x97F);
}

TEST_CASE("getClut keeps the libgpu palette bit layout", "[legacy][gpu]") {
  // y from bit 6 up, x / 16 in bits 0-5; the int result is only truncated
  // when it is stored in a 16-bit field
  CHECK(gpu::getClut(320, 480) == 0x7814);
  CHECK(gpu::getClut(0x3FF, 0) == 0x3F);
  CHECK(gpu::getClut(16, 1024) == 0x10001);
  static_assert(std::is_same_v<decltype(gpu::getClut(0, 0)), int>);
  gpu::POLY_FT4 poly{};
  gpu::setClut(&poly, 16, 1024);
  CHECK(poly.clut == 1);
  CHECK(gpu::GetClut(16, 1024) == 1);
}

TEST_CASE("_get_mode builds the E1 draw mode command", "[legacy][gpu]") {
  // dither in bit 9, drawing to the display area in bit 10, the page masked
  // to 0x9FF
  CHECK(gpu::_get_mode(1, 1, 0x1FFF) == 0xE1000FFFu);
  CHECK(gpu::_get_mode(0, 0, 0x25) == 0xE1000025u);
  CHECK(gpu::_get_mode(2, 0, 0) == 0xE1000400u);
  static_assert(std::is_same_v<decltype(gpu::_get_mode(0, 0, 0)), unsigned>);
}

TEST_CASE("addPrim inserts after the table entry and catPrim appends",
          "[legacy][gpu]") {
  std::uint32_t ot[1]{};
  gpu::termPrim(ot);
  Packet first{}, second{}, third{};
  gpu::setlen(&first, 3);
  gpu::addPrim(ot, &first);
  CHECK(gpu::isendprim(&first));
  CHECK(first.tag >> 24 == 3);  // the link leaves the length alone
  gpu::addPrim(ot, &second);
  CHECK(gpu::nextPrim(ot) == &second);
  CHECK(gpu::nextPrim(&second) == &first);
  gpu::catPrim(&first, &third);
  CHECK(gpu::getaddr(&first) == gpu::GpuHandle(&third));
  gpu::termPrim(&third);
  CHECK(gpu::GpuWalkList(ot) == 4);
}

namespace {
using VS::Legacy::GpuLinkState;
using VS::Legacy::GpuLinkStatus;
using VS::Legacy::GpuPointer;
using VS::Render::FrameMemory;

constexpr std::uint32_t kFrameLinkFlag = 0x800000;
constexpr unsigned kFrameLinkRegionShift = 15;
constexpr std::uint32_t kFrameLinkRegionMask = 0x3;
constexpr std::size_t kFrameLinkGenerations = 63;

bool IsFrameLink(std::uint32_t link) { return (link & kFrameLinkFlag) != 0; }

// Starts and ends a test with no frame memory bound, restoring the frame
// buffer pointers it found.
class FrameMemoryScope {
 public:
  FrameMemoryScope() {
    std::ranges::copy(VS::Render::legacyPrimitiveBuffers,
                      saved_primitives_.begin());
    std::ranges::copy(VS::Render::legacyOrderingTables,
                      saved_ordering_.begin());
    VS::Render::ClearLegacyFrameMemory();
  }
  ~FrameMemoryScope() {
    VS::Render::ClearLegacyFrameMemory();
    std::ranges::copy(saved_primitives_, VS::Render::legacyPrimitiveBuffers);
    std::ranges::copy(saved_ordering_, VS::Render::legacyOrderingTables);
  }
  FrameMemoryScope(const FrameMemoryScope&) = delete;
  FrameMemoryScope& operator=(const FrameMemoryScope&) = delete;
  FrameMemoryScope(FrameMemoryScope&&) = delete;
  FrameMemoryScope& operator=(FrameMemoryScope&&) = delete;

 private:
  std::array<void*, VS::Render::kFrameBufferCount> saved_primitives_{};
  std::array<void*, VS::Render::kFrameBufferCount> saved_ordering_{};
};

template <typename T, std::size_t N>
void BindFrameMemory(FrameMemory memory, std::size_t buffer,
                     std::array<T, N>& storage) {
  VS::Render::SetLegacyFrameMemory(memory, buffer, storage.data(),
                                   sizeof(storage));
}
}  // namespace

TEST_CASE("Frame links stay valid only for the frame that issued them",
          "[legacy][gpu][frame-links]") {
  const FrameMemoryScope scope;
  std::array<Packet, 4> primitives{};
  BindFrameMemory(FrameMemory::kPrimitives, 0, primitives);
  CHECK(VS::Render::legacyPrimitiveBuffers[0] == primitives.data());

  Packet* const packet = &primitives[2];
  const std::uint32_t link = GpuHandle(packet);
  CHECK(IsFrameLink(link));
  CHECK(GpuPointer(link) == packet);
  CHECK(GpuLinkStatus(link) == GpuLinkState::kLive);

  VS::Render::BeginLegacyFrame(1);
  CHECK(GpuPointer(link) == packet);

  VS::Render::BeginLegacyFrame(0);
  CHECK(GpuPointer(link) == nullptr);
  CHECK(GpuLinkStatus(link) == GpuLinkState::kStale);
  const std::uint32_t renewed = GpuHandle(packet);
  CHECK(renewed != link);
  CHECK(GpuPointer(renewed) == packet);
}

TEST_CASE("Frame texture copies retire with their own ordering-table memory",
          "[render][gpu][frame-links][native-texture-copy]") {
  const FrameMemoryScope scope;
  std::array<std::uint32_t, 2> table{};
  BindFrameMemory(FrameMemory::kOrderingTable, 1, table);
  ClearOTagR(table.data(), static_cast<int>(table.size()));
  auto& copies = VS::Render::GameFrameTextureCopies();
  REQUIRE(copies.Open(&table[1], table[1]));
  auto base = std::make_shared<VS::Content::NativeImage>();
  base->depth = VS::Content::ImageDepth::kDirect16;
  base->width = 2;
  base->height = 1;
  base->texels = {1, 2};
  auto instance = VS::Render::TextureInstance::Create(base);
  REQUIRE(instance.has_value());
  if (!instance) return;
  auto target =
      std::make_shared<VS::Render::TextureInstance>(std::move(*instance));
  const std::weak_ptr<VS::Render::TextureInstance> held = target;
  REQUIRE(copies.Submit({.target = target,
                         .patch = {.width = 1, .height = 1, .target_x = 1},
                         .source_instance = target}));
  target.reset();
  VS::Render::BeginLegacyFrame(0);
  CHECK_FALSE(held.expired());
  SECTION("next frame") { VS::Render::BeginLegacyFrame(1); }
  SECTION("released memory") {
    VS::Render::SetLegacyFrameMemory(FrameMemory::kOrderingTable, 1, nullptr,
                                     0);
  }
  SECTION("rebound memory") {
    BindFrameMemory(FrameMemory::kOrderingTable, 1, table);
  }
  CHECK(held.expired());
  CHECK(copies.Count() == 0);
}

TEST_CASE("Released frame memory leaves its links stale",
          "[legacy][gpu][frame-links]") {
  const FrameMemoryScope scope;
  std::array<Packet, 4> primitives{};
  BindFrameMemory(FrameMemory::kPrimitives, 0, primitives);
  Packet* const packet = &primitives[2];
  const std::uint32_t link = GpuHandle(packet);

  VS::Render::SetLegacyFrameMemory(FrameMemory::kPrimitives, 0, nullptr, 0);
  CHECK(VS::Render::legacyPrimitiveBuffers[0] == nullptr);
  CHECK(GpuPointer(link) == nullptr);
  CHECK(GpuLinkStatus(link) == GpuLinkState::kStale);
  const std::uint32_t unbound = GpuHandle(packet);
  CHECK_FALSE(IsFrameLink(unbound));
  CHECK(GpuPointer(unbound) == packet);
  CHECK(GpuLinkStatus(0) == GpuLinkState::kUnknown);
  CHECK(GpuLinkStatus(VS::Legacy::kGpuLinkEnd) == GpuLinkState::kEnd);
}

TEST_CASE("A walk refuses a frame link an earlier frame left behind",
          "[legacy][gpu][frame-links]") {
  const FrameMemoryScope scope;
  std::array<std::uint32_t, 4> table{};
  std::array<Packet, 2> primitives{};
  BindFrameMemory(FrameMemory::kOrderingTable, 1, table);
  BindFrameMemory(FrameMemory::kPrimitives, 1, primitives);

  ClearOTagR(table.data(), static_cast<int>(table.size()));
  addPrim(&table[2], primitives.data());
  CHECK(IsFrameLink(getaddr(&table[2])));
  CHECK(GpuWalkList(&table[3]) == 5);
  CHECK(GpuWalkList(&table[3]) == 5);

  VS::Render::BeginLegacyFrame(1);
  CHECK(GpuWalkList(&table[3]) == -1);

  ClearOTagR(table.data(), static_cast<int>(table.size()));
  CHECK(GpuWalkList(&table[3]) == 4);
}

TEST_CASE("Frame link generations never form the end marker",
          "[legacy][gpu][frame-links]") {
  const FrameMemoryScope scope;
  std::vector<std::uint32_t> table(VS::Legacy::kGpuLinkRegionMaxBytes /
                                   sizeof(std::uint32_t));
  VS::Render::SetLegacyFrameMemory(FrameMemory::kOrderingTable, 1, table.data(),
                                   table.size() * sizeof(std::uint32_t));
  std::vector<std::uint32_t> links;
  for (std::size_t frame = 0; frame < 2 * kFrameLinkGenerations; ++frame) {
    const std::uint32_t link = GpuHandle(&table.back());
    CHECK(link != VS::Legacy::kGpuLinkEnd);
    CHECK(GpuPointer(link) == &table.back());
    links.push_back(link);
    VS::Render::BeginLegacyFrame(1);
  }
  // The generation repeats after 63 frames, and not before.
  CHECK(links[kFrameLinkGenerations] == links.front());
  std::ranges::sort(links);
  CHECK(std::ranges::unique(links).begin() - links.begin() ==
        static_cast<std::ptrdiff_t>(kFrameLinkGenerations));
}

TEST_CASE("Frame memory a link cannot address keeps run-lifetime handles",
          "[legacy][gpu][frame-links]") {
  const FrameMemoryScope scope;
  std::vector<std::uint32_t> oversized(
      VS::Legacy::kGpuLinkRegionMaxBytes / sizeof(std::uint32_t) + 1);
  VS::Render::SetLegacyFrameMemory(FrameMemory::kPrimitives, 0,
                                   oversized.data(),
                                   oversized.size() * sizeof(std::uint32_t));
  CHECK(VS::Render::legacyPrimitiveBuffers[0] == oversized.data());
  CHECK_FALSE(IsFrameLink(GpuHandle(oversized.data())));

  std::array<std::uint32_t, 8> table{};
  BindFrameMemory(FrameMemory::kOrderingTable, 0, table);
  // Memory another region holds stays with it.
  VS::Render::SetLegacyFrameMemory(FrameMemory::kOrderingTable, 1, &table[4],
                                   4 * sizeof(std::uint32_t));
  const std::uint32_t held = GpuHandle(&table[6]);
  CHECK(IsFrameLink(held));
  CHECK(((held >> kFrameLinkRegionShift) & kFrameLinkRegionMask) ==
        static_cast<std::uint32_t>(VS::Legacy::GpuLinkRegion::kOrderingTable0));

  // A packet that is not word-aligned cannot be a GPU link target.
  auto* const misaligned =
      std::as_writable_bytes(std::span(table)).subspan(2).data();
  const std::uint32_t link = GpuHandle(misaligned);
  CHECK_FALSE(IsFrameLink(link));
  CHECK(GpuPointer(link) == misaligned);
}
