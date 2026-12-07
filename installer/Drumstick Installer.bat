@echo off
title Drumstick Installer
powershell -NoProfile -ExecutionPolicy Bypass -Command "$f='%~f0'; $s=Get-Content -Raw $f; $i=$s.IndexOf('#PSSTART'); iex $s.Substring($i)"
echo.
pause
exit /b

#PSSTART
$ErrorActionPreference = 'Stop'
Write-Host ''
Write-Host '  Drumstick Installer' -ForegroundColor Yellow
Write-Host ''

# Find Steam
$steam = $null
foreach ($key in 'HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam', 'HKLM:\SOFTWARE\Valve\Steam') {
    try {
        $p = (Get-ItemProperty $key -ErrorAction Stop)
        if ($p.SteamPath) { $steam = $p.SteamPath; break }
        if ($p.InstallPath) { $steam = $p.InstallPath; break }
    } catch {}
}
if (-not $steam) { $steam = 'C:\Program Files (x86)\Steam' }
$steam = $steam -replace '/', '\'

# Every Steam library folder, then look for Geometry Dash in each
$libraries = @($steam)
$vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
if (Test-Path $vdf) {
    foreach ($m in [regex]::Matches((Get-Content -Raw $vdf), '"path"\s+"([^"]+)"')) {
        $libraries += ($m.Groups[1].Value -replace '\\\\', '\')
    }
}
$gd = $null
foreach ($lib in ($libraries | Select-Object -Unique)) {
    $candidate = Join-Path $lib 'steamapps\common\Geometry Dash'
    if (Test-Path (Join-Path $candidate 'GeometryDash.exe')) { $gd = $candidate; break }
}
if (-not $gd) {
    Write-Host '  Could not find Geometry Dash. Is it installed through Steam?' -ForegroundColor Red
    return
}
Write-Host "  Found Geometry Dash: $gd"

# Geode has to be installed first
if (-not (Test-Path (Join-Path $gd 'Geode.dll'))) {
    Write-Host ''
    Write-Host '  Geode is not installed yet. Opening the Geode download page...' -ForegroundColor Yellow
    Write-Host '  Install Geode, open GD once, then run this installer again.'
    Start-Process 'https://geode-sdk.org/install'
    return
}

$mods = Join-Path $gd 'geode\mods'
New-Item -ItemType Directory -Force -Path $mods | Out-Null

Write-Host '  Downloading Drumstick''s Mods...'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$url = 'https://github.com/coldzeeyt/drumsticks-mods/releases/latest/download/drumstickgd.mods.geode'
Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile (Join-Path $mods 'drumstickgd.mods.geode')

Write-Host ''
Write-Host '  Done! Open Geometry Dash and click the drumsticks button' -ForegroundColor Green
Write-Host '  next to the globe on the title screen to install the mods.' -ForegroundColor Green
