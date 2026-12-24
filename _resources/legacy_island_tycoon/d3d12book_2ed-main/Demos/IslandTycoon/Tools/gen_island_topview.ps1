# 从 island_513.raw 生成海岛规划俯视图（PowerShell + GDI+，无需 Python）
# 用法: powershell -ExecutionPolicy Bypass -File gen_island_topview.ps1 <raw路径> <输出png>
param(
    [string]$RawPath = "Textures/terrain/island_513.raw",
    [string]$OutPath = "..\\..\\..\\..\\island_layout_topview.png"
)

Add-Type -AssemblyName System.Drawing

# ---------- 1. 读取高度图 ----------
$bytes = [System.IO.File]::ReadAllBytes($RawPath)
$N = 513
$H = New-Object 'double[,]' $N, $N
for ($y = 0; $y -lt $N; $y++) {
    $row = $y * $N
    for ($x = 0; $x -lt $N; $x++) {
        $i = ($row + $x) * 2
        $v = [int]$bytes[$i] -bor ([int]$bytes[$i + 1] -shl 8)
        $H[$y, $x] = 60.0 * $v / 65535.0 - 18.0
    }
}

# ---------- 2. 渲染地形底图 1024x1024 ----------
$S = 1024
$pxPerWorld = $S / 256.0
$bmp = New-Object System.Drawing.Bitmap $S, $S
$rect = New-Object System.Drawing.Rectangle 0, 0, $S, $S
$bmpData = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::WriteOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$pixels = New-Object 'byte[]' ($S * $S * 4)

# 光照方向（西北上方）
$Lx = -0.55; $Ly = 0.72; $Lz = -0.42
$Llen = [Math]::Sqrt($Lx * $Lx + $Ly * $Ly + $Lz * $Lz)
$Lx /= $Llen; $Ly /= $Llen; $Lz /= $Llen

for ($py = 0; $py -lt $S; $py++) {
    $hx = [int]([Math]::Round($py * 0.5))
    if ($hx -gt $N - 1) { $hx = $N - 1 }
    for ($px = 0; $px -lt $S; $px++) {
        $ix = [int]([Math]::Round($px * 0.5))
        if ($ix -gt $N - 1) { $ix = $N - 1 }

        $hC = $H[$hx, $ix]
        $xm = [Math]::Max(0, $ix - 1); $xp = [Math]::Min($N - 1, $ix + 1)
        $zm = [Math]::Max(0, $hx - 1); $zp = [Math]::Min($N - 1, $hx + 1)
        $dhdx = ($H[$hx, $xp] - $H[$hx, $xm]) / (($xp - $xm) * 0.5)
        $dhdz = ($H[$zp, $ix] - $H[$zm, $ix]) / (($zp - $zm) * 0.5)
        $slope = [Math]::Sqrt($dhdx * $dhdx + $dhdz * $dhdz)

        $nx = -$dhdx; $nz = -$dhdz; $nl = [Math]::Sqrt($nx * $nx + 1.0 + $nz * $nz)
        $shade = ($nx * $Lx + 1.0 * $Ly + $nz * $Lz) / $nl
        $shade = [Math]::Max(0.35, [Math]::Min(1.25, $shade + 0.55))

        if ($hC -lt 0.0) {
            $t = [Math]::Min(1.0, -$hC / 9.0)
            $r = 0.34 - 0.20 * $t; $g = 0.68 - 0.33 * $t; $b = 0.86 - 0.30 * $t
        } elseif ($hC -lt 1.3) {
            $r = 0.94; $g = 0.87; $b = 0.66
        } elseif ($slope -gt 1.15 -or $hC -gt 36.0) {
            $r = 0.57; $g = 0.60; $b = 0.64
        } else {
            $r = 0.38; $g = 0.60; $b = 0.30
            if ($hC -gt 26.0) { $r = 0.44; $g = 0.62; $b = 0.34 }
        }
        $r *= $shade; $g *= $shade; $b *= $shade
        if ([Math]::Abs($hC) -lt 0.3) { $r = 0.98; $g = 0.98; $b = 0.92 }

        $o = ($py * $S + $px) * 4
        $pixels[$o] = [byte]([Math]::Min(255, $b * 255))
        $pixels[$o + 1] = [byte]([Math]::Min(255, $g * 255))
        $pixels[$o + 2] = [byte]([Math]::Min(255, $r * 255))
        $pixels[$o + 3] = 255
    }
}
[System.Runtime.InteropServices.Marshal]::Copy($pixels, 0, $bmpData.Scan0, $pixels.Length)
$bmp.UnlockBits($bmpData)

# ---------- 3. 叠加规划标注 ----------
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias

$font = New-Object System.Drawing.Font "Microsoft YaHei UI", 13, ([System.Drawing.FontStyle]::Bold)
$fontBig = New-Object System.Drawing.Font "Microsoft YaHei UI", 17, ([System.Drawing.FontStyle]::Bold)
$fontSmall = New-Object System.Drawing.Font "Microsoft YaHei UI", 10

function W2P([double]$wx, [double]$wz) {
    $x = ($wx + 128.0) * $pxPerWorld
    $y = ($wz + 128.0) * $pxPerWorld
    return @($x, $y)
}

function DrawZone([double]$wx, [double]$wz, [double]$wr, $color, [string]$label) {
    $c = W2P $wx $wz
    $d = $wr * 2 * $pxPerWorld
    $x0 = $c[0] - $d / 2; $y0 = $c[1] - $d / 2
    $fill = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(48, $color))
    $pen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(220, $color), 3)
    $g.FillEllipse($fill, [single]$x0, [single]$y0, [single]$d, [single]$d)
    $g.DrawEllipse($pen, [single]$x0, [single]$y0, [single]$d, [single]$d)
    $sz = $g.MeasureString($label, $font)
    $tx = $c[0] - $sz.Width / 2
    $ty = $c[1] - $d / 2 - $sz.Height - 4
    if ($ty -lt 4) { $ty = $c[1] + $d / 2 + 4 }
    $halo = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(200, 0, 0, 0))
    $txt = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::White)
    $g.DrawString($label, $font, $halo, [single]($tx + 1), [single]($ty + 1))
    $g.DrawString($label, $font, $txt, [single]$tx, [single]$ty)
}

function DrawMarker([double]$wx, [double]$wz, $color, [string]$label) {
    $c = W2P $wx $wz
    $r = 9.0
    $pts = @(
        [System.Drawing.PointF]::new([single]$c[0], [single]($c[1] - $r)),
        [System.Drawing.PointF]::new([single]($c[0] + $r), [single]$c[1]),
        [System.Drawing.PointF]::new([single]$c[0], [single]($c[1] + $r)),
        [System.Drawing.PointF]::new([single]($c[0] - $r), [single]$c[1])
    )
    $fill = [System.Drawing.SolidBrush]::new($color)
    $pen = [System.Drawing.Pen]::new([System.Drawing.Color]::Black, 2)
    $g.FillPolygon($fill, $pts)
    $g.DrawPolygon($pen, $pts)
    $halo = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(210, 0, 0, 0))
    $txt = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::White)
    $g.DrawString($label, $fontSmall, $halo, [single]($c[0] + 12), [single]($c[1] - 7 + 1))
    $g.DrawString($label, $fontSmall, $txt, [single]($c[0] + 12), [single]($c[1] - 7))
}

# 网格（每 32 世界单位）
$gridPen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(70, 255, 255, 255), 1)
for ($w = -128; $w -le 128; $w += 32) {
    $p = W2P $w -128
    $g.DrawLine($gridPen, [single]$p[0], 0, [single]$p[0], $S)
    $p2 = W2P -128 $w
    $g.DrawLine($gridPen, 0, [single]$p2[1], $S, [single]$p2[1])
}

# 功能区
DrawZone 0 0 22 ([System.Drawing.Color]::Gold) "灯塔中央广场"
DrawZone -42 38 34 ([System.Drawing.Color]::LimeGreen) "林地·伐木区"
DrawZone 48 -40 30 ([System.Drawing.Color]::Silver) "岩壁·采石区"
DrawZone 8 58 32 ([System.Drawing.Color]::YellowGreen) "农田区"
DrawZone 0 -104 30 ([System.Drawing.Color]::SandyBrown) "沙滩·码头区"

# 建筑/装饰标记
DrawMarker 0 0 ([System.Drawing.Color]::Gold) "灯塔"
DrawMarker -9 -7 ([System.Drawing.Color]::Chocolate) "小屋1"
DrawMarker 10 8 ([System.Drawing.Color]::Chocolate) "小屋2"
DrawMarker 16 -4 ([System.Drawing.Color]::Chocolate) "小屋3"
DrawMarker -15 -3 ([System.Drawing.Color]::Chocolate) "小屋4"
DrawMarker -42 38 ([System.Drawing.Color]::DarkOliveGreen) "伐木场"
DrawMarker 48 -40 ([System.Drawing.Color]::DimGray) "采石场"
DrawMarker -8 55 ([System.Drawing.Color]::Olive) "农田1"
DrawMarker 20 50 ([System.Drawing.Color]::Olive) "农田2"
DrawMarker 0 -100 ([System.Drawing.Color]::SaddleBrown) "码头"

# 标题与图例
$titleBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(220, 255, 255, 255))
$titleBg = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(150, 0, 0, 0))
$g.FillRectangle($titleBg, 10, 10, 560, 78)
$g.DrawString("IslandTycoon 海岛场景规划 · 俯视图", $fontBig, $titleBrush, 20, 14)
$g.DrawString("1 格 = 32 世界单位 · 屏幕上方 = 北(-z) · 岛屿范围 [-128,128]", $fontSmall, $titleBrush, 20, 56)

$legendBg = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(165, 0, 0, 0))
$g.FillRectangle($legendBg, 10, $S - 190, 400, 180)
$g.DrawString("图例", $font, $titleBrush, 20, $S - 186)
$ly = $S - 156
$legend = @(
    @("深蓝=海面浅滩渐变", [System.Drawing.Color]::DodgerBlue),
    @("浅黄=沙滩（可建码头/防波堤）", [System.Drawing.Color]::Khaki),
    @("绿色=草地（主要可建区）", [System.Drawing.Color]::LimeGreen),
    @("灰=陡坡/高处岩石（采石）", [System.Drawing.Color]::Silver),
    @("菱形=建筑点位 · 圆圈=功能区", [System.Drawing.Color]::Gold)
)
foreach ($item in $legend) {
    $brush = [System.Drawing.SolidBrush]::new($item[1])
    $g.FillRectangle($brush, 22, $ly + 3, 14, 14)
    $g.DrawString($item[0], $fontSmall, $titleBrush, 42, $ly)
    $ly += 28
}

$g.Dispose()
$bmp.Save($OutPath, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
"SAVED: $OutPath"




