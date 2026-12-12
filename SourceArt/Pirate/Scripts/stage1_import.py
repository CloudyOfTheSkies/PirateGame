"""Stage 1: Unreal export -> Work/HP.blend (the high-poly reference on the mannequin rig).

blender --background --factory-startup --python stage1_import.py
"""
import os
import sys
from collections import Counter

import bmesh
import bpy
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=os.path.join(pc.FROM_UNREAL, "Pirate.fbx"))
hp = next(o for o in bpy.data.objects if o.type == "MESH")
mw = hp.matrix_world.copy()
for o in list(bpy.data.objects):
    if o != hp:
        bpy.data.objects.remove(o)
hp.parent = None
hp.matrix_world = mw
pc.set_active(hp)
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
hp.name = hp.data.name = "HP"
for m in hp.modifiers:
    hp.modifiers.remove(m)

me = hp.data
col = me.color_attributes[0]
col.name = "Col"
uv = me.uv_layers[0]
uv.name = "Class"

# Per-face surface class from UV.x = (class + 0.5) / 16.
loop_uv = np.empty(len(me.loops) * 2, dtype=np.float32)
uv.data.foreach_get("uv", loop_uv)
loop_cls = np.floor(loop_uv[0::2] * 16.0).astype(np.int32)
loop_start = np.empty(len(me.polygons), dtype=np.int32)
me.polygons.foreach_get("loop_start", loop_start)
face_cls = loop_cls[loop_start]
attr = me.attributes.new("cls", "INT", "FACE")
attr.data.foreach_set("value", face_cls)

# Weld the per-corner split vertices from Unreal.
bm = bmesh.new()
bm.from_mesh(me)
before = len(bm.verts)
bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6)
bm.to_mesh(me)
bm.free()
print("HP verts", before, "->", len(me.vertices), "faces", len(me.polygons))

srgb = np.empty(len(me.loops) * 4, dtype=np.float32)
col.data.foreach_get("color_srgb", srgb)
srgb = np.round(srgb.reshape(-1, 4) * 255).astype(int)
common = Counter(map(tuple, srgb[::7])).most_common(14)
print("Common sRGB colours (R,G,B,A):", common)
print("Class counts:", Counter(face_cls.tolist()))

sk = pc.load_skeleton()
rig = pc.build_armature(sk)
hp.parent = rig
mod = hp.modifiers.new("Armature", "ARMATURE")
mod.object = rig
mat = bpy.data.materials.new("HP_VertexColour")
mat.use_nodes = True
nt = mat.node_tree
bsdf = nt.nodes["Principled BSDF"]
attr_node = nt.nodes.new("ShaderNodeVertexColor")
attr_node.layer_name = "Col"
nt.links.new(attr_node.outputs["Color"], bsdf.inputs["Base Color"])
me.materials.clear()
me.materials.append(mat)

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(pc.WORK, "HP.blend"), compress=True)
print("STAGE1 saved", os.path.join(pc.WORK, "HP.blend"))
