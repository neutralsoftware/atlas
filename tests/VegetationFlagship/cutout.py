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
