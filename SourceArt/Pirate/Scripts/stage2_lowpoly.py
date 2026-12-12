"""Stage 2: Work/HP.blend -> Work/LP.blend: the game model, remade in Blender.

- The high poly is split into named parts (collection HighPoly, kept for baking).
- Every part gets a game-resolution copy (Decimate), except:
  * Coat: cut at the waist; the skirt below is rebuilt as a clean quad cloth panel (CoatSkirt, with a lining
    shell and rolled edges) projected onto the old coat surface, plus a coarse simulation mesh (CoatSim)
    whose "MaxDistance" group says how far each point may swing (0 = follows the skeleton).
  * Trousers: rebuilt from Manny's hips and legs, pushed out to the old trouser surface (the old one had
    holes wherever the coat covered it, which a moving skirt would show).
- UVs: Smart UV Project per part, the skirt is unwrapped from its grid; then two atlases (Body, Coat) packed.
- LOD1/LOD2: decimated copies; the skirt is regenerated at lower resolution on the same UV layout.

blender --background --factory-startup --python stage2_lowpoly.py
"""
import math
import os
import sys

import bmesh
import bpy
import mathutils
import numpy as np
from mathutils.bvhtree import BVHTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

Z_COAT_CUT = 0.962       # upper coat ends here (overlaps the skirt top)
Z_SKIRT_TOP = 0.975      # skirt starts here
SKIRT_THICK = 0.006      # wool thickness
SKIRT_INSET = 0.003      # skirt tucked under the upper coat where they overlap
CLOTH_RES = {0: (64, 36), 1: (32, 18), 2: (16, 9)}
SIM_RES = (20, 14)
CLOTH_START = 0.28         # share of the skirt's height (from the top) that stays with the hips: down to the pocket flaps
LOD_RATIO = {1: 0.35, 2: 0.12}

# Faces per part at LOD0.
BUDGET = {
    "Coat": 14000, "Head": 12000, "Hat": 9000, "Torso": 5000, "Boots": 4500, "HairBack": 8000, "Beard": 7000,
    "Hand": 5500, "Kerchief": 3000, "Baldric": 2500, "Pistol": 3000, "Belt": 1800, "Hilt": 3000, "Scabbard": 2200,
    "EyePatch": 1500, "PocketFlap": 1200, "BeltBuckle": 1000, "StrapBuckle": 900, "ShoeBuckle": 700, "Earring": 600,
    "Eye": 1000, "Brow": 400, "Button": 200, "BeltKeeper": 200,
}
COAT_ATLAS = ("Coat", "Button", "CoatSkirt", "CoatSkirtLining", "PocketFlap")
SKIRT_SECTION = ("CoatSkirt", "CoatSkirtLining", "PocketFlap")
# UV density relative to the rest of its atlas.
UV_SCALE = {"Head": 2.2, "Eye": 2.5, "Hand": 1.5, "Beard": 1.3, "Brow": 1.3, "EyePatch": 1.3, "Earring": 1.5,
            "CoatSkirtLining": 0.35, "Boots": 0.8, "Trousers": 0.6}


def base(name):
    return name.split("_")[0]


# --------------------------------------------------------------------------------------------- utilities
def arrays(obj):
    me = obj.data
    co = np.empty(len(me.vertices) * 3, np.float32)
    me.vertices.foreach_get("co", co)
    return co.reshape(-1, 3)


def face_data(obj):
    me = obj.data
    n = len(me.polygons)
    cen = np.empty(n * 3, np.float32)
    me.polygons.foreach_get("center", cen)
    cls = np.zeros(n, np.int32)
    if "cls" in me.attributes:
        me.attributes["cls"].data.foreach_get("value", cls)
    return cen.reshape(-1, 3), cls


def copy_object(src, name, col):
    new = src.copy()
    new.data = src.data.copy()
    new.name = name
    new.data.name = name
    col.objects.link(new)
    for m in list(new.modifiers):
        new.modifiers.remove(m)
    return new


def keep_faces(obj, mask):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    bm.faces.ensure_lookup_table()
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if not mask[f.index]], context="FACES")
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context="VERTS")
    bm.to_mesh(obj.data)
    bm.free()


def apply_modifier(obj, mod):
    pc.set_active(obj)
    bpy.ops.object.modifier_apply(modifier=mod.name)


def decimate(obj, target):
    n = len(obj.data.polygons)
    if n <= target:
        return
    mod = obj.modifiers.new("Decimate", "DECIMATE")
    mod.ratio = target / n
    mod.use_collapse_triangulate = True
    apply_modifier(obj, mod)


def strip_attributes(obj):
    me = obj.data
    for uv in list(me.uv_layers):
        me.uv_layers.remove(uv)
    for c in list(me.color_attributes):
        me.color_attributes.remove(c)
    if "cls" in me.attributes:
        me.attributes.remove(me.attributes["cls"])
    me.materials.clear()


def bind(obj, rig):
    obj.parent = rig
    obj.matrix_parent_inverse = mathutils.Matrix()
    for m in list(obj.modifiers):
        if m.type == "ARMATURE":
            obj.modifiers.remove(m)
    mod = obj.modifiers.new("Armature", "ARMATURE")
    mod.object = rig


def transfer_weights(dst, src):
    for g in src.vertex_groups:
        if g.name not in dst.vertex_groups:
            dst.vertex_groups.new(name=g.name)
    mod = dst.modifiers.new("Weights", "DATA_TRANSFER")
    mod.object = src
    mod.use_vert_data = True
    mod.data_types_verts = {"VGROUP_WEIGHTS"}
    mod.vert_mapping = "POLYINTERP_NEAREST"
    mod.layers_vgroup_select_src = "ALL"
    mod.layers_vgroup_select_dst = "NAME"
    dst.modifiers.move(len(dst.modifiers) - 1, 0)
    apply_modifier(dst, mod)


def median1d(a, k):
    pad = k // 2
    ap = np.pad(a, pad, mode="edge")
    return np.median(np.lib.stride_tricks.sliding_window_view(ap, k), axis=-1)


def smooth1d(a, k):
    if k <= 1:
        return a
    pad = k // 2
    ap = np.pad(a, pad, mode="edge")
    return np.convolve(ap, np.ones(k) / k, mode="valid")


# --------------------------------------------------------------------------------------------- classify
def classify(obj):
    cen, cls = face_data(obj)
    co = arrays(obj)
    x, y, z = co.mean(0)
    mn, mx = co.min(0), co.max(0)
    h = np.bincount(cls, minlength=11) / max(1, len(cls))
    side = "L" if x > 0 else "R"
    n = len(cls)
    if h[pc.CLS_FELT] > 0.2:
        return "Hat"
    if h[pc.CLS_WOOL] + h[pc.CLS_BRAID] > 0.6:
        return "Coat" if n > 20000 else "PocketFlap_" + side
    if h[pc.CLS_SKIN] > 0.8:
        return "Head" if z > 1.4 else "Hand_" + side
    if h[pc.CLS_HAIR] > 0.8:
        if n > 15000:
            return "HairBack" if y > 0.03 else "Beard"
        return "Brow_" + side
    if h[pc.CLS_COTTON] > 0.8:
        return "Kerchief" if z > 1.4 else "HipScrap_" + side
    if h[pc.CLS_LEATHER] > 0.3 and h[pc.CLS_COTTON] > 0.2:
        return "Body"
    if h[pc.CLS_WOOD] > 0.2:
        return "Pistol" if x < 0 else "Hilt"
    if h[pc.CLS_LEATHER] > 0.5 and h[pc.CLS_METAL] > 0.2:
        return "Scabbard"
    if h[pc.CLS_LEATHER] > 0.9:
        if z > 1.6:
            return "EyePatch"
        if mx[2] - mn[2] > 0.4:
            return "Baldric"
        if mx[0] - mn[0] > 0.3:
            return "Belt"
        return "BeltKeeper"
    if h[pc.CLS_METAL] > 0.9:
        if z < 0.2:
            return "ShoeBuckle_" + side
        if z > 1.6:
            return "Earring"
        if abs(x) < 0.01 and n > 3000:
            return "BeltBuckle"
        if n >= 4000:
            return "StrapBuckle"
        return "Button"
    if h[pc.CLS_SMOOTH] > 0.8:
        return "Eye"
    return "Misc"


# --------------------------------------------------------------------------------------------- skirt
class SkirtField:
    """The old coat's outer surface below the waist as radius r(theta, z) around a vertical axis.
    theta = 0 is the back (+Y), +90 the pirate's left (+X), +-180 the open front."""

    def __init__(self, coat):
        self.bvh = BVHTree.FromObject(coat, bpy.context.evaluated_depsgraph_get())
        co = arrays(coat)
        sel = (co[:, 2] > 0.5) & (co[:, 2] < 0.95)
        self.cy = 0.5 * (co[sel, 1].min() + co[sel, 1].max())
        self.dt = 0.5
        self.dz = 0.0025
        self.thetas = np.arange(-180.0, 180.0 + 1e-6, self.dt)
        self.zs = np.arange(Z_SKIRT_TOP, 0.40, -self.dz)
        nz, nt = len(self.zs), len(self.thetas)
        R = np.full((nz, nt), np.nan)
        out = 0.6
        for zi, z in enumerate(self.zs):
            for ti, t in enumerate(self.thetas):
                d = self.dir(t)
                o = mathutils.Vector((0.0, self.cy, z)) + d * out
                loc, n, _, dist = self.bvh.ray_cast(o, -d, out - 0.03)
                if loc is not None and n.dot(d) > 0.1 and out - dist < 0.33:
                    R[zi, ti] = out - dist
        # Drop rays that hit something other than the outer surface.
        for zi in range(nz):
            row = R[zi]
            src = row.copy()
            for ti in np.nonzero(~np.isnan(src))[0]:
                win = src[max(0, ti - 45):ti + 46]
                if abs(src[ti] - np.nanmedian(win)) > 0.018:
                    R[zi, ti] = np.nan
        valid = ~np.isnan(R)
        # Hem: lowest hit per column; the back vent column borrows from its neighbours.
        hem = np.array([self.zs[np.nonzero(valid[:, ti])[0].max()] if valid[:, ti].any() else np.nan for ti in range(nt)])
        mid = np.abs(self.thetas) <= 4.0
        side = (np.abs(self.thetas) > 4.0) & (np.abs(self.thetas) <= 8.0)
        hem[mid] = np.nanmean(hem[side])
        # Near the open front the edges slant, so a column there ends early at the edge, not at the hem.
        hem[np.abs(self.thetas) > 126.0] = np.nan
        ok = ~np.isnan(hem)
        hem = np.interp(self.thetas, self.thetas[ok], hem[ok])
        self.hem = smooth1d(hem, 7)
        # Vent top: where the back seam closes.
        c0 = np.argmin(np.abs(self.thetas))
        col = valid[:, c0 - 1:c0 + 2].any(axis=1)
        lowest_closed = np.nonzero(col)[0].max()
        self.vent_top = self.zs[lowest_closed] + 0.005
        # Front edges per row: first hit coming round from the front centre.
        left, right = np.zeros(nz), np.zeros(nz)
        pos = np.nonzero(self.thetas >= 0)[0]
        neg = np.nonzero(self.thetas <= 0)[0]
        for zi in range(nz):
            hits_l = [ti for ti in pos[::-1] if valid[zi, ti]]
            hits_r = [ti for ti in neg if valid[zi, ti]]
            left[zi] = self.thetas[hits_l[0]] - 0.3 if hits_l else np.nan
            right[zi] = self.thetas[hits_r[0]] + 0.3 if hits_r else np.nan
        for a in (left, right):
            ok = ~np.isnan(a)
            a[:] = np.interp(np.arange(nz), np.nonzero(ok)[0], a[ok])
            a[:] = median1d(a, 21)
        self.left, self.right = smooth1d(left, 9), smooth1d(right, 9)
        # Fill: below each column's hem copy the hem value, then interpolate across theta inside the edges.
        for ti in range(nt):
            hz = int(round((Z_SKIRT_TOP - self.hem[ti]) / self.dz))
            colv = R[:, ti]
            okz = np.nonzero(~np.isnan(colv[:hz + 1]))[0]
            if len(okz):
                colv[hz + 1:] = colv[okz.max()]
        for zi in range(nz):
            row = R[zi]
            ok = ~np.isnan(row)
            if ok.sum() >= 2:
                R[zi] = np.interp(self.thetas, self.thetas[ok], row[ok])
        self.R = R
        print("SKIRT field: centre y %.3f, vent top %.3f, hem %.3f..%.3f, front edges at top %.1f/%.1f, at hem %.1f/%.1f"
              % (self.cy, self.vent_top, self.hem.min(), self.hem.max(), self.right[0], self.left[0], self.right[-1], self.left[-1]))

    @staticmethod
    def dir(t):
        a = math.radians(t)
        return mathutils.Vector((math.sin(a), math.cos(a), 0.0))

    def edge(self, z, left):
        zi = np.clip((Z_SKIRT_TOP - z) / self.dz, 0, len(self.zs) - 1)
        return np.interp(zi, np.arange(len(self.zs)), self.left if left else self.right)

    def hem_at(self, t):
        return np.interp(t, self.thetas, self.hem)

    def radius(self, t, z):
        # The coat's front edges curl inwards: the last 2 degrees keep the radius just inside the edge.
        t = min(max(t, self.edge(z, False) + 2.0), self.edge(z, True) - 2.0)
        zi = np.clip((Z_SKIRT_TOP - z) / self.dz, 0, len(self.zs) - 1.001)
        ti = np.clip((t + 180.0) / self.dt, 0, len(self.thetas) - 1.001)
        z0, t0 = int(zi), int(ti)
        fz, ft = zi - z0, ti - t0
        R = self.R
        return ((R[z0, t0] * (1 - ft) + R[z0, t0 + 1] * ft) * (1 - fz) + (R[z0 + 1, t0] * (1 - ft) + R[z0 + 1, t0 + 1] * ft) * fz)

    def point(self, t, z):
        return mathutils.Vector((0.0, self.cy, z)) + self.dir(t) * float(self.radius(t, z))


def build_skirt_grid(field, nh, nr, gap_deg):
    """Grid points for both halves of the skirt. Returns dict key (half, i, j) -> (pos, u, v) with shared
    centre-back points above the vent."""
    pts = {}
    for j in range(nr + 1):
        v = j / nr
        for half in ("R", "L"):
            for i in range(nh + 1):
                f = i / nh
                z = Z_SKIRT_TOP - v * (Z_SKIRT_TOP - float(np.mean(field.hem)))
                t = 0.0
                for _ in range(4):
                    split = z < field.vent_top
                    g = gap_deg if split else 0.0
                    if half == "R":
                        t = field.edge(z, False) + f * (-g - field.edge(z, False))
                    else:
                        t = g + f * (field.edge(z, True) - g)
                    z = Z_SKIRT_TOP - v * (Z_SKIRT_TOP - field.hem_at(t))
                u = 0.5 * f if half == "R" else 0.5 + 0.5 * f
                pts[(half, i, j)] = (field.point(t, z), u, v, t, z)
    return pts


def skirt_meshes(field, nh, nr, gap_deg, name, col, with_lining=True):
    pts = build_skirt_grid(field, nh, nr, gap_deg)

    def split(j):
        return pts[("R", nh, j)][4] < field.vent_top

    def key(half, i, j):
        if half == "L" and i == 0 and not split(j):
            return ("R", nh, j)
        return (half, i, j)

    keys = sorted({key(h, i, j) for (h, i, j) in pts})
    index = {k: n for n, k in enumerate(keys)}
    P = [pts[k][0] for k in keys]
    quads = []
    for half in ("R", "L"):
        for j in range(nr):
            for i in range(nh):
                quads.append([index[key(half, i, j)], index[key(half, i, j + 1)], index[key(half, i + 1, j + 1)], index[key(half, i + 1, j)]])
    # Normals from the grid, pointing away from the axis.
    N = [mathutils.Vector() for _ in P]
    for q in quads:
        a, b, c, d = (P[k] for k in q)
        n = (c - a).cross(d - b)
        for k in q:
            N[k] += n
    flip = False
    for k, p in enumerate(P):
        if N[k].length > 0:
            N[k].normalize()
    radial = (P[quads[len(quads) // 2][0]] - mathutils.Vector((0.0, field.cy, P[quads[len(quads) // 2][0]].z))).normalized()
    if N[quads[len(quads) // 2][0]].dot(radial) < 0:
        flip = True
        N = [-n for n in N]
        quads = [q[::-1] for q in quads]
    # Tuck the top under the upper coat.
    for k, p in enumerate(P):
        if p.z > Z_COAT_CUT - 0.006:
            P[k] = p - N[k] * SKIRT_INSET
    uvs = {index[k]: (pts[k][1], pts[k][2]) for k in keys}
    for (h, i, j), k in ((kk, index[key(*kk)]) for kk in pts):
        if split(j) and i == (nh if h == "R" else 0):
            uvs[k] = (0.5 + (0.0015 if h == "L" else -0.0015), pts[(h, i, j)][2])

    # Boundary edges (used once) -> rolled edges between outer and lining shells.
    count = {}
    for q in quads:
        for e in range(4):
            a, b = q[e], q[(e + 1) % 4]
            count[(min(a, b), max(a, b))] = count.get((min(a, b), max(a, b)), 0) + (1 if a < b else -1) * 0 + 1
    directed = []
    for q in quads:
        for e in range(4):
            a, b = q[e], q[(e + 1) % 4]
            if count[(min(a, b), max(a, b))] == 1:
                directed.append((a, b))

    nv = len(P)
    # Outer + rolled edges object.
    me = bpy.data.meshes.new(name)
    verts = [tuple(p) for p in P] + ([tuple(P[k] - N[k] * SKIRT_THICK) for k in range(nv)] if with_lining else [])
    faces = list(quads)
    rim_faces = []
    if with_lining:
        for a, b in directed:
            rim_faces.append([b, a, a + nv, b + nv])
        faces += rim_faces
    me.from_pydata(verts, [], faces)
    me.update()
    uv = me.uv_layers.new(name="UVMap")
    param = me.uv_layers.new(name="Param")
    for poly in me.polygons:
        for li, vi in zip(poly.loop_indices, poly.vertices):
            src = vi if vi < nv else vi - nv
            uv.data[li].uv = uvs[src]
            param.data[li].uv = uvs[src]
    me.shade_smooth() if hasattr(me, "shade_smooth") else None
    obj = bpy.data.objects.new(name, me)
    col.objects.link(obj)
    lining = None
    if with_lining:
        lm = bpy.data.meshes.new(name + "Lining")
        lm.from_pydata([tuple(P[k] - N[k] * SKIRT_THICK) for k in range(nv)], [], [q[::-1] for q in quads])
        lm.update()
        luv = lm.uv_layers.new(name="UVMap")
        lparam = lm.uv_layers.new(name="Param")
        for poly in lm.polygons:
            for li, vi in zip(poly.loop_indices, poly.vertices):
                luv.data[li].uv = (uvs[vi][0] + 2.0, uvs[vi][1])
                lparam.data[li].uv = uvs[vi]
        lining = bpy.data.objects.new(name.replace("CoatSkirt", "CoatSkirtLining"), lm)
        col.objects.link(lining)
    for o in (obj, lining):
        if o:
            for p in o.data.polygons:
                p.use_smooth = True
    return obj, lining, pts


# --------------------------------------------------------------------------------------------- trousers
def build_trousers(col, sources, field):
    bpy.ops.import_scene.fbx(filepath=os.path.join(pc.FROM_UNREAL, "Manny.fbx"))
    imported = [o for o in bpy.context.selected_objects]
    manny = next(o for o in imported if o.type == "MESH")
    mw = manny.matrix_world.copy()
    manny.parent = None
    manny.matrix_world = mw
    for o in imported:
        if o != manny:
            bpy.data.objects.remove(o)
    pc.move_to_collection(manny, col)
    pc.set_active(manny)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    for m in list(manny.modifiers):
        manny.modifiers.remove(m)
    manny.name = manny.data.name = "Trousers"
    mme = manny.data
    while len(mme.uv_layers) > 1:
        mme.uv_layers.remove(mme.uv_layers[-1])
    if mme.uv_layers:
        mme.uv_layers[0].name = "UVMap"
    for c in list(mme.color_attributes):
        mme.color_attributes.remove(c)
    mme.materials.clear()
    bm = bmesh.new()
    bm.from_mesh(manny.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    keep = lambda v: 0.425 < v.co.z < 1.045 and abs(v.co.x) < 0.26
    bmesh.ops.delete(bm, geom=[f for f in bm.faces if not all(keep(v) for v in f.verts)], context="FACES")
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context="VERTS")
    bm.to_mesh(manny.data)
    bm.free()
    # Manny is built from separate armour plates: fuse them into one smooth surface, keep his skin weights.
    weights = copy_object(manny, "_mannyweights", col)
    bm = bmesh.new()
    bm.from_mesh(manny.data)
    bmesh.ops.holes_fill(bm, edges=[e for e in bm.edges if e.is_boundary], sides=0)
    bm.to_mesh(manny.data)
    bm.free()
    for g in list(manny.vertex_groups):
        manny.vertex_groups.remove(g)
    manny.data.remesh_voxel_size = 0.011
    manny.data.use_remesh_fix_poles = True
    pc.set_active(manny)
    bpy.ops.object.voxel_remesh()
    # Close the gaps between the plates: swell, fuse, shrink back.
    for strength in (0.016, -0.016):
        mod = manny.modifiers.new("Swell", "DISPLACE")
        mod.strength = strength
        mod.mid_level = 0.0
        apply_modifier(manny, mod)
        if strength > 0:
            manny.data.remesh_voxel_size = 0.011
            pc.set_active(manny)
            bpy.ops.object.voxel_remesh()
    bm = bmesh.new()
    bm.from_mesh(manny.data)
    geom = lambda: bm.verts[:] + bm.edges[:] + bm.faces[:]
    bmesh.ops.bisect_plane(bm, geom=geom(), dist=1e-6, plane_co=(0, 0, 1.005), plane_no=(0, 0, 1), clear_outer=True)
    bmesh.ops.bisect_plane(bm, geom=geom(), dist=1e-6, plane_co=(0, 0, 0.44), plane_no=(0, 0, 1), clear_inner=True)
    # Keep only the outer shell of each leg/hip (drop any inner cavity left by the plates).
    bm.to_mesh(manny.data)
    bm.free()
    mod = manny.modifiers.new("Smooth", "SMOOTH")
    mod.factor = 0.5
    mod.iterations = 14
    apply_modifier(manny, mod)
    for layer in list(manny.data.uv_layers):
        manny.data.uv_layers.remove(layer)

    # Old trouser surface (cotton below the belt) to push Manny out to.
    verts, polys = [], []
    for src in sources:
        cen, cls = face_data(src)
        co = arrays(src)
        base_i = len(verts)
        verts += [tuple(c) for c in co]
        for p, c, k in zip(src.data.polygons, cen, cls):
            if k == pc.CLS_COTTON and c[2] < 1.0:
                polys.append([base_i + v for v in p.vertices])
    bvh = BVHTree.FromPolygons(verts, polys)
    bm = bmesh.new()
    bm.from_mesh(manny.data)
    bm.normal_update()
    bm.verts.ensure_lookup_table()
    nv = len(bm.verts)
    off = np.full(nv, np.nan)
    for v in bm.verts:
        o = v.co - v.normal * 0.004
        loc, n, _, dist = bvh.ray_cast(o, v.normal, 0.034)
        if loc is not None and n.dot(v.normal) > 0.3:
            off[v.index] = dist - 0.004
    known = ~np.isnan(off)
    print("TROUSERS verts %d, matched to old trousers %d" % (nv, known.sum()))
    edges = np.array([(e.verts[0].index, e.verts[1].index) for e in bm.edges])
    val = np.where(known, off, 0.015)
    for it in range(400):
        acc = np.zeros(nv)
        cnt = np.zeros(nv)
        np.add.at(acc, edges[:, 0], val[edges[:, 1]])
        np.add.at(acc, edges[:, 1], val[edges[:, 0]])
        np.add.at(cnt, edges[:, 0], 1)
        np.add.at(cnt, edges[:, 1], 1)
        avg = acc / np.maximum(cnt, 1)
        val = np.where(known, val, avg) if it < 250 else 0.5 * val + 0.5 * avg
    val = np.clip(val, 0.004, 0.015)
    zs = np.array([v.co.z for v in bm.verts])
    taper = np.clip((zs - 0.445) / 0.11, 0.0, 1.0)
    val = 0.002 + (val - 0.002) * taper * taper * (3 - 2 * taper)
    for v in bm.verts:
        v.co = v.co + v.normal * float(val[v.index])
    # Keep clear of the skirt lining so the cloth has room (and nothing pokes through at rest).
    co = np.array([v.co for v in bm.verts])
    delta = np.zeros_like(co)
    for k, p in enumerate(co):
        if p[2] < float(field.hem.min()) - 0.02:
            continue
        dx, dy = p[0], p[1] - field.cy
        rho = math.hypot(dx, dy)
        t = math.degrees(math.atan2(dx, dy))
        zc = min(p[2], Z_SKIRT_TOP)
        # Only where the coat covers them (fading out towards its open front).
        cover = np.clip((min(abs(field.edge(zc, True)), abs(field.edge(zc, False))) - 4.0 - abs(t)) / 18.0, 0.0, 1.0)
        if cover <= 0.0:
            continue
        # Just inside the lining on the legs, well inside at the hips (the coat and the hips bend differently).
        r = float(field.radius(t, zc))
        hips = np.clip((p[2] - 0.74) / 0.14, 0.0, 1.0)
        limit = (1.0 - hips) * (r - SKIRT_THICK - 0.014) + hips * 0.83 * r
        if rho > limit > 0.02:
            delta[k] = cover * (limit / rho - 1.0) * np.array([dx, dy, 0.0])
    moved = np.abs(delta).sum(1) > 0
    for it in range(25):
        acc = np.zeros_like(delta)
        cnt = np.zeros(nv)
        np.add.at(acc, edges[:, 0], delta[edges[:, 1]])
        np.add.at(acc, edges[:, 1], delta[edges[:, 0]])
        np.add.at(cnt, edges[:, 0], 1)
        np.add.at(cnt, edges[:, 1], 1)
        avg = acc / np.maximum(cnt, 1)[:, None]
        delta = np.where(moved[:, None], delta, avg) if it < 15 else 0.5 * delta + 0.5 * avg
    print("TROUSERS pulled in under the skirt: %d verts" % moved.sum())
    for v in bm.verts:
        v.co = v.co + mathutils.Vector(delta[v.index])
    bm.to_mesh(manny.data)
    bm.free()
    for p in manny.data.polygons:
        p.use_smooth = True
    mod = manny.modifiers.new("Smooth", "SMOOTH")
    mod.factor = 0.5
    mod.iterations = 8
    apply_modifier(manny, mod)
    decimate(manny, 3600)
    transfer_weights(manny, weights)
    bpy.data.objects.remove(weights)
    return manny


# --------------------------------------------------------------------------------------------- main
bpy.ops.wm.open_mainfile(filepath=os.path.join(pc.WORK, "HP.blend"))
rig = bpy.data.objects["PirateRig"]
hp = bpy.data.objects["HP"]
pc.set_active(hp)
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_all(action="SELECT")
bpy.ops.mesh.separate(type="LOOSE")
bpy.ops.object.mode_set(mode="OBJECT")

hp_col = pc.ensure_collection("HighPoly", hide=True)
lod_cols = {0: pc.ensure_collection("LOD0"), 1: pc.ensure_collection("LOD1"), 2: pc.ensure_collection("LOD2")}
sim_col = pc.ensure_collection("Sim")
pc.move_to_collection(rig, pc.ensure_collection("Rig"))
for l in (1, 2):
    lod_cols[l].hide_render = True

seen = {}
hps = {}
for o in [o for o in bpy.data.objects if o.type == "MESH"]:
    n = classify(o)
    if n in ("Button", "Misc"):
        seen[n] = seen.get(n, 0) + 1
        n = "%s_%02d" % (n, seen[n])
    o.name = o.data.name = "HP_" + n
    pc.move_to_collection(o, hp_col)
    hps[n] = o
print("PARTS", sorted(hps))

lp = {}


def make_part(name, src, budget, mask=None):
    o = copy_object(src, name, lod_cols[0])
    if mask is not None:
        keep_faces(o, mask(o))
    decimate(o, budget)
    strip_attributes(o)
    for p in o.data.polygons:
        p.use_smooth = True
    o["bake_from"] = src.name
    lp[name] = o
    return o


for n, src in sorted(hps.items()):
    b = base(n)
    if b in ("Coat", "Body", "HipScrap", "Misc"):
        continue
    make_part(n, src, BUDGET[b])

# Torso (shirt, chest, neck) and boots from the old body; the trousers between are rebuilt.
cen, cls = face_data(hps["Body"])
make_part("Torso", hps["Body"], BUDGET["Torso"], lambda o: face_data(o)[0][:, 2] > 0.985)
make_part("Boots", hps["Body"], BUDGET["Boots"], lambda o: (face_data(o)[0][:, 2] < 0.6) & (face_data(o)[1] != pc.CLS_COTTON))
# Upper coat: the old coat above the waist.
coat = copy_object(hps["Coat"], "Coat", lod_cols[0])
bm = bmesh.new()
bm.from_mesh(coat.data)
bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], dist=1e-6, plane_co=(0, 0, Z_COAT_CUT), plane_no=(0, 0, 1), clear_inner=True)
bm.to_mesh(coat.data)
bm.free()
decimate(coat, BUDGET["Coat"])
strip_attributes(coat)
for p in coat.data.polygons:
    p.use_smooth = True
coat["bake_from"] = hps["Coat"].name
lp["Coat"] = coat

# Skirt (cloth) and its simulation mesh.
field = SkirtField(hps["Coat"])
trousers = build_trousers(lod_cols[0], [hps["Body"]] + [o for k, o in hps.items() if k.startswith("HipScrap")], field)
trousers["bake_from"] = ""
lp["Trousers"] = trousers
skirt, lining, _ = skirt_meshes(field, *CLOTH_RES[0], 0.6, "CoatSkirt", lod_cols[0])
skirt["bake_from"] = hps["Coat"].name
lining["bake_from"] = ""
lp["CoatSkirt"], lp["CoatSkirtLining"] = skirt, lining
sim, _, sim_pts = skirt_meshes(field, *SIM_RES, 0.3, "CoatSim", sim_col, with_lining=False)
sim.data.uv_layers.remove(sim.data.uv_layers["UVMap"])
g = sim.vertex_groups.new(name="MaxDistance")
for v in sim.data.vertices:
    z = v.co.z
    hz = float(np.mean(field.hem))
    t = (Z_SKIRT_TOP - z) / (Z_SKIRT_TOP - hz)
    w = 0.0 if t < CLOTH_START else min(1.0, (t - CLOTH_START) / (1.0 - CLOTH_START)) ** 0.85
    g.add([v.index], w, "REPLACE")
print("SKIRT LOD0 %d faces, lining %d, sim %d verts" % (len(skirt.data.polygons), len(lining.data.polygons), len(sim.data.vertices)))

for name, o in list(lp.items()):
    o["section"] = "CoatSkirt" if base(name) in SKIRT_SECTION else ("Coat" if base(name) in COAT_ATLAS else "Pirate")
    o["atlas"] = "Coat" if base(name) in COAT_ATLAS else "Body"
    o["lod"] = 0

def smooth_unwrap(o):
    """Smart UV Project on a smoothed copy (noisy surfaces otherwise shatter into tiny islands), then copy
    the layout back (same topology)."""
    tmp = copy_object(o, "_unwrap", lod_cols[0])
    mod = tmp.modifiers.new("Smooth", "SMOOTH")
    mod.factor = 0.5
    mod.iterations = 15
    apply_modifier(tmp, mod)
    pc.set_active(tmp)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=math.radians(80.0), island_margin=0.003, area_weight=0.0, correct_aspect=True, scale_to_bounds=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    arr = np.empty(len(tmp.data.loops) * 2, np.float32)
    tmp.data.uv_layers["UVMap"].data.foreach_get("uv", arr)
    o.data.uv_layers["UVMap"].data.foreach_set("uv", arr)
    mesh = tmp.data
    bpy.data.objects.remove(tmp)
    bpy.data.meshes.remove(mesh)


# ----------------------------------------------------------------------------------------- UVs and atlases
for name, o in lp.items():
    if base(name) in ("CoatSkirt", "CoatSkirtLining"):
        continue
    if not o.data.uv_layers:
        o.data.uv_layers.new(name="UVMap")
    smooth_unwrap(o)

bpy.context.scene.tool_settings.use_uv_select_sync = True
for atlas in ("Body", "Coat"):
    objs = [o for o in lp.values() if o["atlas"] == atlas]
    for o in bpy.context.scene.objects:
        o.select_set(False)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    try:
        bpy.ops.uv.select_all(action="SELECT")
    except RuntimeError:
        pass
    bpy.ops.uv.average_islands_scale()
    bpy.ops.object.mode_set(mode="OBJECT")
    for o in objs:
        s = UV_SCALE.get(base(o.name), 1.0)
        if s != 1.0:
            uv = o.data.uv_layers["UVMap"].data
            arr = np.empty(len(uv) * 2, np.float32)
            uv.foreach_get("uv", arr)
            arr *= s
            uv.foreach_set("uv", arr)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    try:
        bpy.ops.uv.select_all(action="SELECT")
    except RuntimeError:
        pass
    bpy.ops.uv.pack_islands(rotate=True, rotate_method="ANY", shape_method="CONCAVE", margin_method="FRACTION", margin=0.0018)
    bpy.ops.object.mode_set(mode="OBJECT")
    print("ATLAS", atlas, "packed", len(objs), "objects")


def param_affine(obj):
    """Least-squares map from the Param layer to the packed UVMap (pack_islands only moves/scales/rotates)."""
    me = obj.data
    n = len(me.loops)
    a = np.empty(n * 2, np.float32)
    b = np.empty(n * 2, np.float32)
    me.uv_layers["Param"].data.foreach_get("uv", a)
    me.uv_layers["UVMap"].data.foreach_get("uv", b)
    A = np.c_[a.reshape(-1, 2), np.ones(n)]
    M, *_ = np.linalg.lstsq(A, b.reshape(-1, 2), rcond=None)
    return M


skirt_map = {"CoatSkirt": param_affine(skirt), "CoatSkirtLining": param_affine(lining)}

# ----------------------------------------------------------------------------------------- LODs
for lod in (1, 2):
    for name, o in list(lp.items()):
        if o.get("lod", 0) != 0 or base(name) in ("CoatSkirt", "CoatSkirtLining"):
            continue
        c = copy_object(o, "%s_LOD%d" % (name, lod), lod_cols[lod])
        for k in ("bake_from", "section", "atlas"):
            c[k] = o[k]
        c["lod"] = lod
        decimate(c, max(12, int(len(o.data.polygons) * LOD_RATIO[lod])))
    s, l, _ = skirt_meshes(field, *CLOTH_RES[lod], 0.6 * (2 ** lod), "CoatSkirt_LOD%d" % lod, lod_cols[lod])
    for obj, key in ((s, "CoatSkirt"), (l, "CoatSkirtLining")):
        M = skirt_map[key]
        me = obj.data
        n = len(me.loops)
        a = np.empty(n * 2, np.float32)
        me.uv_layers["Param"].data.foreach_get("uv", a)
        uvs = np.c_[a.reshape(-1, 2), np.ones(n)] @ M
        me.uv_layers["UVMap"].data.foreach_set("uv", uvs.astype(np.float32).ravel())
        obj["section"], obj["atlas"], obj["lod"], obj["bake_from"] = "CoatSkirt", "Coat", lod, ""

# ----------------------------------------------------------------------------------------- weights and rig
for o in [o for o in bpy.data.objects if o.type == "MESH" and not o.name.startswith("HP_")]:
    if base(o.name) in ("CoatSkirt", "CoatSkirtLining", "CoatSim"):
        transfer_weights(o, hps["Coat"])
        pc.follow_legs(o)
    bind(o, rig)
for o in hps.values():
    bind(o, rig)

pc.set_active(rig)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(pc.WORK, "LP.blend"), compress=True)
total = {l: sum(len(o.data.polygons) for o in lod_cols[l].objects) for l in lod_cols}
tris = {l: sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in lod_cols[l].objects) for l in lod_cols}
print("STAGE2 saved; triangles per LOD", tris)
