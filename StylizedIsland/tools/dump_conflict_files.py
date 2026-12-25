#!/usr/bin/env python3
# 完整读 git 对象库（loose + packfile），取出指定 commit 上某文件内容
import struct, zlib, os, sys, hashlib

GIT = r"C:\Users\lwf\Desktop\D3d_Final\.git"

# ---------- packfile 索引 ----------
_pack_cache = {}

def _load_pack(idx_path):
    """读 .idx v2，返回 {sha: (pack_file_path, offset)}"""
    pack_path = idx_path[:-4] + ".pack"
    with open(idx_path, "rb") as f:
        data = f.read()
    assert data[:4] == b"\xfftOc", "not idx v2"
    version = struct.unpack(">I", data[4:8])[0]
    assert version == 2
    # fanout
    fanout = struct.unpack(">256I", data[8:8+1024])
    # sha 表从 8+1024 开始，共 fanout[255] 个
    total = fanout[255]
    sha_start = 8 + 1024
    crc_start = sha_start + total * 20
    offset_start = crc_start + total * 4
    large_offset_start = offset_start + total * 4
    result = {}
    for i in range(total):
        sha = data[sha_start + i*20 : sha_start + i*20 + 20].hex()
        off = struct.unpack(">I", data[offset_start + i*4 : offset_start + i*4 + 4])[0]
        if off & 0x80000000:
            # large offset table
            lo = off & 0x7fffffff
            off = struct.unpack(">Q", data[large_offset_start + lo*8 : large_offset_start + lo*8 + 8])[0]
        result[sha] = (pack_path, off)
    return result

def _build_pack_index():
    packs_dir = os.path.join(GIT, "objects", "pack")
    combined = {}
    for fn in os.listdir(packs_dir):
        if fn.endswith(".idx"):
            idx = os.path.join(packs_dir, fn)
            combined.update(_load_pack(idx))
    return combined

PACK_INDEX = None

def _read_pack_object(pack_path, offset):
    with open(pack_path, "rb") as f:
        f.seek(offset)
        # 读 type + size（可变长）
        b = f.read(1)[0]
        obj_type = (b >> 4) & 7
        size = b & 0x0f
        shift = 4
        while b & 0x80:
            b = f.read(1)[0]
            size |= (b & 0x7f) << shift
            shift += 7
        if obj_type == 6:  # OFS_DELTA
            b = f.read(1)[0]
            delta_off = b & 0x7f
            while b & 0x80:
                b = f.read(1)[0]
                delta_off = ((delta_off + 1) << 7) | (b & 0x7f)
            base_offset = offset - delta_off
            _, base_data = _read_pack_object(pack_path, base_offset)
            # 流式 zlib 解压 delta（delta 长度未知，用 decompressobj 读完流）
            d = zlib.decompressobj()
            delta = d.decompress(f.read())
            return "blob", _apply_delta_bytes(base_data, delta)
        elif obj_type == 7:  # REF_DELTA
            base_sha = f.read(20).hex()
            d = zlib.decompressobj()
            delta = d.decompress(f.read())
            _, base_data = read_object(base_sha)
            return "blob", _apply_delta_bytes(base_data, delta)
        else:
            d = zlib.decompressobj()
            raw = d.decompress(f.read())
            types = {1: "commit", 2: "tree", 3: "blob", 4: "tag"}
            return types.get(obj_type, f"type{obj_type}"), raw

def _apply_delta_bytes(base, delta):
    pos = 0
    def read_varint(d, p):
        r = 0; s = 0
        while True:
            b = d[p]; p += 1
            r |= (b & 0x7f) << s
            if not (b & 0x80): break
            s += 7
        return r, p
    base_size, pos = read_varint(delta, pos)
    new_size, pos = read_varint(delta, pos)
    out = b""
    while pos < len(delta):
        op = delta[pos]; pos += 1
        if op & 0x80:
            off = 0; sz = 0
            for i in range(4):
                if op & (1 << i):
                    off |= delta[pos] << (8*i); pos += 1
            for i in range(3):
                if op & (0x10 << i):
                    sz |= delta[pos] << (8*i); pos += 1
            if sz == 0: sz = 0x10000
            out += base[off:off+sz]
        elif op:
            out += delta[pos:pos+op]; pos += op
        else:
            break
    return out

def read_object(sha):
    global PACK_INDEX
    # loose
    loose = os.path.join(GIT, "objects", sha[:2], sha[2:])
    if os.path.exists(loose):
        with open(loose, "rb") as f:
            raw = zlib.decompress(f.read())
        nul = raw.index(b"\0")
        typ, size = raw[:nul].decode().split()
        return typ, raw[nul+1:]
    # pack
    if PACK_INDEX is None:
        PACK_INDEX = _build_pack_index()
    if sha in PACK_INDEX:
        pack_path, off = PACK_INDEX[sha]
        return _read_pack_object(pack_path, off)
    return None, None

def parse_commit(sha):
    typ, data = read_object(sha)
    text = data.decode("utf-8", "replace")
    tree = None
    for line in text.split("\n"):
        if line.startswith("tree "):
            tree = line[5:].strip(); break
    return tree

def get_file_blob(commit_sha, path):
    """从 commit 取出某路径的 blob 内容"""
    tree = parse_commit(commit_sha)
    parts = path.split("/")
    cur = tree
    for p in parts[:-1]:
        # 找目录
        typ, data = read_object(cur)
        pos = 0
        found = None
        while pos < len(data):
            nul = data.index(b"\0", pos)
            mode, name = data[pos:nul].decode().split(" ", 1)
            sha = data[nul+1:nul+21].hex()
            if name == p:
                found = sha; break
            pos = nul + 21
        if found is None:
            return None
        cur = found
    # 最后一级：找文件
    typ, data = read_object(cur)
    pos = 0
    while pos < len(data):
        nul = data.index(b"\0", pos)
        mode, name = data[pos:nul].decode().split(" ", 1)
        sha = data[nul+1:nul+21].hex()
        if name == parts[-1]:
            _, content = read_object(sha)
            return content.decode("utf-8", "replace") if content else ""
        pos = nul + 21
    return None

if __name__ == "__main__":
    main_sha = "cd22bfdc6bb2891cd6a0ba5b345457916599432c"
    en_b_sha = "b15a60351e2184cb93d634a7519def237bca71af"
    targets = [
        "StylizedIsland/docs/STATUS.md",
        "StylizedIsland/docs/WORKLOG.md",
        "StylizedIsland/src/gameplay/GameContract.h",
    ]
    for label, sha in [("origin/main", main_sha), ("En-B", en_b_sha)]:
        print(f"\n{'='*60}\n{label} ({sha[:8]})\n{'='*60}")
        for t in targets:
            content = get_file_blob(sha, t)
            if content is None:
                print(f"\n--- {t}: <不存在> ---")
            else:
                lines = content.split("\n")
                print(f"\n--- {t}: {len(content)} 字节, {len(lines)} 行 ---")
                # 打印前 15 行 + 后 5 行
                for ln in lines[:15]:
                    print("  " + ln)
                if len(lines) > 20:
                    print(f"  ... ({len(lines)-20} 行省略) ...")
                    for ln in lines[-5:]:
                        print("  " + ln)
