#!/usr/bin/env python3
"""bake_hero.py — 把 KayKit Knight（CC0）离线烘焙成引擎自用的逐帧顶点动画 assets/hero.sihero。

为什么离线烘焙（详见 docs/PLAN_HERO.md §3）：
  · 运行时不引入 glTF 解析器与骨骼蒙皮（工程零第三方依赖），只读一个顺序二进制；
  · 蒙皮 / 镜像 / 调色板取色 / 脚底对齐全部在这里算完，运行时顶点着色器只查表；
  · 主通道 / 背面描边 / 阴影三个 Pass 读同一块 StructuredBuffer，姿态天然一致。

用法：
  python tools/bake_hero.py                                   # 默认原版外观（头盔+披风+右手剑+左手盾）
  python tools/bake_hero.py --variant casual                  # 休闲版（去头盔/披风/武器）
  python tools/bake_hero.py --sheet docs/assets/preview_hero_bake.png   # 额外拼一张离线预览图

二进制格式（小端，与 src/scene/Props.h 的 HeroFileHeader / SiHeroClip 一致）：
  char magic[8] = "SIHERO1\\n"
  u32  version = 1
  u32  vertexCount        5227
  u32  indexCount         5432*3
  u32  frameCount         88
  u32  clipCount          6
  u32  flags = 0
  ...  保留到 64 B
  Clip[clipCount]         44 B：char name[24]; u32 firstFrame; u32 frameCount; f32 fps; u32 loop; f32 duration
  f32  bboxMin[3], bboxMax[3]
  u32  index[indexCount]  已按引擎左手系翻转绕序
  f32  color[4]  × N      rgb = 调色板采样 albedo，a = Ramp LUT 行号（0 = Cel）
  f32  extra[2]  × N      x = roughness，y = 自发光
  f32  pos[3]    × frames × N     帧主序 pos[(f*N + v)*3 + c]，米，角色局部空间
  f32  nrm[3]    × frames × N     着色法线（逐帧蒙皮后归一化）
  f32  snrm[3]   × frames × N     描边专用平滑法线（重合顶点按 1 mm 量化分组求平均）

GPU 侧只把 pos/nrm/snrm 三段连续拷成一块 StructuredBuffer<float3>，
寻址 gHeroAnim[kind * (F*N) + frame * N + v]（kind = 0/1/2，块主序，不是按帧交错）。
"""
import argparse
import json
import math
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
DEFAULT_SRC = os.path.join(HERE, "hero_src", "Knight.glb")
DEFAULT_OUT = os.path.join(PROJECT, "assets", "hero.sihero")
DEFAULT_SHEET = os.path.join(PROJECT, "docs", "assets", "preview_hero_bake.png")

FPS = 12.0
TARGET_HEIGHT = 1.60      # 与 kPlayerHeight 一致
ROUGHNESS = 0.80
EMISSIVE = 0.0

# 外观筛选（名字取自 glb 节点；只认这些，其余件一律不烘焙）
KEEP_ORDER = [
    # 蒙皮件（带 JOINTS_0 / WEIGHTS_0）
    "Knight_Body", "Knight_Head", "Knight_ArmLeft", "Knight_ArmRight",
    "Knight_LegLeft", "Knight_LegRight",
    # 刚体挂件（跟随父关节，无蒙皮）
    "Knight_Helmet", "Knight_Cape", "1H_Sword", "Spike_Shield",
]
CASUAL_HIDE = ["Knight_Helmet", "Knight_Cape", "1H_Sword", "Spike_Shield"]

# 选用动画（顺序即 sihero 里的 clip 顺序，改顺序要同步 src/gameplay/HeroAnim.h）
# 批次1跳跃：Jump_Start（起跳，一次性）→ Jump_Idle（滞空循环）→ Jump_Land（落地，一次性），
# 追加在表尾——前面的 clip 帧号不变，HeroAnim.h 的 kHeroClips 需同步追加同名表项。
KEEP_CLIPS = [
    ("Idle", True),
    ("Walking_A", True),
    ("Running_A", True),
    ("Interact", False),
    ("1H_Melee_Attack_Chop", False),
    ("Cheer", False),
    ("Jump_Start", False),
    ("Jump_Idle", True),
    ("Jump_Land", False),
]

COMPONENT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}


# ── glb 解析（与 bake_props.py 同源）────────────────────────────────────────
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


def read_vec_floats(gltf, blob, idx, n, normalized=False):
    """读 VECn 访问器并归一化到 float（JOINTS 用整数，UV 可能是归一化 ushort）。"""
    acc = gltf["accessors"][idx]
    vals = read_accessor(gltf, blob, idx)
    ct = acc["componentType"]
    if normalized and ct in (5121, 5123):
        s = 1.0 / (255.0 if ct == 5121 else 65535.0)
        return [tuple(v * s for v in item) for item in vals]
    return vals


# ── 4x4 矩阵（行主序，m[c*4+r]，与 bake_props.py 一致）──────────────────────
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


def trs_matrix(t, q, s):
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


def node_matrix(node):
    if "matrix" in node:
        return list(node["matrix"])
    return trs_matrix(node.get("translation", [0, 0, 0]),
                      node.get("rotation", [0, 0, 0, 1]),
                      node.get("scale", [1, 1, 1]))


def mat_inverse(m):
    """通用 4x4 求逆（Gauss-Jordan）。"""
    a = [[m[c * 4 + r] for c in range(4)] + [1.0 if r == c else 0.0 for c in range(4)] for r in range(4)]
    for i in range(4):
        piv = max(range(i, 4), key=lambda r: abs(a[r][i]))
        if abs(a[piv][i]) < 1e-12:
            raise ValueError("singular matrix")
        a[i], a[piv] = a[piv], a[i]
        f = a[i][i]
        a[i] = [v / f for v in a[i]]
        for r in range(4):
            if r != i and abs(a[r][i]) > 1e-15:
                g = a[r][i]
                a[r] = [a[r][c] - g * a[i][c] for c in range(8)]
    out = [0.0] * 16
    for r in range(4):
        for c in range(4):
            out[c * 4 + r] = a[r][4 + c]
    return out


def xform(m, p):
    x, y, z = p
    return (m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14])


def xform_dir(m, p):
    x, y, z = p
    return (m[0] * x + m[4] * y + m[8] * z,
            m[1] * x + m[5] * y + m[9] * z,
            m[2] * x + m[6] * y + m[10] * z)


def norm3(v):
    l = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) ** 0.5
    if l < 1e-9:
        return (0.0, 1.0, 0.0)
    return (v[0] / l, v[1] / l, v[2] / l)


# ── 动画采样（全部 LINEAR；四元数用 slerp）──────────────────────────────────
def qslerp(a, b, u):
    d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]
    if d < 0.0:
        b = (-b[0], -b[1], -b[2], -b[3])
        d = -d
    if d > 0.9995:
        r = tuple(a[i] + (b[i] - a[i]) * u for i in range(4))
        l = sum(v * v for v in r) ** 0.5
        return tuple(v / l for v in r) if l > 1e-9 else (0.0, 0.0, 0.0, 1.0)
    th0 = math.acos(max(-1.0, min(1.0, d)))
    th = th0 * u
    s0 = math.sin(th0 - th) / math.sin(th0)
    s1 = math.sin(th) / math.sin(th0)
    return tuple(a[i] * s0 + b[i] * s1 for i in range(4))


def lerp3(a, b, u):
    return tuple(a[i] + (b[i] - a[i]) * u for i in range(3))


def build_clip_channels(gltf, blob, anim_index):
    """{node: {'translation': (times, vals), 'rotation': ..., 'scale': ...}}"""
    anim = gltf["animations"][anim_index]
    out = {}
    for ch in anim["channels"]:
        target = ch["target"]
        path = target.get("path")
        if path not in ("translation", "rotation", "scale"):
            continue
        smp = anim["samplers"][ch["sampler"]]
        if smp.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("仅支持 LINEAR 插值（%s 用了 %s）" % (anim.get("name"), smp.get("interpolation")))
        times = read_accessor(gltf, blob, smp["input"])
        vals = read_accessor(gltf, blob, smp["output"])
        out.setdefault(target["node"], {})[path] = (times, vals)
    return out


def sample_overrides(nodes, channels, t):
    """返回 {nodeIdx: 4x4 局部矩阵}（只覆盖有动画通道的节点）。"""
    out = {}
    for ni, tracks in channels.items():
        node = nodes[ni]
        base_t = node.get("translation", [0, 0, 0])
        base_r = node.get("rotation", [0, 0, 0, 1])
        base_s = node.get("scale", [1, 1, 1])
        tr = tracks.get("translation")
        ro = tracks.get("rotation")
        sc = tracks.get("scale")

        def pick(track, fallback, interpolate):
            if track is None:
                return fallback
            times, vals = track
            if t <= times[0]:
                return vals[0]
            if t >= times[-1]:
                return vals[-1]
            lo, hi = 0, len(times) - 1
            while hi - lo > 1:
                mid = (lo + hi) // 2
                if times[mid] <= t:
                    lo = mid
                else:
                    hi = mid
            span = times[hi] - times[lo]
            u = 0.0 if span <= 1e-9 else (t - times[lo]) / span
            return interpolate(vals[lo], vals[hi], u)

        T = pick(tr, base_t, lerp3)
        R = pick(ro, base_r, qslerp)
        S = pick(sc, base_s, lerp3)
        out[ni] = trs_matrix(T, R, S)
    return out


def solve_globals(nodes, roots, overrides):
    glob = {}

    def walk(ni, parent, depth=0):
        if depth > 64:
            return
        node = nodes[ni]
        local = overrides.get(ni) or node_matrix(node)
        m = mat_mul(parent, local)
        glob[ni] = m
        for c in node.get("children", []):
            walk(c, m, depth + 1)

    for r in roots:
        walk(r, mat_identity())
    return glob


# ── PNG（标准库：解码调色板贴图 / 编码预览拼图）─────────────────────────────
def png_decode(path):
    with open(path, "rb") as f:
        return png_decode_bytes(f.read(), path)


def png_decode_bytes(data, name="<memory>"):
    pos = 8
    idat = b""
    w = h = depth = ctype = 0
    while pos + 8 <= len(data):
        ln = struct.unpack_from(">I", data, pos)[0]
        typ = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, depth, ctype, _comp, _filt, inter = struct.unpack(">IIBBBBB", chunk)
            if depth != 8 or inter != 0:
                raise ValueError("仅支持 8-bit 非隔行 PNG（%s: depth=%d interlace=%d）" % (name, depth, inter))
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
        pos += 12 + ln
    raw = zlib.decompress(idat)
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    stride = w * bpp
    out = bytearray(stride * h)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                c = prev[i - bpp] if i >= bpp else 0
                b = prev[i]
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, ctype, bytes(out)


def png_encode(path, w, h, rgb):
    raw = bytearray()
    stride = w * 3
    for y in range(h):
        raw.append(0)
        raw += rgb[y * stride:(y + 1) * stride]

    def chunk(typ, payload):
        return struct.pack(">I", len(payload)) + typ + payload + struct.pack(">I", zlib.crc32(typ + payload) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    body = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(body)


class Palette:
    def __init__(self, w, h, ctype, pixels):
        self.w = w
        self.h = h
        self.ctype = ctype
        self.px = pixels
        self.bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]

    def sample(self, u, v):
        x = int((u % 1.0) * self.w)
        y = int((v % 1.0) * self.h)
        x = min(self.w - 1, max(0, x))
        y = min(self.h - 1, max(0, y))
        o = (y * self.w + x) * self.bpp
        if self.bpp == 1:
            c = self.px[o]
            return (c / 255.0, c / 255.0, c / 255.0)
        if self.bpp == 2:
            c = self.px[o]
            return (c / 255.0, c / 255.0, c / 255.0)
        return (self.px[o] / 255.0, self.px[o + 1] / 255.0, self.px[o + 2] / 255.0)


def load_palette(gltf, blob, name):
    if "images" not in gltf:
        raise ValueError("glb 里找不到调色板贴图")
    img = gltf["images"][0]
    if "bufferView" in img and img.get("uri") is None:
        bv = gltf["bufferViews"][img["bufferView"]]
        base = bv.get("byteOffset", 0)
        w, h, ctype, px = png_decode_bytes(blob[base: base + bv["byteLength"]], name + "#image0")
    else:
        uri = img.get("uri")
        if uri is None:
            raise ValueError("调色板贴图既没有 bufferView 也没有 uri")
        path = uri if os.path.isabs(uri) else os.path.join(os.path.dirname(name), uri)
        w, h, ctype, px = png_decode(path)
    return Palette(w, h, ctype, px)


# ── 主烘焙流程 ──────────────────────────────────────────────────────────────
def collect_parts(gltf, blob, variant):
    nodes = gltf["nodes"]
    keep = list(KEEP_ORDER)
    if variant == "casual":
        keep = [n for n in keep if n not in CASUAL_HIDE]

    by_name = {}
    for i, n in enumerate(nodes):
        by_name.setdefault(n.get("name"), []).append(i)

    parts = []
    for name in keep:
        if name not in by_name:
            raise ValueError("glb 里找不到节点 %s" % name)
        ni = by_name[name][0]
        node = nodes[ni]
        if "mesh" not in node:
            raise ValueError("节点 %s 没有 mesh" % name)
        mesh = gltf["meshes"][node["mesh"]]
        prim = mesh["primitives"][0]
        attrs = prim["attributes"]
        pos = read_accessor(gltf, blob, attrs["POSITION"])
        nrm = read_accessor(gltf, blob, attrs["NORMAL"])
        uv = read_vec_floats(gltf, blob, attrs["TEXCOORD_0"], 2) if "TEXCOORD_0" in attrs else None
        idx = read_accessor(gltf, blob, prim["indices"]) if "indices" in prim else list(range(len(pos)))
        joints = read_accessor(gltf, blob, attrs["JOINTS_0"]) if "JOINTS_0" in attrs else None
        weights = read_vec_floats(gltf, blob, attrs["WEIGHTS_0"], 4) if "WEIGHTS_0" in attrs else None
        skin = node.get("skin")
        parts.append({
            "name": name, "node": ni, "verts": pos, "normals": nrm, "uv": uv,
            "indices": idx, "joints": joints, "weights": weights, "skin": skin,
        })
    return parts


def bake(src, out_path, variant, flip_x=True):
    gltf, blob = load_glb(src)
    nodes = gltf["nodes"]
    roots = gltf["scenes"][gltf.get("scene", 0)]["nodes"]
    palette = load_palette(gltf, blob, src)
    parts = collect_parts(gltf, blob, variant)

    # ── 拼顶点表：位置/法线/uv/joints/weights/skin（顺序固定 = KEEP_ORDER）──
    verts = []
    indices = []
    for p in parts:
        first = len(verts)
        for i, v in enumerate(p["verts"]):
            verts.append({
                "node": p["node"],
                "pos": v,
                "nrm": p["normals"][i],
                "uv": p["uv"][i] if p["uv"] else (0.0, 0.0),
                "joints": p["joints"][i] if p["joints"] else None,
                "weights": p["weights"][i] if p["weights"] else None,
                "skin": p["skin"],
            })
        idx = p["indices"]
        for k in range(0, len(idx) - 2, 3):
            tri = (first + idx[k], first + idx[k + 1], first + idx[k + 2])
            # 左手系镜像后绕序翻转；否则保持原绕序
            indices.extend((tri[0], tri[2], tri[1]) if flip_x else tri)

    n_verts = len(verts)
    n_tris = len(indices) // 3

    # ── 蒙皮矩阵：skinMatrix[j] = inv(meshGlobal) · jointGlobal[j] · IBM[j] ──
    skins = gltf.get("skins", [])
    skin_info = []
    for s in skins:
        ibm = read_accessor(gltf, blob, s["inverseBindMatrices"])
        skin_info.append({"joints": s["joints"], "ibm": [list(ibm[i]) for i in range(len(s["joints"]))]})

    # ── 动画段表 ──
    anim_by_name = {}
    for i, a in enumerate(gltf.get("animations", [])):
        anim_by_name[a.get("name")] = i

    clips = []
    frame_times = []   # [(clip, t)]
    for name, loop in KEEP_CLIPS:
        if name not in anim_by_name:
            raise ValueError("glb 里找不到动画 %s" % name)
        ai = anim_by_name[name]
        channels = build_clip_channels(gltf, blob, ai)
        # 时长 = 所有通道输入时间的最大值
        dur = 0.0
        for tracks in channels.values():
            for _path, (times, _vals) in tracks.items():
                dur = max(dur, times[-1])
        if loop:
            frames = max(2, int(round(dur * FPS)))
            times = [i / FPS for i in range(frames)]
        else:
            frames = max(2, int(round(dur * FPS)) + 1)
            times = [dur * i / (frames - 1) for i in range(frames)]
        clips.append({"name": name, "first": len(frame_times), "frames": frames,
                      "loop": loop, "duration": dur})
        for t in times:
            frame_times.append((ai, channels, t, name))

    frame_count = len(frame_times)

    # ── 逐帧蒙皮 ──
    positions = []
    normals = []
    for fi, (ai, channels, t, clip_name) in enumerate(frame_times):
        overrides = sample_overrides(nodes, channels, t)
        glob = solve_globals(nodes, roots, overrides)

        # 每个 skin 的关节矩阵
        skin_mats = {}
        for si, info in enumerate(skin_info):
            mats = []
            for j, joint_node in enumerate(info["joints"]):
                jm = mat_mul(glob.get(joint_node, mat_identity()), info["ibm"][j])
                mats.append(jm)
            skin_mats[si] = mats

        fpos = []
        fnrm = []
        for v in verts:
            p = v["pos"]
            n = v["nrm"]
            if v["skin"] is not None and v["joints"] is not None:
                mats = skin_mats[v["skin"]]
                wp = [0.0, 0.0, 0.0]
                wn = [0.0, 0.0, 0.0]
                wsum = 0.0
                for k in range(4):
                    w = v["weights"][k]
                    if w <= 1e-6:
                        continue
                    m = mats[v["joints"][k]]
                    wsum += w
                    wp[0] += w * (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12])
                    wp[1] += w * (m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13])
                    wp[2] += w * (m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14])
                    wn[0] += w * (m[0] * n[0] + m[4] * n[1] + m[8] * n[2])
                    wn[1] += w * (m[1] * n[0] + m[5] * n[1] + m[9] * n[2])
                    wn[2] += w * (m[2] * n[0] + m[6] * n[1] + m[10] * n[2])
                if wsum <= 1e-6:
                    wp = list(p)
                    wn = list(n)
                elif abs(wsum - 1.0) > 1e-4:
                    wp = [c / wsum for c in wp]
                    wn = [c / wsum for c in wn]
                fpos.append(tuple(wp))
                fnrm.append(norm3(tuple(wn)))
            else:
                m = glob.get(v["node"], mat_identity())
                fpos.append(xform(m, p))
                fnrm.append(norm3(xform_dir(m, n)))

        if flip_x:
            fpos = [(-q[0], q[1], q[2]) for q in fpos]
            fnrm = [(-q[0], q[1], q[2]) for q in fnrm]
        positions.append(fpos)
        normals.append(fnrm)

    # ── 归一化（以 Idle 第 0 帧为准：脚底 y=0、高 1.60、XZ 居中）──
    idle0 = positions[0]
    lo = [min(p[k] for p in idle0) for k in range(3)]
    hi = [max(p[k] for p in idle0) for k in range(3)]
    height = hi[1] - lo[1]
    scale = TARGET_HEIGHT / height
    cx = (lo[0] + hi[0]) * 0.5
    cz = (lo[2] + hi[2]) * 0.5
    for fi in range(frame_count):
        positions[fi] = [((p[0] - cx) * scale, (p[1] - lo[1]) * scale, (p[2] - cz) * scale)
                         for p in positions[fi]]

    bmin = [min(p[k] for p in positions[0]) for k in range(3)]
    bmax = [max(p[k] for p in positions[0]) for k in range(3)]
    all_lo = [min(min(p[k] for p in fr) for fr in positions) for k in range(3)]
    all_hi = [max(max(p[k] for p in fr) for fr in positions) for k in range(3)]

    # ── 逐帧平滑法线（1 mm 量化分组求平均，描边不裂缝）──
    smooth = []
    for fi in range(frame_count):
        groups = {}
        for vi, p in enumerate(positions[fi]):
            key = (int(round(p[0] * 1000.0)), int(round(p[1] * 1000.0)), int(round(p[2] * 1000.0)))
            acc = groups.get(key)
            n = normals[fi][vi]
            if acc is None:
                groups[key] = [n[0], n[1], n[2], 1]
            else:
                acc[0] += n[0]
                acc[1] += n[1]
                acc[2] += n[2]
                acc[3] += 1
        out = []
        for vi, p in enumerate(positions[fi]):
            key = (int(round(p[0] * 1000.0)), int(round(p[1] * 1000.0)), int(round(p[2] * 1000.0)))
            a = groups[key]
            s = norm3((a[0] / a[3], a[1] / a[3], a[2] / a[3]))
            # 与原始法线同向（避免平均后翻转）
            n = normals[fi][vi]
            if s[0] * n[0] + s[1] * n[1] + s[2] * n[2] < 0.0:
                s = (-s[0], -s[1], -s[2])
            out.append(s)
        smooth.append(out)

    # ── 顶点色（调色板最近邻）──
    colors = []
    for v in verts:
        u, vv = v["uv"]
        r, g, b = palette.sample(u, vv)
        colors.append((min(1.0, r), min(1.0, g), min(1.0, b), 0.0))

    # ── 写文件 ──
    header = struct.pack("<8sIIIIII", b"SIHERO1\n", 1, n_verts, len(indices), frame_count, len(clips), 0)
    header += b"\x00" * (64 - len(header))
    clip_bin = b""
    for c in clips:
        nb = c["name"].encode("utf-8")[:23]
        clip_bin += struct.pack("<24s", nb)
        clip_bin += struct.pack("<IIfIf", c["first"], c["frames"], FPS, 1 if c["loop"] else 0, c["duration"])
    assert len(clip_bin) == 44 * len(clips), "Clip 结构应为 44 B"

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        f.write(clip_bin)
        f.write(struct.pack("<6f", *bmin, *bmax))
        f.write(struct.pack("<%dI" % len(indices), *indices))
        buf = bytearray()
        for c in colors:
            buf += struct.pack("<4f", *c)
        f.write(buf)
        buf = bytearray()
        for _ in range(n_verts):
            buf += struct.pack("<2f", ROUGHNESS, EMISSIVE)
        f.write(buf)
        for block in (positions, normals, smooth):
            buf = bytearray()
            for fr in block:
                for p in fr:
                    buf += struct.pack("<3f", p[0], p[1], p[2])
            f.write(buf)

    # ── 统计 ──
    size = os.path.getsize(out_path)
    expect = 64 + 44 * len(clips) + 24 + len(indices) * 4 + n_verts * 24 + frame_count * n_verts * 36
    print("hero.sihero OK: %d v, %d tri, %d f, %d clips, %.2f MB -> %s" % (
        n_verts, n_tris, frame_count, len(clips), size / (1024.0 * 1024.0), out_path))
    print("  bbox(f0)  min=(%.3f, %.3f, %.3f) max=(%.3f, %.3f, %.3f) 高=%.3f" % (
        bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2], bmax[1] - bmin[1]))
    print("  bbox(全帧) min=(%.3f, %.3f, %.3f) max=(%.3f, %.3f, %.3f)" % (
        all_lo[0], all_lo[1], all_lo[2], all_hi[0], all_hi[1], all_hi[2]))
    print("  文件长度 %d B（预期 %d B）%s" % (size, expect, "OK" if size == expect else "!! 不一致"))
    print("  SI_HERO_VERT_COUNT 应为 %d" % n_verts)
    bad = 0
    for fr in normals[:4]:
        for n in fr:
            if abs((n[0] ** 2 + n[1] ** 2 + n[2] ** 2) - 1.0) > 0.01:
                bad += 1
    print("  法线单位长度抽样：%s" % ("OK" if bad == 0 else "!! %d 个异常" % bad))
    for c in clips:
        print("    %-24s first=%-3d frames=%-3d loop=%d dur=%.3f" % (
            c["name"], c["first"], c["frames"], 1 if c["loop"] else 0, c["duration"]))
    if size != expect:
        raise SystemExit("文件长度与声明不一致")

    return {"verts": n_verts, "tris": n_tris, "frames": frame_count, "indices": indices,
            "positions": positions, "normals": normals, "colors": colors, "clips": clips}


# ── 离线拼图（正交投影 + 简单 Lambert，验证序列化/镜像/比例）────────────────
def render_sheet(baked, out_path, tile_w=210, tile_h=340):
    views = [
        ("Idle f0 正面", 0, 0.0, 0),
        ("Walk f3 正 3/4", 1, 35.0, 3),
        ("Walk f6 侧面", 1, 90.0, 6),
        ("Run f2 侧面", 2, 90.0, 2),
        ("Interact f8", 3, 20.0, 8),
        ("Chop f5 侧面", 4, 75.0, 5),
        ("Cheer f10", 5, -20.0, 10),
        ("Idle f0 背面", 0, 180.0, 0),
    ]
    tile_w = max(tile_w, 180)
    W = tile_w * len(views)
    H = tile_h
    img = bytearray(b"\x22\x24\x2b" * (W * H))
    light = norm3((0.45, 0.82, 0.55))

    for ti, (label, clip, deg, frame_in_clip) in enumerate(views):
        c = baked["clips"][clip]
        fi = c["first"] + min(frame_in_clip, c["frames"] - 1)
        pos = baked["positions"][fi]
        nrm = baked["normals"][fi]
        col = baked["colors"]

        a = math.radians(deg)
        ca, sa = math.cos(a), math.sin(a)

        def proj(p):
            x = p[0] * ca + p[2] * sa
            z = -p[0] * sa + p[2] * ca
            return x, p[1], z

        pp = [proj(p) for p in pos]
        nn = [proj(n) for n in nrm]
        # 正交：正面看 +Z 方向（屏幕 x 取 -x，因为角色面朝 +Z、相机在 +Z）
        s = (tile_h * 0.86) / 1.60
        ox = ti * tile_w + tile_w * 0.5
        oy = tile_h * 0.94

        zbuf = [-1e9] * (tile_w * tile_h)
        idxs = baked["indices"]
        for k in range(0, len(idxs) - 2, 3):
            tri = []
            for j in range(3):
                vi = idxs[k + j]
                p = pp[vi]
                sx = ox - p[0] * s
                sy = oy - p[1] * s
                tri.append((sx, sy, p[2], vi))
            minx = max(ti * tile_w, int(min(t[0] for t in tri)))
            maxx = min((ti + 1) * tile_w - 1, int(max(t[0] for t in tri)) + 1)
            miny = max(0, int(min(t[1] for t in tri)))
            maxy = min(tile_h - 1, int(max(t[1] for t in tri)) + 1)
            if minx > maxx or miny > maxy:
                continue
            (x0, y0, z0, i0), (x1, y1, z1, i1), (x2, y2, z2, i2) = tri
            den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(den) < 1e-9:
                continue
            for py in range(miny, maxy + 1):
                for px in range(minx, maxx + 1):
                    sx = px + 0.5
                    sy = py + 0.5
                    w0 = ((y1 - y2) * (sx - x2) + (x2 - x1) * (sy - y2)) / den
                    w1 = ((y2 - y0) * (sx - x2) + (x0 - x2) * (sy - y2)) / den
                    w2 = 1.0 - w0 - w1
                    if w0 < -0.002 or w1 < -0.002 or w2 < -0.002:
                        continue
                    z = w0 * z0 + w1 * z1 + w2 * z2
                    idx = (py - 0) * tile_w + (px - ti * tile_w)
                    if z <= zbuf[idx]:
                        continue
                    zbuf[idx] = z
                    n = (w0 * nn[i0][0] + w1 * nn[i1][0] + w2 * nn[i2][0],
                         w0 * nn[i0][1] + w1 * nn[i1][1] + w2 * nn[i2][1],
                         w0 * nn[i0][2] + w1 * nn[i1][2] + w2 * nn[i2][2])
                    n = norm3(n)
                    lam = max(0.0, n[0] * light[0] + n[1] * light[1] + n[2] * light[2])
                    shade = 0.42 + 0.72 * lam
                    cc = (w0 * col[i0][0] + w1 * col[i1][0] + w2 * col[i2][0],
                          w0 * col[i0][1] + w1 * col[i1][1] + w2 * col[i2][1],
                          w0 * col[i0][2] + w1 * col[i1][2] + w2 * col[i2][2])
                    r = min(255, int(cc[0] * shade * 255))
                    g = min(255, int(cc[1] * shade * 255))
                    b = min(255, int(cc[2] * shade * 255))
                    o = (py * W + px) * 3
                    img[o] = r
                    img[o + 1] = g
                    img[o + 2] = b
        # 分隔线
        for py in range(H):
            o = (py * W + ti * tile_w) * 3
            img[o] = img[o + 1] = img[o + 2] = 70
        print("  sheet tile: %s (clip=%s frame=%d)" % (label, baked["clips"][clip]["name"], frame_in_clip))
    png_encode(out_path, W, H, bytes(img))
    print("预览拼图 -> %s (%dx%d)" % (out_path, W, H))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=DEFAULT_SRC)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--variant", choices=["default", "casual"], default="default")
    ap.add_argument("--sheet", nargs="?", const=DEFAULT_SHEET, default=None)
    ap.add_argument("--no-flip", action="store_true", help="调试用：不做 x=-x 镜像")
    args = ap.parse_args()

    if not os.path.exists(args.src):
        print("!! 缺源文件 %s" % args.src)
        return 2
    baked = bake(args.src, args.out, args.variant, flip_x=not args.no_flip)
    if args.sheet:
        render_sheet(baked, args.sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())
