# Packs web/assets into the file the web menu downloads: a pak laid out as the game's (vpk.hpp reads it unchanged) holding
# only our own models, textures and finishes under the paths the menu asks for.
#   python web/tools/pack.py <assets folder> <out.pak>
import gzip, io, json, os, re, struct, sys, zlib
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
ASSETS, OUT = sys.argv[1:]
files = {}  # path in the pak: its bytes

# which of our guns stands in for each of the game's weapons, by item id
GUNS = {'rifle': (7, 8, 10, 13, 16, 39, 60), 'sniper': (40,), 'awp': (9,), 'autosniper': (11, 38), 'smg': (17, 19, 23, 24, 26, 33, 34),
        'pistol': (2, 3, 4, 30, 31, 32, 36, 61, 63), 'heavypistol': (1, 64), 'shotgun': (25, 27, 29, 35), 'machinegun': (14, 28)}
ITEMS = '''1 deagle Desert Eagle|2 elite Dual Berettas|3 fiveseven Five-SeveN|4 glock Glock-18|7 ak47 AK-47|8 aug AUG|9 awp AWP|10 famas FAMAS|11 g3sg1 G3SG1
13 galilar Galil AR|14 m249 M249|16 m4a1 M4A4|17 mac10 MAC-10|19 p90 P90|24 ump45 UMP-45|25 xm1014 XM1014|26 bizon PP-Bizon|27 mag7 MAG-7|28 negev Negev
29 sawedoff Sawed-Off|30 tec9 Tec-9|32 hkp2000 P2000|33 mp7 MP7|34 mp9 MP9|35 nova Nova|36 p250 P250|38 scar20 SCAR-20|39 sg556 SG 553|40 ssg08 SSG 08
60 m4a1_silencer M4A1-S|61 usp_silencer USP-S|63 cz75a CZ75-Auto|64 revolver R8 Revolver
500 bayonet Bayonet|505 knife_flip Flip Knife|506 knife_gut Gut Knife|507 knife_karambit Karambit|508 knife_m9_bayonet M9 Bayonet|509 knife_tactical Huntsman Knife
512 knife_falchion Falchion Knife|514 knife_survival_bowie Bowie Knife|515 knife_butterfly Butterfly Knife|516 knife_push Shadow Daggers
5027 studded_bloodhound_gloves Bloodhound Gloves|5030 sporty_gloves Sport Gloves|5031 slick_gloves Driver Gloves|5032 leather_handwraps Hand Wraps
5033 motorcycle_gloves Moto Gloves|5034 specialist_gloves Specialist Gloves|5035 studded_hydra_gloves Hydra Gloves'''
GRADES = {'consumer': (1, 'common'), 'industrial': (2, 'uncommon'), 'mil-spec': (3, 'rare'), 'restricted': (4, 'mythical'),
          'classified': (5, 'legendary'), 'covert': (6, 'ancient'), 'contraband': (7, 'immortal')}
PLAIN_GLOVE = 9999  # the finish a glove without one wears: the renderer has none for it
SIZE = 512

random = np.random.default_rng(2018)


def vtf(image, alpha=False):
    dds = io.BytesIO()
    image.convert('RGBA').save(dds, 'DDS', pixel_format='DXT5' if alpha else 'DXT1')
    header = struct.pack('<4sIII HHI HH4x 3f4x f iB iBB H', b'VTF\0', 7, 2, 80, *image.size, 0x2000 if alpha else 0, 1, 0, 0, 0, 0, 1,
                         15 if alpha else 13, 1, -1, 0, 0, 1)
    return header.ljust(80, b'\0') + dds.getvalue()[128:]


def noise(slope, seed_scale=1.0):
    """Cloud noise that repeats at the edges, evenly spread over 0..1; a steeper slope is smoother."""
    frequency = np.hypot(np.fft.fftfreq(SIZE)[:, None], np.fft.fftfreq(SIZE)[None] * seed_scale) * SIZE
    frequency[0, 0] = 1e9
    field = np.fft.ifft2(np.fft.fft2(random.standard_normal((SIZE, SIZE))) * frequency ** -slope).real
    return field.ravel().argsort().argsort().reshape(field.shape) / field.size


def unlit(level):
    """weapon_model.cpp lifts what it lights (EXPOSURE, LIFT_GAMMA), for the game's dark textures: taken off our finishes."""
    return level ** (1 / .78) / 1.3


def step(low, high, x):
    x = np.clip((x - low) / (high - low), 0, 1)
    return x * x * (3 - 2 * x)


def patterns():
    """One picture a style: its red, green and blue say how far a finish's 2nd, 3rd and 4th colour cover the ones before."""
    y, x = np.mgrid[0:SIZE, 0:SIZE] / SIZE
    none = np.zeros((SIZE, SIZE))
    grain = noise(0.6)
    yield 'solid', step(.75, 1, noise(1.5)) * .35, step(.92, 1, grain) * .3, none
    yield 'camo', step(.60, .62, noise(2.2)), step(.68, .70, noise(2.2)), step(.80, .82, noise(2.0))
    ramp = 1 - np.abs(2 * x - 1)
    yield 'fade', step(0, .36, ramp), step(.32, .68, ramp), step(.64, 1, ramp)
    band = (x * 4 + y * 4) % 1
    yield 'stripes', step(.50, .52, band) - step(.96, .98, band), step(.62, .64, band) - step(.72, .74, band), step(.80, .82, band) - step(.85, .87, band)

    # hexagons: 8 across, 8 rows of 3/4 their height stretched to fit, each cell shaded on its own
    across, rows = 8, 8
    best, cell = np.full((SIZE, SIZE), 9.0), np.zeros((SIZE, SIZE), int)
    second = best.copy()
    for row in range(-1, rows + 1):
        for column in range(-1, across + 1):
            dx, dy = x * across - (column + .5 + (row % 2) * .5), (y * rows - (row + .5)) * .866
            dx, dy = np.abs(dx), np.abs(dy)
            distance = np.maximum(dx, dx * .5 + dy * .866)
            closer = distance < best
            second = np.where(closer, best, np.minimum(second, distance))
            cell = np.where(closer, (row % rows) * across + column % across, cell)
            best = np.where(closer, distance, best)
    shade = random.random(across * rows)[cell]
    edge = step(.42, .46, best)
    yield 'hex', shade * .8, edge, step(.80, .81, shade) * (1 - edge)

    u, v = x * 16, y * 16
    over = ((np.floor(u) + np.floor(v)) % 2) == 0
    thread = np.where(over, np.sin(np.pi * (u % 1)), np.sin(np.pi * (v % 1)))
    yield 'carbon', np.clip(thread, 0, 1) * np.where(over, .95, .55), step(.93, .99, grain) * .25, none

    drops = np.zeros((3, SIZE, SIZE))
    for layer, count, largest in ((0, 26, .11), (1, 34, .07), (2, 40, .045)):
        for _ in range(count):
            cx, cy, radius = random.random(), random.random(), largest * random.random() ** 2 + .008
            dx, dy = (x - cx + .5) % 1 - .5, (y - cy + .5) % 1 - .5
            angle = np.arctan2(dy, dx)
            ragged = radius * (1 + .22 * np.sin(angle * 5 + cx * 40) + .16 * np.sin(angle * 11 + cy * 60))
            drops[layer] = np.maximum(drops[layer], step(1.06, .98, np.hypot(dx, dy) / ragged))
    yield 'splatter', *drops

    cloud = noise(1.9)
    vein = lambda field, width: step(width, 0, np.abs(field - .5))
    yield 'marble', cloud, vein(noise(1.8), .10), vein(noise(1.7), .022)

    traces, pads = np.zeros((SIZE, SIZE)), np.zeros((SIZE, SIZE))
    pitch = 16
    for _ in range(80):
        px, py = random.integers(0, SIZE // pitch, 2) * pitch
        pads_at = [(px, py)]
        direction = random.integers(0, 4)
        for _ in range(random.integers(2, 6)):
            dx, dy = ((1, 0), (0, 1), (-1, 0), (0, -1))[direction]
            for _ in range(random.integers(1, 5) * pitch):
                traces[np.ix_(np.arange(py - 1, py + 2) % SIZE, np.arange(px - 1, px + 2) % SIZE)] = 1
                px, py = (px + dx) % SIZE, (py + dy) % SIZE
            direction = (direction + random.choice((1, 3))) % 4
        pads_at.append((px, py))
        for cx, cy in pads_at:
            pads = np.maximum(pads, np.hypot((np.arange(SIZE)[None] - cx + SIZE // 2) % SIZE - SIZE // 2, (np.arange(SIZE)[:, None] - cy + SIZE // 2) % SIZE - SIZE // 2) < 5)
    yield 'circuit', step(.55, .60, noise(1.6)) * .5, traces, pads

    height = noise(2.6) * 14
    line = np.abs(height % 1 - .5)
    slope = np.hypot(*np.gradient(height)) + 1e-3
    yield 'topo', np.floor(height) / 13 * .8, step(1.6, .8, (.5 - line) / slope), step(1.6, .8, (.5 - line) / slope) * (np.floor(height + .5) % 5 == 0)


def model(name):
    """The .vwm with its materials renamed "<name>/<material>", so two models' materials can't collide; their files added."""
    data = open(os.path.join(ASSETS, name + '.vwm'), 'rb').read()
    magic, vertices, indices, materials, bones = struct.unpack_from('<4s4I', data)
    assert magic == b'VWM1', name
    at = 20 + vertices * 32 + indices * 4 + (indices // 3 * 2 + 3) // 4 * 4
    assert len(data) == at + materials * 32 + bones * 48, f'{name}.vwm: its size does not match its header'
    if name == 'glove':  # the renderer keeps the hand at x < 0, of a pair
        points = np.frombuffer(data, '<f4', vertices * 8, 20).reshape(-1, 8).copy()
        if not (points[:, 0] < 0).all() and points[:, 0].min() > -points[:, 0].max() * .9:
            points[:, 0] -= points[:, 0].max() + .1
            data = data[:20] + points.tobytes() + data[20 + vertices * 32:]
    names = b''
    for i in range(materials):
        material = data[at + i * 32:at + i * 32 + 32].rstrip(b'\0').decode().lower()
        material = f'{name}/{material}'[:31]
        names += material.encode().ljust(32, b'\0')
        texture = os.path.join(ASSETS, f'{name}_{i}.png')
        if not os.path.exists(texture):
            print(f'pack: {os.path.basename(texture)} is missing')
            continue
        image = Image.open(texture).convert('RGB')
        size = [min(SIZE, side) // 4 * 4 for side in image.size]
        files[f'materials/{material}.vmt'] = f'"VertexLitGeneric"\n{{\n\t"$basetexture" "web/{name}_{i}"\n}}\n'.encode()
        files[f'materials/web/{name}_{i}.vtf'] = vtf(image if list(image.size) == size else image.resize(size, Image.LANCZOS))
    return data[:at] + names + data[at + materials * 32:]


def add_model(paths, name):
    if not os.path.exists(os.path.join(ASSETS, name + '.vwm')):
        print(f'pack: {name}.vwm is missing')
        if name in ('rifle', 'player'):
            return
        name = 'rifle'
    if name not in models:
        models[name] = model(name)
    for path in paths:
        files[path + '.mdl'] = models[name]
        files[path + '.vvd'] = files[path + '.dx90.vtx'] = b'-'  # the reader wants all three; ours is one


models = {}
source = lambda path: open(os.path.join(REPO, 'CSGO SDK', path), encoding='utf-8').read()
weapon_paths = {int(item): path for item, path in re.findall(r'\{(\d+), "(models/weapons/[^"]+)"\}', source('Vintage/weapon_model.cpp'))}
gun_of = {item: gun for gun, items in GUNS.items() for item in items}
for gun in [*GUNS, 'knife', 'glove']:
    add_model([path for item, path in weapon_paths.items()
               if gun_of.get(item, 'glove' if 5027 <= item <= 5035 else 'knife') == gun], gun)
agents = re.search(r'MODELS\[\] = \{(.*?)\};', source('Features/Visuals/ShownModelMath.hpp'), re.S).group(1)
add_model([f'models/player/custom_player/legacy/{agent}' for agent in re.findall(r'"(\w+)"', agents)], 'player')

for style, *channels in patterns():
    image = Image.fromarray((np.clip(np.stack(channels, -1), 0, 1) * 255).astype('uint8'))
    files[f'materials/models/weapons/customization/paints/{"anodized_multi" if style in ("fade", "marble") else "hydrographic"}/{style}.vtf'] = vtf(image)

items = [entry.split(' ', 2) for entry in ITEMS.replace('\n', '|').split('|')]
weapons = [(int(item), 'glove' if int(item) > 5000 else 'knife' if int(item) >= 500 else 'gun', name if int(item) > 5000 else 'weapon_' + name, shown)
           for item, name, shown in items]
files['web/items.txt'] = ''.join(f'{item} {kind} {name} {shown}\n' for item, kind, name, shown in weapons).encode()
for item, kind, name, _ in weapons:
    if kind != 'glove':
        files[f'resource/flash/econ/weapons/base_weapons/{name}.png'] = f'{item} 0'.encode()
files['resource/flash/econ/weapons/base_weapons/weapon_knife.png'] = b'42 0'
files['resource/flash/econ/weapons/base_weapons/t_gloves.png'] = f'5030 {PLAIN_GLOVE}'.encode()

finishes = json.load(open(os.path.join(ASSETS, 'finishes.json'), encoding='utf-8'))
rgb = lambda colour: ' '.join(str(round(unlit(int(colour[i:i + 2], 16) / 255) * 255)) for i in (1, 3, 5))
SCALE = {'solid': 1, 'camo': 2, 'fade': 1, 'stripes': 2, 'hex': 2.5, 'carbon': 4, 'splatter': 2, 'marble': 1.5, 'circuit': 2, 'topo': 1.5}
kits, rarities, sets = '', '', {}
for finish in [*finishes, {'id': PLAIN_GLOVE, 'name': '', 'style': 'solid', 'grade': 'consumer', 'collection': '', 'colors': ['#34373c', '#3b3f45', '#2a2d31', '#34373c']}]:
    code, style, colours = f'vintage_{finish["id"]}', finish['style'], finish['colors']
    metal = style in ('fade', 'marble')
    fields = {'name': code, 'style': 5 if metal else 2, 'pattern': style, 'vmt_path': f'web/glove_{finish["id"]}.vmt',
              **{f'color{i}': rgb(colour) for i, colour in enumerate(colours)}, 'pattern_scale': SCALE[style], 'pattern_offset_x_start': 0, 'pattern_offset_x_end': 1,
              'pattern_offset_y_start': 0, 'pattern_offset_y_end': 1, 'pattern_rotate_start': 0, 'pattern_rotate_end': 40 if style == 'fade' else 360,
              'wear_remap_min': 0, 'wear_remap_max': 1, 'phongexponent': 32, 'phongintensity': 60 if style in ('solid', 'carbon') else 35}
    kits += f'"{finish["id"]}"\n{{\n' + ''.join(f'"{key}" "{value}"\n' for key, value in fields.items()) + '}\n'
    files[f'materials/web/glove_{finish["id"]}.vmt'] = ('"CustomCharacter"\n{\n"$materialmask" "web/glove_mask"\n"$ao" "web/glove_shade"\n"$grunge" "web/dirt"\n'
        f'"$pattern" "models/weapons/customization/paints/{"anodized_multi" if metal else "hydrographic"}/{style}"\n'
        '"$patternreplaceindex" "1"\n"$patterncolorindices" "[1 2 3 4]"\n'
        + ''.join(f'"$palettecolor{i + 1}" "[{rgb(colour)}]"\n' for i, colour in enumerate(colours))
        + f'"$patternscale" "{SCALE[style]}"\n"$pattern_offset_x_start" "0"\n"$pattern_offset_x_end" "1"\n"$pattern_rotate_start" "0"\n"$pattern_rotate_end" "360"\n}}\n').encode()
    if finish['name']:
        rarities += f'"{code}" "{GRADES[finish["grade"]][1]}"\n'
        sets.setdefault(finish['collection'], []).append(code)
guns = [name for _, kind, name, _ in weapons if kind == 'gun']
files['scripts/items/items_game.txt'] = ('"items_game"\n{\n"paint_kits"\n{\n' + kits + '}\n"paint_kits_rarity"\n{\n' + rarities + '}\n"item_sets"\n{\n' + ''.join(
    f'"{i}"\n{{\n"name" "#{name}"\n"items"\n{{\n' + ''.join(f'"[{code}]{gun}" "1"\n' for code in codes for gun in guns) + '}\n}\n' for i, (name, codes) in enumerate(sets.items()))
    + '}\n}\n').encode()
files['web/kits.txt'] = ''.join(f'{finish["id"]} {GRADES[finish["grade"]][0]} {finish["name"]}\n' for finish in finishes).encode()

# a few weapons wear a finish to start with, the rarest ones first
shown = sorted(finishes, key=lambda finish: -GRADES[finish['grade']][0])
dressed = [7, 9, 1, 16, 61, 40, 4, 38, 60, 11, 515, 5030]
files['web/skins.txt'] = ('active 1\nknife 515\ngloves 5030\n' + ''.join(
    f'item {item} 1 {shown[i % len(shown)]["id"]} {(0.02, 0.09, 0.2)[i % 3]} {i * 37 + 5} {i * 211} {int(i % 3 == 0)}\n' for i, item in enumerate(dressed))).encode()

if os.path.exists(os.path.join(ASSETS, 'glove_0.png')):  # its light and dark is all a glove finish keeps of it
    shade = np.asarray(Image.open(os.path.join(ASSETS, 'glove_0.png')).convert('L').resize((SIZE, SIZE)), float)
    shade = np.clip(shade / np.percentile(shade, 90), 0, 1) ** .8 * 255
    white = np.full((SIZE, SIZE, 4), 255, 'uint8')
    white[..., 3] = shade
    files['materials/web/glove_shade.vtf'] = vtf(Image.fromarray(white), alpha=True)
    white[..., 3] = 18  # palette slot 1 all over
    files['materials/web/glove_mask.vtf'] = vtf(Image.fromarray(white), alpha=True)
    dirt = np.zeros((SIZE, SIZE, 4), 'uint8')
    dirt[..., :3] = (92, 84, 72)
    dirt[..., 3] = noise(1.4) * 255
    files['materials/web/dirt.vtf'] = vtf(Image.fromarray(dirt).resize((256, 256)), alpha=True)

def soup(name):
    """A model's triangles: corners (n 3 8), material of each, and the loose piece each belongs to."""
    data = open(os.path.join(ASSETS, name + '.vwm'), 'rb').read()
    vertices, indices = struct.unpack_from('<2I', data, 4)
    corners = np.frombuffer(data, '<f4', vertices * 8, 20).reshape(-1, 8)
    index = np.frombuffer(data, '<u4', indices, 20 + vertices * 32).reshape(-1, 3)
    material = np.frombuffer(data, '<u2', indices // 3, 20 + vertices * 32 + indices * 4)
    welded = np.unique(corners[:, :3].round(2), axis=0, return_inverse=True)[1].ravel()[index]
    parent = list(range(welded.max() + 1))

    def root(i):
        while parent[i] != i:
            parent[i] = i = parent[parent[i]]
        return i
    for first, second, third in welded:
        parent[root(second)] = root(first)
        parent[root(third)] = root(first)
    return corners[index].astype(float), material, np.array([root(first) for first in welded[:, 0]])


def viewmodel(width=692, height=280, fine=3):
    """The Players page's Viewmodel picture, a part each: our character's rifle, its hands and arms, and a scope of ours."""
    body, material, piece = soup('player')
    middle = body[..., :3].mean(1)
    held = material == 3
    pieces, sizes = np.unique(piece[held], return_counts=True)
    hands = held & np.isin(piece, pieces[sizes.argsort()[-2:]])  # the two biggest pieces beside the rifle's many small ones
    forearms = [((9.34, 51.27, 10.45), (2.73, 49.66, 19.22)), ((-11.14, 49.66, 3.91), (-3.56, 53.21, 11.2)), ((-11.14, 49.66, 3.91), (-9.7, 53.4, 2.5))]

    def on_arm(points, reach):
        """Within reach of an arm, so the torso the sleeves are one mesh with stays out of the picture."""
        near = np.zeros(len(points), bool)
        for start, end in forearms:
            along = np.subtract(end, start)
            t = np.clip((points - start) @ along / (along @ along), 0, 1)
            near |= np.linalg.norm(points - start - t[:, None] * along, axis=1) < reach
        return near
    arms = (material == 1) & on_arm(middle, 6)
    rifle = body[held & ~hands]
    points = rifle[..., :3].reshape(-1, 3)
    barrel = np.linalg.svd(points - points.mean(0), full_matrices=False)[2][0]
    barrel *= np.sign(barrel[2])
    side = np.cross(barrel, (0, 1, 0))
    side /= np.linalg.norm(side)
    up = np.cross(side, barrel)
    scope, kind, _ = soup('awp')
    keep = (kind > 0) & (scope[..., 1].min(1) > 1.7) & (abs(scope[..., 0].mean(1)) < 9)
    scope, kind = scope[keep].copy(), kind[keep]
    frame = np.stack([barrel, up, side])
    top = np.quantile((points - points.mean(0)) @ up, .97)
    scope[..., :3] = (scope[..., :3] - (scope[..., 0].mean(), 1.7, 0)) @ frame + points.mean(0) + up * top - barrel * 2
    scope[..., 3:6] = scope[..., 3:6] @ frame
    # seen from its right, turned a little towards the muzzle, the barrel falling gently to the right
    view = side * .93 + barrel * .3 + up * .2
    view /= np.linalg.norm(view)
    right = barrel - view * (barrel @ view)
    right /= np.linalg.norm(right)
    over = np.cross(view, right)
    right, over = right * .985 - over * .17, over * .985 + right * .17
    light = view * .6 + over * .7 - right * .35
    light /= np.linalg.norm(light)
    drawn = [(0, 'player', 3, rifle), (1, 'player', 3, body[hands]), (1, 'player', 1, body[arms]), *((2, 'awp', i, scope[kind == i]) for i in np.unique(kind))]
    everything = np.concatenate([triangles[..., :3].reshape(-1, 3) for *_, triangles in drawn])
    flat = np.stack([everything @ right, everything @ -over], 1)
    low, high = flat.min(0), flat.max(0)
    scale = min((width - 8) / (high - low)[0], (height - 8) / (high - low)[1]) * fine
    shift = np.array([width, height]) * fine / 2 - (low + high) / 2 * scale
    depth = np.full((height * fine, width * fine), -1e9)
    owner = np.full(depth.shape, -1)
    colour = np.zeros((*depth.shape, 3))
    for part, name, i, triangles in drawn:
        texture = np.asarray(Image.open(os.path.join(ASSETS, f'{name}_{i}.png')).convert('RGB'), float) / 255
        for corners in triangles:
            at = np.stack([corners[:, :3] @ right, corners[:, :3] @ -over], 1) * scale + shift
            x0, y0 = np.maximum(np.floor(at.min(0)).astype(int), 0)
            x1, y1 = np.minimum(np.ceil(at.max(0)).astype(int) + 1, (width * fine, height * fine))
            (ax, ay), (bx, by), (cx, cy) = at
            area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
            if abs(area) < 1e-9 or x0 >= x1 or y0 >= y1:
                continue
            y, x = np.mgrid[y0:y1, x0:x1] + .5
            b = ((x - ax) * (cy - ay) - (y - ay) * (cx - ax)) / area
            c = ((bx - ax) * (y - ay) - (by - ay) * (x - ax)) / area
            weights = np.stack([1 - b - c, b, c], -1)
            near = weights @ (corners[:, :3] @ view)
            hit = (weights.min(-1) >= 0) & (near > depth[y0:y1, x0:x1])
            if not hit.any():
                continue
            if (name, i) == ('player', 1):
                hit[hit] = on_arm(weights[hit] @ corners[:, :3], 3.1)
            across = weights[hit] @ corners
            normal = across[:, 3:6] / np.linalg.norm(across[:, 3:6], axis=1, keepdims=True)
            row, column = (across[:, 7] % 1 * texture.shape[0]).astype(int), (across[:, 6] % 1 * texture.shape[1]).astype(int)
            shine = np.clip(normal @ light, 0, 1)
            lit = texture[row, column] * (.5 + 1.3 * shine)[:, None] + .1 * shine[:, None] ** 12
            depth[y0:y1, x0:x1][hit] = near[hit]
            owner[y0:y1, x0:x1][hit] = part
            colour[y0:y1, x0:x1][hit] = np.clip(lit, 0, 1) ** .8
    for part, name in enumerate(('weapon', 'hands', 'scope')):
        covered = (owner == part)[..., None]
        shrink = lambda field: field.reshape(height, fine, width, fine, -1).mean((1, 3))
        alpha = shrink(covered.astype(float))
        picture = np.concatenate([shrink(colour * covered) / np.maximum(alpha, 1e-6), alpha], -1)
        yield name, Image.fromarray((picture * 255).round().astype('uint8'))


for part, image in viewmodel():
    files[f'web/viewmodel/{part}.vtf'] = vtf(image, alpha=True)

# the pak: a tree of extension, folder and name, then the bytes; the same bytes under several names are kept once
data, places, tree = bytearray(), {}, {}
for path, content in sorted(files.items()):
    if content not in places:
        places[content] = len(data)
        data += content
    folder, name = path.rsplit('/', 1)
    name, extension = name.split('.', 1) if name.endswith('.dx90.vtx') else name.rsplit('.', 1)
    if extension == 'dx90.vtx':
        name, extension = name + '.dx90', 'vtx'
    tree.setdefault(extension, {}).setdefault(folder, []).append((name, struct.pack('<IHHIIH', zlib.crc32(content), 0, 0x7FFF, places[content], len(content), 0xFFFF)))
text = lambda value: value.encode() + b'\0'
listing = b''.join(text(extension) + b''.join(text(folder) + b''.join(text(name) + record for name, record in names) + b'\0'
                                              for folder, names in folders.items()) + b'\0' for extension, folders in tree.items()) + b'\0'
pak = struct.pack('<III', 0x55AA1234, 1, len(listing)) + listing + data
os.makedirs(os.path.dirname(os.path.abspath(OUT)), exist_ok=True)
with open(OUT, 'wb') as file:
    file.write(gzip.compress(pak, 9, mtime=0))
print(f'pack: {len(files)} files, {len(pak) / 1e6:.1f} MB, {os.path.getsize(OUT) / 1e6:.2f} MB packed')
