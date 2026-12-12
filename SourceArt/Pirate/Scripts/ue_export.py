# Runs inside Unreal (UnrealEditor-Cmd -run=pythonscript). Writes what Blender needs to rebuild the pirate:
#   FromUnreal/Pirate.fbx    current procedural pirate (LOD0), the high-poly reference for baking
#   FromUnreal/Manny.fbx     the mannequin, for proportions
#   FromUnreal/Skeleton.json SK_Mannequin bones (component space, cm) and a few animation poses
import json
import os
import sys

import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "FromUnreal")
os.makedirs(OUT, exist_ok=True)

MANNY = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
SKELETON = "/Game/Characters/Mannequins/Meshes/SK_Mannequin"
PIRATE = "/Game/OceanWorld/Characters/SKM_OW_Pirate"
ANIMS = {
    "Idle": ("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle", [0.0]),
    "Jog": ("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd", [0.0, 0.25, 0.5]),
    "Attack": ("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01", [0.35]),
}


def export_fbx(path, name):
    task = unreal.AssetExportTask()
    task.object = unreal.load_asset(path)
    task.filename = os.path.join(OUT, name)
    task.automated = True
    task.prompt = False
    task.replace_identical = True
    opts = unreal.FbxExportOption()
    opts.vertex_color = True
    opts.level_of_detail = False
    opts.collision = False
    opts.export_morph_targets = False
    opts.ascii = False
    task.options = opts
    ok = unreal.Exporter.run_asset_export_task(task)
    print("PIRATE_EXPORT", path, "->", task.filename, ok)
    return ok


def pose_dict(pose, names):
    out = {}
    for n in names:
        t = unreal.AnimPoseExtensions.get_bone_pose(pose, n, unreal.AnimPoseSpaces.WORLD)
        q = t.rotation
        out[str(n)] = [t.translation.x, t.translation.y, t.translation.z, q.x, q.y, q.z, q.w]
    return out


skeleton = unreal.load_asset(SKELETON)
ref = unreal.AnimPoseExtensions.get_reference_pose(skeleton)
names = unreal.AnimPoseExtensions.get_bone_names(ref)

idle = unreal.load_asset(ANIMS["Idle"][0])
parents = {}
for n in names:
    path = unreal.AnimationLibrary.find_bone_path_to_root(idle, n)
    parents[str(n)] = str(path[1]) if len(path) > 1 else ""

data = {"bones": [str(n) for n in names], "parents": parents, "ref": pose_dict(ref, names), "poses": {}}
opts = unreal.AnimPoseEvaluationOptions()
for key, (path, times) in ANIMS.items():
    anim = unreal.load_asset(path)
    length = anim.get_play_length()
    for f in times:
        pose = unreal.AnimPoseExtensions.get_anim_pose_at_time(anim, f * length, opts)
        data["poses"]["%s_%02d" % (key, int(f * 100))] = pose_dict(pose, names)

with open(os.path.join(OUT, "Skeleton.json"), "w") as fh:
    json.dump(data, fh, indent=1)
print("PIRATE_EXPORT skeleton", len(names), "bones,", len(data["poses"]), "poses")

ok = export_fbx(MANNY, "Manny.fbx") and export_fbx(PIRATE, "Pirate.fbx")
print("PIRATE_EXPORT done", ok)
