#!/usr/bin/env python3
# 从 .git 仓库提取被覆盖的 props.siprop（无需 git 命令行）
# 原理：读 .git/index 找到 assets/props.siprop 的 blob SHA1，再从 .git/objects 解出 zlib 压缩对象
import struct, zlib, hashlib, os, sys

ROOT = r"C:\Users\lwf\Desktop\D3d_Final"
GIT = os.path.join(ROOT, ".git")
TARGET = "StylizedIsland/assets/props.siprop"   # index 里的相对路径（POSIX 风格）

def read_index():
    with open(os.path.join(GIT, "index"), "rb") as f:
        data = f.read()
    assert data[:4] == b"DIRC", "not a git index"
    version, count = struct.unpack(">II", data[4:12])
    off = 12
    entries = {}
    for _ in range(count):
        # entry 固定 62 字节：
        #   ctime(4) ctime_ns(4) mtime(4) mtime_ns(4) dev(4) ino(4) mode(4) uid(4) gid(4) size(4) = 40
        #   sha(20) flags(2)
        ctime, ctn, mtime, mtn, dev, ino, mode, uid, gid, size = struct.unpack(">10I", data[off:off+40])
        sha = data[off+40:off+60].hex()
        flags = struct.unpack(">H", data[off+60:off+62])[0]
        name_len = flags & 0x0FFF
        name = data[off+62:off+62+name_len].decode("utf-8", "replace")
        # entry 总长（62 + name）向上对齐到 8 字节
        entry_len = (62 + name_len + 8) & ~7
        off += entry_len
        entries[name] = (sha, size)
    return entries

def read_blob(sha):
    # 松散对象：objects/ab/cdef...
    path = os.path.join(GIT, "objects", sha[:2], sha[2:])
    if os.path.exists(path):
        with open(path, "rb") as f:
            raw = zlib.decompress(f.read())
        nul = raw.index(b"\0")
        header = raw[:nul].decode()
        assert header.startswith("blob"), header
        return raw[nul+1:]
    # 否则从 packfile 解
    return read_blob_from_pack(sha)

def read_pack_index():
    """返回 {sha: offset}；读 .pack 同名 .idx (v2)。"""
    pack_dir = os.path.join(GIT, "objects", "pack")
    if not os.path.isdir(pack_dir):
        return {}
    result = {}
    for idx in os.listdir(pack_dir):
        if not idx.endswith(".idx"):
            continue
        with open(os.path.join(pack_dir, idx), "rb") as f:
            data = f.read()
        assert data[:4] == b"\xfftOc", "idx v2 magic"
        version = struct.unpack(">I", data[4:8])[0]
        assert version == 2
        # fan-out: 256 个计数
        fanout = struct.unpack(">256I", data[8:8+1024])
        total = fanout[255]
        # sha 表: [8+1024, 8+1024+total*20)
        sha_base = 8 + 1024
        # crc 表
        crc_base = sha_base + total * 20
        # offset 表
        off_base = crc_base + total * 4
        # 4 字节 offset 表 + 大 offset 表
        offsets = struct.unpack(">%dI" % total, data[off_base:off_base+total*4])
        large_base = off_base + total * 4
        large_offsets = []
        try:
            large_offsets = struct.unpack(">%dQ" % total, data[large_base:large_base+total*8])
        except Exception:
            pass
        for i in range(total):
            s = data[sha_base+i*20:sha_base+(i+1)*20].hex()
            o = offsets[i]
            if o & 0x80000000:  # 大 offset 引用
                o = large_offsets[o & 0x7FFFFFFF]
            result[s] = o
    return result

def read_blob_from_pack(sha):
    pack_dir = os.path.join(GIT, "objects", "pack")
    pack_file = None
    for f in os.listdir(pack_dir):
        if f.endswith(".pack"):
            pack_file = os.path.join(pack_dir, f)
            break
    if not pack_file:
        return None
    offsets = read_pack_index()
    if sha not in offsets:
        return None
    with open(pack_file, "rb") as f:
        data = f.read()
    off = offsets[sha]
    # 解析对象头（可变长度类型+大小）
    b = data[off]
    obj_type = (b >> 4) & 7
    size = b & 0x0F
    shift = 4
    p = off + 1
    while b & 0x80:
        b = data[p]; p += 1
        size |= (b & 0x7F) << shift
        shift += 7
    # 类型: 1=commit 2=tree 3=blob 6=ofs_delta 7=ref_delta
    if obj_type == 3:
        raw = zlib.decompressobj().decompress(data[p:])
        return raw[:size]
    elif obj_type == 6:  # ofs_delta
        # 读负 offset（可变长度）
        b = data[p]; p += 1
        base_off = b & 0x7F
        while b & 0x80:
            b = data[p]; p += 1
            base_off = ((base_off + 1) << 7) | (b & 0x7F)
        base_pos = off - base_off
        base = unpack_pack_object(data, base_pos)
        delta = zlib.decompressobj().decompress(data[p:])
        return apply_delta(base, delta)
    return None

def unpack_pack_object(data, pos):
    """递归解 pack 对象（可能是 delta），返回原始 blob 内容。"""
    b = data[pos]
    obj_type = (b >> 4) & 7
    size = b & 0x0F
    shift = 4
    p = pos + 1
    while b & 0x80:
        b = data[p]; p += 1
        size |= (b & 0x7F) << shift
        shift += 7
    if obj_type == 3:
        return zlib.decompressobj().decompress(data[p:])[:size]
    if obj_type == 6:
        b = data[p]; p += 1
        base_off = b & 0x7F
        while b & 0x80:
            b = data[p]; p += 1
            base_off = ((base_off + 1) << 7) | (b & 0x7F)
        base = unpack_pack_object(data, pos - base_off)
        delta = zlib.decompressobj().decompress(data[p:])
        return apply_delta(base, delta)
    return b""

def apply_delta(base, delta):
    """应用 git delta 到 base。"""
    def read_var(buf, p):
        r = 0; s = 0
        while True:
            b = buf[p]; p += 1
            r |= (b & 0x7F) << s
            if not (b & 0x80):
                break
            s += 7
        return r, p
    # 源大小
    _, p = read_var(delta, 0)
    # 目标大小
    _, p = read_var(delta, p)
    out = bytearray()
    while p < len(delta):
        op = delta[p]; p += 1
        if op & 0x80:
            # copy: offset + size
            off = 0; sz = 0
            if op & 0x01: off |= delta[p]; p += 1
            if op & 0x02: off |= delta[p] << 8; p += 1
            if op & 0x04: off |= delta[p] << 16; p += 1
            if op & 0x08: off |= delta[p] << 24; p += 1
            if op & 0x10: sz |= delta[p]; p += 1
            if op & 0x20: sz |= delta[p] << 8; p += 1
            if op & 0x40: sz |= delta[p] << 16; p += 1
            if sz == 0: sz = 0x10000
            out += base[off:off+sz]
        elif op != 0:
            # insert  literal op 字节
            out += delta[p:p+op]
            p += op
        else:
            raise ValueError("delta op 0")
    return bytes(out)

entries = read_index()
if TARGET not in entries:
    # 兼容路径分隔
    cand = [k for k in entries if k.endswith("props.siprop")]
    print("TARGET not found; candidates:", cand)
    sys.exit(1)

sha, size = entries[TARGET]
print("index entry: %s  sha=%s  size=%d" % (TARGET, sha, size))
content = read_blob(sha)
if content is None:
    print("!! blob 在 packfile 中，松散对象不存在；需要 git 解包")
    sys.exit(2)
print("blob 解出 %d 字节" % len(content))

out = os.path.join(ROOT, TARGET.replace("/", os.sep))
with open(out, "wb") as f:
    f.write(content)
print("已写回: %s (%d 字节)" % (out, len(content)))
