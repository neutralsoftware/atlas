import json
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import numpy as np

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "VegetationFlagship"))

import broadleaf
from cutout import tidy

root = broadleaf.root
objaverse = "https://huggingface.co/datasets/allenai/objaverse/resolve/main/glbs/"
sources = {"birches": "000-016/de6263e5400b4a52a795decf84f06575.glb",
           "park_trunks": "000-103/580ec212875a44ba95391762929f609c.glb"}
kinds = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}
widths = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Glb:
    def __init__(self, name):
        path = root / f"{name}.glb"
        if not path.exists():
            part = path.with_suffix(".part")
            subprocess.run(["curl", "-fsSL", "--retry", "3", "-A", "Atlas-vegetation-hero",
                            objaverse + sources[name], "-o", str(part)], check=True)
            part.replace(path)
        data = path.read_bytes()
        size = struct.unpack_from("<I", data, 12)[0]
        self.doc = json.loads(data[20:20 + size])
        self.blob = memoryview(data)[28 + size:]

    def read(self, index):
        accessor = self.doc["accessors"][index]
        view = self.doc["bufferViews"][accessor["bufferView"]]
        kind = kinds[accessor["componentType"]]
        width = widths[accessor["type"]]
        start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", np.dtype(kind).itemsize * width)
        raw = np.frombuffer(self.blob, np.uint8, accessor["count"] * stride, start)
        rows = raw.reshape(accessor["count"], stride)[:, :np.dtype(kind).itemsize * width]
        return np.ascontiguousarray(rows).view(kind).reshape(accessor["count"], width).astype(
            np.float64 if kind == np.float32 else np.int64)

    def image(self, index, path):
        view = self.doc["bufferViews"][self.doc["images"][index]["bufferView"]]
        start = view.get("byteOffset", 0)
        Path(path).write_bytes(self.blob[start:start + view["byteLength"]])

    def world(self):
        matrices = {}

        def local(node):
            if "matrix" in node:
                return np.array(node["matrix"]).reshape(4, 4).T
            m = np.eye(4)
            if "scale" in node:
                m = np.diag(list(node["scale"]) + [1]) @ m
            if "rotation" in node:
                x, y, z, w = node["rotation"]
                r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                              [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                              [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
                rotation = np.eye(4)
                rotation[:3, :3] = r
                m = rotation @ m
            if "translation" in node:
                m[:3, 3] += node["translation"]
            return m

        def walk(index, parent):
            node = self.doc["nodes"][index]
            m = parent @ local(node)
            if "mesh" in node:
                matrices[node["mesh"]] = m
            for child in node.get("children", []):
                walk(child, m)

        for index in self.doc["scenes"][self.doc.get("scene", 0)]["nodes"]:
            walk(index, np.eye(4))
        return matrices

    def mesh(self, index, matrix):
        primitive = self.doc["meshes"][index]["primitives"][0]
        attributes = primitive["attributes"]
        p = self.read(attributes["POSITION"])
        n = self.read(attributes["NORMAL"])
        p = p @ matrix[:3, :3].T + matrix[:3, 3]
        n = n @ np.linalg.inv(matrix[:3, :3])
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        return p, n, self.read(attributes["TEXCOORD_0"]), self.read(primitive["indices"]).reshape(-1, 3)


def grounded(parts):
    points = np.concatenate([p[0] for p in parts])
    base = points[points[:, 1] < points[:, 1].min() + .4]
    offset = np.array([base[:, 0].mean(), points[:, 1].min(), base[:, 2].mean()])
    return [(p - offset, *rest) for p, *rest in parts]


def birches():
    glb = Glb("birches")
    world = glb.world()
    for i, name in enumerate(["birch_bark.png", "birch_bark_nor_gl.png", "birch_leaves.png",
                              "birch_leaves_nor_gl.png"]):
        glb.image(i, root / name)
    for name in ("birch_bark.png", "birch_bark_nor_gl.png"):
        subprocess.run(["magick", str(root / name), "-filter", "Lanczos", "-resize", "200%",
                        str(root / name)], check=True)
    subprocess.run(["magick", str(root / "birch_bark.png"), "-modulate", "104,82", "-level", "0%,97%",
                    str(root / "birch_bark.png")], check=True)
    tidy(root / "birch_leaves.png")
    materials = [dict(name="bark", pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0,
                                                           roughnessFactor=.86),
                      normalTexture=dict(index=1, scale=.9)),
                 dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=.45,
                      pbrMetallicRoughness=dict(baseColorTexture=dict(index=2), baseColorFactor=[.86, .92, .7, 1],
                                                metallicFactor=0, roughnessFactor=.6),
                      normalTexture=dict(index=3, scale=.5))]
    images = ["birch_bark.png", "birch_bark_nor_gl.png", "birch_leaves.png", "birch_leaves_nor_gl.png"]
    for tree, label in ((0, "birch_a"), (1, "birch_b"), (3, "birch_c")):
        parts = []
        for mesh in (2 * tree, 2 * tree + 1):
            p, n, uv, f = glb.mesh(mesh, world[mesh])
            parts.append((p, n, uv, f))
        bark, crown = grounded(parts)
        unit = .01 if bark[0][:, 1].max() > 100 else 1
        bark = (bark[0] * unit, *bark[1:])
        crown = (crown[0] * unit, *crown[1:])
        p, n, uv, f = crown
        angle = 2.1
        rotation = np.array([[np.cos(angle), 0, np.sin(angle)], [0, 1, 0], [-np.sin(angle), 0, np.cos(angle)]])
        twin = p @ rotation.T * np.array([.93, .97, .93])
        crown = (np.concatenate([p, twin]), np.concatenate([n, n @ rotation.T]), np.concatenate([uv, uv]),
                 np.concatenate([f, f + len(p)]))
        broadleaf.save(label, [bark, crown], materials, images)


def park_trunks():
    glb = Glb("park_trunks")
    world = glb.world()
    p, n, uv, f = glb.mesh(0, world[0])
    for i, name in enumerate(["park_trunks_diff.jpg", "park_trunks_orm.png", "park_trunks_nor_gl.jpg"]):
        glb.image(i, root / name)
    parent = np.arange(len(p))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for a, b, c in f:
        ra, rb, rc = find(a), find(b), find(c)
        parent[rb] = ra
        parent[rc] = ra
    labels = np.array([find(v) for v in range(len(p))])
    owner = labels[f[:, 0]]
    groups, counts = np.unique(owner, return_counts=True)
    materials = [dict(name="bark", pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0,
                                                           baseColorFactor=[1., .81, .55, 1], roughnessFactor=.92),
                      occlusionTexture=dict(index=1), normalTexture=dict(index=2, scale=1))]
    images = ["park_trunks_diff.jpg", "park_trunks_orm.png", "park_trunks_nor_gl.jpg"]
    kept = 0
    for group in groups[np.argsort(-counts)]:
        faces = f[owner == group]
        if len(faces) < 4000 or kept == 3:
            continue
        used = np.unique(faces)
        remap = -np.ones(len(p), np.int64)
        remap[used] = np.arange(len(used))
        (part,) = grounded([(p[used], n[used], uv[used], remap[faces])])
        height = part[0][:, 1].max()
        if height < 3:
            continue
        broadleaf.save(f"park_trunk_{kept}", [part], materials, images)
        kept += 1
    if kept == 0:
        broadleaf.save("park_trunk_0", grounded([(p, n, uv, f)]), materials, images)


def thin(part, target):
    points, _, uv, faces = part
    if len(faces) <= target:
        return part
    import fast_simplification
    _, _, collapses = fast_simplification.simplify(points.astype(np.float32), faces.astype(np.int32),
                                                   1 - target / len(faces), agg=10, return_collapses=True)
    simple, triangles, mapping = fast_simplification.replay_simplification(points.astype(np.float32),
                                                                         faces.astype(np.int32), collapses)
    representative = np.zeros(len(simple), np.int64)
    representative[mapping[::-1]] = np.arange(len(mapping))[::-1]
    triangles = triangles.astype(np.int64)
    triangles = triangles[(triangles[:, 0] != triangles[:, 1]) & (triangles[:, 1] != triangles[:, 2]) &
                          (triangles[:, 2] != triangles[:, 0])]
    simple = simple.astype(np.float64)
    return simple, broadleaf.smooth_normals(simple, triangles), uv[representative], triangles


def dense_broadleaf():
    materials = [dict(name="bark", pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), baseColorFactor=[.74, .6, .47, 1],
                                                           metallicFactor=0, roughnessFactor=.9),
                      normalTexture=dict(index=2, scale=.8)),
                 dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=.45,
                      pbrMetallicRoughness=dict(baseColorTexture=dict(index=1), metallicFactor=0,
                                                roughnessFactor=.62),
                      normalTexture=dict(index=3, scale=.55))]
    images = ["broadleaf_0.png", "broadleaf_3.png", "jolcham_oak_bark_01_nor_gl.jpg", "broadleaf_4.png"]
    if not (root / "broadleaf_3.png").exists():
        broadleaf.main()
    materials[1]["pbrMetallicRoughness"]["baseColorFactor"] = [.16, .225, .15, 1]
    materials[0]["pbrMetallicRoughness"]["baseColorFactor"] = [.6, .5, .4, 1]
    for name, trunk, crown, keep, wood in (("broadleaf_dense_a", range(0, 5), range(5, 14), .55, 42000),
                                           ("broadleaf_dense_b", range(14, 17), range(17, 23), .58, 42000),
                                           ("broadleaf_mid_a", range(0, 5), range(5, 14), .2, 9000),
                                           ("broadleaf_mid_b", range(14, 17), range(17, 23), .22, 7000),
                                           ("broadleaf_far_a", range(0, 5), range(5, 14), .1, 2600),
                                           ("broadleaf_far_b", range(14, 17), range(17, 23), .11, 2200)):
        broadleaf.save(name, [thin(broadleaf.bark(trunk, wood), wood), broadleaf.leaves(crown, keep, min(.66 / np.sqrt(keep) * 1.06, 2.6))],
                       materials, images)


def headframe():
    vertices, triangles = [], []

    def beam(start, end, width):
        axis = np.subtract(end, start)
        axis /= np.linalg.norm(axis)
        side = np.cross(axis, [0., 0., 1.] if abs(axis[2]) < .9 else [1., 0., 0.])
        side *= .5 * width / np.linalg.norm(side)
        up = np.cross(axis, side)
        base = len(vertices)
        for point in (start, end):
            vertices.extend([point + side + up, point - side + up, point - side - up, point + side - up])
        for i in range(4):
            a, b = base + i, base + (i + 1) % 4
            triangles.extend([[a, b, b + 4], [a, b + 4, a + 4]])

    def corner(i, h):
        return np.array([(-5. if i % 4 in (0, 3) else 5.) - h * .22, float(h), -4. if i % 4 < 2 else 4.])

    for i in range(4):
        beam(corner(i, -4), corner(i, 55), 1.65)
        for h in range(0, 51, 10):
            beam(corner(i, h), corner(i + 1, h), 1.45)
            if h < 50:
                beam(corner(i, h), corner(i + 1, h + 10), .8)
    for z in (-4., 4.):
        beam([25., -3., z], [-9., 49., z], 1.65)
        beam([-21., 53., z], [1., 53., z], 2.4)
        beam([-16., 40., z], [5., 40., z], 2.)
    p, f = np.array(vertices), np.array(triangles)
    material = dict(name="steel", doubleSided=True, pbrMetallicRoughness=dict(
        baseColorFactor=[.075, .082, .095, 1], metallicFactor=.45, roughnessFactor=.68))
    broadleaf.save("headframe", [(p, broadleaf.smooth_normals(p, f), np.zeros((len(p), 2)), f)], [material], [])


def references():
    target = root.parent / "vegetation_hero"
    target.mkdir(exist_ok=True)
    for i, path in enumerate(sys.argv[1:6], 1):
        shutil.copyfile(path, target / f"reference_{i}{Path(path).suffix}")


if __name__ == "__main__":
    if len(sys.argv) > 4:
        references()
    birches()
    park_trunks()
    dense_broadleaf()
    headframe()
