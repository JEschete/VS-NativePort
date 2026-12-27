#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/SequenceDirectory.hpp"

namespace {
namespace core = VS::Core;
using VS::Content::DecodeSequenceDirectory;
using VS::Content::SequenceSource;
using VS::Content::WriteSequenceDirectory;
using Bytes = std::vector<std::byte>;

void Put(Bytes& bytes, std::size_t at, std::uint32_t value) {
  for (std::size_t i = 0; i < sizeof value; ++i) {
    bytes.at(at + i) = static_cast<std::byte>(value & 0xFF);
    value >>= 8;
  }
}

Bytes Music() {
  Bytes bytes(0xC0, std::byte{0xDA});
  Put(bytes, 0, 0x4F414B41);
  Put(bytes, 4, 0x00980041);
  Put(bytes, 8, 0xABCD0005);
  Put(bytes, 0x14, 0x12345678);
  Put(bytes, 0x20, 0x80000002);
  Put(bytes, 0x24, 0x104);
  Put(bytes, 0x28, 0x808);
  Put(bytes, 0x30, 0x20);
  Put(bytes, 0x34, 0x54);
  Put(bytes, 0x38, 0x10203040);
  Put(bytes, 0x3C, 0x80402010);
  Put(bytes, 0x40, 0x00040004);
  Put(bytes, 0x50, 0x80010000);
  Put(bytes, 0x70, 0x091F0026);
  Put(bytes, 0x74, 0x7F0B037F);
  Put(bytes, 0x78, 0x2E3B2020);
  Put(bytes, 0x7C, 0x750C0770);
  bytes[0x85] = std::byte{};
  Put(bytes, 0x88, 0x26002D69);
  Put(bytes, 0x8C, 0xC1400703);
  Put(bytes, 0x90, 0);
  Put(bytes, 0x94, 0);
  return bytes;
}

Bytes Bank() {
  Bytes bytes(0x3C);
  Put(bytes, 0, 3);
  Put(bytes, 8, 0x10);
  Put(bytes, 12, 0x10);
  Put(bytes, 0x10, 0x4F414B41);
  Put(bytes, 0x14, 2);
  Put(bytes, 0x18, 0x99AA8064);
  Put(bytes, 0x20, 0xFFFFFFF8);
  Put(bytes, 0x24, 4);
  Put(bytes, 0x28, 0xFFFF0000);
  Put(bytes, 0x34, 0x00030001);
  return bytes;
}

void CheckMusicMasks(const core::SequenceMusic& music) {
  CHECK(music.keyed == 0x104);
  CHECK(music.allocated == 0x808);
  CHECK(music.resume_key_on == 0x10203040);
  CHECK(music.push_release == 0x80402010);
}

void CheckKeymaps(const core::SequenceMusic& music) {
  REQUIRE(music.patches.size() == 16);
  CHECK(music.patches[0] == std::vector<core::SequenceZone>{
                                {0x26, 0, 0x1F, {9, 0x7F, 3, 11}, 0x7F},
                                {0x20, 0x20, 0x3B, {0x2E, 0x70, 7, 12}, 0x75}});
  CHECK(music.patches[1].empty());
  CHECK(music.drums ==
        std::vector<core::SequenceDrum>{
            {0x69, 0x2D, {0, 0x26, 3, 7}, 0x40, 0x41, true}, {}});
}

void CheckMusicHeader(const core::SequenceMusic& music) {
  CHECK(music.sequence_id == 0x41);
  CHECK(music.reverb_mode == 5);
  CHECK(music.sample_bank == 0x12345678);
  CheckMusicMasks(music);
}
}  // namespace

TEST_CASE("Music directories retain sparse channels and bounded keymaps",
          "[sequence-directory]") {
  const auto bytes = Music();
  auto program = DecodeSequenceDirectory(bytes, SequenceSource::kMusic);
  if (!program) FAIL(program.error());
  CHECK(program->sounds.empty());
  CHECK(program->events.empty());
  std::vector<std::size_t> channels(32, core::kNoSequenceTarget);
  channels[1] = 0x44;
  channels[31] = 0x46;
  CHECK(program->channels == channels);
  REQUIRE(program->music);
  if (!program->music) return;
  const auto& music = *program->music;
  CheckMusicHeader(music);
  CheckKeymaps(music);
}

TEST_CASE("The music inverse rewrites roots, masks, zones and drum flags",
          "[sequence-directory]") {
  auto expected = Music();
  auto program = DecodeSequenceDirectory(expected, SequenceSource::kMusic);
  if (!program) FAIL(program.error());
  auto bytes = expected;
  Put(bytes, 0x20, 0xFFFFFFFF);
  Put(bytes, 0x40, 0xFFFFFFFF);
  std::fill_n(bytes.begin() + 0x70, 16, std::byte{});
  std::fill_n(bytes.begin() + 0x88, 16, std::byte{0xFF});
  program->channels[1] = core::kNoSequenceTarget;
  program->channels[2] = 0x49;
  REQUIRE(program->music);
  if (!program->music) return;
  auto& music = *program->music;
  music.reverb_mode = 2;
  music.push_release = 7;
  music.patches[0][1].envelope.release_rate = 4;
  music.drums[0].pan = 3;
  music.drums[0].reverb = false;
  Put(expected, 0x20, 0x80000004);
  Put(expected, 0x40, 0x00040009);
  Put(expected, 8, 0xABCD0002);
  Put(expected, 0x3C, 7);
  expected[0x7E] = std::byte{4};
  expected[0x8F] = std::byte{3};
  const auto result =
      WriteSequenceDirectory(bytes, SequenceSource::kMusic, *program);
  if (!result) FAIL(result.error());
  CHECK(bytes == expected);
}

TEST_CASE("Music offsets cannot escape into metadata or file padding",
          "[sequence-directory]") {
  struct Invalid {
    std::size_t at;
    std::uint32_t word;
  };
  const auto invalid =
      GENERATE(Invalid{0, 0}, Invalid{4, 0x01000041}, Invalid{4, 0x00430041},
               Invalid{0x30, 1}, Invalid{0x34, 0x55}, Invalid{0x40, 0x00040002},
               Invalid{0x40, 0x00040010}, Invalid{0x50, 0xFFFF8000},
               Invalid{0x50, 0xFFFF0001}, Invalid{0x84, 0x0300});
  CAPTURE(invalid.at, invalid.word);
  auto bytes = Music();
  Put(bytes, invalid.at, invalid.word);
  CHECK_FALSE(DecodeSequenceDirectory(bytes, SequenceSource::kMusic));
}

TEST_CASE("Patch aliases must agree and drum pan must fit its field",
          "[sequence-directory]") {
  auto bytes = Music();
  Put(bytes, 0x50, 0);
  const auto original = bytes;
  auto program = DecodeSequenceDirectory(bytes, SequenceSource::kMusic);
  if (!program) FAIL(program.error());
  REQUIRE(program->music);
  if (!program->music) return;
  auto& music = *program->music;
  SECTION("aliased patch") { ++music.patches[1][0].instrument; }
  SECTION("out-of-range pan") { music.drums[0].pan = 128; }
  SECTION("premature terminator") {
    music.patches[1][1].envelope.sustain_mode = 0;
  }
  CHECK_FALSE(WriteSequenceDirectory(bytes, SequenceSource::kMusic, *program));
  CHECK(bytes == original);
}

namespace {
void CheckSharedSounds(const core::SequenceProgram& program, std::size_t count,
                       std::size_t origin) {
  REQUIRE(program.sounds.size() == count);
  CHECK_FALSE(program.sounds[0]);
  const auto& first = program.sounds[1];
  REQUIRE(first);
  if (!first) return;
  CHECK(*first == core::SequenceSound{
                      200, true, {{core::kNoSequenceTarget, origin + 1}}});
  const auto& last = program.sounds.back();
  REQUIRE(last);
  if (!last) return;
  CHECK(*last ==
        core::SequenceSound{0, false, {{origin, core::kNoSequenceTarget}}});
}
}  // namespace

TEST_CASE("Both shared layouts count pair halves from the program region",
          "[sequence-directory]") {
  const auto kind =
      GENERATE(SequenceSource::kShared, SequenceSource::kShortShared);
  const std::size_t count = kind == SequenceSource::kShared ? 384 : 128;
  const std::size_t selectors = 16 + count * 4;
  const std::size_t origin = selectors + count * 2;
  Bytes expected(origin + 4);
  Put(expected, 0, 0x4F414B41);
  std::fill_n(expected.begin() + 16, count * 4, std::byte{0xFF});
  Put(expected, 20, 0x0001FFFF);
  Put(expected, selectors, 0x80C80000);
  Put(expected, selectors - 4, 0xFFFF0000);
  auto program = DecodeSequenceDirectory(expected, kind);
  if (!program) FAIL(program.error());
  CheckSharedSounds(*program, count, origin);

  auto bytes = expected;
  Put(bytes, 20, 0xFFFEFFFE);
  Put(bytes, selectors, 0);
  auto& first = program->sounds[1];
  if (!first) return;
  auto& sound = *first;
  sound.sample_bank = 12;
  sound.uses_tags = false;
  sound.pairs[0] = {origin + 2, origin + 3};
  Put(expected, 20, 0x00030002);
  Put(expected, selectors, 0x000C0000);
  const auto result = WriteSequenceDirectory(bytes, kind, *program);
  if (!result) FAIL(result.error());
  CHECK(bytes == expected);
  Put(bytes, 20, 0x0004FFFF);
  CHECK_FALSE(DecodeSequenceDirectory(bytes, kind));
  bytes.resize(origin - 1);
  CHECK_FALSE(DecodeSequenceDirectory(bytes, kind));
}

namespace {
void CheckBankSounds(const core::SequenceProgram& bank) {
  REQUIRE(bank.sounds.size() == 3);
  CHECK_FALSE(bank.sounds[0]);
  REQUIRE(bank.sounds[1]);
  CHECK(bank.sounds[1] == bank.sounds[2]);
  if (!bank.sounds[1]) return;
  CHECK(*bank.sounds[1] ==
        core::SequenceSound{
            100, true, {{0x2C, core::kNoSequenceTarget}, {0x39, 0x3B}}});
}

void CheckStandaloneEffect(Bytes& bytes) {
  auto blob = std::span(bytes).subspan(0x10);
  auto effect = DecodeSequenceDirectory(blob, SequenceSource::kEffect);
  if (!effect) FAIL(effect.error());
  REQUIRE(effect->sounds.size() == 1);
  auto& slot = effect->sounds[0];
  REQUIRE(slot);
  if (!slot) return;
  auto& sound = *slot;
  CHECK(sound ==
        core::SequenceSound{
            100, true, {{0x1C, core::kNoSequenceTarget}, {0x29, 0x2B}}});
  auto expected = bytes;
  Put(bytes, 0x28, 0xFFFEFFFE);
  Put(bytes, 0x34, 0xFFFEFFFE);
  Put(bytes, 0x18, 0x99AAFFFF);
  sound.pairs[0] = {core::kNoSequenceTarget, 0x2B};
  sound.sample_bank = 200;
  sound.uses_tags = false;
  Put(expected, 0x28, 0x000FFFFF);
  Put(expected, 0x18, 0x99AA00C8);
  const auto result =
      WriteSequenceDirectory(blob, SequenceSource::kEffect, *effect);
  if (!result) FAIL(result.error());
  CHECK(bytes == expected);
}

void EditAliasedSounds(core::SequenceSound& first,
                       core::SequenceSound& second) {
  SECTION("aliased selectors") { first.uses_tags = false; }
  SECTION("aliased roots") { ++second.pairs[1].first; }
  SECTION("bank overlaps tag") { first.sample_bank = 0x8000; }
  SECTION("program before origin") { first.pairs[0].first = 0x2B; }
}

void CheckInvalidBankEdit(Bytes& bytes) {
  const auto original = bytes;
  auto program = DecodeSequenceDirectory(bytes, SequenceSource::kBank);
  if (!program) FAIL(program.error());
  REQUIRE(program->sounds.size() == 3);
  auto& first = program->sounds[1];
  auto& second = program->sounds[2];
  REQUIRE(first);
  REQUIRE(second);
  if (!first || !second) return;
  EditAliasedSounds(*first, *second);
  CHECK_FALSE(WriteSequenceDirectory(bytes, SequenceSource::kBank, *program));
  CHECK(bytes == original);
}
}  // namespace

TEST_CASE("Bank offsets retain aliases and single effects have their own base",
          "[sequence-directory]") {
  auto bytes = Bank();
  auto bank = DecodeSequenceDirectory(bytes, SequenceSource::kBank);
  if (!bank) FAIL(bank.error());
  CheckBankSounds(*bank);
  CheckStandaloneEffect(bytes);
  const auto result =
      WriteSequenceDirectory(bytes, SequenceSource::kBank, *bank);
  if (!result) FAIL(result.error());
  CHECK(bytes == Bank());
}

TEST_CASE("Effect directories refuse corrupt layouts and conflicting aliases",
          "[sequence-directory]") {
  auto bytes = Bank();
  SECTION("an entry cannot overlap the offset table") {
    Put(bytes, 0x20, 0xFFFFFFF4);
    CHECK_FALSE(DecodeSequenceDirectory(bytes, SequenceSource::kBank));
    CHECK_FALSE(DecodeSequenceDirectory(std::span(bytes).subspan(0x10),
                                        SequenceSource::kEffect));
    return;
  }
  SECTION("out-of-range signed entry") {
    Put(bytes, 0x20, 0x7FFFFFFF);
    CHECK_FALSE(DecodeSequenceDirectory(std::span(bytes).subspan(0x10),
                                        SequenceSource::kEffect));
    return;
  }
  SECTION("a root cannot point into a different pair") {
    Put(bytes, 0x28, 0xFFFF0008);
    CHECK_FALSE(DecodeSequenceDirectory(bytes, SequenceSource::kBank));
    return;
  }
  SECTION("invalid edit") { CheckInvalidBankEdit(bytes); }
}
