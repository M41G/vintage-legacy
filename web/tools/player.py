"""Builds web/assets/player.vwm and its textures from Microsoft Rocketbox's Police_Male_02 (MIT, see LICENSE-rocketbox.txt).

python player.py build --source <folder with Police_Male_02.fbx and the m158_*.tga> --blender <blender.exe> --work <scratch folder>
python player.py check --work <folder>     reads the asset back, checks it and draws it as the menu does
Needs Python with numpy and Pillow, and Blender 5.2.
"""
import argparse
import struct
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
ASSETS = HERE.parent / "assets"
BAKED, SIZE = 2048, 512
INCH = 0.0254
# The preview lights a texture 1.2 to 2.25 times brighter than it is stored (shade() in player_model.cpp).
UNLIT = 0.52


# --- build ----------------------------------------------------------------------------------------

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


def display(linear):
    return np.where(linear < 0.0031308, linear * 12.92, 1.055 * np.maximum(linear, 0.0031308) ** (1 / 2.4) - 0.055)


def lift(colour):
    """His black gear, raised to a cool dark grey that stands off the dark menu; skin and patches keep their colour."""
    level = colour.max(-1, keepdims=True)
    tint = colour / np.maximum(level, 1e-3)
    vivid = np.clip((1 - tint.min(-1, keepdims=True)) * 2.2 - 0.6, 0, 1) * np.clip(level * 4 - 0.8, 0, 1)
    tint = 1 + (tint - 1) * np.clip(level * 4 - 0.1, 0.25, 1)   # the darker, the less its cast shows
    cloth = tint * 1.42 * np.clip(level, 0, 1) ** 0.72 * [0.97, 1.0, 1.06]
    return cloth * (1 - vivid) + 1.25 * colour * vivid


def textures(work):
    read = lambda name, m: np.fromfile(work / f"{name}_{m}.f32", np.float32).reshape(BAKED, BAKED, 4)
    direction = lambda a: a / np.maximum(np.linalg.norm(a, axis=-1, keepdims=True), 1e-6)
    for m in range(4):
        colour = read("colour", m)
        covered = colour[..., 3] > 0.5
        relief, plain = (direction(read(name, m)[..., :3] * 2 - 1) for name in ("relief", "plain"))
        light = direction(plain + [0, 0, 0.8])
        # what his normal map does to light that falls on the surface from a little above
        detail = np.clip((relief * light).sum(-1) / np.maximum((plain * light).sum(-1), 0.2), 0.55, 1.5)[..., None]
        occlusion = 0.45 + 0.55 * np.clip(read("ao", m)[..., :1], 0, 1) ** 0.8
        colour = lift(display(colour[..., :3])) * (1 + 0.9 * (detail - 1)) * occlusion
        small, cover = shrink(np.clip(colour, 0, 1), covered.astype(np.float32))
        small = bleed(small, cover > 0.05) * UNLIT
        Image.fromarray((np.clip(small[::-1], 0, 1) * 255 + 0.5).astype(np.uint8)).save(ASSETS / f"player_{m}.png", optimize=True)


def write_mesh(work):
    data = np.load(work / "mesh.npz")
    c = data["corner"].astype(np.float32)
    # Blender: x to his left, -y forward, z up, metres. The menu: x to his left, y up, z forward, inches; v runs down.
    place = lambda p: np.column_stack([p[:, 0], p[:, 2], -p[:, 1]])
    floor = c[:, 2].min()
    c = np.column_stack([(place(c[:, :3]) - [0, floor, 0]) / INCH, np.round(place(c[:, 3:6]), 3), c[:, 6], 1 - c[:, 7]])
    vertices, index = np.unique(np.round(c, 4), axis=0, return_inverse=True)
    vertices[:, 1] -= vertices[:, 1].min()
    material, names = data["material"].astype("<u2"), list(data["names"])
    with open(ASSETS / "player.vwm", "wb") as f:
        f.write(b"VWM1" + struct.pack("<4I", len(vertices), index.size, len(names), len(data["bone_names"])))
        f.write(vertices.astype("<f4").tobytes() + index.astype("<u4").tobytes())
        f.write(material.tobytes() + bytes(-material.nbytes % 4))
        f.write(b"".join(name.encode().ljust(32, b"\0") for name in names))
        for name, parent, at in zip(data["bone_names"], data["bone_parents"], (place(data["bone_places"]) - [0, floor, 0]) / INCH):
            f.write(name.encode().ljust(32, b"\0") + struct.pack("<i3f", parent, *at))


def build(a):
    a.work.mkdir(parents=True, exist_ok=True)
    if not a.pack_only:
        subprocess.run([a.blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", HERE / "player_model.py", "--", a.source, ASSETS, a.work], check=True)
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
for name in ("--source", "--blender"):
    parser.add_argument(name, type=Path)
parser.add_argument("--pack-only", action="store_true", help="keep the last bake, redo colour and files")
a = parser.parse_args()
{"build": build, "check": check}[a.job](a)
