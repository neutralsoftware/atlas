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
    subprocess.run(["magick", str(root / "birch_bark.png"), "-modulate", "102,78",
                    "-sigmoidal-contrast", "3,50%", "-level", "0%,98%",
                    str(root / "birch_bark.png")], check=True)
    tidy(root / "birch_leaves.png")
    materials = [dict(name="bark", pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), baseColorFactor=[.86, .83, .78, 1],
                                                           metallicFactor=0, roughnessFactor=.88),
                      normalTexture=dict(index=1, scale=1.05)),
                 dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=.45,
                      pbrMetallicRoughness=dict(baseColorTexture=dict(index=2), baseColorFactor=[.16, .24, .11, 1],
                                                metallicFactor=0, roughnessFactor=.46),
                      normalTexture=dict(index=3, scale=.55))]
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
                                                           baseColorFactor=[.85, .78, .68, 1], roughnessFactor=.88),
                      normalTexture=dict(index=1, scale=1.0))]
    images = ["park_trunks_diff.jpg", "park_trunks_nor_gl.jpg"]
    kept = 0
    for group in groups[np.argsort(-counts)]:
        faces = f[owner == group]
        if len(faces) < 4000 or kept == 3:
            continue
        used = np.unique(faces)
        remap = -np.ones(len(p), np.int64)
        remap[used] = np.arange(len(used))
        (part,) = grounded([(p[used], n[used], uv[used], remap[faces])])
        pp, pn, puv, pf = part
        tri_pts = pp[pf]
        tri_y = tri_pts[:, :, 1].mean(axis=1)
        e1 = tri_pts[:, 1] - tri_pts[:, 0]
        e2 = tri_pts[:, 2] - tri_pts[:, 0]
        fn = np.cross(e1, e2)
        fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12)
        keep_mask = ~((tri_y < 0.35) & (np.abs(fn[:, 1]) > 0.65))
        pf = pf[keep_mask]
        if len(pf) < 500:
            continue
        used2 = np.unique(pf)
        remap2 = -np.ones(len(pp), np.int64)
        remap2[used2] = np.arange(len(used2))
        (part,) = grounded([(pp[used2], pn[used2], puv[used2], remap2[pf])])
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
    materials[1]["pbrMetallicRoughness"]["baseColorFactor"] = [.086, .130, .066, 1]
    materials[1]["pbrMetallicRoughness"]["roughnessFactor"] = .46
    materials[0]["pbrMetallicRoughness"]["baseColorFactor"] = [.6, .5, .4, 1]
    for name, trunk, crown, keep, wood in (("broadleaf_dense_a", range(0, 5), range(5, 14), .20, 7500),
                                           ("broadleaf_dense_b", range(14, 17), range(17, 23), .22, 7500),
                                           ("broadleaf_mid_a", range(0, 5), range(5, 14), .085, 2600),
                                           ("broadleaf_mid_b", range(14, 17), range(17, 23), .095, 2600),
                                           ("broadleaf_far_a", range(0, 5), range(5, 14), .040, 900),
                                           ("broadleaf_far_b", range(14, 17), range(17, 23), .045, 900)):
        broadleaf.save(name, [thin(broadleaf.bark(trunk, wood), wood), broadleaf.leaves(crown, keep, min(.74 / np.sqrt(keep) * 1.18, 2.8))],
                       materials, images)


def hero_wood_props():
    for src, dst, target in (("root_cluster_01", "hero_root_cluster", 12000),
                             ("dead_tree_trunk_02_single", "hero_dead_trunk", 8000),
                             ("tree_stump_01_single", "hero_tree_stump", 5000)):
        path = root / f"{src}.gltf"
        if not path.exists():
            continue
        doc = json.loads(path.read_text())
        blob = memoryview((root / doc["buffers"][0]["uri"]).read_bytes())

        def read_acc(index):
            acc = doc["accessors"][index]
            view = doc["bufferViews"][acc["bufferView"]]
            kind = kinds[acc["componentType"]]
            width = widths[acc["type"]]
            start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
            stride = view.get("byteStride", np.dtype(kind).itemsize * width)
            raw = np.frombuffer(blob, np.uint8, acc["count"] * stride, start)
            rows = raw.reshape(acc["count"], stride)[:, :np.dtype(kind).itemsize * width]
            return np.ascontiguousarray(rows).view(kind).reshape(acc["count"], width).astype(
                np.float64 if kind == np.float32 else np.int64)

        prim = doc["meshes"][0]["primitives"][0]
        attrs = prim["attributes"]
        p = read_acc(attrs["POSITION"])
        n = read_acc(attrs["NORMAL"])
        uv = read_acc(attrs["TEXCOORD_0"])
        f = read_acc(prim["indices"]).reshape(-1, 3)
        part = thin((p, n, uv, f), target)
        images = [img["uri"] for img in doc["images"]]
        broadleaf.save(dst, [part], doc["materials"], images)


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

    def wheel(center_x, center_y, center_z, radius, thickness):
        segs = 14
        for i in range(segs):
            a0 = 2.0 * np.pi * i / segs
            a1 = 2.0 * np.pi * (i + 1) / segs
            p0 = np.array([center_x + radius * np.cos(a0), center_y + radius * np.sin(a0), center_z])
            p1 = np.array([center_x + radius * np.cos(a1), center_y + radius * np.sin(a1), center_z])
            beam(p0, p1, thickness)
            if i % 2 == 0:
                beam([center_x, center_y, center_z], p0, thickness * 0.65)

    for i in range(4):
        beam(corner(i, -4), corner(i, 58), 1.45)
        for h in range(0, 56, 8):
            beam(corner(i, h), corner(i + 1, h), 1.15)
            if h < 54:
                beam(corner(i, h), corner(i + 1, h + 8), .62)
                beam(corner(i + 1, h), corner(i, h + 8), .52)
    for z in (-4., 4.):
        beam([28., -3., z], [-10., 52., z], 1.5)
        beam([14., -3., z], [-4., 36., z], .75)
        beam([21., 10., z], [0., 16., z], .7)
        beam([12., 24., z], [-3., 30., z], .65)
        beam([-22., 56., z], [3., 56., z], 1.8)
        beam([-20., 50., z], [2., 50., z], 1.35)
        beam([-17., 39., z], [6., 39., z], 1.65)
        beam([-20., 50., z], [-22., 56., z], 1.1)
        beam([2., 50., z], [3., 56., z], 1.1)
        wheel(-11.5, 59.5, z * 0.65, 4.6, .68)
    for x in (-20., -14., -8., -2., 2.):
        beam([x, 50., -4.], [x, 50., 4.], .85)
    beam([-11.5, 59.5, -4.], [-11.5, 59.5, 4.], .95)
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
    hero_wood_props()
    headframe()
