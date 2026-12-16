#pragma once

// The full-screen images event scripts load by number (load_splash_image,
// EventOpcodeCatalog.hpp): BATTLE.PRG's _gimLbas table, entry by entry, as
// disc paths. Entries 36 to 50 repeat entry 15's file; a reference to that
// file names entry 15 (EventReferences.hpp).

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace VS::Content {

inline constexpr std::size_t kSplashImageCount = 64;

using SplashImagePaths = std::array<std::string_view, kSplashImageCount>;
inline constexpr SplashImagePaths kSplashImagePaths = {
    "GIM/STAFF011.GIM", "GIM/STAFF001.GIM", "GIM/STAFF002.GIM",
    "GIM/STAFF003.GIM", "GIM/STAFF004.GIM", "GIM/STAFF005.GIM",
    "GIM/STAFF006.GIM", "GIM/STAFF007.GIM", "GIM/STAFF008.GIM",
    "GIM/GAMEOVER.GIM", "GIM/STAFF009.GIM", "GIM/STAFF010.GIM",
    "GIM/STAFF012.GIM", "GIM/ENKEI.GIM",    "GIM/LOGO_G22.GIM",
    "GIM/STAFF013.GIM", "GIM/1142.GIM",     "GIM/N_LEA.GIM",
    "GIM/LOGO_28.GIM",  "GIM/LOGO_29.GIM",  "GIM/LOGO_30.GIM",
    "GIM/LOGO_31.GIM",  "GIM/VKP_2.GIM",    "GIM/VKP_1.GIM",
    "GIM/VKP_0.GIM",    "GIM/JYO.GIM",      "GIM/HEADQUAT.GIM",
    "GIM/DEMOENK.GIM",  "GIM/DADDY.GIM",    "GIM/BLACK.GIM",
    "GIM/ENKEI2.GIM",   "GIM/JO.GIM",       "GIM/SUNRISE.GIM",
    "GIM/MAIN03.GIM",   "GIM/EPI_INF.GIM",  "GIM/EPILOGUE.GIM",
    "GIM/STAFF013.GIM", "GIM/STAFF013.GIM", "GIM/STAFF013.GIM",
    "GIM/STAFF013.GIM", "GIM/STAFF013.GIM", "GIM/STAFF013.GIM",
    "GIM/STAFF013.GIM", "GIM/STAFF013.GIM", "GIM/STAFF013.GIM",
    "GIM/STAFF013.GIM", "GIM/STAFF013.GIM", "GIM/STAFF013.GIM",
    "GIM/STAFF013.GIM", "GIM/STAFF013.GIM", "GIM/STAFF013.GIM",
    "GIM/EPI_E01B.GIM", "GIM/EV_MASK.GIM",  "GIM/019XXX01.GIM",
    "GIM/DEMO_001.GIM", "GIM/DEMO_002.GIM", "GIM/DEMO_003.GIM",
    "GIM/DEMO_004.GIM", "GIM/DEMO_005.GIM", "GIM/DEMO_006.GIM",
    "GIM/DEMO_007.GIM", "GIM/DEMO_008.GIM", "GIM/SQUARE.GIM",
    "GIM/DEMOFIN.GIM",
};
static_assert(std::ranges::count(kSplashImagePaths, std::string_view{}) == 0,
              "every splash image entry names a file");

struct SplashImageIdentity {
  std::string_view source;
  std::string_view slug;
  std::string_view display_name;
};

[[nodiscard]] std::span<const SplashImageIdentity> SplashImageIdentities();
[[nodiscard]] const SplashImageIdentity* SplashImageForSource(
    std::string_view source);
[[nodiscard]] std::optional<std::string> SplashImageIdForSource(
    std::string_view source);
[[nodiscard]] std::string CanonicalSplashImageId(std::string_view id);

}  // namespace VS::Content
