import concurrent.futures
from math import cos, sin, tau, sqrt
from random import Random
import struct
import hashlib
import json
from pathlib import Path
import subprocess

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
    for key in {"fir_tree_01": ["bark_diff", "bark_nor_gl", "twig_diff", "twig_alpha"],
                "tree_small_02": ["leaves_diff", "leaves_alpha"]}.get(
                    name, ["Alpha"] if "Alpha" in files else []):
        entry = files[key]["2k"]["jpg"]
        fetch(root / (name + "_" + key + ".jpg"), entry["url"], entry["md5"])
    print(name, flush=True)


with concurrent.futures.ThreadPoolExecutor(5) as pool:
    list(pool.map(download, [*models, "fir_tree_01", "tree_small_02"]))

bark = {"grove": "jolcham_oak_bark_01", "alder": "bark_platanus"}
for name in ("grass_ground", "forest_leaves_03", "mossy_rock", "ganges_river_pebbles", *bark.values()):
    manifest = root / (name + ".json")
    fetch(manifest, "https://api.polyhaven.com/files/" + name)
    files = json.loads(manifest.read_bytes())
    for key in (("Diffuse", "nor_gl") if name in bark.values() else ("Diffuse", "nor_gl", "Rough")):
        entry = files[key]["2k" if key == "Rough" else "4k"]["jpg"]
        fetch(root / (name + "_" + key + ".jpg"), entry["url"], entry["md5"])


def masked_texture(name, diffuse, alpha):
    subprocess.run(["magick", str(root / diffuse), str(root / alpha),
                    "-compose", "CopyOpacity", "-composite", "-strip", "PNG32:" + str(root / name)], check=True)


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


def tree(name, seed, height, radius, fir):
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
                coords.append((i/sides, -v*(1.9 if horizontal else .51 if name == "grove" else .75)))
                if i and j:
                    p = k-sides-1
                    indices.extend((v,) for v in (p-1, k-1, k, p-1, k, p))

    lean = rng.uniform(-1.16, 1.16)
    def trunk(t):
        return lean*t+.11*sin(t*7), height*t, .14*sin(t*9)

    stem([(*trunk(t), height*(.013 if name=="alder" else .019)*(1-t)**.75*s) for t, s in
          [(-.07, 1.65), (0, 1.5), (.08, 1), (.27, 1), (.47, 1), (.66, 1), (.84, 1), (1, 1)]], 16)
    for i in range(7):
        angle = tau*i/7 + .25*sin(i*seed)
        reach = height*(.058+.021*cos(i*seed))
        stem([(cos(angle)*reach*t, height*y, sin(angle)*reach*t, height*r)
              for t, y, r in [(0,.035,.012),(.38,.008,.009),(1,-.023,.003)]], 5, angle)
    branches = []
    count = 64 if fir else 32
    for i in range(count):
        t = .26 + .73*i/count if fir else .29 + .69*i/count
        angle = i*2.4 + rng.uniform(-.32, .32)
        reach = radius*rng.uniform(.65, 1.1)*((1-t)**.6 if fir else sqrt(1-((t-.59)/.45)**2))
        x, y, z = trunk(t)
        rise = reach*(.06 if fir else rng.uniform(.27, .96))
        rings = [(x+cos(angle)*reach*f, y+rise*f*f, z+sin(angle)*reach*f,
                  (.032 if fir else .071)*(1-f)+.009) for f in (0, .52, 1)]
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
        for i in range(7 if fir else 9):
            f = rng.uniform(.32, 1.08)
            section = 0 if f < .52 else 1
            u = f/.52 if section == 0 else (f-.52)/.48
            x, y, z = [a+(b-a)*u for a, b in zip(rings[section][:3], rings[section+1][:3])]
            a = angle + rng.uniform(-1.5, 1.5)
            pitch = rng.uniform(-.44, .75) if fir else rng.uniform(-.65, 1.47)
            length = min(reach+.55, rng.uniform(.95, 1.75) if fir else rng.uniform(.91, 1.61))
            width = length*(.42 if fir else .52)
            left, top, right, bottom = (.30, .33, .71, .78) if fir else (.0, .0, .82, .78)
            k = len(positions)
            for s, h in [(-1, 0), (1, 0), (1, 1), (-1, 1)]:
                positions.append((x+cos(a)*length*cos(pitch)*h-sin(a)*width*s,
                                  y+length*(sin(pitch)*h + .13*s*(h-.45)),
                                  z+sin(a)*length*cos(pitch)*h+cos(a)*width*s))
                outward = angle + .48*s
                ny = .48 + .34*h
                horizontal = sqrt(1-ny*ny)
                normals.append((cos(outward)*horizontal, ny, sin(outward)*horizontal))
                coords.append((left if s < 0 else right, top if h else bottom))
            indices.extend((k+v,) for v in (0, 1, 2, 0, 2, 3))
    parts.append((positions, normals, coords, indices))
    images = ["fir_tree_01_bark_diff.jpg" if fir else bark[name]+"_Diffuse.jpg",
              "spray.png" if fir else "leaves.png",
              "fir_tree_01_bark_nor_gl.jpg" if fir else bark[name]+"_nor_gl.jpg"]
    materials = [dict(name=name+str(i), doubleSided=i == 1, pbrMetallicRoughness=dict(
        baseColorTexture=dict(index=i), metallicFactor=0, roughnessFactor=.84)) for i in range(2)]
    materials[0]["normalTexture"] = dict(index=2)
    materials[1].update(alphaMode="MASK", alphaCutoff=.24)
    save_mesh(name, parts, materials, images)


def rushes():
    rng = Random(737)
    parts = []
    materials = []
    for color in ((.057, .113, .019), (.114, .188, .032)):
        materials.append(dict(doubleSided=True, pbrMetallicRoughness=dict(
            baseColorFactor=[*color, 1], metallicFactor=0, roughnessFactor=.63)))
        positions, normals, coords, indices = [], [], [], []
        for blade in range(11):
            angle = rng.random()*tau
            root_radius = rng.uniform(.015, .18)
            extent = rng.uniform(.12, .65)
            height = rng.uniform(.94, 1.81) - extent*.42
            width = rng.uniform(.011, .026)
            twist = rng.uniform(-1.5, 1.5)
            for i in range(8):
                t = i/7
                radius = root_radius + extent*t**2.23
                y = height*t - .13 - extent*.71*t**5
                direction = angle + twist*t
                half = width*(1-.98*t**3)
                for side in (-1, 0, 1):
                    edge = side*half
                    ridge = .28*half if side == 0 else 0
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

rushes()
