#pragma once

#include <array>
#include <span>
#include <string_view>

// Original dialog-table order, independent of display order and wording.
namespace VS::Extract {
namespace event_text_roles {

inline constexpr auto kManorRaiders = std::to_array<std::string_view>({
    "text.event.manor-raiders.time-running-out",
    "text.event.manor-raiders.blades-approaching",
    "text.event.manor-raiders.hurry-the-escape",
    "text.event.manor-raiders.sentry-challenge",
});

inline constexpr auto kManorEntry = std::to_array<std::string_view>({
    "text.event.manor-entry.ashley-braces",
});

inline constexpr auto kManorStandoff = std::to_array<std::string_view>({
    "text.event.manor-standoff.halt-sydney",
    "text.event.manor-standoff.bowgun-threat",
    "text.event.manor-standoff.turn-order",
    "text.event.manor-standoff.knight-doubt",
    "text.event.manor-standoff.tie-legs",
    "text.event.manor-standoff.riskbreaker-recognized",
    "text.event.manor-standoff.repeat-restraint-order",
    "text.event.manor-standoff.sydney-lament",
    "text.event.manor-standoff.shouted-halt",
});

inline constexpr auto kManorRevival = std::to_array<std::string_view>({
    "text.event.manor-revival.alarm-for-sydney",
    "text.event.manor-revival.claim-the-target",
    "text.event.manor-revival.send-hardin-ahead",
    "text.event.manor-revival.stop-the-flight",
    "text.event.manor-revival.death-question",
    "text.event.manor-revival.dismiss-resurrection",
});

inline constexpr auto kDragonSummons = std::to_array<std::string_view>({
    "text.event.dragon-summons.wound-understated",
    "text.event.dragon-summons.respect-the-tales",
    "text.event.dragon-summons.call-the-dragon",
});

inline constexpr auto kManorEscape = std::to_array<std::string_view>({
    "text.event.manor-escape.parting-apology",
});

inline constexpr auto kCellarBriefing = std::to_array<std::string_view>({
    "text.event.cellar-briefing.exceptional-prophet",
    "text.event.cellar-briefing.revelations-spread",
    "text.event.cellar-briefing.miracle-reports",
    "text.event.cellar-briefing.listening-pause",
    "text.event.cellar-briefing.strange-gift",
    "text.event.cellar-briefing.reading-hearts",
    "text.event.cellar-briefing.devoted-followers",
    "text.event.cellar-briefing.tease-merlose",
    "text.event.cellar-briefing.protest-to-riot",
    "text.event.cellar-briefing.overdue-report",
    "text.event.cellar-briefing.safe-return-wish",
});

// The demo reports lead to a distinct, shortened version of the manor scenes.
inline constexpr auto kDemoStandoff = std::to_array<std::string_view>({
    "text.event.demo-standoff.halt-sydney",
    "text.event.demo-standoff.bowgun-threat",
    "text.event.demo-standoff.knight-doubt",
    "text.event.demo-standoff.turn-order",
    "text.event.demo-standoff.sydney-lament",
    "text.event.demo-standoff.alarm-for-sydney",
    "text.event.demo-standoff.shouted-halt",
    "text.event.demo-standoff.death-question",
    "text.event.demo-standoff.resurrection-taunt",
});

inline constexpr auto kDemoEscape = std::to_array<std::string_view>({
    "text.event.demo-escape.parting-apology",
});

inline constexpr auto kGraylandsOrders = std::to_array<std::string_view>({
    "text.event.graylands-orders.heldricht-introduction",
    "text.event.graylands-orders.immediate-departure",
    "text.event.graylands-orders.carriage-map",
    "text.event.graylands-orders.advance-agent",
    "text.event.graylands-orders.arrival-briefing",
    "text.event.graylands-orders.woman-agent-question",
    "text.event.graylands-orders.identify-merlose",
});

inline constexpr auto kForestWinds = std::to_array<std::string_view>({
    "text.event.forest-winds.direction-change",
});

// Four identical encoded notices: the timer tests hours, minutes, then
// seconds. The separate rating scene has readable grades plus raw codes.
inline constexpr auto kSceneTimer = std::to_array<std::string_view>({
    "text.event.scene-timer.hour-limit",
    "text.event.scene-timer.minute-band",
    "text.event.scene-timer.quarter-minute-band",
    "text.event.scene-timer.fastest-band",
});

inline constexpr auto kPicnicVision = std::to_array<std::string_view>({
    "text.event.picnic-vision.demand-a-stop",
    "text.event.picnic-vision.look-at-the-vision",
    "text.event.picnic-vision.marco-thirst",
    "text.event.picnic-vision.offer-wine",
    "text.event.picnic-vision.fetch-water",
    "text.event.picnic-vision.forbid-wine",
    "text.event.picnic-vision.praise-wine",
    "text.event.picnic-vision.marco-curiosity",
    "text.event.picnic-vision.ashley-shock",
    "text.event.picnic-vision.claim-the-truth",
    "text.event.picnic-vision.denounce-the-vision",
    "text.event.picnic-vision.question-doubt",
    "text.event.picnic-vision.unreliable-memories",
    "text.event.picnic-vision.vkp-implanted-lies",
    "text.event.picnic-vision.ashley-denial",
});

inline constexpr auto kHardinDeparture = std::to_array<std::string_view>({
    "text.event.hardin-departure.escort-the-inquisitor",
    "text.event.hardin-departure.question-sydney-plans",
    "text.event.hardin-departure.visit-guildenstern",
    "text.event.hardin-departure.seal-with-sigils",
    "text.event.hardin-departure.hardin-hesitates",
    "text.event.hardin-departure.reject-compulsion",
    "text.event.hardin-departure.forbid-a-repeat",
    "text.event.hardin-departure.fear-for-sydney",
    "text.event.hardin-departure.lead-the-way",
    "text.event.hardin-departure.recognize-merlose",
    "text.event.hardin-departure.question-sydney-actions",
});

inline constexpr auto kPrisonerSummoning = std::to_array<std::string_view>({
    "text.event.prisoner-summoning.escape-warning",
    "text.event.prisoner-summoning.question-the-magic",
    "text.event.prisoner-summoning.ask-hardin-to-look",
    "text.event.prisoner-summoning.brigade-strength",
    "text.event.prisoner-summoning.riskbreaker-power",
    "text.event.prisoner-summoning.ashley-as-vessel",
    "text.event.prisoner-summoning.borrowed-power",
    "text.event.prisoner-summoning.hardin-next-move",
    "text.event.prisoner-summoning.prolong-the-chase",
    "text.event.prisoner-summoning.hardin-protest",
    "text.event.prisoner-summoning.blades-taking-town",
    "text.event.prisoner-summoning.pursuit-wastes-time",
    "text.event.prisoner-summoning.reassure-hardin",
    "text.event.prisoner-summoning.duke-and-cardinal",
    "text.event.prisoner-summoning.stronger-than-titan",
    "text.event.prisoner-summoning.hardin-apology",
    "text.event.prisoner-summoning.dismiss-the-offense",
    "text.event.prisoner-summoning.curious-inquisitor",
    "text.event.prisoner-summoning.demand-the-plan",
    "text.event.prisoner-summoning.promised-feast",
    "text.event.prisoner-summoning.invoke-shade",
    "text.event.prisoner-summoning.bind-the-beast",
    "text.event.prisoner-summoning.help-father",
});

inline constexpr auto kCityOffer = std::to_array<std::string_view>({
    "text.event.city-offer.spare-rosencrantz",
    "text.event.city-offer.offer-city-power",
    "text.event.city-offer.urge-alliance",
    "text.event.city-offer.powers-nearly-ready",
    "text.event.city-offer.demand-merlose",
    "text.event.city-offer.family-rescue-hope",
    "text.event.city-offer.command-repentance",
});

inline constexpr auto kSharedVision = std::to_array<std::string_view>({
    "text.event.shared-vision.accuse-exploitation",
    "text.event.shared-vision.claim-opportunity",
    "text.event.shared-vision.assert-necessity",
    "text.event.shared-vision.worm-insult",
    "text.event.shared-vision.justify-expulsion",
    "text.event.shared-vision.mock-the-praise",
    "text.event.shared-vision.demand-the-key",
    "text.event.shared-vision.evasive-reply",
    "text.event.shared-vision.death-threat",
    "text.event.shared-vision.riskbreaker-defiance",
    "text.event.shared-vision.samantha-confusion",
    "text.event.shared-vision.unfamiliar-view",
    "text.event.shared-vision.dual-presence",
    "text.event.shared-vision.call-to-samantha",
    "text.event.shared-vision.question-location",
    "text.event.shared-vision.explain-the-link",
    "text.event.shared-vision.guildenstern-alarm",
    "text.event.shared-vision.sense-hidden-presence",
    "text.event.shared-vision.vision-ends",
    "text.event.shared-vision.rejoin-tieger",
    "text.event.shared-vision.samantha-agrees",
});

inline constexpr auto kFalseMemories = std::to_array<std::string_view>({
    "text.event.false-memories.initial-disbelief",
    "text.event.false-memories.kingsguard-tragedy",
    "text.event.false-memories.reject-that-history",
    "text.event.false-memories.assassin-revelation",
    "text.event.false-memories.blind-obedience",
    "text.event.false-memories.appeal-to-gods",
    "text.event.false-memories.guilt-exploited",
    "text.event.false-memories.fabricated-hatred",
    "text.event.false-memories.self-directed-blame",
    "text.event.false-memories.renewed-denial",
    "text.event.false-memories.abilities-as-proof",
    "text.event.false-memories.killing-skills-return",
    "text.event.false-memories.ashley-scream",
    "text.event.false-memories.nature-of-memory",
    "text.event.false-memories.bury-pain",
    "text.event.false-memories.invent-comfort",
    "text.event.false-memories.believe-fabrications",
    "text.event.false-memories.vkp-brand",
    "text.event.false-memories.willing-accomplice",
    "text.event.false-memories.erase-guilt",
    "text.event.false-memories.question-sydney-motive",
    "text.event.false-memories.offer-the-truth",
    "text.event.false-memories.reject-the-truth",
    "text.event.false-memories.belief-takes-root",
    "text.event.false-memories.demons-and-dead",
    "text.event.false-memories.question-illusions",
    "text.event.false-memories.borrowed-sight",
    "text.event.false-memories.seeing-the-past",
    "text.event.false-memories.hearing-the-past",
    "text.event.false-memories.question-hearing",
    "text.event.false-memories.stop-sydney",
    "text.event.false-memories.pursue-the-truth",
});

inline constexpr auto kDoorRelease = std::to_array<std::string_view>({
    "text.event.door-release.unlock-notice",
});

inline constexpr auto kUnexpectedPartner = std::to_array<std::string_view>({
    "text.event.unexpected-partner.case-comparison",
    "text.event.unexpected-partner.borrowed-senses",
    "text.event.unexpected-partner.shared-rhythm",
    "text.event.unexpected-partner.question-allegiance",
    "text.event.unexpected-partner.limits-of-sight",
    "text.event.unexpected-partner.rosencrantz-introduction",
    "text.event.unexpected-partner.question-purpose",
    "text.event.unexpected-partner.lesait-assignment",
    "text.event.unexpected-partner.solitary-duty",
    "text.event.unexpected-partner.reject-reassignment",
    "text.event.unexpected-partner.ignorance-retort",
});

inline constexpr auto kHeartSeer = std::to_array<std::string_view>({
    "text.event.heart-seer.challenge-the-seer",
    "text.event.heart-seer.manor-motive",
    "text.event.heart-seer.demand-answers",
    "text.event.heart-seer.key-to-inheritance",
    "text.event.heart-seer.question-the-key",
    "text.event.heart-seer.dying-bearer",
    "text.event.heart-seer.preserve-bloodline",
    "text.event.heart-seer.claim-the-legacy",
    "text.event.heart-seer.order-departure",
    "text.event.heart-seer.question-own-power",
    "text.event.heart-seer.distant-sight",
    "text.event.heart-seer.awakened-heart-sight",
    "text.event.heart-seer.question-talent",
    "text.event.heart-seer.shared-energy",
    "text.event.heart-seer.negative-energy",
    "text.event.heart-seer.dormant-gift",
    "text.event.heart-seer.identify-dark",
    "text.event.heart-seer.hardin-confirms",
    "text.event.heart-seer.ask-about-sydney",
    "text.event.heart-seer.strongest-seer",
    "text.event.heart-seer.will-and-memory",
    "text.event.heart-seer.unknown-powers",
    "text.event.heart-seer.merlose-sorrow",
    "text.event.heart-seer.ask-why",
    "text.event.heart-seer.doubt-his-honesty",
    "text.event.heart-seer.doubt-free-belief",
    "text.event.heart-seer.universal-deceit",
    "text.event.heart-seer.clerics-and-sorcerers",
    "text.event.heart-seer.challenge-merlose",
    "text.event.heart-seer.defend-sydney",
    "text.event.heart-seer.grimoire-purpose",
    "text.event.heart-seer.unanswered-question",
    "text.event.heart-seer.accept-departure",
    "text.event.heart-seer.warn-hardin",
    "text.event.heart-seer.fetch-rope",
});

inline constexpr auto kGrimoireDispute = std::to_array<std::string_view>({
    "text.event.grimoire-dispute.living-covenant",
    "text.event.grimoire-dispute.question-the-book",
    "text.event.grimoire-dispute.recognize-sydney",
    "text.event.grimoire-dispute.unfit-for-power",
    "text.event.grimoire-dispute.duke-alliance",
    "text.event.grimoire-dispute.accuse-divine-ambition",
    "text.event.grimoire-dispute.dismiss-accusation",
    "text.event.grimoire-dispute.church-manipulation",
    "text.event.grimoire-dispute.empty-miracles",
    "text.event.grimoire-dispute.samantha-as-sheep",
    "text.event.grimoire-dispute.faith-as-narcotic",
    "text.event.grimoire-dispute.demonic-savior",
    "text.event.grimoire-dispute.samantha-rebuke",
    "text.event.grimoire-dispute.love-as-temptation",
    "text.event.grimoire-dispute.warn-samantha",
    "text.event.grimoire-dispute.cardinal-agent",
    "text.event.grimoire-dispute.praise-guildenstern-will",
    "text.event.grimoire-dispute.rival-shepherd",
    "text.event.grimoire-dispute.threaten-control",
    "text.event.grimoire-dispute.urge-haste",
    "text.event.grimoire-dispute.samantha-outrage",
    "text.event.grimoire-dispute.promise-victory",
    "text.event.grimoire-dispute.question-grimoire",
});

inline constexpr auto kMerloseAppeal = std::to_array<std::string_view>({
    "text.event.merlose-appeal.cry-for-ashley",
    "text.event.merlose-appeal.ask-her-location",
    "text.event.merlose-appeal.look-above",
});

inline constexpr auto kWellspringLesson = std::to_array<std::string_view>({
    "text.event.wellspring-lesson.ignorance-reproach",
    "text.event.wellspring-lesson.challenge-knowledge",
    "text.event.wellspring-lesson.lone-outsider",
    "text.event.wellspring-lesson.vkp-awareness",
    "text.event.wellspring-lesson.concealed-truth",
    "text.event.wellspring-lesson.request-explanation",
    "text.event.wellspring-lesson.unexpected-pursuit",
    "text.event.wellspring-lesson.reinforcements-explained",
    "text.event.wellspring-lesson.confirm-vkp-knowledge",
    "text.event.wellspring-lesson.investigation-duty",
    "text.event.wellspring-lesson.identify-wellspring",
    "text.event.wellspring-lesson.question-wellspring",
    "text.event.wellspring-lesson.touched-by-dark",
    "text.event.wellspring-lesson.beyond-mortality",
    "text.event.wellspring-lesson.unruly-power",
    "text.event.wellspring-lesson.parliament-barrier",
    "text.event.wellspring-lesson.city-connection",
    "text.event.wellspring-lesson.priestess-legacy",
    "text.event.wellspring-lesson.hunger-for-fodder",
    "text.event.wellspring-lesson.ashley-realization",
    "text.event.wellspring-lesson.quake-casualties",
    "text.event.wellspring-lesson.hungry-spirits",
    "text.event.wellspring-lesson.territorial-struggle",
    "text.event.wellspring-lesson.parliament-champion",
    "text.event.wellspring-lesson.doubt-rosencrantz",
    "text.event.wellspring-lesson.insist-on-honesty",
    "text.event.wellspring-lesson.missing-evidence",
    "text.event.wellspring-lesson.seek-proof",
    "text.event.wellspring-lesson.sundown-ultimatum",
    "text.event.wellspring-lesson.snowfly-guidance",
});

inline constexpr auto kDoubtAfterVision = std::to_array<std::string_view>({
    "text.event.doubt-after-vision.imposed-will",
    "text.event.doubt-after-vision.question-sydney-history",
});

inline constexpr auto kRosencrantzChallenge = std::to_array<std::string_view>({
    "text.event.rosencrantz-challenge.curiosity-about-sydney",
    "text.event.rosencrantz-challenge.order-the-killing",
    "text.event.rosencrantz-challenge.command-the-dark",
    "text.event.rosencrantz-challenge.accept-orders",
    "text.event.rosencrantz-challenge.greet-ashley",
    "text.event.rosencrantz-challenge.awaited-duel",
    "text.event.rosencrantz-challenge.question-the-challenge",
    "text.event.rosencrantz-challenge.long-acquaintance",
    "text.event.rosencrantz-challenge.startled-reaction",
    "text.event.rosencrantz-challenge.vkp-manipulation",
    "text.event.rosencrantz-challenge.lost-employment",
    "text.event.rosencrantz-challenge.ashley-shock",
    "text.event.rosencrantz-challenge.memory-threat",
});

inline constexpr auto kPicnicAftermath = std::to_array<std::string_view>({
    "text.event.picnic-aftermath.praise-the-shots",
    "text.event.picnic-aftermath.dismiss-peasants",
    "text.event.picnic-aftermath.blame-misfortune",
    "text.event.picnic-aftermath.witness-code",
    "text.event.picnic-aftermath.blame-the-picnic",
    "text.event.picnic-aftermath.claim-justice",
    "text.event.picnic-aftermath.justify-sacrifices",
    "text.event.picnic-aftermath.question-sacrifices",
    "text.event.picnic-aftermath.demand-a-reason",
    "text.event.picnic-aftermath.innocent-victims",
    "text.event.picnic-aftermath.duty-to-protect",
    "text.event.picnic-aftermath.question-commandant",
    "text.event.picnic-aftermath.mock-the-preacher",
    "text.event.picnic-aftermath.commandant-alarm",
    "text.event.picnic-aftermath.ask-what-happened",
});

inline constexpr auto kLichSpirit = std::to_array<std::string_view>({
    "text.event.lich-spirit.spirit-address",
    "text.event.lich-spirit.teleportation-learned",
});

inline constexpr auto kTimeRating = std::to_array<std::string_view>({
    "text.event.time-rating.bad-result",
    "text.event.time-rating.cool-result",
    "text.event.time-rating.great-result",
    "text.event.time-rating.excellent-result",
});

inline constexpr auto kWanderingSouls = std::to_array<std::string_view>({
    "text.event.wandering-souls.seek-empty-bodies",
    "text.event.wandering-souls.walking-dead-origin",
    "text.event.wandering-souls.voices-in-wind",
    "text.event.wandering-souls.gather-survivors",
    "text.event.wandering-souls.join-tieger",
    "text.event.wandering-souls.grissom-obeys",
    "text.event.wandering-souls.fear-of-death",
    "text.event.wandering-souls.promise-survival",
    "text.event.wandering-souls.unfinished-promise",
    "text.event.wandering-souls.immortal-discovered",
    "text.event.wandering-souls.seek-sydney",
    "text.event.wandering-souls.cardinal-ambition",
    "text.event.wandering-souls.dismiss-concern",
    "text.event.wandering-souls.butcher-insult",
});

inline constexpr auto kLostCommand = std::to_array<std::string_view>({
    "text.event.lost-command.surrender-demand",
    "text.event.lost-command.retained-skills",
    "text.event.lost-command.question-killing-skills",
    "text.event.lost-command.praise-vkp",
    "text.event.lost-command.shared-unit",
    "text.event.lost-command.question-unit",
    "text.event.lost-command.kingsguard-guess",
    "text.event.lost-command.mock-kingsguard",
    "text.event.lost-command.another-deception",
    "text.event.lost-command.summer-recollection",
    "text.event.lost-command.shared-summer-memory",
});

inline constexpr auto kRiskbreakerHistory = std::to_array<std::string_view>({
    "text.event.riskbreaker-history.former-purpose",
    "text.event.riskbreaker-history.above-law",
    "text.event.riskbreaker-history.political-assassins",
    "text.event.riskbreaker-history.public-disguise",
    "text.event.riskbreaker-history.commandant-conscience",
    "text.event.riskbreaker-history.vkp-retention",
    "text.event.riskbreaker-history.ask-about-rosencrantz",
    "text.event.riskbreaker-history.clarify-question",
    "text.event.riskbreaker-history.vkp-recruitment",
    "text.event.riskbreaker-history.infiltrate-cult",
    "text.event.riskbreaker-history.new-allies",
    "text.event.riskbreaker-history.ask-allegiance",
    "text.event.riskbreaker-history.dual-allegiance",
    "text.event.riskbreaker-history.shared-discontent",
    "text.event.riskbreaker-history.criminal-methods",
    "text.event.riskbreaker-history.nations-as-prey",
    "text.event.riskbreaker-history.attempted-forgetting",
    "text.event.riskbreaker-history.madness-and-suicide",
    "text.event.riskbreaker-history.turn-the-tables",
    "text.event.riskbreaker-history.identify-enemies",
    "text.event.riskbreaker-history.ruling-elite",
    "text.event.riskbreaker-history.inherited-privilege",
    "text.event.riskbreaker-history.exploitative-financiers",
    "text.event.riskbreaker-history.pawns-awaken",
    "text.event.riskbreaker-history.remaining-prize",
    "text.event.riskbreaker-history.name-the-city",
    "text.event.riskbreaker-history.rival-claimants",
    "text.event.riskbreaker-history.sydney-holds-key",
    "text.event.riskbreaker-history.question-vessel-purpose",
    "text.event.riskbreaker-history.approaching-deadline",
    "text.event.riskbreaker-history.blades-as-proxies",
    "text.event.riskbreaker-history.corrupt-knights",
    "text.event.riskbreaker-history.rematch-warning",
    "text.event.riskbreaker-history.mock-defeat",
    "text.event.riskbreaker-history.defiant-reply",
    "text.event.riskbreaker-history.reflect-on-self-deception",
});

inline constexpr auto kForestPursuit = std::to_array<std::string_view>({
    "text.event.forest-pursuit.confirm-entry",
    "text.event.forest-pursuit.snowfly-grave",
    "text.event.forest-pursuit.greet-rosencrantz",
    "text.event.forest-pursuit.greet-grissom",
    "text.event.forest-pursuit.ask-route",
    "text.event.forest-pursuit.through-the-wood",
    "text.event.forest-pursuit.question-pursuit",
    "text.event.forest-pursuit.avenge-duane",
    "text.event.forest-pursuit.endorse-revenge",
    "text.event.forest-pursuit.caution-against-foe",
    "text.event.forest-pursuit.divine-confidence",
    "text.event.forest-pursuit.power-of-dark",
    "text.event.forest-pursuit.remind-the-deal",
    "text.event.forest-pursuit.find-the-key",
    "text.event.forest-pursuit.accept-task",
    "text.event.forest-pursuit.unusual-sydney",
    "text.event.forest-pursuit.request-details",
    "text.event.forest-pursuit.gathering-monsters",
    "text.event.forest-pursuit.confident-reservation",
    "text.event.forest-pursuit.hyaena-taunt",
    "text.event.forest-pursuit.defend-caution",
    "text.event.forest-pursuit.identify-summoner",
    "text.event.forest-pursuit.overflowing-power",
    "text.event.forest-pursuit.controlled-flood",
    "text.event.forest-pursuit.ask-meaning",
    "text.event.forest-pursuit.mock-slowness",
    "text.event.forest-pursuit.deliberate-surge",
    "text.event.forest-pursuit.ask-motive",
    "text.event.forest-pursuit.unanswered-motive",
    "text.event.forest-pursuit.snowfly-trail",
    "text.event.forest-pursuit.strongest-darkness",
    "text.event.forest-pursuit.call-to-wait",
});

inline constexpr auto kHardinPast = std::to_array<std::string_view>({
    "text.event.hardin-past.revenge-motive",
    "text.event.hardin-past.forbid-scrying",
    "text.event.hardin-past.lost-brother",
    "text.event.hardin-past.angry-denial",
    "text.event.hardin-past.reject-blame",
    "text.event.hardin-past.witch-accusation",
    "text.event.hardin-past.fast-pursuers",
    "text.event.hardin-past.hounds-on-scent",
});

inline constexpr auto kSuccessionTest = std::to_array<std::string_view>({
    "text.event.succession-test.demand-key-location",
    "text.event.succession-test.deny-knowledge",
    "text.event.succession-test.threaten-interrogation",
    "text.event.succession-test.insist-on-ignorance",
    "text.event.succession-test.demand-any-clue",
    "text.event.succession-test.recognize-power",
    "text.event.succession-test.outside-wellspring",
    "text.event.succession-test.dark-beyond-city",
    "text.event.succession-test.cardinal-warning",
    "text.event.succession-test.check-secrecy",
    "text.event.succession-test.confirm-secrecy",
    "text.event.succession-test.seize-the-city",
    "text.event.succession-test.propose-rite",
    "text.event.succession-test.key-discovery",
    "text.event.succession-test.question-the-key",
    "text.event.succession-test.name-blood-sin",
    "text.event.succession-test.feigned-recognition",
    "text.event.succession-test.suspect-a-test",
    "text.event.succession-test.request-key-explanation",
    "text.event.succession-test.bearer-right",
    "text.event.succession-test.phantom-sacrifice",
    "text.event.succession-test.plentiful-souls",
    "text.event.succession-test.demand-proof",
    "text.event.succession-test.expose-deception",
    "text.event.succession-test.familiar-name",
});

inline constexpr auto kRoodInverse = std::to_array<std::string_view>({
    "text.event.rood-inverse.inquisition-origin",
    "text.event.rood-inverse.tattoo-name",
    "text.event.rood-inverse.sydney-holds-key",
    "text.event.rood-inverse.question-discovery",
    "text.event.rood-inverse.back-tattoo",
    "text.event.rood-inverse.betrayal-realized",
    "text.event.rood-inverse.deny-betrayal",
    "text.event.rood-inverse.question-sydney-refusal",
    "text.event.rood-inverse.duke-near-death",
    "text.event.rood-inverse.fear-duke-wishes",
    "text.event.rood-inverse.shout-to-stop",
});

inline constexpr auto kBloodSinTheft = std::to_array<std::string_view>({
    "text.event.blood-sin-theft.tyrant-isolation",
    "text.event.blood-sin-theft.false-courtiers",
    "text.event.blood-sin-theft.harvest-of-death",
    "text.event.blood-sin-theft.challenge-leader",
    "text.event.blood-sin-theft.tyranny-vision",
    "text.event.blood-sin-theft.blindness-to-folly",
    "text.event.blood-sin-theft.demand-decision",
    "text.event.blood-sin-theft.threaten-refusal",
    "text.event.blood-sin-theft.promise-retribution",
    "text.event.blood-sin-theft.point-to-pawn",
    "text.event.blood-sin-theft.invalid-rite",
    "text.event.blood-sin-theft.warn-disaster",
    "text.event.blood-sin-theft.cry-for-sydney",
    "text.event.blood-sin-theft.anguished-cry",
    "text.event.blood-sin-theft.evacuate-hardin",
    "text.event.blood-sin-theft.invoke-wing",
    "text.event.blood-sin-theft.call-to-wait",
    "text.event.blood-sin-theft.duke-as-father",
    "text.event.blood-sin-theft.complete-spell",
    "text.event.blood-sin-theft.concede-immortality",
    "text.event.blood-sin-theft.claim-trophy",
});

inline constexpr auto kKnightWithdrawal = std::to_array<std::string_view>({
    "text.event.knight-withdrawal.praise-riskbreaker",
    "text.event.knight-withdrawal.reject-flattery",
    "text.event.knight-withdrawal.ask-neesa-to-fly",
    "text.event.knight-withdrawal.flight-confirmed",
    "text.event.knight-withdrawal.discover-grissom",
});

inline constexpr auto kDistantMerlose = std::to_array<std::string_view>({
    "text.event.distant-merlose.broken-call",
    "text.event.distant-merlose.confirm-riot-alive",
    "text.event.distant-merlose.recognize-merlose",
    "text.event.distant-merlose.seek-location",
});

inline constexpr auto kForestWitnesses = std::to_array<std::string_view>({
    "text.event.forest-witnesses.question-the-stench",
    "text.event.forest-witnesses.recognize-rosencrantz",
    "text.event.forest-witnesses.report-wellspring",
    "text.event.forest-witnesses.ask-opinion",
    "text.event.forest-witnesses.day-of-oddities",
    "text.event.forest-witnesses.accept-darkness",
    "text.event.forest-witnesses.doubt-the-unseen",
    "text.event.forest-witnesses.blinded-by-dark",
    "text.event.forest-witnesses.doubt-quake-origin",
    "text.event.forest-witnesses.question-sacrifices",
    "text.event.forest-witnesses.suggest-inquiry",
    "text.event.forest-witnesses.ask-whom",
    "text.event.forest-witnesses.dead-as-witnesses",
    "text.event.forest-witnesses.praise-riskbreaker",
    "text.event.forest-witnesses.assassin-accusation",
    "text.event.forest-witnesses.dismiss-accusation",
    "text.event.forest-witnesses.invoke-memory",
});

inline constexpr auto kGallowsSoul = std::to_array<std::string_view>({
    "text.event.gallows-soul.confront-sydney",
    "text.event.gallows-soul.acknowledge-riskbreaker",
    "text.event.gallows-soul.fearful-conformity",
    "text.event.gallows-soul.ashley-exception",
    "text.event.gallows-soul.effortless-action",
    "text.event.gallows-soul.ominous-comparison",
    "text.event.gallows-soul.missing-soul",
    "text.event.gallows-soul.body-and-soul",
    "text.event.gallows-soul.storybook-separation",
    "text.event.gallows-soul.seek-the-soul",
    "text.event.gallows-soul.vkp-training",
    "text.event.gallows-soul.soul-withdrawal",
    "text.event.gallows-soul.demand-revelation",
});

inline constexpr auto kGallowsChase = std::to_array<std::string_view>({
    "text.event.gallows-chase.accuse-family-murder",
    "text.event.gallows-chase.fallen-knights",
    "text.event.gallows-chase.failed-protection",
    "text.event.gallows-chase.failed-duties",
    "text.event.gallows-chase.renew-accusation",
    "text.event.gallows-chase.ashley-fury",
    "text.event.gallows-chase.challenge-pursuit",
    "text.event.gallows-chase.seek-outside-truth",
    "text.event.gallows-chase.question-the-game",
    "text.event.gallows-chase.call-hardin",
    "text.event.gallows-chase.merlose-calls-ashley",
    "text.event.gallows-chase.ashley-calls-merlose",
    "text.event.gallows-chase.ignore-the-hostage",
    "text.event.gallows-chase.shade-absolution",
    "text.event.gallows-chase.awaken-inner-power",
    "text.event.gallows-chase.propose-game",
    "text.event.gallows-chase.hunter-and-hart",
    "text.event.gallows-chase.warn-of-snares",
    "text.event.gallows-chase.riskbreaker-invitation",
    "text.event.gallows-chase.halt-sydney",
    "text.event.gallows-chase.frustration",
    "text.event.gallows-chase.abilities-restored",
    "text.event.gallows-chase.question-awakening",
    "text.event.gallows-chase.ashley-invitation",
});

// Three pause-only beats. Both parents use the shared pause.
inline constexpr auto kGardenMemory = std::to_array<std::string_view>({
    "text.event.garden-memory.parents-shared-pause",
    "text.event.garden-memory.mother-long-pause",
    "text.event.garden-memory.child-short-pause",
});

inline constexpr auto kGrissomReturn = std::to_array<std::string_view>({
    "text.event.grissom-return.request-delay",
    "text.event.grissom-return.unresponsive-body",
    "text.event.grissom-return.pained-groan",
    "text.event.grissom-return.refuse-help",
    "text.event.grissom-return.question-transformation",
    "text.event.grissom-return.announce-death",
    "text.event.grissom-return.join-the-dead",
    "text.event.grissom-return.ironic-fate",
    "text.event.grissom-return.find-own-corpse",
    "text.event.grissom-return.grissom-howl",
    "text.event.grissom-return.voices-demand-slaughter",
    "text.event.grissom-return.question-the-voice",
    "text.event.grissom-return.voices-lament",
    "text.event.grissom-return.invitation-to-join",
    "text.event.grissom-return.renewed-kill-order",
    "text.event.grissom-return.speaking-walls",
    "text.event.grissom-return.accuse-friends",
    "text.event.grissom-return.warn-of-body-theft",
    "text.event.grissom-return.defend-own-flesh",
    "text.event.grissom-return.call-to-grissom",
});

inline constexpr auto kDoorLever = std::to_array<std::string_view>({
    "text.event.door-lever.inspect-lever",
    "text.event.door-lever.pull-choice",
    "text.event.door-lever.leave-choice",
    "text.event.door-lever.already-unlocked",
});

inline constexpr auto kFamilyFarewell = std::to_array<std::string_view>({
    "text.event.family-farewell.marco-greeting",
    "text.event.family-farewell.apologize-to-marco",
    "text.event.family-farewell.marco-courage",
    "text.event.family-farewell.recognize-tia",
    "text.event.family-farewell.welcome-ashley",
    "text.event.family-farewell.duty-fulfilled",
    "text.event.family-farewell.brief-happiness",
    "text.event.family-farewell.lifetime-of-love",
    "text.event.family-farewell.marco-consoles",
    "text.event.family-farewell.ashley-falters",
    "text.event.family-farewell.trust-the-heart",
    "text.event.family-farewell.tia-love",
    "text.event.family-farewell.call-riot-home",
    "text.event.family-farewell.unfinished-story",
});

// Fifteen encoded interlude lines: staging and speakers, not translations.
inline constexpr auto kManorOccupation = std::to_array<std::string_view>({
    "text.event.manor-occupation.hardin-opening",
    "text.event.manor-occupation.hardin-follow-up",
    "text.event.manor-occupation.entrance-exchange",
    "text.event.manor-occupation.reply-before-report",
});

inline constexpr auto kHostageReport = std::to_array<std::string_view>({
    "text.event.hostage-report.commander-backdrop",
    "text.event.hostage-report.knight-backdrop-reply",
    "text.event.hostage-report.commander-effect-cue",
    "text.event.hostage-report.commander-continuation",
    "text.event.hostage-report.knight-close-reply",
    "text.event.hostage-report.commander-before-report",
});

inline constexpr auto kSydneyObjective = std::to_array<std::string_view>({
    "text.event.sydney-objective.sydney-approach",
    "text.event.sydney-objective.hardin-walking-reply",
    "text.event.sydney-objective.hardin-after-stop",
    "text.event.sydney-objective.sydney-camera-turn",
    "text.event.sydney-objective.sydney-before-report",
});

// Of 179 debug rows, 178 contain raw codes or unidentified glyphs; one only
// sets presentation. Name actions, not translations. Room/event pairs
// distinguish room entries from direct event loads.
inline constexpr auto kDebugPursuit = std::to_array<std::string_view>({
    "text.event.debug-pursuit.forest-menu",
    "text.event.debug-pursuit.keep-and-undercity-menu",
    "text.event.debug-pursuit.reserved-choice",
    "text.event.debug-pursuit.close-menu",
    "text.event.debug-pursuit.tircolas-event",
    "text.event.debug-pursuit.faerie-circle",
    "text.event.debug-pursuit.soft-rains",
    "text.event.debug-pursuit.hewn-witnesses",
    "text.event.debug-pursuit.hewn-memories",
    "text.event.debug-pursuit.cathedral-light-and-dark",
    "text.event.debug-pursuit.back-to-menu",
    "text.event.debug-pursuit.keep-duel-challenge",
    "text.event.debug-pursuit.keep-surrender",
    "text.event.debug-pursuit.keep-unit-history",
    "text.event.debug-pursuit.stair-pulse-check",
    "text.event.debug-pursuit.black-waters-withdrawal",
    "text.event.debug-pursuit.stair-grissom-return",
    "text.event.debug-pursuit.plateia-lumitar",
    "text.event.debug-pursuit.reserved-notice",
});

inline constexpr auto kDebugStory = std::to_array<std::string_view>({
    "text.event.debug-story.encounters-menu",
    "text.event.debug-story.collapse-menu",
    "text.event.debug-story.epilogue-and-town-menu",
    "text.event.debug-story.pursuit-and-finale-menu",
    "text.event.debug-story.reserved-exit",
    "text.event.debug-story.close-menu",
    "text.event.debug-story.gallows-soul",
    "text.event.debug-story.chamber-of-reason",
    "text.event.debug-story.chamber-of-fear",
    "text.event.debug-story.smokebarrel-stair",
    "text.event.debug-story.wine-guild-hall",
    "text.event.debug-story.withered-spring",
    "text.event.debug-story.traitors-parting",
    "text.event.debug-story.back-to-menu",
    "text.event.debug-story.collapse-transition",
    "text.event.debug-story.escape-warning",
    "text.event.debug-story.quake-flight",
    "text.event.debug-story.tieger-farewell",
    "text.event.debug-story.collapse-camera-orbit",
    "text.event.debug-story.collapse-group-animation",
    "text.event.debug-story.collapse-music-fade",
    "text.event.debug-story.hardin-farewell",
    "text.event.debug-story.duke-reunion",
    "text.event.debug-story.wanderer-epilogue",
    "text.event.debug-story.master-fell",
    "text.event.debug-story.rue-sant-dalsa",
    "text.event.debug-story.faerie-circle-snowflies",
    "text.event.debug-story.tircolas-souls",
    "text.event.debug-story.hewn-from-nature",
    "text.event.debug-story.warriors-rest",
    "text.event.debug-story.mines-distant-call",
    "text.event.debug-story.hardin-history",
    "text.event.debug-story.succession-test",
    "text.event.debug-story.blood-sin-theft",
    "text.event.debug-story.cathedral-atrium",
    "text.event.debug-story.family-farewell",
});

inline constexpr auto kDebugTrials = std::to_array<std::string_view>({
    "text.event.debug-trials.mines-and-quarry-menu",
    "text.event.debug-trials.cathedral-menu",
    "text.event.debug-trials.special-scenes-menu",
    "text.event.debug-trials.close-menu",
    "text.event.debug-trials.fishmarket-room",
    "text.event.debug-trials.fishmarket-event",
    "text.event.debug-trials.miners-end-room",
    "text.event.debug-trials.miners-end-event",
    "text.event.debug-trials.holy-land-room",
    "text.event.debug-trials.holy-land-event",
    "text.event.debug-trials.reserved-choice",
    "text.event.debug-trials.back-to-menu",
    "text.event.debug-trials.truth-and-lies-room",
    "text.event.debug-trials.truth-and-lies-event",
    "text.event.debug-trials.sanity-room",
    "text.event.debug-trials.sanity-event",
    "text.event.debug-trials.forgotten-pathway",
    "text.event.debug-trials.natures-womb",
    "text.event.debug-trials.shin-vice",
    "text.event.debug-trials.hewn-setup",
    "text.event.debug-trials.black-waters-withdrawal",
    "text.event.debug-trials.sacrifice-aftermath",
    "text.event.debug-trials.collapse-room",
    "text.event.debug-trials.hewn-setup-notice",
    "text.event.debug-trials.reserved-notice",
    "text.event.debug-trials.reserved-reply",
});

inline constexpr auto kDebugEncounters = std::to_array<std::string_view>({
    "text.event.debug-encounters.mines-and-sanctum-menu",
    "text.event.debug-encounters.forest-and-maiden-menu",
    "text.event.debug-encounters.depths-and-order-menu",
    "text.event.debug-encounters.undercity-menu",
    "text.event.debug-encounters.quarry-and-temple-menu",
    "text.event.debug-encounters.cathedral-menu",
    "text.event.debug-encounters.reserved-exit",
    "text.event.debug-encounters.close-menu",
    "text.event.debug-encounters.battles-beginning-room",
    "text.event.debug-encounters.battles-beginning-event",
    "text.event.debug-encounters.smeltry-intro",
    "text.event.debug-encounters.smeltry-resolution",
    "text.event.debug-encounters.traitors-parting-room",
    "text.event.debug-encounters.traitors-parting-event",
    "text.event.debug-encounters.sanctum-stairway",
    "text.event.debug-encounters.back-to-menu",
    "text.event.debug-encounters.forest-return-room",
    "text.event.debug-encounters.forest-wind-event",
    "text.event.debug-encounters.burial-room",
    "text.event.debug-encounters.burial-event",
    "text.event.debug-encounters.iron-maiden-room",
    "text.event.debug-encounters.iron-maiden-event",
    "text.event.debug-encounters.dining-room",
    "text.event.debug-encounters.distant-call-event",
    "text.event.debug-encounters.reborn-room",
    "text.event.debug-encounters.reborn-event",
    "text.event.debug-encounters.reserved-choice",
    "text.event.debug-encounters.order-and-chaos-room",
    "text.event.debug-encounters.order-and-chaos-event",
    "text.event.debug-encounters.gemsword-room",
    "text.event.debug-encounters.gemsword-event",
    "text.event.debug-encounters.bazaar-room",
    "text.event.debug-encounters.lich-spirit-event",
    "text.event.debug-encounters.fear-of-fall-room",
    "text.event.debug-encounters.fear-of-fall-event",
    "text.event.debug-encounters.torture-room",
    "text.event.debug-encounters.torture-event",
    "text.event.debug-encounters.wage-hall-room",
    "text.event.debug-encounters.wage-hall-event",
    "text.event.debug-encounters.chamber-of-reason-event",
    "text.event.debug-encounters.ailments-room",
    "text.event.debug-encounters.ailments-event",
    "text.event.debug-encounters.confessional-room",
    "text.event.debug-encounters.confessional-event",
    "text.event.debug-encounters.idealist-room",
    "text.event.debug-encounters.merlose-appeal-event",
});

inline constexpr auto kDebugCellar = std::to_array<std::string_view>({
    "text.event.debug-cellar.cellar-menu",
    "text.event.debug-cellar.sanctum-menu",
    "text.event.debug-cellar.briefing-and-entry-menu",
    "text.event.debug-cellar.close-menu",
    "text.event.debug-cellar.cathedral-report",
    "text.event.debug-cellar.pursuit-report",
    "text.event.debug-cellar.fear-encounter",
    "text.event.debug-cellar.gallows-room",
    "text.event.debug-cellar.gallows-event",
    "text.event.debug-cellar.winehall-room",
    "text.event.debug-cellar.winehall-event",
    "text.event.debug-cellar.back-to-menu",
    // Both lead to the same notice. Their suffixes match the room/event pairs.
    "text.event.debug-cellar.reserved-room-choice",
    "text.event.debug-cellar.reserved-event-choice",
    "text.event.debug-cellar.sacrilege-room",
    "text.event.debug-cellar.sacrilege-event",
    "text.event.debug-cellar.chantry-room",
    "text.event.debug-cellar.chantry-event",
    "text.event.debug-cellar.cheap-red-wine",
    "text.event.debug-cellar.unavailable-notice",
    "text.event.debug-cellar.entrance-to-darkness",
    "text.event.debug-cellar.magnate-chambers",
    "text.event.debug-cellar.fear-entry",
    "text.event.debug-cellar.martyrs-shrine",
    "text.event.debug-cellar.vkp-briefing",
    "text.event.debug-cellar.merlose-briefing",
    "text.event.debug-cellar.childhood-memory",
});

inline constexpr auto kDebugDialog = std::to_array<std::string_view>({
    "text.event.debug-dialog.choice-prompt",
    "text.event.debug-dialog.tall-response",
    "text.event.debug-dialog.empty-justification",
});

inline constexpr auto kDebugManor = std::to_array<std::string_view>({
    "text.event.debug-manor.occupation-menu",
    "text.event.debug-manor.standoff-menu",
    "text.event.debug-manor.credits-menu",
    "text.event.debug-manor.close-menu",
    "text.event.debug-manor.manor-fire",
    "text.event.debug-manor.wanted-report",
    "text.event.debug-manor.hardin-orders",
    "text.event.debug-manor.raiders-encounter",
    "text.event.debug-manor.ashley-entry",
    "text.event.debug-manor.raiders-room",
    "text.event.debug-manor.chamber-search",
    "text.event.debug-manor.back-to-menu",
    "text.event.debug-manor.sydney-search",
    "text.event.debug-manor.bowgun-standoff",
    "text.event.debug-manor.sydney-revival",
    "text.event.debug-manor.dragon-summons",
    "text.event.debug-manor.sydney-escape",
    "text.event.debug-manor.music-credits-room",
    "text.event.debug-manor.music-credits-event",
    "text.event.debug-manor.executive-credits",
    "text.event.debug-manor.title-glow",
    "text.event.debug-manor.durai-quotation",
});

struct Scene {
  int number;
  std::span<const std::string_view> lines;
};

inline constexpr auto kScenes = std::to_array<Scene>({
    {1, kManorRaiders},       {2, kManorEntry},
    {4, kManorStandoff},      {5, kManorRevival},
    {6, kDragonSummons},      {8, kManorEscape},
    {13, kCellarBriefing},    {14, kDemoStandoff},
    {15, kDemoEscape},        {20, kGraylandsOrders},
    {23, kForestWinds},       {25, kSceneTimer},
    {26, kPicnicVision},      {27, kHardinDeparture},
    {28, kPrisonerSummoning}, {32, kCityOffer},
    {37, kSharedVision},      {38, kFalseMemories},
    {39, kDoorRelease},       {40, kUnexpectedPartner},
    {41, kHeartSeer},         {42, kGrimoireDispute},
    {45, kMerloseAppeal},     {47, kWellspringLesson},
    {48, kDoubtAfterVision},  {49, kRosencrantzChallenge},
    {56, kPicnicAftermath},   {57, kLichSpirit},
    {59, kTimeRating},        {64, kWanderingSouls},
    {65, kLostCommand},       {66, kRiskbreakerHistory},
    {67, kForestPursuit},     {69, kHardinPast},
    {70, kSuccessionTest},    {71, kRoodInverse},
    {72, kBloodSinTheft},     {73, kKnightWithdrawal},
    {77, kDistantMerlose},    {78, kForestWitnesses},
    {80, kGallowsSoul},       {81, kGallowsChase},
    {82, kGardenMemory},      {86, kGrissomReturn},
    {88, kDoorLever},         {89, kFamilyFarewell},
    {501, kManorOccupation},  {502, kHostageReport},
    {503, kSydneyObjective},  {504, kDebugPursuit},
    {505, kDebugStory},       {506, kDebugTrials},
    {507, kDebugEncounters},  {508, kDebugCellar},
    {509, kDebugDialog},      {511, kDebugManor},
});
}  // namespace event_text_roles

[[nodiscard]] constexpr std::span<const std::string_view> EventTextRoles(
    int event_number) noexcept {
  for (const auto& scene : event_text_roles::kScenes) {
    if (scene.number == event_number) return scene.lines;
  }
  return {};
}
}  // namespace VS::Extract
