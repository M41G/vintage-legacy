# Modelling, unwrapping, baking and .vwm writing for guns.py. Runs inside Blender.
# Units are inches: +X along the barrel, +Y up, +Z towards the viewer; the bore is the X axis.
import bpy, bmesh, math, struct
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import tessellate_polygon

# A finish is (material, colour). Material 0 takes the skins and has one flat colour per gun.
PAINT = (0, None)
STEEL, DARK, POLY = (1, (.235, .24, .255)), (1, (.075, .08, .088)), (1, (.105, .11, .118))
BRASS, COPPER, RED = (1, (.46, .32, .12)), (1, (.42, .21, .11)), (1, (.42, .06, .05))
RUBBER, GLASS = (2, (.055, .055, .06)), (2, (.05, .11, .20))

parts = []  # (vertices, faces, finish) of the gun being built


def add(vertices, faces, finish):
    parts.append((vertices, faces, finish))


# ---- outlines -------------------------------------------------------------------------------
def rounded(points):
    """Replaces every (x, y, radius) corner by an arc."""
    out = []
    for i, p in enumerate(points):
        if len(p) == 2 or p[2] <= 0:
            out.append((p[0], p[1]))
            continue
        c = Vector(p[:2])
        a, b = Vector(points[i - 1][:2]) - c, Vector(points[(i + 1) % len(points)][:2]) - c
        la, lb = a.length, b.length
        a, b = a / la, b / lb
        half = math.acos(max(-1, min(1, a.dot(b)))) / 2
        if half > 1.53:
            out.append((p[0], p[1]))
            continue
        reach = min(p[2] / math.tan(half), la * .49, lb * .49)
        radius = reach * math.tan(half)
        centre = c + (a + b).normalized() * (radius / math.sin(half))
        start, end = c + a * reach - centre, c + b * reach - centre
        sweep = start.angle_signed(end)  # clockwise positive
        steps = max(1, round(abs(sweep) / .5))
        begin = math.atan2(start.y, start.x)
        out += [(centre.x + radius * math.cos(begin - sweep * k / steps),
                 centre.y + radius * math.sin(begin - sweep * k / steps)) for k in range(steps + 1)]
    return out


def rect(x0, y0, x1, y1, r=0):
    return [(x0, y0, r), (x1, y0, r), (x1, y1, r), (x0, y1, r)]


def disc(x, y, r, n=12):
    return [(x + r * math.cos(k * math.tau / n), y + r * math.sin(k * math.tau / n)) for k in range(n)]


def offset(path, d):
    out = []
    for i, p in enumerate(path):
        before, after = Vector(path[max(i - 1, 0)][:2]), Vector(path[min(i + 1, len(path) - 1)][:2])
        t = (after - before).normalized()
        out.append((p[0] - t.y * d, p[1] + t.x * d))
    return out


def stroke(path, width, shift=0):
    return offset(path, shift + width / 2) + offset(path, shift - width / 2)[::-1]


def bezier(a, b, c, n=8):
    return [tuple((1 - t) ** 2 * a[k] + 2 * t * (1 - t) * b[k] + t * t * c[k] for k in range(2))
            for t in (i / n for i in range(n + 1))]


# ---- solids ---------------------------------------------------------------------------------
def plate(finish, points, thick, bevel=.05, z=0, holes=()):
    """A side profile given thickness, every edge chamfered, with through holes."""
    curve = bpy.data.curves.new("plate", "CURVE")
    curve.dimensions, curve.fill_mode = "2D", "BOTH"
    curve.extrude, curve.bevel_depth, curve.bevel_resolution, curve.offset = thick / 2 - bevel, bevel, plate.rounding, -bevel
    for loop in (points, *holes):
        loop = rounded(loop)
        spline = curve.splines.new("POLY")
        spline.points.add(len(loop) - 1)
        for point, (x, y) in zip(spline.points, loop):
            point.co = (x, y, 0, 1)
        spline.use_cyclic_u = True
    ob = bpy.data.objects.new("plate", curve)
    mesh = bpy.data.meshes.new_from_object(ob)
    add([(v.co.x, v.co.y, v.co.z + z) for v in mesh.vertices], [tuple(p.vertices) for p in mesh.polygons], finish)
    bpy.data.meshes.remove(mesh)
    bpy.data.objects.remove(ob)
    bpy.data.curves.remove(curve)


def sides(finish, points, thick, z, bevel=.03, holes=()):
    for s in (1, -1):
        plate(finish, points, thick, bevel, s * z, holes)


plate.rounding = 0  # 1 gives every plate a rounder edge, for the guns that are seen close


def skin_rings(rings, finish):
    """Closes a list of equally long rings of points into a solid."""
    n = len(rings[0])
    vertices = [tuple(p) for ring in rings for p in ring]
    faces = [(r * n + k, r * n + (k + 1) % n, (r + 1) * n + (k + 1) % n, (r + 1) * n + k)
             for r in range(len(rings) - 1) for k in range(n)]
    for r in (0, len(rings) - 1):
        vertices.append(tuple(sum((Vector(p) for p in rings[r]), Vector()) / n))
        faces += [(len(vertices) - 1, r * n + k, r * n + (k + 1) % n) for k in range(n)]
    add(vertices, faces, finish)


def lathe(finish, profile, at=(0, 0, 0), axis="x", seg=16, flutes=0):
    """Turns (position, radius[, flute depth]) around an axis through `at`."""
    rings = []
    for p in profile:
        ring = []
        for k in range(seg):
            a = (k + .5) * math.tau / seg
            r = p[1] * (1 - (p[2] if len(p) > 2 and math.cos(a * flutes) < 0 else 0))
            c, s = r * math.cos(a), r * math.sin(a)
            x, y, z = {"x": (p[0], c, s), "y": (s, p[0], c), "z": (c, s, p[0])}[axis]
            ring.append((x + at[0], y + at[1], z + at[2]))
        rings.append(ring)
    skin_rings(rings, finish)


def cyl(finish, a, b, r, at=(0, 0, 0), axis="x", seg=16, c=.04, bore=0, depth=.6):
    profile = [(a, r - c), (a + c, r), (b - c, r), (b, r - c)]
    if bore:
        profile += [(b, bore), (b - depth, bore * .95)]
    lathe(finish, profile, at, axis, seg)


def screw(x, y, z, r=.13, finish=STEEL):
    """A socket head on both sides of the gun."""
    for s in (1, -1):
        lathe(finish, [(s * (z - .1), r), (s * (z + .03), r), (s * (z + .06), r * .8), (s * (z + .06), r * .5),
                       (s * z, r * .45)], (x, y, 0), "z", 10)


def loft(finish, sections, power=2.6, seg=16, cap=.12):
    """Sections (x, y, half height, half depth[, z]) skinned along their own path."""
    middle = [Vector((s[0], s[1])) for s in sections]
    rings = []
    for i, s in enumerate(sections):
        t = (middle[min(i + 1, len(middle) - 1)] - middle[max(i - 1, 0)]).normalized()
        ends = [(0, 1)]
        if cap and i == 0:
            ends = [(-cap, .82), (0, 1)]
        elif cap and i == len(sections) - 1:
            ends = [(0, 1), (cap, .82)]
        for shift, scale in ends:
            c, ring = middle[i] + t * shift, []
            for k in range(seg):
                a = (k + .5) * math.tau / seg
                u, w = (math.copysign(abs(f(a)) ** (2 / power), f(a)) * scale for f in (math.cos, math.sin))
                ring.append((c.x - t.y * u * s[2], c.y + t.x * u * s[2], w * s[3] + (s[4] if len(s) > 4 else 0)))
            rings.append(ring)
    skin_rings(rings, finish)


def tube(finish, path, radii, seg=10):
    """A round bar along a 3D path."""
    path = [Vector(p) for p in path]
    rings = []
    for i, p in enumerate(path):
        t = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).normalized()
        q = t.to_track_quat("Z", "Y")
        r = radii[i] if isinstance(radii, (list, tuple)) else radii
        rings.append([p + q @ Vector((r * math.cos(k * math.tau / seg), r * math.sin(k * math.tau / seg), 0))
                      for k in range(seg)])
    skin_rings(rings, finish)


# ---- shared gun furniture -------------------------------------------------------------------
def rail(x0, x1, y, finish=DARK, width=.82):
    plate(finish, rect(x0, y - .12, x1, y + .09), width * .8, .03)
    count = round((x1 - x0) / .394)
    pitch, outline = (x1 - x0) / count, [(x0, y + .06)]
    for k in range(count):
        a = x0 + k * pitch
        outline += [(a + pitch * .02, y + .24), (a + pitch * .56, y + .24), (a + pitch * .58, y + .15),
                    (a + pitch * .98, y + .15)]
    plate(finish, outline + [(x1, y + .06)], width, .02)


def trigger_group(x, y, length=2.9, drop=1.15, guard=PAINT, thick=.5):
    """The guard hangs from y between x and x + length; the trigger curves forward."""
    path = rounded([(x, y + .15), (x + .15, y - drop, .35), (x + length - .35, y - drop, .45), (x + length, y + .15)])
    plate(guard, stroke(path, .17), thick, .04)
    plate(STEEL, stroke(bezier((x + 1.25, y + .15), (x + 1.2, y - .5), (x + 1.6, y - .85), 5), .2), .28, .05)


def grip(x, y, length=3.7, rake=1.35, finish=POLY, half=.88, depth=.56, ribs=7):
    """A pistol grip whose top centre is at (x, y), swept back by `rake`."""
    shape = [(0, 1.12, .92), (.14, .98, .96), (.3, .93, 1), (.5, 1, 1.03), (.7, .95, 1), (.88, .98, 1), (1, 1.05, 1)]
    loft(finish, [(x - rake * t, y - length * t, half * a, depth * b) for t, a, b in shape], 2.9, 18)
    for k in range(ribs):
        t = .24 + .56 * k / max(ribs - 1, 1)
        cx, cy = x - rake * t, y - length * t
        sides(finish, stroke([(cx - half * .6, cy + .2), (cx + half * .55, cy - .02)], .11), .12, depth * .97, .025)


def curved_magazine(finish, a, b, c, width, thick, ribs=(-.28, 0, .28)):
    path = bezier(a, b, c, 9)
    plate(finish, stroke(path, width), thick, .1)
    for r in ribs:
        sides(finish, stroke(path[2:-1], width * .1, width * r), .12, thick / 2, .03)
    end, before = Vector(path[-1]), Vector(path[-2])
    t = (end - before).normalized() * .22
    plate(DARK, stroke([tuple(end - t), tuple(end + t)], width + .24), thick + .18, .07)


def iron_sight(x, y, finish=DARK, height=1.0):
    plate(finish, [(x - .5, y), (x + .5, y), (x + .38, y + .32, .05), (x + .17, y + height, .08),
                   (x - .17, y + height, .08), (x - .3, y + .32, .05)], .75, .04)
    sides(finish, [(x - .24, y + height * .6), (x + .24, y + height * .6), (x + .18, y + height + .3, .1),
                   (x - .18, y + height + .3, .1)], .11, .31, .03)
    screw(x, y + .24, .37, .1)


def scope(x0, x1, y, tube_r=.6, front_r=1.0, rear_r=.82, mounts=(), base=1.0, bell=3.0):
    """A telescopic sight; `base` is the height of the rail its rings stand on."""
    f, r = x1 - bell, x0 + 2.2
    lathe(DARK, [(x0 + .3, rear_r - .1), (x0, rear_r - .08), (x0, rear_r), (x0 + .15, rear_r + .05), (x0 + .9, rear_r + .05),
                 (x0 + .95, rear_r - .02), (x0 + 1.4, rear_r - .02), (r, tube_r), (f, tube_r), (f + bell * .45, front_r - .02),
                 (x1 - .9, front_r), (x1 - .85, front_r + .05), (x1 - .05, front_r + .05), (x1, front_r), (x1, front_r - .1),
                 (x1 - .4, front_r - .12)], (0, y, 0), seg=28)
    lathe(GLASS, [(x1 - .42, front_r - .1), (x1 - .34, front_r * .6), (x1 - .3, front_r * .3)], (0, y, 0), seg=28)
    lathe(GLASS, [(x0 + .32, rear_r - .1), (x0 + .24, rear_r * .6), (x0 + .2, rear_r * .3)], (0, y, 0), seg=28)
    lathe(DARK, [(r + .05, tube_r), (r + .05, tube_r + .13, .1), (r + .75, tube_r + .13, .1), (r + .75, tube_r)],
          (0, y, 0), seg=32, flutes=8)
    m = (r + f) / 2 + .15
    plate(DARK, rect(m - .62, y - tube_r * .9, m + .62, y + tube_r * .9, .25), tube_r * 2.2, .16)
    for axis in ("y", "z"):
        side = 1 if axis == "y" else -1
        lathe(DARK, [(side * tube_r * .9, .42), (side * (tube_r + .22), .42), (side * (tube_r + .24), .38),
                     (side * (tube_r + .28), .46, .1), (side * (tube_r + .72), .46, .1), (side * (tube_r + .78), .38)],
              (m, y, 0), axis, 24, 6)
    for x in mounts:
        cyl(POLY, x - .38, x + .38, tube_r + .13, (0, y, 0), seg=24, c=.05)
        plate(POLY, [(x - .38, y - tube_r * .6), (x + .38, y - tube_r * .6), (x + .5, base + .05, .06),
                     (x - .5, base + .05, .06)], .85, .06)
        for s in (.2, -.2):
            screw(x + s, y + .02, tube_r + .1, .09)
        screw(x, base + .24, .44, .16)


def red_dot(x, y):
    plate(DARK, [(x - 1, y), (x + 1, y), (x + .95, y + .45, .1), (x - .95, y + .45, .1)], 1.05, .07)
    ring = rounded([(-.58, 0), (-.62, 1.15, .28), (.62, 1.15, .28), (.58, 0)])
    hole = rounded([(-.45, .1), (-.47, 1.0, .2), (.47, 1.0, .2), (.45, .1)])
    vertices, n = [], len(ring)
    for px, scale in ((x + .1, ring), (x + .85, ring), (x + .85, hole), (x + .1, hole)):
        vertices += [(px, y + .42 + v, u) for u, v in rounded(scale)]
    if len(hole) == n:
        add(vertices, [(r * n + k, r * n + (k + 1) % n, ((r + 1) % 4) * n + (k + 1) % n, ((r + 1) % 4) * n + k)
                       for r in range(4) for k in range(n)], DARK)
    add([(x + .5, y + .45 + v, u) for u, v in hole], [tuple(range(n))], GLASS)
    screw(x - .5, y + .22, .52, .13)


def bipod(x, y, length=6.5, spread=2.0, lean=1.6):
    plate(DARK, rect(x - .55, y - .55, x + .55, y + .2, .1), 1.3, .08)
    for s in (1, -1):
        top, foot = Vector((x, y - .35, s * .6)), Vector((x + lean, y - length, s * spread))
        at = lambda t: tuple(top.lerp(foot, t))
        tube(DARK, [at(0), at(.55)], .25, 12)
        tube(STEEL, [at(.5), at(.95)], .16, 10)
        tube(DARK, [at(.52), at(.6)], .3, 12)
        tube(RUBBER, [at(.92), at(.94), at(1), at(1.02)], [.2, .3, .3, .2], 12)


# ---- finishing: hidden faces, normals, unwrap, bake, export -----------------------------------
def build_object():
    """One object per material, joined later; colours go in a vertex attribute for the bake."""
    vertices, faces, finishes = [], [], []
    for v, f, finish in parts:
        base = len(vertices)
        vertices += v
        faces += [tuple(base + i for i in face) for face in f]
        finishes += [finish] * len(f)
    mesh = bpy.data.meshes.new("gun")
    mesh.from_pydata(vertices, [], faces)
    mesh.polygons.foreach_set("material_index", [f[0] for f in finishes])
    colour = mesh.attributes.new("tint", "FLOAT_COLOR", "FACE")
    colour.data.foreach_set("color", [c for f in finishes for c in (*(f[1] or build_object.paint), 1)])
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.faces.ensure_lookup_table()
    # plates come out of the curve with split vertices; weld inside each part only
    start = 0
    bm.verts.ensure_lookup_table()
    groups = []
    for v, _, _ in parts:
        groups.append(bm.verts[start:start + len(v)])
        start += len(v)
    for group in groups:
        bmesh.ops.remove_doubles(bm, verts=group, dist=.0008)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.dissolve_degenerate(bm, dist=.0005, edges=bm.edges)
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    drop_hidden(bm)
    bm.to_mesh(mesh)
    bm.free()
    ob = bpy.data.objects.new("gun", mesh)
    bpy.context.collection.objects.link(ob)
    return ob


def drop_hidden(bm):
    """Deletes faces no ray leaves the gun from: they only waste texture and triangles."""
    tree = BVHTree.FromBMesh(bm)
    n = 72
    sphere = [Vector((math.cos(k * 2.39996) * math.sqrt(1 - h * h), math.sin(k * 2.39996) * math.sqrt(1 - h * h), h))
              for k in range(n) for h in [1 - (2 * k + 1) / n]]
    doomed = []
    for f in bm.faces:
        if f.calc_area() < 1e-7:
            doomed.append(f)
            continue
        c, normal = f.calc_center_median(), f.normal
        points = [c] + [v.co.lerp(c, w) for v in f.verts for w in (.1, .5)]
        if not any(tree.ray_cast(p + normal * .004, d)[0] is None for p in points for d in sphere if d.dot(normal) > .05):
            doomed.append(f)
    bmesh.ops.delete(bm, geom=doomed, context="FACES")


def unwrap(ob, margin):
    """Straight projections from the side, the top and the ends, so U follows the gun everywhere."""
    mesh = ob.data
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.faces.ensure_lookup_table()
    side = {}
    for f in bm.faces:
        x, y, z = (abs(c) for c in f.normal)
        side[f] = 2 if z > .55 else (1 if y >= x else 0)
    axis_sign = lambda f: (side[f], f.normal[side[f]] > 0)
    for _ in range(4):  # give stray faces to the projection around them
        for f in bm.faces:
            votes = {}
            for e in f.edges:
                for g in e.link_faces:
                    if g is not f:
                        votes[axis_sign(g)] = votes.get(axis_sign(g), 0) + e.calc_length()
            if votes:
                best = max(votes, key=votes.get)
                facing = f.normal[best[0]] * (1 if best[1] else -1)
                if best != axis_sign(f) and facing > .4 and votes[best] > .5 * sum(votes.values()):
                    side[f] = best[0]
    layer = bm.loops.layers.uv.new("uv")
    for f in bm.faces:
        s, positive = axis_sign(f)
        for loop in f.loops:
            x, y, z = loop.vert.co
            u, v = ((z, y), (x, z), (x, y))[s]
            loop[layer].uv = (u + 100 * s, v + (300 if positive else 0))
    bm.to_mesh(mesh)
    bm.free()
    bpy.ops.object.select_all(action="DESELECT")
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.select_all(action="SELECT")
    bpy.ops.uv.pack_islands(rotate=False, scale=True, margin_method="FRACTION", margin=margin, shape_method="CONCAVE")
    bpy.ops.object.mode_set(mode="OBJECT")


def bake_material(image):
    m = bpy.data.materials.new(image.name)
    m.use_nodes = True
    nodes, link = m.node_tree.nodes, m.node_tree.links.new
    nodes.clear()
    new = lambda kind, **settings: [setattr(n, k, v) or n for n in [nodes.new(kind)] for k, v in settings.items()][-1] \
        if settings else nodes.new(kind)
    tint = new("ShaderNodeAttribute", attribute_name="tint")
    occlusion = new("ShaderNodeAmbientOcclusion", samples=16)
    occlusion.inputs["Distance"].default_value = 1.6
    shade = new("ShaderNodeMapRange")
    shade.inputs["From Min"].default_value, shade.inputs["From Max"].default_value = .1, .95
    shade.inputs["To Min"].default_value = .22
    link(occlusion.outputs["AO"], shade.inputs["Value"])
    # worn edges: where a rounded normal leaves the flat one
    bevel, flat = new("ShaderNodeBevel", samples=8), new("ShaderNodeNewGeometry")
    bevel.inputs["Radius"].default_value = .05
    turn = new("ShaderNodeVectorMath", operation="DOT_PRODUCT")
    link(bevel.outputs["Normal"], turn.inputs[0])
    link(flat.outputs["Normal"], turn.inputs[1])
    edge = new("ShaderNodeMapRange")
    for name, value in (("From Min", .985), ("From Max", .85), ("To Min", 1), ("To Max", 1.45)):
        edge.inputs[name].default_value = value
    link(turn.outputs["Value"], edge.inputs["Value"])
    both = new("ShaderNodeMath", operation="MULTIPLY")
    link(shade.outputs[0], both.inputs[0])
    link(edge.outputs[0], both.inputs[1])
    lit = new("ShaderNodeVectorMath", operation="SCALE")
    link(tint.outputs["Color"], lit.inputs[0])
    link(both.outputs[0], lit.inputs["Scale"])
    glow, out = new("ShaderNodeEmission"), new("ShaderNodeOutputMaterial")
    link(lit.outputs["Vector"], glow.inputs["Color"])
    link(glow.outputs[0], out.inputs["Surface"])
    target = new("ShaderNodeTexImage", image=image)
    nodes.active = target
    return m


def export(name, folder, paint, sizes=(512, 256, 64), material_names=None, samples=128, prepare=None):
    build_object.paint = paint
    ob = build_object()
    parts.clear()
    if prepare:
        prepare(ob)
    mesh = ob.data
    for p in mesh.polygons:
        p.use_smooth = True
    mesh.set_sharp_from_angle(angle=math.radians(50))
    ob.modifiers.new("n", "WEIGHTED_NORMAL").keep_sharp = True
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    bpy.ops.object.modifier_apply(modifier="n")

    used = sorted({p.material_index for p in mesh.polygons})
    assert used == list(range(len(used))), used
    images = []
    for m in used:
        image = bpy.data.images.new(f"{name}_{m}", sizes[m], sizes[m], alpha=False)
        image.colorspace_settings.name = "Non-Color"
        images.append(image)
        mesh.materials.append(bake_material(image))
    pieces = []
    for m in used:  # one piece per material: each has a UV square of its own
        piece = ob.copy()
        piece.data = mesh.copy()
        bpy.context.collection.objects.link(piece)
        normals = [tuple(n.vector) for n in piece.data.corner_normals]
        keep = [i for p in piece.data.polygons if p.material_index == m for i in p.loop_indices]
        stored = piece.data.attributes.new("normal_kept", "FLOAT_VECTOR", "CORNER")
        stored.data.foreach_set("vector", [c for n in normals for c in n])
        bm = bmesh.new()
        bm.from_mesh(piece.data)
        bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.material_index != m], context="FACES")
        bm.to_mesh(piece.data)
        bm.free()
        assert len(piece.data.loops) == len(keep)
        unwrap(piece, 2.5 / sizes[m])
        pieces.append(piece)
    bpy.data.objects.remove(ob)

    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples, scene.cycles.device = samples, "CPU"
    scene.render.bake.margin = 3
    for piece in pieces:  # the others stay in the scene: they shade this one
        bpy.ops.object.select_all(action="DESELECT")
        piece.select_set(True)
        bpy.context.view_layer.objects.active = piece
        bpy.ops.object.bake(type="EMIT", use_clear=False)

    vertices, seen, indices, materials = [], {}, [], []
    for m, piece in zip(used, pieces):
        data = piece.data
        uv, normal = data.uv_layers[0].data, data.attributes["normal_kept"].data
        for p in data.polygons:
            assert len(p.loop_indices) == 3
            for i in p.loop_indices:
                v = data.vertices[data.loops[i].vertex_index].co
                n = normal[i].vector.normalized()
                key = (*(round(c, 4) for c in v), *(round(c, 3) for c in n), round(uv[i].uv.x, 5),
                       round(1 - uv[i].uv.y, 5), m)
                if key not in seen:
                    seen[key] = len(vertices)
                    vertices.append(key[:8])
                indices.append(seen[key])
            materials.append(m)
    names = (material_names or [f"{name}_paint", f"{name}_sight_metal", f"{name}_glass"])[:len(used)]
    with open(f"{folder}/{name}.vwm", "wb") as f:
        f.write(b"VWM1" + struct.pack("<4I", len(vertices), len(indices), len(used), 0))
        f.write(np.array(vertices, "<f4").tobytes() + np.array(indices, "<u4").tobytes())
        f.write(np.array(materials, "<u2").tobytes() + b"\0" * (len(materials) % 2 * 2))
        for material in names:
            f.write(material.encode().ljust(32, b"\0"))
    for m, image in enumerate(images):
        pixels = np.array(image.pixels[:]).reshape(-1, 4)
        bright = np.maximum(pixels[:, :3].max(1, keepdims=True), 1e-6)
        pixels[:, :3] *= np.round(bright * 64) / 64 / bright  # coarser steps of brightness: PNG cannot pack sampling noise
        image.pixels[:] = pixels.ravel()
        image.filepath_raw, image.file_format = f"{folder}/{name}_{m}.png", "PNG"
        image.save()
    print(f"VWM {name}: {len(vertices)} vertices, {len(materials)} triangles, per material",
          [materials.count(m) for m in used], flush=True)
