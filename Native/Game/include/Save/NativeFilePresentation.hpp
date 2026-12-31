#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>

#include "Content/FieldLocationCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Save/NativeFiles.hpp"
#include "Save/NativeSnapshot.hpp"

namespace VS::Content {
struct RoomNavigation;
}

namespace VS::Menu::Files {
struct State;
struct CardCopy;
}  // namespace VS::Menu::Files

namespace VS::Game::Save {
class NativeFileTextResources;

struct FileMenuLiveResources;

struct NativeFileSummary {
  // The panel clips the owned name at the artwork boundary.
  Content::NativeText room_name;
  int location_artwork = -1;
};

// Resolves an owned summary from extracted content, never live room globals.
std::expected<NativeFileSummary, std::string> DescribeNativeFile(
    const Document& document,
    const Content::RoomNavigation* navigation = nullptr);

struct NativeFileScreen {
  bool title = false;
  bool save = false;
  bool select_container = false;
  // The caller supplies the visible window (up to three rows), in slot order.
  std::span<const FileInfo> files;
  std::span<const NativeFileSummary> summaries;
  int selected_row = 0;
  bool confirmation = false;
  bool affirmative = false;
  bool card_available = false;
  const Menu::Files::CardCopy* copy = nullptr;
};

// A file's map completion: the share of `countable` the saved visits reach,
// counting the room the game mirrors (location 55 visited counts location 54).
[[nodiscard]] unsigned FileMapCompletion(
    const VS::State::RoomVisitFlags& visits,
    const Content::CountableRooms& countable);

std::optional<NativeFileScreen> FileMenuPresentation();
std::optional<NativeFileScreen> FileMenuPresentation(
    const FileMenuLiveResources& resources);

// Called after the original frame/message and before its final fade. Does no IO
// and leaves the original element arrays, cursor and UI palettes unchanged.
void DrawNativeFileScreen(const NativeFileScreen& screen);
void DrawNativeFileScreen(const NativeFileScreen& screen,
                          VS::Menu::Files::State& state);
void DrawNativeFileScreen(const NativeFileScreen& screen,
                          NativeFileTextResources& text);
void DrawNativeFileScreen(const NativeFileScreen& screen,
                          VS::Menu::Files::State& state,
                          NativeFileTextResources& text);

}  // namespace VS::Game::Save
