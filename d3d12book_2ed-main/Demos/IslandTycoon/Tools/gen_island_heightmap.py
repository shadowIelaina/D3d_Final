"""生成 C24_Terrain::Terrain 可用的 16-bit 小岛高度图（仅用 Python 标准库）。

输出为小端 uint16 行优先 RAW：height = HeightScale * (v / 65535) + HeightOffset。
配套 InitInfo 建议：
    HeightmapWidth = HeightmapHeight = 513
    HeightScale = 60.0f, HeightOffset = -18.0f, CellSpacing = 0.5f
此时海平面 y = 0，岛屿最高约 42，可建区域需 y > 0.5。
"""
import math
import struct
import sys

SIZE = 513  # 必须为 32 * N + 1（Terrain::CellsPerPatch = 32）
HEIGHT_SCALE = 60.0
HEIGHT_OFFSET = -18.0
OUTPUT = "island_513.raw"


def hash2(x, y):
    n = math.sin(x * 127.1 + y * 311.7) * 43758.5453123
    return n - math.floor(n)


def value_noise(x, y):
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    ux = fx * fx * (3.0 - 2.0 * fx)
    uy = fy * fy * (3.0 - 2.0 * fy)
    a = hash2(ix, iy)
    b = hash2(ix + 1, iy)
    c = hash2(ix, iy + 1)
    d = hash2(ix + 1, iy + 1)
    return (a + (b - a) * ux) * (1.0 - uy) + (c + (d - c) * ux) * uy


def fbm(x, y):
    total = 0.0
    amp = 0.5
    freq = 1.0
    for _ in range(5):
        total += amp * value_noise(x * freq, y * freq)
        freq *= 2.03
        amp *= 0.5
    return total


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else OUTPUT
    values = []
    for row in range(SIZE):
        v = row / (SIZE - 1)
        for col in range(SIZE):
            u = col / (SIZE - 1)
            dx, dy = (u - 0.5) * 2.0, (v - 0.5) * 2.0
            # 椭圆岛 + 不规则海岸线
            angle = math.atan2(dy, dx)
            coast_warp = 0.08 * math.sin(angle * 3.0 + 0.7) + 0.05 * math.sin(angle * 5.0 - 1.1)
            r = math.sqrt(dx * dx + dy * dy) + coast_warp
            mask = max(0.0, 1.0 - r * r) ** 1.35
            detail = (fbm(u * 7.0, v * 7.0) - 0.5) * 0.45 * mask
            hill = 0.18 * math.exp(-((dx + 0.18) ** 2 + (dy - 0.12) ** 2) * 9.0)
            h = max(0.0, min(1.0, mask + detail + hill * mask))
            # 转为 16-bit unorm，保证外圈沉到水下
            values.append(int(round(h * 65535)))

    with open(path, "wb") as f:
        f.write(struct.pack("<%dH" % len(values), *values))
    print("wrote %s (%dx%d, %d bytes)" % (path, SIZE, SIZE, len(values) * 2))


if __name__ == "__main__":
    main()
