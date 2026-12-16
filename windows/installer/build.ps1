# Build the SpareCam Windows folder package + Inno Setup installer.
# Run from a Developer PowerShell on Windows after cmake/.NET publish prerequisites exist,
# or let GitHub Actions invoke the same steps.
param(
    [string]$Configuration = "Release",
    [string]$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
)

$ErrorActionPreference = "Stop"
Set-Location $RepoRoot

$sourceBuild = Join-Path $RepoRoot "windows\src\SpareCam.Source\build"
$outInstall = Join-Path $RepoRoot "windows\out-install"
$iss = Join-Path $RepoRoot "windows\installer\SpareCam.iss"

Write-Host "Building virtual camera DLL..."
cmake -S windows/src/SpareCam.Source -B $sourceBuild -A x64
cmake --build $sourceBuild --config $Configuration

Write-Host "Publishing self-contained app folder..."
if (Test-Path $outInstall) { Remove-Item -Recurse -Force $outInstall }
dotnet publish windows/src/SpareCam.App/SpareCam.App.csproj `
  -c $Configuration -r win-x64 --self-contained true `
  -o $outInstall

$dll = Join-Path $sourceBuild "$Configuration\SpareCam.Source.dll"
if (-not (Test-Path $dll)) {
    throw "Missing $dll"
}
Copy-Item $dll (Join-Path $outInstall "SpareCam.Source.dll") -Force

# Versioned shortcut icon (must match MyAppIconFile in SpareCam.iss). Bump the
# filename when artwork changes so Windows does not keep a stale icon-cache entry.
$iconSrc = Join-Path $RepoRoot "windows\src\SpareCam.App\SpareCam.ico"
$iconDst = Join-Path $outInstall "SpareCam-icon-v2.ico"
if (-not (Test-Path $iconSrc)) { throw "Missing $iconSrc" }
Copy-Item $iconSrc $iconDst -Force

$iscc = @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:LocalAppData}\Programs\Inno Setup 6\ISCC.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1

if (-not $iscc) {
    throw "Inno Setup 6 (ISCC.exe) not found. Install from https://jrsoftware.org/isinfo.php"
}

Write-Host "Compiling installer with $iscc ..."
& $iscc "/DSourceDir=$outInstall" $iss
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with $LASTEXITCODE" }

$setup = Join-Path $RepoRoot "SpareCam-windows-0.1.6-setup.exe"
if (-not (Test-Path $setup)) { throw "Installer not produced at $setup" }
Write-Host "Installer ready: $setup"
Get-Item $setup | Format-List FullName, Length, LastWriteTime
