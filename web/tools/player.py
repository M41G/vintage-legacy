"""Builds web/assets/player.vwm and its textures from the owner's own Mob rifleman (hvh-arena).

python player.py build --arena <hvh-arena> --blender <blender.exe> --godot <godot console exe> --work <empty folder>
python player.py check --work <folder>     reads the asset back, checks it and draws it as the menu does
Needs Python with numpy and Pillow, Blender 5.2 and Godot 4.7.
"""
import argparse
import re
import shutil
import struct
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
ASSETS = HERE.parent / "assets"
BAKED, SIZE = 2048, 512
RANGE = 256.0
# The preview lights a texture 1.2 to 2.25 times brighter than it is stored (shade() in player_model.cpp).
UNLIT = 0.52
POLYMER, STEEL, BLACK = -2, -3, -4

# The game's joints on the character's own rig (rig_mob.json): x forward, y up, z to his right.
LEGS = {"R": [(-0.5, 38.4, 4.5), (1.4, 21, 5.3), (-3.2, 3.4, 6)], "L": [(0.5, 38.4, -4.5), (4.2, 21, -5.3), (2, 3.4, -6)]}
ARMS = {"R": [(0.42, 59, 7.54), (3.91, 49.66, 11.14), (11.2, 53.21, 3.56)], "L": [(3.54, 59, -7.13), (10.45, 51.27, -9.34), (19.22, 49.66, -2.73)]}
SPINE = [("pelvis", (0, 38.4, 0)), ("spine_0", (0, 42.5, 0)), ("spine_1", (0.2, 47, 0)), ("spine_2", (0.7, 52, 0)),
         ("spine_3", (1.3, 57, 0)), ("neck_0", (2, 62, 0)), ("head_0", (2.84, 68.98, 0))]


def skeleton():
    bones = []
    index = lambda name: next(i for i, b in enumerate(bones) if b[0] == name)
    for i, (name, at) in enumerate(SPINE):
        bones.append((name, i - 1, at))
    for side in "LR":
        shoulder, sign = ARMS[side][0], 1 if side == "R" else -1
        chain = [("clavicle", (1.6, 59.6, 1.6 * sign)), *zip(("arm_upper", "arm_lower", "hand"), ARMS[side])]
        hip, knee, ankle = LEGS[side]
        for start, links in (("spine_3", chain), ("pelvis", [("leg_upper", hip), ("leg_lower", knee), ("ankle", ankle), ("ball", (ankle[0] + 5.2, 1, ankle[2]))])):
            parent = index(start)
            for name, at in links:
                bones.append((f"{name}_{side}", parent, at))
                parent = len(bones) - 1
    return [(name, parent, (-z, y, x)) for name, parent, (x, y, z) in bones]


# --- build ----------------------------------------------------------------------------------------

def shader_project(arena, work):
    """The character's shader as a canvas shader that reads each input from a baked map."""
    models, project = arena / "client/models/rifleman", work / "shade"
    shutil.rmtree(project, ignore_errors=True)
    (project / "textures").mkdir(parents=True)
    for texture in (models / "textures").glob("*.*"):
        if texture.suffix in (".jpg", ".png") and texture.stem != "face":
            shutil.copy(texture, project / "textures")
    shutil.copy(models / "palette_mob.gdshaderinc", project)
    detail = (models / "rifleman_detail.gdshaderinc").read_text("utf-8")
    detail = re.sub(r"^varying .*$", "", detail, flags=re.M)
    # The face map is the owner's own photographed face, which stays out of the public asset: plain skin instead.
    detail, swapped = re.subn(r"vec3 fm = faceMap\(p\);", "vec3 fm = SKIN;", detail)
    assert swapped == 1
    inputs = {"vRegion": "MAP(0).x", "vLimb": "MAP(0).y", "vLimbPlace": "MAP(1).xy", "vTexUv": "vec2(MAP(1).z, MAP(3).y)",
              "vDetail": "vec4(MAP(2), MAP(3).x)", "vRest": "MAP(4)", "vRestNormal": "MAP(5)"}
    head = "shader_type canvas_item;\nrender_mode unshaded, blend_disabled;\nvarying vec2 vPix;\n"
    head += "".join(f"uniform sampler2D map{k} : filter_nearest;\n" for k in range(7))
    head += f"#define MAP(k) ((texelFetch(map##k, ivec2(vPix), 0).rgb - 0.5) * {RANGE})\n"
    head += "".join(f"#define {name} ({value})\n" for name, value in inputs.items())
    (project / "detail.gdshaderinc").write_text(detail, "utf-8")
    for kind, define in (("body", ""), ("gear", "#define GEAR\n")):
        (project / f"{kind}.gdshader").write_text(head + "#define MOB\n" + define + f"""
#include "palette_mob.gdshaderinc"
#include "detail.gdshaderinc"
void vertex() {{ vPix = UV * {BAKED}.0; }}
void fragment() {{
  SurfaceState state;
  COLOR = vec4(surfaceDetail(MAP(6), state), 1.0);
}}
""", "utf-8")
    (project / "project.godot").write_text('config_version=5\n[application]\nconfig/name="shade"\n[display]\nwindow/size/viewport_width=64\nwindow/size/viewport_height=64\n'
                                           'window/size/initial_position_type=0\nwindow/size/initial_position=Vector2i(-4000, -4000)\nwindow/size/no_focus=true\n', "utf-8")
    return project


def noise(p, seed):
    """Smooth value noise at points p (n x 3), 0 to 1."""
    lattice = np.random.default_rng(seed).random((32, 32, 32), np.float32)
    whole = np.floor(p).astype(int)
    t = p - whole
    t = t * t * (3 - 2 * t)
    total = 0
    for corner in np.ndindex(2, 2, 2):
        weight = np.prod(np.where(corner, t, 1 - t), axis=1)
        total = total + weight * lattice[tuple(((whole + corner) % 32).T)]
    return total


def rifle_colour(kind, edge, p):
    """Green stock, blued steel and black fittings, by the place on the rifle (inches along, up, right)."""
    colour = np.empty((len(p), 3), np.float32)
    wear = noise(p * 2.2, 4)
    green = np.array([0.245, 0.285, 0.185]) * (0.86 + 0.18 * noise(p * 1.7, 7) + 0.1 * noise(p * 14, 3))[:, None]
    green += (edge * wear * 0.07)[:, None]
    steel = np.array([0.155, 0.157, 0.163]) * (0.8 + 0.4 * noise(p * 1.3, 5))[:, None]
    steel += np.clip(edge - 0.35 + 0.5 * wear - 0.35, 0, 1)[:, None] * [0.34, 0.34, 0.35]
    steel += (np.clip(noise(p * [9, 3, 9], 6) - 0.78, 0, 1) * 0.5)[:, None]
    black = np.array([0.095, 0.097, 0.102]) * (0.85 + 0.3 * noise(p * 3, 2))[:, None] + (edge * wear * 0.09)[:, None]
    for code, value in ((POLYMER, green), (STEEL, steel), (BLACK, black)):
        colour[kind == code] = value[kind == code]
    return colour


def shrink(image, weight):
    """Averages the covered texels of each block; also returns how much of it was covered."""
    n = len(image) // SIZE
    blocks = lambda a: a.reshape(SIZE, n, SIZE, n, -1).mean(axis=(1, 3))
    cover = blocks(weight[..., None])
    return blocks(image * weight[..., None]) / np.maximum(cover, 1e-6), cover[..., 0]


def bleed(image, covered):
    """Carries the border colours out over the empty texture, so filtering never meets the gap."""
    image, covered = image.copy(), covered.copy()
    while not covered.all():
        total, count = np.zeros_like(image), np.zeros(covered.shape)
        for axis, step in ((0, 1), (0, -1), (1, 1), (1, -1)):
            near = np.roll(covered, step, axis)
            total += np.roll(image, step, axis) * near[..., None]
            count += near
        new = ~covered & (count > 0)
        image[new] = total[new] / count[new][:, None]
        covered |= new
    return image


def textures(work):
    read = lambda path: np.fromfile(path, np.float32).reshape(BAKED, BAKED, 3)
    for m in range(4):
        maps = [(read(work / f"bake_{m}_{k}.f32") - 0.5) * RANGE for k in (0, 4, 6)]
        code, place, plain = maps
        covered = code[..., 0] > -100
        shaded = {kind: np.asarray(Image.open(work / f"shade_{m}_{kind}.png").convert("RGB")) / 255.0 for kind in ("body", "gear")}
        colour = np.where(code[..., 2:] > 0.5, shaded["gear"], shaded["body"])
        colour = np.where(code[..., :1] < -0.5, plain, colour)
        kind = np.round(code[..., 0]).astype(int)
        gun = covered & (kind <= POLYMER)
        if gun.any():
            colour[gun] = rifle_colour(kind[gun], code[gun][:, 1], place[gun])
        ao = read(work / f"ao_{m}.f32")[..., :1]
        colour = colour * (0.42 + 0.58 * np.clip(ao, 0, 1) ** 0.8)
        small, cover = shrink(np.clip(colour, 0, 1), covered.astype(np.float32))
        small = bleed(small, cover > 0.05) * UNLIT
        Image.fromarray((np.clip(small[::-1], 0, 1) * 255 + 0.5).astype(np.uint8)).save(ASSETS / f"player_{m}.png", optimize=True)


def write_mesh(work):
    data = np.load(work / "mesh.npz")
    c = data["corner"].astype(np.float32)
    # Blender: x forward, y to his left, z up. The menu: x to his left, y up, z forward; v runs down.
    c = np.column_stack([c[:, 1], c[:, 2], c[:, 0], c[:, 4], c[:, 5], c[:, 3], c[:, 6], 1 - c[:, 7]])
    c[:, 1] -= c[:, 1].min()
    c[:, 3:6] = np.round(c[:, 3:6], 3)
    order = np.argsort(data["material"], kind="stable")
    vertices, index = np.unique(np.round(c, 5), axis=0, return_inverse=True)
    index = index.reshape(-1)[data["loops"][order]]
    material = data["material"][order].astype("<u2")
    names, bones = list(data["names"]), skeleton()
    with open(ASSETS / "player.vwm", "wb") as f:
        f.write(b"VWM1" + struct.pack("<4I", len(vertices), index.size, len(names), len(bones)))
        f.write(vertices.astype("<f4").tobytes() + index.astype("<u4").tobytes())
        f.write(material.tobytes() + bytes(-material.nbytes % 4))
        f.write(b"".join(name.encode().ljust(32, b"\0") for name in names))
        for name, parent, at in bones:
            f.write(name.encode().ljust(32, b"\0") + struct.pack("<i3f", parent, *at))


def build(a):
    a.work.mkdir(parents=True, exist_ok=True)
    source = a.arena / "client/models/rifleman/rifleman_mob.glb"
    if not a.pack_only:
        subprocess.run([a.blender, "-b", "--python-exit-code", "1", "--python", HERE / "player_model.py", "--", source, a.work], check=True)
    project = shader_project(a.arena, a.work)
    subprocess.run([a.godot, "--audio-driver", "Dummy", "--path", project, "--script", HERE / "player_shade.gd", "--", a.work.resolve()], check=True)
    ASSETS.mkdir(exist_ok=True)
    write_mesh(a.work)
    textures(a.work)


# --- check ----------------------------------------------------------------------------------------

def load(path):
    raw = path.read_bytes()
    assert raw[:4] == b"VWM1"
    nv, ni, nm, nb = struct.unpack_from("<4I", raw, 4)
    at = 20
    def take(kind, count):
        nonlocal at
        a = np.frombuffer(raw, kind, count, at)
        at += a.nbytes
        return a
    vertices = take("<f4", nv * 8).reshape(-1, 8)
    index = take("<u4", ni).reshape(-1, 3)
    material = take("<u2", ni // 3)
    at += -at % 4
    text = lambda b: bytes(b).rstrip(b"\0").decode()
    names = [text(take("u1", 32)) for _ in range(nm)]
    bones = [(text(take("u1", 32)), int(take("<i4", 1)[0]), take("<f4", 3)) for _ in range(nb)]
    assert at == len(raw), "bytes left over"
    return vertices, index, material, names, bones


def draw(model, pictures, yaw, height, bones_too=False):
    """The preview's own picture: rasterize() and shade() of player_model.cpp, two samples a pixel."""
    vertices, index, material, _, bones = model
    c, s = np.cos(np.radians(yaw)), np.sin(np.radians(yaw))
    n, width = height * 2, int(height * 0.7) * 2
    scale = n * 0.94 / np.ptp(vertices[:, 1])
    def project(p):
        return np.column_stack([width / 2 + (p[:, 0] * c + p[:, 2] * s) * scale, n * 0.97 - p[:, 1] * scale, p[:, 2] * c - p[:, 0] * s])
    screen = project(vertices)
    depth, image = np.full((n, width), -1e30), np.full((n, width, 3), 0.11)
    key, fill = np.array([-0.4008, 0.6012, 0.6913]), np.array([0.6191, -0.0999, 0.7789])
    for triangle, m in zip(index, material):
        a, b, d = screen[triangle]
        area = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0])
        x0, x1 = max(0, int(min(a[0], b[0], d[0]))), min(width - 1, int(max(a[0], b[0], d[0])) + 1)
        y0, y1 = max(0, int(min(a[1], b[1], d[1]))), min(n - 1, int(max(a[1], b[1], d[1])) + 1)
        if abs(area) < 1e-6 or x1 < x0 or y1 < y0:
            continue
        x, y = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        w0 = ((b[0] - x) * (d[1] - y) - (b[1] - y) * (d[0] - x)) / area
        w1 = ((d[0] - x) * (a[1] - y) - (d[1] - y) * (a[0] - x)) / area
        w2 = 1 - w0 - w1
        z = w0 * a[2] + w1 * b[2] + w2 * d[2]
        window = depth[y0:y1 + 1, x0:x1 + 1]
        hit = (w0 >= 0) & (w1 >= 0) & (w2 >= 0) & (z > window)
        if not hit.any():
            continue
        window[hit] = z[hit]
        v = np.column_stack([w0[hit], w1[hit], w2[hit]]) @ vertices[triangle]
        normal = np.column_stack([v[:, 3] * c + v[:, 5] * s, v[:, 4], v[:, 5] * c - v[:, 3] * s])
        normal /= np.maximum(np.linalg.norm(normal, axis=1), 1e-6)[:, None]
        light = np.minimum(1, 0.3 + 0.62 * np.maximum(0, normal @ key) + 0.3 * np.maximum(0, normal @ fill))
        if pictures:
            t = pictures[m]
            q = np.floor(v[:, 6:8] % 1 * SIZE).astype(int)
            base = t[q[:, 1], q[:, 0]]
        else:
            base = 0.36
        image[y0:y1 + 1, x0:x1 + 1][hit] = np.clip(base * (0.75 + 1.5 * light)[:, None], 0, 1)
    out = Image.fromarray((image.reshape(height, 2, width // 2, 2, 3).mean(axis=(1, 3)) * 255).astype(np.uint8))
    if bones_too:
        from PIL import ImageDraw
        pen, at = ImageDraw.Draw(out), project(np.array([b[2] for b in bones])) / 2
        for i, (_, parent, _) in enumerate(bones):
            if parent >= 0:
                pen.line([tuple(at[parent][:2]), tuple(at[i][:2])], (90, 255, 140), 2)
    return out


def check(a):
    model = load(ASSETS / "player.vwm")
    vertices, index, material, names, bones = model
    needed = {"head_0", "neck_0", "pelvis", *(f"spine_{i}" for i in range(4)),
              *(f"{b}_{s}" for s in "LR" for b in ("clavicle", "arm_upper", "arm_lower", "hand", "leg_upper", "leg_lower", "ankle", "ball"))}
    assert needed == {b[0] for b in bones} and all(b[1] < i for i, b in enumerate(bones))
    assert np.isfinite(vertices).all() and index.max() < len(vertices) and material.max() < len(names)
    assert np.allclose(np.linalg.norm(vertices[:, 3:6], axis=1), 1, atol=0.01)
    assert abs(vertices[:, 1].min()) < 1e-3 and vertices[:, 6:8].min() >= 0 and vertices[:, 6:8].max() <= 1
    p = vertices[index][:, :, :3]
    face = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
    outward = (np.einsum("ij,ij->i", face, vertices[index][:, :, 3:6].sum(axis=1)) > 0).mean()
    assert outward > 0.97, f"winding against the normals: {outward}"
    pictures = [np.asarray(Image.open(ASSETS / f"player_{m}.png")) / 255.0 for m in range(len(names))]
    assert all(t.shape == (SIZE, SIZE, 3) for t in pictures)
    print(f"{len(index)} triangles, {len(vertices)} vertices, {len(bones)} bones, {outward:.1%} wound outward,",
          "per material", dict(zip(names, np.bincount(material).tolist())), "bounds", vertices[:, :3].min(0), vertices[:, :3].max(0))
    for name, views in (("textured", [(y, pictures, False) for y in (0, -40, 90, 180)]), ("shape", [(0, None, False), (-40, None, False), (180, None, False), (0, pictures, True)])):
        sheets = [draw(model, t, yaw, 760, b) for yaw, t, b in views]
        sheet = Image.new("RGB", (sum(i.width for i in sheets), 760))
        for k, i in enumerate(sheets):
            sheet.paste(i, (k * i.width, 0))
        sheet.save(a.work / f"{name}.png")
    draw(model, pictures, -20, 2200).crop((300, 0, 1100, 1000)).save(a.work / "close.png")


parser = argparse.ArgumentParser()
parser.add_argument("job", choices=["build", "check"])
parser.add_argument("--work", type=Path, required=True)
for name in ("--arena", "--blender", "--godot"):
    parser.add_argument(name, type=Path)
parser.add_argument("--pack-only", action="store_true", help="keep the last bake, redo colour and files")
a = parser.parse_args()
{"build": build, "check": check}[a.job](a)
