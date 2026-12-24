"""根据 island_513.raw 生成 Terrain.hlsl 可用的三层混合贴图 blendmap_island.dds。

Terrain.hlsl 中 blendPercents = { 1.0, blend0.y, blend0.z, ... }，
因此配合 NumLayers = 3 的材质顺序：
  layer0 = 沙滩（基底，权重恒 1）
  layer1 = 草地（权重取 G 通道 = blend0.y）
  layer2 = 岩石（权重取 B 通道 = blend0.z）
输出为未压缩 513x513 RGBA8 DDS（DX10 头，DXGI_FORMAT_R8G8B8A8_UNORM）。
"""
import math
import struct
import sys

SIZE = 513
HEIGHT_SCALE = 60.0
HEIGHT_OFFSET = -18.0
CELL_SPACING = 0.5


def smoothstep(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3.0 - 2.0 * t)


def write_rgba8_dds(path, w, h, pixels):
    dds = bytearray(b"DDS ")
    dds += struct.pack("<IiiI", 124, 0x1007, h, w)
    dds += struct.pack("<II", w * 4, 0)
    dds += struct.pack("<I", 1)
    dds += struct.pack("<11I", *([0] * 11))
    dds += struct.pack("<II4sIIIII", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    dds += struct.pack("<IIIII", 0x1000, 0, 0, 0, 0)
    assert len(dds) == 128
    # DXGI_FORMAT_R8G8B8A8_UNORM = 28, D3D10_RESOURCE_DIMENSION_TEXTURE2D = 3
    dds += struct.pack("<IIIII", 28, 3, 0, 1, 0)
    dds += pixels
    with open(path, "wb") as f:
        f.write(dds)


def main():
    raw = sys.argv[1] if len(sys.argv) > 1 else "Textures/terrain/island_513.raw"
    out = sys.argv[2] if len(sys.argv) > 2 else "Textures/terrain/blendmap_island.dds"

    with open(raw, "rb") as f:
        data = struct.unpack("<%dH" % (SIZE * SIZE), f.read())

    heights = [HEIGHT_SCALE * v / 65535.0 + HEIGHT_OFFSET for v in data]

    def at(row, col):
        row = max(0, min(SIZE - 1, row))
        col = max(0, min(SIZE - 1, col))
        return heights[row * SIZE + col]

    pixels = bytearray(SIZE * SIZE * 4)
    for row in range(SIZE):
        for col in range(SIZE):
            h = at(row, col)
            dhdx = (at(row, col + 1) - at(row, col - 1)) / (2.0 * CELL_SPACING)
            dhdz = (at(row + 1, col) - at(row - 1, col)) / (2.0 * CELL_SPACING)
            slope = math.sqrt(dhdx * dhdx + dhdz * dhdz)

            grass = smoothstep(1.2, 5.0, h) * (1.0 - smoothstep(0.55, 1.1, slope) * 0.6)
            rock = max(
                smoothstep(24.0, 34.0, h),
                smoothstep(0.55, 1.15, slope) * smoothstep(4.0, 9.0, h),
            )
            grass *= (1.0 - rock)

            i = (row * SIZE + col) * 4
            pixels[i] = 0                         # R: 未使用
            pixels[i + 1] = int(round(grass * 255))  # G: blend0.y = 草地权重
            pixels[i + 2] = int(round(rock * 255))   # B: blend0.z = 岩石权重
            pixels[i + 3] = 255

    write_rgba8_dds(out, SIZE, SIZE, pixels)
    print("wrote %s (%dx%d RGBA8 DDS, %d bytes)" % (out, SIZE, SIZE, 148 + len(pixels)))


if __name__ == "__main__":
    main()
