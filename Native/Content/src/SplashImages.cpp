#include "Content/SplashImages.hpp"

#include <array>
#include <format>
#include <string>

#include "Content/AssetCatalog.hpp"

namespace VS::Content {
namespace {

// Descriptions identify the imported artwork, not an inferred event or room.
constexpr auto kImages = std::to_array<SplashImageIdentity>({
    {"GIM/019XXX01.GIM", "garden-walkway", "Garden walkway"},
    {"GIM/1142.GIM", "time-eleven-forty-two", "11:42 A.M. caption"},
    {"GIM/BLACK.GIM", "black-field", "Black field"},
    {"GIM/DADDY.GIM", "papa-caption", "Papa caption"},
    {"GIM/DEMO_001.GIM", "state-security-report", "State security report"},
    {"GIM/DEMO_002.GIM", "ashley-riot-wanted-report",
     "Report naming Ashley Riot"},
    {"GIM/DEMO_003.GIM", "manor-occupation-report", "Manor occupation report"},
    {"GIM/DEMO_004.GIM", "mullenkamp-hostage-report",
     "Mullenkamp hostage report"},
    {"GIM/DEMO_005.GIM", "sydney-objective-question",
     "Question about Sydney's objective"},
    {"GIM/DEMO_006.GIM", "pursue-agent-riot-order", "Order to find Agent Riot"},
    {"GIM/DEMO_007.GIM", "dragon-sighting-report", "Dragon sighting report"},
    {"GIM/DEMO_008.GIM", "good-luck-caption", "Good luck caption"},
    {"GIM/DEMOENK.GIM", "manor-night", "Duke Bardorba's manor at night"},
    {"GIM/DEMOFIN.GIM", "demo-winter-credits", "Winter demo credits"},
    {"GIM/ENKEI.GIM", "manor-fire", "Duke Bardorba's manor in firelight"},
    {"GIM/ENKEI2.GIM", "secondary-residence-dawn",
     "Duke Bardorba's secondary residence at dawn"},
    {"GIM/EPI_E01B.GIM", "wanderer-caption-alternate",
     "Wanderer caption, alternate artwork"},
    {"GIM/EPI_INF.GIM", "secondary-residence-one-week-later",
     "Secondary residence, one week later caption"},
    {"GIM/EPILOGUE.GIM", "wanderer-caption", "Wanderer caption"},
    {"GIM/EV_MASK.GIM", "circular-vignette", "Circular vignette"},
    {"GIM/GAMEOVER.GIM", "game-over", "Game over caption"},
    {"GIM/HEADQUAT.GIM", "vkp-headquarters-night", "VKP headquarters at night"},
    {"GIM/JO.GIM", "durai-quotation", "A. J. Durai quotation"},
    {"GIM/JYO.GIM", "child-portrait", "Child portrait"},
    {"GIM/LOGO_28.GIM", "title-plain", "Vagrant Story title, plain lettering"},
    {"GIM/LOGO_29.GIM", "title-silver", "Vagrant Story title, silver logo"},
    {"GIM/LOGO_30.GIM", "title-handwritten",
     "Vagrant Story title, handwritten lettering"},
    {"GIM/LOGO_31.GIM", "title-bold", "Vagrant Story title, bold lettering"},
    {"GIM/LOGO_G22.GIM", "title-gold", "Vagrant Story title, gold logo"},
    {"GIM/MAIN03.GIM", "title-glowing-text",
     "Vagrant Story title, glowing lettering"},
    {"GIM/N_LEA.GIM", "lea-monde-caption", "Lea Monde caption"},
    {"GIM/SQUARE.GIM", "squaresoft-logo", "Squaresoft logo"},
    {"GIM/STAFF001.GIM", "credits-art-and-character-design",
     "Art direction and character design credits"},
    {"GIM/STAFF002.GIM", "credits-background-supervisors",
     "Background supervisor credits"},
    {"GIM/STAFF003.GIM", "credits-background-creators-hirata",
     "Background creator credits, Hirata group"},
    {"GIM/STAFF004.GIM", "credits-background-creators-sano",
     "Background creator credits, Sano group"},
    {"GIM/STAFF005.GIM", "credits-visual-effects", "Visual effects credits"},
    {"GIM/STAFF006.GIM", "credits-character-models", "Character model credits"},
    {"GIM/STAFF007.GIM", "credits-character-motion",
     "Character motion credits"},
    {"GIM/STAFF008.GIM", "credits-main-programmer", "Main programmer credit"},
    {"GIM/STAFF009.GIM", "credits-programmers", "Programmer credits"},
    {"GIM/STAFF010.GIM", "credits-planners", "Planner credits"},
    {"GIM/STAFF011.GIM", "credits-music-and-sound", "Music and sound credits"},
    {"GIM/STAFF012.GIM", "credits-executive-producers",
     "Executive producer credits"},
    {"GIM/STAFF013.GIM", "credits-producer-director",
     "Producer and director credit"},
    {"GIM/SUNRISE.GIM", "city-low-sun", "Walled city under a low sun"},
    {"GIM/VKP_0.GIM", "lea-monde-cathedral-report",
     "Lea Monde cathedral report"},
    {"GIM/VKP_1.GIM", "lea-monde-pursuit-report", "Lea Monde pursuit report"},
    {"GIM/VKP_2.GIM", "graylands-investigation-report",
     "Graylands investigation report"},
});

std::string AssetId(const SplashImageIdentity& image) {
  return std::format("asset.gim.{}", image.slug);
}

}  // namespace

std::span<const SplashImageIdentity> SplashImageIdentities() { return kImages; }

const SplashImageIdentity* SplashImageForSource(std::string_view source) {
  const auto found =
      std::ranges::find(kImages, source, &SplashImageIdentity::source);
  return found == kImages.end() ? nullptr : &*found;
}

std::optional<std::string> SplashImageIdForSource(std::string_view source) {
  const auto* image = SplashImageForSource(source);
  if (image == nullptr) return std::nullopt;
  return AssetId(*image);
}

std::string CanonicalSplashImageId(std::string_view id) {
  for (const auto& image : kImages) {
    const auto legacy = AssetIdForDiscPath(image.source);
    if (legacy && id == *legacy) return AssetId(image);
  }
  return std::string(id);
}

}  // namespace VS::Content
