#pragma once

#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Content/JsonText.hpp"

namespace VS::test_support {
inline void ApplyColdReadJsonEdits(Content::JsonDocument& document,
                                   const Content::JsonDocument& record) {
  using JsonPointer = Content::JsonDocument::json_pointer;
  const auto owner = record.at("record").get<std::string>();
  REQUIRE(document.contains(JsonPointer(owner)));
  REQUIRE(!record.at("edits").empty());
  for (const Content::JsonDocument& edit : record.at("edits")) {
    const auto pointer = edit.at("pointer").get<std::string>();
    CAPTURE(pointer);
    CHECK(pointer.starts_with(owner + "/"));
    REQUIRE(document.contains(JsonPointer(pointer)));
    Content::JsonDocument& value = document.at(JsonPointer(pointer));
    REQUIRE(edit.at("to") != edit.at("from"));
    REQUIRE(value == edit.at("from"));
    value = edit.at("to");
  }
}
}  // namespace VS::test_support
