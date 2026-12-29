#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/RoomGameplay.hpp"

// The section codecs behind RoomGameplay.hpp. Each Decode* is strict about
// the values the runtime reads and ignores the bytes it does not; each
// Encode* writes the canonical encoding (unread bytes zero, unless the corpus
// convention says otherwise) and refuses values the MPD fields cannot hold.
namespace VS::Content::room_gameplay {

using Bytes = std::vector<std::byte>;
using ByteSpan = std::span<const std::byte>;

// The values each section's runtime records hold: the field widths, slot
// counts and sizes past which the game would wrap a value or drop a record.
// ValidateRoomGameplay calls them, and so does each section encoder; the
// MPD's own limits past them (record counts, table offsets, selector bits)
// are the encoders' alone.
// Doors, the environment and the containers.
[[nodiscard]] std::expected<void, std::string> CheckRecordDomains(
    const RoomGameplay& records);
// The minimap scene and the sound effects.
[[nodiscard]] std::expected<void, std::string> CheckMinimapDomains(
    const RoomGameplay& records);
// The trigger targets and the entry and door script sizes.
[[nodiscard]] std::expected<void, std::string> CheckEventDomains(
    const RoomGameplay& records);
[[nodiscard]] std::expected<void, std::string> CheckPlacementDomains(
    std::span<const RoomPlacement> placements);
[[nodiscard]] std::expected<void, std::string> CheckLootDomains(
    const std::optional<RoomLoot>& loot);

// Nothing when `minimum` <= value <= `maximum`; otherwise an error naming
// `where` and `field`.
[[nodiscard]] std::expected<void, std::string> CheckFits(std::string_view where,
                                                         std::string_view field,
                                                         std::int64_t value,
                                                         std::int64_t minimum,
                                                         std::int64_t maximum);

// The `width`-bit field at bit `shift` of `word`.
[[nodiscard]] constexpr std::uint32_t Field(std::uint32_t word, unsigned shift,
                                            unsigned width) {
  return (word >> shift) & ((1u << width) - 1u);
}

// Room sections.
[[nodiscard]] std::expected<std::vector<RoomDoor>, std::string> DecodeDoors(
    ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeDoors(
    std::span<const RoomDoor> doors);
[[nodiscard]] std::expected<std::optional<RoomEnvironment>, std::string>
DecodeEnvironment(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeEnvironment(
    const std::optional<RoomEnvironment>& environment);
[[nodiscard]] std::expected<std::vector<RoomMinimapRoom>, std::string>
DecodeMinimap(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeMinimap(
    std::span<const RoomMinimapRoom> rooms);
// The tiled background names its FAR file's layout through `backgrounds`
// (RoomBackgroundIdsOf); a file or id the table does not hold is refused.
[[nodiscard]] std::expected<std::optional<RoomTiledBackground>, std::string>
DecodeTiledBackground(ByteSpan section,
                      std::span<const RoomBackgroundId> backgrounds);
[[nodiscard]] std::expected<Bytes, std::string> EncodeTiledBackground(
    const std::optional<RoomTiledBackground>& background,
    std::span<const RoomBackgroundId> backgrounds);
[[nodiscard]] std::expected<std::vector<RoomContainer>, std::string>
DecodeContainers(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeContainers(
    std::span<const RoomContainer> containers);
// MPD and schema-10 upgrades share the same canonical effect header; the
// existing room import retains the unused bits of the source header.
[[nodiscard]] std::expected<RoomSoundEffect, std::string> ImportSoundEffect(
    std::string_view room_id, std::size_t slot, std::uint32_t entries,
    std::uint32_t sample_bank, ByteSpan programs,
    std::vector<ImageFile>& files);
[[nodiscard]] std::expected<std::vector<RoomSoundEffect>, std::string>
DecodeSoundEffects(ByteSpan section, std::string_view room_id,
                   std::vector<ImageFile>& files);
[[nodiscard]] std::expected<Bytes, std::string> EncodeSoundEffects(
    std::span<const RoomSoundEffect> effects, const ImageFileReader& read);

// File-level sections.
[[nodiscard]] std::expected<std::vector<RoomTrigger>, std::string>
DecodeTriggers(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeTriggers(
    std::span<const RoomTrigger> triggers);
[[nodiscard]] std::expected<std::optional<RoomEventScript>, std::string>
DecodeEntryScript(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeEntryScript(
    const std::optional<RoomEventScript>& script);
[[nodiscard]] std::expected<RoomDoorScripts, std::string> DecodeDoorScripts(
    ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeDoorScripts(
    std::span<const std::optional<RoomEventScript>> scripts);
[[nodiscard]] std::expected<std::vector<RoomPlacement>, std::string>
DecodePlacements(ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodePlacements(
    std::span<const RoomPlacement> placements);
[[nodiscard]] std::expected<std::optional<RoomLoot>, std::string> DecodeLoot(
    ByteSpan section);
[[nodiscard]] std::expected<Bytes, std::string> EncodeLoot(
    const std::optional<RoomLoot>& loot);

// The typed script an original script image holds (DecodeEventScriptBytes),
// and its canonical image, for `where` ("entry_script", "door_scripts entry
// 2"). The section import keeps what the canonical image does not.
[[nodiscard]] std::expected<RoomEventScript, std::string> DecodeEventScript(
    ByteSpan script, std::string_view where);
[[nodiscard]] std::expected<Bytes, std::string> EncodeEventScript(
    const RoomEventScript& script, std::string_view where);

enum class TriggerFieldKind {
  kByte,
  kActor,
  kDisposition,
  kItem,
  kStoreFlag,
  kTest,
  kFlag
};
struct TriggerField {
  std::string_view name;
  std::int32_t TriggerArguments::* member;
  TriggerFieldKind kind = TriggerFieldKind::kByte;
};
[[nodiscard]] std::span<const TriggerField> TriggerFields(std::uint32_t type);
[[nodiscard]] std::optional<TriggerArguments> DecodeTriggerArguments(
    std::uint32_t type, ByteSpan bytes);
[[nodiscard]] std::size_t TriggerOperandBytes(std::uint32_t type);

// Loot record fields, shared by the codec and the JSON form. An enum field
// takes only the values its `domain` names, and its JSON form is the name; a
// field of several values names value i by `keys[i]` (codes count from 0).
enum class LootFieldRole : std::uint8_t { kNumber, kItem, kEnum };
template <typename Record>
struct LootField {
  std::string_view name;
  std::size_t offset;
  std::size_t bytes;  // 1 or 2
  bool is_signed;
  unsigned shift;
  unsigned width;  // bits
  LootFieldRole role;
  std::span<std::int32_t> (*values)(Record&);
  std::span<const EnumValue> domain{};
  std::span<const EnumValue> keys{};
};
[[nodiscard]] std::span<const LootField<RoomLootBlade>> BladeFields();
[[nodiscard]] std::span<const LootField<RoomLootGrip>> GripFields();
[[nodiscard]] std::span<const LootField<RoomLootGem>> GemFields();
[[nodiscard]] std::span<const LootField<RoomLootArmor>> ArmorFields();

// The weapon's 24-byte name slot (ZoneTables.hpp ZoneNameText): its name
// bytes, which CheckLootDomains limits to 24, and zero padding.
inline constexpr std::size_t kLootNameBytes = 24;
[[nodiscard]] std::array<std::byte, kLootNameBytes> LootNameSlot(
    std::span<const std::uint8_t> name);

}  // namespace VS::Content::room_gameplay
