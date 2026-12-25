#include "ui/BitmapFont.h"

#include <windows.h>   // GDI 光栅化中文点阵（gdi32；随 Win32 自带，无第三方依赖）

#include <cstring>
#include <unordered_map>
#include <vector>

#include "core/DescriptorHeap.h"
#include "core/Log.h"
#include "core/Uploader.h"

namespace si {
namespace {

// 5×7 点阵字模：'#' 表示亮点。索引 = 字符码 - 32（ASCII 32..126，共 95 个）
const char* kGlyphs[95][7] = {
    {".....", ".....", ".....", ".....", ".....", ".....", "....."},  // ' '
    {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."},  // '!'
    {".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."},  // '"'
    {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."},  // '#'
    {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."},  // '$'
    {"##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##"},  // '%'
    {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"},  // '&'
    {"..#..", "..#..", ".....", ".....", ".....", ".....", "....."},  // '\''
    {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."},  // '('
    {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."},  // ')'
    {".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."},  // '*'
    {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."},  // '+'
    {".....", ".....", ".....", ".....", ".##..", "..#..", ".#..."},  // ','
    {".....", ".....", ".....", "#####", ".....", ".....", "....."},  // '-'
    {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."},  // '.'
    {"....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."},  // '/'
    {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."},  // '0'
    {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."},  // '1'
    {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"},  // '2'
    {"####.", "....#", "....#", ".###.", "....#", "....#", "####."},  // '3'
    {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."},  // '4'
    {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."},  // '5'
    {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."},  // '6'
    {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."},  // '7'
    {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."},  // '8'
    {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."},  // '9'
    {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."},  // ':'
    {".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..."},  // ';'
    {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."},  // '<'
    {".....", ".....", "#####", ".....", "#####", ".....", "....."},  // '='
    {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."},  // '>'
    {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."},  // '?'
    {".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."},  // '@'
    {"..#..", ".#.#.", "#...#", "#...#", "#####", "#...#", "#...#"},  // 'A'
    {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."},  // 'B'
    {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."},  // 'C'
    {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."},  // 'D'
    {"#####", "#....", "#....", "####.", "#....", "#....", "#####"},  // 'E'
    {"#####", "#....", "#....", "####.", "#....", "#....", "#...."},  // 'F'
    {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."},  // 'G'
    {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"},  // 'H'
    {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."},  // 'I'
    {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."},  // 'J'
    {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"},  // 'K'
    {"#....", "#....", "#....", "#....", "#....", "#....", "#####"},  // 'L'
    {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"},  // 'M'
    {"#...#", "##..#", "#.#.#", "#.#.#", "#..##", "#...#", "#...#"},  // 'N'
    {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."},  // 'O'
    {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."},  // 'P'
    {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"},  // 'Q'
    {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"},  // 'R'
    {".####", "#....", "#....", ".###.", "....#", "....#", "####."},  // 'S'
    {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."},  // 'T'
    {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."},  // 'U'
    {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."},  // 'V'
    {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"},  // 'W'
    {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"},  // 'X'
    {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."},  // 'Y'
    {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"},  // 'Z'
    {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."},  // '['
    {"#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"},  // '\\'
    {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."},  // ']'
    {"..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."},  // '^'
    {".....", ".....", ".....", ".....", ".....", ".....", "#####"},  // '_'
    {".#...", "..#..", ".....", ".....", ".....", ".....", "....."},  // '`'
    {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"},  // 'a'
    {"#....", "#....", "####.", "#...#", "#...#", "#...#", "####."},  // 'b'
    {".....", ".....", ".###.", "#....", "#....", "#...#", ".###."},  // 'c'
    {"....#", "....#", ".####", "#...#", "#...#", "#...#", ".####"},  // 'd'
    {".....", ".....", ".###.", "#...#", "#####", "#....", ".###."},  // 'e'
    {"..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..."},  // 'f'
    {".....", ".####", "#...#", "#...#", ".####", "....#", ".###."},  // 'g'
    {"#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#"},  // 'h'
    {"..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."},  // 'i'
    {"...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."},  // 'j'
    {"#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."},  // 'k'
    {".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."},  // 'l'
    {".....", ".....", "##.#.", "#.#.#", "#.#.#", "#.#.#", "#...#"},  // 'm'
    {".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#"},  // 'n'
    {".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."},  // 'o'
    {".....", "####.", "#...#", "#...#", "####.", "#....", "#...."},  // 'p'
    {".....", ".####", "#...#", "#...#", ".####", "....#", "....#"},  // 'q'
    {".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."},  // 'r'
    {".....", ".....", ".####", "#....", ".###.", "....#", "####."},  // 's'
    {".#...", ".#...", "###..", ".#...", ".#...", ".#..#", "..##."},  // 't'
    {".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"},  // 'u'
    {".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."},  // 'v'
    {".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."},  // 'w'
    {".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"},  // 'x'
    {".....", "#...#", "#...#", "#...#", ".####", "....#", ".###."},  // 'y'
    {".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"},  // 'z'
    {"...##", "..#..", "..#..", ".#...", "..#..", "..#..", "...##"},  // '{'
    {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."},  // '|'
    {"##...", "..#..", "..#..", "...#.", "..#..", "..#..", "##..."},  // '}'
    {".....", ".....", ".#..#", "#.#.#", "#..#.", ".....", "....."},  // '~'
};

}  // namespace

// ─────────────────────────────────────────────────────────────
// 图集缓存（进程内）：ASCII 5×7 + 中文 GDI 点阵（宋体 12/16/24 px，非抗锯齿）
// 设备丢失重建只重传纹理，不重复光栅化。
// ─────────────────────────────────────────────────────────────
namespace {

#pragma comment(lib, "gdi32.lib")

// 每档字号在 26×26 格子里的墨迹窗口（像素）；24px 档宋体墨迹约 23px、起点偏 1px（见 kDrawShift）
inline constexpr uint32_t kInkSize[3] = {12, 16, 24};
inline constexpr int kDrawShift[3] = {0, 0, 1};

struct AtlasCache {
    bool asciiBuilt = false;
    bool cjkTried = false;   // 光栅化已尝试过（避免每次重建重复尝试）
    bool cjkOk = false;      // 中文点阵可用
    uint32_t cjkGlyphCount = 0;
    std::vector<uint8_t> pixels;               // kAtlasW × kAtlasH（R8）
    std::unordered_map<uint32_t, int> cellOf;  // 码点 → 起始格（连续 3 格：+0 = 12px / +1 = 16px / +2 = 24px）
};

AtlasCache& Cache() {
    static AtlasCache c;
    return c;
}

// UTF-8 解码一个码点并前进 p（非法序列返回 U+FFFD 并前进 1 字节）
uint32_t DecodeUtf8(const char*& p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c < 0x80u) {
        ++p;
        return c;
    }
    int extra = 0;
    uint32_t cp = 0;
    if ((c & 0xE0u) == 0xC0u) {
        cp = c & 0x1Fu;
        extra = 1;
    } else if ((c & 0xF0u) == 0xE0u) {
        cp = c & 0x0Fu;
        extra = 2;
    } else if ((c & 0xF8u) == 0xF0u) {
        cp = c & 0x07u;
        extra = 3;
    } else {
        ++p;
        return 0xFFFDu;
    }
    const char* q = p + 1;
    for (int i = 0; i < extra; ++i, ++q) {
        const unsigned char cc = static_cast<unsigned char>(*q);
        if ((cc & 0xC0u) != 0x80u) {   // 截断 / 非法续字节
            ++p;
            return 0xFFFDu;
        }
        cp = (cp << 6) | (cc & 0x3Fu);
    }
    p = q;
    return cp;
}

void BuildAsciiPixels(std::vector<uint8_t>& px) {
    px.assign(static_cast<size_t>(BitmapFont::kAtlasW) * BitmapFont::kAtlasH, 0);
    for (uint32_t cell = 0; cell < 96; ++cell) {
        const uint32_t cellX = cell % BitmapFont::kCols;
        const uint32_t cellY = cell / BitmapFont::kCols;
        for (uint32_t row = 0; row < 7; ++row) {
            for (uint32_t col = 0; col < 5; ++col) {
                const bool on = (cell == BitmapFont::kSolidCell) ? true : (kGlyphs[cell][row][col] == '#');
                if (!on) continue;
                const uint32_t x = cellX * BitmapFont::kCellW + 1 + col;   // 左边留 1px
                const uint32_t y = cellY * BitmapFont::kCellH + row;
                px[y * BitmapFont::kAtlasW + x] = 255;
            }
        }
    }
}

// 以 ASCII 字高（1080p 逻辑像素）选中文点阵档位：<13.2 → 12px；<19 → 16px；否则 24px
int PickBucket(float asciiGlyphHLogical) {
    if (asciiGlyphHLogical >= 19.0f) return 2;
    if (asciiGlyphHLogical >= 13.2f) return 1;
    return 0;
}

// 收集文案里出现的非 ASCII 码点（去重、保序；跳过全角空格 U+3000 与 BMP 之外的字符）
std::vector<uint32_t> CollectCodepoints(const char* vocab) {
    std::vector<uint32_t> out;
    std::unordered_map<uint32_t, int> seen;
    const char* p = vocab;
    while (p && *p) {
        const uint32_t cp = DecodeUtf8(p);
        if (cp < 0x80u || cp == 0x3000u || cp > 0xFFFFu || cp == 0xFFFDu) continue;
        if (seen.emplace(cp, 1).second) out.push_back(cp);
    }
    return out;
}

// GDI 光栅化：宋体 12/16/24 px（非抗锯齿 → 像素点阵），失败依次换 NSimSun / 微软雅黑 / 黑体
bool RasterizeCjk(AtlasCache& c, const char* vocab) {
    const std::vector<uint32_t> cps = CollectCodepoints(vocab);
    if (cps.empty()) return false;

    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) return false;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(BitmapFont::kAtlasW);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(BitmapFont::kAtlasH);   // 顶朝下
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmp || !bits) {
        DeleteDC(hdc);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(hdc, hbmp);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    const size_t dibBytes = static_cast<size_t>(BitmapFont::kAtlasW) * BitmapFont::kAtlasH * 4u;
    const uint8_t* dib = static_cast<const uint8_t*>(bits);

    struct Candidate {
        const wchar_t* face;
        BYTE quality;
    };
    const Candidate kFonts[] = {
        {L"SimSun", NONANTIALIASED_QUALITY},
        {L"NSimSun", NONANTIALIASED_QUALITY},
        {L"Microsoft YaHei", ANTIALIASED_QUALITY},
        {L"SimHei", ANTIALIASED_QUALITY},
    };

    auto countInk = [&](int x0, int y0, int w, int h) {
        int n = 0;
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) {
                if (dib[(static_cast<size_t>(y) * BitmapFont::kAtlasW + x) * 4u] > 32u) ++n;
            }
        }
        return n;
    };

    bool ok = false;
    for (const Candidate& cand : kFonts) {
        HFONT fonts[3] = {nullptr, nullptr, nullptr};
        for (int b = 0; b < 3; ++b) {
            fonts[b] = CreateFontW(-BitmapFont::kCjkSizes[b], 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, cand.quality,
                                   DEFAULT_PITCH | FF_DONTCARE, cand.face);
        }
        // 字体可用性验证：三档都能画出「中」的墨迹才采用
        bool usable = true;
        for (int b = 0; b < 3 && usable; ++b) {
            if (!fonts[b]) {
                usable = false;
                break;
            }
            SelectObject(hdc, fonts[b]);
            std::memset(bits, 0, 64 * 64 * 4);
            static const wchar_t kProbe[] = L"中";
            TextOutW(hdc, 2, 2, kProbe, 1);
            if (countInk(0, 0, 64, 64) < 8) usable = false;
        }
        if (!usable) {
            for (int b = 0; b < 3; ++b)
                if (fonts[b]) DeleteObject(fonts[b]);
            continue;
        }

        // 正式光栅化：每个字占连续 3 格（12 / 16 / 24 px），按格网绘制后拷贝 R 通道进图集
        std::memset(bits, 0, dibBytes);
        uint32_t next = 0;
        uint32_t drawn = 0;
        for (const uint32_t cp : cps) {
            if (next + 3 > BitmapFont::kCjkMaxCells) break;
            const wchar_t wch = static_cast<wchar_t>(cp);
            for (int b = 0; b < 3; ++b) {
                SelectObject(hdc, fonts[b]);
                const uint32_t cell = next + static_cast<uint32_t>(b);
                const int cx = static_cast<int>((cell % BitmapFont::kCjkCols) * BitmapFont::kCjkCell);
                const int cy = static_cast<int>(BitmapFont::kCjkTop + (cell / BitmapFont::kCjkCols) * BitmapFont::kCjkCell);
                TextOutW(hdc, cx + 1 - kDrawShift[b], cy + 1 - kDrawShift[b], &wch, 1);
            }
            for (int b = 0; b < 3; ++b) {
                const uint32_t cell = next + static_cast<uint32_t>(b);
                const uint32_t cx = (cell % BitmapFont::kCjkCols) * BitmapFont::kCjkCell;
                const uint32_t cy = BitmapFont::kCjkTop + (cell / BitmapFont::kCjkCols) * BitmapFont::kCjkCell;
                for (uint32_t y = 0; y < BitmapFont::kCjkCell; ++y) {
                    const uint8_t* src = dib + (static_cast<size_t>(cy + y) * BitmapFont::kAtlasW + cx) * 4u;
                    uint8_t* dst = c.pixels.data() + static_cast<size_t>(cy + y) * BitmapFont::kAtlasW + cx;
                    for (uint32_t x = 0; x < BitmapFont::kCjkCell; ++x) dst[x] = src[x * 4u];
                }
            }
            c.cellOf[cp] = static_cast<int>(next);
            next += 3;
            ++drawn;
        }
        for (int b = 0; b < 3; ++b) DeleteObject(fonts[b]);
        c.cjkGlyphCount = drawn;
        ok = drawn > 0;
        break;
    }

    SelectObject(hdc, oldBmp);
    DeleteObject(hbmp);
    DeleteDC(hdc);
    return ok;
}

}  // namespace

void BitmapFont::Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex,
                        const char* cjkVocabulary) {
    m_srvIndex = srvIndex;
    AtlasCache& c = Cache();
    if (!c.asciiBuilt) {
        BuildAsciiPixels(c.pixels);
        c.asciiBuilt = true;
    }
    if (cjkVocabulary && !c.cjkTried) {
        c.cjkTried = true;
        c.cjkOk = RasterizeCjk(c, cjkVocabulary);
        if (c.cjkOk) {
            LogInfo("中文点阵就绪: %u 个汉字 × 3 档（宋体 12/16/24 px，GDI 非抗锯齿）", c.cjkGlyphCount);
        } else {
            LogWarn("中文点阵不可用（系统缺中文字体？）→ 汉字将显示为 '?'");
        }
    }

    // 建纹理并上传（R8：ASCII 5×7 区 + 中文点阵区）
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = Texture2DDesc(kAtlasW, kAtlasH, DXGI_FORMAT_R8_UNORM);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                             nullptr, IID_PPV_ARGS(&m_texture)),
             "CreateCommittedResource(FontAtlas)");
    m_texture->SetName(L"BitmapFontAtlas");
    uploader.UploadTexture2D(m_texture.Get(), c.pixels.data(), kAtlasW, kAtlasH, DXGI_FORMAT_R8_UNORM);

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R8_UNORM;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(m_texture.Get(), &srv, srvHeap.Cpu(m_srvIndex));

    LogInfo("位图字体图集就绪: %ux%u (5x7 点阵 %u 格 + 中文 %u 字)", kAtlasW, kAtlasH, 96u, c.cjkGlyphCount);
}

void BitmapFont::Destroy() {
    m_texture.Reset();
}

void BitmapFont::GlyphUV(char c, float* outUV) {
    int code = static_cast<unsigned char>(c);
    if (code < 32 || code > 126) code = '?' - 32;
    else code -= 32;
    const uint32_t cellX = static_cast<uint32_t>(code) % kCols;
    const uint32_t cellY = static_cast<uint32_t>(code) / kCols;
    const float invW = 1.0f / static_cast<float>(kAtlasW);
    const float invH = 1.0f / static_cast<float>(kAtlasH);
    outUV[0] = (cellX * kCellW + 1.0f) * invW;
    outUV[1] = (cellY * kCellH) * invH;
    outUV[2] = (cellX * kCellW + 1.0f + kGlyphW) * invW;
    outUV[3] = (cellY * kCellH + kGlyphH) * invH;
}

void BitmapFont::SolidUV(float* outUV) {
    const uint32_t cellX = kSolidCell % kCols;
    const uint32_t cellY = kSolidCell / kCols;
    const float invW = 1.0f / static_cast<float>(kAtlasW);
    const float invH = 1.0f / static_cast<float>(kAtlasH);
    outUV[0] = (cellX * kCellW + 1.0f) * invW;
    outUV[1] = (cellY * kCellH + 1.0f) * invH;
    outUV[2] = (cellX * kCellW + 4.0f) * invW;
    outUV[3] = (cellY * kCellH + 5.0f) * invH;
}

bool BitmapFont::NextGlyph(const char*& p, float scale, float resScale, GlyphQuad& out) {
    out = GlyphQuad{};
    if (!p || !*p) return false;
    if (resScale <= 0.0f) resScale = 1.0f;
    const uint32_t cp = DecodeUtf8(p);

    if (cp == ' ') {
        out.space = true;
        out.advance = kAdvance * scale;
        return true;
    }
    if (cp >= 32u && cp <= 126u) {
        float uv[4];
        GlyphUV(static_cast<char>(cp), uv);
        out.w = kGlyphW * scale;
        out.h = kGlyphH * scale;
        out.advance = kAdvance * scale;
        for (int i = 0; i < 4; ++i) out.uv[i] = uv[i];
        return true;
    }

    const int bucket = PickBucket(kGlyphH * scale / resScale);
    if (cp == 0x3000u) {   // 全角空格：不画字，占一个汉字宽
        out.space = true;
        out.advance = (static_cast<float>(kCjkSizes[bucket]) + kCjkGap) * resScale;
        return true;
    }

    const AtlasCache& c = Cache();
    const auto it = c.cellOf.find(cp);
    if (c.cjkOk && it != c.cellOf.end()) {
        const uint32_t cell = static_cast<uint32_t>(it->second) + static_cast<uint32_t>(bucket);
        const uint32_t cx = (cell % kCjkCols) * kCjkCell;
        const uint32_t cy = kCjkTop + (cell / kCjkCols) * kCjkCell;
        const float size = static_cast<float>(kInkSize[bucket]);
        const float invW = 1.0f / static_cast<float>(kAtlasW);
        const float invH = 1.0f / static_cast<float>(kAtlasH);
        out.uv[0] = (static_cast<float>(cx) + 1.0f) * invW;
        out.uv[1] = (static_cast<float>(cy) + 1.0f) * invH;
        out.uv[2] = (static_cast<float>(cx) + 1.0f + size) * invW;
        out.uv[3] = (static_cast<float>(cy) + 1.0f + size) * invH;
        const float px = size * resScale;
        out.w = px;
        out.h = px;
        out.yOff = (kGlyphH * scale - px) * 0.5f;   // 汉字按 ASCII 字高垂直居中
        out.advance = (size + kCjkGap) * resScale;
        return true;
    }

    // 缺字 / 中文不可用 → 与 ASCII 未知字符一致的 '?' 兜底
    float uv[4];
    GlyphUV('?', uv);
    out.w = kGlyphW * scale;
    out.h = kGlyphH * scale;
    out.advance = kAdvance * scale;
    for (int i = 0; i < 4; ++i) out.uv[i] = uv[i];
    return true;
}

float BitmapFont::TextWidth(const char* text, float scale, float resScale) {
    const char* p = text;
    GlyphQuad g;
    float total = 0.0f;
    float lastTrail = 0.0f;
    while (NextGlyph(p, scale, resScale, g)) {
        total += g.advance;
        lastTrail = g.space ? g.advance : (g.advance - g.w);
    }
    return total > 0.0f ? total - lastTrail : 0.0f;
}

bool BitmapFont::CjkReady() {
    return Cache().cjkOk;
}

uint32_t BitmapFont::CjkGlyphCount() {
    return Cache().cjkGlyphCount;
}

}  // namespace si
