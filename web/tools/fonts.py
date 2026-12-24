# Makes web/fonts/*.ttf, the open fonts standing in for the menu's Windows ones, from the downloaded originals:
#   python web/tools/fonts.py <folder with selawik/ and carlito/>
# Each gets the line metrics of the font it replaces (the menu sizes text by them), only the glyphs the menu loads, and a
# name of its own: the OFL reserves "Selawik" and "Carlito" for the unmodified files.
import os, sys
from fontTools import subset
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

source, out = sys.argv[1], os.path.join(os.path.dirname(__file__), '..', 'fonts')
SEGOE, CALIBRI = (2210, -514), (1536, -512)
GLYPHS = [*range(0x20, 0x250), *range(0x2010, 0x205F), 0x2192]
FONTS = [('selawik/selawk.ttf', 'vintage-ui.ttf', 'Vintage UI', 'Regular', SEGOE), ('selawik/selawkb.ttf', 'vintage-ui-bold.ttf', 'Vintage UI', 'Bold', SEGOE),
         ('carlito/Carlito-Regular.ttf', 'vintage-hud.ttf', 'Vintage HUD', 'Regular', CALIBRI), ('carlito/Carlito-Bold.ttf', 'vintage-hud-bold.ttf', 'Vintage HUD', 'Bold', CALIBRI)]


def add_arrow(font):  # Selawik has no U+2192, which nade lineup titles use
    pen, thick, middle = TTGlyphPen(None), 150, 620
    for points in ([(150, middle - thick // 2), (150, middle + thick // 2), (1560, middle + thick // 2), (1560, middle - thick // 2)],
                   [(1130, middle + 470), (1240, middle + 560), (1780, middle), (1240, middle - 560), (1130, middle - 470), (1580, middle)]):
        pen.moveTo(points[0])
        for point in points[1:]:
            pen.lineTo(point)
        pen.closePath()
    font.setGlyphOrder(font.getGlyphOrder() + ['arrowright'])
    font['glyf']['arrowright'] = pen.glyph()
    font['hmtx']['arrowright'] = (1930, 150)
    for table in font['cmap'].tables:
        if table.isUnicode():
            table.cmap[0x2192] = 'arrowright'


for path, name, family, style, (ascent, descent) in FONTS:
    font = TTFont(os.path.join(source, path))
    if 0x2192 not in font.getBestCmap():
        add_arrow(font)
    options = subset.Options(layout_features=[], hinting=False, name_IDs=[0, 13, 14], notdef_outline=True)
    shrink = subset.Subsetter(options)
    shrink.populate(unicodes=GLYPHS)
    shrink.subset(font)
    font['hhea'].ascent, font['hhea'].descent, font['hhea'].lineGap = ascent, descent, 0
    for name_id, text in ((1, family), (2, style), (4, f'{family} {style}'), (6, f'{family}-{style}'.replace(' ', ''))):
        font['name'].setName(text, name_id, 3, 1, 0x409)
    font.save(os.path.join(out, name))
    have = font.getBestCmap()
    assert all(ord(c) in have for c in 'Az09\u00b0\u00b7\u00d7\u2013\u2019\u2026\u2192'), name
