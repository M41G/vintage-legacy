"""Blender half of player.py: the low mesh of the character and what its textures are made from.

blender -b --python player_model.py -- <rifleman_mob.glb> <work folder>

Writes mesh.npz (the low mesh) and, per material, bake_<m>_<k>.f32: seven RGB maps with what the
character's own shader reads at each texel of the high mesh, and ao_<m>.f32, its occlusion.
"""
import heapq
import math
import sys
from functools import partial

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

SOURCE, WORK = sys.argv[sys.argv.index("--") + 1:]
SIZE = 2048            # four texels a side for each one of the finished 512
BODY_TRIANGLES = 21600
MATERIALS = ["mob_head", "mob_torso", "mob_legs", "mob_hands_rifle"]
HEAD, TORSO, LEGS, HANDS = range(4)
GLOVE, NECKLINE, WAIST = 11, 62.5, 37.0
POLYMER, STEEL, BLACK = -2.0, -3.0, -4.0   # what the rifle's faces are made of, for player.py
RANGE = 256.0          # values are baked as v / RANGE + 0.5: a colour cannot be negative

scene = bpy.context.scene
print = partial(print, flush=True)


def active(o, *also):
    bpy.ops.object.select_all(action="DESELECT")
    for x in (o, *also):
        x.select_set(True)
    bpy.context.view_layer.objects.active = o


def corners(mesh, name):
    a = np.empty(len(mesh.loops) * 2, np.float32)
    mesh.uv_layers[name].data.foreach_get("uv", a)
    a = a.reshape(-1, 2)
    a[:, 1] = 1 - a[:, 1]   # the importer turned v over
    return a


def join(objects, name):
    active(objects[0], *objects[1:])
    if len(objects) > 1:
        bpy.ops.object.join()
    objects[0].name = name
    return objects[0]


def attributes(o, values):
    """The seven baked maps as corner attributes, from an array of loops x 7 x 3."""
    for k in range(7):
        a = o.data.attributes.new(f"a{k}", "FLOAT_VECTOR", "CORNER")
        a.data.foreach_set("vector", (values[:, k] / RANGE + 0.5).astype(np.float32).ravel())


# --- the rifle, in its own frame: along the barrel, up, and to its right ------------------------

F = Vector((0.7686, 0.3584, -0.5299)).normalized()
U = Vector((0.307, 0.52, 0.797))
U = (U - F * U.dot(F)).normalized()
R = F.cross(U)
# Where the hands hold it: the frame of the plain rifle the character comes with.
HOLD = Matrix((F, U, R)).transposed().to_4x4()
HOLD.translation = Vector((11.86, -1, 53)) + R * 1.27


def part(name, kind, verts, faces, bevel=0.06, segments=1):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts, [], faces)
    o = bpy.data.objects.new(name, mesh)
    scene.collection.objects.link(o)
    active(o)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.normals_make_consistent(inside=False)
    bpy.ops.object.mode_set(mode="OBJECT")
    if bevel:
        m = o.modifiers.new("b", "BEVEL")
        m.width, m.segments, m.limit_method, m.angle_limit = bevel, segments, "ANGLE", math.radians(35)
        o.data.materials.append(bpy.data.materials.new("face"))
        o.data.materials.append(bpy.data.materials.new("edge"))
        m.material = 1
        bpy.ops.object.modifier_apply(modifier="b")
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.object.mode_set(mode="OBJECT")
    m = o.data
    values = np.zeros((len(m.loops), 7, 3), np.float32)
    values[:, 0, 0] = kind
    edge = np.array([p.material_index for p in m.polygons], np.float32)
    values[:, 0, 1] = np.repeat(edge, 3)
    at = np.array([v.co for v in m.vertices], np.float32)
    values[:, 4] = at[[l.vertex_index for l in m.loops]]
    attributes(o, values)
    m.materials.clear()
    m.transform(HOLD)
    return o


def plate(name, kind, outline, half, at=0.0, **more):
    n = len(outline)
    verts = [(a, u, at + s * half) for s in (-1, 1) for a, u in outline]
    faces = [tuple(range(n)), tuple(range(n, 2 * n))] + [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)]
    return part(name, kind, verts, faces, **more)


def tube(name, kind, a0, a1, u, r0, r1=None, at=0.0, sides=12, **more):
    r1 = r1 or r0
    ring = [(math.cos(t), math.sin(t)) for t in (2 * math.pi * (i + 0.5) / sides for i in range(sides))]
    verts = [(a, u + r * c, at + r * s) for a, r in ((a0, r0), (a1, r1)) for c, s in ring]
    faces = [tuple(range(sides)), tuple(range(sides, 2 * sides))]
    faces += [(i, (i + 1) % sides, sides + (i + 1) % sides, sides + i) for i in range(sides)]
    more.setdefault("bevel", 0.03)
    return part(name, kind, verts, faces, **more)


def loft(name, kind, sections, sides=12, **more):
    """A rounded bar through sections (along, bottom, top, half width)."""
    ring = [2 * math.pi * (i + 0.5) / sides for i in range(sides)]
    soft = lambda x: math.copysign(abs(x) ** 0.6, x)
    verts = [(a, (lo + hi) / 2 + (hi - lo) / 2 * soft(math.sin(t)), w * soft(math.cos(t)))
             for a, lo, hi, w in sections for t in ring]
    n = len(sections)
    faces = [tuple(range(sides)), tuple(range((n - 1) * sides, n * sides))]
    faces += [(k * sides + i, k * sides + (i + 1) % sides, (k + 1) * sides + (i + 1) % sides, (k + 1) * sides + i)
              for k in range(n - 1) for i in range(sides)]
    return part(name, kind, verts, faces, **more)


def rifle():
    """Our own AWP: the ESP preview names one under the enemy. Its grip and fore-end are where the hands are."""
    parts = [
        # The green stock: grip, fore-end, and a butt that sweeps down behind a thumb cut.
        plate("body", POLYMER, [(-1.2, 1.5), (8.4, 1.45), (8.4, 3.5), (-1.2, 3.5)], 0.72, bevel=0.14, segments=2),
        loft("foreEnd", POLYMER, [(8.0, 1.5, 3.55, 0.78), (11.0, 1.55, 3.55, 0.8), (15.4, 1.7, 3.55, 0.8), (17.4, 2.3, 3.55, 0.6)], sides=14, bevel=0),
        plate("grip", POLYMER, [(0.2, 1.6), (1.75, 1.6), (1.55, 0.6), (1.0, -0.9), (0.8, -2.5), (-0.7, -2.6), (-0.65, -1.9), (-0.1, 0.4)], 0.48, bevel=0.17, segments=2),
        plate("butt", POLYMER, [(-0.9, 1.6), (-2.4, 1.3), (-4.6, -0.7), (-5.9, -1.8), (-7.7, -1.8), (-7.7, 2.9), (-4.4, 2.9), (-2.4, 3.5), (-0.9, 3.5)], 0.6, bevel=0.17, segments=2),
        plate("cheek", POLYMER, [(-6.9, 2.8), (-3.4, 2.8), (-3.7, 3.5), (-6.7, 3.5)], 0.42, bevel=0.12),
        plate("buttPad", STEEL, [(-8.1, -1.85), (-7.6, -1.85), (-7.6, 2.95), (-8.1, 2.95)], 0.62, bevel=0.1),
        # Action, bolt, and the long heavy barrel with its brake.
        tube("action", STEEL, -0.8, 9.6, 3.95, 0.62, sides=16),
        plate("port", BLACK, [(3.6, 3.85), (6.8, 3.85), (6.8, 4.4), (3.6, 4.4)], 0.05, 0.6, bevel=0),
        plate("bolt", STEEL, [(0.5, 3.5), (1.0, 3.5), (1.0, 4.0), (0.5, 4.0)], 0.5, 0.95),
        plate("boltKnob", BLACK, [(0.35, 3.1), (1.15, 3.1), (1.15, 3.8), (0.35, 3.8)], 0.3, 1.5, bevel=0.14),
        tube("barrel", STEEL, 9.4, 29.6, 3.95, 0.46, 0.36, sides=14),
        plate("brake", BLACK, [(29.4, 3.55), (30.0, 3.3), (32.2, 3.3), (32.2, 4.6), (30.0, 4.6), (29.4, 4.35)], 0.34, bevel=0.08),
        *[plate(f"brakePort{i}", STEEL, [(a, 3.55), (a + 0.4, 3.55), (a + 0.55, 4.35), (a + 0.15, 4.35)], 0.36, bevel=0) for i, a in enumerate((30.3, 31.2))],
        # Scope: tube, bell, eyepiece, two turrets and its rings.
        tube("scopeTube", BLACK, -0.6, 8.2, 5.75, 0.5, sides=16),
        tube("scopeBell", BLACK, 7.4, 9.0, 5.75, 0.5, 0.98, sides=18),
        tube("scopeFront", BLACK, 8.95, 10.8, 5.75, 0.98, sides=18),
        tube("scopeEye", BLACK, -2.6, -0.5, 5.75, 0.8, 0.72, sides=18),
        tube("lensFront", STEEL, 10.75, 10.85, 5.75, 0.8, sides=18, bevel=0),
        plate("turretTop", BLACK, [(3.3, 6.1), (4.4, 6.1), (4.4, 6.9), (3.3, 6.9)], 0.45, bevel=0.12),
        plate("turretSide", BLACK, [(3.3, 5.3), (4.4, 5.3), (4.4, 6.2), (3.3, 6.2)], 0.4, 0.75, bevel=0.12),
        *[plate(f"ring{i}", STEEL, [(a, 4.4), (a + 0.8, 4.4), (a + 0.8, 6.3), (a, 6.3)], 0.6, bevel=0.12) for i, a in enumerate((1.4, 5.9))],
        # Magazine, trigger and guard.
        plate("magazine", BLACK, [(4.5, 1.6), (7.7, 1.6), (7.6, -0.2), (4.8, -0.5)], 0.5, bevel=0.08),
        plate("guard", BLACK, [(1.35, 1.55), (1.6, 0.15), (4.0, 0.15), (4.35, 1.55), (4.15, 1.55), (3.85, 0.3), (1.75, 0.3), (1.55, 1.55)], 0.24, bevel=0.02),
        plate("trigger", STEEL, [(2.5, 1.55), (2.75, 0.6), (3.0, 0.55), (2.85, 1.55)], 0.1, bevel=0.02),
    ]
    return join(parts, "rifle")


# --- the high mesh --------------------------------------------------------------------------------

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
bpy.ops.import_scene.gltf(filepath=SOURCE, merge_vertices=False)
hold = bpy.data.objects["RifleHoldInner"]
meshes = []
for o in [o for o in bpy.data.objects if o.type == "MESH"]:
    if o.parent == hold or o.name.startswith("Icosphere"):
        bpy.data.objects.remove(o)   # the plain rifle, and the importer's bone marker
        continue
    world = o.matrix_world.copy()
    o.modifiers.clear()
    o.parent = None
    o.data = o.data.copy()
    o.data.transform(world)
    o.matrix_world = Matrix()
    meshes.append(o)

skin, fittings, eyes = [], [], []
for o in meshes:
    m, n = o.data, len(o.data.loops)
    values = np.zeros((n, 7, 3), np.float32)
    if "UVMap.007" in m.uv_layers:
        uv = [corners(m, "UVMap" + (f".{k:03}" if k else "")) for k in range(8)]
        last = np.repeat(np.arange(2, n, 3), 3)   # a triangle's region is its last corner's
        values[:, 0] = np.stack([uv[0][last, 0], uv[0][last, 1], np.full(n, o.name == "Gear")], 1)
        values[:, 1] = np.stack([uv[1][:, 0], uv[1][:, 1], uv[7][:, 0]], 1)
        values[:, 2] = np.stack([uv[2][:, 0], uv[2][:, 1], uv[3][:, 0]], 1)
        values[:, 3] = np.stack([uv[3][:, 1], uv[7][:, 1], np.zeros(n)], 1)
        values[:, 4] = np.stack([uv[4][:, 0], uv[4][:, 1], uv[5][:, 0]], 1)
        values[:, 5] = np.stack([uv[5][:, 1], uv[6][:, 0], uv[6][:, 1]], 1)
        colour = np.empty(n * 4, np.float32)
        m.color_attributes[0].data.foreach_get("color", colour)
        values[:, 6] = colour.reshape(-1, 4)[:, :3]
        skin.append(o)
    else:
        shader = m.materials[0].node_tree.nodes["Principled BSDF"]
        values[:, 0, 0] = -1
        values[:, 6] = shader.inputs["Base Color"].default_value[:3]
        if o.name.startswith("Eye"):
            eyes.append(o)
        elif min(v.co.z for v in m.vertices) > 10:   # the boots' laces are texture alone
            fittings.append(o)
    for layer in list(m.uv_layers):
        m.uv_layers.remove(layer)
    m.materials.clear()
    attributes(o, values)
print("high", sum(len(o.data.polygons) for o in meshes))


def copy(objects, name, ratio=1.0):
    copies = []
    for o in objects:
        c = o.copy()
        c.data = o.data.copy()
        for k in range(7):   # merging a million points is slow enough without these
            c.data.attributes.remove(c.data.attributes[f"a{k}"])
        if "custom_normal" in c.data.attributes:
            c.data.attributes.remove(c.data.attributes["custom_normal"])
        scene.collection.objects.link(c)
        copies.append(c)
    o = join(copies, name)
    active(o)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.remove_doubles(threshold=0.0005)
    bpy.ops.object.mode_set(mode="OBJECT")
    if ratio < 1:
        decimate(o, ratio)
    return o


def decimate(o, ratio, group=None):
    active(o)
    m = o.modifiers.new("d", "DECIMATE")
    m.ratio, m.use_collapse_triangulate = ratio, True
    if group:
        m.vertex_group, m.vertex_group_factor = group, 1.0
    bpy.ops.object.modifier_apply(modifier="d")


def neighbours(mesh):
    """The faces across each face's edges, and the faces at each edge."""
    edges, near = {}, [[] for _ in mesh.polygons]
    for p in mesh.polygons:
        for e in p.edge_keys:
            edges.setdefault(e, []).append(p.index)
    for pair in edges.values():
        if len(pair) == 2:
            near[pair[0]].append(pair[1])
            near[pair[1]].append(pair[0])
    return near, edges


def drop_crumbs(o, smallest=0.6):
    """Loose scraps the decimation left, by their area in square inches."""
    near, _ = neighbours(o.data)
    left, scrap = set(range(len(near))), []
    while left:
        piece, todo = [], [left.pop()]
        while todo:
            piece.append(todo.pop())
            todo += [j for j in near[piece[-1]] if j in left]
            left.difference_update(near[piece[-1]])
        if sum(o.data.polygons[i].area for i in piece) < smallest:
            scrap += piece
    edit = bmesh.new()
    edit.from_mesh(o.data)
    edit.faces.ensure_lookup_table()
    bmesh.ops.delete(edit, geom=[edit.faces[i] for i in scrap], context="FACES")
    edit.to_mesh(o.data)
    edit.free()
    print("crumbs", len(scrap))


def charts(mesh, bend=math.radians(72)):
    """Cuts the surface into few pieces, each bent less than `bend` from its middle direction.
    (Smart UV Project makes thousands of a decimated mesh, and the gaps between them eat the texture.)"""
    faces = mesh.polygons
    near, edges = neighbours(mesh)
    # No piece spans two textures, nor both legs.
    side = [(p.material_index, p.material_index == LEGS and p.center.y > 0) for p in faces]
    near = [[j for j in js if side[j] == side[i]] for i, js in enumerate(near)]
    area = [p.area for p in faces]
    smooth = [p.normal.copy() for p in faces]
    for _ in range(4):
        smooth = [(smooth[i] * area[i] + sum((smooth[j] * area[j] for j in near[i]), Vector())).normalized() for i in range(len(faces))]
    chart, count = [-1] * len(faces), 0
    for seed in sorted(range(len(faces)), key=lambda i: -area[i]):
        if chart[seed] >= 0:
            continue
        total, heap = Vector(), [(0, seed)]
        while heap:
            _, i = heapq.heappop(heap)
            if chart[i] >= 0 or total.length and total.normalized().dot(smooth[i]) < math.cos(bend):
                continue
            chart[i] = count
            total += smooth[i] * area[i]
            for j in near[i]:
                if chart[j] < 0:
                    heapq.heappush(heap, (1 - total.normalized().dot(smooth[j]), j))
        count += 1
    size = np.bincount(chart).tolist()
    for _ in range(6):   # a few stray faces join the piece beside them
        for i in range(len(faces)):
            others = [chart[j] for j in near[i] if chart[j] != chart[i]]
            if size[chart[i]] < 12 and others:
                best = max(others, key=lambda k: size[k])
                if size[best] >= size[chart[i]]:
                    size[chart[i]] -= 1
                    size[best] += 1
                    chart[i] = best
    for e in mesh.edges:
        pair = edges.get(e.key, ())
        e.use_seam = len(pair) != 2 or chart[pair[0]] != chart[pair[1]]
    return chart


def unwrap(o):
    mesh = o.data
    chart = charts(mesh)
    layer = mesh.uv_layers.new(name="UVMap")
    scene.tool_settings.use_uv_select_sync = False   # or packing takes the whole mesh each time

    def edit(slot, work):
        active(o)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="DESELECT")
        o.active_material_index = slot
        bpy.ops.object.material_slot_select()
        bpy.ops.uv.select_all(action="SELECT")
        work()
        bpy.ops.object.mode_set(mode="OBJECT")

    for slot in range(4):
        edit(slot, lambda: bpy.ops.uv.unwrap(method="ANGLE_BASED", margin=0))
    # Where that came out as a long sliver, the piece is laid flat along its own direction.
    layer = mesh.uv_layers["UVMap"].data
    pieces = {}
    for p in mesh.polygons:
        pieces.setdefault(chart[p.index], []).append(p)
    flat = 0
    for faces in pieces.values():
        loops = [l for p in faces for l in p.loop_indices]
        at = np.array([mesh.vertices[mesh.loops[l].vertex_index].co for l in loops])
        uv = np.array([layer[l].uv for l in loops])
        t = uv.reshape(-1, 3, 2)
        a, b = t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
        covered = np.abs(a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0]).sum() / 2
        solid = sum(p.area for p in faces)
        if not np.isfinite(uv).all() or np.ptp(uv, axis=0).max() / math.sqrt(covered + 1e-12) > 1.6 * np.ptp(at, axis=0).max() / math.sqrt(solid + 1e-12):
            normal = sum((p.normal * p.area for p in faces), Vector())
            turn = np.array((normal if normal.length > 1e-6 else Vector((0, 0, 1))).to_track_quat("Z", "Y").to_matrix())
            for l, place in zip(loops, at @ turn):
                layer[l].uv = place[:2]
            flat += 1
    for slot in range(4):
        def pack():
            bpy.ops.uv.average_islands_scale()
            bpy.ops.uv.pack_islands(rotate=True, margin_method="ADD", margin=0.002, shape_method="CONCAVE")
        edit(slot, pack)
    print("pieces", len(pieces), "laid flat", flat)


# --- the low mesh ---------------------------------------------------------------------------------

body = copy(skin, "body", 0.11)
# What the vest and the clothes cover for good is cut away: every ray from there hits something.
bpy.ops.object.mode_set(mode="OBJECT")
tree = BVHTree.FromObject(body, bpy.context.evaluated_depsgraph_get())
golden = [(math.sqrt(1 - z * z) * math.cos(2.4 * i), math.sqrt(1 - z * z) * math.sin(2.4 * i), z)
          for i, z in ((i, 1 - 2 * (i + 0.5) / 64) for i in range(64))]
rays = [Vector(d) for d in golden]
seen = set()
for p in body.data.polygons:
    from_ = p.center + p.normal * 0.02
    if any(d.dot(p.normal) > 0.05 and tree.ray_cast(from_, d)[0] is None for d in rays):
        seen.update(p.vertices)
for p in body.data.polygons:
    p.select = not any(v in seen for v in p.vertices)
for e in body.data.edges:
    e.select = False
for v in body.data.vertices:
    v.select = False
hidden = sum(p.select for p in body.data.polygons)
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_mode(type="FACE")
bpy.ops.mesh.delete(type="FACE")
bpy.ops.object.mode_set(mode="OBJECT")
print("body", len(body.data.polygons), "after dropping", hidden)
# The head, the hands and the round of the shoulders keep more of their shape than the cloth does.
wrists = [Vector((11.2, -3.56, 53.21)), Vector((19.22, 2.73, 49.66))]
group = body.vertex_groups.new(name="keep")
for v in body.data.vertices:
    near = min((v.co - w).length for w in wrists) < 6 and v.co.x > 9.5
    head = v.co.z > 63
    shoulder = v.co.z > 52 and abs(v.co.y) > 6
    group.add([v.index], 0.25 if near else (0.3 if v.co.x > 4 else 0.45) if head else 0.6 if shoulder else 1.0, "REPLACE")
decimate(body, BODY_TRIANGLES / len(body.data.polygons), "keep")
body.vertex_groups.clear()
drop_crumbs(body)
print("low body", len(body.data.polygons))

gun = rifle()
low_eyes = copy([o for o in eyes if o.name in ("Eye", "Eye.004")], "eyes", 0.2)
low_fittings = copy(fittings, "fittings", 0.6)
# The rifle is its own high mesh; only its copy in the low one is joined.
gun_low = gun.copy()
gun_low.data = gun.data.copy()
scene.collection.objects.link(gun_low)
for k in range(7):
    gun_low.data.attributes.remove(gun_low.data.attributes[f"a{k}"])

regions = BVHTree.FromPolygons(*(lambda o: ([v.co for v in o.data.vertices], [p.vertices for p in o.data.polygons]))(
    next(o for o in skin if o.name == "Gear")))
gear = next(o for o in skin if o.name == "Gear").data
code = np.empty(len(gear.loops) * 3, np.float32)
gear.attributes["a0"].data.foreach_get("vector", code)
code = (code.reshape(-1, 3)[::3, 0] - 0.5) * RANGE

low_parts = [(body, None), (low_eyes, HEAD), (low_fittings, None), (gun_low, HANDS)]
for o, fixed in low_parts:
    o.data.materials.clear()
    for name in MATERIALS:
        o.data.materials.append(bpy.data.materials.get(name) or bpy.data.materials.new(name))
    for p in o.data.polygons:
        c = p.center
        slot = fixed
        if slot is None:
            _, _, index, far = regions.find_nearest(c)
            slot = (HANDS if index is not None and far < 0.3 and round(code[index]) == GLOVE
                    else HEAD if c.z > NECKLINE and (c.x - 2.6) ** 2 + c.y ** 2 < 36 else LEGS if c.z < WAIST else TORSO)
        p.material_index = slot
        p.use_smooth = True
low = join([o for o, _ in low_parts], "low")
low.data.name = "low"

# Shading: a corner sharper than this stays an edge, the rest is smooth, big faces leading.
active(low)
bpy.ops.object.shade_smooth_by_angle(angle=math.radians(48), keep_sharp_edges=False)
m = low.modifiers.new("n", "WEIGHTED_NORMAL")
m.keep_sharp, m.weight = True, 60
bpy.ops.object.modifier_apply(modifier="n")

unwrap(low)
print("low", len(low.data.polygons), [sum(p.material_index == k for p in low.data.polygons) for k in range(4)])

# --- the bake -------------------------------------------------------------------------------------

scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.render.threads_mode, scene.render.threads = "FIXED", 16
scene.world = bpy.data.worlds.new("w")
scene.world.light_settings.distance = 9.0
source = bpy.data.materials.new("source")
nodes, links = source.node_tree.nodes, source.node_tree.links
nodes.clear()
reader, glow, out = (nodes.new(f"ShaderNode{t}") for t in ("Attribute", "Emission", "OutputMaterial"))
links.new(reader.outputs["Vector"], glow.inputs["Color"])
links.new(glow.outputs[0], out.inputs[0])
high = join(meshes + [gun], "high")   # one object: the bake casts every ray at each it is given
high.data.materials.clear()
high.data.materials.append(source)
targets = []
for name in MATERIALS:
    tree = bpy.data.materials[name].node_tree
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = bpy.data.images.new(name, SIZE, SIZE, float_buffer=True, is_data=True)
    tree.nodes.active = node
    targets.append(node.image)


def bake(kind, stem, samples):
    scene.cycles.samples = samples
    for image in targets:
        image.pixels.foreach_set(np.zeros(SIZE * SIZE * 4, np.float32))
    active(low, high)
    bpy.ops.object.bake(type=kind, use_selected_to_active=True, cage_extrusion=0.3, max_ray_distance=0.9, margin=0)
    for k, image in enumerate(targets):
        pixels = np.empty(SIZE * SIZE * 4, np.float32)
        image.pixels.foreach_get(pixels)
        pixels.reshape(-1, 4)[:, :3].tofile(f"{WORK}/{stem.format(k)}.f32")
    print("baked", stem)


for k in range(7):
    reader.attribute_name = f"a{k}"
    bake("EMIT", "bake_{}_" + str(k), 1)
bake("AO", "ao_{}", 24)

mesh = low.data
mesh.calc_loop_triangles()
loops = np.array([t.loops for t in mesh.loop_triangles])
uv = np.array([d.uv for d in mesh.uv_layers[0].data], np.float32)
normal = np.array([n.vector for n in mesh.corner_normals], np.float32)
place = np.array([v.co for v in mesh.vertices], np.float32)[[l.vertex_index for l in mesh.loops]]
np.savez(f"{WORK}/mesh.npz", corner=np.hstack([place, normal, uv]), loops=loops,
         material=np.array([t.material_index for t in mesh.loop_triangles]), names=MATERIALS)
