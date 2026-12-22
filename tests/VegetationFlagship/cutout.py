import hashlib
import subprocess


def measure(*arguments):
    result = subprocess.run(["magick", *arguments, "-resize", "1x1!", "-format", "%[fx:r] %[fx:g] %[fx:b]",
                             "info:"], check=True, capture_output=True, text=True)
    return [float(value) for value in result.stdout.split()]


def tidy(path):
    path = str(path)
    coverage = measure(path, "-alpha", "extract")[0]
    color = measure(path, "-background", "black", "-alpha", "remove", "-alpha", "off")
    fill = "rgb({})".format(",".join(str(round(255 * min(c / max(coverage, 1e-4), 1))) for c in color))
    subprocess.run(["magick", path, "-channel", "A", "-level", "38%,62%", "+channel", "-background", fill,
                    "-alpha", "background", "-strip", "PNG32:" + path], check=True)


def crown_occlusion(positions, groups=None):
    axes = [sorted(p[i] for p in positions) for i in range(3)]
    low = [axis[int(.05 * (len(axis) - 1))] for axis in axes]
    high = [axis[int(.95 * (len(axis) - 1))] for axis in axes]
    center = [(a + b) / 2 for a, b in zip(low, high)]
    reach = [max((b - a) / 2, 1e-3) for a, b in zip(low, high)]
    span = max(high[1] - low[1], 1e-3)
    shades = []
    for p in positions:
        radius = sum(((p[i] - center[i]) / reach[i]) ** 2 for i in range(3)) ** .5
        openness = min(max((radius - .1) / .9, 0), 1)
        height = min(max((p[1] - low[1]) / span, 0), 1)
        shade = (.14 + .86 * openness ** 1.6) * (.7 + .3 * height)
        key = groups[len(shades)] if groups is not None else (
            int(p[0] // .45) * 73856093 ^ int(p[1] // .45) * 19349663 ^ int(p[2] // .45) * 83492791)
        digest = int(hashlib.md5(str(int(key)).encode()).hexdigest()[:8], 16) / 0xffffffff
        second = int(hashlib.md5(str(int(key) + 7919).encode()).hexdigest()[:8], 16) / 0xffffffff
        brightness = .6 + .4 * digest ** .7
        warmth = 1.0 if second < .72 else .45 + .55 * (second - .72) / .28
        shades.append((shade, brightness, warmth, 1.0))
    return shades
