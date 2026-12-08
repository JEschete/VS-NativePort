#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ModelSoundSource.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ZudFile.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace content = VS::Content;
namespace support = VS::test_support;
using Bytes = std::vector<std::byte>;

void PutWord(Bytes& bytes, std::size_t at, std::uint32_t value) {
  for (std::size_t part = 0; part < sizeof value; ++part) {
    bytes.at(at + part) = static_cast<std::byte>((value >> (part * 8)) & 0xFF);
  }
}

Bytes SoundSource() {
  Bytes bytes(0x90);
  PutWord(bytes, 0, 4);
  PutWord(bytes, 8, 0x20);
  PutWord(bytes, 12, 0x60);
  PutWord(bytes, 16, 0x20);
  PutWord(bytes, 0x20, 0x4F414B41);
  PutWord(bytes, 0x24, 2);
  PutWord(bytes, 0x28, 200);
  PutWord(bytes, 0x30, 0);
  PutWord(bytes, 0x34, 8);
  PutWord(bytes, 0x40, 0x00020000);
  PutWord(bytes, 0x48, 0x0000FFFF);
  PutWord(bytes, 0x60, 0x4F414B41);
  PutWord(bytes, 0x64, 1);
  PutWord(bytes, 0x70, static_cast<std::uint32_t>(-4));
  PutWord(bytes, 0x7C, 0xFFFF0004);
  return bytes;
}

struct CorpusCounts {
  std::size_t bodies = 0;
  std::size_t empty_slots = 0;
  std::size_t effects = 0;
  std::size_t pairs = 0;
  std::size_t programs = 0;
};

void CountBody(std::span<const std::byte> bytes,
               const std::filesystem::path& models, CorpusCounts& counts) {
  const auto texture = support::Required(content::PeekShpTexture(bytes));
  std::optional<bool> colored;
  if (texture.lender) {
    colored = support::LenderColored(models, *texture.lender);
  }
  const auto model = support::Required(content::DecodeShp(bytes, colored));
  const auto bank =
      support::Required(content::ReadModelSoundBankSource(model.sound));
  ++counts.bodies;
  for (const auto slot : bank.slots) {
    if (!slot) {
      ++counts.empty_slots;
      continue;
    }
    ++counts.effects;
    const auto& effect = bank.effects.at(*slot);
    counts.pairs += effect.pairs.size();
    for (const auto& pair : effect.pairs) {
      counts.programs += pair.first_program.has_value();
      counts.programs += pair.second_program.has_value();
    }
  }
}
}  // namespace

TEST_CASE("Model sound sources preserve sparse slots and source aliases",
          "[content-models][model-sound-source]") {
  const auto bank =
      support::Required(content::ReadModelSoundBankSource(SoundSource()));
  using Slots = std::vector<std::optional<std::size_t>>;
  CHECK(bank.slots == Slots{std::nullopt, 0, 1, 0});
  REQUIRE(bank.effects.size() == 2);
  CHECK(bank.effects[0] ==
        content::ModelSoundEffectSource{
            .header_offset = 0x20,
            .sample_bank_selector = 200,
            .pairs = {{0x40, 0x44, 0x46}, {0x48, std::nullopt, 0x4C}}});
  CHECK(bank.effects[1] ==
        content::ModelSoundEffectSource{.header_offset = 0x60,
                                        .sample_bank_selector = 0,
                                        .pairs = {{0x7C, 0x84, std::nullopt}}});
}

TEST_CASE("Model sound programs may cross the next effect header",
          "[content-models][model-sound-source]") {
  auto bytes = SoundSource();
  PutWord(bytes, 0x40, 0xFFFF0040);
  const auto bank = support::Required(content::ReadModelSoundBankSource(bytes));
  CHECK(bank.effects.at(0).pairs.at(0) ==
        content::ModelSoundPairSource{0x40, 0x84, std::nullopt});
}

TEST_CASE("Model sound pairs retain two absent programs",
          "[content-models][model-sound-source]") {
  auto bytes = SoundSource();
  PutWord(bytes, 0x7C, 0xFFFFFFFF);
  const auto bank = support::Required(content::ReadModelSoundBankSource(bytes));
  CHECK(bank.effects.at(1).pairs.at(0) ==
        content::ModelSoundPairSource{0x7C, std::nullopt, std::nullopt});
}

TEST_CASE("Model sound source decoding accepts empty sections and sparse banks",
          "[content-models][model-sound-source]") {
  CHECK(support::Required(content::ReadModelSoundBankSource({})).slots.empty());
  CHECK(support::Required(content::ReadModelSoundBankSource(Bytes(4)))
            .slots.empty());
  Bytes bytes(8);
  PutWord(bytes, 0, 1);
  const auto bank = support::Required(content::ReadModelSoundBankSource(bytes));
  CHECK(bank.slots == std::vector<std::optional<std::size_t>>{std::nullopt});
  CHECK(bank.effects.empty());
}

TEST_CASE(
    "Model sound source decoding rejects malformed ranges before publication",
    "[content-models][model-sound-source]") {
  struct InvalidWord {
    std::size_t at;
    std::uint32_t value;
    const char* error;
  };
  const auto invalid =
      GENERATE(InvalidWord{0, 0xFFFFFFFF, "slot offset table"},
               InvalidWord{8, 0xFFFFFFFF, "effect offset precedes"},
               InvalidWord{8, 4, "effect offset precedes"},
               InvalidWord{8, 0x90, "effect header is truncated"},
               InvalidWord{0x60, 0, "AKAO magic"},
               InvalidWord{0x64, 0, "pair offset table"},
               InvalidWord{0x64, 0xFFFFFFFF, "pair offset table"},
               InvalidWord{0x64, 0x1000, "pair offset table"},
               InvalidWord{0x70, 0xFFFFFFDF, "pair entry lies outside"},
               InvalidWord{0x70, 0x7FFFFFFF, "pair entry lies outside"},
               InvalidWord{0x70, 0xF, "pair entry is truncated"},
               InvalidWord{0x7C, 0xFFFF0010, "program start lies outside"});
  CAPTURE(invalid.at, invalid.value);
  auto bytes = SoundSource();
  PutWord(bytes, invalid.at, invalid.value);
  const auto bank = content::ReadModelSoundBankSource(bytes);
  REQUIRE_FALSE(bank.has_value());
  CHECK(bank.error().find(invalid.error) != std::string::npos);
}

TEST_CASE("Model sound source decoding refuses partial bank headers",
          "[content-models][model-sound-source]") {
  const auto size = GENERATE(std::size_t{1}, std::size_t{2}, std::size_t{3});
  const auto bank = content::ReadModelSoundBankSource(Bytes(size));
  REQUIRE_FALSE(bank.has_value());
  CHECK(bank.error() == "model sound byte 0x0: bank header is truncated");
}

TEST_CASE("Model sound source decoding covers every extracted SHP and ZUD body",
          "[content-models][model-sound-source][extract]") {
  const auto models = support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CorpusCounts counts;
  for (const auto& entry : std::filesystem::directory_iterator(*models)) {
    if (entry.path().extension() != ".SHP") continue;
    CAPTURE(entry.path().filename().string());
    CountBody(support::ReadModel(entry.path()), *models, counts);
  }
  for (const auto& entry :
       std::filesystem::directory_iterator(models->parent_path() / "MAP")) {
    if (entry.path().extension() != ".ZUD") continue;
    CAPTURE(entry.path().filename().string());
    const auto zud = support::Required(
        content::DecodeZudFile(support::ReadModel(entry.path())));
    CountBody(zud.Section(content::ZudSection::kBody), *models, counts);
  }
  CHECK(counts.bodies == 657);
  CHECK(counts.empty_slots == 965);
  CHECK(counts.effects == 25770);
  CHECK(counts.pairs == 26130);
  CHECK(counts.programs == 52260);
}
