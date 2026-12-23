import hashlib
import json
import struct
import subprocess
from pathlib import Path

import fast_simplification
import numpy as np

from cutout import crown_occlusion, tidy

root = Path(__file__).resolve().parents[1] / "resources/private/woodland"
source = root / "realistic_trees.glb"
url = ("https://huggingface.co/datasets/allenai/objaverse/resolve/main/"
       "glbs/000-140/b5b506fc4f5d4af9b546283bdf0c6a15.glb")
if not source.exists():
    part = source.with_suffix(".part")
    subprocess.run(["curl", "-fsSL", "--retry", "3", "-A", "Atlas-Twin-Rivers", url, "-o", str(part)],
                   check=True)
    part.replace(source)

data = source.read_bytes()
size = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + size])
blob = memoryview(data)[28 + size:]
kinds = {5126: np.float32, 5125: np.uint32, 5123: np.uint16}
widths = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def read(index):
    accessor = doc["accessors"][index]
    view = doc["bufferViews"][accessor["bufferView"]]
    kind = kinds[accessor["componentType"]]
    width = widths[accessor["type"]]
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    stride = view.get("byteStride", np.dtype(kind).itemsize * width)
    raw = np.frombuffer(blob, np.uint8, accessor["count"] * stride, start)
    rows = raw.reshape(accessor["count"], stride)[:, :np.dtype(kind).itemsize * width]
    return np.ascontiguousarray(rows).view(kind).reshape(accessor["count"], width).astype(
        np.float64 if kind == np.float32 else np.int64)


def gather(meshes):
    positions, normals, coords, indices = [], [], [], []
    offset = 0
    for mesh in meshes:
        primitive = doc["meshes"][mesh]["primitives"][0]
        attributes = primitive["attributes"]
        p = read(attributes["POSITION"])
        positions.append(p)
        normals.append(read(attributes["NORMAL"]))
        coords.append(read(attributes["TEXCOORD_0"]))
        indices.append(read(primitive["indices"]).reshape(-1, 3) + offset)
        offset += len(p)
    return (np.concatenate(positions), np.concatenate(normals), np.concatenate(coords),
            np.concatenate(indices))


def smooth_normals(positions, faces):
    a, b, c = (positions[faces[:, i]] for i in range(3))
    face = np.cross(b - a, c - a)
    normals = np.zeros_like(positions)
    for i in range(3):
        np.add.at(normals, faces[:, i], face)
    length = np.linalg.norm(normals, axis=1, keepdims=True)
    return normals / np.maximum(length, 1e-12)


def bark(meshes, target):
    positions, normals, coords, faces = gather(meshes)
    _, first, weld = np.unique(np.round(positions / 1e-4).astype(np.int64), axis=0,
                               return_index=True, return_inverse=True)
    weld = weld.ravel()
    positions, coords, faces = positions[first], coords[first], weld[faces]
    faces = faces[(faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 2] != faces[:, 0])]
    parent = np.arange(len(positions))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for a, b, c in faces:
        ra, rb, rc = find(a), find(b), find(c)
        parent[rb] = ra
        parent[rc] = ra
    owner = np.array([find(v) for v in faces[:, 0]])
    a, b, c = (positions[faces[:, i]] for i in range(3))
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1)
    groups, inverse = np.unique(owner, return_inverse=True)
    totals = np.zeros(len(groups))
    np.add.at(totals, inverse, area)
    order = np.argsort(-totals)
    kept = np.zeros(len(groups), bool)
    kept[order[np.cumsum(totals[order]) <= totals.sum() * .86]] = True
    kept[order[0]] = True
    faces = faces[kept[inverse]]
    reduction = 1 - target / len(faces)
    _, _, collapses = fast_simplification.simplify(
        positions.astype(np.float32), faces.astype(np.int32), reduction, agg=8, return_collapses=True)
    points, triangles, mapping = fast_simplification.replay_simplification(
        positions.astype(np.float32), faces.astype(np.int32), collapses)
    representative = np.zeros(len(points), np.int64)
    representative[mapping[::-1]] = np.arange(len(mapping))[::-1]
    uv = coords[representative]
    triangles = triangles.astype(np.int64)
    keep = (triangles[:, 0] != triangles[:, 1]) & (triangles[:, 1] != triangles[:, 2]) & (
        triangles[:, 2] != triangles[:, 0])
    triangles = triangles[keep]
    return points.astype(np.float64), smooth_normals(points.astype(np.float64), triangles), uv, triangles


def leaves(meshes, keep, growth):
    positions, normals, coords, faces = gather(meshes)
    parent = np.arange(len(positions))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for a, b, c in faces:
        ra, rb, rc = find(a), find(b), find(c)
        parent[rb] = ra
        parent[rc] = ra
    roots = np.array([find(v) for v in range(len(positions))])
    owner = roots[faces[:, 0]]
    unique, inverse = np.unique(owner, return_inverse=True)
    digest = np.array([int(hashlib.md5(str(int(u)).encode()).hexdigest()[:8], 16) for u in unique])
    selected = (digest / 0xffffffff) < keep
    chosen = faces[selected[inverse]]
    used = np.unique(chosen)
    remap = -np.ones(len(positions), np.int64)
    remap[used] = np.arange(len(used))
    centroid = np.zeros((len(unique), 3))
    counts = np.zeros(len(unique))
    np.add.at(centroid, inverse, positions[faces].mean(axis=1))
    np.add.at(counts, inverse, 1)
    centroid /= counts[:, None]
    vertex_owner = np.zeros(len(positions), np.int64)
    vertex_owner[faces.ravel()] = np.repeat(inverse, 3)
    center = centroid[vertex_owner[used]]
    grown = center + (positions[used] - center) * growth
    return grown, normals[used], coords[used], remap[chosen], vertex_owner[used]


def save(name, parts, materials, images):
    out = bytearray()
    views, accessors, primitives = [], [], []

    def store(array, kind, component):
        start = len(out)
        out.extend(array.astype(np.uint32 if component == 5125 else np.float32).tobytes())
        while len(out) % 4:
            out.append(0)
        views.append(dict(buffer=0, byteOffset=start, byteLength=array.nbytes if component == 5125
                          else array.astype(np.float32).nbytes))
        flat = array.reshape(len(array), -1)
        accessors.append(dict(bufferView=len(views) - 1, componentType=component, count=len(array),
                              type=kind, min=flat.min(axis=0).tolist(), max=flat.max(axis=0).tolist()))
        return len(accessors) - 1

    for material, (positions, normals, coords, faces, *groups) in enumerate(parts):
        attributes = dict(POSITION=store(positions, "VEC3", 5126), NORMAL=store(normals, "VEC3", 5126),
                          TEXCOORD_0=store(coords, "VEC2", 5126))
        if materials[material].get("alphaMode") == "MASK":
            custom = groups[0] if groups else None
            if custom is not None and isinstance(custom, np.ndarray) and custom.ndim == 2 and custom.shape[1] == 4:
                attributes["COLOR_0"] = store(custom, "VEC4", 5126)
            else:
                attributes["COLOR_0"] = store(np.array(crown_occlusion(positions.tolist(), custom.tolist() if custom is not None else None)), "VEC4", 5126)
        indices = store(faces.reshape(-1, 1).astype(np.uint32), "SCALAR", 5125)
        primitives.append(dict(attributes=attributes, material=material, indices=indices))
    result = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
                  meshes=[dict(primitives=primitives)], materials=materials, accessors=accessors,
                  bufferViews=views, buffers=[dict(uri=name + ".bin", byteLength=len(out))],
                  textures=[dict(source=i) for i in range(len(images))],
                  images=[dict(uri=path) for path in images])
    (root / (name + ".bin")).write_bytes(out)
    (root / (name + ".gltf")).write_text(json.dumps(result))
    print(name, [len(p[3]) for p in parts], flush=True)


def main():
    for i, image in enumerate(doc["images"]):
        view = doc["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        (root / f"broadleaf_{i}.png").write_bytes(blob[start:start + view["byteLength"]])
        if i == 3:
            tidy(root / f"broadleaf_{i}.png")
    (root / "broadleaf_credit.json").write_text(json.dumps(doc["asset"]["extras"], indent=2))

    materials = [dict(name="bark", pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), baseColorFactor=[.74, .6, .47, 1], metallicFactor=0,
                                                           roughnessFactor=.9),
                      normalTexture=dict(index=2, scale=.8)),
                 dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=.45,
                      pbrMetallicRoughness=dict(baseColorTexture=dict(index=1), metallicFactor=0,
                                                roughnessFactor=.62),
                      normalTexture=dict(index=3, scale=.55))]
    images = ["broadleaf_0.png", "broadleaf_3.png", "jolcham_oak_bark_01_nor_gl.jpg", "broadleaf_4.png"]
    for name, trunk, crown, target, keep in (("broadleaf_a", range(0, 5), range(5, 14), 30000, .3),
                                             ("broadleaf_b", range(14, 17), range(17, 23), 22000, .32)):
        save(name, [bark(trunk, target), leaves(crown, keep, min(.66 / np.sqrt(keep), 1.25))], materials, images)


if __name__ == "__main__":
    main()
