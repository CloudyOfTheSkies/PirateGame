"""Stage 4: Pirate.blend -> Pirate.blend with real hair: thousands of separate hairs (run it again after stage 3).

The sculpted beard, moustache, eyebrows, head hair and ponytail become a thin dark undercoat (shrunk and smoothed; LOD2
keeps them whole), and hairs grow over their old shapes: rooted just inside, combed along the surface, gathered into
locks, with a few strays.

Each hair is a flat ribbon of a few quads (objects BeardStrands, HairStrands, PonytailStrands, BrowStrands and their
_LOD1s; all in the mesh section "Beard"). For Unreal:
  UVMap   x = side (0 or 1) + 0.98 * a random number for the hair
          y = 1 - (position along it, 0 root .. 1 tip, plus 2 if it is combed tight and shouldn't swing)
  hair    point attribute: the direction of the hair, exported as the normal
  centre  point attribute: the middle of the hair (the Unreal material turns the ribbon to face the camera)

blender --background --factory-startup --python stage4_hair.py
"""
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

SEGMENTS = {0: 5, 1: 3}
WIDTH = {0: 0.00034, 1: 0.0007}      # half the width of a hair at its root (m)
MOUSTACHE_Z = 1.6475                 # above this (and in front) it is moustache
CHIN_TIP = Vector((0.0, -0.088, 1.500))   # where the beard hangs to
KNOT = Vector((0.0, 0.112, 1.664))   # the ribbon the head hair is tied back with
GREY_SHARE = 0.14

bpy.ops.wm.open_mainfile(filepath=os.path.join(pc.ROOT, "Pirate.blend"))
for o in [o for o in bpy.data.objects if "Strands" in o.name]:
    bpy.data.objects.remove(o)
# Stage 5's shape keys would hold the old shapes of anything moved here: run stage 5 again afterwards.
for o in bpy.data.objects:
    if o.type == "MESH" and o.data.shape_keys:
        o.shape_key_clear()


class Surface:
    """The old sculpted hair (a smoothed copy) to comb along."""

    def __init__(self, names, iterations=6):
        co, tri, cls, base = [], [], [], 0
        for name in names:
            src = bpy.data.objects[name]
            tmp = src.copy()
            tmp.data = src.data.copy()
            bpy.context.scene.collection.objects.link(tmp)
            for m in list(tmp.modifiers):
                tmp.modifiers.remove(m)
            mod = tmp.modifiers.new("Smooth", "SMOOTH")
            mod.factor, mod.iterations = 0.5, iterations
            pc.set_active(tmp)
            bpy.ops.object.modifier_apply(modifier=mod.name)
            me = tmp.data
            me.calc_loop_triangles()
            kind = [v.value for v in me.attributes["cls"].data]
            co += [tuple(v.co) for v in me.vertices]
            tri += [tuple(base + i for i in t.vertices) for t in me.loop_triangles]
            cls += [kind[t.polygon_index] for t in me.loop_triangles]
            base += len(me.vertices)
            bpy.data.objects.remove(tmp)
        self.bvh = BVHTree.FromPolygons(co, tri)
        co, tri = np.array(co), np.array(tri)
        self.cls = np.array(cls)
        self.a, self.b, self.c = co[tri[:, 0]], co[tri[:, 1]], co[tri[:, 2]]
        fn = np.cross(self.b - self.a, self.c - self.a)
        self.area = 0.5 * np.linalg.norm(fn, axis=1)
        self.fn = fn / np.maximum(2 * self.area, 1e-12)[:, None]
        self.cen = (self.a + self.b + self.c) / 3


class Part:
    """One kind of hair. flow(p) is the way it lies (before it is laid along the surface), length(p) in metres, weight(s)
    the share of roots per triangle, free(p) where it leaves the surface and hangs."""

    def __init__(self, name, surface, count, flow, length, weight, free=lambda p: False, stiff=False, locks=100, pull=0.5,
                 lift=(0.0002, 0.0026), yaw=9.0, curl=0.0011, strays=0.05, depth=0.0022, extra_roots=None):
        self.__dict__.update(locals())


def grow(part, count, segments, seed):
    """Centre lines of hairs: (count, segments + 1, 3), and where each is rooted."""
    r = np.random.default_rng(seed)
    s = part.surface
    w = s.area * part.weight(s)
    pick = r.choice(len(w), count, p=w / w.sum())
    u, v = r.random(count), r.random(count)
    flip = u + v > 1
    u[flip], v[flip] = 1 - u[flip], 1 - v[flip]
    roots = s.a[pick] + (s.b - s.a)[pick] * u[:, None] + (s.c - s.a)[pick] * v[:, None]
    normals = s.fn[pick].copy()
    if part.extra_roots is not None:                 # a share of them rooted on bare skin
        pts, nrm = part.extra_roots
        n = min(count // 8, len(pts))
        sel = r.choice(len(pts), n, replace=False)
        roots[:n], normals[:n] = pts[sel], nrm[sel]
    curves = np.zeros((count, segments + 1, 3))
    for i in range(count):
        n = Vector(normals[i])
        stray = r.random() < part.strays
        length = part.length(roots[i]) * r.uniform(0.7, 1.25) * (1.15 if stray else 1.0)
        yaw = math.radians(r.normal(0.0, part.yaw if not stray else 24.0))
        lift = r.uniform(*part.lift) + (0.004 if stray else 0.0)
        curl, phase, turns = r.uniform(0.0, part.curl), r.uniform(0, 2 * math.pi), r.uniform(0.6, 1.6)
        q = Vector(roots[i])
        curves[i, 0] = q - n * part.depth
        tied = False
        for k in range(1, segments + 1):
            t = k / segments
            if tied:                                  # it has gone under the ribbon
                curves[i, k] = Vector(curves[i, k - 1]) - n * 0.0004
                continue
            d = part.flow(q)
            d = d - n * d.dot(n)
            if d.length < 1e-6:
                d = Vector((0, 0, -1))
            d.normalize()
            side = n.cross(d)
            d = (d * math.cos(yaw) + side * math.sin(yaw)).normalized()
            q2 = q + d * (length / segments)
            near, sn, idx, dist = s.bvh.find_nearest(q2)
            if near is not None and dist < 0.010 and not part.free(q2):
                q2, n = near, sn
                if s.cls[idx] == pc.CLS_SATIN:
                    tied = True
            q = q2
            wave = side * math.sin(phase + turns * 2 * math.pi * t) * curl * t
            curves[i, k] = q - n * 0.0015 if tied else q + n * (lift * min(1.0, 0.35 + t)) + wave
    return curves, roots


def gather(curves, roots, guides, guide_roots, pull):
    """Draws hairs together into locks, more towards their tips."""
    segs = curves.shape[1] - 1
    d2 = ((roots[:, None, :] - guide_roots[None]) ** 2).sum(-1)
    near = d2.argmin(1)
    close = np.exp(-d2[np.arange(len(roots)), near] / (0.010 ** 2))
    t = np.linspace(0, 1, segs + 1) ** 1.3
    curves += (guides[near] - curves) * (pull * close[:, None] * t[None])[..., None]


def colour(seed, t):
    """Dark brown to near black, some grey; darker at the root, lighter at the tip. (Linear; same as M_OW_PirateBeard.)"""
    base = np.array([0.052, 0.030, 0.019]) * (0.35 + 1.6 * ((seed * 7.31) % 1.0))[:, None]
    grey = np.array([0.40, 0.375, 0.34]) * (0.5 + 0.7 * ((seed * 13.7) % 1.0))[:, None]
    col = np.where((seed < GREY_SHARE)[:, None], grey, base)
    return col * (0.25 + 0.75 * np.clip(t / 0.4, 0, 1) + 0.5 * t * t)[:, None]


def ribbons(name, part, curves, seeds, half_width, lod):
    count, rows = curves.shape[0], curves.shape[1]
    tang = np.gradient(curves, axis=1)
    tang /= np.maximum(np.linalg.norm(tang, axis=2), 1e-9)[..., None]
    out = np.zeros_like(tang)
    for i in range(count):
        _, sn, _, _ = part.surface.bvh.find_nearest(Vector(curves[i, rows // 2]))
        out[i] = sn
    side = np.cross(tang, out)
    side /= np.maximum(np.linalg.norm(side, axis=2), 1e-9)[..., None]
    t = np.linspace(0, 1, rows)
    width = half_width * (1.0 - 0.75 * t * t)
    per = 2 * (rows - 1) + 1                      # two vertices a row, one at the tip
    verts = np.zeros((count, per, 3))
    centre, hair, uv, tt = np.zeros_like(verts), np.zeros_like(verts), np.zeros((count, per, 2)), np.zeros((count, per))
    for k in range(rows):
        last = k == rows - 1
        for s in ((0,) if last else (0, 1)):
            j = 2 * k + s
            off = 0.0 if last else width[k] * (1 if s else -1)
            verts[:, j] = curves[:, k] + side[:, k] * off
            centre[:, j] = curves[:, k]
            hair[:, j] = tang[:, k]
            uv[:, j, 0] = s + 0.98 * seeds
            uv[:, j, 1] = 1.0 - (t[k] + (2.0 if part.stiff else 0.0))
            tt[:, j] = t[k]
    local = []
    for k in range(rows - 2):
        local += [(2 * k, 2 * k + 1, 2 * k + 3), (2 * k, 2 * k + 3, 2 * k + 2)]
    local.append((2 * (rows - 2), 2 * (rows - 2) + 1, 2 * (rows - 1)))
    local = np.array(local)
    faces = (local[None] + (np.arange(count) * per)[:, None, None]).reshape(-1, 3)
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts.reshape(-1, 3).tolist(), [], faces.tolist())
    me.update()
    layer = me.uv_layers.new(name="UVMap")
    loop_v = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", loop_v)
    layer.data.foreach_set("uv", uv.reshape(-1, 2)[loop_v].astype(np.float32).ravel())
    for attr, data in (("hair", hair), ("centre", centre)):
        me.attributes.new(attr, "FLOAT_VECTOR", "POINT").data.foreach_set("vector", data.reshape(-1, 3).astype(np.float32).ravel())
    col = colour(np.repeat(seeds, per), tt.reshape(-1))
    ca = me.color_attributes.new("HairColour", "FLOAT_COLOR", "POINT")
    ca.data.foreach_set("color", np.c_[col, np.ones(len(col))].astype(np.float32).ravel())
    for p in me.polygons:
        p.use_smooth = True
    obj = bpy.data.objects.new(name, me)
    bpy.data.collections["LOD%d" % lod].objects.link(obj)
    rig = bpy.data.objects["PirateRig"]
    obj.vertex_groups.new(name="head").add(list(range(len(me.vertices))), 1.0, "REPLACE")
    obj.parent = rig
    obj.modifiers.new("Armature", "ARMATURE").object = rig
    obj["section"], obj["atlas"], obj["lod"], obj["bake_from"] = "Beard", "", lod, ""
    me.materials.append(hair_material())
    print("HAIR %s: %d hairs, %d vertices, %d triangles" % (name, count, len(me.vertices), len(faces)))
    return obj


def hair_material():
    mat = bpy.data.materials.get("M_Pirate_Beard")
    if mat:
        return mat
    mat = bpy.data.materials.new("M_Pirate_Beard")
    mat.use_nodes = True
    nt = mat.node_tree
    b = nt.nodes["Principled BSDF"]
    vc = nt.nodes.new("ShaderNodeVertexColor")
    vc.layer_name = "HairColour"
    nt.links.new(vc.outputs["Color"], b.inputs["Base Color"])
    b.inputs["Roughness"].default_value = 0.42
    return mat



# ------------------------------------------------------------------------------- the parts
beard = Surface(["HP_Beard"])
hair = Surface(["HP_HairBack"])
brows = Surface(["HP_Brow_L", "HP_Brow_R"], 4)


def is_moustache(p):
    return p[2] > MOUSTACHE_Z and p[1] < -0.085 and abs(p[0]) < 0.07


def beard_flow(p):
    x = p[0]
    if is_moustache(p):
        out = min(abs(x) / 0.055, 1.0)
        return Vector((math.copysign(1.0, x), 0.25, -0.12 - 1.5 * out * out))
    # Cheeks: down and forward; chin: down towards the point of the beard.
    cheek = min(max((p[1] + 0.085) / 0.06, 0.0), 1.0)
    chin = (CHIN_TIP - Vector(p)).normalized() * 0.55 + Vector((0.0, 0.0, -0.75))
    return chin * (1.0 - cheek) + Vector((-0.25 * x / 0.09, -0.55, -1.0)) * cheek


def beard_length(p):
    if is_moustache(p):
        return 0.015 + 0.011 * min(abs(p[0]) / 0.05, 1.0)
    return 0.010 + 0.030 * min(max((1.70 - p[2]) / 0.11, 0.0), 1.0)  # short on the cheeks, long on the chin


def beard_weight(s):
    w = np.ones(len(s.area))
    w[(s.fn[:, 1] > 0.25) & (s.cen[:, 2] < 1.63)] = 0.35            # under the jaw
    w[(s.cen[:, 2] > MOUSTACHE_Z) & (s.cen[:, 1] < -0.085)] = 1.5   # the moustache is thick
    return w


def ponytail_at(c):
    return (c[..., 2] < 1.640) & (c[..., 1] > 0.076) & (np.abs(c[..., 0]) < 0.034)


def hair_flow(p):
    # Combed back and down over the skull, then drawn in to the ribbon (upwards, at the nape).
    to = KNOT - Vector(p)
    near = min(max(1.0 - to.length / 0.09, 0.0), 1.0)
    return to.normalized() * (0.65 + 0.6 * near) + Vector((0.0, 0.15, -0.45)) * (1.0 - near)


def skull_roots():
    """The bare strip of scalp between the hair and the hat, behind the ears."""
    me = bpy.data.objects["HP_Head"].data
    pts = [(p.center[:], p.normal[:]) for p in me.polygons
           if 1.758 < p.center[2] < 1.803 and p.center[1] > 0.022 + 0.3 * max(0.0, abs(p.center[0]) - 0.07) and p.normal[2] < 0.75]
    return np.array([p for p, _ in pts]), np.array([n for _, n in pts])


PARTS = [
    Part("BeardStrands", beard, {0: 8200, 1: 2400}, beard_flow, beard_length, beard_weight, free=lambda p: p[2] < 1.522, locks=190),
    Part("HairStrands", hair, {0: 7000, 1: 1900}, hair_flow, lambda p: 0.050,
         lambda s: ((s.cls == pc.CLS_HAIR) & ~ponytail_at(s.cen)).astype(float), stiff=True, locks=150, pull=0.6,
         lift=(0.0001, 0.0017), yaw=6.0, curl=0.0007, strays=0.025, extra_roots=skull_roots()),
    Part("PonytailStrands", hair, {0: 1300, 1: 380}, lambda p: Vector((-6.0 * p[0], 5.0 * (0.106 - p[1]), -1.0)), lambda p: 0.026 + 0.5 * max(0.0, p[2] - 1.60),
         lambda s: ((s.cls == pc.CLS_HAIR) & ponytail_at(s.cen)) * (1.0 + 3.0 * (s.cen[:, 2] > 1.615)), free=lambda p: p[2] < 1.584, locks=34, pull=0.55,
         lift=(0.0002, 0.0024), yaw=7.0, curl=0.0012, strays=0.05),
    Part("BrowStrands", brows, {0: 620, 1: 200}, lambda p: Vector((math.copysign(1.0, p[0]), 0.3, 0.55 - 1.0 * min(abs(p[0]) / 0.05, 1.0))), lambda p: 0.0105,
         lambda s: np.ones(len(s.area)), stiff=True, locks=26, pull=0.35, lift=(0.0002, 0.0022), yaw=13.0, curl=0.0005, strays=0.08, depth=0.0025),
]
rng = np.random.default_rng(7)
for index, part in enumerate(PARTS):
    guides, guide_roots = grow(part, part.locks, SEGMENTS[0], 11 + 100 * index)
    for lod in (0, 1):
        segs, count = SEGMENTS[lod], part.count[lod]
        curves, roots = grow(part, count, segs, 20 + lod + 100 * index)
        x0, x1 = np.linspace(0, 1, SEGMENTS[0] + 1), np.linspace(0, 1, segs + 1)
        g = np.stack([[np.interp(x1, x0, gc[:, k]) for k in range(3)] for gc in guides]).transpose(0, 2, 1)
        gather(curves, roots, g, guide_roots, part.pull)
        ribbons(part.name + ("_LOD%d" % lod if lod else ""), part, curves, rng.random(count), WIDTH[lod], lod)

# ------------------------------------------------------------------------------- the undercoats
ribbon_bvh, ribbon_cls = hair.bvh, hair.cls
for name, sink in (("Beard", 0.0032), ("HairBack", 0.0024), ("Brow_L", 0.0026), ("Brow_R", 0.0026)):
    for o in (bpy.data.objects[name], bpy.data.objects[name + "_LOD1"]):
        me = o.data
        n = len(me.vertices)
        if "co0" not in me.attributes:
            orig = np.empty(n * 3, np.float32)
            me.vertices.foreach_get("co", orig)
            me.attributes.new("co0", "FLOAT_VECTOR", "POINT").data.foreach_set("vector", orig)
        orig = np.empty(n * 3, np.float32)
        me.attributes["co0"].data.foreach_get("vector", orig)
        me.vertices.foreach_set("co", orig)
        me.update()
        nr = np.empty(n * 3, np.float32)
        me.vertex_normals.foreach_get("vector", nr)
        nr = nr.reshape(-1, 3)
        p0 = orig.reshape(-1, 3).astype(np.float64)
        # The ponytail's ribbon stays, standing a little proud of the hair.
        tie = np.zeros(n, bool)
        if name == "HairBack":
            tie = np.array([ribbon_cls[ribbon_bvh.find_nearest(Vector(c))[2]] == pc.CLS_SATIN for c in p0])
        p = np.where(tie[:, None], p0 + nr * 0.0012, p0 - nr * sink)
        edges = np.array([e.vertices for e in me.edges])
        deg = np.bincount(edges.ravel(), minlength=n)
        for _ in range(4):                        # smooth out the sculpted strands
            acc = np.zeros_like(p)
            np.add.at(acc, edges[:, 0], p[edges[:, 1]])
            np.add.at(acc, edges[:, 1], p[edges[:, 0]])
            p = np.where(tie[:, None], p, 0.5 * p + 0.5 * acc / np.maximum(deg, 1)[:, None])
        me.vertices.foreach_set("co", p.astype(np.float32).ravel())
        me.update()
bpy.ops.wm.save_mainfile(compress=True)
print("STAGE4 saved")
