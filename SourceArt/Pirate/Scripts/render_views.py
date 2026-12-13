"""Renders a contact sheet of the open .blend for checking the model.

blender -b Work/X.blend --python render_views.py -- OUT.png [--pose Jog_25] [--color attribute|texture|material]
        [--views front,side,back,threequarter] [--focus x,y,z,size] [--hide name,name] [--res 700]
        [--shapes Female=1,Heavy=0.5]
"""
import math
import os
import sys

import bpy
import mathutils
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

argv = sys.argv[sys.argv.index("--") + 1:]
out = argv[0]
opts = {}
i = 1
while i < len(argv):
    opts[argv[i].lstrip("-")] = argv[i + 1]
    i += 2
res = int(opts.get("res", 700))
views = opts.get("views", "front,side,back,threequarter").split(",")
color = opts.get("color", "vertex").upper()

for img in bpy.data.images:
    # (textures saved with a path from before the project moved: look for them in Textures/ here)
    if img.source == "FILE" and img.filepath and not os.path.exists(bpy.path.abspath(img.filepath)):
        here = os.path.join(pc.ROOT, "Textures", os.path.basename(bpy.path.abspath(img.filepath)))
        if os.path.exists(here):
            img.filepath = here
            img.reload()

rig = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
if rig and "pose" in opts:
    pc.apply_pose(rig, pc.load_skeleton(), opts["pose"])
if "shapes" in opts:
    # --shapes Female=1,Heavy=0.5 (stage 5's shape keys)
    values = {k: float(v) for k, v in (kv.split("=") for kv in opts["shapes"].split(","))}
    for o in bpy.data.objects:
        if o.type == "MESH" and o.data.shape_keys:
            for kb in o.data.shape_keys.key_blocks:
                if kb.name in values:
                    kb.slider_min = -1.0
                    kb.value = values[kb.name]
for name in opts.get("hide", "").split(","):
    o = bpy.data.objects.get(name)
    if o:
        o.hide_render = True
for col in bpy.data.collections:
    if col.name in ("HighPoly", "Sim"):
        col.hide_render = True

scene = bpy.context.scene
engine = opts.get("engine", "workbench")
scene.render.engine = {"workbench": "BLENDER_WORKBENCH", "eevee": "BLENDER_EEVEE", "cycles": "CYCLES"}[engine]
if engine != "workbench":
    import math as _m
    w = bpy.data.worlds.get("World") or bpy.data.worlds.new("World")
    scene.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes.get("Background") or w.node_tree.nodes.new("ShaderNodeBackground")
    bg.inputs[0].default_value = (0.55, 0.65, 0.8, 1.0)
    bg.inputs[1].default_value = 0.6
    for name, rot, energy, col in (("Key", (0.9, 0.15, -0.6), 3.5, (1.0, 0.95, 0.88)), ("Fill", (1.1, -0.4, 2.4), 1.0, (0.8, 0.88, 1.0))):
        ld = bpy.data.lights.new(name, "SUN")
        ld.energy = energy
        ld.color = col
        lo = bpy.data.objects.new(name, ld)
        lo.rotation_euler = rot
        scene.collection.objects.link(lo)
    if engine == "cycles":
        scene.cycles.samples = 48
        scene.cycles.use_denoising = True
        scene.cycles.device = "GPU"
        prefs = bpy.context.preferences.addons["cycles"].preferences
        prefs.compute_device_type = "OPTIX"
        prefs.get_devices()
        for d in prefs.devices:
            d.use = d.type == "OPTIX"
shading = scene.display.shading
shading.light = "STUDIO"
shading.color_type = color
shading.show_cavity = True
shading.cavity_type = "BOTH"
shading.show_specular_highlight = True
scene.display.shading.show_backface_culling = False
scene.render.resolution_x = res
scene.render.resolution_y = res
scene.render.film_transparent = False
scene.view_settings.view_transform = "Standard"
world = bpy.data.worlds.get("World") or bpy.data.worlds.new("World")
scene.world = world

if "focus" in opts:
    fx, fy, fz, size = (float(v) for v in opts["focus"].split(","))
    center = mathutils.Vector((fx, fy, fz))
else:
    center, size = mathutils.Vector((0.0, 0.0, 0.97)), 2.05

cam_data = bpy.data.cameras.new("SheetCam")
cam_data.type = "ORTHO"
cam_data.ortho_scale = size
cam = bpy.data.objects.new("SheetCam", cam_data)
scene.collection.objects.link(cam)
scene.camera = cam

angles = {"front": 0.0, "threequarter": 40.0, "side": 90.0, "back": 180.0, "left": -90.0, "threequarterback": 140.0}
files = []
for v in views:
    a = math.radians(angles.get(v, float(v) if v.lstrip("-").replace(".", "").isdigit() else 0.0))
    # Front looks along +Y (the pirate faces -Y); rotate the camera around Z.
    d = mathutils.Vector((math.sin(a), -math.cos(a), 0.0))
    cam.location = center + d * 5.0
    cam.rotation_euler = d.to_track_quat("Z", "Y").to_euler()
    path = os.path.join(pc.PREVIEW, "_view_%s.png" % v)
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    files.append(path)

imgs = []
for f in files:
    im = bpy.data.images.load(f)
    px = np.array(im.pixels[:], dtype=np.float32).reshape(im.size[1], im.size[0], 4)
    imgs.append(px)
    bpy.data.images.remove(im)
    os.remove(f)
cols = min(len(imgs), int(opts.get("cols", 4)))
rows = (len(imgs) + cols - 1) // cols
sheet = np.ones((rows * res, cols * res, 4), dtype=np.float32)
for k, px in enumerate(imgs):
    r, c = k // cols, k % cols
    sheet[(rows - 1 - r) * res:(rows - r) * res, c * res:(c + 1) * res] = px
img = bpy.data.images.new("Sheet", cols * res, rows * res)
img.pixels = sheet.ravel()
img.filepath_raw = out
img.file_format = "PNG"
img.save()
print("SHEET", out)
