param([string]$NsisPath = $env:NEWSX_MAKENSIS)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$release = Join-Path $PSScriptRoot 'build\release'
$dist = Join-Path $root 'dist\win32'
$installer = Join-Path $dist 'NewsX-NSIS-Setup.exe'
$sdk = $env:NEWSX_WEBVIEW2_SDK
if (!$sdk) { $sdk = Join-Path $root 'native-newsx\.tools\webview2\sdk\build\native' }
if (!$NsisPath) {
    $NsisPath = Join-Path $root 'native-newsx\.tools\nsis-3.13\Bin\makensis.exe'
    if (!(Test-Path -LiteralPath $NsisPath)) { $NsisPath = (Get-Command makensis.exe).Source }
}
$previous = $env:NEWSX_BIN
try {
    $env:NEWSX_BIN = $release
    & (Join-Path $PSScriptRoot 'build.cmd')
    if ($LASTEXITCODE -ne 0) { throw "NewsX build failed ($LASTEXITCODE)" }
} finally {
    $env:NEWSX_BIN = $previous
}

$version = (Get-Item -LiteralPath (Join-Path $release 'NewsX.exe')).VersionInfo.ProductVersion
if (!$version) { throw 'Missing NewsX product version' }
$icon = Join-Path $root 'native-newsx\resources\newsx.ico'
$script = Join-Path $PSScriptRoot 'installer\NewsX.nsi'
New-Item -ItemType Directory -Path $dist -Force | Out-Null
& $NsisPath /V3 /INPUTCHARSET UTF8 "/DPAYLOAD_DIR=$release" "/DWEBVIEW_SDK=$sdk" "/DOUTPUT_FILE=$installer" "/DICON_FILE=$icon" "/DAPP_VERSION=$version" $script
if ($LASTEXITCODE -ne 0) { throw "NSIS build failed ($LASTEXITCODE)" }
Get-Item -LiteralPath $installer | Select-Object FullName, Length
Write-Output "SHA256 $((Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash)"
