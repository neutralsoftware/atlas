import concurrent.futures
import hashlib
import json
import subprocess
from pathlib import Path

from cutout import tidy

root = Path(__file__).resolve().parents[1] / "resources/private/woodland"
models = {"grass_medium_02": "2k", "grass_bermuda_01": "2k", "celandine_01": "2k",
          "dandelion_01": "2k", "periwinkle_plant": "2k", "shrub_01": "2k",
          "shrub_03": "2k", "shrub_04": "2k", "boulder_01": "2k", "rock_07": "2k",
          "moss_01": "2k", "tree_stump_02": "2k", "nettle_plant": "2k",
          "weed_plant_02": "2k"}
textures = {"forest_ground_04": ["Diffuse", "nor_gl", "Rough"],
            "brown_mud_leaves_01": ["Diffuse", "nor_gl", "Rough"],
            "aerial_grass_rock": ["Diffuse", "nor_gl", "Rough"],
            "rocky_trail": ["Diffuse", "nor_gl", "Rough"]}


def fetch(path, url, digest=None):
    if path.exists() and (not digest or hashlib.md5(path.read_bytes()).hexdigest() == digest):
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix(path.suffix + ".part")
    subprocess.run(["curl", "-fsSL", "--retry", "3", "-A", "Atlas-Twin-Rivers", url, "-o", str(temp)],
                   check=True)
    if digest and hashlib.md5(temp.read_bytes()).hexdigest() != digest:
        raise ValueError(path)
    temp.replace(path)


def manifest(name):
    path = root / (name + ".json")
    fetch(path, "https://api.polyhaven.com/files/" + name)
    return json.loads(path.read_bytes())


def model(name):
    entry = manifest(name)["gltf"][models[name]]["gltf"]
    fetch(root / (name + ".gltf"), entry["url"], entry["md5"])
    for path, item in entry["include"].items():
        if not (root / path).resolve().is_relative_to(root.resolve()):
            raise ValueError(path)
        fetch(root / path, item["url"], item["md5"])
    print(name, flush=True)


def texture(name):
    files = manifest(name)
    for key in textures[name]:
        entry = files[key]["2k" if key == "Rough" else "4k"]["jpg"]
        fetch(root / (name + "_" + key + ".jpg"), entry["url"], entry["md5"])
    print(name, flush=True)


with concurrent.futures.ThreadPoolExecutor(6) as pool:
    list(pool.map(model, models))
    list(pool.map(texture, textures))


variants = {"grass_medium_02": [1, 3, 4], "celandine_01": [2, 3, 0], "dandelion_01": [2, 3, 4],
            "periwinkle_plant": [0, 2, 3, 5], "shrub_03": [0, 1, 2, 3], "nettle_plant": [0, 1, 4],
            "weed_plant_02": [0, 1, 3], "moss_01": list(range(12)), "grass_bermuda_01": [9, 10, 11, 12],
            "shrub_01": [0], "shrub_04": [0], "boulder_01": [0], "rock_07": [0], "tree_stump_02": [0]}


def masked(name):
    files = manifest(name)
    key = "Alpha" if "Alpha" in files else "opacity" if "opacity" in files else None
    if not key:
        return None
    entry = files[key][models[name]]["jpg"]
    alpha = root / (name + "_" + key + ".jpg")
    fetch(alpha, entry["url"], entry["md5"])
    output = root / (name + ".png")
    diffuse = root / "textures" / (name + "_diff_" + models[name] + ".jpg")
    if not output.exists() or output.stat().st_mtime < alpha.stat().st_mtime:
        subprocess.run(["magick", str(diffuse), str(alpha), "-compose", "CopyOpacity",
                        "-composite", "-strip", "PNG32:" + str(output)], check=True)
        tidy(output)
    return output.name


def prepare(name):
    texture = masked(name)
    source = json.loads((root / (name + ".gltf")).read_bytes())
    if texture:
        for image in source["images"]:
            if "_diff_" in image["uri"]:
                image.update(uri=texture, mimeType="image/png")
        for material in source["materials"]:
            material.update(alphaMode="MASK", alphaCutoff=.42, doubleSided=True)
    for index, mesh in enumerate(variants[name]):
        node = next(n for n in source["nodes"] if n.get("mesh") == mesh)
        doc = dict(source, scenes=[{"nodes": [0]}], scene=0,
                   nodes=[{"mesh": 0, "name": node.get("name", name),
                           **({"scale": node["scale"]} if "scale" in node else {}),
                           **({"rotation": node["rotation"]} if "rotation" in node else {})}],
                   meshes=[source["meshes"][mesh]])
        (root / f"{name}_{index}.gltf").write_text(json.dumps(doc))
    print("prepared", name, flush=True)


for name in variants:
    prepare(name)


def canopy():
    diffuse = root / "forest_canopy_Diffuse.jpg"
    if diffuse.exists():
        return
    crowns = root / "forest_canopy_height.png"
    subprocess.run(["magick", "-size", "1024x1024", "xc:gray", "-seed", "71", "+noise", "Random",
                    "-colorspace", "Gray", "-virtual-pixel", "tile", "-blur", "0x11", "-auto-level",
                    "(", "-size", "1024x1024", "xc:gray", "-seed", "29", "+noise", "Random", "-colorspace", "Gray",
                    "-virtual-pixel", "tile", "-blur", "0x2.5", "-auto-level", ")",
                    "-compose", "Blend", "-define", "compose:args=24", "-composite",
                    "-level", "28%,86%", "-gamma", "1.25", str(crowns)], check=True)
    subprocess.run(["magick", str(crowns), "-colorspace", "sRGB", "-type", "TrueColor",
                    "(", "-size", "1x128", "gradient:rgb(6,16,7)-rgb(32,62,21)",
                    "-size", "1x128", "gradient:rgb(32,62,21)-rgb(92,122,42)", "-append", ")",
                    "-clut", "-quality", "92", str(diffuse)], check=True)
    subprocess.run(["magick", "-size", "16x16", "xc:rgb(128,128,255)", str(root / "forest_canopy_nor_gl.jpg")],
                   check=True)
    subprocess.run(["magick", str(crowns), "-negate", "-level", "0%,40%", "+level", "70%,96%",
                    str(root / "forest_canopy_Rough.jpg")], check=True)
    crowns.unlink()


canopy()

