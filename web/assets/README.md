## Weapons and finishes

`rifle sniper awp autosniper smg pistol heavypistol shotgun machinegun knife glove`: our own designs, no game
files involved. Rebuild with `blender -b --factory-startup --python web/tools/guns.py -- <folder> [name ...]`
(the PNGs here were then only recompressed, losslessly).

- Axes: +X out of the muzzle (knife: the tip, glove: the fingers), +Y up, +Z towards the viewer at yaw 0, bore on
  y = z = 0, inches. X is the longest and Z the thinnest side, so `orient_weapon_mesh` keeps the axes and only
  centres and scales. Triangles are counter-clockwise from outside; the renderer draws both sides.
- V = 0 is the top row of the PNG, as `sample_tex_bilinear` reads it. `boneCount` is 0.
- `glove` holds two hands, one at x < 0 and one at x > 0, so `keep_one_hand` works on it.
- Material 0 (`<name>_paint`) takes the finish, 512 px, under 0.6 % of it shared by two faces, one texel density, U along +X on the sides and
  the top. Materials 1 (`<name>_sight_metal`, 256 px) and 2 (`<name>_glass`, glass and rubber, 64 px; not on pistol,
  heavypistol and knife) are never painted: their names pass `is_unpainted_accessory_material`. The glove's are
  `glove_paint`, `hand_strap` and `hand_rubber`, as the glove rule paints names that contain "glove".
- UV islands start anywhere in the sheet. For a pattern that runs on across parts, evaluate it at the model position of
  the texel (rasterise x, y, z over the UV triangles once per weapon), not at its UV.
- Material 0 is one flat colour times baked shading, so shading = texel / flat colour (over 1 on worn edges) and
  painted texel = finish colour * shading. Flat colours, 0..255:

| weapon | flat colour | weapon | flat colour |
|---|---|---|---|
| rifle | 47 50 54 | shotgun | 54 50 47 |
| sniper | 55 57 47 | machinegun | 57 57 49 |
| awp | 50 57 47 | pistol | 50 52 55 |
| autosniper | 64 60 50 | heavypistol | 72 73 77 |
| smg | 46 49 54 | knife | 80 83 87 |
| glove | 55 54 50 | | |

`finishes.json`: 48 finishes in 8 collections, names and colours our own.

## Player

`player.vwm`, `player_0.png` to `player_3.png`: the owner's own Mob rifleman (hvh-arena), cut down for the web, holding a
sniper rifle made for it here, as the ESP preview names an AWP. 24 216 triangles. No game files involved.

- +Y up, facing +Z, his left hand at +X, inches, feet at y = 0. Triangles are counter-clockwise from outside.
- V = 0 is the top row of the PNG. Every UV lies in 0..1; nothing tiles.
- Materials: 0 `mob_head`, 1 `mob_torso` (with the arms), 2 `mob_legs` (with the boots), 3 `mob_hands_rifle`.
- The colours are stored at 0.52 of what they should look like, as the preview lights a texture 1.2 to 2.25 times brighter
  (`shade` in player_model.cpp). A renderer without that boost has to brighten them itself.
- The 23 bones are the joints `studio_skeleton` looks for, at this pose. The pose is fixed: there are no skin weights.
- The rifle is part of the mesh, so it counts in the bounds: seen from the side the model reaches 39 inches forward.
- Sources: model, maps and cloth photos are the owner's; the shader also reads some CC0 Poly Haven cloths. Its face photo is left
  out: the skin in the mask's openings is generated.

Rebuild (Python with numpy and Pillow, Blender 5.2, Godot 4.7; about 4 minutes) and look at the result:

    python web/tools/player.py build --arena <hvh-arena> --blender <blender> --godot <godot> --work <scratch folder>
    python web/tools/player.py check --work <scratch folder>

`check` validates the file and draws it with the preview's own light into the scratch folder.
