import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
output = Path(sys.argv[1] if len(sys.argv) > 1 else root / "tests/resources/private/TwinRivers_v3.mp4").resolve()
shots = [3, 1, 7, 6, 0]
starts = [228 * shot + 44 for shot in shots]
frames = [start + frame for start in starts for frame in range(180)]
if output.exists():
    raise FileExistsError(output)
if not (root / "tests/resources/private/woodland/ganges_river_pebbles_Rough.jpg").exists():
    raise RuntimeError("Run woodland.py first")
binary = os.getenv("ATLAS_TEST_BIN")
command = [str(Path(binary).resolve() / ("atlas_test_VegetationFlagship" + (".exe" if os.name == "nt" else "")))] if binary else ["just", "run", "VegetationFlagship"]
for tool in (command[0], "ffmpeg"):
    if not shutil.which(tool):
        raise RuntimeError(f"Missing {tool}")

with tempfile.TemporaryDirectory(prefix="atlas-twin-rivers-") as directory:
    env = dict(os.environ, ATLAS_TEST_RELEASE="1", ATLAS_FOREST_REEL="1",
               VK_INSTANCE_LAYERS="VK_LAYER_LUNARG_screenshot",
               VK_SCREENSHOT_DIR=directory,
               VK_SCREENSHOT_FRAMES=",".join(str(i) for i in sorted(frames)))
    subprocess.run(command, cwd=root, env=env, check=True)
    paths = [Path(directory) / f"{i}.ppm" for i in frames]
    if not all(path.exists() for path in paths):
        raise RuntimeError("Missing frames. Check the Vulkan SDK screenshot layer.")
    args = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-n",
            "-f", "image2pipe", "-vcodec", "ppm", "-framerate", "60", "-i", "-",
            "-i", str(root / "tests/resources/meadow/brook.wav"),
            "-c:v", "libx264", "-preset", "fast", "-crf", "15",
            "-pix_fmt", "yuv420p", "-movflags", "+faststart",
            "-c:a", "aac", "-af", "apad,afade=t=out:st=14:d=1", "-t", "15", str(output)]
    with subprocess.Popen(args, stdin=subprocess.PIPE) as encoder:
        for path in paths:
            encoder.stdin.write(path.read_bytes())
        encoder.stdin.close()
        if encoder.wait():
            raise RuntimeError("Video encoding failed")
    print(output)
