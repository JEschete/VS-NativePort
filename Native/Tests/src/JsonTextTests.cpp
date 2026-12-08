#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/JsonText.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace content = VS::Content;
using Json = content::JsonDocument;
using VS::test_support::Required;

Json Read(std::string_view text) {
  return Required(content::ParseJsonText(
      std::as_bytes(std::span(text.data(), text.size())), "sample.json"));
}
}  // namespace

TEST_CASE("Native JSON assembly preserves ordered values and duplicate keys",
          "[content-json]") {
  const std::string_view text = GENERATE(
      R"({"z":{"payload":[1,{"b":2,"a":3}]},"a":[],"z":{"last":true},"b":null})",
      R"([null,true,false,-9223372036854775808,18446744073709551615,-0.0,1e20])",
      R"({"escaped\u006bey":"\u0000\uD834\uDD1E","":{"empty":{}}})",
      R"([[[[{"deep":{"key":[{"value":[]}]},"next":{}}]]]])", R"("scalar")",
      "0", "-0", "-1", "1.0", "null", "[]", "{}");
  const auto original = Json::parse(text);
  const auto parsed = Read(text);
  CHECK(parsed.type() == original.type());
  CHECK(parsed.dump() == original.dump());
  CHECK(content::FormatJsonText(parsed) == content::FormatJsonText(original));
}

TEST_CASE("Native JSON assembly refuses malformed or incomplete documents",
          "[content-json]") {
  const std::string_view text =
      GENERATE("", "{", R"({"a":})", R"({"a":1,})", "[1,]", "true false",
               "/*comment*/{}", R"("\uD800")", R"("\uDC00")", "01", "1e9999",
               "\"\xFF\"");
  const auto parsed = content::ParseJsonText(
      std::as_bytes(std::span(text.data(), text.size())), "broken.json");
  REQUIRE_FALSE(parsed.has_value());
  CHECK(parsed.error() == "broken.json is not valid JSON");
}

TEST_CASE("Native JSON assembly retains large nested members while adding keys",
          "[content-json]") {
  Json payload = Json::array();
  for (int index = 0; index < 256; ++index) {
    payload.push_back(Json{{"index", index}, {"samples", {index, -index}}});
  }
  Json expected = Json::object();
  auto& members = expected.get_ref<Json::object_t&>();
  members.reserve(32);
  expected["payload"] = std::move(payload);
  for (int index = 0; index < 31; ++index) {
    expected[std::format("member-{}", index)] =
        Json{{"nested", {{"value", index}}}};
  }
  const auto text = content::FormatJsonText(expected);
  const auto parsed = Read(text);
  CHECK(parsed.dump() == expected.dump());
  CHECK(content::FormatJsonText(parsed) == text);
}
