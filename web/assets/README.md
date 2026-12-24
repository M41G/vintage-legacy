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

`player.vwm`, `player_0.png` to `player_3.png`: "Police_Male_02" from
[Microsoft Rocketbox](https://github.com/microsoft/Microsoft-Rocketbox), Copyright (c) 2020 Microsoft, MIT License
(`LICENSE-rocketbox.txt`, which has to stay with these files). Posed here by his own joints and skin weights, his outline
rounded, his maps baked onto four sheets, our `awp` in his hands, as the ESP preview names an AWP. 29 573 triangles, 9 714
of them the rifle's. No game files involved.

- +Y up, facing +Z, his left hand at +X, inches, feet at y = 0. Triangles are counter-clockwise from outside.
- V = 0 is the top row of the PNG. Every UV lies in 0..1; nothing tiles.
- Materials: 0 `swat_head` (with the helmet), 1 `swat_torso` (with the arms), 2 `swat_legs` (with belt, pouches and boots),
  3 `swat_hands_rifle`.
- The colours are stored at 0.52 of what they should look like, as the preview lights a texture 1.2 to 2.25 times brighter
  (`shade` in player_model.cpp). A renderer without that boost has to brighten them itself. His black gear is lifted to a
  dark grey, as black vanishes on the menu.
- The 23 bones are the joints `studio_skeleton` looks for, at this pose. The pose is fixed: there are no skin weights.
- The rifle's triangles come last, in the order of `awp.vwm`: `pack.py` cuts the viewmodel picture by that, so rebuild the
  player after changing the AWP.
- Left out: the see-through glass of his goggles (the renderer has no transparency; the helmet shows through the frame).

Rebuild (Python with numpy and Pillow, Blender 5.2; about 5 minutes) and look at the result:

    python web/tools/player.py build --source <folder with Police_Male_02.fbx and the m158_*.tga> --blender <blender> --work <scratch folder>
    python web/tools/player.py check --work <scratch folder>

`check` validates the file and draws it with the preview's own light into the scratch folder.
