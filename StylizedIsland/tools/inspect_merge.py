#!/usr/bin/env python3
# 不依赖 git 命令行，直接读 .git 对象库，对比两个分支上 3 个冲突文件的内容
import struct, zlib, os, sys

GIT = r"C:\Users\lwf\Desktop\D3d_Final\.git"

def read_ref(path):
    p = os.path.join(GIT, path)
    with open(p, "r") as f:
        return f.read().strip()

def read_object(sha):
    """读 git 对象（处理 loose + packed）"""
    # 先试 loose
    loose = os.path.join(GIT, "objects", sha[:2], sha[2:])
    if os.path.exists(loose):
        with open(loose, "rb") as f:
            raw = zlib.decompress(f.read())
        # 头: "<type> <size>\0"
        nul = raw.index(b"\0")
        header = raw[:nul].decode()
        typ, size = header.split()
        return typ, raw[nul+1:]
    # 试 packed
    return None, None

def parse_commit(sha):
    typ, data = read_object(sha)
    text = data.decode("utf-8", "replace")
    tree = None
    parents = []
    for line in text.split("\n"):
        if line.startswith("tree "):
            tree = line[5:].strip()
        elif line.startswith("parent "):
            parents.append(line[7:].strip())
        elif line.strip() == "":
            break
    return tree, parents

def parse_tree(sha, prefix=""):
    """递归列 tree，返回 {路径: blob_sha}"""
    result = {}
    typ, data = read_object(sha)
    if typ != "tree":
        return result
    pos = 0
    while pos < len(data):
        nul = data.index(b"\0", pos)
        meta = data[pos:nul].decode()
        mode, name = meta.split(" ", 1)
        entry_sha = data[nul+1:nul+21].hex()
        path = prefix + name
        if mode == "40000":  # 目录
            result.update(parse_tree(entry_sha, path + "/"))
        else:
            result[path] = entry_sha
        pos = nul + 21
    return result

# 读两个分支头
en_b = read_ref("refs/heads/En-B")
main = read_ref("refs/remotes/origin/main")
print(f"En-B      = {en_b}")
print(f"origin/main = {main}")

for label, ref in [("En-B", en_b), ("origin/main", main)]:
    tree, parents = parse_commit(ref)
    print(f"\n===== {label} (tree={tree[:8]}...) =====")
    files = parse_tree(tree)
    for target in ["StylizedIsland/docs/STATUS.md",
                   "StylizedIsland/docs/WORKLOG.md",
                   "StylizedIsland/src/gameplay/GameContract.h"]:
        if target in files:
            print(f"  {target}: {files[target][:10]}...")
        else:
            print(f"  {target}: <不存在>")
