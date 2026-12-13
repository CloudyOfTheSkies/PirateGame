"""Stage 5: Pirate.blend -> Pirate.blend ready for the character menu (run after stage 4, then export_unreal.py).

1. Face: the old model had no skin where the beard hid it (holes under the chin, on the jaw and at the front of the
   neck). They are filled with smooth new skin (its own small UV islands in a free part of the Body atlas), the skin
   texture under the beard is cleaned up and given a painted mouth, and T_Pirate_Body_Mask's alpha keeps where the
   stubble grows (the Unreal material shades it in by how long the beard is).
2. Shape keys, exported as Unreal morph targets: Female, Heavy, Thin, Muscle and Shave (no beard or moustache).
   They leave the coat's cloth skirt alone, and everything in reach of it (Unreal can't morph the simulated cloth).
3. The head's own shape (head_shape): a shorter chin, a jaw with corners, a chin and cheekbones (it was an egg).
   --only head reshapes it (from the positions kept the first time, so it can rerun) and makes the shape keys again.
4. The skin where the beard was, brought up to the cheeks' brightness (even_beard_skin; --only skin does just this).
5. The woman's own look (make_woman, woman_face): long hair that only she has (folded away inside the head on a man),
   both eyes and no patch, a smaller, smoother face. --only woman makes her parts and the shape keys again.
6. The collar (make_collar, paint_collar): a band of the neckerchief's cloth round the whole neck, clear of the skin.
   --only collar makes it, the shape keys and its cloth again.
7. Clothes (close_shirt, make_clothes, paint_scarf): the shirt closed over the chest; the hat in a section of its own,
   a headscarf and a sash (sections Bandana and Sash), and kinds in the mask for the cloth the Character page colours.
   --only clothes does all that and the shape keys again.

blender --background --factory-startup --python stage5_looks.py [-- --only face|head|shapes|skin|woman|collar|clothes]
"""
import math
import os
import sys
import time
import zlib
import struct

import bmesh
import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.kdtree import KDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pirate_common as pc

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
ONLY = argv[argv.index("--only") + 1] if "--only" in argv else ""
TEX = os.path.join(pc.ROOT, "Textures")
CLS_LIPS = 11  # (after pc's classes) the lips, for the Unreal material
T0 = time.time()

bpy.ops.wm.open_mainfile(filepath=os.path.join(pc.ROOT, "Pirate.blend"))
LODS = [bpy.data.collections["LOD%d" % l] for l in range(3)]


def lod_object(base, lod):
    return bpy.data.objects.get(base if lod == 0 else "%s_LOD%d" % (base, lod))


def log(*a):
    print("LOOKS %5.0fs" % (time.time() - T0), *a, flush=True)


# =====================================================================================================================
# 1. Face
# =====================================================================================================================
HEAD_CENTRE = Vector((0.0, -0.01, 1.665))
TEXEL_M = 0.0006  # size of a texel of the new skin, in metres


def boundary_loops(bm):
    bm.edges.index_update()
    bm.verts.index_update()
    bm.edges.ensure_lookup_table()
    seen, loops = set(), []
    for e in bm.edges:
        if not e.is_boundary or e.index in seen:
            continue
        comp, stack = [], [e]
        while stack:
            x = stack.pop()
            if x.index in seen:
                continue
            seen.add(x.index)
            comp.append(x)
            for v in x.verts:
                for y in v.link_edges:
                    if y.is_boundary and y.index not in seen:
                        stack.append(y)
        loops.append(comp)
    return loops


def mouth_params():
    if "looks_mouth" not in bpy.context.scene:
        centre, half = mouth_line()
        bpy.context.scene["looks_mouth"] = [centre.x, centre.y, centre.z, half]
    return [float(v) for v in bpy.context.scene["looks_mouth"]]


def cut_mouth(bm):
    """The old mouth is a slot 2 cm deep (with teeth painted in it), made to sit under the moustache; without one it
    looks like a letterbox. Its faces go, and the hole is filled like the others (the texture paints lips on)."""
    _, _, zc, half = mouth_params()
    bm.verts.index_update()
    co = np.array([v.co[:] for v in bm.verts])
    x, y, z = co[:, 0], co[:, 1], co[:, 2]
    band = (np.abs(x) < half + 0.006) & (y < -0.09) & (y > -0.14)
    rim = band & (np.abs(z - zc) > 0.006) & (np.abs(z - zc) < 0.013)
    if rim.sum() < 6:
        return 0
    A = np.stack([np.ones(rim.sum()), x[rim], x[rim] ** 2, z[rim] - zc], 1)
    coef = np.linalg.lstsq(A, y[rim], rcond=None)[0]
    fit = coef[0] + coef[1] * x + coef[2] * x * x + coef[3] * (z - zc)
    slot = band & (np.abs(z - zc) < 0.006) & (y > fit + 0.001)
    faces = [f for f in bm.faces if any(slot[v.index] for v in f.verts)]
    bmesh.ops.delete(bm, geom=faces, context="FACES_ONLY")
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context="VERTS")
    return len(faces)


def holes_to_fill(kind, bm):
    out = []
    for comp in boundary_loops(bm):
        pts = np.array([v.co[:] for e in comp for v in e.verts])
        x, y, z = pts.mean(0)
        if kind == "Head" and z < 1.66 and y < -0.02 and len(comp) < 600:
            out.append(comp)
        elif kind == "Mouth" and 1.665 < z < 1.695 and y < -0.09 and abs(x) < 0.03:
            out.append(comp)
        elif kind == "Torso" and 1.47 < z < 1.6 and y < -0.015 and len(comp) < 200:
            out.append(comp)
        elif kind == "Kerchief" and 1.51 < z < 1.6 and y < -0.04 and len(comp) < 200:
            out.append(comp)
    return out


def fair(bm, new_verts, order=2):
    """Moves the new vertices to where the surface would carry on smoothly (bilaplacian, two rings held), or with
    order 1 spans the hole like a soap film (one ring held). Works on vertex indices: bmesh's Python wrappers don't
    hash by identity."""
    bm.verts.index_update()
    bm.verts.ensure_lookup_table()
    verts = bm.verts

    def nbrs(i):
        return [e.other_vert(verts[i]).index for e in verts[i].link_edges]

    inner = sorted({v.index for v in new_verts})
    inner_set = set(inner)
    ring1 = sorted({u for i in inner for u in nbrs(i)} - inner_set)
    ring2 = sorted({u for i in ring1 for u in nbrs(i)} - inner_set - set(ring1)) if order == 2 else []
    allv = inner + ring1 + ring2
    idx = {v: i for i, v in enumerate(allv)}
    m, n = len(allv), len(inner)
    # The Laplacian as sparse rows (index list, weight list), then the bilaplacian's rows for the free vertices.
    rows = {}
    for v in (inner + ring1 if order == 2 else inner):
        nb = [u for u in nbrs(v) if u in idx]
        allnb = nbrs(v)
        rows[idx[v]] = ([idx[v]] + [idx[u] for u in nb], [-1.0] + [1.0 / len(allnb)] * len(nb))
    bil = np.zeros((n, m))
    for i in range(n):
        cols, wts = rows[i]
        if order == 1:
            bil[i, cols] += np.array(wts)
            continue
        for c, w in zip(cols, wts):
            if c in rows:
                cc, ww = rows[c]
                bil[i, cc] += w * np.array(ww)
    known = np.array([verts[i].co[:] for i in allv[n:]])
    x = np.linalg.solve(bil[:, :n], -bil[:, n:] @ known)
    for i, p in zip(inner, x):
        verts[i].co = p


class Original:
    """Remembers which faces and vertices a bmesh had (bmesh ops copy layer values onto new elements, and the Python
    wrappers don't keep their identity, so: vertex indices, new ones come after the old)."""

    def __init__(self, bm):
        bm.verts.index_update()
        self.bm = bm
        self.n0 = len(bm.verts)
        self.keys = {self.key(f) for f in bm.faces}

    @staticmethod
    def key(f):
        return tuple(sorted(v.index for v in f.verts))

    def new_faces(self):
        self.bm.verts.index_update()
        return [f for f in self.bm.faces if self.key(f) not in self.keys]

    def new_verts(self):
        self.bm.verts.index_update()
        return [v for v in self.bm.verts if v.index >= self.n0]

    def inner_edges(self, faces):
        new = set(id(f) for f in faces)
        out = []
        for e in {e for f in faces for e in f.edges}:
            if all(self.key(g) not in self.keys for g in e.link_faces):
                out.append(e)
        return out


def hole_cycles(bm, comp):
    """The hole's outline as simple loops of vertex indices, wound the way a face filling it must go (against the
    faces round it). An outline that touches itself is split where it does."""
    bm.verts.index_update()
    bm.edges.index_update()
    out = {}
    for e in comp:
        f = e.link_faces[0]
        for l in f.loops:
            if l.edge.index == e.index:
                a, b = l.vert.index, l.link_loop_next.vert.index
                break
        out.setdefault(b, []).append(a)
    cycles = []
    while any(out.values()):
        start = next(k for k, v in out.items() if v)
        cyc, cur = [start], start
        while True:
            if not out.get(cur):
                cyc = []  # (an open chain: leave it)
                break
            nxt = out[cur].pop()
            if nxt == start:
                break
            if nxt in cyc:
                i = cyc.index(nxt)
                cycles.append(cyc[i:])
                cyc = cyc[:i + 1]
                cur = nxt
                continue
            cyc.append(nxt)
            cur = nxt
        if len(cyc) >= 3:
            cycles.append(cyc)
    return [c for c in cycles if len(c) >= 3]


def fill_cycle(bm, cyc, order=2, coarse=1.0):
    """Fills one simple loop with an even triangle mesh that carries the surface on smoothly."""
    bm.verts.ensure_lookup_table()
    pts = [bm.verts[i].co.copy() for i in cyc]
    target = float(np.mean([(pts[k] - pts[k - 1]).length for k in range(len(pts))]))
    orig = Original(bm)
    try:
        bm.faces.new([bm.verts[i] for i in cyc])
    except ValueError:
        return 0
    for it in range(9):
        patch = orig.new_faces()
        ngons = [f for f in patch if len(f.verts) > 3]
        if ngons:
            bmesh.ops.triangulate(bm, faces=ngons, quad_method="BEAUTY", ngon_method="BEAUTY")
            patch = orig.new_faces()
        bmesh.ops.beautify_fill(bm, faces=patch, edges=orig.inner_edges(patch))
        new_verts = orig.new_verts()
        if new_verts:
            fair(bm, new_verts, order)
        patch = orig.new_faces()
        long_edges = [e for e in orig.inner_edges(patch) if e.calc_length() > 1.6 * target * coarse]
        if not long_edges or len(patch) > 6000:
            break
        bmesh.ops.subdivide_edges(bm, edges=long_edges, cuts=1, use_grid_fill=False)
    patch = orig.new_faces()
    ngons = [f for f in patch if len(f.verts) > 3]
    if ngons:
        bmesh.ops.triangulate(bm, faces=ngons, quad_method="BEAUTY", ngon_method="BEAUTY")
    if orig.new_verts():
        t = time.time()
        fair(bm, orig.new_verts(), order)
        log("      (%d new vertices, last fairing %.1fs)" % (len(orig.new_verts()), time.time() - t))
    return len(orig.new_faces())


def project(kind, co):
    """Where a point of new skin goes in its patch of the atlas, in metres (unrolled round the head or neck)."""
    d = Vector(co) - HEAD_CENTRE
    if kind == "Mouth":
        return co[0], co[2]
    if kind == "Head":
        az = math.atan2(d.x, -d.y)
        el = math.atan2(d.z, math.hypot(d.x, d.y))
        return az * 0.09, el * 0.09
    az = math.atan2(co[0], -co[1])
    return az * 0.06, co[2]


def atlas_coverage(res=512, order=8, grow=2):
    """Which cells of the Body atlas are taken by any LOD0 island (sampled), grown by a few cells."""
    grid = np.zeros((res, res), bool)
    bary = np.array([(i / order, j / order, 1 - (i + j) / order) for i in range(order + 1) for j in range(order + 1 - i)], np.float32)
    for o in LODS[0].objects:
        if o.type != "MESH" or o.get("atlas") != "Body" or "UVMap" not in o.data.uv_layers:
            continue
        me = o.data
        me.calc_loop_triangles()
        nt = len(me.loop_triangles)
        lt = np.empty(nt * 3, np.int32)
        me.loop_triangles.foreach_get("loops", lt)
        uv = np.empty(len(me.loops) * 2, np.float32)
        me.uv_layers["UVMap"].data.foreach_get("uv", uv)
        tri = uv.reshape(-1, 2)[lt].reshape(-1, 3, 2)
        for k in range(0, len(tri), 4000):
            pts = np.einsum("kb,tbc->tkc", bary, tri[k:k + 4000]).reshape(-1, 2)
            ij = np.clip((pts * res).astype(np.int32), 0, res - 1)
            grid[ij[:, 1], ij[:, 0]] = True
    for _ in range(grow):
        g = grid.copy()
        g[1:] |= grid[:-1]
        g[:-1] |= grid[1:]
        g[:, 1:] |= grid[:, :-1]
        g[:, :-1] |= grid[:, 1:]
        grid = g
    return grid


def find_free(grid, w, h, taken):
    """Bottom-left corner (cells) of a free w x h block."""
    res = grid.shape[0]
    busy = grid.copy()
    for (x0, y0, x1, y1) in taken:
        busy[max(0, y0 - 2):y1 + 2, max(0, x0 - 2):x1 + 2] = True
    sat = np.zeros((res + 1, res + 1), np.int32)
    sat[1:, 1:] = busy.astype(np.int32).cumsum(0).cumsum(1)
    for y in range(4, res - h - 4):
        for x in range(4, res - w - 4):
            if sat[y + h, x + w] - sat[y, x + w] - sat[y + h, x] + sat[y, x] == 0:
                return x, y
    raise RuntimeError("no free %dx%d block in the Body atlas" % (w, h))


def fill_face_holes():
    """Fills the holes in every LOD's Head and Torso; the new skin gets its own UVs. Returns the patches used."""
    patches = {k: (np.array(list(v)[:2]), *[int(x) for x in list(v)[2:]]) for k, v in bpy.context.scene.get("looks_patches", {}).items()}
    grid = None
    taken = []
    mouth_params()
    for kind in ("Head", "Mouth", "Torso", "Kerchief"):
        for lod in range(3):
            o = lod_object(kind if kind in ("Torso", "Kerchief") else "Head", lod)
            bm = bmesh.new()
            bm.from_mesh(o.data)
            if kind == "Mouth":
                cut = cut_mouth(bm)
                if cut:
                    log("FACE %s: cut out the mouth slot (%d faces)" % (o.name, cut))
                    # (reload: new vertices would take the deleted ones' places and shuffle the indices)
                    bm.to_mesh(o.data)
                    bm.free()
                    bm = bmesh.new()
                    bm.from_mesh(o.data)
            orig = Original(bm)
            holes = holes_to_fill(kind, bm)
            if not holes:
                bm.free()
                log("FACE %s: no holes left" % o.name)
                continue
            n0 = len(bm.faces)
            cycles = [c for comp in holes for c in hole_cycles(bm, comp)]
            for cyc in cycles:
                nf = fill_cycle(bm, cyc, 1 if kind == "Mouth" else 2, (1.0, 1.8, 3.0)[lod])
                log("   %s: loop of %d edges -> %d faces" % (o.name, len(cyc), nf))
            new_faces = orig.new_faces()
            new_verts = orig.new_verts()
            # UVs: unrolled round the head (or neck) into a free block of the atlas, the same block for every LOD.
            uvl = bm.loops.layers.uv["UVMap"]
            uv = {v.index: project(kind, v.co) for f in new_faces for v in f.verts}
            if kind not in patches:
                us = np.array(list(uv.values()))
                log("FACE %s new skin spans %s .. %s (%d faces)" % (kind, np.round(us.min(0), 3), np.round(us.max(0), 3), len(new_faces)))
                lo, hi = us.min(0) - 0.004, us.max(0) + 0.004
                size = np.ceil((hi - lo) / TEXEL_M).astype(int)
                if grid is None:
                    grid = atlas_coverage()
                cell = 4096 // grid.shape[0]
                w, h = int(math.ceil(size[0] / cell)), int(math.ceil(size[1] / cell))
                taken += [(p[1] // cell, p[2] // cell, (p[1] + p[3]) // cell, (p[2] + p[4]) // cell) for p in patches.values()]
                x, y = find_free(grid, w, h, taken)
                taken.append((x, y, x + w, y + h))
                patches[kind] = (lo, x * cell, y * cell, w * cell, h * cell)
                log("FACE %s patch %dx%d texels at %d,%d" % (kind, w * cell, h * cell, x * cell, y * cell))
            lo, px, py, pw, ph = patches[kind]
            for f in new_faces:
                for l in f.loops:
                    u, v = uv[l.vert.index]
                    tx = min(max((u - lo[0]) / TEXEL_M, 2.0), pw - 2.0)
                    ty = min(max((v - lo[1]) / TEXEL_M, 2.0), ph - 2.0)
                    l[uvl].uv = ((px + tx) / 4096.0, (py + ty) / 4096.0)
                f.smooth = True
            # Skin weights from the nearest old vertex.
            dl = bm.verts.layers.deform.verify()
            kd = KDTree(len(bm.verts))
            bm.verts.index_update()
            for v in bm.verts:
                if v.index < orig.n0:
                    kd.insert(v.co, v.index)
            kd.balance()
            bm.verts.ensure_lookup_table()
            for v in new_verts:
                _, i, _ = kd.find(v.co)
                v[dl].clear()
                for g, wt in bm.verts[i][dl].items():
                    v[dl][g] = wt
            bm.to_mesh(o.data)
            bm.free()
            o.data.update()
            log("FACE %s: filled %d holes with %d faces" % (o.name, len(holes), len(o.data.polygons) - n0))
    bpy.context.scene["looks_patches"] = {k: [float(v[0][0]), float(v[0][1]), *[int(x) for x in v[1:]]] for k, v in patches.items()}
    return patches


# ---------------------------------------------------------------------------------------------------------- textures
STAGE5_TAG = b"stage5_looks"


def read_png(name):
    """Reads stage 3's texture: the one in Textures/ if stage 5 hasn't been at it, else the copy kept in Work/."""
    path = os.path.join(TEX, name + ".png")
    keep = os.path.join(pc.WORK, name + "_stage3.png")
    with open(path, "rb") as fh:
        ours = STAGE5_TAG in fh.read()
    if ours:
        path = keep
    else:
        import shutil
        shutil.copyfile(path, keep)
    img = bpy.data.images.load(path, check_existing=False)
    w, h = img.size
    px = np.empty(w * h * 4, np.float32)
    img.pixels.foreach_get(px)
    bpy.data.images.remove(img)
    return np.round(px.reshape(h, w, 4) * 255.0).astype(np.uint8)


def write_png(name, px):
    """8-bit RGBA PNG (Blender's own saver would drop or premultiply the alpha)."""
    h, w, _ = px.shape
    rows = np.flipud(px)  # (Blender's rows run bottom to top)
    raw = np.concatenate([np.zeros((h, 1), np.uint8), rows.reshape(h, w * 4)], 1).tobytes()

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(os.path.join(TEX, name + ".png"), "wb") as fh:
        fh.write(b"\x89PNG\r\n\x1a\n")
        fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        fh.write(chunk(b"tEXt", b"Software\x00" + STAGE5_TAG))
        fh.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        fh.write(chunk(b"IEND", b""))


def setup_cycles():
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 1
    scene.cycles.use_denoising = False
    prefs = bpy.context.preferences.addons["cycles"].preferences
    for dev_type in ("OPTIX", "CUDA"):
        try:
            prefs.compute_device_type = dev_type
            prefs.get_devices()
            if any(d.type == dev_type for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == dev_type
                scene.cycles.device = "GPU"
                return
        except TypeError:
            continue
    scene.cycles.device = "CPU"


BAKE_IDS = {"Head": 1, "Torso": 2, "Kerchief": 3}
OTHER_ID = 4


def bake_positions(ids=None):
    """Where on the model (Blender metres) each texel of the Body atlas is, for the Head, Torso and Kerchief (LOD0), or
    the objects ids names (1..9; anything else is OTHER_ID); returns (position[h, w, 3], which object[h, w])."""
    ids = BAKE_IDS if ids is None else ids
    setup_cycles()
    scene = bpy.context.scene
    img = bpy.data.images.new("PosBake", 4096, 4096, alpha=True, float_buffer=True)
    img.colorspace_settings.name = "Non-Color"
    img.generated_color = (0, 0, 0, 0)
    saved = {}
    todo = {o.name: ids.get(o.name, OTHER_ID) for o in LODS[0].objects
            if o.type == "MESH" and o.get("atlas") == "Body" and "UVMap" in o.data.uv_layers
            and o.name not in ("Eye_R", "Lids_R", "LongHair")}  # (mirrors: their texels are the left eye's, the hair's)
    for o in bpy.data.objects:
        saved[o.name] = o.hide_render
        o.hide_render = o.name not in todo
    for name, oid in todo.items():
        o = bpy.data.objects[name]
        mat = bpy.data.materials.new("PosBake_" + name)
        mat.use_nodes = True
        nt = mat.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        emit = nt.nodes.new("ShaderNodeEmission")
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        add = nt.nodes.new("ShaderNodeVectorMath")
        add.operation = "ADD"
        add.inputs[1].default_value = (1.0 + 10.0 * oid, 1.0, 0.0)
        nt.links.new(geo.outputs["Position"], add.inputs[0])
        nt.links.new(add.outputs[0], emit.inputs["Color"])
        nt.links.new(emit.outputs[0], out.inputs["Surface"])
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = img
        nt.nodes.active = tex
        old = list(o.data.materials)
        o.data.materials.clear()
        o.data.materials.append(mat)
        mods = [(m, m.show_render) for m in o.modifiers]
        for m, _ in mods:
            m.show_render = False
        o.data.uv_layers.active = o.data.uv_layers["UVMap"]
        o.data.uv_layers["UVMap"].active_render = True
        pc.set_active(o)
        bpy.ops.object.bake(type="EMIT", use_selected_to_active=False, use_clear=False, margin=0)
        for m, s in mods:
            m.show_render = s
        o.data.materials.clear()
        for m in old:
            o.data.materials.append(m)
        bpy.data.materials.remove(mat)
    for o in bpy.data.objects:
        o.hide_render = saved[o.name]
    px = np.empty(4096 * 4096 * 4, np.float32)
    img.pixels.foreach_get(px)
    bpy.data.images.remove(img)
    px = px.reshape(4096, 4096, 4)
    oid = np.where(px[..., 0] > 5.0, np.floor(px[..., 0] / 10.0), 0).astype(np.int32)
    pos = px[..., :3] - np.stack([1.0 + 10.0 * oid, np.ones_like(px[..., 1]), np.zeros_like(px[..., 2])], -1)
    pos[oid == 0] = 0.0
    return pos, oid


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def fill3d(points, colours, queries, lo, voxel=0.002):
    """Colour at each query point, carried smoothly through 3D from the given points (a pyramid fill)."""
    shape = np.ceil((np.array([0.26, 0.32, 0.42])) / voxel).astype(int) + 2
    def index(p):
        return np.clip(((p - lo) / voxel).astype(np.int64), 0, shape - 1)
    ij = index(points)
    flat = np.ravel_multi_index(ij.T, shape)
    n = int(np.prod(shape))
    w = np.bincount(flat, minlength=n).astype(np.float32).reshape(shape)
    c = np.stack([np.bincount(flat, weights=colours[:, k], minlength=n) for k in range(colours.shape[1])], -1).astype(np.float32).reshape(*shape, -1)
    levels = []
    while True:
        levels.append((c, w))
        if max(w.shape) <= 1:
            break
        pad = [(0, s & 1) for s in w.shape]
        wp = np.pad(w, pad)
        cp = np.pad(c, pad + [(0, 0)])
        s = wp.shape
        w = wp.reshape(s[0] // 2, 2, s[1] // 2, 2, s[2] // 2, 2).sum((1, 3, 5))
        c = cp.reshape(s[0] // 2, 2, s[1] // 2, 2, s[2] // 2, 2, -1).sum((1, 3, 5))
    c, w = levels[-1]
    fill = c / np.maximum(w, 1e-6)[..., None]
    for c, w in levels[-2::-1]:
        up = fill.repeat(2, 0).repeat(2, 1).repeat(2, 2)[:w.shape[0], :w.shape[1], :w.shape[2]]
        # (smooth the coarse colour before it is used, or the fill shows its blocks)
        for ax in range(3):
            up = 0.25 * np.roll(up, 1, ax) + 0.5 * up + 0.25 * np.roll(up, -1, ax)
        known = c / np.maximum(w, 1e-6)[..., None]
        fill = np.where(w[..., None] > 1e-6, known, up)
    for _ in range(2):
        for ax in range(3):
            fill = 0.25 * np.roll(fill, 1, ax) + 0.5 * fill + 0.25 * np.roll(fill, -1, ax)
    # Trilinear lookup.
    f = np.clip((queries - lo) / voxel - 0.5, 0, shape - 1.001)
    i0 = np.floor(f).astype(np.int64)
    t = f - i0
    out = 0.0
    for dx in (0, 1):
        for dy in (0, 1):
            for dz in (0, 1):
                wgt = (t[:, 0] if dx else 1 - t[:, 0]) * (t[:, 1] if dy else 1 - t[:, 1]) * (t[:, 2] if dz else 1 - t[:, 2])
                ii = np.minimum(i0 + np.array([dx, dy, dz]), shape - 1)
                out = out + wgt[:, None] * fill[ii[:, 0], ii[:, 1], ii[:, 2]]
    return out


def mouth_line():
    """The mouth: a slot in the front of the face. Returns (centre on the front surface, half width)."""
    me = bpy.data.objects["Head"].data
    co = np.empty(len(me.vertices) * 3, np.float32)
    me.vertices.foreach_get("co", co)
    co = co.reshape(-1, 3)
    lip = co[(np.abs(co[:, 0]) < 0.02) & (co[:, 2] > 1.66) & (co[:, 2] < 1.674) & (co[:, 1] < -0.1)]
    front = float(np.median(lip[:, 1]))
    sel = co[(np.abs(co[:, 0]) < 0.035) & (co[:, 2] > 1.671) & (co[:, 2] < 1.688) & (co[:, 1] < -0.09)]
    slot = sel[sel[:, 1] > front + 0.006]
    return Vector((0.0, front, float(np.median(slot[:, 2])))), float(np.percentile(np.abs(slot[:, 0]), 92))


def fix_textures(patches):
    pos, oid = bake_positions()
    anything = oid > 0
    oid[oid == OTHER_ID] = 0
    covered = oid > 0
    log("TEX positions baked: %d texels" % covered.sum())
    beard = bpy.data.objects["Beard"]
    me = beard.data
    me.calc_loop_triangles()
    # (the beard as it was sculpted, before stage 4 shrank it into an undercoat: its colour was baked that far)
    if "co0" in me.attributes:
        buf = np.empty(len(me.vertices) * 3, np.float32)
        me.attributes["co0"].data.foreach_get("vector", buf)
        bco = [tuple(p) for p in buf.reshape(-1, 3)]
    else:
        bco = [tuple(v.co) for v in me.vertices]
    bvh = BVHTree.FromPolygons(bco, [tuple(t.vertices) for t in me.loop_triangles])
    bmin, bmax = np.min(bco, 0) - 0.03, np.max(bco, 0) + 0.03
    near = covered & np.all((pos > bmin) & (pos < bmax), -1)
    yy, xx = np.nonzero(near)
    dist = np.full(covered.shape, 1.0, np.float32)
    for y, x in zip(yy, xx):
        hit = bvh.find_nearest(Vector(pos[y, x]))
        if hit[0] is not None:
            dist[y, x] = hit[3]
    log("TEX distance to the beard: %d texels near it" % len(yy))

    bc = read_png("T_Pirate_Body_BaseColor").astype(np.float32) / 255.0
    nm = read_png("T_Pirate_Body_Normal").astype(np.float32) / 255.0
    mk = read_png("T_Pirate_Body_Mask").astype(np.float32) / 255.0
    cls = np.floor(mk[..., 2] * 16.0).astype(np.int32)
    lin = np.where(bc[..., :3] <= 0.04045, bc[..., :3] / 12.92, ((bc[..., :3] + 0.055) / 1.055) ** 2.4)

    # Clean the skin (and the kerchief) within reach of the beard: carried in from the skin around it. Also the front
    # of the neck (seen through the kerchief's opening) and all of the new skin.
    fade = smoothstep(0.011, 0.019, dist)       # 0 under the beard, 1 clear of it
    neck = (oid == 2) & (pos[..., 2] > 1.48) & (pos[..., 2] < 1.60) & (pos[..., 1] < -0.02)
    fade = np.where(neck, np.minimum(fade, smoothstep(0.045, 0.065, np.abs(pos[..., 0]))), fade)
    # (the kerchief's own texels that the old bake got wrong: skin coloured)
    wrong = (oid == 3) & (lin[..., 0] > lin[..., 2] * 1.6) & (lin[..., 0] > lin[..., 1] * 1.15)
    fade = np.where(wrong, 0.0, fade)
    for lo_, px, py, pw, ph in patches.values():
        fade[py:py + ph, px:px + pw] = np.where(covered[py:py + ph, px:px + pw], 0.0, fade[py:py + ph, px:px + pw])
    skin = covered & (oid != 3)
    kerchief = oid == 3
    lo = np.array([-0.13, -0.18, 1.42])
    changed = np.zeros(covered.shape, bool)
    for group, valid_extra in ((skin, (cls == pc.CLS_SKIN)), (kerchief, lin[..., 2] > lin[..., 0] * 1.2)):
        src = group & (fade >= 1.0) & (dist > 0.021) & valid_extra & (np.abs(pos[..., 2] - 1.6) < 0.2)
        dst = group & (fade < 1.0)
        if not dst.any():
            continue
        filled = fill3d(pos[src], lin[src], pos[dst], lo)
        f = fade[dst][:, None]
        lin[dst] = filled * (1.0 - f) + lin[dst] * f
        changed |= dst
        log("TEX filled %d texels from %d" % (dst.sum(), src.sum()))

    # The mouth: lips round the closed slot, and a dark line where it shuts.
    mx, my, mz, half = bpy.context.scene["looks_mouth"]
    rel = pos - np.array([mx, my, mz])
    s_ = np.clip(np.abs(rel[..., 0]) / (half * 1.05), 0.0, 1.5)
    taper = np.sqrt(np.clip(1.0 - s_ * s_, 0.0, 1.0))
    front_face = skin & (oid == 1) & (rel[..., 1] < 0.006) & (taper > 0)
    lip_h = np.where(rel[..., 2] > 0, 0.0042, 0.0055) * taper
    inside = front_face & (np.abs(rel[..., 2]) < lip_h)
    edge = smoothstep(0.0, 0.3, taper) * (1.0 - smoothstep(0.65, 1.0, np.abs(rel[..., 2]) / np.maximum(lip_h, 1e-6)))
    e = (0.8 * edge[inside])[:, None]
    lin[inside] = lin[inside] * (1.0 - e) + lin[inside] * np.array([0.92, 0.56, 0.56]) * e
    lips = inside & (edge > 0.3)
    line_w = 0.0007 * (0.5 + 0.5 * taper)
    slit = front_face & (np.abs(rel[..., 2]) < line_w) & (taper > 0.06)
    lin[slit] = lin[slit] * np.array([0.32, 0.18, 0.17])
    changed |= inside | slit

    # Under the beard the normal map goes flat; the mask says skin, and its alpha is the stubble.
    nflat = np.array([0.5, 0.5, 1.0])
    nm[..., :3] = np.where((skin | kerchief)[..., None], nm[..., :3] * fade[..., None] + nflat * (1.0 - fade[..., None]), nm[..., :3])
    rough_skin = float(np.median(mk[..., 0][covered & (cls == pc.CLS_SKIN) & (dist > 0.02)]))
    under = skin & (fade < 1.0)
    mk[..., 0] = np.where(under, rough_skin * (1 - fade) + mk[..., 0] * fade, mk[..., 0])
    mk[..., 2] = np.where(under, (pc.CLS_SKIN + 0.5) / 16.0, mk[..., 2])
    cloth = kerchief & (fade < 1.0)
    rough_cloth = float(np.median(mk[..., 0][kerchief & (fade >= 1.0)]))
    mk[..., 0] = np.where(cloth, rough_cloth * (1 - fade) + mk[..., 0] * fade, mk[..., 0])
    mk[..., 2] = np.where(cloth, (pc.CLS_COTTON + 0.5) / 16.0, mk[..., 2])
    mk[..., 2] = np.where(lips & ~slit, (CLS_LIPS + 0.5) / 16.0, mk[..., 2])
    stubble = 1.0 - smoothstep(0.003, 0.011, dist)
    stubble = np.where(skin & ~lips & ~slit, stubble, 0.0)
    mk[..., 3] = stubble

    # Freshen the gutters round the islands that changed (what mip maps blend in).
    ring = changed.copy()
    for _ in range(6):
        g = ring.copy()
        g[1:] |= ring[:-1]
        g[:-1] |= ring[1:]
        g[:, 1:] |= ring[:, :-1]
        g[:, :-1] |= ring[:, 1:]
        ring = g
    gutter = ring & ~anything
    log("TEX gutters: %d texels" % gutter.sum())
    for arr in (lin, nm, mk):
        known = covered.copy()
        for _ in range(4):
            acc = np.zeros(arr.shape, np.float32)
            cnt = np.zeros(arr.shape[:2], np.float32)
            for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                acc += np.roll(np.roll(arr * known[..., None], dy, 0), dx, 1)
                cnt += np.roll(np.roll(known.astype(np.float32), dy, 0), dx, 1)
            upd = gutter & ~known & (cnt > 0)
            arr[upd] = acc[upd] / cnt[upd][:, None]
            known |= upd

    for _, px, py, pw, ph in patches.values():
        sl = (slice(py, py + ph), slice(px, px + pw))
        for arr in (lin, nm, mk):
            block = arr[sl]
            known = covered[sl].copy()
            for _ in range(64):
                if known.all():
                    break
                acc = np.zeros(block.shape, np.float32)
                cnt = np.zeros(block.shape[:2], np.float32)
                for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    acc += np.roll(np.roll(block * known[..., None], dy, 0), dx, 1)
                    cnt += np.roll(np.roll(known.astype(np.float32), dy, 0), dx, 1)
                upd = ~known & (cnt > 0)
                block[upd] = acc[upd] / cnt[upd][:, None]
                known |= upd
            arr[sl] = block

    srgb = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * np.power(np.maximum(lin, 0), 1 / 2.4) - 0.055)
    bc[..., :3] = srgb
    bc[..., 3] = 1.0
    nm[..., 3] = 1.0
    for name, arr in (("T_Pirate_Body_BaseColor", bc), ("T_Pirate_Body_Normal", nm), ("T_Pirate_Body_Mask", mk)):
        write_png(name, np.clip(np.round(arr * 255.0), 0, 255).astype(np.uint8))
        log("TEX saved", name)
    # The textures in the .blend are the files: reload them.
    for img in bpy.data.images:
        if img.filepath and os.path.basename(bpy.path.abspath(img.filepath)).startswith("T_Pirate_Body_"):
            img.reload()


if ONLY in ("", "face"):
    fix_textures(fill_face_holes())

# =====================================================================================================================
# 2. Shape keys
# =====================================================================================================================
MORPHS = ("Female", "Heavy", "Thin", "Muscle", "Shave")
SK = pc.load_skeleton()
BONE = {b: pc.ue_to_bl(SK["ref"][b][:3]) for b in SK["bones"]}
BONE = {b: np.array(v[:]) for b, v in BONE.items()}
SPINE = ["pelvis", "spine_01", "spine_02", "spine_03", "spine_04", "spine_05", "neck_01", "neck_02", "head"]
SPINE_Z = np.array([BONE[b][2] for b in SPINE])
SPINE_Y = np.array([BONE[b][1] for b in SPINE])
RIGID = ("Button", "BeltBuckle", "BeltKeeper", "StrapBuckle", "Earring", "ShoeBuckle", "Pistol", "Hilt", "Scabbard")
HAIR = ("BeardStrands", "HairStrands", "PonytailStrands", "BrowStrands")


def region(bone):
    side = bone[-2:] if bone[-2:] in ("_l", "_r") else ""
    if bone.startswith(("pelvis", "spine_", "clavicle_")):
        return "trunk"
    if bone.startswith("neck_"):
        return "neck"
    if bone == "head":
        return "head"
    if bone.startswith("upperarm_"):
        return "upperarm" + side
    if bone.startswith(("lowerarm_", "wrist_")):
        return "lowerarm" + side
    if bone.startswith(("hand_", "middle_", "pinky_", "ring_", "thumb_", "index_", "weapon_")):
        return "hand" + side
    if bone.startswith("thigh_"):
        return "thigh" + side
    if bone.startswith(("calf_", "ankle_")):
        return "calf" + side
    if bone.startswith(("foot_", "ball_")):
        return "foot" + side
    return "other"


def region_weights(o):
    me = o.data
    names = {g.index: region(g.name) for g in o.vertex_groups}
    w = {}
    n = len(me.vertices)
    for v in me.vertices:
        tot = 0.0
        for g in v.groups:
            r = names.get(g.group)
            if r and r != "other" and g.weight > 0:
                w.setdefault(r, np.zeros(n, np.float32))[v.index] += g.weight
                tot += g.weight
        if tot > 0:
            for arr in w.values():
                arr[v.index] /= tot
    return w


def ss(a, b, x):
    return smoothstep(a, b, x)


def gauss(x, c, s):
    return np.exp(-((x - c) / s) ** 2)


def spine_y(z):
    return np.interp(z, SPINE_Z, SPINE_Y)


def lock(P):
    """0 where the cloth skirt is (and the belt and hips it hangs from), 1 clear of it."""
    r = np.hypot(P[:, 0], P[:, 1] + 0.03)
    near = ss(0.34, 0.28, r)
    z = P[:, 2]
    free = np.where(z > 0.95, ss(1.045, 1.10, z), ss(0.86, 0.80, z))
    return 1.0 - near * (1.0 - free)


def limb(P, wt, a, b, prof):
    """Grows (prof > 0) or slims a limb round the line from bone a to bone b; prof(t) along it, t 0..1."""
    A, B = BONE[a], BONE[b]
    L = np.linalg.norm(B - A)
    u = (B - A) / L
    d = P - A
    along = d @ u
    t = np.clip(along / L, 0.0, 1.0)
    perp = d - along[:, None] * u
    return (wt * prof(t))[:, None] * perp


def trunk(P, sx, sy):
    """Widens the body round the spine by sx(z), sy(z) (fractions)."""
    out = np.zeros_like(P)
    out[:, 0] = sx * P[:, 0]
    out[:, 1] = sy * (P[:, 1] - spine_y(P[:, 2]))
    return out


def front(P, a=0.02, b=0.10):
    return ss(a, b, spine_y(P[:, 2]) - P[:, 1])


def back(P, a=0.02, b=0.08):
    return ss(a, b, P[:, 1] - spine_y(P[:, 2]))


def side_sum(W, name, n):
    return W.get(name + "_l", np.zeros(n)), W.get(name + "_r", np.zeros(n))


def head_fields(P, morph):
    """The face and neck, by position only (so skin, beard, kerchief and hairs all move together)."""
    x, y, z = P[:, 0], P[:, 1], P[:, 2]
    d = np.zeros_like(P)
    face = ss(1.55, 1.59, z) * (y < 0.03)
    neck_r = np.hypot(x, y + 0.005)
    neck = ss(0.105, 0.075, neck_r) * gauss(z, 1.54, 0.06)
    if morph == "Heavy":
        jowl = gauss(z, 1.64, 0.04) * face
        d[:, 0] += x * 0.10 * jowl
        d[:, 1] -= 0.006 * jowl * ss(-0.02, -0.08, y)
        under = gauss(z, 1.595, 0.02) * ss(-0.03, -0.08, y) * ss(0.07, 0.04, np.abs(x))
        d[:, 2] -= 0.008 * under
        d[:, 0] += x * 0.15 * neck
        d[:, 1] += (y + 0.005) * 0.15 * neck
    elif morph == "Thin":
        cheek = gauss(z, 1.665, 0.035) * face
        d[:, 0] -= x * 0.07 * cheek
        d[:, 0] -= x * 0.10 * neck
        d[:, 1] -= (y + 0.005) * 0.10 * neck
    elif morph == "Muscle":
        trap = ss(0.13, 0.08, neck_r) * gauss(z, 1.50, 0.04)
        d[:, 0] += x * 0.12 * (neck + trap)
        d[:, 1] += (y + 0.005) * 0.08 * neck
        jaw = gauss(z, 1.63, 0.035) * face
        d[:, 0] += x * 0.05 * jaw
    elif morph == "Female":
        jaw = ss(1.69, 1.62, z) * face
        d[:, 0] -= x * 0.16 * jaw
        d[:, 0] -= x * 0.05 * gauss(z, 1.67, 0.03) * face
        C = np.array([0.0, -0.115, 1.60])
        r2 = ((P - C) ** 2).sum(1)
        d += (C - P) * (0.14 * np.exp(-r2 / 0.03 ** 2))[:, None] * face[:, None]
        brow = gauss(z, 1.762, 0.012) * ss(-0.08, -0.10, y)
        d[:, 1] += 0.003 * brow
        N = np.array([0.0, -0.118, 1.700])
        nose = np.exp(-((P - np.array([0.0, -0.140, 1.690])) ** 2).sum(1) / 0.022 ** 2) * ss(-0.115, -0.125, y)
        d += (N - P) * (0.28 * nose)[:, None]
        M = np.array([0.0, -0.128, 1.680])
        lips = np.exp(-((x / 0.026) ** 2 + ((z - M[2]) / 0.008) ** 2)) * ss(-0.115, -0.126, y)
        d[:, 1] -= 0.0018 * lips
        d[:, 0] -= x * 0.14 * neck
        d[:, 1] -= (y + 0.005) * 0.14 * neck
    return d


def body_fields(P, W, morph):
    """Everything below the neck, weighted by what the skin follows."""
    n = len(P)
    z = P[:, 2]
    zeros = np.zeros(n)
    wt = W.get("trunk", zeros)
    ual, uar = side_sum(W, "upperarm", n)
    lal, lar = side_sum(W, "lowerarm", n)
    hal, har = side_sum(W, "hand", n)
    thl, thr = side_sum(W, "thigh", n)
    cal, car = side_sum(W, "calf", n)
    d = np.zeros_like(P)
    body = ss(1.50, 1.44, z)                              # (the neck and head are head_fields')
    above_belt = ss(1.045, 1.09, z)
    belly = gauss(z, 1.13, 0.075) * above_belt * gauss(P[:, 0], 0.0, 0.11) * front(P)
    whole = above_belt * (1.0 - ss(1.40, 1.52, z))

    def arms(up, low, hand, prof_up, prof_low, prof_hand=None):
        out = limb(P, ual, "upperarm_l", "lowerarm_l", prof_up) + limb(P, uar, "upperarm_r", "lowerarm_r", prof_up)
        out += limb(P, lal, "lowerarm_l", "hand_l", prof_low) + limb(P, lar, "lowerarm_r", "hand_r", prof_low)
        if prof_hand:
            out += limb(P, hal, "hand_l", "middle_01_l", prof_hand) + limb(P, har, "hand_r", "middle_01_r", prof_hand)
        return out

    def legs(prof_thigh, prof_calf):
        return (limb(P, thl, "thigh_l", "calf_l", prof_thigh) + limb(P, thr, "thigh_r", "calf_r", prof_thigh)
                + limb(P, cal, "calf_l", "foot_l", prof_calf) + limb(P, car, "calf_r", "foot_r", prof_calf))

    if morph == "Heavy":
        d += wt[:, None] * trunk(P, 0.10 * whole, 0.08 * whole)
        d[:, 1] -= wt * 0.055 * belly
        side = gauss(z, 1.09, 0.05) * above_belt * ss(0.06, 0.13, np.abs(P[:, 0]))
        d[:, 0] += wt * np.sign(P[:, 0]) * 0.015 * side
        pec = (gauss(P[:, 0], 0.07, 0.05) + gauss(P[:, 0], -0.07, 0.05)) * gauss(z, 1.33, 0.05) * front(P)
        d[:, 1] -= wt * 0.012 * pec
        d[:, 1] += wt * 0.012 * gauss(z, 1.35, 0.10) * back(P)
        d += arms(None, None, None, lambda t: 0.18 * (0.5 + 0.5 * ss(0.0, 0.25, t)), lambda t: 0.12 * (1.0 - 0.4 * t), lambda t: 0.06 + 0 * t)
        d += legs(lambda t: 0.14 + 0 * t, lambda t: 0.09 * (1.0 - 0.5 * ss(0.6, 1.0, t)))
    elif morph == "Thin":
        d += wt[:, None] * trunk(P, -0.08 * whole, -0.07 * whole)
        d[:, 1] += wt * 0.045 * belly
        d += arms(None, None, None, lambda t: -0.15 + 0 * t, lambda t: -0.12 * (1.0 - 0.3 * t), lambda t: -0.05 + 0 * t)
        d += legs(lambda t: -0.14 + 0 * t, lambda t: -0.11 * (1.0 - 0.5 * ss(0.6, 1.0, t)))
    elif morph == "Muscle":
        lat = ss(1.15, 1.32, z) * (1.0 - ss(1.42, 1.50, z))
        d += wt[:, None] * trunk(P, 0.08 * lat, 0.03 * lat)
        pec = (gauss(P[:, 0], 0.08, 0.06) + gauss(P[:, 0], -0.08, 0.06)) * gauss(z, 1.36, 0.05) * front(P)
        d[:, 1] -= wt * 0.018 * pec
        d[:, 1] += wt * 0.015 * belly
        d += arms(None, None, None, lambda t: 0.22 * (gauss(t, 0.15, 0.2) + 0.8 * gauss(t, 0.55, 0.18)), lambda t: 0.14 * gauss(t, 0.25, 0.3))
        d += legs(lambda t: 0.10 + 0 * t, lambda t: 0.10 * gauss(t, 0.3, 0.3))
    elif morph == "Female":
        # The bust (user, 2026-12-12: bigger): a gentle slope above, a rounder, fuller underside.
        bz = 1.34
        sz = np.where(z > bz, 0.075, 0.06)
        for sx in (1.0, -1.0):
            g = np.exp(-(((P[:, 0] - sx * 0.09) / 0.068) ** 2 + ((z - bz) / sz) ** 2)) * front(P, 0.03, 0.12)
            d[:, 1] -= wt * 0.085 * g
            d[:, 2] += wt * 0.002 * g
            d[:, 0] += wt * sx * 0.012 * g
        waist = gauss(z, 1.14, 0.06) * above_belt
        d += wt[:, None] * trunk(P, -0.10 * waist, -0.05 * waist)
        d[:, 1] += wt * 0.04 * belly
        shoulder = (wt * ss(1.34, 1.42, z) * ss(0.08, 0.16, np.abs(P[:, 0])) + (ual + uar))
        d[:, 0] -= np.sign(P[:, 0]) * 0.03 * np.clip(shoulder, 0, 1) * ss(1.25, 1.40, z)
        d += arms(None, None, None, lambda t: -0.12 + 0 * t, lambda t: -0.12 + 0 * t)
        for hw, b in ((hal, "hand_l"), (har, "hand_r")):
            d += (hw * 0.10)[:, None] * (BONE[b] - P)
        d += legs(lambda t: 0.0 * t, lambda t: -0.07 + 0 * t)
    return d * body[:, None]


def strands(o, co=None, mid=None):
    """Each hair of a strands object: per vertex, which hair and where its root is (and the root's centre point).
    co, mid: other positions and centres to read the roots from (the head as it was before head_shape)."""
    given = co is not None
    me = o.data
    n = len(me.vertices)
    parent = np.arange(n)

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    ev = np.empty(len(me.edges) * 2, np.int32)
    me.edges.foreach_get("vertices", ev)
    for a, b in ev.reshape(-1, 2):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb
    hair = np.array([find(i) for i in range(n)])
    lv = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", lv)
    uv = np.empty(len(me.loops) * 2, np.float32)
    me.uv_layers["UVMap"].data.foreach_get("uv", uv)
    vy = np.zeros(n, np.float32)
    vy[lv] = uv.reshape(-1, 2)[:, 1]
    t = np.where(vy > -0.5, 1.0 - vy, -1.0 - vy)
    if not given:
        co = np.empty(n * 3, np.float32)
        me.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        mid = np.empty(n * 3, np.float32)
        me.attributes["centre"].data.foreach_get("vector", mid)
        mid = mid.reshape(-1, 3)
    _, inv = np.unique(hair, return_inverse=True)
    order = np.lexsort((t, inv))
    first = np.ones(n, bool)
    first[1:] = inv[order][1:] != inv[order][:-1]
    root_of = np.empty(inv.max() + 1, np.int64)
    root_of[inv[order][first]] = order[first]
    root = mid[root_of[inv]]
    return co, mid, root, t


def skin_surface():
    """The skin under the beard (LOD0 head, neck and kerchief), to shave down onto."""
    co, tri, base = [], [], 0
    for name in ("Head", "Torso", "Kerchief"):
        me = bpy.data.objects[name].data
        me.calc_loop_triangles()
        co += [tuple(v.co) for v in me.vertices]
        tri += [tuple(base + i for i in t.vertices) for t in me.loop_triangles]
        base += len(me.vertices)
    return BVHTree.FromPolygons(co, tri)


def shaved(points, bvh, depth=0.003, old=None):
    """Each point onto the nearest skin, then a little under it. (Under means towards the middle of the neck or head:
    some of the old neck's faces point inwards.) old: the points where they were before head_shape."""
    out = np.empty_like(points)
    below = (points if old is None else old)[:, 2] < 1.592
    for i, p in enumerate(points):
        if below[i]:
            # Below the chin the old neck and kerchief are no tight shell: tuck it deep into the neck instead.
            out[i] = (p[0] * 0.3, -0.005 + (p[1] + 0.005) * 0.3, p[2])
            continue
        loc, nrm, _, _ = bvh.find_nearest(Vector(p))
        if loc is None:
            out[i] = p
            continue
        axis = Vector((0.0, -0.005, loc.z)) if loc.z < 1.6 else HEAD_CENTRE
        if nrm.dot(loc - axis) < 0.0:
            nrm = -nrm
        out[i] = np.array(loc - depth * nrm)
    return out


def base_name(o):
    n = o.name
    for suffix in ("_LOD1", "_LOD2"):
        if n.endswith(suffix):
            n = n[: -len(suffix)]
    return n


def set_keys(o, deltas, centre_deltas=None):
    me = o.data
    if me.shape_keys:
        o.shape_key_clear()
    for k in list(me.attributes.keys()):
        if k.startswith("centre_"):
            me.attributes.remove(me.attributes[k])
    co = np.empty(len(me.vertices) * 3, np.float32)
    me.vertices.foreach_get("co", co)
    o.shape_key_add(name="Basis", from_mix=False)
    for name in MORPHS:
        kb = o.shape_key_add(name=name, from_mix=False)
        kb.value = 0.0  # (Blender 5 adds them switched fully on)
        d = deltas.get(name)
        if d is not None:
            kb.data.foreach_set("co", (co + d.astype(np.float32).ravel()))
        if centre_deltas is not None:
            a = me.attributes.new("centre_" + name, "FLOAT_VECTOR", "POINT")
            a.data.foreach_set("vector", centre_deltas.get(name, np.zeros((len(me.vertices), 3))).astype(np.float32).ravel())


# =====================================================================================================================
# 3. The head's own shape (user, 2026-12-12: "fix the head shape the player looks like an egg")
# =====================================================================================================================
# The old head is a smooth egg: 9.5 cm from the mouth to the bottom of the chin (about 5 on a real face), no corners to
# its jaw (the face narrows evenly from the cheeks to a small round chin), no chin and no cheekbones. head_shape moves
# everything near it by position (skin, neck, kerchief, beard, hairs, eye patch...), so it all stays together. It works
# from the head as stage 4 left it (kept in the "head_base" attribute the first time), so it can rerun; the shape keys
# are made on the new head afterwards, with their fields read on the old positions they were tuned on.
CHIN_LIFT = 0.40  # share of the way the face below the nose is drawn up towards it


def head_shape(P):
    x, y, z = P[:, 0], P[:, 1], P[:, 2]
    ax = np.abs(x)
    d = np.zeros_like(P)
    # A shorter chin: the lower face drawn up towards the nose; all of it at the chin, less under it, none behind the
    # jaw. The neck under the chin follows, less and less down to the kerchief.
    zt, zc = 1.69, 1.585
    fwd = ss(-0.03, -0.10, y)
    reach = np.where(z >= zc, 1.0, ss(1.53, zc, z))
    d[:, 2] += CHIN_LIFT * np.maximum(zt - np.maximum(z, zc), 0.0) * ss(zt + 0.01, zt - 0.02, z) * fwd * reach
    # A jaw with corners: the bottom of the face wider at its sides (not at the chin's middle, nor behind the ears).
    jaw = gauss(z, 1.605, 0.03) * ss(0.02, 0.05, ax) * ss(0.02, -0.03, y)
    d[:, 0] += x * 0.17 * jaw
    # A chin: a little forward, and squarer at the bottom.
    chin = np.exp(-((x / 0.03) ** 2 + ((z - 1.600) / 0.02) ** 2)) * ss(-0.07, -0.10, y)
    d[:, 1] -= 0.006 * chin
    d[:, 0] += x * 0.25 * gauss(z, 1.592, 0.015) * ss(-0.05, -0.08, y) * ss(0.05, 0.02, ax)
    # Cheekbones, and a little hollow under them.
    bone = np.exp(-(((ax - 0.062) / 0.022) ** 2 + ((z - 1.705) / 0.013) ** 2)) * ss(-0.06, -0.085, y)
    d[:, 0] += np.sign(x) * 0.004 * bone
    d[:, 1] -= 0.004 * bone
    hollow = np.exp(-(((ax - 0.062) / 0.022) ** 2 + ((z - 1.668) / 0.016) ** 2)) * ss(-0.06, -0.085, y)
    d[:, 1] += 0.004 * hollow
    return d


def head_base(o, attr="head_base", current=None):
    """Positions (or, attr "head_base_centre", hair centres) as they were before head_shape, or None if it never ran."""
    me = o.data
    a = me.attributes.get(attr)
    if a is None:
        return None
    b = np.empty(len(me.vertices) * 3, np.float32)
    a.data.foreach_get("vector", b)
    b = b.reshape(-1, 3).astype(np.float64)
    if current is not None:
        unset = ~np.any(b != 0.0, axis=1)  # (a vertex added since: none should be)
        b[unset] = current[unset]
    return b


def keep_base(o, attr, values):
    me = o.data
    if attr not in me.attributes:
        a = me.attributes.new(attr, "FLOAT_VECTOR", "POINT")
        a.data.foreach_set("vector", values.astype(np.float32).ravel())


def shape_head():
    for col in LODS:
        for o in sorted(col.objects, key=lambda o: o.name):
            if o.type != "MESH" or o.get("section") in (None, "CoatSkirt") or base_name(o) in LONG_HAIR + ("Collar", "Lids_R", "Bandana", "Sash"):
                continue  # (her long hair and the collar are made again on the new head)
            me = o.data
            n = len(me.vertices)
            co = np.empty(n * 3, np.float32)
            me.vertices.foreach_get("co", co)
            co = co.reshape(-1, 3).astype(np.float64)
            if co[:, 2].max() < 1.40:
                continue
            if me.shape_keys:
                o.shape_key_clear()  # (the mesh keeps the basis; make_shapes makes them again)
            P0 = head_base(o, current=co)
            if P0 is None:
                P0 = co
                keep_base(o, "head_base", P0)
            name = base_name(o)
            if name in HAIR:
                mid = np.empty(n * 3, np.float32)
                me.attributes["centre"].data.foreach_get("vector", mid)
                mid = mid.reshape(-1, 3).astype(np.float64)
                M0 = head_base(o, "head_base_centre", current=mid)
                if M0 is None:
                    M0 = mid
                    keep_base(o, "head_base_centre", M0)
                root0 = strands(o, P0, M0)[2]
                d = head_shape(root0)  # each hair moves whole, with its root
                me.attributes["centre"].data.foreach_set("vector", (M0 + d).astype(np.float32).ravel())
            else:
                d = head_shape(P0)
                if name.startswith(RIGID):
                    d[:] = d.mean(0)
            me.vertices.foreach_set("co", (P0 + d).astype(np.float32).ravel())
            me.update()
            moved = np.linalg.norm(d, axis=1)
            if moved.max() > 0.0005:
                log("HEAD %-22s %6d verts  moved %.1fcm at most" % (o.name, n, moved.max() * 100))


def follow_skin(o, skin):
    """The collar's shape keys: each vertex moves as the neck's skin under it does (the neck's own shapes widen it by
    distance from its middle, which would let the skin through a collar standing clear of it)."""
    sco, sdeltas = skin
    kd = KDTree(len(sco))
    for i, p in enumerate(sco):
        kd.insert(p, i)
    kd.balance()
    A = head_base(o, "collar_anchor")
    idx, wts = [], []
    for a in A:
        near = kd.find_n(a, 6)
        d = np.array([max(x[2], 1e-5) for x in near])
        idx.append([x[1] for x in near])
        wts.append(1.0 / d ** 2)
    idx, wts = np.array(idx), np.array(wts)
    wts /= wts.sum(1, keepdims=True)
    deltas = {m: (sdeltas[m][idx] * wts[..., None]).sum(1) for m in sdeltas}
    set_keys(o, deltas)
    big = {m: float(np.linalg.norm(d, axis=1).max()) for m, d in deltas.items()}
    log("SHAPES %-22s %6d verts  " % (o.name, len(A)) + "  ".join("%s %.1fcm" % (m, v * 100) for m, v in big.items()) + " (as the neck)")


def make_shapes():
    bvh = skin_surface()
    for lod, col in enumerate(LODS):
        later, skin = [], None
        for o in sorted(col.objects, key=lambda o: o.name):
            if o.type != "MESH" or o.get("section") in (None, "CoatSkirt"):
                continue
            name = base_name(o)
            me = o.data
            n = len(me.vertices)
            if name == "Collar":
                later.append(o)
                continue
            if name in LONG_HAIR:
                # Hers alone: the Female shape lets it down; the others move it as they move her (where it hangs).
                co = mesh_co(o)
                fco = head_base(o, "female_co")
                W = region_weights(o)
                deltas, cdeltas = {}, {}
                for m in MORPHS:
                    if m == "Female":
                        deltas[m] = fco - co
                    elif m != "Shave":
                        deltas[m] = head_fields(fco, m) + body_fields(fco, W, m)
                if name == "LongHairStrands":
                    mid = head_base(o, "centre")
                    fmid = head_base(o, "female_centre")
                    for m in deltas:
                        cdeltas[m] = fmid - mid if m == "Female" else head_fields(fmid, m) + body_fields(fmid, W, m)
                    set_keys(o, deltas, cdeltas)
                else:
                    set_keys(o, deltas)
                log("SHAPES %-22s %6d verts (her long hair)" % (o.name, n))
                continue
            if name in HAIR:
                co, mid, root, t = strands(o)
                P0, M0 = head_base(o, current=co), head_base(o, "head_base_centre", current=mid)
                root0 = strands(o, P0, M0)[2] if P0 is not None and M0 is not None else root
                deltas, cdeltas = {}, {}
                for m in MORPHS:
                    if m == "Shave":
                        if name != "BeardStrands":
                            continue
                        uniq, first, inv = np.unique(np.round(root, 6), axis=0, return_index=True, return_inverse=True)
                        target = shaved(uniq, bvh, old=root0[first])[inv.ravel()]
                        deltas[m], cdeltas[m] = target - co, target - mid
                        continue
                    rigid = head_fields(root0, m)
                    if m == "Female":
                        rigid += woman_face(root)
                    deltas[m], cdeltas[m] = rigid.copy(), rigid.copy()
                    if m == "Female" and name == "PonytailStrands":
                        # Folded away under her long hair, into the knot.
                        knot = np.array([0.0, 0.095, 1.664])
                        deltas[m], cdeltas[m] = knot - co, knot - mid
                    if m == "Female" and name == "BrowStrands":
                        # Finer brows: shorter hairs.
                        deltas[m] += (root - co) * 0.75
                        cdeltas[m] += (root - mid) * 0.75
                set_keys(o, deltas, cdeltas)
                log("SHAPES %-22s %6d verts (hairs)" % (o.name, n))
                continue
            co = np.empty(n * 3, np.float32)
            me.vertices.foreach_get("co", co)
            P = co.reshape(-1, 3).astype(np.float64)
            P0 = head_base(o, current=P)
            P0 = P if P0 is None else P0  # (the fields were tuned on the head before head_shape)
            W = region_weights(o)
            L = lock(P0)[:, None]
            deltas = {}
            for m in MORPHS:
                if m == "Shave":
                    if name == "Beard":
                        deltas[m] = shaved(P, bvh, old=P0) - P
                    continue
                d = (head_fields(P0, m) + body_fields(P0, W, m)) * L
                if m == "Female":
                    d += woman_face(P)
                    if name == "Head":
                        d += woman_smooth(o, P)
                    if name == "EyePatch":
                        d = (np.array(HEAD_CENTRE[:]) - P) * 0.35  # (folded away into her head)
                if name.startswith(RIGID):
                    d[:] = d.mean(0)  # props move without bending
                if name.startswith("Brow_") and m == "Female":
                    zc = P[:, 2].mean()
                    d[:, 2] += (zc - P[:, 2]) * 0.7
                deltas[m] = d
            set_keys(o, deltas)
            big = {m: float(np.linalg.norm(d, axis=1).max()) for m, d in deltas.items()}
            log("SHAPES %-22s %6d verts  " % (o.name, n) + "  ".join("%s %.1fcm" % (m, v * 100) for m, v in big.items()))
            if name == "Torso":
                skin = (P, deltas)
        for o in later:
            follow_skin(o, skin)


# =====================================================================================================================
# 4. The skin where the beard was (user, 2026-12-13: a woman looked like "a man with stubble")
# =====================================================================================================================
# fix_textures fills the skin under the beard from bare skin at least 2 cm clear of it: the neck, the nose and the
# forehead, all darker than the cheeks next to the beard. Round the mouth, on the chin and along the jaw it came out
# about half as bright as the cheeks: a shadow where the beard was, which reads as stubble on a clean face. This brings
# what was filled (whatever differs from stage 3's texture) up to the bare skin round it, cheeks above and neck below,
# keeping its own detail. It works on the textures and the head as they are now, so it can run again.
EVEN_TOP_Z = 1.735  # bare skin above this (eye sockets, forehead under the hat) is too dark to set the level


def even_beard_skin():
    pos, oid = bake_positions()
    anything = oid > 0
    oid[oid == OTHER_ID] = 0

    def load(path):
        img = bpy.data.images.load(path, check_existing=False)
        img.colorspace_settings.name = "Non-Color"
        w, h = img.size
        px = np.empty(w * h * 4, np.float32)
        img.pixels.foreach_get(px)
        bpy.data.images.remove(img)
        return px.reshape(h, w, 4)

    bc = load(os.path.join(TEX, "T_Pirate_Body_BaseColor.png"))
    old = load(os.path.join(pc.WORK, "T_Pirate_Body_BaseColor_stage3.png"))
    mk = load(os.path.join(TEX, "T_Pirate_Body_Mask.png"))
    cls = np.floor(np.clip(mk[..., 2], 0.0, 1.0) * 16.0).astype(np.int32)
    lin = np.where(bc[..., :3] <= 0.04045, bc[..., :3] / 12.92, ((bc[..., :3] + 0.055) / 1.055) ** 2.4)
    lum = lin @ np.array([0.2126, 0.7152, 0.0722])
    lo = np.array([-0.13, -0.18, 1.42])
    hi = lo + np.array([0.26, 0.32, 0.42])
    head = (oid > 0) & (oid != 3) & np.all((pos > lo) & (pos < hi), -1)
    skin = head & ((cls == pc.CLS_SKIN) | (cls == CLS_LIPS))
    def grow(m, n):
        for _ in range(n):
            g = m.copy()
            g[1:] |= m[:-1]
            g[:-1] |= m[1:]
            g[:, 1:] |= m[:, :-1]
            g[:, :-1] |= m[:, 1:]
            m = g
        return m

    changed = skin & np.any(np.abs(bc[..., :3] - old[..., :3]) > 3.5 / 255.0, -1)
    # (closed, so the thin lines where the fill happened to match the old colour aren't left out, and a little wider:
    # skin that is already as bright as round it is left as it is)
    filled = skin & grow(~grow(~grow(changed, 6), 6), 2)
    near = grow(filled, 4)  # (the bare skin a few texels clear of it sets the level)
    plain = skin & (cls != CLS_LIPS)
    src = plain & ~near & (pos[..., 2] < EVEN_TOP_Z)
    log("EVEN filled %d texels; %d bare ones set the level" % (filled.sum(), src.sum()))
    # The level the bare skin round it would carry in, against the level it has (both smooth, a few mm across).
    want = fill3d(pos[src], lum[src][:, None], pos[filled], lo, voxel=0.003)[:, 0]
    have = fill3d(pos[plain], lum[plain][:, None], pos[filled], lo, voxel=0.003)[:, 0]
    gain = np.clip(want / np.maximum(have, 1e-4), 1.0, 3.0)
    log("EVEN brightness %.3f -> %.3f (median), gain %s (10/50/90%%)" % (
        float(np.median(lum[filled])), float(np.median(lum[filled] * gain)), np.round(np.percentile(gain, [10, 50, 90]), 2)))
    lin[filled] = np.minimum(lin[filled] * gain[:, None], 1.0)

    # Freshen the gutters round them (what mip maps blend in), as fix_textures does.
    gutter = grow(filled, 6) & ~anything
    known = anything.copy()
    for _ in range(4):
        acc = np.zeros(lin.shape, np.float32)
        cnt = np.zeros(lin.shape[:2], np.float32)
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            acc += np.roll(np.roll(lin * known[..., None], dy, 0), dx, 1)
            cnt += np.roll(np.roll(known.astype(np.float32), dy, 0), dx, 1)
        upd = gutter & ~known & (cnt > 0)
        lin[upd] = acc[upd] / cnt[upd][:, None]
        known |= upd

    srgb = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * np.power(np.maximum(lin, 0), 1 / 2.4) - 0.055)
    bc[..., :3] = srgb
    bc[..., 3] = 1.0
    write_png("T_Pirate_Body_BaseColor", np.clip(np.round(bc * 255.0), 0, 255).astype(np.uint8))
    log("EVEN saved T_Pirate_Body_BaseColor")
    for img in bpy.data.images:
        if img.filepath and os.path.basename(bpy.path.abspath(img.filepath)) == "T_Pirate_Body_BaseColor.png":
            img.reload()


# =====================================================================================================================
# 5. The woman's own look (user, 2026-12-13: she was "the man with a few tweaks")
# =====================================================================================================================
# Her face (woman_face, on the head as it is now, added to the Female shape): a smaller head on a longer neck, bigger
# eyes, a small nose, fuller lips turned up a little at the corners, rounder cheeks, brows a little higher, and the
# wrinkles smoothed out of the skin (woman_smooth). Both eyes and no patch: Eye_R is the left eye mirrored (under the
# patch there was only the socket), and the patch folds away into her head.
# Long hair, hers alone (make_woman): in the mesh it is folded up small inside the head, so nothing of it shows on a man,
# and the Female shape lets it down. It is grown on her shape (head, neck and coat as the Female shape makes them),
# parted in the middle under the hat, over the ears and down behind the shoulders to the shoulder blades. LongHairStrands
# are separate hairs like stage 4's; LongHair is a dark undercoat of broad locks under them (and all of it there is at
# LOD2). make_shapes reads the grown shape from their "female_co" (and "female_centre") attributes. Her ponytail folds away
# under it.
LONG_HAIR = ("LongHairStrands", "LongHair")
EYE_L = np.array([0.0361, -0.102, 1.7363])  # the middle of the left eye (the right one is its mirror)
FOLD = 0.05                                  # the long hair's size in the mesh, as a share of hers (any smaller and
                                             # Unreal's import drops its triangles as too small)
LONG_COUNT = {0: 5500, 1: 1500}              # hairs
LONG_SEGMENTS = {0: 8, 1: 4}
LOCKS = {0: 72, 1: 56, 2: 44}                # undercoat locks
LOCK_SEGMENTS = {0: 8, 1: 5, 2: 4}
HAIR_BONES = (("spine_05", 1.46), ("neck_01", 1.53), ("neck_02", 1.58), ("head", 1.635))


def woman_face(P):
    x, y, z = P[:, 0], P[:, 1], P[:, 2]
    ax = np.abs(x)
    d = np.zeros_like(P)
    front = ss(-0.05, -0.085, y)
    # Bigger eyes: each eye and its lids 12% bigger round its middle.
    for sx in (1.0, -1.0):
        c = EYE_L * np.array([sx, 1.0, 1.0])
        r = np.linalg.norm(P - c, axis=1)
        d += (P - c) * (0.12 * ss(0.028, 0.015, r) * ss(-0.07, -0.085, y))[:, None]
    # A small nose: drawn back towards its root, narrower, and the tip turned up a little.
    nose = np.exp(-((x / 0.030) ** 2 + ((z - 1.710) / 0.024) ** 2)) * ss(-0.122, -0.134, y)
    d[:, 0] -= x * 0.40 * nose
    d[:, 1] += (-0.128 - y) * 0.42 * nose
    d[:, 2] += (0.002 + (1.712 - z) * 0.15) * nose
    # Fuller lips, the corners turned up a little.
    _, _, zm, half = mouth_params()
    band = np.exp(-((x / (half * 1.1)) ** 4)) * ss(0.014, 0.006, np.abs(z - zm)) * ss(-0.11, -0.122, y)
    d[:, 2] += (z - zm) * 0.35 * band
    d[:, 1] -= 0.0016 * band
    d[:, 0] -= x * 0.08 * band
    d[:, 2] += 0.004 * np.clip(ax / half, 0.0, 1.2) ** 2 * band
    # Narrower nostrils.
    wings = np.exp(-(((ax - 0.020) / 0.010) ** 2 + ((z - 1.693) / 0.010) ** 2)) * ss(-0.115, -0.128, y)
    d[:, 0] -= x * 0.30 * wings
    # A narrower jaw and a smaller, rounder chin.
    d[:, 0] -= x * 0.10 * ss(1.70, 1.64, z) * ss(0.04, -0.02, y) * ss(1.55, 1.59, z)
    chin = np.exp(-((x / 0.03) ** 2 + ((z - 1.615) / 0.02) ** 2)) * ss(-0.05, -0.09, y)
    d[:, 2] += 0.003 * chin
    d[:, 1] += 0.003 * chin
    # Rounder cheeks, and the brows a little higher.
    d[:, 1] -= 0.003 * np.exp(-(((ax - 0.050) / 0.020) ** 2 + ((z - 1.695) / 0.020) ** 2)) * front
    d[:, 2] += 0.002 * gauss(z, 1.764, 0.010) * ss(0.008, 0.02, ax) * ss(0.075, 0.05, ax) * front
    # A smaller head (hat, hair and all) on a longer neck.
    d += (np.array([0.0, -0.005, 1.62]) - P) * (0.05 * ss(1.58, 1.66, z))[:, None]
    d[:, 2] += 0.008 * ss(1.50, 1.60, z)
    return d


def wrinkle_mask(P):
    """Where the skin is smoothed for her: the forehead, round the eyes, the cheeks, the lines from the nose to the mouth
    and where the beard was; not the eyes, the nose or the lips."""
    x, y, z = P[:, 0], P[:, 1], P[:, 2]
    ax = np.abs(x)
    forehead = ss(1.752, 1.768, z)
    crows = np.exp(-(((ax - 0.068) / 0.016) ** 2 + ((z - 1.735) / 0.018) ** 2))
    lower = ss(1.60, 1.62, z) * ss(1.715, 1.70, z) * ss(0.012, 0.025, ax)
    m = ss(-0.04, -0.07, y) * np.maximum(np.maximum(forehead, crows), lower)
    for sx in (1.0, -1.0):
        m *= ss(0.017, 0.024, np.linalg.norm(P - EYE_L * np.array([sx, 1.0, 1.0]), axis=1))
    m *= 1.0 - ss(0.3, 0.7, np.exp(-((x / 0.026) ** 2 + ((z - 1.712) / 0.022) ** 2)))
    _, _, zm, half = mouth_params()
    return m * (1.0 - ss(half + 0.008, half, ax) * ss(0.011, 0.006, np.abs(z - zm)))


def woman_smooth(o, P):
    """Taubin smoothing (no shrinking) of the head's skin where wrinkle_mask says; the boundary stays."""
    me = o.data
    n = len(P)
    ev = np.empty(len(me.edges) * 2, np.int32)
    me.edges.foreach_get("vertices", ev)
    ev = ev.reshape(-1, 2)
    le = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("edge_index", le)
    open_edges = np.bincount(le, minlength=len(me.edges)) < 2
    m = wrinkle_mask(P)
    m[ev[open_edges].ravel()] = 0.0
    deg = np.maximum(np.bincount(ev.ravel(), minlength=n), 1).astype(np.float64)
    Q = P.copy()
    for _ in range(14):
        for lam in (0.55, -0.58):
            acc = np.zeros_like(Q)
            np.add.at(acc, ev[:, 0], Q[ev[:, 1]])
            np.add.at(acc, ev[:, 1], Q[ev[:, 0]])
            Q += (lam * m)[:, None] * (acc / deg[:, None] - Q)
    return Q - P


def mesh_co(o):
    n = len(o.data.vertices)
    co = np.empty(n * 3, np.float32)
    o.data.vertices.foreach_get("co", co)
    return co.reshape(-1, 3).astype(np.float64)


def female_positions(o):
    """The object as the Female shape makes it (near enough: not the smoothing)."""
    P = mesh_co(o)
    P0 = head_base(o, current=P)
    P0 = P if P0 is None else P0
    d = (head_fields(P0, "Female") + body_fields(P0, region_weights(o), "Female")) * lock(P0)[:, None] + woman_face(P)
    if o.name == "EyePatch":
        d = (np.array(HEAD_CENTRE[:]) - P) * 0.35
    return P + d


def bvh_of(names):
    co, tri, base = [], [], 0
    for name in names:
        o = bpy.data.objects[name]
        P = female_positions(o)
        me = o.data
        me.calc_loop_triangles()
        t = np.empty(len(me.loop_triangles) * 3, np.int32)
        me.loop_triangles.foreach_get("vertices", t)
        co.append(P)
        tri.append(t.reshape(-1, 3) + base)
        base += len(P)
    co, tri = np.concatenate(co), np.concatenate(tri)
    return BVHTree.FromPolygons(co.tolist(), tri.tolist())


def outward(nrm, loc):
    axis = Vector((0.0, -0.005, loc.z)) if loc.z < 1.6 else HEAD_CENTRE
    return -nrm if nrm.dot(loc - axis) < 0.0 else nrm


def make_lids_r():
    """The right eye's lids: under the patch the socket was only a cut, bigger than the eye, so the inside of the head
    showed round it. Lids_R is the skin round the left eye mirrored, laid over it (its edge drawn onto the cheek round
    it); on a man the patch covers it."""
    E = EYE_L * np.array([-1.0, 1.0, 1.0])
    flip = np.array([-1.0, 1.0, 1.0])
    for lod in range(3):
        head = lod_object("Head", lod)
        name = "Lids_R" if lod == 0 else "Lids_R_LOD%d" % lod
        old = bpy.data.objects.get(name)
        if old:
            bpy.data.objects.remove(old)
        H = mesh_co(head)
        hm = head.data
        hm.calc_loop_triangles()
        lv = np.empty(len(hm.loop_triangles) * 3, np.int32)
        hm.loop_triangles.foreach_get("vertices", lv)
        lv = lv.reshape(-1, 3)
        right = BVHTree.FromPolygons(H.tolist(), lv[(H[lv, 0] < -0.003).all(1)].tolist())
        o = head.copy()
        o.data = head.data.copy()
        o.name = o.data.name = name
        for c in head.users_collection:
            c.objects.link(o)
        if o.data.shape_keys:
            o.shape_key_clear()
        bm = bmesh.new()
        bm.from_mesh(o.data)
        far = [f for f in bm.faces if any(v.co.x < 0.003 or (Vector(v.co) - Vector(EYE_L)).length > 0.022 for v in f.verts)]
        bmesh.ops.delete(bm, geom=far, context="FACES")
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context="VERTS")
        bm.to_mesh(o.data)
        bm.free()
        me = o.data
        P = mesh_co(o) * flip
        r = np.linalg.norm(P - E, axis=1)
        edge = ss(0.015, 0.021, r)
        for i in np.nonzero(edge > 0.0)[0]:
            loc, nrm, _, _ = right.find_nearest(Vector(P[i]))
            if loc is not None:
                nrm = outward(nrm, loc)
                P[i] += (np.array(loc + nrm * 0.0003) - P[i]) * edge[i]
        me.vertices.foreach_set("co", P.astype(np.float32).ravel())
        if "head_base" in me.attributes:  # (the left eye's: its shapes are read where it is now)
            me.attributes.remove(me.attributes["head_base"])
        if "custom_normal" in me.attributes:
            me.attributes.remove(me.attributes["custom_normal"])
        me.flip_normals()
        me.update()
        log("WOMAN %s: %d faces" % (name, len(me.polygons)))


def close_pinholes():
    """Pinholes in the face (a few mm, at the corners of the mouth, left when the old mouth was cut): closed, their new
    faces taking the UVs round them."""
    for lod in range(3):
        o = lod_object("Head", lod)
        bm = bmesh.new()
        bm.from_mesh(o.data)
        uvl = bm.loops.layers.uv["UVMap"]
        small = []
        for comp in boundary_loops(bm):
            pts = np.array([v.co[:] for e in comp for v in e.verts])
            if len(comp) <= 9 and np.ptp(pts, 0).max() < 0.008:
                small += comp
        if not small:
            bm.free()
            continue
        made = bmesh.ops.holes_fill(bm, edges=small, sides=9)["faces"]
        for f in made:
            for l in f.loops:
                near = [m for m in l.vert.link_loops if m.face not in made]
                if near:
                    l[uvl].uv = near[0][uvl].uv
            f.smooth = True
        bm.to_mesh(o.data)
        bm.free()
        o.data.update()
        log("FACE %s: closed %d pinholes" % (o.name, len(made)))


def make_eye_r():
    """The right eye: the left one mirrored (the head's right socket is its mirror too)."""
    flip = np.array([-1.0, 1.0, 1.0])
    for lod in range(3):
        src = lod_object("Eye", lod)
        name = "Eye_R" if lod == 0 else "Eye_R_LOD%d" % lod
        old = bpy.data.objects.get(name)
        if old:
            bpy.data.objects.remove(old)
        o = src.copy()
        o.data = src.data.copy()
        o.name = o.data.name = name
        for c in src.users_collection:
            c.objects.link(o)
        if o.data.shape_keys:
            o.shape_key_clear()
        me = o.data
        me.vertices.foreach_set("co", (mesh_co(o) * flip).astype(np.float32).ravel())
        hb = head_base(o)
        if hb is not None:
            me.attributes["head_base"].data.foreach_set("vector", (hb * flip).astype(np.float32).ravel())
        if "custom_normal" in me.attributes:
            me.attributes.remove(me.attributes["custom_normal"])
        me.flip_normals()
        me.update()
        # (left and right bones swap; the eye only follows the head, but to be sure)
        groups = list(o.vertex_groups)
        for g in groups:
            g.name = g.name + "~"
        for g in groups:
            b = g.name[:-1]
            g.name = b[:-2] + ("_r" if b.endswith("_l") else "_l") if b.endswith(("_l", "_r")) else b
        log("WOMAN %s made" % name)


def hair_texel():
    """A UV in the middle of the hair (HairBack's biggest hair-coloured piece of the Body atlas)."""
    mk = read_png("T_Pirate_Body_Mask")
    h, w, _ = mk.shape
    me = bpy.data.objects["HairBack"].data
    uv = np.empty(len(me.loops) * 2, np.float32)
    me.uv_layers["UVMap"].data.foreach_get("uv", uv)
    uv = uv.reshape(-1, 2)
    best, out = 0.0, None
    for p in me.polygons:
        u = uv[p.loop_start:p.loop_start + p.loop_total]
        c = u.mean(0)
        px = mk[int(np.clip(c[1], 0, 0.9999) * h), int(np.clip(c[0], 0, 0.9999) * w)]
        e = np.ptp(u, axis=0)
        area = e[0] * e[1]
        if int(px[2] / 255.0 * 16.0) == pc.CLS_HAIR and area > best:
            best, out = area, c
    return out


def hair_weights(o, z):
    """Head at the top, then the neck, the chest bone below (by height)."""
    hz = np.array([b[1] for b in HAIR_BONES])
    for k, (bone, _) in enumerate(HAIR_BONES):
        w = np.interp(z, hz, np.eye(len(HAIR_BONES))[k])
        idx = np.nonzero(w > 0.001)[0]
        g = o.vertex_groups.new(name=bone)
        for i in idx:
            g.add([int(i)], float(w[i]), "REPLACE")


def long_roots(scalp, count, rng, around=0.0):
    """Roots under the hat's brim: parted at the front, down to the temples, over the ears, the nape at the back
    (only from around degrees, from the front, round to the back)."""
    pts, nrm, ang = [], [], []
    while len(pts) < count:
        th = rng.uniform(-math.pi, math.pi)
        if abs(math.degrees(th)) < around:
            continue
        z = rng.uniform(1.62, 1.795)
        a = abs(math.degrees(th))
        low = 1.782 if a < 40 else 1.748 if a < 75 else 1.772 if a < 108 else 1.70 if a < 122 else 1.625
        if z < low:
            continue
        d = Vector((math.sin(th), -math.cos(th), 0.0))
        start = Vector((0.0, 0.0, z)) + d * 0.3
        loc, n, _, _ = scalp.ray_cast(start, -d, 0.35)
        if loc is None:
            continue
        pts.append(loc[:])
        nrm.append(outward(n, loc)[:])
        ang.append(th)
    return np.array(pts), np.array(nrm), np.array(ang)


def drape(body, roots, normals, angles, length, layer, segs, rng):
    """Each hair from its root: combed away from the parting along the head, then hanging, kept out of her body (each
    at its own height over it, so they lie in layers)."""
    count = len(roots)
    curves = np.zeros((count, segs + 1, 3))
    for i in range(count):
        a = abs(math.degrees(angles[i]))
        sx = math.copysign(1.0, roots[i][0] if abs(roots[i][0]) > 1e-4 else rng.uniform(-1, 1))
        side = ss(40.0, 70.0, np.array(a)).item()
        back = ss(105.0, 135.0, np.array(a)).item()
        comb = Vector((sx * 1.0, 0.45, -0.25)) * (1 - side) + Vector((sx * 0.15, 0.75, -0.65)) * side
        comb = comb * (1 - back) + Vector((sx * 0.10, 0.25, -1.0)) * back
        # (hanging, a little back behind the shoulders at the sides, and in against her back at the back)
        fall = Vector((sx * 0.08, 0.30 * (1 - back) - 0.12 * back, -1.0)).normalized()
        n = Vector(normals[i])
        q = Vector(roots[i])
        curves[i, 0] = q - n * 0.002
        step = length[i] / segs
        off = layer[i]
        for k in range(1, segs + 1):
            w = min(1.0, (k - 0.5) / segs / 0.4)
            d = (comb.normalized() * (1.0 - w) + fall * w).normalized()
            q2 = q + d * step
            loc, sn, _, _ = body.find_nearest(q2)
            if loc is not None:
                sn = outward(sn, loc)
                h = (q2 - loc).dot(sn)
                if h < off or h < off + (0.012 if loc.z > 1.60 else 0.006):  # (out of her; lying on her)
                    q2 = loc + sn * off
            q = q2
            curves[i, k] = q[:]
    return curves


def hang(body, rng, count, segs, scalp, guides=None, pull=0.55, lay=(0.003, 0.009), around=0.0):
    roots, normals, angles = long_roots(scalp, count, rng, around)
    a = np.abs(np.degrees(angles))
    length = (0.29 + 0.07 * ss(100.0, 150.0, a)) * rng.uniform(0.88, 1.1, count)
    layer = lay[0] + lay[1] * rng.random(count) ** 0.7
    curves = drape(body, roots, normals, angles, length, layer, segs, rng)
    if guides is not None:
        g_curves, g_roots = guides
        x0, x1 = np.linspace(0, 1, g_curves.shape[1]), np.linspace(0, 1, segs + 1)
        g = np.stack([[np.interp(x1, x0, gc[:, k]) for k in range(3)] for gc in g_curves]).transpose(0, 2, 1)
        d2 = ((roots[:, None, :] - g_roots[None]) ** 2).sum(-1)
        near = d2.argmin(1)
        close = np.exp(-d2[np.arange(count), near] / (0.012 ** 2))
        t = np.linspace(0, 1, segs + 1) ** 1.3
        curves += (g[near] - curves) * (pull * close[:, None] * t[None])[..., None]
    return curves, roots


def fold_point(roots):
    """Where a hair is folded up in the mesh: well inside the head, under the hat."""
    c = np.array([0.0, -0.005, 1.68])
    return c + (roots - c) * 0.55


def new_part(name, lod, verts, faces, section, material, z_for_weights):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts.tolist(), [], faces.tolist())
    me.update()
    for p in me.polygons:
        p.use_smooth = True
    o = bpy.data.objects.new(name, me)
    bpy.data.collections["LOD%d" % lod].objects.link(o)
    rig = bpy.data.objects["PirateRig"]
    o.parent = rig
    o.modifiers.new("Armature", "ARMATURE").object = rig
    hair_weights(o, z_for_weights)
    o["section"], o["atlas"], o["lod"], o["bake_from"] = section, ("Body" if section == "Pirate" else ""), lod, ""
    me.materials.append(material)
    return o


def set_point(me, name, values):
    a = me.attributes.get(name) or me.attributes.new(name, "FLOAT_VECTOR", "POINT")
    a.data.foreach_set("vector", values.reshape(-1, 3).astype(np.float32).ravel())


def set_uv(me, uv):
    layer = me.uv_layers.new(name="UVMap")
    lv = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", lv)
    layer.data.foreach_set("uv", uv.reshape(-1, 2)[lv].astype(np.float32).ravel())


def long_strands(name, lod, curves, roots, rng):
    """Hairs as stage 4 makes them (combed tight: they hardly swing), folded up small at fold_point."""
    count, rows = curves.shape[0], curves.shape[1]
    tang = np.gradient(curves, axis=1)
    tang /= np.maximum(np.linalg.norm(tang, axis=2), 1e-9)[..., None]
    across = np.cross(tang, curves - np.array([0.0, 0.0, 1.62]))
    across /= np.maximum(np.linalg.norm(across, axis=2), 1e-9)[..., None]
    t = np.linspace(0, 1, rows)
    width = (0.00034 if lod == 0 else 0.0007) * (1.0 - 0.75 * t * t)
    seeds = rng.random(count)
    per = 2 * (rows - 1) + 1
    verts, centre, hair = np.zeros((count, per, 3)), np.zeros((count, per, 3)), np.zeros((count, per, 3))
    uv, tt = np.zeros((count, per, 2)), np.zeros((count, per))
    for k in range(rows):
        last = k == rows - 1
        for s in ((0,) if last else (0, 1)):
            j = 2 * k + s
            off = 0.0 if last else width[k] * (1 if s else -1)
            verts[:, j] = curves[:, k] + across[:, k] * off
            centre[:, j] = curves[:, k]
            hair[:, j] = tang[:, k]
            uv[:, j, 0] = s + 0.98 * seeds
            uv[:, j, 1] = 1.0 - (t[k] + 2.0)
            tt[:, j] = t[k]
    local = []
    for k in range(rows - 2):
        local += [(2 * k, 2 * k + 1, 2 * k + 3), (2 * k, 2 * k + 3, 2 * k + 2)]
    local.append((2 * (rows - 2), 2 * (rows - 2) + 1, 2 * (rows - 1)))
    faces = (np.array(local)[None] + (np.arange(count) * per)[:, None, None]).reshape(-1, 3)
    fp = fold_point(roots)[:, None, :]
    base_v, base_c = fp + FOLD * (verts - fp), fp + FOLD * (centre - fp)
    o = new_part(name, lod, base_v.reshape(-1, 3), faces, "Beard", bpy.data.materials["M_Pirate_Beard"], centre.reshape(-1, 3)[:, 2])
    me = o.data
    set_uv(me, uv)
    set_point(me, "hair", hair)
    set_point(me, "centre", base_c)
    set_point(me, "female_co", verts)
    set_point(me, "female_centre", centre)
    # (the colours stage 4 gives its hairs, for Blender's own renders: brown, darker at the root)
    base = np.array([0.052, 0.030, 0.019]) * (0.35 + 1.6 * ((seeds * 7.31) % 1.0))[:, None]
    col = np.repeat(base, per, 0) * (0.25 + 0.75 * np.clip(tt.reshape(-1) / 0.4, 0, 1) + 0.5 * tt.reshape(-1) ** 2)[:, None]
    ca = me.color_attributes.new("HairColour", "FLOAT_COLOR", "POINT")
    ca.data.foreach_set("color", np.c_[col, np.ones(len(col))].astype(np.float32).ravel())
    log("WOMAN %s: %d hairs, %d vertices" % (name, count, len(me.vertices)))


def long_locks(name, lod, curves, roots, texel):
    """The undercoat: broad flat locks lying on her (facing out from her middle), both sides (their own vertices, so the
    normals don't cancel)."""
    count, rows = curves.shape[0], curves.shape[1]
    tang = np.gradient(curves, axis=1)
    tang /= np.maximum(np.linalg.norm(tang, axis=2), 1e-9)[..., None]
    up = curves.copy()
    up[..., 1] -= np.where(curves[..., 2] > 1.60, -0.005, spine_y(curves[..., 2]))
    up[..., 2] = 0.0
    across = np.cross(tang, up)
    across /= np.maximum(np.linalg.norm(across, axis=2), 1e-9)[..., None]
    t = np.linspace(0, 1, rows)
    width = 0.009 * (1.0 - 0.6 * t)
    left = curves - across * width[None, :, None]
    right = curves + across * width[None, :, None]
    one = np.stack([left, right], 2).reshape(count, rows * 2, 3)   # (row k: 2k left, 2k+1 right)
    verts = np.concatenate([one, one], 1)                         # (and again for the back)
    per = rows * 4
    local = []
    for k in range(rows - 1):
        a, b, c, d = 2 * k, 2 * k + 1, 2 * k + 3, 2 * k + 2
        local += [(a, b, c), (a, c, d)]
        o2 = rows * 2
        local += [(o2 + a, o2 + c, o2 + b), (o2 + a, o2 + d, o2 + c)]
    faces = (np.array(local)[None] + (np.arange(count) * per)[:, None, None]).reshape(-1, 3)
    fp = fold_point(roots)[:, None, :]
    base_v = fp + FOLD * (verts - fp)
    o = new_part(name, lod, base_v.reshape(-1, 3), faces, "Pirate", bpy.data.materials["M_Pirate_Body"], verts.reshape(-1, 3)[:, 2])
    me = o.data
    set_uv(me, np.tile(texel, (len(me.vertices), 1)))
    set_point(me, "female_co", verts)
    log("WOMAN %s: %d locks, %d vertices" % (name, count, len(me.vertices)))


def load_current(name):
    """The texture in Textures/ as it is now (0..1 floats, rows bottom to top as Blender keeps them)."""
    img = bpy.data.images.load(os.path.join(TEX, name + ".png"), check_existing=False)
    img.colorspace_settings.name = "Non-Color"
    w, h = img.size
    px = np.empty(w * h * 4, np.float32)
    img.pixels.foreach_get(px)
    bpy.data.images.remove(img)
    return px.reshape(h, w, 4)


def paint_right_eye():
    """The skin round the right eye was baked under the patch (dark, and the socket's insides): it is painted again as
    the left eye's skin, mirrored. On a man the patch covers all of it."""
    E = EYE_L * np.array([-1.0, 1.0, 1.0])
    patch = mesh_co(bpy.data.objects["EyePatch"])
    cup = patch[(patch[:, 1] < -0.08) & (patch[:, 0] < 0)]
    log("EYE the patch reaches %.1f cm from the right eye's middle (repainted up to 3.0)" % (np.linalg.norm(cup - E, axis=1).max() * 100))
    pos, oid = bake_positions()
    head = oid == 1
    r_dst = np.linalg.norm(pos - E, axis=-1)
    dst = head & (pos[..., 0] < 0) & (pos[..., 1] < -0.06) & (r_dst < 0.030)
    r_src = np.linalg.norm(pos - EYE_L, axis=-1)
    src = head & (pos[..., 0] > 0) & (pos[..., 1] < -0.06) & (r_src < 0.036)
    tree = KDTree(int(src.sum()))
    for i, p in enumerate(pos[src]):
        tree.insert((-p[0], p[1], p[2]), i)
    tree.balance()
    near = np.array([tree.find(tuple(p))[1] for p in pos[dst]])
    w = ss(0.030, 0.024, r_dst[dst])[:, None]
    for name, flat in (("T_Pirate_Body_BaseColor", None), ("T_Pirate_Body_Mask", None), ("T_Pirate_Body_Normal", (0.5, 0.5, 1.0, 1.0))):
        tex = load_current(name)
        new = tex[src][near] if flat is None else np.tile(np.array(flat, np.float32), (len(near), 1))
        if name == "T_Pirate_Body_Mask":
            tex[dst] = np.where(w > 0.5, new, tex[dst])  # (the surface's kind isn't blended)
        else:
            tex[dst] = tex[dst] * (1.0 - w) + new * w
        write_png(name, np.clip(np.round(tex * 255.0), 0, 255).astype(np.uint8))
    log("EYE repainted %d texels round the right eye from %d round the left" % (dst.sum(), src.sum()))
    for img in bpy.data.images:
        if img.filepath and os.path.basename(bpy.path.abspath(img.filepath)).startswith("T_Pirate_Body_"):
            img.reload()


def make_woman():
    make_eye_r()
    make_lids_r()
    for o in [o for o in bpy.data.objects if base_name(o) in LONG_HAIR]:
        bpy.data.objects.remove(o)
    scalp = bvh_of(["Head", "HairBack"])
    body = bvh_of(["Head", "HairBack", "Kerchief", "Torso", "Coat", "Collar"])
    texel = hair_texel()
    log("WOMAN hair texel %s" % np.round(texel, 4))
    rng = np.random.default_rng(31)
    guides = hang(body, rng, 120, LONG_SEGMENTS[0], scalp)
    for lod in (0, 1):
        curves, roots = hang(body, rng, LONG_COUNT[lod], LONG_SEGMENTS[lod], scalp, guides)
        long_strands("LongHairStrands" + ("_LOD%d" % lod if lod else ""), lod, curves, roots, rng)
    for lod in (0, 1, 2):
        curves, roots = hang(body, rng, LOCKS[lod], LOCK_SEGMENTS[lod], scalp, guides, pull=0.8, lay=(0.0022, 0.0), around=70.0)
        # (under the hairs, and none in front of the ears: a flat lock beside her face reads as a ribbon)
        long_locks("LongHair" + ("_LOD%d" % lod if lod else ""), lod, curves, roots, texel)


# =====================================================================================================================
# 6. The collar (user, 2026-12-13: "the collar is not part of the skin")
# =====================================================================================================================
# The neckerchief went round the neck at the skin's own height, under it at the sides and the back: only its front showed,
# like a patch painted on the neck with a ragged top. The collar is a band of the same dotted navy cloth all the way round,
# 3 mm clear of the skin and the neckerchief, with a rolled top edge tucked in to the neck (higher in front, lower behind,
# its foot inside the coat), on its own piece of the Body atlas. The neckerchief's ragged top is tucked down under it; its
# front hangs below as before. It is a part like any other: the shape keys move it with the neck.
COLLAR_GAP = 0.003


def collar_line(th):
    """(foot, top) of the collar at angle th round the neck (0 in front)."""
    c = math.cos(th)
    return 1.533 - 0.008 * c, 1.586 + 0.006 * c


def neck_radius(bvhs, th, z):
    d = Vector((math.sin(th), -math.cos(th), 0.0))
    start = Vector((0.0, -0.004, z)) + d * 0.25
    r = 0.0
    for b in bvhs:
        loc, _, _, dist = b.ray_cast(start, -d, 0.25)
        if loc is not None:
            r = max(r, 0.25 - dist)
    return r


def atlas_block(key, sizes):
    """A free block of the Body atlas (texels: x, y, w, h; sizes in cells of 8 texels, the first that fits); found
    once, then kept in the .blend's scene[key]."""
    if key in bpy.context.scene:
        return [int(v) for v in bpy.context.scene[key]]
    grid = atlas_coverage()
    for w, h in sizes:
        try:
            x, y = find_free(grid, w, h, [])
        except RuntimeError:
            continue
        block = [x * 8, y * 8, w * 8, h * 8]
        bpy.context.scene[key] = block
        return block
    raise RuntimeError("no room in the Body atlas for " + key)


def collar_block():
    """Where the collar's cloth goes in the Body atlas (texels: x, y, w, h)."""
    return atlas_block("looks_collar_block", ((48, 8), (32, 6), (24, 5)))


def make_collar():
    for o in [o for o in bpy.data.objects if base_name(o) == "Collar"]:
        bpy.data.objects.remove(o)
    # Under the collar the neckerchief lies on the skin (its front hangs below as it was), and its top is tucked down.
    tme = bpy.data.objects["Torso"].data
    tme.calc_loop_triangles()
    torso = BVHTree.FromPolygons([v.co[:] for v in tme.vertices], [t.vertices[:] for t in tme.loop_triangles])
    for lod in range(3):
        k = lod_object("Kerchief", lod)
        P = mesh_co(k)
        th = np.arctan2(P[:, 0], -(P[:, 1] + 0.004))
        line = np.array([collar_line(t) for t in th])
        r = np.hypot(P[:, 0], P[:, 1] + 0.004)
        w = ss(line[:, 0] - 0.006, line[:, 0] + 0.004, P[:, 2])  # (gathered in under the collar's foot)
        for i in np.nonzero(w > 0.0)[0]:
            skin = neck_radius([torso], th[i], P[i, 2])
            if skin > 0.0 and r[i] > skin + 0.0008:
                f = 1.0 - w[i] * (1.0 - (skin + 0.0008) / r[i])
                P[i, 0] *= f
                P[i, 1] = -0.004 + (P[i, 1] + 0.004) * f
        P[:, 2] = np.minimum(P[:, 2], line[:, 1] - 0.002)
        k.data.vertices.foreach_set("co", P.astype(np.float32).ravel())
        k.data.update()
    bvhs = []
    for name in ("Torso", "Kerchief"):
        o = bpy.data.objects[name]
        me = o.data
        me.calc_loop_triangles()
        bvhs.append(BVHTree.FromPolygons([v.co[:] for v in me.vertices], [t.vertices[:] for t in me.loop_triangles]))
    bx, by, bw, bh = collar_block()
    m = 4
    for lod, (cols, rows) in enumerate(((128, 9), (64, 6), (32, 4))):
        ths = np.linspace(-math.pi, math.pi, cols + 1)      # (from the back round to the back: a seam there)
        prof = []                                          # per column: list of (z, r)
        for th in ths:
            foot, top = collar_line(th)
            zs = np.linspace(foot, top, rows)
            R = np.array([neck_radius(bvhs, th, z) for z in zs])
            prof.append((zs, R))
        Rall = np.array([p[1] for p in prof])
        for _ in range(3):                                 # (smooth round the neck: no bumps from the mesh under it)
            Rall[:-1] = 0.25 * np.roll(Rall[:-1], 1, 0) + 0.5 * Rall[:-1] + 0.25 * np.roll(Rall[:-1], -1, 0)
            Rall[-1] = Rall[0]
        verts, uvs, anchors = [], [], []
        nrow = rows + 3
        for c, th in enumerate(ths):
            zs, R = prof[c][0], Rall[c]
            ring = [(zs[0] - 0.0012, R[0] + 0.0004)]
            ring += [(z, r + COLLAR_GAP) for z, r in zip(zs, R)]
            ring += [(zs[-1] + 0.0014, R[-1] + 0.0020), (zs[-1] + 0.0010, R[-1] + 0.0004)]
            under = [R[0]] + list(R) + [R[-1], R[-1]]
            for (z, _), r in zip(ring, under):
                anchors.append((math.sin(th) * r, -0.004 - math.cos(th) * r, z))
            arc = np.concatenate([[0.0], np.cumsum([math.hypot(ring[k + 1][0] - ring[k][0], ring[k + 1][1] - ring[k][1]) for k in range(len(ring) - 1)])])
            arc /= arc[-1]
            for (z, r), a in zip(ring, arc):
                verts.append((math.sin(th) * r, -0.004 - math.cos(th) * r, z))
                uvs.append(((bx + m + (c / cols) * (bw - 2 * m)) / 4096.0, (by + m + a * (bh - 2 * m)) / 4096.0))
        faces = []
        for c in range(cols):
            for k in range(nrow - 1):
                a, b = c * nrow + k, (c + 1) * nrow + k
                faces.append((a, b, b + 1, a + 1))
        name = "Collar" if lod == 0 else "Collar_LOD%d" % lod
        me = bpy.data.meshes.new(name)
        me.from_pydata(verts, [], faces)
        me.update()
        # (outwards: the first face's normal should point away from the neck)
        f0 = me.polygons[nrow // 2]
        if f0.normal.dot(Vector((f0.center.x, f0.center.y + 0.004, 0.0))) < 0:
            me.flip_normals()
        for pl in me.polygons:
            pl.use_smooth = True
        layer = me.uv_layers.new(name="UVMap")
        lv = np.empty(len(me.loops), np.int32)
        me.loops.foreach_get("vertex_index", lv)
        layer.data.foreach_set("uv", np.array(uvs, np.float32)[lv].ravel())
        o = bpy.data.objects.new(name, me)
        LODS[lod].objects.link(o)
        rig = bpy.data.objects["PirateRig"]
        o.parent = rig
        o.modifiers.new("Armature", "ARMATURE").object = rig
        o["section"], o["atlas"], o["lod"], o["bake_from"] = "Pirate", "Body", lod, ""
        me.materials.append(bpy.data.materials["M_Pirate_Body"])
        set_point(me, "collar_anchor", np.array(anchors))  # (the skin under each vertex: make_shapes moves it as that moves)
        # Skin weights from the nearest bit of the neck.
        torso = lod_object("Torso", lod)
        tco = mesh_co(torso)
        kd = KDTree(len(tco))
        for i, p in enumerate(tco):
            kd.insert(p, i)
        kd.balance()
        names = {g.index: g.name for g in torso.vertex_groups}
        groups = {}
        for i, p in enumerate(verts):
            _, j, _ = kd.find(p)
            for g in torso.data.vertices[j].groups:
                if g.weight > 0.0:
                    vg = groups.get(g.group) or o.vertex_groups.new(name=names[g.group])
                    groups[g.group] = vg
                    vg.add([i], g.weight, "REPLACE")
        log("COLLAR %s: %d vertices" % (name, len(verts)))


def paint_collar():
    """The collar's cloth: the neckerchief's navy with its white dots, on its own block of the Body atlas."""
    bx, by, bw, bh = collar_block()
    bc, mk = load_current("T_Pirate_Body_BaseColor"), load_current("T_Pirate_Body_Mask")
    me = bpy.data.objects["Kerchief"].data
    uv = np.empty(len(me.loops) * 2, np.float32)
    me.uv_layers["UVMap"].data.foreach_get("uv", uv)
    uv = uv.reshape(-1, 2)
    ij = np.clip((uv * 4096).astype(int), 0, 4095)
    cols, rough = bc[ij[:, 1], ij[:, 0], :3], mk[ij[:, 1], ij[:, 0], 0]
    navy = cols[:, 2] > cols[:, 0] * 1.15
    base = np.median(cols[navy], 0)
    lum = cols @ np.array([0.2126, 0.7152, 0.0722])
    dot = cols[lum >= np.percentile(lum, 97)].mean(0)
    r = float(np.median(rough[navy]))
    log("COLLAR navy %s, dots %s, roughness %.2f" % (np.round(base, 3), np.round(dot, 3), r))
    yy, xx = np.mgrid[0:bh, 0:bw].astype(np.float64)
    v = (yy - 4) / max(bh - 8, 1)
    rng = np.random.default_rng(5)
    noise = rng.normal(0.0, 1.0, (bh // 4 + 2, bw // 4 + 2))
    noise = np.kron(noise, np.ones((4, 4)))[:bh, :bw]
    col = base[None, None] * (1.0 + 0.035 * noise[..., None])
    col *= (0.82 + 0.18 * ss(0.0, 0.2, v) * ss(1.0, 0.82, v))[..., None]   # (a little shade into the folds at its edges)
    row = np.floor(yy / 10.0)
    dx = (xx + 5.5 * (row % 2)) % 11.0 - 5.5
    dy = (yy % 10.0) - 5.0
    dots = ss(2.0, 1.2, np.hypot(dx, dy)) * ss(0.05, 0.15, v) * ss(0.95, 0.85, v)
    col = col * (1.0 - dots[..., None]) + dot[None, None] * dots[..., None]
    sl = (slice(by, by + bh), slice(bx, bx + bw))
    bc[sl + (slice(0, 3),)] = np.clip(col, 0, 1)
    bc[sl + (3,)] = 1.0
    mk[sl] = np.array([r, 0.0, (pc.CLS_COTTON + 0.5) / 16.0, 0.0], np.float32)
    nm = load_current("T_Pirate_Body_Normal")
    nm[sl] = np.array([0.5, 0.5, 1.0, 1.0], np.float32)
    for name, tex in (("T_Pirate_Body_BaseColor", bc), ("T_Pirate_Body_Mask", mk), ("T_Pirate_Body_Normal", nm)):
        write_png(name, np.clip(np.round(tex * 255.0), 0, 255).astype(np.uint8))
    log("COLLAR painted %dx%d texels at %d,%d" % (bw, bh, bx, by))


# =====================================================================================================================
# 7. Clothes (user, 2026-12-13: "why is half the chest showing fix that for all the player models and make it so there
#    are multiple clothings so not every player is wearing the same thing")
# =====================================================================================================================
# The shirt was open to the middle of the chest, the chest hair showing: close_shirt paints it closed. The shirt and the
# trousers get kinds of their own in the mask (CLS_SHIRT, CLS_TROUSERS), and the headscarf and the sash CLS_SCARF, so the
# Character page can colour each (the Unreal material takes them as cotton otherwise). The hat goes into a section of its
# own, "Hat", so it can be swapped for the headscarf ("Bandana") and the sash ("Sash") worn or not: UPirateLookComponent
# shows or hides those sections, and the coat's tails (CoatSkirt) for a short coat.
CLS_TROUSERS, CLS_SHIRT, CLS_SCARF = 12, 13, 14
SCARF_CLEAR = 0.012   # the headscarf over the head (a woman's long hair lies up to 12 mm deep under it)


def to_linear(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def to_srgb(c):
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(np.maximum(c, 0.0), 1 / 2.4) - 0.055)


def uv_mask(names, res=4096):
    """The texels the objects' own UV triangles cover (rows bottom to top, as the textures are kept), a texel's
    width round them too."""
    out = np.zeros((res, res), bool)
    for name in names:
        me = bpy.data.objects[name].data
        me.calc_loop_triangles()
        lt = np.empty(len(me.loop_triangles) * 3, np.int32)
        me.loop_triangles.foreach_get("loops", lt)
        uv = np.empty(len(me.loops) * 2, np.float32)
        me.uv_layers["UVMap"].data.foreach_get("uv", uv)
        tri = uv.reshape(-1, 2)[lt].reshape(-1, 3, 2) * res
        for a, b, c in tri:
            x0, y0 = np.floor(np.minimum(np.minimum(a, b), c)).astype(int) - 1
            x1, y1 = np.ceil(np.maximum(np.maximum(a, b), c)).astype(int) + 1
            x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, res), min(y1, res)
            if x1 <= x0 or y1 <= y0:
                continue
            yy, xx = np.mgrid[y0:y1, x0:x1] + 0.5
            d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
            if abs(d) < 1e-12:
                continue
            l1 = ((b[1] - c[1]) * (xx - c[0]) + (c[0] - b[0]) * (yy - c[1])) / d
            l2 = ((c[1] - a[1]) * (xx - c[0]) + (a[0] - c[0]) * (yy - c[1])) / d
            l3 = 1.0 - l1 - l2
            e = 1.0 / max(np.linalg.norm(b - a), np.linalg.norm(c - b), np.linalg.norm(a - c), 1.0)  # (a texel's margin)
            out[y0:y1, x0:x1] |= (l1 > -e) & (l2 > -e) & (l3 > -e)
    return out


def close_shirt():
    """Paints the open front of the shirt (bare chest) as the shirt round it, carried in through 3D so its folds run
    on, with a seam and three buttons down the middle; and gives the shirt and the trousers their own kinds."""
    pos, oid = bake_positions({"Torso": 2, "Trousers": 5})
    bc, nm, mk = (load_current("T_Pirate_Body_" + n) for n in ("BaseColor", "Normal", "Mask"))
    cls = np.floor(np.clip(mk[..., 2], 0.0, 1.0) * 16.0).astype(np.int32)
    torso, trousers = oid == 2, oid == 5
    x, y, z = pos[..., 0], pos[..., 1], pos[..., 2]
    torso_uv, trousers_uv = uv_mask(["Torso"]), uv_mask(["Trousers"])
    shirt = (torso | torso_uv) & ((cls == pc.CLS_COTTON) | (cls == CLS_SHIRT))
    vee = torso & (cls == pc.CLS_SKIN) & (z > 1.22) & (z < 1.52) & (y < -0.05)
    if vee.any():
        src = shirt & (z > 1.22) & (z < 1.52) & (y < -0.05)
        lo = np.array([-0.13, -0.25, 1.20])
        lin = to_linear(bc[..., :3])
        new = fill3d(pos[src], lin[src], pos[vee], lo)
        ax, zz = np.abs(x[vee]), z[vee]
        new *= (1.0 - 0.22 * ss(0.0035, 0.0015, ax))[:, None]                 # the seam
        for zb in (1.455, 1.395, 1.335):                                        # buttons, bone
            b = ss(0.0045, 0.0032, np.hypot(ax, zz - zb))
            new = new * (1.0 - b[:, None]) + np.array([0.42, 0.38, 0.30]) * b[:, None]
        bc[vee, :3] = to_srgb(new)
        nm[vee, :3] = fill3d(pos[src], nm[src, :3], pos[vee], lo)
        rough = float(np.median(mk[src, 0]))
        mk[vee] = np.array([rough, 0.0, 0.0, 0.0], np.float32)
        log("SHIRT closed %d texels of bare chest from %d of shirt" % (vee.sum(), src.sum()))
    mk[shirt, 2] = (CLS_SHIRT + 0.5) / 16.0
    mk[vee, 2] = (CLS_SHIRT + 0.5) / 16.0
    pants = (trousers | trousers_uv) & (cls == pc.CLS_COTTON)
    mk[pants, 2] = (CLS_TROUSERS + 0.5) / 16.0
    log("SHIRT %d shirt texels, %d trouser texels given their own kinds" % ((shirt | vee).sum(), pants.sum()))
    for name, tex in (("T_Pirate_Body_BaseColor", bc), ("T_Pirate_Body_Normal", nm), ("T_Pirate_Body_Mask", mk)):
        write_png(name, np.clip(np.round(tex * 255.0), 0, 255).astype(np.uint8))


def scarf_block():
    """The scarf cloth (left half: the headscarf's, white spots; right half: the sash's, plain)."""
    return atlas_block("looks_scarf_block", ((32, 16), (24, 12), (16, 8)))


def paint_scarf():
    bx, by, bw, bh = scarf_block()
    bc, mk, nm = load_current("T_Pirate_Body_BaseColor"), load_current("T_Pirate_Body_Mask"), load_current("T_Pirate_Body_Normal")
    yy, xx = np.mgrid[0:bh, 0:bw].astype(np.float64)
    rng = np.random.default_rng(9)
    noise = np.kron(rng.normal(0.0, 1.0, (bh // 2 + 2, bw // 2 + 2)), np.ones((2, 2)))[:bh, :bw]
    weave = 0.5 + 0.5 * np.sin(xx * 2.1) * np.sin(yy * 2.1)
    grey = 0.25 * (1.0 + 0.04 * noise + 0.05 * (weave - 0.5))   # (linear: the page's colour is times this over 0.25)
    sash = xx >= bw / 2
    grey *= np.where(sash, 1.0 - 0.10 * (np.sin(yy * 0.9) > 0.6), 1.0)   # (the sash's fine ribs)
    row = np.floor(yy / 9.0)
    dx = (xx + 4.5 * (row % 2)) % 9.0 - 4.5
    spots = np.where(sash, 0.0, ss(1.9, 1.2, np.hypot(dx, (yy % 9.0) - 4.5)))
    sl = (slice(by, by + bh), slice(bx, bx + bw))
    bc[sl + (slice(0, 3),)] = to_srgb(grey)[..., None]
    bc[sl + (3,)] = 1.0
    mk[sl + (0,)] = 0.85
    mk[sl + (1,)] = 0.0
    mk[sl + (2,)] = (CLS_SCARF + 0.5) / 16.0
    mk[sl + (3,)] = spots           # (the material keeps these white whatever the colour)
    nm[sl] = np.array([0.5, 0.5, 1.0, 1.0], np.float32)
    for name, tex in (("T_Pirate_Body_BaseColor", bc), ("T_Pirate_Body_Mask", mk), ("T_Pirate_Body_Normal", nm)):
        write_png(name, np.clip(np.round(tex * 255.0), 0, 255).astype(np.uint8))
    log("SCARF painted %dx%d texels at %d,%d" % (bw, bh, bx, by))


def ray_radius(bvhs, centre, d, far=0.35):
    """How far out from centre, along d, the outermost of the surfaces is (0 if none)."""
    start = centre + d * far
    r = 0.0
    for b in bvhs:
        loc, _, _, dist = b.ray_cast(start, -d, far)
        if loc is not None:
            r = max(r, far - dist)
    return r


def lod_bvh(names, lod=0):
    out = []
    for name in names:
        o = lod_object(name, lod)
        if o is None:
            continue
        me = o.data
        me.calc_loop_triangles()
        out.append(BVHTree.FromPolygons([v.co[:] for v in me.vertices], [t.vertices[:] for t in me.loop_triangles]))
    return out


def grid_faces(cols, rows, wrap):
    faces = []
    for c in range(cols if wrap else cols - 1):
        c2 = (c + 1) % cols if wrap else c + 1
        for k in range(rows - 1):
            faces.append((c * rows + k, c2 * rows + k, c2 * rows + k + 1, c * rows + k + 1))
    return faces


def garment(name, lod, verts, faces, uvs, section, weights_from, refs):
    """A new part in the Body atlas: each face turned to face away from its point in refs (None: left as made), skin
    weights from the nearest vertex of the objects weights_from (or a fixed {bone: weight} for every vertex)."""
    old = bpy.data.objects.get(name)
    if old:
        bpy.data.objects.remove(old)
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], faces)
    me.update()
    for pl in me.polygons:
        r = refs[pl.index]
        if r is not None and pl.normal.dot(Vector(pl.center) - Vector(r)) < 0:
            pl.flip()
        pl.use_smooth = True
    me.update()
    layer = me.uv_layers.new(name="UVMap")
    lv = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", lv)
    layer.data.foreach_set("uv", np.array(uvs, np.float32)[lv].ravel())
    o = bpy.data.objects.new(name, me)
    LODS[lod].objects.link(o)
    rig = bpy.data.objects["PirateRig"]
    o.parent = rig
    o.modifiers.new("Armature", "ARMATURE").object = rig
    o["section"], o["atlas"], o["lod"], o["bake_from"] = section, "Body", lod, ""
    me.materials.append(bpy.data.materials["M_Pirate_Body"])
    if isinstance(weights_from, dict):
        for bone, w in weights_from.items():
            o.vertex_groups.new(name=bone).add(list(range(len(verts))), w, "REPLACE")
    else:
        src = [lod_object(n, lod) or bpy.data.objects[n] for n in weights_from]
        pts, owner = [], []
        for k, s in enumerate(src):
            for i, p in enumerate(mesh_co(s)):
                pts.append(p)
                owner.append((k, i))
        kd = KDTree(len(pts))
        for i, p in enumerate(pts):
            kd.insert(p, i)
        kd.balance()
        groups = {}
        for i, p in enumerate(verts):
            _, j, _ = kd.find(p)
            k, vi = owner[j]
            s = src[k]
            names = {g.index: g.name for g in s.vertex_groups}
            for g in s.data.vertices[vi].groups:
                if g.weight > 0.0:
                    gn = names[g.group]
                    vg = groups.get(gn) or o.vertex_groups.new(name=gn)
                    groups[gn] = vg
                    vg.add([i], g.weight, "REPLACE")
    return o


def ribbon(top, down, side, length, width, rows):
    """A strip hanging from top along down (unit), across side; (verts, quads) both sides."""
    verts = []
    for k in range(rows):
        t = k / (rows - 1)
        c = top + down * (length * t)
        w = width * (1.0 - 0.25 * t)
        verts += [c - side * w * 0.5, c + side * w * 0.5]
    quads = [(2 * k, 2 * k + 1, 2 * k + 3, 2 * k + 2) for k in range(rows - 1)]
    return np.array(verts), quads


def scarf_edge(th):
    """The headscarf's lower edge (z) round the head (th 0 in front): over the brows, above the ears, low at the back."""
    a = abs(math.degrees(th))
    return float(np.interp(a, (0, 40, 75, 110, 140, 180), (1.776, 1.773, 1.779, 1.779, 1.735, 1.705)))


def make_bandana():
    """A headscarf: a cap round the head and the hair on it, knotted at the back with two short tails."""
    C = Vector((0.0, -0.005, 1.70))
    head = lod_bvh(["Head", "HairBack"])
    axes = (0.098, 0.115, 0.118, 0.130)   # (the dome over the top, where the head is cut open under the hat)
    bx, by, bw, bh = scarf_block()
    m = 3
    half = (bw / 2 - 2 * m)

    def uv(u, v, u0=0.0, u1=1.0):
        return ((bx + m + (u0 + (u1 - u0) * u) * half) / 4096.0, (by + m + v * (bh - 2 * m)) / 4096.0)

    for lod, (cols, rows) in enumerate(((72, 14), (40, 9), (20, 6))):
        verts, uvs = [], []
        for c in range(cols):
            th = -math.pi + 2 * math.pi * c / cols
            d0 = Vector((math.sin(th), -math.cos(th), 0.0))
            ze = scarf_edge(th)
            re = ray_radius(head, Vector((0.0, -0.005, ze)), d0)
            edge = Vector((0.0, -0.005, ze)) + d0 * re
            psi0 = math.atan2(edge.z - C.z, math.hypot(edge.x, edge.y - C.y))
            col = []
            for k in range(rows):
                t = k / (rows - 1)
                psi = psi0 + (math.radians(86.0) - psi0) * t
                d = Vector((math.cos(psi) * math.sin(th), -math.cos(psi) * math.cos(th), math.sin(psi)))
                ay = axes[1] if d.y < 0 else axes[2]
                rdome = 1.0 / math.sqrt((d.x / axes[0]) ** 2 + (d.y / ay) ** 2 + (d.z / axes[3]) ** 2)
                rm = ray_radius(head, C, d)
                clear = 0.004 + (SCARF_CLEAR - 0.004) * ss(0.0, 0.25, t)
                col.append(max(rm + clear, rdome + 0.004))
            col = np.array(col)
            for k in range(rows):
                t = k / (rows - 1)
                psi = psi0 + (math.radians(86.0) - psi0) * t
                d = Vector((math.cos(psi) * math.sin(th), -math.cos(psi) * math.cos(th), math.sin(psi)))
                verts.append(C + d * col[k])
                uvs.append(uv(c / cols, 0.08 + 0.92 * t))
        # (the lowest row tucked in to the head: a tight edge)
        V = np.array([v[:] for v in verts]).reshape(cols, rows, 3)
        R = np.linalg.norm(V - np.array(C[:]), axis=2)
        for _ in range(2):
            R[:, 1:-1] = 0.25 * R[:, :-2] + 0.5 * R[:, 1:-1] + 0.25 * R[:, 2:]
            R = 0.25 * np.roll(R, 1, 0) + 0.5 * R + 0.25 * np.roll(R, -1, 0)
        D = (V - np.array(C[:])) / np.linalg.norm(V - np.array(C[:]), axis=2)[..., None]
        V = np.array(C[:]) + D * R[..., None]
        tuck = V[:, 0] - D[:, 0] * 0.0085 - np.array([0.0, 0.0, 0.0015])
        V = np.concatenate([tuck[:, None], V], 1)
        U = np.array(uvs).reshape(cols, rows, 2)
        U = np.concatenate([U[:, :1] - np.array([0.0, 0.06 * (bh - 2 * m) / 4096.0]), U], 1)
        rows2 = rows + 1
        verts = V.reshape(-1, 3)
        uvs = U.reshape(-1, 2)
        faces = grid_faces(cols, rows2, True)
        # The crown: a fan to one point on top.
        top = len(verts)
        verts = np.vstack([verts, np.array(C[:]) + np.array([0.0, 0.0, 1.0]) * float(np.mean(R[:, -1]))])
        uvs = np.vstack([uvs, uv(0.5, 1.0)])
        faces += [(c * rows2 + rows2 - 1, ((c + 1) % cols) * rows2 + rows2 - 1, top) for c in range(cols)]
        refs = [np.array(C[:])] * len(faces)
        # The knot at the back, and two tails.
        # (on the cap itself: the column straight behind, the row nearest the knot's height)
        back = V[0, 1:]
        kz = 1.716
        kp0 = back[np.argmin(np.abs(back[:, 2] - kz))]
        knot = kp0 + np.array([0.0, 0.007, 0.0])
        base = len(verts)
        kv, kq = [], []
        n_u, n_v = (10, 6) if lod == 0 else (6, 4)
        for i in range(n_u):
            a = 2 * math.pi * i / n_u
            for j in range(n_v):
                b = -math.pi / 2 + math.pi * j / (n_v - 1)
                kv.append(knot + np.array([0.013 * math.cos(b) * math.cos(a), 0.009 * math.cos(b) * math.sin(a) + 0.002, 0.010 * math.sin(b)]))
        kq = [(base + i * n_v + j, base + ((i + 1) % n_u) * n_v + j, base + ((i + 1) % n_u) * n_v + j + 1, base + i * n_v + j + 1)
              for i in range(n_u) for j in range(n_v - 1)]
        verts = np.vstack([verts, np.array(kv)])
        uvs = np.vstack([uvs, [uv(0.5 + 0.08 * math.cos(2 * math.pi * i / n_u), 0.5 + 0.1 * j / n_v) for i in range(n_u) for j in range(n_v)]])
        faces += kq
        refs += [knot] * len(kq)
        for sx in (-1.0, 1.0):
            down = np.array([0.0, 0.08, -1.0])
            down = down + np.array([sx * 0.22, 0.0, 0.0])
            down /= np.linalg.norm(down)
            side = np.cross(down, np.array([0.0, 1.0, 0.0]))
            side /= np.linalg.norm(side)
            rv, rq = ribbon(knot + np.array([sx * 0.006, 0.006, -0.004]), down, side, 0.13, 0.03, 6 if lod == 0 else 3)
            b0 = len(verts)
            verts = np.vstack([verts, rv, rv + 0.0])
            nrv = len(rv)
            uvs = np.vstack([uvs, [uv(0.15 + 0.7 * (i % 2), (i // 2) / max(nrv // 2 - 1, 1) * 0.9, 0.5, 1.0) for i in range(nrv)] * 2])
            front = [tuple(b0 + i for i in q) for q in rq]
            backq = [tuple(b0 + nrv + i for i in reversed(q)) for q in rq]
            faces += front + backq
            refs += [None] * (len(front) + len(backq))
        name = "Bandana" if lod == 0 else "Bandana_LOD%d" % lod
        garment(name, lod, verts, faces, uvs, "Bandana", {"head": 1.0}, refs)
        log("SCARF %s: %d vertices" % (name, len(verts)))


def make_sash():
    """A sash round the waist over the belt, knotted at the front by the coat's opening, its ends hanging over the left
    thigh."""
    body = lod_bvh(["Coat", "Belt", "BeltBuckle", "BeltKeeper", "Torso", "Baldric", "Trousers"])
    bx, by, bw, bh = scarf_block()
    m = 3
    half = (bw / 2 - 2 * m)

    def uv(u, v):
        return ((bx + bw / 2 + m + u * half) / 4096.0, (by + m + v * (bh - 2 * m)) / 4096.0)

    z0, z1 = 0.988, 1.062
    for lod, (cols, rows) in enumerate(((96, 7), (56, 5), (28, 3))):
        R = np.zeros((cols, rows))
        for c in range(cols):
            th = -math.pi + 2 * math.pi * c / cols
            d = Vector((math.sin(th), -math.cos(th), 0.0))
            for k in range(rows):
                z = z0 + (z1 - z0) * k / (rows - 1)
                R[c, k] = ray_radius(body, Vector((0.0, -0.03, z)), d, 0.30) + 0.004  # (not out to the sleeves beside him)
        for _ in range(3):
            R = np.maximum(R, 0.25 * np.roll(R, 1, 0) + 0.5 * R + 0.25 * np.roll(R, -1, 0))
        R = np.maximum(R, R.max(1, keepdims=True) - 0.006)   # (a band: barely narrower at its edges)
        verts, uvs = [], []
        for c in range(cols):
            th = -math.pi + 2 * math.pi * c / cols
            d = np.array([math.sin(th), -math.cos(th), 0.0])
            for k in range(rows):
                z = z0 + (z1 - z0) * k / (rows - 1)
                verts.append(np.array([0.0, -0.03, z]) + d * R[c, k])
                uvs.append(uv(c / cols, k / (rows - 1) * 0.35))
        # (top and bottom edges tucked in)
        V = np.array(verts).reshape(cols, rows, 3)
        U = np.array(uvs).reshape(cols, rows, 2)
        ctr = np.array([0.0, -0.03, 0.0])
        def tuck(row, dz):
            p = row.copy()
            h = p - ctr
            h[:, 2] = 0
            p -= h / np.linalg.norm(h, axis=1)[:, None] * 0.0035
            p[:, 2] += dz
            return p
        V = np.concatenate([tuck(V[:, 0], -0.002)[:, None], V, tuck(V[:, -1], 0.002)[:, None]], 1)
        U = np.concatenate([U[:, :1], U, U[:, -1:]], 1)
        rows2 = rows + 2
        verts, uvs = list(V.reshape(-1, 3)), list(U.reshape(-1, 2))
        faces = grid_faces(cols, rows2, True)
        refs = [np.array([0.0, -0.03, V.reshape(-1, 3)[f[0], 2]]) for f in faces]
        # The knot (front, at x 0.07) and its ends.
        thk = math.atan2(0.07, 1.0)
        ck = int(round((thk + math.pi) / (2 * math.pi) * cols)) % cols
        kp = V[ck, rows2 // 2] + np.array([0.0, -0.012, -0.004])
        base = len(verts)
        n_u, n_v = (10, 6) if lod < 2 else (6, 4)
        for i in range(n_u):
            a = 2 * math.pi * i / n_u
            for j in range(n_v):
                b = -math.pi / 2 + math.pi * j / (n_v - 1)
                verts.append(kp + np.array([0.022 * math.cos(b) * math.cos(a), -0.012 * math.cos(b) * (0.5 + 0.5 * math.sin(a)), 0.020 * math.sin(b)]))
                uvs.append(uv(0.2 + 0.1 * math.cos(a), 0.5 + 0.1 * j / n_v))
        kq = [(base + i * n_v + j, base + ((i + 1) % n_u) * n_v + j, base + ((i + 1) % n_u) * n_v + j + 1, base + i * n_v + j + 1)
              for i in range(n_u) for j in range(n_v - 1)]
        faces += kq
        refs += [kp] * len(kq)
        for k, (sx, length) in enumerate(((-0.6, 0.20), (1.0, 0.25))):
            down = np.array([sx * 0.12, -0.05, -1.0])
            down /= np.linalg.norm(down)
            side = np.cross(down, np.array([0.0, -1.0, 0.0]))
            side /= np.linalg.norm(side)
            rv, rq = ribbon(kp + np.array([sx * 0.008, -0.004, -0.012]), down, side, length, 0.055, 7 if lod == 0 else 4)
            b0 = len(verts)
            nrv = len(rv)
            verts += list(rv) + list(rv)
            uvs += [uv(0.5 + 0.45 * (i % 2), 0.4 + 0.6 * (i // 2) / max(nrv // 2 - 1, 1)) for i in range(nrv)] * 2
            front = [tuple(b0 + i for i in q) for q in rq]
            backq = [tuple(b0 + nrv + i for i in reversed(q)) for q in rq]
            faces += front + backq
            refs += [None] * (len(front) + len(backq))
        name = "Sash" if lod == 0 else "Sash_LOD%d" % lod
        garment(name, lod, np.array(verts), faces, uvs, "Sash", ["Belt", "Trousers"], refs)
        log("SASH %s: %d vertices" % (name, len(verts)))


def make_clothes():
    for lod in range(3):
        lod_object("Hat", lod)["section"] = "Hat"
    make_bandana()
    make_sash()


if ONLY in ("", "head"):
    shape_head()

if ONLY in ("", "head", "shapes", "woman", "collar", "clothes"):
    close_pinholes()
    make_collar()
    make_clothes()

if ONLY in ("", "head", "shapes", "woman", "collar", "clothes"):
    make_woman()

if ONLY in ("", "head", "shapes", "woman", "collar", "clothes"):
    make_shapes()

if ONLY in ("", "face", "skin"):
    even_beard_skin()

if ONLY in ("", "face", "skin", "woman"):
    paint_right_eye()

if ONLY in ("", "face", "skin", "collar"):
    paint_collar()

if ONLY in ("", "face", "skin", "clothes"):
    close_shirt()
    paint_scarf()

if ONLY in ("", "face", "head", "shapes", "woman", "collar", "clothes"):
    pc.set_active(bpy.data.objects["PirateRig"])
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(pc.ROOT, "Pirate.blend"), compress=True, relative_remap=True)
    log("saved Pirate.blend")
