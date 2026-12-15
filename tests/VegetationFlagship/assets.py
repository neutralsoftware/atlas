"""Rebuild the original meadow meshes and loop using only Python."""
from math import cos, sin, tau
from pathlib import Path
from random import Random
import wave
import struct

root = Path(__file__).resolve().parents[1] / "resources/meadow"
rng = Random(158)
colors = dict(leaf="0.068 0.148 0.024", tip="0.177 0.244 0.045",
              gold="1 0.56 0.03", poppy="0.92 0.053 0.016",
              flax="0.27 0.34 0.94", daisy="0.99 0.94 0.81")
(root / "field.mtl").write_text("".join(
    f"newmtl {name}\nKd {color}\nNs 8\n\n" for name, color in colors.items()).rstrip()+"\n")


def point(a, r, h):
    return r*cos(a), h, r*sin(a)


def face(material, *points):
    faces.setdefault(material, []).append(points)


def write_mesh(species, faces):
    lines = ["mtllib field.mtl"]
    normal = 0
    for material, triangles in faces.items():
        lines.append("usemtl " + material)
        for a, b, c in triangles:
            lines.extend("v %.6f %.6f %.6f" % p for p in (a, b, c))
            u = [x-y for x, y in zip(b, a)]
            v = [x-y for x, y in zip(c, a)]
            n = [u[i-2]*v[i-1]-v[i-2]*u[i-1] for i in range(3)]
            length = sum(x*x for x in n)**.5
            for sign, order in [(1, (-3,-2,-1)), (-1, (-1,-2,-3))]:
                normal += 1
                direction = [sign*x/length for x in n]
                if species == "grass":
                    direction[1] = .58 + abs(direction[1])
                    size = sum(x*x for x in direction)**.5
                    direction = [x/size for x in direction]
                lines.append("vn %.6f %.6f %.6f" % tuple(direction))
                lines.append("f " + " ".join(f"{i}//{normal}" for i in order))
    (root / f"{species}.obj").write_text("\n".join(lines)+"\n")


for species in ("grass", "poppy", "flax", "daisy"):
    faces = {}
    if species == "grass":
        for i in range(19):
            a = i * 2.4
            r = rng.uniform(.03, .29)
            h = rng.uniform(.16, .48)
            width = .009 + .004*cos(i*8)
            bend = .13 + .08*sin(i*7)
            def edge(t, side):
                radius = r + bend*t*t
                angle = a + .17*t + side*width*(1-.45*t)/radius
                return point(angle, radius, -.042 + h*t)
            left, right = edge(0,-1), edge(0,1)
            mid, outer = edge(.64,-1), edge(.64,1)
            color = "tip" if i % 5 == 0 else "leaf"
            face(color, left, right, mid)
            face(color, mid, right, outer)
            face(color, mid, outer, edge(1,0))
    else:
        for i in range(4):
            a = i*tau/4
            left, right = point(a, .004, -.03), point(a+tau/4, .004, -.03)
            top = point(a, .003, .66)
            face("leaf", left, right, top)
            face("leaf", right, point(a+tau/4, .003, .66), top)
            y = .17 + .085*i
            face("leaf", (0, y, 0), point(a-.21, .08, y+.075),
                 point(a, .15, y+.11))
            face("leaf", (0, y, 0), point(a, .15, y+.11),
                 point(a+.21, .08, y+.075))
        count, radius, cup = {"poppy": (6, .08, .046), "flax": (5, .052, .021),
                              "daisy": (13, .065, .012)}[species]
        for i in range(count):
            a = i*tau/count
            width = tau*.47/count
            h = .65 + cup + .006*sin(i*3)
            left = point(a-width, radius*.73, h)
            right = point(a+width, radius*.73, h)
            tip = point(a, radius, h+.003)
            middle = point(a, radius*.69, h-.009)
            base = (0, .65, 0)
            for x, y in [(base,left), (left,tip), (tip,right), (right,base)]:
                face(species, x, middle, y)
            face("gold", (0, .67, 0), point(a-tau*.5/count, .018, .661),
                 point(a+tau*.5/count, .018, .661))
    write_mesh(species, faces)

with wave.open(str(root / "brook.wav"), "wb") as stream:
    rate = 22050
    stream.setparams((1, 2, rate, 0, "NONE", ""))
    low = high = 0
    frames = bytearray()
    for i in range(rate*16):
        t = i/rate
        noise = rng.uniform(-1, 1)
        low += .027*(noise-low)
        high += .38*(noise-high)
        sample = 4600*low + (750+260*sin(t*tau/8))*high
        for start, pitch in [(2, 2350), (2.31, 2670), (9, 1980), (9.25, 2220)]:
            x = t-start
            if 0 < x < .21:
                sample += 790*sin(tau*x*(pitch+1400*x))*sin(x*tau/.42)**2
        frames.extend(struct.pack("<h", int(sample*min(1, t*30, (16-t)*30))))
    stream.writeframes(frames)
