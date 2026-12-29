#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Extract/AnimationSetNaming.hpp"
#include "Extract/RoomNaming.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace extract = VS::Extract;
using VS::test_support::ErrorOf;
using VS::test_support::Required;

using Bytes = std::vector<std::byte>;

Bytes Code(std::initializer_list<unsigned> values) {
  Bytes code;
  for (const unsigned value : values) code.push_back(std::byte(value));
  return code;
}

// Every opcode one byte long but 0x10 (2), 0x3A (4), 0xF7 (3) and 0x20 (none).
std::vector<std::uint8_t> Lengths() {
  std::vector<std::uint8_t> lengths(extract::kScriptOpcodeCount, 1);
  lengths[0x10] = 2;
  lengths[0x20] = 0;
  lengths[0x3A] = 4;
  lengths[0xF7] = 3;
  return lengths;
}

TEST_CASE("Script scans find set loads and event chains",
          "[content-models][esq][animation-set-naming]") {
  const auto lengths = Lengths();
  const Bytes code = Code({
      0x10, 0x3A,              // an operand that looks like a load
      0x3A, 0x10, 0x00, 0x00,  // mode 0: set 0x10
      0x3A, 0x5A, 0x01, 0x07,  // mode 1, other selector bits set: set 0x15A
      0x3A, 0x07, 0x00, 0x08,  // mode 2: effect textures alone
      0x3A, 0x08, 0x00, 0x0C,  // mode 3
      0xF7, 0x2C, 0x01,        // event 300
      0xF7, 0xFF, 0xFF,        // event -1: none
      0x00,
  });
  CHECK(Required(extract::ScanScriptSetRequests(code, lengths, "script")) ==
        extract::ScriptSetRequests{.sets = {0x10, 0x15A}, .events = {300}});
  CHECK(ErrorOf(extract::ScanScriptSetRequests(Code({0x00, 0x20}), lengths,
                                               "MAP/MAP009.MPD")) ==
        "MAP/MAP009.MPD: opcode 0x20 at byte 1 has no instruction length");
  CHECK(ErrorOf(extract::ScanScriptSetRequests(Code({0x10, 0x00, 0x3A, 0x01}),
                                               lengths, "script")) ==
        "script: the 4-byte instruction 0x3A at byte 2 runs past the 4-byte "
        "script");
  const std::array<std::uint8_t, 10> few{};
  CHECK(ErrorOf(extract::ScanScriptSetRequests(code, few, "script")) ==
        "script: 10 instruction lengths, not 256");
}

TEST_CASE("Direct script loads name sets without a titled area",
          "[content-models][esq][animation-set-naming]") {
  const std::array<std::string, 3> sets{"OBJ/E006.ESQ", "OBJ/E047.ESQ",
                                        "OBJ/E048.ESQ"};
  const std::map<std::uint32_t, std::string> files{
      {6, sets[0]}, {71, sets[1]}, {72, sets[2]}};
  const std::array rooms{
      extract::RoomScripts{.room = "MAP/MAP138.MPD",
                           .requests = {.sets = {71}, .events = {}},
                           .events = {}}};
  const extract::RoomIdentities identities{
      {"MAP/MAP138.MPD", {.id = "room.untitled-138", .display_name = ""}}};
  const std::map<std::uint32_t, extract::ScriptSetRequests> events{
      {4, {.sets = {6}, .events = {}}}, {511, {.sets = {72}, .events = {}}}};
  const auto named = Required(
      extract::NameAnimationSets(sets, files, rooms, events, identities));
  CHECK(named.at(sets[0]).id == "animation-set.scene-manor-standoff");
  CHECK(named.at(sets[1]).id ==
        "animation-set.scene-secondary-residence-one-week-later");
  CHECK(named.at(sets[2]).id == "animation-set.untitled-072");
  CHECK(Required(extract::SceneSetAliases(sets[1], named.at(sets[1]).id,
                                          "animation-set.obj.e047")) ==
        std::vector<std::string>{"animation-set.obj.e047",
                                 "animation-set.untitled-071"});
}

TEST_CASE("Shared sets take the first named room that loads them",
          "[content-models][esq][animation-set-naming]") {
  const std::vector<std::string> sets{
      "OBJ/SAMPLE.ESQ", "OBJ/E05A.ESQ", "OBJ/E020.ESQ", "OBJ/E013.ESQ",
      "OBJ/E012.ESQ",   "OBJ/E011.ESQ", "OBJ/E010.ESQ"};
  const std::map<std::uint32_t, std::string> set_files{{0x10, "OBJ/E010.ESQ"},
                                                       {0x11, "OBJ/E011.ESQ"},
                                                       {0x12, "OBJ/E012.ESQ"},
                                                       {0x13, "OBJ/E013.ESQ"},
                                                       {0x20, "OBJ/E020.ESQ"}};
  // Out of path order: MAP000 is unnamed, MAP004 has no name at all, MAP001
  // reaches set 0x12 through event 5's chain to event 6.
  const std::vector<extract::RoomScripts> rooms{
      {.room = "MAP/MAP003.MPD",
       .requests = {.sets = {0x11, 0x13}, .events = {}},
       .events = {}},
      {.room = "MAP/MAP002.MPD",
       .requests = {.sets = {0x11}, .events = {}},
       .events = {}},
      {.room = "MAP/MAP004.MPD",
       .requests = {.sets = {0x20}, .events = {}},
       .events = {}},
      {.room = "MAP/MAP001.MPD",
       .requests = {.sets = {0x10, 0x99}, .events = {}},
       .events = {5}},
      {.room = "MAP/MAP000.MPD",
       .requests = {.sets = {0x11}, .events = {}},
       .events = {}}};
  const std::map<std::uint32_t, extract::ScriptSetRequests> events{
      {5, {.sets = {}, .events = {6}}}, {6, {.sets = {0x12}, .events = {5}}}};
  const extract::RoomIdentities room_names{
      {"MAP/MAP000.MPD", {.id = "room.untitled-000", .display_name = ""}},
      {"MAP/MAP001.MPD",
       {.id = "room.entrance-to-darkness",
        .display_name = "Entrance to Darkness"}},
      {"MAP/MAP002.MPD",
       {.id = "room.wine-cellar", .display_name = "Wine Cellar"}},
      {"MAP/MAP003.MPD",
       {.id = "room.the-gallows", .display_name = "The Gallows"}}};
  const extract::AnimationSetIdentities expected{
      {"OBJ/E010.ESQ",
       {.id = "animation-set.entrance-to-darkness",
        .display_name = "Entrance to Darkness"}},
      {"OBJ/E011.ESQ",
       {.id = "animation-set.wine-cellar", .display_name = "Wine Cellar"}},
      {"OBJ/E012.ESQ",
       {.id = "animation-set.entrance-to-darkness-2",
        .display_name = "Entrance to Darkness"}},
      {"OBJ/E013.ESQ",
       {.id = "animation-set.the-gallows", .display_name = "The Gallows"}},
      {"OBJ/E020.ESQ",
       {.id = "animation-set.untitled-032", .display_name = ""}},
      {"OBJ/E05A.ESQ",
       {.id = "animation-set.untitled-090", .display_name = ""}},
      {"OBJ/SAMPLE.ESQ",
       {.id = "animation-set.untitled-sample", .display_name = ""}}};
  CHECK(Required(extract::NameAnimationSets(sets, set_files, rooms, events,
                                            room_names)) == expected);
  CHECK(extract::AnimationSetFileName("animation-set.entrance-to-darkness") ==
        "entrance-to-darkness.json");

  const std::vector<std::string> twice{"OBJ/E010.ESQ", "OBJ/E010.ESQ"};
  CHECK(ErrorOf(extract::NameAnimationSets(twice, {}, {}, {}, {})) ==
        "OBJ/E010.ESQ is listed twice");
  const std::vector<std::string> model{"OBJ/E010.SHP"};
  CHECK(ErrorOf(extract::NameAnimationSets(model, {}, {}, {}, {})) ==
        "'OBJ/E010.SHP' is not an ESQ animation set");
}

}  // namespace
