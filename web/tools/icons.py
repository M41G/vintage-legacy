# Makes web/fonts/vintage-icons.ttf, the weapon icons of the web menu: our own guns' side views, a drawn rifle and four
# drawn grenades. The cheat's own icon font copies the game's HUD icons, so it stays out of the website.
# And web/fonts/vintage-pixel.ttf, the ESP's small text: the cheat's Pixel Operator 8 (CC0) with other line metrics.
#   python web/tools/icons.py
import io, os, re, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

WEB = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
UNITS, ASCENT, BASE, MARGIN = 1024, 961, 38, 85  # the replaced font's metrics: the menu sizes and centres by them
CENTRE, FINE = BASE + 410, 4                     # font units to a pixel of the mask
BOLDER = 9                                       # pixels: thin parts vanish at the menu's icon size
# letter: model, width in font units (the one the replaced glyph has)
GUNS = {'j': ('knife', 2050), 'D': ('pistol', 1190), 'A': ('heavypistol', 1465), 'Z': ('awp', 3273), 'a': ('sniper', 3002),
        'Y': ('autosniper', 2699), 'P': ('smg', 1917), 'f': ('machinegun', 2225), 'e': ('shotgun', 2683)}


def side_view(name, width):
    data = open(f'{WEB}/assets/{name}.vwm', 'rb').read()
    vertices, indices = struct.unpack_from('<2I', data, 4)
    corners = np.frombuffer(data, '<f4', vertices * 8, 20).reshape(-1, 8)[:, :2]
    triangles = np.frombuffer(data, '<u4', indices, 20 + vertices * 32).reshape(-1, 3)
    low, high = corners.min(0), corners.max(0)
    scale = width / FINE / (high - low)[0]
    points = (np.stack([corners[:, 0] - low[0], high[1] - corners[:, 1]], 1)) * scale + BOLDER
    mask = Image.new('1', tuple(np.ceil((high - low) * scale).astype(int) + BOLDER * 2))
    draw = ImageDraw.Draw(mask)
    for triangle in points[triangles]:
        draw.polygon([tuple(p) for p in triangle], fill=1)
    return mask.convert('L').filter(ImageFilter.MaxFilter(BOLDER)).convert('1')


def rifle():
    """The Weapons tab's icon, under 20 pixels wide there: drawn stocky. The empty sides keep it as wide as the other tabs'
    icons, as the menu sizes it by its whole width."""
    SCALE, SIDE = 5, 17
    mask = Image.new('1', ((100 + SIDE * 2) * SCALE, 41 * SCALE))
    draw = ImageDraw.Draw(mask)
    for shape in ([(0, 11), (22, 6), (22, 19), (15, 20), (6, 29), (0, 29)], [(21, 4), (62, 4), (62, 19), (21, 19)],  # stock, receiver
                  [(61, 5), (84, 5), (84, 17), (61, 17)], [(83, 7), (100, 7), (100, 14), (83, 14)],                  # fore-end, barrel
                  [(41, 18), (54, 18), (60, 37), (48, 41)], [(25, 18), (35, 18), (31, 35), (21, 35)]):               # magazine, grip
        draw.polygon([((x + SIDE) * SCALE, y * SCALE) for x, y in shape], fill=1)
    return mask


def grenade(letter):
    mask = Image.new('1', (150, 200))
    draw = ImageDraw.Draw(mask)
    if letter == 'n':  # fire: a bottle and its rag
        draw.rounded_rectangle((40, 84, 110, 196), 16, fill=1)
        draw.polygon([(40, 100), (62, 62), (88, 62), (110, 100)], fill=1)
        draw.rectangle((62, 34, 88, 62), fill=1)
        draw.polygon([(66, 28), (84, 28), (120, 4), (104, 34)], fill=1)
        draw.rectangle((40, 122, 110, 128), fill=0)
        return mask
    if letter == 'l':  # HE: a ball
        draw.ellipse((24, 64, 126, 196), fill=1)
    else:
        draw.rounded_rectangle((34, 58, 116, 196), 12, fill=1)
        for y in ((84, 172) if letter == 'm' else (78, 100, 122, 144, 166)):  # smoke has two bands, the flash its holes
            if letter == 'm':
                draw.rectangle((34, y, 116, y + 7), fill=0)
            else:
                draw.ellipse((52, y, 64, y + 12), fill=0), draw.ellipse((86, y, 98, y + 12), fill=0)
    draw.rectangle((56, 34, 94, 64), fill=1)                                   # the fuse, its lever and ring
    draw.line([(60, 38), (112, 38), (134, 96)], fill=1, width=11)
    draw.ellipse((18, 22, 50, 54), outline=1, width=7)
    return mask


def outlines(mask):
    """The edges between filled and empty pixels, linked into closed loops with the filled side on the right."""
    filled = np.pad(np.asarray(mask, bool), 1)
    following = {}
    for dy, dx, start, end in ((-1, 0, (0, 0), (1, 0)), (0, 1, (1, 0), (1, 1)), (1, 0, (1, 1), (0, 1)), (0, -1, (0, 1), (0, 0))):
        for y, x in np.argwhere(filled & ~np.roll(filled, (-dy, -dx), (0, 1))):
            following.setdefault((x + start[0], y + start[1]), []).append((x + end[0], y + end[1]))
    while following:
        first = point = next(iter(following))
        loop = []
        while point in following:
            loop.append(point)
            ends = following[point]
            point = ends.pop()
            if not ends:
                del following[loop[-1]]
        assert point == first
        yield np.array(loop, float)


def simplify(points, tolerance=0.8):  # Douglas-Peucker
    if len(points) < 3:
        return points
    along = points[-1] - points[0]
    away = points - points[0]
    length = np.hypot(*along)
    distance = abs(along[0] * away[:, 1] - along[1] * away[:, 0]) / length if length else np.hypot(*away.T)
    furthest = distance.argmax()
    if distance[furthest] <= tolerance:
        return points[[0, -1]]
    return np.concatenate([simplify(points[:furthest + 1], tolerance)[:-1], simplify(points[furthest:], tolerance)])


def glyph(mask):
    pen = TTGlyphPen(None)
    for loop in outlines(mask):
        loop = simplify(np.concatenate([loop, loop[:1]]))[:-1]
        if len(loop) < 3:
            continue
        loop = np.stack([loop[:, 0] * FINE + MARGIN, CENTRE + (mask.height / 2 - loop[:, 1]) * FINE], 1).round().astype(int).tolist()
        pen.moveTo(loop[0])
        for point in loop[1:]:
            pen.lineTo(point)
        pen.closePath()
    return pen.glyph(), mask.width * FINE + MARGIN * 2


if __name__ == '__main__':
    made = {letter: glyph(side_view(*gun)) for letter, gun in GUNS.items()} | {'W': glyph(rifle())} | {letter: glyph(grenade(letter)) for letter in 'klmn'}
    font = FontBuilder(UNITS, isTTF=True)
    font.setupGlyphOrder(['.notdef', *made])
    font.setupCharacterMap({ord(letter): letter for letter in made})
    font.setupGlyf({'.notdef': TTGlyphPen(None).glyph()} | {letter: shape for letter, (shape, _) in made.items()})
    font.setupHorizontalMetrics({'.notdef': (UNITS, 0)} | {letter: (advance, shape.xMin) for letter, (shape, advance) in made.items()})
    font.setupHorizontalHeader(ascent=ASCENT, descent=ASCENT - UNITS)
    font.setupNameTable({'familyName': 'Vintage Icons', 'styleName': 'Regular'})
    font.setupOS2()
    font.setupPost()
    font.save(f'{WEB}/fonts/vintage-icons.ttf')

    header = open(f'{WEB}/../CSGO SDK/Renderer/Textures/pixeloperator8.h', encoding='utf-8').read()
    pixel = TTFont(io.BytesIO(bytes(int(value, 16) for value in re.findall(r'0x([0-9A-Fa-f]{2})', header))))
    pixel['hhea'].ascent, pixel['hhea'].descent, pixel['hhea'].lineGap = 800, -200, 0  # 10 of its pixels to a line, the size fonts.cpp asks for
    pixel.save(f'{WEB}/fonts/vintage-pixel.ttf')
