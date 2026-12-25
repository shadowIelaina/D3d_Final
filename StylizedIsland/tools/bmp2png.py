#!/usr/bin/env python3
# 把 MapBaker 输出的 BMP（8-bit 灰度调色板 或 24-bit 真彩）转成 PNG 便于肉眼对比
import struct, sys, zlib

def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    offset = struct.unpack("<I", data[10:14])[0]
    info_size = struct.unpack("<I", data[14:18])[0]
    w = struct.unpack("<i", data[18:22])[0]
    h = struct.unpack("<i", data[22:26])[0]
    bpp = struct.unpack("<H", data[28:30])[0]
    pixels = []
    if bpp == 8:
        # 调色板：info_size 之后 256*4 字节
        pal_start = 14 + info_size
        pal = []
        for i in range(256):
            b, g, r, _ = data[pal_start+i*4:pal_start+i*4+4]
            pal.append((r, g, b))
        row_size = (w + 3) & ~3
        for y in range(h):
            row_start = offset + (h - 1 - y) * row_size
            row = data[row_start:row_start + w]
            for x in range(w):
                pixels.append(pal[row[x]])
    elif bpp == 24:
        row_size = (w * 3 + 3) & ~3
        for y in range(h):
            row_start = offset + (h - 1 - y) * row_size
            row = data[row_start:row_start + row_size]
            for x in range(w):
                b, g, r = row[x*3:x*3+3]
                pixels.append((r, g, b))
    else:
        raise ValueError(f"unsupported bpp {bpp}")
    return w, h, pixels

def write_png(path, w, h, pixels):
    def chunk(typ, data):
        c = struct.pack(">I", len(data)) + typ + data
        return c + struct.pack(">I", zlib.crc32(typ + data) & 0xffffffff)
    sig = b"\x89PNG\r\n\x1a\n"
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    raw = b""
    for y in range(h):
        raw += b"\x00"
        for x in range(w):
            r, g, b = pixels[y*w + x]
            raw += bytes((r, g, b))
    idat = zlib.compress(raw)
    with open(path, "wb") as f:
        f.write(sig + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b""))

for src in sys.argv[1:]:
    w, h, px = read_bmp(src)
    dst = src.replace(".bmp", ".png")
    write_png(dst, w, h, px)
    print(f"{src} -> {dst}  ({w}x{h})")
