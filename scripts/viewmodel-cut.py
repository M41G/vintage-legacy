# Cuts the rifle and the arms holding it out of assets/preview-figure.png for the Players preview's Viewmodel view:
# the picture, and masks for the weapon, the hands (arms, sleeves, gloves) and the attachments (the scope). Outlines
# by hand in the figure's pixel coordinates, then a colour test inside the rifle outline drops the khaki vest behind it.
#
#   python scripts/viewmodel-cut.py assets/preview-figure.png <output folder>
# then copy vm_weapon/vm_hands/vm_scope.png to assets/viewmodel/ and rebuild CSGO SDK/Vintage/viewmodel_png.hpp from them.
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

figure = Image.open(sys.argv[1]).convert("RGBA"); out = sys.argv[2]
W, H = figure.size
TOP, BOTTOM = 105, 245  # the band holding the rifle and arms

RIFLE = [(33,150),(88,142),(118,149),(130,151),(175,160),(250,180),(300,192),(346,211),(346,226),(300,219),(250,207),
         (205,201),(170,213),(135,206),(110,191),(80,181),(40,181),(32,170)]
BIPOD = [(238,209),(312,227),(306,238),(236,223)]
SCOPE = [(124,137),(150,134),(216,157),(219,173),(160,166),(124,153)]
ARM_RIGHT = [(6,128),(44,113),(66,136),(66,184),(84,205),(70,212),(38,196),(8,162)]  # the arm on the grip (image left)
GLOVE_RIGHT = [(58,179),(112,181),(130,199),(122,212),(80,213),(60,204)]
SLEEVE_LEFT = [(203,139),(224,139),(228,190),(204,196),(198,160)]
GLOVE_LEFT = [(188,194),(227,191),(234,214),(224,234),(196,232),(186,212)]

def mask(*polys):
    m = Image.new("L", (W, H), 0); d = ImageDraw.Draw(m)
    for p in polys: d.polygon(p, fill=255)
    return np.asarray(m) > 0

rgb = np.asarray(figure).astype(np.float32) / 255.0
alpha = rgb[..., 3]
mx, mn = rgb[..., :3].max(axis=2), rgb[..., :3].min(axis=2)
sat = np.where(mx > 0, (mx - mn) / np.maximum(mx, 1e-6), 0)

hands = mask(ARM_RIGHT, GLOVE_RIGHT, GLOVE_LEFT)  # the left forearm is behind the rifle: its sleeve showed as a blob
gloves = mask(GLOVE_RIGHT, GLOVE_LEFT)
rifle_area = mask(RIFLE, BIPOD, SCOPE)
grey = sat < float(sys.argv[3]) if len(sys.argv) > 3 else sat < 0.24
weapon = rifle_area & grey & ~gloves
# close the specks the colour test leaves in the rifle (worn metal reads warm): grow, then shrink, inside its outline
closed = Image.fromarray((weapon * 255).astype(np.uint8), "L").filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.MinFilter(5))
weapon = (np.asarray(closed) > 0) & rifle_area & ~gloves & (sat < 0.33)  # but not the khaki vest it grew into
hands = hands & ~weapon
scope = weapon & mask(SCOPE)

def soft(m):
    img = Image.fromarray((m * 255).astype(np.uint8), "L").filter(ImageFilter.MedianFilter(3)).filter(ImageFilter.GaussianBlur(0.6))
    return np.asarray(img).astype(np.float32) / 255.0

w, h, s = soft(weapon), soft(hands), soft(scope)
keep = np.clip(w + h, 0, 1) * alpha
pic = np.asarray(figure).copy(); pic[..., 3] = (keep * 255).astype(np.uint8)
band = (0, TOP, W, BOTTOM)
def save(arr, name):
    Image.fromarray(arr).crop(band).save(f"{out}/{name}.png", optimize=True)
save(pic, "vm_picture")
# each part as its own picture (its shape in its alpha), so each chams setting tints only its part
for m, name in ((np.clip(w - s, 0, 1), "vm_weapon"), (h, "vm_hands"), (s, "vm_scope")):
    a = np.asarray(figure).copy(); a[..., 3] = (np.clip(m, 0, 1) * alpha * 255).astype(np.uint8)
    save(a, name)

# check sheet: the cut-out, and the three masks in colour over the card
crop = Image.fromarray(pic).crop(band); cw, ch = crop.size
sheet = Image.new("RGBA", (cw * 2 * 3, ch * 3), (18, 21, 28, 255))
big = crop.resize((cw * 3, ch * 3), Image.LANCZOS); sheet.alpha_composite(big, (0, 0))
tint = np.zeros((ch, cw, 4), np.uint8)
for m, c in ((w, (47, 98, 232)), (h, (235, 60, 80)), (s, (90, 220, 120))):
    mm = (np.clip(m, 0, 1) * alpha)[TOP:BOTTOM]
    for i in range(3): tint[..., i] = np.where(mm > 0.3, c[i], tint[..., i])
    tint[..., 3] = np.maximum(tint[..., 3], (mm * 255).astype(np.uint8))
sheet.alpha_composite(Image.fromarray(tint).resize((cw * 3, ch * 3), Image.NEAREST), (cw * 3, 0))
sheet.save(f"{out}/vm_check.png")
print("saved", cw, ch)
