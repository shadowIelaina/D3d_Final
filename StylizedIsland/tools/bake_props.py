#!/usr/bin/env python3
"""bake_props.py — 把 glb 道具模型离线烘焙成引擎自用的紧凑二进制 assets/props.siprop。

为什么离线烘焙：
  · 运行时不引入任何 glTF 解析器（工程零第三方依赖），只读一个顺序二进制；
  · glb 里的 baseColorFactor / COLOR_0(AO) / roughness / emissive 在这里折进顶点属性，
    运行时只需一个 48 字节/顶点的 PropVertex，光照仍走统一的 StylizedLighting.hlsl。

用法：
  python tools/bake_props.py                # 按脚本内 PROPS 清单烘焙 -> assets/props.siprop
  python tools/bake_props.py --list         # 只打印清单与源文件是否存在

二进制格式（全部小端）：
  char   magic[8] = "SIPROP1\\n"
  u32    version = 1
  u32    propCount
  prop:
    u32  nameLen; char name[nameLen]      (UTF-8, 无结尾 0)
    u32  vertexCount
    u32  indexCount
    f32  bboxMin[3], bboxMax[3]           (烘焙后坐标：底面 y=0，XZ 包围盒中心在原点)
    vertex[vertexCount]                   (48B: pos3 nrm3 color4 extra2 + pad2)
    u32  index[indexCount]

顶点布局（与 src/scene/Props.h 的 PropVertex 一致）：
  position  float3
  normal    float3
  color     float4   rgb = 显示色 albedo（材质基色 × 顶点色 AO），a = Ramp LUT 行号（0 = Cel）
  extra     float2   x = roughness，y = 自发光强度（0..1）
"""
import argparse
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
DEFAULT_OUT = os.path.join(PROJECT, "assets", "props.siprop")

# 资源目录（工程位于 <作业>/第二版/D3d_Final/StylizedIsland，素材在 <作业>/资源/场景素材；可用 --assets 覆盖）
DEFAULT_ASSETS = os.path.abspath(os.path.join(PROJECT, "..", "..", "..", "资源", "场景素材"))

# ── 烘焙清单 ──────────────────────────────────────────────────────────────
# (名字, 相对 资源/场景素材 的路径, 统一缩放, 备注)
# 只有 SakuraRally（MIT，纯色材质、无贴图、低模、顶点色 AO）与 Quaternius（CC0）可用：
# KayKit 系列是单张图集贴图，本工程没有 albedo 贴图管线，故不纳入。
PROPS = [
    # 地标与建筑感道具（SakuraRally · MIT）
    ("torii_large", "SakuraRally_MIT/assets/models/props/torii_large.glb", 1.0),
    ("torii_small", "SakuraRally_MIT/assets/models/props/torii_small.glb", 1.0),
    ("shrine", "SakuraRally_MIT/assets/models/props/shrine.glb", 1.0),
    ("hokora", "SakuraRally_MIT/assets/models/props/hokora.glb", 1.0),
    ("stone_lantern", "SakuraRally_MIT/assets/models/props/stone_lantern.glb", 1.0),
    ("jizo", "SakuraRally_MIT/assets/models/props/jizo.glb", 1.0),
    ("water_well", "SakuraRally_MIT/assets/models/props/water_well.glb", 1.0),
    ("bench", "SakuraRally_MIT/assets/models/props/bench.glb", 1.0),
    ("fence_wood", "SakuraRally_MIT/assets/models/props/fence_wood.glb", 1.0),
    ("stone_wall", "SakuraRally_MIT/assets/models/props/stone_wall.glb", 1.0),
    ("flag_pole", "SakuraRally_MIT/assets/models/props/flag_pole.glb", 1.0),
    ("log", "SakuraRally_MIT/assets/models/props/log.glb", 1.0),
    ("stump", "SakuraRally_MIT/assets/models/props/stump.glb", 1.0),
    ("hay_bale_round", "SakuraRally_MIT/assets/models/props/hay_bale_round.glb", 1.0),
    ("sakura_a", "SakuraRally_MIT/assets/models/props/sakura_a.glb", 1.0),
    ("pine_a", "SakuraRally_MIT/assets/models/props/pine_a.glb", 1.0),
    ("reeds", "SakuraRally_MIT/assets/models/props/reeds.glb", 1.0),
    ("bamboo_clump", "SakuraRally_MIT/assets/models/props/bamboo_clump.glb", 1.0),
    ("flowers_patch", "SakuraRally_MIT/assets/models/props/flowers_patch.glb", 1.0),
    ("shed", "SakuraRally_MIT/assets/models/props/shed.glb", 1.0),
    ("kura", "SakuraRally_MIT/assets/models/props/kura.glb", 1.0),
    ("farmhouse_a", "SakuraRally_MIT/assets/models/props/farmhouse_a.glb", 1.0),
    # 木拱桥（Quaternius · CC0，纯色材质）
    ("small_bridge", "CC0_PolyPizza_Quaternius/small_bridge.glb", 1.0),
]

# 材质名 → 粗糙度（未列出的用 0.82）。高光块只对金属/水面类略微可见，其余基本哑光。
ROUGHNESS = {
    "Metal_Dark": 0.45, "Gold": 0.40, "Galvanized": 0.45, "Metal": 0.45, "White": 0.60,
    "Water": 0.25, "Roof_Tile": 0.62, "Roof_Copper": 0.60, "Roof_Ridge": 0.62,
    "Wood": 0.80, "Wood_Dark": 0.82, "Wood_Pale": 0.80, "Wood_Weathered": 0.86, "Wood_Cut": 0.86,
    "Bark": 0.86, "Bark_Sakura": 0.86, "Bark_Pine": 0.86,
    "Stone": 0.86, "Stone_Dark": 0.86, "Rock": 0.84, "Rock_Dark": 0.84, "Concrete": 0.86,
    "Plaster": 0.88, "Shoji": 0.88, "Paper_White": 0.90, "Lantern_Paper": 0.70,
    "Vermilion": 0.78, "Ink": 0.70, "Cloth_Red": 0.90, "Banner_Pink": 0.90, "Rope": 0.90,
    "Moss": 0.92, "Grass": 0.92, "Grass_Reed": 0.92, "Grass_Cattail": 0.90,
    "Foliage_Bamboo": 0.88, "Leaves_Bamboo": 0.90, "Needle_Pine": 0.90,
    "Blossom": 0.90, "Blossom_Pale": 0.90, "Blossom_Deep": 0.90, "Blossom_Flower": 0.90,
    "Hay": 0.92, "Straw": 0.92, "Hay_Wrap": 0.80,
}
DEFAULT_ROUGHNESS = 0.82

# 全局色板修正：把个别材质往当前画面色板拉一点（可留空）
COLOR_TWEAK = {
    # 金属金偏橘，压一点饱和免得像塑料
    "Gold": (1.0, 0.96, 0.90),
    # 朱红略降饱和，融入当前偏柔和的环境色
    "Vermilion": (0.98, 0.96, 0.96),
}


# ── glb 解析 ──────────────────────────────────────────────────────────────
COMPONENT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}


def load_glb(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, _version, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF":
        raise ValueError("not a GLB: %s" % path)
    off = 12
    gltf = None
    blob = b""
    while off < min(length, len(data)):
        clen, ctype = struct.unpack_from("<II", data, off)
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A:
            gltf = json.loads(chunk.decode("utf-8"))
        elif ctype == 0x004E4942:
            blob = chunk
        off += 8 + clen
    return gltf, blob


def read_accessor(gltf, blob, idx):
    acc = gltf["accessors"][idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    fmt, size = COMPONENT[acc["componentType"]]
    n = NCOMP[acc["type"]]
    count = acc["count"]
    stride = bv.get("byteStride") or size * n
    base = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    out = []
    if stride == size * n:
        raw = struct.unpack_from("<%d%s" % (count * n, fmt), blob, base)
        if n == 1:
            return list(raw)
        return [tuple(raw[i * n:(i + 1) * n]) for i in range(count)]
    for i in range(count):
        vals = struct.unpack_from("<%d%s" % (n, fmt), blob, base + i * stride)
        out.append(vals[0] if n == 1 else vals)
    return out


def norm_color(acc, vals):
    """把 COLOR_0 归一化到 0..1（支持 ushort/ubyte/float，VEC3/VEC4）。"""
    ct = acc["componentType"]
    scale = {5123: 1.0 / 65535.0, 5121: 1.0 / 255.0}.get(ct, 1.0)
    out = []
    for v in vals:
        if not isinstance(v, tuple):
            v = (v, v, v, 1.0)
        r, g, b = v[0] * scale, v[1] * scale, v[2] * scale
        a = (v[3] * scale) if len(v) > 3 else 1.0
        out.append((r, g, b, a))
    return out


def mat_identity():
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]


def mat_mul(a, b):
    r = [0.0] * 16
    for c in range(4):
        for rr in range(4):
            s = 0.0
            for k in range(4):
                s += a[k * 4 + rr] * b[c * 4 + k]
            r[c * 4 + rr] = s
    return r


def node_matrix(node):
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", [0, 0, 0])
    q = node.get("rotation", [0, 0, 0, 1])
    s = node.get("scale", [1, 1, 1])
    x, y, z, w = q
    m = [
        1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
        2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
        2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
        0, 0, 0, 1,
    ]
    for c in range(3):
        for rr in range(3):
            m[c * 4 + rr] *= s[c]
    m[12], m[13], m[14] = t
    return m


def xform(m, p):
    x, y, z = p
    return (
        m[0] * x + m[4] * y + m[8] * z + m[12],
        m[1] * x + m[5] * y + m[9] * z + m[13],
        m[2] * x + m[6] * y + m[10] * z + m[14],
    )


def xform_dir(m, p):
    x, y, z = p
    return (
        m[0] * x + m[4] * y + m[8] * z,
        m[1] * x + m[5] * y + m[9] * z,
        m[2] * x + m[6] * y + m[10] * z,
    )


def norm3(v):
    l = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) ** 0.5
    if l < 1e-9:
        return (0.0, 1.0, 0.0)
    return (v[0] / l, v[1] / l, v[2] / l)


def bake_prop(path, scale=1.0):
    """返回 (verts, indices, stats)。verts 为 (pos, nrm, rgba, extra) 元组列表。"""
    gltf, blob = load_glb(path)
    nodes = gltf.get("nodes", [])
    mats = gltf.get("materials", [])
    scenes = gltf.get("scenes", [])
    roots = scenes[gltf.get("scene", 0)]["nodes"] if scenes else list(range(len(nodes)))

    verts = []
    indices = []

    def emit(mesh_node_matrix, prim):
        attrs = prim["attributes"]
        pos = read_accessor(gltf, blob, attrs["POSITION"])
        nrm = read_accessor(gltf, blob, attrs["NORMAL"]) if "NORMAL" in attrs else None
        col = None
        if "COLOR_0" in attrs:
            acc = gltf["accessors"][attrs["COLOR_0"]]
            col = norm_color(acc, read_accessor(gltf, blob, attrs["COLOR_0"]))

        base = (0.82, 0.82, 0.82)
        rough = DEFAULT_ROUGHNESS
        emissive = 0.0
        mname = ""
        if "material" in prim:
            mat = mats[prim["material"]]
            mname = mat.get("name", "")
            pbr = mat.get("pbrMetallicRoughness", {})
            f = pbr.get("baseColorFactor", [1, 1, 1, 1])
            base = (f[0], f[1], f[2])
            rough = ROUGHNESS.get(mname, DEFAULT_ROUGHNESS)
            if "emissiveFactor" in mat:
                ef = mat["emissiveFactor"]
                emissive = max(ef) if isinstance(ef, list) else float(ef)
                emissive = max(0.0, min(1.0, emissive))
            tw = COLOR_TWEAK.get(mname)
            if tw:
                base = (base[0] * tw[0], base[1] * tw[1], base[2] * tw[2])

        first = len(verts)
        for i, p in enumerate(pos):
            wp = xform(mesh_node_matrix, p)
            wn = norm3(xform_dir(mesh_node_matrix, nrm[i])) if nrm is not None else (0.0, 1.0, 0.0)
            ao = 1.0
            if col is not None:
                c = col[i]
                ao = 0.6 * c[0] + 0.3 * c[1] + 0.1 * c[2]
                ao = max(0.35, min(1.0, ao))
            rgb = (min(1.0, base[0] * ao), min(1.0, base[1] * ao), min(1.0, base[2] * ao))
            verts.append((wp, wn, (rgb[0], rgb[1], rgb[2], 0.0), (rough, emissive)))

        idx = read_accessor(gltf, blob, prim["indices"]) if "indices" in prim else list(range(len(pos)))
        for k in range(0, len(idx) - 2, 3):
            indices.extend((first + idx[k], first + idx[k + 1], first + idx[k + 2]))

    def walk(ni, parent, depth=0):
        if depth > 32:
            return
        node = nodes[ni]
        m = mat_mul(parent, node_matrix(node))
        if "mesh" in node:
            for prim in gltf["meshes"][node["mesh"]].get("primitives", []):
                if prim.get("mode", 4) == 4:
                    emit(m, prim)
        for ch in node.get("children", []):
            walk(ch, m, depth + 1)

    for r in roots:
        walk(r, mat_identity())

    # 缩放 + 重定位：XZ 包围盒中心归零、底面 y = 0
    lo = [1e30, 1e30, 1e30]
    hi = [-1e30, -1e30, -1e30]
    for p, _, _, _ in verts:
        for k in range(3):
            v = p[k] * scale
            lo[k] = min(lo[k], v)
            hi[k] = max(hi[k], v)
    cx = (lo[0] + hi[0]) * 0.5
    cz = (lo[2] + hi[2]) * 0.5
    out = []
    for p, n, c, e in verts:
        out.append(((p[0] * scale - cx, p[1] * scale - lo[1], p[2] * scale - cz), n, c, e))
    lo = [lo[0] - cx, 0.0, lo[2] - cz]
    hi = [hi[0] - cx, hi[1] - lo[1], hi[2] - cz]
    stats = {
        "verts": len(out),
        "tris": len(indices) // 3,
        "min": lo,
        "max": hi,
    }
    return out, indices, stats


def write_binary(out_path, baked):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(b"SIPROP1\n")
        f.write(struct.pack("<II", 1, len(baked)))
        for name, verts, indices, stats in baked:
            nb = name.encode("utf-8")
            f.write(struct.pack("<I", len(nb)))
            f.write(nb)
            f.write(struct.pack("<II", len(verts), len(indices)))
            f.write(struct.pack("<6f", *stats["min"], *stats["max"]))
            buf = bytearray()
            for p, n, c, e in verts:
                buf += struct.pack("<3f3f4f2f2f", p[0], p[1], p[2], n[0], n[1], n[2],
                                   c[0], c[1], c[2], c[3], e[0], e[1], 0.0, 0.0)
            f.write(buf)
            f.write(struct.pack("<%dI" % len(indices), *indices))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", default=DEFAULT_ASSETS, help="资源/场景素材 目录")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()

    if args.list:
        for name, rel, scale in PROPS:
            full = os.path.join(args.assets, rel)
            print("%-16s %-6s %s" % (name, "OK" if os.path.exists(full) else "MISSING", rel))
        return 0

    baked = []
    total_v = total_t = 0
    for name, rel, scale in PROPS:
        full = os.path.join(args.assets, rel)
        if not os.path.exists(full):
            print("!! missing %s (%s)" % (name, rel))
            continue
        verts, indices, stats = bake_prop(full, scale)
        baked.append((name, verts, indices, stats))
        total_v += stats["verts"]
        total_t += stats["tris"]
        print("%-16s tris=%-5d verts=%-5d  size=(%.2f, %.2f, %.2f)" % (
            name, stats["tris"], stats["verts"],
            stats["max"][0] - stats["min"][0], stats["max"][1] - stats["min"][1], stats["max"][2] - stats["min"][2]))

    write_binary(args.out, baked)
    size_kb = os.path.getsize(args.out) / 1024.0
    print("baked %d props, %d tris, %d verts -> %s (%.1f KB)" % (len(baked), total_t, total_v, args.out, size_kb))
    return 0


if __name__ == "__main__":
    sys.exit(main())
