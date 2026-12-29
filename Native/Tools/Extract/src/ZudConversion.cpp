// The zud-json converter (ZudConversion.hpp).
#include "Extract/ZudConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Content/ZudFile.hpp"
#include "Core/Sha256.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ItemConversion.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/WepModelConversion.hpp"

namespace VS::Extract {
using Content::ActorArchetypeDocument;
using Content::ArchetypeAnimation;
using Content::ArchetypeOwnModel;
using Content::ArchetypeReference;
using Content::ConversionManifest;
using Content::ConversionOutput;
using Content::DataStore;
using Content::ImageFile;
using Content::ShpModelDocument;
using Content::ShpTextureSize;
using Content::SourceDependency;
using Content::ZudFile;
using Content::ZudSection;

namespace {
namespace fs = std::filesystem;
using Check = std::expected<void, std::string>;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kJsonSuffix = ".json";
// Where a borrowed texture's PNG is from models\archetypes: the lender's own
// files.
constexpr std::string_view kLenderImageDirectory = "../characters/";
// The identity byte after the seven the header names; zero in every ZUD.
constexpr std::size_t kPadByte = 7;

// The OBJ files a section may be.
struct PartKind {
  std::string_view extension;
  std::string_view converter;
  // The identity byte that numbers the file the game loads (<NN>.SHP and
  // <NN>.WEP), which breaks a tie between identical files.
  std::optional<std::size_t> number_byte;
};

constexpr std::size_t kCharacterByte = 0;
constexpr std::size_t kWeaponByte = 1;
constexpr std::size_t kShieldByte = 4;

PartKind KindOf(ZudSection section) {
  switch (section) {
    case ZudSection::kBody:
      return {.extension = Content::kShpExtension,
              .converter = Content::kShpModelConverterName,
              .number_byte = kCharacterByte};
    case ZudSection::kWeapon:
    case ZudSection::kShield:
      return {.extension = Content::kWepExtension,
              .converter = Content::kWepModelConverterName,
              .number_byte =
                  section == ZudSection::kWeapon ? kWeaponByte : kShieldByte};
    case ZudSection::kCommonAnimation:
    case ZudSection::kBattleAnimation:
      break;
  }
  return {.extension = Content::kSeqExtension,
          .converter = Content::kSeqAnimationConverterName,
          .number_byte = std::nullopt};
}

ZudSection SectionAt(std::size_t index) {
  return static_cast<ZudSection>(index);
}

// What the archetypes convert from: every ZUD files.tsv lists, BATTLE.PRG,
// and the disc paths of every SHP, WEP and SEQ by their bytes' hash (sorted).
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ZudSources {
  std::vector<SourceFile> zuds;
  std::optional<SourceFile> program;
  std::map<std::string, std::vector<std::string>, std::less<>> parts;
};

bool IsPartPath(std::string_view path) {
  return path.ends_with(Content::kShpExtension) ||
         path.ends_with(Content::kWepExtension) ||
         path.ends_with(Content::kSeqExtension);
}

// Reads the OBJ files only when there are ZUDs to match them.
Result<ZudSources> ReadZudSources(
    const fs::path& root, const std::vector<DataStore::Entry>& entries) {
  ZudSources sources;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    const bool zud = entry.path.ends_with(Content::kZudExtension);
    if (!zud && entry.path != kBattleProgramPath) continue;
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    if (zud) {
      sources.zuds.push_back(std::move(*source));
    } else {
      sources.program = std::move(*source);
    }
  }
  if (sources.zuds.empty()) return sources;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm || !IsPartPath(entry.path)) continue;
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    sources.parts[HashOf(*source)].push_back(entry.path);
  }
  for (auto& [hash, paths] : sources.parts) std::ranges::sort(paths);
  return sources;
}

// The file of `kind` whose bytes hash to `hash`: the one the identity byte
// numbers, else the first by path.
std::optional<std::string> MatchOf(const ZudSources& sources,
                                   std::string_view hash, const PartKind& kind,
                                   const ZudFile& zud) {
  const auto found = sources.parts.find(hash);
  if (found == sources.parts.end()) return std::nullopt;
  std::optional<std::string> match;
  for (const std::string& path : found->second) {
    const std::optional<std::string> stem = DiscStemOf(path, kind.extension);
    if (!stem) continue;
    if (kind.number_byte &&
        *stem == std::format("{:02X}", zud.identity.at(*kind.number_byte))) {
      return path;
    }
    if (!match) match = path;
  }
  return match;
}

// The section's OBJ file `path`, whose output the earlier converters
// recorded under its semantic id.
Result<ZudPart> PartOf(const ConversionManifest& manifest, std::string path,
                       std::string hash, const PartKind& kind,
                       std::string_view zud, ZudSection section) {
  const ConversionOutput* const output =
      manifest.FindSource(kind.converter, path);
  if (output == nullptr || output->source_sha256 != hash) {
    return std::unexpected(std::format(
        "{}: its {} is {}, which has no current {} output; convert the "
        "models first",
        zud, Content::ZudSectionName(section), path, kind.converter));
  }
  return ZudPart{.path = std::move(path),
                 .source_sha256 = std::move(hash),
                 .id = output->id};
}

Result<ZudFile> DecodeZud(const SourceFile& source) {
  auto zud = Content::DecodeZudFile(source.bytes);
  if (!zud) {
    return std::unexpected(std::format("{}: {}", source.path, zud.error()));
  }
  if (zud->identity.at(kPadByte) != 0) {
    return std::unexpected(std::format("{}: identity byte {} is {}, not 0",
                                       source.path, kPadByte,
                                       zud->identity.at(kPadByte)));
  }
  return zud;
}

Result<ZudConversion> PlanConversion(SourceFile source,
                                     const ZudSources& sources,
                                     const ConversionManifest& manifest,
                                     const SeqEventTable& events,
                                     const fs::path& root) {
  auto zud = DecodeZud(source);
  if (!zud) return std::unexpected(zud.error());
  ZudConversion conversion{.zud = {},
                           .id = {},
                           .parts = {},
                           .lender = std::nullopt,
                           .lender_id = {},
                           .events = events,
                           .items = nullptr};
  for (std::size_t index = 0; index < Content::kZudSectionCount; ++index) {
    const ZudSection section = SectionAt(index);
    const std::vector<std::byte>& bytes = zud->Section(section);
    std::optional<ZudPart> part;
    if (!bytes.empty()) {
      const PartKind kind = KindOf(section);
      std::string hash = Core::Sha256Hex(bytes);
      if (auto match = MatchOf(sources, hash, kind, *zud)) {
        auto found = PartOf(manifest, std::move(*match), std::move(hash), kind,
                            source.path, section);
        if (!found) return std::unexpected(found.error());
        part = std::move(*found);
      }
    }
    conversion.parts.push_back(std::move(part));
  }
  const std::vector<std::byte>& body = zud->Section(ZudSection::kBody);
  if (!conversion.parts.front() && !body.empty()) {
    auto peeked = Content::PeekShpTexture(body);
    if (!peeked) {
      return std::unexpected(
          std::format("{}: the body: {}", source.path, peeked.error()));
    }
    if (peeked->lender) {
      const std::string lender_path = ShpLenderPath(*peeked->lender);
      const ConversionOutput* const lender_output =
          manifest.FindSource(Content::kShpModelConverterName, lender_path);
      if (lender_output == nullptr) {
        return std::unexpected(std::format(
            "{}: its body borrows the texture of {}, which has no {} output; "
            "convert the models first",
            source.path, lender_path, Content::kShpModelConverterName));
      }
      auto lender = ReadSource(root, lender_path);
      if (!lender) return std::unexpected(lender.error());
      conversion.lender = std::move(*lender);
      conversion.lender_id = lender_output->id;
    }
  }
  conversion.zud = std::move(source);
  return conversion;
}

// Whether a non-empty section is no OBJ file, so the archetype keeps it.
bool KeepsOwn(const ZudConversion& conversion, const ZudFile& zud,
              ZudSection section) {
  const auto index = static_cast<std::size_t>(section);
  return !zud.Section(section).empty() && !conversion.parts.at(index);
}

// The OBJ files the archetype names, the event stride table when it keeps a
// body or bank of its own, and the body's lender, sorted by source.
Result<std::vector<SourceDependency>> DependenciesOf(
    const ZudConversion& conversion) {
  auto zud = DecodeZud(conversion.zud);
  if (!zud) return std::unexpected(zud.error());
  std::vector<SourceDependency> dependencies;
  bool keeps_own = false;
  for (std::size_t index = 0; index < Content::kZudSectionCount; ++index) {
    if (const std::optional<ZudPart>& part = conversion.parts.at(index)) {
      dependencies.push_back(
          {.source = part->path, .source_sha256 = part->source_sha256});
    }
    keeps_own = keeps_own || KeepsOwn(conversion, *zud, SectionAt(index));
  }
  if (keeps_own) {
    if (conversion.events.source.empty()) {
      return std::unexpected(
          std::format("{} needs {}, which files.tsv does not list",
                      conversion.zud.path, kBattleProgramPath));
    }
    dependencies.push_back({.source = conversion.events.source,
                            .source_sha256 = conversion.events.source_sha256});
  }
  if (conversion.lender) {
    dependencies.push_back({.source = conversion.lender->path,
                            .source_sha256 = HashOf(*conversion.lender)});
  }
  std::ranges::sort(dependencies, {}, &SourceDependency::source);
  const auto repeated =
      std::ranges::unique(dependencies, {}, &SourceDependency::source);
  dependencies.erase(repeated.begin(), repeated.end());
  return dependencies;
}

// The manifest entry `conversion` makes, without its files.
Result<ConversionOutput> ArchetypeOutputOf(const ZudConversion& conversion) {
  if (!Content::IsContentId(conversion.id) ||
      !conversion.id.starts_with(kArchetypeIdPrefix)) {
    return std::unexpected(std::format("{}: '{}' is not a valid archetype id",
                                       conversion.zud.path, conversion.id));
  }
  auto dependencies = DependenciesOf(conversion);
  if (!dependencies) return std::unexpected(dependencies.error());
  return ConversionOutput{
      .id = conversion.id,
      .source = conversion.zud.path,
      .source_sha256 = HashOf(conversion.zud),
      .converter = std::string(Content::kZudArchetypeConverterName),
      .files = {},
      .dependencies = std::move(*dependencies),
      .unreferenced = false,
      .note = {},
      .alias_of = {}};
}

// The id <prefix>.<directories>.<stem> of the ZUD at `disc_path`.
Result<std::string> ZudIdOf(std::string_view disc_path,
                            std::string_view prefix) {
  if (!DiscStemOf(disc_path, Content::kZudExtension)) {
    return std::unexpected(
        std::format("'{}' is not a ZUD enemy bundle", disc_path));
  }
  auto image = ImageIdForDiscPath(disc_path);
  if (!image) return std::unexpected(image.error());
  // image.<directories>.<stem> -> <prefix>.<directories>.<stem>
  std::string id = std::format(
      "{}{}", prefix, std::string_view(*image).substr(image->find('.')));
  if (!Content::IsContentId(id)) {
    return std::unexpected(std::format(
        "'{}' gives the id '{}', which is not valid", disc_path, id));
  }
  return id;
}

ArchetypeAnimation AnimationOf(const std::optional<ZudPart>& part) {
  if (part) return ArchetypeReference{.id = part->id};
  return std::monostate{};
}

Result<ActorArchetypeDocument> DocumentOf(const ZudConversion& conversion,
                                          const ZudFile& zud,
                                          std::string_view stem) {
  const std::string& path = conversion.zud.path;
  auto header = Content::NameArchetypeHeader(
      Content::ArchetypeHeaderOf(zud.identity), conversion.items.get());
  if (!header) {
    return std::unexpected(std::format("{}: {}", path, header.error()));
  }
  ActorArchetypeDocument document{
      .source = path,
      .source_sha256 = HashOf(conversion.zud),
      .header = *std::move(header),
      .body = ArchetypeReference{},
      .weapon = std::nullopt,
      .shield = std::nullopt,
      .common_animation = AnimationOf(conversion.parts.at(
          static_cast<std::size_t>(ZudSection::kCommonAnimation))),
      .battle_animation = AnimationOf(conversion.parts.at(
          static_cast<std::size_t>(ZudSection::kBattleAnimation)))};
  if (zud.Section(ZudSection::kBody).empty()) {
    return std::unexpected(std::format("{} has no body", path));
  }
  if (const std::optional<ZudPart>& body = conversion.parts.front()) {
    document.body = ArchetypeReference{.id = body->id};
  } else {
    document.body = ArchetypeOwnModel{
        .file = std::format("{}{}", stem, Content::kGltfSuffix)};
  }
  for (const ZudSection section : {ZudSection::kWeapon, ZudSection::kShield}) {
    const std::optional<ZudPart>& part =
        conversion.parts.at(static_cast<std::size_t>(section));
    if (KeepsOwn(conversion, zud, section)) {
      return std::unexpected(std::format("{}: its {} is no WEP files.tsv lists",
                                         path,
                                         Content::ZudSectionName(section)));
    }
    if (part) {
      (section == ZudSection::kWeapon ? document.weapon : document.shield) =
          ArchetypeReference{.id = part->id};
    }
  }
  for (const ZudSection section :
       {ZudSection::kCommonAnimation, ZudSection::kBattleAnimation}) {
    if (!KeepsOwn(conversion, zud, section)) continue;
    auto file =
        Content::DecodeSeqFile(zud.Section(section), conversion.events.lengths);
    if (!file) {
      return std::unexpected(std::format("{}: the {}: {}", path,
                                         Content::ZudSectionName(section),
                                         file.error()));
    }
    (section == ZudSection::kCommonAnimation ? document.common_animation
                                             : document.battle_animation) =
        std::move(*file);
  }
  return document;
}

// A body of the archetype's own and the texture its materials show.
struct OwnBody {
  ShpModelDocument document;
  std::string image_uri;
};

Result<OwnBody> OwnBodyOf(const ZudConversion& conversion, const ZudFile& zud) {
  const std::string& path = conversion.zud.path;
  const std::vector<std::byte>& body = zud.Section(ZudSection::kBody);
  auto peeked = Content::PeekShpTexture(body);
  if (!peeked) {
    return std::unexpected(
        std::format("{}: the body: {}", path, peeked.error()));
  }
  std::optional<bool> colored;
  std::optional<ShpTextureSize> lender_texture;
  std::string lender_model;
  std::string image_uri = std::format("{}{}", ModelFileStem(conversion.id),
                                      Content::kImagePngSuffix);
  if (peeked->lender) {
    const std::string lender_path = ShpLenderPath(*peeked->lender);
    if (!conversion.lender || conversion.lender->path != lender_path) {
      return std::unexpected(
          std::format("{}'s body borrows the texture of {}, which was not "
                      "given",
                      path, lender_path));
    }
    auto lender = Content::DecodeShp(conversion.lender->bytes);
    if (!lender) {
      return std::unexpected(
          std::format("{}: {}", lender_path, lender.error()));
    }
    if (!lender->texture) {
      return std::unexpected(
          std::format("{}'s body borrows the texture of {}, which borrows its "
                      "own",
                      path, lender_path));
    }
    if (!Content::IsContentId(conversion.lender_id)) {
      return std::unexpected(std::format(
          "{}'s body borrows the texture of {}, whose model id '{}' is not "
          "valid",
          path, lender_path, conversion.lender_id));
    }
    colored = lender->colored;
    lender_texture = ShpTextureSize{.width = lender->texture->Width(),
                                    .height = lender->texture->Height()};
    lender_model = conversion.lender_id;
    image_uri = std::format("{}{}{}", kLenderImageDirectory,
                            ModelFileStem(conversion.lender_id),
                            Content::kImagePngSuffix);
  } else if (conversion.lender) {
    return std::unexpected(std::format(
        "{}'s body has its own texture, so it has no lender", path));
  }
  auto shp = Content::DecodeShp(body, colored);
  if (!shp) {
    return std::unexpected(std::format("{}: the body: {}", path, shp.error()));
  }
  // archetype.<slug> -> model.archetype.<slug>, image.archetype.<slug>
  std::string id = "model." + conversion.id;
  if (!Content::IsContentId(id)) {
    return std::unexpected(
        std::format("{}: '{}' is not a valid model id", path, id));
  }
  auto embedded = Content::DecodeShpSequence(*shp, conversion.events.lengths);
  if (!embedded) {
    return std::unexpected(
        std::format("{}: the body: {}", path, embedded.error()));
  }
  shp->sequence.clear();
  OwnBody own{.document = {.id = std::move(id),
                           .source = path,
                           .source_sha256 = HashOf(conversion.zud),
                           .image_id = {},
                           .lender_texture = lender_texture,
                           .lender_model = std::move(lender_model),
                           .shp = std::move(*shp),
                           .embedded_sequence = std::move(*embedded),
                           .sequences = {},
                           .sequence_bank_ids = {},
                           .sound_sequence = std::nullopt},
              .image_uri = std::move(image_uri)};
  if (own.document.shp.texture) {
    own.document.image_id = ModelImageId(own.document.id);
  }
  return own;
}

// The own body's files must read back to `document` and rebuild the body.
Result<std::vector<std::byte>> VerifyOwnBody(
    const ShpModelDocument& document, std::string_view stem,
    const std::vector<ImageFile>& files, const ZudConversion& conversion,
    const ZudFile& zud) {
  const std::string& path = conversion.zud.path;
  auto decoded =
      Content::DecodeShpModelFiles(stem, Content::FileListReader(files));
  if (!decoded) {
    return std::unexpected(
        std::format("{}: the converted body does not read back: {}", path,
                    decoded.error()));
  }
  if (*decoded != document) {
    return std::unexpected(std::format(
        "{}: the converted body reads back to a different model", path));
  }
  auto encoded = Content::EncodeShpModelDocument(
      *decoded, conversion.events.lengths, Content::FileListReader(files));
  if (!encoded || *encoded != zud.Section(ZudSection::kBody)) {
    return std::unexpected(std::format(
        "{}: the converted body does not rebuild the source bytes", path));
  }
  return encoded;
}

// The section an animation member rebuilds: the OBJ bank's bytes (`named`)
// or the archetype's own bank.
Result<std::vector<std::byte>> AnimationBytes(
    const ArchetypeAnimation& animation, const std::vector<std::byte>& named,
    std::span<const std::uint8_t> event_lengths) {
  if (const auto* file = std::get_if<Content::SeqFile>(&animation)) {
    return Content::EncodeSeqFile(*file, event_lengths);
  }
  if (std::holds_alternative<ArchetypeReference>(animation)) return named;
  return std::vector<std::byte>{};
}

// The JSON must read back to `document`, and it with the OBJ files it names
// and the own body (`own_body`, when it has one) must rebuild the source
// bytes.
Check VerifyArchetype(const ActorArchetypeDocument& document,
                      const ImageFile& file, const ZudConversion& conversion,
                      const ZudFile& zud,
                      const std::optional<std::vector<std::byte>>& own_body) {
  const std::string& path = conversion.zud.path;
  auto json = Content::ParseJsonText(file.bytes, file.name);
  if (!json) {
    return std::unexpected(std::format(
        "{}: the converted archetype is not JSON: {}", path, json.error()));
  }
  auto read = Content::ActorArchetypeOf(*json, file.name);
  if (!read) {
    return std::unexpected(
        std::format("{}: the converted archetype does not read back: {}", path,
                    read.error()));
  }
  if (*read != document) {
    return std::unexpected(std::format(
        "{}: the converted archetype reads back to a different archetype",
        path));
  }
  auto header =
      Content::ResolveArchetypeHeader(read->header, conversion.items.get());
  if (!header) {
    return std::unexpected(std::format("{}: {}", path, header.error()));
  }
  ZudFile rebuilt{.identity = Content::ZudIdentityOf(*header), .sections = {}};
  // A named part's bytes are the OBJ file's, whose hash the section has.
  auto& sections = rebuilt.sections;
  using enum ZudSection;
  sections.at(static_cast<std::size_t>(kBody)) =
      own_body ? *own_body : zud.Section(kBody);
  for (const ZudSection part : {kWeapon, kShield}) {
    if (conversion.parts.at(static_cast<std::size_t>(part))) {
      sections.at(static_cast<std::size_t>(part)) = zud.Section(part);
    }
  }
  for (const auto& [section, animation] :
       {std::pair{kCommonAnimation, &read->common_animation},
        std::pair{kBattleAnimation, &read->battle_animation}}) {
    auto bytes = AnimationBytes(*animation, zud.Section(section),
                                conversion.events.lengths);
    if (!bytes) {
      return std::unexpected(std::format("{}: the {}: {}", path,
                                         Content::ZudSectionName(section),
                                         bytes.error()));
    }
    sections.at(static_cast<std::size_t>(section)) = std::move(*bytes);
  }
  auto encoded = Content::EncodeZudFile(rebuilt);
  if (!encoded || *encoded != conversion.zud.bytes) {
    return std::unexpected(std::format(
        "{}: the converted archetype does not rebuild the source bytes", path));
  }
  return {};
}

using Identity = std::array<std::uint8_t, Content::kZudIdentityBytes>;
constexpr std::size_t kHeaderMembers = Content::kZudIdentityBytes - 1;

// The numbered header's members in identity byte order.
constexpr std::array<std::string_view, kHeaderMembers> kNumberedHeader{
    "character_id",     "weapon", "battle_sequence_model",
    "weapon_material",  "shield", "shield_material",
    "default_material",
};

// The item-number header's members (ItemNumberHeaderJson).
constexpr std::array<std::string_view, kHeaderMembers> kItemNumberHeader{
    "model_id",       "blade_item_id",   "weapon_category", "weapon_material",
    "shield_item_id", "shield_material", "movement_class",
};
constexpr std::int64_t kByteMax = std::numeric_limits<std::uint8_t>::max();

// The name `code` has in `domain`, or the number when it has none.
Content::JsonDocument NameOrNumber(std::span<const Content::EnumValue> domain,
                                   std::int64_t code) {
  const auto found = std::ranges::find(domain, code, &Content::EnumValue::code);
  if (found == domain.end()) return code;
  return std::string(found->name);
}

// An item number from `offset` + 1 to `offset` + 255, or null for byte 0.
Content::JsonDocument ItemNumberJson(std::uint8_t byte, std::int64_t offset) {
  return byte == 0 ? Content::JsonDocument(nullptr)
                   : Content::JsonDocument(byte + offset);
}

Result<std::uint8_t> ItemNumberOf(const Content::JsonMembers& members,
                                  std::string_view key, std::int64_t offset) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::uint8_t{0};
  return members.Integer(key, offset + 1, offset + kByteMax)
      .transform([offset](std::int64_t item) {
        return static_cast<std::uint8_t>(item - offset);
      });
}

Result<std::uint8_t> NamedCodeOf(const Content::JsonMembers& members,
                                 std::string_view key,
                                 std::span<const Content::EnumValue> domain) {
  auto name = members.String(key);
  const auto found =
      name ? std::ranges::find(domain, *name, &Content::EnumValue::name)
           : domain.end();
  if (found == domain.end()) {
    std::string names;
    for (const Content::EnumValue& value : domain) {
      names += std::format("{}\"{}\"", names.empty() ? "" : ", ", value.name);
    }
    return std::unexpected(
        std::format("{} must be one of {}", members.Where(key), names));
  }
  return static_cast<std::uint8_t>(found->code);
}

Result<Content::ArchetypeHeader> ItemNumberHeaderOf(
    const Content::JsonMembers& members) {
  auto value = members.Get("header");
  if (!value) return std::unexpected(value.error());
  if (!(*value)->is_object()) {
    return std::unexpected(members.Where("header") + " must be an object");
  }
  const Content::JsonMembers header(**value, members.Where("header"));
  if (auto only = header.Only(kItemNumberHeader); !only) {
    return std::unexpected(only.error());
  }
  const std::array<Result<std::uint8_t>, kHeaderMembers> bytes{
      header.Integer("model_id", 0, kByteMax).transform([](std::int64_t byte) {
        return static_cast<std::uint8_t>(byte);
      }),
      ItemNumberOf(header, "blade_item_id", 0),
      NamedCodeOf(header, "weapon_category",
                  Content::kArchetypeWeaponCategories),
      NamedCodeOf(header, "weapon_material", Content::kMaterials),
      ItemNumberOf(header, "shield_item_id",
                   Content::kArchetypeShieldItemOffset),
      NamedCodeOf(header, "shield_material", Content::kMaterials),
      header.Integer("movement_class", 0, kByteMax)
          .transform([](std::int64_t byte) {
            return static_cast<std::uint8_t>(byte);
          })};
  Identity identity{};
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    if (!bytes.at(index)) return std::unexpected(bytes.at(index).error());
    identity.at(index) = *bytes.at(index);
  }
  return Content::ArchetypeHeaderOf(identity);
}

Result<Identity> NumberedIdentityOf(const Content::JsonDocument& document,
                                    const std::string& where) {
  const auto header = document.find("header");
  if (header == document.end() || !header->is_object()) {
    return std::unexpected(std::format("{}.header must be an object", where));
  }
  const Content::JsonMembers members(*header, where + ".header");
  if (auto only = members.Only(kNumberedHeader); !only) {
    return std::unexpected(only.error());
  }
  Identity identity{};
  for (std::size_t index = 0; index < kNumberedHeader.size(); ++index) {
    auto byte = members.Integer(kNumberedHeader.at(index), 0,
                                std::numeric_limits<std::uint8_t>::max());
    if (!byte) return std::unexpected(byte.error());
    identity.at(index) = static_cast<std::uint8_t>(*byte);
  }
  return identity;
}

// Names the header of the archetype `json` holds when it still numbers it;
// whether it did. Other documents and current archetypes are left as they are.
Result<bool> NameHeader(Content::JsonDocument& json, const std::string& where) {
  if (!json.is_object()) return false;
  const auto schema = json.find("schema");
  if (schema == json.end() || !schema->is_string() ||
      schema->get_ref<const std::string&>() != Content::kActorArchetypeSchema) {
    return false;
  }
  const auto version = json.find("schema_version");
  const std::optional<std::int64_t> number =
      version == json.end() ? std::nullopt : Content::JsonWholeNumber(*version);
  if (number && *number >= kNamedHeaderArchetypeVersion &&
      *number <= Content::kActorArchetypeSchemaVersion) {
    return false;
  }
  if (number != kNumberedHeaderArchetypeVersion) {
    return std::unexpected(std::format(
        "{}.schema_version must be {} or {} for {}", where,
        kNumberedHeaderArchetypeVersion, Content::kActorArchetypeSchemaVersion,
        Content::kActorArchetypeSchema));
  }
  auto identity = NumberedIdentityOf(json, where);
  if (!identity) return std::unexpected(identity.error());
  *version = kNamedHeaderArchetypeVersion;
  json["header"] = ItemNumberHeaderJson(Content::ArchetypeHeaderOf(*identity));
  if (auto motion = UpgradeMotionDocument(json, where); !motion) {
    return std::unexpected(motion.error());
  }
  auto read = ItemNumberArchetypeOf(json, where);
  if (!read) return std::unexpected(read.error());
  if (Content::ZudIdentityOf(read->header) != *identity) {
    return std::unexpected(
        std::format("{}.header does not read back from its named form", where));
  }
  return true;
}

// The archetype files of the zud-json outputs when its converter still writes
// numbered headers, moving it to its current version; whether it moved.
bool PlanHeaderFiles(ConversionManifest& manifest,
                     std::set<std::string>& files) {
  const auto found =
      manifest.converters.find(Content::kZudArchetypeConverterName);
  if (found == manifest.converters.end() ||
      found->second != kNumberedHeaderArchetypeVersion) {
    return false;
  }
  found->second = kNamedHeaderArchetypeVersion;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter != Content::kZudArchetypeConverterName) continue;
    for (const std::string& file : output.files) {
      if (file.ends_with(kJsonSuffix)) files.insert(file);
    }
  }
  return true;
}

Check UpgradeHeaderFile(const fs::path& root, const std::string& file,
                        ArchetypeAuthoringReport& report) {
  auto written = EditJsonOutput(
      root, file,
      [&file](Content::JsonDocument& json) { return NameHeader(json, file); });
  if (!written) return std::unexpected(written.error());
  if (*written) {
    ++report.headers;
    ++report.written;
  }
  return {};
}

}  // namespace

Content::JsonDocument ItemNumberHeaderJson(
    const Content::ArchetypeHeader& header) {
  Content::JsonDocument json = Content::JsonDocument::object();
  json["model_id"] = header.model_id;
  json["blade_item_id"] = ItemNumberJson(header.blade_item_id, 0);
  json["weapon_category"] =
      NameOrNumber(Content::kArchetypeWeaponCategories, header.weapon_category);
  json["weapon_material"] =
      NameOrNumber(Content::kMaterials, header.weapon_material);
  json["shield_item_id"] =
      ItemNumberJson(header.shield, Content::kArchetypeShieldItemOffset);
  json["shield_material"] =
      NameOrNumber(Content::kMaterials, header.shield_material);
  json["movement_class"] = header.movement_class;
  return json;
}

std::expected<ItemNumberArchetype, std::string> ItemNumberArchetypeOf(
    const Content::JsonDocument& json, const std::string& where) {
  const Content::JsonMembers members(json, where);
  if (auto checked = Content::CheckJsonSchema(
          members, where, Content::kActorArchetypeSchema,
          kItemNumberArchetypeSchemaVersion);
      !checked) {
    return std::unexpected(checked.error());
  }
  auto header = ItemNumberHeaderOf(members);
  if (!header) return std::unexpected(header.error());
  // The rest reads as the current form does, under a header without items.
  Content::JsonDocument current = json;
  current["schema_version"] = Content::kActorArchetypeSchemaVersion;
  current["header"] =
      Content::ArchetypeHeaderJson({.model_id = header->model_id,
                                    .blade = std::nullopt,
                                    .weapon_category = header->weapon_category,
                                    .weapon_material = header->weapon_material,
                                    .shield = std::nullopt,
                                    .shield_material = header->shield_material,
                                    .movement_class = header->movement_class});
  auto document = Content::ActorArchetypeOf(current, where);
  if (!document) return std::unexpected(document.error());
  return ItemNumberArchetype{.header = *header,
                             .document = *std::move(document)};
}

std::expected<bool, std::string> NameArchetypeItems(
    Content::JsonDocument& json, const std::string& where,
    const Content::ItemCatalog* items) {
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const auto version = json.find("schema_version");
  if (version != json.end() && Content::JsonWholeNumber(*version) ==
                                   Content::kActorArchetypeSchemaVersion) {
    return false;
  }
  auto read = ItemNumberArchetypeOf(json, where);
  if (!read) return std::unexpected(read.error());
  auto header = Content::NameArchetypeHeader(read->header, items);
  if (!header) {
    return std::unexpected(std::format("{}.header: {}", where, header.error()));
  }
  json["schema_version"] = Content::kActorArchetypeSchemaVersion;
  json["header"] = Content::ArchetypeHeaderJson(*header);
  auto named = Content::ActorArchetypeOf(json, where);
  if (!named) return std::unexpected(named.error());
  auto resolved = Content::ResolveArchetypeHeader(named->header, items);
  if (!resolved || *resolved != read->header) {
    return std::unexpected(
        std::format("{}.header does not read back from its named form", where));
  }
  return true;
}

std::expected<std::string, std::string> ArchetypeIdForDiscPath(
    std::string_view disc_path) {
  return ZudIdOf(disc_path, Content::kArchetypeIdKind);
}

std::expected<ConvertedModel, std::string> ConvertZudArchetype(
    const ZudConversion& conversion) {
  const std::string& path = conversion.zud.path;
  auto zud = DecodeZud(conversion.zud);
  if (!zud) return std::unexpected(zud.error());
  if (conversion.parts.size() != Content::kZudSectionCount) {
    return std::unexpected(
        std::format("{}: the conversion names {} sections, not {}", path,
                    conversion.parts.size(), Content::kZudSectionCount));
  }
  const std::string stem = ModelFileStem(conversion.id);
  auto document = DocumentOf(conversion, *zud, stem);
  if (!document) return std::unexpected(document.error());
  std::vector<ImageFile> model_files;
  std::optional<std::vector<std::byte>> own_body;
  if (std::holds_alternative<ArchetypeOwnModel>(document->body)) {
    auto own = OwnBodyOf(conversion, *zud);
    if (!own) return std::unexpected(own.error());
    auto files = EncodeShpModelFiles(own->document, stem, own->image_uri,
                                     conversion.events.lengths,
                                     Content::kZudHeaderBytes);
    if (!files) return std::unexpected(files.error());
    auto body = VerifyOwnBody(own->document, stem, *files, conversion, *zud);
    if (!body) return std::unexpected(body.error());
    own_body = std::move(*body);
    model_files = std::move(*files);
  } else if (conversion.lender) {
    return std::unexpected(
        std::format("{}: its body is an OBJ model, so it has no lender", path));
  }
  const std::string text =
      Content::FormatJsonText(Content::ActorArchetypeJson(*document)) + "\n";
  const auto bytes = std::as_bytes(std::span(text));
  ImageFile file{.name = std::format("{}{}", stem, kJsonSuffix),
                 .bytes = {bytes.begin(), bytes.end()}};
  if (auto verified =
          VerifyArchetype(*document, file, conversion, *zud, own_body);
      !verified) {
    return std::unexpected(verified.error());
  }
  auto output = ArchetypeOutputOf(conversion);
  if (!output) return std::unexpected(output.error());
  std::vector<ImageFile> files;
  files.push_back(std::move(file));
  std::ranges::move(model_files, std::back_inserter(files));
  return ConvertedModelOf(std::move(*output), std::move(files),
                          Content::kArchetypeDirectory);
}

std::expected<ModelConversionReport, std::string> ConvertDiscArchetypes(
    const fs::path& root, bool force) {
  // Existing outputs move to the named event, header and polygon forms
  // instead of reconverting.
  if (!force) {
    if (auto upgraded = UpgradeAnimationAuthoring(root); !upgraded) {
      return std::unexpected(upgraded.error());
    }
    if (auto upgraded = UpgradeArchetypeAuthoring(root); !upgraded) {
      return std::unexpected(upgraded.error());
    }
    if (auto upgraded = UpgradeModelAuthoring(root); !upgraded) {
      return std::unexpected(upgraded.error());
    }
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto sources = ReadZudSources(root, start->entries);
  if (!sources) return std::unexpected(sources.error());
  std::vector<ModelJob> jobs;
  auto identities = ReadArchetypeIdentities(root, start->entries);
  if (!identities) return std::unexpected(identities.error());
  auto items = ReadItemTable(root);
  if (!items) return std::unexpected(items.error());
  SeqEventTable events;
  if (sources->program) {
    auto table = ProgramEventTable(*sources->program);
    if (!table) return std::unexpected(table.error());
    events = std::move(*table);
  }
  for (SourceFile& zud : sources->zuds) {
    auto identity = IdentityOf(*identities, zud.path);
    if (!identity) return std::unexpected(identity.error());
    // The id the disc file suggests stays a compatibility alias.
    auto legacy = ArchetypeIdForDiscPath(zud.path);
    if (!legacy) return std::unexpected(legacy.error());
    std::string id = (*identity)->id;
    std::vector<std::string> aliases{*std::move(legacy)};
    auto previous = PreviousArchetypeId(zud.path, id);
    if (!previous) return std::unexpected(previous.error());
    if (!previous->empty()) aliases.push_back(*std::move(previous));
    auto conversion =
        PlanConversion(std::move(zud), *sources, start->previous, events, root);
    if (!conversion) return std::unexpected(conversion.error());
    conversion->id = std::move(id);
    conversion->items = *items;
    auto expected = ArchetypeOutputOf(*conversion);
    if (!expected) return std::unexpected(expected.error());
    jobs.push_back({.expected = std::move(*expected),
                    .companions = {},
                    .aliases = std::move(aliases),
                    .companion_aliases = {},
                    .convert = [conversion = std::move(*conversion)] {
                      return ConvertZudArchetype(conversion);
                    }});
  }
  return RunModelConverter(root, *start,
                           {.name = Content::kZudArchetypeConverterName,
                            .version = Content::kZudArchetypeConverterVersion,
                            .directory = Content::kArchetypeDirectory,
                            .force = force,
                            .companion = std::nullopt},
                           jobs);
}

std::expected<ArchetypeAuthoringReport, std::string> UpgradeArchetypeAuthoring(
    const fs::path& root) {
  auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  ArchetypeAuthoringReport report;
  if (!*manifest) return report;
  std::set<std::string> files;
  if (!PlanHeaderFiles(**manifest, files)) return report;
  for (const std::string& file : files) {
    if (auto upgraded = UpgradeHeaderFile(root, file, report); !upgraded) {
      return std::unexpected(upgraded.error());
    }
  }
  if (auto written = WriteConversionManifest(root, **manifest); !written) {
    return std::unexpected(written.error());
  }
  ++report.written;
  return report;
}

}  // namespace VS::Extract
