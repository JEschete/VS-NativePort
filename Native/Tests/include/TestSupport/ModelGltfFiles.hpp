#pragma once

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "TestSupport/ModelFixtures.hpp"

// A character glTF as its author edits it, read as production reads it. The
// character model and SEQ bank cold reads share these (ShpColdReadTests.cpp,
// SeqColdReadTests.cpp).
namespace VS::test_support {

inline constexpr std::string_view kModelPayload = "/asset/extras/vs";

// A model's glTF and where its files are.
struct ModelFiles {
  std::filesystem::path directory;
  std::string stem;
  Content::JsonDocument gltf;
};

[[nodiscard]] inline ModelFiles ModelFilesOf(const Content::DataStore& store,
                                             const std::string& id) {
  const Content::ConversionOutput* const output =
      store.Conversions() != nullptr ? store.Conversions()->Find(id) : nullptr;
  REQUIRE(output != nullptr);
  const auto gltf = std::ranges::find_if(
      output->files,
      [](const std::string& file) { return file.ends_with(".gltf"); });
  REQUIRE(gltf != output->files.end());
  const std::filesystem::path path = store.Root() / *gltf;
  return {.directory = path.parent_path(),
          .stem = path.stem().string(),
          .gltf = Required(Content::ParseJsonText(ReadModel(path), id))};
}

// The model the files hold with `gltf` in place of the glTF, as production
// reads it; it writes back to `gltf`'s payload without its asset label.
[[nodiscard]] inline std::shared_ptr<const Content::ShpModelDocument>
DecodedModel(const ModelFiles& files, const Content::JsonDocument& gltf) {
  const std::string text = Content::FormatJsonText(gltf);
  const auto bytes = std::as_bytes(std::span(text));
  const Content::ImageFileReader directory =
      Content::DirectoryFileReader(files.directory);
  const std::string name = files.stem + ".gltf";
  const Content::ImageFileReader read =
      [&](const std::string& file) -> Content::ImageFileBytes {
    if (file == name) return std::vector<std::byte>(bytes.begin(), bytes.end());
    return directory(file);
  };
  auto model = std::make_shared<const Content::ShpModelDocument>(
      Required(Content::DecodeShpModelFiles(files.stem, read)));
  Content::JsonDocument payload =
      gltf.at(Content::JsonDocument::json_pointer(std::string(kModelPayload)));
  payload.erase("display_name");
  std::optional<std::size_t> sound;
  if (!payload.at("sound").is_null()) {
    sound = payload.at("sound").get<std::size_t>();
  }
  CHECK(Content::ShpModelPayload(*model, sound) == payload);
  return model;
}

}  // namespace VS::test_support
