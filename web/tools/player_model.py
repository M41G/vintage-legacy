"""Blender half of player.py: poses the officer with his own joints and skin weights, puts our AWP in his hands and bakes
his maps onto four sheets.

blender -b --factory-startup --python player_model.py -- <Rocketbox folder> <web/assets> <work folder> [--pose-only]

Writes mesh.npz and, per material, colour_<m>, relief_<m>, plain_<m> (normals with and without his normal map) and
ao_<m>.f32 for player.py.
Blender's axes here: x to his left, -y forward, z up, metres.
"""
import math
import struct
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Quaternion, Vector
from mathutils.bvhtree import BVHTree

SOURCE, ASSETS, WORK = (Path(p).resolve() for p in sys.argv[sys.argv.index("--") + 1:][:3])
POSE_ONLY = "--pose-only" in sys.argv
INCH = 0.0254
SIZE = 2048
MATERIALS = ["swat_head", "swat_torso", "swat_legs", "swat_hands_rifle"]
HEAD, TORSO, LEGS, HANDS = range(4)
SPLITS = 9000   # triangles spent on rounding the outline
FORWARD, UP, LEFT = Vector((0, -1, 0)), Vector((0, 0, 1)), Vector((1, 0, 0))


def unit(v):
    return v / max(np.linalg.norm(v), 1e-12)


# --- the officer as the file has him ---------------------------------------------------------------

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=str(SOURCE / "Police_Male_02.fbx"))
rig = next(o for o in bpy.data.objects if o.type == "ARMATURE")
body = next(o for o in bpy.data.objects if o.type == "MESH")
JOINTS = {b.name.removeprefix("Bip01 "): rig.matrix_world @ b.head_local for b in rig.data.bones}
PARENT = {b.name.removeprefix("Bip01 "): b.parent.name.removeprefix("Bip01 ") if b.parent else None for b in rig.data.bones}
BONES = list(JOINTS)


def read_body():
    """Corner soup welded by place, normal, uv and material, so no seam is lost: points, normals, uvs, weights, triangles, materials."""
    mesh = body.data
    mesh.calc_loop_triangles()
    names = [m.name.removeprefix("m158_") for m in mesh.materials]
    count = len(mesh.vertices)
    points, weights = np.empty((count, 3)), np.zeros((count, len(BONES)))
    groups = {g.index: BONES.index(g.name.removeprefix("Bip01 ")) for g in body.vertex_groups}
    for v in mesh.vertices:
        points[v.index] = body.matrix_world @ v.co
        for g in v.groups:
            weights[v.index, groups[g.group]] += g.weight
    weights /= weights.sum(1, keepdims=True)
    turn = np.array(body.matrix_world.to_3x3().normalized())
    loops = np.array([t.loops for t in mesh.loop_triangles])
    material = np.array([t.material_index for t in mesh.loop_triangles])
    keep = np.array([names[m] != "opacity" for m in material])   # the goggles' see-through glass; the helmet shows through the frame
    loops, material = loops[keep], material[keep]
    vertex = np.array([l.vertex_index for l in mesh.loops])
    normal = np.array([n.vector for n in mesh.corner_normals]) @ turn.T
    uv = np.array([d.uv for d in mesh.uv_layers[0].data])
    flat = loops.ravel()
    key = np.column_stack([vertex[flat], np.round(normal[flat], 3), np.round(uv[flat], 5), np.repeat(material, 3)])
    _, first, index = np.unique(key, axis=0, return_index=True, return_inverse=True)
    chosen = flat[first]
    return points[vertex[chosen]], normal[chosen], uv[chosen], weights[vertex[chosen]], index.reshape(-1, 3), material, names


def round_outline(points, normals, uvs, weights, triangles, material):
    """Splits the edges that stray furthest from the surface their normals describe, and lifts the new points onto it."""
    _, place = np.unique(np.round(points, 5), axis=0, return_inverse=True)
    place = place.ravel()
    edges = np.sort(triangles[:, [[0, 1], [1, 2], [2, 0]]].reshape(-1, 2), axis=1)
    a, b = edges.T
    along = points[b] - points[a]
    lift = ((np.einsum("ij,ij->i", along, normals[a])[:, None] * normals[a] - np.einsum("ij,ij->i", along, normals[b])[:, None] * normals[b]) / -8)
    spots = np.sort(place[edges], axis=1)
    _, spot = np.unique(spots, axis=0, return_inverse=True)
    spot = spot.ravel()
    # both sides of a uv seam or a hard edge have to move alike
    total = np.zeros((spot.max() + 1, 3))
    np.add.at(total, spot, lift)
    lift = total / np.bincount(spot)[:, None]
    limit = 0.12 * np.bincount(spot, np.linalg.norm(along, axis=1)) / np.bincount(spot)
    size = np.linalg.norm(lift, axis=1)
    lift *= np.minimum(1, limit / np.maximum(size, 1e-9))[:, None]
    chosen = np.zeros(len(size), bool)
    chosen[np.argsort(-size)[:SPLITS // 2]] = True
    chosen &= size > 2e-4
    middle, new = {}, [[], [], [], []]
    for i in np.flatnonzero(chosen[spot]):
        pair = tuple(edges[i])
        if pair in middle:
            continue
        middle[pair] = len(points) + len(new[0])
        p, q = pair
        for store, value in zip(new, ((points[p] + points[q]) / 2 + lift[spot[i]], unit(normals[p] + normals[q]), (uvs[p] + uvs[q]) / 2, (weights[p] + weights[q]) / 2)):
            store.append(value)
    result, kind = [], []
    for (i, j, k), m in zip(triangles, material):
        ij, jk, ki = (middle.get((min(p, q), max(p, q))) for p, q in ((i, j), (j, k), (k, i)))
        # turned so that the split edges come first
        while (ij is None and (jk or ki)) or (jk is None and ij and ki):
            i, j, k, ij, jk, ki = j, k, i, jk, ki, ij
        if ij and jk and ki:
            parts = [(i, ij, ki), (ij, j, jk), (ki, jk, k), (ij, jk, ki)]
        elif ij and jk:
            parts = [(ij, j, jk), (i, ij, jk), (i, jk, k)]
        elif ij:
            parts = [(i, ij, k), (ij, j, k)]
        else:
            parts = [(i, j, k)]
        result += parts
        kind += [m] * len(parts)
    return *(np.concatenate([old, np.array(added)]) for old, added in zip((points, normals, uvs, weights), new)), np.array(result), np.array(kind)


# --- the pose --------------------------------------------------------------------------------------

at = dict(JOINTS)
turned = {b: Quaternion() for b in BONES}
twist = {}   # bone: (axis, angle at its start, angle at its end), about its own length, spread over the skin


def below(bone):
    found = {bone}
    for b in BONES:   # parents come first
        if PARENT[b] in found:
            found.add(b)
    return found


def rotate(bone, q):
    pivot = at[bone].copy()
    for b in below(bone):
        at[b] = pivot + q @ (at[b] - pivot)
        turned[b] = q @ turned[b]


def rotate_about(bone, axis, degrees):
    rotate(bone, Quaternion(axis, math.radians(degrees)))


def move(bone, place):
    shift = place - at[bone]
    for b in below(bone):
        at[b] = at[b] + shift


def frame(first, second):
    """The rotation with x along `first` and z as near `second` as it gets."""
    x = first.normalized()
    y = second.cross(x).normalized()
    return Matrix((x, y, x.cross(y))).transposed()


def reach(upper, lower, end, target, pole, rest_hinge):
    """Bends a limb so `end` lands on `target` with the middle joint towards `pole`; the roll it takes is spread along it."""
    start = at[upper]
    a, b = (JOINTS[lower] - JOINTS[upper]).length, (JOINTS[end] - JOINTS[lower]).length
    line = target - start
    length = min(line.length, (a + b) * 0.998)
    line.normalize()
    out = (pole - line * pole.dot(line)).normalized()
    along = (a * a - b * b + length * length) / (2 * length)
    middle = start + line * along + out * math.sqrt(max(a * a - along * along, 0))
    target = start + line * length
    # `out` is where the joint points; the hinge is across the plane of the limb, on the side the rest pose has it
    hinge = line.cross(out).normalized()
    parent = turned[upper]
    for bone, p, q, rest_q in ((upper, start, middle, lower), (lower, middle, target, end)):
        rest_along = JOINTS[rest_q] - JOINTS[bone]
        full = (frame(q - p, hinge) @ frame(rest_along, rest_hinge).transposed()).to_quaternion()
        if bone == upper:
            carried = parent @ rest_along
            swing = carried.rotation_difference(q - p) @ parent
            axis = (q - p).normalized()
            twist[upper] = (axis, about(swing @ full.inverted(), axis), 0.0)
        rotate(bone, full @ turned[bone].inverted())
    at[end] = target.copy()


def about(q, axis):
    """The part of a rotation that is about `axis`, as an angle."""
    angle = 2 * math.atan2(Vector((q.x, q.y, q.z)).dot(axis), q.w)
    return (angle + math.pi) % (2 * math.pi) - math.pi


def set_turn(bone, q):
    rotate(bone, q @ turned[bone].inverted())


def hand_axes(side):
    """At rest: wrist to knuckles, little finger to index, and out of the palm."""
    along = JOINTS[f"{side} Finger2"] - JOINTS[f"{side} Hand"]
    across = JOINTS[f"{side} Finger1"] - JOINTS[f"{side} Finger4"]
    palm = along.cross(across) if side == "L" else across.cross(along)
    return along, palm


# --- the rifle -------------------------------------------------------------------------------------

def read_model(path):
    raw = path.read_bytes()
    vertices, indices, materials, _ = struct.unpack_from("<4I", raw, 4)
    v = np.frombuffer(raw, "<f4", vertices * 8, 20).reshape(-1, 8).astype(float)
    index = np.frombuffer(raw, "<u4", indices, 20 + vertices * 32).reshape(-1, 3).astype(int)
    return v, index, np.frombuffer(raw, "<u2", indices // 3, 20 + vertices * 32 + indices * 4).astype(int)


class Rifle:
    """Our AWP, its bipod folded forward. Its own axes: x out of the muzzle, y up, z to its right, inches."""

    def __init__(self, butt, yaw, pitch, cant):
        self.vertices, self.triangles, self.material = read_model(ASSETS / "awp.vwm")
        v = self.vertices
        place = np.unique(np.round(v[:, :3], 3), axis=0, return_inverse=True)[1].ravel()
        piece = np.empty(len(v), int)
        piece[self.triangles] = connected(place[self.triangles])[:, None]
        leg = np.isin(piece, piece[(v[:, 0] > 11.6) & (v[:, 1] < -2.6)])   # not the block they hang from
        pivot, fold = np.array([12.3, -2.0]), math.radians(72)
        turn = np.array([[math.cos(fold), -math.sin(fold)], [math.sin(fold), math.cos(fold)]])
        v[leg, :2] = (v[leg, :2] - pivot) @ turn.T + pivot
        v[leg, 3:5] = v[leg, 3:5] @ turn.T
        look = Quaternion(UP, math.radians(yaw)) @ Quaternion(LEFT, math.radians(pitch)) @ Quaternion(FORWARD, math.radians(cant))
        self.ahead, self.up, self.right = look @ FORWARD, look @ UP, look @ -LEFT
        self.turn = np.array([self.ahead, self.up, self.right])
        self.origin = butt - (self.ahead * -17.2 + self.up * -2.2) * INCH
        self.points = v[:, :3] @ self.turn * INCH + np.array(self.origin)
        self.normals = v[:, 3:6] @ self.turn
        self.tree = BVHTree.FromPolygons([Vector(p) for p in self.points], self.triangles.tolist())

    def spot(self, x, y, z):
        return self.origin + (self.ahead * x + self.up * y + self.right * z) * INCH

    def way(self, x, y, z):
        return (self.ahead * x + self.up * y + self.right * z).normalized()


def close_finger(side, finger, rifle, limits, radius):
    """Bends each joint in turn until the finger touches the rifle or the joint is at its limit."""
    joints = [f"{side} Finger{finger}{k}" for k in ("", "1", "2")]
    for k, (joint, limit) in enumerate(zip(joints, limits)):
        along, palm = (turned[f"{side} Hand"] @ v for v in hand_axes(side))
        hinge = along.cross(palm).normalized()
        for _ in range(int(limit / 3)):
            chain = [at[j] for j in joints]
            chain.append(chain[2] + (chain[2] - chain[1]) * 0.95)
            samples = [chain[i].lerp(chain[i + 1], t) for i in range(k, 3) for t in (0.35, 0.7, 1.0)]
            # the segments past this joint follow it stiffly, so only the next one decides
            if min(rifle.tree.find_nearest(p)[3] for p in samples[:3]) < radius:
                break
            rotate_about(joint, hinge, 3)


def pose():
    # legs and hips: left foot ahead, right foot back and turned out, weight between them
    move("Pelvis", Vector((-0.005, 0.0, 0.852)))
    rotate_about("Pelvis", UP, -18)
    for bone, yaw, lean in (("Spine", -4, 3), ("Spine1", -5, 4), ("Spine2", -5, 4)):
        rotate_about(bone, UP, yaw)
        rotate_about(bone, turned[bone] @ LEFT, lean)
    feet = {"L": (Vector((0.135, -0.17, 0.102)), 4), "R": (Vector((-0.165, 0.15, 0.102)), -38)}
    for side, (ankle, yaw) in feet.items():
        toe = Quaternion(UP, math.radians(yaw)) @ FORWARD
        reach(f"{side} Thigh", f"{side} Calf", f"{side} Foot", ankle, toe + FORWARD * 0.35, -LEFT)
        set_turn(f"{side} Foot", Quaternion(UP, math.radians(yaw)))
    # the head stays on the target
    set_turn("Neck", turned["Spine2"].slerp(Quaternion(), 0.5))
    set_turn("Head", Quaternion(UP, math.radians(3)) @ Quaternion(LEFT, math.radians(4)) @ Quaternion(FORWARD, math.radians(-3)))
    for side, degrees in (("L", -20), ("R", 9)):
        set_turn(f"{side} Clavicle", turned["Spine2"])
        rotate_about(f"{side} Clavicle", UP, degrees)

    chest = lambda x, y, z: at["Spine2"] + turned["Spine2"] @ (Vector((x, y, z)) - JOINTS["Spine2"])
    rifle = Rifle(chest(-0.152, -0.150, 1.305), yaw=22, pitch=11, cant=-4)

    # right hand on the grip, the thumb through the stock
    hold("R", rifle, rifle.spot(-5.6, -3.3, 1.05), rifle.way(0.93, -0.18, -0.33), rifle.way(-0.33, 0.0, -0.93), Vector((-0.75, 0.35, -0.75)))
    # left hand under the fore-end
    hold("L", rifle, rifle.spot(6.3, -3.0, 0.1), rifle.way(0.70, 0.05, 0.68), rifle.way(0.0, 1, -0.12), Vector((0.55, 0.1, -1)))
    # the index finger lies along the stock, beside the trigger
    knuckle, bend = at["R Finger11"] - at["R Finger1"], rifle.way(-0.2, 1, 0)
    rotate("R Finger1", knuckle.rotation_difference(rifle.way(0.97, 0.12, 0.1)))
    rotate_about("R Finger11", bend, 14)
    rotate_about("R Finger12", bend, 12)
    tip = at["R Finger12"] + (at["R Finger12"] - at["R Finger11"]) * 0.95 - rifle.origin
    print("trigger finger tip at", [round(tip.dot(a) / INCH, 1) for a in (rifle.ahead, rifle.up, rifle.right)])
    for finger in (2, 3, 4):
        close_finger("R", finger, rifle, (84, 99, 66), 0.0085)
    for finger in (1, 2, 3, 4):
        close_finger("L", finger, rifle, (75, 80, 55), 0.0085)
    return rifle


def hold(side, rifle, palm_place, along, palm, elbow):
    """Puts the middle of a hand at a place on the rifle and bends the arm to it."""
    rest_along, rest_palm = hand_axes(side)
    q = (frame(along, palm) @ frame(rest_along, rest_palm).transposed()).to_quaternion()
    middle = JOINTS[f"{side} Hand"].lerp(JOINTS[f"{side} Finger2"], 0.75)
    wrist = palm_place - q @ (middle - JOINTS[f"{side} Hand"])
    hinge = (JOINTS[f"{side} Forearm"] - JOINTS[f"{side} UpperArm"]).cross(JOINTS[f"{side} Hand"] - JOINTS[f"{side} Forearm"])
    out = JOINTS[f"{side} Forearm"] - JOINTS[f"{side} UpperArm"].lerp(JOINTS[f"{side} Hand"], 0.5)
    line = JOINTS[f"{side} Hand"] - JOINTS[f"{side} UpperArm"]
    if line.cross(out).dot(hinge) < 0:
        hinge = -hinge
    reach(f"{side} UpperArm", f"{side} Forearm", f"{side} Hand", wrist, elbow, hinge)
    short = (at[f"{side} Hand"] - wrist).length
    axis = (at[f"{side} Hand"] - at[f"{side} Forearm"]).normalized()
    roll = about(q @ turned[f"{side} Forearm"].inverted(), axis)
    twist[f"{side} Forearm"] = (axis, 0.0, roll)
    set_turn(f"{side} Hand", q)
    print(f"{side} hand: {short * 1000:.0f} mm short, forearm roll {math.degrees(roll):.0f}, upper arm roll {math.degrees(twist[side + ' UpperArm'][1]):.0f}")


def product(a, b):
    """Quaternion products, w first, row by row."""
    aw, ax, ay, az = np.moveaxis(a, -1, 0)
    bw, bx, by, bz = np.moveaxis(b, -1, 0)
    return np.stack([aw * bw - ax * bx - ay * by - az * bz, aw * bx + ax * bw + ay * bz - az * by,
                     aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw], -1)


def skin(points, normals, weights):
    """Dual quaternion skinning: joints keep their girth. A bone's roll grows along it instead of at one joint."""
    real, dual = np.zeros((len(points), 4)), np.zeros((len(points), 4))
    first = None
    for i in np.argsort(-weights.sum(0)):
        name, w = BONES[i], weights[:, i]
        if not w.any():
            continue
        q = np.tile(np.array(turned[name]), (len(points), 1))
        if name in twist:
            axis, start, end = twist[name]
            child = {"UpperArm": "Forearm", "Forearm": "Hand", "Thigh": "Calf"}.get(name[2:])
            if child:
                line = np.array(JOINTS[f"{name[0]} {child}"] - JOINTS[name])
                t = np.clip((points - np.array(JOINTS[name])) @ line / (line @ line), 0, 1)
                half = (start + (end - start) * t) / 2
                q = product(np.column_stack([np.cos(half), np.sin(half)[:, None] * np.array(axis)]), q)
        shift = np.array(at[name]) - spin(q, np.array(JOINTS[name])[None])
        d = 0.5 * product(np.column_stack([np.zeros(len(points)), shift]), q)
        first = q if first is None else first
        sign = np.where(np.einsum("ij,ij->i", real if real.any() else first, q) < 0, -1, 1) * w
        real += q * sign[:, None]
        dual += d * sign[:, None]
    size = np.linalg.norm(real, axis=1, keepdims=True)
    real, dual = real / size, dual / size
    shift = 2 * product(dual, real * [1, -1, -1, -1])[:, 1:]
    return spin(real, points) + shift, spin(real, normals)


def spin(q, v):
    v = np.broadcast_to(v, (len(q), 3))
    across = 2 * np.cross(q[:, 1:], v)
    return v + q[:, :1] * across + np.cross(q[:, 1:], across)


# --- the sheets ------------------------------------------------------------------------------------

def mesh_object(name, corners, material, materials):
    """An object from triangle corners (place, normal, uv), welded by place alone so that uv islands hold together."""
    places, index = np.unique(np.round(corners[..., :3].reshape(-1, 3), 6), axis=0, return_inverse=True)
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(places.tolist(), [], index.reshape(-1, 3).tolist())
    mesh.uv_layers.new(name="source").data.foreach_set("uv", corners[..., 6:8].astype(np.float32).ravel())
    for m in materials:
        mesh.materials.append(m)
    mesh.polygons.foreach_set("material_index", material.astype(np.int32))
    mesh.polygons.foreach_set("use_smooth", np.ones(len(material), bool))
    mesh.normals_split_custom_set(corners[..., 3:6].reshape(-1, 3).tolist())
    o = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(o)
    return o


def dull_seam(image):
    """Darkens the white stitches along the balaclava's seam, which show as a bright line at the back and over the nose."""
    width, height = image.size
    pixels = np.empty(width * height * 4, np.float32)
    image.pixels.foreach_get(pixels)
    pixels = pixels.reshape(height, width, 4)
    v, u = np.mgrid[height:0:-1, 0:width] / np.array([height, width]).reshape(2, 1, 1)
    aside = abs(u - 0.5)
    face = (aside < 0.16) & (v < 0.23) & ~((v < 0.045) & (aside > 0.08))
    pixels[..., :3] = np.where(face[..., None], pixels[..., :3], np.minimum(pixels[..., :3], 0.17))
    image.pixels.foreach_set(pixels.ravel())


def source_material(name, colour, normal=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    nodes.clear()
    uv = nodes.new("ShaderNodeUVMap")
    uv.uv_map = "source"
    picture = nodes.new("ShaderNodeTexImage")
    picture.image = bpy.data.images.load(str(colour))
    if name == "head":
        dull_seam(picture.image)
    shader = nodes.new("ShaderNodeBsdfPrincipled")
    shader.inputs["Roughness"].default_value = 0.8
    out = nodes.new("ShaderNodeOutputMaterial")
    links.new(uv.outputs[0], picture.inputs[0])
    links.new(picture.outputs[0], shader.inputs["Base Color"])
    links.new(shader.outputs[0], out.inputs[0])
    if normal:
        bumps = nodes.new("ShaderNodeTexImage")
        bumps.image = bpy.data.images.load(str(normal))
        bumps.image.colorspace_settings.name = "Non-Color"
        relief = nodes.new("ShaderNodeNormalMap")
        relief.uv_map = "source"
        links.new(uv.outputs[0], bumps.inputs[0])
        links.new(bumps.outputs[0], relief.inputs["Color"])
        links.new(relief.outputs[0], shader.inputs["Normal"])
        relief.name = "relief"
    return m


def islands(triangles_uv, places):
    """The uv island of each triangle: the ones that share a corner in place and in the picture."""
    _, corner = np.unique(np.round(np.concatenate([triangles_uv, places], -1).reshape(-1, 5), 5), axis=0, return_inverse=True)
    return connected(corner.reshape(-1, 3))


def connected(corner):
    """A number for each triangle, the same for all that hang together, from the numbers of their corners."""
    label = np.arange(corner.max() + 1)
    while True:
        low = label[corner].min(1)
        new = label.copy()
        np.minimum.at(new, corner.ravel(), np.repeat(low, 3))
        if (new == label).all():
            return label[corner[:, 0]]
        label = new


def importance(name, uv):
    """How many more texels than its size asks for an island gets, by its picture and its middle there (v from the top)."""
    u, v = uv[0], 1 - uv[1]
    if name == "head":
        return 1.7
    if name == "body" and 0.32 < u < 0.68 and v < 0.66:   # the vest, with both patches
        return 1.35
    if name.startswith("awp"):
        return 0.8
    return 1.0


def lay_out(o, names):
    """A sheet of its own for the object: every island at one density times its importance, packed."""
    mesh = o.data
    sheet = mesh.uv_layers.new(name="sheet")
    mesh.uv_layers.active = sheet
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    everything = lambda: (bpy.ops.mesh.select_all(action="SELECT"), bpy.ops.uv.select_all(action="SELECT"))
    bpy.ops.object.mode_set(mode="EDIT")
    everything()
    bpy.ops.uv.average_islands_scale()
    bpy.ops.object.mode_set(mode="OBJECT")
    read = lambda layer: np.array([d.uv for d in mesh.uv_layers[layer].data]).reshape(-1, 3, 2)
    places = np.array([mesh.vertices[l.vertex_index].co for l in mesh.loops]).reshape(-1, 3, 3)
    source, uv = read("source"), read("sheet")
    island = islands(source, places)
    for i in np.unique(island):
        own = island == i
        middle = uv[own].mean((0, 1))
        name = names[mesh.polygons[np.flatnonzero(own)[0]].material_index]
        uv[own] = middle + (uv[own] - middle) * importance(name, source[own].mean((0, 1)))
    mesh.uv_layers["sheet"].data.foreach_set("uv", uv.astype(np.float32).ravel())
    bpy.ops.object.mode_set(mode="EDIT")
    everything()
    bpy.ops.uv.pack_islands(rotate=True, scale=True, margin_method="FRACTION", margin=0.004, shape_method="CONCAVE")
    bpy.ops.object.mode_set(mode="OBJECT")
    uv = read("sheet")
    assert uv.min() >= 0 and uv.max() <= 1
    return uv


def bake(o, m):
    scene = bpy.context.scene
    image = bpy.data.images.new(f"sheet_{m}", SIZE, SIZE, alpha=True, float_buffer=True)
    targets = []
    for material in o.data.materials:
        node = material.node_tree.nodes.new("ShaderNodeTexImage")
        node.image = image
        material.node_tree.nodes.active = node
        targets.append((material, node))
    reliefs = [material.node_tree.nodes["relief"] for material, _ in targets if "relief" in material.node_tree.nodes]
    for name, kind, samples, strength in (("colour", "DIFFUSE", 4, 1), ("relief", "NORMAL", 4, 1), ("plain", "NORMAL", 4, 0), ("ao", "AO", 12, 0)):
        for relief in reliefs:
            relief.inputs["Strength"].default_value = strength
        scene.cycles.samples = samples
        image.pixels.foreach_set(np.zeros(SIZE * SIZE * 4, np.float32))
        more = {"pass_filter": {"COLOR"}} if kind == "DIFFUSE" else {"normal_space": "OBJECT"} if kind == "NORMAL" else {}
        bpy.ops.object.bake(type=kind, margin=0, use_clear=True, **more)
        pixels = np.empty(SIZE * SIZE * 4, np.float32)
        image.pixels.foreach_get(pixels)
        pixels.tofile(WORK / f"{name}_{m}.f32")
    for material, node in targets:
        material.node_tree.nodes.remove(node)


# --- everything ------------------------------------------------------------------------------------

def sheets_of(triangles, weights, material, names):
    """Which of the four sheets each triangle goes on, by what it is and by the bone that moves it most."""
    leading = np.array(BONES)[weights[triangles].sum(1).argmax(1)]
    low = np.isin(leading, [b for b in BONES if any(k in b for k in ("Pelvis", "Thigh", "Calf", "Foot", "Toe"))] + ["Spine"])
    hand = np.array(["Hand" in b or "Finger" in b for b in leading])
    kind = np.array(names)[material]
    return np.where(np.isin(kind, ["head", "helmet"]), HEAD, np.where(hand, HANDS, np.where(low, LEGS, TORSO)))


def menu_bones():
    """The joints the menu's skeleton looks for: name, parent and place."""
    above = Vector((0, -0.01, 0.075))
    bones = [("pelvis", -1, at["Pelvis"]), ("spine_0", 0, at["Spine"]), ("spine_1", 1, at["Spine1"]), ("spine_2", 2, at["Spine2"]),
             ("spine_3", 3, at["Spine2"].lerp(at["Neck"], 0.55)), ("neck_0", 4, at["Neck"]), ("head_0", 5, at["Head"] + turned["Head"] @ above)]
    for side in "LR":
        for parent, chain in ((4, (("clavicle", "Clavicle"), ("arm_upper", "UpperArm"), ("arm_lower", "Forearm"), ("hand", "Hand"))),
                              (0, (("leg_upper", "Thigh"), ("leg_lower", "Calf"), ("ankle", "Foot"), ("ball", "Toe0")))):
            for name, joint in chain:
                bones.append((f"{name}_{side}", parent, at[f"{side} {joint}"]))
                parent = len(bones) - 1
    return bones


points, normals, uvs, weights, triangles, material, names = read_body()
points, normals, uvs, weights, triangles, material = round_outline(points, normals, uvs, weights, triangles, material)
rifle = pose()
posed, posed_normals = skin(points, normals, weights)
bpy.data.objects.remove(body)

sources = [source_material(n, SOURCE / f"m158_{n}_color.tga", SOURCE / f"m158_{n}_normal.tga") for n in names]
sources += [source_material(f"awp_{k}", ASSETS / f"awp_{k}.png") for k in range(3)]
corners = np.concatenate([np.column_stack([posed, posed_normals, uvs])[triangles],
                          np.column_stack([rifle.points, rifle.normals, rifle.vertices[:, 6], 1 - rifle.vertices[:, 7]])[rifle.triangles]])
kinds = np.concatenate([material, rifle.material + len(names)])
sheets = np.concatenate([sheets_of(triangles, weights, material, names), np.full(len(rifle.triangles), HANDS)])
names += [f"awp_{k}" for k in range(3)]
solid = np.linalg.norm(np.cross(corners[:, 1, :3] - corners[:, 0, :3], corners[:, 2, :3] - corners[:, 0, :3]), axis=1) > 1e-10
solid[-len(rifle.triangles):] = True   # pack.py finds the rifle as the last triangles, in the order of awp.vwm
corners, kinds, sheets = corners[solid], kinds[solid], sheets[solid]
print("triangles:", dict(zip(MATERIALS, np.bincount(sheets).tolist())))

if POSE_ONLY:
    mesh_object("officer", corners, kinds, sources)
    np.savez(WORK / "pose.npz", names=BONES, at=np.array([at[b] for b in BONES]))
    bpy.ops.wm.save_as_mainfile(filepath=str(WORK / "pose.blend"))
    sys.exit()

scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.world = bpy.data.worlds.new("world")
scene.world.light_settings.distance = 0.3
parts = [mesh_object(name, corners[sheets == m], kinds[sheets == m], sources) for m, name in enumerate(MATERIALS)]
sheet_uv = [lay_out(o, names) for o in parts]
for m, o in enumerate(parts):
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    bake(o, m)
    print("baked", MATERIALS[m], flush=True)
corner = np.concatenate([np.concatenate([corners[sheets == m][..., :6], uv], -1) for m, uv in enumerate(sheet_uv)])
bones = menu_bones()
np.savez(WORK / "mesh.npz", corner=corner.reshape(-1, 8), material=np.sort(sheets), names=MATERIALS, bone_names=[b[0] for b in bones],
         bone_parents=[b[1] for b in bones], bone_places=np.array([b[2] for b in bones]))
