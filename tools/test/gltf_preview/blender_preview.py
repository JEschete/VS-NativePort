"""Blender round trip of a glTF animation preview (#205, #206).

Run inside Blender:

    blender --background --factory-startup --python blender_preview.py -- \
        <preview.glb> <preview.glb.joints.json> <reexport.glb> <report.json> \
        [altered-model-id]

Imports the preview at 30 fps, compares every joint head of every clip with
the native joints sidecar (Combat Lab --export-animation-preview writes it),
then re-exports the scene as GLB with extras for --check-animation-preview.
Given a model id, the re-export's marker names it, as an edit in Blender
would.
"""

import json
import sys

import bpy

FRAMES_PER_SECOND = 30
ARGUMENTS = 5


def arguments():
    if "--" not in sys.argv:
        raise SystemExit("usage: blender ... --python blender_preview.py -- "
                         "<glb> <joints.json> <reexport.glb> <report.json> "
                         "[altered-model-id]")
    values = sys.argv[sys.argv.index("--") + 1:]
    return values + [None] * (ARGUMENTS - len(values))


def gltf_point(blender):
    """Blender's Z-up world point in glTF's Y-up space."""
    return (blender.x, blender.z, -blender.y)


def action_for(name):
    for action in bpy.data.actions:
        if action.name == name or action.name.startswith(name + "_"):
            return action
    return None


def play(armature, action):
    data = armature.animation_data or armature.animation_data_create()
    for track in data.nla_tracks:
        track.mute = True
    data.action = action
    slots = getattr(action, "slots", None)
    if slots:
        data.action_slot = slots[0]


def compare(armature, animation, report):
    action = action_for(animation["name"])
    if action is None:
        report["missing"].append(animation["name"])
        return
    play(armature, action)
    start = action.frame_range[0] - animation["times"][0] * FRAMES_PER_SECOND
    report["start_frames"].add(start)
    worst = report["worst"]
    for frame, (time, matrices) in enumerate(
            zip(animation["times"], animation["frames"], strict=True)):
        bpy.context.scene.frame_set(
            round(start + time * FRAMES_PER_SECOND))
        for name, matrix in zip(report["joints"], matrices, strict=True):
            bone = armature.pose.bones.get(name)
            if bone is None:
                report["missing_bones"].add(name)
                continue
            head = gltf_point(armature.matrix_world @ bone.head)
            error = max(abs(head[axis] - matrix[12 + axis])
                        for axis in range(3))
            if error > worst["error"]:
                worst.update(error=error, animation=animation["name"],
                             frame=frame, joint=name)
        report["frames"] += 1


def main():
    glb, joints_path, reexport, report_path, altered = arguments()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = FRAMES_PER_SECOND
    scene.render.fps_base = 1.0
    bpy.ops.import_scene.gltf(filepath=glb)
    with open(joints_path, encoding="utf-8") as stream:
        joints = json.load(stream)
    armature = next(item for item in scene.objects
                    if item.type == "ARMATURE")
    report = {
        "blender": bpy.app.version_string,
        "actions": sorted(action.name for action in bpy.data.actions),
        "scene_extras": {key: value.to_dict() for key, value in scene.items()
                         if hasattr(value, "to_dict")},
        "joints": joints["joints"],
        "missing": [],
        "missing_bones": set(),
        "start_frames": set(),
        "frames": 0,
        "worst": {"error": 0.0},
    }
    for animation in joints["animations"]:
        compare(armature, animation, report)
    report["missing_bones"] = sorted(report["missing_bones"])
    report["start_frames"] = sorted(report["start_frames"])
    del report["joints"]
    if altered:
        scene["vs"]["model"] = altered
    bpy.ops.export_scene.gltf(filepath=reexport, export_format="GLB",
                              export_extras=True, export_animations=True)
    with open(report_path, "w", encoding="utf-8") as stream:
        json.dump(report, stream, indent=2)
        stream.write("\n")


main()
