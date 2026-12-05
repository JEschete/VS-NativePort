#include "Content/RoomGameplay.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/MpdFile.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomReferences.hpp"

namespace VS::Content {
namespace {

using room_gameplay::Bytes;
using room_gameplay::ByteSpan;
using Sections = std::array<Bytes, kRoomGameplaySections>;

constexpr std::array<std::string_view, kRoomGameplaySections> kSectionNames{
    "doors",        "environment", "minimap_scene", "tiled_background",
    "containers",   "sound_data",  "triggers",      "entry_script",
    "door_scripts", "placements",  "loot",
};

// The room sections this family writes, in RoomGameplaySection order.
constexpr std::array<MpdRoomSection, 6> kRoomSections{
    MpdRoomSection::kDoors,        MpdRoomSection::kEnvironment,
    MpdRoomSection::kMinimapScene, MpdRoomSection::kTiledBackground,
    MpdRoomSection::kContainers,   MpdRoomSection::kSoundData,
};

constexpr std::size_t At(RoomGameplaySection section) {
  return static_cast<std::size_t>(section);
}
// The file sections follow the room sections.
static_assert(At(RoomGameplaySection::kTriggers) == kRoomSections.size());

constexpr std::size_t kHexDigitBits = 4;
constexpr std::uint8_t kHexDigitMask = 0xF;
constexpr std::string_view kHexDigits = "0123456789abcdef";

std::array<ByteSpan, kRoomGameplaySections> SectionsOf(const MpdFile& file) {
  std::array<ByteSpan, kRoomGameplaySections> sections{};
  for (std::size_t index = 0; index < kRoomSections.size(); ++index) {
    sections.at(index) = MpdSection(file, kRoomSections.at(index));
  }
  using enum RoomGameplaySection;
  sections.at(At(kTriggers)) = file.triggers;
  sections.at(At(kEntryScript)) = file.entry_script;
  sections.at(At(kDoorScripts)) = file.door_scripts;
  sections.at(At(kPlacements)) = file.placements;
  sections.at(At(kLoot)) = file.loot;
  return sections;
}

std::expected<void, std::string> DecodeRoomSections(
    const std::array<ByteSpan, kRoomGameplaySections>& sections,
    std::span<const RoomBackgroundId> backgrounds, RoomGameplay& records) {
  using enum RoomGameplaySection;
  auto doors = room_gameplay::DecodeDoors(sections[At(kDoors)]);
  if (!doors) return std::unexpected(doors.error());
  records.doors = std::move(*doors);
  auto environment =
      room_gameplay::DecodeEnvironment(sections[At(kEnvironment)]);
  if (!environment) return std::unexpected(environment.error());
  records.environment = std::move(*environment);
  auto minimap = room_gameplay::DecodeMinimap(sections[At(kMinimapScene)]);
  if (!minimap) return std::unexpected(minimap.error());
  records.minimap = std::move(*minimap);
  auto background = room_gameplay::DecodeTiledBackground(
      sections[At(kTiledBackground)], backgrounds);
  if (!background) return std::unexpected(background.error());
  records.tiled_background = std::move(*background);
  auto containers = room_gameplay::DecodeContainers(sections[At(kContainers)]);
  if (!containers) return std::unexpected(containers.error());
  records.containers = std::move(*containers);
  auto sound = room_gameplay::DecodeSoundEffects(sections[At(kSoundData)]);
  if (!sound) return std::unexpected(sound.error());
  records.sound_effects = std::move(*sound);
  return {};
}

std::expected<void, std::string> DecodeFileSections(
    const std::array<ByteSpan, kRoomGameplaySections>& sections,
    RoomGameplay& records) {
  using enum RoomGameplaySection;
  auto triggers = room_gameplay::DecodeTriggers(sections[At(kTriggers)]);
  if (!triggers) return std::unexpected(triggers.error());
  records.triggers = std::move(*triggers);
  auto entry = room_gameplay::DecodeEntryScript(sections[At(kEntryScript)]);
  if (!entry) return std::unexpected(entry.error());
  records.entry_script = std::move(*entry);
  auto doors = room_gameplay::DecodeDoorScripts(sections[At(kDoorScripts)]);
  if (!doors) return std::unexpected(doors.error());
  records.door_scripts = std::move(*doors);
  auto placements = room_gameplay::DecodePlacements(sections[At(kPlacements)]);
  if (!placements) return std::unexpected(placements.error());
  records.placements = std::move(*placements);
  auto loot = room_gameplay::DecodeLoot(sections[At(kLoot)]);
  if (!loot) return std::unexpected(loot.error());
  records.loot = std::move(*loot);
  return {};
}

// Keeps the first error of a run of encodings.
class SectionWriter {
 public:
  void Put(RoomGameplaySection section,
           std::expected<Bytes, std::string> bytes) {
    if (!error_.empty()) return;
    if (!bytes) {
      error_ = std::move(bytes.error());
      return;
    }
    sections_.at(At(section)) = std::move(*bytes);
  }
  [[nodiscard]] std::expected<Sections, std::string> Take() {
    if (!error_.empty()) return std::unexpected(std::move(error_));
    return std::move(sections_);
  }

 private:
  Sections sections_{};
  std::string error_;
};

std::expected<Sections, std::string> CanonicalSections(
    const RoomGameplay& records,
    std::span<const RoomBackgroundId> backgrounds) {
  using enum RoomGameplaySection;
  SectionWriter writer;
  writer.Put(kDoors, room_gameplay::EncodeDoors(records.doors));
  writer.Put(kEnvironment,
             room_gameplay::EncodeEnvironment(records.environment));
  writer.Put(kMinimapScene, room_gameplay::EncodeMinimap(records.minimap));
  writer.Put(kTiledBackground, room_gameplay::EncodeTiledBackground(
                                   records.tiled_background, backgrounds));
  writer.Put(kContainers, room_gameplay::EncodeContainers(records.containers));
  writer.Put(kSoundData,
             room_gameplay::EncodeSoundEffects(records.sound_effects));
  writer.Put(kTriggers, room_gameplay::EncodeTriggers(records.triggers));
  writer.Put(kEntryScript,
             room_gameplay::EncodeEntryScript(records.entry_script));
  writer.Put(kDoorScripts,
             room_gameplay::EncodeDoorScripts(records.door_scripts));
  writer.Put(kPlacements, room_gameplay::EncodePlacements(records.placements));
  writer.Put(kLoot, room_gameplay::EncodeLoot(records.loot));
  return writer.Take();
}

// How `original` differs from `canonical`; nothing when they are equal.
std::expected<std::optional<RoomGameplaySectionImport>, std::string>
SectionImportOf(RoomGameplaySection section, ByteSpan original,
                std::span<const std::byte> canonical) {
  if (canonical.size() > original.size()) {
    return std::unexpected(std::format(
        "{}: {} bytes are shorter than the {} bytes its records "
        "encode to",
        RoomGameplaySectionName(section), original.size(), canonical.size()));
  }
  RoomGameplaySectionImport import{
      .section = section,
      .bytes = static_cast<std::uint32_t>(original.size()),
      .patches = {}};
  for (std::size_t at = 0; at < original.size(); ++at) {
    const std::byte written =
        at < canonical.size() ? canonical[at] : std::byte{0};
    if (written != original[at]) {
      import.patches.push_back(
          {.offset = static_cast<std::uint32_t>(at),
           .bits = std::to_integer<std::uint8_t>(written ^ original[at])});
    }
  }
  if (original.size() == canonical.size() && import.patches.empty()) {
    return std::nullopt;
  }
  return import;
}

std::expected<void, std::string> ApplyImport(
    const RoomGameplaySectionImport& import, Bytes& bytes) {
  const std::string_view name = RoomGameplaySectionName(import.section);
  if (import.bytes < bytes.size()) {
    return std::unexpected(
        std::format("{}: the import holds {} bytes; the records encode to {}",
                    name, import.bytes, bytes.size()));
  }
  bytes.resize(import.bytes);
  for (const RoomGameplayPatch& patch : import.patches) {
    if (patch.offset >= bytes.size()) {
      return std::unexpected(
          std::format("{}: an import patch at {} is past its {} bytes", name,
                      patch.offset, bytes.size()));
    }
    bytes[patch.offset] ^= std::byte{patch.bits};
  }
  return {};
}

std::expected<void, std::string> ApplyImports(const RoomGameplayImport& import,
                                              Sections& sections) {
  std::size_t previous = 0;
  for (std::size_t index = 0; index < import.sections.size(); ++index) {
    const RoomGameplaySectionImport& section = import.sections[index];
    const auto at = static_cast<std::size_t>(section.section);
    if (at >= kRoomGameplaySections || (index > 0 && at <= previous)) {
      return std::unexpected(
          std::format("import section {} is out of order or repeated", index));
    }
    previous = at;
    if (auto applied = ApplyImport(section, sections.at(at)); !applied) {
      return applied;
    }
  }
  return {};
}

void WriteSections(Sections& sections, MpdFile& file) {
  const bool any_room =
      std::ranges::any_of(std::span(sections).first(kRoomSections.size()),
                          [](const Bytes& bytes) { return !bytes.empty(); });
  if (any_room && !file.room) file.room.emplace();
  if (file.room) {
    for (std::size_t index = 0; index < kRoomSections.size(); ++index) {
      file.room->at(static_cast<std::size_t>(kRoomSections.at(index))) =
          std::move(sections.at(index));
    }
  }
  using enum RoomGameplaySection;
  file.triggers = std::move(sections.at(At(kTriggers)));
  file.entry_script = std::move(sections.at(At(kEntryScript)));
  file.door_scripts = std::move(sections.at(At(kDoorScripts)));
  file.placements = std::move(sections.at(At(kPlacements)));
  file.loot = std::move(sections.at(At(kLoot)));
}

}  // namespace

namespace room_gameplay {

std::expected<void, std::string> CheckFits(std::string_view where,
                                           std::string_view field,
                                           std::int64_t value,
                                           std::int64_t minimum,
                                           std::int64_t maximum) {
  if (value < minimum || value > maximum) {
    return std::unexpected(std::format("{}: {} {} is outside {} to {}", where,
                                       field, value, minimum, maximum));
  }
  return {};
}

std::string HexOf(std::span<const std::byte> bytes) {
  std::string text;
  text.reserve(bytes.size() * 2);
  for (const std::byte byte : bytes) {
    const auto value = std::to_integer<std::uint8_t>(byte);
    text.push_back(kHexDigits[value >> kHexDigitBits]);
    text.push_back(kHexDigits[value & kHexDigitMask]);
  }
  return text;
}

std::optional<std::vector<std::byte>> BytesOfHex(std::string_view text) {
  if (text.size() % 2 != 0) return std::nullopt;
  std::vector<std::byte> bytes;
  bytes.reserve(text.size() / 2);
  for (std::size_t at = 0; at < text.size(); at += 2) {
    const std::size_t high = kHexDigits.find(text[at]);
    const std::size_t low = kHexDigits.find(text[at + 1]);
    if (high == std::string_view::npos || low == std::string_view::npos) {
      return std::nullopt;
    }
    bytes.push_back(static_cast<std::byte>((high << kHexDigitBits) | low));
  }
  return bytes;
}

}  // namespace room_gameplay

std::string_view RoomGameplaySectionName(RoomGameplaySection section) {
  const auto index = static_cast<std::size_t>(section);
  return index < kSectionNames.size() ? kSectionNames.at(index) : "unknown";
}

std::expected<RoomGameplayDecoded, std::string> DecodeRoomGameplay(
    const MpdFile& file, std::span<const RoomBackgroundId> backgrounds) {
  const auto sections = SectionsOf(file);
  RoomGameplayDecoded decoded;
  if (auto room = DecodeRoomSections(sections, backgrounds, decoded.records);
      !room) {
    return std::unexpected(room.error());
  }
  if (auto rest = DecodeFileSections(sections, decoded.records); !rest) {
    return std::unexpected(rest.error());
  }
  if (auto valid = ValidateRoomGameplay(decoded.records); !valid) {
    return std::unexpected(valid.error());
  }
  auto canonical = CanonicalSections(decoded.records, backgrounds);
  if (!canonical) return std::unexpected(canonical.error());
  for (std::size_t index = 0; index < kRoomGameplaySections; ++index) {
    auto import = SectionImportOf(static_cast<RoomGameplaySection>(index),
                                  sections.at(index), canonical->at(index));
    if (!import) return std::unexpected(import.error());
    if (*import) decoded.import.sections.push_back(std::move(**import));
  }
  return decoded;
}

std::expected<void, std::string> EncodeRoomGameplay(
    const RoomGameplay& records, const RoomGameplayImport* import,
    MpdFile& file, std::span<const RoomBackgroundId> backgrounds) {
  if (auto valid = ValidateRoomGameplay(records); !valid) {
    return valid;
  }
  auto sections = CanonicalSections(records, backgrounds);
  if (!sections) return std::unexpected(sections.error());
  if (import != nullptr) {
    if (auto applied = ApplyImports(*import, *sections); !applied) {
      return applied;
    }
  }
  WriteSections(*sections, file);
  return {};
}

}  // namespace VS::Content
