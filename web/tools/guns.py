# Builds the site's own weapons: blender -b --factory-startup --python guns.py -- <output folder> [name ...]
# Original designs, one function each; the format is described in web/assets/README.md.
import sys, os, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy, bmesh
from mathutils import Vector
from gun_kit import *


def rifle():
    # receivers
    plate(PAINT, [(-4.7, .5, .3), (-4.3, .95, .2), (5.95, .95), (5.95, -.8), (-4.2, -.8), (-4.7, -.4, .2)], 1.5, .17)
    plate(PAINT, [(-5.3, .5, .3), (-4.75, .5), (-4.4, -.78), (5.3, -.78, .1), (5.55, -3.0, .15), (2.15, -3.25, .15),
                  (2.0, -1.8, .3), (-3.2, -1.8, .4), (-5.3, -.9, .5)], 1.22, .1)
    sides(PAINT, [(2.5, -1.1, .15), (5.0, -1.1, .15), (5.2, -2.75, .15), (2.5, -2.95, .15)], .14, .62, .05)
    sides(PAINT, stroke([(2.05, -3.1), (5.6, -2.88)], .3), .2, .6, .06)
    # port, bolt, controls
    plate(DARK, rect(.6, -.42, 3.6, .45, .12), .14, .03, .74)
    plate(STEEL, rect(.8, -.28, 3.4, .3, .08), .14, .04, .78)
    plate(PAINT, stroke([(.4, -.55), (3.8, -.55)], .16), .3, .05, .78)
    plate(PAINT, [(-.2, -.5), (.35, -.5), (.35, .5), (-.05, .35)], .45, .1, .8)
    plate(DARK, rect(-5.0, .55, -3.9, .82, .1), 1.7, .05)
    for x, y in ((-3.6, -1.15), (-.2, -1.2), (1.3, -1.2), (4.9, -1.0)):
        screw(x, y, .6, .13)
    sides(STEEL, stroke([(-2.5, -1.2), (-1.4, -1.05)], .22), .2, .68, .04)
    lathe(STEEL, [(-.78, .25), (.78, .25), (.82, .2)], (-2.5, -1.2, 0), "z", 14)
    plate(DARK, rect(1.35, -1.75, 1.95, -1.4, .08), .2, .04, .66)
    plate(DARK, [(2.0, -1.0), (2.45, -1.0), (2.35, -1.7, .1), (2.05, -1.7, .1)], .18, .04, -.68)
    rail(-4.3, 5.9, .92)
    # handguard over a dark core
    slots = [rect(x, y - .16, x + 1.35, y + .16, .15) for x in (6.7, 8.6, 10.5, 12.4) for y in (.42, -.42)]
    plate(PAINT, [(6.0, .98), (15.2, .98, .1), (14.7, -1.05, .5), (6.0, -1.05)], 1.75, .15, holes=slots)
    cyl(DARK, 5.9, 14.9, .72, seg=16)
    rail(6.0, 15.1, .95)
    plate(DARK, rect(7.2, -1.2, 11.6, -.98), .82, .03)
    # vertical foregrip
    plate(POLY, rect(8.5, -1.62, 10.3, -1.1, .12), 1.05, .1)
    loft(POLY, [(9.4 + y * .1, y, r, r * .95) for y, r in [(-1.5, .52)] + [(-2.0 - .17 * k, (.5, .56)[k // 2 % 2]) for k in range(10)] +
                [(-4.0, .57)]], 2.4, 16)
    # barrel, gas block, brake
    cyl(STEEL, 14.5, 19.2, .36, seg=18)
    cyl(DARK, 15.6, 16.7, .56, seg=18, c=.08)
    lathe(DARK, [(18.7, .4), (18.75, .5), (19.2, .5), (19.25, .43), (19.45, .43), (19.5, .52), (21.4, .52), (21.5, .45),
                 (21.5, .2), (20.8, .18)], seg=20)
    for x in (19.85, 20.4, 20.95):
        sides(STEEL, rect(x - .15, -.24, x + .15, .24, .1), .1, .49, .02)
    iron_sight(-3.4, 1.12)
    iron_sight(14.2, 1.15)
    red_dot(.6, 1.12)
    # magazine, grip, guard
    curved_magazine(PAINT, (3.75, -2.6), (4.0, -6.2), (6.5, -9.3), 2.35, .98)
    trigger_group(-1.9, -1.75, 3.95, 1.1)
    grip(-3.1, -1.7)
    # stock
    cyl(DARK, -10.2, -5.2, .56, seg=18)
    cyl(STEEL, -5.55, -5.25, .72, seg=18)
    plate(PAINT, [(-7.6, .85, .25), (-14.4, .85, .2), (-14.7, -4.5, .3), (-13.4, -4.55, .5), (-10.0, -1.35, .8), (-7.6, -.9, .3)],
          1.45, .22, holes=[[(-10.4, -.85, .25), (-13.6, -.85, .25), (-13.6, -3.5, .3)]])
    sides(PAINT, [(-8.0, .5, .2), (-13.6, .5, .2), (-13.4, -.3, .2), (-8.2, -.3, .2)], .16, .74, .06)
    plate(RUBBER, [(-14.35, .98, .15), (-15.05, .85, .3), (-15.25, -4.5, .3), (-14.6, -4.72, .15)], 1.5, .14)
    plate(DARK, [(-8.6, -.85), (-10.0, -.85), (-9.8, -1.5, .1), (-8.8, -1.35, .1)], .5, .06)


def bolt_action(heavy):
    """Shared by the light and the heavy sniper rifle: receiver, bolt and trigger."""
    r = .72 if heavy else .62
    end = 7.2 if heavy else 5.4
    lathe(STEEL, [(-4.2, r - .1), (-4.1, r), (end - .1, r), (end, r - .08)], seg=24)
    plate(DARK, rect(-.6, -.2, 2.9, .5, .15), .12, .03, r - .02)
    plate(STEEL, rect(-.4, -.05, 2.7, .36, .1), .12, .03, r + .02)
    cyl(STEEL, -6.0, -4.0, r * .66, seg=20, c=.1)
    lathe(DARK, [(-6.4, r * .4), (-6.35, r * .72), (-5.7, r * .74, .08), (-5.2, r * .74, .08), (-5.1, r * .66)], seg=24, flutes=8)
    tube(STEEL, [(-3.4, 0, r * .5), (-3.4, -.15, r + .35), (-3.6, -.75, r + 1.0), (-3.7, -1.05, r + 1.25)], [.2, .19, .16, .16])
    lathe(DARK, [(-1.75, .2), (-1.65, .36, .1), (-1.0, .4, .1), (-.85, .2)], (-3.72, 0, r + 1.3), "y", 20, 5)
    rail(-3.9, end - .1, r + .08)


def sniper():
    bolt_action(False)
    # one-piece sporter stock with a raised comb
    plate(PAINT, [(-4.0, -.15, .2), (13.2, -.15, .3), (13.5, -.75, .3), (12.8, -1.35, .4), (5.0, -1.75, .5), (3.9, -2.0, .2),
                  (-1.6, -1.95, .4), (-3.4, -2.2, .4), (-5.6, -4.9, .5), (-7.4, -4.7, .5), (-7.0, -3.0, .9),
                  (-15.6, -4.9, .3), (-15.8, .1, .3), (-9.0, .25, .5), (-6.6, -1.0, .8)], 1.72, .36,
          holes=[[(-8.6, -2.3, .4), (-13.9, -3.4, .4), (-14.0, -1.9, .3), (-9.4, -1.5, .3)]])
    plate(PAINT, [(-9.6, .2), (-14.6, .1), (-14.7, .75, .3), (-9.9, .85, .4)], 1.35, .28)
    for x in (-10.8, -13.6):
        cyl(STEEL, -.5, .4, .2, (x, 0, 0), "y", 12)
    plate(RUBBER, [(-15.55, .25, .2), (-16.35, .1, .4), (-16.4, -4.9, .4), (-15.5, -5.05, .2)], 1.7, .22)
    sides(PAINT, [(5.6, -.6, .2), (12.2, -.5, .2), (11.8, -1.05, .2), (5.8, -1.3, .2)], .14, .86, .05)
    for x in (6.6, 7.6, 8.6, 9.6, 10.6):
        sides(DARK, stroke([(x, -1.05), (x + .35, -.68)], .16), .08, .92, .02)
    for k in range(6):
        t = k / 5
        sides(DARK, stroke([(-4.1 - 1.7 * t, -2.7 - 1.7 * t), (-5.0 - 1.7 * t, -2.35 - 1.7 * t)], .13), .1, .86, .03)
    # barrel
    lathe(STEEL, [(5.3, .62), (5.5, .6), (7.4, .46), (19.6, .36), (19.7, .42), (20.0, .42), (20.05, .5), (22.0, .5), (22.1, .42),
                  (22.1, .2), (21.4, .18)], seg=22)
    for x in (20.5, 21.0, 21.5):
        sides(DARK, rect(x - .13, -.25, x + .13, .25, .1), .1, .47, .02)
    scope(-6.2, 8.2, 2.35, .56, .98, .82, (-1.9, 3.0), .84)
    # detachable magazine
    plate(DARK, [(.4, -1.9), (3.5, -1.8), (3.7, -3.6, .2), (.7, -3.9, .2)], 1.05, .1)
    sides(DARK, stroke([(1.0, -2.2), (1.2, -3.5)], .2), .1, .54, .03)
    sides(DARK, stroke([(3.0, -2.1), (3.2, -3.3)], .2), .1, .54, .03)
    trigger_group(-2.75, -1.95, 3.0, 1.1, DARK)
    screw(4.5, -1.2, .82, .17)
    screw(-1.9, -1.2, .82, .17)
    cyl(STEEL, -1.6, -1.1, .13, (12.4, 0, 0), "y", 10)


def awp():
    bolt_action(True)
    # chassis: deep fore-end, thumbhole grip, tall butt
    plate(PAINT, [(-4.6, -.05, .2), (14.0, -.05, .2), (14.6, -.9, .4), (13.6, -1.9, .5), (5.4, -2.3, .5), (4.9, -2.65, .2),
                  (-1.2, -2.65, .3), (-1.9, -2.3, .3), (-3.6, -2.3, .5), (-5.0, -6.0, .5), (-7.2, -5.9, .5), (-7.0, -4.2, .8),
                  (-9.0, -3.5, .8), (-14.4, -5.7, .4), (-17.0, -5.7, .3), (-17.0, .95, .4), (-9.8, .95, .7), (-7.2, -.5, 1)],
          2.0, .42, holes=[[(-6.6, -1.7, .7), (-8.8, -.9, .7), (-9.4, -2.6, .6), (-6.8, -3.6, .7)]])
    plate(PAINT, [(-10.2, .8), (-15.6, .8), (-15.8, 1.5, .3), (-10.6, 1.5, .5)], 1.55, .34)
    sides(PAINT, [(-10.6, -.2, .4), (-16.0, -.2, .3), (-16.0, -4.6, .3), (-14.3, -4.6, .4), (-10.4, -2.9, .5)], .16, 1.0, .07)
    for x, y in ((-11.4, -.9), (-15.2, -.9), (-15.2, -3.9)):
        screw(x, y, 1.08, .19)
    plate(RUBBER, [(-16.8, 1.05, .2), (-17.8, .9, .4), (-17.9, -5.6, .4), (-16.8, -5.85, .2)], 1.9, .26)
    sides(PAINT, [(5.9, -.5, .3), (13.6, -.5, .3), (12.9, -1.5, .3), (6.1, -1.85, .3)], .16, 1.0, .07)
    for x in (6.6, 8.2, 9.8, 11.4):
        sides(DARK, rect(x, -1.2, x + 1.1, -.8, .18), .08, 1.07, .02)
    for x, y in ((-2.6, -1.1), (.2, -1.5), (4.6, -1.3)):
        screw(x, y, .98, .2)
    for k in range(6):
        t = k / 5
        sides(DARK, stroke([(-4.35 - 1.1 * t, -3.4 - 1.9 * t), (-5.7 - .9 * t, -3.1 - 1.9 * t)], .15), .1, 1.0, .03)
    # fluted heavy barrel and a big two-chamber brake
    lathe(STEEL, [(7.1, .8), (7.3, .8), (7.4, .72), (8.6, .66), (8.7, .66, .16), (19.4, .56, .16), (19.5, .56), (20.6, .54)],
          seg=36, flutes=6)
    plate(DARK, [(20.4, .6, .15), (21.0, .85, .2), (24.0, .85, .3), (24.0, -.85, .3), (21.0, -.85, .2), (20.4, -.6, .15)], 1.5, .24,
          holes=[[(21.35, -.52, .1), (22.05, -.52, .1), (22.35, .52, .1), (21.65, .52, .1)],
                 [(22.6, -.52, .1), (23.3, -.52, .1), (23.6, .52, .1), (22.9, .52, .1)]])
    cyl(STEEL, 20.4, 24.06, .4, seg=18, bore=.26)
    scope(-7.6, 9.6, 3.0, .68, 1.32, .98, (-2.2, 3.9), .94, 3.8)
    # magazine, trigger, bipod
    plate(PAINT, [(.2, -2.5), (4.1, -2.5), (4.2, -4.3, .25), (.5, -4.6, .25)], 1.35, .14)
    plate(DARK, stroke([(.3, -4.6), (4.35, -4.3)], .3), 1.5, .08)
    for x in (1.2, 2.2, 3.2):
        sides(PAINT, stroke([(x, -2.9), (x + .1, -4.0)], .3), .12, .69, .04)
    trigger_group(-2.5, -2.45, 2.9, 1.2, DARK, .6)
    bipod(12.4, -1.7, 6.2, 2.0, 1.4)


def autosniper():
    # long angular receiver
    plate(PAINT, [(-6.6, 1.0, .25), (6.6, 1.0), (6.6, -.75), (-6.2, -.75, .1), (-6.9, -.2, .3)], 1.7, .2)
    plate(PAINT, [(-6.4, -.7), (6.4, -.7), (6.6, -1.5, .2), (5.9, -2.9, .2), (1.7, -2.9, .2), (1.4, -1.9, .3), (-4.4, -1.9, .4),
                  (-6.4, -1.2, .4)], 1.4, .12)
    plate(DARK, rect(.4, -.4, 4.4, .5, .12), .14, .03, .84)
    plate(STEEL, rect(.6, -.25, 4.2, .36, .1), .14, .04, .88)
    sides(DARK, stroke([(-5.6, .45), (6.0, .45)], .12), .08, .85, .02)
    cyl(STEEL, .8, 1.7, .22, (5.4, .3, 0), "z", 14)
    lathe(DARK, [(1.55, .22), (1.6, .34), (2.3, .34), (2.35, .28)], (5.4, .3, 0), "z", 16)
    for x, y in ((-5.4, -1.1), (-2.2, -1.25), (.6, -1.25), (6.0, -1.1)):
        screw(x, y, .7, .15)
    sides(STEEL, stroke([(-3.6, -1.2), (-2.6, -1.0)], .24), .2, .76, .04)
    rail(-6.3, 6.5, .98)
    # handguard with cooling slots
    slots = [[(x, -.35, .1), (x + .7, -.35, .1), (x + 1.0, .45, .1), (x + .3, .45, .1)] for x in
             (7.4, 8.8, 10.2, 11.6, 13.0)]
    plate(PAINT, [(6.65, 1.0), (15.2, 1.0, .2), (15.2, -.7, .4), (14.4, -1.25, .3), (6.65, -1.35)], 1.8, .18, holes=slots)
    cyl(DARK, 6.5, 15.0, .7, seg=16)
    rail(6.7, 15.0, .98)
    # barrel with front sight tower
    lathe(STEEL, [(14.8, .46), (15.5, .44), (19.0, .4), (21.5, .38)], seg=20)
    cyl(DARK, 16.6, 17.6, .62, seg=18, c=.1)
    plate(DARK, [(16.7, .5), (17.5, .5), (17.3, 1.5, .1), (16.9, 1.5, .1)], .4, .06)
    lathe(DARK, [(21.0, .42), (21.1, .55), (21.6, .55), (21.7, .48), (21.9, .48), (22.0, .58), (24.2, .5), (24.3, .42), (24.3, .22),
                 (23.6, .2)], seg=20)
    for x in (22.4, 23.0, 23.6):
        sides(STEEL, rect(x - .16, -.24, x + .16, .24, .1), .12, .5, .02)
    scope(-6.4, 7.4, 2.75, .6, 1.12, .88, (-2.0, 3.0), 1.16, 3.2)
    # straight magazine, grip, skeleton stock
    plate(PAINT, [(2.05, -2.6), (5.55, -2.6), (5.9, -6.2, .2), (2.5, -6.55, .2)], 1.15, .12)
    for x in (2.75, 3.8, 4.85):
        sides(PAINT, stroke([(x, -3.2), (x + .3, -5.8)], .32), .12, .6, .04)
    plate(DARK, stroke([(2.35, -6.5), (6.05, -6.12)], .32), 1.32, .08)
    trigger_group(-2.75, -1.85, 4.2, 1.15)
    grip(-4.0, -1.8, 3.9)
    plate(PAINT, [(-6.3, .8, .2), (-16.0, .8, .3), (-16.3, -4.6, .3), (-14.6, -4.7, .4), (-13.6, -3.4, .4), (-8.4, -1.7, .7),
                  (-6.3, -1.1, .3)], 1.5, .26,
          holes=[[(-8.6, -.55, .3), (-14.0, -.55, .3), (-14.3, -2.9, .3), (-13.4, -2.7, .3), (-8.7, -1.15, .2)]])
    plate(PAINT, [(-9.8, .7), (-14.6, .7), (-14.8, 1.45, .3), (-10.1, 1.5, .4)], 1.2, .24)
    screw(-7.3, .1, .76, .2)
    screw(-15.0, .1, .76, .2)
    plate(RUBBER, [(-15.95, .95, .2), (-16.75, .8, .35), (-17.05, -4.6, .35), (-16.2, -4.85, .2)], 1.6, .2)


def smg():
    # stubby tube-fed look: one receiver shell, vertical magazine, folding stock
    plate(PAINT, [(-5.4, 1.05, .35), (6.8, 1.05, .1), (6.8, -.95, .4), (3.4, -1.15, .1), (3.2, -1.5, .2), (-4.6, -1.5, .4), (-5.4, -.8, .3)],
          1.65, .24)
    plate(PAINT, [(1.0, -1.35), (3.3, -1.35), (3.45, -3.2, .15), (1.15, -3.45, .15)], 1.35, .14)
    plate(DARK, rect(-.4, .0, 2.5, .62, .12), .14, .03, .82)
    plate(STEEL, rect(-.2, .1, 2.3, .5, .1), .14, .04, .86)
    sides(DARK, stroke([(3.2, .5), (6.2, .5)], .2), .1, .82, .03)
    lathe(DARK, [(.6, .2), (.95, .2), (1.0, .3), (1.65, .3), (1.7, .24)], (4.1, .5, 0), "z", 14)
    for x, y in ((-4.7, .3), (-.8, -1.0), (2.6, -1.0), (6.1, -.3)):
        screw(x, y, .82, .14)
    sides(STEEL, stroke([(-3.0, -.95), (-2.1, -.8)], .22), .18, .86, .04)
    for x in (4.2, 4.75, 5.3, 5.85):
        sides(PAINT, stroke([(x, -.75), (x + .25, .05)], .24), .12, .82, .05)
    rail(-4.9, 6.6, 1.03)
    red_dot(.4, 1.24)
    iron_sight(-4.1, 1.2, height=.9)
    iron_sight(5.9, 1.2, height=.9)
    # angled hand stop under a short barrel
    plate(POLY, [(4.1, -.95), (6.6, -.85), (6.2, -2.9, .35), (5.3, -3.0, .35)], 1.1, .22)
    lathe(STEEL, [(6.6, .5), (6.9, .5), (6.95, .36), (8.0, .34)], seg=18)
    lathe(DARK, [(7.6, .44), (7.7, .62), (9.9, .62), (10.0, .54), (10.0, .24), (9.3, .22)], seg=20)
    for x in (8.1, 8.7, 9.3):
        sides(STEEL, rect(x - .17, -.26, x + .17, .26, .12), .1, .59, .02)
    plate(DARK, [(1.3, -3.2), (3.15, -3.0), (3.65, -8.3, .15), (1.85, -8.5, .15)], .92, .09)
    for x in (1.95, 2.75):
        sides(DARK, stroke([(x, -3.7), (x + .43, -7.9)], .2), .1, .47, .03)
    plate(DARK, stroke([(1.7, -8.5), (3.8, -8.27)], .3), 1.1, .07)
    trigger_group(-2.3, -1.45, 3.35, 1.15)
    grip(-3.2, -1.4, 3.5, 1.1)
    # wire stock
    plate(DARK, rect(-6.0, -.7, -5.3, .8, .12), 1.45, .1)
    for s in (.5, -.5):
        tube(STEEL, [(-5.6, .45, s), (-11.6, .45, s), (-12.0, .3, s)], .15, 10)
        tube(STEEL, [(-5.6, -.4, s), (-7.2, -.5, s), (-11.7, -3.0, s), (-12.0, -3.1, s)], .15, 10)
    plate(PAINT, [(-11.6, .95, .2), (-12.4, .85, .3), (-12.7, -3.7, .3), (-11.9, -3.85, .3)], 1.55, .2)
    plate(RUBBER, [(-12.25, .75, .2), (-12.75, .7, .25), (-13.05, -3.55, .25), (-12.5, -3.65, .2)], 1.35, .12)
    plate(PAINT, [(-8.4, .1, .2), (-11.0, .1, .2), (-11.0, .85, .3), (-8.4, .85, .3)], 1.35, .22)


def pistol():
    # slide
    port = rect(1.15, .28, 2.75, .95, .1)
    plate(PAINT, [(-3.1, .72, .2), (4.6, .72, .15), (4.75, -.35, .1), (-3.1, -.35, .1)], 1.05, .15)
    plate(STEEL, rect(1.1, .16, 2.75, .76, .06), .8, .05, .16)
    plate(DARK, rect(1.02, .12, 2.83, .5, .06), .1, .02, .52)
    for k in range(7):
        x = -2.75 + k * .27
        sides(PAINT, stroke([(x, -.22), (x + .16, .55)], .14), .1, .53, .04)
    for k in range(4):
        x = 3.25 + k * .27
        sides(PAINT, stroke([(x, -.22), (x + .16, .55)], .14), .1, .53, .04)
    # frame with accessory rail
    plate(PAINT, [(-3.5, -.25, .2), (-3.45, -.62, .2), (-2.95, -.95, .2), (-2.7, -1.35), (1.0, -1.35, .2), (1.35, -1.05, .2),
                  (4.55, -1.05, .15), (4.6, -.4)], .95, .1)
    for x in (2.2, 2.75, 3.3, 3.85):
        plate(DARK, rect(x, -1.17, x + .3, -.95, .03), .8, .03)
    lathe(STEEL, [(4.4, .33), (4.95, .33), (5.0, .29), (5.0, .19), (4.3, .18)], (0, .22, 0), seg=20)
    cyl(DARK, 4.4, 4.82, .16, (0, -.35, 0), seg=12)
    # sights, hammer, controls
    plate(DARK, [(-2.95, .68), (-2.2, .68), (-2.35, .98, .05), (-2.85, .98, .05)], .8, .04)
    plate(DARK, [(3.9, .68), (4.4, .68), (4.35, .95, .05), (4.15, .95, .05)], .18, .03)
    plate(STEEL, [(-3.05, .05), (-3.0, .5, .05), (-3.55, .72, .1), (-3.6, .45, .1), (-3.3, .1)], .3, .05)
    sides(STEEL, [(-1.0, -.42, .05), (.9, -.42, .05), (.9, -.62, .05), (-.7, -.68, .05)], .12, .5, .03)
    sides(STEEL, stroke([(-2.6, -.55), (-1.7, -.5)], .2), .16, .5, .04)
    screw(.2, -.95, .47, .1)
    screw(-1.6, -.95, .47, .1)
    screw(1.7, -.7, .47, .1)
    path = rounded([(-.55, -1.25), (-.35, -2.35, .4), (1.55, -2.35, .35), (1.95, -1.65, .4), (1.6, -1.0)])
    plate(PAINT, stroke(path, .2), .5, .06)
    plate(DARK, stroke(bezier((.75, -1.2), (.55, -1.7), (.95, -2.05), 5), .2), .3, .06)
    # grip, side panels and magazine base
    plate(PAINT, [(-2.95, -.9, .2), (-.6, -1.2), (-.5, -1.75, .3), (-1.15, -4.6, .15), (-3.6, -4.45, .2), (-3.35, -3.1, .8),
                  (-2.8, -1.7, .5)], 1.12, .2)
    sides(POLY, [(-2.45, -1.55, .2), (-1.0, -1.65, .2), (-1.5, -4.2, .2), (-3.1, -4.1, .2), (-2.95, -2.9, .6)], .16, .57, .06)
    for k in range(8):
        t = k / 7
        x, y = -1.85 - .75 * t, -1.95 - 1.95 * t
        sides(DARK, stroke([(x - .36, y + .05), (x + .48, y - .07)], .12), .1, .66, .03)
    plate(DARK, [(-3.75, -4.4, .1), (-1.0, -4.55, .1), (-.95, -4.85, .1), (-3.75, -4.75, .1)], 1.2, .07)
    sides(STEEL, disc(-.75, -1.6, .14, 10), .1, .56, .03)


def heavypistol():
    # massive slab slide under a ribbed barrel
    plate(PAINT, [(-3.4, .85, .3), (1.3, .85, .1), (1.5, .55), (6.9, .55, .1), (7.1, -.5, .15), (-3.6, -.5, .2), (-3.7, .3, .3)], 1.3, .17)
    plate(STEEL, [(1.35, .45), (1.55, 1.1, .1), (7.3, 1.1, .12), (7.5, .9, .1), (7.5, .0, .1), (1.35, .0)], .95, .16)
    lathe(STEEL, [(7.2, .4), (7.56, .4), (7.6, .36), (7.6, .25), (6.9, .24)], (0, .48, 0), seg=22)
    rail(1.8, 6.6, 1.06, STEEL, .6)
    plate(DARK, rect(-.7, .1, 1.3, .7, .1), .12, .03, .63)
    plate(STEEL, rect(-.55, .2, 1.15, .6, .08), .12, .03, .67)
    for k in range(6):
        x = -3.1 + k * .32
        sides(PAINT, stroke([(x, -.35), (x + .1, .62)], .17), .12, .65, .05)
    sides(PAINT, [(2.2, -.32, .1), (6.6, -.32, .1), (6.5, .3, .1), (2.4, .3, .1)], .12, .64, .05)
    # frame
    plate(PAINT, [(-4.0, -.35, .25), (-4.05, -.75, .2), (-3.3, -1.2, .25), (-3.0, -1.7), (1.2, -1.7, .2), (1.6, -1.25, .3),
                  (6.6, -1.15, .3), (6.8, -.45)], 1.15, .14)
    cyl(DARK, 6.4, 7.0, .2, (0, -.72, 0), seg=14)
    plate(DARK, [(-3.3, .8), (-2.4, .8), (-2.55, 1.2, .06), (-3.15, 1.2, .06)], .95, .05)
    plate(RED, [(6.75, 1.05), (7.25, 1.05), (7.1, 1.5, .06), (6.95, 1.5, .06)], .18, .03)
    plate(STEEL, [(-3.5, .1), (-3.45, .65, .05), (-4.15, .95, .12), (-4.25, .6, .12), (-3.8, .15)], .38, .06)
    sides(STEEL, stroke([(-3.1, -.75), (-2.0, -.68)], .27), .2, .62, .05)
    sides(STEEL, [(-1.3, -.58, .05), (1.4, -.58, .05), (1.4, -.86, .08), (-.9, -.92, .08)], .14, .6, .04)
    for x, y in ((1.9, -.85), (-1.7, -1.2), (.4, -1.3)):
        screw(x, y, .57, .13)
    path = rounded([(-.6, -1.6), (-.4, -2.95, .4), (1.9, -2.95, .35), (2.35, -2.1, .5), (1.95, -1.3)])
    plate(PAINT, stroke(path, .24), .6, .07)
    plate(STEEL, stroke(bezier((.9, -1.5), (.65, -2.1), (1.15, -2.55), 5), .24), .36, .07)
    # raked grip with checkered panels
    plate(PAINT, [(-3.3, -1.15, .2), (-.6, -1.5), (-.55, -2.1, .3), (-1.4, -5.6, .15), (-4.5, -5.35, .2), (-4.1, -3.8, 1.0),
                  (-3.2, -2.2, .6)], 1.25, .2)
    sides(POLY, [(-2.85, -1.85, .25), (-1.05, -1.95, .25), (-1.75, -5.1, .25), (-3.95, -4.95, .25), (-3.6, -3.6, .8)], .24, .66, .09)
    for k in range(9):
        t = k / 8
        x, y = -1.95 - .95 * t, -2.3 - 2.35 * t
        sides(DARK, stroke([(x - .6, y - .12), (x + .58, y + .12)], .13), .1, .79, .03)
    screw(-2.45, -3.45, .8, .16)
    plate(DARK, [(-4.7, -5.3, .1), (-1.25, -5.55, .1), (-1.2, -5.9, .1), (-4.7, -5.7, .1)], 1.4, .08)
    sides(STEEL, disc(-.85, -1.95, .17, 10), .1, .63, .03)


def shotgun():
    plate(PAINT, [(-4.4, .75, .5), (5.2, .95, .2), (5.2, -1.5, .15), (1.6, -1.65, .2), (-3.6, -1.65, .4), (-4.6, -1.0, .4)], 1.6, .24)
    plate(DARK, rect(.8, -.15, 4.2, .6, .2), .12, .03, .8)
    plate(STEEL, rect(1.0, -.02, 4.0, .46, .15), .12, .04, .84)
    plate(DARK, [(1.0, -1.55), (4.6, -1.5), (4.4, -1.78, .1), (1.2, -1.82, .1)], .85, .04)
    for x, y in ((-3.4, -.9), (-.6, -1.2), (.5, -1.2)):
        screw(x, y, .79, .15)
    cyl(STEEL, -.86, .86, .17, (-2.0, -1.35, 0), "z", 12)
    # barrel over magazine tube
    lathe(STEEL, [(5.0, .56), (5.6, .54), (6.2, .46), (22.0, .44), (22.1, .4), (22.1, .33), (21.3, .32)], (0, .35, 0), seg=22)
    lathe(STEEL, [(5.0, .46), (19.4, .46), (19.45, .54), (20.3, .54), (20.45, .44), (20.5, .2)], (0, -.75, 0), seg=22)
    plate(DARK, [(18.4, .95, .15), (19.2, .95, .15), (19.3, -1.25, .3), (18.3, -1.25, .3)], .85, .14)
    screw(18.8, -.2, .4, .15)
    # ventilated rib and bead
    plate(DARK, rect(5.3, .98, 21.8, 1.12), .36, .03)
    for k in range(11):
        plate(DARK, rect(5.9 + k * 1.5, .7, 6.3 + k * 1.5, 1.02), .24, .03)
    lathe(BRASS, [(1.1, .09), (1.25, .12), (1.36, .08)], (21.5, 0, 0), "y", 10)
    # ribbed pump
    plate(PAINT, [(7.0, -.2, .2), (14.6, -.2, .3), (15.0, -.8, .4), (14.4, -1.55, .4), (7.2, -1.6, .4), (6.9, -.9, .3)], 1.7, .34)
    for k in range(8):
        x = 7.9 + k * .78
        sides(PAINT, stroke([(x, -.45), (x, -1.3)], .4), .16, .86, .07)
    sides(STEEL, rect(4.9, -1.0, 7.4, -.72, .05), .1, .52, .02)
    # shells on the side
    plate(POLY, rect(-3.0, -.55, .35, .1, .1), .16, .04, -.86)
    for k in range(5):
        x = -2.65 + k * .66
        lathe(BRASS, [(-.95, .24), (-.9, .29), (-.8, .29), (-.8, .27), (-.45, .27)], (x, 0, -1.12), "y", 14)
        lathe(RED, [(-.46, .26), (.85, .26), (.95, .2)], (x, 0, -1.12), "y", 14)
    trigger_group(-2.4, -1.6, 3.2, 1.15, PAINT, .6)
    # stock with a pistol wrist
    plate(PAINT, [(-3.9, .55, .3), (-6.4, .1, 1), (-15.6, -.3, .3), (-15.9, -5.3, .3), (-14.6, -5.3, .5), (-8.0, -2.7, 1.2),
                  (-6.5, -4.3, .5), (-4.6, -4.0, .5), (-3.4, -1.5, .4)], 1.55, .38)
    sides(PAINT, [(-9.6, -.75, .4), (-14.6, -.95, .3), (-14.8, -4.3, .3), (-10.0, -2.6, .5)], .14, .77, .06)
    for k in range(6):
        t = k / 5
        sides(DARK, stroke([(-4.05 - 1.0 * t, -1.9 - 1.6 * t), (-5.7 - .75 * t, -1.6 - 1.6 * t)], .14), .1, .78, .03)
    plate(RUBBER, [(-15.45, -.15, .15), (-16.35, -.25, .35), (-16.75, -5.2, .35), (-15.75, -5.45, .15)], 1.55, .22)
    cyl(STEEL, -4.9, -4.3, .12, (-13.6, 0, 0), "y", 10)


def machinegun():
    # receiver and feed cover
    plate(PAINT, [(-6.4, .85, .3), (6.0, .85, .1), (6.0, -1.9, .2), (-3.6, -1.9, .3), (-6.6, -1.3, .5)], 2.0, .22)
    plate(PAINT, [(-3.8, .8), (5.6, .8), (5.4, 1.65, .25), (-1.6, 1.65, .4), (-3.6, 1.15, .4)], 1.9, .24)
    for x in (-.6, .8, 2.2):
        sides(PAINT, stroke([(x, 1.0), (x + .6, 1.4)], .22), .1, .94, .04)
    rail(-1.4, 5.2, 1.64)
    iron_sight(-.6, 1.8)
    cyl(STEEL, -1.05, 1.05, .2, (5.5, 1.05, 0), "z", 12)
    plate(DARK, rect(.6, -.1, 4.3, .62, .1), .14, .04, .99)
    plate(DARK, rect(.8, .02, 4.1, .5, .1), .3, .05, -1.05)
    lathe(DARK, [(1.0, .22), (1.5, .22), (1.55, .3), (2.2, .3), (2.25, .22)], (-2.0, -.3, 0), "z", 14)
    sides(DARK, stroke([(-2.4, -.3), (5.0, -.3)], .16), .08, 1.0, .03)
    for x, y in ((-5.4, -.4), (-3.0, -1.4), (.2, -1.4), (5.3, -1.4), (-4.4, .3)):
        screw(x, y, .98, .17)
    # belt from the box into the feed tray
    path = bezier((2.4, -2.2), (2.4, -.4), (2.4, .2), 6)
    for k in range(7):
        y = -2.05 + k * .37
        z = 1.62 - .42 * (k / 6) ** 2
        lathe(BRASS, [(.75, .1), (.8, .16), (.9, .16), (.92, .15), (2.35, .15), (2.5, .1), (2.75, .095)], (0, y, z), seg=10)
        lathe(COPPER, [(2.7, .09), (3.0, .075), (3.25, .02)], (0, y, z), seg=10)
        plate(DARK, rect(1.25, y - .19, 2.05, y + .19, .06), .1, .02, z - .13)
    # ammunition box
    plate(PAINT, [(-.2, -2.05, .15), (5.7, -2.05, .15), (5.7, -6.4, .4), (.1, -6.4, .4)], 3.0, .26, .35)
    sides_z = (.35 + 1.5, .35 - 1.5)
    for z in sides_z:
        plate(PAINT, [(.5, -2.7, .2), (5.1, -2.7, .2), (5.1, -5.8, .3), (.7, -5.8, .3)], .16, .06, z)
        for x in (1.6, 2.9, 4.2):
            plate(PAINT, stroke([(x, -3.2), (x, -5.4)], .35), .12, .05, z + math.copysign(.1, z))
    plate(DARK, rect(-.35, -2.35, 5.85, -1.95, .1), 3.15, .08, .35)
    plate(DARK, rect(5.6, -3.2, 5.95, -2.2, .08), .9, .06, .35)
    # barrel, heat shield, gas tube, carry handle
    lathe(STEEL, [(5.8, .8), (6.3, .8), (6.4, .62), (7.0, .6), (19.6, .46)], seg=24)
    slots = [rect(x, .12, x + .95, .5, .18) for x in (7.0, 8.4, 9.8, 11.2, 12.6)]
    plate(PAINT, [(6.05, .95), (14.4, .9, .3), (14.4, -.1), (6.05, -.1)], 1.6, .11, holes=slots)
    plate(PAINT, [(6.05, -.2), (14.4, -.2, .2), (14.2, -1.6, .5), (7.6, -1.9, .5), (6.05, -1.85)], 1.75, .36)
    for x in (7.6, 8.7, 9.8, 10.9, 12.0):
        sides(PAINT, stroke([(x, -.55), (x + .3, -1.35)], .38), .14, .88, .06)
    cyl(DARK, 14.2, 18.4, .34, (0, -.85, 0), seg=16, c=.06)
    plate(DARK, [(17.4, .6, .2), (18.5, .6, .2), (18.6, -1.25, .25), (17.3, -1.25, .25)], 1.05, .14)
    plate(DARK, [(17.6, .5), (18.3, .5), (18.05, 1.95, .1), (17.8, 1.95, .1)], .3, .06)
    lathe(DARK, [(19.3, .48), (19.4, .66), (20.0, .66), (20.1, .54), (20.3, .54), (22.3, .74), (22.4, .7), (22.4, .4), (21.6, .25)], seg=22)
    for x in (20.8, 21.4, 22.0):
        sides(STEEL, rect(x - .14, -.26, x + .14, .26, .1), .1, .48 + (x - 20.3) * .1, .02)
    tube(DARK, [(6.6, .8, 0), (6.8, 2.5, 0), (7.4, 2.75, 0)], .22, 10)
    loft(POLY, [(7.1, 2.72, .33, .33), (8.6, 2.78, .37, .36), (10.2, 2.72, .33, .33)], 2.2, 14)
    bipod(15.6, -1.0, 6.6, 2.3, 1.2)
    # grip and stock
    trigger_group(-3.6, -1.85, 3.3, 1.2, DARK, .6)
    grip(-4.6, -1.8, 3.9, 1.3, half=.95, depth=.62)
    plate(PAINT, [(-6.3, .7, .2), (-14.6, .7, .3), (-15.0, -4.9, .3), (-13.4, -5.0, .5), (-12.2, -3.0, .6), (-6.3, -1.4, .3)], 1.75, .34,
          holes=[[(-8.4, -.75, .3), (-11.4, -.75, .3), (-12.0, -2.2, .3), (-8.6, -1.45, .2)]])
    sides(PAINT, [(-7.4, .35, .15), (-13.8, .35, .15), (-13.8, -.35, .15), (-7.4, -.35, .15)], .14, .88, .06)
    plate(RUBBER, [(-14.45, .85, .2), (-15.35, .7, .35), (-15.75, -4.8, .35), (-14.8, -5.15, .2)], 1.8, .22)


def knife():
    # blade: flat stock, hollow of the grind, cutting edge
    stations = [  # x, spine, grind line, edge, half thickness
        (0, .52, -.18, -.5, .11), (.45, .56, -.18, -.52, .11), (.8, .58, -.2, -.72, .11), (2.2, .6, -.16, -.8, .11), (3.8, .6, -.1, -.8, .1),
        (4.8, .56, -.02, -.72, .095), (5.6, .42, .06, -.52, .085), (6.3, .24, .08, -.24, .06), (6.75, .1, .06, -.02, .03),
        (6.95, .04, .035, .03, .006)]
    smooth = []  # Catmull-Rom between the stations rounds the belly
    for i in range(len(stations) - 1):
        a, b, c, d = (np.array(stations[min(max(j, 0), len(stations) - 1)]) for j in range(i - 1, i + 3))
        smooth += [tuple(b + t * ((c - a) + t * ((2 * a - 5 * b + 4 * c - d) + t * (3 * b - a - 3 * c + d))) / 2) for t in (0, .33, .67)]
    stations = [tuple(map(float, s)) for s in smooth] + [stations[-1]]
    flat, bevel, edge_line = [], [], []  # three bodies, so the lines between them stay crisp
    for x, spine, grind, edge, t in stations:
        c = min(t * .5, .04)
        mirrored = lambda half: [(x, y, z) for y, z in half] + [(x, y, -z) for y, z in half[::-1]]
        flat.append(mirrored([(spine, t - c), (spine - c, t), (grind, t)]))
        low = edge + (grind - edge) * .16
        bevel.append(mirrored([(grind, t), (low, t * .22)]))
        edge_line.append(mirrored([(low, t * .22), (edge, .004)]))
    skin_rings(flat, PAINT)
    skin_rings(bevel, PAINT)
    skin_rings(edge_line, STEEL)
    # fuller, spine jimping
    sides(DARK, stroke([(1.0, .28), (4.3, .3)], .13), .03, .107, .008)
    for k in range(7):
        plate(DARK, rect(.1 + k * .16, .5, .18 + k * .16, .62, .02), .23, .015)
    # guard
    plate(PAINT, [(-.32, .95, .12), (.08, .95, .12), (.1, -.35), (.3, -1.25, .16), (-.1, -1.35, .16), (-.36, -.5)], .62, .1)
    # contoured scales over a full tang
    outline = [(-.28, .5, .1), (-1.4, .62, .6), (-2.7, .56, .8), (-4.3, .66, .4), (-4.75, .3, .3), (-4.6, -.72, .3), (-4.1, -.62, .3),
               (-3.4, -.46, .5), (-2.6, -.62, .5), (-1.8, -.46, .5), (-1.0, -.6, .4), (-.28, -.52, .1)]
    plate(STEEL, [(x, y * 1.07, r) for x, y, *rest in outline for r in rest], .16, .03)
    sides(POLY, outline, .3, .22, .11)
    for k in range(9):
        x = -.95 - k * .36
        sides(DARK, stroke([(x, -.36), (x - .22, .4)], .1), .08, .365, .025)
    for x in (-.62, -4.2):
        screw(x, .05, .36, .12, BRASS)
    plate(PAINT, [(-4.55, .74, .2), (-5.05, .6, .2), (-5.15, -.6, .25), (-4.7, -.86, .2)], .5, .1)
    plate(STEEL, stroke([(-5.05, .28), (-5.42, .2), (-5.42, -.28), (-5.05, -.36)], .13), .2, .03)


def glove():
    # a right and a left hand, back to the viewer, fingers along +X; joined and smoothed in prepare_glove
    for hand in (-1, 1):
        x0, flip = 3.4 if hand > 0 else -9.0, -hand
        at = lambda x, y, z=0: (x0 + x, y * flip, z)
        bar = lambda path, radii: tube(PAINT, [at(*p) for p in path], radii, 14)
        loft(PAINT, [(x0 + x, y * flip, h, d, z) for x, y, h, d, z in
                     [(-.4, 0, 1.22, .8, 0), (.4, 0, 1.2, .76, 0), (1.4, .02, 1.42, .74, .02), (2.6, .02, 1.62, .7, .05), (3.7, .02, 1.7, .62, .05),
                      (4.4, .02, 1.62, .5, .02)]], 2.5, 24, .2)
        for y, base, length, r in ((1.2, 4.1, 2.95, .41), (.41, 4.35, 3.35, .43), (-.42, 4.25, 3.1, .41), (-1.2, 3.95, 2.45, .36)):
            spread = y * .1
            bar([(base - .7, y * .95, .05), (base, y, .1), (base + length * .4, y + spread, .12), (base + length * .72, y + spread * 1.5, -.05),
                 (base + length, y + spread * 1.8, -.32), (base + length + .16, y + spread * 1.85, -.38)], [r, r * 1.05, r, r * .95, r * .84, r * .45])
        bar([(.5, .75, -.1), (1.4, 1.5, -.15), (2.5, 2.25, -.2), (3.5, 2.65, -.25), (4.15, 2.85, -.3), (4.3, 2.9, -.3)], [.55, .58, .5, .46, .38, .2])


def glove_armour(tree):
    """Pads laid on the finished hand: each is a patch pushed out of the surface under it."""
    def pad(finish, outline, lift, bevel, palm=False):
        points = rounded(outline)
        c = Vector((sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points)))
        way, rings = (-1 if palm else 1), []
        for scale, height in ((1, -.12), (1, lift - bevel), (None, lift), (.6, lift), (.25, lift)):
            ring = []
            for p in points:
                v = Vector(p) - c
                q = c + (v * scale if scale else v * max(0, 1 - bevel * 1.2 / max(v.length, .01)))
                hit = tree.ray_cast(Vector((q.x, q.y, 5 * way)), Vector((0, 0, -way)))[0]
                ring.append((q.x, q.y, (hit.z if hit else 0) + way * height))
            rings.append(ring)
        skin_rings(rings, finish)

    for hand in (-1, 1):
        x0, flip = 3.4 if hand > 0 else -9.0, -hand
        place = lambda pts: [(x0 + p[0], p[1] * flip, *p[2:]) for p in pts]
        for y, base, length in ((1.2, 4.1, 2.95), (.41, 4.35, 3.35), (-.42, 4.25, 3.1), (-1.2, 3.95, 2.45)):
            top = lambda x: y + y * .1 * min(1, max(0, (x - base) / (length * .4)))
            pad(DARK, place([(base - .55, y - .32, .16), (base + .42, y - .29, .16), (base + .42, y + .29, .16), (base - .55, y + .32, .16)]), .2, .09)
            for a, b in ((base + length * .3, base + length * .47), (base + length * .55, base + length * .72)):
                pad(DARK, place([(a, top(a) - .23, .1), (b, top(b) - .21, .1), (b, top(b) + .21, .1), (a, top(a) + .23, .1)]), .1, .05)
        pad(PAINT, place([(1.3, -.95, .25), (3.15, -1.3, .25), (3.2, 1.25, .25), (1.3, .9, .25)]), .1, .07)
        for y in (-.62, 0, .62):
            pad(DARK, place([(1.7, y * .85 - .1, .08), (2.85, y - .1, .08), (2.85, y + .1, .08), (1.7, y * .85 + .1, .08)]), .15, .05)
        pad(RUBBER, place([(1.0, -1.1, .3), (3.5, -1.35, .3), (3.5, .9, .3), (1.6, .6, .3)]), .07, .05, True)
        loft(DARK, [(x0 - 2.0, 0, 1.18, .78), (x0 - 1.88, 0, 1.18, .78)], 2.4, 28, 0)  # the opening
        # cuff: rolled hem and hook-and-loop strap
        for x, h, d, half, finish in ((-1.0, 1.3, .9, .62, PAINT), (-1.7, 1.38, .96, .16, PAINT), (.02, 1.3, .86, .36, DARK)):
            loft(finish, [(x0 + x - half, 0, h * .97, d * .97), (x0 + x - half * .7, 0, h, d), (x0 + x + half * .7, 0, h, d), (x0 + x + half, 0, h * .96, d * .96)],
                 2.4, 28, .05)
        plate(POLY, place(rect(-.27, -.75, .3, .5, .1)), .14, .05, .87)
        plate(RUBBER, place(rect(-.2, .1, .23, .42, .08)), .1, .03, .95)


def prepare_glove(ob):
    """Melts the overlapping bars into one hand, then dresses it."""
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    for kind, settings in (("REMESH", dict(mode="VOXEL", voxel_size=.09)), ("SMOOTH", dict(factor=.5, iterations=7)),
                           ("DECIMATE", dict(ratio=.115))):
        modifier = ob.modifiers.new("m", kind)
        for key, value in settings.items():
            setattr(modifier, key, value)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    mesh = ob.data
    bm = bmesh.new()
    bm.from_mesh(mesh)
    tree = BVHTree.FromBMesh(bm)
    vertices, faces = [tuple(v.co) for v in bm.verts], [tuple(v.index for v in f.verts) for f in bm.faces]
    bm.free()
    add(vertices, faces, PAINT)
    glove_armour(tree)
    dressed = build_object()
    parts.clear()
    ob.data = dressed.data
    bpy.data.objects.remove(dressed)


GUNS = {  # base colour of the paintable part
    "rifle": (rifle, (.186, .198, .210)), "sniper": (sniper, (.216, .222, .186)), "awp": (awp, (.198, .222, .186)),
    "autosniper": (autosniper, (.252, .234, .198)), "smg": (smg, (.180, .192, .210)), "pistol": (pistol, (.198, .204, .216)),
    "heavypistol": (heavypistol, (.282, .288, .300)), "shotgun": (shotgun, (.210, .198, .186)), "machinegun": (machinegun, (.222, .222, .192)),
    "knife": (knife, (.312, .324, .342)), "glove": (glove, (.216, .210, .198)),
}

if __name__ == "__main__":
    folder, *wanted = sys.argv[sys.argv.index("--") + 1:]
    for name in wanted or GUNS:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.context.scene.world = bpy.data.worlds.new("w")
        parts.clear()
        build, paint = GUNS[name]
        plate.rounding = int(name in ("pistol", "heavypistol", "knife"))
        build()
        extra = dict(prepare=prepare_glove, material_names=["glove_paint", "hand_strap", "hand_rubber"]) if name == "glove" else {}
        export(name, folder, paint, **extra)
