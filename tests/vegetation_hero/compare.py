import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
references = root / "tests/resources/private/vegetation_hero"
output = Path(sys.argv[1] if len(sys.argv) > 1 else root / "tests/resources/private/vegetation_hero/compare").resolve()
length = 360
frames = [length * shot + length - 2 for shot in range(5)]
binary = os.getenv("ATLAS_TEST_BIN")
command = [str(Path(binary).resolve() / ("atlas_test_vegetation_hero" + (".exe" if os.name == "nt" else "")))] if binary else ["just", "run", "vegetation_hero"]
for tool in (command[0], "magick"):
    if not shutil.which(tool):
        raise RuntimeError(f"Missing {tool}")
output.mkdir(parents=True, exist_ok=True)

with tempfile.TemporaryDirectory(prefix="atlas-vegetation-hero-") as directory:
    env = dict(os.environ, ATLAS_TEST_RELEASE="1", ATLAS_HERO_SWEEP=str(length),
               VK_INSTANCE_LAYERS="VK_LAYER_LUNARG_screenshot", VK_SCREENSHOT_DIR=directory,
               VK_SCREENSHOT_FRAMES=",".join(map(str, frames)))
    result = subprocess.run(command, cwd=root, env=env, check=True,
                            capture_output=True, text=True)
    print("\n".join(line for line in result.stdout.splitlines() if line.startswith(("Shot", "Active upscaler"))))
    rows = []
    for shot, frame in enumerate(frames, 1):
        render = Path(directory) / f"{frame}.ppm"
        if not render.exists():
            raise RuntimeError("Missing frames. Check the Vulkan SDK screenshot layer.")
        subprocess.run(["magick", str(render), str(output / f"shot_{shot}.png")], check=True)
        reference = next(references.glob(f"reference_{shot}.*"), None)
        row = output / f"compare_{shot}.jpg"
        sources = [str(output / f"shot_{shot}.png")] + ([str(reference)] if reference else [])
        subprocess.run(["magick", *sum([["(", s, "-resize", "960x540", "-gravity", "center", "-extent", "960x540", ")"] for s in sources], []), "+append",
                        "-quality", "90", str(row)], check=True)
        rows.append(str(row))
    subprocess.run(["magick", *rows, "-append", "-quality", "88", str(output / "compare.jpg")], check=True)
    print(output / "compare.jpg")
