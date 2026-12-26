// The vs.actor-archetype JSON form of a ZUD enemy bundle (ActorArchetype.hpp).
#include "Content/ActorArchetype.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "Content/ActorAnimation.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/ZudFile.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kModelExtension = ".gltf";
constexpr std::int64_t kByteMax = 0xFF;

template <typename... Visitors>
struct Overloaded : Visitors... {
  using Visitors::operator()...;
};

// The name `code` has in `domain`, or the number itself when it has none, so
// the reader reports it instead of the writer losing it.
Json NameOf(std::span<const EnumValue> domain, std::int64_t code) {
  const auto found = std::ranges::find(domain, code, &EnumValue::code);
  if (found == domain.end()) return code;
  return std::string(found->name);
}

Json ItemJson(const std::optional<std::string>& item) {
  return item ? Json(*item) : Json(nullptr);
}

Json HeaderJson(const ArchetypeHeaderDocument& header) {
  Json json = Json::object();
  json["model_id"] = header.model_id;
  json["blade"] = ItemJson(header.blade);
  json["weapon_category"] =
      NameOf(kArchetypeWeaponCategories, header.weapon_category);
  json["weapon_material"] = NameOf(kMaterials, header.weapon_material);
  json["shield"] = ItemJson(header.shield);
  json["shield_material"] = NameOf(kMaterials, header.shield_material);
  // kEnemyMovementFlags names all eight bits.
  json["movement_class"] =
      FormatFlags(kEnemyMovementFlags, header.movement_class);
  return json;
}

Json ReferenceJson(std::string_view key, const ArchetypeReference& reference) {
  Json json = Json::object();
  json[std::string(key)] = reference.id;
  return json;
}

Json BodyJson(const ArchetypeBody& body) {
  return std::visit(Overloaded{[](const ArchetypeReference& reference) {
                                 return ReferenceJson("model", reference);
                               },
                               [](const ArchetypeOwnModel& own) {
                                 Json json = Json::object();
                                 json["file"] = own.file;
                                 return json;
                               }},
                    body);
}

Json PartJson(const std::optional<ArchetypeReference>& part) {
  return part ? ReferenceJson("model", *part) : Json(nullptr);
}

Json AnimationJson(const ArchetypeAnimation& animation) {
  return std::visit(Overloaded{[](std::monostate) { return Json(nullptr); },
                               [](const ArchetypeReference& reference) {
                                 return ReferenceJson("animation", reference);
                               },
                               [](const SeqFile& file) {
                                 Json json = Json::object();
                                 json["bones"] = file.bones;
                                 json["bank"] = SeqBankJson(file.bank);
                                 return json;
                               }},
                    animation);
}

Result<std::uint8_t> ByteOf(const JsonMembers& members, std::string_view key) {
  return members.Integer(key, 0, kByteMax).transform([](std::int64_t value) {
    return static_cast<std::uint8_t>(value);
  });
}

// An item id, or nothing for null; the loader resolves it in the item
// catalog.
Result<std::optional<std::string>> ItemOf(const JsonMembers& members,
                                          std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::nullopt;
  auto id = members.String(key);
  if (!id) return std::unexpected(id.error());
  if (!IsContentId(*id)) {
    return std::unexpected(
        std::format("{} \"{}\" is not a content id", members.Where(key), *id));
  }
  return std::optional(std::move(*id));
}

Result<std::uint8_t> MovementOf(const JsonMembers& members) {
  constexpr std::string_view kKey = "movement_class";
  auto text = members.String(kKey);
  if (!text) return std::unexpected(text.error());
  auto bits = ParseFlags(kEnemyMovementFlags, *text);
  if (!bits || *bits > kByteMax) {
    return std::unexpected(
        std::format("{} \"{}\": {}", members.Where(kKey), *text,
                    bits ? "more than one byte of flags" : bits.error()));
  }
  return static_cast<std::uint8_t>(*bits);
}

// The code of the name `key` holds in `domain`.
Result<std::uint8_t> CodeOf(const JsonMembers& members, std::string_view key,
                            std::span<const EnumValue> domain) {
  auto name = members.String(key);
  const auto found =
      name ? std::ranges::find(domain, *name, &EnumValue::name) : domain.end();
  if (found == domain.end()) {
    std::string names;
    for (const EnumValue& value : domain) {
      names += std::format("{}\"{}\"", names.empty() ? "" : ", ", value.name);
    }
    return std::unexpected(
        std::format("{} must be one of {}", members.Where(key), names));
  }
  return static_cast<std::uint8_t>(found->code);
}

Result<ArchetypeHeaderDocument> HeaderOf(const JsonMembers& members) {
  auto value = members.Get("header");
  if (!value) return std::unexpected(value.error());
  const JsonMembers header(**value, members.Where("header"));
  if (auto only = header.Only({"model_id", "blade", "weapon_category",
                               "weapon_material", "shield", "shield_material",
                               "movement_class"});
      !only) {
    return std::unexpected(only.error());
  }
  const std::array<Result<std::uint8_t>, 5> bytes{
      ByteOf(header, "model_id"),
      CodeOf(header, "weapon_category", kArchetypeWeaponCategories),
      CodeOf(header, "weapon_material", kMaterials),
      CodeOf(header, "shield_material", kMaterials), MovementOf(header)};
  for (const auto& byte : bytes) {
    if (!byte) return std::unexpected(byte.error());
  }
  auto blade = ItemOf(header, "blade");
  if (!blade) return std::unexpected(blade.error());
  auto shield = ItemOf(header, "shield");
  if (!shield) return std::unexpected(shield.error());
  const auto& [model_id, weapon_category, weapon_material, shield_material,
               movement_class] = bytes;
  return ArchetypeHeaderDocument{.model_id = *model_id,
                                 .blade = std::move(*blade),
                                 .weapon_category = *weapon_category,
                                 .weapon_material = *weapon_material,
                                 .shield = std::move(*shield),
                                 .shield_material = *shield_material,
                                 .movement_class = *movement_class};
}

Result<const ItemDefinition*> HeaderItem(std::string_view id, ItemKind kind,
                                         const ItemCatalog* items,
                                         std::string_view key) {
  const std::string_view name = ItemKindName(kind);
  if (items == nullptr) {
    return std::unexpected(std::format(
        "header.{} names {}, but there is no item catalog", key, id));
  }
  const auto found = items->Find(id);
  const ItemDefinition* const item = found ? items->Get(*found) : nullptr;
  if (item == nullptr || item->kind != kind) {
    return std::unexpected(std::format(
        "header.{} \"{}\" is no {} of the item catalog", key, id, name));
  }
  return item;
}

// Only original ZUD reconstruction needs the number and shield offset.
Result<std::uint8_t> ItemByte(const std::optional<std::string>& id,
                              ItemKind kind, std::uint32_t offset,
                              const ItemCatalog* items, std::string_view key) {
  if (!id) return std::uint8_t{0};
  const auto resolved = HeaderItem(*id, kind, items, key);
  if (!resolved) return std::unexpected(resolved.error());
  const auto* item = *resolved;
  if (!item->legacy_id) {
    return std::unexpected(std::format(
        "header.{} \"{}\" has no legacy item representation", key, *id));
  }
  const std::uint32_t byte = *item->legacy_id - offset;
  if (*item->legacy_id <= offset || byte > kByteMax) {
    return std::unexpected(std::format(
        "header.{} \"{}\" has legacy id {}, which no header byte holds", key,
        *id, *item->legacy_id));
  }
  return static_cast<std::uint8_t>(byte);
}

// The id of the `kind` item header byte `byte` numbers; nothing for 0.
Result<std::optional<std::string>> ItemName(std::uint8_t byte, ItemKind kind,
                                            std::uint32_t offset,
                                            const ItemCatalog* items,
                                            std::string_view key) {
  if (byte == 0) return std::nullopt;
  const std::uint32_t legacy = byte + offset;
  if (items == nullptr) {
    return std::unexpected(std::format(
        "header.{} is item {}, but there is no item catalog", key, legacy));
  }
  const auto found = items->FindLegacy(legacy);
  const ItemDefinition* const item = found ? items->Get(*found) : nullptr;
  if (item == nullptr || item->kind != kind) {
    return std::unexpected(
        std::format("header.{} is item {}, which is no {} of the item catalog",
                    key, legacy, ItemKindName(kind)));
  }
  return std::optional(item->id);
}

Result<ArchetypeReference> ReferenceOf(const JsonMembers& members,
                                       std::string_view key) {
  if (auto only = members.Only({key}); !only) {
    return std::unexpected(only.error());
  }
  auto id = members.String(key);
  if (!id) return std::unexpected(id.error());
  if (!IsContentId(*id)) {
    return std::unexpected(std::format(
        "{} \"{}\" is not a content id (lowercase letters, digits, '.', '_' "
        "and '-')",
        members.Where(key), *id));
  }
  return ArchetypeReference{.id = std::move(*id)};
}

Result<ArchetypeBody> BodyOf(const JsonMembers& members) {
  auto value = members.Get("body");
  if (!value) return std::unexpected(value.error());
  const JsonMembers body(**value, members.Where("body"));
  if (body.Find("file") == nullptr) {
    return ReferenceOf(body, "model")
        .transform([](ArchetypeReference reference) {
          return ArchetypeBody(std::move(reference));
        });
  }
  if (auto only = body.Only({"file"}); !only) {
    return std::unexpected(only.error());
  }
  auto file = body.String("file");
  if (!file) return std::unexpected(file.error());
  if (!ArchetypeModelStem(*file)) {
    return std::unexpected(
        std::format("{} \"{}\" must be a .gltf file name of letters, digits, "
                    "'_' and '-' in the archetype's directory",
                    body.Where("file"), *file));
  }
  return ArchetypeBody(ArchetypeOwnModel{.file = std::move(*file)});
}

Result<std::optional<ArchetypeReference>> PartOf(const JsonMembers& members,
                                                 std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::nullopt;
  return ReferenceOf(JsonMembers(**value, members.Where(key)), "model");
}

Result<ArchetypeAnimation> AnimationOf(const JsonMembers& members,
                                       std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return ArchetypeAnimation();
  const JsonMembers animation(**value, members.Where(key));
  if (animation.Find("animation") != nullptr) {
    return ReferenceOf(animation, "animation")
        .transform([](ArchetypeReference reference) {
          return ArchetypeAnimation(std::move(reference));
        });
  }
  if (auto only = animation.Only({"bones", "bank"}); !only) {
    return std::unexpected(only.error());
  }
  SeqFile file;
  auto bones =
      animation.Integer("bones", 1, static_cast<std::int64_t>(kSeqMaxBones));
  if (!bones) return std::unexpected(bones.error());
  file.bones = static_cast<std::uint16_t>(*bones);
  auto bank = animation.Get("bank").and_then([&](const Json* bank_json) {
    return SeqBankOf(*bank_json, animation.Where("bank"));
  });
  if (!bank) return std::unexpected(bank.error());
  file.bank = std::move(*bank);
  return ArchetypeAnimation(std::move(file));
}

}  // namespace

ArchetypeHeader ArchetypeHeaderOf(
    const std::array<std::uint8_t, kZudIdentityBytes>& identity) noexcept {
  const auto& [model, blade, category, blade_material, shield, shield_material,
               movement, pad] = identity;
  return {.model_id = model,
          .blade_item_id = blade,
          .weapon_category = category,
          .weapon_material = blade_material,
          .shield = shield,
          .shield_material = shield_material,
          .movement_class = movement};
}

std::array<std::uint8_t, kZudIdentityBytes> ZudIdentityOf(
    const ArchetypeHeader& header) noexcept {
  return {header.model_id,        header.blade_item_id,
          header.weapon_category, header.weapon_material,
          header.shield,          header.shield_material,
          header.movement_class,  0};
}

JsonDocument ArchetypeHeaderJson(const ArchetypeHeaderDocument& header) {
  return HeaderJson(header);
}

std::expected<void, std::string> CheckArchetypeItems(
    const ArchetypeHeaderDocument& header, const ItemCatalog* items) {
  if (header.blade) {
    const auto blade =
        HeaderItem(*header.blade, ItemKind::kBlade, items, "blade");
    if (!blade) return std::unexpected(blade.error());
  }
  if (header.shield) {
    const auto shield =
        HeaderItem(*header.shield, ItemKind::kShield, items, "shield");
    if (!shield) return std::unexpected(shield.error());
  }
  return {};
}

std::expected<ArchetypeHeader, std::string> ResolveArchetypeHeader(
    const ArchetypeHeaderDocument& header, const ItemCatalog* items) {
  auto blade = ItemByte(header.blade, ItemKind::kBlade, 0, items, "blade");
  if (!blade) return std::unexpected(blade.error());
  auto shield = ItemByte(header.shield, ItemKind::kShield,
                         kArchetypeShieldItemOffset, items, "shield");
  if (!shield) return std::unexpected(shield.error());
  return ArchetypeHeader{.model_id = header.model_id,
                         .blade_item_id = *blade,
                         .weapon_category = header.weapon_category,
                         .weapon_material = header.weapon_material,
                         .shield = *shield,
                         .shield_material = header.shield_material,
                         .movement_class = header.movement_class};
}

std::expected<ArchetypeHeaderDocument, std::string> NameArchetypeHeader(
    const ArchetypeHeader& header, const ItemCatalog* items) {
  auto blade =
      ItemName(header.blade_item_id, ItemKind::kBlade, 0, items, "blade");
  if (!blade) return std::unexpected(blade.error());
  auto shield = ItemName(header.shield, ItemKind::kShield,
                         kArchetypeShieldItemOffset, items, "shield");
  if (!shield) return std::unexpected(shield.error());
  return ArchetypeHeaderDocument{.model_id = header.model_id,
                                 .blade = *std::move(blade),
                                 .weapon_category = header.weapon_category,
                                 .weapon_material = header.weapon_material,
                                 .shield = *std::move(shield),
                                 .shield_material = header.shield_material,
                                 .movement_class = header.movement_class};
}

std::optional<std::string_view> ArchetypeModelStem(
    std::string_view file) noexcept {
  if (!file.ends_with(kModelExtension)) return std::nullopt;
  const std::string_view stem =
      file.substr(0, file.size() - kModelExtension.size());
  const bool plain = !stem.empty() && std::ranges::all_of(stem, [](char value) {
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
           (value >= '0' && value <= '9') || value == '_' || value == '-';
  });
  return plain ? std::optional(stem) : std::nullopt;
}

JsonDocument ActorArchetypeJson(const ActorArchetypeDocument& document) {
  Json json = Json::object();
  json["schema"] = kActorArchetypeSchema;
  json["schema_version"] = kActorArchetypeSchemaVersion;
  json["source"] = document.source;
  json["source_sha256"] = document.source_sha256;
  json["header"] = HeaderJson(document.header);
  json["body"] = BodyJson(document.body);
  json["weapon"] = PartJson(document.weapon);
  json["shield"] = PartJson(document.shield);
  json["common_animation"] = AnimationJson(document.common_animation);
  json["battle_animation"] = AnimationJson(document.battle_animation);
  return json;
}

std::expected<ActorArchetypeDocument, std::string> ActorArchetypeOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only(
          {"schema", "schema_version", "source", "source_sha256", "header",
           "body", "weapon", "shield", "common_animation", "battle_animation"});
      !only) {
    return std::unexpected(only.error());
  }
  auto source = JsonSourceOf(members, where, kActorArchetypeSchema,
                             kActorArchetypeSchemaVersion);
  if (!source) return std::unexpected(source.error());
  ActorArchetypeDocument document;
  document.source = std::move(source->source);
  document.source_sha256 = std::move(source->source_sha256);
  auto header = HeaderOf(members);
  if (!header) return std::unexpected(header.error());
  document.header = *header;
  auto body = BodyOf(members);
  if (!body) return std::unexpected(body.error());
  document.body = std::move(*body);
  auto weapon = PartOf(members, "weapon");
  if (!weapon) return std::unexpected(weapon.error());
  document.weapon = std::move(*weapon);
  auto shield = PartOf(members, "shield");
  if (!shield) return std::unexpected(shield.error());
  document.shield = std::move(*shield);
  auto common = AnimationOf(members, "common_animation");
  if (!common) return std::unexpected(common.error());
  document.common_animation = std::move(*common);
  auto battle = AnimationOf(members, "battle_animation");
  if (!battle) return std::unexpected(battle.error());
  document.battle_animation = std::move(*battle);
  return document;
}

std::expected<void, std::string> ValidateActorAnimationBinding(
    const ActorArchetypeDefinition& archetype, const SeqFile& animation) {
  if (!archetype.body) {
    return std::unexpected(std::format("{}: missing body", archetype.id));
  }
  const auto bones = archetype.body->shp.bones.size();
  if (animation.bones != bones) {
    return std::unexpected(
        std::format("{}: animation has {} bones; the body has {}", archetype.id,
                    animation.bones, bones));
  }
  if (auto valid = ValidateSeqBank(animation.bank, bones); !valid) {
    return std::unexpected(std::format("{}: {}", archetype.id, valid.error()));
  }
  return {};
}

}  // namespace VS::Content
