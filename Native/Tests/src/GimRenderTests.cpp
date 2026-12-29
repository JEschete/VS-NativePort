#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Actors/Spawning.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/StringContextLive.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/MenuText.hpp"
#include "Content/StatusText.hpp"
#include "Content/StringTables.hpp"
#include "Content/TargetText.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Text/TextCode.hpp"
#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/LimbControllersLive.hpp"
#include "Menu/Status/TerminalControllersLive.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxFramesLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/Display.hpp"
#include "Render/DisplayReference.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/ScaledFont.hpp"
#include "Render/ScaledFontLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "TestSupport/FrameCaptureReference.hpp"

using VS::Content::disc::Locate;

using VS::Legacy::AddPrim;
using VS::Legacy::ClearOTag;
using VS::Legacy::ClearOTagR;
using VS::Legacy::GpuWalkList;
using VS::Legacy::nextPrim;
using VS::Legacy::POLY_FT4;
using VS::Legacy::setlen;

int Tests_EncodedTextFormatting(void) {
  const VS::Menu::StringContext saved = VS::Battle::stringContext;
  std::uint8_t nested[] = {10, 0, VS::Core::TextCode::kPrintDecimal, 1,
                           VS::Core::TextCode::kTerminator};
  const std::uint8_t format[] = {
      VS::Core::TextCode::kPrintDecimal, 0, 0x8F,
      VS::Core::TextCode::kPrintString,  0, 0x8F,
      VS::Core::TextCode::kPrintHex,     2, VS::Core::TextCode::kTerminator,
      VS::Core::TextCode::kPrintString,  0};
  const unsigned char expected[] = {
      0xA7, 1, 0, 5, 0x8F, 10, 0, 7, 0x8F, 0, VS::Core::TextCode::kTerminator};
  char output[64];
  memset(output, 0x55, sizeof output);
  VS::Battle::stringContext.integers[0] = -105;
  VS::Battle::stringContext.integers[1] = 7;
  VS::Battle::stringContext.integers[2] = 0;
  VS::Battle::stringContext.strings[0] = reinterpret_cast<char*>(nested);
  char* end = VS::Battle::FormatLiveEncodedText(output + 1, format);
  int passed = end == output + sizeof expected &&
               memcmp(output + 1, expected, sizeof expected) == 0 &&
               output[0] == 0x55 && output[sizeof expected + 1] == 0x55;
  // A destination too small for the expanded text is refused, left empty and
  // reported.
  char small[4];
  memset(small, 0x55, sizeof small);
  const uint64_t refused = VS::Render::RefusedLiveEncodedTextCount();
  passed =
      passed && VS::Battle::FormatLiveEncodedText(small, format) == small &&
      static_cast<unsigned char>(small[0]) == VS::Core::TextCode::kTerminator &&
      small[1] == 0x55 &&
      VS::Render::RefusedLiveEncodedTextCount() == refused + 1;
  VS::Battle::stringContext = saved;
  return passed;
}

int Tests_CompactTextAndGaugeLinks(void) {
  std::uint32_t storage[64] = {0};
  std::uint32_t ordering = 0xFFFFFF;
  const VS::Render::FrameScratch saved = VS::Render::FrameScratchpad();
  VS::test_support::CompactFontFixture font;
  font.metrics.glyphs.at('A' - ' ') = {0, 76, 6, 10, 6, true};
  // The Live queue reserves its packets inside the current frame's buffer.
  void* const saved_buffer =
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1];
  VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] = storage;
  VS::Render::packetScratch.primitive_cursor = storage;
  VS::Render::LivePacketQueue queue(&ordering);
  const bool drawn = VS::Render::DrawCompactText(queue, font.metrics, "A", 0,
                                                 VS::Render::kCompactTextGray);
  // The glyph is stored first; the draw mode stored after it leads the
  // chain, and the glyph ends it.
  int passed = drawn && nextPrim(&ordering) == storage + 5 &&
               storage[6] == 0xE100000C && nextPrim(storage + 5) == storage &&
               (storage[0] & 0xFFFFFF) == 0xFFFFFF &&
               GpuWalkList(&ordering) == 3;
  ordering = 0xFFFFFF;
  VS::Render::packetScratch.primitive_cursor = storage;
  VS::Render::DrawLiveStatGauge(0, 32, &ordering, 0);
  VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] = saved_buffer;
  passed = passed && nextPrim(&ordering) == storage && (ordering >> 24) == 0 &&
           GpuWalkList(&ordering) == 2;
  VS::Render::FrameScratchpad() = saved;
  return passed;
}

static bool DrawTrackedFrameFixture(int index, const void* shape,
                                    std::size_t shape_bytes) {
  constexpr std::size_t kFrameArenaBytes = 4096;
  std::array<std::byte, kFrameArenaBytes> frame_arena{};
  VS::Core::Memory::ScopedLiveGameHeap frame_heap(frame_arena);
  void* const source = VS::Core::Memory::AllocateLiveFromHighEnd(shape_bytes);
  if (source == nullptr) {
    return false;
  }
  memcpy(source, shape, shape_bytes);
  VS::Event::textBoxFrameStyles[0] = static_cast<std::uint8_t*>(source);
  VS::Menu::DrawLiveTextBoxFrame(index);
  VS::Core::Memory::FreeLiveFromHighEnd(source);
  return true;
}

int Tests_ScaledDialogueGlyphs(void) {
  hud_rendering_fixture::InterfaceScene scene;
  unsigned char* memory = static_cast<unsigned char*>(malloc(0x20010));
  if (memory == nullptr) return 0;
  memset(memory, 0xA5, 0x20010);
  const VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  const int saved_frame_index = VS::Render::frameBuf;
  const VS::Menu::TextBoxOrdering saved_ordering =
      VS::Menu::SessionTextBoxOrdering();
  const VS::Render::FontStyle saved_style = VS::Render::LiveFontStyle();
  VS::Content::VariableFontAdvances widths{};
  const VS::Render::ScopedLiveVariableFont binding(widths);
  const VS::Menu::TextBoxState saved_box = VS::Menu::textBoxes[2];
  std::uint8_t* saved_shape = VS::Event::textBoxFrameStyles[0];
  VS::Menu::SessionTextBoxOrdering().Begin(0);
  auto& layers = VS::Menu::SessionTextBoxOrdering().Box(2);
  VS::Render::legacyPrimitiveBuffers[0] = memory + 8;
  VS::Render::frameBuf = 0;
  VS::Render::packetScratch.primitive_cursor = memory + 8;
  VS::Render::LiveFontStyle() = {
      .table_select = 0, .palette_offset = 0, .color = 0x2C808080};
  widths.at(5) = 7;
  widths.at(0x8F) = 6;
  VS::Render::LiveScaledGlyphTarget target(scene.field.Art(), layers.glyphs);
  const VS::Render::ScaledFontStyle style{.glyph_widths = widths,
                                          .table_select = 0,
                                          .palette_offset = 0,
                                          .color = 0x2C808080};
  int next_x = VS::Render::DrawScaledFontChar(5, 10 << 16, 20 << 16, 12 << 16,
                                              12 << 16, 1 << 16, style, target);
  int passed = next_x == 17 << 16 && layers.glyphs.size() == 1;
  if (passed) {
    const auto& glyph = layers.glyphs.front();
    constexpr VS::Render::DrawCorner kStart{10, 20, 128, 128, 128, 60, 0};
    constexpr VS::Render::DrawCorner kEnd{22, 32, 128, 128, 128, 72, 12};
    passed = glyph.corners.front() == kStart && glyph.corners.back() == kEnd &&
             glyph.material.native_texture ==
                 scene.field.Art().Material(
                     VS::Render::InterfaceSheet::kVariable,
                     static_cast<VS::Render::InterfacePalette>(8));
  }
  void* end = VS::Render::packetScratch.primitive_cursor;
  passed = passed &&
           VS::Render::DrawScaledFontChar(0x8F, next_x, 0, 0, 0, 1 << 16, style,
                                          target) == 23 << 16 &&
           VS::Render::packetScratch.primitive_cursor == end &&
           layers.glyphs.size() == 1;
  // The text box drawers draw only the dialogue text boxes.
  VS::Menu::TextBoxState& box = VS::Menu::textBoxes[2];
  box = {};
  char text[] = {5, static_cast<char>(0x8F), 5, static_cast<char>(0xE8),
                 5, static_cast<char>(0xE7)};
  box.flags.kind = 4;
  box.text = text;
  passed = passed && VS::Render::MeasureLiveEncodedTextLine(text) == 3;
  box.speed = 1;
  box.brightness = 128;
  box.frame_x = 10;
  box.frame_y = 20;
  VS::Render::packetScratch.primitive_cursor = memory + 8;
  VS::Menu::SessionTextBoxOrdering().Begin(0);
  VS::Menu::DrawLiveScaledTextBoxText(&box, 1 << 16);
  passed = passed && VS::Render::packetScratch.primitive_cursor == memory + 8 &&
           layers.glyphs.size() == 3 &&
           layers.glyphs[1].corners.front().x == 23 &&
           layers.glyphs[2].corners.front().x == 10 &&
           layers.glyphs[2].corners.front().y == 33 && memory[0] == 0xA5 &&
           memory[0x2000F] == 0xA5;
  VS::Render::packetScratch.primitive_cursor = memory + 8;
  VS::Menu::SessionTextBoxOrdering().Begin(0);
  box.speed = 100;
  box.speaker_pause = 1;
  VS::Menu::DrawLiveProgressiveTextBoxText(&box);
  passed = passed && box.flags.done && box.previous_chunks == 4 &&
           layers.glyphs.size() == 3 &&
           VS::Render::packetScratch.primitive_cursor == memory + 8;
  unsigned shape[] = {0x01040004, 0x00FF0000, 0xFFFFFF00, 0x03020100};
  VS::Menu::textBoxes[2] = {};
  VS::Menu::textBoxes[2].frame_x = 10;
  VS::Menu::textBoxes[2].frame_y = 20;
  VS::Menu::textBoxes[2].frame_width = 64;
  VS::Menu::textBoxes[2].frame_height = 64;
  VS::Menu::textBoxes[2].brightness = 128;
  VS::Render::packetScratch.primitive_cursor = memory + 8;
  VS::Menu::SessionTextBoxOrdering().Begin(0);
  passed = DrawTrackedFrameFixture(2, shape, sizeof shape) && passed;
  passed = passed && layers.backdrop.size() == 5 && layers.frame.size() == 5 &&
           layers.glyphs.empty() &&
           VS::Render::packetScratch.primitive_cursor == memory + 8;
  VS::Menu::textBoxes[2] = saved_box;
  VS::Event::textBoxFrameStyles[0] = saved_shape;
  VS::Render::FrameScratchpad() = saved_frame;
  VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
  VS::Render::frameBuf = saved_frame_index;
  VS::Menu::SessionTextBoxOrdering() = saved_ordering;
  VS::Render::LiveFontStyle() = saved_style;
  free(memory);
  return passed;
}

namespace {
class FeedbackReference final : public VS::Render::FrameCaptureTarget {
 public:
  FeedbackReference(std::uint32_t* scene, int depth, int buffer)
      : capture_(scene + depth),
        scene_(scene),
        frame_{static_cast<std::int16_t>(buffer ? 0 : 320), 0, 320, 224} {}
  VS::Render::PacketQueue& CaptureStart() override { return capture_; }
  VS::Render::PacketQueue& SceneEnd() override { return scene_; }
  VS::Render::ScreenRect FrameArea() const override { return frame_; }

 private:
  VS::Render::LivePacketQueue capture_;
  VS::Render::LivePacketQueue scene_;
  VS::Render::ScreenRect frame_;
};
}  // namespace

int CheckFeedbackEffectDialogueLinks(int framebuffer, int feedback_layer) {
  enum {
    kOrderingEntries = 0x822,
    kSceneOrderingEntry = 18,
    kTextOrderingEntry = 12,
    kFeedbackSpriteCount = 7 * (5 * 3 + 10 * 3),
    kSpritePacketWords = 6,
    kFeedbackPacketWords = 8,
    kRestorePacketWords = 5,
    kPacketWords = kFeedbackSpriteCount * kSpritePacketWords +
                   kFeedbackPacketWords + kRestorePacketWords
  };
  const std::uint32_t guard = 0xDEADBEEF;
  std::uint32_t ordering[kOrderingEntries];
  std::uint32_t storage[kPacketWords + 2];
  std::uint32_t dialogue[] = {0, 0x60000000, 0, 0x00010001};
  const VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  const int saved_framebuffer = VS::Render::frameBuf;
  void* const saved_buffer =
      VS::Render::legacyPrimitiveBuffers[framebuffer & 1];
  void* const saved_ordering =
      VS::Render::legacyOrderingTables[framebuffer & 1];
  VS::Effects::LiveScreenEffectOverlay* saved_effect =
      VS::Effects::screenEffectOverlay;
  VS::Effects::LiveScreenEffectOverlay effect = {};
  effect.feedback_layer = feedback_layer;
  VS::Effects::screenEffectOverlay = &effect;
  VS::Render::frameBuf = framebuffer;
  // The field's drawing areas: the frame being built is drawn into the other
  // buffer, whose area the restore packet reselects.
  const VS::Legacy::RECT saved_clips[2] = {
      VS::Render::legacyDrawEnvironments[0].clip,
      VS::Render::legacyDrawEnvironments[1].clip};
  VS::Render::legacyDrawEnvironments[0].clip = {0, 0, 320, 224};
  VS::Render::legacyDrawEnvironments[1].clip = {320, 0, 320, 224};
  const std::uint32_t original_restore[2][4] = {
      {0xE3000140, 0xE4037E7F, 0xE5000140, 0xE6000000},
      {0xE3000000, 0xE4037D3F, 0xE5000000, 0xE6000000}};
  ClearOTagR(ordering, kOrderingEntries);
  setlen(dialogue, 3);
  AddPrim(ordering + kTextOrderingEntry, dialogue);
  for (int index = 0; index < kPacketWords + 2; ++index) {
    storage[index] = guard;
  }
  VS::Render::packetScratch.ordering_table = ordering + kSceneOrderingEntry;
  VS::Render::packetScratch.primitive_cursor = storage + 1;
  VS::Render::legacyPrimitiveBuffers[framebuffer & 1] = storage + 1;
  VS::Render::legacyOrderingTables[framebuffer & 1] = ordering;

  const auto tiles = VS::Effects::ScreenDistortion::DrawFeedbackTiles();
  FeedbackReference target(ordering + kSceneOrderingEntry,
                           VS::Effects::ScreenDistortion::FeedbackOrderingSlot(
                               effect.feedback_layer),
                           framebuffer);
  const bool queued =
      VS::Render::SubmitFrameCapture({{704, 256, 320, 224}, tiles}, target);

  std::uint32_t* feedback =
      storage + 1 +
      static_cast<size_t>(kFeedbackSpriteCount) * kSpritePacketWords;
  std::uint32_t* restore = feedback + kFeedbackPacketWords;
  const int feedback_entry = kSceneOrderingEntry + feedback_layer - 3;
  int passed = queued && nextPrim(ordering + feedback_entry) == feedback &&
               nextPrim(feedback) == ordering + feedback_entry - 1 &&
               nextPrim(ordering + kSceneOrderingEntry) == restore &&
               nextPrim(restore) == feedback - kSpritePacketWords &&
               VS::Render::packetScratch.primitive_cursor ==
                   storage + 1 + kPacketWords &&
               storage[0] == guard && storage[kPacketWords + 1] == guard;
  for (int word = 0; word < 4; ++word) {
    passed =
        passed && restore[word + 1] == original_restore[framebuffer & 1][word];
  }
  int saw_dialogue = 0;
  int visited = 0;
  void* packet = ordering + kOrderingEntries - 1;
  const int expected_packets = kOrderingEntries + kFeedbackSpriteCount + 3;
  while (packet != nullptr && visited < expected_packets) {
    saw_dialogue |= packet == dialogue;
    ++visited;
    packet = nextPrim(packet);
  }
  passed = passed && saw_dialogue && packet == nullptr &&
           visited == expected_packets;
  VS::Render::FrameScratchpad() = saved_frame;
  VS::Render::legacyPrimitiveBuffers[framebuffer & 1] = saved_buffer;
  VS::Render::legacyOrderingTables[framebuffer & 1] = saved_ordering;
  VS::Render::frameBuf = saved_framebuffer;
  VS::Render::legacyDrawEnvironments[0].clip = saved_clips[0];
  VS::Render::legacyDrawEnvironments[1].clip = saved_clips[1];
  VS::Effects::screenEffectOverlay = saved_effect;
  return passed;
}

int CheckMenuRowLayers(int scrolling) {
  namespace fw = VS::Menu::Framework;
  namespace r = VS::Render;
  hud_rendering_fixture::LiveFrame frame;
  const auto before = frame.ordering;
  const equipment_detail_tests::ValueRestore style(r::LiveFontStyle());
  const menu_session_tests::SavedWorkspace saved;
  VS::Content::VariableFontAdvances widths{};
  const r::ScopedLiveVariableFont binding(widths);
  std::array<fw::MenuRow, fw::kRowCount> rows{};
  fw::SessionWorkspace().rows = rows;
  fw::MenuRow row{};
  row.state = fw::RowState::kIdle;
  row.x = 20;
  row.y = 30;
  row.w = 64;
  row.text[0] = 5;
  row.text[1] = 0xFF;
  row.is_scrollable = 1;
  widths.at(5) = 7;
  if (scrolling) {
    fw::DrawLiveScrollableRow(&row);
  } else {
    fw::DrawLiveMenuItem(&row);
  }
  if (frame.UsedWords() || frame.ordering != before) return 0;
  const auto items = render_tests::ListedItems();
  if (!scrolling) {
    return items.size() == 3 && items[0].slot == 4 &&
           items[0].polygon.material.textured && items[1].slot == 5 &&
           items[1].polygon == r::SolidRectangle({22, 32, 64, 12}, 0) &&
           items[2].slot == 4 && items[2].polygon.material.dither == true;
  }
  return items.size() == 26 && items.front().slot == 2 &&
         items.back().polygon.underlay &&
         std::ranges::count_if(items,
                               [](const auto& item) {
                                 return item.slot == 4 &&
                                        r::IsFieldLine(item.polygon);
                               }) == 12 &&
         std::ranges::count_if(items, [](const auto& item) {
           return item.slot == 4 && item.polygon.material.textured;
         }) == 12;
}

int CheckMenuWorkspaceReset(void) {
  enum {
    kRows = 40,
    kScratchBytes = 0x124,
    kStringBytes = 0x60,
    kGuardBytes = 16
  };
  const unsigned char guard = 0xA5;
  const size_t workspace_bytes =
      sizeof(VS::Menu::Framework::MenuRow) * kRows + kScratchBytes;
  const size_t allocation_bytes =
      workspace_bytes + static_cast<size_t>(kGuardBytes) * 2;
  unsigned char* storage =
      static_cast<unsigned char*>(malloc(allocation_bytes));
  if (storage == nullptr) {
    return 0;
  }
  memset(storage, guard, allocation_bytes);
  const auto saved_items = VS::Menu::Framework::SessionWorkspace().rows;
  const auto saved_strings = VS::Menu::Framework::SessionWorkspace().strings;
  const auto saved_types = VS::Menu::Framework::SessionWorkspace().row_types;
  const std::uint16_t saved_flags = VS::Input::LiveSettings().menu_flags;
  const unsigned int saved_memory = VS::Input::LiveSettings().cursor_memory;
  const std::uint8_t saved_selection =
      VS::Menu::Framework::SessionState().submenu_states[0];
  const int saved_cursor =
      VS::Menu::Framework::SessionState().main_menu_cursor_animation;
  auto* const rows =
      reinterpret_cast<VS::Menu::Framework::MenuRow*>((storage + kGuardBytes));
  // The workspace layout the menu's allocation sets: the string buffer, then
  // the row types, after the rows.
  auto* const strings = reinterpret_cast<char*>(rows + kRows);
  VS::Menu::Framework::Workspace& workspace =
      VS::Menu::Framework::SessionWorkspace();
  workspace.rows = {rows, kRows};
  workspace.strings = {strings, kStringBytes};
  workspace.row_types = {reinterpret_cast<int*>(strings + kStringBytes),
                         (kScratchBytes - kStringBytes) / sizeof(int)};
  VS::Input::LiveSettings().menu_flags = 1;
  VS::Input::LiveSettings().cursor_memory = 0;
  VS::Menu::Framework::SessionState().submenu_states[0] = 0;

  int passed = VS::Menu::Framework::UpdateLiveMainMenuSelection(2) == 0 &&
               workspace.rows[kRows - 1].sub_text == nullptr;
  const unsigned char* tail =
      reinterpret_cast<const unsigned char*>(rows + kRows);
  for (int index = 0; index < kScratchBytes; ++index) {
    passed = passed && tail[index] == 0;
  }
  for (int index = 0; index < kGuardBytes; ++index) {
    passed = passed && storage[index] == guard &&
             storage[kGuardBytes + workspace_bytes + index] == guard;
  }
  VS::Menu::Framework::SessionWorkspace().rows = saved_items;
  VS::Menu::Framework::SessionWorkspace().strings = saved_strings;
  VS::Menu::Framework::SessionWorkspace().row_types = saved_types;
  VS::Input::LiveSettings().menu_flags = saved_flags;
  VS::Input::LiveSettings().cursor_memory = saved_memory;
  VS::Menu::Framework::SessionState().submenu_states[0] = saved_selection;
  VS::Menu::Framework::SessionState().main_menu_cursor_animation = saved_cursor;
  free(storage);
  return passed;
}

int CheckMenuReloadClosingDelay(void) {
  enum { kRows = 40, kVisits = 3, kClosingTicks = 5 };
  menu_session_tests::SavedMenuControl saved_state;
  const auto saved_items = VS::Menu::Framework::SessionWorkspace().rows;
  const auto saved_background =
      VS::Menu::Framework::SessionWorkspace().background;
  const signed char saved_loaded =
      VS::Menu::Framework::SessionState().loaded_sub_menu;
  const std::uint8_t saved_shortcut =
      VS::Menu::Framework::SessionState().shortcut_invoked;
  const std::uint8_t saved_without_main =
      VS::Menu::Framework::SessionState().opened_without_main_menu;
  VS::Menu::Framework::MenuRow rows[kRows] = {};
  int passed = 1;
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMainMenu);
  VS::Menu::Framework::ResetLiveMainMenuStatics();
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionWorkspace().background = {};
  VS::Menu::Framework::SessionState().loaded_sub_menu = 0;
  VS::Menu::Framework::SessionState().shortcut_invoked = 0;
  VS::Menu::Framework::SessionState().opened_without_main_menu = 1;

  for (int visit = 0; visit < kVisits; ++visit) {
    menu_overlay_tests::Load load(
        0, {Locate("MENU/MAINMENU.PRG").lba, Locate("MENU/MAINMENU.PRG").size});
    passed &= load.Complete() == 1 &&
              load.request->state == VS::Content::DiscRequestState::kFree &&
              VS::Menu::Framework::SessionState().control.loading == 0;
    for (int tick = 1; tick <= kClosingTicks; ++tick) {
      passed &= VS::Menu::Framework::LoadLiveMenuOverlay(0) == 1;
      passed &= VS::Menu::Framework::LiveQuitDelay() == (tick == kClosingTicks);
    }
  }

  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMainMenu);
  VS::Menu::Framework::ResetLiveMainMenuStatics();
  VS::Menu::Framework::SessionWorkspace().rows = saved_items;
  VS::Menu::Framework::SessionWorkspace().background = saved_background;
  VS::Menu::Framework::SessionState().loaded_sub_menu = saved_loaded;
  VS::Menu::Framework::SessionState().shortcut_invoked = saved_shortcut;
  VS::Menu::Framework::SessionState().opened_without_main_menu =
      saved_without_main;
  return passed;
}

int CheckMenuDiscStringsLoaded(void) {
  const auto* store = VS::Content::DataStore::Get();
  if (!store || !store->SaveText()) return 0;
  const auto& catalog = store->SaveText()->catalog;
  return VS::Content::ValidateStatusText(catalog) &&
         VS::Content::ValidateTargetText(catalog) &&
         VS::Content::ValidateInventoryText(catalog) &&
         VS::Content::ValidateLootText(catalog);
}

int CheckStatusLayers(int background_first) {
  hud_rendering_fixture::LiveFrame frame;
  menu_session_tests::SavedWorkspace saved;
  VS::Menu::Framework::SessionWorkspace().backdrop =
      menu_session_tests::TestBackdrop();
  auto& priority = VS::Menu::Status::StatusScreen().draw_background_first;
  const equipment_detail_tests::ValueRestore restore(priority);
  priority = background_first;
  const auto before = frame.ordering;
  VS::Menu::Status::LiveDrawBackground();
  VS::Menu::Status::LiveDrawLimbConditionIndicator(0, 0, 0);
  VS::Menu::Status::LiveDrawLimbLeaderLine(0, 0, 0, 0);
  const auto items = render_tests::ListedItems();
  const std::size_t background = background_first ? 17 : 2063;
  const std::array<std::size_t, 8> layers{
      background, background, background, background, 2, 2, 17, 17};
  return std::ranges::equal(items, layers, {},
                            &render_tests::ListedItem::slot) &&
         frame.UsedWords() == 0 && frame.ordering == before;
}

int CheckMenuPromptLayers(void) {
  VS::test_support::CompactFontFixture font;
  const menu_session_tests::SavedMenuState saved;
  hud_rendering_fixture::LiveFrame frame;
  const auto before = frame.ordering;
  constexpr int kAnimationFrames = 8;
  VS::Menu::Framework::SessionState().main_menu.display_action_cost = 1;
  VS::Menu::Framework::SessionState().text_headers = {};
  VS::Menu::Framework::DrawLiveButtonPromptBackground(20, 160, 80, 3);
  for (int i = 0; i < kAnimationFrames; ++i) {
    VS::Menu::Framework::DrawLiveActionCostPanel();
  }
  const auto items = render_tests::ListedItems();
  return items.size() >= 5 && items[2].polygon.corners[1].x == 98 &&
         std::ranges::count_if(items,
                               [](const auto& item) {
                                 return item.slot == 15 &&
                                        VS::Render::IsFieldLine(item.polygon);
                               }) == 3 &&
         items.back().slot == 17 && frame.UsedWords() == 0 &&
         frame.ordering == before;
}

int CheckDefaultLoadoutNames(void) {
  const unsigned char actor_name[] = {0x0A,
                                      0x36,
                                      0x2B,
                                      0x2F,
                                      0x28,
                                      0x3C,
                                      VS::Core::TextCode::kSpacing,
                                      6,
                                      0x1B,
                                      0x2C,
                                      0x32,
                                      0x37,
                                      VS::Core::TextCode::kTerminator};
  const unsigned char weapon_name[] = {
      0x0F, 0x24, 0x31,
      0x27, 0x24, 0x31,
      0x2A, 0x32, VS::Core::TextCode::kTerminator};
  return memcmp(VS::Actors::kAshleyInitialLoadout.name.data(), actor_name,
                sizeof actor_name) == 0 &&
         memcmp(VS::Actors::kAshleyInitialLoadout.weapon.name.data(),
                weapon_name, sizeof weapon_name) == 0;
}
