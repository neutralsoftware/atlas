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
    wood = samples(trunk, "broadleaf_0.png", 80)
    leaves = samples(crown, "broadleaf_3.png", 16)
    wood[:, 3:] *= [0.78, 0.72, 0.64]
    cloud = np.concatenate((wood, leaves))
    points, colors = cloud[:, :3], cloud[:, 3:]
    height = float(points[:, 1].max() + 0.1)
    cx = float(0.5 * (points[:, 0].min() + points[:, 0].max()))
    cz = float(0.5 * (points[:, 2].min() + points[:, 2].max()))
    center = np.array([cx, 0.52 * height, cz])
    radii = np.maximum(np.array([
        0.5 * (points[:, 0].max() - points[:, 0].min()),
        0.5 * height,
        0.5 * (points[:, 2].max() - points[:, 2].min()),
    ]), 1e-3)
    rel = (points - center) / radii
    radial = np.linalg.norm(rel, axis=1)
    sphere_normals = rel / np.maximum(radial[:, None], 1e-6)
    size = 512
    tiles = 5
    image = np.zeros((size, size * tiles, 4), np.uint8)
    norm_image = np.zeros((size, size * tiles, 3), np.uint8)
    norm_image[:, :] = (128, 128, 255)
    vertices, normals, coords, triangles, vcolors = [], [], [], [], []
    for i in range(4):
        angle = i * np.pi / 4.0
        axis = np.array([np.cos(angle), 0.0, np.sin(angle)])
        up = np.array([0.0, 1.0, 0.0])
        facing = np.cross(axis, up)
        x, y, depth = points @ axis, points[:, 1], points @ facing
        low, high = float(x.min() - 0.1), float(x.max() + 0.1)
        u = ((x - low) / (high - low) * size).astype(int).clip(0, size - 1)
        v = ((1.0 - y / height) * size).astype(int).clip(0, size - 1)
        front = np.full((size, size), -np.inf)
        np.maximum.at(front, (v, u), depth)
        visible = depth == front[v, u]
        depth_norm = (depth[visible] - depth.min()) / max(float(depth.max() - depth.min()), 1e-3)
        shade = np.clip(0.12 + 0.52 * np.clip(radial[visible], 0.0, 1.2) + 0.34 * (y[visible] / height) + 0.12 * depth_norm, 0.12, 0.95)
        tile = image[:, i * size:(i + 1) * size]
        tile[v[visible], u[visible], :3] = np.clip(colors[visible] * shade[:, None], 0, 255)
        tile[v[visible], u[visible], 3] = 255
        sn = sphere_normals[visible]
        tnx = sn @ axis
        tny = sn @ up
        tnz = np.maximum(np.abs(sn @ facing), 0.28)
        tn = np.stack((tnx, tny, tnz), axis=1)
        tn /= np.maximum(np.linalg.norm(tn, axis=1, keepdims=True), 1e-6)
        ntile = norm_image[:, i * size:(i + 1) * size]
        ntile[v[visible], u[visible]] = np.clip((tn * 0.5 + 0.5) * 255.0, 0, 255).astype(np.uint8)
        for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
            vertices.append(axis * (high if a else low) + [0.0, b * height, 0.0])
            normal = axis * (a - 0.5) + [0.0, 0.55 + b * 0.35, 0.0] + facing * 0.2
            normals.append(normal / np.linalg.norm(normal))
            coords.append(((i + a) / tiles, 1.0 - b))
            vcolors.append((0.74, 0.94, 1.0, 1.0) if b else (0.28, 0.88, 1.0, 1.0))
        triangles.extend(np.array([[0, 1, 2], [0, 2, 3]]) + 4 * i)
    x_min, x_max = float(points[:, 0].min() - 0.1), float(points[:, 0].max() + 0.1)
    z_min, z_max = float(points[:, 2].min() - 0.1), float(points[:, 2].max() + 0.1)
    u = ((points[:, 0] - x_min) / (x_max - x_min) * size).astype(int).clip(0, size - 1)
    v = ((points[:, 2] - z_min) / (z_max - z_min) * size).astype(int).clip(0, size - 1)
    top = np.full((size, size), -np.inf)
    np.maximum.at(top, (v, u), points[:, 1])
    visible = points[:, 1] == top[v, u]
    shade = np.clip(0.28 + 0.42 * np.clip(radial[visible], 0.0, 1.2) + 0.34 * (points[visible, 1] / height), 0.24, 0.95)
    tile = image[:, 4 * size:5 * size]
    tile[v[visible], u[visible], :3] = np.clip(colors[visible] * shade[:, None], 0, 255)
    tile[v[visible], u[visible], 3] = 255
    sn = sphere_normals[visible]
    tn = np.stack((sn[:, 0], -sn[:, 2], np.maximum(sn[:, 1], 0.35)), axis=1)
    tn /= np.maximum(np.linalg.norm(tn, axis=1, keepdims=True), 1e-6)
    ntile = norm_image[:, 4 * size:5 * size]
    ntile[v[visible], u[visible]] = np.clip((tn * 0.5 + 0.5) * 255.0, 0, 255).astype(np.uint8)
    cap_y = 0.68 * height
    base_idx = len(vertices)
    for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
        px = x_max if a else x_min
        pz = z_max if b else z_min
        vertices.append(np.array([px, cap_y - 0.14 * height, pz]))
        normal = np.array([(a - 0.5) * 0.55, 0.8, (b - 0.5) * 0.55])
        normals.append(normal / np.linalg.norm(normal))
        coords.append(((4 + a) / tiles, b))
        vcolors.append((0.52, 0.90, 1.0, 1.0))
    vertices.append(np.array([cx, 0.92 * height, cz]))
    normals.append(np.array([0.0, 1.0, 0.0]))
    coords.append((4.5 / tiles, 0.5))
    vcolors.append((0.84, 0.95, 1.0, 1.0))
    triangles.extend(np.array([[0, 4, 1], [1, 4, 3], [3, 4, 2], [2, 4, 0]]) + base_idx)
    filename = name + ".png"
    nor_filename = name + "_nor.png"
    subprocess.run(["magick", "-size", f"{size * tiles}x{size}", "-depth", "8", "rgba:-",
                    "-channel", "A", "-morphology", "Close", "Disk:1", "+channel",
                    "-background", "#2a3a1d", "-alpha", "background", "PNG32:" + str(broadleaf.root / filename)],
                   input=image.tobytes(), check=True)
    subprocess.run(["magick", "-size", f"{size * tiles}x{size}", "-depth", "8", "rgb:-",
                    "PNG24:" + str(broadleaf.root / nor_filename)],
                   input=norm_image.tobytes(), check=True)
    material = dict(name="leaves", doubleSided=True, alphaMode="MASK", alphaCutoff=0.38,
                    pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0,
                                             baseColorFactor=[0.068, 0.102, 0.058, 1], roughnessFactor=0.72),
                    normalTexture=dict(index=1, scale=1.0))
    broadleaf.save(name, [tuple(map(np.array, (vertices, normals, coords, triangles, vcolors)))], [material], [filename, nor_filename])


def main():
    bake("crown_a", range(5), range(5, 14))
    bake("crown_b", range(14, 17), range(17, 23))


if __name__ == "__main__":
    main()
