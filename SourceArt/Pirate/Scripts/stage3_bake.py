"""Stage 3: Work/LP.blend -> Textures/*.png + Pirate.blend (the finished, textured Blender model).

Bakes, per atlas (Body, Coat):
  BaseColor  sRGB colour (from the high poly's vertex colours, or a procedural colour for rebuilt parts)
  Normal     tangent space, OpenGL (+Y); Unreal flips green on import
  Mask       R roughness, G metallic, B surface class (class + 0.5) / 16 for the Unreal micro-detail

blender --background --factory-startup --python stage3_bake.py [-- --res 4096]
"""
import os
import sys
import time

import bpy
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
RES = int(argv[argv.index("--res") + 1]) if "--res" in argv else 4096
TEX = os.path.join(pc.ROOT, "Textures")
os.makedirs(TEX, exist_ok=True)

# Procedural surfaces for parts rebuilt in Blender: (sRGB colour, roughness, class, bump scale, bump strength)
PROC = {
    "Trousers": ((66, 50, 42), 0.85, pc.CLS_COTTON, 9.0, 0.22),
    "CoatSkirtLining": ((150, 112, 52), 0.45, pc.CLS_SATIN, 30.0, 0.05),
}


def srgb_to_linear(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def setup_cycles():
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 1
    scene.cycles.use_denoising = False
    prefs = bpy.context.preferences.addons["cycles"].preferences
    for dev_type in ("OPTIX", "CUDA", "HIP", "ONEAPI"):
        try:
            prefs.compute_device_type = dev_type
            prefs.get_devices()
            gpus = [d for d in prefs.devices if d.type == dev_type]
            if gpus:
                for d in prefs.devices:
                    d.use = d.type == dev_type
                scene.cycles.device = "GPU"
                print("BAKE device", dev_type, [d.name for d in gpus])
                return
        except TypeError:
            continue
    scene.cycles.device = "CPU"
    print("BAKE device CPU")


def hp_material():
    mat = bpy.data.materials.new("HP_Bake")
    nt = mat.node_tree if mat.node_tree else None
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    emit = nt.nodes.new("ShaderNodeEmission")
    col = nt.nodes.new("ShaderNodeVertexColor")
    col.layer_name = "Col"
    cls = nt.nodes.new("ShaderNodeAttribute")
    cls.attribute_type = "GEOMETRY"
    cls.attribute_name = "cls"
    code = nt.nodes.new("ShaderNodeMath")
    code.operation = "MULTIPLY"
    code.inputs[1].default_value = 255.0
    nt.links.new(col.outputs["Alpha"], code.inputs[0])
    metal = nt.nodes.new("ShaderNodeMath")
    metal.operation = "GREATER_THAN"
    metal.inputs[1].default_value = 127.5
    nt.links.new(code.outputs[0], metal.inputs[0])
    rough = nt.nodes.new("ShaderNodeMath")
    rough.operation = "MULTIPLY_ADD"
    rough.inputs[1].default_value = -128.0
    nt.links.new(metal.outputs[0], rough.inputs[0])
    nt.links.new(code.outputs[0], rough.inputs[2])
    rough01 = nt.nodes.new("ShaderNodeMath")
    rough01.operation = "DIVIDE"
    rough01.inputs[1].default_value = 127.0
    nt.links.new(rough.outputs[0], rough01.inputs[0])
    clsn = nt.nodes.new("ShaderNodeMath")
    clsn.operation = "MULTIPLY_ADD"
    clsn.inputs[1].default_value = 1.0 / 16.0
    clsn.inputs[2].default_value = 0.5 / 16.0
    nt.links.new(cls.outputs["Fac"], clsn.inputs[0])
    comb = nt.nodes.new("ShaderNodeCombineColor")
    nt.links.new(rough01.outputs[0], comb.inputs[0])
    nt.links.new(metal.outputs[0], comb.inputs[1])
    nt.links.new(clsn.outputs[0], comb.inputs[2])
    mix = nt.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.name = "Mode"
    nt.links.new(col.outputs["Color"], mix.inputs[6])
    nt.links.new(comb.outputs[0], mix.inputs[7])
    nt.links.new(mix.outputs[2], emit.inputs["Color"])
    nt.links.new(emit.outputs[0], out.inputs["Surface"])
    return mat


def proc_material(name, spec, image, passname):
    (r, g, b), rough, cls, bump_scale, bump_strength = spec
    mat = bpy.data.materials.new("Bake_" + name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    emit = nt.nodes.new("ShaderNodeEmission")
    bsdf = nt.nodes.new("ShaderNodeBsdfDiffuse")
    coord = nt.nodes.new("ShaderNodeTexCoord")
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = bump_scale
    noise.inputs["Detail"].default_value = 6.0
    nt.links.new(coord.outputs["Object"], noise.inputs["Vector"])
    wave = nt.nodes.new("ShaderNodeTexWave")
    wave.wave_type = "BANDS"
    wave.bands_direction = "Z"
    wave.inputs["Scale"].default_value = bump_scale * 1.3
    wave.inputs["Distortion"].default_value = 6.0
    wave.inputs["Detail"].default_value = 3.0
    nt.links.new(coord.outputs["Object"], wave.inputs["Vector"])
    hmix = nt.nodes.new("ShaderNodeMath")
    hmix.operation = "MULTIPLY_ADD"
    hmix.inputs[1].default_value = 0.15
    nt.links.new(wave.outputs["Fac"], hmix.inputs[0])
    nt.links.new(noise.outputs["Fac"], hmix.inputs[2])
    bump = nt.nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = bump_strength
    bump.inputs["Distance"].default_value = 0.004
    nt.links.new(hmix.outputs[0], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    base = tuple(srgb_to_linear(c) for c in (r, g, b))
    vary = nt.nodes.new("ShaderNodeMix")
    vary.data_type = "RGBA"
    vary.inputs[6].default_value = (*[c * 0.85 for c in base], 1.0)
    vary.inputs[7].default_value = (*[min(1.0, c * 1.12) for c in base], 1.0)
    nt.links.new(noise.outputs["Fac"], vary.inputs[0])
    if passname == "Mask":
        emit.inputs["Color"].default_value = (rough, 0.0, (cls + 0.5) / 16.0, 1.0)
    elif passname == "Coverage":
        emit.inputs["Color"].default_value = (1.0, 1.0, 1.0, 1.0)
    else:
        nt.links.new(vary.outputs[2], emit.inputs["Color"])
    add = nt.nodes.new("ShaderNodeAddShader")
    nt.links.new(emit.outputs[0], add.inputs[0])
    nt.links.new(bsdf.outputs[0], add.inputs[1])
    nt.links.new(add.outputs[0], out.inputs["Surface"])
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = image
    nt.nodes.active = tex
    return mat


def target_material(name, image):
    mat = bpy.data.materials.new("Bake_" + name)
    mat.use_nodes = True
    nt = mat.node_tree
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = image
    nt.nodes.active = tex
    return mat


def new_image(name, colour, non_color, float_buffer=False):
    img = bpy.data.images.new(name, RES, RES, alpha=False, float_buffer=float_buffer)
    img.colorspace_settings.name = "Non-Color" if non_color else "sRGB"
    img.generated_color = colour
    return img


def white_material():
    mat = bpy.data.materials.new("HP_White")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    emit = nt.nodes.new("ShaderNodeEmission")
    nt.links.new(emit.outputs[0], out.inputs["Surface"])
    return mat


def set_hp(passname):
    hpmat.node_tree.nodes["Mode"].inputs[0].default_value = 1.0 if passname == "Mask" else 0.0
    for o in bpy.data.collections["HighPoly"].objects:
        o.data.materials.clear()
        o.data.materials.append(whitemat if passname == "Coverage" else hpmat)


def push_pull(rgb, valid):
    """Fills the pixels that aren't valid from the nearest valid ones (image pyramid)."""
    levels = []
    c, w = rgb * valid[..., None], valid.astype(np.float32)
    while True:
        levels.append((c, w))
        h, wd = w.shape
        if h == 1 and wd == 1:
            break
        ph, pw = h + (h & 1), wd + (wd & 1)
        cp = np.zeros((ph, pw, 3), np.float32)
        wp = np.zeros((ph, pw), np.float32)
        cp[:h, :wd] = c
        wp[:h, :wd] = w
        c = cp.reshape(ph // 2, 2, pw // 2, 2, 3).sum((1, 3))
        w = wp.reshape(ph // 2, 2, pw // 2, 2).sum((1, 3))
    c, w = levels[-1]
    fill = c / np.maximum(w, 1e-6)[..., None]
    for c, w in levels[-2::-1]:
        h, wd = w.shape
        up = fill.repeat(2, 0).repeat(2, 1)[:h, :wd]
        fill = np.where(w[..., None] > 1e-6, c / np.maximum(w, 1e-6)[..., None], up)
    return fill


bpy.ops.wm.open_mainfile(filepath=os.path.join(pc.WORK, "LP.blend"))
setup_cycles()
scene = bpy.context.scene
scene.render.bake.margin = 0
scene.render.bake.margin_type = "EXTEND"
scene.render.bake.use_clear = False
scene.render.bake.cage_extrusion = 0.008
scene.render.bake.max_ray_distance = 0.022
bpy.data.collections["HighPoly"].hide_render = False
bpy.data.collections["Sim"].hide_render = True


def lift_coat_shadows(o, keep=0.35):
    """The high poly's colours carry shadows baked for the arms-out pose; on the coat's plain red and navy cloth they
    show as dark smears once he moves. Keeps only a share of them."""
    me = o.data
    col = me.color_attributes["Col"]
    n = len(me.loops)
    c = np.empty(n * 4, np.float32)
    col.data.foreach_get("color_srgb", c)
    c = c.reshape(-1, 4)
    cls = np.zeros(len(me.polygons), np.int32)
    me.attributes["cls"].data.foreach_get("value", cls)
    total = np.zeros(len(me.polygons), np.int32)
    me.polygons.foreach_get("loop_total", total)
    wool = np.repeat(cls, total) == pc.CLS_WOOL
    navy = c[:, 2] > c[:, 0]
    full = np.where(navy, 58.0, 126.0) / 255.0
    ao = np.clip(c[:, :3].max(1) / full, 0.25, 1.0)
    gain = np.where(wool, (1.0 - keep * (1.0 - ao)) / ao, 1.0)
    c[:, :3] = np.clip(c[:, :3] * gain[:, None], 0.0, 1.0)
    col.data.foreach_set("color_srgb", c.ravel())
    print("COAT shadows lifted on %s: %d corners" % (o.name, wool.sum()))


for o in bpy.data.collections["HighPoly"].objects:
    if o.name.startswith(("HP_Coat", "HP_PocketFlap")):
        lift_coat_shadows(o)
hpmat = hp_material()
whitemat = white_material()

lod0 = [o for o in bpy.data.collections["LOD0"].objects]
all_objs = [o for o in bpy.data.objects if o.type == "MESH"]
images = {}
for atlas in ("Body", "Coat"):
    images[atlas] = {
        "BaseColor": new_image("T_Pirate_%s_BaseColor" % atlas, (0.25, 0.2, 0.18, 1.0), False),
        "Normal": new_image("T_Pirate_%s_Normal" % atlas, (0.5, 0.5, 1.0, 1.0), True),
        "Mask": new_image("T_Pirate_%s_Mask" % atlas, (0.7, 0.0, 0.5 / 16.0, 1.0), True),
        "Coverage": new_image("T_Pirate_%s_Coverage" % atlas, (0.0, 0.0, 0.0, 1.0), True),
    }

t0 = time.time()
for passname, bake_type in (("Coverage", "EMIT"), ("BaseColor", "EMIT"), ("Mask", "EMIT"), ("Normal", "NORMAL")):
    set_hp(passname)
    for o in lod0:
        o.data.uv_layers.active = o.data.uv_layers["UVMap"]
        o.data.uv_layers["UVMap"].active_render = True
        img = images[o["atlas"]][passname]
        name = o.name
        spec = PROC.get(name)
        o.data.materials.clear()
        o.data.materials.append(proc_material(name, spec, img, passname) if spec else target_material(name, img))
        sources = [bpy.data.objects[s] for s in o.get("bake_from", "").split(",") if s]
        for x in all_objs:
            x.hide_render = x not in sources and x != o
        pc.set_active(o)
        for s in sources:
            s.select_set(True)
        bpy.ops.object.bake(type=bake_type, normal_space="TANGENT", use_selected_to_active=bool(sources), use_clear=False,
                            margin=0, cage_extrusion=0.008, max_ray_distance=0.022)
    print("BAKED", passname, "%.0fs" % (time.time() - t0))

for atlas, imgs in images.items():
    h = w = RES
    cov = np.array(imgs["Coverage"].pixels[:], dtype=np.float32).reshape(h, w, 4)[..., 0] > 0.5
    print("COVERAGE", atlas, "%.1f%%" % (100.0 * cov.mean()))
    for passname in ("BaseColor", "Mask", "Normal"):
        img = imgs[passname]
        px = np.array(img.pixels[:], dtype=np.float32).reshape(h, w, 4)
        px[..., :3] = push_pull(px[..., :3], cov)
        px[..., 3] = 1.0
        img.pixels.foreach_set(px.ravel())
        img.update()
    bpy.data.images.remove(imgs.pop("Coverage"))
    for passname, img in imgs.items():
        path = os.path.join(TEX, img.name + ".png")
        img.filepath_raw = path
        img.file_format = "PNG"
        img.save()
        print("SAVED", path)

# ------------------------------------------------------------------ final Blender materials and file
for x in all_objs:
    x.hide_render = False
bpy.data.collections["HighPoly"].hide_render = True
for atlas, imgs in images.items():
    for img in imgs.values():
        img.filepath = os.path.join(TEX, img.name + ".png")
        img.source = "FILE"
    mat = bpy.data.materials.new("M_Pirate_" + atlas)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bc = nt.nodes.new("ShaderNodeTexImage")
    bc.image = imgs["BaseColor"]
    nt.links.new(bc.outputs["Color"], bsdf.inputs["Base Color"])
    mk = nt.nodes.new("ShaderNodeTexImage")
    mk.image = imgs["Mask"]
    sep = nt.nodes.new("ShaderNodeSeparateColor")
    nt.links.new(mk.outputs["Color"], sep.inputs[0])
    nt.links.new(sep.outputs[0], bsdf.inputs["Roughness"])
    nt.links.new(sep.outputs[1], bsdf.inputs["Metallic"])
    nm = nt.nodes.new("ShaderNodeTexImage")
    nm.image = imgs["Normal"]
    nmap = nt.nodes.new("ShaderNodeNormalMap")
    nmap.uv_map = "UVMap"
    nt.links.new(nm.outputs["Color"], nmap.inputs["Color"])
    nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
    for o in all_objs:
        if o.get("atlas") == atlas and not o.name.startswith("HP_"):
            o.data.materials.clear()
            o.data.materials.append(mat)
sim = bpy.data.objects.get("CoatSim")
if sim:
    sim.data.materials.clear()
    sim.display_type = "WIRE"
for m in list(bpy.data.materials):
    if m.name.startswith("Bake_") and m.users == 0:
        bpy.data.materials.remove(m)
bpy.data.collections["HighPoly"].hide_viewport = True
bpy.data.collections["LOD1"].hide_viewport = True
bpy.data.collections["LOD2"].hide_viewport = True
scene.render.engine = "BLENDER_EEVEE" if "BLENDER_EEVEE" in [e.identifier for e in bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items] else scene.render.engine
pc.set_active(bpy.data.objects["PirateRig"])
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(pc.ROOT, "Pirate.blend"), compress=True, relative_remap=True)
print("STAGE3 saved Pirate.blend in %.0fs" % (time.time() - t0))
