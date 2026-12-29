#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/DataStore.hpp"
#include "Extract/RoomNaming.hpp"

// Semantic shared animation set ids (#206, plan D26): each OBJ\E*.ESQ set is
// named animation-set.<slug> after the first room, in room file path order,
// that loads it and that an area map names (RoomNaming.hpp), as
// animation-set.entrance-to-darkness for OBJ/E010.ESQ. A room loads a set when
// its entry or door scripts, or an EVENT\*.EVT script one of its triggers runs
// or such a script chains to (opcode 0xF7), load it with opcode 0x3A
// (ScriptLoadObjectModel) in a set-loading mode. Without a named room, a
// direct event or scene-only room load supplies a scene role. A set without
// a known producer uses untitled-<nnn>, its stem's hexadecimal number in
// decimal (the number the game requests it by: OBJ/E05A.ESQ -> untitled-090). A
// repeated id takes the next free -2, -3 suffix in set path order. The id the
// disc file suggests (animation-set.obj.e001) stays a compatibility alias in
// manifest.json. The ids follow from the extracted disc files alone, so every
// converter that names sets (esq-json, the request table) agrees on them.
namespace VS::Extract {

inline constexpr std::string_view kAnimationSetIdPrefix = "animation-set.";

// BATTLE.PRG's script instruction lengths, in bytes with the opcode, by
// opcode (the lengths Content/EventOpcodeCatalog.hpp records).
inline constexpr std::size_t kScriptLengthsAt = 0x81430;
inline constexpr std::size_t kScriptOpcodeCount = 256;

// What one script's code requests.
struct ScriptSetRequests {
  // The set numbers its 0x3A instructions load a set for.
  std::vector<std::uint32_t> sets;
  // The event files its 0xF7 instructions chain to.
  std::vector<std::uint32_t> events;
  bool operator==(const ScriptSetRequests&) const = default;
};

// Walks `code` one instruction at a time by `lengths` (kScriptOpcodeCount
// entries). An opcode of no length and an instruction that runs past the code
// are refused; errors name `where`.
[[nodiscard]] std::expected<ScriptSetRequests, std::string>
ScanScriptSetRequests(std::span<const std::byte> code,
                      std::span<const std::uint8_t> lengths,
                      std::string_view where);

// A room file's scripts: what its entry and door scripts request, and the
// event files its triggers run.
struct RoomScripts {
  std::string room;  // MAP/MAP009.MPD
  ScriptSetRequests requests;
  std::vector<std::uint32_t> events;
};

// A set's id (animation-set.entrance-to-darkness) and the room name it came
// from (Entrance to Darkness; empty when untitled), by set file path.
using AnimationSetIdentity = PathIdentity;
using AnimationSetIdentities = PathIdentities;

// Names every set in `sets` (disc paths). `set_files` gives the set each set
// number loads; a number it does not hold loads none. `events` holds the
// requests of each event file by number.
[[nodiscard]] std::expected<AnimationSetIdentities, std::string>
NameAnimationSets(std::span<const std::string> sets,
                  const std::map<std::uint32_t, std::string>& set_files,
                  std::span<const RoomScripts> rooms,
                  const std::map<std::uint32_t, ScriptSetRequests>& events,
                  const RoomIdentities& room_names);

// NameAnimationSets over the extracted files: every raw .ESQ, BATTLE.PRG's set
// tables and instruction lengths, every raw .MPD and EVENT/*.EVT (an event
// file of zero bytes holds no script), and the room names. Without BATTLE.PRG
// every set is untitled.
[[nodiscard]] std::expected<AnimationSetIdentities, std::string>
ReadAnimationSetIdentities(const std::filesystem::path& root,
                           std::span<const Content::DataStore::Entry> entries);

// Move earlier untitled sets, paired regions and their references together.
[[nodiscard]] std::expected<std::size_t, std::string> UpgradeSceneSetIds(
    const std::filesystem::path& root);

// Keep both previous identities on fresh and repeated set/sheet conversions.
[[nodiscard]] std::expected<std::string, std::string> PreviousSetSlug(
    std::string_view set_path);

[[nodiscard]] std::expected<std::vector<std::string>, std::string>
SceneSetAliases(std::string_view set_path, std::string_view id,
                std::string legacy);

// The file a set with id `id` converts to, under models/animation-sets/
// (animation-set.entrance-to-darkness -> entrance-to-darkness.json).
[[nodiscard]] std::string AnimationSetFileName(std::string_view id);

}  // namespace VS::Extract
