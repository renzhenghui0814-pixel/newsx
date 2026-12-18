# Compile the checked-in company marks into premultiplied Direct2D tiles.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore
$output = Join-Path $PSScriptRoot 'build'
$discovery = Get-Item -LiteralPath (Join-Path $PSScriptRoot '..\native-newsx\resources\xiaohongshu.svg')
$files = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'logos') -File) + $discovery
$us = Join-Path $PSScriptRoot 'logos\us'
$files += @(Get-ChildItem -LiteralPath $us -Filter '*.svg' -File)
$entries = foreach ($file in $files) {
    $packed = $file.DirectoryName -eq $us
    if ($file.Extension -notin '.ico','.png','.svg') { continue }
    $code = if ($file -eq $discovery) { 'REDNOTE' } else { $file.BaseName }
    if ($file -ne $discovery -and $code -cnotmatch '^(SH|SZ|BJ|US)[A-Z0-9]{1,6}$') { throw "Invalid symbol $code" }
    $visual = [Windows.Media.DrawingVisual]::new()
    $dc = $visual.RenderOpen()
    if ($file.Extension -ne '.svg') {
        $icon = [Windows.Media.Imaging.BitmapFrame]::Create([uri]$file.FullName)
        $ratio = 64 / [Math]::Max($icon.PixelWidth,$icon.PixelHeight)
        $w = $icon.PixelWidth * $ratio
        $h = $icon.PixelHeight * $ratio
        $dc.DrawImage($icon,[Windows.Rect]::new((64-$w)/2,(64-$h)/2,$w,$h))
    } else {
        # US marks also use non-square viewBoxes with non-zero origins.
        [xml]$xml = Get-Content -LiteralPath $file.FullName -Raw -Encoding UTF8
        $paths = $xml.SelectNodes("//*[local-name()='path']")
        if (!$paths.Count) { throw "Missing paths for $code" }
        [double[]]$view = $xml.svg.viewBox.Split(' ')
        $scale = 64 / [Math]::Max($view[2],$view[3])
        $dx = 32 - ($view[0]+$view[2]/2)*$scale
        $dy = 32 - ($view[1]+$view[3]/2)*$scale
        $dc.PushTransform([Windows.Media.MatrixTransform]::new($scale,0,0,$scale,$dx,$dy))
        foreach ($path in $paths) {
            $brush = if ($file -eq $discovery) { [Windows.Media.Brushes]::White } elseif ($path.fill) { [Windows.Media.Brush]$path.fill } else { [Windows.Media.Brushes]::Black }
            $geometry = if ($packed) { "F1 " + $path.d } else { $path.d }
            $dc.DrawGeometry($brush,$null,[Windows.Media.Geometry]::Parse($geometry))
        }
        $dc.Pop()
    }
    $dc.Close()
    $tile = [Windows.Media.Imaging.RenderTargetBitmap]::new(64,64,96,96,[Windows.Media.PixelFormats]::Pbgra32)
    $tile.Render($visual)
    if ($packed) {
        # Keep the growing US collection compressed in the executable.
        $encoder = [Windows.Media.Imaging.PngBitmapEncoder]::new()
        $encoder.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($tile))
        $stream = [IO.File]::Create((Join-Path $output "$code.png"))
        try { $encoder.Save($stream) } finally { $stream.Dispose() }
        '{0} RCDATA "build\\{0}.png"' -f $code
        continue
    }
    $pixels = [byte[]]::new(64*64*4)
    $tile.CopyPixels($pixels,256,0)
    [IO.File]::WriteAllBytes((Join-Path $output "$code.bgra"),$pixels)
    '{0} RCDATA "build\\{0}.bgra"' -f $code
}
Set-Content -LiteralPath (Join-Path $output 'logos.rc') -Value $entries -Encoding ASCII
