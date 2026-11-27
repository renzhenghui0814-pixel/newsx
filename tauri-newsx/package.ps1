param([string]$NsisPath = $env:NEWSX_MAKENSIS, [string]$WorkerDir = $env:NEWSX_WORKER_OUT)

$ErrorActionPreference = 'Stop'
$sourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$workspaceDir = Split-Path -Parent $sourceDir
$releaseDir = Join-Path $sourceDir 'src-tauri\target\release'
$distDir = Join-Path $workspaceDir 'dist'
$installer = Join-Path $distDir 'NewsX-NSIS-Setup.exe'
$mainExe = Join-Path $releaseDir 'NewsX.exe'
if ([string]::IsNullOrWhiteSpace($WorkerDir)) { $WorkerDir = Join-Path $releaseDir 'worker' }
$workerExe = Join-Path $WorkerDir 'newsx-worker.exe'
$workerDll = Join-Path $WorkerDir 'xmdapi.dll'
$notices = Join-Path $sourceDir 'frontend\third-party-notices.txt'
foreach ($file in @($mainExe, $workerExe, $workerDll, $notices)) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Required distribution file is missing: $file. Run tauri-newsx\build.cmd first."
    }
}

if ([string]::IsNullOrWhiteSpace($NsisPath)) {
    $sharedTool = Join-Path $workspaceDir 'native-newsx\.tools\nsis-3.13\Bin\makensis.exe'
    $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $sharedTool) {
        $NsisPath = $sharedTool
    } elseif ($command) {
        $NsisPath = $command.Source
    } else {
        $toolsDir = Join-Path $sourceDir '.tools'
        $NsisPath = Join-Path $toolsDir 'nsis-3.13\Bin\makensis.exe'
        if (-not (Test-Path -LiteralPath $NsisPath)) {
            New-Item -ItemType Directory -Path $toolsDir -Force | Out-Null
            $archive = Join-Path $toolsDir 'nsis-3.13.zip'
            if (-not (Test-Path -LiteralPath $archive)) {
                Invoke-WebRequest -Uri 'https://github.com/tauri-apps/binary-releases/releases/download/nsis-3.13/nsis-3.13.zip' -OutFile $archive
            }
            if ((Get-FileHash -LiteralPath $archive -Algorithm SHA1).Hash -ne 'DB14F8AF2EA346B786C6AE19343F61AAF5E09B8E') {
                throw 'NSIS archive checksum mismatch.'
            }
            Expand-Archive -LiteralPath $archive -DestinationPath $toolsDir -Force
        }
    }
}
if (-not (Test-Path -LiteralPath $NsisPath -PathType Leaf)) { throw "NSIS compiler was not found: $NsisPath" }

New-Item -ItemType Directory -Path $distDir -Force | Out-Null
$resolvedDist = (Resolve-Path -LiteralPath $distDir).Path
$stageDir = [IO.Path]::GetFullPath((Join-Path $resolvedDist 'newsx-tauri-stage'))
if (-not $stageDir.StartsWith($resolvedDist + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Unexpected staging directory.'
}
if (Test-Path -LiteralPath $stageDir) { Remove-Item -LiteralPath $stageDir -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $stageDir 'worker') -Force | Out-Null
try {
    Copy-Item -LiteralPath $mainExe -Destination (Join-Path $stageDir 'NewsX.exe')
    Copy-Item -LiteralPath $workerExe, $workerDll -Destination (Join-Path $stageDir 'worker')
    Copy-Item -LiteralPath $notices -Destination $stageDir
    $version = (Get-Content -Raw -LiteralPath (Join-Path $sourceDir 'package.json') | ConvertFrom-Json).version
    $script = Join-Path $sourceDir 'installer\NewsX.nsi'
    $icon = Join-Path $sourceDir 'src-tauri\icons\newsx.ico'
    & $NsisPath /V2 /INPUTCHARSET UTF8 "/DPAYLOAD_DIR=$stageDir" "/DOUTPUT_FILE=$installer" "/DICON_FILE=$icon" "/DAPP_VERSION=$version" $script
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $installer -PathType Leaf)) {
        throw "NSIS compilation failed with exit code $LASTEXITCODE."
    }
    Get-Item -LiteralPath $installer | Select-Object FullName, Length
    Get-FileHash -LiteralPath $installer -Algorithm SHA256
} finally {
    if (Test-Path -LiteralPath $stageDir) { Remove-Item -LiteralPath $stageDir -Recurse -Force }
}
