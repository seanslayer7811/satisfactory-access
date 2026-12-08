# Installs Satisfactory Access: the loader (dwmapi.dll) next to the game
# executable and the mod in Engine\Binaries\Win64\SatisfactoryAccess.
# While the game runs only the mod DLL is replaced; the loader notices within
# a second and reloads it (no restart needed). The loader itself needs a restart.
param(
    [string] $GameDir = "C:\Program Files (x86)\Steam\steamapps\common\Satisfactory",
    [switch] $NoBuild
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$bin = Join-Path $GameDir 'Engine\Binaries\Win64'
if (-not (Test-Path -LiteralPath (Join-Path $bin 'FactoryGameSteam-Win64-Shipping.exe'))) { throw "Satisfactory not found under $GameDir" }
if (-not $NoBuild) {
    & cmd /c "`"$root\build.cmd`""
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
}
$modDir = Join-Path $bin 'SatisfactoryAccess'
New-Item -ItemType Directory -Force -Path $modDir | Out-Null
$running = [bool](Get-Process -Name 'FactoryGameSteam-Win64-Shipping' -ErrorAction SilentlyContinue)

function Copy-IfChanged($from, $to) {
    if ((Test-Path -LiteralPath $to) -and (Get-FileHash $from).Hash -eq (Get-FileHash $to).Hash) { return }
    Copy-Item -LiteralPath $from -Destination $to -Force
}
# Speech: Tolk, and the NVDA controller client under the name Tolk loads.
Copy-IfChanged (Join-Path $root 'tolk\Tolk.dll') (Join-Path $modDir 'Tolk.dll')
Copy-IfChanged (Join-Path $root 'nvda\nvdaControllerClient.dll') (Join-Path $modDir 'nvdaControllerClient64.dll')
# The client's old name from version 0.1 (still loaded while the game runs).
$old = Join-Path $modDir 'nvdaControllerClient.dll'
if ((Test-Path $old) -and -not $running) { Remove-Item $old -ErrorAction SilentlyContinue }
Copy-IfChanged (Join-Path $root 'nvda\license.txt') (Join-Path $modDir 'NVDA-controller-license.txt')
Copy-IfChanged (Join-Path $root 'vigem\ViGEmClient.dll') (Join-Path $modDir 'ViGEmClient.dll')
# Developer tools (tools\dev.ps1) talk to the mod through the project's dev folder.
$devDir = Join-Path $root 'dev'
New-Item -ItemType Directory -Force -Path $devDir | Out-Null
[IO.File]::WriteAllText((Join-Path $modDir 'devdir.txt'), $devDir)
# Last, so the loader sees a complete install when it reloads.
Copy-Item (Join-Path $root 'build\SatisfactoryAccess.dll') $modDir -Force
if ($running) {
    $proxy = Join-Path $bin 'dwmapi.dll'
    $proxySource = (Get-Item (Join-Path $root 'src\proxy.cpp')).LastWriteTime
    if (-not (Test-Path $proxy) -or (Get-Item $proxy).LastWriteTime -lt $proxySource) {
        'Game is running: the mod was updated, but the loader (dwmapi.dll) changed or is missing; restart the game for that.'
    } else { 'Game is running: the mod reloads within a second.' }
} else {
    Copy-Item (Join-Path $root 'build\dwmapi.dll') $bin -Force
    'Installed. Start Satisfactory; you hear "Satisfactory Access" once the menu is up.'
}
