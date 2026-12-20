#pragma once

// The event VM's operations: each opcode's original length, the arguments
// its handler reads and the bits no handler reads. Each argument names the
// native code that reads it. Handlers name their arguments through
// EventArgumentSlot, which the compiler checks against this catalog.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Content/EventScript.hpp"

namespace VS::Content {
namespace event_catalog {

using enum EventArgumentKind;

inline constexpr EventArgumentSpec Arg(
    std::string_view name, EventArgumentKind kind, bool is_signed,
    EventArgumentBits bits, std::string_view unit, std::string_view role,
    std::span<const EventEnumValue> values = {}) {
  return {.name = name,
          .kind = kind,
          .is_signed = is_signed,
          .segments = {bits},
          .segment_count = 1,
          .unit = unit,
          .role = role,
          .values = values};
}

inline constexpr std::array kBeginSkippableCutsceneArguments = {
    Arg("keep_music_on_skip", kBoolean, false, {1, 1, 0, 1, 0}, "",
        "bit 0 clear = a skip stops the music (SetStopsMusicOnSkip((b1 & 1) == "
        "0))"),
};
inline constexpr std::array kBeginSkippableCutsceneReserved = {
    EventReservedBits{1, 1, 1, 7},
    EventReservedBits{2, 1, 0, 8},
};
inline constexpr std::array kEndCutsceneAndJumpArguments = {
    Arg("target", kBranch, true, {1, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte, taken only when no skip was "
        "running (EndCutscene ScriptControl.cpp:509-518)"),
};
inline constexpr std::array kInitDialogBoxBoxKindValues = {
    EventEnumValue{0, "plain"},
    EventEnumValue{1, "shaped_frame_alias"},
    EventEnumValue{2, "shaped_frame_legacy"},
    EventEnumValue{3, "hidden"},
    EventEnumValue{4, "information"},
    EventEnumValue{5, "second_shaped_frame_alias"},
    EventEnumValue{6, "blend_only"},
    EventEnumValue{7, "shaped_frame"},
};
inline constexpr std::array kInitDialogBoxArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 4, 0}, "",
        "text box index to initialise (must be valid)"),
    Arg("centring_box", kUnsigned, false, {1, 1, 4, 4, 0}, "",
        "box whose frame centre is used; equal to box = centre on the new box "
        "itself"),
    Arg("box_kind", kEnum, false, {2, 1, 0, 4, 0}, "",
        "TextBoxFlags.kind (aliases 1/5 become shaped_frame; information "
        "resizes the box)",
        kInitDialogBoxBoxKindValues),
    Arg("open_style", kUnsigned, false, {2, 1, 4, 2, 0}, "",
        "TextBoxFlags.open_style; selects the open duration from "
        "kOpenDurations"),
    Arg("alignment", kUnsigned, false, {2, 1, 6, 2, 0}, "",
        "TextBoxFlags.alignment"),
    Arg("frame_style", kFrameStyle, false, {3, 1, 0, 4, 0}, "",
        "TextBoxFlags.frame_shape: frame style id; styles 9+ select the event "
        "file's frame style table entry (style - 8)"),
    Arg("frame_part", kUnsigned, false, {3, 1, 4, 4, 0}, "",
        "TextBoxFlags.frame_part"),
    Arg("x", kUnsigned, false, {4, 1, 0, 8, 0}, "2 pixels",
        "left edge: screen x = value * 2 - 32"),
    Arg("y", kUnsigned, false, {5, 1, 0, 8, 0}, "pixels",
        "top edge: screen y = value - 32"),
    Arg("chars_per_line", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "characters per line (box width)"),
    Arg("line_count", kUnsigned, false, {7, 1, 0, 8, 0}, "",
        "number of text lines (box height)"),
    Arg("speaker", kActor, true, {8, 2, 0, 16, 0}, "",
        "speaker; signed compare: values < 0x2000 (negative included) resolve "
        "a portrait from the actor, >= 0x2000 leave the texture unchanged. "
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("speaker_animation", kUnsigned, false, {10, 1, 0, 8, 0}, "",
        "speaker animation passed to SetSpeakerAnimation"),
};
inline constexpr std::array kShowDialogTextArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "text box index (whole byte, must be valid)"),
    Arg("text", kText, false, {2, 1, 0, 8, 0}, "",
        "index into this event file's dialog string table"),
    Arg("no_wait", kBoolean, false, {3, 1, 0, 8, 0}, "",
        "0 = hold until the box is closed; nonzero = advance at once"),
};
inline constexpr std::array kDismissDialogBoxArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "text box index (whole byte, must be valid)"),
};
inline constexpr std::array kInitActorDialogBoxBoxKindValues = {
    EventEnumValue{0, "plain"},
    EventEnumValue{1, "shaped_frame_alias"},
    EventEnumValue{2, "shaped_frame_legacy"},
    EventEnumValue{3, "hidden"},
    EventEnumValue{4, "information"},
    EventEnumValue{5, "second_shaped_frame_alias"},
    EventEnumValue{6, "blend_only"},
    EventEnumValue{7, "shaped_frame"},
};
inline constexpr std::array kInitActorDialogBoxArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "text box index (whole byte, must be valid)"),
    Arg("actor", kActor, false, {2, 2, 0, 16, 0}, "",
        "actor the box is anchored to. actor reference resolved by "
        "ResolveScriptActorReference (ScriptControl.cpp:1567): top nibble 0 = "
        "model id in the low 12 bits, 1 = slot in the low 5 bits, any other "
        "value is used as is"),
    Arg("box_kind", kEnum, false, {4, 1, 0, 4, 0}, "",
        "TextBoxFlags.kind of the flags halfword at bytes 4-5",
        kInitActorDialogBoxBoxKindValues),
    Arg("open_style", kUnsigned, false, {4, 1, 4, 2, 0}, "",
        "TextBoxFlags.open_style"),
    Arg("alignment", kUnsigned, false, {4, 1, 6, 2, 0}, "",
        "TextBoxFlags.alignment; read by InitTextBox, then overwritten by "
        "SetAnchorStyle"),
    Arg("anchor_preset", kUnsigned, false, {5, 1, 0, 4, 0}, "",
        "anchor preset passed to TextBoxAnchor; the same nibble is the flags "
        "halfword's frame_shape (frame style) given to InitTextBox"),
    Arg("frame_part", kUnsigned, false, {5, 1, 4, 4, 0}, "",
        "TextBoxFlags.frame_part; read by InitTextBox, then overwritten by "
        "SetAnchorStyle"),
    Arg("columns", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "characters per line"),
    Arg("lines", kUnsigned, false, {7, 1, 0, 8, 0}, "", "number of text lines"),
    Arg("speaker_animation", kUnsigned, false, {8, 1, 0, 8, 0}, "",
        "speaker animation passed to SetSpeakerAnimation"),
};
inline constexpr std::array kWaitForDialogDismissalArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "text box index (whole byte, must be valid)"),
};
inline constexpr std::array kWaitForButtonAndYieldArguments = {
    Arg("buttons", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "button mask tested against the held buttons"),
};
inline constexpr std::array kLoadSplashImageArguments = {
    Arg("image", kSplashImage, true, {1, 2, 0, 16, 0}, "",
        "splash image (sign-extended; the host refuses an unknown entry)"),
    Arg("first_texture_page", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "first texture page the image is loaded to"),
};
inline constexpr std::array kConfigureSplashLayerArguments = {
    Arg("layer", kUnsigned, false, {1, 1, 6, 2, 0}, "",
        "splash layer (selector >> 6)"),
    Arg("routine", kUnsigned, false, {1, 1, 0, 2, 0}, "",
        "layer draw routine passed to ConfigureSplashLayer"),
    Arg("x", kSigned, true, {2, 1, 0, 8, 0}, "2 pixels",
        "x offset: signed byte doubled"),
    Arg("y", kSigned, true, {3, 1, 0, 8, 0}, "2 pixels",
        "y offset: signed byte doubled"),
    Arg("scale", kUnsigned, false, {4, 1, 0, 8, 0}, "1/128",
        "scale = value << 7"),
    Arg("brightness", kUnsigned, false, {5, 1, 0, 8, 0}, "",
        "layer brightness"),
};
inline constexpr std::array kConfigureSplashLayerReserved = {
    EventReservedBits{1, 1, 2, 4},
};
inline constexpr std::array kTweenSplashLayerEasingValues = {
    EventEnumValue{0, "linear"},         EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},    EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_curve_0"}, EventEnumValue{5, "custom_curve_1"},
    EventEnumValue{6, "custom_curve_2"}, EventEnumValue{7, "custom_curve_3"},
};
inline constexpr std::array kTweenSplashLayerArguments = {
    Arg("x", kSigned, true, {1, 1, 0, 8, 0}, "2 pixels",
        "target x: signed byte doubled"),
    Arg("y", kSigned, true, {2, 1, 0, 8, 0}, "2 pixels",
        "target y: signed byte doubled"),
    Arg("scale", kUnsigned, false, {3, 1, 0, 8, 0}, "1/128",
        "target scale = value << 7"),
    Arg("brightness", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "target brightness"),
    Arg("layer", kUnsigned, false, {5, 1, 6, 2, 0}, "",
        "splash layer (selector >> 6)"),
    Arg("easing", kEnum, false, {5, 1, 0, 3, 0}, "",
        "easing mode (EasingMode ScriptVm.hpp:168-174; 4-7 = custom curves set "
        "by 0x5F)",
        kTweenSplashLayerEasingValues),
    Arg("duration", kUnsigned, false, {6, 1, 0, 8, 0}, "frames",
        "tween length; elapsed advances by tick_speed >> 1 per update "
        "(ScriptEffectCommands.cpp:279-283)"),
};
inline constexpr std::array kTweenSplashLayerReserved = {
    EventReservedBits{5, 1, 3, 3},
};
inline constexpr std::array kSetDialogIntegerFormatValues = {
    EventEnumValue{0, "unsigned_byte"},
    EventEnumValue{1, "signed_byte"},
    EventEnumValue{2, "unsigned_half"},
    EventEnumValue{3, "signed_half"},
};
inline constexpr std::array kSetDialogIntegerArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "dialog integer slot, must be < 10"),
    Arg("flag", kScriptFlag, false, {2, 2, 0, 10, 0}, "",
        "script flag read (half formats also read flag + 1 as the high byte)"),
    Arg("format", kEnum, false, {3, 1, 6, 2, 0}, "", "integer format",
        kSetDialogIntegerFormatValues),
};
inline constexpr std::array kSetDialogIntegerReserved = {
    EventReservedBits{3, 1, 2, 4},
};
inline constexpr std::array kSelectDialogChoiceArguments = {
    Arg("box_mask", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "mask of text boxes offered as choices (SelectTextBoxChoice)"),
};
inline constexpr std::array kSetDialogTransitionDurationArguments = {
    Arg("box", kUnsigned, false, {1, 1, 5, 3, 0}, "", "text box index"),
    Arg("duration", kUnsigned, false, {1, 1, 0, 5, 0}, "ticks",
        "open duration passed to SetOpenDuration"),
};
inline constexpr std::array kResetActorGroupStateArguments = {
    Arg("actors", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor or group selector"),
    Arg("animate", kBoolean, false, {3, 1, 0, 8, 0}, "",
        "animate the actor lifecycle transition"),
};
inline constexpr std::array kStoreActorTileArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor model or slot reference"),
    Arg("destination_flag", kScriptFlag, false, {3, 2, 0, 16, 0}, "",
        "first of three destination flags"),
};
inline constexpr std::array kSpawnActorArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "destination actor reference"),
    Arg("model", kSigned, true, {3, 2, 0, 16, 0}, "",
        "model id passed to the spawn queue"),
    Arg("tile_x", kUnsigned, false, {5, 1, 0, 8, 0}, "tiles", "spawn tile X"),
    Arg("surface", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "spawn surface selector"),
    Arg("tile_z", kUnsigned, false, {7, 1, 0, 8, 0}, "tiles", "spawn tile Z"),
    Arg("facing", kUnsigned, false, {8, 1, 0, 8, 0}, "1/256 turn",
        "initial facing"),
};
inline constexpr std::array kNavigateActorToTileArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("tile_x", kUnsigned, false, {3, 1, 0, 8, 0}, "tiles", "target tile X"),
    Arg("tile_z", kUnsigned, false, {5, 1, 0, 8, 0}, "tiles", "target tile Z"),
};
inline constexpr std::array kNavigateActorToTileReserved = {
    EventReservedBits{4, 1, 0, 8},
};
inline constexpr std::array kPlayActorAnimationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "animated actor reference"),
    Arg("animation", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "index added to the selected animation bank base"),
    Arg("blend_frames", kUnsigned, false, {5, 1, 0, 6, 0}, "frames",
        "animation blend duration"),
    Arg("animation_bank", kUnsigned, false, {5, 1, 6, 2, 0}, "",
        "animation bank base selector"),
};
inline constexpr std::array kPlayActorAnimationReserved = {
    EventReservedBits{4, 1, 0, 8},
};
inline constexpr std::array kSetActorGroupFlagsArguments = {
    Arg("actors", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor or group selector"),
    Arg("display_flags", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "display flag bits ORed with equipment visibility"),
    Arg("show_first_equipment", kBoolean, false, {4, 1, 0, 1, 0}, "",
        "first equipment visibility when not preserved"),
    Arg("keep_first_equipment", kBoolean, false, {4, 1, 1, 1, 0}, "",
        "preserve first equipment visibility"),
    Arg("show_second_equipment", kBoolean, false, {4, 1, 2, 1, 0}, "",
        "second equipment visibility when not preserved"),
    Arg("keep_second_equipment", kBoolean, false, {4, 1, 3, 1, 0}, "",
        "preserve second equipment visibility"),
    Arg("detached", kBoolean, false, {4, 1, 5, 1, 0}, "",
        "actor detachment state"),
};
inline constexpr std::array kSetActorGroupFlagsReserved = {
    EventReservedBits{4, 1, 4, 1},
    EventReservedBits{4, 1, 6, 2},
};
inline constexpr std::array kSetActorSoundMixMixKindValues = {
    EventEnumValue{0, "silent"},
    EventEnumValue{1, "positional"},
    EventEnumValue{2, "fixed"},
};
inline constexpr std::array kSetActorSoundMixArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference or 0x2001 for all actors"),
    Arg("mix_kind", kEnum, false, {3, 1, 0, 8, 0}, "",
        "sound override mix mode", kSetActorSoundMixMixKindValues),
    Arg("mix_level", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "sound override level byte"),
    Arg("mix_flags", kUnsigned, false, {5, 1, 0, 8, 0}, "",
        "sound override flags byte"),
    Arg("mix_parameter", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "sound override transition parameter"),
};
inline constexpr std::array kWalkActorToTileArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("tile_x", kUnsigned, false, {3, 1, 0, 8, 0}, "tiles", "target tile X"),
    Arg("layer", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "packed target layer byte"),
    Arg("tile_z", kUnsigned, false, {5, 1, 0, 8, 0}, "tiles", "target tile Z"),
    Arg("facing", kUnsigned, false, {6, 1, 0, 8, 0}, "1/256 turn",
        "packed target facing byte"),
    Arg("move_rate", kUnsigned, false, {7, 1, 0, 8, 0}, "motion steps per tile",
        "movement duration rate; 255 keeps actor rate"),
    Arg("turn_rate", kUnsigned, false, {8, 1, 0, 8, 0}, "motion steps per turn",
        "turn duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kWalkActorToWorldPositionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("relative", kBoolean, false, {3, 2, 0, 1, 0}, "",
        "add target coordinates to current actor position"),
    Arg("x", kSigned, true, {3, 2, 1, 15, 0}, "world units",
        "target X or relative X offset"),
    Arg("y", kSigned, true, {5, 2, 0, 16, 0}, "world units",
        "target Y or relative Y offset"),
    Arg("z", kSigned, true, {7, 2, 0, 16, 0}, "world units",
        "target Z or relative Z offset"),
    Arg("facing", kUnsigned, false, {9, 1, 0, 8, 0}, "1/256 turn",
        "target facing; 255 keeps travel heading"),
    Arg("move_rate", kUnsigned, false, {10, 1, 0, 8, 0},
        "motion steps per tile",
        "movement duration rate; 255 keeps actor rate"),
    Arg("turn_rate", kUnsigned, false, {11, 1, 0, 8, 0},
        "motion steps per turn", "turn duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kSlideActorToTileArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("tile_x", kUnsigned, false, {3, 1, 0, 8, 0}, "tiles", "target tile X"),
    Arg("layer", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "packed target layer byte"),
    Arg("tile_z", kUnsigned, false, {5, 1, 0, 8, 0}, "tiles", "target tile Z"),
    Arg("move_rate", kUnsigned, false, {6, 1, 0, 8, 0}, "motion steps per tile",
        "translation duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kSlideActorToWorldPositionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("relative", kBoolean, false, {3, 2, 0, 1, 0}, "",
        "add target coordinates to current actor position"),
    Arg("x", kSigned, true, {3, 2, 1, 15, 0}, "world units",
        "target X or relative X offset"),
    Arg("y", kSigned, true, {5, 2, 0, 16, 0}, "world units",
        "target Y or relative Y offset"),
    Arg("z", kSigned, true, {7, 2, 0, 16, 0}, "world units",
        "target Z or relative Z offset"),
    Arg("move_rate", kUnsigned, false, {9, 1, 0, 8, 0}, "motion steps per tile",
        "translation duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kSetActorAttachmentArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "attached actor reference"),
    Arg("parent", kActor, false, {3, 2, 0, 16, 0}, "",
        "parent actor or non-actor release selector"),
    Arg("bone", kUnsigned, false, {5, 1, 0, 8, 0}, "",
        "parent attachment bone"),
};
inline constexpr std::array kSetActorAttachmentReserved = {
    EventReservedBits{6, 1, 0, 8},
};
inline constexpr std::array kNavigateActorToWorldPositionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "moving actor reference"),
    Arg("x", kSigned, true, {3, 2, 0, 16, 0}, "world units", "target world X"),
    Arg("z", kSigned, true, {5, 2, 0, 16, 0}, "world units", "target world Z"),
};
inline constexpr std::array kTurnActorToFacingArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "turning actor reference"),
    Arg("facing", kUnsigned, false, {3, 1, 0, 8, 0}, "1/256 turn",
        "target facing"),
    Arg("direction", kSigned, true, {4, 1, 0, 8, 0}, "",
        "turn direction constraint"),
    Arg("turn_rate", kUnsigned, false, {5, 1, 0, 8, 0}, "motion steps per turn",
        "turn duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kFaceOtherActorArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "turning actor reference"),
    Arg("target_actor", kActor, false, {3, 2, 0, 16, 0}, "",
        "actor whose tile is faced"),
    Arg("turn_rate", kUnsigned, false, {5, 1, 0, 8, 0}, "motion steps per turn",
        "turn duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kFaceTileArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "turning actor reference"),
    Arg("tile_x", kUnsigned, false, {3, 1, 0, 8, 0}, "tiles", "faced tile X"),
    Arg("layer", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "packed tile layer byte"),
    Arg("tile_z", kUnsigned, false, {5, 1, 0, 8, 0}, "tiles", "faced tile Z"),
    Arg("turn_rate", kUnsigned, false, {6, 1, 0, 8, 0}, "motion steps per turn",
        "turn duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kScaleActorArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "scaled actor reference"),
    Arg("scale_x", kSigned, true, {3, 2, 0, 16, 0}, "",
        "target X scale component"),
    Arg("scale_y", kSigned, true, {5, 2, 0, 16, 0}, "",
        "target Y scale component"),
    Arg("scale_z", kSigned, true, {7, 2, 0, 16, 0}, "",
        "target Z scale component"),
    Arg("steps", kUnsigned, false, {9, 1, 0, 8, 0}, "motion steps",
        "scale tween duration; zero applies immediately"),
};
inline constexpr std::array kRemoveActorGroupArguments = {
    Arg("actors", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor or group selector"),
};
inline constexpr std::array kWaitForActorFlagsArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor whose state is polled"),
    Arg("state_mask", kUnsigned, false, {3, 2, 0, 16, 0}, "",
        "busy-state mask after XOR with 0x81"),
};
inline constexpr std::array kWaitForActorFlagsReserved = {
    EventReservedBits{5, 1, 0, 8},
};
inline constexpr std::array kSetActorColorOverrideArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "tinted actor reference"),
    Arg("red", kUnsigned, false, {3, 1, 0, 8, 0}, "", "red tint component"),
    Arg("green", kUnsigned, false, {4, 1, 0, 8, 0}, "", "green tint component"),
    Arg("blue", kUnsigned, false, {5, 1, 0, 8, 0}, "", "blue tint component"),
};
inline constexpr std::array kQueueActorAnimationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "animated actor reference"),
    Arg("animation", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "index added to animation bank base"),
    Arg("blend_frames", kUnsigned, false, {5, 1, 0, 6, 0}, "frames",
        "animation blend duration"),
    Arg("animation_bank", kUnsigned, false, {5, 1, 6, 2, 0}, "",
        "animation bank base selector"),
};
inline constexpr std::array kQueueActorAnimationReserved = {
    EventReservedBits{4, 1, 0, 8},
};
inline constexpr std::array kRotateActorAxesArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "rotated actor reference"),
    Arg("relative", kBoolean, false, {3, 1, 0, 8, 0}, "",
        "choose relative rotation instead of absolute angles"),
    Arg("rotation_x", kSigned, true, {4, 2, 0, 16, 0}, "1/4096 turn",
        "X angle or angle delta"),
    Arg("rotation_y", kSigned, true, {6, 2, 0, 16, 0}, "1/4096 turn",
        "Y angle or angle delta"),
    Arg("rotation_z", kSigned, true, {8, 2, 0, 16, 0}, "1/4096 turn",
        "Z angle or angle delta"),
    Arg("turn_rate", kUnsigned, false, {10, 1, 0, 8, 0},
        "motion steps per turn",
        "rotation duration rate; 255 keeps actor rate"),
};
inline constexpr std::array kSetActorHeadAnglesArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "head-tracked actor reference"),
    Arg("pitch", kSigned, true, {3, 2, 0, 16, 0}, "1/4096 turn",
        "explicit head pitch target"),
    Arg("yaw", kSigned, true, {5, 2, 0, 16, 0}, "1/4096 turn",
        "explicit head yaw target"),
    Arg("tracking_rate", kUnsigned, false, {7, 1, 0, 8, 0},
        "1/4096 turn per frame", "head turn limit; zero becomes 4096"),
};
inline constexpr std::array kPlayActorAnimationAtFrameArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "animated actor reference"),
    Arg("animation", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "index added to animation bank base"),
    Arg("start_frame", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "initial animation frame"),
    Arg("blend_frames", kUnsigned, false, {6, 1, 0, 6, 0}, "frames",
        "animation blend duration"),
    Arg("animation_bank", kUnsigned, false, {6, 1, 6, 2, 0}, "",
        "animation bank base selector"),
};
inline constexpr std::array kPlayActorAnimationAtFrameReserved = {
    EventReservedBits{5, 1, 0, 8},
};
inline constexpr std::array kQueueActorAnimationAtFrameArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "animated actor reference"),
    Arg("animation", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "index added to animation bank base"),
    Arg("start_frame", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "queued initial animation frame"),
    Arg("blend_frames", kUnsigned, false, {6, 1, 0, 6, 0}, "frames",
        "animation blend duration"),
    Arg("animation_bank", kUnsigned, false, {6, 1, 6, 2, 0}, "",
        "animation bank base selector"),
};
inline constexpr std::array kQueueActorAnimationAtFrameReserved = {
    EventReservedBits{5, 1, 0, 8},
};
inline constexpr std::array kSetActorTravelAnimationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "", "actor reference"),
    Arg("animation_bank", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "whole-byte animation bank selector"),
    Arg("animation", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "bank-relative animation index; 255 selects default"),
};
inline constexpr std::array kLookAtActorArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "head-tracked actor reference"),
    Arg("target_actor", kActor, false, {3, 2, 0, 16, 0}, "",
        "tracked actor reference or 0x2000 to stop"),
    Arg("tracking_rate", kUnsigned, false, {5, 1, 0, 8, 0},
        "1/4096 turn per frame", "head turn limit; zero becomes 4096"),
};
inline constexpr std::array kLookAtWorldPositionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "head-tracked actor reference"),
    Arg("x", kSigned, true, {3, 2, 0, 16, 0}, "world units", "tracked point X"),
    Arg("y", kSigned, true, {5, 2, 0, 16, 0}, "world units", "tracked point Y"),
    Arg("z", kSigned, true, {7, 2, 0, 16, 0}, "world units", "tracked point Z"),
    Arg("tracking_rate", kUnsigned, false, {9, 1, 0, 8, 0},
        "1/4096 turn per frame", "head turn limit; zero becomes 4096"),
};
inline constexpr std::array kLoadObjectModelLoadModeValues = {
    EventEnumValue{0, "load_model"},
    EventEnumValue{1, "load_model_with_textures"},
    EventEnumValue{2, "load_effect_textures"},
};
inline constexpr std::array kLoadObjectModelArguments = {
    Arg("model", kAnimationSetRequest, true, {1, 2, 0, 16, 0}, "",
        "shared animation set, by the request number that loads it"),
    Arg("slot", kUnsigned, false, {3, 1, 0, 2, 0}, "", "shared sequence slot"),
    Arg("load_mode", kEnum, false, {3, 1, 2, 2, 0}, "",
        "model and texture request selection", kLoadObjectModelLoadModeValues),
    Arg("texture_slot_offset", kUnsigned, false, {3, 1, 4, 4, 0}, "",
        "offset added to effect texture slot 0x1A"),
};
inline constexpr std::array kReleaseObjectModelArguments = {
    Arg("selector", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "shared sequence slot or effect-texture release selector"),
};
inline constexpr std::array kSelectObjectTextureBankArguments = {
    Arg("bank", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "shared sequence bank selector"),
};
inline constexpr std::array kSetActorOverlayPassArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor receiving a companion overlay"),
    Arg("offset_x", kSigned, true, {3, 1, 0, 8, 0}, "",
        "companion overlay X offset"),
    Arg("offset_y", kSigned, true, {4, 1, 0, 8, 0}, "",
        "companion overlay Y offset"),
    Arg("offset_z", kSigned, true, {5, 1, 0, 8, 0}, "",
        "companion overlay Z offset"),
    Arg("depth_bias", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "companion overlay depth bias"),
    Arg("red", kUnsigned, false, {7, 1, 0, 8, 0}, "", "overlay red component"),
    Arg("green", kUnsigned, false, {8, 1, 0, 8, 0}, "",
        "overlay green component"),
    Arg("blue", kUnsigned, false, {9, 1, 0, 8, 0}, "",
        "overlay blue component"),
};
inline constexpr std::array kSetActorWeaponDrawnArguments = {
    Arg("actors", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor or group selector"),
    Arg("draw_state_index", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "weaponDrawStates table index"),
};
inline constexpr std::array kBranchUnlessFlagComparesImmediateTestValues = {
    EventEnumValue{0, "at_most"},   EventEnumValue{16, "at_least"},
    EventEnumValue{32, "equal"},    EventEnumValue{48, "not_equal"},
    EventEnumValue{64, "below"},    EventEnumValue{80, "above"},
    EventEnumValue{96, "any_bits"},
};
inline constexpr std::array kBranchUnlessFlagComparesImmediateArguments = {
    Arg("test", kEnum, false, {1, 1, 4, 4, 4}, "",
        "comparison flag <test> immediate (OperationOf = b1 & 0xF0); any_bits "
        "= (flag & immediate) != 0",
        kBranchUnlessFlagComparesImmediateTestValues),
    EventArgumentSpec{.name = "flag",
                      .kind = kScriptFlag,
                      .is_signed = false,
                      .segments = {{{2, 1, 2, 6, 0}, {1, 1, 0, 4, 6}}},
                      .segment_count = 2,
                      .unit = "",
                      .role = "flag id = (b2 >> 2) + ((b1 & 0xF) << 6)",
                      .values = {}},
    Arg("immediate", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "right-hand operand"),
    Arg("target", kBranch, true, {4, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte, taken when the test fails"),
};
inline constexpr std::array kBranchUnlessFlagComparesImmediateReserved = {
    EventReservedBits{2, 1, 0, 2},
};
inline constexpr std::array kBranchUnlessFlagsCompareTestValues = {
    EventEnumValue{0, "at_most"},   EventEnumValue{16, "at_least"},
    EventEnumValue{32, "equal"},    EventEnumValue{48, "not_equal"},
    EventEnumValue{64, "below"},    EventEnumValue{80, "above"},
    EventEnumValue{96, "any_bits"},
};
inline constexpr std::array kBranchUnlessFlagsCompareArguments = {
    Arg("test", kEnum, false, {1, 1, 4, 4, 4}, "",
        "comparison first <test> second; any_bits is not allowed here and "
        "never holds",
        kBranchUnlessFlagsCompareTestValues),
    EventArgumentSpec{.name = "first_flag",
                      .kind = kScriptFlag,
                      .is_signed = false,
                      .segments = {{{2, 1, 2, 6, 0}, {1, 1, 0, 4, 6}}},
                      .segment_count = 2,
                      .unit = "",
                      .role = "flag id = (b2 >> 2) + ((b1 & 0xF) << 6)",
                      .values = {}},
    EventArgumentSpec{.name = "second_flag",
                      .kind = kScriptFlag,
                      .is_signed = false,
                      .segments = {{{3, 1, 0, 8, 0}, {2, 1, 0, 2, 8}}},
                      .segment_count = 2,
                      .unit = "",
                      .role = "flag id = b3 + ((b2 & 3) << 8)",
                      .values = {}},
    Arg("target", kBranch, true, {4, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte, taken when the test fails"),
};
inline constexpr std::array kJumpArguments = {
    Arg("target", kBranch, true, {1, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte (ScriptFlow::JumpBy)"),
};
inline constexpr std::array kNoOperation44Reserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kJump45Arguments = {
    Arg("target", kBranch, true, {1, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte (ScriptFlow::JumpBy)"),
};
inline constexpr std::array kCacheFlagValueArguments = {
    Arg("flag", kScriptFlag, true, {1, 2, 0, 16, 0}, "",
        "script flag id (int16 passed to Flag)"),
};
inline constexpr std::array kBranchOnCachedFlagCaseArguments = {
    Arg("case_value", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "value compared with the cached flag as uint8"),
    Arg("target", kBranch, true, {2, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte, taken on a match"),
};
inline constexpr std::array kSetLoopCounterArguments = {
    Arg("counter", kLoopCounter, false, {1, 1, 0, 8, 0}, "",
        "loop counter 0-15; 0xFF = none (no-op); >= 16 refused"),
    Arg("count", kUnsigned, false, {2, 1, 0, 8, 0}, "", "initial count"),
};
inline constexpr std::array kLoopBackwardArguments = {
    Arg("counter", kLoopCounter, false, {1, 1, 0, 8, 0}, "",
        "loop counter 0-15; 0xFF = jump back unconditionally; >= 16 refused "
        "(advances)"),
    Arg("distance", kBranchBack, true, {2, 2, 0, 16, 0}, "bytes",
        "target = this opcode byte - distance (JumpBy(-int16))"),
};
inline constexpr std::array kJump4bArguments = {
    Arg("target", kBranch, true, {1, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte (ScriptFlow::JumpBy)"),
};
inline constexpr std::array kJump4cArguments = {
    Arg("target", kBranch, true, {1, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte (ScriptFlow::JumpBy)"),
};
inline constexpr std::array kApplyFlagOperationImmediateOperationValues = {
    EventEnumValue{0, "add"},        EventEnumValue{16, "subtract"},
    EventEnumValue{32, "multiply"},  EventEnumValue{48, "divide"},
    EventEnumValue{64, "remainder"}, EventEnumValue{80, "and"},
    EventEnumValue{96, "or"},        EventEnumValue{112, "assign"},
};
inline constexpr std::array kApplyFlagOperationImmediateArguments = {
    Arg("operation", kEnum, false, {1, 1, 4, 4, 4}, "",
        "operation (b1 & 0xF0); assign stores the byte, values above 0x70 do "
        "nothing",
        kApplyFlagOperationImmediateOperationValues),
    EventArgumentSpec{.name = "flag",
                      .kind = kScriptFlag,
                      .is_signed = false,
                      .segments = {{{2, 1, 2, 6, 0}, {1, 1, 0, 4, 6}}},
                      .segment_count = 2,
                      .unit = "",
                      .role = "flag id = (b2 >> 2) + ((b1 & 0xF) << 6)",
                      .values = {}},
    Arg("operand", kUnsigned, false, {3, 1, 0, 8, 0}, "", "immediate operand"),
};
inline constexpr std::array kApplyFlagOperationImmediateReserved = {
    EventReservedBits{2, 1, 0, 2},
};
inline constexpr std::array kApplyFlagPairOperationOperationValues = {
    EventEnumValue{0, "add"},
    EventEnumValue{16, "subtract"},
    EventEnumValue{32, "multiply"},
    EventEnumValue{48, "divide"},
    EventEnumValue{64, "remainder"},
    EventEnumValue{80, "and"},
    EventEnumValue{96, "or"},
    EventEnumValue{112, "assign"},
    EventEnumValue{128, "absolute_difference"},
    EventEnumValue{144, "swap"},
};
inline constexpr std::array kApplyFlagPairOperationArguments = {
    Arg("operation", kEnum, false, {1, 1, 4, 4, 4}, "",
        "operation (b1 & 0xF0); 0x80 absolute difference, 0x90 swap; 0xA0-0xF0 "
        "do nothing",
        kApplyFlagPairOperationOperationValues),
    EventArgumentSpec{
        .name = "first_flag",
        .kind = kScriptFlag,
        .is_signed = false,
        .segments = {{{2, 1, 2, 6, 0}, {1, 1, 0, 4, 6}}},
        .segment_count = 2,
        .unit = "",
        .role = "destination flag id = (b2 >> 2) + ((b1 & 0xF) << 6)",
        .values = {}},
    EventArgumentSpec{.name = "second_flag",
                      .kind = kScriptFlag,
                      .is_signed = false,
                      .segments = {{{3, 1, 0, 8, 0}, {2, 1, 0, 2, 8}}},
                      .segment_count = 2,
                      .unit = "",
                      .role = "source flag id = b3 + ((b2 & 3) << 8)",
                      .values = {}},
};
inline constexpr std::array kStoreInventoryItemCountArguments = {
    Arg("item", kItem, true, {1, 2, 0, 16, 0}, "",
        "item passed to CountInventoryItem"),
    Arg("flag", kScriptFlag, true, {3, 2, 0, 16, 0}, "",
        "destination script flag"),
};
inline constexpr std::array kClearRoomActorCacheArguments = {
    Arg("zone", kZone, false, {1, 1, 0, 8, 0}, "", "zone of the room"),
    Arg("room", kRoom, false, {2, 1, 0, 8, 0}, "", "room to forget"),
};
inline constexpr std::array kPlayActorWeaponDrawSoundArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("sound", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "offset added to the drawn-weapon sound base "
        "(Actors/AnimationControl.cpp:592-599)"),
};
inline constexpr std::array kSetNpcUpdatesEnabledArguments = {
    Arg("enabled", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "nonzero enables the other actors' logic (converted to bool, "
        "Actors/BattleActorState.cpp:107)"),
};
inline constexpr std::array kStoreButtonStateArguments = {
    Arg("flag", kScriptFlag, false, {1, 2, 0, 10, 0}, "",
        "destination flag id (operand & 0x3FF)"),
    Arg("pressed_source", kBoolean, false, {2, 1, 7, 1, 0}, "",
        "bit 15 set = store the pressed-buttons low byte, clear = the previous "
        "buttons"),
};
inline constexpr std::array kStoreButtonStateReserved = {
    EventReservedBits{2, 1, 2, 5},
};
inline constexpr std::array kRestoreActorVitalsArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
};
inline constexpr std::array kRestoreActorVitalsReserved = {
    EventReservedBits{3, 1, 0, 8},
};
inline constexpr std::array kSetHudVisibleArguments = {
    Arg("visible", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "SetGameplayHudHidden(value ^ 1): 1 shows the HUD, 0 hides it, other "
        "values pass value ^ 1 as the hidden value"),
};
inline constexpr std::array kRunMenuTransitionArguments = {
    Arg("mode", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "10-12 cube puzzle results, 13 time attack start, 14 game clear, 15 "
        "post-action rewards, other values open the game menu in that mode "
        "(KindOf EventSceneTransition.cpp:55-69, StartMenuTransition :72-98)"),
};
inline constexpr std::array kRunMenuTransitionReserved = {
    EventReservedBits{2, 1, 0, 8},
    EventReservedBits{3, 1, 0, 8},
};
inline constexpr std::array kConfigureSceneTimerArguments = {
    Arg("start", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "0 = reset the timer and ignore the rest; nonzero = start it"),
    Arg("scope", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "index into the host's timer scopes {0,1,2,3} (ScriptVmLive.cpp:109); "
        "out of range is refused"),
    Arg("mode", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "index into the host's timer modes {1,2} (ScriptVmLive.cpp:108); out "
        "of range is refused"),
    Arg("hours", kUnsigned, false, {4, 1, 0, 8, 0}, "hours",
        "starting hours of a countdown (State/SceneTimer.cpp UnpackSceneTime); "
        "ignored when counting up"),
    Arg("minutes", kUnsigned, false, {5, 1, 0, 8, 0}, "minutes",
        "starting minutes of a countdown (State/SceneTimer.cpp "
        "UnpackSceneTime); ignored when counting up"),
    Arg("seconds", kUnsigned, false, {6, 1, 0, 8, 0}, "seconds",
        "starting seconds of a countdown (State/SceneTimer.cpp "
        "UnpackSceneTime); ignored when counting up"),
};
inline constexpr std::array kSetDialogSpeakerArguments = {
    Arg("box", kUnsigned, false, {1, 1, 0, 4, 0}, "", "text box index"),
    Arg("speaker_animation", kUnsigned, false, {1, 1, 4, 4, 0}, "",
        "speaker animation"),
    Arg("speaker", kActor, false, {2, 2, 0, 16, 0}, "",
        "speaker (unsigned compare); >= 0x2000 = no portrait (texture 0x20). "
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
};
inline constexpr std::array kSetActorEquipmentModelsArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("blade", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "blade model; 0xFE = refresh the equipment models instead (shield "
        "ignored)"),
    Arg("shield", kUnsigned, false, {5, 1, 0, 8, 0}, "", "shield model"),
};
inline constexpr std::array kSetActorEquipmentModelsReserved = {
    EventReservedBits{4, 1, 0, 8},
    EventReservedBits{6, 1, 0, 8},
};
inline constexpr std::array kSetActorYawOscillationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("rate", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "sway rate (stored as uint8(rate * 2)); 0 stops the sway"),
};
inline constexpr std::array kWaitForButtonOrTimeoutArguments = {
    Arg("buttons", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "button mask tested against the held buttons"),
    Arg("timeout", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "wait length: stored on the first run, decremented on each later "
        "thread update, advancing at <= 0 (WaitOn ScriptControl.cpp:520-540)"),
};
inline constexpr std::array kConfigureEasingCurveFamilyValues = {
    EventEnumValue{0, "linear"},
    EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},
    EventEnumValue{3, "ease_in"},
};
inline constexpr std::array kConfigureEasingCurveArguments = {
    Arg("curve", kUnsigned, false, {1, 1, 6, 2, 0}, "",
        "custom curve index 0-3 (easing mode = 4 + curve)"),
    Arg("family", kEnum, false, {1, 1, 4, 2, 0}, "",
        "curve family (CurveFamily ScriptControl.cpp:144-149)",
        kConfigureEasingCurveFamilyValues),
    Arg("power", kSigned, true, {1, 1, 0, 4, 0}, "",
        "signed 4-bit power (bit 3 extends with 0xF8)"),
};
inline constexpr std::array kSetMovingPlatformVisibilityArguments = {
    Arg("platform", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "moving platform index"),
    Arg("visibility", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "visibility value passed through"),
};
inline constexpr std::array kOverrideDepthCueDistanceArguments = {
    Arg("depth", kUnsigned, false, {1, 2, 0, 11, 0}, "",
        "room texture LOD depth (operand & 0x7FF), applied only when "
        "keep_depth is set"),
    Arg("keep_depth", kBoolean, false, {2, 1, 7, 1, 0}, "",
        "bit 15: enables the script backdrop and applies the depth; clear "
        "disables the backdrop"),
};
inline constexpr std::array kOverrideDepthCueDistanceReserved = {
    EventReservedBits{2, 1, 3, 4},
};
inline constexpr std::array kSetRoomLightingModeArguments = {
    Arg("draw_mode", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "draw mode, stored zero-extended"),
};
inline constexpr std::array kShowGeometryGroupArguments = {
    Arg("group", kUnsigned, false, {1, 1, 0, 8, 0}, "", "geometry group"),
};
inline constexpr std::array kHideGeometryGroupArguments = {
    Arg("group", kUnsigned, false, {1, 1, 0, 8, 0}, "", "geometry group"),
};
inline constexpr std::array kSwapGeometryGroupFlagsArguments = {
    Arg("first_group", kUnsigned, false, {1, 1, 0, 8, 0}, "", "geometry group"),
    Arg("second_group", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "geometry group"),
};
inline constexpr std::array kSetCollisionTileBlockedArguments = {
    Arg("tile_x", kUnsigned, false, {1, 1, 0, 8, 0}, "tiles", "tile x"),
    Arg("layer", kUnsigned, false, {2, 1, 0, 8, 0}, "", "floor layer"),
    Arg("tile_z", kUnsigned, false, {3, 1, 0, 8, 0}, "tiles", "tile z"),
    Arg("blocked", kUnsigned, false, {4, 1, 0, 8, 0}, "",
        "blocked value passed through to SetCollisionCellBlocked"),
};
inline constexpr std::array kChangeRoomArguments = {
    Arg("zone", kDestinationZone, false, {1, 1, 0, 8, 0}, "",
        "destination zone; current = a room-only transition"),
    Arg("room", kRoom, false, {2, 1, 0, 8, 0}, "", "destination room"),
    Arg("tile_x", kUnsigned, false, {3, 1, 0, 5, 0}, "tiles",
        "entry tile x (& 0x1F)"),
    Arg("surface", kUnsigned, false, {4, 1, 0, 3, 0}, "",
        "entry surface (& 7)"),
    Arg("tile_z", kUnsigned, false, {5, 1, 0, 5, 0}, "tiles",
        "entry tile z (& 0x1F)"),
    Arg("facing", kUnsigned, false, {6, 1, 0, 2, 0}, "",
        "entry facing quadrant (& 3)"),
    Arg("entry_step", kBoolean, false, {7, 1, 0, 1, 0}, "",
        "the door has an entry step"),
    Arg("walks_in", kBoolean, false, {7, 1, 1, 1, 0}, "", "Ashley walks in"),
    Arg("keep_event", kBoolean, false, {7, 1, 2, 1, 0}, "",
        "the event keeps running across the room change"),
    Arg("zone_music_switch", kBoolean, false, {7, 1, 3, 1, 0}, "",
        "enables the zone music switch (read only when zone != 0)"),
    Arg("effect", kUnsigned, false, {8, 1, 0, 8, 0}, "",
        "screen transition effect"),
    Arg("speed", kUnsigned, false, {9, 1, 0, 8, 0}, "",
        "screen transition speed"),
};
inline constexpr std::array kChangeRoomReserved = {
    EventReservedBits{3, 1, 5, 3}, EventReservedBits{4, 1, 3, 5},
    EventReservedBits{5, 1, 5, 3}, EventReservedBits{6, 1, 2, 6},
    EventReservedBits{7, 1, 4, 4},
};
inline constexpr std::array kFadeOutAndWaitArguments = {
    Arg("effect", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "screen transition effect"),
    Arg("speed", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "screen transition speed"),
    Arg("wipe_angle", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "wipe angle = value * 0x10 (kWipeAngleStep)"),
};
inline constexpr std::array kFadeInArguments = {
    Arg("effect", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "screen transition effect"),
    Arg("speed", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "screen transition speed"),
    Arg("wipe_angle", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "wipe angle = value * 0x10 (kWipeAngleStep)"),
};
inline constexpr std::array kSetWipeAngleArguments = {
    Arg("wipe_angle", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "wipe angle = value * 0x10 (kWipeAngleStep)"),
};
inline constexpr std::array kConfigureScreenTransitionArguments = {
    Arg("effect", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "screen transition effect"),
    Arg("speed", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "screen transition speed"),
    Arg("wipe_angle", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "wipe angle = value * 0x10 (kWipeAngleStep)"),
};
inline constexpr std::array kSetRoomDisplayFlagsDisplayValues = {
    EventEnumValue{0, "off"},
    EventEnumValue{1, "on"},
    EventEnumValue{2, "unchanged"},
    EventEnumValue{3, "unchanged_alt"},
};
inline constexpr std::array kSetRoomDisplayFlagsRoomGeometryValues = {
    EventEnumValue{0, "off"},
    EventEnumValue{1, "on"},
    EventEnumValue{2, "unchanged"},
    EventEnumValue{3, "unchanged_alt"},
};
inline constexpr std::array kSetRoomDisplayFlagsActorModelsValues = {
    EventEnumValue{0, "off"},
    EventEnumValue{1, "on"},
    EventEnumValue{2, "unchanged"},
    EventEnumValue{3, "unchanged_alt"},
};
inline constexpr std::array kSetRoomDisplayFlagsArguments = {
    Arg("display", kEnum, false, {1, 1, 0, 2, 0}, "",
        "display switch (2-3 = unchanged)", kSetRoomDisplayFlagsDisplayValues),
    Arg("room_geometry", kEnum, false, {1, 1, 2, 2, 0}, "",
        "primary room geometry switch (2-3 = unchanged)",
        kSetRoomDisplayFlagsRoomGeometryValues),
    Arg("actor_models", kEnum, false, {1, 1, 4, 2, 0}, "",
        "all actor models switch (2-3 = unchanged)",
        kSetRoomDisplayFlagsActorModelsValues),
};
inline constexpr std::array kSetRoomDisplayFlagsReserved = {
    EventReservedBits{1, 1, 6, 2},
};
inline constexpr std::array kRunPaletteHookArguments = {
    Arg("selector", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "nonzero selects PaletteHook::kNonzeroOperand, 0 kZeroOperand"),
};
inline constexpr std::array kTransformPalettesModeValues = {
    EventEnumValue{0, "offset_current"},
    EventEnumValue{1, "halve_current"},
    EventEnumValue{2, "grey_current"},
    EventEnumValue{3, "dark_grey_current"},
    EventEnumValue{4, "offset_base"},
    EventEnumValue{5, "halve_base"},
    EventEnumValue{6, "grey_base"},
    EventEnumValue{7, "dark_grey_base"},
    EventEnumValue{8, "restore_base"},
    EventEnumValue{9, "pulse"},
    EventEnumValue{10, "pulse_return"},
    EventEnumValue{11, "cancel_pulse"},
    EventEnumValue{12, "invert"},
    EventEnumValue{13, "three_quarter_base"},
    EventEnumValue{14, "fade_then_restore"},
    EventEnumValue{15, "restore_base_final"},
};
inline constexpr std::array kTransformPalettesTargetValues = {
    EventEnumValue{0, "actors"},
    EventEnumValue{1, "scene"},
    EventEnumValue{2, "background"},
};
inline constexpr std::array kTransformPalettesArguments = {
    Arg("mode", kEnum, false, {1, 1, 0, 4, 0}, "",
        "ColorTransform mode (Engine Render/PaletteAnimation.hpp:54-76)",
        kTransformPalettesModeValues),
    Arg("target", kEnum, false, {1, 1, 4, 4, 0}, "",
        "palette target; other values do nothing",
        kTransformPalettesTargetValues),
    Arg("actors", kActor, false, {2, 2, 0, 16, 0}, "",
        "actor selector, read only for target 0: bit 0x2000 = group (0x2003 "
        "enemies only, otherwise every present actor), else a single actor "
        "reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("duration_shift", kUnsigned, false, {4, 1, 0, 5, 0}, "",
        "duration = (1 << shift) & 0x1F: shifts 0-4 give 1-16, 5-31 give 0 "
        "(applied at once)"),
    Arg("red", kSigned, true, {5, 1, 0, 8, 0}, "", "red offset"),
    Arg("green", kSigned, true, {6, 1, 0, 8, 0}, "", "green offset"),
    Arg("blue", kSigned, true, {7, 1, 0, 8, 0}, "", "blue offset"),
};
inline constexpr std::array kTransformPalettesReserved = {
    EventReservedBits{4, 1, 5, 3},
};
inline constexpr std::array kStartActorAppearanceTransitionModeValues = {
    EventEnumValue{0, "black"},
    EventEnumValue{1, "delay"},
    EventEnumValue{2, "white"},
};
inline constexpr std::array kStartActorAppearanceTransitionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved by ResolveScriptActorReference "
        "(ScriptControl.cpp:1567): top nibble 0 = model id in the low 12 bits, "
        "1 = slot in the low 5 bits, any other value is used as is"),
    Arg("mode", kEnum, false, {3, 1, 0, 8, 0}, "",
        "transition kind (Actors/Appearance.cpp:18-20)",
        kStartActorAppearanceTransitionModeValues),
};
inline constexpr std::array kSetAshleyBattleModeArguments = {
    Arg("mode", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "battle mode passed to SetBattleMode; mode ^ 1 = sheathe flag; nonzero "
        "= drawn idle and visibility"),
    Arg("transition", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "0 = snap; n > 0 plays animation (n - 1) * 2 + sheathe + base and the "
        "draw sound"),
};
inline constexpr std::array kSetRoomBackgroundVisibleArguments = {
    Arg("enabled", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "stored unchanged as the enabled flag"),
};
inline constexpr std::array kLoadRoomBackgroundArguments = {
    Arg("texture_page", kUnsigned, false, {1, 1, 0, 8, 0}, "", "texture page"),
};
inline constexpr std::array kSetEnvironmentParticlesArguments = {
    Arg("intensity", kUnsigned, false, {1, 1, 0, 4, 0}, "",
        "weather intensity"),
    Arg("kind", kUnsigned, false, {1, 1, 4, 4, 0}, "",
        "weather kind passed to SetRoomWeather"),
    Arg("wind_direction", kUnsigned, false, {2, 1, 0, 8, 0}, "16/4096 turn",
        "wind direction = value * 16"),
    Arg("wind_strength", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "wind strength = value * 4, stored + 512"),
    Arg("frames", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "tween duration; 0 = apply at once"),
};
inline constexpr std::array kSetParticleVariationEnabledArguments = {
    Arg("disabled", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "SetWeatherVariationEnabled(value ^ 1): 0 enables, 1 disables"),
};
inline constexpr std::array kControlRoomAnimationModeValues = {
    EventEnumValue{0, "start"},
    EventEnumValue{1, "toggle"},
};
inline constexpr std::array kControlRoomAnimationArguments = {
    Arg("mode", kEnum, false, {1, 1, 0, 8, 0}, "",
        "0 start, 1 toggle updates, other values do nothing",
        kControlRoomAnimationModeValues),
    Arg("effect", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "room effect id (read whatever the mode)"),
};
inline constexpr std::array kMuteEnvironmentSoundArguments = {
    Arg("mute", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "nonzero mutes, 0 restores"),
};
inline constexpr std::array kSetBackgroundOffsetArguments = {
    Arg("x", kSigned, true, {1, 2, 0, 16, 0}, "", "x offset"),
    Arg("y", kSigned, true, {3, 2, 0, 16, 0}, "", "y offset"),
};
inline constexpr std::array kSetFirstPersonViewDisabledArguments = {
    Arg("disabled", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "nonzero disables the first-person view"),
};
inline constexpr std::array kAdjustGeometryDepthBiasArguments = {
    Arg("group", kUnsigned, false, {1, 1, 0, 8, 0}, "", "geometry group"),
    Arg("depth_bias", kSigned, true, {2, 1, 0, 8, 0}, "", "signed depth bias"),
};
inline constexpr std::array kSetBackgroundParallaxArguments = {
    Arg("x_scale", kSigned, true, {1, 1, 0, 8, 0}, "1/4096",
        "x parallax = signed byte * 128"),
    Arg("y_scale", kSigned, true, {2, 1, 0, 8, 0}, "1/4096",
        "y parallax = signed byte * 128"),
};
inline constexpr std::array kSetBackgroundParallaxReserved = {
    EventReservedBits{3, 1, 0, 8},
};
inline constexpr std::array kPlaySoundArguments = {
    Arg("source", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound channel-group index"),
    Arg("sound", kUnsigned, false, {2, 1, 0, 8, 0}, "", "sound effect id"),
    Arg("pan", kUnsigned, false, {3, 1, 0, 8, 0}, "", "sound pan"),
    Arg("volume", kUnsigned, false, {4, 1, 0, 8, 0}, "", "sound volume"),
};
inline constexpr std::array kPlayActorSoundArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "sound source actor reference"),
    Arg("sound", kUnsigned, false, {3, 1, 0, 8, 0}, "", "actor sound id"),
};
inline constexpr std::array kSlideSoundVolumeArguments = {
    Arg("source", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound channel-group index"),
    Arg("sound", kUnsigned, false, {2, 1, 0, 8, 0}, "", "sound effect id"),
    Arg("volume", kUnsigned, false, {3, 1, 0, 8, 0}, "", "target sound volume"),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "ticks",
        "volume fade duration"),
};
inline constexpr std::array kStopSoundArguments = {
    Arg("source", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound channel-group index"),
    Arg("sound", kUnsigned, false, {2, 1, 0, 8, 0}, "", "sound effect id"),
};
inline constexpr std::array kLoadSoundBankArguments = {
    Arg("bank", kSoundBank, false, {1, 1, 0, 8, 0}, "", "sound bank"),
    Arg("slot", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "destination sound bank slot"),
};
inline constexpr std::array kWaitForSoundBankLoadArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound bank slot to poll"),
};
inline constexpr std::array kFreeSoundBankArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound bank slot to free"),
};
inline constexpr std::array kSelectSoundBankArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "current sound bank slot"),
};
inline constexpr std::array kCrossfadeMusicArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "new current music slot"),
    Arg("volume", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "new slot target volume"),
    Arg("fade_in_duration", kUnsigned, false, {3, 1, 0, 8, 0}, "ticks",
        "new slot crossfade duration"),
    Arg("fade_out_duration", kUnsigned, false, {4, 1, 0, 8, 0}, "ticks",
        "old slot fade-to-silence duration"),
};
inline constexpr std::array kLoadMusicSlotArguments = {
    Arg("music", kMusic, false, {1, 1, 0, 8, 0}, "", "music"),
    Arg("slot", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "destination music slot"),
};
inline constexpr std::array kFreeMusicSlotArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "", "music slot to free"),
};
inline constexpr std::array kPlayMusicArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "music slot to select and play"),
    Arg("volume", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "playback target volume"),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "ticks",
        "playback fade duration"),
};
inline constexpr std::array kSlideMusicVolumeArguments = {
    Arg("volume", kUnsigned, false, {1, 1, 0, 8, 0}, "", "target music volume"),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "ticks",
        "volume fade duration"),
};
inline constexpr std::array kSlideMusicTempoArguments = {
    Arg("tempo_scale", kSigned, true, {1, 1, 0, 8, 0}, "",
        "target tempo scale"),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "ticks",
        "tempo scale fade duration"),
};
inline constexpr std::array kSlideMusicPitchArguments = {
    Arg("pitch_scale", kSigned, true, {1, 1, 0, 8, 0}, "",
        "target music pitch scale"),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "ticks",
        "pitch scale fade duration"),
};
inline constexpr std::array kWaitForMusicSilenceArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "music slot whose silence is awaited"),
};
inline constexpr std::array kWaitForMusicLoadArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "", "music slot to poll"),
};
inline constexpr std::array kWaitForMusicBeatArguments = {
    Arg("beat", kSigned, true, {1, 2, 0, 16, 0}, "beats",
        "minimum whole-beat playback position"),
};
inline constexpr std::array kSlideSoundPitchArguments = {
    Arg("source", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound channel-group index"),
    Arg("sound", kUnsigned, false, {2, 1, 0, 8, 0}, "", "sound effect id"),
    Arg("pitch_scale", kSigned, true, {3, 1, 0, 8, 0}, "",
        "target sound pitch scale"),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "ticks",
        "pitch scale fade duration"),
};
inline constexpr std::array kSlideSoundPanArguments = {
    Arg("source", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "sound channel-group index"),
    Arg("sound", kUnsigned, false, {2, 1, 0, 8, 0}, "", "sound effect id"),
    Arg("pan", kUnsigned, false, {3, 1, 0, 8, 0}, "", "target sound pan"),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "ticks",
        "pan fade duration"),
};
inline constexpr std::array kLoadWaveBankArguments = {
    Arg("music", kMusic, false, {1, 1, 0, 8, 0}, "",
        "music whose wave bank is loaded (WaveBankFileOfMusic)"),
};
inline constexpr std::array kResumeMusicSlotArguments = {
    Arg("slot", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "music slot to select and resume"),
};
inline constexpr std::array kPlayActorEffectArguments = {
    Arg("effect", kEffect, true, {1, 2, 0, 16, 0}, "",
        "the effect package to play (StartScriptedActorEffect)"),
    Arg("actor", kActor, false, {3, 2, 0, 16, 0}, "", "effect actor reference"),
};
inline constexpr std::array kAdvanceEffectStageArguments = {
    Arg("track", kUnsigned, false, {1, 1, 0, 8, 0}, "", "effect trigger track"),
};
inline constexpr std::array kWaitForEffectStateStateValues = {
    EventEnumValue{0, "idle"},
    EventEnumValue{5, "finished"},
};
inline constexpr std::array kWaitForEffectStateArguments = {
    Arg("state", kEnum, false, {1, 1, 0, 8, 0}, "",
        "required effect playback state", kWaitForEffectStateStateValues),
};
inline constexpr std::array kMarkEffectStageReadyArguments = {
    Arg("track", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "effect track to requeue"),
};
inline constexpr std::array kSetMusicJumpThresholdArguments = {
    Arg("threshold", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "music jump threshold"),
};
inline constexpr std::array kPlayVibrationPatternArguments = {
    Arg("pattern_selector", kVibration, false, {1, 1, 0, 8, 0}, "",
        "program vibration slot plus control bits and stop sentinel"),
};
inline constexpr std::array kSetActorTrailArguments = {
    Arg("enabled", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "start rather than fade trails"),
    Arg("actor", kActor, false, {2, 2, 0, 16, 0}, "",
        "weapon trail actor reference"),
    Arg("bone", kUnsigned, false, {4, 1, 0, 8, 0}, "", "weapon trail bone"),
};
inline constexpr std::array kMarkEnteredDoorArguments = {
    Arg("door", kUnsigned, false, {1, 1, 0, 8, 0}, "", "entered door selector"),
};
inline constexpr std::array kStoreActorRangeAndBearingArguments = {
    Arg("first_actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "first actor in first-minus-second planar delta"),
    Arg("second_actor", kActor, false, {3, 2, 0, 16, 0}, "",
        "second actor in first-minus-second planar delta"),
    Arg("distance_scale", kUnsigned, false, {5, 1, 0, 8, 0},
        "world units per range unit",
        "divisor converting planar distance to byte range"),
    Arg("destination_flag", kScriptFlag, true, {6, 2, 0, 16, 0}, "",
        "range flag; bearing goes to flag plus one"),
};
inline constexpr std::array kSetActorActivityArguments = {
    Arg("actors", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor or group selector"),
    Arg("enabled", kBoolean, false, {3, 1, 0, 8, 0}, "",
        "actor logic enabled state"),
};
inline constexpr std::array kAwardMiscLootArguments = {
    Arg("first_item", kSigned, true, {1, 2, 0, 16, 0}, "",
        "first loot item id"),
    Arg("first_count", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "first loot quantity"),
    Arg("second_item", kSigned, true, {4, 2, 0, 16, 0}, "",
        "second loot item id"),
    Arg("second_count", kUnsigned, false, {6, 1, 0, 8, 0}, "",
        "second loot quantity"),
};
inline constexpr std::array kConsumeMiscItemArguments = {
    Arg("item", kSigned, true, {1, 2, 0, 16, 0}, "",
        "miscellaneous item id to consume"),
};
inline constexpr std::array kStoreActorDistanceArguments = {
    Arg("first_actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "first actor distance reference"),
    Arg("second_actor", kActor, false, {3, 2, 0, 16, 0}, "",
        "second actor distance reference"),
    Arg("destination_flag", kScriptFlag, true, {5, 2, 0, 16, 0}, "",
        "destination distance flag"),
};
inline constexpr std::array kRunSpecialOperationOperationValues = {
    EventEnumValue{0, "queue_ashley_model"},
    EventEnumValue{1, "run_reward_sequence"},
    EventEnumValue{2, "force_skip"},
    EventEnumValue{3, "unlock_action"},
    EventEnumValue{4, "count_disposition_actors"},
    EventEnumValue{5, "set_event_actor_activity"},
    EventEnumValue{6, "free_chained_event"},
    EventEnumValue{7, "set_field_camera_override"},
    EventEnumValue{8, "pause_scene_timer"},
    EventEnumValue{9, "start_camera_orbit_return"},
    EventEnumValue{10, "set_camera_pitch_preset"},
    EventEnumValue{11, "scale_camera_duration"},
    EventEnumValue{12, "freeze_moving_platforms"},
    EventEnumValue{13, "clear_geometry_occlusion"},
    EventEnumValue{14, "pause_moving_platforms"},
    EventEnumValue{15, "set_vignette"},
    EventEnumValue{16, "call_subroutine"},
    EventEnumValue{17, "cancel_room_visit"},
};
inline constexpr std::array kRunSpecialOperationArguments = {
    Arg("operation", kEnum, false, {1, 1, 0, 8, 0}, "",
        "special operation selector", kRunSpecialOperationOperationValues),
    Arg("argument", kAction, false, {2, 1, 0, 8, 0}, "",
        "operation-specific argument; unlock_action accepts an action identity "
        "or original action number"),
};
inline constexpr std::array kRunSpecialOperationReserved = {
    EventReservedBits{3, 3, 0, 24},
};
inline constexpr std::array kSetCapturedScreenDepthArguments = {
    Arg("depth", kSigned, true, {1, 2, 0, 16, 0}, "ordering-table slots",
        "captured-frame ordering depth"),
};
inline constexpr std::array kSelectPreviousCapturedFrameArguments = {
    Arg("use_previous_frame", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "previous-frame selection"),
};
inline constexpr std::array kSetScreenFeedbackLayerArguments = {
    Arg("layer", kSigned, true, {1, 2, 0, 16, 0}, "ordering-table slots",
        "feedback ordering layer"),
};
inline constexpr std::array kIgnoreReservedScreenEffectReserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kConfigureScreenFeedbackCaptureArguments = {
    Arg("mode_or_depth", kSigned, true, {1, 2, 0, 16, 0},
        "ordering-table slots",
        "zero resets capture; nonzero is capture ordering depth"),
};
inline constexpr std::array kSetCameraTargetDestinationArguments = {
    Arg("x", kSigned, true, {1, 2, 0, 16, 0}, "world units",
        "target destination x"),
    Arg("y", kSigned, true, {3, 2, 0, 16, 0}, "world units",
        "target destination y"),
    Arg("z", kSigned, true, {5, 2, 0, 16, 0}, "world units",
        "target destination z"),
};
inline constexpr std::array kMoveCameraTargetLinearEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kMoveCameraTargetLinearArguments = {
    Arg("easing", kEnum, false, {1, 1, 0, 8, 0}, "", "interpolation curve",
        kMoveCameraTargetLinearEasingValues),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kMoveCameraTargetPartnerRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kMoveCameraTargetPartnerRadiusArguments = {
    Arg("easing", kEnum, false, {1, 1, 0, 8, 0}, "", "interpolation curve",
        kMoveCameraTargetPartnerRadiusEasingValues),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitTargetToDestinationTurnDirectionValues = {
    EventEnumValue{1, "positive"},
    EventEnumValue{15, "negative"},
};
inline constexpr std::array kOrbitTargetToDestinationAngleEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitTargetToDestinationRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitTargetToDestinationHeightEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraTargetToDestinationArguments = {
    Arg("turn_direction", kEnum, false, {1, 1, 0, 4, 0}, "",
        "orbit turn direction", kOrbitTargetToDestinationTurnDirectionValues),
    Arg("angle_easing", kEnum, false, {1, 1, 4, 4, 0}, "",
        "orbit angle interpolation curve",
        kOrbitTargetToDestinationAngleEasingValues),
    Arg("radius_easing", kEnum, false, {2, 1, 0, 4, 0}, "",
        "horizontal radius interpolation curve",
        kOrbitTargetToDestinationRadiusEasingValues),
    Arg("height_easing", kEnum, false, {2, 1, 4, 4, 0}, "",
        "height interpolation curve",
        kOrbitTargetToDestinationHeightEasingValues),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitCameraTargetByTurnAngleEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraTargetByTurnRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraTargetByTurnHeightEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraTargetByTurnArguments = {
    Arg("turn", kSigned, true, {1, 2, 0, 16, 0}, "1/4096 turn",
        "signed orbit angle delta, not masked to one turn"),
    Arg("height", kSigned, true, {3, 2, 0, 16, 0}, "world units",
        "target track y coordinate, not a height delta"),
    Arg("radius_scale", kUnsigned, false, {5, 1, 0, 8, 0}, "1/64 scale",
        "target horizontal radius divided by initial radius"),
    Arg("angle_easing", kEnum, false, {6, 1, 0, 4, 0}, "",
        "orbit angle interpolation curve",
        kOrbitCameraTargetByTurnAngleEasingValues),
    Arg("radius_easing", kEnum, false, {6, 1, 4, 4, 0}, "",
        "horizontal radius interpolation curve",
        kOrbitCameraTargetByTurnRadiusEasingValues),
    Arg("height_easing", kEnum, false, {7, 1, 0, 4, 0}, "",
        "height interpolation curve",
        kOrbitCameraTargetByTurnHeightEasingValues),
    Arg("duration", kUnsigned, false, {8, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitCameraTargetByTurnReserved = {
    EventReservedBits{7, 1, 4, 4},
};
inline constexpr std::array kSetCameraTargetBoneDestinationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
};
inline constexpr std::array kFollowActorBoneCameraTargetArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
    Arg("duration", kUnsigned, false, {10, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kFollowCameraPositionWithTargetOffsetArguments = {
    Arg("duration", kUnsigned, false, {1, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kSetCameraTargetFacingBoneDestinationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
};
inline constexpr std::array kGlideCameraTargetOverTerrainArguments = {
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kGlideCameraTargetOverTerrainReserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kSetCameraPositionDestinationArguments = {
    Arg("x", kSigned, true, {1, 2, 0, 16, 0}, "world units",
        "position destination x"),
    Arg("y", kSigned, true, {3, 2, 0, 16, 0}, "world units",
        "position destination y"),
    Arg("z", kSigned, true, {5, 2, 0, 16, 0}, "world units",
        "position destination z"),
};
inline constexpr std::array kMoveCameraPositionLinearEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kMoveCameraPositionLinearArguments = {
    Arg("easing", kEnum, false, {1, 1, 0, 8, 0}, "", "interpolation curve",
        kMoveCameraPositionLinearEasingValues),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kMoveCameraPositionPartnerRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kMoveCameraPositionPartnerRadiusArguments = {
    Arg("easing", kEnum, false, {1, 1, 0, 8, 0}, "", "interpolation curve",
        kMoveCameraPositionPartnerRadiusEasingValues),
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitPositionToDestinationTurnDirectionValues = {
    EventEnumValue{1, "positive"},
    EventEnumValue{15, "negative"},
};
inline constexpr std::array kOrbitPositionToDestinationAngleEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitPositionToDestinationRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitPositionToDestinationHeightEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraPositionToDestinationArguments = {
    Arg("turn_direction", kEnum, false, {1, 1, 0, 4, 0}, "",
        "orbit turn direction", kOrbitPositionToDestinationTurnDirectionValues),
    Arg("angle_easing", kEnum, false, {1, 1, 4, 4, 0}, "",
        "orbit angle interpolation curve",
        kOrbitPositionToDestinationAngleEasingValues),
    Arg("radius_easing", kEnum, false, {2, 1, 0, 4, 0}, "",
        "horizontal radius interpolation curve",
        kOrbitPositionToDestinationRadiusEasingValues),
    Arg("height_easing", kEnum, false, {2, 1, 4, 4, 0}, "",
        "height interpolation curve",
        kOrbitPositionToDestinationHeightEasingValues),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitCameraPositionByTurnAngleEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraPositionByTurnRadiusEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraPositionByTurnHeightEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kOrbitCameraPositionByTurnArguments = {
    Arg("turn", kSigned, true, {1, 2, 0, 16, 0}, "1/4096 turn",
        "signed orbit angle delta, not masked to one turn"),
    Arg("height", kSigned, true, {3, 2, 0, 16, 0}, "world units",
        "target track y coordinate, not a height delta"),
    Arg("radius_scale", kUnsigned, false, {5, 1, 0, 8, 0}, "1/64 scale",
        "target horizontal radius divided by initial radius"),
    Arg("angle_easing", kEnum, false, {6, 1, 0, 4, 0}, "",
        "orbit angle interpolation curve",
        kOrbitCameraPositionByTurnAngleEasingValues),
    Arg("radius_easing", kEnum, false, {6, 1, 4, 4, 0}, "",
        "horizontal radius interpolation curve",
        kOrbitCameraPositionByTurnRadiusEasingValues),
    Arg("height_easing", kEnum, false, {7, 1, 0, 4, 0}, "",
        "height interpolation curve",
        kOrbitCameraPositionByTurnHeightEasingValues),
    Arg("duration", kUnsigned, false, {8, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kOrbitCameraPositionByTurnReserved = {
    EventReservedBits{7, 1, 4, 4},
};
inline constexpr std::array kSetCameraPositionBoneDestinationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
};
inline constexpr std::array kFollowActorBoneCameraPositionArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
    Arg("duration", kUnsigned, false, {10, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kFollowCameraTargetWithPositionOffsetArguments = {
    Arg("duration", kUnsigned, false, {1, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kSetCameraPositionFacingBoneDestinationArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference resolved before bone lookup"),
    Arg("bone_tag", kUnsigned, false, {3, 1, 0, 8, 0}, "",
        "tagged-bone selector"),
    Arg("offset_x", kSigned, true, {4, 2, 0, 16, 0}, "world units",
        "bone-relative x offset"),
    Arg("offset_y", kSigned, true, {6, 2, 0, 16, 0}, "world units",
        "bone-relative y offset"),
    Arg("offset_z", kSigned, true, {8, 2, 0, 16, 0}, "world units",
        "bone-relative z offset"),
};
inline constexpr std::array kGlideCameraPositionOverTerrainArguments = {
    Arg("duration", kUnsigned, false, {2, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kGlideCameraPositionOverTerrainReserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kStopCameraMotionReserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kSetCameraTrackFollowingArguments = {
    Arg("follow_target", kBoolean, false, {1, 1, 0, 1, 0}, "",
        "look-at follow request"),
    Arg("follow_position", kBoolean, false, {1, 1, 1, 1, 0}, "",
        "eye follow request"),
};
inline constexpr std::array kSetCameraTrackFollowingReserved = {
    EventReservedBits{1, 1, 2, 6},
};
inline constexpr std::array kWaitCameraTracksArguments = {
    Arg("completion_mask", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "bitmask of camera subsystems that must be idle"),
};
inline constexpr std::array kSetScreenCaptureEnabledArguments = {
    Arg("enabled", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "capture enable state"),
};
inline constexpr std::array kTweenCameraRollEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCameraRollTurnDirectionValues = {
    EventEnumValue{0, "negative"},
    EventEnumValue{2, "positive"},
};
inline constexpr std::array kTweenCameraRollArguments = {
    Arg("angle", kSigned, true, {1, 2, 0, 16, 0}, "1/4096 turn",
        "target roll angle"),
    Arg("easing", kEnum, false, {3, 1, 0, 4, 0}, "", "interpolation curve",
        kTweenCameraRollEasingValues),
    Arg("turn_direction", kEnum, false, {3, 1, 4, 4, 0}, "",
        "forced turn direction or shortest route",
        kTweenCameraRollTurnDirectionValues),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCameraRollReserved = {
    EventReservedBits{5, 1, 0, 8},
};
inline constexpr std::array kTweenCapturedScreenRollEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCapturedScreenRollTurnDirectionValues = {
    EventEnumValue{0, "negative"},
    EventEnumValue{2, "positive"},
};
inline constexpr std::array kTweenCapturedScreenRollArguments = {
    Arg("angle", kSigned, true, {1, 2, 0, 16, 0}, "1/4096 turn",
        "target roll angle"),
    Arg("easing", kEnum, false, {3, 1, 0, 4, 0}, "", "interpolation curve",
        kTweenCapturedScreenRollEasingValues),
    Arg("turn_direction", kEnum, false, {3, 1, 4, 4, 0}, "",
        "forced turn direction or shortest route",
        kTweenCapturedScreenRollTurnDirectionValues),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCapturedScreenRollReserved = {
    EventReservedBits{5, 1, 0, 8},
};
inline constexpr std::array kTweenCapturedScreenScaleEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCapturedScreenScaleArguments = {
    Arg("scale_x", kUnsigned, false, {1, 1, 0, 8, 0}, "1/32 scale",
        "horizontal scale,32 means1.0"),
    Arg("scale_y", kUnsigned, false, {2, 1, 0, 8, 0}, "1/32 scale",
        "vertical scale,32 means1.0"),
    Arg("easing", kEnum, false, {3, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCapturedScreenScaleEasingValues),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCapturedScreenTintEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCapturedScreenTintArguments = {
    Arg("red", kUnsigned, false, {1, 1, 0, 8, 0}, "", "target red tint"),
    Arg("green", kUnsigned, false, {2, 1, 0, 8, 0}, "", "target green tint"),
    Arg("blue", kUnsigned, false, {3, 1, 0, 8, 0}, "", "target blue tint"),
    Arg("easing", kEnum, false, {4, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCapturedScreenTintEasingValues),
    Arg("duration", kUnsigned, false, {5, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCapturedScreenOffsetEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCapturedScreenOffsetArguments = {
    Arg("offset_x", kSigned, true, {1, 1, 0, 8, 0}, "pixels",
        "horizontal captured-screen offset"),
    Arg("offset_y", kSigned, true, {2, 1, 0, 8, 0}, "pixels",
        "vertical captured-screen offset"),
    Arg("easing", kEnum, false, {3, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCapturedScreenOffsetEasingValues),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kSetCapturedScreenBlendModeArguments = {
    Arg("blend_mode", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "captured-frame blend-mode selector"),
};
inline constexpr std::array kSetCameraOriginActorArguments = {
    Arg("actor", kActor, false, {1, 2, 0, 16, 0}, "",
        "actor reference used as camera origin"),
};
inline constexpr std::array kRestoreFieldCameraArguments = {
    Arg("facing", kUnsigned, false, {1, 1, 0, 8, 0}, "1/8 turn",
        "field-camera facing selector,255 preserves current facing"),
    Arg("distance_mode", kUnsigned, false, {2, 1, 0, 8, 0}, "",
        "field-camera distance mode,zero preserves current mode"),
};
inline constexpr std::array kTweenCameraProjectionDistanceEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCameraProjectionDistanceArguments = {
    Arg("target", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "encoded projection distance target;zero selects default"),
    Arg("easing", kEnum, false, {2, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCameraProjectionDistanceEasingValues),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCameraNearClipEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCameraNearClipArguments = {
    Arg("target", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "encoded near clip target;zero selects default"),
    Arg("easing", kEnum, false, {2, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCameraNearClipEasingValues),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenCameraFarClipEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenCameraFarClipArguments = {
    Arg("target", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "encoded far clip target;zero selects default"),
    Arg("easing", kEnum, false, {2, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenCameraFarClipEasingValues),
    Arg("duration", kUnsigned, false, {3, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kTweenRadialScreenWarpEasingValues = {
    EventEnumValue{0, "linear"},       EventEnumValue{1, "ease_out"},
    EventEnumValue{2, "ease_in_out"},  EventEnumValue{3, "ease_in"},
    EventEnumValue{4, "custom_first"},
};
inline constexpr std::array kTweenRadialScreenWarpArguments = {
    Arg("scale", kUnsigned, false, {1, 1, 0, 8, 0}, "1/64 scale",
        "radial scale,64 means1.0"),
    Arg("growth", kSigned, true, {2, 1, 0, 8, 0}, "1/4096 per radius step",
        "signed multiplicative growth adjustment per radius-table step"),
    Arg("easing", kEnum, false, {3, 1, 0, 8, 0}, "", "interpolation curve",
        kTweenRadialScreenWarpEasingValues),
    Arg("duration", kUnsigned, false, {4, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kShakeEventCameraEnvelopeValues = {
    EventEnumValue{0, "flat"},
    EventEnumValue{1, "fade_out"},
    EventEnumValue{2, "swell"},
    EventEnumValue{3, "fade_in"},
};
inline constexpr std::array kShakeEventCameraArguments = {
    Arg("cycles", kUnsigned, false, {1, 1, 0, 8, 0}, "cycles",
        "sine-wave cycles over duration"),
    Arg("amplitude", kUnsigned, false, {2, 1, 0, 8, 0}, "world units",
        "shake amplitude before envelope/axis factors;zero stops both"),
    Arg("shake_target", kBoolean, false, {3, 1, 0, 1, 0}, "",
        "add displacement to camera look-at target"),
    Arg("shake_position", kBoolean, false, {3, 1, 1, 1, 0}, "",
        "add displacement to camera eye position"),
    Arg("x_factor_plus_one", kUnsigned, false, {3, 1, 2, 2, 0}, "",
        "x displacement multiplier encoded as factor+1"),
    Arg("y_factor_plus_one", kUnsigned, false, {3, 1, 4, 2, 0}, "",
        "y displacement multiplier encoded as factor+1"),
    Arg("z_factor_plus_one", kUnsigned, false, {3, 1, 6, 2, 0}, "",
        "z displacement multiplier encoded as factor+1"),
    Arg("envelope", kEnum, false, {4, 1, 0, 8, 0}, "",
        "shake amplitude envelope shape", kShakeEventCameraEnvelopeValues),
    Arg("duration", kUnsigned, false, {5, 1, 0, 8, 0}, "frames",
        "motion or tween duration"),
};
inline constexpr std::array kWaitFramesArguments = {
    Arg("frames", kUnsigned, false, {1, 1, 0, 8, 0}, "frames",
        "wait length: stored on the first run, decremented on each later "
        "thread update, advancing at <= 0 (WaitOn ScriptControl.cpp:520-540)"),
};
inline constexpr std::array kSetTickSpeedArguments = {
    Arg("tick_speed", kUnsigned, false, {1, 1, 0, 8, 0}, "",
        "tick speed (2 = the field speed restored by 0xFE/0xFF); corpus 2 or "
        "4"),
};
inline constexpr std::array kPlayMenuSelectSfxReserved = {
    EventReservedBits{1, 1, 0, 8},
    EventReservedBits{2, 1, 0, 8},
    EventReservedBits{3, 1, 0, 8},
    EventReservedBits{4, 1, 0, 8},
};
inline constexpr std::array kSetScanlineOverlayArguments = {
    Arg("enabled", kBoolean, false, {1, 1, 0, 8, 0}, "",
        "stored raw (ScriptEffectCommandsLive.cpp:197-198) and tested != 0 "
        "(ScriptVmLive.cpp:227-228)"),
};
inline constexpr std::array kWaitForOrStopScriptThreadArguments = {
    Arg("thread", kThread, false, {1, 1, 0, 2, 0}, "", "script thread 0-3"),
    Arg("stop", kBoolean, false, {1, 1, 7, 1, 0}, "",
        "set = stop the thread instead of waiting for it"),
};
inline constexpr std::array kWaitForOrStopScriptThreadReserved = {
    EventReservedBits{1, 1, 2, 5},
};
inline constexpr std::array kStartScriptThreadArguments = {
    Arg("thread", kThread, false, {1, 1, 0, 8, 0}, "",
        "thread started (ValidThread: 0-3; an invalid thread is refused but "
        "the jump still happens)"),
    Arg("target", kBranch, true, {2, 2, 0, 16, 0}, "bytes",
        "jump displacement from this opcode byte for the current thread"),
};
inline constexpr std::array kStopScriptThreadReserved = {
    EventReservedBits{1, 1, 0, 8},
};
inline constexpr std::array kLoadNextEventArguments = {
    Arg("event", kEventFile, true, {1, 2, 0, 16, 0}, "",
        "event file number (EVENT/NNNN.EVT), stored as the event id"),
};

inline constexpr std::array kOpcodes = {
    EventOpcodeSpec{.code = 0x0A,
                    .name = "wait_for_event_file",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary = "Holds the thread while the queued event file "
                               "is loading; stops the thread (event file read "
                               "refusal) if the read failed, else advances.",
                    .source = "ScriptControl.cpp ScriptWaitForEventFile"},
    EventOpcodeSpec{
        .code = 0x0C,
        .name = "wait_for_splash_file",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds while a splash image load queued by 0x16 is still in "
                   "progress, then advances.",
        .source = "ScriptSplashCommands.cpp ScriptWaitForSplashFile"},
    EventOpcodeSpec{
        .code = 0x0D,
        .name = "begin_skippable_cutscene",
        .length = 3,
        .arguments = kBeginSkippableCutsceneArguments,
        .reserved = kBeginSkippableCutsceneReserved,
        .summary =
            "Marks the cutscene skippable and records whether a skip stops the "
            "music; yields (advance and end the frame) when a skip is forced.",
        .source = "ScriptControl.cpp ScriptBeginSkippableCutscene"},
    EventOpcodeSpec{
        .code = 0x0E,
        .name = "end_cutscene_and_jump",
        .length = 3,
        .arguments = kEndCutsceneAndJumpArguments,
        .reserved = {},
        .summary = "Ends the cutscene skip state; without a running skip it "
                   "jumps by the displacement, with a running skip it finishes "
                   "the skipped cutscene and advances to the next instruction "
                   "with a yield (the jump is not taken).",
        .source = "ScriptControl.cpp ScriptEndCutsceneAndJump"},
    EventOpcodeSpec{.code = 0x0F,
                    .name = "end_cutscene",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary = "Ends the cutscene skip state and advances; "
                               "when a skip was running it finishes the "
                               "skipped cutscene and advances with a yield.",
                    .source = "ScriptControl.cpp ScriptEndCutscene"},
    EventOpcodeSpec{
        .code = 0x10,
        .name = "init_dialog_box",
        .length = 11,
        .arguments = kInitDialogBoxArguments,
        .reserved = {},
        .summary = "Initialises a text box from an explicit layout (flags, "
                   "position, size), centred on itself or on another open box, "
                   "then sets its speaker animation and, for a speaker below "
                   "0x2000, the speaker portrait texture.",
        .source = "ScriptDialogCommands.cpp ScriptInitDialogBoxOpcode"},
    EventOpcodeSpec{
        .code = 0x11,
        .name = "show_dialog_text",
        .length = 4,
        .arguments = kShowDialogTextArguments,
        .reserved = {},
        .summary = "Shows a dialog string in an open text box; unless no_wait "
                   "is set it holds until the box closes and stores a positive "
                   "poll result as the text box selection.",
        .source = "ScriptDialogCommands.cpp ScriptShowDialogTextOpcode"},
    EventOpcodeSpec{
        .code = 0x12,
        .name = "dismiss_dialog_box",
        .length = 2,
        .arguments = kDismissDialogBoxArguments,
        .reserved = {},
        .summary = "Starts closing a text box and advances.",
        .source = "ScriptDialogCommands.cpp ScriptDismissDialogBoxOpcode"},
    EventOpcodeSpec{
        .code = 0x13,
        .name = "init_actor_dialog_box",
        .length = 9,
        .arguments = kInitActorDialogBoxArguments,
        .reserved = {},
        .summary =
            "Initialises a text box anchored next to an actor: picks the first "
            "anchor placement (ordered by the actor's heading quadrant) that "
            "fits on screen, else the least clamped one, then sets the fixed "
            "actor-dialog speaker texture, the anchor's alignment and frame "
            "part, and the speaker animation.",
        .source = "ScriptDialogCommands.cpp ScriptInitActorDialogBoxOpcode"},
    EventOpcodeSpec{
        .code = 0x14,
        .name = "wait_for_dialog_dismissal",
        .length = 2,
        .arguments = kWaitForDialogDismissalArguments,
        .reserved = {},
        .summary = "Dismisses the text box and holds while it is still open.",
        .source =
            "ScriptDialogCommands.cpp ScriptWaitForDialogDismissalOpcode"},
    EventOpcodeSpec{.code = 0x15,
                    .name = "wait_for_button_and_yield",
                    .length = 2,
                    .arguments = kWaitForButtonAndYieldArguments,
                    .reserved = {},
                    .summary = "Holds until one of the given buttons is held, "
                               "then advances and yields.",
                    .source = "ScriptControl.cpp ScriptWaitForButtonAndYield"},
    EventOpcodeSpec{
        .code = 0x16,
        .name = "load_splash_image",
        .length = 4,
        .arguments = kLoadSplashImageArguments,
        .reserved = {},
        .summary =
            "Queues a splash (GIM) image load to the given first texture page.",
        .source = "ScriptSplashCommands.cpp ScriptLoadSplashImage"},
    EventOpcodeSpec{
        .code = 0x17,
        .name = "configure_splash_layer",
        .length = 6,
        .arguments = kConfigureSplashLayerArguments,
        .reserved = kConfigureSplashLayerReserved,
        .summary = "Stops a layer's tween and places the splash layer with a "
                   "draw routine, position, scale and brightness (only when "
                   "splash images are present).",
        .source = "ScriptSplashCommands.cpp ScriptConfigureSplashLayer"},
    EventOpcodeSpec{
        .code = 0x18,
        .name = "tween_splash_layer",
        .length = 7,
        .arguments = kTweenSplashLayerArguments,
        .reserved = kTweenSplashLayerReserved,
        .summary = "Starts a tween of a splash layer from its current "
                   "placement to the target position, scale and brightness; "
                   "holds while the layer is still tweening.",
        .source = "ScriptSplashCommands.cpp ScriptTweenSplashLayer"},
    EventOpcodeSpec{.code = 0x19,
                    .name = "free_splash_image",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary = "Releases the splash images; advances with a "
                               "yield while a skip runs.",
                    .source = "ScriptSplashCommands.cpp ScriptFreeSplashImage"},
    EventOpcodeSpec{
        .code = 0x1A,
        .name = "wait_for_splash_tweens",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds while any splash layer tween is running.",
        .source = "ScriptSplashCommands.cpp ScriptWaitForSplashTween"},
    EventOpcodeSpec{
        .code = 0x1B,
        .name = "set_dialog_integer",
        .length = 4,
        .arguments = kSetDialogIntegerArguments,
        .reserved = kSetDialogIntegerReserved,
        .summary =
            "Stores a script flag value, read in the given integer format, in "
            "one of the 10 dialog integer slots used by dialog text.",
        .source = "ScriptDialogCommands.cpp ScriptSetDialogIntegerOpcode"},
    EventOpcodeSpec{
        .code = 0x1C,
        .name = "select_dialog_choice",
        .length = 2,
        .arguments = kSelectDialogChoiceArguments,
        .reserved = {},
        .summary = "Runs a choice selection over the given text boxes, holding "
                   "until a choice is made, then stores it in script flag "
                   "0x10; advances at once while a skip is active.",
        .source = "ScriptDialogCommands.cpp ScriptSelectDialogChoiceOpcode"},
    EventOpcodeSpec{
        .code = 0x1D,
        .name = "set_dialog_transition_duration",
        .length = 2,
        .arguments = kSetDialogTransitionDurationArguments,
        .reserved = {},
        .summary = "Sets a text box's open/close transition duration.",
        .source =
            "ScriptDialogCommands.cpp ScriptSetDialogTransitionDurationOpcode"},
    EventOpcodeSpec{
        .code = 0x1E,
        .name = "reset_actor_group_state",
        .length = 4,
        .arguments = kResetActorGroupStateArguments,
        .reserved = {},
        .summary = "Interrupts each selected actor by beginning its "
                   "death/reset lifecycle, optionally animated.",
        .source = "ScriptActorCommands.cpp ScriptResetActorGroupStateOpcode"},
    EventOpcodeSpec{
        .code = 0x1F,
        .name = "store_actor_tile",
        .length = 5,
        .arguments = kStoreActorTileArguments,
        .reserved = {},
        .summary = "Writes the actor's tile X, layer and Z into three "
                   "consecutive script flags, or writes 255 to the first flag "
                   "when the actor is absent.",
        .source = "ScriptActorCommands.cpp ScriptStoreActorTileOpcode"},
    EventOpcodeSpec{.code = 0x20,
                    .name = "spawn_actor",
                    .length = 9,
                    .arguments = kSpawnActorArguments,
                    .reserved = {},
                    .summary = "Queues an actor model spawn at the supplied "
                               "tile, surface and facing.",
                    .source = "ScriptActorCommands.cpp ScriptSpawnActorOpcode"},
    EventOpcodeSpec{
        .code = 0x21,
        .name = "navigate_actor_to_tile",
        .length = 6,
        .arguments = kNavigateActorToTileArguments,
        .reserved = kNavigateActorToTileReserved,
        .summary = "Begins a scripted path to the tile centre, or instantly "
                   "translates there while skipping.",
        .source = "ScriptActorCommands.cpp ScriptNavigateActorToTileOpcode"},
    EventOpcodeSpec{
        .code = 0x22,
        .name = "play_actor_animation",
        .length = 6,
        .arguments = kPlayActorAnimationArguments,
        .reserved = kPlayActorAnimationReserved,
        .summary = "Starts a bank-relative animation on the actor with the "
                   "encoded blend duration.",
        .source = "ScriptActorCommands.cpp ScriptPlayActorAnimationOpcode"},
    EventOpcodeSpec{
        .code = 0x23,
        .name = "set_actor_group_flags",
        .length = 5,
        .arguments = kSetActorGroupFlagsArguments,
        .reserved = kSetActorGroupFlagsReserved,
        .summary =
            "Sets group display flags and independently updates or preserves "
            "the two equipment visibility bits and detachment state.",
        .source = "ScriptActorCommands.cpp ScriptSetActorGroupFlagsOpcode"},
    EventOpcodeSpec{
        .code = 0x24,
        .name = "set_actor_sound_mix",
        .length = 7,
        .arguments = kSetActorSoundMixArguments,
        .reserved = {},
        .summary = "Passes a four-byte sound override record to the selected "
                   "actor, or to all actors for the all-actors reference.",
        .source = "ScriptActorCommands.cpp ScriptSetActorSoundMixOpcode"},
    EventOpcodeSpec{
        .code = 0x25,
        .name = "walk_actor_to_tile",
        .length = 9,
        .arguments = kWalkActorToTileArguments,
        .reserved = {},
        .summary = "Moves the actor to a packed tile target with move and turn "
                   "rates, applying instantly during a skip.",
        .source = "ScriptActorCommands.cpp ScriptWalkActorToTileOpcode"},
    EventOpcodeSpec{
        .code = 0x26,
        .name = "walk_actor_to_world_position",
        .length = 12,
        .arguments = kWalkActorToWorldPositionArguments,
        .reserved = {},
        .summary = "Moves the actor to an absolute or actor-relative world "
                   "point and facing using the encoded move and turn rates.",
        .source = "ScriptActorCommands.cpp ScriptWalkActorToWorldPosOpcode"},
    EventOpcodeSpec{
        .code = 0x27,
        .name = "slide_actor_to_tile",
        .length = 7,
        .arguments = kSlideActorToTileArguments,
        .reserved = {},
        .summary = "Translates the actor to a tile without a turn target, "
                   "instantly while skipping.",
        .source = "ScriptActorCommands.cpp ScriptSlideActorToTileOpcode"},
    EventOpcodeSpec{
        .code = 0x28,
        .name = "slide_actor_to_world_position",
        .length = 10,
        .arguments = kSlideActorToWorldPositionArguments,
        .reserved = {},
        .summary = "Translates the actor to an absolute or actor-relative "
                   "world point while keeping its facing.",
        .source = "ScriptActorCommands.cpp ScriptSlideActorToWorldPosOpcode"},
    EventOpcodeSpec{
        .code = 0x29,
        .name = "set_actor_attachment",
        .length = 7,
        .arguments = kSetActorAttachmentArguments,
        .reserved = kSetActorAttachmentReserved,
        .summary = "Attaches the actor to a parent's bone, or releases its "
                   "attachment lock for a non-actor parent reference.",
        .source = "ScriptActorCommands.cpp ScriptSetActorAttachmentOpcode"},
    EventOpcodeSpec{
        .code = 0x2A,
        .name = "navigate_actor_to_world_position",
        .length = 7,
        .arguments = kNavigateActorToWorldPositionArguments,
        .reserved = {},
        .summary = "Begins a scripted path to the supplied world X/Z, or "
                   "instantly translates there during a skip.",
        .source =
            "ScriptActorCommands.cpp ScriptNavigateActorToWorldPosOpcode"},
    EventOpcodeSpec{
        .code = 0x2B,
        .name = "turn_actor_to_facing",
        .length = 6,
        .arguments = kTurnActorToFacingArguments,
        .reserved = {},
        .summary = "Turns the actor to the byte-encoded facing, optionally "
                   "constraining the direction of rotation.",
        .source = "ScriptActorCommands.cpp ScriptTurnActorToFacingOpcode"},
    EventOpcodeSpec{
        .code = 0x2C,
        .name = "face_other_actor",
        .length = 6,
        .arguments = kFaceOtherActorArguments,
        .reserved = {},
        .summary = "Turns the actor toward the target actor's current tile.",
        .source = "ScriptActorCommands.cpp ScriptFaceOtherActorOpcode"},
    EventOpcodeSpec{.code = 0x2D,
                    .name = "face_tile",
                    .length = 7,
                    .arguments = kFaceTileArguments,
                    .reserved = {},
                    .summary = "Turns the actor toward a packed tile using the "
                               "supplied turn rate.",
                    .source = "ScriptActorCommands.cpp ScriptFaceTileOpcode"},
    EventOpcodeSpec{.code = 0x2E,
                    .name = "scale_actor",
                    .length = 10,
                    .arguments = kScaleActorArguments,
                    .reserved = {},
                    .summary = "Tweens the actor's three signed scale "
                               "components over the supplied step count.",
                    .source = "ScriptActorCommands.cpp ScriptScaleActorOpcode"},
    EventOpcodeSpec{
        .code = 0x2F,
        .name = "remove_actor_group",
        .length = 3,
        .arguments = kRemoveActorGroupArguments,
        .reserved = {},
        .summary = "Removes every actor returned by the actor/group selector.",
        .source = "ScriptActorCommands.cpp ScriptRemoveActorGroupOpcode"},
    EventOpcodeSpec{
        .code = 0x30,
        .name = "wait_for_actor_flags",
        .length = 6,
        .arguments = kWaitForActorFlagsArguments,
        .reserved = kWaitForActorFlagsReserved,
        .summary =
            "Holds until the actor's selected busy flags settle, including "
            "scripted-path completion when bit zero is selected.",
        .source = "ScriptActorCommands.cpp ScriptWaitForActorFlagsOpcode"},
    EventOpcodeSpec{
        .code = 0x31,
        .name = "set_actor_color_override",
        .length = 6,
        .arguments = kSetActorColorOverrideArguments,
        .reserved = {},
        .summary = "Sets the actor's RGB tint, clearing the override when all "
                   "three components are zero.",
        .source = "ScriptActorCommands.cpp ScriptSetActorColorOverrideOpcode"},
    EventOpcodeSpec{
        .code = 0x32,
        .name = "queue_actor_animation",
        .length = 6,
        .arguments = kQueueActorAnimationArguments,
        .reserved = kQueueActorAnimationReserved,
        .summary = "Queues a bank-relative actor animation with the encoded "
                   "blend duration.",
        .source = "ScriptActorCommands.cpp ScriptQueueActorAnimationOpcode"},
    EventOpcodeSpec{
        .code = 0x33,
        .name = "rotate_actor_axes",
        .length = 11,
        .arguments = kRotateActorAxesArguments,
        .reserved = {},
        .summary = "Rotates the actor to absolute three-axis angles or by "
                   "relative angle deltas.",
        .source = "ScriptActorCommands.cpp ScriptRotateActorAxesOpcode"},
    EventOpcodeSpec{
        .code = 0x34,
        .name = "set_actor_head_angles",
        .length = 8,
        .arguments = kSetActorHeadAnglesArguments,
        .reserved = {},
        .summary = "Sets the actor's head-tracking target to two explicit "
                   "signed angles and a tracking rate.",
        .source = "ScriptActorCommands.cpp ScriptSetActorHeadAnglesOpcode"},
    EventOpcodeSpec{
        .code = 0x35,
        .name = "play_actor_animation_at_frame",
        .length = 7,
        .arguments = kPlayActorAnimationAtFrameArguments,
        .reserved = kPlayActorAnimationAtFrameReserved,
        .summary = "Starts a bank-relative actor animation at the supplied "
                   "start frame and blend duration.",
        .source =
            "ScriptActorCommands.cpp ScriptPlayActorAnimationAtFrameOpcode"},
    EventOpcodeSpec{
        .code = 0x36,
        .name = "queue_actor_animation_at_frame",
        .length = 7,
        .arguments = kQueueActorAnimationAtFrameArguments,
        .reserved = kQueueActorAnimationAtFrameReserved,
        .summary = "Queues a bank-relative actor animation with an explicit "
                   "start frame and blend duration.",
        .source =
            "ScriptActorCommands.cpp ScriptQueueActorAnimationAtFrameOpcode"},
    EventOpcodeSpec{
        .code = 0x37,
        .name = "set_actor_travel_animation",
        .length = 5,
        .arguments = kSetActorTravelAnimationArguments,
        .reserved = {},
        .summary = "Sets the actor's travel animation to a bank-relative index "
                   "or restores the default for index 255.",
        .source = "ScriptActorCommands.cpp ScriptSetActorIdleAnimationOpcode"},
    EventOpcodeSpec{
        .code = 0x38,
        .name = "look_at_actor",
        .length = 6,
        .arguments = kLookAtActorArguments,
        .reserved = {},
        .summary = "Sets actor head tracking toward another actor, or clears "
                   "tracking for resolved target 0x2000.",
        .source = "ScriptActorCommands.cpp ScriptLookAtActorOpcode"},
    EventOpcodeSpec{
        .code = 0x39,
        .name = "look_at_world_position",
        .length = 10,
        .arguments = kLookAtWorldPositionArguments,
        .reserved = {},
        .summary = "Sets the actor's head-tracking point to an absolute signed "
                   "world vector.",
        .source = "ScriptActorCommands.cpp ScriptLookAtWorldPosOpcode"},
    EventOpcodeSpec{
        .code = 0x3A,
        .name = "load_object_model",
        .length = 4,
        .arguments = kLoadObjectModelArguments,
        .reserved = {},
        .summary = "Queues a shared object animation set, its effect textures, "
                   "or both according to the packed selector.",
        .source = "ScriptActorCommands.cpp ScriptLoadObjectModelOpcode"},
    EventOpcodeSpec{
        .code = 0x3B,
        .name = "wait_for_object_load",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary =
            "Holds while the first free asset request has a positive index.",
        .source = "ScriptActorCommands.cpp ScriptWaitForObjectLoadOpcode"},
    EventOpcodeSpec{
        .code = 0x3C,
        .name = "release_object_model",
        .length = 2,
        .arguments = kReleaseObjectModelArguments,
        .reserved = {},
        .summary =
            "Releases effect textures for a packed slot or unloads the "
            "selected shared sequence, holding while the unload is busy.",
        .source = "ScriptActorCommands.cpp ScriptReleaseObjectModelOpcode"},
    EventOpcodeSpec{
        .code = 0x3D,
        .name = "select_object_texture_bank",
        .length = 2,
        .arguments = kSelectObjectTextureBankArguments,
        .reserved = {},
        .summary = "Selects the current shared-sequence texture bank using the "
                   "complete operand byte.",
        .source =
            "ScriptActorCommands.cpp ScriptSelectObjectTextureBankOpcode"},
    EventOpcodeSpec{
        .code = 0x3E,
        .name = "set_actor_overlay_pass",
        .length = 10,
        .arguments = kSetActorOverlayPassArguments,
        .reserved = {},
        .summary = "Configures the actor's companion overlay offsets, depth "
                   "bias and RGB color, disabling it for black.",
        .source = "ScriptActorCommands.cpp ScriptSetActorOverlayPassOpcode"},
    EventOpcodeSpec{
        .code = 0x3F,
        .name = "set_actor_weapon_drawn",
        .length = 4,
        .arguments = kSetActorWeaponDrawnArguments,
        .reserved = {},
        .summary = "Looks up a weapon-draw state and applies its battle mode "
                   "to every selected actor.",
        .source = "ScriptActorCommands.cpp ScriptSetActorWeaponDrawnOpcode"},
    EventOpcodeSpec{
        .code = 0x40,
        .name = "branch_unless_flag_compares_immediate",
        .length = 6,
        .arguments = kBranchUnlessFlagComparesImmediateArguments,
        .reserved = kBranchUnlessFlagComparesImmediateReserved,
        .summary = "Compares a script flag with an immediate byte; advances if "
                   "the test holds, otherwise jumps by the displacement.",
        .source = "ScriptControl.cpp ScriptBranchOnFlagImmediate"},
    EventOpcodeSpec{
        .code = 0x41,
        .name = "branch_unless_flags_compare",
        .length = 6,
        .arguments = kBranchUnlessFlagsCompareArguments,
        .reserved = {},
        .summary = "Compares two script flags; advances if the test holds, "
                   "otherwise jumps by the displacement.",
        .source = "ScriptControl.cpp ScriptBranchOnFlagPair"},
    EventOpcodeSpec{.code = 0x42,
                    .name = "jump",
                    .length = 3,
                    .arguments = kJumpArguments,
                    .reserved = {},
                    .summary = "Jumps unconditionally by the displacement.",
                    .source = "ScriptControl.cpp ScriptJumpForward"},
    EventOpcodeSpec{.code = 0x43,
                    .name = "no_operation",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary = "Does nothing and advances.",
                    .source = "ScriptControl.cpp ScriptNoOperation"},
    EventOpcodeSpec{
        .code = 0x44,
        .name = "no_operation_44",
        .length = 2,
        .arguments = {},
        .reserved = kNoOperation44Reserved,
        .summary = "Does nothing and advances; its operand byte is never read.",
        .source = "ScriptControl.cpp ScriptNoOperation"},
    EventOpcodeSpec{.code = 0x45,
                    .name = "jump_45",
                    .length = 3,
                    .arguments = kJump45Arguments,
                    .reserved = {},
                    .summary = "Jumps unconditionally by the displacement.",
                    .source = "ScriptControl.cpp ScriptJumpForward"},
    EventOpcodeSpec{.code = 0x46,
                    .name = "cache_flag_value",
                    .length = 3,
                    .arguments = kCacheFlagValueArguments,
                    .reserved = {},
                    .summary = "Reads a script flag and caches its value (as a "
                               "signed byte) for following 0x47 case branches.",
                    .source = "ScriptControl.cpp ScriptCacheFlagValue"},
    EventOpcodeSpec{
        .code = 0x47,
        .name = "branch_on_cached_flag_case",
        .length = 4,
        .arguments = kBranchOnCachedFlagCaseArguments,
        .reserved = {},
        .summary = "Jumps by the displacement when the cached flag value (set "
                   "by 0x46) equals the case byte, otherwise advances.",
        .source = "ScriptControl.cpp ScriptBranchOnCachedFlag"},
    EventOpcodeSpec{
        .code = 0x48,
        .name = "return_to_saved_address",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Jumps to the return position saved by the subroutine call "
                   "of special operation 0xB7 (that instruction + 6), or "
                   "advances when none is saved; stops when the saved position "
                   "is not in the current script.",
        .source = "ScriptControl.cpp ScriptReturnToSavedAddress"},
    EventOpcodeSpec{.code = 0x49,
                    .name = "set_loop_counter",
                    .length = 3,
                    .arguments = kSetLoopCounterArguments,
                    .reserved = {},
                    .summary = "Sets one of the 16 loop counters to a count; "
                               "counter 0xFF is a no-op.",
                    .source = "ScriptControl.cpp ScriptSetLoopCounter"},
    EventOpcodeSpec{.code = 0x4A,
                    .name = "loop_backward",
                    .length = 4,
                    .arguments = kLoopBackwardArguments,
                    .reserved = {},
                    .summary = "Jumps back by the distance: always for counter "
                               "0xFF, otherwise decrements the loop counter "
                               "and jumps back while it stays nonzero.",
                    .source = "ScriptControl.cpp ScriptLoopBackward"},
    EventOpcodeSpec{.code = 0x4B,
                    .name = "jump_4b",
                    .length = 3,
                    .arguments = kJump4bArguments,
                    .reserved = {},
                    .summary = "Jumps unconditionally by the displacement.",
                    .source = "ScriptControl.cpp ScriptJumpForward"},
    EventOpcodeSpec{.code = 0x4C,
                    .name = "jump_4c",
                    .length = 3,
                    .arguments = kJump4cArguments,
                    .reserved = {},
                    .summary = "Jumps unconditionally by the displacement.",
                    .source = "ScriptControl.cpp ScriptJumpForward"},
    EventOpcodeSpec{
        .code = 0x50,
        .name = "apply_flag_operation_immediate",
        .length = 4,
        .arguments = kApplyFlagOperationImmediateArguments,
        .reserved = kApplyFlagOperationImmediateReserved,
        .summary = "Applies an arithmetic or logic operation with an immediate "
                   "byte to a script flag and stores the result as a byte.",
        .source = "ScriptControl.cpp ScriptApplyImmediateFlagOperation"},
    EventOpcodeSpec{
        .code = 0x51,
        .name = "apply_flag_pair_operation",
        .length = 4,
        .arguments = kApplyFlagPairOperationArguments,
        .reserved = {},
        .summary = "Applies an operation between two script flags and stores "
                   "the result in the first (swap exchanges them).",
        .source = "ScriptControl.cpp ScriptApplyFlagPairOperation"},
    EventOpcodeSpec{
        .code = 0x52,
        .name = "store_inventory_item_count",
        .length = 5,
        .arguments = kStoreInventoryItemCountArguments,
        .reserved = {},
        .summary = "Counts an inventory item and stores the count (as a byte) "
                   "in a script flag.",
        .source = "ScriptControl.cpp ScriptStoreInventoryItemPresence"},
    EventOpcodeSpec{
        .code = 0x53,
        .name = "clear_room_actor_cache",
        .length = 3,
        .arguments = kClearRoomActorCacheArguments,
        .reserved = {},
        .summary = "Forgets the cached enemies of a room "
                   "(ForgetRoomEnemies(room, zone)).",
        .source = "EventSceneTransition.cpp ScriptClearRoomActorCacheOpcode"},
    EventOpcodeSpec{
        .code = 0x54,
        .name = "play_actor_weapon_draw_sound",
        .length = 4,
        .arguments = kPlayActorWeaponDrawSoundArguments,
        .reserved = {},
        .summary = "Plays an actor's weapon draw sound: the drawn-weapon sound "
                   "base of its model plus the sound offset.",
        .source =
            "ScriptActorCommands.cpp ScriptPlayActorAnimationSoundOpcode"},
    EventOpcodeSpec{
        .code = 0x55,
        .name = "set_npc_updates_enabled",
        .length = 2,
        .arguments = kSetNpcUpdatesEnabledArguments,
        .reserved = {},
        .summary =
            "Enables or disables the logic of every actor other than Ashley.",
        .source = "ScriptActorCommands.cpp ScriptSetNpcUpdatesEnabledOpcode"},
    EventOpcodeSpec{.code = 0x56,
                    .name = "store_button_state",
                    .length = 3,
                    .arguments = kStoreButtonStateArguments,
                    .reserved = kStoreButtonStateReserved,
                    .summary = "Stores either the pressed-buttons low byte or "
                               "the previous buttons in a script flag.",
                    .source = "ScriptControl.cpp ScriptStoreButtonState"},
    EventOpcodeSpec{
        .code = 0x57,
        .name = "restore_actor_vitals",
        .length = 4,
        .arguments = kRestoreActorVitalsArguments,
        .reserved = kRestoreActorVitalsReserved,
        .summary = "Restores an actor's vitals.",
        .source = "ScriptActorCommands.cpp ScriptRestoreActorVitalsOpcode"},
    EventOpcodeSpec{
        .code = 0x58,
        .name = "set_hud_visible",
        .length = 2,
        .arguments = kSetHudVisibleArguments,
        .reserved = {},
        .summary = "Shows or hides the gameplay HUD: hidden = byte XOR 1.",
        .source = "EventSceneTransition.cpp ScriptSetHudVisibleOpcode"},
    EventOpcodeSpec{
        .code = 0x59,
        .name = "run_menu_transition",
        .length = 4,
        .arguments = kRunMenuTransitionArguments,
        .reserved = kRunMenuTransitionReserved,
        .summary = "Starts a menu transition (cube puzzle results, time attack "
                   "start, game clear, post-action rewards or a game menu) and "
                   "holds until FinishMenuTransition reports it done.",
        .source = "EventSceneTransition.cpp ScriptRunMenuTransitionOpcode"},
    EventOpcodeSpec{.code = 0x5A,
                    .name = "configure_scene_timer",
                    .length = 7,
                    .arguments = kConfigureSceneTimerArguments,
                    .reserved = {},
                    .summary = "Resets the scene timer, or starts it with a "
                               "mode, reset scope and packed duration.",
                    .source = "ScriptControl.cpp ScriptConfigureTimer"},
    EventOpcodeSpec{
        .code = 0x5B,
        .name = "set_dialog_speaker",
        .length = 4,
        .arguments = kSetDialogSpeakerArguments,
        .reserved = {},
        .summary = "Sets a text box's speaker portrait (from an actor, or "
                   "none) and speaker animation.",
        .source = "ScriptDialogCommands.cpp ScriptSetDialogSpeakerOpcode"},
    EventOpcodeSpec{
        .code = 0x5C,
        .name = "set_actor_equipment_models",
        .length = 7,
        .arguments = kSetActorEquipmentModelsArguments,
        .reserved = kSetActorEquipmentModelsReserved,
        .summary = "Loads an actor's blade and shield models, or refreshes its "
                   "equipment models when blade is 0xFE.",
        .source =
            "ScriptActorCommands.cpp ScriptSetActorEquipmentModelsOpcode"},
    EventOpcodeSpec{
        .code = 0x5D,
        .name = "set_actor_yaw_oscillation",
        .length = 4,
        .arguments = kSetActorYawOscillationArguments,
        .reserved = {},
        .summary = "Starts or stops an actor's yaw sway; rate 0 stops it.",
        .source = "ScriptActorCommands.cpp ScriptSetActorYawOscillationOpcode"},
    EventOpcodeSpec{
        .code = 0x5E,
        .name = "wait_for_button_or_timeout",
        .length = 3,
        .arguments = kWaitForButtonOrTimeoutArguments,
        .reserved = {},
        .summary = "Waits up to a frame count for one of the given buttons to "
                   "be held; clears the held buttons when it advances.",
        .source = "ScriptControl.cpp ScriptWaitForButtonOrTimeout"},
    EventOpcodeSpec{
        .code = 0x5F,
        .name = "configure_easing_curve",
        .length = 2,
        .arguments = kConfigureEasingCurveArguments,
        .reserved = {},
        .summary = "Defines custom easing curve 0-3 (used by easing modes 4-7) "
                   "from a family and a signed power.",
        .source = "ScriptControl.cpp ScriptConfigureEasingCurve"},
    EventOpcodeSpec{
        .code = 0x60,
        .name = "set_moving_platform_visibility",
        .length = 3,
        .arguments = kSetMovingPlatformVisibilityArguments,
        .reserved = {},
        .summary = "Sets a moving platform's (gimmick's) visibility.",
        .source = "ScriptRoomCommands.cpp ScriptSetGimmickVisibility"},
    EventOpcodeSpec{
        .code = 0x61,
        .name = "override_depth_cue_distance",
        .length = 3,
        .arguments = kOverrideDepthCueDistanceArguments,
        .reserved = kOverrideDepthCueDistanceReserved,
        .summary = "Enables or disables the script backdrop; when enabling it "
                   "also sets the room texture LOD depth.",
        .source = "ScriptRoomCommands.cpp ScriptOverrideDepthCueDistance"},
    EventOpcodeSpec{
        .code = 0x62,
        .name = "set_room_lighting_mode",
        .length = 2,
        .arguments = kSetRoomLightingModeArguments,
        .reserved = {},
        .summary = "Sets the room geometry draw mode.",
        .source = "ScriptRoomCommands.cpp ScriptSetRoomLightingMode"},
    EventOpcodeSpec{
        .code = 0x63,
        .name = "clear_ashley_status_effects",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary =
            "Calls PreserveAshleyStatuses for Ashley, i.e. RemoveActorStatuses "
            "with an empty status mask (Battle/StatusLifecycle.cpp:303-306).",
        .source =
            "ScriptActorCommands.cpp ScriptClearAshleyStatusEffectsOpcode"},
    EventOpcodeSpec{.code = 0x64,
                    .name = "show_geometry_group",
                    .length = 2,
                    .arguments = kShowGeometryGroupArguments,
                    .reserved = {},
                    .summary = "Shows a room geometry group.",
                    .source = "ScriptRoomCommands.cpp ScriptShowGeometryGroup"},
    EventOpcodeSpec{.code = 0x65,
                    .name = "hide_geometry_group",
                    .length = 2,
                    .arguments = kHideGeometryGroupArguments,
                    .reserved = {},
                    .summary = "Hides a room geometry group.",
                    .source = "ScriptRoomCommands.cpp ScriptHideGeometryGroup"},
    EventOpcodeSpec{
        .code = 0x66,
        .name = "swap_geometry_group_flags",
        .length = 3,
        .arguments = kSwapGeometryGroupFlagsArguments,
        .reserved = {},
        .summary = "Swaps the flags of two room geometry groups.",
        .source = "ScriptRoomCommands.cpp ScriptSwapGeometryGroupFlags"},
    EventOpcodeSpec{
        .code = 0x67,
        .name = "set_collision_tile_blocked",
        .length = 5,
        .arguments = kSetCollisionTileBlockedArguments,
        .reserved = {},
        .summary = "Sets whether a collision tile cell is blocked.",
        .source = "ScriptRoomCommands.cpp ScriptSetCollisionTileMode"},
    EventOpcodeSpec{
        .code = 0x68,
        .name = "change_room",
        .length = 10,
        .arguments = kChangeRoomArguments,
        .reserved = kChangeRoomReserved,
        .summary = "Starts a scripted room (zone 0) or zone transition to the "
                   "given entry tile and holds until arrival; the options "
                   "choose the entry step, walk-in, zone music switch and "
                   "whether the event keeps running.",
        .source = "EventSceneTransition.cpp ScriptChangeRoomOpcode"},
    EventOpcodeSpec{
        .code = 0x69,
        .name = "fade_out_and_wait",
        .length = 4,
        .arguments = kFadeOutAndWaitArguments,
        .reserved = {},
        .summary = "Starts a screen fade-out when no transition runs and holds "
                   "until the screen is covered (phase 5).",
        .source = "ScriptScreenCommands.cpp ScriptFadeOutAndWait"},
    EventOpcodeSpec{.code = 0x6A,
                    .name = "fade_in",
                    .length = 4,
                    .arguments = kFadeInArguments,
                    .reserved = {},
                    .summary = "Starts a screen fade-in and advances.",
                    .source = "ScriptScreenCommands.cpp ScriptFadeIn"},
    EventOpcodeSpec{.code = 0x6B,
                    .name = "set_wipe_angle",
                    .length = 2,
                    .arguments = kSetWipeAngleArguments,
                    .reserved = {},
                    .summary = "Sets the screen transition wipe angle.",
                    .source = "ScriptScreenCommands.cpp ScriptSetWipeAngle"},
    EventOpcodeSpec{
        .code = 0x6C,
        .name = "configure_screen_transition",
        .length = 4,
        .arguments = kConfigureScreenTransitionArguments,
        .reserved = {},
        .summary = "Configures the screen transition effect, speed and wipe "
                   "angle without starting it.",
        .source = "ScriptScreenCommands.cpp ScriptConfigureScreenTransition"},
    EventOpcodeSpec{
        .code = 0x6D,
        .name = "set_room_display_flags",
        .length = 2,
        .arguments = kSetRoomDisplayFlagsArguments,
        .reserved = kSetRoomDisplayFlagsReserved,
        .summary =
            "Switches the display, the primary room geometry and all actor "
            "models on or off; switch values 2-3 leave a system unchanged.",
        .source = "ScriptScreenCommands.cpp ScriptSetRoomDisplayFlags"},
    EventOpcodeSpec{
        .code = 0x6E,
        .name = "wait_for_screen_transition",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds while a screen transition runs.",
        .source = "ScriptScreenCommands.cpp ScriptWaitForScreenTransition"},
    EventOpcodeSpec{
        .code = 0x6F,
        .name = "run_palette_hook",
        .length = 2,
        .arguments = kRunPaletteHookArguments,
        .reserved = {},
        .summary = "Runs one of two palette hooks chosen by whether the "
                   "operand is nonzero.",
        .source = "ScriptScreenCommands.cpp ScriptTogglePaletteHook"},
    EventOpcodeSpec{
        .code = 0x70,
        .name = "transform_palettes",
        .length = 8,
        .arguments = kTransformPalettesArguments,
        .reserved = kTransformPalettesReserved,
        .summary = "Applies a colour transform with RGB offsets over a "
                   "duration to the selected actors' palettes, the scene "
                   "palettes or the background palette.",
        .source = "ScriptScreenCommands.cpp ScriptTransformPalettes"},
    EventOpcodeSpec{
        .code = 0x71,
        .name = "start_actor_appearance_transition",
        .length = 4,
        .arguments = kStartActorAppearanceTransitionArguments,
        .reserved = {},
        .summary =
            "Starts an actor appearance transition (black, delay or white).",
        .source = "ScriptActorCommands.cpp ScriptSetActorRenderModeOpcode"},
    EventOpcodeSpec{
        .code = 0x72,
        .name = "set_ashley_battle_mode",
        .length = 3,
        .arguments = kSetAshleyBattleModeArguments,
        .reserved = {},
        .summary = "Sets Ashley's battle mode (weapon drawn or sheathed) and, "
                   "unless skipping or transition is 0, plays the draw/sheathe "
                   "animation and sound and holds until it finishes.",
        .source = "WeaponModeLive.cpp ScriptSetAshleyBattleModeOpcode"},
    EventOpcodeSpec{
        .code = 0x73,
        .name = "set_room_background_visible",
        .length = 2,
        .arguments = kSetRoomBackgroundVisibleArguments,
        .reserved = {},
        .summary = "Stores the tiled background's enabled flag.",
        .source = "ScriptRoomCommands.cpp ScriptSetRoomBackgroundVisible"},
    EventOpcodeSpec{
        .code = 0x74,
        .name = "load_room_background",
        .length = 2,
        .arguments = kLoadRoomBackgroundArguments,
        .reserved = {},
        .summary = "Queues the tiled background load to a texture page.",
        .source = "ScriptRoomCommands.cpp ScriptLoadRoomBackground"},
    EventOpcodeSpec{
        .code = 0x75,
        .name = "wait_for_room_background",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds until the tiled background load finishes.",
        .source = "ScriptRoomCommands.cpp ScriptWaitForRoomBackground"},
    EventOpcodeSpec{
        .code = 0x76,
        .name = "free_room_background",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Releases the tiled background; advances with a yield while "
                   "a skip runs.",
        .source = "ScriptRoomCommands.cpp ScriptFreeRoomBackground"},
    EventOpcodeSpec{
        .code = 0x77,
        .name = "set_environment_particles",
        .length = 5,
        .arguments = kSetEnvironmentParticlesArguments,
        .reserved = {},
        .summary = "Selects the room weather and sets (frames 0) or tweens its "
                   "intensity, wind direction and wind strength.",
        .source = "ScriptRoomCommands.cpp ScriptSetEnvironmentParticles"},
    EventOpcodeSpec{
        .code = 0x78,
        .name = "set_particle_variation_enabled",
        .length = 2,
        .arguments = kSetParticleVariationEnabledArguments,
        .reserved = {},
        .summary =
            "Sets the weather variation enabled flag to the operand XOR 1.",
        .source = "ScriptRoomCommands.cpp ScriptSetParticleVariationEnabled"},
    EventOpcodeSpec{
        .code = 0x79,
        .name = "control_room_animation",
        .length = 3,
        .arguments = kControlRoomAnimationArguments,
        .reserved = {},
        .summary = "Starts a room effect (finishing a door rotation first "
                   "while skipping) or toggles its updates.",
        .source = "ScriptRoomCommands.cpp ScriptControlRoomAnimation"},
    EventOpcodeSpec{
        .code = 0x7A,
        .name = "mute_environment_sound",
        .length = 2,
        .arguments = kMuteEnvironmentSoundArguments,
        .reserved = {},
        .summary = "Mutes the room's ambient weather sound, saving it, or "
                   "restores the saved sound.",
        .source = "ScriptRoomCommands.cpp ScriptMuteEnvironmentSound"},
    EventOpcodeSpec{
        .code = 0x7B,
        .name = "set_background_offset",
        .length = 5,
        .arguments = kSetBackgroundOffsetArguments,
        .reserved = {},
        .summary = "Sets the room background offset.",
        .source = "ScriptRoomCommands.cpp ScriptSetBackgroundOffset"},
    EventOpcodeSpec{
        .code = 0x7C,
        .name = "set_first_person_view_disabled",
        .length = 2,
        .arguments = kSetFirstPersonViewDisabledArguments,
        .reserved = {},
        .summary = "Disables (nonzero) or enables the first-person view.",
        .source = "ScriptRoomCommands.cpp ScriptSetFirstPersonView"},
    EventOpcodeSpec{
        .code = 0x7D,
        .name = "adjust_geometry_depth_bias",
        .length = 3,
        .arguments = kAdjustGeometryDepthBiasArguments,
        .reserved = {},
        .summary = "Adds a signed depth bias to a room geometry group.",
        .source = "ScriptRoomCommands.cpp ScriptAdjustGeometryDepthBias"},
    EventOpcodeSpec{
        .code = 0x7E,
        .name = "set_background_parallax",
        .length = 4,
        .arguments = kSetBackgroundParallaxArguments,
        .reserved = kSetBackgroundParallaxReserved,
        .summary = "Sets the background parallax scale on both axes.",
        .source = "ScriptRoomCommands.cpp ScriptSetBackgroundParallax"},
    EventOpcodeSpec{
        .code = 0x80,
        .name = "play_sound",
        .length = 5,
        .arguments = kPlaySoundArguments,
        .reserved = {},
        .summary = "Plays a sound on a script channel group, recording "
                   "suspended ambient sound when source 2 is used.",
        .source = "ScriptAudioCommands.cpp ScriptPlaySoundCommandOpcode"},
    EventOpcodeSpec{
        .code = 0x81,
        .name = "play_actor_sound",
        .length = 4,
        .arguments = kPlayActorSoundArguments,
        .reserved = {},
        .summary = "Plays an actor-positioned script sound using a resolved "
                   "actor reference.",
        .source = "ScriptAudioCommands.cpp CommandPlayActorSfxOpcode"},
    EventOpcodeSpec{
        .code = 0x82,
        .name = "slide_sound_volume",
        .length = 5,
        .arguments = kSlideSoundVolumeArguments,
        .reserved = {},
        .summary =
            "Fades a selected sound effect's volume on a script channel group.",
        .source = "ScriptAudioCommands.cpp CommandSlideSfxVolumeOpcode"},
    EventOpcodeSpec{
        .code = 0x83,
        .name = "stop_all_sounds",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Stops all sound effects.",
        .source = "ScriptAudioCommands.cpp CommandStopAllSfxOpcode"},
    EventOpcodeSpec{
        .code = 0x84,
        .name = "stop_sound",
        .length = 3,
        .arguments = kStopSoundArguments,
        .reserved = {},
        .summary = "Stops a sound effect on the selected script channel group.",
        .source = "ScriptAudioCommands.cpp CommandStopSfxOpcode"},
    EventOpcodeSpec{
        .code = 0x85,
        .name = "load_sound_bank",
        .length = 3,
        .arguments = kLoadSoundBankArguments,
        .reserved = {},
        .summary = "Loads a sound bank into the supplied sound-bank slot.",
        .source = "ScriptAudioCommands.cpp CommandLoadSfxSlotOpcode"},
    EventOpcodeSpec{
        .code = 0x86,
        .name = "wait_for_sound_bank_load",
        .length = 2,
        .arguments = kWaitForSoundBankLoadArguments,
        .reserved = {},
        .summary = "Holds while the selected sound-bank slot reports a nonzero "
                   "load result.",
        .source = "ScriptAudioCommands.cpp CommandWaitSfxSlotReleaseOpcode"},
    EventOpcodeSpec{.code = 0x87,
                    .name = "free_sound_bank",
                    .length = 2,
                    .arguments = kFreeSoundBankArguments,
                    .reserved = {},
                    .summary = "Frees the selected sound bank and additionally "
                               "yields during a cutscene skip.",
                    .source = "ScriptAudioCommands.cpp CommandFreeSfxOpcode"},
    EventOpcodeSpec{
        .code = 0x88,
        .name = "select_sound_bank",
        .length = 2,
        .arguments = kSelectSoundBankArguments,
        .reserved = {},
        .summary = "Selects the current sound-bank slot.",
        .source = "ScriptAudioCommands.cpp CommandSelectSfxBankOpcode"},
    EventOpcodeSpec{
        .code = 0x89,
        .name = "load_zone_event_music",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Loads the current zone's sound-file music into event music "
                   "slot 3 and loads its wave bank.",
        .source = "ScriptAudioCommands.cpp CommandLoadEventMusicOpcode"},
    EventOpcodeSpec{
        .code = 0x8F,
        .name = "crossfade_music",
        .length = 5,
        .arguments = kCrossfadeMusicArguments,
        .reserved = {},
        .summary = "Fades the current music slot to silence and crossfades a "
                   "newly selected slot to the supplied volume.",
        .source = "ScriptAudioCommands.cpp CommandCrossfadeMusicOpcode"},
    EventOpcodeSpec{
        .code = 0x90,
        .name = "load_music_slot",
        .length = 3,
        .arguments = kLoadMusicSlotArguments,
        .reserved = {},
        .summary = "Loads a music id into the supplied music slot.",
        .source = "ScriptAudioCommands.cpp CommandLoadMusicSlotOpcode"},
    EventOpcodeSpec{.code = 0x91,
                    .name = "free_music_slot",
                    .length = 2,
                    .arguments = kFreeMusicSlotArguments,
                    .reserved = {},
                    .summary = "Frees the selected music slot and additionally "
                               "yields during a cutscene skip.",
                    .source = "ScriptAudioCommands.cpp CommandFreeMusicOpcode"},
    EventOpcodeSpec{.code = 0x92,
                    .name = "play_music",
                    .length = 4,
                    .arguments = kPlayMusicArguments,
                    .reserved = {},
                    .summary = "Selects a music slot and plays it with the "
                               "supplied volume and fade duration.",
                    .source = "ScriptAudioCommands.cpp CommandPlayMusicOpcode"},
    EventOpcodeSpec{
        .code = 0x93,
        .name = "slide_music_volume",
        .length = 3,
        .arguments = kSlideMusicVolumeArguments,
        .reserved = {},
        .summary = "Fades the current music slot to the supplied volume.",
        .source = "ScriptAudioCommands.cpp CommandSlideMusicVolumeOpcode"},
    EventOpcodeSpec{
        .code = 0x94,
        .name = "slide_music_tempo",
        .length = 3,
        .arguments = kSlideMusicTempoArguments,
        .reserved = {},
        .summary = "Fades the current music slot's tempo scale to a signed "
                   "byte target.",
        .source = "ScriptAudioCommands.cpp CommandSlideMusicTempoOpcode"},
    EventOpcodeSpec{
        .code = 0x95,
        .name = "slide_music_pitch",
        .length = 3,
        .arguments = kSlideMusicPitchArguments,
        .reserved = {},
        .summary = "Fades the current music slot's pitch scale to a signed "
                   "byte target.",
        .source = "ScriptAudioCommands.cpp CommandSlideMusicPitchOpcode"},
    EventOpcodeSpec{.code = 0x96,
                    .name = "stop_music",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary = "Stops the host's current music slot.",
                    .source = "ScriptAudioCommands.cpp CommandStopMusicOpcode"},
    EventOpcodeSpec{
        .code = 0x97,
        .name = "wait_for_music_silence",
        .length = 2,
        .arguments = kWaitForMusicSilenceArguments,
        .reserved = {},
        .summary = "Holds while a queried music slot is audible, then stops "
                   "the slot once its volume reaches zero.",
        .source = "ScriptAudioCommands.cpp CommandWaitMusicSlotOpcode"},
    EventOpcodeSpec{
        .code = 0x98,
        .name = "save_music_state",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Saves the current music playback state.",
        .source = "ScriptAudioCommands.cpp CommandPushMusicStateOpcode"},
    EventOpcodeSpec{
        .code = 0x99,
        .name = "wait_for_music_load",
        .length = 2,
        .arguments = kWaitForMusicLoadArguments,
        .reserved = {},
        .summary = "Holds while the selected music slot's load poll returns "
                   "exactly one.",
        .source = "ScriptAudioCommands.cpp CommandWaitMusicSlotLoadOpcode"},
    EventOpcodeSpec{
        .code = 0x9A,
        .name = "wait_for_music_beat",
        .length = 3,
        .arguments = kWaitForMusicBeatArguments,
        .reserved = {},
        .summary = "Holds until the music's whole-beat position reaches the "
                   "signed halfword target.",
        .source = "ScriptAudioCommands.cpp CommandWaitMusicTimerOpcode"},
    EventOpcodeSpec{
        .code = 0x9B,
        .name = "slide_sound_pitch",
        .length = 5,
        .arguments = kSlideSoundPitchArguments,
        .reserved = {},
        .summary = "Fades the selected sound effect's pitch scale to a signed "
                   "byte target.",
        .source = "ScriptAudioCommands.cpp CommandSlideSfxPitchOpcode"},
    EventOpcodeSpec{
        .code = 0x9C,
        .name = "slide_sound_pan",
        .length = 5,
        .arguments = kSlideSoundPanArguments,
        .reserved = {},
        .summary =
            "Fades the selected sound effect's pan to an unsigned byte target.",
        .source = "ScriptAudioCommands.cpp CommandSlideSfxPanOpcode"},
    EventOpcodeSpec{
        .code = 0x9D,
        .name = "load_wave_bank",
        .length = 2,
        .arguments = kLoadWaveBankArguments,
        .reserved = {},
        .summary = "Loads the mapped wave bank selected by the operand byte.",
        .source = "ScriptAudioCommands.cpp CommandLoadSoundFileOpcode"},
    EventOpcodeSpec{
        .code = 0x9E,
        .name = "wait_for_wave_bank_load",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary =
            "Holds while updating the wave-bank load returns exactly one.",
        .source = "ScriptAudioCommands.cpp CommandWaitSoundQueueOpcode"},
    EventOpcodeSpec{
        .code = 0x9F,
        .name = "resume_music_slot",
        .length = 2,
        .arguments = kResumeMusicSlotArguments,
        .reserved = {},
        .summary = "Selects and resumes the encoded music slot.",
        .source = "ScriptAudioCommands.cpp CommandResumeMusicSlotOpcode"},
    EventOpcodeSpec{
        .code = 0xA0,
        .name = "play_actor_effect",
        .length = 5,
        .arguments = kPlayActorEffectArguments,
        .reserved = {},
        .summary = "Starts a scripted effect on a resolved actor, holding when "
                   "the named actor is unavailable.",
        .source = "ScriptEffectCommands.cpp CommandPlayActorEffectOpcode"},
    EventOpcodeSpec{
        .code = 0xA1,
        .name = "advance_effect_stage",
        .length = 2,
        .arguments = kAdvanceEffectStageArguments,
        .reserved = {},
        .summary = "Releases the selected effect trigger and clears primary "
                   "effects additionally during a skip.",
        .source = "ScriptEffectCommands.cpp CommandAdvanceEffectStageOpcode"},
    EventOpcodeSpec{
        .code = 0xA2,
        .name = "wait_for_effect_state",
        .length = 2,
        .arguments = kWaitForEffectStateArguments,
        .reserved = {},
        .summary = "Holds until scripted effect playback equals the requested "
                   "state, clearing primary effects first for settled-state "
                   "waits during a skip.",
        .source = "ScriptEffectCommands.cpp CommandWaitEffectStateOpcode"},
    EventOpcodeSpec{
        .code = 0xA3,
        .name = "yield_effect_release",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Advances normally and additionally yields the frame during "
                   "a cutscene skip.",
        .source = "ScriptEffectCommands.cpp CommandYieldEffectReleaseOpcode"},
    EventOpcodeSpec{
        .code = 0xA4,
        .name = "wait_for_effect_continuation",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds until the effect trigger reports ready.",
        .source =
            "ScriptEffectCommands.cpp CommandWaitEffectContinuationOpcode"},
    EventOpcodeSpec{
        .code = 0xA5,
        .name = "wait_for_effect_release",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Clears primary effects once, then holds until playback "
                   "reaches idle or finished.",
        .source = "ScriptEffectCommands.cpp CommandWaitEffectReleaseOpcode"},
    EventOpcodeSpec{
        .code = 0xA6,
        .name = "mark_effect_stage_ready",
        .length = 2,
        .arguments = kMarkEffectStageReadyArguments,
        .reserved = {},
        .summary = "Requeues the selected effect track.",
        .source = "ScriptEffectCommands.cpp CommandMarkEffectStageReadyOpcode"},
    EventOpcodeSpec{
        .code = 0xA8,
        .name = "set_music_jump_threshold",
        .length = 2,
        .arguments = kSetMusicJumpThresholdArguments,
        .reserved = {},
        .summary = "Sets the music jump threshold from an unsigned byte.",
        .source = "ScriptAudioCommands.cpp CommandSetMusicJumpThresholdOpcode"},
    EventOpcodeSpec{
        .code = 0xA9,
        .name = "play_vibration_pattern",
        .length = 2,
        .arguments = kPlayVibrationPatternArguments,
        .reserved = {},
        .summary =
            "Stops vibration for selector 255 or starts an event-program "
            "vibration pattern with optional buffered mode.",
        .source = "ScriptEffectCommands.cpp CommandPlayVibrationPatternOpcode"},
    EventOpcodeSpec{
        .code = 0xAA,
        .name = "set_actor_trail",
        .length = 5,
        .arguments = kSetActorTrailArguments,
        .reserved = {},
        .summary = "Starts a weapon trail on the selected actor bone or fades "
                   "weapon trails when disabled.",
        .source = "ScriptEffectCommands.cpp CommandSetActorTrailOpcode"},
    EventOpcodeSpec{
        .code = 0xB1,
        .name = "mark_entered_door",
        .length = 2,
        .arguments = kMarkEnteredDoorArguments,
        .reserved = {},
        .summary = "Marks the supplied entrance door on the scene map.",
        .source = "ScriptActorCommands.cpp CommandSetEnteredDoorOpcode"},
    EventOpcodeSpec{
        .code = 0xB2,
        .name = "store_actor_range_and_bearing",
        .length = 8,
        .arguments = kStoreActorRangeAndBearingArguments,
        .reserved = {},
        .summary = "Writes scaled planar actor distance and a 256-unit bearing "
                   "into two consecutive script flags.",
        .source =
            "ScriptActorCommands.cpp CommandStoreActorRangeBearingOpcode"},
    EventOpcodeSpec{
        .code = 0xB3,
        .name = "set_actor_activity",
        .length = 4,
        .arguments = kSetActorActivityArguments,
        .reserved = {},
        .summary = "Enables or disables logic on every selected actor.",
        .source = "ScriptActorCommands.cpp CommandSetActorActivityOpcode"},
    EventOpcodeSpec{
        .code = 0xB4,
        .name = "award_misc_loot",
        .length = 7,
        .arguments = kAwardMiscLootArguments,
        .reserved = {},
        .summary = "Presents two item/count loot offers and holds until the "
                   "reward sequence finishes.",
        .source = "ScriptActorCommands.cpp CommandAwardMiscLootOpcode"},
    EventOpcodeSpec{
        .code = 0xB5,
        .name = "consume_misc_item",
        .length = 3,
        .arguments = kConsumeMiscItemArguments,
        .reserved = {},
        .summary = "Consumes the signed-halfword miscellaneous item id.",
        .source = "ScriptActorCommands.cpp CommandConsumeMiscItemOpcode"},
    EventOpcodeSpec{
        .code = 0xB6,
        .name = "store_actor_distance",
        .length = 7,
        .arguments = kStoreActorDistanceArguments,
        .reserved = {},
        .summary = "Stores planar actor distance divided by 128 and masked to "
                   "one byte in a script flag.",
        .source = "ScriptActorCommands.cpp CommandStoreActorDistanceOpcode"},
    EventOpcodeSpec{
        .code = 0xB7,
        .name = "run_special_operation",
        .length = 6,
        .arguments = kRunSpecialOperationArguments,
        .reserved = kRunSpecialOperationReserved,
        .summary = "Dispatches an operation-specific world, timer, camera or "
                   "control-flow action using a selector and argument byte.",
        .source = "ScriptControl.cpp CommandSpecialOperation"},
    EventOpcodeSpec{
        .code = 0xB8,
        .name = "wait_screen_effects_load",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Holds the script while the screen-effect overlay reports "
                   "that it is loading.",
        .source = "ScriptEffectCommands.cpp CommandWaitScreenEffectLoadOpcode"},
    EventOpcodeSpec{
        .code = 0xB9,
        .name = "set_captured_screen_depth",
        .length = 3,
        .arguments = kSetCapturedScreenDepthArguments,
        .reserved = {},
        .summary = "Sets the captured-frame effect ordering-table depth.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xBA,
        .name = "select_previous_captured_frame",
        .length = 2,
        .arguments = kSelectPreviousCapturedFrameArguments,
        .reserved = {},
        .summary = "Stores whether the framebuffer effect samples the previous "
                   "frame rather than the current buffer.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xBB,
        .name = "set_screen_feedback_layer",
        .length = 3,
        .arguments = kSetScreenFeedbackLayerArguments,
        .reserved = {},
        .summary =
            "Sets the screen-distortion feedback ordering layer, enabling or "
            "disabling feedback according to whether the layer is nonzero.",
        .source = "ScriptEffectCommands.cpp CommandSetScreenDistortionOpcode"},
    EventOpcodeSpec{
        .code = 0xBC,
        .name = "acquire_screen_effects",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Acquires the live screen-effects overlay controller.",
        .source = "ScriptEffectCommands.cpp CommandLoadScreenEffectsOpcode"},
    EventOpcodeSpec{
        .code = 0xBD,
        .name = "ignore_reserved_screen_effect",
        .length = 2,
        .arguments = {},
        .reserved = kIgnoreReservedScreenEffectReserved,
        .summary = "Checks that the two-byte instruction fits and otherwise "
                   "performs no screen operation.",
        .source = "ScriptEffectCommands.cpp CommandReservedScreenEffectOpcode"},
    EventOpcodeSpec{
        .code = 0xBE,
        .name = "release_screen_effects",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Releases the screen-effects overlay and advances, "
                   "additionally yielding the frame during a cutscene skip.",
        .source = "ScriptEffectCommands.cpp CommandFreeScreenEffectsOpcode"},
    EventOpcodeSpec{
        .code = 0xBF,
        .name = "configure_screen_feedback_capture",
        .length = 3,
        .arguments = kConfigureScreenFeedbackCaptureArguments,
        .reserved = {},
        .summary = "Resets captured-screen rendering for zero mode or enables "
                   "tinted previous-frame capture at the supplied ordering "
                   "depth for nonzero mode.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xC0,
        .name = "set_camera_target_destination",
        .length = 7,
        .arguments = kSetCameraTargetDestinationArguments,
        .reserved = {},
        .summary =
            "Stores the camera target track destination from three signed "
            "whole-unit coordinates without immediately moving the track.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC1,
        .name = "apply_camera_target_destination",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Stops the camera target track and jumps it to its stored "
                   "destination, updating the other track partner position.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC2,
        .name = "move_camera_target_linear",
        .length = 3,
        .arguments = kMoveCameraTargetLinearArguments,
        .reserved = {},
        .summary = "Starts an eased straight-line move of the camera target "
                   "from its current point to its stored destination.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC3,
        .name = "move_camera_target_partner_radius",
        .length = 3,
        .arguments = kMoveCameraTargetPartnerRadiusArguments,
        .reserved = {},
        .summary = "Starts an eased camera target move whose direction follows "
                   "the linear path while distance from the paired camera "
                   "position is interpolated separately.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{.code = 0xC4,
                    .name = "orbit_camera_target_to_destination",
                    .length = 4,
                    .arguments = kOrbitCameraTargetToDestinationArguments,
                    .reserved = {},
                    .summary = "Orbits the camera target around the paired "
                               "position toward the stored destination, with "
                               "separate angle, radius and height easing.",
                    .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC5,
        .name = "orbit_camera_target_by_turn",
        .length = 9,
        .arguments = kOrbitCameraTargetByTurnArguments,
        .reserved = kOrbitCameraTargetByTurnReserved,
        .summary = "Orbits the camera target around the paired position by an "
                   "explicit signed turn while scaling radius and moving to a "
                   "supplied track height.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC7,
        .name = "set_camera_target_bone_destination",
        .length = 10,
        .arguments = kSetCameraTargetBoneDestinationArguments,
        .reserved = {},
        .summary =
            "Stores the camera target destination as a tagged actor bone plus "
            "a signed vector offset, adjusted for the active camera origin.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC8,
        .name = "follow_actor_bone_camera_target",
        .length = 11,
        .arguments = kFollowActorBoneCameraTargetArguments,
        .reserved = {},
        .summary =
            "Starts a camera target track that queries the selected actor bone "
            "each frame and adds a fixed signed vector offset.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xC9,
        .name = "follow_camera_position_with_target_offset",
        .length = 2,
        .arguments = kFollowCameraPositionWithTargetOffsetArguments,
        .reserved = {},
        .summary =
            "Moves the camera target with the paired position while preserving "
            "their current displacement for the supplied duration.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xCA,
        .name = "set_camera_target_facing_bone_destination",
        .length = 10,
        .arguments = kSetCameraTargetFacingBoneDestinationArguments,
        .reserved = {},
        .summary = "Stores the camera target destination as a tagged actor "
                   "bone plus an offset yaw-rotated by the actor facing, "
                   "adjusted for the active camera origin.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xCB,
        .name = "glide_camera_target_over_terrain",
        .length = 3,
        .arguments = kGlideCameraTargetOverTerrainArguments,
        .reserved = kGlideCameraTargetOverTerrainReserved,
        .summary = "Starts a ground-clearance-constrained camera target glide "
                   "toward its stored destination using a speed derived from "
                   "the supplied duration.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD0,
        .name = "set_camera_position_destination",
        .length = 7,
        .arguments = kSetCameraPositionDestinationArguments,
        .reserved = {},
        .summary =
            "Stores the camera position track destination from three signed "
            "whole-unit coordinates without immediately moving the track.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD1,
        .name = "apply_camera_position_destination",
        .length = 1,
        .arguments = {},
        .reserved = {},
        .summary = "Stops the camera position track and jumps it to its stored "
                   "destination, updating the other track partner position.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD2,
        .name = "move_camera_position_linear",
        .length = 3,
        .arguments = kMoveCameraPositionLinearArguments,
        .reserved = {},
        .summary = "Starts an eased straight-line move of the camera position "
                   "from its current point to its stored destination.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD3,
        .name = "move_camera_position_partner_radius",
        .length = 3,
        .arguments = kMoveCameraPositionPartnerRadiusArguments,
        .reserved = {},
        .summary = "Starts an eased camera position move whose direction "
                   "follows the linear path while distance from the paired "
                   "camera target is interpolated separately.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{.code = 0xD4,
                    .name = "orbit_camera_position_to_destination",
                    .length = 4,
                    .arguments = kOrbitCameraPositionToDestinationArguments,
                    .reserved = {},
                    .summary = "Orbits the camera position around the paired "
                               "target toward the stored destination, with "
                               "separate angle, radius and height easing.",
                    .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD5,
        .name = "orbit_camera_position_by_turn",
        .length = 9,
        .arguments = kOrbitCameraPositionByTurnArguments,
        .reserved = kOrbitCameraPositionByTurnReserved,
        .summary = "Orbits the camera position around the paired target by an "
                   "explicit signed turn while scaling radius and moving to a "
                   "supplied track height.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{.code = 0xD7,
                    .name = "set_camera_position_bone_destination",
                    .length = 10,
                    .arguments = kSetCameraPositionBoneDestinationArguments,
                    .reserved = {},
                    .summary = "Stores the camera position destination as a "
                               "tagged actor bone plus a signed vector offset, "
                               "adjusted for the active camera origin.",
                    .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD8,
        .name = "follow_actor_bone_camera_position",
        .length = 11,
        .arguments = kFollowActorBoneCameraPositionArguments,
        .reserved = {},
        .summary =
            "Starts a camera position track that queries the selected actor "
            "bone each frame and adds a fixed signed vector offset.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xD9,
        .name = "follow_camera_target_with_position_offset",
        .length = 2,
        .arguments = kFollowCameraTargetWithPositionOffsetArguments,
        .reserved = {},
        .summary =
            "Moves the camera position with the paired target while preserving "
            "their current displacement for the supplied duration.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xDA,
        .name = "set_camera_position_facing_bone_destination",
        .length = 10,
        .arguments = kSetCameraPositionFacingBoneDestinationArguments,
        .reserved = {},
        .summary = "Stores the camera position destination as a tagged actor "
                   "bone plus an offset yaw-rotated by the actor facing, "
                   "adjusted for the active camera origin.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xDB,
        .name = "glide_camera_position_over_terrain",
        .length = 3,
        .arguments = kGlideCameraPositionOverTerrainArguments,
        .reserved = kGlideCameraPositionOverTerrainReserved,
        .summary = "Starts a ground-clearance-constrained camera position "
                   "glide toward its stored destination using a speed derived "
                   "from the supplied duration.",
        .source = "EventCameraTrack.cpp CommandCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xDE,
        .name = "stop_camera_motion",
        .length = 2,
        .arguments = {},
        .reserved = kStopCameraMotionReserved,
        .summary = "Stops both event-camera motion tracks and clears both "
                   "follow requests and follow-active flags.",
        .source = "EventCameraControl.cpp CommandStopCameraMotionOpcode"},
    EventOpcodeSpec{
        .code = 0xDF,
        .name = "set_camera_track_following",
        .length = 2,
        .arguments = kSetCameraTrackFollowingArguments,
        .reserved = kSetCameraTrackFollowingReserved,
        .summary = "Sets the look-at and eye track follow requests "
                   "independently and clears their current following flags.",
        .source = "EventCameraControl.cpp CommandSetCameraFollowingOpcode"},
    EventOpcodeSpec{
        .code = 0xE0,
        .name = "wait_camera_tracks",
        .length = 2,
        .arguments = kWaitCameraTracksArguments,
        .reserved = {},
        .summary = "Holds until every requested camera completion bit is "
                   "present in the current idle mask.",
        .source = "EventCameraFrame.cpp CommandWaitCameraTracksOpcode"},
    EventOpcodeSpec{
        .code = 0xE1,
        .name = "set_screen_capture_enabled",
        .length = 2,
        .arguments = kSetScreenCaptureEnabledArguments,
        .reserved = {},
        .summary = "Enables or disables the captured-frame screen effect.",
        .source = "EventScreenTweens.cpp CommandSetScreenCaptureOpcode"},
    EventOpcodeSpec{
        .code = 0xE2,
        .name = "tween_camera_roll",
        .length = 6,
        .arguments = kTweenCameraRollArguments,
        .reserved = kTweenCameraRollReserved,
        .summary = "Sets or eases the camera roll toward the signed target "
                   "angle with selectable turn direction.",
        .source = "EventScreenTweens.cpp CommandTweenCameraRollOpcode"},
    EventOpcodeSpec{
        .code = 0xE3,
        .name = "tween_captured_screen_roll",
        .length = 6,
        .arguments = kTweenCapturedScreenRollArguments,
        .reserved = kTweenCapturedScreenRollReserved,
        .summary = "Sets or eases the captured screen roll toward the signed "
                   "target angle with selectable turn direction.",
        .source = "EventScreenTweens.cpp CommandTweenCameraRollOpcode"},
    EventOpcodeSpec{
        .code = 0xE4,
        .name = "tween_captured_screen_scale",
        .length = 5,
        .arguments = kTweenCapturedScreenScaleArguments,
        .reserved = {},
        .summary = "Sets or eases the captured-screen horizontal and vertical "
                   "scale to independent unsigned targets.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xE5,
        .name = "tween_captured_screen_tint",
        .length = 6,
        .arguments = kTweenCapturedScreenTintArguments,
        .reserved = {},
        .summary = "Sets or eases the captured-screen RGB tint to three "
                   "unsigned channel targets.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xE6,
        .name = "tween_captured_screen_offset",
        .length = 5,
        .arguments = kTweenCapturedScreenOffsetArguments,
        .reserved = {},
        .summary = "Sets or eases the captured-screen translation to signed "
                   "byte x and y offsets.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xE7,
        .name = "set_captured_screen_blend_mode",
        .length = 2,
        .arguments = kSetCapturedScreenBlendModeArguments,
        .reserved = {},
        .summary = "Stores the captured-frame effect blend mode.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xE8,
        .name = "set_camera_origin_actor",
        .length = 3,
        .arguments = kSetCameraOriginActorArguments,
        .reserved = {},
        .summary =
            "Resolves and selects an actor as the event-camera coordinate "
            "origin, or restores world origin for the world-origin selector.",
        .source = "EventCameraOwnership.cpp CommandSetCameraOriginActorOpcode"},
    EventOpcodeSpec{
        .code = 0xE9,
        .name = "restore_field_camera",
        .length = 3,
        .arguments = kRestoreFieldCameraArguments,
        .reserved = {},
        .summary =
            "Requests a glide back to the field camera with optional facing "
            "and distance overrides, then marks restoration as scripted.",
        .source = "EventCameraControl.cpp CommandRestoreFieldCameraOpcode"},
    EventOpcodeSpec{
        .code = 0xEA,
        .name = "tween_camera_projection_distance",
        .length = 4,
        .arguments = kTweenCameraProjectionDistanceArguments,
        .reserved = {},
        .summary = "Sets or eases the camera projection distance from an "
                   "encoded unsigned target byte.",
        .source = "EventCameraLens.cpp CommandCameraLensOrShakeOpcode"},
    EventOpcodeSpec{
        .code = 0xEB,
        .name = "tween_camera_near_clip",
        .length = 4,
        .arguments = kTweenCameraNearClipArguments,
        .reserved = {},
        .summary = "Sets or eases the camera near clip from an encoded "
                   "unsigned target byte.",
        .source = "EventCameraLens.cpp CommandCameraLensOrShakeOpcode"},
    EventOpcodeSpec{
        .code = 0xEC,
        .name = "tween_camera_far_clip",
        .length = 4,
        .arguments = kTweenCameraFarClipArguments,
        .reserved = {},
        .summary = "Sets or eases the camera far clip from an encoded unsigned "
                   "target byte.",
        .source = "EventCameraLens.cpp CommandCameraLensOrShakeOpcode"},
    EventOpcodeSpec{
        .code = 0xED,
        .name = "tween_radial_screen_warp",
        .length = 5,
        .arguments = kTweenRadialScreenWarpArguments,
        .reserved = {},
        .summary = "Waits for an existing radial-warp tween to finish, then "
                   "sets or starts a new radial scale/growth tween.",
        .source = "EventScreenTweens.cpp CommandScreenTransformOpcode"},
    EventOpcodeSpec{
        .code = 0xEE,
        .name = "reject_unserved_camera_lens_opcode",
        .length = 0,
        .arguments = {},
        .reserved = {},
        .summary = "Reports an invalid unserved camera-lens opcode and stops "
                   "the script thread without changing lens or shake state.",
        .source = "EventCameraLens.cpp CommandCameraLensOrShakeOpcode"},
    EventOpcodeSpec{
        .code = 0xEF,
        .name = "shake_event_camera",
        .length = 6,
        .arguments = kShakeEventCameraArguments,
        .reserved = {},
        .summary = "Starts the first idle event-camera shake oscillator with "
                   "selected tracks and axis factors, or stops both "
                   "oscillators when amplitude is zero.",
        .source = "EventCameraLens.cpp CommandCameraLensOrShakeOpcode"},
    EventOpcodeSpec{.code = 0xF0,
                    .name = "wait_frames",
                    .length = 2,
                    .arguments = kWaitFramesArguments,
                    .reserved = {},
                    .summary = "Holds the thread for a frame count.",
                    .source = "ScriptControl.cpp CommandWaitFrames"},
    EventOpcodeSpec{.code = 0xF1,
                    .name = "set_tick_speed",
                    .length = 2,
                    .arguments = kSetTickSpeedArguments,
                    .reserved = {},
                    .summary = "Sets the script tick speed.",
                    .source = "ScriptControl.cpp CommandSetTickSpeed"},
    EventOpcodeSpec{
        .code = 0xF2,
        .name = "play_menu_select_sfx",
        .length = 5,
        .arguments = {},
        .reserved = kPlayMenuSelectSfxReserved,
        .summary = "Plays the menu select sound effect; its operand bytes are "
                   "ignored.",
        .source = "ScriptAudioCommands.cpp CommandPlayMenuSelectSfxOpcode"},
    EventOpcodeSpec{
        .code = 0xF3,
        .name = "set_scanline_overlay",
        .length = 2,
        .arguments = kSetScanlineOverlayArguments,
        .reserved = {},
        .summary = "Turns the scanline overlay on (nonzero) or off.",
        .source = "ScriptEffectCommands.cpp CommandSetScanlineOverlayOpcode"},
    EventOpcodeSpec{
        .code = 0xF4,
        .name = "wait_for_or_stop_script_thread",
        .length = 2,
        .arguments = kWaitForOrStopScriptThreadArguments,
        .reserved = kWaitForOrStopScriptThreadReserved,
        .summary = "Holds while a script thread runs; with the stop bit it "
                   "clears that thread's cursor and advances.",
        .source = "ScriptControl.cpp CommandWaitScriptContext"},
    EventOpcodeSpec{
        .code = 0xF5,
        .name = "start_script_thread",
        .length = 4,
        .arguments = kStartScriptThreadArguments,
        .reserved = {},
        .summary =
            "Starts a script thread at the next instruction (this instruction "
            "+ 4) and jumps the current thread by the displacement.",
        .source = "ScriptControl.cpp CommandStartScriptContext"},
    EventOpcodeSpec{.code = 0xF6,
                    .name = "stop_script_thread",
                    .length = 2,
                    .arguments = {},
                    .reserved = kStopScriptThreadReserved,
                    .summary = "Stops the running thread (kStop).",
                    .source = "ScriptControl.cpp CommandStopScriptContext"},
    EventOpcodeSpec{
        .code = 0xF7,
        .name = "load_next_event",
        .length = 3,
        .arguments = kLoadNextEventArguments,
        .reserved = {},
        .summary =
            "Queues the load of a chained event file into the chained event "
            "buffer; stops when an event file is busy, a chained event is "
            "already loaded, or the buffer allocation or queueing fails.",
        .source = "ScriptControl.cpp CommandLoadNextEvent"},
    EventOpcodeSpec{.code = 0xFE,
                    .name = "finish_event",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary =
                        "Dismisses all 8 text boxes, holds while any was still "
                        "open, then sets tick speed 2 and finishes the event.",
                    .source = "ScriptControl.cpp CommandFinishEvent"},
    EventOpcodeSpec{.code = 0xFF,
                    .name = "finish_event_ff",
                    .length = 1,
                    .arguments = {},
                    .reserved = {},
                    .summary =
                        "Dismisses all 8 text boxes, holds while any was still "
                        "open, then sets tick speed 2 and finishes the event.",
                    .source = "ScriptControl.cpp CommandFinishEvent"},
};

// Not constexpr: reaching it in a constant evaluation is a compile error.
inline void UnknownEventArgument() {}

}  // namespace event_catalog

// The slot of operation `operation`'s argument `argument` in
// EventInstruction::arguments; a compile error for a name the catalog lacks.
consteval std::size_t EventArgumentSlot(std::string_view operation,
                                        std::string_view argument) {
  for (const EventOpcodeSpec& spec : event_catalog::kOpcodes) {
    if (spec.name != operation) continue;
    for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
      if (spec.arguments[slot].name == argument) return slot;
    }
  }
  event_catalog::UnknownEventArgument();
  return kMaximumEventArguments;
}

// One operation's argument slots, named by argument: `kOp("argument")`.
struct EventOperationSlots {
  std::string_view operation;

  consteval std::size_t operator()(std::string_view argument) const {
    return EventArgumentSlot(operation, argument);
  }
};

}  // namespace VS::Content
