#!/usr/bin/env python3
# 列出 .git/index 里所有被跟踪的文件（无需 git 命令行）
import struct, os

GIT = r"C:\Users\lwf\Desktop\D3d_Final\.git"
with open(os.path.join(GIT, "index"), "rb") as f:
    data = f.read()
assert data[:4] == b"DIRC"
version, count = struct.unpack(">II", data[4:12])
off = 12
files = []
for _ in range(count):
    ctime, ctn, mtime, mtn, dev, ino, mode, uid, gid, size = struct.unpack(">10I", data[off:off+40])
    sha = data[off+40:off+60].hex()
    flags = struct.unpack(">H", data[off+60:off+62])[0]
    name_len = flags & 0x0FFF
    name = data[off+62:off+62+name_len].decode("utf-8", "replace")
    entry_len = (62 + name_len + 8) & ~7
    off += entry_len
    files.append((name, size, sha))

for name, size, sha in sorted(files):
    print(f"{size:>10}  {name}")
print(f"\n共 {len(files)} 个被跟踪文件")
