import concurrent.futures
from math import cos, sin, tau, sqrt
from random import Random
import struct
import hashlib
import json
from pathlib import Path
import subprocess

from cutout import crown_occlusion, tidy

root = Path(__file__).resolve().parents[1] / "resources/private/woodland"
(root / "textures").mkdir(parents=True, exist_ok=True)
models = {"fern_02": 2, "shrub_02": 1, "grass_medium_01": 4,
          "rock_moss_set_01": 2, "tree_stump_01": 0, "shrub_sorrel_01": 5,
          "dead_tree_trunk_02": 0, "rock_09": 0}


def fetch(path, url, digest=None):
    if path.exists() and (not digest or hashlib.md5(path.read_bytes()).hexdigest() == digest):
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["curl", "-fsSL", "--retry", "3", "-A", "Atlas-Twin-Rivers",
                    url, "-o", str(path.with_suffix(path.suffix + ".part"))], check=True)
    temp = path.with_suffix(path.suffix + ".part")
    if digest and hashlib.md5(temp.read_bytes()).hexdigest() != digest:
        raise ValueError(path)
    temp.replace(path)


def download(name):
    manifest = root / (name + ".json")
    fetch(manifest, "https://api.polyhaven.com/files/" + name)
    files = json.loads(manifest.read_bytes())
    if name in models:
        model = files["gltf"]["2k"]["gltf"]
        fetch(root / (name + ".gltf"), model["url"], model["md5"])
        for path, entry in model["include"].items():
            if not (root / path).resolve().is_relative_to(root.resolve()):
                raise ValueError(path)
            fetch(root / path, entry["url"], entry["md5"])
    for key in {"fir_tree_01": ["bark_diff", "bark_nor_gl", "twig_diff", "twig_alpha", "twig_nor_gl", "twig_arm"],
                "tree_small_02": ["leaves_diff", "leaves_alpha", "leaves_nor_gl", "leaves_arm"]}.get(
                    name, ["Alpha"] if "Alpha" in files else []):
        entry = files[key]["2k"]["jpg"]
        fetch(root / (name + "_" + key + ".jpg"), entry["url"], entry["md5"])
    print(name, flush=True)


with concurrent.futures.ThreadPoolExecutor(5) as pool:
    list(pool.map(download, [*models, "fir_tree_01", "tree_small_02"]))

bark = {"grove": "jolcham_oak_bark_01", "alder": "bark_platanus",
        "young_alder": "chinese_hackberry_bark"}
for name in ("grass_ground", "forest_leaves_03", "mossy_rock", "ganges_river_pebbles", *bark.values()):
    manifest = root / (name + ".json")
    fetch(manifest, "https://api.polyhaven.com/files/" + name)
    files = json.loads(manifest.read_bytes())
    keys = ["Diffuse", "nor_gl"]
    if name == bark["young_alder"]:
        keys.append("arm")
    elif name not in bark.values():
        keys.append("Rough")
    for key in keys:
        entry = files[key]["2k" if key in ("Rough", "arm") else "4k"]["jpg"]
        fetch(root / (name + "_" + key + ".jpg"), entry["url"], entry["md5"])


def masked_texture(name, diffuse, alpha):
    subprocess.run(["magick", str(root / diffuse), str(root / alpha),
                    "-compose", "CopyOpacity", "-composite", "-strip", "PNG32:" + str(root / name)], check=True)
    tidy(root / name)


for name, variant in models.items():
    doc = json.loads((root / (name + ".gltf")).read_bytes())
    doc["scenes"] = [{"nodes": [0]}]
    doc["scene"] = 0
    doc["nodes"] = [{"mesh": 0, "name": name}]
    doc["meshes"] = [doc["meshes"][variant]]
    if "Alpha" in json.loads((root / (name + ".json")).read_bytes()):
        for image in doc["images"]:
            if "_diff_" in image["uri"]:
                masked_texture(name + ".png", image["uri"], name + "_Alpha.jpg")
                image.update(uri=name + ".png", mimeType="image/png")
        for material in doc["materials"]:
            material.update(alphaMode="MASK", alphaCutoff=.34, doubleSided=True)
    (root / (name + "_single.gltf")).write_text(json.dumps(doc))


masked_texture("spray.png", "fir_tree_01_twig_diff.jpg", "fir_tree_01_twig_alpha.jpg")
masked_texture("leaves.png", "tree_small_02_leaves_diff.jpg", "tree_small_02_leaves_alpha.jpg")


def save_mesh(name, parts, materials, images):
    blob = bytearray()
    views, accessors, primitives = [], [], []

    def store(rows, kind, fmt):
        start = len(blob)
        for row in rows:
            blob.extend(struct.pack("<" + fmt, *row))
        views.append(dict(buffer=0, byteOffset=start, byteLength=len(blob)-start))
        accessors.append(dict(bufferView=len(views)-1, componentType=5125 if fmt == "I" else 5126,
                              count=len(rows), type=kind, min=list(map(min, zip(*rows))),
                              max=list(map(max, zip(*rows)))))
        return len(accessors)-1

    for material, (positions, normals, coords, indices) in enumerate(parts):
        attributes = dict(POSITION=store(positions, "VEC3", "3f"),
                          NORMAL=store(normals, "VEC3", "3f"),
                          TEXCOORD_0=store(coords, "VEC2", "2f"))
        if materials[material].get("alphaMode") == "MASK":
            attributes["COLOR_0"] = store(crown_occlusion(positions), "VEC4", "4f")
        primitives.append(dict(attributes=attributes, material=material, indices=store(indices, "SCALAR", "I")))
    doc = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
               meshes=[dict(primitives=primitives)], materials=materials,
               accessors=accessors, bufferViews=views,
               buffers=[dict(uri=name+".bin", byteLength=len(blob))])
    if images:
        doc["textures"] = [dict(source=i) for i in range(len(images))]
        doc["images"] = [dict(uri=path) for path in images]
    (root / (name+".bin")).write_bytes(blob)
    (root / (name+".gltf")).write_text(json.dumps(doc))


def tree(name, seed, height, radius, fir, species=None):
    species = species or name
    bark_name = bark.get(name, bark.get(species))
    rng = Random(seed)
    positions, normals, coords, indices = [], [], [], []
    parts = []

    def stem(rings, sides, angle=0):
        horizontal = sides == 5
        dx, dy, dz = (rings[-1][i]-rings[0][i] for i in range(3))
        distance = sqrt(dx*dx+dy*dy+dz*dz)
        pitch = dy/distance
        run = sqrt(max(0, 1-pitch*pitch))
        v = 0
        for j, (x, y, z, r) in enumerate(rings):
            if j:
                v += sqrt(sum((rings[j][i]-rings[j-1][i])**2 for i in range(3)))
            for i in range(sides+1):
                a = i*tau/sides
                radial = pitch*cos(a) if horizontal else cos(a)
                nx = radial*cos(angle) - sin(a)*sin(angle)
                nz = radial*sin(angle) + sin(a)*cos(angle)
                ny = -run*cos(a) if horizontal else 0
                flare = 0 if horizontal else max(0, 1-y/1.35)**2
                width = r*(1 + flare*(.18+.16*cos(5*a+seed)) + .045*sin(3*a+y))
                k = len(positions)
                positions.append((x+width*nx, y+width*ny, z+width*nz))
                normals.append((nx, ny, nz))
                if name == "young_alder":
                    coords.append((i/sides, -v*(1.9 if horizontal else .96)))
                else:
                    coords.append((i/sides, -v*(1.9 if horizontal else .51 if species == "grove" else .75)))
                if i and j:
                    p = k-sides-1
                    indices.extend((v,) for v in (p-1, k-1, k, p-1, k, p))

    lean = height*rng.uniform(-.085, .085)
    bend = height*rng.uniform(.009, .025)
    phase = rng.random()*tau
    def trunk(t):
        return (lean*t + bend*(sin(t*7+phase)-sin(phase)), height*t,
                bend*(cos(t*6+phase)-cos(phase)))

    stem([(*trunk(t), height*(.013 if species=="alder" else .019)*(1-t)**.75*s) for t, s in
          [(-.07, 1.65), (0, 1.5), (.08, 1), (.27, 1), (.47, 1), (.66, 1), (.84, 1), (.998, 1)]], 16)
    for i in range(7):
        angle = tau*i/7 + .25*sin(i*seed)
        reach = height*(.058+.021*cos(i*seed))
        stem([(cos(angle)*reach*t, height*y, sin(angle)*reach*t, height*r)
              for t, y, r in [(0,.035,.012),(.38,.008,.009),(1,-.023,.003)]], 5, angle)
    branches = []
    count = 64 if fir else 34 if species == "grove" else 26
    crown_start = .24 if fir else rng.uniform(.22, .39)
    for i in range(count):
        t = crown_start + (.99-crown_start)*(i+rng.random()*.75)/count
        angle = i*2.4 + rng.uniform(-.42, .42)
        lobe = 1 + .21*sin(3*angle+phase) + .1*cos(5*angle-7*t)
        profile = (1-t)**.6 if fir else sqrt(max(.04, 1-((t-.59)/.45)**2))
        reach = radius*rng.uniform(.63, 1.13)*profile*lobe
        x, y, z = trunk(t)
        rise = reach*(rng.uniform(-.17,.08) if fir else rng.uniform(.28, .94))
        elbow = reach*rng.uniform(-.21, .21)
        rings = [(x+cos(angle)*reach*f-sin(angle)*elbow*4*f*(1-f),
                  y+rise*f*f, z+sin(angle)*reach*f+cos(angle)*elbow*4*f*(1-f),
                  (.032 if fir else height*.006)*(1-f)+.009) for f in (0, .52, 1)]
        stem(rings, 5, angle)
        branches.append((rings, angle, reach))
        if not fir and i % 2 == 0:
            base = rings[1]
            fork = angle + (1 if i % 4 else -1)*.84
            twig = [(base[0]+cos(fork)*reach*f, base[1]+rise*f*.82,
                     base[2]+sin(fork)*reach*f, .033-.048*f) for f in (0, .28, .58)]
            stem(twig, 5, fork)
            branches.append((twig, fork, reach*.58))
    parts.append((positions, normals, coords, indices))
    positions, normals, coords, indices = [], [], [], []
    for rings, angle, reach in branches:
        for i in range(10 if fir else 20):
            f = 1 - (1 - rng.uniform(.3, 1.0)) ** 1.7
            section = 0 if f < .52 else 1
            u = f/.52 if section == 0 else (f-.52)/.48
            x, y, z = [a+(b-a)*u for a, b in zip(rings[section][:3], rings[section+1][:3])]
            a = angle + rng.uniform(-1.5, 1.5)
            pitch = rng.uniform(-.44, .75) if fir else rng.uniform(-.65, 1.47)
            length = min(reach+.7, rng.uniform(.95, 1.75) if fir else rng.uniform(1.05, 1.95)) * min(1., height / 7.)
            left, top, right, bottom = (.30, .33, .71, .78) if fir else (.005, .005, .683, .986)
            if not fir and i % 3 == 0:
                left, right, bottom = .689, .844, .637
                length *= .75
            width = length*(right-left)/(bottom-top)*rng.uniform(.52, .7)
            if rng.random() < .5:
                left, right = right, left
            twist = rng.uniform(-.34, .34)
            arch = rng.uniform(.08, .23)
            k = len(positions)
            for h in (0, .5, 1):
                for s in (-1, 1):
                    edge = width*s
                    positions.append((x+cos(a)*length*cos(pitch)*h-sin(a)*edge,
                                      y+length*(sin(pitch)*h + arch*4*h*(1-h)) + twist*edge*(2*h-1),
                                      z+sin(a)*length*cos(pitch)*h+cos(a)*edge))
                    outward = angle + .48*s + .26*sin(a)
                    ny = .52 + .19*h + .13*cos(a) - arch*(2*h-1)
                    horizontal = sqrt(max(0, 1-ny*ny))
                    normals.append((cos(outward)*horizontal, ny, sin(outward)*horizontal))
                    coords.append((left if s < 0 else right, bottom+(top-bottom)*h))
                if h:
                    indices.extend((k+v,) for v in (0, 1, 3, 0, 3, 2))
                    k += 2
    parts.append((positions, normals, coords, indices))
    images = ["fir_tree_01_bark_diff.jpg" if fir else bark_name+"_Diffuse.jpg",
              "spray.png" if fir else "leaves.png",
              "fir_tree_01_bark_nor_gl.jpg" if fir else bark_name+"_nor_gl.jpg"]
    materials = [dict(name=name+str(i), doubleSided=i == 1, pbrMetallicRoughness=dict(
        baseColorTexture=dict(index=i), metallicFactor=0, roughnessFactor=.84)) for i in range(2)]
    materials[0]["normalTexture"] = dict(index=2)
    prefix = "fir_tree_01_twig" if fir else "tree_small_02_leaves"
    images.extend([prefix+"_nor_gl.jpg", prefix+"_arm.jpg"])
    materials[1].update(alphaMode="MASK", alphaCutoff=.31,
                        normalTexture=dict(index=3, scale=.68),
                        occlusionTexture=dict(index=4, strength=.72))
    materials[1]["pbrMetallicRoughness"].update(
        metallicRoughnessTexture=dict(index=4), roughnessFactor=1)
    if not fir:
        materials[1]["pbrMetallicRoughness"]["baseColorFactor"] = [.78, .88, .66, 1]
    if name == "young_alder":
        packed = len(images)
        images.append(bark_name+"_arm.jpg")
        materials[0]["occlusionTexture"] = dict(index=packed)
        materials[0]["pbrMetallicRoughness"].update(
            metallicRoughnessTexture=dict(index=packed), roughnessFactor=1)
    save_mesh(name, parts, materials, images)


def rushes():
    rng = Random(737)
    parts = []
    materials = []
    for color in ((.085, .165, .028), (.155, .255, .048)):
        materials.append(dict(doubleSided=True, pbrMetallicRoughness=dict(
            baseColorFactor=[*color, 1], metallicFactor=0, roughnessFactor=.46)))
        positions, normals, coords, indices = [], [], [], []
        for blade in range(16):
            angle = rng.random()*tau
            root_radius = rng.uniform(.01, .14)
            extent = rng.uniform(.15, .72)
            height = rng.uniform(.90, 1.72) - extent*.38
            width = rng.uniform(.008, .018)
            twist = rng.uniform(-1.35, 1.35)
            for i in range(10):
                t = i/9
                radius = root_radius + extent*t**2.15
                y = height*t - .12 - extent*.68*t**4.6
                direction = angle + twist*t
                half = width*(1-.96*t**2.4)
                for side in (-1, 0, 1):
                    edge = side*half
                    ridge = .26*half if side == 0 else 0
                    k = len(positions)
                    positions.append((radius*cos(angle)-edge*sin(direction)+ridge*cos(direction),
                                      y, radius*sin(angle)+edge*cos(direction)+ridge*sin(direction)))
                    ny = .24 + .58*t
                    nxz = sqrt(1-ny*ny)
                    normals.append((nxz*cos(direction+.36*side), ny, nxz*sin(direction+.36*side)))
                    coords.append(((side+1)*.5, t))
                    if i and side != -1:
                        indices.extend((k+v,) for v in (-4, -1, 0, -4, 0, -3))
        parts.append((positions, normals, coords, indices))
    save_mesh("rushes", parts, materials, [])


tree("grove", 72, 12.5, 4.12, False)
tree("alder", 83, 8.6, 2.86, False)
tree("fir", 30, 15, 3.1, True)
tree("spreading_oak", 357, 10.1, 5.2, False, "grove")
tree("young_alder", 113, 4.7, 1.52, False, "alder")

rushes()


def english_oaks():
    path = root / "english_oaks.glb"
    fetch(path, "https://huggingface.co/datasets/allenai/objaverse/resolve/main/"
          "glbs/000-129/750fac732a8c453e9dd748f1396275fa.glb",
          "490d9381ed593341e6cd899c137b5cf8")
    data = path.read_bytes()
    size = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20+size])
    binary = memoryview(data)[28+size:]

    def view(index):
        v = doc["bufferViews"][index]
        start = v.get("byteOffset", 0)
        return binary[start:start+v["byteLength"]]

    def read(index, fmt):
        a = doc["accessors"][index]
        start = a.get("byteOffset", 0)
        end = start + a["count"] * struct.calcsize(fmt)
        return list(struct.iter_unpack(fmt, view(a["bufferView"])[start:end]))

    images = []
    for i, image in enumerate(doc["images"]):
        images.append(f"english_oak_{i}.png")
        (root / images[-1]).write_bytes(view(image["bufferView"]))
    (root / "english_oaks_credit.json").write_text(json.dumps(doc["asset"]["extras"], indent=2))

    def part(mesh, center, split=None):
        primitive = doc["meshes"][mesh]["primitives"][0]
        attrs = primitive["attributes"]
        xyz = read(attrs["POSITION"], "<3f")
        normals = read(attrs["NORMAL"], "<3f")
        uv = read(attrs["TEXCOORD_0"], "<2f")
        indices = read(primitive["indices"], "<I")
        start, end = split or (0, len(xyz))
        selected = []
        for i in range(0, len(indices), 3):
            triangle = indices[i:i+3]
            if start <= triangle[0][0] < end:
                assert all(start <= vertex < end for vertex, in triangle)
                selected.extend((vertex-start,) for vertex, in triangle)
        return ([(.54*(x-center), .54*z, -.54*y) for x, y, z in xyz[start:end]],
                [(x, z, -y) for x, y, z in normals[start:end]], uv[start:end], selected)

    for name, trunk, center, split in (("english_oak", 2, 0, (1800, 3880)),
                                        ("leaning_oak", 3, 20, (0, 1800)),
                                        ("bare_oak", 1, 39.5, None)):
        materials = [doc["materials"][i] for i in ([3, 2] if split else [1, 0])]
        materials[1].update(alphaMode="MASK", alphaCutoff=.36)
        materials[1]["pbrMetallicRoughness"]["roughnessFactor"] = .74
        save_mesh(name, [part(trunk, center), part(4 if split else 0, center, split)],
                  materials, images)


english_oaks()
