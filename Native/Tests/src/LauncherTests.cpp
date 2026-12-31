#include <Windows.h>
#include <winioctl.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Launcher/Setup.hpp"
#include "Launcher/Updates.hpp"
#include "Platform/App.hpp"
#include "Platform/Paths.hpp"
#include "nlohmann/json.hpp"

namespace {
namespace fs = std::filesystem;
namespace Launcher = VS::Launcher;
struct LauncherFixture {
  fs::path root =
      fs::temp_directory_path() /
      ("vs-launcher-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count())) /
      VS::Platform::Utf8Path("paths with spaces \xE6\xB8\xAC\xE8\xA9\xA6");
  fs::path cue = root / "game.cue";
  fs::path image = root / "game image.bin";

  LauncherFixture() {
    fs::create_directories(root);
    std::ofstream(image, std::ios::binary) << "synthetic disc";
    Cue("FILE \"game image.bin\" BINARY\n"
        " TRACK 01 MODE2/2352\n INDEX 01 00:00:00\n");
  }
  ~LauncherFixture() {
    try {
      std::error_code error;
      fs::remove_all(root.parent_path(), error);
    } catch (const std::exception& error) {
      std::fputs(error.what(), stderr);
    }
  }
  void Cue(const std::string& text) const { std::ofstream(cue) << text; }
  void Ready(int version = Launcher::kAssetPipelineVersion) const {
    fs::create_directories(root / "assets");
    std::ofstream(root / "assets" / "data.bin", std::ios::binary) << "data";
    Json(root / "assets" / "launcher-assets.json",
         {{"version", version},
          {"source",
           {{"image",
             VS::Platform::PathText(fs::absolute(image).lexically_normal())},
            {"bytes", fs::file_size(image)},
            {"modified", fs::last_write_time(image).time_since_epoch().count()},
            {"sha256", std::string(Launcher::kSupportedDiscSha256)}}},
          {"files", {{{"path", "data.bin"}, {"bytes", std::uintmax_t{4}}}}}});
  }
  void Import(const fs::path& tree, std::string_view text = "data") const {
    fs::create_directories(tree / "catalogs");
    std::ofstream(tree / "catalogs" / "items.csv") << text;
    std::ofstream(tree / "second.bin") << "second";
    fs::create_directories(tree / ".cache");
    std::ofstream(tree / ".cache" / "catalog.sqlite") << "old cache";
    REQUIRE(Launcher::WriteImportedAssetInventory(
        tree, {.image = image,
               .sha256 = std::string(Launcher::kSupportedDiscSha256),
               .read_lock = {}}));
  }
  static void Json(const fs::path& path, const nlohmann::json& json) {
    std::ofstream(path) << json.dump();
  }
  static std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
  }
};
}  // namespace

TEST_CASE("Windows processes use UTF-8 for narrow multimedia APIs",
          "[launcher][platform]") {
  CHECK(GetACP() == CP_UTF8);
}

TEST_CASE("Launcher reads the latest release version and page",
          "[launcher][updates]") {
  const auto release = Launcher::ParseLatestRelease(
      R"({"tag_name":"0.0.9","name":"Alpha","html_url":)"
      R"("https://github.com/JEschete/VS-NativePort/releases/tag/0.0.9"})");
  REQUIRE(release.has_value());
  CHECK(release->version == "0.0.9");
  CHECK(release->url ==
        "https://github.com/JEschete/VS-NativePort/releases/tag/0.0.9");
}

TEST_CASE("Launcher rejects an unusable latest release response",
          "[launcher][updates]") {
  constexpr auto kPage =
      "https://github.com/JEschete/VS-NativePort/releases/tag/0.0.9";
  const auto body = [](const nlohmann::json& tag, const nlohmann::json& url) {
    return nlohmann::json{{"tag_name", tag}, {"html_url", url}}.dump();
  };
  const auto response = GENERATE_COPY(
      std::string("not json"), std::string("{}"), std::string("[]"),
      body(9, kPage), body("", kPage), body("Alpha-Testing", kPage),
      body("0.0.9", nullptr), body("0.0.9", "https://example.com/0.0.9"),
      body("0.0.9", "http://github.com/JEschete/VS-NativePort/releases/x"),
      body("0.0.9",
           "https://github.com/JEschete/VS-NativePort.evil/releases/x"));
  CAPTURE(response);
  CHECK_FALSE(Launcher::ParseLatestRelease(response).has_value());
}

TEST_CASE("Launcher compares release versions numerically",
          "[launcher][updates]") {
  using enum Launcher::UpdateStatus;
  struct Row {
    const char* installed;
    const char* latest;
    Launcher::UpdateStatus status;
  };
  const auto row = GENERATE(
      Row{"0.0.8", "0.0.9", kAvailable}, Row{"0.0.9", "0.0.9", kCurrent},
      Row{"0.0.9", "0.0.10", kAvailable}, Row{"0.0.10", "0.0.9", kCurrent},
      Row{"v0.0.9", "0.0.9", kCurrent}, Row{"1.0", "1.0.0", kCurrent},
      Row{"1.0", "1.0.1", kAvailable}, Row{"", "0.0.9", kUnknownInstalled},
      Row{"alpha-2026-10-30-r4", "0.0.9", kUnknownInstalled},
      Row{"99999999999999999999999.0", "0.0.9", kUnknownInstalled});
  CAPTURE(row.installed, row.latest);
  CHECK(Launcher::CompareRelease(row.installed, row.latest) == row.status);
}

TEST_CASE("Launcher reads its version from the packaged release manifest",
          "[launcher][updates]") {
  const LauncherFixture fixture;
  const auto manifest = fixture.root / "release.json";
  CHECK(Launcher::InstalledVersion(fixture.root).empty());

  // package-release.ps1 writes this file with a UTF-8 BOM.
  std::ofstream(manifest, std::ios::binary)
      << "\xEF\xBB\xBF{\"version\":\"0.0.9\"}";
  CHECK(Launcher::InstalledVersion(fixture.root) == "0.0.9");

  std::ofstream(manifest, std::ios::binary) << "{\"version\":9}";
  CHECK(Launcher::InstalledVersion(fixture.root).empty());

  std::ofstream(manifest, std::ios::binary) << "damaged";
  CHECK(Launcher::InstalledVersion(fixture.root).empty());
}

namespace {
std::string PackageSha256() {
  return "3b9dbdf03a7fe067bffb52b4ce3d3708e2f9fe6f44d4cd523335f5f3f065ab90";
}

std::string PackageUrl() {
  return "https://github.com/JEschete/VS-NativePort/releases/download/0.0.9/"
         "VS-NativePort-0.0.9-win-x64.zip";
}

nlohmann::json PackageAsset() {
  return {{"name", "VS-NativePort-0.0.9-win-x64.zip"},
          {"state", "uploaded"},
          {"size", 6295410},
          {"digest", "sha256:" + PackageSha256()},
          {"browser_download_url", PackageUrl()}};
}

std::string ReleaseWith(const nlohmann::json& assets) {
  return nlohmann::json{
      {"tag_name", "0.0.9"},
      {"html_url",
       "https://github.com/JEschete/VS-NativePort/releases/tag/0.0.9"},
      {"assets", assets}}
      .dump();
}

std::string Contents(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), {}};
}

// A disposable install folder and staged package, shaped like real releases.
struct UpdateFixture {
  fs::path root =
      fs::temp_directory_path() /
      ("vs-update-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::path install = root / "install";
  fs::path stage = install / Launcher::kUpdateStagingDirectory;
  fs::path backup = install / Launcher::kUpdateBackupDirectory;

  UpdateFixture() { fs::create_directories(install); }
  ~UpdateFixture() {
    try {
      std::error_code error;
      fs::remove_all(root, error);
    } catch (const std::exception& failure) {
      // A leftover temporary folder does not change any test's result.
      std::fprintf(stderr, "update fixture left files: %s\n", failure.what());
    }
  }
  static std::vector<std::string> Required() {
    return {"VS.Launcher.exe", "VS.Desktop.exe", "VS.Extract.exe", "SDL3.dll",
            "dav1d.dll",       "sfizz.dll",      "webm.dll",       "chdr.dll"};
  }
  // Writes each file as `tag path` and a matching release.json manifest.
  static void Package(const fs::path& directory, const std::string& version,
                      const std::string& tag,
                      const std::vector<std::string>& extra = {}) {
    auto names = Required();
    names.insert(names.end(), extra.begin(), extra.end());
    auto files = nlohmann::json::array();
    for (const auto& name : names) {
      const auto path = directory / name;
      fs::create_directories(path.parent_path());
      std::ofstream(path, std::ios::binary) << tag << ' ' << name;
      files.push_back(
          {{"path", name}, {"sha256", *Launcher::Sha256File(path)}});
    }
    std::ofstream(directory / "release.json", std::ios::binary)
        << nlohmann::json{{"version", version}, {"files", files}}.dump();
  }
  // Rewrites one manifest entry after Package, to build invalid packages.
  void EditManifest(const std::function<void(nlohmann::json&)>& edit) const {
    auto manifest = nlohmann::json::parse(Contents(stage / "release.json"));
    edit(manifest);
    std::ofstream(stage / "release.json", std::ios::binary) << manifest.dump();
  }
};
}  // namespace

// Opt-in: reads the real published 0.0.8 package from GitHub.
TEST_CASE("Launcher downloads a real package and checks GitHub's checksum",
          "[.network]") {
  const UpdateFixture fixture;
  Launcher::LatestRelease release;
  release.version = "0.0.8";
  release.asset_url =
      "https://github.com/JEschete/VS-NativePort/releases/download/0.0.8/"
      "VS-NativePort-alpha-2026-10-30-r4-win-x64.zip";
  release.asset_bytes = 6295410;
  release.asset_sha256 =
      "3B9DBDF03A7FE067BFFB52B4CE3D3708E2F9FE6F44D4CD523335F5F3F065AB90";
  const auto file = fixture.root / "package.zip";
  const auto result = Launcher::DownloadReleasePackage(release, file, {});
  INFO((result ? std::string{} : result.error()));
  CHECK(result.has_value());
  CHECK(fs::file_size(file) == release.asset_bytes);

  release.asset_sha256 = std::string(64, '0');
  CHECK_FALSE(Launcher::DownloadReleasePackage(release, file, {}));
}

// Opt-in: checks a real packaged ZIP named by VS_UPDATE_TEST_ZIP.
TEST_CASE("Launcher can stage a real release package", "[.package]") {
  std::vector<wchar_t> path(MAX_PATH);
  const auto length =
      GetEnvironmentVariableW(L"VS_UPDATE_TEST_ZIP", path.data(), MAX_PATH);
  REQUIRE(length > 0);
  const UpdateFixture fixture;
  const auto extracted =
      Launcher::ExtractRelease(fs::path(path.data()), fixture.stage);
  INFO((extracted ? std::string{} : extracted.error()));
  REQUIRE(extracted.has_value());
  const auto version = Launcher::InstalledVersion(fixture.stage);
  CAPTURE(version);
  const auto verified = Launcher::VerifyStagedRelease(fixture.stage, version);
  INFO((verified ? std::string{} : verified.error()));
  CHECK(verified.has_value());
  const std::vector<std::string> self_check{
      VS::Platform::PathText(fixture.stage / "VS.Launcher.exe"),
      "--self-check"};
  CHECK(VS::Platform::RunProcess(self_check) == 0);
}

TEST_CASE("Launcher selects the release package it can verify",
          "[launcher][updates][install]") {
  auto decoy = PackageAsset();
  decoy["name"] = "VS-NativePort-0.0.9-source.zip";
  const auto release = Launcher::ParseLatestRelease(
      ReleaseWith(nlohmann::json::array({decoy, PackageAsset()})));
  REQUIRE(release.has_value());
  CHECK(release->asset_url == PackageUrl());
  CHECK(release->asset_bytes == 6295410);
  CHECK(release->asset_sha256 ==
        "3B9DBDF03A7FE067BFFB52B4CE3D3708E2F9FE6F44D4CD523335F5F3F065AB90");
}

TEST_CASE("Launcher will not auto-install a package it cannot verify",
          "[launcher][updates][install]") {
  const auto with = [](const char* key, const nlohmann::json& value) {
    auto asset = PackageAsset();
    asset[key] = value;
    return asset;
  };
  auto no_digest = PackageAsset();
  no_digest.erase("digest");
  const auto asset = GENERATE_COPY(
      no_digest, with("name", "VS-NativePort-0.0.8-win-x64.zip"),
      with("state", "starter"), with("size", 0),
      with("size", std::uint64_t{1} << 40), with("digest", "sha256:abc"),
      with("digest", "md5:" + PackageSha256()),
      with("browser_download_url", "https://example.com/package.zip"),
      with("browser_download_url",
           "https://github.com/Other/VS-NativePort/releases/download/0.0.9/"
           "VS-NativePort-0.0.9-win-x64.zip"));
  CAPTURE(asset.dump());
  const auto release =
      Launcher::ParseLatestRelease(ReleaseWith(nlohmann::json::array({asset})));
  REQUIRE(release.has_value());
  CHECK(release->version == "0.0.9");
  CHECK(release->asset_url.empty());
}

TEST_CASE("Launcher accepts a complete staged release",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  UpdateFixture::Package(fixture.stage, "0.0.9", "new", {"licenses/a.txt"});
  const auto result = Launcher::VerifyStagedRelease(fixture.stage, "0.0.9");
  INFO((result ? std::string{} : result.error()));
  CHECK(result.has_value());
}

TEST_CASE("Launcher rejects a staged release that does not match its manifest",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  UpdateFixture::Package(fixture.stage, "0.0.9", "new");
  const auto bad_path = [&](const char* path) {
    fixture.EditManifest(
        [&](nlohmann::json& manifest) { manifest["files"][0]["path"] = path; });
  };
  const auto defect =
      GENERATE(as<std::string>{}, "wrong version", "changed file",
               "missing file", "unlisted file", "parent path", "absolute path",
               "stream path", "required file not listed", "damaged manifest");
  CAPTURE(defect);
  std::string version = "0.0.9";
  if (defect == "wrong version") {
    version = "0.0.10";
  } else if (defect == "changed file") {
    std::ofstream(fixture.stage / "SDL3.dll", std::ios::binary) << "tampered";
  } else if (defect == "missing file") {
    fs::remove(fixture.stage / "SDL3.dll");
  } else if (defect == "unlisted file") {
    std::ofstream(fixture.stage / "unlisted.dll") << "extra";
  } else if (defect == "parent path") {
    bad_path("../outside.dll");
  } else if (defect == "absolute path") {
    bad_path("C:/Windows/outside.dll");
  } else if (defect == "stream path") {
    bad_path("VS.Launcher.exe:stream");
  } else if (defect == "required file not listed") {
    fixture.EditManifest(
        [](nlohmann::json& manifest) { manifest["files"].erase(0); });
    fs::remove(fixture.stage / "VS.Launcher.exe");
  } else {
    std::ofstream(fixture.stage / "release.json") << "damaged";
  }
  CHECK_FALSE(Launcher::VerifyStagedRelease(fixture.stage, version));
}

TEST_CASE("Launcher update swaps release files and leaves everything else",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  UpdateFixture::Package(fixture.install, "0.0.8", "old", {"retired.dll"});
  UpdateFixture::Package(fixture.stage, "0.0.9", "new", {"licenses/a.txt"});
  fs::create_directories(fixture.install / "my saves");
  std::ofstream(fixture.install / "my saves" / "slot.bin") << "player data";

  const auto result =
      Launcher::ApplyStagedRelease(fixture.stage, fixture.install);
  INFO((result ? std::string{} : result.error()));
  REQUIRE(result.has_value());

  CHECK(Launcher::InstalledVersion(fixture.install) == "0.0.9");
  for (const auto& name : UpdateFixture::Required()) {
    CHECK(Contents(fixture.install / name) == "new " + name);
    CHECK(Contents(fixture.backup / name) == "old " + name);
  }
  CHECK(Contents(fixture.install / "licenses" / "a.txt") ==
        "new licenses/a.txt");
  CHECK_FALSE(fs::exists(fixture.install / "retired.dll"));
  CHECK(Contents(fixture.install / "my saves" / "slot.bin") == "player data");
  CHECK_FALSE(fs::exists(fixture.backup / Launcher::kUpdateMarker));
}

TEST_CASE("Launcher update restores every file when a swap fails",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  UpdateFixture::Package(fixture.install, "0.0.8", "old", {"retired.dll"});
  UpdateFixture::Package(fixture.stage, "0.0.9", "new", {"licenses/a.txt"});

  // No sharing, so this file cannot be renamed; earlier ones are swapped first.
  const auto locked = fixture.install / "webm.dll";
  const HANDLE lock =
      CreateFileW(locked.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                  FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto result =
      Launcher::ApplyStagedRelease(fixture.stage, fixture.install);
  CloseHandle(lock);

  CHECK_FALSE(result.has_value());
  CHECK(Launcher::InstalledVersion(fixture.install) == "0.0.8");
  for (const auto& name : UpdateFixture::Required()) {
    CHECK(Contents(fixture.install / name) == "old " + name);
  }
  CHECK(Contents(fixture.install / "retired.dll") == "old retired.dll");
  CHECK_FALSE(fs::exists(fixture.install / "licenses" / "a.txt"));
  CHECK_FALSE(fs::exists(fixture.backup / Launcher::kUpdateMarker));
}

TEST_CASE("Launcher refuses to replace a build that is not a release",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  std::ofstream(fixture.install / "VS.Launcher.exe") << "developer build";
  UpdateFixture::Package(fixture.stage, "0.0.9", "new");

  CHECK_FALSE(Launcher::ApplyStagedRelease(fixture.stage, fixture.install));
  CHECK(Contents(fixture.install / "VS.Launcher.exe") == "developer build");
}

TEST_CASE("Launcher finishes the rollback of an interrupted update",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  fs::create_directories(fixture.backup);
  const auto write = [](const fs::path& path, const char* text) {
    std::ofstream(path, std::ios::binary) << text;
  };
  // Swapped, half-swapped, not reached yet, and added by the new version.
  write(fixture.install / "swapped.dll", "new");
  write(fixture.backup / "swapped.dll", "old");
  write(fixture.backup / "half.dll", "old");
  write(fixture.install / "waiting.dll", "old");
  write(fixture.install / "added.dll", "new");
  write(fixture.backup / Launcher::kUpdateMarker,
        R"({"files":["swapped.dll","half.dll","waiting.dll","added.dll"],)"
        R"("added":["added.dll"]})");

  const auto result = Launcher::RecoverInterruptedUpdate(fixture.install);
  INFO((result ? std::string{} : result.error()));
  REQUIRE(result.has_value());

  CHECK(Contents(fixture.install / "swapped.dll") == "old");
  CHECK(Contents(fixture.install / "half.dll") == "old");
  CHECK(Contents(fixture.install / "waiting.dll") == "old");
  CHECK_FALSE(fs::exists(fixture.install / "added.dll"));
  CHECK_FALSE(fs::exists(fixture.backup / Launcher::kUpdateMarker));

  // Recovery has nothing left to do, even if it is interrupted and rerun.
  CHECK(Launcher::RecoverInterruptedUpdate(fixture.install).has_value());
  CHECK(Contents(fixture.install / "waiting.dll") == "old");
}

TEST_CASE("Launcher removes update leftovers only when no swap is pending",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  fs::create_directories(fixture.backup);
  fs::create_directories(fixture.stage);
  std::ofstream(fixture.install / Launcher::kUpdateArchive) << "archive";
  std::ofstream(fixture.install / "SDL3.dll") << "keep";
  std::ofstream(fixture.backup / Launcher::kUpdateMarker) << "{}";

  Launcher::CleanUpdateLeftovers(fixture.install);
  CHECK(fs::exists(fixture.backup / Launcher::kUpdateMarker));

  fs::remove(fixture.backup / Launcher::kUpdateMarker);
  Launcher::CleanUpdateLeftovers(fixture.install);
  CHECK_FALSE(fs::exists(fixture.backup));
  CHECK_FALSE(fs::exists(fixture.stage));
  CHECK_FALSE(fs::exists(fixture.install / Launcher::kUpdateArchive));
  CHECK(fs::exists(fixture.install / "SDL3.dll"));
}

TEST_CASE("Launcher unpacks a release package into staging",
          "[launcher][updates][install]") {
  const UpdateFixture fixture;
  const auto source = fixture.root / "source";
  const auto archive = fixture.root / "package.zip";
  UpdateFixture::Package(source, "0.0.9", "new", {"licenses/a.txt"});
  std::vector<wchar_t> system(MAX_PATH);
  GetSystemDirectoryW(system.data(), MAX_PATH);
  const auto tar = fs::path(system.data()) / "tar.exe";
  const std::vector<std::string> create{VS::Platform::PathText(tar),
                                        "-a",
                                        "-c",
                                        "-f",
                                        VS::Platform::PathText(archive),
                                        "-C",
                                        VS::Platform::PathText(source),
                                        "."};
  REQUIRE(VS::Platform::RunProcess(create) == 0);

  const auto result = Launcher::ExtractRelease(archive, fixture.stage);
  INFO((result ? std::string{} : result.error()));
  REQUIRE(result.has_value());
  CHECK(Contents(fixture.stage / "licenses" / "a.txt") == "new licenses/a.txt");
  CHECK(Launcher::VerifyStagedRelease(fixture.stage, "0.0.9").has_value());

  CHECK_FALSE(Launcher::ExtractRelease(fixture.root / "absent.zip",
                                       fixture.root / "absent-stage"));
}

TEST_CASE("Launcher resolves the CUE's actual BIN relative to the CUE",
          "[launcher][content]") {
  LauncherFixture fixture;
  fixture.Cue(
      "REM FILE \"not a file.bin\" BINARY\n"
      "FILE \"game image.bin\" BINARY\n"
      " TRACK 01 MODE2/2352\n INDEX 01 00:00:00\n");
  const auto image = Launcher::ValidateCue(fixture.cue);
  REQUIRE(image.has_value());
  CHECK(*image == fs::absolute(fixture.image));
  CHECK_FALSE(Launcher::ValidateCue(fixture.image).has_value());
}

TEST_CASE("Launcher explains missing BIN files before extraction",
          "[launcher][content]") {
  LauncherFixture fixture;
  fs::remove(fixture.image);
  const auto result = Launcher::ValidateCue(fixture.cue);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find("BIN referenced by the CUE") != std::string::npos);
  CHECK(result.error().find("game image.bin") != std::string::npos);
}

namespace {
struct StaleCueFixture : LauncherFixture {
  StaleCueFixture() {
    Cue("FILE \"old name.bin\" BINARY\n"
        " TRACK 01 MODE2/2352\n INDEX 01 00:00:00\n");
  }
};
}  // namespace

TEST_CASE("A stale CUE falls back to the only BIN in its folder",
          "[launcher][content]") {
  const StaleCueFixture fixture;
  CHECK_FALSE(Launcher::ValidateCue(fixture.cue,
                                    Launcher::CuePolicy::kRequireDeclared));
  const auto image = Launcher::ValidateCue(fixture.cue);
  REQUIRE(image.has_value());
  CHECK(*image == fs::absolute(fixture.image));
}

TEST_CASE("A stale CUE prefers the BIN with its own name",
          "[launcher][content]") {
  const StaleCueFixture fixture;
  const auto same_name = fixture.root / "game.bin";
  std::ofstream(same_name, std::ios::binary) << "synthetic disc";
  const auto image = Launcher::ValidateCue(fixture.cue);
  REQUIRE(image.has_value());
  CHECK(*image == fs::absolute(same_name));
}

TEST_CASE("The name inside a CUE still wins while that file exists",
          "[launcher][content]") {
  const StaleCueFixture fixture;
  const auto named = fixture.root / "old name.bin";
  std::ofstream(named, std::ios::binary) << "synthetic disc";
  std::ofstream(fixture.root / "game.bin", std::ios::binary) << "other";
  const auto image = Launcher::ValidateCue(fixture.cue);
  REQUIRE(image.has_value());
  CHECK(*image == fs::absolute(named));
}

TEST_CASE("A stale CUE does not guess between several BINs",
          "[launcher][content]") {
  const StaleCueFixture fixture;
  std::ofstream(fixture.root / "another.bin", std::ios::binary) << "other";
  const auto image = Launcher::ValidateCue(fixture.cue);
  REQUIRE_FALSE(image.has_value());
  CHECK(image.error().find("old name.bin") != std::string::npos);
  CHECK(image.error().find("Choose the .bin itself") != std::string::npos);
}

TEST_CASE("Launcher accepts UTF-8 BOMs and preserves CUE backslashes",
          "[launcher][content]") {
  LauncherFixture fixture;
  const auto folder = fixture.root / "sub folder";
  fs::create_directories(folder);
  const auto image = folder / "game image.bin";
  fs::rename(fixture.image, image);
  fixture.Cue(
      "\xEF\xBB\xBF"
      "FILE \"sub folder\\game image.bin\" BINARY\n"
      "TRACK 01 MODE2/2352\nINDEX 01 00:00:00\n");
  const auto result = Launcher::ValidateCue(fixture.cue);
  REQUIRE(result.has_value());
  CHECK(*result == fs::absolute(image));
}

TEST_CASE("Launcher explains unsupported UTF-16 CUE text", "[launcher]") {
  LauncherFixture fixture;
  fixture.Cue(std::string("F\0I\0L\0E\0", 8));
  const auto result = Launcher::ValidateCue(fixture.cue);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find("UTF-16") != std::string::npos);
}

TEST_CASE("Launcher rejects unsupported or incomplete CUE layouts",
          "[launcher][content]") {
  const auto text =
      GENERATE("REM FILE \"game image.bin\" BINARY\n",
               "FILE \"game image.bin\" BINARY\n TRACK 01 MODE1/2048\n INDEX "
               "01 00:00:00\n",
               "FILE \"game image.bin\" BINARY\n TRACK 01 MODE2/2352\n",
               "FILE \"game image.bin\" BINARY\n TRACK 01 MODE2/2352\n INDEX "
               "01 00:02:00\n",
               "FILE \"game image.bin\" BINARY\n TRACK 01 MODE2/2352\n INDEX "
               "01 00:00:00\n TRACK 02 AUDIO\n",
               "FILE \"game image.bin\" BINARY\nFILE \"another.bin\" BINARY\n",
               "FILE \"game image.bin\" BINARY\n TRACK 01 MODE2/2352\n PREGAP "
               "00:02:00\n",
               "TRACK 01 MODE2/2352\nFILE \"game image.bin\" BINARY\nINDEX 01 "
               "00:00:00\n",
               "FILE \"game image.bin\" BINARY\nINDEX 01 00:00:00\nTRACK 01 "
               "MODE2/2352\n",
               "FILE \"game image.bin\" BINARY\nTRACK 01 MODE2/2352 "
               "garbage\nINDEX 01 00:00:00\n",
               "FILE \"game image.bin\" BINARY\nTRACK 01 MODE2/2352\nINDEX 01 "
               "00:00:00\nGARBAGE\n");
  LauncherFixture fixture;
  fixture.Cue(text);
  CHECK_FALSE(Launcher::ValidateCue(fixture.cue).has_value());
}

namespace {
// Every progress report tries to write the file, which the read lock must deny.
void CheckHashHoldsReadLock(const LauncherFixture& fixture) {
  std::vector<int> progress;
  bool attempted_write = false;
  const auto hash = Launcher::Sha256File(fixture.image, [&](int percent) {
    progress.push_back(percent);
    if (!attempted_write) {
      attempted_write = true;
      const auto writer = CreateFileW(fixture.image.c_str(), GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
      CHECK(writer == INVALID_HANDLE_VALUE);
      if (writer != INVALID_HANDLE_VALUE) CloseHandle(writer);
    }
  });
  REQUIRE(hash.has_value());
  CHECK(*hash ==
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
  REQUIRE_FALSE(progress.empty());
  CHECK(progress.front() == 0);
  CHECK(progress.back() == 100);
  CHECK(std::ranges::is_sorted(progress));
}
}  // namespace

TEST_CASE("Disc SHA-256 streams known inputs with progress and a read lock",
          "[launcher][disc-identity]") {
  LauncherFixture fixture;
  std::ofstream(fixture.image, std::ios::binary) << "abc";
  CheckHashHoldsReadLock(fixture);
  std::ofstream(fixture.image, std::ios::binary).close();
  const auto empty = Launcher::Sha256File(fixture.image);
  REQUIRE(empty.has_value());
  CHECK(*empty ==
        "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
}

TEST_CASE("Wrong BIN length is rejected before trusting cache or hashing",
          "[launcher][disc-identity]") {
  LauncherFixture fixture;
  fixture.Ready();
  bool hashed = false;
  const auto result =
      Launcher::VerifyDisc(fixture.cue, [&](int) { hashed = true; });
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find("Wrong BIN size") != std::string::npos);
  CHECK_FALSE(hashed);
}

TEST_CASE("Prepared-cache metadata cannot bypass source-disc verification",
          "[launcher][disc-identity]") {
  LauncherFixture fixture;
  fixture.Ready();
  REQUIRE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
              .has_value());
#ifdef _DEBUG
  const auto desktop = fixture.root / "Desktop";
  const auto tools = fixture.root.parent_path() / "Release";
  fs::create_directories(desktop);
  fs::create_directories(tools);
#else
  const auto& desktop = fixture.root;
  const auto& tools = fixture.root;
#endif
  std::ofstream(tools / "VS.Extract.exe") << "synthetic converter";
  for (const auto* name : {"VS.Desktop.exe", "SDL3.dll", "dav1d.dll",
                           "sfizz.dll", "webm.dll", "chdr.dll"}) {
    std::ofstream(desktop / name) << "synthetic installation";
  }
  const auto saves = fixture.root / "uncreated saves";
  std::vector<Launcher::SetupStage> stages;
  const auto result =
      Launcher::Prepare({fixture.cue, saves, {}}, fixture.root, fixture.root,
                        [&](const Launcher::ProgressUpdate& update) {
                          stages.push_back(update.stage);
                        });
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find("Wrong BIN size") != std::string::npos);
  CHECK_FALSE(fs::exists(saves));
  CHECK(std::ranges::all_of(
      stages, [](auto stage) { return stage == Launcher::SetupStage::kDisc; }));
}

TEST_CASE("Correctly sized but wrong BIN bytes fail the checksum gate",
          "[launcher][disc-identity]") {
  LauncherFixture fixture;
  const auto file = CreateFileW(fixture.image.c_str(), GENERIC_WRITE, 0,
                                nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(file != INVALID_HANDLE_VALUE);
  DWORD returned = 0;
  const bool sparse = DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0,
                                      nullptr, 0, &returned, nullptr) != FALSE;
  CloseHandle(file);
  REQUIRE(sparse);
  fs::resize_file(fixture.image, Launcher::kSupportedDiscBytes);
  fixture.Ready();
  const auto result = Launcher::VerifyDisc(fixture.cue);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find("checksum mismatch") != std::string::npos);
  CHECK(result.error().find("Selected SHA-256") != std::string::npos);
  CHECK(result.error().find("No extraction or game launch") !=
        std::string::npos);
}

TEST_CASE("The approved local dump passes exact identity verification",
          "[launcher][disc-identity][disc]") {
  auto dir = VS::Platform::ExecutableDir();
  while (!dir.empty() && dir != dir.parent_path() &&
         !fs::exists(dir / "disks" / "SLUS-01040.cue")) {
    dir = dir.parent_path();
  }
  const auto cue = dir / "disks" / "SLUS-01040.cue";
  if (!fs::exists(cue)) SKIP("Owner-provided supported disc is unavailable");
  const auto result = Launcher::VerifyDisc(cue);
  REQUIRE(result.has_value());
  CHECK(result->sha256 == Launcher::kSupportedDiscSha256);
  CHECK(result->read_lock.get() != nullptr);
}

TEST_CASE("Launcher settings persist Unicode paths and reject damaged settings",
          "[launcher]") {
  LauncherFixture fixture;
  Launcher::Settings settings{fixture.cue, fixture.root / "save folder",
                              fixture.root / "ffmpeg.exe"};
  REQUIRE(Launcher::SaveSettings(fixture.root, settings).has_value());
  const auto loaded = Launcher::LoadSettings(fixture.root);
  REQUIRE(loaded.has_value());
  CHECK(loaded->cue == settings.cue);
  CHECK(loaded->saves == settings.saves);
  CHECK(loaded->ffmpeg == settings.ffmpeg);
  LauncherFixture::Json(fixture.root / "launcher.json", {{"version", "bad"}});
  CHECK_FALSE(Launcher::LoadSettings(fixture.root).has_value());
}

TEST_CASE("First launch defaults only saves beside the launcher",
          "[launcher][privacy]") {
  LauncherFixture fixture;
  const auto settings = Launcher::LoadSettings(fixture.root / "new profile");
  REQUIRE(settings.has_value());
  CHECK(settings->cue.empty());
  CHECK(settings->saves == fixture.root / "new profile" / "saves");
  CHECK(settings->ffmpeg.empty());
  CHECK_FALSE(settings->enhanced);
  CHECK_FALSE(fs::exists(fixture.root / "new profile"));
}

TEST_CASE("Only an explicit Enhanced selection changes the game command line",
          "[launcher][preset]") {
  LauncherFixture fixture;
  const auto path = fixture.root / "launcher.json";
  LauncherFixture::Json(
      path, {{"version", 1}, {"cue", ""}, {"saves", "saves"}, {"ffmpeg", ""}});
  auto settings = Launcher::LoadSettings(fixture.root);
  if (!settings) FAIL(settings.error());
  CHECK_FALSE(settings->enhanced);
  const auto data = fixture.root / "assets";
  const auto vanilla = Launcher::GameArguments(fixture.root, data, *settings);
  for (const bool enhanced : {true, false, true}) {
    settings->enhanced = enhanced;
    REQUIRE(Launcher::SaveSettings(fixture.root, *settings));
    settings = Launcher::LoadSettings(fixture.root);
    if (!settings) FAIL(settings.error());
    auto expected = vanilla;
    if (enhanced) {
      expected.emplace_back("--enhanced");
      expected.emplace_back("--enhancement-config");
      expected.push_back(VS::Platform::PathText(fixture.root / "config" /
                                                "enhancements.json"));
    }
    CHECK(Launcher::GameArguments(fixture.root, data, *settings) == expected);
  }
}

TEST_CASE("An unknown preset cannot enable enhancements",
          "[launcher][preset]") {
  LauncherFixture fixture;
  LauncherFixture::Json(fixture.root / "launcher.json",
                        {{"version", 1},
                         {"cue", ""},
                         {"saves", "saves"},
                         {"ffmpeg", ""},
                         {"preset", "unknown"}});
  CHECK_FALSE(Launcher::LoadSettings(fixture.root));
}

TEST_CASE("Portable default saves follow a relocated launcher folder",
          "[launcher][portable]") {
  const LauncherFixture fixture;
  const auto original = fixture.root / "original";
  const auto relocated = fixture.root / "relocated";
  REQUIRE(Launcher::SaveSettings(original, {{}, original / "saves", {}}));
  fs::rename(original, relocated);
  const auto loaded = Launcher::LoadSettings(relocated);
  REQUIRE(loaded);
  if (!loaded) return;
  CHECK(loaded->saves == relocated / "saves");
}

TEST_CASE("Launcher moves legacy state without duplicating assets or saves",
          "[launcher][portable]") {
  const LauncherFixture fixture;
  const auto legacy = fixture.root / "legacy";
  const auto state = fixture.root / "portable";
  fs::create_directories(legacy / "saves");
  fs::create_directories(legacy / "assets");
  fs::create_directories(legacy / "assets-previous-123");
  fs::create_directories(legacy / "combat-lab-saves");
  std::ofstream(legacy / "saves" / "slot00.vssave") << "save";
  std::ofstream(legacy / "saves" / "slot00.vssave.bak") << "backup";
  std::ofstream(legacy / "assets" / "asset") << "asset";
  std::ofstream(legacy / "combat-lab-saves" / "slot00.vssave") << "lab";
  REQUIRE(Launcher::SaveSettings(legacy, {fixture.cue, legacy / "saves", {}}));
  REQUIRE(Launcher::MigrateLegacyState(legacy, state));
  CHECK_FALSE(fs::exists(legacy));
  CHECK(LauncherFixture::Read(state / "saves" / "slot00.vssave") == "save");
  CHECK(LauncherFixture::Read(state / "saves" / "slot00.vssave.bak") ==
        "backup");
  CHECK(LauncherFixture::Read(state / "assets" / "asset") == "asset");
  CHECK(LauncherFixture::Read(state / "combat-lab" / "saves" /
                              "slot00.vssave") == "lab");
  CHECK_FALSE(fs::exists(state / "assets-previous-123"));
}

TEST_CASE("Legacy migration preserves conflicts and can resume moved files",
          "[launcher][portable]") {
  const LauncherFixture fixture;
  const auto legacy = fixture.root / "legacy";
  const auto state = fixture.root / "portable";
  fs::create_directories(legacy / "saves");
  fs::create_directories(state / "saves");
  std::ofstream(legacy / "saves" / "slot00.vssave") << "original";
  std::ofstream(state / "saves" / "slot00.vssave") << "different";
  REQUIRE_FALSE(Launcher::MigrateLegacyState(legacy, state));
  CHECK(LauncherFixture::Read(legacy / "saves" / "slot00.vssave") ==
        "original");
  CHECK(LauncherFixture::Read(state / "saves" / "slot00.vssave") ==
        "different");
  std::ofstream(state / "saves" / "slot00.vssave") << "original";
  REQUIRE(Launcher::MigrateLegacyState(legacy, state));
  CHECK_FALSE(fs::exists(legacy));
  CHECK(LauncherFixture::Read(state / "saves" / "slot00.vssave") == "original");
}

TEST_CASE("Legacy migration leaves external saves and existing settings alone",
          "[launcher][portable]") {
  const LauncherFixture fixture;
  const auto legacy = fixture.root / "legacy";
  const auto state = fixture.root / "portable";
  const auto external = fixture.root / "external";
  REQUIRE(Launcher::SaveSettings(legacy, {fixture.cue, external, {}}));
  REQUIRE(Launcher::MigrateLegacyState(legacy, state));
  const auto loaded = Launcher::LoadSettings(state);
  REQUIRE(loaded);
  if (!loaded) return;
  CHECK(loaded->saves == external);
  REQUIRE(Launcher::SaveSettings(legacy, {{}, legacy / "saves", {}}));
  const auto repeated = Launcher::MigrateLegacyState(legacy, state);
  REQUIRE(repeated);
  if (!repeated) return;
  CHECK_FALSE(*repeated);
  CHECK(fs::exists(legacy / "launcher.json"));
}

namespace {
auto AssetHashes(const fs::path& root) {
  std::map<fs::path, std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) continue;
    auto digest = Launcher::Sha256File(entry.path());
    if (!digest) FAIL(digest.error());
    files.emplace(entry.path().lexically_relative(root), *digest);
  }
  return files;
}

struct AssetFixture : LauncherFixture {
  fs::path data = root / "assets";
  fs::path staging = root / "assets-staging-456";
  fs::path previous = root / "assets-previous-456";

  AssetFixture() {
    Import(data);
    Import(staging, "fresh");
  }
  void Invalidate() const {
    const auto marker = data / "launcher-assets.json";
    auto inventory = nlohmann::json::parse(Read(marker));
    inventory["version"] = Launcher::kAssetPipelineVersion - 1;
    Json(marker, inventory);
    REQUIRE_FALSE(Launcher::CheckAssets(data, image));
  }
  void Refused(std::string_view affected) const {
    const auto original = AssetHashes(data);
    const auto candidate = AssetHashes(staging);
    const auto result = Launcher::ActivateAssets(staging, data, previous);
    REQUIRE_FALSE(result);
    CHECK(result.error().find(affected) != std::string::npos);
    CHECK(result.error().find("backup") != std::string::npos);
    CHECK(AssetHashes(staging) == candidate);
    CHECK_FALSE(fs::exists(previous));
    REQUIRE(Launcher::CleanAssetLeftovers(root));
    REQUIRE(Launcher::CleanAssetLeftovers(root));
    CHECK(AssetHashes(data) == original);
    CHECK_FALSE(fs::exists(staging));
  }
};
}  // namespace

TEST_CASE("Invalidation cannot discard edits on activation or next startup",
          "[launcher][assets][asset-protection]") {
  const LauncherFixture fixture;
  fixture.Ready(9);
  const auto data = fixture.root / "assets";
  const auto staging = fixture.root / "assets-staging-456";
  fs::create_directories(staging);
  std::ofstream(staging / "data.bin") << "fresh";
  std::ofstream(data / "data.bin") << "edit";
  const auto before = AssetHashes(data);
  CHECK_FALSE(Launcher::ActivateAssets(staging, data,
                                       fixture.root / "assets-previous-456"));
  CHECK(AssetHashes(data) == before);
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(data) == before);
}

TEST_CASE(
    "Regeneration refuses edits and additions even with an obsolete pipeline",
    "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  const bool obsolete = GENERATE(false, true);
  if (obsolete) fixture.Invalidate();
  SECTION("Different length") {
    std::ofstream(fixture.data / "catalogs" / "items.csv") << "extended";
    CHECK_FALSE(Launcher::CheckAssets(fixture.data, fixture.image));
    fixture.Refused("items.csv");
  }
  SECTION("Same length") {
    std::ofstream(fixture.data / "catalogs" / "items.csv") << "edit";
    fixture.Refused("items.csv");
  }
  SECTION("Unregistered file") {
    std::ofstream(fixture.data / "my.csv") << "edit";
    fixture.Refused("my.csv");
  }
  SECTION("Authored layer") {
    std::ofstream(fixture.data / "catalog-layers.json") << "{}";
    fixture.Refused("catalog-layers.json");
  }
  SECTION("Unknown cache neighbor") {
    std::ofstream(fixture.data / ".cache" / "personal") << "edit";
    fixture.Refused("personal");
  }
  SECTION("No marker") {
    fs::remove(fixture.data / "launcher-assets.json");
    fixture.Refused("launcher-assets.json");
  }
}

TEST_CASE("Verified clean imports regenerate without retaining cache chains",
          "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  REQUIRE(Launcher::CheckAssets(fixture.data, fixture.image));
  std::ofstream(fixture.data / ".cache" / "catalog.sqlite") << "updated cache";
  std::ofstream(fixture.data / ".cache" / "source-verification.json") << "{}";
  REQUIRE(Launcher::CheckAssets(fixture.data, fixture.image));
  SECTION("Version change") { fixture.Invalidate(); }
  SECTION("Missing original") { fs::remove(fixture.data / "second.bin"); }
  const auto expected = AssetHashes(fixture.staging);
  REQUIRE(Launcher::ActivateAssets(fixture.staging, fixture.data,
                                   fixture.previous));
  CHECK_FALSE(fs::exists(fixture.previous));
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(fixture.data) == expected);
  CHECK(Launcher::CheckAssets(fixture.data, fixture.image));
}

TEST_CASE(
    "Startup quarantines changed leftovers without touching the active set",
    "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  const auto old = GENERATE(false, true) ? fixture.staging : fixture.previous;
  if (old == fixture.previous) fs::rename(fixture.staging, old);
  SECTION("Changed payload") { std::ofstream(old / "second.bin") << "edited"; }
  SECTION("Unregistered file") { std::ofstream(old / "extra") << "note"; }
  SECTION("Unproved inventory") { fs::remove(old / "launcher-assets.json"); }
  const auto retained = fixture.root / ("preserved-" + old.filename().string());
  const auto before = AssetHashes(old);
  const auto current = AssetHashes(fixture.data);
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(retained) == before);
  CHECK(AssetHashes(fixture.data) == current);
}

TEST_CASE(
    "A sole backup survives an interrupted swap and incomplete active set",
    "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  fs::rename(fixture.data, fixture.previous);
  const auto before = AssetHashes(fixture.previous);
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  fixture.Import(fixture.data);
  fs::remove(fixture.data / "second.bin");
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(fixture.previous) == before);
}

TEST_CASE("A conflicting quarantine never replaces a different recovery copy",
          "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  std::ofstream(fixture.staging / "added") << "extra";
  const auto retained = fixture.root / "preserved-assets-staging-456";
  fs::create_directory(retained);
  std::ofstream(retained / "existing") << "different";
  const auto before = AssetHashes(fixture.root);
  REQUIRE_FALSE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(fixture.root) == before);
}

TEST_CASE("Locked activation rolls back the entire previous installation",
          "[launcher][assets][asset-protection]") {
  const AssetFixture fixture;
  const auto before = AssetHashes(fixture.root);
  const auto active = AssetHashes(fixture.data);
  const auto lock =
      CreateFileW(fixture.staging.c_str(), GENERIC_READ, FILE_SHARE_READ,
                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto result =
      Launcher::ActivateAssets(fixture.staging, fixture.data, fixture.previous);
  CloseHandle(lock);
  REQUIRE_FALSE(result);
  CHECK(result.error().find("Cannot activate") != std::string::npos);
  CHECK(AssetHashes(fixture.root) == before);
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(AssetHashes(fixture.data) == active);
  CHECK(Launcher::CheckAssets(fixture.data, fixture.image));
}

TEST_CASE("Legacy migration does not discard an unregistered sole backup",
          "[launcher][assets][asset-protection]") {
  const LauncherFixture fixture;
  const auto legacy = fixture.root / "legacy";
  const auto old = legacy / "assets-previous-22";
  fs::create_directories(old);
  std::ofstream(old / "edit.csv") << "original";
  REQUIRE(Launcher::SaveSettings(legacy, {fixture.cue, legacy / "saves", {}}));
  const auto before = AssetHashes(old);
  CHECK_FALSE(Launcher::MigrateLegacyState(legacy, fixture.root / "new"));
  CHECK(AssetHashes(old) == before);
}

TEST_CASE("Asset activation deletes backups only after a successful swap",
          "[launcher][assets]") {
  const LauncherFixture fixture;
  const auto data = fixture.root / "assets";
  const auto staging = fixture.root / "assets-staging-456";
  const auto previous = fixture.root / "assets-previous-456";
  fixture.Import(data, "old");
  const auto original = AssetHashes(data);
  SECTION("Success also cleans older generated leftovers") {
    fixture.Import(staging, "new");
    fs::create_directories(fixture.root / "assets-previous-123");
    fs::create_directories(fixture.root / "assets-staging-123");
    REQUIRE(Launcher::ActivateAssets(staging, data, previous));
    CHECK(fixture.Read(data / "catalogs" / "items.csv") == "new");
    CHECK_FALSE(fs::exists(previous));
    CHECK_FALSE(fs::exists(fixture.root / "assets-previous-123"));
    CHECK_FALSE(fs::exists(fixture.root / "assets-staging-123"));
  }
  SECTION("Failure restores the previous set") {
    REQUIRE_FALSE(Launcher::ActivateAssets(staging, data, previous));
    CHECK(AssetHashes(data) == original);
    CHECK_FALSE(fs::exists(previous));
  }
}

TEST_CASE("Startup cleanup preserves a sole backup and non-generated folders",
          "[launcher][assets]") {
  const LauncherFixture fixture;
  fs::create_directories(fixture.root / "assets-previous-123");
  fs::create_directories(fixture.root / "assets-previous-personal");
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK(fs::exists(fixture.root / "assets-previous-123"));
  fs::create_directories(fixture.root / "assets");
  REQUIRE(Launcher::CleanAssetLeftovers(fixture.root));
  CHECK_FALSE(fs::exists(fixture.root / "assets-previous-123"));
  CHECK(fs::exists(fixture.root / "assets-previous-personal"));
}

TEST_CASE("Launcher checks every inventoried asset before reusing extraction",
          "[launcher]") {
  LauncherFixture fixture;
  fixture.Ready();
  REQUIRE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
              .has_value());
  SECTION("Missing output") {
    fs::remove(fixture.root / "assets" / "data.bin");
  }
  SECTION("Truncated output") {
    std::ofstream(fixture.root / "assets" / "data.bin") << "x";
  }
  SECTION("Changed source disc") {
    std::ofstream(fixture.image, std::ios::app) << "changed";
  }
  SECTION("Prepared before the asset catalogs") { fixture.Ready(2); }
  CHECK_FALSE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
                  .has_value());
}

TEST_CASE("Launcher rejects cached assets from the former workshop schema",
          "[launcher][assets]") {
  LauncherFixture fixture;
  fixture.Ready(9);
  CHECK_FALSE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
                  .has_value());
}

TEST_CASE("Launcher does not accept a missing or invalid completion marker",
          "[launcher]") {
  LauncherFixture fixture;
  fs::create_directories(fixture.root / "assets");
  CHECK_FALSE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
                  .has_value());
  LauncherFixture::Json(fixture.root / "assets" / "launcher-assets.json",
                        {{"version", "wrong type"}});
  CHECK_FALSE(Launcher::CheckAssets(fixture.root / "assets", fixture.image)
                  .has_value());
}

TEST_CASE(
    "Launcher reports incomplete distributions and passes the chosen save root",
    "[launcher]") {
  LauncherFixture fixture;
  const auto missing = Launcher::CheckInstallation(fixture.root);
  REQUIRE_FALSE(missing.has_value());
  CHECK(missing.error().find("VS.Desktop.exe") != std::string::npos);
  const Launcher::Settings settings{
      fixture.cue, fixture.root / "chosen saves", {}};
  const auto arguments =
      Launcher::GameArguments(fixture.root, fixture.root / "assets", settings);
  REQUIRE(arguments.size() == 5);
#ifdef _DEBUG
  std::ofstream(fixture.root / "VS.Desktop.exe") << "stale executable";
  CHECK(VS::Platform::Utf8Path(arguments.front()) ==
        fixture.root / "Desktop" / "VS.Desktop.exe");
#else
  CHECK(VS::Platform::Utf8Path(arguments.front()) ==
        fixture.root / "VS.Desktop.exe");
#endif
  CHECK(arguments[1] == "--data");
  CHECK(arguments[3] == "--save-dir");
  CHECK(VS::Platform::Utf8Path(arguments[4]) == settings.saves);
}

TEST_CASE("Setup subprocesses retain both output streams and their exit code",
          "[launcher][platform]") {
  LauncherFixture fixture;
  const auto output = fixture.root / "setup output.log";
  const std::vector<std::string> arguments{
      "cmd.exe", "/d", "/c",
      "(echo setup stdout) & (echo setup stderr 1>&2) & exit /b 7"};
  const auto result = VS::Platform::RunProcess(arguments, output);
  REQUIRE(result.has_value());
  CHECK(*result == 7);
  std::ifstream input(output);
  const std::string text((std::istreambuf_iterator<char>(input)),
                         std::istreambuf_iterator<char>());
  CHECK(text.find("setup stdout") != std::string::npos);
  CHECK(text.find("setup stderr") != std::string::npos);
  const std::vector<std::string> missing{
      VS::Platform::PathText(fixture.root / "missing.exe")};
  CHECK_FALSE(VS::Platform::RunProcess(missing, output).has_value());
}

TEST_CASE("Setup subprocesses add to the log instead of overwriting it",
          "[launcher][platform]") {
  LauncherFixture fixture;
  const auto output = fixture.root / "setup output.log";
  const std::vector<std::string> first{"cmd.exe", "/d", "/c",
                                       "echo first step, a longer line"};
  const std::vector<std::string> second{"cmd.exe", "/d", "/c", "echo second"};
  REQUIRE(VS::Platform::RunProcess(first, output) == 0);
  REQUIRE(VS::Platform::RunProcess(second, output) == 0);
  std::ifstream input(output);
  const std::string text((std::istreambuf_iterator<char>(input)),
                         std::istreambuf_iterator<char>());
  const auto earlier = text.find("first step, a longer line");
  const auto later = text.find("second");
  REQUIRE(earlier != std::string::npos);
  REQUIRE(later != std::string::npos);
  CHECK(earlier < later);
}

TEST_CASE(
    "Asset preparation streams stages without losing diagnostics or blocking "
    "on a full pipe",
    "[launcher][platform][setup-progress]") {
  LauncherFixture fixture;
  const auto log = fixture.root / "setup.log";
  std::ofstream(log) << "earlier run\n";
  const std::vector<std::string> arguments{
      "cmd.exe", "/d", "/c",
      "(echo Setup: Reading disc files...) & "
      "(for /L %i in (1,1,4096) do @echo diagnostic %i) & "
      "(echo extra detail 1>&2) & (echo Setup: Asset verification complete.)"};
  std::vector<std::string> updates;
  const auto result =
      Launcher::RunAssetSetup(arguments, log, fixture.root,
                              [&](const Launcher::ProgressUpdate& update) {
                                updates.push_back(update.message);
                              });
  if (!result) FAIL(result.error());
  CHECK(updates == std::vector<std::string>{"Reading disc files...",
                                            "Asset verification complete."});
  const auto text = LauncherFixture::Read(log);
  CHECK(text.starts_with("earlier run"));
  CHECK(text.contains("diagnostic 4096"));
  CHECK(text.contains("extra detail"));
  CHECK(text.contains("Setup: Asset verification complete."));
}

TEST_CASE(
    "Setup distinguishes a closed console, converter failure and missing "
    "verification",
    "[launcher][platform][setup-progress]") {
  LauncherFixture fixture;
  const auto log = fixture.root / "setup.log";
  const auto staging = fixture.root / "incomplete";
  const auto run = [&](const std::string& command) {
    return Launcher::RunAssetSetup({"cmd.exe", "/d", "/c", command}, log,
                                   staging,
                                   [](const Launcher::ProgressUpdate&) {});
  };
  const auto interrupted = run("exit /b -1073741510");
  REQUIRE_FALSE(interrupted);
  CHECK(interrupted.error().contains("interrupted"));
  CHECK(interrupted.error().contains(VS::Platform::PathText(staging)));
  CHECK(interrupted.error().contains(VS::Platform::PathText(log)));
  const auto failed =
      run("(echo Setup: Asset verification complete.) & exit /b 7");
  REQUIRE_FALSE(failed);
  CHECK(failed.error().contains("exit code 7"));
  const auto incomplete = run("exit /b 0");
  REQUIRE_FALSE(incomplete);
  CHECK(incomplete.error().contains("did not confirm"));
}
