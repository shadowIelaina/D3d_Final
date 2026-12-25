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
    vertex[vertexCount]                   (48B: pos3 nrm3 color4 extra2 = 12 个 f32)
    u32  index[indexCount]

顶点布局（与 src/scene/Props.h 的 PropVertex 一致）：
  position  float3
  normal    float3
  color     float4   rgb = 显示色 albedo（材质基色 × 顶点色 AO），a = Ramp LUT 行号（0 = Cel）
  extra     float2   x = roughness，y = 自发光强度（0..1）
"""
import argparse
import json
import math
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
    # 小帆船：没有现成素材，按《风之杖》红船白帆的印象程序化自建（见 build_boat）
    ("boat", "@procedural:boat", 1.0),
    # 主角：低模 Q 版角色（头 + 身体 + 四肢），纯色无贴图（见 build_hero）
    ("hero", "@procedural:hero", 1.0),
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

# 单件道具整体明度增益（材质基色偏暗的素材单独提亮；不影响同材质名的其他道具）
PROP_GAIN = {
    # Quaternius 木桥基色很暗，实机在沙滩上几乎成黑剪影
    "small_bridge": 1.55,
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


def bake_prop(path, scale=1.0, gain=1.0):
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
            if gain != 1.0:
                base = (min(1.0, base[0] * gain), min(1.0, base[1] * gain), min(1.0, base[2] * gain))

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


# ── 程序化道具：小帆船（对标《塞尔达：风之杖》红船白帆的圆润小船）──────────────
def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _unit(a):
    l = (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) ** 0.5
    if l < 1e-12:
        return (0.0, 1.0, 0.0)
    return (a[0] / l, a[1] / l, a[2] / l)


class _Builder:
    """平直着色的多边形累加器：每个面独立顶点，法线由绕序决定，hint 用来保证朝外。"""

    def __init__(self):
        self.verts = []
        self.idx = []

    def poly(self, pts, col, rough=0.82, em=0.0, hint=None):
        n = _unit(_cross(_sub(pts[1], pts[0]), _sub(pts[2], pts[0])))
        if hint is not None and _dot(n, hint) < 0.0:
            pts = list(reversed(pts))
            n = (-n[0], -n[1], -n[2])
        base = len(self.verts)
        for p in pts:
            self.verts.append((tuple(p), n, (col[0], col[1], col[2], 0.0), (rough, em)))
        for k in range(1, len(pts) - 1):
            self.idx.extend((base, base + k, base + k + 1))

    def quad(self, a, b, c, d, col, rough=0.82, em=0.0, hint=None):
        self.poly([a, b, c, d], col, rough, em, hint)

    def tube(self, p0, p1, r0, r1, sides, col, rough=0.82, em=0.0):
        """两点之间的低边数圆管（桅杆/横杆/角）。"""
        axis = _unit(_sub(p1, p0))
        ref = (0.0, 0.0, 1.0) if abs(axis[2]) < 0.9 else (1.0, 0.0, 0.0)
        u = _unit(_cross(axis, ref))
        v = _unit(_cross(axis, u))
        ring0, ring1 = [], []
        for i in range(sides):
            a = 2.0 * 3.14159265 * i / sides
            dirv = (u[0] * math.cos(a) + v[0] * math.sin(a),
                    u[1] * math.cos(a) + v[1] * math.sin(a),
                    u[2] * math.cos(a) + v[2] * math.sin(a))
            ring0.append((p0[0] + dirv[0] * r0, p0[1] + dirv[1] * r0, p0[2] + dirv[2] * r0))
            ring1.append((p1[0] + dirv[0] * r1, p1[1] + dirv[1] * r1, p1[2] + dirv[2] * r1))
        mid = (0.5 * (p0[0] + p1[0]), 0.5 * (p0[1] + p1[1]), 0.5 * (p0[2] + p1[2]))
        for i in range(sides):
            j = (i + 1) % sides
            c = (0.25 * (ring0[i][0] + ring0[j][0] + ring1[i][0] + ring1[j][0]) - mid[0],
                 0.25 * (ring0[i][1] + ring0[j][1] + ring1[i][1] + ring1[j][1]) - mid[1],
                 0.25 * (ring0[i][2] + ring0[j][2] + ring1[i][2] + ring1[j][2]) - mid[2])
            self.quad(ring0[i], ring0[j], ring1[j], ring1[i], col, rough, em, hint=c)
        self.poly(ring1, col, rough, em, hint=axis)
        self.poly(list(reversed(ring0)), col, rough, em, hint=(-axis[0], -axis[1], -axis[2]))


def build_boat():
    """小帆船：红色圆润船壳 + 金色舷边 + 龙头船首 + 桅杆 + 鼓起的白帆（红徽）+ 船桨。
    局部坐标：+x 船首，+y 向上，z 左右；烘焙后统一重定位（底面 y=0、XZ 居中）。"""
    B = _Builder()
    RED = (0.68, 0.12, 0.09)
    RED_DARK = (0.50, 0.08, 0.07)
    TRIM = (0.86, 0.66, 0.26)
    WOOD = (0.54, 0.37, 0.19)
    WOOD_DARK = (0.30, 0.18, 0.11)
    WHITE = (0.95, 0.93, 0.87)
    SAIL_RED = (0.76, 0.13, 0.10)
    INK = (0.10, 0.09, 0.11)

    # 船体截面：(x, 半宽, 龙骨 y, 舷顶 y)
    secs = [
        (-1.95, 0.50, 0.22, 1.04),
        (-1.50, 0.78, 0.09, 1.00),
        (-0.80, 0.93, 0.02, 0.98),
        (0.00, 0.96, 0.00, 1.01),
        (0.70, 0.87, 0.03, 1.08),
        (1.30, 0.63, 0.11, 1.18),
        (1.72, 0.36, 0.21, 1.30),
        (1.98, 0.13, 0.31, 1.38),
    ]

    def ring(x, w, keel, sheer):
        return {
            "bc": (x, keel, 0.0),
            "cl": (x, keel + 0.15, -w * 0.80),
            "tl": (x, sheer - 0.13, -w * 0.96),
            "gl": (x, sheer, -w),
            "gr": (x, sheer, w),
            "tr": (x, sheer - 0.13, w * 0.96),
            "cr": (x, keel + 0.15, w * 0.80),
            "dl": (x, sheer - 0.14, -w * 0.80),
            "dr": (x, sheer - 0.14, w * 0.80),
        }

    rings = [ring(*s) for s in secs]
    for i in range(len(rings) - 1):
        a, b = rings[i], rings[i + 1]
        # 船底
        B.quad(a["bc"], a["cl"], b["cl"], b["bc"], RED, hint=(0, -1, -0.2))
        B.quad(a["bc"], b["bc"], b["cr"], a["cr"], RED, hint=(0, -1, 0.2))
        # 舷侧下段（红）
        B.quad(a["cl"], a["tl"], b["tl"], b["cl"], RED, hint=(0, 0.15, -1))
        B.quad(a["cr"], b["cr"], b["tr"], a["tr"], RED, hint=(0, 0.15, 1))
        # 舷边金边
        B.quad(a["tl"], a["gl"], b["gl"], b["tl"], TRIM, hint=(0, 0.35, -1))
        B.quad(a["tr"], b["tr"], b["gr"], a["gr"], TRIM, hint=(0, 0.35, 1))
        # 舷内壁（金边到甲板，深红内衬）
        B.quad(a["gl"], a["dl"], b["dl"], b["gl"], RED_DARK, hint=(0, 0, 1))
        B.quad(a["gr"], b["gr"], b["dr"], a["dr"], RED_DARK, hint=(0, 0, -1))
        # 甲板
        B.quad(a["dl"], a["dr"], b["dr"], b["dl"], WOOD, hint=(0, 1, 0))

    # 船尾封板 / 船首小封板
    s0, s1 = rings[0], rings[-1]
    B.poly([s0["bc"], s0["cl"], s0["tl"], s0["gl"], s0["gr"], s0["tr"], s0["cr"]], RED_DARK, hint=(-1, 0, 0))
    B.poly([s1["bc"], s1["cl"], s1["tl"], s1["gl"], s1["gr"], s1["tr"], s1["cr"]], RED_DARK, hint=(1, 0, 0))

    # 船首龙头：低模球头 + 方吻 + 白眼 + 两只金角
    def blob(center, radii, col, seg=6, rings_n=4):
        pts = []
        for r in range(rings_n + 1):
            phi = 3.14159265 * r / rings_n
            row = []
            for s in range(seg):
                th = 2.0 * 3.14159265 * s / seg
                row.append((center[0] + radii[0] * math.sin(phi) * math.cos(th),
                            center[1] + radii[1] * math.cos(phi),
                            center[2] + radii[2] * math.sin(phi) * math.sin(th)))
            pts.append(row)
        for r in range(rings_n):
            for s in range(seg):
                s2 = (s + 1) % seg
                p0, p1, p2, p3 = pts[r][s], pts[r][s2], pts[r + 1][s2], pts[r + 1][s]
                if r == 0:
                    B.poly([p0, p2, p3], col, hint=_sub(p3, center))
                elif r == rings_n - 1:
                    B.poly([p0, p1, p2], col, hint=_sub(p0, center))
                else:
                    mid = (0.25 * (p0[0] + p1[0] + p2[0] + p3[0]) - center[0],
                           0.25 * (p0[1] + p1[1] + p2[1] + p3[1]) - center[1],
                           0.25 * (p0[2] + p1[2] + p2[2] + p3[2]) - center[2])
                    B.quad(p0, p1, p2, p3, col, hint=mid)

    head = (2.00, 1.30, 0.0)
    blob(head, (0.44, 0.37, 0.33), RED, seg=7, rings_n=4)
    # 吻部（四棱台）
    fb = [(2.24, 1.14, -0.20), (2.24, 1.38, -0.20), (2.24, 1.38, 0.20), (2.24, 1.14, 0.20)]
    ff = [(2.62, 1.19, -0.12), (2.62, 1.33, -0.12), (2.62, 1.33, 0.12), (2.62, 1.19, 0.12)]
    B.quad(fb[0], fb[1], ff[1], ff[0], RED, hint=(0, 0, -1))
    B.quad(fb[1], fb[2], ff[2], ff[1], RED, hint=(0, 1, 0))
    B.quad(fb[2], fb[3], ff[3], ff[2], RED, hint=(0, 0, 1))
    B.quad(fb[3], fb[0], ff[0], ff[3], RED_DARK, hint=(0, -1, 0))
    B.quad(ff[0], ff[1], ff[2], ff[3], RED_DARK, hint=(1, 0, 0))
    # 白眼（两侧各一块，略凸出）
    for sgn in (-1.0, 1.0):
        z = sgn * 0.265
        e = [(2.06, 1.40, z), (2.06, 1.54, z), (2.24, 1.54, z + sgn * 0.02), (2.24, 1.40, z + sgn * 0.02)]
        B.quad(e[0], e[1], e[2], e[3], WHITE, hint=(0, 0, sgn))
        p = [(2.11, 1.43, z + sgn * 0.015), (2.11, 1.51, z + sgn * 0.015),
             (2.19, 1.51, z + sgn * 0.025), (2.19, 1.43, z + sgn * 0.025)]
        B.quad(p[0], p[1], p[2], p[3], INK, hint=(0, 0, sgn))
    # 金角（后掠）
    B.tube((1.88, 1.50, -0.17), (1.64, 1.86, -0.24), 0.065, 0.012, 4, TRIM)
    B.tube((1.88, 1.50, 0.17), (1.64, 1.86, 0.24), 0.065, 0.012, 4, TRIM)

    # 桅杆 + 横杆
    B.tube((0.16, 0.92, 0.0), (0.16, 3.58, 0.0), 0.085, 0.055, 6, WOOD_DARK)
    B.tube((0.16, 3.24, -1.12), (0.16, 3.24, 1.12), 0.05, 0.05, 5, WOOD_DARK)

    # 白帆：6×6 网格，向前鼓起；中心一块红徽
    nz, ny = 6, 6
    z0, z1 = -1.02, 1.02
    y0, y1 = 1.34, 3.18

    def sail_pt(iz, iy):
        z = z0 + (z1 - z0) * iz / nz
        y = y0 + (y1 - y0) * iy / ny
        u = (y - y0) / (y1 - y0)
        v = z / 1.02
        bulge = 0.42 * math.sin(3.14159265 * u) * math.cos(0.5 * 3.14159265 * v)
        return (0.16 + bulge, y, z)

    for iz in range(nz):
        for iy in range(ny):
            zc = z0 + (z1 - z0) * (iz + 0.5) / nz
            yc = y0 + (y1 - y0) * (iy + 0.5) / ny
            emblem = (abs(zc) <= 0.42 and abs(yc - 2.18) <= 0.42)
            col = SAIL_RED if emblem else WHITE
            p0, p1, p2, p3 = sail_pt(iz, iy), sail_pt(iz + 1, iy), sail_pt(iz + 1, iy + 1), sail_pt(iz, iy + 1)
            B.quad(p0, p1, p2, p3, col, rough=0.92, hint=(1, 0, 0))

    # 船桨（斜插在船尾一侧）
    B.tube((-1.86, 0.92, 0.34), (-2.48, 0.06, 0.46), 0.045, 0.035, 4, WOOD)
    B.tube((-2.48, 0.06, 0.46), (-2.74, -0.16, 0.50), 0.035, 0.11, 4, WOOD)

    verts = B.verts
    idx = B.idx

    lo = [1e30, 1e30, 1e30]
    hi = [-1e30, -1e30, -1e30]
    for p, _, _, _ in verts:
        for k in range(3):
            lo[k] = min(lo[k], p[k])
            hi[k] = max(hi[k], p[k])
    cx = (lo[0] + hi[0]) * 0.5
    cz = (lo[2] + hi[2]) * 0.5
    out = []
    for p, n, c, e in verts:
        out.append(((p[0] - cx, p[1] - lo[1], p[2] - cz), n, c, e))
    stats = {
        "verts": len(out),
        "tris": len(idx) // 3,
        "min": [lo[0] - cx, 0.0, lo[2] - cz],
        "max": [hi[0] - cx, hi[1] - lo[1], hi[2] - cz],
    }
    return out, idx, stats


def build_hero():
    """低模 Q 版主角：圆头 + 方体躯干 + 圆柱四肢，纯色无贴图。
    局部坐标：+x 朝前（面向），+y 向上，z 左右；烘焙后统一重定位（底面 y=0、XZ 居中）。
    高度约 1.6m（头 0.5m + 身体 0.9m + 腿 0.2m），比例偏可爱（头大身小）。"""
    H = _Builder()
    SKIN = (0.95, 0.78, 0.62)
    HAIR = (0.20, 0.12, 0.08)
    SHIRT = (0.20, 0.45, 0.75)   # 蓝衣
    PANTS = (0.25, 0.25, 0.30)   # 深色裤
    SHOES = (0.15, 0.10, 0.08)

    def blob(center, radii, col, seg=6, rings_n=3):
        """低模椭球头。"""
        pts = []
        for r in range(rings_n + 1):
            phi = 3.14159265 * r / rings_n
            row = []
            for s in range(seg):
                th = 2.0 * 3.14159265 * s / seg
                row.append((center[0] + radii[0] * math.sin(phi) * math.cos(th),
                            center[1] + radii[1] * math.cos(phi),
                            center[2] + radii[2] * math.sin(phi) * math.sin(th)))
            pts.append(row)
        for r in range(rings_n):
            for s in range(seg):
                s2 = (s + 1) % seg
                p0, p1, p2, p3 = pts[r][s], pts[r][s2], pts[r + 1][s2], pts[r + 1][s]
                if r == 0:
                    H.poly([p0, p2, p3], col, hint=_sub(p3, center))
                elif r == rings_n - 1:
                    H.poly([p0, p1, p2], col, hint=_sub(p0, center))
                else:
                    mid = (0.25 * (p0[0] + p1[0] + p2[0] + p3[0]) - center[0],
                           0.25 * (p0[1] + p1[1] + p2[1] + p3[1]) - center[1],
                           0.25 * (p0[2] + p1[2] + p2[2] + p3[2]) - center[2])
                    H.quad(p0, p1, p2, p3, col, hint=mid)

    def box(center, size, col, rough=0.85):
        """方体（躯干/鞋）。size = (sx, sy, sz) 全宽。"""
        sx, sy, sz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        cx, cy, cz = center
        v = [
            (cx - sx, cy - sy, cz - sz), (cx + sx, cy - sy, cz - sz),
            (cx + sx, cy + sy, cz - sz), (cx - sx, cy + sy, cz - sz),
            (cx - sx, cy - sy, cz + sz), (cx + sx, cy - sy, cz + sz),
            (cx + sx, cy + sy, cz + sz), (cx - sx, cy + sy, cz + sz),
        ]
        H.quad(v[0], v[1], v[2], v[3], col, rough, hint=(0, 0, -1))
        H.quad(v[5], v[4], v[7], v[6], col, rough, hint=(0, 0, 1))
        H.quad(v[4], v[0], v[3], v[7], col, rough, hint=(-1, 0, 0))
        H.quad(v[1], v[5], v[6], v[2], col, rough, hint=(1, 0, 0))
        H.quad(v[3], v[2], v[6], v[7], col, rough, hint=(0, 1, 0))
        H.quad(v[4], v[5], v[1], v[0], col, rough, hint=(0, -1, 0))

    # 腿：左右两根圆柱
    H.tube((-0.12, 0.42, -0.10), (-0.12, 0.02, -0.10), 0.09, 0.08, 5, PANTS)
    H.tube((0.12, 0.42, -0.10), (0.12, 0.02, -0.10), 0.09, 0.08, 5, PANTS)
    # 鞋：左右两个小方体
    box((-0.12, 0.04, -0.16), (0.18, 0.08, 0.26), SHOES)
    box((0.12, 0.04, -0.16), (0.18, 0.08, 0.26), SHOES)
    # 躯干：方体（蓝衣）
    box((0.0, 0.82, 0.0), (0.42, 0.78, 0.30), SHIRT)
    # 手臂：左右两根圆柱（自然下垂）
    H.tube((-0.28, 1.15, 0.0), (-0.30, 0.50, 0.0), 0.07, 0.06, 5, SHIRT)
    H.tube((0.28, 1.15, 0.0), (0.30, 0.50, 0.0), 0.07, 0.06, 5, SHIRT)
    # 手：左右两个小球
    blob((-0.30, 0.44, 0.0), (0.07, 0.07, 0.07), SKIN, seg=5, rings_n=2)
    blob((0.30, 0.44, 0.0), (0.07, 0.07, 0.07), SKIN, seg=5, rings_n=2)
    # 头：Q 版圆头（肤色）
    blob((0.0, 1.45, 0.0), (0.26, 0.28, 0.24), SKIN, seg=7, rings_n=4)
    # 头发：头顶椭球（深棕）
    blob((0.0, 1.58, 0.0), (0.27, 0.16, 0.25), HAIR, seg=7, rings_n=3)
    # 眼睛：左右两个小黑点
    blob((0.0, 1.48, -0.21), (0.03, 0.04, 0.02), HAIR, seg=5, rings_n=2)
    blob((0.0, 1.48, 0.21), (0.03, 0.04, 0.02), HAIR, seg=5, rings_n=2)

    verts = H.verts
    idx = H.idx

    lo = [1e30, 1e30, 1e30]
    hi = [-1e30, -1e30, -1e30]
    for p, _, _, _ in verts:
        for k in range(3):
            lo[k] = min(lo[k], p[k])
            hi[k] = max(hi[k], p[k])
    cx = (lo[0] + hi[0]) * 0.5
    cz = (lo[2] + hi[2]) * 0.5
    out = []
    for p, n, c, e in verts:
        out.append(((p[0] - cx, p[1] - lo[1], p[2] - cz), n, c, e))
    stats = {
        "verts": len(out),
        "tris": len(idx) // 3,
        "min": [lo[0] - cx, 0.0, lo[2] - cz],
        "max": [hi[0] - cx, hi[1] - lo[1], hi[2] - cz],
    }
    return out, idx, stats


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
                buf += struct.pack("<3f3f4f2f", p[0], p[1], p[2], n[0], n[1], n[2],
                                   c[0], c[1], c[2], c[3], e[0], e[1])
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
            if rel.startswith("@procedural:"):
                print("%-16s %-6s %s" % (name, "PROC", rel))
                continue
            full = os.path.join(args.assets, rel)
            print("%-16s %-6s %s" % (name, "OK" if os.path.exists(full) else "MISSING", rel))
        return 0

    baked = []
    total_v = total_t = 0
    for name, rel, scale in PROPS:
        if rel == "@procedural:boat":
            verts, indices, stats = build_boat()
            baked.append((name, verts, indices, stats))
            total_v += stats["verts"]
            total_t += stats["tris"]
            print("%-16s tris=%-5d verts=%-5d  size=(%.2f, %.2f, %.2f)  [procedural]" % (
                name, stats["tris"], stats["verts"],
                stats["max"][0] - stats["min"][0], stats["max"][1] - stats["min"][1],
                stats["max"][2] - stats["min"][2]))
            continue
        if rel == "@procedural:hero":
            verts, indices, stats = build_hero()
            baked.append((name, verts, indices, stats))
            total_v += stats["verts"]
            total_t += stats["tris"]
            print("%-16s tris=%-5d verts=%-5d  size=(%.2f, %.2f, %.2f)  [procedural]" % (
                name, stats["tris"], stats["verts"],
                stats["max"][0] - stats["min"][0], stats["max"][1] - stats["min"][1],
                stats["max"][2] - stats["min"][2]))
            continue
        full = os.path.join(args.assets, rel)
        if not os.path.exists(full):
            print("!! missing %s (%s)" % (name, rel))
            continue
        verts, indices, stats = bake_prop(full, scale, PROP_GAIN.get(name, 1.0))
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
