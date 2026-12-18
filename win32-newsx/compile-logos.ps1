# Compile the checked-in company marks into premultiplied Direct2D tiles.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore
$output = Join-Path $PSScriptRoot 'build'
$discovery = Get-Item -LiteralPath (Join-Path $PSScriptRoot '..\native-newsx\resources\xiaohongshu.svg')
$files = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'logos') -File) + $discovery
$entries = foreach ($file in $files) {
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
        # The bundled marks use a square viewBox and a single path.
        [xml]$xml = Get-Content -LiteralPath $file.FullName -Raw -Encoding UTF8
        $paths = $xml.SelectNodes("//*[local-name()='path']")
        if ($paths.Count -ne 1) { throw "Expected one path for $code" }
        $path = $paths[0]
        $scale = 64 / [double]$xml.svg.viewBox.Split(' ')[2]
        $dc.PushTransform([Windows.Media.ScaleTransform]::new($scale,$scale))
        $brush = if ($file -eq $discovery) { [Windows.Media.Brushes]::White } elseif ($path.fill) { [Windows.Media.Brush]$path.fill } else { [Windows.Media.Brushes]::Black }
        $dc.DrawGeometry($brush,$null,[Windows.Media.Geometry]::Parse($path.d))
        $dc.Pop()
    }
    $dc.Close()
    $tile = [Windows.Media.Imaging.RenderTargetBitmap]::new(64,64,96,96,[Windows.Media.PixelFormats]::Pbgra32)
    $tile.Render($visual)
    $pixels = [byte[]]::new(64*64*4)
    $tile.CopyPixels($pixels,256,0)
    [IO.File]::WriteAllBytes((Join-Path $output "$code.bgra"),$pixels)
    '{0} RCDATA "build\\{0}.bgra"' -f $code
}
Set-Content -LiteralPath (Join-Path $output 'logos.rc') -Value $entries -Encoding ASCII
