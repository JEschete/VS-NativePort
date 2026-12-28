#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/EndingArt.hpp"
#include "Content/FileFonts.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Content/TitleImages.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/CreditsTimelineConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/SaveScreenConversion.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Name = std::string_view;
using Json = Content::JsonDocument;
using Bytes = std::vector<std::byte>;
using Output = Content::ConversionOutput;
using Check = std::expected<void, std::string>;
namespace fs = std::filesystem;

struct TitlePage {
  Name old_stem;
  Name old_label;
  Name id;
};
constexpr std::array kPages{
    TitlePage{"save-menu-font-0", "Save menu font page 0",
              Content::kTitlePrimaryFont},
    TitlePage{"save-menu-font-1", "Save menu font page 1",
              Content::kTitleSecondaryFont},
    TitlePage{"save-menu-ui-0", "Save menu UI page 0",
              Content::kTitleSaveIcons},
    TitlePage{"save-menu-ui-1", "Save menu UI page 1",
              Content::kTitleSaveLabels},
};

std::string OldIllustration(std::size_t index) {
  return std::format("illustration-{:02}", index + 1);
}

struct Upgrade {
  const fs::path& root;
  const Content::ConversionManifest& previous;
  SourceHashes hashes;
  std::map<std::string, Bytes> files;

  std::expected<Json, std::string> Read(Name path) const {
    auto data = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!data) return std::unexpected(data.error());
    return Content::ParseJsonText(*data, path);
  }

  const Bytes& Stage(Name path, const std::string& text) {
    const auto bytes = std::as_bytes(std::span(text));
    auto& data = files[std::string(path)];
    data.assign(bytes.begin(), bytes.end());
    return data;
  }
};

Check RenameHolds(Json& document) {
  auto holds = document.find("hold_frames");
  auto events = document.find("events");
  if (!document.contains("schema_version") ||
      document.at("schema_version") != 1 || holds == document.end() ||
      !holds->is_object() ||
      holds->size() != Content::kCreditsIllustrationCount ||
      events == document.end() || !events->is_array()) {
    return std::unexpected("expected a version 1 credits timeline");
  }
  Json named = Json::object();
  std::map<std::string, std::string> identities;
  for (std::size_t i = 0; i < Content::kCreditsIllustrationCount; ++i) {
    const auto old = OldIllustration(i);
    const auto value = holds->find(old);
    if (value == holds->end()) {
      return std::unexpected("missing hold for " + old);
    }
    const auto id = Content::CreditsIllustrationIdentity(i);
    named[id] = *value;
    identities.emplace(old, id);
  }
  for (auto& event : *events) {
    auto ref = event.find("illustration");
    if (ref == event.end()) continue;
    if (!ref->is_string()) {
      return std::unexpected("invalid credits illustration reference");
    }
    const auto found = identities.find(ref->get_ref<const std::string&>());
    if (found == identities.end()) {
      return std::unexpected("unknown credits illustration " + ref->dump());
    }
    *ref = found->second;
  }
  *holds = std::move(named);
  document["schema_version"] = Content::kCreditsTimelineSchemaVersion;
  if (!document.contains("display_name") ||
      document["display_name"] == "Asset ENDING/ENDING.PRG") {
    document["display_name"] = "Staff roll text, illustrations and timing";
  }
  return {};
}

Check UpgradeTimeline(Upgrade& upgrade, const Output& output) {
  if (output.id != Content::kCreditsTimelineOutputId ||
      output.source != Content::kCreditsTimelineSource ||
      output.files != std::vector<std::string>{
                          std::string(Content::kCreditsTimelinePath),
                          std::string(Content::kCreditsTimelineSchemaPath),
                          std::string(kCreditsTimelineImportPath)}) {
    return std::unexpected("unexpected credits timeline ownership");
  }
  auto document = upgrade.Read(Content::kCreditsTimelinePath);
  if (!document) return std::unexpected(document.error());
  if (auto named = RenameHolds(*document); !named) {
    return named;
  }
  const auto& staged = upgrade.Stage(Content::kCreditsTimelinePath,
                                     Content::FormatJsonText(*document) + "\n");
  auto timeline = Content::ParseCreditsTimeline(staged);
  if (!timeline) return std::unexpected(timeline.error());
  upgrade.Stage(Content::kCreditsTimelineSchemaPath,
                Content::FormatCreditsTimelineSchema());
  return {};
}

Check UpgradeFont(Upgrade& upgrade, const Output& output) {
  const auto& font = Content::kTitleFileFont;
  if (output.source != font.source || output.files.size() != 1 ||
      output.files.front() != font.path ||
      !upgrade.previous.Find("image.title.save-menu-font-0")) {
    return std::unexpected("unexpected title file font ownership");
  }
  auto doc = upgrade.Read(font.path);
  if (!doc) return std::unexpected(doc.error());
  if (!doc->contains("image") ||
      doc->at("image") != "image.title.save-menu-font-0") {
    return std::unexpected(
        "title file font: expected the original primary atlas");
  }
  (*doc)["image"] = font.image;
  const auto& staged =
      upgrade.Stage(font.path, Content::FormatJsonText(*doc) + "\n");
  auto parsed = Content::ParseVariableFont(staged, font);
  if (!parsed) return std::unexpected(parsed.error());
  return {};
}

struct Artwork {
  Name id;
  Name label;
  std::string old_label;
  Name source;
  Name converter;
};

std::expected<Artwork, std::string> ArtworkOf(Name id) {
  for (const auto& page : kPages) {
    if (id != std::format("image.title.{}", page.old_stem)) continue;
    const auto* image = Content::TitleImageById(page.id);
    if (!image) {
      return std::unexpected("unknown title page " + std::string(page.id));
    }
    return Artwork{image->id, image->display_name, std::string(page.old_label),
                   Content::kTitleImageSource,
                   Content::kTitleImageConverterName};
  }
  if (const auto* image = Content::TitleImageById(id)) {
    return Artwork{id,
                   image->display_name,
                   {},
                   Content::kTitleImageSource,
                   Content::kTitleImageConverterName};
  }
  const auto* image = Content::EndingArtById(id);
  std::string old_label;
  for (std::size_t i = 0; !image && i < Content::kEndingIllustrationCount;
       ++i) {
    if (id == "image.ending." + OldIllustration(i)) {
      image = Content::EndingIllustration(i);
      old_label = std::format("Ending illustration {}", i + 1);
    }
  }
  if (!image) return std::unexpected("unknown UI artwork " + std::string(id));
  return Artwork{image->id, image->display_name, std::move(old_label),
                 image->source,
                 image->source == Content::kEndingArtSource
                     ? Content::kEndingArtConverterName
                     : Content::kEndingIllustrationConverterName};
}

std::string ImagePath(Name id) {
  return std::format("textures/{}/{}",
                     id.starts_with("image.title.") ? "title" : "ending",
                     id.substr(id.rfind('.') + 1));
}

Check StageSidecar(Upgrade& upgrade, const Output& old, const Artwork& art,
                   Name path, Name target) {
  auto doc = upgrade.Read(path);
  if (!doc) return std::unexpected(doc.error());
  auto label = doc->find("display_name");
  if (label == doc->end() || *label == art.old_label ||
      *label == std::format("Asset {} - texture {}", old.source, old.id)) {
    (*doc)["display_name"] = art.label;
  }
  (*doc)["id"] = art.id;
  auto& origin = doc->at("provenance");
  if (origin.contains("preview_palette")) {
    auto& preview = origin.at("preview_palette").at("image");
    if (preview == "image.title.save-menu-font-1") {
      preview = Content::kTitleSecondaryFont;
    }
  }
  upgrade.Stage(target, Content::FormatJsonText(*doc) + "\n");
  return {};
}

Check UpgradeImage(Upgrade& upgrade, Output& output) {
  auto art = ArtworkOf(output.id);
  if (!art) return std::unexpected(art.error());
  if (output.source != art->source || output.converter != art->converter ||
      (art->id != output.id && upgrade.previous.Find(art->id))) {
    return std::unexpected(output.id + ": conflicting artwork owner");
  }
  auto image = Content::LoadConvertedImageById(upgrade.root, upgrade.previous,
                                               output.id);
  if (!image) return std::unexpected(image.error());
  auto& preview = image->provenance.preview_palette;
  if (preview && preview->image == "image.title.save-menu-font-1") {
    preview->image = Content::kTitleSecondaryFont;
  }
  if (auto valid = CheckUiArtwork(art->id, *image); !valid) {
    return valid;
  }
  const auto from = ImagePath(output.id);
  const auto to = ImagePath(art->id);
  for (auto& path : output.files) {
    if (!path.starts_with(from)) {
      return std::unexpected(output.id + ": unexpected path " + path);
    }
    const auto suffix = Name(path).substr(from.size());
    if (suffix != Content::kImageSidecarSuffix &&
        suffix != Content::kImagePngSuffix &&
        suffix != Content::kImagePalettesSuffix &&
        suffix != Content::kImageStpSuffix) {
      return std::unexpected(output.id + ": unexpected artwork file " + path);
    }
    const auto target = to + std::string(suffix);
    if (suffix == Content::kImageSidecarSuffix) {
      auto result = StageSidecar(upgrade, output, *art, path, target);
      if (!result) return result;
    } else if (path != target) {
      auto data = ReadFileBytes(upgrade.root / Platform::Utf8Path(path));
      if (!data) return std::unexpected(data.error());
      upgrade.files.emplace(target, std::move(*data));
    }
    path = target;
  }
  output.id = art->id;
  return CheckAuthoringOwnership(upgrade.previous, upgrade.root, output, false);
}

Check UpgradeSaveLabel(Upgrade& upgrade, Output& output) {
  const bool font = output.id == Content::kSaveFontImageId;
  const bool icons = output.id == Content::kSaveFileIconsId;
  const auto path =
      std::format("{}/{}{}", Content::kSaveScreenImageDirectory,
                  Name(output.id).substr(output.id.rfind('.') + 1),
                  Content::kImageSidecarSuffix);
  if (output.converter != (font ? Content::kSaveTextConverter
                                : Content::kSaveScreenConverter.name) ||
      !std::ranges::contains(output.files, path) ||
      output.source != (font ? Content::kTitleImageSource
                             : Content::kSaveScreenDataSource)) {
    return std::unexpected(output.id + ": unexpected save artwork owner");
  }
  auto image = Content::LoadConvertedImageById(upgrade.root, upgrade.previous,
                                               output.id);
  if (!image) return std::unexpected(image.error());
  auto doc = upgrade.Read(path);
  if (!doc) return std::unexpected(doc.error());
  const auto label = doc->find("display_name");
  if (label == doc->end() || *label == std::format("Asset {} - texture {}",
                                                   output.source, output.id)) {
    const auto screen = icons ? kFileIconsLabel : kLocationPalettesLabel;
    (*doc)["display_name"] = font ? kSaveFontLabel : screen;
  }
  if (font) {
    output.note = kSaveFontOrigin;
    auto& origin = doc->at("provenance");
    if (origin.contains("note") &&
        origin.at("note") == std::string(kSaveFontOrigin) +
                                 " Remaining TITLE font banks/images and "
                                 "SYSTEM.DAT are not converted.") {
      origin["note"] = kSaveFontOrigin;
    }
  }
  upgrade.Stage(path, Content::FormatJsonText(*doc) + "\n");
  return {};
}

Check Prepare(Upgrade& upgrade, Output& output) {
  const bool save = output.converter == Content::kSaveTextConverter ||
                    output.converter == Content::kSaveScreenConverter.name;
  if (save && output.id != Content::kSaveFontImageId &&
      output.id != Content::kSaveLocationPalettesId &&
      output.id != Content::kSaveFileIconsId) {
    return {};
  }
  if (output.converter == Content::kFileFontConverter.name &&
      output.id != Content::kTitleFileFont.id) {
    return {};
  }
  if (auto owned = CheckAuthoringOwnership(upgrade.previous, upgrade.root,
                                           output, false);
      !owned) {
    return owned;
  }
  auto hash = upgrade.hashes.Of(output.source);
  if (!hash) return std::unexpected(hash.error());
  if (*hash != output.source_sha256 || !output.alias_of.empty() ||
      output.unreferenced || !output.dependencies.empty()) {
    return std::unexpected(output.id + ": stale or conflicting UI source");
  }
  if (save) return UpgradeSaveLabel(upgrade, output);
  if (output.converter == Content::kCreditsTimelineConverter.name) {
    return UpgradeTimeline(upgrade, output);
  }
  if (output.converter == Content::kFileFontConverter.name) {
    return UpgradeFont(upgrade, output);
  }
  return UpgradeImage(upgrade, output);
}
}  // namespace

std::expected<void, std::string> CheckUiArtwork(
    std::string_view id, const Content::ImageDocument& image) {
  if (const auto* title = Content::TitleImageById(id)) {
    if (title->layout == Content::TitleImageLayout::kPixelsOnly) {
      const auto& preview = image.provenance.preview_palette;
      if (!preview || preview->image != title->preview_image ||
          preview->row != title->preview_row || preview->entry != 0) {
        return std::unexpected(std::string(id) + ": invalid preview palette");
      }
    }
    return Content::CheckTitleImage(*title, image.image);
  }
  const auto* art = Content::EndingArtById(id);
  if (!art) return std::unexpected("unknown ending artwork " + std::string(id));
  auto refusal = Content::EndingImageRefusal(*art, image.image);
  if (!refusal.empty()) return std::unexpected(std::move(refusal));
  return {};
}

std::expected<void, std::string> UpgradeUiImageAuthoring(const fs::path& root) {
  auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous) return {};
  const auto& manifest = **previous;
  Upgrade upgrade{root, manifest, SourceHashes(root), {}};
  using Version = Content::ConverterVersion;
  constexpr std::array kConverters{
      Version{Content::kTitleImageConverterName,
              Content::kTitleImageConverterVersion},
      Version{Content::kEndingArtConverterName,
              Content::kEndingArtConverterVersion},
      Version{Content::kEndingIllustrationConverterName,
              Content::kEndingIllustrationConverterVersion},
      Content::kCreditsTimelineConverter,
      Content::kFileFontConverter,
      Version{Content::kSaveTextConverter, 1},
      Content::kSaveScreenConverter};
  std::vector<ConverterBatch> batches;
  const auto* prompt = manifest.Find(Content::kSaveFontImageId);
  const bool numbered_pages =
      manifest.Find("image.title.save-menu-font-0") != nullptr;
  for (const auto& converter : kConverters) {
    const auto version = manifest.converters.find(converter.name);
    if (version == manifest.converters.end()) continue;
    const bool companion = converter.name == Content::kFileFontConverter.name ||
                           converter.name == Content::kSaveTextConverter ||
                           converter.name == Content::kSaveScreenConverter.name;
    if (companion) {
      if (!numbered_pages && !(converter.name == Content::kSaveTextConverter &&
                               prompt && prompt->note != kSaveFontOrigin)) {
        continue;
      }
      if (converter.name == Content::kSaveScreenConverter.name &&
          version->second == 1) {
        continue;
      }
      if (version->second != converter.version) {
        return std::unexpected("unsupported companion version: " +
                               std::string(converter.name));
      }
    } else if (version->second == converter.version) {
      continue;
    } else if (version->second != 1) {
      return std::unexpected("unsupported UI converter " +
                             std::string(converter.name));
    }
    auto batch = StartBatch(manifest, converter.name, converter.version, false);
    for (const auto& old : manifest.outputs) {
      if (old.converter != converter.name) continue;
      auto& output = batch.outputs.emplace_back(old);
      if (auto result = Prepare(upgrade, output); !result) {
        return result;
      }
    }
    if (!batch.outputs.empty() &&
        ((converter.name == Content::kTitleImageConverterName &&
          batch.outputs.size() != Content::TitleImages().size()) ||
         (converter.name == Content::kEndingArtConverterName &&
          batch.outputs.size() != Content::kEndingEmbeddedArtCount))) {
      return std::unexpected("incomplete UI artwork set: " +
                             std::string(converter.name));
    }
    batches.push_back(std::move(batch));
  }
  if (batches.empty()) return {};
  std::vector<OutputBytes> files;
  for (const auto& [path, data] : upgrade.files) files.push_back({path, data});
  auto published = PublishPreparedBatches(root, manifest, batches, files);
  if (!published) return std::unexpected(published.error());
  return {};
}
}  // namespace VS::Extract
