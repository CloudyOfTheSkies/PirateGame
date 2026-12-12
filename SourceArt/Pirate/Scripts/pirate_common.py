"""Shared helpers for the Blender pirate pipeline (run inside Blender 5.x).

Coordinates: Blender world = (UE.x, -UE.y, UE.z) * 0.01, so the pirate faces -Y (Blender's front view).
Bones are named exactly as SK_Mannequin's, so weights map straight back to Unreal.
"""
import json
import os

import bpy
import mathutils

SCRIPTS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SCRIPTS)
FROM_UNREAL = os.path.join(ROOT, "FromUnreal")
TO_UNREAL = os.path.join(ROOT, "ToUnreal")
WORK = os.path.join(ROOT, "Work")
PREVIEW = os.path.join(ROOT, "Preview")
for _d in (TO_UNREAL, WORK, PREVIEW):
    os.makedirs(_d, exist_ok=True)

# Surface classes (FMesh::Surface in ProcPirate.cpp, read by the Unreal material's micro detail).
CLS_SMOOTH, CLS_SKIN, CLS_WOOL, CLS_COTTON, CLS_LEATHER, CLS_FELT, CLS_HAIR, CLS_SATIN, CLS_METAL, CLS_BRAID, CLS_WOOD = range(11)

# A bone's Blender Y axis is the Unreal bone's X axis (Unreal bones point down X).
BONE_CORR = mathutils.Matrix(((0.0, 1.0, 0.0, 0.0), (-1.0, 0.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0), (0.0, 0.0, 0.0, 1.0)))
FLIP_Y = mathutils.Matrix.Diagonal((1.0, -1.0, 1.0, 1.0))


def ue_to_bl(p):
    return mathutils.Vector((p[0] * 0.01, -p[1] * 0.01, p[2] * 0.01))


def bl_to_ue(v):
    return (v[0] * 100.0, -v[1] * 100.0, v[2] * 100.0)


def ue_matrix(t):
    """Unreal component-space transform [x, y, z, qx, qy, qz, qw] (cm) -> Blender world matrix (m)."""
    q = mathutils.Quaternion((t[6], t[3], t[4], t[5]))
    m = q.to_matrix().to_4x4()
    m.translation = mathutils.Vector((t[0] * 0.01, t[1] * 0.01, t[2] * 0.01))
    return FLIP_Y @ m @ FLIP_Y


def load_skeleton():
    with open(os.path.join(FROM_UNREAL, "Skeleton.json")) as fh:
        return json.load(fh)


def build_armature(sk, name="PirateRig"):
    """Armature with SK_Mannequin's bones in its reference pose."""
    arm = bpy.data.armatures.new(name)
    arm.display_type = "STICK"
    obj = bpy.data.objects.new(name, arm)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")
    children = {}
    for b in sk["bones"]:
        children.setdefault(sk["parents"][b], []).append(b)
    for b in sk["bones"]:
        eb = arm.edit_bones.new(b)
        m = ue_matrix(sk["ref"][b]) @ BONE_CORR
        head = m.translation.copy()
        axis = m.to_3x3().col[1].normalized()
        length = 0.0
        for c in children.get(b, []):
            d = ue_to_bl(sk["ref"][c][:3]) - head
            if d.length > 1e-4 and d.normalized().dot(axis) > 0.9:
                length = max(length, d.dot(axis))
        if length < 0.01:
            length = 0.05 if b not in ("root",) else 0.2
        eb.head = (0.0, 0.0, 0.0)
        eb.tail = (0.0, length, 0.0)
        eb.matrix = m
    for b in sk["bones"]:
        p = sk["parents"][b]
        if p:
            arm.edit_bones[b].parent = arm.edit_bones[p]
    bpy.ops.object.mode_set(mode="OBJECT")
    return obj


def apply_pose(rig, sk, pose_name):
    """Poses the rig with one of the exported animation poses (component space)."""
    pose = sk["poses"][pose_name] if pose_name else sk["ref"]
    order = sorted(sk["bones"], key=lambda b: depth(sk, b))
    for b in order:
        pb = rig.pose.bones[b]
        pb.matrix = ue_matrix(pose[b]) @ BONE_CORR
        bpy.context.view_layer.update()


def depth(sk, b):
    d = 0
    while sk["parents"][b]:
        b = sk["parents"][b]
        d += 1
    return d


def obj_by_name(name):
    return bpy.data.objects.get(name)


def set_active(obj, select_only=True):
    if select_only:
        for o in bpy.context.scene.objects:
            if o is not None and o.visible_get():
                o.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def ensure_collection(name, parent=None, hide=False):
    col = bpy.data.collections.get(name)
    if not col:
        col = bpy.data.collections.new(name)
        (parent or bpy.context.scene.collection).children.link(col)
    col.hide_render = hide
    return col


def move_to_collection(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def follow_legs(obj):
    """Skins the hanging part of the coat skirt to the thighs (each side to its own), so the cloth's resting pose moves
    out of the way of a swinging leg instead of being punched through by it."""
    groups = {n: obj.vertex_groups.get(n) or obj.vertex_groups.new(name=n) for n in ("pelvis", "thigh_l", "thigh_r")}
    bones = [g for g in obj.vertex_groups if g.name != "MaxDistance"]

    def smooth(a, b, x):
        t = min(max((x - a) / (b - a), 0.0), 1.0)
        return t * t * (3 - 2 * t)

    for v in obj.data.vertices:
        if v.co.z >= 0.92:
            continue
        share = 0.8 * smooth(0.92, 0.60, v.co.z)
        left = smooth(-0.07, 0.07, v.co.x)
        for g in bones:
            g.remove([v.index])
        groups["pelvis"].add([v.index], 1.0 - share, "REPLACE")
        groups["thigh_l"].add([v.index], share * left, "REPLACE")
        groups["thigh_r"].add([v.index], share * (1.0 - left), "REPLACE")
