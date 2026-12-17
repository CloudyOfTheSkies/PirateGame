"""Pirate.blend -> ToUnreal/ (read by the OceanWorld commandlet's -PirateBlender import).

Pirate.json: bone list, sections, LOD files, textures.
Pirate_LODn.bin, little endian, per section in order:
  int32 vertex count, int32 triangle count
  float32 position[nv][3]      Unreal component space, cm
  int32   bone[nv][4]          index into the bone list, -1 = unused
  float32 weight[nv][4]
  float32 maxDistance[nv]      0..1, only meaningful for CoatSim
  int32   vertex[nt][3]        triangle corners (Unreal winding)
  float32 normal[nt][3][3]     per corner
  float32 uv[nt][3][2]         per corner, V flipped for Unreal
  then for each morph target in Pirate.json's "morphs" (stage 5's shape keys), only the vertices it moves:
  int32 count, int32 vertex[count], float32 position delta[count][3] (cm), float32 normal delta[count][3]

blender -b Pirate.blend --python export_unreal.py
"""
import json
import os
import struct
import sys

import bpy
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

# (From Hat on: clothes the game shows or hides, UPirateLookComponent::ApplyClothes. Unreal gives a LOD's sections the
# material slots in order, so every LOD has all of them, and the hairs, which LOD2 hasn't, come last; the import takes
# its slots from this list as Pirate.json gives it.)
SECTIONS = ["Pirate", "Coat", "CoatSkirt", "Hat", "Bandana", "Sash", "Bicorne", "Cap", "HairCap", "Epaulettes", "Waistcoat",
            "Neckerchief", "Cravat", "GloveL", "GloveR", "BootCuffs", "EyePatch", "Earring", "EarringR", "HandL", "Hook",
            "Beard", "CoatSim"]
MORPHS = ["Female", "Heavy", "Thin", "Muscle", "Shave"]
TEX_DIR = os.path.join(pc.ROOT, "Textures")

sk = pc.load_skeleton()
bone_index = {b: i for i, b in enumerate(sk["bones"])}


def to_ue(v, scale=100.0):
    return np.stack([v[:, 0] * scale, -v[:, 1] * scale, v[:, 2] * scale], 1)


def morph_deltas(o, co, mid):
    """Per morph: (position delta in cm, normal delta), every vertex, from the object's shape keys."""
    me = o.data
    nv = len(me.vertices)
    keys = me.shape_keys.key_blocks if me.shape_keys else {}
    out = {}
    base_n = None
    if "Basis" in keys and mid is None:
        base_n = np.array(keys["Basis"].normals_vertex_get(), np.float32).reshape(-1, 3)
    for m in MORPHS:
        if m not in keys:
            out[m] = (np.zeros((nv, 3), np.float32), np.zeros((nv, 3), np.float32))
            continue
        k = np.empty(nv * 3, np.float32)
        keys[m].data.foreach_get("co", k)
        dco = k.reshape(-1, 3) - co
        if mid is not None:
            # Hairs are drawn in to a tenth of their width round their centre line, which moves with them.
            dmid = np.zeros((nv, 3), np.float32)
            if ("centre_" + m) in me.attributes:
                buf = np.empty(nv * 3, np.float32)
                me.attributes["centre_" + m].data.foreach_get("vector", buf)
                dmid = buf.reshape(-1, 3)
            out[m] = (to_ue(0.9 * dmid + 0.1 * dco), np.zeros((nv, 3), np.float32))
        else:
            dn = np.array(keys[m].normals_vertex_get(), np.float32).reshape(-1, 3) - base_n
            out[m] = (to_ue(dco), to_ue(dn, 1.0))
    return out


def collect(objects):
    pos, bones, weights, maxd, tri, nrm, uv = [], [], [], [], [], [], []
    morphs = {m: ([], []) for m in MORPHS}
    base = 0
    for o in objects:
        me = o.data
        nv = len(me.vertices)
        co = np.empty(nv * 3, np.float32)
        me.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        hair = None
        mid = None
        raw = co.copy()
        if "hair" in me.attributes:
            # Hairs: ribbons drawn in to a hair's breadth (the material widens them towards the camera), with the
            # direction of the hair for a normal.
            hair, mid = np.empty(nv * 3, np.float32), np.empty(nv * 3, np.float32)
            me.attributes["hair"].data.foreach_get("vector", hair)
            me.attributes["centre"].data.foreach_get("vector", mid)
            hair = hair.reshape(-1, 3)
            mid = mid.reshape(-1, 3)
            co = mid + 0.1 * (co - mid)
        for m, (dp, dn) in morph_deltas(o, raw, mid).items():
            morphs[m][0].append(dp)
            morphs[m][1].append(dn)
        pos.append(np.stack([co[:, 0] * 100, -co[:, 1] * 100, co[:, 2] * 100], 1))
        gmap = {g.index: bone_index[g.name] for g in o.vertex_groups if g.name in bone_index}
        mdg = o.vertex_groups.get("MaxDistance")
        b = np.full((nv, 4), -1, np.int32)
        w = np.zeros((nv, 4), np.float32)
        md = np.zeros(nv, np.float32)
        for v in me.vertices:
            infl = sorted(((g.weight, gmap[g.group]) for g in v.groups if g.group in gmap and g.weight > 0.001), reverse=True)[:4]
            s = sum(x[0] for x in infl)
            if s > 0:
                for k, (wt, bi) in enumerate(infl):
                    b[v.index, k] = bi
                    w[v.index, k] = wt / s
            else:
                b[v.index, 0] = bone_index["pelvis"]
                w[v.index, 0] = 1.0
            if mdg is not None:
                for g in v.groups:
                    if g.group == mdg.index:
                        md[v.index] = g.weight
        bones.append(b)
        weights.append(w)
        maxd.append(md)
        me.calc_loop_triangles()
        nt = len(me.loop_triangles)
        loops = np.empty(nt * 3, np.int32)
        me.loop_triangles.foreach_get("loops", loops)
        lv = np.empty(len(me.loops), np.int32)
        me.loops.foreach_get("vertex_index", lv)
        cn = np.empty(len(me.loops) * 3, np.float32)
        me.corner_normals.foreach_get("vector", cn)
        cn = cn.reshape(-1, 3)
        if hair is not None:
            cn = hair[lv]
        uvl = me.uv_layers.get("UVMap")
        cu = np.zeros((len(me.loops), 2), np.float32)
        if uvl:
            buf = np.empty(len(me.loops) * 2, np.float32)
            uvl.data.foreach_get("uv", buf)
            cu = buf.reshape(-1, 2)
        n = cn[loops].reshape(-1, 3, 3)
        nrm.append(np.stack([n[..., 0], -n[..., 1], n[..., 2]], -1))
        u = cu[loops].reshape(-1, 3, 2)
        uv.append(np.stack([u[..., 0], 1.0 - u[..., 1]], -1))
        tri.append(lv[loops].reshape(-1, 3) + base)
        base += nv
    if not objects:
        return None
    out = [np.concatenate(a) for a in (pos, bones, weights, maxd, tri, nrm, uv)]
    out.append({m: (np.concatenate(dp), np.concatenate(dn)) for m, (dp, dn) in morphs.items()})
    return out


def write_section(fh, data):
    pos, bones, weights, maxd, tri, nrm, uv, morphs = data
    fh.write(struct.pack("<ii", len(pos), len(tri)))
    for a, t in ((pos, "<f4"), (bones, "<i4"), (weights, "<f4"), (maxd, "<f4"), (tri, "<i4"), (nrm, "<f4"), (uv, "<f4")):
        fh.write(a.astype(t).tobytes())
    moved = {}
    for m in MORPHS:
        dp, dn = morphs[m]
        idx = np.nonzero(np.abs(dp).max(1) > 1e-3)[0].astype(np.int32)  # (cm)
        fh.write(struct.pack("<i", len(idx)))
        fh.write(idx.tobytes())
        fh.write(dp[idx].astype("<f4").tobytes())
        fh.write(dn[idx].astype("<f4").tobytes())
        moved[m] = len(idx)
    return moved


meta = {"bones": sk["bones"], "lods": [], "textures": {}, "morphs": MORPHS}
for lod in (0, 1, 2):
    col = bpy.data.collections["LOD%d" % lod]
    name = "Pirate_LOD%d.bin" % lod
    info = {"file": name, "sections": []}
    with open(os.path.join(pc.TO_UNREAL, name), "wb") as fh:
        for sec in SECTIONS:
            if sec == "CoatSim":
                objs = [bpy.data.objects["CoatSim"]] if lod == 0 else []
            else:
                objs = sorted((o for o in col.objects if o.type == "MESH" and o.get("section") == sec), key=lambda o: o.name)
            data = collect(objs)
            if data is None:
                if sec not in ("Beard", "CoatSim"):
                    raise RuntimeError("LOD%d has no %s: every LOD needs every section but the hairs" % (lod, sec))
                continue
            if sec in ("CoatSkirt", "CoatSim"):
                data[7] = {m: (np.zeros((0, 3), np.float32), np.zeros((0, 3), np.float32)) for m in MORPHS}  # (cloth: Unreal can't morph it)
            moved = write_section(fh, data)
            info["sections"].append({"name": sec, "vertices": len(data[0]), "triangles": len(data[4])})
            print("EXPORT LOD%d %-10s verts %6d tris %6d  morphs %s" % (lod, sec, len(data[0]), len(data[4]), " ".join("%s %d" % kv for kv in moved.items())))
    meta["lods"].append(info)
for atlas in ("Body", "Coat"):
    meta["textures"][atlas] = {p: "../Textures/T_Pirate_%s_%s.png" % (atlas, p) for p in ("BaseColor", "Normal", "Mask")}
with open(os.path.join(pc.TO_UNREAL, "Pirate.json"), "w") as fh:
    json.dump(meta, fh, indent=1)
print("EXPORT done")
