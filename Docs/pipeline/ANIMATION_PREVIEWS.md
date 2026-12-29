# 6.2.7 glTF animation previews (#205, #206)

Part of [character models, section 6.2](CHARACTER_MODELS.md#62-character-models-shp--seqesq--etm--gltf-matching-the-sydney-reference).

A preview is a self-contained `.glb` that shows one character model playing every clip of one animation source in
standard glTF tools. It is a derivative for viewing and for checking editor round trips. It is never an authoring
format or a load format. The model stays in its `.gltf` + `.bin` (§6.2), SEQ motion stays in its bank and ESQ motion
stays in its [shared set](SHARED_ANIMATION_SETS.md). The game never reads a preview.

## Export and check

```powershell
build\Release\VS.CombatLab.exe --scripted --export-animation-preview build\gltf-preview\sydney-sword.glb --preview-model model.character.sydney --preview-animation animation.sydney.sword
build\Release\VS.CombatLab.exe --scripted --check-animation-preview edited.glb --preview-model model.character.sydney --preview-animation animation-set.scene-picnic-vision-3
```

- `--preview-model` is a model asset ID, and `--preview-animation` is one of that model's own SEQ banks
  (`animation.<model>.<role>`, e.g. `animation.sydney.sword`), a shared set (`animation-set.<id>`) or an archetype
  whose body is the model (`archetype.<name>`, #200). For a set, the entry is the one production binds to the model;
  a set with no binding for the model is refused. An archetype plays its battle bank, or its common bank when it has
  none, own or named; an archetype with another body or no bank is refused.
- The export writes the preview and a `<glb>.joints.json` sidecar: every joint's world matrix (column-major) at every
  key time, as the native evaluator reads the file. It prints the measured fidelity against production as JSON, with
  the exported and unplayable clips.
- The check rebuilds the reference preview in memory and compares the candidate with it. It prints a JSON report
  and exits 1 when the check fails. The two flags need both `--preview-*` options and refuse a scenario, sequence,
  catalog or door run (`Game/Diagnostics/AnimationPreview.hpp`).

## Contents

- The model's nodes, skin, meshes, materials and images, with the images embedded. The model's VS payload
  (`asset.extras.vs`) is removed and only the buffer views that accessors and images read are kept, so no payload
  bytes travel with the preview.
- One animation per clip, named `clipNN`, with `extras.vs` holding `clip`, `animations` (the animation numbers that
  play it) and `frames`. A clip is sampled once per logical animation frame, at 30 frames per second (tick speed 2),
  through the production pose tracks (`StartNativePoseTracks`/`ApplyNativePoseTracks`).
- `STEP` channels: rotation and scale for every bone, and translation for the root bone (its offset). Rotations are
  the quaternions of the actor Euler matrices (`BuildEulerRotationMatrixQuadrant`).
- A scene marker `scenes[scene].extras.vs`: `schema` `vs.animation-preview`, `schema_version` 1, `model`,
  `animation`, `entry` (shared sets only), `frames_per_second`, `travel` `in place` and, when present,
  `live_only_bones`.

## Fidelity and limits

- Travel is in place: the root moves by its offset, not by the actor's world motion.
- `live_only_bones` lists bones that production poses at run time rather than from keys (pose-locked bones and
  camera-facing tags 7-9). A preview shows them in their keyed pose.
- Production multiplies down each bone chain in truncated Q12. The preview is exact, so a deep bone drifts by about
  0.6 units per level. Model 83's seven-level chain in a 560-unit model measures 4.43 units and 6.8/4096 at worst.
  Frames whose parent scale is non-uniform cannot be expressed as glTF node transforms; the fidelity report counts
  them as `sheared_frames` and skips them.
- The check passes only when the marker is intact, every reference animation and joint is present, every reference
  vertex matches a candidate vertex and the reverse, and every joint head and skinned vertex is within 0.05 units at
  every frame. Vertices match by rest position and dominant joint name, so a tool may split, merge or reorder them.
- A stripped marker is reported as `stripped`, and a changed field as `altered` with the field and both values.
  Animation extras are compared and counted the same way, but do not decide the result.

## Standard tools

`tools\test\gltf_preview\` holds the tool checks:

- `blender_preview.py` (Blender 5.1, `--background --factory-startup`): imports at 30 fps, compares every bone head
  at every frame with the sidecar, and re-exports with custom properties. An optional model ID replaces the marker's
  model before export, to produce an altered file.
- `three_preview.mjs` (Node, three.js and playwright-core, installed Edge): loads the preview with `GLTFLoader` in
  headless Edge, compares every joint's world matrix at every frame with the sidecar, and renders a screenshot.
- `validate_models.cjs` (Node, gltf-validator) validates every converted model `.gltf` under a folder, and
  `three_models.mjs` (as `three_preview.mjs`) loads each one with `GLTFLoader`, checks that its meshes are skinned,
  its textures load and its skeleton has the payload's bone count, and renders it. Both fail on any problem.

Blender keeps the scene marker but drops animation `extras`. Its re-exports of model 83's previews pass the native
check, and an altered marker fails it. Both previews pass the Khronos glTF validator with no errors, warnings,
infos or hints.

No glTF extension is adopted: the `extras` marker carries everything a check needs, and every tested tool reads the
preview without one (§6.2.1).
