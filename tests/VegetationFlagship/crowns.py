import subprocess

import numpy as np

import broadleaf


def samples(meshes, texture, repeats):
    points, _, uv, faces = broadleaf.gather(meshes)
    raw = subprocess.check_output(["magick", str(broadleaf.root / texture), "-resize", "1024x1024!",
                                   "-depth", "8", "rgba:-"])
    atlas = np.frombuffer(raw, np.uint8).reshape(1024, 1024, 4)
    rng = np.random.default_rng(71)
    parts = []
    for _ in range(repeats):
        weights = rng.dirichlet([1, 1, 1], len(faces))
        coords = np.einsum("ij,ijk->ik", weights, uv[faces])
        u, v = ((coords % 1) * 1024).astype(int).T
        colors = atlas[v, u]
        valid = colors[:, 3] >= 115
        positions = np.einsum("ij,ijk->ik", weights[valid], points[faces[valid]])
        parts.append(np.column_stack((positions, colors[valid, :3])))
    return np.concatenate(parts)


def bake(name, trunk, crown):
    wood = samples(trunk, "broadleaf_0.png", 2)
    leaves = samples(crown, "broadleaf_3.png", 5)
    wood[:, 3:] *= [.8, .74, .66]
    cloud = np.concatenate((wood, leaves))
    points, colors = cloud[:, :3], cloud[:, 3:]
    size = 256
    image = np.zeros((size, size * 3, 4), np.uint8)
    vertices, normals, coords, triangles = [], [], [], []
    for i, angle in enumerate(np.arange(3) * np.pi / 3):
        axis = np.array([np.cos(angle), 0, np.sin(angle)])
        facing = np.cross(axis, [0, 1, 0])
        x, y, depth = points @ axis, points[:, 1], points @ facing
        low, high = x.min() - .1, x.max() + .1
        height = y.max() + .1
        u = ((x - low) / (high - low) * size).astype(int)
        v = ((1 - y / height) * size).astype(int).clip(0, size - 1)
        front = np.full((size, size), -np.inf)
        np.maximum.at(front, (v, u), depth)
        visible = depth == front[v, u]
        shade = np.clip(.52 + .42 * y[visible] / height + .075 * depth[visible], .38, 1.1)
        tile = image[:, i * size:(i + 1) * size]
        tile[v[visible], u[visible], :3] = np.clip(colors[visible] * shade[:, None], 0, 255)
        tile[v[visible], u[visible], 3] = 255
        for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
            vertices.append(axis * (high if a else low) + [0, b * height, 0])
            normal = axis * (a - .5) + [0, .65 + b * .3, 0]
            normals.append(normal / np.linalg.norm(normal))
            coords.append(((i + a) / 3, 1 - b))
        triangles.extend(np.array([[0, 1, 2], [0, 2, 3]]) + 4 * i)
    filename = name + ".png"
    subprocess.run(["magick", "-size", f"{size * 3}x{size}", "-depth", "8", "rgba:-",
                    "-background", "#415229", "-alpha", "background", "PNG32:" + str(broadleaf.root / filename)],
                   input=image.tobytes(), check=True)
    material = dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=.38,
                    pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0,
                                             baseColorFactor=[.23, .32, .21, 1], roughnessFactor=.85))
    broadleaf.save(name, [tuple(map(np.array, (vertices, normals, coords, triangles)))], [material], [filename])


def main():
    bake("crown_a", range(5), range(5, 14))
    bake("crown_b", range(14, 17), range(17, 23))


if __name__ == "__main__":
    main()
