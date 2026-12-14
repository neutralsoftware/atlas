"""Rebuild the original meadow meshes and loop using only Python."""
from math import cos, sin, tau
from pathlib import Path
from random import Random
import wave
import struct

root = Path(__file__).resolve().parents[1] / "resources/meadow"
rng = Random(158)
colors = dict(leaf="0.20 0.39 0.047", tip="0.44 0.59 0.096",
              gold="1 0.56 0.03", poppy="0.92 0.053 0.016",
              flax="0.27 0.34 0.94", daisy="0.99 0.94 0.81")
(root / "field.mtl").write_text("".join(
    f"newmtl {name}\nKd {color}\nNs 8\n\n" for name, color in colors.items()).rstrip()+"\n")


def point(a, r, h):
    return r*cos(a), h, r*sin(a)


def face(material, *points):
    lines.append("usemtl " + material)
    lines.extend("v %.6f %.6f %.6f" % p for p in points)
    lines.append("f -3 -2 -1")
    lines.append("f -1 -2 -3")


for species in ("grass", "poppy", "flax", "daisy"):
    lines = ["mtllib field.mtl"]
    if species == "grass":
        for i in range(19):
            a = i * 2.4
            r = rng.uniform(.03, .29)
            h = rng.uniform(.21, .53)
            face("tip" if i % 4 == 0 else "leaf", point(a-.09, r, -.035),
                 point(a+.09, r, -.035), point(a+.31, r+.12, h))
    else:
        for i in range(4):
            a = i*tau/4
            face("leaf", point(a, .009, -.03), point(a+tau/4, .009, -.03),
                 (0, .68, 0))
        for i in range(9):
            a = i*tau/9
            h = .68 + .012*sin(i*3)
            face(species, (0, .65, 0), point(a-.38, .072, h), point(a+.38, .072, h))
            face("gold", (0, .679, 0), point(a-.36, .024, .665), point(a+.36, .024, .665))
    (root / f"{species}.obj").write_text("\n".join(lines)+"\n")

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
