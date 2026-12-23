param(
    [Parameter(Mandatory=$true)][string]$Artwork,
    [ValidateSet('TheBigRadVIo','SpotifyStation','YTMusicRadio','LocalMusicRadio')][string]$Name = 'TheBigRadVIo'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../assets')).Path
$original = [Drawing.Image]::FromFile((Resolve-Path -LiteralPath $Artwork).Path)

function Render-Tile([Drawing.Rectangle]$area, [int]$side, [Drawing.Imaging.PixelFormat]$format) {
    $bitmap = [Drawing.Bitmap]::new($side, $side, $format)
    try {
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        $attributes = [Drawing.Imaging.ImageAttributes]::new()
        try {
            $graphics.Clear([Drawing.Color]::FromArgb(19, 12, 28))
            $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $attributes.SetWrapMode([Drawing.Drawing2D.WrapMode]::TileFlipXY)
            $dest = [Drawing.Rectangle]::new(0, 0, $side, $side)
            $graphics.DrawImage($original, $dest, $area.X, $area.Y, $area.Width, $area.Height,
                                [Drawing.GraphicsUnit]::Pixel, $attributes)
        } finally { $attributes.Dispose(); $graphics.Dispose() }
        return $bitmap
    } catch { $bitmap.Dispose(); throw }
}

function Save-PngBytes([Drawing.Bitmap]$bitmap) {
    $memory = [IO.MemoryStream]::new()
    try {
        $bitmap.Save($memory, [Drawing.Imaging.ImageFormat]::Png)
        return ,$memory.ToArray()
    } finally { $memory.Dispose() }
}

try {
    if ($original.Width -ne $original.Height -or $original.Width -lt 400) { throw 'Use the square master artwork.' }
    $side = $original.Width
    $whole = [Drawing.Rectangle]::new(0, 0, $side, $side)
    $art = Render-Tile $whole 512 ([Drawing.Imaging.PixelFormat]::Format24bppRgb)
    try { [IO.File]::WriteAllBytes((Join-Path $assets "$Name.png"), (Save-PngBytes $art)) }
    finally { $art.Dispose() }

    # The stations are textures in the game; the mod's own logo is only an icon.
    $tile = Render-Tile $whole 256 ([Drawing.Imaging.PixelFormat]::Format24bppRgb)
    if ($Name -ne 'TheBigRadVIo') { try {
        $bits = $tile.LockBits([Drawing.Rectangle]::new(0, 0, 256, 256),
            [Drawing.Imaging.ImageLockMode]::ReadOnly, $tile.PixelFormat)
        try {
            $rgb = [byte[]]::new(256 * 256 * 3)
            $row = [byte[]]::new(256 * 3)
            for ($y = 0; $y -lt 256; $y++) {
                [Runtime.InteropServices.Marshal]::Copy([IntPtr]::Add($bits.Scan0, $y * $bits.Stride), $row, 0, $row.Length)
                for ($i = 0; $i -lt $row.Length; $i += 3) {
                    $offset = $y * $row.Length + $i
                    $rgb[$offset] = $row[$i + 2]
                    $rgb[$offset + 1] = $row[$i + 1]
                    $rgb[$offset + 2] = $row[$i]
                }
            }
        } finally { $tile.UnlockBits($bits) }
        [IO.File]::WriteAllBytes((Join-Path $assets "$Name.rgb"), $rgb)
    } finally { $tile.Dispose() }
    return }
    $tile.Dispose()

    # At the smallest sizes only the VI of the lettering is readable. Crop that
    # portion of the supplied artwork and use the full square at larger sizes.
    $mark = [Drawing.Rectangle]::new([int]($side * 0.52), [int]($side * 0.605),
        [int]($side * 0.27), [int]($side * 0.27))
    $sizes = @(16, 24, 32, 48, 64, 128, 256)
    $images = foreach ($size in $sizes) {
        $area = if ($size -le 48) { $mark } else { $whole }
        $frame = Render-Tile $area $size ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try { ,(Save-PngBytes $frame) } finally { $frame.Dispose() }
    }
    $output = [IO.File]::Create((Join-Path $assets 'TheBigRadVIo.ico'))
    $writer = [IO.BinaryWriter]::new($output)
    try {
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]$sizes.Count)
        $offset = 6 + 16 * $sizes.Count
        for ($i = 0; $i -lt $sizes.Count; $i++) {
            $size = [byte]($sizes[$i] % 256)
            $data = [byte[]]$images[$i]
            $writer.Write($size)
            $writer.Write($size)
            $writer.Write([uint16]0)
            $writer.Write([uint16]1)
            $writer.Write([uint16]32)
            $writer.Write([uint32]$data.Length)
            $writer.Write([uint32]$offset)
            $offset += $data.Length
        }
        foreach ($bytes in $images) { $writer.Write([byte[]]$bytes) }
    } finally { $writer.Dispose() }
} finally { $original.Dispose() }
